// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "resident.hpp"

#include <gccore.h>
#include <ogc/cache.h>
#include <ogc/machine/processor.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

#include "log.hpp"
#include "riftwii/blobstate.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/symsearch.hpp"
#include "riftwii_rt_rvz_rel.h"
#include "zstd.h"
#include "rt_hook.h"
#include "rtfs.h"
#include "rtsign.h"
#include "stash.hpp"

namespace riftwii::wii {
namespace {

static_assert(sizeof(rt_compact_entry) == RT_ENTRY_COMPACT, "Compact redirect entries must be 16 bytes.");
static_assert(sizeof(rt_entry) == RT_ENTRY_WIDE, "Wide redirect entries must be 24 bytes.");
static_assert(sizeof(rt_header) == 32, "The redirect table header must be 32 bytes.");
static_assert(kResidentContextBytes == RT_CONTEXT_BYTES, "The loader and runtime context slots must match.");

// The MEM1 arena end the SDK's OSInit takes, in this order of preference
// (Kirby's Epic Yarn's OSInit, section 23): 0x80003110 when it is set,
// else 0x80000034, else the FST address. The apploader has just set the
// FST fields (and 0x34, though not every one: see game_arena1_hi);
// 0x3110 (wiibrew memory map: "MEM1 Arena End") is whatever the previous
// program left and the loader overwrites it at the handover, so it is not
// an input here. The BI2 sits right below the FST when the apploader put
// it there, 0x2000 bytes at the pointer in 0xF4.
constexpr std::uint32_t kMem1ArenaHiField = 0x80000034;
constexpr std::uint32_t kFstAddressField = 0x80000038;
constexpr std::uint32_t kFstSizeField = 0x8000003C;
constexpr std::uint32_t kBi2Field = 0x800000F4;
constexpr std::uint32_t kBi2Bytes = 0x2000;
constexpr std::uint32_t kMem2ArenaLoField = 0x80003124;   // written by IOS at reload (Dolphin IOS.cpp, wiibrew)
constexpr std::uint32_t kMem2ArenaEndField = 0x80003128;
constexpr unsigned kContinueScratchRegister = 12;         // see rt_entry.S
constexpr std::uint32_t kNop = 0x60000000;

void store_words(std::uint32_t address, const std::uint32_t* words, std::size_t count) {
    volatile std::uint32_t* p = reinterpret_cast<volatile std::uint32_t*>(address);
    for (std::size_t i = 0; i < count; ++i) p[i] = words[i];
}

void sync_code(std::uint32_t address, std::size_t bytes) {
    DCFlushRange(reinterpret_cast<void*>(address), static_cast<u32>(bytes));
    ICInvalidateRange(reinterpret_cast<void*>(address), static_cast<u32>(bytes));
}

const char* ipc_entry_name(std::uint32_t entry) {
    static const char* const names[RT_IPC_ENTRIES] = {
        "IOS_OpenAsync", "IOS_CloseAsync", "IOS_ReadAsync", "IOS_WriteAsync", "IOS_SeekAsync", "IOS_IoctlAsync",
        "IOS_IoctlvAsync", "IOS_Open", "IOS_Close", "IOS_Read", "IOS_Write", "IOS_Seek", "IOS_Ioctl", "IOS_Ioctlv"};
    return entry < RT_IPC_ENTRIES ? names[entry] : "?";
}

// A runtime blob out of its zstd frame (which records its size).
bool unpack_blob(const std::uint8_t* packed, std::size_t size, std::vector<std::uint8_t>& out, std::string& error) {
    const unsigned long long bytes = ZSTD_getFrameContentSize(packed, size);
    if (bytes == ZSTD_CONTENTSIZE_UNKNOWN || bytes == ZSTD_CONTENTSIZE_ERROR || bytes > (1u << 20)) {
        error = "the runtime blob in this build is damaged";
        return false;
    }
    out.resize(static_cast<std::size_t>(bytes));
    const std::size_t got = ZSTD_decompress(out.data(), out.size(), packed, size);
    if (ZSTD_isError(got) || got != out.size()) {
        error = "the runtime blob in this build is damaged";
        return false;
    }
    return true;
}

// An RVZ on a network share: the connection the loader opened and handed
// over (netshare::Client::hand_off), as runtime/rtnet.h's reader goes on
// from it.
// SMB signing's code (runtime/rtsign.h): the blob built beside the
// runtime, from the start-up stash. Its size, or 0 when it is not what this
// loader was built with.
std::uint32_t sign_blob_bytes(const stash::LaunchBlob& blob) {
    if (blob.size < sizeof(rtsign_header)) return 0;
    const auto& h = *reinterpret_cast<const rtsign_header*>(blob.data);
    if (h.magic != RTSIGN_MAGIC || h.version != RTSIGN_VERSION || h.size > blob.size ||
        h.size % 32 != 0 || h.hook_offset < sizeof(rtsign_header) || h.hook_offset >= h.size) {
        return 0;
    }
    return h.size;
}

void fill_rvz_net(rt_rvz_state& st, const RvzResidentOptions& rvz, std::uint32_t sign_address,
                  std::uint8_t* sign_staged, const std::vector<std::uint8_t>& sign_code) {
    const netshare::StreamHandle& net = rvz.net;
    st.on_net = 1;
    st.net_fd = static_cast<std::uint32_t>(rvz.net_fd);
    st.net_file_bytes = net.size;
    st.net_max_read = net.max_read;
    rtnet_conn& conn = st.net;
    conn.protocol = net.protocol == netshare::Protocol::Smb2 ? RTNET_SMB2 : RTNET_NFS4;
    conn.socket = net.socket;
    conn.message_id = net.next_message_id;
    conn.session_id = net.session_id;
    conn.tree_id = net.tree_id;
    std::memcpy(conn.file_id, net.file_id.data(), sizeof(conn.file_id));
    conn.xid = net.next_xid;
    conn.uid = net.uid;
    conn.gid = net.gid;
    const std::size_t handle_bytes = std::min(net.file_handle.size(), sizeof(conn.fh));
    conn.fh_len = static_cast<std::uint32_t>(handle_bytes);
    if (handle_bytes != 0) std::memcpy(conn.fh, net.file_handle.data(), handle_bytes);
    // A share that requires SMB signing (#715): the CMAC context for the
    // session's signing key, built here once (tables, round keys,
    // subkeys), then the code that signs and checks (riftwii_sign.bin),
    // both in the data area in MEM2 at their final addresses, so the MEM1
    // runtime only calls it. 0 leaves the READs unsigned.
    conn.sign = nullptr;
    conn.sign_hook = nullptr;
    conn.sign_span = 0;
    if (sign_staged != nullptr) {
        const std::uint32_t context_bytes = (RTAES_CMAC_BYTES + 31) & ~31u;
        const auto& header = *reinterpret_cast<const rtsign_header*>(sign_code.data());
        rtaes_cmac_setup(reinterpret_cast<rtaes_cmac*>(sign_staged), net.signing_key.data());
        std::memcpy(sign_staged + context_bytes, sign_code.data(), header.size);
        // Run from here when nothing copies it down at the jump (which
        // does this again for the whole data area).
        sync_code(reinterpret_cast<std::uint32_t>(sign_staged + context_bytes), header.size);
        // The code runs from rtsign_hook, its first instruction, to the
        // blob's last word; the runtime checks that one BAT maps all of it
        // before each signed READ (runtime/rtnet.c).
        const std::uint32_t code = sign_address + context_bytes;
        conn.sign = reinterpret_cast<rtaes_cmac*>(sign_address);
        conn.sign_hook = reinterpret_cast<int (*)(rtnet_conn*, std::uint32_t, std::uintptr_t, std::uint32_t)>(
            code + header.hook_offset);
        conn.sign_span = (code + header.hook_offset) ^ (code + header.size - 4);
    }
}

}  // namespace

std::uint32_t game_arena1_hi() {
    std::uint32_t arena1_hi = read32(kMem1ArenaHiField);
    const std::uint32_t fst = read32(kFstAddressField);
    if (arena1_hi == 0) arena1_hi = fst;
    // The FST stays above the arena whatever 0x34 says: Mario Kart Wii's
    // apploader leaves 0x34 at the top of MEM1 with its FST right below,
    // and the crash blob placed at that top went over the FST's names.
    if (fst > 0x80000000u && fst < arena1_hi) arena1_hi = fst & ~31u;
    const std::uint32_t bi2 = read32(kBi2Field);
    if (bi2 != 0 && bi2 < arena1_hi && arena1_hi - bi2 <= kBi2Bytes) arena1_hi = bi2;  // keep it whole
    return arena1_hi;
}

bool resident_can_hook_restart(const DolHeader& dol, std::uint32_t os_restart, std::string& why) {
    std::vector<CodeRange> text;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (s.used()) text.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    // The same search install_resident makes: the runtime writes the
    // request and starts the channel through the game's own IOS_Ioctlv.
    // IOS_Open and IOS_Close acquire ES only for that transition.
    IpcSymbols symbols;
    IpcApi api;
    std::string search_error;
    if (!find_ipc_symbols(text, symbols, search_error) || !find_ipc_api(text, symbols, api, search_error) ||
        api.sync[1] == 0 || api.sync[2] == 0 || api.sync[7] == 0) {
        why = "the game's IOS_Open, IOS_Close or IOS_Ioctlv was not found";
        return false;
    }
    // Each hook moves its function's first instruction to a replay slot.
    std::string word_why;
    const std::uint32_t ioctlv_first = *reinterpret_cast<const volatile std::uint32_t*>(api.sync[7]);
    if (!displaceable(ioctlv_first, kContinueScratchRegister, word_why)) {
        why = "the game's IOS_Ioctlv cannot be hooked (its first word " + word_why + ")";
        return false;
    }
    const std::uint32_t restart_first = *reinterpret_cast<const volatile std::uint32_t*>(os_restart);
    if (!displaceable(restart_first, kContinueScratchRegister, word_why)) {
        why = "OSRestart cannot be hooked (its first word " + word_why + ")";
        return false;
    }
    return true;
}

bool install_resident(const DolHeader& dol, const ResidentOptions& options, ResidentInstall& out,
                      std::string& error, const FileDeviceConfirmation& confirm_file_device) {
    const bool rvz = options.rvz.enabled;
    // The blob is in the start-up stash, zstd-compressed (Makefile.runtime).
    const stash::LaunchBlob packed = stash::GetLaunchBlob(rvz ? "rt_rvz.zst" : "rt.zst");
    if (packed.size == 0) {
        error = stash::kNoLaunchBlob;
        return false;
    }
    std::vector<std::uint8_t> blob_bytes;
    if (!unpack_blob(packed.data, packed.size, blob_bytes, error)) {
        return false;
    }
    ResidentBlob blob;
    if (!parse_resident_blob(blob_bytes.data(), blob_bytes.size(), blob, error)) return false;

    // 1. Find the SDK's IPC entry points in the text the apploader loaded.
    std::vector<CodeRange> text;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (!s.used()) continue;
        text.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    IpcSymbols symbols;
    if (!find_ipc_symbols(text, symbols, error)) return false;
    logf("Resident: IOS_IoctlAsync at 0x%08x (%u DI commands agree), IOS_IoctlvAsync at 0x%08x\n",
         symbols.ioctl_async, symbols.ioctl_async_commands, symbols.ioctlv_async);
    // The whole API: every function found gets its trampoline. Without
    // the API (an SDK the search does not know) only IOS_IoctlAsync does.
    std::uint32_t entry_address[RT_IPC_ENTRIES] = {};
    entry_address[RT_IPC_ASYNC_IOCTL] = symbols.ioctl_async;
    IpcApi api;
    std::string api_error;
    const bool have_api = find_ipc_api(text, symbols, api, api_error);
    if (have_api) {
        for (std::uint32_t cmd = 1; cmd <= RT_IPC_COMMANDS; ++cmd) {
            entry_address[RT_IPC_ASYNC(cmd)] = api.async[cmd];
            entry_address[RT_IPC_SYNC(cmd)] = api.sync[cmd];
        }
        logf("Resident: IPC API found (async/sync): open %08x/%08x close %08x/%08x read %08x/%08x write %08x/%08x seek %08x/%08x ioctl %08x/%08x ioctlv %08x/%08x\n",
             api.async[1], api.sync[1], api.async[2], api.sync[2], api.async[3], api.sync[3], api.async[4],
             api.sync[4], api.async[5], api.sync[5], api.async[6], api.sync[6], api.async[7], api.sync[7]);
    } else {
        logf("Resident: IPC API not found (%s); only IOS_IoctlAsync is hooked\n", api_error.c_str());
    }

    // 2. The instruction each hook displaces must be safe to replay.
    //    IOS_IoctlAsync's must be; another function's that is not leaves it
    //    unhooked (its calls go to IOS untouched).
    //    Synchronous IOS_Open is hooked on its second instruction when its
    //    first is the usual `stwu r1,-N(r1)`: code that runs that `stwu`
    //    itself and enters at +4 (Pulsar's "OpenFix", which is how it
    //    looks for Riivolution's "file" device) then meets the hook too.
    //    Its replay slot holds both instructions and resumes at +8.
    std::uint32_t displaced[RT_IPC_ENTRIES][4] = {};
    std::uint32_t hook_site[RT_IPC_ENTRIES] = {};
    bool hooked[RT_IPC_ENTRIES] = {};
    unsigned hooked_count = 0;
    bool open_at_second = false;
    for (std::uint32_t e = 0; e < RT_IPC_ENTRIES; ++e) {
        if (entry_address[e] == 0) continue;
        hook_site[e] = entry_address[e];
        if (e == RT_IPC_SYNC(1)) {
            const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(entry_address[e]);
            const std::uint32_t second = *reinterpret_cast<const std::uint32_t*>(entry_address[e] + 4);
            std::string why;
            if ((first & 0xFFFF8000u) == 0x94218000u && displaceable(second, kContinueScratchRegister, why)) {
                displaced[e][0] = first;
                displaced[e][1] = second;
                displaced[e][2] = kNop;
                displaced[e][3] = kNop;
                hook_site[e] = entry_address[e] + 4;
                open_at_second = true;
                hooked[e] = true;
                ++hooked_count;
                continue;
            }
        }
        bool ok = true;
        for (unsigned i = 1; i < 4; ++i) displaced[e][i] = kNop;  // the replay slot's padding
        for (unsigned i = 0; i < kHookStubBytes / 4 && ok; ++i) {
            displaced[e][i] = *reinterpret_cast<const std::uint32_t*>(entry_address[e] + i * 4);
            std::string why;
            if (!displaceable(displaced[e][i], kContinueScratchRegister, why)) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "instruction %u of %s (0x%08x) cannot be displaced: ", i,
                              ipc_entry_name(e), displaced[e][i]);
                if (e == RT_IPC_ASYNC_IOCTL) {
                    error = buf + why;
                    return false;
                }
                logf("Resident: %s%s; not hooked\n", buf, why.c_str());
                ok = false;
            }
        }
        hooked[e] = ok;
        if (ok) ++hooked_count;
    }

    // 3. Reserve the top of the MEM1 arena for the blob and the bottom of
    //    the MEM2 arena for the redirect payload, the bounce buffers and
    //    the savegame state (riftwii/hook.hpp: the top stays the game's).
    //    The data is built at the staging area with its final addresses;
    //    the loader copies it down just before the jump.
    const bool has_table = !options.pieces.empty();
    const bool has_sd = options.pieces.needs_sd();
    if (has_sd && symbols.ioctlv_async == 0) {
        error = "SD-backed replacements need the game's IOS_IoctlvAsync, which was not found";
        return false;
    }
    if (has_sd && options.sdio_fd < 0) {
        error = "SD-backed replacements need an open SD card";
        return false;
    }
    const bool has_usb = options.pieces.needs_usb();
    if (has_usb && (symbols.ioctlv_async == 0 || options.usb_fd < 0)) {
        error = symbols.ioctlv_async == 0 ? "files on the USB drive need the game's IOS_IoctlvAsync, which was not found"
                                          : "files on the USB drive need d2x's USB device open";
        return false;
    }
    // An RVZ game: its state, a buffer for a group as stored and one for
    // it decoded, and the Zstandard decoder's workspace.
    const RvzRuntimeTable& rvz_table = options.rvz.table;
    RvzBufferSizes rvz_buffers;
    std::uint32_t rvz_dctx_bytes = 0;
    std::uint32_t rvz_state_bytes = 0;
    std::uint32_t rvz_sign_bytes = 0;
    std::vector<std::uint8_t> sign_code;
    std::uint32_t rvz_bytes = 0;
    if (rvz) {
        if (symbols.ioctlv_async == 0 || options.sdio_fd < 0) {
            error = "an RVZ game needs an open SD card and the game's IOS_IoctlvAsync";
            return false;
        }
        // An RVZ on a network share has no pieces on a drive: the runtime
        // reads it over its connection instead.
        const bool extents_needed = !options.rvz.on_net;
        const bool extents_missing = extents_needed && options.rvz.extents.empty();
        if (extents_missing || options.rvz.extents.size() > RT_RVZ_MAX_EXTENTS ||
            options.rvz.table_extents.empty() || options.rvz.table_extents.size() > RT_RVZ_TABLE_EXTENTS) {
            error = "the RVZ is in " + std::to_string(options.rvz.extents.size()) +
                    " pieces on the card (at most " + std::to_string(RT_RVZ_MAX_EXTENTS) +
                    "); copy it to the card again";
            return false;
        }
        if (rvz_table.group_kib == 0 || rvz_table.group_count == 0 || rvz_table.data_kib == 0) {
            error = "the RVZ's group table is empty";
            return false;
        }
        // Each buffer as large as this RVZ's groups need; no decoder for
        // one that compresses nothing.
        rvz_buffers = rvz_buffer_sizes(rvz_table, options.rvz.on_net);
        // The decoder's workspace, or for an ISO or WBFS the AES tables
        // in its place (an image is one or the other).
        rvz_dctx_bytes = rvz_buffers.decoder ? RT_RVZ_DCTX_BYTES : rvz_buffers.aes ? RTAES_WORKSPACE_BYTES : 0;
        // SMB signing's CMAC context and code, only for a share that
        // requires it: both in MEM2 (fill_rvz_net).
        if (options.rvz.on_net && options.rvz.net.signing) {
            const stash::LaunchBlob sign_blob = stash::GetLaunchBlob("sign.bin");
            if (sign_blob.size == 0) {
                error = stash::kNoLaunchBlob;
                return false;
            }
            const std::uint32_t code_bytes = sign_blob_bytes(sign_blob);
            if (code_bytes == 0) {
                error = "the SMB signing code built into RiftWii is damaged";
                return false;
            }
            // Copied while the stash is known to be whole (GetLaunchBlob).
            if (!try_reserve(sign_code, code_bytes)) {
                error = "no memory for the SMB signing code";
                return false;
            }
            sign_code.assign(sign_blob.data, sign_blob.data + code_bytes);
            rvz_sign_bytes = ((RTAES_CMAC_BYTES + 31) & ~31u) + code_bytes;
        }
        rvz_state_bytes = rt_rvz_state_bytes(options.rvz.extents.size(), options.rvz.table_extents.size());
        rvz_bytes = ((rvz_state_bytes + 31) & ~31u) + rvz_buffers.stored + rvz_buffers.group + rvz_dctx_bytes + 32;
        if (rvz_sign_bytes != 0) rvz_bytes += rvz_sign_bytes + 32;  // after the workspace, aligned
    }
    bool has_fs = options.savegame.enabled;
    bool file_device = options.savegame.file_device;
    FileDeviceOffReason file_device_off = FileDeviceOffReason::None;
    if (file_device && !has_fs) {
        std::string why;
        if (!have_api) {
            why = "the game's IPC API was not found (" + api_error + ")";
            file_device_off = FileDeviceOffReason::GameIpc;
        } else if (options.sdio_fd < 0) {
            why = "no SD card";
            file_device_off = FileDeviceOffReason::CardOpen;
        } else if (api.sync[7] == 0 || api.async[7] == 0 || api.async[6] == 0) {
            why = "the game lacks IOS_Ioctlv, IOS_IoctlvAsync or IOS_IoctlAsync";
            file_device_off = FileDeviceOffReason::GameIpcFunctions;
        } else if (options.savegame.volume.root_cluster < 2) {
            why = "the card's root is unknown";
            file_device_off = FileDeviceOffReason::CardRoot;
        } else {
            for (std::uint32_t e = 0; e < RT_IPC_ENTRIES; ++e) {
                if (entry_address[e] == 0 || hooked[e]) continue;
                why = std::string(ipc_entry_name(e)) + " cannot be hooked";
                file_device_off = FileDeviceOffReason::GameHook;
                break;
            }
        }
        if (why.empty()) {
            has_fs = true;
        } else {
            logf("Resident: Riivolution's \"file\" device is off: %s\n", why.c_str());
            file_device = false;
        }
    }
    if (options.savegame.enabled) {
        if (!have_api) {
            error = "savegame redirection needs the game's IPC API: " + api_error;
            return false;
        }
        if (options.sdio_fd < 0) {
            error = "savegame redirection needs an open SD card";
            return false;
        }
        if (api.sync[7] == 0 || api.async[7] == 0 || api.async[6] == 0) {
            error = "savegame redirection needs the game's IOS_Ioctlv, IOS_IoctlvAsync and IOS_IoctlAsync";
            return false;
        }
        for (std::uint32_t e = 0; e < RT_IPC_ENTRIES; ++e) {
            if (entry_address[e] != 0 && !hooked[e]) {
                error = std::string("savegame redirection needs every IPC API function hooked; ") +
                        ipc_entry_name(e) + " cannot be";
                return false;
            }
        }
        if (options.savegame.prefix.empty() || options.savegame.prefix.size() >= RTFS_PATH_BYTES ||
            options.savegame.volume.dir_cluster < 2) {
            error = "savegame redirection: bad prefix or folder";
            return false;
        }
    }
    // Imports remain available throughout the game. Only a launch with a
    // pending clone needs to retain room for its NAND directory listing.
    const std::uint32_t fs_state_bytes = rt_fs_state_bytes(options.savegame.enabled, options.savegame.clone);
    // <dlc>: the card's titles go after the savegame state, in the block the
    // runtime reads them from (one record per title, a few KiB each).
    if (options.dlc.enabled) {
        if (!has_fs || !file_device) {
            error = "the pack's downloadable content needs RiftWii to keep the game connected to the SD card, and this "
                    "launch can't";
            return false;
        }
        if (options.dlc.titles.empty() || options.dlc.titles.size() > RTDLC_MAX_TITLES) {
            error = "the downloadable content lists no titles, or more than the runtime holds";
            return false;
        }
        if (options.dlc.tmd_bytes.empty()) {
            error = "the downloadable content lists no title metadata to serve";
            return false;
        }
    }
    const std::uint32_t dlc_table_bytes =
        options.dlc.enabled
            ? ((static_cast<std::uint32_t>(options.dlc.titles.size() * sizeof(rtdlc_title)) + 31u) & ~31u)
            : 0;
    const std::uint32_t dlc_tmd_bytes =
        options.dlc.enabled
            ? ((static_cast<std::uint32_t>(options.dlc.tmd_bytes.size()) + 31u) & ~31u)
            : 0;
    const std::uint32_t fs_bytes = has_fs ? fs_state_bytes + 32 + dlc_table_bytes + dlc_tmd_bytes : 0;
    const std::uint32_t sdio_fd = options.sdio_fd < 0 ? 0xFFFFFFFFu : static_cast<std::uint32_t>(options.sdio_fd);
    // The game's own Reset: what the runtime needs to take it, all or none.
    // The hook is a branch from the game's code to the blob, so the blob
    // must be in MEM1; the game's synchronous IOS_Ioctlv writes the sector
    // and starts the channel.
    const RestartOptions& restart = options.restart;
    constexpr std::uint32_t kTicketViewBytes = 0xD8;
    std::string restart_off;
    if (restart.os_restart != 0) {
        if (options.mem1_veneers != 0) {
            restart_off = "the runtime's code is in MEM2, out of a branch's reach";
        } else if (!have_api || api.sync[7] == 0 || !hooked[RT_IPC_SYNC(7)]) {
            restart_off = "the game's IOS_Ioctlv could not be hooked";
        } else if (api.sync[1] == 0 || api.sync[2] == 0) {
            restart_off = "the game's IOS_Open or IOS_Close was not found";
        } else if (options.sdio_fd < 0) {
            restart_off = "the SD card is not open for the runtime";
        } else if (restart.request_lba == 0 || restart.armed.size() != RT_SECTOR_BYTES ||
                   restart.idle.size() != RT_SECTOR_BYTES || restart.view.size() != kTicketViewBytes) {
            restart_off = "the request is not whole";
        }
        if (!restart_off.empty()) {
            logf("Reset: the game's own Reset restarts it without its packs: %s\n", restart_off.c_str());
        }
    }
    const bool restart_on = restart.os_restart != 0 && restart_off.empty();
    const std::uint32_t restart_bytes = restart_on ? sizeof(rt_restart_block) + 32 : 0;
    // A replacement the game already holds in memory for its whole run is
    // served from there: the rewritten FST the apploader loaded, which the
    // SDK keeps above its arena at the address in 0x38. Every byte kept
    // out of the MEM2 arena is one the game's heaps keep.
    PayloadPieces pieces = options.pieces;
    const std::uint32_t fst_address = read32(kFstAddressField);
    const std::uint32_t fst_bytes = read32(kFstSizeField);
    std::uint32_t in_place_bytes = 0;
    for (MemReplacement& r : pieces.mem) {
        if (fst_address >= 0x80000000u && fst_address < 0x81800000u && !r.bytes.empty() &&
            r.bytes.size() <= fst_bytes &&
            std::memcmp(reinterpret_cast<const void*>(fst_address), r.bytes.data(), r.bytes.size()) == 0) {
            r.in_place = fst_address;
            in_place_bytes += static_cast<std::uint32_t>(r.bytes.size());
        }
    }
    std::vector<std::uint8_t> payload;
    if (has_table && !build_payload(pieces, 0, options.table_tag, sdio_fd, payload, error)) return false;
    // Bounce buffers whenever a run may be fetched (SD, USB or DISC):
    // anything beyond plain MEM replacements.
    const bool has_disc = !options.pieces.disc.empty() || !options.pieces.entries.empty();
    const std::uint32_t bounce_bytes = has_sd || has_usb || has_disc ? RT_MAX_PENDING * RT_BOUNCE_BYTES : 0;
    const std::uint32_t arena1_hi = game_arena1_hi();
    const std::uint32_t arena2_lo = read32(kMem2ArenaLoField);
    std::uint32_t arena2_end = read32(kMem2ArenaEndField);
    const std::uint32_t extra_bytes =
        static_cast<std::uint32_t>(payload.size()) + bounce_bytes + fs_bytes + rvz_bytes + restart_bytes;
    ResidentPlacement place;
    const bool code_in_mem2 = options.mem1_veneers != 0 || options.veneers_at_arena_top;
    if (options.plugin_arena_lo != 0 && arena2_end <= options.plugin_arena_hi) {
        arena2_end = std::min(arena2_end, options.plugin_arena_lo);
    }
    if (!plan_resident_placement(arena1_hi, options.mem1_floor, arena2_lo, arena2_end, blob.size, extra_bytes,
                                 place, error, code_in_mem2, options.mem2_top,
                                 options.veneers_at_arena_top ? kResidentArenaTopVeneerBytes : 0, options.mem2_floor)) {
        return false;
    }
    if (place.data_bytes != 0 && options.plugin_arena_lo != 0) {
        const std::uint32_t safe_end =
            avoid_plugin_arena(arena2_end, place.data_bytes, options.plugin_arena_lo, options.plugin_arena_hi);
        if (safe_end != arena2_end) {
            arena2_end = safe_end;
            if (!plan_resident_placement(arena1_hi, options.mem1_floor, arena2_lo, arena2_end, blob.size, extra_bytes,
                                         place, error, code_in_mem2, options.mem2_top,
                                         options.veneers_at_arena_top ? kResidentArenaTopVeneerBytes : 0,
                                         options.mem2_floor)) {
                return false;
            }
        }
    }
    // Where the veneers into code in MEM2 are written from: the code
    // handler's list room, or the MEM1 arena's top.
    const std::uint32_t veneer_room = options.veneers_at_arena_top ? place.veneer_base : options.mem1_veneers;
    const std::uint32_t payload_address = place.data_base + (code_in_mem2 ? blob.size : 0);
    const std::size_t planned_payload_bytes = payload.size();
    if (has_table && !build_payload(pieces, payload_address, options.table_tag, sdio_fd, payload, error)) {
        return false;
    }
    if (payload.size() != planned_payload_bytes) {
        error = "the redirect payload changed size after its memory was reserved";
        return false;
    }
    // Check the last condition before touching the staging area or the
    // game's code. The warning may briefly bring the menu renderer back.
    if (file_device && !rtfs_valid_file_device_root(&options.savegame.volume)) {
        logf("Resident: Riivolution's \"file\" device is off: root cluster %u is not on the card\n",
             options.savegame.volume.root_cluster);
        file_device = false;
        file_device_off = FileDeviceOffReason::CardRoot;
    }
    if (!confirm_file_device(file_device_off)) return false;

    const std::uint32_t bounce_address = payload_address + static_cast<std::uint32_t>(payload.size());
    const std::uint32_t fs_state_address = (bounce_address + bounce_bytes + 31) & ~31u;
    const std::uint32_t dlc_table_address = (fs_state_address + fs_state_bytes + 31u) & ~31u;
    const std::uint32_t dlc_tmd_address = dlc_table_address + dlc_table_bytes;
    const std::uint32_t rvz_state_address = (fs_state_address + fs_bytes + 31) & ~31u;
    const std::uint32_t rvz_stored_address = rvz_state_address + ((rvz_state_bytes + 31) & ~31u);
    const std::uint32_t rvz_group_address = rvz_stored_address + rvz_buffers.stored;
    const std::uint32_t rvz_dctx_address = rvz_group_address + rvz_buffers.group;
    const std::uint32_t rvz_sign_address = (rvz_dctx_address + rvz_dctx_bytes + 31) & ~31u;
    const std::uint32_t restart_address = (rvz_state_address + rvz_bytes + 31) & ~31u;
    // Where each final address is written now.
    const auto staged = [&](std::uint32_t address) { return address - place.data_base + place.stage_base; };
    // Where each of the code's final addresses is written now: staged too
    // when it goes to MEM2 (copied down with the data at the jump).
    const auto code_now = [&](std::uint32_t address) { return code_in_mem2 ? staged(address) : address; };

    // 4. Copy the blob and the payload, fill in the context and the
    //    loader-patched slots: each hooked function's displaced words and
    //    the jump back into it.
    std::memcpy(reinterpret_cast<void*>(code_now(place.code_base)), blob_bytes.data(), blob.size);
    if (rvz && !apply_resident_relocs(reinterpret_cast<std::uint8_t*>(code_now(place.code_base)), blob.size,
                                      riftwii_rt_rvz_rel, riftwii_rt_rvz_rel_size, place.code_base, error)) {
        return false;
    }
    if (!payload.empty()) {
        std::memcpy(reinterpret_cast<void*>(staged(payload_address)), payload.data(), payload.size());
    }
    rt_context* ctx = reinterpret_cast<rt_context*>(code_now(place.code_base + blob.context_offset));
    ctx->flags = options.gecko ? RT_FLAG_GECKO : 0;
    if (options.retail_bca) ctx->flags |= RT_FLAG_BCA;
    ctx->gecko_channel = 1;
    ctx->original_ioctl_async = symbols.ioctl_async;
    ctx->table = payload.empty() ? 0 : payload_address;
    ctx->complete_entry = place.code_base + blob.complete_di_offset;
    ctx->virtual_start_words = payload.empty() ? 0 : options.virtual_start_words;
    ctx->sdio_fd = sdio_fd;
    ctx->sdio_sdhc = options.sdio_d2x ? RT_SD_D2X : options.sdio_sdhc ? 1 : 0;
    // One /dev/usb2 handle serves packs and an RVZ on the drive alike.
    const std::int32_t usb_fd = options.usb_fd >= 0 ? options.usb_fd : options.rvz.usb_fd;
    ctx->usb_fd = usb_fd < 0 ? 0xFFFFFFFFu : static_cast<std::uint32_t>(usb_fd);
    // What the runtime calls when it needs an SDK function itself: the
    // replay slot of a hooked one (its displaced words, then the jump
    // back), the function itself when it is not hooked, 0 when absent.
    const auto original = [&](std::uint32_t e) -> std::uint32_t {
        if (entry_address[e] == 0) return 0;
        return hooked[e] ? place.code_base + blob.replay_offsets[e] : entry_address[e];
    };
    // Without the whole API (an SDK the search does not know) only
    // IOS_IoctlAsync is hooked, and IOS_IoctlvAsync, found on its own, is
    // called as it is: LEGO Batman's RVZ (a 2008 SDK) had none, so every
    // read of the card was refused and the game stayed black.
    ctx->ioctlv_async = original(RT_IPC_ASYNC(7)) != 0 ? original(RT_IPC_ASYNC(7)) : symbols.ioctlv_async;
    ctx->di_read_entry = original(RT_IPC_ASYNC_IOCTL);  // the unhooked IOS_IoctlAsync
    for (std::uint32_t i = 0; i < RT_MAX_PENDING; ++i) {
        ctx->pending[i].bounce = bounce_bytes != 0 ? bounce_address + i * RT_BOUNCE_BYTES : 0;
    }
    for (std::uint32_t e = 0; e < RT_IPC_ENTRIES; ++e) {
        if (!hooked[e]) continue;
        store_words(code_now(place.code_base + blob.replay_offsets[e]), displaced[e], 4);
        const auto resume = encode_absolute_jump(kContinueScratchRegister, hook_site[e] + kHookStubBytes);
        store_words(code_now(place.code_base + blob.continue_offsets[e]), resume.data(), 4);
    }
    if (open_at_second && hooked[RT_IPC_SYNC(1)]) {
        const std::uint32_t undo = 0x80210000u;  // lwz r1,0(r1): the function's own frame, undone
        store_words(code_now(place.code_base + blob.open_undo_offsets[0]), &undo, 1);
        store_words(code_now(place.code_base + blob.open_undo_offsets[1]), &undo, 1);
    }
    // The game's own Reset: the request, the channel's title and its ticket
    // view in a block of their own; the context says where it is.
    if (restart_on) {
        rt_restart_block* block = reinterpret_cast<rt_restart_block*>(staged(restart_address));
        std::memset(block, 0, sizeof(*block));
        std::memcpy(block->armed, restart.armed.data(), RT_SECTOR_BYTES);
        std::memcpy(block->idle, restart.idle.data(), RT_SECTOR_BYTES);
        for (unsigned i = 0; i < 8; ++i) block->title[i] = static_cast<std::uint8_t>(restart.title >> (56 - 8 * i));
        std::memcpy(block->view, restart.view.data(), kTicketViewBytes);
        std::memcpy(block->es_path, "/dev/es", sizeof("/dev/es"));
        ctx->restart.block = restart_address;
        ctx->restart.lba = restart.request_lba;
        ctx->restart.open_sync = original(RT_IPC_SYNC(1));
        ctx->restart.close_sync = original(RT_IPC_SYNC(2));
        ctx->restart.ioctlv_sync = original(RT_IPC_SYNC(7));
        ctx->restart.keep = restart.keep ? 1u : 0u;
    }
    // The savegame state: the engine's context (volume, prefix), the
    // completion entry and the two originals the sync path calls.
    if (has_fs) {
        // Position-independent: rtfs_init stores no pointer into itself.
        rt_fs_state* st = reinterpret_cast<rt_fs_state*>(staged(fs_state_address));
        std::memset(st, 0, fs_state_bytes);
        const char* prefix = options.savegame.enabled ? options.savegame.prefix.c_str() : "";
        if (rtfs_init(&st->fs, &options.savegame.volume, prefix, -1) != RTFAT_OK) {
            error = "savegame redirection: rtfs_init refused the prefix '" + options.savegame.prefix + "'";
            return false;
        }
        if (file_device) rtfs_enable_file_device(&st->fs);
        // The card's DLC titles: copied into the block the runtime reads.
        if (options.dlc.enabled) {
            const std::size_t title_bytes = options.dlc.titles.size() * sizeof(rtdlc_title);
            std::memcpy(reinterpret_cast<void*>(staged(dlc_table_address)), options.dlc.titles.data(), title_bytes);
            std::memcpy(reinterpret_cast<void*>(staged(dlc_tmd_address)), options.dlc.tmd_bytes.data(),
                        options.dlc.tmd_bytes.size());
            rtdlc_init(&st->dlc, options.dlc.root.c_str(),
                       reinterpret_cast<const rtdlc_title*>(dlc_table_address),
                       static_cast<std::uint32_t>(options.dlc.titles.size()),
                       reinterpret_cast<const uint8_t*>(dlc_tmd_address));
        }
        st->complete_fs = place.code_base + blob.complete_fs_offset;
        st->clone_pending = options.savegame.enabled && options.savegame.clone ? 1u : 0u;
        st->card_rca = options.sdio_d2x ? 0u : options.sdio_rca;
        st->cardlog_lba = options.savegame.cardlog_lba;
        st->open_sync = original(RT_IPC_SYNC(1));
        st->close_sync = original(RT_IPC_SYNC(2));
        st->read_sync = original(RT_IPC_SYNC(3));
        st->ioctl_sync = original(RT_IPC_SYNC(6));
        st->ioctlv_sync = original(RT_IPC_SYNC(7));
        st->open_async = original(RT_IPC_ASYNC(1));
        st->close_async = original(RT_IPC_ASYNC(2));
        st->read_async = original(RT_IPC_ASYNC(3));
        ctx->fs_state = fs_state_address;
        ctx->flags |= RT_FLAG_FS;
    }
    if (rvz) {
        rt_rvz_state* st = reinterpret_cast<rt_rvz_state*>(staged(rvz_state_address));
        // Only the actual image and table extents have room in this block.
        std::memset(st, 0, rvz_state_bytes);
        st->magic = RT_RVZ_MAGIC;
        st->data_kib = rvz_table.data_kib;
        st->group_kib = rvz_table.group_kib;
        st->split_kib = rvz_table.split_kib;
        st->first_groups = rvz_table.first_groups;
        st->group_count = rvz_table.group_count;
        st->lists = rvz_table.lists;
        st->stored_bytes = rvz_buffers.stored;
        st->net_slot_bytes = rvz_buffers.stored_slot;
        st->group_bytes = rvz_buffers.group;
        st->stored_buffer = rvz_buffers.stored ? rvz_stored_address : 0;
        st->group_buffer = rvz_group_address;
        st->dctx_buffer = rvz_dctx_bytes ? rvz_dctx_address : 0;
        st->dctx_bytes = rvz_dctx_bytes;
        if (rvz_table.encrypted) std::copy(rvz_table.title_key.begin(), rvz_table.title_key.end(), st->title_key);
        st->table_sector = 0;
        st->extent_count = static_cast<std::uint32_t>(options.rvz.extents.size());
        st->table_extent_count = static_cast<std::uint32_t>(options.rvz.table_extents.size());
        st->on_usb = options.rvz.usb_fd >= 0 ? 1 : 0;
        if (options.rvz.on_net) {
            auto* sign = rvz_sign_bytes != 0 ? reinterpret_cast<std::uint8_t*>(staged(rvz_sign_address)) : nullptr;
            fill_rvz_net(*st, options.rvz, rvz_sign_address, sign, sign_code);
        }
        st->cached_group = RT_RVZ_NO_GROUP;
        st->entry_sector = RT_RVZ_NO_GROUP;
        std::copy(options.rvz.extents.begin(), options.rvz.extents.end(), st->extents);
        std::copy(options.rvz.table_extents.begin(), options.rvz.table_extents.end(), rt_rvz_table_extents(st));
        ctx->rvz_state = rvz_state_address;
    }
    if (!code_in_mem2) sync_code(place.code_base, blob.size);  // else synced after the copy at the jump

    // 5. Divert the game's functions to their trampolines: directly, or
    //    through a MEM1 veneer (r12 is free there, as for the jump back:
    //    no displaced instruction uses it) when the code is in MEM2.
    //    Every branch is checked before the first is written: one out of
    //    b's reach (a function outside MEM1) leaves that function unhooked,
    //    said in the log, and IOS_IoctlAsync, which every redirect needs,
    //    stops the launch rather than let it run unmodded.
    for (std::uint32_t e = 0, v = 0; e < RT_IPC_ENTRIES; ++e) {
        if (!hooked[e]) continue;
        const std::uint32_t target =
            code_in_mem2 ? veneer_room + v++ * 16 : place.code_base + blob.hook_offsets[e];
        std::uint32_t branch = 0;
        if (encode_branch(hook_site[e], target, branch)) continue;
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s at 0x%08x is out of a branch's reach of 0x%08x", ipc_entry_name(e),
                      hook_site[e], target);
        if (e == RT_IPC_ASYNC_IOCTL) {
            error = buf;
            return false;
        }
        logf("Resident: %s; not hooked\n", buf);
        hooked[e] = false;
        --hooked_count;
    }
    unsigned veneers = 0;
    for (std::uint32_t e = 0; e < RT_IPC_ENTRIES; ++e) {
        if (!hooked[e]) continue;
        std::uint32_t target = place.code_base + blob.hook_offsets[e];
        if (code_in_mem2) {
            const std::uint32_t veneer = veneer_room + veneers++ * 16;
            const auto jump = encode_absolute_jump(kContinueScratchRegister, target);
            store_words(veneer, jump.data(), 4);
            sync_code(veneer, 16);
            target = veneer;
        }
        std::uint32_t branch = 0;
        if (!encode_branch(hook_site[e], target, branch)) {
            // Checked above; kept so nothing is ever written out of reach.
            logf("Resident: %s is out of a branch's reach; not hooked\n", ipc_entry_name(e));
            hooked[e] = false;
            --hooked_count;
            continue;
        }
        store_words(hook_site[e], &branch, 1);
        sync_code(hook_site[e], kHookStubBytes);
    }
    // The game's own Reset: OSRestart goes to the runtime first, which
    // starts the game again through RiftWii; when it cannot, the function
    // runs from the replay slot (its first word, then the jump back to its
    // second). With the code in MEM2 (veneers at the arena's top: only
    // then is restart_on with code there) it goes through the last veneer.
    if (restart_on) {
        const std::uint32_t site = restart.os_restart;
        const std::uint32_t first = *reinterpret_cast<const volatile std::uint32_t*>(site);
        const std::uint32_t entry = place.code_base + blob.os_restart_offset;
        const std::uint32_t restart_veneer = code_in_mem2 ? veneer_room + RT_IPC_ENTRIES * 16 : 0;
        std::string why;
        std::uint32_t branch = 0;
        if (!displaceable(first, kContinueScratchRegister, why)) {
            logf("Reset: OSRestart at 0x%08x not hooked, the game's own Reset restarts it without its packs: its first "
                 "word %s\n", site, why.c_str());
        } else if (!encode_branch(site, code_in_mem2 ? restart_veneer : entry, branch)) {
            logf("Reset: OSRestart at 0x%08x is out of a branch's reach; not hooked, the game's own Reset restarts "
                 "it without its packs\n", site);
        } else {
            const std::uint32_t replay = place.code_base + blob.os_restart_replay_offset;
            const std::uint32_t replay_words[4] = {first, kNop, kNop, kNop};
            store_words(code_now(replay), replay_words, 4);
            const auto resume = encode_absolute_jump(kContinueScratchRegister, site + 4);
            store_words(code_now(replay + 16), resume.data(), 4);
            if (code_in_mem2) {
                // OSRestart's first word is displaced, so r12 is free there,
                // as at the IPC functions' veneers. The replay slot is synced
                // with the rest of the code after the copy at the jump.
                const auto jump = encode_absolute_jump(kContinueScratchRegister, entry);
                store_words(restart_veneer, jump.data(), 4);
                sync_code(restart_veneer, 16);
            } else {
                sync_code(replay, 32);
            }
            store_words(site, &branch, 1);
            sync_code(site, 4);
            out.restart_hooked = true;
        }
    }

    out.code_base = place.code_base;
    out.code_bytes = place.code_bytes;
    out.veneer_base = place.veneer_base;
    out.veneer_bytes = place.veneer_base != 0 ? arena1_hi - place.veneer_base : 0;
    out.old_arena1_hi = arena1_hi;
    out.new_arena1_hi = place.new_arena1_hi;
    out.data_base = place.data_base;
    out.data_bytes = place.data_bytes;
    out.stage_base = place.stage_base;
    out.old_arena2_lo = arena2_lo;
    out.new_arena2_lo = place.new_arena2_lo;
    out.new_arena2_hi = place.new_arena2_hi;
    out.ioctl_async = symbols.ioctl_async;
    out.ioctlv_async = symbols.ioctlv_async;
    out.ioctl_async_original = original(RT_IPC_ASYNC_IOCTL);
    out.ioctlv_async_original = original(RT_IPC_ASYNC(7)) != 0 ? original(RT_IPC_ASYNC(7)) : symbols.ioctlv_async;
    for (std::uint32_t e = 0; e < RT_IPC_ENTRIES; ++e) out.originals[e] = original(e);
    for (std::uint32_t e = 0; e < RT_IPC_ENTRIES; ++e) out.entries[e] = entry_address[e];
    out.table = ctx->table;
    out.payload_bytes = static_cast<std::uint32_t>(payload.size());
    out.bounce_bytes = bounce_bytes;
    out.hooked = hooked_count;
    out.hook_site_count = 0;
    for (std::uint32_t e = 0; e < RT_IPC_ENTRIES; ++e) {
        if (!hooked[e]) continue;
        out.hook_sites[out.hook_site_count++] = hook_site[e];
    }
    out.fs_state = has_fs ? fs_state_address : 0;
    out.context_now = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(ctx));
    out.rvz_state = rvz ? rvz_state_address : 0;
    logf("Resident: %u bytes at 0x%08x, MEM1 arena top 0x%08x -> 0x%08x, gecko %s, %u IPC function(s) hooked\n",
         blob.size, place.code_base, arena1_hi, place.new_arena1_hi, options.gecko ? "on" : "off", hooked_count);
    if (options.veneers_at_arena_top) {
        logf("Resident: code in MEM2 with the data; %u veneer(s)%s at the MEM1 arena's top, 0x%08x (%u bytes of MEM1 "
             "instead of the code's %u)\n", veneers, out.restart_hooked ? " and OSRestart's" : "", veneer_room,
             out.veneer_bytes, blob.size);
    } else if (code_in_mem2) {
        logf("Resident: code in MEM2 with the data, the MEM1 arena kept whole; %u veneer(s) at 0x%08x\n", veneers,
             options.mem1_veneers);
    }
    if (place.new_arena2_hi != 0) {
        logf("Resident: data at MEM2's top, 0x%08x, MEM2 arena end 0x%08x -> 0x%08x\n",
             place.data_base, arena2_end, place.new_arena2_hi);
    }
    if (place.data_bytes != 0) {
        logf("Resident: %u bytes of data at 0x%08x (staged at 0x%08x), MEM2 arena start 0x%08x -> 0x%08x, original end 0x%08x\n",
             place.data_bytes, place.data_base, place.stage_base, arena2_lo, place.new_arena2_lo, arena2_end);
    }
    if (in_place_bytes != 0) {
        logf("Resident: %u bytes served from the game's own FST at 0x%08x, not copied\n", in_place_bytes, fst_address);
    }
    if (!payload.empty()) {
        logf("Resident: redirect table at 0x%08x, %u MEM + %u SD + %u DISC replacement(s) + %u entries, payload %u bytes, virtual window from word 0x%08x\n",
             ctx->table, static_cast<unsigned>(options.pieces.mem.size()),
             static_cast<unsigned>(options.pieces.sd.size()), static_cast<unsigned>(options.pieces.disc.size()),
             static_cast<unsigned>(options.pieces.entries.size()), static_cast<unsigned>(payload.size()),
             ctx->virtual_start_words);
    }
    if (has_sd) {
        logf("Resident: SD fd %d (%s), bounce buffers at 0x%08x, IOS_IoctlvAsync at 0x%08x\n", options.sdio_fd,
             options.sdio_sdhc ? "SDHC" : "SDSC", bounce_address, symbols.ioctlv_async);
    }
    if (has_usb) {
        logf("Resident: USB fd %d (d2x's /dev/usb2), bounce buffers at 0x%08x\n", options.usb_fd, bounce_address);
    }
    if (file_device) {
        logf("Resident: Riivolution's \"file\" device served from the card's root (cluster %u)%s\n",
             options.savegame.volume.root_cluster, open_at_second ? ", IOS_Open hooked at +4" : "");
    }
    if (rvz) {
        const std::string where = options.rvz.on_net        ? std::string("network share")
                                  : options.rvz.usb_fd >= 0 ? "USB drive (d2x fd " + std::to_string(options.rvz.usb_fd) + ")"
                                                            : std::string("card");
        logf("Resident: %s game, %u groups of %u KiB in %u piece(s) on the %s; buffers %u (as stored) + %u "
             "(%s) bytes, %s %u bytes, state at 0x%08x\n",
             rvz_table.encrypted ? "ISO/WBFS" : "RVZ", rvz_table.group_count, rvz_table.group_kib,
             static_cast<unsigned>(options.rvz.extents.size()), where.c_str(), rvz_buffers.stored, rvz_buffers.group,
             rvz_table.encrypted ? "decrypted" : "decoded", rvz_table.encrypted ? "AES tables" : "decoder",
             rvz_dctx_bytes, rvz_state_address);
    }
    if (has_fs && !options.savegame.enabled) {
        logf("Resident: card state %u bytes at 0x%08x, SD fd %d (%s)\n", static_cast<unsigned>(fs_state_bytes),
             fs_state_address, options.sdio_fd, options.sdio_sdhc ? "SDHC" : "SDSC");
    }
    if (options.dlc.enabled) {
        logf("Resident: DLC %u title(s) from %s, table %u bytes at 0x%08x, TMDs %u bytes at 0x%08x\n",
             static_cast<unsigned>(options.dlc.titles.size()),
             options.dlc.root.empty() ? "the card's root" : options.dlc.root.c_str(), dlc_table_bytes,
             dlc_table_address, dlc_tmd_bytes, dlc_tmd_address);
    }
    if (options.savegame.enabled) {
        logf("Resident: savegame %s served from folder cluster %u, state %u bytes at 0x%08x, SD fd %d (%s)%s\n",
             options.savegame.prefix.c_str(), options.savegame.volume.dir_cluster,
             static_cast<unsigned>(sizeof(rt_fs_state)), fs_state_address, options.sdio_fd,
             options.sdio_sdhc ? "SDHC" : "SDSC", options.savegame.clone ? ", NAND save cloned in first" : "");
    }
    error.clear();
    return true;
}

}  // namespace riftwii::wii

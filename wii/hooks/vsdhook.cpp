// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vsdhook.hpp"

#include <gccore.h>
#include <ogc/cache.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#include "log.hpp"
#include "plugins.hpp"
#include "riftwii/blobstate.hpp"
#include "riftwii/fat32.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/symsearch.hpp"
#include "riftwii/vsdbuild.hpp"
#include "riftwii/vsdparts.hpp"
#include "riftwii_vsd_bin.h"
#include "sdfile.hpp"
#include "textfile.hpp"
#include "umsdev.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {
namespace {

constexpr std::uint32_t kMem2ArenaEndField = 0x80003128;
constexpr unsigned kScratchRegister = 12;  // vsd_entry.S's jump back and the veneers
constexpr std::uint32_t kNop = 0x60000000;
constexpr std::uint32_t kMinSectors = 0x4000;  // 8 MiB: anything smaller is not a card image

// The read-ahead buffer's window (runtime/rtvsdra.h), a build setting:
// make -f Makefile.wii WII_DEFINES=-DRIFTWII_VSD_READAHEAD_KB=16. The
// bounce buffer (32 KiB on both devices for now, vsd_hook.h) holds
// bounce / window of them, at most RTVSD_RA_MAX_SLOTS. 4 KiB (eight at once) cost
// the fewest requests and bytes in Dolphin for Project M EX Remix,
// Project+ and REX: in their first 30 s, Project M EX Remix's 38,800 reads
// took 1,084 requests (11,970 with four 8 KiB windows, 11,249 with one of
// 32 KiB), Project+'s 7,245 took 1,054 (1,407 with 32 KiB), REX's 7,589
// took 1,135 (884 with 32 KiB, but twice the data). 8, 16 and 32 also
// work; 0 turns it off.
#ifndef RIFTWII_VSD_READAHEAD_KB
#define RIFTWII_VSD_READAHEAD_KB 4
#endif
constexpr std::uint32_t kReadAheadSectors = RIFTWII_VSD_READAHEAD_KB * 2u;
static_assert(kReadAheadSectors == 0 ||
                  (kReadAheadSectors >= RTVSD_RA_MIN_SECTORS && kReadAheadSectors <= RTVSD_RA_MAX_SECTORS &&
                   (kReadAheadSectors & (kReadAheadSectors - 1u)) == 0),
              "RIFTWII_VSD_READAHEAD_KB must be 0, 4, 8, 16 or 32");

std::uint32_t align_up(std::uint32_t v) { return (v + 31) & ~31u; }

const vsd_header& header() { return *reinterpret_cast<const vsd_header*>(riftwii_vsd_bin); }

void store_words(std::uint32_t address, const std::uint32_t* words, std::size_t count) {
    volatile std::uint32_t* p = reinterpret_cast<volatile std::uint32_t*>(address);
    for (std::size_t i = 0; i < count; ++i) p[i] = words[i];
}

void sync_code(std::uint32_t address, std::uint32_t bytes) {
    DCFlushRange(reinterpret_cast<void*>(address), bytes);
    ICInvalidateRange(reinterpret_cast<void*>(address), bytes);
}

bool is_plain_branch(std::uint32_t word, std::uint32_t at, std::uint32_t& target) {
    if ((word & 0xFC000003u) != 0x48000000u) return false;
    std::int32_t delta = static_cast<std::int32_t>(word & 0x03FFFFFCu);
    if (delta & 0x02000000) delta -= 0x04000000;
    target = at + static_cast<std::uint32_t>(delta);
    return true;
}

bool overlaps(const MemoryPatch& p, std::uint32_t start, std::uint32_t bytes) {
    if (!p.has_offset || p.value.empty()) return false;
    return p.offset < static_cast<std::uint64_t>(start) + bytes && p.offset + p.value.size() > start;
}

const char* entry_name(unsigned e) {
    static const char* const names[VSD_ENTRIES] = {"IOS_OpenAsync", "IOS_CloseAsync", "IOS_IoctlAsync",
                                                   "IOS_IoctlvAsync", "IOS_Open",      "IOS_Close",
                                                   "IOS_Ioctl",     "IOS_Ioctlv"};
    return e < VSD_ENTRIES ? names[e] : "?";
}

// Where an address of the blob's final code or state is written now.
std::uint32_t now(const VsdHook& h, std::uint32_t address) {
    if (address >= h.data_base && address < h.data_base + h.data_bytes) return address - h.data_base + h.stage_base;
    return address;
}

// The image's first data sector (cluster 2's), from its boot sector, for
// an image on the SD card: the read-ahead's windows line up with the
// image's clusters. 0 when it can't be read (they line up with sector 0).
std::uint32_t sd_image_data_first(const std::string& first_part) {
    FILE* f = std::fopen(first_part.c_str(), "rb");
    if (f == nullptr) return 0;
    const BlockReader reader = [f](std::uint64_t lba, std::uint32_t count, std::uint8_t* bytes) {
        return lba < 0x400000u && std::fseek(f, static_cast<long>(lba * RTVSD_SECTOR_BYTES), SEEK_SET) == 0 &&
               std::fread(bytes, RTVSD_SECTOR_BYTES, count, f) == count;
    };
    Fat32Volume volume;
    std::string why;
    std::uint64_t first = 0;
    if (Fat32Volume::mount(reader, volume, why)) {
        const Fat32Geometry& g = volume.geometry();
        first = g.volume_lba + std::uint64_t(g.data_start_sector) * g.blocks_per_sector();
    } else {
        logf("Virtual SD card: the image's layout is unknown (%s); read-ahead windows line up with sector 0\n",
             why.c_str());
    }
    std::fclose(f);
    return first <= 0xFFFFFFFFull ? static_cast<std::uint32_t>(first) : 0u;
}

// More pieces than this and the list goes to a file on the card (a paged
// card): 128 pieces are 1.5 KB of the game's memory, about what the index
// and its two page slots take. Project+ in a 4234-piece image with the
// GameCube adapter beside it went black in Brawl's MEM2 (50 KB of list).
constexpr std::size_t kPagedAbove = 128;

// `path`'s bytes are `bytes` already (an earlier launch wrote them): no
// write, so the card is not written at every start.
bool file_holds(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return false;
    std::vector<std::uint8_t> now(bytes.size() + 1);
    const std::size_t got = std::fread(now.data(), 1, now.size(), f);
    std::fclose(f);
    return got == bytes.size() && std::memcmp(now.data(), bytes.data(), bytes.size()) == 0;
}

// Writes the image's piece list beside it on the SD card and fills the
// index of its pages, read back raw (as the blob reads it) to be sure the
// card holds it. False with `why`: the list then stays in the game's
// memory, as before.
bool write_piece_list(VsdImage& image, std::string& why) {
    const std::string path = image.path + ".pieces";
    const std::vector<std::uint8_t> bytes = vsd_piece_list(image.extents);
    if (!file_holds(path, bytes)) {
        if (!WriteWholeFile(path, bytes.data(), bytes.size())) {
            why = "it could not be written to " + path;
            return false;
        }
        // The raw lookups below must see the new file, not what they cached.
        forget_sd_layout();
    }
    Fat32File file;
    if (!resolve_sd_file(path, file, why)) return false;
    if (file.entry.size != bytes.size()) {
        why = path + " has " + std::to_string(file.entry.size) + " bytes, not " + std::to_string(bytes.size());
        return false;
    }
    std::vector<std::uint8_t> back(bytes.size());
    if (!read_sd_file(file, 0, back.data(), back.size()) || back != bytes) {
        why = path + " did not read back as written";
        return false;
    }
    if (!vsd_piece_list_index(image.extents, file.fragments, image.pages, why)) return false;
    image.piece_list = path;
    return true;
}

}  // namespace

bool find_vsd_image(const std::string& name, VsdImage& out, std::string& why) {
    out = VsdImage{};
    std::uint64_t size = 0;
    std::vector<Fragment> pieces;
    std::vector<VsdPart> parts;
    struct stat st;
    const std::string sd_path = "sd:/riftwii/" + name;
    if (name.empty() || name.find('/') != std::string::npos) {
        why = "no image is named";
        return false;
    }
    // The image itself, else its parts .001, .002... (split for FAT32).
    const auto sd_part = [&](const std::string& path) {
        VsdPart part;
        if (!sd_file_pieces(path, part.size, part.fragments, why)) return false;
        parts.push_back(part);
        return true;
    };
    if (stat(sd_path.c_str(), &st) == 0 || stat(vsd_part_name(sd_path, 1).c_str(), &st) == 0) {
        out.path = sd_path;
        if (stat(sd_path.c_str(), &st) == 0) {
            if (!sd_part(sd_path)) return false;
        } else {
            for (unsigned n = 1; n <= kMaxVsdParts && stat(vsd_part_name(sd_path, n).c_str(), &st) == 0; ++n)
                if (!sd_part(vsd_part_name(sd_path, n))) return false;
        }
    } else {
        // On the USB drive, through d2x's device: open for a game on it.
        const ImageVolume* volume = nullptr;
        if (ums::Fd() < 0) {
            why = name + " is on the USB drive, which is read during a game only when the game is on the USB drive too";
            return false;
        }
        if (ums::SectorBytes() != RTVSD_SECTOR_BYTES) {
            why = "the USB drive does not have 512-byte sectors";
            return false;
        }
        const auto usb_part = [&](const std::string& path, std::string& error) {
            VolumeFile file;
            if (!volume->lookup(image_volume_path(path), file, error)) return false;
            if (file.entry.is_directory || !file.inline_bytes.empty()) {
                error = path + " is not an image file";
                return false;
            }
            parts.push_back(VsdPart{file.entry.size, file.fragments});
            return true;
        };
        std::string error;
        for (const std::string& root : ums::VolumeRoots(error)) {
            const std::string usb_path = root + "riftwii/" + name;
            if (!ums::Volume(volume, error, usb_path)) continue;
            if (!usb_part(usb_path, error)) {
                for (unsigned n = 1; n <= kMaxVsdParts; ++n) {
                    std::string missing;
                    if (!usb_part(vsd_part_name(usb_path, n), missing)) break;
                }
            }
            if (!parts.empty()) {
                out.path = usb_path;
                break;
            }
        }
        if (parts.empty()) {
            why = name + " is on neither the SD card nor the USB drive (" + error + ")";
            return false;
        }
        out.on_usb = true;
    }
    if (!join_vsd_parts(parts, pieces, size, why)) return false;
    if (parts.size() > 1) logf("Virtual SD card: %s is in %u parts\n", name.c_str(), static_cast<unsigned>(parts.size()));
    if (size % RTVSD_SECTOR_BYTES != 0 || size / RTVSD_SECTOR_BYTES < kMinSectors ||
        size / RTVSD_SECTOR_BYTES > 0xFFFFFFFFull) {
        why = "its size (" + std::to_string(size) + " bytes) is not a card's";
        return false;
    }
    std::uint64_t file_sector = 0;
    for (const Fragment& f : pieces) {
        if (f.sector + f.sector_count > 0xFFFFFFFFull) {
            why = "it lies beyond the drive's first 2 TiB";
            return false;
        }
        out.extents.push_back(rtvsd_extent{static_cast<std::uint32_t>(file_sector), static_cast<std::uint32_t>(f.sector),
                                           static_cast<std::uint32_t>(f.sector_count)});
        file_sector += f.sector_count;
    }
    if (out.extents.size() > RTVSD_MAX_EXTENTS) {
        // Name the file, the drive, the count and the limit, and the fix: a
        // tester saw only "11796 pieces" and could not tell what to do.
        const std::string drive = out.on_usb ? "USB drive" : "SD card";
        const std::string files = parts.size() > 1 ? name + " (all " + std::to_string(parts.size()) + " part files)" : name;
        why = files + " on the " + drive + " is scattered in " + std::to_string(out.extents.size()) +
              " pieces and RiftWii can follow at most " + std::to_string(RTVSD_MAX_EXTENTS) +
              "; copy the file(s) to a freshly formatted " + drive + ", or defragment it, then try again";
        return false;
    }
    out.sectors = static_cast<std::uint32_t>(size / RTVSD_SECTOR_BYTES);
    if (file_sector < out.sectors) {
        why = "its pieces on the drive are shorter than the file";
        return false;
    }
    out.readahead_sectors = kReadAheadSectors;
    out.readahead_anchor = 0;
    if (kReadAheadSectors != 0 && !out.on_usb) {
        out.readahead_anchor =
            sd_image_data_first(stat(out.path.c_str(), &st) == 0 ? out.path : vsd_part_name(out.path, 1));
    }
    // A scattered image's list goes to the card. On the USB drive it stays
    // in memory: the menu cannot make a new file there.
    if (out.extents.size() > kPagedAbove && !out.on_usb) {
        std::string list_why;
        if (write_piece_list(out, list_why)) {
            logf("Virtual SD card: its %u pieces are listed in %s (%u page(s)); the game keeps %u bytes of it\n",
                 static_cast<unsigned>(out.extents.size()), out.piece_list.c_str(),
                 static_cast<unsigned>(out.pages.size()),
                 static_cast<unsigned>(rtvsd_table_bytes(1, out.extents.size())));
        } else {
            out.pages.clear();
            logf("Virtual SD card: its %u pieces stay in the game's memory (%u bytes): the list file failed: %s\n",
                 static_cast<unsigned>(out.extents.size()),
                 static_cast<unsigned>(rtvsd_extent_bytes(out.extents.size())), list_why.c_str());
        }
    }
    out.enabled = true;
    return true;
}

bool plan_vsd_hook(const DolHeader& dol, const VsdImage& image, const VsdDevice& device, std::uint32_t arena1_hi,
                   std::uint32_t mem1_floor, std::uint32_t arena2_lo, std::uint32_t mem1_veneers,
                   const std::vector<MemoryPatch>& patches, VsdHook& out, std::string& why, bool after_runtime,
                   std::uint32_t runtime_stage, const std::uint32_t* known_functions, std::uint32_t mem2_floor) {
    out = VsdHook{};
    const vsd_header& h = header();
    if (riftwii_vsd_bin_size < sizeof(vsd_header) || h.magic != VSD_MAGIC || h.version != VSD_VERSION ||
        h.size > riftwii_vsd_bin_size || h.context_offset + VSD_CONTEXT_BYTES > h.size) {
        why = "the embedded virtual SD card blob is damaged";
        return false;
    }
    if (!image.enabled || device.fd < 0) {
        why = "no image or no device";
        return false;
    }

    // 1. The game's IPC functions.
    if (known_functions != nullptr) {
        for (unsigned e = 0; e < VSD_ENTRIES; ++e) out.functions[e] = known_functions[e];
    } else {
        std::vector<CodeRange> text;
        for (std::size_t i = 0; i < kDolTextSections; ++i) {
            const DolSection& s = dol.sections[i];
            if (s.used()) text.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
        }
        IpcSymbols symbols;
        IpcApi api;
        if (!find_ipc_symbols(text, symbols, why) || !find_ipc_api(text, symbols, api, why)) {
            why = "the game's IPC functions were not found: " + why;
            return false;
        }
        out.functions[VSD_OPEN_ASYNC] = api.async[kIpcOpen];
        out.functions[VSD_CLOSE_ASYNC] = api.async[kIpcClose];
        out.functions[VSD_IOCTL_ASYNC] = api.async[kIpcIoctlCmd];
        out.functions[VSD_IOCTLV_ASYNC] = api.async[kIpcIoctlvCmd];
        out.functions[VSD_OPEN] = api.sync[kIpcOpen];
        out.functions[VSD_CLOSE] = api.sync[kIpcClose];
        out.functions[VSD_IOCTL] = api.sync[kIpcIoctlCmd];
        out.functions[VSD_IOCTLV] = api.sync[kIpcIoctlvCmd];
    }
    if (out.functions[VSD_OPEN] == 0 && out.functions[VSD_OPEN_ASYNC] == 0) {
        why = "the game has no IOS_Open";
        return false;
    }
    if (out.functions[VSD_IOCTLV] == 0 && out.functions[VSD_IOCTLV_ASYNC] == 0) {
        why = "the game has no IOS_Ioctlv";
        return false;
    }
    logf("Virtual SD card: IPC open %08x/%08x close %08x/%08x ioctl %08x/%08x ioctlv %08x/%08x (async/sync)\n",
         out.functions[VSD_OPEN_ASYNC], out.functions[VSD_OPEN], out.functions[VSD_CLOSE_ASYNC],
         out.functions[VSD_CLOSE], out.functions[VSD_IOCTL_ASYNC], out.functions[VSD_IOCTL],
         out.functions[VSD_IOCTLV_ASYNC], out.functions[VSD_IOCTLV]);

    // 2. Memory: code and state at the top of the MEM2 arena, its end
    //    lowered (the code below the MEM1 arena's top instead when there
    //    is no veneer room), built in place, above this loader's own
    //    memory. Not at the bottom: the arena's start stays where it is,
    //    as Project M 3.6's codes read fixed addresses in Brawl's MEM2
    //    heaps (0x90e60f10, its sound loader) and crashed when they moved.
    out.code_bytes = align_up(h.size);
    // The bounce buffer after the extent table, sized for the device.
    const std::uint32_t bounce_bytes = vsd_bounce_bytes_for(device.backend);
    static_assert(VSD_BOUNCE_BYTES_USB % RTVSD_SECTOR_BYTES == 0 && VSD_BOUNCE_BYTES_SD % RTVSD_SECTOR_BYTES == 0 &&
                      VSD_BOUNCE_BYTES_USB >= RTVSD_SECTOR_BYTES && VSD_BOUNCE_BYTES_SD >= RTVSD_SECTOR_BYTES,
                  "the bounce buffer holds whole sectors, 32-aligned");
    // The read-ahead's windows live in the bounce buffer. A buffer smaller
    // than the largest window turns the read-ahead off for that window size
    // (below, with a boot.log line): shrinking VSD_BOUNCE_BYTES_SD that far
    // has to be a choice, so this stops the build until it is made here.
    static_assert(RTVSD_RA_MAX_SECTORS * RTVSD_SECTOR_BYTES <= VSD_BOUNCE_BYTES_SD &&
                      RTVSD_RA_MAX_SECTORS * RTVSD_SECTOR_BYTES <= VSD_BOUNCE_BYTES_USB,
                  "the largest read-ahead window must fit the bounce buffer (else read-ahead turns off)");
    const bool paged = !image.pages.empty();
    out.state_bytes = align_up(vsd_state_bytes(paged, image.extents.size(), bounce_bytes));
    out.code_in_mem2 = mem1_veneers != 0;
    out.veneers = mem1_veneers;
    out.data_bytes = out.state_bytes + (out.code_in_mem2 ? out.code_bytes : 0);
    std::uint32_t arena2_end = *reinterpret_cast<volatile std::uint32_t*>(kMem2ArenaEndField);
    std::uint32_t loader_top = reinterpret_cast<std::uint32_t>(SYS_GetArena2Hi());
    std::uint32_t plugin_lo = 0, plugin_hi = 0;
    const bool has_plugin = plugin::ArenaRange(plugin_lo, plugin_hi);
    // Live loader MEM2 heap end plus headroom, used when staging drops below
    // an active plugin arena (wiinet).
    const std::uint32_t loader_live_hi = reinterpret_cast<std::uint32_t>(SYS_GetArena2Lo()) + 0x40000u;
    if (has_plugin) {
        arena2_end = avoid_plugin_arena(arena2_end, out.data_bytes, plugin_lo, plugin_hi);
        loader_top = arena2_end <= plugin_lo ? loader_live_hi : std::max(loader_top, plugin_hi);
    }
    BlobStatePlacement top;
    const bool top_fits = plan_blob_state(arena2_lo, arena2_end, out.data_bytes,
                                          std::max(loader_top, mem2_floor), top);
    out.data_base = top.base;
    if (out.code_in_mem2) {
        out.code_base = out.data_base;
        out.state_base = out.data_base + out.code_bytes;
        out.new_arena1_hi = arena1_hi;
    } else {
        out.code_base = (arena1_hi - out.code_bytes) & ~31u;
        out.state_base = out.data_base;
        out.new_arena1_hi = out.code_base;
        if (arena1_hi < out.code_bytes || out.code_base < mem1_floor) {
            why = "no room below the MEM1 arena's top";
            return false;
        }
    }
    out.new_arena2_lo = arena2_lo;
    out.new_arena2_hi = out.data_base;
    out.stage_base = out.data_base;
    if (after_runtime) {
        // Above the runtime's data, over this loader's memory: built below
        // the runtime's stage, copied down after the runtime's data.
        out.data_base = align_up(arena2_lo);
        if (out.code_in_mem2) {
            out.code_base = out.data_base;
            out.state_base = out.data_base + out.code_bytes;
        } else {
            out.state_base = out.data_base;
        }
        out.new_arena2_lo = out.data_base + out.data_bytes;
        out.new_arena2_hi = 0;
        std::uint32_t stage_ceiling = runtime_stage;
        std::uint32_t stage_floor = reinterpret_cast<std::uint32_t>(SYS_GetArena2Hi());
        if (has_plugin) {
            stage_ceiling = avoid_plugin_arena(stage_ceiling, out.data_bytes, plugin_lo, plugin_hi);
            stage_floor = stage_ceiling <= plugin_lo ? loader_live_hi : std::max(stage_floor, plugin_hi);
        }
        out.stage_base = (stage_ceiling - out.data_bytes) & ~31u;
        if (stage_ceiling < out.data_bytes || out.stage_base < stage_floor || out.stage_base < out.new_arena2_lo) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "no room above the runtime's data (0x%08x, its stage at 0x%08x, this "
                          "loader's memory ends at 0x%08x)", arena2_lo, runtime_stage, stage_floor);
            why = buf;
            return false;
        }
    } else if (!top_fits) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "no room in the MEM2 arena (0x%08x-0x%08x, this loader's memory ends at 0x%08x)",
                      arena2_lo, arena2_end, loader_top);
        why = buf;
        return false;
    }
    for (const MemoryPatch& p : patches) {
        bool hit = overlaps(p, out.data_base, out.data_bytes) || overlaps(p, out.code_base, out.code_bytes);
        for (std::uint32_t f : out.functions) hit = hit || (f != 0 && overlaps(p, f, 4));
        if (hit) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "a pack's memory patch at 0x%08x uses the memory it needs",
                          static_cast<unsigned>(p.offset));
            why = buf;
            return false;
        }
    }

    // 3. The blob, its context and its state, built where they are staged.
    const std::uint32_t code_now = now(out, out.code_base);
    std::memset(reinterpret_cast<void*>(code_now), 0, out.code_bytes);
    std::memcpy(reinterpret_cast<void*>(code_now), riftwii_vsd_bin, h.size);
    vsd_context* ctx = reinterpret_cast<vsd_context*>(code_now + h.context_offset);
    if (ctx->magic != VSD_CONTEXT_MAGIC) {
        why = "the blob's context is not where its header says";
        return false;
    }
    ctx->state = out.state_base;
    vsd_state* st = reinterpret_cast<vsd_state*>(now(out, out.state_base));
    std::memset(st, 0, out.state_bytes);
    st->magic = VSD_STATE_MAGIC;
    st->complete = out.code_base + h.complete;
    for (unsigned e = 0; e < VSD_ENTRIES; ++e) {
        st->original[e] = out.functions[e] != 0 ? out.code_base + h.replay[e] : 0;
    }
    st->backend = device.backend;
    st->fd = device.fd;
    st->sdhc = device.sdhc ? 1 : 0;
    st->rca = device.rca;
    st->bounce = out.state_base + vsd_bounce_offset(paged, image.extents.size());
    st->bounce_sectors = bounce_bytes / RTVSD_SECTOR_BYTES;
    st->card.sectors = image.sectors;
    st->card.extent_count = static_cast<std::uint32_t>(image.extents.size());
    if (paged) {
        // The pieces themselves are checked here, on a card with the whole
        // table (the blob checks only the index): the list file holds them.
        std::vector<std::uint32_t> whole((sizeof(rtvsd_card) + rtvsd_extent_bytes(image.extents.size())) / 4 + 1);
        rtvsd_card* check = reinterpret_cast<rtvsd_card*>(whole.data());
        check->sectors = image.sectors;
        check->extent_count = st->card.extent_count;
        for (std::size_t i = 0; i < image.extents.size(); ++i) rtvsd_extents(check)[i] = image.extents[i];
        if (rtvsd_reset(check) != 0 || image.pages.size() != rtvsd_page_count(image.extents.size())) {
            why = "the image's pieces do not cover it";
            return false;
        }
        st->card.paged = 1;
        for (std::size_t i = 0; i < image.pages.size(); ++i) rtvsd_pages(&st->card)[i] = image.pages[i];
    } else {
        for (std::size_t i = 0; i < image.extents.size(); ++i) rtvsd_extents(&st->card)[i] = image.extents[i];
    }
    if (rtvsd_reset(&st->card) != 0) {
        why = paged ? "the index of the image's piece list is out of order" : "the image's pieces do not cover it";
        return false;
    }
    vsd_card_registers(st->card.sectors, st->card.sdhc != 0, st->card.cid, st->card.csd);
    const std::uint32_t window_bytes = image.readahead_sectors * RTVSD_SECTOR_BYTES;
    if (image.readahead_sectors != 0 && window_bytes > bounce_bytes) {
        logf("Virtual SD card: read-ahead off; its %u KiB window does not fit the %u KiB bounce buffer\n",
             window_bytes / 1024, bounce_bytes / 1024);
    } else if (image.readahead_sectors != 0) {
        // In the bounce buffer: no MEM2 of its own. Project+ leaves Brawl
        // only a few KB to spare (a separate 32 KiB buffer stopped it
        // making its menu heap in Dolphin, a black screen).
        st->ra.buffer = st->bounce;
        // As many windows as fit: 32 KiB holds one cluster, or several
        // smaller windows when the game goes back and forth between
        // clusters (Project M EX Remix's start-up).
        st->ra.window = image.readahead_sectors;
        st->ra.slots = bounce_bytes / window_bytes;
        if (st->ra.slots > RTVSD_RA_MAX_SLOTS) st->ra.slots = RTVSD_RA_MAX_SLOTS;
        st->ra.anchor = image.readahead_anchor;
        logf("Virtual SD card: read-ahead on: %u window(s) of %u KiB lined up with image sector %u, cut at the "
             "edges of the image's %u piece(s), in the bounce buffer (0x%08x)\n",
             st->ra.slots, image.readahead_sectors / 2, st->ra.anchor, st->card.extent_count, st->ra.buffer);
    } else {
        logf("Virtual SD card: read-ahead off; the game's reads go straight to the card\n");
    }
    DCFlushRange(reinterpret_cast<void*>(out.stage_base), out.data_bytes);
    out.active = true;
    logf("Virtual SD card: %s, %u MiB as an %s card in %u piece(s); blob %u bytes at 0x%08x, state %u bytes at "
         "0x%08x (%u KiB of it the bounce buffer)%s\n",
         image.path.c_str(), image.sectors / 2048, st->card.sdhc ? "SDHC" : "SD", st->card.extent_count, h.size,
         out.code_base, out.state_bytes, out.state_base, bounce_bytes / 1024,
         after_runtime      ? " (above the runtime's MEM2 data)"
         : out.code_in_mem2 ? " (both in MEM2, built at the arena's top)"
                            : "");
    return true;
}

std::uint32_t link_vsd_with_runtime(const VsdHook& hook, std::uint32_t runtime_busy) {
    vsd_state* st = reinterpret_cast<vsd_state*>(now(hook, hook.state_base));
    st->peer_busy = runtime_busy;
    st->writing = 0;
    const std::uint32_t line = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&st->peer_busy)) & ~31u;
    DCFlushRange(reinterpret_cast<void*>(line), 64);
    return hook.state_base + static_cast<std::uint32_t>(offsetof(vsd_state, writing));
}

bool install_vsd_hook(VsdHook& hook, std::string& why) {
    if (!hook.active) return false;
    const vsd_header& h = header();
    // The replays: the displaced first instruction and the jump back, or,
    // where another hook's branch already sits, a jump to that hook.
    for (unsigned e = 0; e < VSD_ENTRIES; ++e) {
        const std::uint32_t f = hook.functions[e];
        if (f == 0) continue;
        const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(f);
        std::uint32_t target = 0;
        std::string reason;
        if (is_plain_branch(first, f, target)) {
            const auto jump = encode_absolute_jump(kScratchRegister, target);
            store_words(now(hook, hook.code_base + h.replay[e]), jump.data(), 4);
            continue;
        }
        if (!displaceable(first, kScratchRegister, reason)) {
            logf("Virtual SD card: %s's first instruction (0x%08x) cannot be moved (%s); not hooked\n", entry_name(e),
                 first, reason.c_str());
            hook.functions[e] = 0;
            continue;
        }
        const std::uint32_t replay[4] = {first, kNop, kNop, kNop};
        store_words(now(hook, hook.code_base + h.replay[e]), replay, 4);
        const auto resume = encode_absolute_jump(kScratchRegister, f + 4);
        store_words(now(hook, hook.code_base + h.resume[e]), resume.data(), 4);
    }
    // A function left unhooked has no original to call through either.
    vsd_state* st = reinterpret_cast<vsd_state*>(now(hook, hook.state_base));
    for (unsigned e = 0; e < VSD_ENTRIES; ++e) {
        if (hook.functions[e] == 0) st->original[e] = 0;
    }
    if ((hook.functions[VSD_OPEN] == 0 && hook.functions[VSD_OPEN_ASYNC] == 0) ||
        (hook.functions[VSD_IOCTLV] == 0 && hook.functions[VSD_IOCTLV_ASYNC] == 0)) {
        why = "IOS_Open or IOS_Ioctlv could not be hooked";
        hook.active = false;
        return false;
    }
    DCFlushRange(reinterpret_cast<void*>(hook.stage_base), hook.data_bytes);
    if (!hook.code_in_mem2) sync_code(hook.code_base, hook.code_bytes);
    // The game's functions to the trampolines, through a veneer each when
    // the code is in MEM2 (out of a branch's reach).
    unsigned hooked = 0, veneer = 0;
    for (unsigned e = 0; e < VSD_ENTRIES; ++e) {
        const std::uint32_t f = hook.functions[e];
        if (f == 0) continue;
        std::uint32_t target = hook.code_base + h.hook[e];
        if (hook.code_in_mem2) {
            const std::uint32_t at = hook.veneers + veneer++ * 16;
            const auto jump = encode_absolute_jump(kScratchRegister, target);
            store_words(at, jump.data(), 4);
            sync_code(at, 16);
            target = at;
        }
        std::uint32_t branch = 0;
        if (!encode_branch(f, target, branch)) {
            logf("Virtual SD card: %s is out of a branch's reach; not hooked\n", entry_name(e));
            continue;
        }
        store_words(f, &branch, 1);
        sync_code(f & ~31u, 32);
        ++hooked;
    }
    if (hooked == 0) {
        why = "nothing could be hooked";
        hook.active = false;
        return false;
    }
    logf("Virtual SD card: hooked %u function(s)%s\n", hooked,
         hook.code_in_mem2 ? ", through veneers in the code handler's list room" : "");
    return true;
}

void place_vsd_hook(const VsdHook& hook) {
    if (!hook.active) return;
    if (hook.data_base != hook.stage_base)
        std::memmove(reinterpret_cast<void*>(hook.data_base), reinterpret_cast<const void*>(hook.stage_base),
                     hook.data_bytes);
    DCFlushRange(reinterpret_cast<void*>(hook.data_base), hook.data_bytes);
    ICInvalidateRange(reinterpret_cast<void*>(hook.data_base), hook.data_bytes);
}

}  // namespace riftwii::wii

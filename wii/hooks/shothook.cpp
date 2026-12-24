// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "shothook.hpp"

#include <gccore.h>
#include <ogc/cache.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "log.hpp"
#include "padhook.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/padplace.hpp"
#include "riftwii/symsearch.hpp"
#include "shot_hook.h"
#include "stash.hpp"
#include "tvshape.hpp"

namespace riftwii::wii {
namespace {

static_assert(offsetof(rt_shot_state, io) % 32 == 0 && offsetof(rt_shot_state, header) % 32 == 0,
              "Screenshot DMA buffers must start on separate cache lines");

constexpr std::uint32_t kMem2ArenaEndField = 0x80003128;
// The Wii's bus clock; the time base runs at a quarter of it. A constant, as
// in wpadhook.cpp: boot.cpp writes it to 0x800000F8 only at the handover,
// after this is planned, so a launch from the RiftWii channel read 0 there.
constexpr std::uint32_t kBusClock = 0x0E7BE2C0;
constexpr unsigned kScratchRegister = 12;             // shot_entry.S's jump back
constexpr std::uint32_t kNop = 0x60000000;

std::uint32_t align_up(std::uint32_t v) { return (v + 31) & ~31u; }

stash::LaunchBlob blob() { return stash::GetLaunchBlob("shot.bin"); }
// Fetched once by each step: a later look can fail (stash::GetLaunchBlob).
const rt_shot_header& header_of(const stash::LaunchBlob& packed) {
    return *reinterpret_cast<const rt_shot_header*>(packed.data);
}

void store_words(std::uint32_t address, const std::uint32_t* words, std::size_t count) {
    volatile std::uint32_t* p = reinterpret_cast<volatile std::uint32_t*>(address);
    for (std::size_t i = 0; i < count; ++i) p[i] = words[i];
}

void sync_code(std::uint32_t address, std::uint32_t bytes) {
    DCFlushRange(reinterpret_cast<void*>(address), bytes);
    ICInvalidateRange(reinterpret_cast<void*>(address), bytes);
}

bool overlaps(const MemoryPatch& p, std::uint32_t start, std::uint32_t bytes) {
    if (!p.has_offset || p.value.empty()) return false;
    return p.offset < static_cast<std::uint64_t>(start) + bytes && p.offset + p.value.size() > start;
}

// A plain `b` (not bl, not absolute): another blob's hook.
bool is_plain_branch(std::uint32_t word, std::uint32_t at, std::uint32_t& target) {
    if ((word & 0xFC000003u) != 0x48000000u) return false;
    std::int32_t delta = static_cast<std::int32_t>(word & 0x03FFFFFCu);
    if (delta & 0x02000000) delta -= 0x04000000;
    target = at + static_cast<std::uint32_t>(delta);
    return true;
}

}  // namespace

bool plan_shot_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor,
                    std::uint32_t arena2_lo, const ShotIpc& known, std::uint32_t pad_read, bool pad_read_in_patch, bool demo,
                    bool direct,
                    const std::vector<MemoryPatch>& patches, ShotHook& out, std::string& why,
                    const BlobHookPlacement& placement) {
    out = ShotHook{};
    out.demo = demo;
    const stash::LaunchBlob packed = blob();
    const std::uint32_t blob_bytes = packed.size;
    if (blob_bytes < sizeof(rt_shot_header)) {
        why = stash::kNoLaunchBlob;
        return false;
    }
    const rt_shot_header& h = header_of(packed);
    if (h.magic != RT_SHOT_MAGIC || h.version != RT_SHOT_VERSION ||
        h.size > blob_bytes || h.context_offset + RT_SHOT_CONTEXT_BYTES > h.size) {
        why = "the embedded screenshot blob is damaged";
        return false;
    }

    // 1. The game's IOS calls: the NAND ones the blob makes, and the
    //    IOS_IoctlvAsync its Bluetooth reads go through.
    std::vector<CodeRange> text;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (s.used()) text.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    ShotIpc ipc = known;
    if (!ipc.open_async || !ipc.close_async || !ipc.write_async || !ipc.ioctl_async || !ipc.ioctlv_async) {
        IpcSymbols symbols;
        IpcApi api;
        std::string error;
        if (!find_ipc_symbols(text, symbols, error)) {
            why = "the game's IOS calls were not found: " + error;
            return false;
        }
        if (!find_ipc_api(text, symbols, api, error)) {
            why = "the game's IOS calls were not found: " + error;
            return false;
        }
        if (!ipc.open_async) ipc.open_async = api.async[kIpcOpen];
        if (!ipc.close_async) ipc.close_async = api.async[kIpcClose];
        if (!ipc.write_async) ipc.write_async = api.async[kIpcWrite];
        if (!ipc.ioctl_async) ipc.ioctl_async = api.async[kIpcIoctlCmd] ? api.async[kIpcIoctlCmd] : symbols.ioctl_async;
        if (!ipc.ioctlv_async) ipc.ioctlv_async = api.async[kIpcIoctlvCmd] ? api.async[kIpcIoctlvCmd] : symbols.ioctlv_async;
    }
    if (!ipc.open_async || !ipc.close_async || !ipc.write_async || !ipc.ioctl_async) {
        why = "the game has no asynchronous IOS open, close, write or ioctl to save with";
        return false;
    }
    out.ioctlv = ipc.ioctlv_async;
    if (pad_read == 0) {
        PadSymbols pad;
        bool from_patch = false;
        std::string error;
        PatchedCode patched;
        read_patched_code(patches, patched);
        if (find_pad_symbols_with_patches(text, patched.ranges(), pad, from_patch, error)) {
            pad_read = pad.read;
            pad_read_in_patch = from_patch;
        }
    }
    out.pad_read = pad_read;
    out.pad_read_in_patch = pad_read != 0 && pad_read_in_patch;
    if (out.ioctlv == 0 && out.pad_read == 0) {
        why = "neither the game's IOS_IoctlvAsync nor a PADRead was found";
        return false;
    }

    // 2. Memory: code below MEM1's top and state at MEM2's bottom.
    //    A state floor moves only state to MEM2's top; a low-memory
    //    veneer moves code there too for games that clear MEM1's top.
    out.code_bytes = align_up(h.size);
    const std::uint32_t state_bytes = align_up(sizeof(rt_shot_state));
    out.state_bytes = state_bytes + (direct ? 0u : align_up(RTSHOT_FRAME_BYTES));
    const std::uint32_t read_arena2_end = *reinterpret_cast<volatile std::uint32_t*>(kMem2ArenaEndField);
    const std::uint32_t arena2_end = placement.arena2_hi != 0
                                        ? std::min(read_arena2_end, placement.arena2_hi) : read_arena2_end;
    BlobStatePlacement state;
    if (placement.mem1_veneer != 0) {
        const std::uint32_t loader_top = std::max(placement.loader_mem2_hi, placement.state_top_floor);
        Mem2TopBlobLayout placed;
        if (!lay_out_mem2_top_blob(arena2_lo, arena2_end, loader_top, out.code_bytes, out.state_bytes, placed, why))
            return false;
        out.code_base = placed.code_base;
        out.state_base = placed.state_base;
        out.veneer = placement.mem1_veneer;
        out.new_arena2_hi = placed.new_arena2_hi;
    } else {
        out.code_base = (arena1_hi - out.code_bytes) & ~31u;
        const bool state_fits = plan_blob_state(arena2_lo, arena2_end, out.state_bytes,
                                                 placement.state_top_floor, state);
        out.state_base = state.base;
        out.new_arena2_hi = state.new_arena2_hi;
        if (arena1_hi < out.code_bytes || out.code_base < mem1_floor || !state_fits) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "no room (MEM1 arena top 0x%08x, floor 0x%08x; MEM2 arena 0x%08x-0x%08x)",
                          arena1_hi, mem1_floor, arena2_lo, arena2_end);
            why = buf;
            return false;
        }
    }
    for (const MemoryPatch& p : patches) {
        if (overlaps(p, out.code_base, out.code_bytes) || overlaps(p, out.state_base, out.state_bytes) ||
            (out.veneer != 0 && overlaps(p, out.veneer, 2 * 16))) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "a pack's memory patch at 0x%08x uses the memory it needs",
                          static_cast<unsigned>(p.offset));
            why = buf;
            return false;
        }
    }
    out.new_arena1_hi = placement.mem1_veneer != 0 ? arena1_hi : out.code_base;
    out.new_arena2_lo = placement.mem1_veneer != 0 ? arena2_lo : state.new_arena2_lo;

    // 3. The blob and its context; the hooks come last. The state is
    //    zeroed by the blob itself at its first call: MEM2's bottom is
    //    still this loader's until the jump.
    std::memset(reinterpret_cast<void*>(out.code_base), 0, out.code_bytes);
    std::memcpy(reinterpret_cast<void*>(out.code_base), packed.data, h.size);
    rt_shot_context* ctx = reinterpret_cast<rt_shot_context*>(out.code_base + h.context_offset);
    if (ctx->magic != RT_SHOT_CONTEXT_MAGIC) {
        why = "the screenshot blob's context is not where its header says";
        return false;
    }
    ctx->state = out.state_base;
    ctx->frame = direct ? 0u : out.state_base + state_bytes;
    ctx->open_async = ipc.open_async;
    ctx->close_async = ipc.close_async;
    ctx->write_async = ipc.write_async;
    ctx->ioctl_async = ipc.ioctl_async;
    ctx->complete_bt = out.code_base + h.complete_bt;
    ctx->complete_nand = out.code_base + h.complete_nand;
    out.take_entry = out.code_base + h.take;
    // As the TV shows it, not as the game draws it: a Wii U set to 16:9
    // stretches a 4:3 game's picture across the screen, unless the launch
    // set it to 4:3 (tvshape.hpp).
    const bool wide = TvShowsWide();
    ctx->flags = (demo ? RT_SHOT_FLAG_DEMO : 0u) | (direct ? RT_SHOT_FLAG_DIRECT : 0u) |
                 (wide ? RT_SHOT_FLAG_WIDE : 0u);
    ctx->ticks_per_second = kBusClock / 4u;
    ctx->number = 1;
    out.active = true;
    logf("Screenshots: blob %u bytes at 0x%08x, state%s %u bytes at 0x%08x; IOS_IoctlvAsync 0x%08x, "
         "PADRead 0x%08x%s; pictures saved %s%s\n",
         h.size, out.code_base, direct ? " (direct: no frame copy)" : " and frame", out.state_bytes, out.state_base,
         out.ioctlv, out.pad_read, demo ? " (demo)" : "", wide ? "at 16:9, as the TV shows it" : "at 4:3",
         placement.mem1_veneer != 0 ? "; in MEM2, through veneers" : "");
    return true;
}

bool install_shot_hook(ShotHook& hook, CodeLedger& ledger, std::string& why) {
    if (!hook.active) return false;
    const stash::LaunchBlob packed = blob();
    if (packed.size < sizeof(rt_shot_header)) {
        why = stash::kNoLaunchBlob;
        hook.active = false;
        return false;
    }
    const rt_shot_header& h = header_of(packed);
    struct Site {
        std::uint32_t function, hook, replay, resume;
        const char* name;
        std::uint32_t chained_word;  // the replay's branch to the hook already there, 0: none
        std::uint8_t chained_words;  // 1 for a relative branch, 4 for an absolute jump in MEM2
    } sites[2] = {{hook.ioctlv, h.hook_ioctlv, h.replay_ioctlv, h.continue_ioctlv, "IOS_IoctlvAsync", 0, 1},
                  {hook.pad_read, h.hook_pad, h.replay_pad, h.continue_pad, "PADRead", 0, 1}};
    // Checked now, after the packs' patches, the cheats and the adapter.
    unsigned ready = 0;
    for (Site& s : sites) {
        if (s.function == 0) continue;
        const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
        std::uint32_t replay[4] = {first, kNop, kNop, kNop};
        std::uint32_t target = 0;
        std::string reason;
        if (is_plain_branch(first, s.function, target)) {
            // Another hook already: the replay takes the same branch (or a
            // 4-word absolute jump when this blob is in MEM2 and the target
            // is in MEM1).
            if (encode_branch(hook.code_base + s.replay, target, replay[0])) {
                s.chained_word = replay[0];
                s.chained_words = 1;
            } else if (hook.veneer != 0) {
                const auto jump = encode_absolute_jump(kScratchRegister, target);
                for (int i = 0; i < 4; ++i) replay[i] = jump[i];
                s.chained_word = replay[0];
                s.chained_words = 4;
            } else {
                logf("Screenshots: %s's hook at 0x%08x is out of reach; not watched\n", s.name, target);
                s.function = 0;
                continue;
            }
            logf("Screenshots: %s already hooked (to 0x%08x); chained\n", s.name, target);
        } else if (!displaceable(first, kScratchRegister, reason)) {
            logf("Screenshots: %s's first instruction (0x%08x) cannot be moved (%s); not watched\n", s.name, first,
                 reason.c_str());
            s.function = 0;
            continue;
        }
        store_words(hook.code_base + s.replay, replay, 4);
        const auto resume = encode_absolute_jump(kScratchRegister, s.function + 4);
        store_words(hook.code_base + s.resume, resume.data(), 4);
        ++ready;
    }
    if (ready == 0) {
        why = "nothing could be hooked";
        hook.active = false;
        return false;
    }
    sync_code(hook.code_base, hook.code_bytes);
    unsigned hooked = 0;
    unsigned veneers = 0;
    for (const Site& s : sites) {
        if (s.function == 0) continue;
        std::uint32_t target = hook.code_base + s.hook;
        if (hook.veneer != 0) {
            // MEM2 is out of a branch's reach: an absolute jump in low MEM1.
            const std::uint32_t at = hook.veneer + veneers++ * 16;
            const auto jump = encode_absolute_jump(kScratchRegister, target);
            store_words(at, jump.data(), 4);
            sync_code(at, 16);
            target = at;
        }
        std::uint32_t branch = 0;
        if (!encode_branch(s.function, target, branch)) {
            logf("Screenshots: %s is out of a branch's reach\n", s.name);
            continue;
        }
        // Into the ledger of RiftWii's writes; chained over another hook (the
        // adapter's on PADRead), with the replay that now carries it on.
        const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
        const bool chained = s.chained_word != 0;
        if (ledger.add_hook(CodeOwner::Screenshots, s.function, first, branch, chained ? hook.code_base + s.replay : 0,
                            s.chained_word, s.chained_words) < 0) {
            logf("Screenshots: %s not hooked: no room to record it\n", s.name);
            continue;
        }
        store_words(s.function, &branch, 1);
        sync_code(s.function & ~31u, 32);
        ++hooked;
    }
    if (hooked == 0) {
        why = "no branch could reach the blob";
        hook.active = false;
        return false;
    }
    logf("Screenshots: hooked%s%s\n", sites[0].function ? " IOS_IoctlvAsync (Wii Remote: hold 1, press HOME)" : "",
         sites[1].function ? " PADRead (GameCube: hold L and R, press Down)" : "");
    return true;
}

}  // namespace riftwii::wii

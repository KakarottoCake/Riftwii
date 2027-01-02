// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "faulthook.hpp"
#include "wiinethook.hpp"

#include <gccore.h>

#include <cstdio>
#include <cstring>

#include "fault_hook.h"
#include "hookmemory.hpp"
#include "log.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/symsearch.hpp"
#include "riftwii_fault_bin.h"

namespace riftwii::wii {
namespace {

static_assert(offsetof(rt_fault_state, io) % 32 == 0 && offsetof(rt_fault_state, stack) % 32 == 0,
              "Crash DMA buffers and the private stack must stay aligned");

constexpr std::uint32_t kMem2ArenaEndField = 0x80003128;
// The Wii's bus clock; the time base runs at a quarter of it. A constant, as
// in wpadhook.cpp: boot.cpp writes it to 0x800000F8 only at the handover,
// after this is planned, so a launch from the RiftWii channel read 0 there.
constexpr std::uint32_t kBusClock = 0x0E7BE2C0;
constexpr unsigned kScratchRegister = 12;             // fault_entry.S's jump back
constexpr std::uint32_t kNop = 0x60000000;

const rt_fault_header& header() { return *reinterpret_cast<const rt_fault_header*>(riftwii_fault_bin); }

struct Site {
    std::uint32_t& function;
    std::uint32_t hook, replay, resume;
    const char* name;
    std::uint32_t chained_word = 0;   // the replay's branch to the hook already there, 0: none
    std::uint8_t chained_words = 1;   // 1 for a relative branch, 4 for an absolute jump in MEM2
};

// What the hook takes the place of, moved into the blob. No function left
// (0) where that can't be done.
void fill_replay(const FaultHook& hook, Site& s) {
    if (s.function == 0) return;
    const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
    std::uint32_t replay[4] = {first, kNop, kNop, kNop};
    std::uint32_t target = 0;
    std::string reason;
    if (is_plain_branch(first, s.function, target)) {
        if (!chain_hook(hook.code_base + s.replay, target, hook.veneer != 0, replay,
                        s.chained_word, s.chained_words)) {
            logf("Game crashes: %s's hook at 0x%08x is out of reach; not hooked\n", s.name, target);
            s.function = 0;
            return;
        }
    } else if (!displaceable(first, kScratchRegister, reason)) {
        logf("Game crashes: %s's first instruction (0x%08x) cannot be moved (%s); not hooked\n", s.name, first,
             reason.c_str());
        s.function = 0;
        return;
    }
    store_words(hook.code_base + s.replay, replay, 4);
    const auto resume = encode_absolute_jump(kScratchRegister, s.function + 4);
    store_words(hook.code_base + s.resume, resume.data(), 4);
}

// The branch into the blob, once its code is written. `veneers` counts the
// jumps in low MEM1 taken so far.
bool place_branch(const FaultHook& hook, Site& s, unsigned& veneers, CodeLedger& ledger) {
    if (s.function == 0) return false;
    std::uint32_t target = hook.code_base + s.hook;
    if (hook.veneer != 0) {
        // MEM2 is out of a branch's reach: an absolute jump in low MEM1.
        const std::uint32_t at = hook.veneer + veneers++ * 16;
        const auto jump = encode_absolute_jump(kScratchRegister, target);
        store_words(at, jump.data(), 4);
        sync_hook_code(at, 16);
        target = at;
    }
    std::uint32_t branch = 0;
    if (!encode_branch(s.function, target, branch)) {
        logf("Game crashes: %s is out of a branch's reach; not hooked\n", s.name);
        s.function = 0;
        return false;
    }
    // Into the ledger of RiftWii's writes; chained over another hook,
    // with the replay that now carries it on.
    const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
    const bool chained = s.chained_word != 0;
    if (ledger.add_hook(CodeOwner::Crashes, s.function, first, branch, chained ? hook.code_base + s.replay : 0,
                        s.chained_word, s.chained_words) < 0) {
        logf("Game crashes: %s not hooked: no room to record it\n", s.name);
        s.function = 0;
        return false;
    }
    store_words(s.function, &branch, 1);
    sync_hook_code(s.function & ~31u, 32);
    return true;
}

}  // namespace

bool plan_fault_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor, std::uint32_t arena2_lo,
                     bool answer_bca, const std::vector<MemoryPatch>& patches, FaultHook& out, std::string& why,
                     bool record_crashes, const BlobHookPlacement& placement, bool watch_freezes) {
    out = FaultHook{};
    const rt_fault_header& h = header();
    if (riftwii_fault_bin_size < sizeof(rt_fault_header) || h.magic != RT_FAULT_MAGIC ||
        h.version != RT_FAULT_VERSION || h.size + sizeof(rt_fault_tail) > riftwii_fault_bin_size ||
        h.context_offset + RT_FAULT_CONTEXT_BYTES > h.size) {
        why = "the embedded crash blob is damaged";
        return false;
    }

    // 1. The functions: from the game as loaded. Either one is enough.
    const auto text = loaded_ranges(dol, DolRanges::Text);
    const auto all = loaded_ranges(dol, DolRanges::All);
    std::string crash_why, bca_why;
    if (!record_crashes) {
        out.function = 0;  // the BCA read only
    } else if (!find_unhandled_exception(text, all, out.function, crash_why)) {
        out.function = 0;
        logf("Game crashes: not recorded: %s\n", crash_why.c_str());
    }
    if (answer_bca) {
        IpcSymbols symbols;
        if (find_ipc_symbols(text, symbols, bca_why)) out.ioctl = symbols.ioctl_async;
        else logf("BCA: not answered: the game's IOS_IoctlAsync was not found: %s\n", bca_why.c_str());
    }
    if (out.function == 0 && out.ioctl == 0) {
        why = "nothing to hook";
        return false;
    }

    // 2. Memory: code below MEM1's top and state at MEM2's bottom.
    //    A state floor moves only state to MEM2's top. With a low-memory
    //    veneer, code goes there too and the arena start stays unchanged:
    //    Project M's codes read fixed addresses in Brawl's MEM2 heaps.
    // Its branch must reach the blob, so the freeze watch is for MEM1 only.
    out.watches_freezes = watch_freezes && out.function != 0 && placement.mem1_veneer == 0;
    if (out.watches_freezes) {
        std::string panic_why;
        if (find_panic_halt(text, out.panic_halt, panic_why))
            out.panic_call = *reinterpret_cast<const std::uint32_t*>(out.panic_halt);
        else
            logf("Game crashes: a failed check of the game's own is not saved: %s\n", panic_why.c_str());
    }
    const std::uint32_t blob_bytes = out.watches_freezes ? riftwii_fault_bin_size : h.size;
    out.code_bytes = align_up(blob_bytes);
    out.state_bytes = align_up(sizeof(rt_fault_state) + (out.watches_freezes ? sizeof(rtfault_snapshot) : 0));
    const std::uint32_t read_arena2_end = *reinterpret_cast<volatile std::uint32_t*>(kMem2ArenaEndField);
    BlobStatePlacement state;
    if (!plan_hook_memory(arena1_hi, mem1_floor, arena2_lo, read_arena2_end, placement, out, state, why))
        return false;
    for (const MemoryPatch& p : patches) {
        if (raw_overlap(p, out.code_base, out.code_bytes) || raw_overlap(p, out.state_base, out.state_bytes) ||
            (out.veneer != 0 && raw_overlap(p, out.veneer, 2 * 16)) ||
            (out.function != 0 && raw_overlap(p, out.function, 4)) ||
            (out.ioctl != 0 && raw_overlap(p, out.ioctl, 4))) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "a pack's memory patch at 0x%08x uses the memory it needs",
                          static_cast<unsigned>(p.offset));
            why = buf;
            return false;
        }
    }
    out.new_arena1_hi = placement.mem1_veneer != 0 ? arena1_hi : out.code_base;
    out.new_arena2_lo = placement.mem1_veneer != 0 ? arena2_lo : state.new_arena2_lo;

    // 3. The blob and its context; the hook comes last. The state needs
    //    nothing now (MEM2's bottom is still this loader's until the
    //    jump): the blob fills what it uses when the game crashes.
    std::memset(reinterpret_cast<void*>(out.code_base), 0, out.code_bytes);
    std::memcpy(reinterpret_cast<void*>(out.code_base), riftwii_fault_bin, blob_bytes);
    rt_fault_context* ctx = reinterpret_cast<rt_fault_context*>(out.code_base + h.context_offset);
    if (ctx->magic != RT_FAULT_CONTEXT_MAGIC) {
        why = "the crash blob's context is not where its header says";
        return false;
    }
    ctx->state = out.state_base;
    ctx->stack_top = out.state_base + offsetof(rt_fault_state, stack) + RT_FAULT_STACK_BYTES - 16;
    ctx->ticks_per_second = kBusClock / 4u;
    std::strncpy(ctx->version, RIFTWII_VERSION, sizeof(ctx->version) - 1);
    ctx->bca_sink = (out.code_base + h.sink + 31u) & ~31u;
    ctx->flags = out.ioctl != 0 ? RT_FAULT_FLAG_BCA : 0u;
    out.active = true;
    if (out.function == 0) {
        logf("BCA: answered by the crash recorder's blob, %u bytes at 0x%08x, state %u bytes at 0x%08x "
             "(crashes not recorded)%s\n",
             blob_bytes, out.code_base, out.state_bytes, out.state_base,
             placement.mem1_veneer != 0 ? "; in MEM2, through a veneer" : "");
        return true;
    }
    logf("Game crashes: blob %u bytes at 0x%08x, state %u bytes at 0x%08x; __OSUnhandledException 0x%08x%s%s\n",
         blob_bytes, out.code_base, out.state_bytes, out.state_base, out.function,
         out.ioctl != 0 ? "; it also answers the BCA read" : "",
         placement.mem1_veneer != 0 ? "; in MEM2, through a veneer" : "");
    return true;
}

bool install_fault_hook(FaultHook& hook, CodeLedger& ledger, std::string& why) {
    if (!hook.active) return false;
    const rt_fault_header& h = header();
    Site sites[2] = {{hook.function, h.hook, h.replay, h.resume, "__OSUnhandledException"},
                     {hook.ioctl, h.hook_ioctl, h.replay_ioctl, h.resume_ioctl, "IOS_IoctlAsync"}};
    // Checked now, after the packs' patches, the cheats and the other
    // blobs' hooks.
    for (Site& s : sites) fill_replay(hook, s);
    sync_hook_code(hook.code_base, hook.code_bytes);
    unsigned hooked = 0;
    unsigned veneers = 0;
    for (Site& s : sites) {
        if (place_branch(hook, s, veneers, ledger)) ++hooked;
    }
    if (hooked == 0) {
        why = "nothing could be hooked";
        hook.active = false;
        return false;
    }
    logf("Game crashes: hooked%s%s\n", hook.function ? "; a crash is saved for the next start" : "",
         hook.ioctl ? "; the BCA read is answered as a retail disc's" : "");
    // The halt after a failed check becomes an exception, which the hook
    // above saves. The game stops there either way. Left alone when a pack
    // has changed the call; a cheat that does so later keeps its own word
    // there (the ledger).
    if (hook.function != 0 && hook.panic_halt != 0) {
        const bool unchanged = *reinterpret_cast<const std::uint32_t*>(hook.panic_halt) == hook.panic_call;
        if (unchanged && ledger.add_hook(CodeOwner::Crashes, hook.panic_halt, hook.panic_call, kPanicTrap) >= 0) {
            store_words(hook.panic_halt, &kPanicTrap, 1);
            sync_hook_code(hook.panic_halt & ~31u, 32);
            logf("Game crashes: a failed check of the game's own is saved too (0x%08x)\n", hook.panic_halt);
        } else {
            logf("Game crashes: a failed check of the game's own is not saved: %s\n",
                 unchanged ? "no room to record the change" : "something else changed the game's halt");
        }
    }
    return true;
}

std::uint32_t install_freeze_watch(FaultHook& hook, const WiinetHook& game, CodeLedger& ledger) {
    auto clock = game.os_get_time;
    const auto watch = game.freeze_watch;
    if (!hook.active || !hook.watches_freezes || !watch || !game.watch_stats) return RTFAULT_NO_RECORDER;
    if (!game.watch_open || !game.watch_write || !game.watch_close) return RTFAULT_NO_ASYNC;
    const rt_fault_header& h = header();
    const std::uint32_t context = hook.code_base + h.context_offset;
    auto* ctx = reinterpret_cast<rt_fault_context*>(context);
    ctx->watch = watch;
    ctx->stats = game.watch_stats;
    ctx->open_async = game.watch_open;
    ctx->write_async = game.watch_write;
    ctx->close_async = game.watch_close;
    const std::uint32_t load[2] = {0x3C600000u | (context >> 16),       // lis r3
                                   0x60630000u | (context & 0xFFFFu)};  // ori r3, r3
    const auto& tail = *reinterpret_cast<const rt_fault_tail*>(riftwii_fault_bin + h.size);
    const auto base = hook.code_base + h.size;
    ctx->callback = base + tail.callback;
    if (tail.callback != tail.path + 32u) return RTFAULT_NO_RECORDER;
    ctx->ipc_log_read = game.ipc_log_read;
    store_words(base + tail.context, load, 2);
    Site site{clock, h.size + tail.hook, h.size + tail.replay, h.size + tail.resume, "OSGetTime"};
    fill_replay(hook, site);
    sync_hook_code(hook.code_base, hook.code_bytes);
    unsigned veneers = 0;
    std::uint32_t sources = place_branch(hook, site, veneers, ledger) ? RTFAULT_CLOCK : 0u;
    const auto call = game.retrace_call;
    const auto word = game.retrace_word;
    if (call && *reinterpret_cast<volatile std::uint32_t*>(call) == word) {
        std::uint32_t target, branch, resume;
        if (is_plain_branch(word & ~1u, call, target) && encode_branch(call, base + tail.retrace, branch) &&
            encode_branch(base + tail.wake, target, resume)) {
            branch |= 1u;  // bl, keeping the original return address
            if (ledger.add_hook(CodeOwner::Crashes, call, word, branch) >= 0) {
                store_words(base + tail.wake, &resume, 1);
                store_words(base + tail.wake + 4, load, 2);
                sync_hook_code(hook.code_base, hook.code_bytes);
                store_words(call, &branch, 1);
                sync_hook_code(call & ~31u, 32);
                sources |= RTFAULT_RETRACE;
            }
        }
    }
    return sources ? sources : RTFAULT_NO_SOURCE;
}

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "wpadhook.hpp"

#include <gccore.h>
#include <ogc/cache.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "log.hpp"
#include "hidpads.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/mempatch.hpp"
#include "riftwii/padplace.hpp"
#include "riftwii/returnto.hpp"
#include "riftwii/symsearch.hpp"
#include "riftwii/wpadlog.hpp"
#include "riftwii_wlog_bin.h"
#include "riftwii_wlog_trace_bin.h"
#include "riftwii_wlog_translate_bin.h"
#include "wlog/wlog_hook.h"

namespace riftwii::wii {
namespace {

constexpr std::uint32_t kMem2ArenaEndField = 0x80003128;
// The Wii's bus clock; the time base runs at a quarter of it. A constant: boot.cpp
// writes it to 0x800000F8 only at the handover, after this is planned (read
// there, a launch from the RiftWii channel got 0).
constexpr std::uint32_t kBusClock = 0x0E7BE2C0;
constexpr std::uint32_t kPrintStubFirst = 0x9421FF90;  // stwu r1,-0x70(r1)
constexpr unsigned kScratchRegister = 12;              // wlog_entry.S's jump back
constexpr std::uint32_t kNop = 0x60000000;

std::uint32_t align_up(std::uint32_t v) { return (v + 31) & ~31u; }

struct WlogImage {
    const unsigned char* data;
    std::uint32_t bytes;
};

WlogImage image_for(bool record, bool translate) {
    if (!record) return {riftwii_wlog_translate_bin, riftwii_wlog_translate_bin_size};
    if (!translate) return {riftwii_wlog_trace_bin, riftwii_wlog_trace_bin_size};
    return {riftwii_wlog_bin, riftwii_wlog_bin_size};
}

std::uint32_t load_word(std::uint32_t address) { return *reinterpret_cast<const volatile std::uint32_t*>(address); }

void store_word(std::uint32_t address, std::uint32_t word) {
    *reinterpret_cast<volatile std::uint32_t*>(address) = word;
}

void sync_code(std::uint32_t address, std::uint32_t bytes) {
    DCFlushRange(reinterpret_cast<void*>(address), bytes);
    ICInvalidateRange(reinterpret_cast<void*>(address), bytes);
}

// At the address the patcher writes (memory_patch_target), so 0x80..., 0xC0...
// and a short offset for one place are judged the same.
bool overlaps(const MemoryPatch& p, std::uint32_t start, std::uint32_t bytes) {
    if (!p.has_offset || p.value.empty()) return false;
    const std::uint64_t at = memory_patch_target(p);
    return at < static_cast<std::uint64_t>(start) + bytes && at + p.value.size() > start;
}

// "li rZ,0": what __OSLaunchMenu's exit site holds until something else
// patches it.
bool is_li_zero(std::uint32_t word) { return (word & 0xFC1FFFFFu) == 0x38000000u; }

// A plain `b` (not bl, not absolute): another blob's hook.
bool is_plain_branch(std::uint32_t word, std::uint32_t at, std::uint32_t& target) {
    if ((word & 0xFC000003u) != 0x48000000u) return false;
    std::int32_t delta = static_cast<std::int32_t>(word & 0x03FFFFFCu);
    if (delta & 0x02000000) delta -= 0x04000000;
    target = at + static_cast<std::uint32_t>(delta);
    return true;
}

// IOS_IoctlvAsync's replay slot and jump back, for a chained or a plain
// hook: false (with the reason logged) when it cannot be hooked.
bool prepare_ioctlv(const WpadLogHook& hook, const rt_wlog_header& h) {
    const std::uint32_t first = load_word(hook.ioctlv);
    std::uint32_t replay[4] = {first, kNop, kNop, kNop};
    std::uint32_t target = 0;
    std::string reason;
    if (is_plain_branch(first, hook.ioctlv, target)) {
        // Another blob's hook already: the replay takes the same branch (or a
        // 4-word absolute jump when this blob is in MEM2 and the target is in
        // MEM1).
        if (!encode_branch(hook.code_base + h.replay_ioctlv, target, replay[0])) {
            if (hook.veneer != 0) {
                const auto jump = encode_absolute_jump(kScratchRegister, target);
                for (int i = 0; i < 4; ++i) replay[i] = jump[i];
            } else {
                logf("Wii Remote log: IOS_IoctlvAsync's hook at 0x%08x is out of reach; no Bluetooth trace\n", target);
                return false;
            }
        }
        logf("Wii Remote log: IOS_IoctlvAsync already hooked (to 0x%08x); chained\n", target);
    } else if (!displaceable(first, kScratchRegister, reason)) {
        logf("Wii Remote log: IOS_IoctlvAsync's first instruction (0x%08x) cannot be moved (%s); no Bluetooth "
             "trace\n", first, reason.c_str());
        return false;
    }
    for (int i = 0; i < 4; ++i) store_word(hook.code_base + h.replay_ioctlv + 4 * i, replay[i]);
    const auto resume = encode_absolute_jump(kScratchRegister, hook.ioctlv + 4);
    for (int i = 0; i < 4; ++i) store_word(hook.code_base + h.continue_ioctlv + 4 * i, resume[i]);
    return true;
}

}  // namespace

bool plan_wpad_log(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor, std::uint32_t arena2_lo,
                   const std::uint32_t known_ios[4], std::uint32_t known_ioctlv,
                   const std::vector<std::array<std::uint8_t, 6>>& pros, bool translate, bool record,
                   const std::vector<MemoryPatch>& patches, WpadLogHook& out, std::string& why,
                   const BlobHookPlacement& placement) {
    out = WpadLogHook{};
    if (!record && !translate) {
        why = "neither logging nor Pro Controller translation was requested";
        return false;
    }
    out.record = record;

    // 1. Where to hook: the print functions and the HOME Menu's exit.
    std::vector<CodeSpan> spans;
    std::vector<CodeRange> text;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (!s.used()) continue;
        const std::uint8_t* bytes = reinterpret_cast<const std::uint8_t*>(s.address);
        spans.push_back(CodeSpan{const_cast<std::uint8_t*>(bytes), s.size, s.address});
        text.push_back(CodeRange{s.address, bytes, s.size});
    }
    if (record) out.stubs = find_print_stubs(spans);
    // The extension encryption's lookup tables are in the game's data.
    {
        std::vector<CodeSpan> all = spans;
        for (std::size_t i = kDolTextSections; i < kDolSections; ++i) {
            const DolSection& s = dol.sections[i];
            if (!s.used()) continue;
            all.push_back(CodeSpan{reinterpret_cast<std::uint8_t*>(s.address), s.size, s.address});
        }
        out.tables = find_extension_tables(all);
    }
    out.usb_diagnostics = record && HidPadsConnected();
    if (record && out.stubs.empty() && !out.usb_diagnostics) {
        why = "the game has no empty print functions";
        return false;
    }
    // The exit is mid-function: r12 and CTR may both be live. The MEM2
    // veneers use them before the blob can save them, and again on return.
    // Keep this hook out until there is room for a preserving round trip.
    const bool hook_exit = record && placement.mem1_veneer == 0;
    if (hook_exit) out.exit_site = find_launch_menu_exit(spans);
    if (hook_exit && out.exit_site == 0) {
        why = "__OSLaunchMenu was not found (the log could never be saved)";
        return false;
    }

    // 2. The game's synchronous IOS functions, for the save, and its
    //    IOS_IoctlvAsync, for the Bluetooth side.
    std::uint32_t ios[4] = {known_ios[0], known_ios[1], known_ios[2], known_ios[3]};
    out.ioctlv = known_ioctlv;
    if ((record && (ios[0] == 0 || ios[1] == 0 || ios[2] == 0 || ios[3] == 0)) || out.ioctlv == 0) {
        std::string error;
        IpcSymbols symbols;
        IpcApi api;
        if (!find_ipc_symbols(text, symbols, error) || !find_ipc_api(text, symbols, api, error)) {
            why = "the game's IOS functions were not found: " + error;
            return false;
        }
        if (ios[0] == 0 || ios[1] == 0 || ios[2] == 0 || ios[3] == 0) {
            ios[0] = api.sync[kIpcOpen];
            ios[1] = api.sync[kIpcClose];
            ios[2] = api.sync[kIpcWrite];
            ios[3] = api.sync[kIpcIoctlCmd];
        }
        if (out.ioctlv == 0) out.ioctlv = api.async[kIpcIoctlvCmd] ? api.async[kIpcIoctlvCmd] : symbols.ioctlv_async;
    }
    if (record && (ios[0] == 0 || ios[1] == 0 || ios[2] == 0 || ios[3] == 0)) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "the game lacks a synchronous IOS function (open 0x%08x, close 0x%08x, "
                      "write 0x%08x, ioctl 0x%08x)", ios[0], ios[1], ios[2], ios[3]);
        why = buf;
        return false;
    }

    out.translate = translate && out.ioctlv != 0;
    if (!record && !out.translate) {
        why = "the game lacks IOS_IoctlvAsync for Pro Controller translation";
        return false;
    }
    const WlogImage image = image_for(record, out.translate);
    const rt_wlog_header& h = *reinterpret_cast<const rt_wlog_header*>(image.data);
    if (image.bytes < sizeof(rt_wlog_header) || h.magic != RT_WLOG_MAGIC ||
        h.version != RT_WLOG_VERSION || h.size > image.bytes || h.size < RT_WLOG_CONTEXT_BYTES ||
        h.context_offset > h.size - RT_WLOG_CONTEXT_BYTES) {
        why = "the embedded Wii Remote log blob is damaged";
        return false;
    }

    // 3. Memory: code below MEM1's top and state at MEM2's bottom.
    //    A state floor moves only state to MEM2's top; a low-memory
    //    veneer moves code there too for games that clear MEM1's top.
    out.code_bytes = align_up(h.size);
    out.state_bytes = rt_wlog_state_bytes(record, out.translate);
    const std::uint32_t read_arena2_end = load_word(kMem2ArenaEndField);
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
            (out.veneer != 0 && overlaps(p, out.veneer, 3 * 16))) {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "a pack's memory patch at 0x%08x uses the memory it needs",
                          static_cast<unsigned>(p.offset));
            why = buf;
            return false;
        }
    }
    out.new_arena1_hi = placement.mem1_veneer != 0 ? arena1_hi : out.code_base;
    out.new_arena2_lo = placement.mem1_veneer != 0 ? arena2_lo : state.new_arena2_lo;

    // 4. The blob and its context; the hooks come last. The log needs
    //    nothing now (MEM2's bottom is still this loader's until the
    //    jump): the blob writes its header at its first use.
    std::memset(reinterpret_cast<void*>(out.code_base), 0, out.code_bytes);
    std::memcpy(reinterpret_cast<void*>(out.code_base), image.data, h.size);
    rt_wlog_context* ctx = reinterpret_cast<rt_wlog_context*>(out.code_base + h.context_offset);
    if (ctx->magic != RT_WLOG_CONTEXT_MAGIC) {
        why = "the Wii Remote log blob's context is not where its header says";
        return false;
    }
    ctx->state = out.state_base;
    ctx->ios_open = ios[0];
    ctx->ios_close = ios[1];
    ctx->ios_write = ios[2];
    ctx->ios_ioctl = ios[3];
    ctx->saved = 0;
    ctx->result = 0;
    ctx->ticks_per_second = kBusClock / 4u;
    ctx->stubs = static_cast<std::uint32_t>(out.stubs.size());
    ctx->complete_bt = out.code_base + h.complete_bt;
    ctx->tables = out.tables;
    ctx->flags = out.translate ? RT_WLOG_FLAG_TRANSLATE : 0u;
    ctx->hooked = 0;
    ctx->inited = 0;
    const std::size_t count = pros.size() < RTPRO_ADDRESSES ? pros.size() : RTPRO_ADDRESSES;
    ctx->pro_count = static_cast<std::uint32_t>(count);
    for (std::size_t i = 0; i < count; ++i) std::memcpy(ctx->pro_addresses + 6 * i, pros[i].data(), 6);
    if (pro_translator_every_link()) {
        ctx->pro_count = RTPRO_EVERY_LINK;
        logf("Wii Remote log: pro_controller = every: every link is taken as a Wii U Pro Controller (a test)\n");
    }
    out.print_entry = record ? out.code_base + h.hook_print : 0;
    out.active = true;
    if (!record) {
        logf("Pro Controller translation: blob %u bytes at 0x%08x, state %u bytes at 0x%08x; "
             "no report buffer is reserved%s.\n", h.size, out.code_base, out.state_bytes, out.state_base,
             placement.mem1_veneer != 0 ? "; in MEM2, through veneers" : "");
        return true;
    }
    logf("Wii Remote log: blob %u bytes at 0x%08x, state %u bytes at 0x%08x; %u print function(s)%s\n",
         h.size, out.code_base, out.state_bytes, out.state_base, static_cast<unsigned>(out.stubs.size()),
         placement.mem1_veneer != 0 ? "; in MEM2, through veneers" : "");
    if (out.veneer != 0) {
        logf("Wii Remote log: the HOME Menu exit hook is off because its MEM2 jumps would change the game's "
             "live registers; the log cannot be saved.\n");
    } else {
        logf("Wii Remote log: HOME Menu exit hook planned at 0x%08x\n", out.exit_site);
    }
    if (out.ioctlv == 0) {
        logf("Wii Remote log: the game's IOS_IoctlvAsync was not found; no Bluetooth trace, no Pro Controller "
             "translator\n");
    } else {
        logf("Wii Remote log: Bluetooth trace through IOS_IoctlvAsync 0x%08x; Wii U Pro Controller translator %s, "
             "%u Pro Controller pairing(s); the extension encryption's tables %s 0x%08x\n",
             out.ioctlv, out.translate ? "on" : "off (pro_controller = off)", static_cast<unsigned>(count),
             out.tables ? "at" : "not found,", out.tables);
    }
    return true;
}

bool install_wpad_log(WpadLogHook& hook, std::string& why, riftwii::CodeLedger* ledger) {
    if (!hook.active) return false;
    const rt_wlog_header& h = *reinterpret_cast<const rt_wlog_header*>(hook.code_base);
    rt_wlog_context* ctx = reinterpret_cast<rt_wlog_context*>(hook.code_base + h.context_offset);

    const auto write_veneer = [](std::uint32_t at, std::uint32_t target) {
        const auto jump = encode_absolute_jump(kScratchRegister, target);
        for (int i = 0; i < 4; ++i) store_word(at + 4 * i, jump[i]);
        sync_code(at, 16);
    };

    // Only the MEM1 path hooks this mid-function site; both branches are
    // relative so the game's r12 and CTR survive the round trip.
    std::uint32_t to_exit = 0;
    if (hook.record && hook.veneer == 0) {
        const std::uint32_t exit_word = load_word(hook.exit_site);
        const std::uint32_t exit_target = hook.code_base + h.hook_exit;
        std::uint32_t back = 0;
        const bool can_return = encode_branch(hook.code_base + h.replay_exit + 4, hook.exit_site + 4, back);
        if (!is_li_zero(exit_word) || !can_return || !encode_branch(hook.exit_site, exit_target, to_exit)) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "the HOME Menu exit at 0x%08x (0x%08x) cannot be hooked", hook.exit_site,
                          exit_word);
            why = buf;
            hook.active = false;
            return false;
        }
        store_word(hook.code_base + h.replay_exit, exit_word);
        store_word(hook.code_base + h.replay_exit + 4, back);
    }

    // The print functions: each one's first word becomes a branch to the
    // blob (or its shared low-memory veneer when in MEM2), which returns to
    // the caller itself (the stub does nothing else).
    const std::uint32_t print_target = hook.veneer != 0 ? hook.veneer : hook.code_base + h.hook_print;
    std::vector<std::uint32_t> branches;
    unsigned hooked = 0;
    for (const std::uint32_t stub : hook.stubs) {
        std::uint32_t branch = 0;
        if (load_word(stub) != kPrintStubFirst || !encode_branch(stub, print_target, branch)) {
            branches.push_back(0);
            continue;
        }
        branches.push_back(branch);
        ++hooked;
    }
    if (hook.record && hooked == 0 && !hook.usb_diagnostics) {
        why = "no print function could be hooked";
        hook.active = false;
        return false;
    }
    ctx->stubs = hooked;
    ctx->probe = hook.probe;
    ctx->probe_at = hook.probe_at;
    // IOS_IoctlvAsync, checked now, after the other blobs' hooks.
    const bool bluetooth = hook.ioctlv != 0 && prepare_ioctlv(hook, h);
    const std::uint32_t ioctlv_target = hook.veneer != 0 ? hook.veneer + 32 : hook.code_base + h.hook_ioctlv;
    std::uint32_t to_ioctlv = 0;
    if (bluetooth && !encode_branch(hook.ioctlv, ioctlv_target, to_ioctlv)) {
        logf("Wii Remote log: IOS_IoctlvAsync is out of a branch's reach; no Bluetooth trace\n");
    }
    if (!hook.record && to_ioctlv == 0) {
        why = "IOS_IoctlvAsync could not be hooked for Pro Controller translation";
        hook.active = false;
        return false;
    }
    ctx->hooked = to_ioctlv != 0 ? 1u : 0u;
    if (to_ioctlv == 0) ctx->flags = 0;
    sync_code(hook.code_base, hook.code_bytes);
    if (hook.veneer != 0) {
        if (hooked != 0) write_veneer(hook.veneer, hook.code_base + h.hook_print);
        if (to_ioctlv != 0) write_veneer(hook.veneer + 32, hook.code_base + h.hook_ioctlv);
    }
    for (std::size_t i = 0; i < hook.stubs.size(); ++i) {
        if (branches[i] == 0) continue;
        store_word(hook.stubs[i], branches[i]);
        sync_code(hook.stubs[i] & ~31u, 32);
    }
    if (to_exit != 0) {
        store_word(hook.exit_site, to_exit);
        sync_code(hook.exit_site & ~31u, 32);
    }
    if (!hook.record && ledger != nullptr) {
        // Into the ledger before the branch goes in: without room there it
        // stays out, as nothing could take it back out after the codes. No
        // other owner hooks IOS_IoctlvAsync; if one ever does, it stays out
        // too rather than lose track of whose replay holds what.
        for (unsigned owner = 0; owner < riftwii::kCodeOwners; ++owner) {
            if (ledger->find(static_cast<riftwii::CodeOwner>(owner), hook.ioctlv) >= 0) {
                why = "another of RiftWii's hooks is on IOS_IoctlvAsync";
                hook.active = false;
                return false;
            }
        }
        if (ledger->add_hook(riftwii::CodeOwner::Translator, hook.ioctlv, load_word(hook.ioctlv), to_ioctlv) < 0) {
            why = "no room in the list of RiftWii's hooks for the clean-up after the codes";
            hook.active = false;
            return false;
        }
    }
    if (to_ioctlv != 0) {
        store_word(hook.ioctlv, to_ioctlv);
        sync_code(hook.ioctlv & ~31u, 32);
    }
    if (!hook.record) {
        logf("Pro Controller translation: hooked IOS_IoctlvAsync without a report buffer or file save.\n");
        return true;
    }
    if (hook.veneer != 0) {
        logf("Wii Remote log: hooked %u print function(s)%s; no HOME Menu exit hook or saved report\n",
             hooked, to_ioctlv != 0 ? " and IOS_IoctlvAsync" : "");
        return true;
    }
    logf("Wii Remote log: hooked %u print function(s), the HOME Menu exit%s; saved when the player picks "
         "Wii Menu\n", hooked, to_ioctlv == 0 ? "" : ctx->flags ? " and IOS_IoctlvAsync (trace, translator)"
                                                                 : " and IOS_IoctlvAsync (trace)");
    return true;
}

namespace {

// FNV-1a over the translator's memory, as pad_memory_sum does the adapter's.
std::uint32_t translator_memory_sum(const TranslatorKeep& keep) {
    std::uint32_t sum = 2166136261u;
    const auto add = [&sum](std::uint32_t base, std::uint32_t bytes) {
        const auto* p = reinterpret_cast<const std::uint8_t*>(base);
        for (std::uint32_t i = 0; i < bytes; ++i) sum = (sum ^ p[i]) * 16777619u;
    };
    add(keep.code_base, keep.code_bytes);
    add(keep.state_base, keep.state_bytes);
    add(keep.jump, 16);
    return sum;
}

}  // namespace

TranslatorKeep translator_keep_of(const WpadLogHook& hook) {
    TranslatorKeep keep;
    if (!hook.active || hook.record || hook.veneer == 0) return keep;
    keep.active = true;
    keep.code_base = hook.code_base;
    keep.code_bytes = hook.code_bytes;
    keep.state_base = hook.state_base;
    keep.state_bytes = hook.state_bytes;
    keep.jump = hook.veneer + 32;  // install_wpad_log's IOS_IoctlvAsync slot
    return keep;
}

void note_translator_before_codes(TranslatorKeep& keep) {
    if (!keep.active) return;
    keep.sum = translator_memory_sum(keep);
}

bool translator_stays_after_codes(const TranslatorKeep& keep) {
    if (!keep.active) return true;
    const std::uint32_t lowest = std::min(keep.code_base, keep.state_base);
    // The arena's end at or below the translator, however it got there:
    // install left it there, so a higher end (a code's, or a <memory>
    // patch's before the codes) gives the game's heap its memory.
    const bool arena_clear = load_word(kMem2ArenaEndField) <= lowest;
    return arena_clear && translator_memory_sum(keep) == keep.sum;
}

}  // namespace riftwii::wii

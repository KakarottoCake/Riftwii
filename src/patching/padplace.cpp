// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/padplace.hpp"

#include <algorithm>

#include "riftwii/blobstate.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/hook.hpp"

namespace riftwii {

namespace {

std::uint32_t align_up(std::uint32_t n) { return (n + 31u) & ~31u; }

bool overlaps(std::uint32_t a, std::uint32_t a_end, std::uint32_t b, std::uint32_t b_end) {
    return a < b_end && b < a_end;
}

// The BAT registers' SPR numbers (Broadway: IBAT4-7 and DBAT4-7 with HID4's
// extra BATs on, which every Wii SDK turns on). IBATnU is 560 + 2(n - 4),
// IBATnL one more; DBATn is 8 further on.
constexpr unsigned ibat_upper(unsigned n) { return 560 + 2 * (n - 4); }
constexpr unsigned ibat_lower(unsigned n) { return ibat_upper(n) + 1; }
constexpr unsigned dbat_upper(unsigned n) { return ibat_upper(n) + 8; }
constexpr unsigned dbat_lower(unsigned n) { return ibat_lower(n) + 8; }
// The cached pieces of MEM2 a set-up maps. In its 52 and 56 MB layouts
// (MEM2's end at 0x93400000 on a Wii, 0x93600000 in Dolphin) BAT4 maps
// 0x90000000 (32 MB), BAT6 0x92000000 and BAT7 0x93000000, so MEM2's top is
// BAT7's; in the 64 and 128 MB ones BAT4 maps it all and BAT6 and BAT7 are
// switched off (both DBAT words zero). BAT5 is the uncached mirror at
// 0xD0000000, whose IBAT every SDK clears: no code runs from it.
constexpr unsigned kMem2Bats[] = {4, 6, 7};
constexpr std::uint32_t kIsync = 0x4C00012Cu;

std::uint32_t mtspr(unsigned spr, unsigned rs) {
    return 0x7C0003A6u | (rs << 21) | ((spr & 31u) << 16) | (((spr >> 5) & 31u) << 11);
}

// The register an "mtspr <spr>, rS" writes from, or -1 when it isn't one.
int mtspr_from(std::uint32_t word, unsigned spr) {
    if ((word & 0xFC0007FFu) != 0x7C0003A6u) return -1;
    const unsigned found = ((word >> 16) & 31u) | (((word >> 11) & 31u) << 5);
    return found == spr ? static_cast<int>((word >> 21) & 31u) : -1;
}

std::uint32_t word_at(const CodeRange& r, std::size_t index) {
    const std::uint8_t* b = r.bytes + index * 4;
    return (std::uint32_t{b[0]} << 24) | (std::uint32_t{b[1]} << 16) | (std::uint32_t{b[2]} << 8) | b[3];
}

}  // namespace

Mem2CodeScan scan_mem2_code(const std::vector<CodeRange>& text) {
    Mem2CodeScan out;
    bool runs = false, data_only = false;
    for (const CodeRange& r : text) {
        const std::size_t count = r.size / 4;
        for (std::size_t k = 0; k < count; ++k) {
            // One piece of a set-up: its DBATnL write (n = 4, 6 or 7).
            unsigned bat = 0;
            int low = -1;
            for (unsigned n : kMem2Bats) {
                low = mtspr_from(word_at(r, k), dbat_lower(n));
                if (low >= 0) {
                    bat = n;
                    break;
                }
            }
            if (low < 0) continue;
            // Switched off: "mtspr DBATnU,rZ; mtspr DBATnL,rZ; isync" maps
            // nothing, so there is nothing for code to need (the 64 and
            // 128 MB layouts' BAT6 and BAT7). Only its three words are read,
            // so one near a range's end is still known.
            if (k > 0 && k + 1 < count && mtspr_from(word_at(r, k - 1), dbat_upper(bat)) == low &&
                word_at(r, k + 1) == kIsync)
                continue;
            // A piece cut off by the range's start or end isn't one this
            // knows (CodeRabbit CLI). The scan goes on past it, to say
            // whether a data-only one is there too (CodeRabbit on #669).
            if (k == 0 || k + 5 >= count) {
                if (out.odd_at == 0) out.odd_at = r.address + static_cast<std::uint32_t>(k * 4);
                continue;
            }
            // DBATn: upper cleared (rZ), lower (rL), upper (rU), then isync.
            const int zero = mtspr_from(word_at(r, k - 1), dbat_upper(bat));
            const int upper = mtspr_from(word_at(r, k + 1), dbat_upper(bat));
            const bool dbat = zero >= 0 && upper >= 0 && word_at(r, k + 2) == kIsync;
            // IBATn as DBATn (2006-2008): rZ, rL, rU.
            const bool same = dbat && mtspr_from(word_at(r, k + 3), ibat_upper(bat)) == zero &&
                              mtspr_from(word_at(r, k + 4), ibat_lower(bat)) == low &&
                              mtspr_from(word_at(r, k + 5), ibat_upper(bat)) == upper;
            // IBATn cleared (2009 on): rZ, rZ, isync.
            const bool cleared = dbat && !same &&
                                 mtspr_from(word_at(r, k + 3), ibat_upper(bat)) == zero &&
                                 mtspr_from(word_at(r, k + 4), ibat_lower(bat)) == zero && word_at(r, k + 5) == kIsync;
            Mem2CodeSite site;
            site.window_at = r.address + static_cast<std::uint32_t>((k - 1) * 4);
            for (unsigned i = 0; i < Mem2CodeSite::kWindowWords; ++i) site.window[i] = word_at(r, k - 1 + i);
            site.at = r.address + static_cast<std::uint32_t>((k + 3) * 4);
            site.bat = bat;
            if (same) {
                runs = true;
                site.words = 3;
                for (unsigned i = 0; i < 3; ++i) site.original[i] = site.patched[i] = word_at(r, k + 3 + i);
            } else if (cleared) {
                data_only = true;
                site.words = 2;
                site.original[0] = word_at(r, k + 3);
                site.original[1] = word_at(r, k + 4);
                // The lower word first: translation is off here, as in the
                // older SDKs' own writes.
                site.patched[0] = mtspr(ibat_lower(bat), static_cast<unsigned>(low));
                site.patched[1] = mtspr(ibat_upper(bat), static_cast<unsigned>(upper));
            } else {
                if (out.odd_at == 0) out.odd_at = r.address + static_cast<std::uint32_t>(k * 4);
                continue;
            }
            // A list the memory can't hold leaves MEM2 unknown, not passed
            // over (AGENTS.md's rule; CodeRabbit on fork #28).
            if (!try_push_back(out.sites, site)) {
                out.verdict = Mem2Code::Unknown;
                out.no_memory = true;
                out.data_only_seen = data_only;
                out.odd_at = 0;
                out.sites.clear();
                return out;
            }
        }
    }
    if (out.odd_at != 0) {
        // A set-up in neither shape: unknown, with or without a data-only
        // one beside it, which MEM2's top then can't run beside (CodeRabbit
        // on #669).
        out.verdict = Mem2Code::Unknown;
        out.data_only_seen = data_only;
        out.sites.clear();
    } else if (runs && data_only) {
        out.verdict = Mem2Code::Unknown;  // two SDKs' set-ups in one game: not a shape this knows
        out.mixed = true;
        out.sites.clear();
    } else if (runs) {
        out.verdict = Mem2Code::Runs;
    } else if (data_only) {
        out.verdict = Mem2Code::DataOnly;
    }
    return out;
}

PadPlace choose_pad_place(const PadPlaceInput& in) {
    // A game that clears MEM1's top (Resident Evil 4) wipes anything there,
    // and a code build's heaps take all of MEM1: both keep the pad code at
    // the MEM2 arena's top, as their runtime does, with no room for even the
    // veneers at the MEM1 arena's top. Without code from MEM2 there is
    // nowhere left, for a code build of it too (CodeRabbit on #670); no game
    // is that way now (Ghostbusters was, until #734: with #669's rewrite of
    // its MEM2 set-ups for code it gets the pad code at MEM2's top like
    // Resident Evil 4).
    // A game that owns MEM2's bottom (Twilight Princess) leaves MEM1
    // alone: keep code there, with state reserved at MEM2's top.
    if (in.code_build || in.clears_mem1_top)
        return in.runs_no_mem2_code ? PadPlace::Off : PadPlace::Mem2Top;
    if (in.keeps_mem2_bottom || in.runs_no_mem2_code || in.mem1_asked) return PadPlace::Mem1;
    return PadPlace::Mem2;
}

RuntimeMem2 runtime_mem2_place(const Mem2CodeScan& scan, bool has_reason) {
    // A 2009+ SDK keeps MEM2 for data only: the runtime's code runs there
    // only with the set-ups rewritten, and where they can't be, it stays in
    // MEM1 (CodeRabbit on fork #36: with the adapter and the stand-in off,
    // nothing else rewrites them).
    const bool data_only = scan.verdict == Mem2Code::DataOnly ||
                           (scan.verdict == Mem2Code::Unknown && (scan.data_only_seen || scan.mixed));
    // Not known to keep MEM2 for data only: MEM2's top, as before.
    if (!data_only) return RuntimeMem2::Top;
    const bool rewritable = scan.verdict == Mem2Code::DataOnly && !has_reason;
    return rewritable ? RuntimeMem2::TopRewrite : RuntimeMem2::Mem1;
}

const char* pad_place_name(PadPlace place) {
    switch (place) {
    case PadPlace::Ipc: return "the IPC buffer";
    case PadPlace::Mem2: return "MEM2";
    case PadPlace::Mem2Top: return "MEM2's top";
    case PadPlace::Mem1: return "MEM1";
    case PadPlace::Off: break;
    }
    return "off";
}

bool lay_out_pad(const PadLayoutInput& in, PadLayout& out, std::string& why, std::string* mem2_why) {
    out = PadLayout{};
    const std::uint32_t code = in.code_bytes, state = in.state_bytes;
    const auto in_loader = [&](std::uint32_t lo, std::uint32_t hi) {
        return in.loader_mem2_hi > in.loader_mem2_lo && overlaps(lo, hi, in.loader_mem2_lo, in.loader_mem2_hi);
    };
    // The words the MEM1 placement's refusal always had.
    const std::string arenas = "MEM1 arena top " + hex32(in.arena1_hi) + ", floor " + hex32(in.mem1_floor) +
                               "; MEM2 arena " + hex32(in.arena2_lo) + "-" + hex32(in.arena2_end);
    if (in.place == PadPlace::Off) {
        why = "the game clears the top of MEM1 and runs no code from MEM2";
        return false;
    }
    if (in.place == PadPlace::Mem2Top) {
        // Code and state together below the arena's end, which comes down;
        // above this loader's MEM2, or the loader would overwrite them before
        // the jump, and above the arena's start, the game's heap.
        if (in.low_veneers == 0) {
            // Not a matter of room: the planner had no low-memory place for
            // the jumps (CodeRabbit on #669).
            why = "no place in low memory for its jumps";
            return false;
        }
        Mem2TopBlobLayout placed;
        const std::uint32_t floor = std::max(in.loader_mem2_hi, in.state_top_floor);
        if (!lay_out_mem2_top_blob(in.arena2_lo, in.arena2_end, floor, code, state, placed, why)) {
            return false;
        }
        out.place = PadPlace::Mem2Top;
        out.code_base = placed.code_base;
        out.state_base = placed.state_base;
        out.veneer = in.low_veneers;
        out.new_arena1_hi = in.arena1_hi;
        out.new_arena2_lo = in.arena2_lo;
        out.new_arena2_hi = placed.new_arena2_hi;
        return true;
    }
    // In the IPC buffer or at the MEM2 arena's start: the veneers just below
    // the MEM1 arena's top, which comes down by them.
    const std::uint32_t veneer = in.arena1_hi >= kPadVeneerRoom ? (in.arena1_hi - kPadVeneerRoom) & ~31u : 0;
    const std::string no_jumps = "no room for its jumps at the MEM1 arena's top (" + hex32(in.arena1_hi) +
                                 ", floor " + hex32(in.mem1_floor) + ")";
    if (in.place == PadPlace::Ipc) {
        // Code then state at the buffer's end, which comes down; the SDK
        // takes its heaps from the buffer's start.
        const std::uint32_t top = in.ipc_hi & ~31u;
        // `top`, not ipc_hi, above the start: rounding may bring it below.
        const bool in_mem2 = in.ipc_lo >= 0x90000000u && in.ipc_hi <= 0x94000000u && in.ipc_lo < top;
        if (!in_mem2 || !pad_fits_ipc_buffer(top - in.ipc_lo, code + state)) {
            why = "the IPC buffer (" + hex32(in.ipc_lo) + "-" + hex32(in.ipc_hi) + ") would keep less than " +
                  std::to_string(kIpcBufferKept / 1024) + " KB for the game";
            return false;
        }
        const std::uint32_t base = top - code - state;
        if (in_loader(base, top) ||
            (in.loader_ipc_hi > in.loader_ipc_lo && overlaps(base, top, in.loader_ipc_lo, in.loader_ipc_hi))) {
            why = "the IPC buffer's end is this loader's memory";
            return false;
        }
        if (veneer == 0 || veneer < in.mem1_floor) {
            why = no_jumps;
            return false;
        }
        out.place = PadPlace::Ipc;
        out.code_base = base;
        out.state_base = base + code;
        out.veneer = veneer;
        out.new_arena1_hi = veneer;
        out.new_arena2_lo = in.arena2_lo;
        out.new_ipc_hi = base;
        return true;
    }
    if (in.place == PadPlace::Mem2) {
        // Code then state at the MEM2 arena's start, which goes up.
        const std::uint32_t base = align_up(in.arena2_lo);
        const std::uint64_t end = static_cast<std::uint64_t>(base) + code + state;
        std::string reason;
        if (end > in.arena2_end) {
            reason = "no room in the MEM2 arena (" + hex32(in.arena2_lo) + "-" + hex32(in.arena2_end) + ")";
        } else if (in_loader(base, static_cast<std::uint32_t>(end))) {
            reason = "the MEM2 arena's start is this loader's memory (" + hex32(in.loader_mem2_lo) + "-" +
                     hex32(in.loader_mem2_hi) + ")";
        } else if (veneer == 0 || veneer < in.mem1_floor) {
            reason = no_jumps;
        }
        if (reason.empty()) {
            out.place = PadPlace::Mem2;
            out.code_base = base;
            out.state_base = base + code;
            out.veneer = veneer;
            out.new_arena1_hi = veneer;
            out.new_arena2_lo = static_cast<std::uint32_t>(end);
            return true;
        }
        if (mem2_why != nullptr) *mem2_why = reason;
        out.fell_back = true;
    }
    // MEM1: the code below the arena's top, the state at the MEM2 arena's
    // start, or its top with state_top_floor; state is written before the jump too,
    // so it stays out of this loader's MEM2 as the code in MEM2 does
    // (CodeRabbit CLI).
    const std::uint32_t base = in.arena1_hi >= code ? (in.arena1_hi - code) & ~31u : 0;
    BlobStatePlacement placed_state;
    const bool state_fits = plan_blob_state(in.arena2_lo, in.arena2_end, state, in.state_top_floor, placed_state);
    if (in.arena1_hi < code || base < in.mem1_floor || !state_fits ||
        in_loader(placed_state.base, placed_state.base + state)) {
        why = "no room (" + arenas + ")";
        out.fell_back = false;
        return false;
    }
    out.place = PadPlace::Mem1;
    out.code_base = base;
    out.state_base = placed_state.base;
    out.new_arena1_hi = base;
    out.new_arena2_lo = placed_state.new_arena2_lo;
    out.new_arena2_hi = placed_state.new_arena2_hi;
    return true;
}

bool lay_out_mem2_top_blob(std::uint32_t arena2_lo, std::uint32_t arena2_end, std::uint32_t loader_mem2_hi,
                           std::uint32_t code_bytes, std::uint32_t state_bytes, Mem2TopBlobLayout& out,
                           std::string& why) {
    out = Mem2TopBlobLayout{};
    const std::uint64_t bytes = static_cast<std::uint64_t>(code_bytes) + state_bytes;
    BlobStatePlacement placed;
    if (!plan_blob_top(arena2_lo, arena2_end, bytes, loader_mem2_hi, placed)) {
        why = "no room in the MEM2 arena (" + hex32(arena2_lo) + "-" + hex32(arena2_end) +
              ", this loader's memory ends at " + hex32(loader_mem2_hi) + ")";
        return false;
    }
    out.code_base = placed.base;
    out.state_base = placed.base + code_bytes;
    out.new_arena2_hi = placed.new_arena2_hi;
    return true;
}

bool search_patch_may_write(const MemoryPatch& p, const std::vector<MemoryRegion>& loaded, std::uint32_t start,
                            std::uint32_t bytes) {
    if (!p.search || p.value.empty() || bytes == 0) return false;
    const std::uint64_t end = std::uint64_t{start} + bytes;
    // The patcher tries only starts on the patch's alignment (find_pattern).
    const std::uint64_t stride = search_stride(p.align);
    for (const MemoryRegion& r : loaded) {
        if (p.original.size() > r.length) continue;
        const std::uint64_t first = (std::uint64_t{r.address} + stride - 1) / stride * stride;
        const std::uint64_t last = (std::uint64_t{r.address} + r.length - p.original.size()) / stride * stride;
        if (first > last) continue;
        const std::uint64_t reach = last + p.value.size();
        if (first < end && reach > start) return true;
    }
    return false;
}

bool pad_arenas_clear(const PadSpans& pad, std::uint32_t arena1_hi, std::uint32_t os_arena1_hi,
                      std::uint32_t arena2_lo, std::uint32_t arena2_hi, std::uint32_t ipc_hi) {
    if (pad.place == PadPlace::Off) return true;
    // Its part of MEM1 below the arena's top: the code on the fallback, the
    // veneers in MEM2 or the IPC buffer. At MEM2's top the veneers are in low
    // memory, outside any arena.
    const std::uint32_t mem1_part = pad.place == PadPlace::Mem1         ? pad.code_base
                                    : pad_jumps_at_arena_top(pad.place) ? pad.veneer
                                                                        : 0u;
    if (mem1_part != 0 && (arena1_hi > mem1_part || os_arena1_hi > mem1_part)) return false;
    // The SDK's heaps stop at the IPC buffer's end, and the game's own at the
    // MEM2 arena's, below the buffer.
    if (pad.place == PadPlace::Ipc) return ipc_hi <= pad.code_base && arena2_hi <= pad.code_base;
    if (pad.place == PadPlace::Mem2Top) return arena2_hi <= pad.code_base;
    if (pad.state_at_mem2_top) return arena2_hi <= pad.state_base;
    // The state is last at the bottom of MEM2 (after the code in MEM2).
    return std::uint64_t{arena2_lo} >= std::uint64_t{pad.state_base} + pad.state_bytes;
}

}  // namespace riftwii

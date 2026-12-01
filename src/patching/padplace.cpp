// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/padplace.hpp"

#include <cstdio>

#include "riftwii/checkedalloc.hpp"

namespace riftwii {

namespace {

std::uint32_t align_up(std::uint32_t n) { return (n + 31u) & ~31u; }

bool overlaps(std::uint32_t a, std::uint32_t a_end, std::uint32_t b, std::uint32_t b_end) {
    return a < b_end && b < a_end;
}

std::string hex(std::uint32_t n) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08x", static_cast<unsigned>(n));
    return buf;
}

// The BAT registers' SPR numbers (Broadway: IBAT4-7 and DBAT4-7 with HID4's
// extra BATs on, which every Wii SDK turns on).
constexpr unsigned kIbat4u = 560, kIbat4l = 561, kDbat4u = 568, kDbat4l = 569;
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
            const int low = mtspr_from(word_at(r, k), kDbat4l);
            if (low < 0) continue;
            // A set-up cut off by the range's start or end isn't one this
            // knows (CodeRabbit CLI). The scan goes on past it, to say
            // whether a data-only one is there too (CodeRabbit on #669).
            if (k == 0 || k + 5 >= count) {
                if (out.odd_at == 0) out.odd_at = r.address + static_cast<std::uint32_t>(k * 4);
                continue;
            }
            // DBAT4: upper cleared (rZ), lower (rL), upper (rU), then isync.
            const int zero = mtspr_from(word_at(r, k - 1), kDbat4u);
            const int upper = mtspr_from(word_at(r, k + 1), kDbat4u);
            const bool dbat = zero >= 0 && upper >= 0 && word_at(r, k + 2) == kIsync;
            // IBAT4 as DBAT4 (2006-2008): rZ, rL, rU.
            const bool same = dbat && mtspr_from(word_at(r, k + 3), kIbat4u) == zero &&
                              mtspr_from(word_at(r, k + 4), kIbat4l) == low &&
                              mtspr_from(word_at(r, k + 5), kIbat4u) == upper;
            // IBAT4 cleared (2009 on): rZ, rZ, isync.
            const bool cleared = dbat && !same &&
                                 mtspr_from(word_at(r, k + 3), kIbat4u) == zero &&
                                 mtspr_from(word_at(r, k + 4), kIbat4l) == zero && word_at(r, k + 5) == kIsync;
            Mem2CodeSite site;
            site.window_at = r.address + static_cast<std::uint32_t>((k - 1) * 4);
            for (unsigned i = 0; i < Mem2CodeSite::kWindowWords; ++i) site.window[i] = word_at(r, k - 1 + i);
            site.at = r.address + static_cast<std::uint32_t>((k + 3) * 4);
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
                site.patched[0] = mtspr(kIbat4l, static_cast<unsigned>(low));
                site.patched[1] = mtspr(kIbat4u, static_cast<unsigned>(upper));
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
    // veneers at the MEM1 arena's top. Without code from MEM2 (Ghostbusters)
    // there is nowhere left.
    if (in.code_build) return PadPlace::Mem2Top;
    if (in.clears_mem1_top) return in.runs_no_mem2_code ? PadPlace::Off : PadPlace::Mem2Top;
    if (in.runs_no_mem2_code || in.mem1_asked) return PadPlace::Mem1;
    return PadPlace::Mem2;
}

const char* pad_place_name(PadPlace place) {
    switch (place) {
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
    const std::string arenas = "MEM1 arena top " + hex(in.arena1_hi) + ", floor " + hex(in.mem1_floor) +
                               "; MEM2 arena " + hex(in.arena2_lo) + "-" + hex(in.arena2_end);
    if (in.place == PadPlace::Off) {
        why = "the game clears the top of MEM1 and runs no code from MEM2";
        return false;
    }
    if (in.place == PadPlace::Mem2Top) {
        // Code and state together below the arena's end, which comes down;
        // above this loader's MEM2, or the loader would overwrite them before
        // the jump, and above the arena's start, the game's heap.
        const std::uint64_t bytes = static_cast<std::uint64_t>(code) + state;
        const std::uint32_t base = in.arena2_end >= bytes ? (in.arena2_end - static_cast<std::uint32_t>(bytes)) & ~31u : 0;
        const bool above_loader = in.loader_mem2_hi == 0 || base >= in.loader_mem2_hi;
        if (in.low_veneers == 0) {
            // Not a matter of room: the planner had no low-memory place for
            // the jumps (CodeRabbit on #669).
            why = "no place in low memory for its jumps";
            return false;
        }
        if (in.arena2_end < bytes || base < align_up(in.arena2_lo) || !above_loader) {
            why = "no room in the MEM2 arena (" + hex(in.arena2_lo) + "-" + hex(in.arena2_end) +
                  ", this loader's memory ends at " + hex(in.loader_mem2_hi) + ")";
            return false;
        }
        out.place = PadPlace::Mem2Top;
        out.code_base = base;
        out.state_base = base + code;
        out.veneer = in.low_veneers;
        out.new_arena1_hi = in.arena1_hi;
        out.new_arena2_lo = in.arena2_lo;
        out.new_arena2_hi = base;
        return true;
    }
    if (in.place == PadPlace::Mem2) {
        // Code then state at the MEM2 arena's start, which goes up; the
        // veneers just below the MEM1 arena's top, which comes down by them.
        const std::uint32_t base = align_up(in.arena2_lo);
        const std::uint64_t end = static_cast<std::uint64_t>(base) + code + state;
        const std::uint32_t veneer = in.arena1_hi >= kPadVeneerRoom ? (in.arena1_hi - kPadVeneerRoom) & ~31u : 0;
        std::string reason;
        if (end > in.arena2_end) {
            reason = "no room in the MEM2 arena (" + hex(in.arena2_lo) + "-" + hex(in.arena2_end) + ")";
        } else if (in_loader(base, static_cast<std::uint32_t>(end))) {
            reason = "the MEM2 arena's start is this loader's memory (" + hex(in.loader_mem2_lo) + "-" +
                     hex(in.loader_mem2_hi) + ")";
        } else if (veneer == 0 || veneer < in.mem1_floor) {
            reason = "no room for its jumps at the MEM1 arena's top (" + hex(in.arena1_hi) + ", floor " +
                     hex(in.mem1_floor) + ")";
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
    // start, as before the move; that state is written before the jump too,
    // so it stays out of this loader's MEM2 as the code in MEM2 does
    // (CodeRabbit CLI).
    const std::uint32_t base = in.arena1_hi >= code ? (in.arena1_hi - code) & ~31u : 0;
    const std::uint32_t state_base = align_up(in.arena2_lo);
    const std::uint64_t state_end = static_cast<std::uint64_t>(state_base) + state;
    if (in.arena1_hi < code || base < in.mem1_floor || state_end > in.arena2_end ||
        in_loader(state_base, static_cast<std::uint32_t>(state_end))) {
        why = "no room (" + arenas + ")";
        out.fell_back = false;
        return false;
    }
    out.place = PadPlace::Mem1;
    out.code_base = base;
    out.state_base = state_base;
    out.new_arena1_hi = base;
    out.new_arena2_lo = static_cast<std::uint32_t>(state_end);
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

const MemoryPatch* pack_exposes_pad_arena(const std::vector<MemoryPatch>& patches, PadPlace place,
                                          std::uint32_t pad_lo, std::uint32_t pad_hi,
                                          const std::vector<MemoryRegion>& loaded) {
    const bool at_top = place == PadPlace::Mem2Top;
    const std::uint32_t word_at = at_top ? kMem2ArenaEndWord : kMem2ArenaStartWord;
    const std::uint64_t word_end = std::uint64_t{word_at} + 4;
    // At MEM2's top the arena must still end below the pad code; elsewhere
    // it must still start past its state.
    const auto exposes = [&](std::uint32_t value) { return at_top ? value > pad_lo : value < pad_hi; };
    // What the word may hold so far: RiftWii's own value to start with
    // (never exposing, its exact number not needed), then a known value, or
    // anything once a write can't be settled.
    bool known = false;
    std::uint32_t exact = 0;
    bool may_expose = false;
    const MemoryPatch* culprit = nullptr;
    const auto may_leave = [&](const MemoryPatch& p, std::uint32_t value) {
        // The write may or may not go in: the word holds either.
        known = false;
        if (exposes(value)) {
            may_expose = true;
            culprit = &p;
        }
    };
    const auto unknown = [&](const MemoryPatch& p) {
        known = false;
        may_expose = true;
        culprit = &p;
    };
    for (const MemoryPatch& p : patches) {
        if (p.ocarina || p.value.empty()) continue;
        if (p.search) {
            if (search_patch_may_write(p, loaded, word_at, 4)) unknown(p);
            continue;
        }
        if (!p.has_offset) continue;
        const std::uint64_t start = memory_patch_target(p);
        const std::uint64_t end = start + p.value.size();
        if (end <= word_at || start >= word_end) continue;
        if (start > word_at || end < word_end) {
            unknown(p);
            continue;
        }
        const std::size_t k = static_cast<std::size_t>(word_at - start);
        const auto word = [k](const std::vector<std::uint8_t>& bytes) {
            return (std::uint32_t{bytes[k]} << 24) | (std::uint32_t{bytes[k + 1]} << 16) |
                   (std::uint32_t{bytes[k + 2]} << 8) | bytes[k + 3];
        };
        const std::uint32_t value = word(p.value);
        if (p.original.empty()) {
            known = true;
            exact = value;
            may_expose = exposes(value);
            culprit = may_expose ? &p : nullptr;
            continue;
        }
        // A guard that doesn't read the word can't be settled here.
        if (p.original.size() < k + 4) {
            may_leave(p, value);
            continue;
        }
        const std::uint32_t original = word(p.original);
        const bool can_match = known ? original == exact : (may_expose || !exposes(original));
        if (!can_match) continue;
        // Sure to go in only where the guard reads nothing but the word and
        // the word's value is known.
        const bool sure = known && p.original.size() == 4 && p.value.size() == 4;
        if (sure) {
            exact = value;
            may_expose = exposes(value);
            culprit = may_expose ? &p : nullptr;
        } else {
            may_leave(p, value);
        }
    }
    return may_expose ? culprit : nullptr;
}

}  // namespace riftwii

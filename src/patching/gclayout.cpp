// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gclayout.hpp"

#include <algorithm>

namespace riftwii {

GcMem2Plan plan_gc_mem2(std::uint32_t card_bytes, std::uint32_t body_bytes, bool rvz) {
    const auto aligned = [](std::uint64_t bytes) { return (bytes + 31) & ~std::uint64_t{31}; };
    const std::uint64_t body = kGcCardBase + aligned(card_bytes);
    const std::uint64_t data = body + aligned(body_bytes);
    const std::uint64_t cache = data + kGcMem2DataMax;
    const std::uint64_t restart = cache + (rvz ? kGcRvzCacheMax : 0);
    if (body_bytes == 0 || restart + kGcRestartStackBytes >= kGcRestartEnd) return {};

    GcMem2Plan plan;
    plan.body = static_cast<std::uint32_t>(body);
    plan.data = static_cast<std::uint32_t>(data);
    plan.cache = static_cast<std::uint32_t>(cache);
    plan.restart = static_cast<std::uint32_t>(restart);
    plan.restart_bytes = kGcRestartEnd - plan.restart;
    return plan;
}

namespace {

constexpr std::uint32_t kMem1Start = 0x80000000;
constexpr std::uint32_t kMem1End = 0x81800000;
constexpr std::uint32_t kBlr = 0x4E800020;

bool in_mem1(std::uint32_t address) { return address >= kMem1Start && address <= kMem1End; }

// `lis rD,value` (addis rD,0,value): the upper half it loads, or -1.
std::int64_t lis_value(std::uint32_t word, std::uint32_t rd) {
    const std::uint32_t lis = 0x3C000000 | (rd << 21);
    if ((word & 0xFFFF0000) != lis) return -1;
    return static_cast<std::int64_t>(word & 0xFFFF) << 16;
}

// `ori rD,rD,low` or `addi rD,rD,low` after a `lis rD,high`: the whole
// value, or -1 when `word` is neither.
std::int64_t lower_half(std::uint32_t high, std::uint32_t word, std::uint32_t rd) {
    const std::uint32_t ori = 0x60000000 | (rd << 21) | (rd << 16);
    const std::uint32_t addi = 0x38000000 | (rd << 21) | (rd << 16);
    if ((word & 0xFFFF0000) == ori) return high | (word & 0xFFFF);
    if ((word & 0xFFFF0000) == addi) {
        const std::int32_t low = static_cast<std::int16_t>(word & 0xFFFF);
        return static_cast<std::uint32_t>(high + low);
    }
    return -1;
}

// The `lis r1` and `ori r1,r1` (or `addi r1,r1`) pair in the function at
// `start`, up to its first blr. __init_registers zeroes the other
// registers between them in some SDKs, so the lower half may come a few
// instructions after the upper one.
GcStackTop stack_top_in(const GcCodeReader& read, std::uint32_t start, std::uint32_t max_words) {
    GcStackTop found;
    std::int64_t high = -1;
    for (std::uint32_t i = 0; i < max_words; ++i) {
        const std::uint32_t at = start + 4 * i;
        std::uint32_t word = 0;
        if (!read(at, word) || word == kBlr) break;
        const std::int64_t upper = lis_value(word, 1);
        if (upper >= 0) {
            high = upper;
            continue;
        }
        if (high < 0) continue;
        const std::int64_t whole = lower_half(static_cast<std::uint32_t>(high), word, 1);
        if (whole < 0) continue;
        const std::uint32_t top = static_cast<std::uint32_t>(whole);
        if (!in_mem1(top)) return found;
        found.address = top;
        found.set_at = at;
        return found;
    }
    return found;
}

}  // namespace

GcStackTop find_gc_stack_top(const GcCodeReader& read, std::uint32_t entry) {
    // __start itself first (a game may set r1 there), then each function
    // its first instructions call: __init_registers is the first.
    constexpr std::uint32_t kStartWords = 48;
    constexpr std::uint32_t kCalleeWords = 96;
    for (std::uint32_t i = 0; i < kStartWords; ++i) {
        const std::uint32_t at = entry + 4 * i;
        std::uint32_t word = 0;
        if (!read(at, word)) break;
        std::int64_t high = lis_value(word, 1);
        if (high >= 0) {
            const GcStackTop direct = stack_top_in(read, at, 8);
            if (direct.address != 0) return direct;
            continue;
        }
        const bool is_bl = (word & 0xFC000003) == 0x48000001;
        if (!is_bl) continue;
        std::int32_t offset = static_cast<std::int32_t>(word & 0x03FFFFFC);
        if (offset & 0x02000000) offset -= 0x04000000;
        const std::uint32_t callee = at + static_cast<std::uint32_t>(offset);
        const GcStackTop in_callee = stack_top_in(read, callee, kCalleeWords);
        if (in_callee.address != 0) return in_callee;
    }
    return GcStackTop{};
}

std::uint32_t find_gc_arena_lo(const GcCodeReader& read, const std::vector<GcTextRange>& text) {
    for (const GcTextRange& range : text) {
        for (std::uint32_t at = range.start; at + 20 <= range.end; at += 4) {
            std::uint32_t load = 0;
            if (!read(at, load)) continue;
            // lwz rD,0x30(rA): the boot info's arenaLo (rA holds 0x80000000).
            const bool is_lwz_30 = (load >> 26) == 32 && (load & 0xFFFF) == 0x30;
            if (!is_lwz_30) continue;
            const std::uint32_t rd = (load >> 21) & 31;
            std::uint32_t compare = 0, branch = 0, upper = 0, lower = 0;
            if (!read(at + 4, compare) || !read(at + 8, branch) || !read(at + 12, upper) || !read(at + 16, lower))
                continue;
            const bool is_cmplwi_0 = compare == (0x28000000 | (rd << 16));
            const bool is_bc = (branch >> 26) == 16;
            if (!is_cmplwi_0 || !is_bc) continue;
            const std::int64_t high = lis_value(upper, rd);
            if (high < 0) continue;
            const std::int64_t whole = lower_half(static_cast<std::uint32_t>(high), lower, rd);
            if (whole < 0 || !in_mem1(static_cast<std::uint32_t>(whole))) continue;
            return static_cast<std::uint32_t>(whole);
        }
    }
    return 0;
}

std::uint32_t find_gc_unhandled_exception(const GcCodeReader& read, const std::vector<GcTextRange>& text,
                                          std::uint32_t text_addr) {
    if (text_addr == 0) return 0;
    auto function_start_of = [&](std::uint32_t at) -> std::uint32_t {
        std::uint32_t word = 0;
        for (std::uint32_t a = at - 4; at - a < 0x400 && read(a, word); a -= 4) {
            if (word == kBlr) return a + 4;
        }
        return 0;
    };
    for (const GcTextRange& range : text) {
        for (std::uint32_t a = range.start; a + 4 <= range.end; a += 4) {
            std::uint32_t w = 0;
            if (!read(a, w) || (w & 0xFC1F0000u) != 0x3C000000u) continue;  // lis rX,hi
            const std::uint32_t reg = (w >> 21) & 31u;
            for (std::uint32_t b = a + 4; b <= a + 40; b += 4) {
                std::uint32_t add = 0;
                if (!read(b, add) || add == kBlr) break;
                if ((add >> 26) != 14u || ((add >> 16) & 31u) != reg) continue;  // addi rY,rX,lo
                const std::uint32_t base =
                    (w << 16) + static_cast<std::uint32_t>(static_cast<std::int16_t>(add & 0xFFFFu));
                if (base > text_addr || text_addr - base >= 0x200u) break;
                const std::uint32_t held = (add >> 21) & 31u;
                // A match whose start can't be found (no blr before it) is
                // skipped, not the end of the search (CodeRabbit on #761).
                if (base == text_addr && held == 3u) {
                    const std::uint32_t start = function_start_of(a);
                    if (start != 0) return start;
                    break;
                }
                const std::uint32_t wanted =
                    (14u << 26) | (3u << 21) | (held << 16) | (text_addr - base);  // addi r3,rY,off
                for (std::uint32_t c = b + 4; c < b + 0x300u; c += 4) {
                    std::uint32_t use = 0;
                    if (!read(c, use) || use == kBlr) break;
                    if (use == wanted) {
                        const std::uint32_t start = function_start_of(a);
                        if (start != 0) return start;
                        break;
                    }
                }
                break;
            }
        }
    }
    return 0;
}

GcMem1Plan plan_gc_mem1(std::uint32_t fst_addr, std::vector<GcMem1Piece>& pieces, std::uint32_t bi2_bytes) {
    GcMem1Plan plan;
    plan.di_regs = ((fst_addr - kGcDiRegsBytes - 0x6000) & ~0xFFFFu) + 0x6000;
    const std::uint32_t upper_floor = plan.di_regs + kGcDiRegsBytes;
    // The FST's address comes from the disc header's room words, which a
    // disc may leave at 0 or anything (gclayout.hpp): under MEM1 or under
    // the stand-in the subtractions above wrap, and the wrapped layout
    // used to pass the caller's ordering checks with pieces at 0xFFFFxxxx.
    // Refuse it, with an arena top no caller accepts, instead. An address
    // below MEM1 (0x7000 gives a stand-in at 0x6000) or at its very start
    // (the stand-in wraps to 0x7FFF6000) is refused too.
    if (!in_mem1(fst_addr) || fst_addr == kMem1End ||
        plan.di_regs < kMem1Start || upper_floor > fst_addr) {
        return plan;
    }
    std::uint32_t upper_next = fst_addr;      // the room between the stand-in and the FST
    std::uint32_t lower_next = plan.di_regs;  // and from the stand-in down
    for (GcMem1Piece& piece : pieces) {
        const std::uint32_t above = (upper_next - piece.bytes) & ~31u;
        const bool fits_above = upper_next - upper_floor >= piece.bytes && above >= upper_floor;
        if (fits_above) {
            piece.address = above;
            upper_next = above;
        } else {
            piece.address = (lower_next - piece.bytes) & ~31u;
            lower_next = piece.address;
        }
    }
    plan.bi2 = (lower_next - bi2_bytes) & ~31u;
    plan.arena_hi = plan.bi2;
    return plan;
}

GcMem1Plan plan_gc_mem1_bottom(std::uint32_t fst_addr, std::uint32_t arena_lo, std::uint32_t stack_top,
                               const std::vector<GcAddressRange>& occupied, std::vector<GcMem1Piece>& pieces,
                               std::uint32_t bi2_bytes, std::uint32_t bi2_arg_offset) {
    if (!in_mem1(fst_addr) || fst_addr == kMem1End || !in_mem1(arena_lo) || !in_mem1(stack_top)) return {};

    const std::uint32_t start = (std::max(arena_lo, stack_top) + 31u) & ~31u;
    std::uint32_t limit = fst_addr & ~31u;
    std::uint32_t bi2 = 0;
    if (bi2_arg_offset != 0) {
        // A copy below the raised ArenaLo would let __start set ArenaHi
        // below ArenaLo and make the SDK's arena clear wrap around MEM1.
        if ((bi2_arg_offset & 3u) != 0 || bi2_arg_offset >= bi2_bytes || bi2_bytes > limit - kMem1Start)
            return {};
        bi2 = (limit - bi2_bytes) & ~31u;
        limit = bi2;
    }
    for (const GcAddressRange& range : occupied) {
        if (range.start >= range.end) continue;
        if (bi2 != 0 && range.start < fst_addr && range.end > bi2) return {};
        if (range.end <= start || range.start >= limit) continue;
        if (range.start <= start) return {};
        limit = range.start & ~31u;
    }

    constexpr std::uint32_t kDiOffset = 0x6000;
    constexpr std::uint32_t kDiStride = 0x10000;
    std::uint32_t di_regs = (start & ~(kDiStride - 1)) + kDiOffset;
    if (di_regs < start) di_regs += kDiStride;
    if (di_regs > limit || kGcDiRegsBytes > limit - di_regs) return {};

    std::uint32_t lower_next = start;
    std::uint32_t upper_next = di_regs + kGcDiRegsBytes;
    auto take = [&](std::uint32_t bytes) -> std::uint32_t {
        if (bytes == 0) return 0;
        if (bytes <= di_regs - lower_next) {
            const std::uint32_t address = lower_next;
            lower_next = (address + bytes + 31u) & ~31u;
            return address;
        }
        if (bytes > limit - upper_next) return 0;
        const std::uint32_t address = upper_next;
        upper_next = (address + bytes + 31u) & ~31u;
        return address;
    };
    if (bi2 == 0) {
        bi2 = take(bi2_bytes);
        if (bi2 == 0) return {};
    }
    std::vector<std::uint32_t> addresses;
    addresses.reserve(pieces.size());
    for (const GcMem1Piece& piece : pieces) {
        const std::uint32_t address = take(piece.bytes);
        if (address == 0 && piece.bytes != 0) return {};
        addresses.push_back(address);
    }
    for (std::size_t i = 0; i < pieces.size(); ++i) pieces[i].address = addresses[i];

    GcMem1Plan plan;
    plan.di_regs = di_regs;
    plan.bi2 = bi2;
    plan.arena_hi = fst_addr;
    plan.arena_lo = upper_next;
    plan.bottom_start = start;
    return plan;
}

}  // namespace riftwii

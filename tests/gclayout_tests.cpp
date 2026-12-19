// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The GameCube loader's MEM1 layout: the game's stack top found in a
// synthetic __init_registers (as Mario Golf's and Mario Power Tennis's
// set it, at the top of MEM1, and as Super Mario Sunshine's SDK sets it,
// after the sections), the SDK's ArenaLo found in a synthetic OSInit, and
// RiftWii's MEM1 pieces packed at either end of the arena around the DI stand-in.
#include "riftwii/gclayout.hpp"

#include <cstdint>
#include <iostream>
#include <map>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (0x" << std::hex << (a) << " != 0x" << (b) << std::dec << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

void packs_the_body_before_the_buffers_and_restart() {
    const auto iso = plan_gc_mem2(0x20020C, 0x12601, false);
    EXPECT_EQ(iso.body, 0x91200220u);
    EXPECT_EQ(iso.data, iso.body + 0x12620u);
    EXPECT_EQ(iso.restart, iso.data + kGcMem2DataMax);
    EXPECT_EQ(iso.restart + iso.restart_bytes, kGcRestartEnd);

    const auto rvz = plan_gc_mem2(0x1061000, 0x18000, true);
    EXPECT_EQ(rvz.body, 0x92061000u);
    EXPECT_EQ(rvz.cache, rvz.data + kGcMem2DataMax);
    EXPECT_EQ(rvz.restart, rvz.cache + kGcRvzCacheMax);
    EXPECT_TRUE(rvz.restart_bytes > kGcRestartStackBytes);
    EXPECT_EQ(rvz.restart + rvz.restart_bytes, kGcRestartEnd);
    EXPECT_EQ(plan_gc_mem2(0, 0, false).body, 0u);
    EXPECT_EQ(plan_gc_mem2(0xFFFFFFFFu, 32, false).body, 0u);
    EXPECT_EQ(plan_gc_mem2(32, 0xFFFFFFFFu, true).body, 0u);
    EXPECT_EQ(plan_gc_mem2(0x01A00000, 32, true).body, 0u);
}

// A game's text, word by word.
struct Text {
    std::map<std::uint32_t, std::uint32_t> words;
    void put(std::uint32_t address, std::initializer_list<std::uint32_t> list) {
        for (std::uint32_t w : list) {
            words[address] = w;
            address += 4;
        }
    }
    GcCodeReader reader() const {
        return [this](std::uint32_t address, std::uint32_t& word) {
            auto found = words.find(address);
            if (found == words.end()) return false;
            word = found->second;
            return true;
        };
    }
};

std::uint32_t bl(std::uint32_t from, std::uint32_t to) { return 0x48000001 | ((to - from) & 0x03FFFFFC); }

constexpr std::uint32_t kEntry = 0x80003154;
constexpr std::uint32_t kInitRegisters = 0x80003304;

// __start: bl __init_registers, bl __init_hardware, li r0,-1, stwu r1,-8(r1).
void put_start(Text& text) {
    text.put(kEntry, {bl(kEntry, kInitRegisters), bl(kEntry + 4, 0x80003400), 0x3800FFFF, 0x9421FFF8});
    text.put(0x80003400, {0x4E800020});
}

void finds_a_stack_at_the_top_of_mem1() {
    Text text;
    put_start(text);
    // Mario Golf's __init_registers: registers zeroed, then
    // lis r1,0x817d; ori r1,r1,0xc000; lis r2; ori r2; lis r13; ori r13; blr.
    text.put(kInitRegisters, {0x38000000, 0x38600000, 0x38800000, 0x3C20817D, 0x6021C000, 0x3C408031, 0x6042A000,
                              0x3DA08031, 0x61AD8000, 0x4E800020});
    const GcStackTop top = find_gc_stack_top(text.reader(), kEntry);
    EXPECT_EQ(top.address, 0x817dc000u);
    EXPECT_EQ(top.set_at, kInitRegisters + 16);
}

void finds_a_stack_after_the_sections() {
    Text text;
    put_start(text);
    // Super Mario Sunshine's SDK: lis r1,0x8042; ori r1,r1,0x77e8.
    text.put(kInitRegisters, {0x3C208042, 0x602177E8, 0x4E800020});
    EXPECT_EQ(find_gc_stack_top(text.reader(), kEntry).address, 0x804277e8u);
}

void finds_an_addi_lower_half() {
    Text text;
    put_start(text);
    // lis r1,0x8043; addi r1,r1,-0x7000 (0x80429000), the other spelling.
    text.put(kInitRegisters, {0x3C208043, 0x38219000, 0x4E800020});
    EXPECT_EQ(find_gc_stack_top(text.reader(), kEntry).address, 0x80429000u);
}

void finds_a_stack_set_in_start() {
    Text text;
    text.put(kEntry, {0x3C20817F, 0x60210000, bl(kEntry + 8, 0x80003400)});
    text.put(0x80003400, {0x4E800020});
    EXPECT_EQ(find_gc_stack_top(text.reader(), kEntry).address, 0x817f0000u);
}

void ignores_what_is_not_the_pair() {
    Text text;
    put_start(text);
    // An epilogue's addi r1,r1,0x18 with no lis r1 before it, then blr:
    // the stack top stays unknown.
    text.put(kInitRegisters, {0x38210018, 0x4E800020});
    EXPECT_EQ(find_gc_stack_top(text.reader(), kEntry).address, 0u);
    // A value outside MEM1 is no stack top either.
    Text outside;
    put_start(outside);
    outside.put(kInitRegisters, {0x3C20CC00, 0x60210000, 0x4E800020});
    EXPECT_EQ(find_gc_stack_top(outside.reader(), kEntry).address, 0u);
    // No code at the entry point.
    EXPECT_EQ(find_gc_stack_top(Text{}.reader(), kEntry).address, 0u);
}

void finds_the_arena_lo() {
    Text text;
    // Elsewhere: lwz r3,0x30(r31); cmplwi r3,0; beq; a call (not OSInit).
    text.put(0x800bb1b4, {0x807F0030, 0x28030000, 0x41820020, 0x48207DF1, 0x7C641B78});
    // OSInit: lwz r3,0x30(r30); cmplwi r3,0; bne; lis r3,0x817e; ori r3,r3,0x0000.
    text.put(0x80341e68, {0x807E0030, 0x28030000, 0x40820010, 0x3C60817E, 0x60630000, 0x4800152D});
    const std::vector<GcTextRange> ranges = {{0x800bb000, 0x800bb200}, {0x80341e00, 0x80341f00}};
    EXPECT_EQ(find_gc_arena_lo(text.reader(), ranges), 0x817e0000u);
    // Super Mario Sunshine's SDK: lis r3,0x8042; ori r3,r3,0xd380.
    Text sunshine;
    sunshine.put(0x80341e68, {0x807E0030, 0x28030000, 0x40820010, 0x3C608042, 0x6063D380});
    EXPECT_EQ(find_gc_arena_lo(sunshine.reader(), {{0x80341e68, 0x80341e7c}}), 0x8042d380u);
    EXPECT_EQ(find_gc_arena_lo(Text{}.reader(), {{0x80341e68, 0x80341e7c}}), 0u);
}

void packs_under_the_fst() {
    // Super Mario Eclipse's FST at 0x817fcee0: the stand-in at 0x817f6000,
    // the small pieces above it, the blob under it.
    std::vector<GcMem1Piece> pieces = {{0x5d00, 0}, {0x440, 0}, {0x100, 0}, {0x100, 0}, {0x40, 0}};
    const GcMem1Plan plan = plan_gc_mem1(0x817fcee0, pieces, 0x2000);
    EXPECT_EQ(plan.di_regs, 0x817f6000u);
    EXPECT_EQ(pieces[0].address, 0x817f71e0u);
    for (const GcMem1Piece& p : pieces) {
        const bool clear_of_di = p.address + p.bytes <= plan.di_regs || p.address >= plan.di_regs + kGcDiRegsBytes;
        EXPECT_TRUE(clear_of_di);
        EXPECT_TRUE(p.address + p.bytes <= 0x817fcee0u);
        EXPECT_TRUE(p.address >= plan.bi2 + 0x2000);
        EXPECT_EQ(p.address & 31u, 0u);
    }
    // No two pieces overlap.
    for (std::size_t i = 0; i < pieces.size(); ++i)
        for (std::size_t j = i + 1; j < pieces.size(); ++j) {
            const bool apart = pieces[i].address + pieces[i].bytes <= pieces[j].address ||
                               pieces[j].address + pieces[j].bytes <= pieces[i].address;
            EXPECT_TRUE(apart);
        }
    EXPECT_EQ(plan.arena_hi, plan.bi2);
}

void leaves_mario_golf_its_arena() {
    // Mario Golf's stack top and ArenaLo at 0x817dc000, with an FST of
    // 0x10000 bytes: everything of RiftWii's in MEM1 fits above it.
    std::vector<GcMem1Piece> pieces = {{0x5d00, 0}, {0x440, 0}, {0x100, 0}, {0x100, 0}, {0x40, 0}};
    const GcMem1Plan plan = plan_gc_mem1(0x817f0000, pieces, 0x2000);
    EXPECT_EQ(plan.di_regs, 0x817e6000u);
    EXPECT_TRUE(plan.arena_hi >= 0x817dc000u);
    // The old layout's 0x2c000 would not have fitted; what is left over
    // stays the game's.
    EXPECT_TRUE(plan.arena_hi - 0x817dc000u >= 0x2000u);
}

void refuses_an_fst_address_outside_mem1() {
    // A header's FST-max word near 2 GiB leaves the FST's address at 0x20:
    // the subtractions wrap, and the layout used to put the pieces at
    // 0xFFFFxxxx with an arena top the loader's ordering checks passed.
    std::vector<GcMem1Piece> pieces = {{0x5d00, 0}, {0x440, 0}, {0x100, 0}, {0x100, 0}, {0x40, 0}};
    const GcMem1Plan plan = plan_gc_mem1(0x20, pieces, 0x2000);
    EXPECT_EQ(plan.arena_hi, 0u);
    for (const GcMem1Piece& p : pieces) EXPECT_EQ(p.address, 0u);
    // The exclusive endpoint is not an FST address either.
    std::vector<GcMem1Piece> endpoint = {{0x5d00, 0}, {0x440, 0}};
    EXPECT_EQ(plan_gc_mem1(0x81800000, endpoint, 0x2000).arena_hi, 0u);
    for (const GcMem1Piece& piece : endpoint) EXPECT_EQ(piece.address, 0u);
    // Past MEM1's top is refused the same way.
    std::vector<GcMem1Piece> high = {{0x5d00, 0}, {0x440, 0}};
    EXPECT_EQ(plan_gc_mem1(0x81800020, high, 0x2000).arena_hi, 0u);
    // Below MEM1 without any wrap (the stand-in lands at 0x6000), and at
    // MEM1's very start (the stand-in wraps below it): refused, nothing placed.
    for (const std::uint32_t fst : {0x7000u, 0x80000000u}) {
        std::vector<GcMem1Piece> low = {{0x5d00, 0}, {0x440, 0}};
        EXPECT_EQ(plan_gc_mem1(fst, low, 0x2000).arena_hi, 0u);
        for (const GcMem1Piece& p : low) EXPECT_EQ(p.address, 0u);
    }
}

void the_stand_in_ends_in_6000() {
    for (std::uint32_t fst = 0x817c0000; fst < 0x81800000; fst += 0x1320) {
        std::vector<GcMem1Piece> pieces = {{0x5d00, 0}, {0x440, 0}};
        const GcMem1Plan plan = plan_gc_mem1(fst, pieces, 0x2000);
        EXPECT_EQ(plan.di_regs & 0xFFFFu, 0x6000u);
        EXPECT_TRUE(plan.di_regs + kGcDiRegsBytes <= fst);
        EXPECT_TRUE(fst - plan.di_regs < 0x10000u + kGcDiRegsBytes);
    }
}

void packs_above_sonics_arena_start() {
    constexpr std::uint32_t fst = 0x817ede20;
    constexpr std::uint32_t arena_lo = 0x803c3460;
    constexpr std::uint32_t stack = 0x803c1450;
    constexpr std::uint32_t bi2_bytes = 0x2000;
    const std::vector<GcAddressRange> occupied = {{0x801de600, 0x803ae515}, {0x803ae520, 0x803b1460},
                                                 {0x80a00000, 0x81200000}};
    std::vector<GcMem1Piece> pieces = {{74368, 0}, {0x260, 0}, {0x100, 0}, {0x160, 0}, {0x40, 0}, {0, 0}};
    const GcMem1Plan plan = plan_gc_mem1_bottom(fst, arena_lo, stack, occupied, pieces, bi2_bytes, 0);
    EXPECT_EQ(plan.bottom_start, arena_lo);
    EXPECT_EQ(plan.bi2, arena_lo);
    EXPECT_EQ(plan.di_regs, 0x803c6000u);
    EXPECT_EQ(pieces.front().address, 0x803c6040u);
    EXPECT_EQ(pieces.back().address, 0u);
    EXPECT_EQ(plan.arena_lo, 0x803d82c0u);
    EXPECT_EQ(plan.arena_hi, fst);

    std::vector<GcAddressRange> placed = {{plan.bi2, plan.bi2 + bi2_bytes},
                                           {plan.di_regs, plan.di_regs + kGcDiRegsBytes}};
    for (const GcMem1Piece& piece : pieces) {
        if (piece.bytes == 0) continue;
        EXPECT_EQ(piece.address & 31u, 0u);
        placed.push_back({piece.address, piece.address + piece.bytes});
    }
    for (std::size_t i = 0; i < placed.size(); ++i) {
        EXPECT_TRUE(placed[i].start >= arena_lo && placed[i].start >= stack);
        EXPECT_TRUE(placed[i].end <= plan.arena_lo);
        for (std::size_t j = i + 1; j < placed.size(); ++j)
            EXPECT_TRUE(placed[i].end <= placed[j].start || placed[j].end <= placed[i].start);
    }
}

void packs_above_a_higher_stack() {
    constexpr std::uint32_t fst = 0x817ede20;
    for (const std::uint32_t stack : {0x803c5fffu, 0x803c6000u, 0x803c6001u}) {
        std::vector<GcMem1Piece> pieces = {{0x10000, 0}, {0x41, 0}};
        const GcMem1Plan plan = plan_gc_mem1_bottom(fst, 0x803c3460, stack, {}, pieces, 0x2000, 0);
        const std::uint32_t first_di = stack <= 0x803c6000 ? 0x803c6000 : 0x803d6000;
        EXPECT_EQ(plan.di_regs, first_di);
        EXPECT_EQ(plan.bottom_start, (stack + 31u) & ~31u);
        EXPECT_TRUE(plan.bi2 >= stack);
        EXPECT_TRUE(plan.bi2 + 0x2000 <= plan.di_regs || plan.bi2 >= plan.di_regs + kGcDiRegsBytes);
        for (const GcMem1Piece& piece : pieces) {
            EXPECT_TRUE(piece.address >= stack);
            EXPECT_TRUE(piece.address + piece.bytes <= plan.arena_lo);
        }
        EXPECT_EQ(plan.arena_lo & 31u, 0u);
        EXPECT_EQ(plan.arena_hi, fst);
    }
}

void refuses_bottom_collisions_and_bad_bounds() {
    constexpr std::uint32_t arena_lo = 0x803c3460;
    constexpr std::uint32_t stack = 0x803c1450;
    std::vector<GcMem1Piece> pieces = {{0x1000, 0}, {0x10000, 0}};
    for (const std::uint32_t fst : {0x803c3460u, 0x803c6020u, 0x803d6020u, 0x20u, 0x81800000u}) {
        const GcMem1Plan plan = plan_gc_mem1_bottom(fst, arena_lo, stack, {}, pieces, 0x2000, 0);
        EXPECT_EQ(plan.arena_hi, 0u);
        EXPECT_EQ(plan.arena_lo, 0u);
        for (const GcMem1Piece& piece : pieces) EXPECT_EQ(piece.address, 0u);
    }
    for (const GcAddressRange occupied : {GcAddressRange{0x803c3000, 0x803c4000},
                                          GcAddressRange{0x803c4000, 0x803c4020},
                                          GcAddressRange{0x803c9000, 0x803ca000}}) {
        const GcMem1Plan plan = plan_gc_mem1_bottom(0x817ede20, arena_lo, stack, {occupied}, pieces, 0x2000, 0);
        EXPECT_EQ(plan.arena_hi, 0u);
        for (const GcMem1Piece& piece : pieces) EXPECT_EQ(piece.address, 0u);
    }
    EXPECT_EQ(plan_gc_mem1_bottom(0x817ede20, 0, stack, {}, pieces, 0x2000, 0).arena_hi, 0u);
    EXPECT_EQ(plan_gc_mem1_bottom(0x817ede20, arena_lo, 0, {}, pieces, 0x2000, 0).arena_hi, 0u);
    pieces[1].bytes = 0xFFFFFFFF;
    EXPECT_EQ(plan_gc_mem1_bottom(0x817ede20, arena_lo, stack, {}, pieces, 0x2000, 0).arena_hi, 0u);
    for (const GcMem1Piece& piece : pieces) EXPECT_EQ(piece.address, 0u);
}

void leaves_bi2_arguments_above_the_bottom_reservation() {
    constexpr std::uint32_t fst = 0x817ede20;
    constexpr std::uint32_t arena_lo = 0x803c3460;
    constexpr std::uint32_t stack = 0x803c1450;
    constexpr std::uint32_t arg_offset = 0x1fcc;
    std::vector<GcMem1Piece> pieces = {{74368, 0}, {0x260, 0}};
    const GcMem1Plan plan = plan_gc_mem1_bottom(fst, arena_lo, stack, {}, pieces, 0x2000, arg_offset);
    EXPECT_EQ(plan.arena_hi, fst);
    EXPECT_EQ(plan.bi2, fst - 0x2000);
    const std::uint32_t startup_arena_hi = (plan.bi2 + arg_offset + 4) & ~31u;
    EXPECT_TRUE(startup_arena_hi >= plan.arena_lo && startup_arena_hi < fst);
    EXPECT_EQ(plan_gc_mem1_bottom(fst, arena_lo, stack, {{plan.bi2, fst}}, pieces, 0x2000, arg_offset).arena_hi, 0u);
    EXPECT_EQ(plan_gc_mem1_bottom(fst, arena_lo, stack, {}, pieces, 0x2000, 0x2000).arena_hi, 0u);
    EXPECT_EQ(plan_gc_mem1_bottom(0x803d7000, arena_lo, stack, {}, pieces, 0x2000, arg_offset).arena_hi, 0u);
    EXPECT_EQ(pieces.front().address, 0x803c6040u);
}

}  // namespace

// The libogc DI start slots are the last piece: empty for any other game,
// where the layout must be exactly the one without them, and for a libogc
// game as many 44-byte slots as it has sites, clear of everything else.
void places_the_di_slots_last() {
    const std::uint32_t fst = 0x817fcee0;
    std::vector<GcMem1Piece> without = {{0xf800, 0}, {0x260, 0}, {0x100, 0}, {0x160, 0}, {0x40, 0}};
    std::vector<GcMem1Piece> empty = without;
    empty.push_back({0, 0});
    const GcMem1Plan plain = plan_gc_mem1(fst, without, 0x2000);
    const GcMem1Plan with_empty = plan_gc_mem1(fst, empty, 0x2000);
    EXPECT_EQ(with_empty.arena_hi, plain.arena_hi);
    EXPECT_EQ(with_empty.di_regs, plain.di_regs);
    for (std::size_t i = 0; i < without.size(); ++i) EXPECT_EQ(empty[i].address, without[i].address);
    for (const std::uint32_t sites : {1u, 7u, 48u}) {
        std::vector<GcMem1Piece> pieces = without;
        pieces.push_back({sites * 44u, 0});
        const GcMem1Plan plan = plan_gc_mem1(fst, pieces, 0x2000);
        EXPECT_TRUE(plan.arena_hi != 0);
        EXPECT_EQ(pieces.back().address & 31u, 0u);
        for (std::size_t i = 0; i < pieces.size(); ++i) {
            const GcMem1Piece& p = pieces[i];
            EXPECT_TRUE(p.address + p.bytes <= fst);
            EXPECT_TRUE(p.address >= plan.bi2 + 0x2000);
            const bool clear_of_di = p.address + p.bytes <= plan.di_regs || p.address >= plan.di_regs + kGcDiRegsBytes;
            EXPECT_TRUE(clear_of_di);
            for (std::size_t j = i + 1; j < pieces.size(); ++j) {
                const bool apart = p.address + p.bytes <= pieces[j].address ||
                                   pieces[j].address + pieces[j].bytes <= p.address;
                EXPECT_TRUE(apart);
            }
        }
        // The slots cost the game at most their own bytes plus alignment.
        EXPECT_TRUE(plain.arena_hi - plan.arena_hi <= ((sites * 44u + 31u) & ~31u) + 32u);
    }
}

void finds_unhandled_exception_without_crossing_blr() {
    // 2001 SDK layout (Super Monkey Ball, GMBE8P): OSPanic and
    // __OSUnhandledException are adjacent and load the same .rodata string
    // block base (0x801e66d0) into r31. Scanning past OSPanic's blr used to
    // match __OSUnhandledException's `addi r3, r31, 0x7c` and hook OSPanic.
    const std::uint32_t base = 0x800c3c9c;
    const std::uint32_t text_addr = 0x801e674c;  // 0x801e66d0 + 0x7c
    const std::vector<std::uint32_t> words = {
        0x4E800020,  // 0x800c3c9c: previous function's blr
        0x7C0802A6,  // 0x800c3ca0: OSPanic start
        0x3CC0801E,  // lis r6, 0x801e
        0x3BE666D0,  // addi r31, r6, 0x66d0
        0x387F0000,  // addi r3, r31, 0
        0x4E800020,  // 0x800c3cb0: OSPanic blr
        0x7C0802A6,  // 0x800c3cb4: __OSUnhandledException start
        0x3C80801E,  // lis r4, 0x801e
        0x3BE466D0,  // addi r31, r4, 0x66d0
        0x387F007C,  // addi r3, r31, 0x7c ("Unhandled Exception %d")
        0x4E800020,  // __OSUnhandledException blr
    };
    const GcCodeReader reader = [&](std::uint32_t addr, std::uint32_t& out) -> bool {
        if (addr < base || (addr - base) % 4u != 0) return false;
        const std::size_t idx = (addr - base) / 4u;
        if (idx >= words.size()) return false;
        out = words[idx];
        return true;
    };
    const std::vector<GcTextRange> ranges = {{base, base + static_cast<std::uint32_t>(words.size() * 4u)}};
    EXPECT_EQ(find_gc_unhandled_exception(reader, ranges, text_addr), 0x800c3cb4u);
    EXPECT_EQ(find_gc_unhandled_exception(reader, ranges, 0u), 0u);
}

void unhandled_exception_search_skips_a_match_without_a_start() {
    // A match at the very start of the text has no blr before it, so its
    // function start is unknown: the search goes on to the next match
    // instead of giving up (CodeRabbit on #761).
    const std::uint32_t base = 0x80004000;
    const std::vector<std::uint32_t> words = {
        0x3C60801E,  // lis r3, 0x801e: no blr before it
        0x3863674C,  // addi r3, r3, 0x674c
        0x4E800020,  // blr
        0x7C0802A6,  // 0x8000400c: the next function
        0x3C60801E,  // lis r3, 0x801e
        0x3863674C,  // addi r3, r3, 0x674c
        0x4E800020,  // blr
    };
    const GcCodeReader reader = [&](std::uint32_t addr, std::uint32_t& out) -> bool {
        if (addr < base || (addr - base) % 4u != 0) return false;
        const std::size_t idx = (addr - base) / 4u;
        if (idx >= words.size()) return false;
        out = words[idx];
        return true;
    };
    const std::vector<GcTextRange> ranges = {{base, base + static_cast<std::uint32_t>(words.size() * 4u)}};
    EXPECT_EQ(find_gc_unhandled_exception(reader, ranges, 0x801e674cu), 0x8000400cu);
}

int main() {
    packs_the_body_before_the_buffers_and_restart();
    finds_a_stack_at_the_top_of_mem1();
    finds_a_stack_after_the_sections();
    finds_an_addi_lower_half();
    finds_a_stack_set_in_start();
    ignores_what_is_not_the_pair();
    finds_the_arena_lo();
    packs_under_the_fst();
    leaves_mario_golf_its_arena();
    refuses_an_fst_address_outside_mem1();
    the_stand_in_ends_in_6000();
    packs_above_sonics_arena_start();
    packs_above_a_higher_stack();
    refuses_bottom_collisions_and_bad_bounds();
    leaves_bi2_arguments_above_the_bottom_reservation();
    places_the_di_slots_last();
    finds_unhandled_exception_without_crossing_blr();
    unhandled_exception_search_skips_a_match_without_a_start();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "gclayout tests passed" << std::endl;
    return 0;
}

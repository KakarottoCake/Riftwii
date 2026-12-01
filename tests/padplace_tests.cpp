// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <iostream>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/padplace.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

PadPlace place_of(bool code_build, bool clears_mem1_top, bool runs_no_mem2_code, bool mem1_asked) {
    PadPlaceInput in;
    in.code_build = code_build;
    in.clears_mem1_top = clears_mem1_top;
    in.runs_no_mem2_code = runs_no_mem2_code;
    in.mem1_asked = mem1_asked;
    return choose_pad_place(in);
}

// A typical disc launch: the game's arenas with no runtime, and this
// loader's MEM2 from 0x90800000 to IOS's line.
PadLayoutInput disc(PadPlace place) {
    PadLayoutInput in;
    in.place = place;
    in.arena1_hi = 0x817FC000;
    in.mem1_floor = 0x81240000;
    in.arena2_lo = 0x90000800;
    in.arena2_end = 0x933E0000;
    in.loader_mem2_lo = 0x90800000;
    in.loader_mem2_hi = 0x92000000;
    in.code_bytes = 33568;  // the sideways stand-in's adapter build
    in.state_bytes = 2880;
    return in;
}

}  // namespace

// Fifteen hook sites, 16 bytes each, in a room of whole cache lines.
static void test_veneer_room() {
    EXPECT_EQ(kPadHookSites, 15u);
    EXPECT_EQ(kPadVeneerBytes, 240u);
    EXPECT_EQ(kPadVeneerRoom, 256u);
    EXPECT_EQ(kPadVeneerRoom % 32u, 0u);
    EXPECT_TRUE(kPadVeneerRoom >= kPadVeneerBytes);
}

static void test_choose() {
    // An ordinary game: MEM2.
    EXPECT_TRUE(place_of(false, false, false, false) == PadPlace::Mem2);
    // A code build keeps all of MEM1, whatever the game.
    EXPECT_TRUE(place_of(true, false, false, false) == PadPlace::Mem2Top);
    EXPECT_TRUE(place_of(true, false, true, true) == PadPlace::Mem2Top);
    // Resident Evil 4: clears MEM1's top, runs code from MEM2.
    EXPECT_TRUE(place_of(false, true, false, false) == PadPlace::Mem2Top);
    EXPECT_TRUE(place_of(false, true, false, true) == PadPlace::Mem2Top);  // MEM1 would be wiped
    // Ghostbusters: clears MEM1's top, runs no code from MEM2.
    EXPECT_TRUE(place_of(false, true, true, false) == PadPlace::Off);
    // A game that runs no code from MEM2 only, or the test switch: MEM1.
    EXPECT_TRUE(place_of(false, false, true, false) == PadPlace::Mem1);
    EXPECT_TRUE(place_of(false, false, false, true) == PadPlace::Mem1);
    EXPECT_EQ(std::string(pad_place_name(PadPlace::Mem2)), std::string("MEM2"));
    EXPECT_EQ(std::string(pad_place_name(PadPlace::Mem2Top)), std::string("MEM2's top"));
    EXPECT_EQ(std::string(pad_place_name(PadPlace::Mem1)), std::string("MEM1"));
    EXPECT_EQ(std::string(pad_place_name(PadPlace::Off)), std::string("off"));
}

// MEM2: code then state at the arena's start, the veneers just below the
// MEM1 arena's top, which comes down by them alone.
static void test_mem2() {
    const PadLayoutInput in = disc(PadPlace::Mem2);
    PadLayout out;
    std::string why, mem2_why;
    EXPECT_TRUE(lay_out_pad(in, out, why, &mem2_why));
    EXPECT_TRUE(out.place == PadPlace::Mem2);
    EXPECT_FALSE(out.fell_back);
    EXPECT_EQ(out.code_base, 0x90000800u);
    EXPECT_EQ(out.state_base, 0x90000800u + 33568u);
    EXPECT_EQ(out.new_arena2_lo, 0x90000800u + 33568u + 2880u);
    EXPECT_EQ(out.veneer, 0x817FC000u - kPadVeneerRoom);
    EXPECT_EQ(out.new_arena1_hi, out.veneer);
    EXPECT_EQ(in.arena1_hi - out.new_arena1_hi, kPadVeneerRoom);  // all the MEM1 it takes
    EXPECT_EQ(out.new_arena2_hi, 0u);
    // An unaligned arena start is aligned up first.
    PadLayoutInput odd = in;
    odd.arena2_lo = 0x90000804;
    EXPECT_TRUE(lay_out_pad(odd, out, why));
    EXPECT_EQ(out.code_base, 0x90000820u);
    // ...and an unaligned MEM1 top down.
    odd.arena1_hi = 0x817FC010;
    EXPECT_TRUE(lay_out_pad(odd, out, why));
    EXPECT_EQ(out.veneer, 0x817FBF00u);
    EXPECT_EQ(out.veneer % 32u, 0u);
}

// No room in MEM2 (or MEM2 the loader's): the MEM1 placement, as before
// the move, with the reason MEM2 was given up.
static void test_mem2_falls_back() {
    PadLayoutInput in = disc(PadPlace::Mem2);
    in.arena2_end = in.arena2_lo + 33568 + 2880 - 32;  // the state fits, code and state don't
    PadLayout out;
    std::string why, mem2_why;
    EXPECT_TRUE(lay_out_pad(in, out, why, &mem2_why));
    EXPECT_TRUE(out.place == PadPlace::Mem1);
    EXPECT_TRUE(out.fell_back);
    EXPECT_TRUE(mem2_why.find("no room in the MEM2 arena") != std::string::npos);
    EXPECT_EQ(out.code_base, (0x817FC000u - 33568u) & ~31u);
    EXPECT_EQ(out.state_base, 0x90000800u);
    EXPECT_EQ(out.veneer, 0u);
    EXPECT_EQ(out.new_arena1_hi, out.code_base);
    EXPECT_EQ(out.new_arena2_lo, 0x90000800u + 2880u);

    // The MEM2 arena's start inside this loader's MEM2 (a runtime's data
    // pushed it past 0x90800000): never written before the jump.
    in = disc(PadPlace::Mem2);
    in.arena2_lo = 0x907FC000;
    EXPECT_TRUE(lay_out_pad(in, out, why, &mem2_why));
    EXPECT_TRUE(out.fell_back);
    EXPECT_TRUE(mem2_why.find("this loader's memory") != std::string::npos);

    // No room for the veneers at the MEM1 arena's top.
    in = disc(PadPlace::Mem2);
    in.mem1_floor = in.arena1_hi - 128;
    EXPECT_TRUE(lay_out_pad(in, out, why, &mem2_why) == false);  // nor for the code in MEM1
    EXPECT_TRUE(why.find("no room (MEM1 arena top 0x817fc000") != std::string::npos);
    in.code_bytes = 64;
    EXPECT_TRUE(lay_out_pad(in, out, why, &mem2_why));
    EXPECT_TRUE(out.fell_back);
    EXPECT_TRUE(mem2_why.find("jumps at the MEM1 arena's top") != std::string::npos);
}

// The MEM1 fallback asked for: the same addresses as before the move.
static void test_mem1() {
    const PadLayoutInput in = disc(PadPlace::Mem1);
    PadLayout out;
    std::string why;
    EXPECT_TRUE(lay_out_pad(in, out, why));
    EXPECT_TRUE(out.place == PadPlace::Mem1);
    EXPECT_FALSE(out.fell_back);
    EXPECT_EQ(out.code_base, (0x817FC000u - 33568u) & ~31u);
    EXPECT_EQ(out.state_base, 0x90000800u);
    EXPECT_EQ(out.new_arena1_hi, out.code_base);
    EXPECT_EQ(out.new_arena2_lo, 0x90000800u + 2880u);
    EXPECT_EQ(out.veneer, 0u);
    // Its state is written before the jump too: never into this loader's MEM2
    // (CodeRabbit CLI), as the code in MEM2 isn't either.
    PadLayoutInput loader = in;
    loader.arena2_lo = 0x90900000;
    loader.loader_mem2_hi = 0x91000000;
    EXPECT_FALSE(lay_out_pad(loader, out, why));
    loader.place = PadPlace::Mem2;  // and MEM2 falling back to it the same
    EXPECT_FALSE(lay_out_pad(loader, out, why));
    // Below the floor: refused, with the arenas in the reason.
    PadLayoutInput tight = in;
    tight.mem1_floor = in.arena1_hi - 1024;
    EXPECT_FALSE(lay_out_pad(tight, out, why));
    EXPECT_EQ(why, std::string("no room (MEM1 arena top 0x817fc000, floor 0x817fbc00; MEM2 arena 0x90000800-0x933e0000)"));
}

// MEM2's top (a code build, Resident Evil 4): code and state below the
// arena's end, which comes down; veneers in low memory; MEM1 untouched.
static void test_mem2_top() {
    PadLayoutInput in = disc(PadPlace::Mem2Top);
    in.loader_mem2_hi = 0x93000000;
    in.low_veneers = 0x80002EF0;
    in.code_bytes = 14016;
    in.state_bytes = 640;
    PadLayout out;
    std::string why;
    EXPECT_TRUE(lay_out_pad(in, out, why));
    EXPECT_TRUE(out.place == PadPlace::Mem2Top);
    EXPECT_EQ(out.code_base, (0x933E0000u - 14016u - 640u) & ~31u);
    EXPECT_EQ(out.state_base, out.code_base + 14016u);
    EXPECT_EQ(out.new_arena2_hi, out.code_base);
    EXPECT_EQ(out.veneer, 0x80002EF0u);
    EXPECT_EQ(out.new_arena1_hi, in.arena1_hi);
    EXPECT_EQ(out.new_arena2_lo, in.arena2_lo);
    // Below this loader's memory it would be overwritten before the jump: no
    // fallback here, as MEM1 is the game's.
    in.loader_mem2_hi = 0x933DF000;
    EXPECT_FALSE(lay_out_pad(in, out, why));
    EXPECT_TRUE(why.find("this loader's memory ends at 0x933df000") != std::string::npos);
    // Without veneers it can't be reached.
    in = disc(PadPlace::Mem2Top);
    EXPECT_FALSE(lay_out_pad(in, out, why));
    // Said as such, not as a full arena (CodeRabbit on #669).
    EXPECT_EQ(why, std::string("no place in low memory for its jumps"));
}

static void test_off() {
    PadLayout out;
    std::string why;
    EXPECT_FALSE(lay_out_pad(disc(PadPlace::Off), out, why));
    EXPECT_TRUE(why.find("runs no code from MEM2") != std::string::npos);
}

// The SDK's MEM2 set-up as the games have it (Brawl's ConfigMEM2_52MB at
// 0x801de51c; Super Mario Galaxy 2's at 0x805ba6b0), as words.
namespace {

std::uint32_t mtspr_word(unsigned spr, unsigned rs) {
    return 0x7C0003A6u | (rs << 21) | ((spr & 31u) << 16) | (((spr >> 5) & 31u) << 11);
}

constexpr unsigned kIbat4u = 560, kIbat4l = 561, kDbat4u = 568, kDbat4l = 569, kDbat5u = 570;
constexpr std::uint32_t kIsyncWord = 0x4C00012Cu, kNopWord = 0x60000000u;

// li r7,0 ... isync; DBAT4 (r7, r4, r3); isync; then IBAT4 as asked; isync; DBAT5U.
std::vector<std::uint32_t> mem2_setup(bool runs) {
    std::vector<std::uint32_t> w = {0x38E00000u, 0x3C801000u, 0x38840002u, 0x3C609000u, 0x386303FFu, kIsyncWord,
                                    mtspr_word(kDbat4u, 7), mtspr_word(kDbat4l, 4), mtspr_word(kDbat4u, 3), kIsyncWord};
    if (runs) {
        w.push_back(mtspr_word(kIbat4u, 7));
        w.push_back(mtspr_word(kIbat4l, 4));
        w.push_back(mtspr_word(kIbat4u, 3));
    } else {
        w.push_back(mtspr_word(kIbat4u, 7));
        w.push_back(mtspr_word(kIbat4l, 7));
    }
    w.push_back(kIsyncWord);
    w.push_back(mtspr_word(kDbat5u, 7));
    return w;
}

struct Code {
    std::vector<std::uint8_t> bytes;
    void add(const std::vector<std::uint32_t>& words) {
        for (std::uint32_t v : words) {
            bytes.push_back(static_cast<std::uint8_t>(v >> 24));
            bytes.push_back(static_cast<std::uint8_t>(v >> 16));
            bytes.push_back(static_cast<std::uint8_t>(v >> 8));
            bytes.push_back(static_cast<std::uint8_t>(v));
        }
    }
    std::vector<CodeRange> text(std::uint32_t at = 0x805BA6B0) const {
        return {CodeRange{at, bytes.data(), bytes.size()}};
    }
};

}  // namespace

static void test_mem2_code_scan() {
    // The older SDK: IBAT4 = DBAT4 in every set-up (Brawl has five).
    Code older;
    for (int i = 0; i < 5; ++i) {
        older.add({kNopWord, kNopWord});
        older.add(mem2_setup(true));
    }
    Mem2CodeScan scan = scan_mem2_code(older.text());
    EXPECT_TRUE(scan.verdict == Mem2Code::Runs);
    // Each set-up's three IBAT4 writes, kept to be checked at install, none
    // rewritten.
    EXPECT_EQ(scan.sites.size(), 5u);
    for (const Mem2CodeSite& site : scan.sites) {
        EXPECT_EQ(site.words, 3u);
        EXPECT_FALSE(site.rewrites());
        EXPECT_EQ(site.original[1], mtspr_word(kIbat4l, 4));
    }
    if (!scan.sites.empty()) EXPECT_EQ(scan.sites[0].at, 0x805BA6B0u + 4 * (2 + 10));

    // The newer SDK: IBAT4 cleared; each pair becomes DBAT4's own values,
    // the lower word first.
    Code newer;
    newer.add({kNopWord});
    newer.add(mem2_setup(false));
    newer.add({kNopWord, kNopWord, kNopWord});
    newer.add(mem2_setup(false));
    scan = scan_mem2_code(newer.text(0x805BA6B0));
    EXPECT_TRUE(scan.verdict == Mem2Code::DataOnly);
    EXPECT_EQ(scan.sites.size(), 2u);
    if (scan.sites.size() == 2) {
        EXPECT_EQ(scan.sites[0].words, 2u);
        EXPECT_TRUE(scan.sites[0].rewrites());
        // The window: DBAT4's three writes, the isync, IBAT4's two, the isync.
        EXPECT_EQ(scan.sites[0].window_at, 0x805BA6B0u + 4 * (1 + 6));
        EXPECT_EQ(scan.sites[0].window[0], mtspr_word(kDbat4u, 7));
        EXPECT_EQ(scan.sites[0].window[1], mtspr_word(kDbat4l, 4));
        EXPECT_EQ(scan.sites[0].window[3], kIsyncWord);
        EXPECT_EQ(scan.sites[0].window[5], mtspr_word(kIbat4l, 7));
        EXPECT_EQ(scan.sites[0].window[6], kIsyncWord);
        // The IBAT4U write is the 11th word of a set-up, after one nop.
        EXPECT_EQ(scan.sites[0].at, 0x805BA6B0u + 4 * (1 + 10));
        EXPECT_EQ(scan.sites[0].original[0], mtspr_word(kIbat4u, 7));
        EXPECT_EQ(scan.sites[0].original[1], mtspr_word(kIbat4l, 7));
        EXPECT_EQ(scan.sites[0].patched[0], mtspr_word(kIbat4l, 4));
        EXPECT_EQ(scan.sites[0].patched[1], mtspr_word(kIbat4u, 3));
        EXPECT_EQ(scan.sites[1].at, 0x805BA6B0u + 4 * (1 + 14 + 3 + 10));
        // Brawl's encodings, read from its main.dol: mtspr IBAT4L,r4 = 0x7c918ba6, mtspr IBAT4U,r3 = 0x7c708ba6 (0x801de558, 0x801de55c).
        EXPECT_EQ(scan.sites[0].patched[0], 0x7C918BA6u);
        EXPECT_EQ(scan.sites[0].patched[1], 0x7C708BA6u);
    }

    // Both shapes in one program: not a shape it knows, so nothing to patch.
    Code mixed = older;
    mixed.add(mem2_setup(false));
    scan = scan_mem2_code(mixed.text());
    EXPECT_TRUE(scan.verdict == Mem2Code::Unknown);
    EXPECT_EQ(scan.sites.size(), 0u);
    // Said as such, so MEM2's top can refuse it (CodeRabbit on fork #28).
    EXPECT_TRUE(scan.mixed);
    EXPECT_EQ(scan.odd_at, 0u);

    // A DBAT4L write in another shape (here IBAT4 left alone): unknown, and where.
    Code odd;
    odd.add({kNopWord});
    std::vector<std::uint32_t> w = mem2_setup(false);
    w[10] = kNopWord;  // no IBAT4U write
    odd.add(w);
    scan = scan_mem2_code(odd.text(0x80100000));
    EXPECT_TRUE(scan.verdict == Mem2Code::Unknown);
    EXPECT_EQ(scan.odd_at, 0x80100000u + 4 * (1 + 7));
    EXPECT_FALSE(scan.data_only_seen);

    // A data-only set-up beside one in neither shape, in either order: still
    // unknown, the first odd one named, and the data-only one said, so MEM2's
    // top can refuse it (CodeRabbit on #669).
    Code data_then_odd = newer;
    data_then_odd.add(w);
    scan = scan_mem2_code(data_then_odd.text(0x80100000));
    EXPECT_TRUE(scan.verdict == Mem2Code::Unknown);
    EXPECT_TRUE(scan.data_only_seen);
    EXPECT_EQ(scan.odd_at, 0x80100000u + 4 * (1 + 14 + 3 + 14 + 7));
    EXPECT_EQ(scan.sites.size(), 0u);
    Code odd_then_data = odd;
    odd_then_data.add(mem2_setup(false));
    scan = scan_mem2_code(odd_then_data.text(0x80100000));
    EXPECT_TRUE(scan.verdict == Mem2Code::Unknown);
    EXPECT_TRUE(scan.data_only_seen);
    EXPECT_EQ(scan.odd_at, 0x80100000u + 4 * (1 + 7));
    EXPECT_EQ(scan.sites.size(), 0u);
    // Beside the older shape only: unknown, no data-only one.
    Code runs_then_odd = older;
    runs_then_odd.add(w);
    scan = scan_mem2_code(runs_then_odd.text());
    EXPECT_TRUE(scan.verdict == Mem2Code::Unknown);
    EXPECT_FALSE(scan.data_only_seen);

    // A set-up cut off by the end of its range (the DBAT4 writes there, the
    // IBAT4 ones not): unknown, not passed over (CodeRabbit CLI).
    Code cut = older;
    std::vector<std::uint32_t> tail = mem2_setup(true);
    tail.resize(10);  // up to the isync after DBAT4
    cut.add(tail);
    scan = scan_mem2_code(cut.text(0x80200000));
    EXPECT_TRUE(scan.verdict == Mem2Code::Unknown);
    EXPECT_EQ(scan.odd_at, 0x80200000u + 4 * (5 * (2 + 15) + 7));
    EXPECT_EQ(scan.sites.size(), 0u);

    // None at all (a program without the SDK's set-up).
    Code none;
    none.add({kNopWord, kNopWord, kNopWord, kNopWord, kNopWord, kNopWord, kNopWord, kNopWord});
    scan = scan_mem2_code(none.text());
    EXPECT_TRUE(scan.verdict == Mem2Code::Unknown);
    EXPECT_EQ(scan.odd_at, 0u);
}

// A pack's writes to the MEM2 arena's bounds that would give the game's heap
// the pad code's memory (CodeRabbit on #669).
static void test_arena_patches() {
    // The pad's state ends, and the arena starts, at 0x9000a040; at MEM2's
    // top its code starts at 0x933d0000.
    const std::uint32_t pad_lo = 0x90000800, pad_hi = 0x9000a040, top_lo = 0x933d0000;
    const std::vector<MemoryRegion> none;
    const auto patch = [](std::uint64_t offset, std::vector<std::uint8_t> value) {
        MemoryPatch p;
        p.offset = offset;
        p.has_offset = true;
        p.value = std::move(value);
        return p;
    };
    const auto exposed = [&](const std::vector<MemoryPatch>& pack, PadPlace place = PadPlace::Mem2,
                             const std::vector<MemoryRegion>& loaded = {}) {
        const bool top = place == PadPlace::Mem2Top;
        return pack_exposes_pad_arena(pack, place, top ? top_lo : pad_lo, top ? 0 : pad_hi, loaded) != nullptr;
    };
    const MemoryPatch low = patch(0x80003124, {0x90, 0x00, 0x00, 0x00});
    const MemoryPatch high = patch(0x80003124, {0x90, 0x01, 0x00, 0x00});
    // The start lowered onto the state: exposes it, in every address spelling.
    EXPECT_TRUE(exposed({low}));
    EXPECT_TRUE(exposed({patch(0xC0003124, {0x90, 0x00, 0x00, 0x00})}));
    EXPECT_TRUE(exposed({patch(0x00003124, {0x90, 0x00, 0x00, 0x00})}, PadPlace::Mem1));
    const std::vector<MemoryPatch> high_then_low = {high, low};
    const MemoryPatch* who = pack_exposes_pad_arena(high_then_low, PadPlace::Mem2, pad_lo, pad_hi, none);
    EXPECT_TRUE(who == &high_then_low[1]);
    // A wider write that covers the word, with its value inside.
    EXPECT_TRUE(exposed({patch(0x80003120, {0x93, 0x40, 0x00, 0x00, 0x90, 0x00, 0x08, 0x00})}));
    // Raised past the state, or a neighbouring word: left alone.
    EXPECT_FALSE(exposed({high}));
    EXPECT_FALSE(exposed({patch(0x80003120, {0x00, 0x00, 0x00, 0x00})}));
    // Part of the word: its value can't be told, so it counts.
    EXPECT_TRUE(exposed({patch(0x80003126, {0xFF, 0xFF})}));
    // In the pack's order: a later write that puts it back past the state
    // wins, an earlier one doesn't (CodeRabbit on #669).
    EXPECT_FALSE(exposed({low, high}));
    EXPECT_TRUE(exposed({high, low}));
    EXPECT_FALSE(exposed({patch(0x80003126, {0xFF, 0xFF}), high}));
    // Guarded: an original that would itself expose the state can't match
    // the word RiftWii sets, so the patch is skipped; one that might match
    // counts.
    MemoryPatch guarded = low;
    guarded.original = {0x00, 0x00, 0x00, 0x00};
    EXPECT_FALSE(exposed({guarded}));
    guarded.original = {0x90, 0x00, 0xA0, 0x40};
    EXPECT_TRUE(exposed({guarded}));
    // After a known write, a guard matches only that value.
    MemoryPatch after_high = low;
    after_high.original = {0x90, 0x01, 0x00, 0x00};
    EXPECT_TRUE(exposed({high, after_high}));
    after_high.original = {0x90, 0x02, 0x00, 0x00};
    EXPECT_FALSE(exposed({high, after_high}));
    // A guarded write that puts it back may not go in, so the earlier one stays.
    MemoryPatch maybe_back = high;
    maybe_back.original = {0x12, 0x34, 0x56, 0x78};
    EXPECT_TRUE(exposed({patch(0x80003126, {0xFF, 0xFF}), maybe_back}));
    // At MEM2's top the end word counts, raised above the code; the start
    // word doesn't.
    EXPECT_TRUE(exposed({patch(0x80003128, {0x93, 0x40, 0x00, 0x00})}, PadPlace::Mem2Top));
    EXPECT_FALSE(exposed({patch(0x80003128, {0x93, 0x00, 0x00, 0x00})}, PadPlace::Mem2Top));
    EXPECT_FALSE(exposed({low}, PadPlace::Mem2Top));
    // An ocarina patch writes only a blr in the game's code.
    MemoryPatch ocarina = low;
    ocarina.ocarina = true;
    EXPECT_FALSE(exposed({ocarina}));
    // A search patch lands only where the loaded image is: it counts only
    // where its replacement can reach the word from there.
    MemoryPatch search;
    search.search = true;
    search.value = {0x90, 0x00, 0x00, 0x00};
    search.original = {0x81, 0x80, 0x00, 0x00};
    EXPECT_FALSE(exposed({search}, PadPlace::Mem2, {MemoryRegion{0x80004000, 0x00400000}}));
    EXPECT_TRUE(exposed({search}, PadPlace::Mem2, {MemoryRegion{0x80003100, 0x40}}));
    // An image that ends just before the word: a replacement as long as its
    // pattern stops short of it, a longer one can run onto it from a match
    // at the end.
    const std::vector<MemoryRegion> below = {MemoryRegion{0x80003100, 0x24}};
    EXPECT_FALSE(exposed({search}, PadPlace::Mem2, below));
    search.value = {0x60, 0x00, 0x00, 0x00, 0x90, 0x00, 0x00, 0x00};
    EXPECT_TRUE(exposed({search}, PadPlace::Mem2, below));
    EXPECT_FALSE(exposed({search}, PadPlace::Mem2, {MemoryRegion{0x80003100, 0x1C}}));
    // The same reach for the pad code's own memory: a replacement longer
    // than its pattern runs from the image's end into code right after it.
    MemoryPatch longer = search;
    EXPECT_TRUE(search_patch_may_write(longer, {MemoryRegion{0x90000000, 0x800}}, 0x90000800, 0x100));
    longer.value = {0x90, 0x00, 0x00, 0x00};
    EXPECT_FALSE(search_patch_may_write(longer, {MemoryRegion{0x90000000, 0x800}}, 0x90000800, 0x100));
    // Only starts on the patch's alignment are tried: with 8, the last one
    // that fits is 0x900007F8, and an eight-byte replacement stops at the
    // region's end; with 4 it runs on into the code (CodeRabbit on #669).
    longer.value = {0x60, 0x00, 0x00, 0x00, 0x90, 0x00, 0x00, 0x00};
    longer.align = 8;
    EXPECT_FALSE(search_patch_may_write(longer, {MemoryRegion{0x90000000, 0x800}}, 0x90000800, 0x100));
    longer.align = 4;
    EXPECT_TRUE(search_patch_may_write(longer, {MemoryRegion{0x90000000, 0x800}}, 0x90000800, 0x100));
    // A region with no aligned start the pattern fits in can't be written.
    longer.align = 0x100;
    EXPECT_FALSE(search_patch_may_write(longer, {MemoryRegion{0x90000704, 0xF8}}, 0x90000700, 0x200));
    // A search that may land there, then a plain write that settles it.
    search.value = {0x90, 0x00, 0x00, 0x00};
    EXPECT_FALSE(exposed({search, high}, PadPlace::Mem2, {MemoryRegion{0x80003100, 0x40}}));
}

int main() {
    test_mem2_code_scan();
    test_arena_patches();
    test_veneer_room();
    test_choose();
    test_mem2();
    test_mem2_falls_back();
    test_mem1();
    test_mem2_top();
    test_off();
    if (g_failures != 0) return 1;
    std::cout << "ALL PADPLACE TESTS PASSED" << std::endl;
    return 0;
}

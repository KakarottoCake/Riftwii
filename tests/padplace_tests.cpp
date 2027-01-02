// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ppctext.hpp"
#include <iostream>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "riftwii/padplace.hpp"
#include "riftwii/blobstate.hpp"
#include "riftwii/gxpatches.hpp"
#include "riftwii/hook.hpp"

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

// The IPC buffer's end as IOS leaves it, above the arenas used here.
constexpr std::uint32_t kIpcEnd = 0x93600000;

}  // namespace

static void test_choose() {
    // An ordinary game: MEM2.
    EXPECT_TRUE(place_of(false, false, false, false) == PadPlace::Mem2);
    // A code build keeps all of MEM1, whatever the game, but needs code
    // from MEM2: in a game that runs none, nowhere is left (CodeRabbit on
    // #670; no game is listed so now, Ghostbusters was before #734).
    EXPECT_TRUE(place_of(true, false, false, false) == PadPlace::Mem2Top);
    EXPECT_TRUE(place_of(true, false, false, true) == PadPlace::Mem2Top);
    EXPECT_TRUE(place_of(true, true, true, false) == PadPlace::Off);
    EXPECT_TRUE(place_of(true, false, true, true) == PadPlace::Off);
    // Resident Evil 4: clears MEM1's top, runs code from MEM2.
    EXPECT_TRUE(place_of(false, true, false, false) == PadPlace::Mem2Top);
    EXPECT_TRUE(place_of(false, true, false, true) == PadPlace::Mem2Top);  // MEM1 would be wiped
    // A game that clears MEM1's top and runs no code from MEM2 (none listed
    // now; Ghostbusters was before #734).
    EXPECT_TRUE(place_of(false, true, true, false) == PadPlace::Off);
    // A game that runs no code from MEM2 only, or the test switch: MEM1.
    EXPECT_TRUE(place_of(false, false, true, false) == PadPlace::Mem1);
    EXPECT_TRUE(place_of(false, false, false, true) == PadPlace::Mem1);
    // Twilight Princess leaves MEM1 alone: code there, state at MEM2's top.
    PadPlaceInput keeps;
    keeps.keeps_mem2_bottom = true;
    EXPECT_TRUE(choose_pad_place(keeps) == PadPlace::Mem1);
    keeps.mem1_asked = true;
    EXPECT_TRUE(choose_pad_place(keeps) == PadPlace::Mem1);
    keeps.runs_no_mem2_code = true;
    EXPECT_TRUE(choose_pad_place(keeps) == PadPlace::Mem1);
    EXPECT_EQ(std::string(pad_place_name(PadPlace::Mem2)), std::string("MEM2"));
    EXPECT_EQ(std::string(pad_place_name(PadPlace::Mem2Top)), std::string("MEM2's top"));
    EXPECT_EQ(std::string(pad_place_name(PadPlace::Mem1)), std::string("MEM1"));
    EXPECT_EQ(std::string(pad_place_name(PadPlace::Off)), std::string("off"));
}

// Where the resident runtime of a game that clears MEM1's top goes
// (CodeRabbit on fork #36): MEM2's top unless the game keeps MEM2 for data
// only, then rewritten where its set-ups can be, else MEM1.
static void test_runtime_mem2_place() {
    Mem2CodeScan scan;
    scan.verdict = Mem2Code::Runs;  // Resident Evil 4, Quantum of Solace
    EXPECT_TRUE(runtime_mem2_place(scan, false) == RuntimeMem2::Top);
    EXPECT_TRUE(runtime_mem2_place(scan, true) == RuntimeMem2::Top);  // a pack's patch on a set-up: as before
    scan.verdict = Mem2Code::DataOnly;  // Ghostbusters
    EXPECT_TRUE(runtime_mem2_place(scan, false) == RuntimeMem2::TopRewrite);
    EXPECT_TRUE(runtime_mem2_place(scan, true) == RuntimeMem2::Mem1);
    scan.verdict = Mem2Code::Unknown;  // no set-up found, or one of another shape: as before
    EXPECT_TRUE(runtime_mem2_place(scan, true) == RuntimeMem2::Top);
    scan.data_only_seen = true;  // a data-only set-up beside an unknown one
    EXPECT_TRUE(runtime_mem2_place(scan, true) == RuntimeMem2::Mem1);
    scan.data_only_seen = false;
    scan.mixed = true;  // both SDKs' shapes
    EXPECT_TRUE(runtime_mem2_place(scan, true) == RuntimeMem2::Mem1);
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
    // Sixteen 16-byte jumps should cost the game exactly 256 bytes of MEM1.
    EXPECT_EQ(in.arena1_hi - out.new_arena1_hi, 256u);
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

constexpr std::uint32_t kIsyncWord = 0x4C00012Cu, kNopWord = 0x60000000u;

constexpr unsigned ibat_u(unsigned n) { return 560 + 2 * (n - 4); }
constexpr unsigned ibat_l(unsigned n) { return ibat_u(n) + 1; }
constexpr unsigned dbat_u(unsigned n) { return ibat_u(n) + 8; }
constexpr unsigned dbat_l(unsigned n) { return ibat_l(n) + 8; }
constexpr unsigned kZero = 7;  // the register every SDK clears the BATs with

std::uint32_t addi_word(unsigned rd, unsigned ra, std::uint16_t imm) {
    return 0x38000000u | (rd << 21) | (ra << 16) | imm;
}
std::uint32_t lis_word(unsigned rd, std::uint16_t imm) { return 0x3C000000u | (rd << 21) | imm; }

// rD = (hi << 16) + lo, as "lis rD,hi; addi rD,rD,lo".
void load(std::vector<std::uint32_t>& w, unsigned rd, std::uint16_t hi, std::uint16_t lo) {
    w.push_back(lis_word(rd, hi));
    w.push_back(addi_word(rd, rd, lo));
}

enum class Ibat { Same, Cleared };

// One piece: DBATn from (lower, upper), then its IBAT as the SDK has it.
void piece(std::vector<std::uint32_t>& w, unsigned n, unsigned lower, unsigned upper, Ibat ibat) {
    w.push_back(mtspr_word(dbat_u(n), kZero));
    w.push_back(mtspr_word(dbat_l(n), lower));
    w.push_back(mtspr_word(dbat_u(n), upper));
    w.push_back(kIsyncWord);
    if (ibat == Ibat::Same) {
        w.push_back(mtspr_word(ibat_u(n), kZero));
        w.push_back(mtspr_word(ibat_l(n), lower));
        w.push_back(mtspr_word(ibat_u(n), upper));
    } else {
        w.push_back(mtspr_word(ibat_u(n), kZero));
        w.push_back(mtspr_word(ibat_l(n), kZero));
    }
    w.push_back(kIsyncWord);
}

// li r7,0 ... isync; DBAT4 (r7, r4, r3); isync; then IBAT4 as asked; isync; DBAT5U.
std::vector<std::uint32_t> mem2_setup(bool runs) {
    std::vector<std::uint32_t> words = {addi_word(kZero, 0, 0)};
    load(words, 4, 0x1000, 2);
    load(words, 3, 0x9000, 0x03FF);
    words.push_back(kIsyncWord);
    piece(words, 4, 4, 3, runs ? Ibat::Same : Ibat::Cleared);
    words.push_back(mtspr_word(dbat_u(5), kZero));
    return words;
}

struct Code {
    std::vector<std::uint8_t> bytes;
    void add(const std::vector<std::uint32_t>& words) {
        append_code(bytes, words);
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
        EXPECT_EQ(site.original[1], mtspr_word(ibat_l(4), 4));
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
        EXPECT_EQ(scan.sites[0].window[0], mtspr_word(dbat_u(4), 7));
        EXPECT_EQ(scan.sites[0].window[1], mtspr_word(dbat_l(4), 4));
        EXPECT_EQ(scan.sites[0].window[3], kIsyncWord);
        EXPECT_EQ(scan.sites[0].window[5], mtspr_word(ibat_l(4), 7));
        EXPECT_EQ(scan.sites[0].window[6], kIsyncWord);
        // The IBAT4U write is the 11th word of a set-up, after one nop.
        EXPECT_EQ(scan.sites[0].at, 0x805BA6B0u + 4 * (1 + 10));
        EXPECT_EQ(scan.sites[0].original[0], mtspr_word(ibat_u(4), 7));
        EXPECT_EQ(scan.sites[0].original[1], mtspr_word(ibat_l(4), 7));
        EXPECT_EQ(scan.sites[0].patched[0], mtspr_word(ibat_l(4), 4));
        EXPECT_EQ(scan.sites[0].patched[1], mtspr_word(ibat_u(4), 3));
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

// The set-ups that map MEM2 in pieces, built here from the layout they
// describe (the BAT values are the memory map: physical address, size,
// cached or not), in the order the SDK writes them: Ghostbusters' 56 and 64
// MB set-ups and Resident Evil 4's 52 MB one, read from those games on 2 Dec
// 2026, come out the same. In the 52 and 56 MB layouts BAT4 maps only MEM2's
// first 32 MB and BAT6 and BAT7 the rest, MEM2's top included; rewriting
// IBAT4 alone left Ghostbusters' MEM2 top data only (Dolphin: an instruction
// fault at the pad code there, 0x935dc0dc).
namespace {

// The return to the caller with translation back on: mfmsr r3; ori r3,r3,0x30;
// mtspr SRR1,r3; mfspr r3,LR; mtspr SRR0,r3; rfi.
void leave(std::vector<std::uint32_t>& w) {
    w.push_back(0x7C0000A6u | (3u << 21));
    w.push_back(0x60000000u | (3u << 21) | (3u << 16) | 0x30u);
    w.push_back(mtspr_word(27, 3));
    w.push_back(0x7C0002A6u | (3u << 21) | (8u << 16));
    w.push_back(mtspr_word(26, 3));
    w.push_back(0x4C000064u);
}

// MEM2 at 0x90000000 (BAT4, block length bits `bat4_bl`) and its uncached
// mirror at 0xD0000000 (BAT5); then, for the 52 and 56 MB layouts, BAT6 at
// 0x92000000 (16 MB) and BAT7 at 0x93000000 (`bat7_bl`: 4 or 8 MB); for the
// 64 MB one BAT6 and BAT7 switched off.
std::vector<std::uint32_t> mem2_layout(std::uint16_t bat4_bl, bool in_pieces, std::uint16_t bat7_bl, Ibat ibat) {
    std::vector<std::uint32_t> w = {addi_word(kZero, 0, 0)};
    load(w, 4, 0x1000, 0x0002);
    load(w, 3, 0x9000, bat4_bl);
    load(w, 6, 0x1000, 0x002A);
    load(w, 5, 0xD000, 0x07FF);
    w.push_back(kIsyncWord);
    piece(w, 4, 4, 3, ibat);
    piece(w, 5, 6, 5, Ibat::Cleared);  // the uncached mirror: never for code
    if (in_pieces) {
        load(w, 4, 0x1200, 0x0002);
        load(w, 3, 0x9200, 0x01FF);
        load(w, 6, 0x1300, 0x0002);
        load(w, 5, 0x9300, bat7_bl);
        w.push_back(kIsyncWord);
        piece(w, 6, 4, 3, ibat);
        piece(w, 7, 6, 5, ibat);
    } else {
        for (unsigned n : {6u, 7u}) {
            w.push_back(mtspr_word(ibat_u(n), kZero));
            w.push_back(mtspr_word(ibat_l(n), kZero));
            w.push_back(kIsyncWord);
        }
        for (unsigned n : {6u, 7u}) {
            w.push_back(mtspr_word(dbat_u(n), kZero));
            w.push_back(mtspr_word(dbat_l(n), kZero));
            w.push_back(kIsyncWord);
        }
    }
    leave(w);
    return w;
}

// Ghostbusters: The Video Game (RGQE70): its 56 MB set-up (at 0x8038188c), data only.
const std::vector<std::uint32_t> kGhostbusters56 = mem2_layout(0x03FF, true, 0x00FF, Ibat::Cleared);
// Its 64 MB one (at 0x80381960): BAT4 maps all of MEM2, BAT6 and BAT7 off.
const std::vector<std::uint32_t> kGhostbusters64 = mem2_layout(0x07FF, false, 0, Ibat::Cleared);
// Resident Evil 4 (RB4E08): its 52 MB set-up (at 0x8017c600), the older SDK's.
const std::vector<std::uint32_t> kResidentEvil52 = mem2_layout(0x03FF, true, 0x007F, Ibat::Same);

}  // namespace


static void test_mem2_code_pieces() {
    // Ghostbusters' 56 MB layout: three pieces, BAT4, BAT6 and BAT7, each
    // rewritten. BAT5 (the uncached mirror) is left as it is.
    Code ghostbusters;
    ghostbusters.add(kGhostbusters56);
    Mem2CodeScan scan = scan_mem2_code(ghostbusters.text(0x8038188C));
    EXPECT_TRUE(scan.verdict == Mem2Code::DataOnly);
    EXPECT_EQ(scan.sites.size(), 3u);
    if (scan.sites.size() == 3) {
        EXPECT_EQ(scan.sites[0].bat, 4u);
        EXPECT_EQ(scan.sites[1].bat, 6u);
        EXPECT_EQ(scan.sites[2].bat, 7u);
        EXPECT_EQ(scan.sites[0].at, 0x803818C4u);
        EXPECT_EQ(scan.sites[1].at, 0x80381920u);
        EXPECT_EQ(scan.sites[2].at, 0x8038193Cu);
        // As the older SDK writes them (Resident Evil 4, below), and as the
        // test pack that let Ghostbusters run the pad code at MEM2's top had
        // them (Dolphin m2x-rgq-ibat2): IBAT6L r4, IBAT6U r3, IBAT7L r6, IBAT7U r5.
        EXPECT_EQ(scan.sites[1].patched[0], mtspr_word(ibat_l(6), 4));
        EXPECT_EQ(scan.sites[1].patched[1], mtspr_word(ibat_u(6), 3));
        EXPECT_EQ(scan.sites[2].patched[0], mtspr_word(ibat_l(7), 6));
        EXPECT_EQ(scan.sites[2].patched[1], mtspr_word(ibat_u(7), 5));
        // The windows don't overlap (keep_pad_after_codes puts each back alone).
        for (std::size_t i = 1; i < scan.sites.size(); ++i)
            EXPECT_TRUE(scan.sites[i].window_at >= scan.sites[i - 1].window_at + 4 * Mem2CodeSite::kWindowWords);
    }

    // Its 64 MB layout switches BAT6 and BAT7 off: BAT4 is the one piece.
    Code whole;
    whole.add(kGhostbusters64);
    scan = scan_mem2_code(whole.text(0x80381960));
    EXPECT_TRUE(scan.verdict == Mem2Code::DataOnly);
    EXPECT_EQ(scan.sites.size(), 1u);
    if (!scan.sites.empty()) EXPECT_EQ(scan.sites[0].bat, 4u);
    EXPECT_EQ(scan.odd_at, 0u);
    // A switched-off piece right at the range's end is still known: it is
    // only its own three words (my own review pass). The range ends at the
    // last switched-off BAT's isync, without leave()'s six words after it
    // (CodeRabbit on #680).
    std::vector<std::uint32_t> ends_off(kGhostbusters64.begin(), kGhostbusters64.end() - 6);
    EXPECT_EQ(ends_off.back(), kIsyncWord);
    Code at_end;
    at_end.add(ends_off);
    scan = scan_mem2_code(at_end.text(0x80381960));
    EXPECT_TRUE(scan.verdict == Mem2Code::DataOnly);
    EXPECT_EQ(scan.odd_at, 0u);

    // Both, as the game has them: four pieces, all data only.
    Code both = ghostbusters;
    both.add(kGhostbusters64);
    scan = scan_mem2_code(both.text(0x8038188C));
    EXPECT_TRUE(scan.verdict == Mem2Code::DataOnly);
    EXPECT_EQ(scan.sites.size(), 4u);

    // The older SDK maps every piece for code: three kept, none rewritten.
    Code resident;
    resident.add(kResidentEvil52);
    scan = scan_mem2_code(resident.text(0x8017C600));
    EXPECT_TRUE(scan.verdict == Mem2Code::Runs);
    EXPECT_EQ(scan.sites.size(), 3u);
    for (const Mem2CodeSite& site : scan.sites) EXPECT_FALSE(site.rewrites());

    // A set-up whose BAT4 maps code but whose BAT7 (MEM2's top) doesn't:
    // not a shape any SDK has, so unknown, as mixed set-ups are.
    std::vector<std::uint32_t> half = kResidentEvil52;
    half[47] = mtspr_word(ibat_l(7), kZero);  // IBAT7L cleared instead of from r6
    half[48] = kIsyncWord;                     // and the isync where IBAT7U r5 was
    Code mixed;
    mixed.add(half);
    scan = scan_mem2_code(mixed.text(0x8017C600));
    EXPECT_TRUE(scan.verdict == Mem2Code::Unknown);
    EXPECT_TRUE(scan.mixed);
    EXPECT_EQ(scan.sites.size(), 0u);
}

// Search patches' reach (CodeRabbit CLI and CodeRabbit on #669).
static void test_search_reach() {
    MemoryPatch search;
    search.search = true;
    search.value = {0x90, 0x00, 0x00, 0x00};
    search.original = {0x81, 0x80, 0x00, 0x00};
    // A region over the span, or none near it.
    EXPECT_TRUE(search_patch_may_write(search, {MemoryRegion{0x80003100, 0x40}}, 0x80003124, 4));
    EXPECT_FALSE(search_patch_may_write(search, {MemoryRegion{0x80004000, 0x00400000}}, 0x80003124, 4));
    // An image that ends just before the span: a replacement as long as its
    // pattern stops short of it, a longer one can run onto it from a match
    // at the end.
    EXPECT_FALSE(search_patch_may_write(search, {MemoryRegion{0x90000000, 0x800}}, 0x90000800, 0x100));
    search.value = {0x60, 0x00, 0x00, 0x00, 0x90, 0x00, 0x00, 0x00};
    EXPECT_TRUE(search_patch_may_write(search, {MemoryRegion{0x90000000, 0x800}}, 0x90000800, 0x100));
    EXPECT_FALSE(search_patch_may_write(search, {MemoryRegion{0x90000000, 0x7F8}}, 0x90000800, 0x100));
    // Only starts on the patch's alignment are tried: with 8, the last one
    // that fits is 0x900007F8, and an eight-byte replacement stops at the
    // region's end; with 4 it runs on into the span.
    search.align = 8;
    EXPECT_FALSE(search_patch_may_write(search, {MemoryRegion{0x90000000, 0x800}}, 0x90000800, 0x100));
    search.align = 4;
    EXPECT_TRUE(search_patch_may_write(search, {MemoryRegion{0x90000000, 0x800}}, 0x90000800, 0x100));
    // A region with no aligned start the pattern fits in can't be written.
    search.align = 0x100;
    EXPECT_FALSE(search_patch_may_write(search, {MemoryRegion{0x90000704, 0xF8}}, 0x90000700, 0x200));
    // Not a search patch: not judged here.
    MemoryPatch plain = search;
    plain.search = false;
    EXPECT_FALSE(search_patch_may_write(plain, {MemoryRegion{0x90000000, 0x1000}}, 0x90000800, 0x100));
}

// The game's arenas as they are when it starts must leave the pad code's
// memory out of its heaps (CodeRabbit on #669).
static void test_arenas_clear() {
    PadSpans mem2;
    mem2.place = PadPlace::Mem2;
    mem2.code_base = 0x90000800;
    mem2.code_bytes = 0x8000;
    mem2.state_base = 0x90008800;
    mem2.state_bytes = 0x1840;
    mem2.veneer = 0x817FFF00;
    mem2.veneer_bytes = 0x100;
    const std::uint32_t mem2_end = 0x9000A040;
    // As RiftWii leaves them, and with other extras above.
    EXPECT_TRUE(pad_arenas_clear(mem2, 0x817FFF00, 0x817FFF00, mem2_end, 0x935E0000, kIpcEnd));
    EXPECT_TRUE(pad_arenas_clear(mem2, 0x817F0000, 0x817F0000, 0x90010000, 0x935E0000, kIpcEnd));
    // MEM2's start put back below the state, or MEM1's top (either copy)
    // put back over the veneers.
    EXPECT_FALSE(pad_arenas_clear(mem2, 0x817FFF00, 0x817FFF00, 0x90000800, 0x935E0000, kIpcEnd));
    EXPECT_FALSE(pad_arenas_clear(mem2, 0x817FFF00, 0x817FFF00, mem2_end - 0x20, 0x935E0000, kIpcEnd));
    EXPECT_FALSE(pad_arenas_clear(mem2, 0x81800000, 0x817FFF00, mem2_end, 0x935E0000, kIpcEnd));
    EXPECT_FALSE(pad_arenas_clear(mem2, 0x817FFF00, 0x81800000, mem2_end, 0x935E0000, kIpcEnd));
    // The MEM1 fallback: the code below MEM1's top, the state at MEM2's start.
    PadSpans mem1 = mem2;
    mem1.place = PadPlace::Mem1;
    mem1.code_base = 0x817F8000;
    mem1.state_base = 0x90000800;
    mem1.veneer = 0;
    mem1.veneer_bytes = 0;
    EXPECT_TRUE(pad_arenas_clear(mem1, 0x817F8000, 0x817F8000, 0x90002040, 0x935E0000, kIpcEnd));
    EXPECT_FALSE(pad_arenas_clear(mem1, 0x817F8020, 0x817F8000, 0x90002040, 0x935E0000, kIpcEnd));
    EXPECT_FALSE(pad_arenas_clear(mem1, 0x817F8000, 0x817F8000, 0x90002000, 0x935E0000, kIpcEnd));
    // MEM2's top: the end at or below the code; MEM1's top and MEM2's start
    // don't touch it (its veneers are in low memory).
    PadSpans top = mem2;
    top.place = PadPlace::Mem2Top;
    top.code_base = 0x933D0000;
    top.state_base = 0x933D8000;
    top.veneer = 0x80002EF0;
    top.veneer_bytes = 0xF0;
    EXPECT_TRUE(pad_arenas_clear(top, 0x81800000, 0x81800000, 0x90000800, 0x933D0000, kIpcEnd));
    EXPECT_FALSE(pad_arenas_clear(top, 0x81800000, 0x81800000, 0x90000800, 0x933D0020, kIpcEnd));
    // No pad code: nothing to keep clear.
    PadSpans off;
    EXPECT_TRUE(pad_arenas_clear(off, 0x81800000, 0x81800000, 0x90000000, 0x93600000, kIpcEnd));
}

// The end of the IPC buffer: neither arena gives anything but the jumps, and
// the game keeps its share of the buffer.
static void test_ipc_buffer() {
    PadLayoutInput in = disc(PadPlace::Ipc);
    in.arena2_end = 0x935E0000;
    in.ipc_lo = 0x935E0000;
    in.ipc_hi = 0x93600000;
    PadLayout out;
    std::string why;
    EXPECT_TRUE(lay_out_pad(in, out, why));
    EXPECT_TRUE(out.place == PadPlace::Ipc);
    EXPECT_FALSE(out.fell_back);
    EXPECT_EQ(out.state_base + in.state_bytes, 0x93600000u);
    EXPECT_EQ(out.code_base + in.code_bytes, out.state_base);
    EXPECT_EQ(out.new_ipc_hi, out.code_base);
    EXPECT_EQ(out.new_arena2_lo, in.arena2_lo);
    EXPECT_EQ(out.new_arena2_hi, 0u);
    EXPECT_EQ(out.veneer, in.arena1_hi - kPadVeneerRoom);
    EXPECT_EQ(out.new_arena1_hi, out.veneer);
    EXPECT_EQ(std::string(pad_place_name(out.place)), std::string("the IPC buffer"));
    // As the launch leaves the bounds, and each one a pack or a code moves.
    PadSpans spans;
    spans.place = out.place;
    spans.code_base = out.code_base;
    spans.code_bytes = in.code_bytes;
    spans.state_base = out.state_base;
    spans.state_bytes = in.state_bytes;
    spans.veneer = out.veneer;
    spans.veneer_bytes = kPadVeneerRoom;
    const std::uint32_t top = out.new_arena1_hi;
    EXPECT_TRUE(pad_arenas_clear(spans, top, top, in.arena2_lo, in.arena2_end, out.new_ipc_hi));
    EXPECT_FALSE(pad_arenas_clear(spans, top, top, in.arena2_lo, in.arena2_end, in.ipc_hi));
    EXPECT_FALSE(pad_arenas_clear(spans, top, top, in.arena2_lo, out.code_base + 32, out.new_ipc_hi));
    EXPECT_FALSE(pad_arenas_clear(spans, in.arena1_hi, top, in.arena2_lo, in.arena2_end, out.new_ipc_hi));
    EXPECT_FALSE(pad_arenas_clear(spans, top, in.arena1_hi, in.arena2_lo, in.arena2_end, out.new_ipc_hi));
    // The most that fits leaves the game exactly its share; 32 bytes more don't.
    in.code_bytes = 128 * 1024 - kIpcBufferKept - in.state_bytes;
    EXPECT_TRUE(lay_out_pad(in, out, why));
    EXPECT_EQ(out.code_base, in.ipc_lo + kIpcBufferKept);
    in.code_bytes += 32;
    EXPECT_FALSE(lay_out_pad(in, out, why));
    EXPECT_TRUE(why.find("64 KB") != std::string::npos);
    in.code_bytes = 33568;
    // Bounds that aren't a buffer in MEM2: none, the wrong way round, in MEM1, past MEM2.
    for (const auto& bounds : {std::pair<std::uint32_t, std::uint32_t>{0, 0}, {0x93600000, 0x935E0000},
                               {0x80600000, 0x80620000}, {0x93FF0000, 0x94010000}}) {
        PadLayoutInput odd = in;
        odd.ipc_lo = bounds.first;
        odd.ipc_hi = bounds.second;
        EXPECT_FALSE(lay_out_pad(odd, out, why));
    }
    // No room for the jumps, or this loader's memory over it.
    PadLayoutInput tight = in;
    tight.mem1_floor = tight.arena1_hi - kPadVeneerRoom + 32;
    EXPECT_FALSE(lay_out_pad(tight, out, why));
    PadLayoutInput loader = in;
    loader.loader_mem2_hi = 0x93600000;
    EXPECT_FALSE(lay_out_pad(loader, out, why));
    // Bounds within the same 32 bytes: rounded down, the end is below the
    // start, which is no buffer rather than one of 4 GB.
    PadLayoutInput tiny = in;
    tiny.ipc_lo = in.ipc_hi + 4;
    tiny.ipc_hi = in.ipc_hi + 8;
    EXPECT_FALSE(lay_out_pad(tiny, out, why));
    // This loader's own requests to IOS live at the buffer's start: fine
    // below the pad code, refused where the code would reach into them. Those
    // it has in another IOS's buffer don't count.
    EXPECT_TRUE(lay_out_pad(in, out, why));
    PadLayoutInput heaps = in;
    heaps.loader_ipc_lo = in.ipc_lo;
    heaps.loader_ipc_hi = out.code_base;
    EXPECT_TRUE(lay_out_pad(heaps, out, why));
    heaps.loader_ipc_hi += 32;
    EXPECT_FALSE(lay_out_pad(heaps, out, why));
    heaps.loader_ipc_lo = 0x933E0000;
    heaps.loader_ipc_hi = 0x933F0000;
    EXPECT_TRUE(lay_out_pad(heaps, out, why));
    // Every other place leaves the buffer alone.
    for (const PadPlace place : {PadPlace::Mem2, PadPlace::Mem1}) {
        in.place = place;
        EXPECT_TRUE(lay_out_pad(in, out, why));
        EXPECT_EQ(out.new_ipc_hi, 0u);
    }
}

// Plan the complete stack with a runtime, an RVZ's buffers and a controller
// stand-in. Every top allocation must survive the game's fixed MEM2 heap.
static void test_private_mem2_bottom() {
    for (const char* id : {"RZDE01", "RZDP01", "RZDJ01"}) {
        EXPECT_TRUE(game_keeps_mem2_bottom(id));
        ResidentPlacement resident;
        std::string why;
        const std::uint32_t floor = kGameMem2BottomEnd;
        EXPECT_TRUE(plan_resident_placement(0x817FC000, 0x81240000, 0x90000800, 0x933E0000,
                                            0x20000, 0x100000, resident, why, false, true, 0, floor));
        EXPECT_TRUE(resident.data_base >= floor);
        EXPECT_EQ(resident.stage_base, resident.data_base);
        EXPECT_EQ(resident.veneer_base, 0u);
        PadLayoutInput in = disc(PadPlace::Mem1);
        in.arena1_hi = resident.new_arena1_hi;
        in.arena2_end = resident.new_arena2_hi;
        in.state_top_floor = floor;
        PadLayout pad;
        EXPECT_TRUE(lay_out_pad(in, pad, why));
        EXPECT_EQ(pad.veneer, 0u);
        EXPECT_TRUE(pad.code_base < 0x81800000u);
        EXPECT_TRUE(pad.state_base >= floor);
        EXPECT_EQ(pad.state_base + in.state_bytes, resident.data_base);
        EXPECT_EQ(pad.new_arena2_lo, in.arena2_lo);
        PadSpans spans;
        spans.place = pad.place;
        spans.code_base = pad.code_base;
        spans.state_base = pad.state_base;
        spans.state_bytes = in.state_bytes;
        spans.state_at_mem2_top = true;
        EXPECT_TRUE(pad_arenas_clear(spans, pad.new_arena1_hi, pad.new_arena1_hi,
                                     in.arena2_lo, pad.new_arena2_hi, kIpcEnd));
        EXPECT_FALSE(pad_arenas_clear(spans, pad.new_arena1_hi, pad.new_arena1_hi,
                                      in.arena2_lo, pad.new_arena2_hi + 32, kIpcEnd));
        EXPECT_FALSE(pad_arenas_clear(spans, pad.new_arena1_hi + 32, pad.new_arena1_hi,
                                      in.arena2_lo, pad.new_arena2_hi, kIpcEnd));
        std::uint32_t end = pad.new_arena2_hi;
        // SD pass-through, screenshots, crash records, Wii Remote log.
        for (std::uint32_t bytes : {0x10000u, 0x2000u, 0x1400u, 0x40000u}) {
            BlobStatePlacement state;
            EXPECT_TRUE(plan_blob_state(in.arena2_lo, end, bytes, floor, state));
            EXPECT_TRUE(state.base >= floor);
            EXPECT_TRUE(state.base + bytes <= end);
            EXPECT_EQ(state.new_arena2_lo, in.arena2_lo);
            end = state.new_arena2_hi;
        }
        // Exhaustion fails instead of ever falling back into private MEM2.
        BlobStatePlacement state;
        EXPECT_FALSE(plan_blob_state(in.arena2_lo, floor + 31, 32, floor, state));
        EXPECT_FALSE(plan_blob_state(in.arena2_lo, 16, 32, floor, state));
        in.arena2_end = floor;
        EXPECT_FALSE(lay_out_pad(in, pad, why));
        // The loader may extend above the game's private floor too.
        in.arena2_end = 0x933E0000;
        in.state_top_floor = 0x933D0000;
        in.state_bytes = 0x20000;
        EXPECT_FALSE(lay_out_pad(in, pad, why));
    }
}

static void test_mem2_top_blob_stack() {
    // Stacking screenshots, crash recorder and Wii Remote log down from
    // MEM2's top (below the runtime and pad code): each lowers arena2_hi,
    // stays 32-byte aligned, and refuses to overlap the loader or arena2_lo.
    Mem2TopBlobLayout shot, fault, wlog, nope;
    std::string why;
    const std::uint32_t arena2_lo = 0x90000800;
    const std::uint32_t loader_hi = 0x91800000;
    const std::uint32_t after_pad = 0x93500000;
    EXPECT_TRUE(lay_out_mem2_top_blob(arena2_lo, after_pad, loader_hi, 0x1800, 0x1000, shot, why));
    EXPECT_EQ(shot.code_base, after_pad - 0x2800);
    EXPECT_EQ(shot.state_base, shot.code_base + 0x1800);
    EXPECT_EQ(shot.new_arena2_hi, shot.code_base);

    EXPECT_TRUE(lay_out_mem2_top_blob(arena2_lo, shot.new_arena2_hi, loader_hi, 0x1200, 0x1400, fault, why));
    EXPECT_EQ(fault.code_base, shot.new_arena2_hi - 0x2600);
    EXPECT_EQ(fault.state_base, fault.code_base + 0x1200);
    EXPECT_EQ(fault.new_arena2_hi, fault.code_base);

    EXPECT_TRUE(lay_out_mem2_top_blob(arena2_lo, fault.new_arena2_hi, loader_hi, 0x2000, 0x10000, wlog, why));
    EXPECT_EQ(wlog.code_base, fault.new_arena2_hi - 0x12000);
    EXPECT_EQ(wlog.state_base, wlog.code_base + 0x2000);
    EXPECT_EQ(wlog.new_arena2_hi, wlog.code_base);

    // Refuses when it would dip below loader_mem2_hi.
    EXPECT_FALSE(lay_out_mem2_top_blob(arena2_lo, loader_hi + 0x1000, loader_hi, 0x1000, 0x1000, nope, why));
    EXPECT_TRUE(why.find("no room in the MEM2 arena") != std::string::npos);
    // Refuses when it would dip below arena2_lo (even with loader_mem2_hi == 0).
    EXPECT_FALSE(lay_out_mem2_top_blob(arena2_lo, arena2_lo + 0x800, 0, 0x600, 0x400, nope, why));
    // A combined size must not wrap into an apparently small reservation.
    EXPECT_FALSE(lay_out_mem2_top_blob(arena2_lo, after_pad, loader_hi, 0xFFFFFFE0, 0x1000, nope, why));
    EXPECT_EQ(nope.code_base, 0u);
    // Both layouts share the same alignment and floor at an exact fit.
    BlobStatePlacement state;
    EXPECT_TRUE(plan_blob_state(arena2_lo, loader_hi + 0x281F, 0x2800, loader_hi, state));
    EXPECT_TRUE(lay_out_mem2_top_blob(arena2_lo, loader_hi + 0x281F, loader_hi, 0x1800, 0x1000, shot, why));
    EXPECT_EQ(state.base, loader_hi);
    EXPECT_EQ(shot.code_base, state.base);
    EXPECT_EQ(shot.new_arena2_hi, state.new_arena2_hi);
}

static void test_vsd_top_limit() {
    constexpr std::uint32_t arena_end = 0x933E0000;
    constexpr std::uint32_t resident_stage = 0x933C0000;
    constexpr std::uint32_t vsd_stage = 0x933B0000;
    constexpr std::uint32_t vsd_state_end = 0x933A0000;
    EXPECT_EQ(blob_top_limit(arena_end, 0, 0, 0), arena_end);
    // In-place pass-through has no stage, but still owns state at the top.
    const std::uint32_t in_place = blob_top_limit(arena_end, 0, 0, vsd_state_end);
    EXPECT_EQ(in_place, vsd_state_end);
    EXPECT_EQ(blob_top_limit(arena_end, resident_stage, 0, vsd_state_end), vsd_state_end);
    // A staged card continues to bound the extras by its temporary copy.
    EXPECT_EQ(blob_top_limit(arena_end, resident_stage, vsd_stage, 0), vsd_stage);
    EXPECT_EQ(blob_top_limit(arena_end, vsd_state_end, vsd_stage, 0), vsd_state_end);
    std::uint32_t end = in_place;
    std::string why;
    for (unsigned i = 0; i < 3; ++i) {
        Mem2TopBlobLayout extra;
        EXPECT_TRUE(lay_out_mem2_top_blob(0x90000800, end, 0x91800000, 0x2000, 0x4000, extra, why));
        EXPECT_TRUE(extra.state_base + 0x4000 <= vsd_state_end);
        end = extra.new_arena2_hi;
    }
    BlobStatePlacement state;
    EXPECT_TRUE(plan_blob_state(0x90000800, in_place, 0x2000, 0x91100000, state));
    EXPECT_TRUE(state.base + 0x2000 <= vsd_state_end);
}

int main() {
    test_runtime_mem2_place();
    test_mem2_code_scan();
    test_mem2_code_pieces();
    test_search_reach();
    test_arenas_clear();
    test_mem2_top_blob_stack();
    test_vsd_top_limit();
    test_choose();
    test_ipc_buffer();
    test_private_mem2_bottom();
    test_mem2();
    test_mem2_falls_back();
    test_mem1();
    test_mem2_top();
    test_off();
    if (g_failures != 0) return 1;
    std::cout << "ALL PADPLACE TESTS PASSED" << std::endl;
    return 0;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <iostream>
#include <string>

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
}

static void test_off() {
    PadLayout out;
    std::string why;
    EXPECT_FALSE(lay_out_pad(disc(PadPlace::Off), out, why));
    EXPECT_TRUE(why.find("runs no code from MEM2") != std::string::npos);
}

int main() {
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

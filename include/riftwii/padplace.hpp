// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

// Where the in-game pad code (the GameCube adapter's driver, and with
// "Controllers act as" the stand-in, runtime/pad) goes on a launch, and the
// addresses that follows from. Kept free of the hardware so the host tests
// decide the same as the launch does (wii/hooks/padhook.cpp plans with it,
// wii/launch/boot.cpp picks the place, wii/menu/memorybudget.cpp counts it).
//
// A branch reaches only 32 MB, so a hooked function in MEM1 reaches code in
// MEM2 through a 16-byte absolute jump (a veneer) in MEM1, one per hook site.
namespace riftwii {

// The pad code's hooks, one veneer each when it is in MEM2: PADRead,
// PADControlMotor, the IPC submit routine, OSSleepThread, OSSuspendThread,
// OSRestart, the KPAD read, WPADProbe, HBMCalc, HBMGetSelectBtnNum,
// KPADGetUnifiedWpadStatus, SIProbe, and the stand-in's WPADGetInfo (or
// WPADGetInfoAsync), WPADRead and WPADSetDataFormat.
constexpr std::uint32_t kPadHookSites = 15;
constexpr std::uint32_t kPadVeneerBytes = kPadHookSites * 16;
// The veneers' room at the MEM1 arena's top in an ordinary launch: all the
// MEM1 the pad code takes there.
constexpr std::uint32_t kPadVeneerRoom = (kPadVeneerBytes + 31u) & ~31u;

enum class PadPlace {
    Off,      // no pad code: the game clears MEM1's top and runs no code from MEM2 (Ghostbusters)
    Mem2,     // the MEM2 arena's bottom, its state right after; veneers at the MEM1 arena's top
    Mem2Top,  // the MEM2 arena's top with its state; veneers in low memory (code builds, Resident Evil 4)
    Mem1,     // the fallback: below the MEM1 arena's top, its state at the MEM2 arena's bottom
};

struct PadPlaceInput {
    bool code_build = false;         // a code build (Project+): the game's heaps take all of MEM1
    bool clears_mem1_top = false;    // game_clears_mem1_top (Resident Evil 4, Ghostbusters, 007)
    bool runs_no_mem2_code = false;  // game_runs_no_mem2_code (Ghostbusters)
    bool mem1_asked = false;         // settings.txt debug_off = padmem2: the old place, for a test
};

// The place the launch tries first. Mem2 may still end on Mem1 when MEM2 has
// no room (lay_out_pad).
PadPlace choose_pad_place(const PadPlaceInput& in);

// "MEM2", "MEM2's top", "MEM1", "off": for boot.log.
const char* pad_place_name(PadPlace place);

struct PadLayoutInput {
    PadPlace place = PadPlace::Mem2;
    std::uint32_t arena1_hi = 0;   // the MEM1 arena's top below everything placed before
    std::uint32_t mem1_floor = 0;  // the lowest MEM1 address a blob may take
    std::uint32_t arena2_lo = 0;   // the MEM2 arena's start above everything placed before
    std::uint32_t arena2_end = 0;  // the MEM2 arena's end (Mem2Top: below a runtime staged there)
    // This loader's own MEM2, [lo, hi): what is written before the jump must
    // stay out of it (the loader still runs). 0, 0: none to keep out of.
    std::uint32_t loader_mem2_lo = 0;
    std::uint32_t loader_mem2_hi = 0;
    std::uint32_t low_veneers = 0;  // Mem2Top: the veneers' address in low memory
    std::uint32_t code_bytes = 0;   // 32-byte multiples
    std::uint32_t state_bytes = 0;
};

struct PadLayout {
    PadPlace place = PadPlace::Off;  // as placed: Mem2 falls back to Mem1 without room in MEM2
    bool fell_back = false;          // Mem2 asked, Mem1 given
    std::uint32_t code_base = 0;
    std::uint32_t state_base = 0;
    std::uint32_t veneer = 0;         // the first veneer, 0 in MEM1
    std::uint32_t new_arena1_hi = 0;  // the MEM1 arena's new top
    std::uint32_t new_arena2_lo = 0;  // the MEM2 arena's new start
    std::uint32_t new_arena2_hi = 0;  // Mem2Top: the MEM2 arena's new end, else 0
};

// The addresses for `in.place`, or false with `why` (no room anywhere).
// `mem2_why` says why MEM2 was given up when it falls back to MEM1.
bool lay_out_pad(const PadLayoutInput& in, PadLayout& out, std::string& why, std::string* mem2_why = nullptr);

}  // namespace riftwii

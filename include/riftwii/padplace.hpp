// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/mempatch.hpp"
#include "riftwii/patch.hpp"
#include "riftwii/symsearch.hpp"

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

// Whether a game lets code run from MEM2. The SDK's memory set-up
// (ConfigMEM2_*, run by OSInit with address translation off) writes MEM2's
// mapping into DBAT4: three mtsprs, the upper word cleared first. The 2006-
// 2008 SDKs then write the same values into IBAT4, so code runs from MEM2
// (Mario Kart Wii, Brawl, Wii Sports); from 2009 on they clear IBAT4 instead,
// "mtspr IBAT4U,rZ; mtspr IBAT4L,rZ", and a jump into MEM2 is an instruction
// fault (New Super Mario Bros. Wii, Punch-Out!!, Donkey Kong Country Returns
// at their start in Dolphin, 30 Nov 2026; Ghostbusters' runtime earlier).
// Each such pair is rewritten to "mtspr IBAT4L,rL; mtspr IBAT4U,rU" with
// DBAT4's own registers, as the older SDKs do.
enum class Mem2Code {
    Runs,      // every set-up maps MEM2 for code too
    DataOnly,  // every set-up clears IBAT4, each in the known shape: `sites` turn it back on
    Unknown,   // none found, or one in another shape: MEM2 can't be counted on for code
};

// One set-up's IBAT4 writes: checked unchanged once the patches and codes are
// in (a pack's change there would leave MEM2 without code), and rewritten
// where they clear it.
struct Mem2CodeSite {
    // The whole set-up from DBAT4's first write to the isync after IBAT4's:
    // IBAT4 gets DBAT4's own registers only while nothing between them
    // changes (CodeRabbit CLI), so all of it is checked, not just IBAT4's.
    static constexpr unsigned kWindowWords = 7;
    std::uint32_t window_at = 0;
    std::uint32_t window[kWindowWords] = {};
    std::uint32_t at = 0;            // the first IBAT4 write
    unsigned words = 0;              // 3 (mtspr IBAT4U,rZ; IBAT4L,rL; IBAT4U,rU) or 2 (IBAT4U,rZ; IBAT4L,rZ)
    std::uint32_t original[3] = {};
    std::uint32_t patched[3] = {};   // the 2009+ pair as mtspr IBAT4L,rL; IBAT4U,rU; else the original
    bool rewrites() const {
        for (unsigned i = 0; i < words; ++i)
            if (patched[i] != original[i]) return true;
        return false;
    }
};

struct Mem2CodeScan {
    Mem2Code verdict = Mem2Code::Unknown;
    std::vector<Mem2CodeSite> sites;  // Runs and DataOnly: every set-up's IBAT4 writes
    std::uint32_t odd_at = 0;         // Unknown: the first DBAT4L write whose set-up isn't in either shape, 0: none
    bool no_memory = false;           // Unknown: the sites' list couldn't be held (CodeRabbit on fork #28)
    bool mixed = false;               // Unknown: set-ups of both shapes in one game (CodeRabbit on fork #28)
    bool data_only_seen = false;      // Unknown: a data-only (2009+) set-up was among them (CodeRabbit on #669)
};

Mem2CodeScan scan_mem2_code(const std::vector<CodeRange>& text);

// The MEM2 arena's bounds in low memory, which the game's heap starts and
// ends at.
constexpr std::uint32_t kMem2ArenaStartWord = 0x80003124;
constexpr std::uint32_t kMem2ArenaEndWord = 0x80003128;

// Whether a search patch may write anywhere in [start, start + bytes): its
// pattern (`original`) is looked for whole inside one region of the game's
// loaded image (`loaded`, which it searches), at starts on the patch's
// alignment, and its replacement starts at the match, so from a region its
// writes run from the first aligned start to the last aligned place the
// pattern fits plus the replacement's length, which may be past the
// region's end (CodeRabbit CLI and CodeRabbit on #669).
bool search_patch_may_write(const MemoryPatch& p, const std::vector<MemoryRegion>& loaded, std::uint32_t start,
                            std::uint32_t bytes);

// Whether a pack's memory patches may leave the MEM2 arena's start (at
// MEM2's top, its end) where the game's heap takes the pad code's memory:
// below `pad_hi` (the arena's start the layout leaves, past the pad's state),
// or at MEM2's top above `pad_lo` (its code's base). The patches go in after
// RiftWii sets the arena, so the pack's word would win (CodeRabbit on
// #669). The word is followed through the patches in the pack's order and
// judged by what it holds after them: a plain write sets it; a guarded write
// counts where its original can match what the word holds (RiftWii's own
// value never exposes the pad memory); a write of part of the word, or one
// whose guard can't be settled, may leave anything, as may a search patch
// whose replacement can reach the word from the game's loaded image
// (`loaded`, which it searches; its whole pattern must fit in one region);
// an ocarina patch writes only a blr in the game's code. Returns the patch
// that may leave it exposed, or null.
const MemoryPatch* pack_exposes_pad_arena(const std::vector<MemoryPatch>& patches, PadPlace place,
                                          std::uint32_t pad_lo, std::uint32_t pad_hi,
                                          const std::vector<MemoryRegion>& loaded);

}  // namespace riftwii

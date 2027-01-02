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
// WPADGetInfoAsync), WPADRead, WPADSetDataFormat and WPADControlMotor. The
// sixteenth (WPADControlMotor, #658) still fits the same 256 bytes of MEM1.
constexpr std::uint32_t kPadHookSites = 16;
constexpr std::uint32_t kPadVeneerBytes = kPadHookSites * 16;
// The veneers' room at the MEM1 arena's top in an ordinary launch: all the
// MEM1 the pad code takes there.
constexpr std::uint32_t kPadVeneerRoom = (kPadVeneerBytes + 31u) & ~31u;

// The IPC buffer: the memory IOS sets aside for the game's SDK to talk to it
// with, right above the MEM2 arena (its bounds are the words at 0x80003130
// and 0x80003134; 128 KB on a Wii U's vWii and in Dolphin). The SDK takes its
// small heaps from the start of it and leaves the rest unused, so the pad
// code at its end costs the game nothing of either arena. What must stay free
// for the game: more than the most any of 59 games' programs can take, online
// play included (Mario Sports Mix, 58,184 bytes; four running in Dolphin took
// 26 to 37 KB, 28 Dec 2026). Skylanders: Swap Force ran out of memory while
// loading with the pad code in its MEM2 arena (#906).
constexpr std::uint32_t kIpcBufferKept = 64 * 1024;
// The size it has had wherever it was read, for the menu's estimate alone: a
// launch reads the bounds.
constexpr std::uint32_t kIpcBufferUsualBytes = 128 * 1024;
constexpr bool pad_fits_ipc_buffer(std::uint32_t buffer_bytes, std::uint32_t pad_bytes) {
    return buffer_bytes >= kIpcBufferKept && pad_bytes <= buffer_bytes - kIpcBufferKept;
}

enum class PadPlace {
    Off,      // no pad code: the game clears MEM1's top and runs no code from MEM2 (no game now; Ghostbusters before #734)
    Ipc,      // the IPC buffer's end, its state right after; veneers at the MEM1 arena's top
    Mem2,     // the MEM2 arena's bottom, its state right after; veneers at the MEM1 arena's top
    Mem2Top,  // the MEM2 arena's top with its state; veneers in low memory (code builds, Resident Evil 4, Ghostbusters)
    Mem1,     // below MEM1's arena top; state at MEM2's bottom, or top with state_top_floor
};

struct PadPlaceInput {
    bool code_build = false;         // a code build (Project+): the game's heaps take all of MEM1
    bool clears_mem1_top = false;    // game_clears_mem1_top (Resident Evil 4, Ghostbusters, 007)
    bool keeps_mem2_bottom = false;  // game_keeps_mem2_bottom (Twilight Princess)
    bool runs_no_mem2_code = false;  // game_runs_no_mem2_code (no game listed now)
    bool mem1_asked = false;         // settings.txt debug_off = padmem2: the old place, for a test
};

// The place the launch goes for. For Mem2 a disc game's launch tries Ipc
// before it (plan_pad_hook), and Mem2 may still end on Mem1 when MEM2 has no
// room (lay_out_pad).
PadPlace choose_pad_place(const PadPlaceInput& in);

// Whether the pad code is reached through jumps just below the MEM1 arena's
// top (kPadVeneerRoom bytes of it).
constexpr bool pad_jumps_at_arena_top(PadPlace place) { return place == PadPlace::Ipc || place == PadPlace::Mem2; }

// "the IPC buffer", "MEM2", "MEM2's top", "MEM1", "off": for boot.log.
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
    std::uint32_t state_top_floor = 0;  // nonzero: state at MEM2's top, minimum address there
    std::uint32_t low_veneers = 0;  // Mem2Top: the veneers' address in low memory
    std::uint32_t ipc_lo = 0;       // Ipc: the IPC buffer's bounds, as IOS left them
    std::uint32_t ipc_hi = 0;
    // The part of it this loader's own library has taken for its requests to
    // IOS, [lo, hi): still in use when the pad code is written. 0, 0: none.
    std::uint32_t loader_ipc_lo = 0;
    std::uint32_t loader_ipc_hi = 0;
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
    std::uint32_t new_ipc_hi = 0;     // Ipc: the IPC buffer's new end, else 0
};

// The addresses for `in.place`, or false with `why` (no room anywhere).
// `mem2_why` says why MEM2 was given up when it falls back to MEM1.
bool lay_out_pad(const PadLayoutInput& in, PadLayout& out, std::string& why, std::string* mem2_why = nullptr);

// Placement for an extra's blob (screenshots, crash recorder, Wii Remote log)
// at the top of the MEM2 arena when the game clears MEM1's top and runs code
// from MEM2 (Resident Evil 4, 007 Quantum of Solace).
struct Mem2TopBlobLayout {
    std::uint32_t code_base = 0;
    std::uint32_t state_base = 0;
    std::uint32_t new_arena2_hi = 0;
};

// Places `code_bytes` then `state_bytes` (32-byte multiples) below
// `arena2_end`, above `arena2_lo` and above this loader's MEM2
// (`loader_mem2_hi`). Returns false with `why` when there is no room.
bool lay_out_mem2_top_blob(std::uint32_t arena2_lo, std::uint32_t arena2_end, std::uint32_t loader_mem2_hi,
                           std::uint32_t code_bytes, std::uint32_t state_bytes, Mem2TopBlobLayout& out,
                           std::string& why);

// Whether a game lets code run from MEM2. The SDK's memory set-up
// (ConfigMEM2_*, run by OSInit with address translation off) writes MEM2's
// mapping into DBAT4, and in its 52 and 56 MB layouts (the ones a Wii and
// Dolphin get) DBAT6 and DBAT7 too, BAT4 then covering only MEM2's first 32
// MB and BAT7 its top: three mtsprs each, the upper word cleared first. The
// 2006-2008 SDKs then write the same values into the IBAT, so code runs from
// MEM2 (Mario Kart Wii, Brawl, Wii Sports); from 2009 on they clear it
// instead, "mtspr IBATnU,rZ; mtspr IBATnL,rZ", and a jump into MEM2 is an
// instruction fault (New Super Mario Bros. Wii, Punch-Out!!, Donkey Kong
// Country Returns at their start in Dolphin, 30 Nov 2026; Ghostbusters at
// MEM2's top with IBAT4 alone rewritten, 2 Dec). Each such pair is rewritten
// to "mtspr IBATnL,rL; mtspr IBATnU,rU" with the DBAT's own registers, as the
// older SDKs do.
enum class Mem2Code {
    Runs,      // every piece of every set-up maps MEM2 for code too
    DataOnly,  // every piece clears its IBAT, each in the known shape: `sites` turn them back on
    Unknown,   // none found, or one in another shape: MEM2 can't be counted on for code
};

// One piece of a set-up (BAT4, BAT6 or BAT7) and its IBAT writes: checked
// unchanged once the patches and codes are in (a pack's change there would
// leave MEM2 without code), and rewritten where they clear the IBAT. A piece
// the set-up switches off (both DBAT words zero) maps nothing and isn't one.
struct Mem2CodeSite {
    // The whole piece from the DBAT's first write to the isync after the
    // IBAT's: the IBAT gets the DBAT's own registers only while nothing
    // between them changes (CodeRabbit CLI), so all of it is checked.
    static constexpr unsigned kWindowWords = 7;
    std::uint32_t window_at = 0;
    std::uint32_t window[kWindowWords] = {};
    std::uint32_t at = 0;            // the first IBAT write
    unsigned bat = 4;                // which BAT: 4, 6 or 7
    unsigned words = 0;              // 3 (mtspr IBATnU,rZ; IBATnL,rL; IBATnU,rU) or 2 (IBATnU,rZ; IBATnL,rZ)
    std::uint32_t original[3] = {};
    std::uint32_t patched[3] = {};   // the 2009+ pair as mtspr IBATnL,rL; IBATnU,rU; else the original
    bool rewrites() const {
        for (unsigned i = 0; i < words; ++i)
            if (patched[i] != original[i]) return true;
        return false;
    }
};

struct Mem2CodeScan {
    Mem2Code verdict = Mem2Code::Unknown;
    std::vector<Mem2CodeSite> sites;  // Runs and DataOnly: every piece's IBAT writes
    std::uint32_t odd_at = 0;         // Unknown: the first DBATnL write whose piece isn't in either shape, 0: none
    bool no_memory = false;           // Unknown: the sites' list couldn't be held (CodeRabbit on fork #28)
    bool mixed = false;               // Unknown: set-ups of both shapes in one game (CodeRabbit on fork #28)
    bool data_only_seen = false;      // Unknown: a data-only (2009+) set-up was among them (CodeRabbit on #669)
};

Mem2CodeScan scan_mem2_code(const std::vector<CodeRange>& text);

// Where the resident runtime of a game that clears MEM1's top goes, from
// its MEM2 scan and whether a reason against counting on MEM2 for code was
// found (a pack's patch on a set-up, a set-up in an unknown shape).
enum class RuntimeMem2 {
    Top,         // MEM2's top: the game runs code there itself, or isn't known not to
                 // (Resident Evil 4 and Quantum of Solace map it for code, as they always did)
    TopRewrite,  // MEM2's top, with the game's data-only set-ups rewritten for code (Ghostbusters)
    Mem1,        // MEM1 below the FST: a data-only game whose set-ups can't be rewritten
};
RuntimeMem2 runtime_mem2_place(const Mem2CodeScan& scan, bool has_reason);

// Whether a search patch may write anywhere in [start, start + bytes): its
// pattern (`original`) is looked for whole inside one region of the game's
// loaded image (`loaded`, which it searches), at starts on the patch's
// alignment, and its replacement starts at the match, so from a region its
// writes run from the first aligned start to the last aligned place the
// pattern fits plus the replacement's length, which may be past the
// region's end (CodeRabbit CLI and CodeRabbit on #669).
bool search_patch_may_write(const MemoryPatch& p, const std::vector<MemoryRegion>& loaded, std::uint32_t start,
                            std::uint32_t bytes);

// The pad code's memory, as install_pad_hook and the codes' run check it:
// its code, its state, and its veneers (0 bytes: none).
struct PadSpans {
    PadPlace place = PadPlace::Off;
    bool state_at_mem2_top = false;
    std::uint32_t code_base = 0, code_bytes = 0;
    std::uint32_t state_base = 0, state_bytes = 0;
    std::uint32_t veneer = 0, veneer_bytes = 0;
};

// Whether the game's arenas, as the words in low memory give them when it
// starts, leave the pad code's memory out of its heaps: the MEM1 arena's top
// (both copies, 0x80000034 and 0x80003110) at or below the pad's part of
// MEM1 (its code on the MEM1 fallback, its veneers below the arena's top for
// MEM2), the MEM2 arena's start (0x80003124) at or past the end of its state
// (MEM2 and the MEM1 fallback), and at MEM2's top the arena's end
// (0x80003128) at or below its code (or state for a MEM1 blob with
// state_at_mem2_top). In the IPC buffer that buffer's end (0x80003134) at or
// below its code. A pack's patch or a code can write any
// of these words, which the patcher doesn't keep out, so they are read as
// they are at install and again after the codes' run (CodeRabbit on #669).
bool pad_arenas_clear(const PadSpans& pad, std::uint32_t arena1_hi, std::uint32_t os_arena1_hi,
                      std::uint32_t arena2_lo, std::uint32_t arena2_hi, std::uint32_t ipc_hi);

}  // namespace riftwii

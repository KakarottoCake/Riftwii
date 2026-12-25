// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: USB Loader GX contributors <https://github.com/wiidev/usbloadergx>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/dol.hpp"
#include "riftwii/returnto.hpp"

// USB Loader GX's fixes for particular games, applied the way its
// gamepatches() and GameBooter.cpp apply them (https://github.com/wiidev/usbloadergx
// at commit e25c4f3501ed957b7db73f79c51fdf00715ab2e2; NOTICE.md):
//  - the per-game patches it makes at every launch: Kirby's Return to Dream
//    Land's MetaFortress (crediar's patch), New Super Mario Bros. Wii's BCA
//    check and Prince of Persia: The Forgotten Sands (as WIP codes), Resident
//    Evil 4's GameCube controllers;
//  - anti_002_fix, the older error #002 check in a game's code;
//  - patch_sdcard, for games read from an SD card;
//  - PatchFix480p, a game's wrong 480p setting for the video encoder;
//  - vidolpatcher (WiiPower's "VIDTV patch"), RiftWii's per-game Region
//    video fix;
//  - exclude_game: the games whose code its other extras stay out of;
//  - the per-game preferences: speaker_patch and motor_patch (the Wii
//    Remote's speaker and rumble off), PatchAspectRatio (4:3 or 16:9 kept
//    whatever the console says) and WiiPower's PatchCountryStrings
//    (RiftWii's Region strings fix).
// `loaded` is what the apploader filled; nothing outside it is written.
namespace riftwii {

struct GxReport {
    std::vector<std::string> notes;  // one line each, for boot.log
};

struct VideoSettings;

// One instruction in the US menu, three games and disc loader. Zero means
// that executable has no such instruction. The switch stub checks a whole
// column against the new executable before writing anything.
struct TrilogyInstruction {
    std::uint32_t address[5];
    std::uint32_t original;
    std::uint32_t replacement;
};

struct TrilogyVideo {
    std::vector<TrilogyInstruction> instructions;
    std::uint32_t jump = 0;
};

// Consume only Trilogy's sizing options before the generic mode pass.
// Keep the plan for the games loaded after the menu.
bool patch_trilogy_video(const std::string& game_id, const std::vector<CodeSpan>& loaded,
                         VideoSettings& video, GxReport& report, bool own_executable,
                         TrilogyVideo& plan);
void trilogy_code_hook(TrilogyVideo& plan, bool audio);

// exclude_game(id, false): Prince of Persia: The Forgotten Sands, Driver:
// San Francisco, The Adventures of Tintin, We Dare. They check their own
// code (MetaFortress), so GX leaves its code-changing extras out of them.
// RiftWii adds The Smurfs: Dance Party (SDU?41), MetaFortress's best known
// victim ("MetaFortress response!" on a tester's Wii).
bool gx_protected_game(const std::string& game_id);

// All launch paths use this rule before changing a game's loaded bytes.
// Only the game's own GX fix and system state outside its image are safe
// for games whose MetaFortress checks are still present.
enum class GamePatchKind {
    PerGameFix,
    SystemGlobals,
    VideoModes,
    Language,
    RegionVideo,
    RegionStrings,
    PictureFilters,
    Rumble,
    Speaker,
    Aspect,
    Error002,
    SdCard,
    Fix480p,
    Cheats,
    PackMemory,
    PackFiles,
    RuntimeHooks,
    VirtualSd,
    Wfc,
    ReturnTo,
    Debug
};
bool gx_patch_allowed(const std::string& game_id, GamePatchKind kind);

// Kirby's Return to Dream Land checks its code too, but GX patches the
// checks out of it (gx_game_patches), so changing it is safe afterwards.
bool gx_kirby_game(const std::string& game_id);

// Games that clear MEM1 up to their FST, past the arena's end the loader
// set: Resident Evil 4 Wii Edition does at its title screen. Whatever a
// loader puts below the FST is wiped, so RiftWii's blobs stay out.
bool game_clears_mem1_top(const std::string& game_id);
// Games that use the bottom of MEM2 themselves, whatever the MEM2 arena's
// start says (Twilight Princess). Their code can stay in MEM1; all state
// and buffers in MEM2 must instead be reserved from its top.
bool game_keeps_mem2_bottom(const std::string& game_id);
// The end of that private memory, excluded from every top reservation.
constexpr std::uint32_t kGameMem2BottomEnd = 0x91100000;
// Of the games that clear MEM1's top, the ones whose SDK maps no MEM2 for instructions: the runtime
// (an RVZ's reads, a pack's files) cannot move its code to the top of MEM2
// for them, and stays below the FST, where the game overwrites it.
bool game_runs_no_mem2_code(const std::string& game_id);
// Games whose own heaps leave too little of MEM1 for the runtime's code
// (a pack's files, saves on the card, an RVZ): it goes to MEM2 with its
// data, and only the small jumps into it stay at the MEM1 arena's top. The
// adapter, screenshots and crash recorder stay where they are. Never a game
// of game_runs_no_mem2_code.
bool game_needs_runtime_code_in_mem2(const std::string& game_id);
// Games that need nearly all of MEM2, so the few hundred KB an RVZ's reader
// takes in game can be too much (the menu says so before an RVZ launch).
bool game_needs_most_of_mem2(const std::string& game_id);
bool game_shares_music_beat(const std::string& game_id);
bool game_polls_one_remote(const std::string& game_id);
bool game_polls_connected_remotes(const std::string& game_id);
bool game_loads_until_remote_connects(const std::string& game_id);
bool game_loads_in_small_reads(const std::string& game_id);

// GameCube games that write past ArenaHi into MEM1's top. The loader
// raises ArenaLo and keeps its runtime below the game's arena instead.
bool gc_game_clears_mem1_top(const std::string& game_id);

// GameCube games (the native loader, gcnative.cpp) whose ARAM addresses
// must stay as the SDK gives them: raising them to 0x10004000, for the
// sound program to read MEM2, breaks a check or a size sum of their own
// (Splinter Cell: Double Agent's VMInit size, 0x01000000 minus the base,
// wraps; see gxpatches.cpp). Hudson's sound
// manager in Mario Party 4 to 7 and DDR Mario Mix (msmSysInit, its ARAM end fixed at 0x808000) tests
// ARGetBaseAddress() plus its sound data's size against that end, sees no
// room and stops in an endless loop before the first frame. Their
// addresses are never raised: in Dolphin, where the sound program is left
// alone, their sound still plays from MEM1, but on a Wii Mario Party 4's
// program is itself patched (its AX entry in riftwii/gcdsp.hpp), so it reads MEM2 and sounds right;
// one whose program no entry knows would still run, with its sound read from MEM1.
bool gc_keeps_aram_addresses(const std::string& game_id);

// GameCube games whose file loader thread takes a queued load as soon as a
// read finishes and allocates from JSystem's current heap, a single global:
// with reads at the SD card's speed it can wake while another thread has
// made a small, full heap current (Luigi's Mansion: a 512 KB solid heap for
// a room's models) and gets nothing. The native loader makes each load use
// the heap current where it was queued for its read buffer. Callbacks use
// that heap only when the current heap is temporary; on the game's two
// main heaps or JKRHeap's root/system heaps they keep the game's choice
// (gcnative.cpp's find_lm_loader, gcload.hpp). A callback's archive can
// outlive its buffer: forcing game_usa.szp's callback onto its queued
// scene heap destroyed the global archive during scene cleanup after
// the progressive prompt.
bool gc_loads_use_queued_heap(const std::string& game_id);

// Why a GameCube game's 16:9 stays off whatever is picked
// (gc_widescreen_on): widening its 3D camera (GXSetProjection's
// perspective projections, gcnative.cpp) was seen to go wrong in it, or
// in a game made from it. The game page dims the row and says so.
enum class GcWidescreenOff {
    no,             // 16:9 as picked
    screen_copies,  // seen wrong on a Wii (a doubled picture, smears): Sunshine and its mods
};
GcWidescreenOff gc_widescreen_off(const std::string& game_id);

// GameCube games whose restart (Reset, riftwii/gcreset.hpp) is known to
// work: MEM1 put back as it was at the jump and the game started at its
// entry again. Every other game goes back to RiftWii on Reset, as holding
// HOME does, until its restart has been seen to work.
bool gc_restart_known_to_work(const std::string& game_id);

// A word of a GameCube game's code that is replaced for Wii mode, where the
// game is checked to hold `expected` at `address` first (the address is that
// game's own: no search finds a mistake like this). `what` is the log line.
struct GcCodeFix {
    std::uint32_t address;
    std::uint32_t expected;
    std::uint32_t replacement;
    const char* what;
};

// The code fixes of a GameCube game, by its exact ID (empty for most).
// Eternal Darkness (USA, GEDE01) froze on its opening quote in Wii mode:
// its GX draw-done callback (0x801eb09c, run from the GX finish interrupt)
// does OSReceiveMessage(queue, 0, OS_MESSAGE_BLOCK) on a one-message queue
// that the main loop posts to just after GXSetDrawDone. When the interrupt
// came first, the queue was empty, the callback went to sleep inside the
// interrupt, and with it the interrupted main thread, the only poster:
// nothing woke it again. The fix makes that receive not block (`li r5,0`,
// the game ignores the result), so a message that has not been posted yet
// is taken by the next draw-done instead. Found from the game's code and
// a Dolphin run (the freeze at the first callback, gone with the change).
std::vector<GcCodeFix> gc_code_fixes(const std::string& game_id);

// Games whose main.dol only starts another executable on the disc (EA's
// 2007 games among them): the FST index of the one to start in its place,
// 0 for none. Started through main.dol, Madden NFL 08 from an RVZ stopped
// on a disc error. The indexes are USB Loader GX's (defaultAltDol).
std::uint32_t game_start_file(const std::string& game_id);

// patch_nsmb, patch_pop, patch_kirby, patch_re4, then anti_002_fix over
// each loaded part unless the game's code checks forbid that generic fix.
// `dol` is the game's executable as the apploader saw it
// (for the WIP codes' file offsets). With `own_executable` (a pack's
// main.dol in place of the game's) the patches GX writes to fixed
// addresses (Kirby's, Resident Evil 4's) are left out: that code is not
// where they point; the WIP codes check each byte first. Returns how many
// words changed.
unsigned gx_game_patches(const std::string& game_id, const DolHeader& dol, const std::vector<CodeSpan>& loaded,
                         GxReport& report, bool own_executable = false);

// patch_sdcard: Excite Truck and Kirby's Return to Dream Land read from an
// SD card (the game image itself on the card).
unsigned gx_sd_card_patches(const std::string& game_id, const std::vector<CodeSpan>& loaded, GxReport& report);

// PatchFix480p: the __VISendI2CData call that sends the video encoder 1
// where 480p needs 3, sent through two instructions placed in the game's
// spare room (find_safe_space). False when the game has neither.
bool gx_fix_480p(const std::vector<CodeSpan>& loaded, GxReport& report);

// The Region video fix, after GX's vidolpatcher (its "VIDTV Patch", off
// unless chosen): where the game's
// video setup reads the NTSC-J bit of the VI's DTV status register (0x6E,
// bit 1; "rlwinm r0, r0, 31, 31, 31" after a "beq; blt; b" switch), it
// gets the value that matches the game's region instead: 0 for a US game
// (region letter E), 1 for a Japanese one (J). Other regions are left
// alone, as GX leaves them. Returns how many reads changed.
unsigned gx_region_video_fix(char region, const std::vector<CodeSpan>& loaded, GxReport& report);
// speaker_patch: WPADControlSpeaker returns at once, so the Wii Remote's
// speaker never turns on. The first match in each loaded part, as GX
// patches each DOL section. Returns how many functions changed.
unsigned gx_speaker_off(const std::vector<CodeSpan>& loaded, GxReport& report);
// motor_patch: WPADControlMotor returns at once: no rumble.
unsigned gx_rumble_off(const std::vector<CodeSpan>& loaded, GxReport& report);
// PatchAspectRatio: the SDK's read of the console's widescreen setting
// gives 16:9 (`widescreen`) or 4:3 instead.
unsigned gx_force_aspect(bool widescreen, const std::vector<CodeSpan>& loaded, GxReport& report);
// PatchCountryStrings (WiiPower's), the Region strings fix: the game's
// country tables (a region number and two letters, "\1US\0") name the
// console's region; each that names the console's region is changed to
// the game's, so an import finds its own. `console_region` is CONF's:
// 0 Japan, 1 USA, 2 Europe, 4 Korea, 5 China; `game_region` the game ID's
// fourth letter. Returns how many strings changed.
unsigned gx_country_strings(int console_region, char game_region, const std::vector<CodeSpan>& loaded,
                            GxReport& report);

// GameBooter.cpp's cIOS choice for a game whose cIOS is automatic: the d2x
// slot whose base is the IOS the game asks for, else the next base up,
// else the highest. Brawl (RSB) asks for 56 (its mods need it), SpongeBob's
// Boating Bash (SBV) gets 58 or 38 when there is no base 53, and a game
// whose saves or image are on the SD card only takes bases 56-60.
struct D2xSlot {
    int slot = 0;
    int base = 0;
};
int gx_pick_cios(const std::string& game_id, int requested_ios, std::vector<D2xSlot> slots, bool sd_card,
                 std::string& why);

// Games that read a USB keyboard through IOS's /dev/usb/kbd: Animal
// Crossing: City Folk (RUU) and Monster Hunter Tri (RMH, its chat).
bool game_uses_usb_keyboard(const std::string& game_id);
// Whether an IOS, or a d2x cIOS on that base, has /dev/usb/kbd: IOS30 and
// up, but not 57-59, whose new USB stack has no keyboard driver (as
// Dolphin's VersionInfo.cpp has it; City Folk under IOS58 in Dolphin:
// "Unknown device: /dev/usb/kbd").
bool ios_has_usb_keyboard(int ios);
// `order` (cIOS slots to try) with the slots whose base has the keyboard
// driver first, then the others, each group as it was. The d2x slots not
// in `order` that have it are tried too. With the SD card in use, a base
// below 56 goes last, after the ones without the keyboard: GX keeps the
// SD card to bases 56-60 (see gx_pick_cios), and a pack that fails in game
// is worse than no keyboard.
std::vector<int> keyboard_slots_first(const std::vector<int>& order, const std::vector<D2xSlot>& slots,
                                      bool sd_card);

// Keep the existing automatic choices first, then try every other installed
// d2x slot with a readable base. Extras are nearest to requested_ios by base
// number, with slot number breaking ties; without a requested IOS, by slot.
// The caller supplies only allowed d2x slots, never other cIOS families.
// Unknown bases add nothing, so consoles without AHBPROT keep their order.
// For a game read from the SD card, only extras whose base can read it
// (d2x_base_reads_sd) are added.
std::vector<int> append_d2x_fallbacks(const std::vector<int>& preferred, const std::vector<D2xSlot>& slots,
                                      int requested_ios, bool sd_card);

// The d2x bases USB Loader GX starts SD card games on: 56 to 60.
bool d2x_base_reads_sd(int base);

// A copied NAND on SD needs the bases that read the card first (#437).
// Keep each group's existing preference order; other paths keep it all.
// Apply only to automatic choices, after any explicit player choice.
std::vector<int> channel_cios_order(const std::string& emu_nand, std::vector<int> order,
                                  const std::vector<D2xSlot>& slots);

}  // namespace riftwii

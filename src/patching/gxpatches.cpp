// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: USB Loader GX contributors <https://github.com/wiidev/usbloadergx>
// SPDX-FileCopyrightText: crediar
// SPDX-FileCopyrightText: WiiPower
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gxpatches.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/codehook.hpp"
#include "riftwii/videopatch.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace riftwii {
namespace {

#include "gxkirby.inc"

void put32(std::uint8_t* p, std::uint32_t v) {
    p[0] = std::uint8_t(v >> 24);
    p[1] = std::uint8_t(v >> 16);
    p[2] = std::uint8_t(v >> 8);
    p[3] = std::uint8_t(v);
}

// The loaded bytes at `address` when all `length` of them are loaded.
std::uint8_t* at(const std::vector<CodeSpan>& loaded, std::uint32_t address, std::size_t length) {
    for (const CodeSpan& s : loaded) {
        if (address >= s.address && address - s.address <= s.size && length <= s.size - (address - s.address))
            return s.bytes + (address - s.address);
    }
    return nullptr;
}

std::string hex(std::uint32_t v) {
    char buf[12];
    std::snprintf(buf, sizeof(buf), "0x%08x", static_cast<unsigned>(v));
    return buf;
}

bool id_is(const std::string& id, const char* want) {
    const std::size_t n = std::strlen(want);
    return id.size() >= n && id.compare(0, n, want) == 0;
}

// *(u32 *)address = value, as GX writes them.
struct Store {
    std::uint32_t address, value;
};

unsigned store_all(const std::vector<CodeSpan>& loaded, const Store* stores, std::size_t count, unsigned& missing) {
    unsigned done = 0;
    for (std::size_t i = 0; i < count; ++i) {
        std::uint8_t* p = at(loaded, stores[i].address, 4);
        if (!p) {
            ++missing;
            continue;
        }
        put32(p, stores[i].value);
        ++done;
    }
    return done;
}

// patch_kirby: kirbypatch.c, as the table tools/gx_kirby_table.py made.
unsigned kirby(const std::string& id, const std::vector<CodeSpan>& loaded, GxReport& report) {
    const std::uint32_t* table = nullptr;
    std::size_t count = 0;
    if (id_is(id, "SUKE01")) table = kKirbySUKE01, count = sizeof(kKirbySUKE01) / 4;
    else if (id_is(id, "SUKP01")) table = kKirbySUKP01, count = sizeof(kKirbySUKP01) / 4;
    else if (id_is(id, "SUKJ01")) table = kKirbySUKJ01, count = sizeof(kKirbySUKJ01) / 4;
    else if (id_is(id, "SUKK01")) table = kKirbySUKK01, count = sizeof(kKirbySUKK01) / 4;
    if (!table) return 0;
    unsigned done = 0, missing = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t address = 0x80000000u | (table[i] & 0x00FFFFFFu);
        std::uint8_t* p = at(loaded, address, 4);
        if (!p) {
            ++missing;
            continue;
        }
        put32(p, kKirbyValues[table[i] >> 24]);
        ++done;
    }
    report.notes.push_back("MetaFortress (Kirby's Return to Dream Land): " + std::to_string(done) + " checks patched" +
                           (missing ? ", " + std::to_string(missing) + " outside the game" : std::string()));
    return done;
}

// patch_re4: GameCube controllers in Resident Evil 4 Wii Edition.
unsigned re4(const std::string& id, const std::vector<CodeSpan>& loaded, GxReport& report) {
    Store s{0, 0x38600001u};
    if (id_is(id, "RB4E08")) s.address = 0x8016B260u;
    else if (id_is(id, "RB4P08")) s.address = 0x8016B094u;
    else if (id_is(id, "RB4X08")) s.address = 0x8016B0C8u;
    else return 0;
    unsigned missing = 0;
    const unsigned done = store_all(loaded, &s, 1, missing);
    report.notes.push_back(std::string("Resident Evil 4: GameCube controllers ") + (done ? "on" : "not patched (not loaded)"));
    return done;
}

// WIP codes (wip.cpp's do_wip_code): byte offsets into the executable as
// the apploader loads it after its first three reads, that is the DOL
// header then its sections in order; each byte changes only where it holds
// the expected one.
struct Wip {
    std::uint32_t offset, original, replacement;
};

unsigned wip(const DolHeader& dol, const std::vector<CodeSpan>& loaded, const Wip* codes, std::size_t count,
             unsigned& mismatched) {
    unsigned done = 0;
    for (std::size_t c = 0; c < count; ++c) {
        for (std::uint32_t n = 0; n < 4; ++n) {
            const std::uint32_t offset = codes[c].offset + n;
            std::uint32_t position = 0x100;  // the header, GX's fourth load
            std::uint32_t address = 0;
            for (const DolSection& s : dol.sections) {
                if (!s.used()) continue;
                if (offset >= position && offset - position < s.size) {
                    address = s.address + (offset - position);
                    break;
                }
                position += s.size;
            }
            std::uint8_t* p = address ? at(loaded, address, 1) : nullptr;
            const std::uint8_t want = std::uint8_t(codes[c].original >> (24 - 8 * n));
            if (!p || *p != want) {
                ++mismatched;
                continue;
            }
            *p = std::uint8_t(codes[c].replacement >> (24 - 8 * n));
            ++done;
        }
    }
    return done;
}

unsigned nsmb(const std::string& id, const DolHeader& dol, const std::vector<CodeSpan>& loaded, GxReport& report) {
    static const Wip kE[] = {{0x001AB610, 0x9421FFD0, 0x4E800020}, {0x001CED53, 0xDA000000, 0x71000000},
                             {0x001CED6B, 0xDA000000, 0x71000000}};
    static const Wip kP[] = {{0x001AB750, 0x9421FFD0, 0x4E800020}, {0x001CEE90, 0x38A000DA, 0x38A00071},
                             {0x001CEEA8, 0x388000DA, 0x38800071}};
    static const Wip kJ[] = {{0x001AB420, 0x9421FFD0, 0x4E800020}, {0x001CEB63, 0xDA000000, 0x71000000},
                             {0x001CEB7B, 0xDA000000, 0x71000000}};
    const Wip* codes = id_is(id, "SMNE01") ? kE : id_is(id, "SMNP01") ? kP : id_is(id, "SMNJ01") ? kJ : nullptr;
    if (!codes) return 0;
    unsigned mismatched = 0;
    const unsigned done = wip(dol, loaded, codes, 3, mismatched);
    report.notes.push_back("New Super Mario Bros. Wii: BCA check " + std::to_string(done) + " byte(s) patched" +
                           (mismatched ? ", " + std::to_string(mismatched) + " not as expected" : std::string()));
    return done;
}

unsigned prince_of_persia(const std::string& id, const DolHeader& dol, const std::vector<CodeSpan>& loaded,
                          GxReport& report) {
    if (!id_is(id, "SPX") && !id_is(id, "RPW")) return 0;
    static const Wip kCodes[] = {{0x007AAC6A, 0x7A6B6F6A, 0x6F6A7A6B},
                                 {0x007AAC75, 0x7C7A6939, 0x69397C7A},
                                 {0x007AAC82, 0x7376686B, 0x686B7376},
                                 {0x007AAC92, 0x80717570, 0x75708071},
                                 {0x007AAC9D, 0x82806F3F, 0x6F3F8280}};
    unsigned mismatched = 0;
    const unsigned done = wip(dol, loaded, kCodes, 5, mismatched);
    report.notes.push_back("Prince of Persia: " + std::to_string(done) + " byte(s) patched" +
                           (mismatched ? ", " + std::to_string(mismatched) + " not as expected" : std::string()));
    return done;
}

// anti_002_fix (WiiPower): "cmpwi r0,0; b +0x214; lis r3,0x8000" becomes a
// "bne +0x214", once, in each loaded part.
unsigned anti_002(const std::vector<CodeSpan>& loaded, GxReport& report) {
    unsigned done = 0;
    for (const CodeSpan& s : loaded) {
        for (std::size_t i = 0; i + 12 <= s.size; i += 4) {
            if (be32(s.bytes + i) == 0x2C000000u && be32(s.bytes + i + 4) == 0x48000214u &&
                be32(s.bytes + i + 8) == 0x3C608000u) {
                put32(s.bytes + i + 4, 0x40820214u);
                report.notes.push_back("Error #002 check at " + hex(s.address + std::uint32_t(i + 4)) + " patched");
                ++done;
                break;
            }
        }
    }
    return done;
}

// The US menu, Prime, Echoes and Corruption each load a separate copy of
// the same display code. Alter its final output, after the game's own
// adjustments. Changing xfbHeight would also enlarge the game's viewport
// and cut off the copyright line. Keep the logical 640 x 448 picture.
using Sites = std::array<std::uint32_t, 5>;
constexpr Sites kDisplay = {0x804A014C, 0x803D1848, 0x80404560, 0x804F21A0};
constexpr Sites kCopy = {0x803992EC, 0x803521EC, 0x80370D30, 0x803E7368};
// The first jump goes to the disc's loader while the old game is still
// in memory. Its own jump at 0x81334080 runs after the new game is loaded.
// Only these last three checks have a fifth address.
constexpr Sites kJump = {0x8048F6E8, 0x803C18A4, 0x803F45BC, 0x804E173C, 0x81334080};

TrilogyInstruction instruction(const Sites& sites, int offset, std::uint32_t original,
                               std::uint32_t replacement) {
    TrilogyInstruction result = {{}, original, replacement};
    for (unsigned i = 0; i < sites.size(); ++i) {
        if (sites[i]) result.address[i] = sites[i] + offset;
    }
    return result;
}

bool matches_menu(const std::vector<CodeSpan>& loaded, const TrilogyInstruction& op) {
    if (!op.address[0]) return true;
    const auto* p = at(loaded, op.address[0], 4);
    return p && be32(p) == op.original;
}

bool matches_menu(const std::vector<CodeSpan>& loaded, const TrilogyVideo& plan) {
    for (const auto& op : plan.instructions) {
        if (!matches_menu(loaded, op)) return false;
    }
    return true;
}

void trilogy_height(TrilogyVideo& plan) {
    auto& ops = plan.instructions;
    // The scaler can produce one extra line. Both allocations use this
    // product. 448 * 1400 gives room for 490 lines at a 1280-byte stride.
    ops.push_back(instruction({0x803412A8, 0, 0, 0x8038DBE4}, 0, 0x1FBF0500, 0x1FBF0578));
    ops.push_back(instruction({0, 0x8030F5FC, 0x80320E5C, 0}, 0, 0x1FBD0500, 0x1FBD0578));
    ops.push_back(instruction(kCopy, 0, 0xA07E0008, 0x386001E0));       // copy to 480 lines
    ops.push_back(instruction(kDisplay, -0x1C, 0xA11E000C, 0x39000000));  // y = 0
    ops.push_back(instruction(kDisplay, 0, 0xA0BE0008, 0x38A001E0));    // display 480 lines

    // When starting a game the menu parks the loading picture just below
    // 0x81200000. This count sets the address, copy length, cache flush
    // and preserved region together. At 448 the last 32 lines read past
    // the copy into zero-filled memory (green in YUV).
    ops.push_back(instruction({0x80265438, 0, 0, 0}, 0, 0x386001C0, 0x386001E0));

    // The menu draws a three-pixel inset inside its 640-pixel canvas.
    // Expand the horizontal half-width from 320 to 323 around the same
    // center. Leave the TV width and the stride alone. The games have
    // no such inset. The menu's 3.0f constant is at r2 - 0x7F50.
    constexpr Sites viewport = {0x804845D4};
    ops.push_back(instruction(viewport, 0, 0xC0060544, 0xC00280B0));     // lfs f0, 3.0f
    ops.push_back(instruction(viewport, 0x44, 0xD0E48000, 0xD0C48000));  // scale = f6
    ops.push_back(instruction(viewport, 0x48, 0xEC82302A, 0xEC82382A));  // center uses f7

    // Take the middle 440 lines in a single copy to the display.
    constexpr Sites menu_copy = {kCopy[0]};
    ops.push_back(instruction(menu_copy, -0x18, 0xA0DE0006, 0x38C001B8));    // height 440
    ops.push_back(instruction(menu_copy, -0x14, 0x38800000, 0x38800004));    // top = 4
    ops.push_back(instruction(menu_copy, 4, 0xA01E0006, 0x380001B8));         // scale from 440
}

}  // namespace

bool patch_trilogy_video(const std::string& id, const std::vector<CodeSpan>& loaded,
                         VideoSettings& video, GxReport& report, bool own_executable,
                         TrilogyVideo& plan) {
    plan = {};
    if (id != "R3ME01") return false;
    const VideoWidth requested = video.remove_borders ? VideoWidth::W720 : video.width;
    if (requested != VideoWidth::W720 && requested != VideoWidth::W704) return false;

    // The game adds 20 to viWidth and subtracts 10 from viXOrigin.
    // Widening its source table to 720 gives 740 at x = -10 (65526)
    // and can cost the TV its signal. Suppress that pass even if a mod
    // has replaced the menu. Keep filter and TV format preferences.
    const bool height = video.remove_borders && video.remove_top_bottom;
    video.width = VideoWidth::Game;
    video.remove_borders = false;
    video.remove_top_bottom = false;
    const unsigned width = requested == VideoWidth::W720 ? 720 : 704;
    const unsigned x = (720 - width) / 2;
    auto& ops = plan.instructions;
    ops.push_back(instruction(kDisplay, -0x40, 0xA0BE000A, 0x38A00000 | x));
    ops.push_back(instruction(kDisplay, -0x14, 0xA0DE000E, 0x38C00000 | width));
    if (own_executable || !matches_menu(loaded, plan)) {
        plan = {};
        report.notes.push_back("Trilogy keeps its original picture because the menu code differs.");
        return false;
    }

    const auto width_only = ops.size();
    if (height) {
        if (video.mode != VideoMode::Line240 && !video.target.line240 &&
            video.mode != VideoMode::Pal50 && video.target.format != kViPal) {
            trilogy_height(plan);
            if (!matches_menu(loaded, plan)) ops.resize(width_only);
        }
        if (ops.size() == width_only)
            report.notes.push_back("Trilogy keeps its original height because the TV mode or video code differs.");
    }
    for (const auto& op : ops) {
        if (op.address[0]) put32(at(loaded, op.address[0], 4), op.replacement);
    }
    report.notes.push_back("Trilogy displays " + std::to_string(width) +
                           (ops.size() == width_only ? " pixels across." : " pixels across and 480 lines."));

    // Boot installs the branch only once it has room for the whole stub.
    // On a return to the menu, the same column repeats the initial fix.
    const auto video_count = ops.size();
    ops.push_back(instruction(kJump, -8, 0x4C00012C, 0x4C00012C));
    ops.push_back(instruction(kJump, -4, 0x7FE903A6, 0x7FE903A6));
    ops.push_back(instruction(kJump, 0, 0x4E800420, kDolSwitchStub));
    for (auto i = video_count; i < ops.size(); ++i) {
        if (!matches_menu(loaded, ops[i])) {
            plan = {};
            report.notes.push_back("Only the Trilogy menu is resized because its game loader differs.");
            return true;
        }
    }
    plan.jump = kJump[0];
    return true;
}

// When cheats are enabled this takes over the same low memory as the
// regular switch hook. Check the selected function and its return before
// pointing the new game at the existing handler.
void trilogy_code_hook(TrilogyVideo& plan, bool audio) {
    constexpr Sites retrace = {0x804A0B64, 0x803D2260, 0x80404F78, 0x804F2BB8};
    constexpr Sites sound = {0x8046CE08, 0x803A59EC, 0x803D8A60, 0x804BEE1C};
    const auto& sites = audio ? sound : retrace;
    const auto first = code_hook_pattern(audio ? CodeHook::AudioFrame : CodeHook::Retrace)[0];
    plan.instructions.push_back(instruction(sites, audio ? -0x48 : -0x38, first, first));
    plan.instructions.push_back(instruction(sites, 0, 0x4E800020, kCodeHandlerEntry));
}

bool gx_protected_game(const std::string& id) {
    return id_is(id, "RPW") || id_is(id, "SPX") || id_is(id, "SDV") || id_is(id, "STN") || id_is(id, "SLVP41") ||
           (id_is(id, "SDU") && id.size() >= 6 && id.compare(4, 2, "41") == 0);
}

bool gx_patch_allowed(const std::string& game_id, GamePatchKind kind) {
    // Prince of Persia hangs even when only its video tables or language
    // read change. Its data needs the same protection as its instructions.
    switch (kind) {
    case GamePatchKind::PerGameFix:
    case GamePatchKind::SystemGlobals:
        return true;
    case GamePatchKind::VideoModes:
    case GamePatchKind::Language:
    case GamePatchKind::RegionVideo:
    case GamePatchKind::RegionStrings:
    case GamePatchKind::PictureFilters:
    case GamePatchKind::Rumble:
    case GamePatchKind::Speaker:
    case GamePatchKind::Aspect:
    case GamePatchKind::Error002:
    case GamePatchKind::SdCard:
    case GamePatchKind::Fix480p:
    case GamePatchKind::Cheats:
    case GamePatchKind::PackMemory:
    case GamePatchKind::PackFiles:
    case GamePatchKind::RuntimeHooks:
    case GamePatchKind::VirtualSd:
    case GamePatchKind::Wfc:
    case GamePatchKind::ReturnTo:
    case GamePatchKind::Debug:
        return !gx_protected_game(game_id);
    }
    return false;
}

// Resident Evil 4 clears the top of MEM1 at its title screen, taking the
// code RiftWii keeps there with it. The older LEGO games of TT's 2007-2009
// engine were here too, on a guess from a tester's RVZ black screens
// (2610-329), and came off once tested: The Complete Saga (RLG) on a Wii U from an RVZ (2611-198)
// through a level load with the GameCube adapter's code at MEM1's top;
// LEGO Batman (RLB?WR), LEGO Indiana Jones (RLI?64) and LEGO Indiana Jones 2
// (RL4) in Dolphin, from the disc and from an RVZ through the resident
// runtime, through the intro, title, menus, a new game's first level and a
// level change to the hub, with the adapter's code unchanged.
// Ghostbusters: The Video Game (RGQ) hung in the Sedgewick Hotel, at the
// PKE meter's tutorial, from a WBFS and an ISO, and the crash recorder
// alone below its FST did it: without it (debug_off = fault) a tester's
// Wii played on (2610-350). Its runtime, the adapter's code and the
// stand-in now go to the top of MEM2, its MEM2 set-ups rewritten for code
// (runtime_mem2_place: #669's rewrite, taken off the list in #734).
// A game that needs all of MEM1 gets the same: 007 Quantum of Solace
// (RJ2?52) stopped at "Out of memory: physicalmemory.cpp, line 1303" with
// the runtime's 108 KiB off MEM1's top (an RVZ, on a tester's Wii and in
// Dolphin, 2610-769); with the runtime in MEM2 it plays.
bool game_clears_mem1_top(const std::string& id) {
    const bool by_publisher = id.size() >= 6;
    return id_is(id, "RB4") || id_is(id, "RGQ") ||
           (by_publisher && id_is(id, "RJ2") && id.compare(4, 2, "52") == 0);
}

// The Legend of Zelda: Twilight Princess (RZD): its MEM2 heap starts at a
// fixed 0x91100000 whatever the arena's start says (the function that
// takes the arena reads OSGetMEM2ArenaLo only to print it, at 0x802ccd84
// in RZDE01 rev 2), and the 17 MiB below are the game's own. What RiftWii
// put at the MEM2 arena's bottom was overwritten there: the pad code's way
// back jumped into the game's data (an RVZ over the network, on a tester's
// Wii U and in Felk Dolphin, 2612-495), and that RVZ's reads landed among
// the game's own (no music on the tester's Wii U). The arena's end the game
// keeps to: RiftWii's pieces go to MEM2's top, as Resident Evil 4's do.
bool game_keeps_mem2_bottom(const std::string& id) { return id_is(id, "RZD"); }

// Ghostbusters' SDK: the runtime's code at the top of MEM2 stopped it at
// its first disc read (Dolphin: an instruction fetch from 0x93572248), so
// it was listed here. That was its SDK mapping MEM2 for data only, in three
// pieces; since #669 the launch rewrites every piece for code too (Dolphin:
// the adapter at MEM2's top reads from the start into the firehouse), and
// with the stand-in at MEM2's top a GameCube controller can play it. No game
// is listed now; the list stays for one whose MEM2 set-up the launch can't
// rewrite.
bool game_runs_no_mem2_code(const std::string& id) {
    (void)id;
    return false;
}

// Super Smash Bros. Brawl (RSB): its match heap ("MenuInstance", 629,504
// bytes of MEM1, from its heap table) did not fit with a pack: in Dolphin,
// 2611-132, every match and the title screen's demo stopped at "Can't Alloc
// Heap(MenuInstance)" with 611,072 bytes left (598,592 with the GameCube
// adapter in), the runtime's code taking 46,816 and the SD card's
// pass-through 9,280. With the code in MEM2 the match loads. Project+, a
// code build of Brawl, has always run the runtime from there.
bool game_needs_runtime_code_in_mem2(const std::string& id) { return id_is(id, "RSB"); }

// New Super Mario Bros. Wii (SMN), the game Newer and the other big NSMBW
// mods run on: Newer v1.30 crashed from a 128 KiB-block RVZ on a tester's
// Wii U (2610-408), and in Dolphin it dies at its start with 352 KiB less
// MEM2 than it gets from a disc.
bool game_needs_most_of_mem2(const std::string& id) { return id_is(id, "SMN"); }

// New Super Mario Bros. Wii makes enemies hop to music that keeps playing
// while a console waits for inputs. Give gameplay the host's beat instead.
// Wii Play: Motion launches its title screen's pictures from the music's
// playing position, and draws random numbers for each of them.
bool game_shares_music_beat(const std::string& id) { return id_is(id, "SMN") || id_is(id, "SC8"); }

// Resident Evil 4 reads only channel zero per step (RB4E08, return
// address 0x80129e04). After a network wait two steps can land in one
// retrace. Counting only one left the random sequence a whole step apart.
bool game_polls_one_remote(const std::string& id) { return id_is(id, "RB4"); }

// Donkey Kong Country Returns reads only the channels with a controller. An
// update began at player 2's, in the middle of a sweep, and moved to player
// 1's on one console alone once a load made its steps longer than a
// retrace: the consoles split before the title screen.
bool game_polls_connected_remotes(const std::string& id) { return id_is(id, "SF8"); }

// Donkey Kong Country Returns asks for a controller's buttons only once the
// Remote's "connected" message has come, and goes on loading until then.
// That moment is each console's own: in Dolphin one console was 15 disc
// reads ahead of the other when netplay's updates began, and they split at
// the title screen.
bool game_loads_until_remote_connects(const std::string& id) { return id_is(id, "SF8"); }

// The same game loads a level with well over a thousand small reads, one
// after the other. In netplay each waited for the other consoles' word, a
// button delay long, so the clouds before the first level stayed for
// minutes. It has a single thread, which starts every read at the same
// update everywhere, so in a long load no word is needed.
bool game_loads_in_small_reads(const std::string& id) { return id_is(id, "SF8"); }

// Sonic Adventure 2 Battle (USA) clears MEM1 in 32 KiB steps after the
// title screen, then fills it despite the lower ArenaHi. In Felk Dolphin
// (2611-362, around frame 4990), writes through 0x800d37c0 and 0x80021b04
// took out the runtime, DI stand-in and FST (at least 0x817b0000 to the end
// of MEM1). A tester's Wii stopped before the first level loaded.
bool gc_game_clears_mem1_top(const std::string& id) { return id == "GSNE8P"; }

// Mario Party 4 (GMP), every region: its sound manager's ARAM check
// (gxpatches.hpp), learned from the game's decompilation (marioparty4's
// src/msm/msmsys.c and src/game/audio.c). Mario Party 5 (GP5), 6 (GP6),
// 7 (GP7) and Dance Dance Revolution: Mario Mix (GWZ) start the same
// sound manager the same way (marioparty5 and marioparty6's
// src/game/audio.c: skipARInit, ARAM end 0x808000) and stopped in it, in
// HuAudInit's endless loop, after reading its two headers (Dolphin, 2610-564).
// Splinter Cell: Double Agent (GWY), every region: it sizes the SDK's virtual
// memory as VMInit(2 MB, ARGetBaseAddress() + 0x32000, 0x01000000 -
// ARGetBaseAddress()) (GWYE41: callers at 0x800096ec, 0x800b97a4 and
// 0x800b97dc). With the base raised to 0x10004000 (what Dolphin does, and a
// Wii when the game's sound program is not one Nintendont's list knows) that
// size wraps to 0xF0FFC000 and VMAlloc, which indexes its 4096-entry page
// table by the absolute ARAM page, wrote far past the table in MEM1 (issue 252).
bool gc_keeps_aram_addresses(const std::string& id) {
    return id_is(id, "GMP") || id_is(id, "GP5") || id_is(id, "GP6") || id_is(id, "GP7") || id_is(id, "GWZ") ||
           id_is(id, "GWY");
}

// Luigi's Mansion (GLM), every region: its loader thread's heap race
// (gxpatches.hpp), found on a real Wii (an ISI through "JKRT" going upstairs
// after the key, PAL) and in Dolphin with reads at the SD card's speed.
bool gc_loads_use_queued_heap(const std::string& id) { return id_is(id, "GLM"); }

// Super Mario Sunshine (USA, GMSE01) and Super Mario Eclipse (GMSE04):
// restarted twice in a row in Dolphin, the OS's own restart (reset 0) and
// then a hot reset, each back to the start-up logos and on. Exact IDs
// only: the restart calls OSResetSystem from the game's pad read, which a
// game not run with it might not take, so the European and Japanese
// Sunshine wait for a run of their own. Luigi's Mansion PAL hung after
// its restart in Dolphin, cause not found yet, so it is not here.
// Doshin the Giant PAL (GKDP01) restarts itself with OSResetSystem(0, 0, 0)
// when Reset is pressed and released, and from its error screen. (Its
// restart 0.2 s into every start was such an error, "Cant alloc snd
// Stream", from the ARAM limit gcaram.hpp now raises.) The other regions
// wait for a run of their own.
// F-Zero GX (USA, GFZE01) restarts itself right after it makes its save
// file. Sent back to RiftWii instead, it never got past that screen; with
// its restart it goes on to the title (Dolphin). Its demo on the Mario
// Kart: Double Dash!! Bonus Disc has the same ID.
bool gc_restart_known_to_work(const std::string& id) {
    return id == "GMSE01" || id == "GMSE04" || id == "GKDP01" || id == "GFZE01";
}

// Super Mario Sunshine (GMS) and the mods made from it. What was seen: on
// a real Wii (16 Oct 2026), Super Mario Eclipse (GMSE04, a Sunshine mod)
// with 16:9 showed its airstrip with a second Peach toward the middle and
// smears at the edges, and its 3D in inverted colours; Dolphin drew it
// right. A likely reason for the doubling: its screen effects (heat haze,
// water) lay a copy of the picture over the scene through perspective
// matrices the game makes itself and never hands to GXSetProjection, so
// they stay 4:3. Sunshine itself and its other regions were not tried and
// are left off as a precaution until they are.
GcWidescreenOff gc_widescreen_off(const std::string& id) {
    if (id_is(id, "GMS")) return GcWidescreenOff::screen_copies;
    return GcWidescreenOff::no;
}

std::vector<GcCodeFix> gc_code_fixes(const std::string& id) {
    std::vector<GcCodeFix> fixes;
    if (id == "GQPE78") {
        // Battle for Bikini Bottom (USA): the opening cutscene in DELUXE
        // leaves only 35,168 contiguous bytes on a GameCube. With our
        // helpers in MEM1 the first animation allocation fails instead.
        // RwResourcesSetArenaSize sets a discardable graphics cache before
        // it opens. Give 128 KiB of its 384 KiB back to the shared heap.
        fixes.push_back({0x800D3570u, 0x3C600006u, 0x3C600004u,
                         "the graphics cache uses 256 KiB instead of 384 KiB to leave room for cutscenes"});
    }
    if (id == "GEDE01") {
        // li r5,1 (OS_MESSAGE_BLOCK) before the callback's call of OSReceiveMessage.
        fixes.push_back({0x801EB0E8u, 0x38A00001u, 0x38A00000u,
                         "the draw-done callback no longer blocks in OSReceiveMessage inside the interrupt"});
    }
    return fixes;
}

// A tester's City Folk from a USB drive ran on a base-58 d2x and took no
// keyboard (2610-412).
bool game_uses_usb_keyboard(const std::string& id) { return id_is(id, "RUU") || id_is(id, "RMH"); }

bool ios_has_usb_keyboard(int ios) {
    const bool new_usb_stack = ios >= 57 && ios <= 59;
    return ios >= 30 && !new_usb_stack;
}

std::uint32_t game_start_file(const std::string& id) {
    // Game ID, FST index of the executable to start.
    static const struct {
        const char* id;
        std::uint32_t index;
    } kStartFiles[] = {
        {"RBOE69", 675},   {"RBOP69", 675},    // Boogie
        {"RF8E69", 439},   {"RF8P69", 463},    {"RF8X69", 464},  // FIFA 08
        {"RMDE69", 39},    {"RMDP69", 39},     // Madden NFL 07
        {"RNFE69", 1079},  {"RNFP69", 1079},   // Madden NFL 08
        {"RM2E69", 492},   {"RM2P69", 517},    {"RM2X69", 601},  // Medal of Honor: Heroes 2
        {"RKME5D", 290},   {"RKMP5D", 290},    // Mortal Kombat: Armageddon
        {"RNBE69", 936},   {"RNBX69", 964},    // NBA Live 08
        {"RPYE9B", 10617}, {"RPYP9B", 12490},  // Super Swing Golf / Pangya!
        {"RSXE69", 377},   {"RSXP69", 377},    // SSX Blur
        {"RED", 1957},                         // Red Steel, every region
    };
    for (const auto& f : kStartFiles) {
        if (id_is(id, f.id)) return f.index;
    }
    return 0;
}

bool gx_kirby_game(const std::string& id) {
    return id_is(id, "SUKE01") || id_is(id, "SUKP01") || id_is(id, "SUKJ01") || id_is(id, "SUKK01");
}

unsigned gx_game_patches(const std::string& game_id, const DolHeader& dol, const std::vector<CodeSpan>& loaded,
                         GxReport& report, bool own_executable) {
    unsigned done = nsmb(game_id, dol, loaded, report);
    done += prince_of_persia(game_id, dol, loaded, report);
    if (own_executable) {
        if (gx_kirby_game(game_id) || game_id.compare(0, 3, "RB4") == 0)
            report.notes.push_back("the pack's own main.dol: the game's fixed-address patches left out");
    } else {
        done += kirby(game_id, loaded, report);
        done += re4(game_id, loaded, report);
    }
    if (gx_patch_allowed(game_id, GamePatchKind::Error002)) {
        done += anti_002(loaded, report);
    } else {
        report.notes.push_back("Error #002 code fix: not applied: it checks its own code (MetaFortress)");
    }
    return done;
}

unsigned gx_sd_card_patches(const std::string& id, const std::vector<CodeSpan>& loaded, GxReport& report) {
    Store stores[2];
    std::size_t count = 0;
    const char* name = nullptr;
    if (id_is(id, "REXE01")) stores[count++] = {0x800b9e48u, 0x4800014cu};
    else if (id_is(id, "REXP01")) stores[count++] = {0x800ba358u, 0x4800014cu};
    else if (id_is(id, "REXJ01")) stores[count++] = {0x800ba404u, 0x4800014cu};
    else if (id_is(id, "SUKE01")) stores[count++] = {0x8022da10u, 0x60000000u}, stores[count++] = {0x8022da48u, 0x60000000u};
    else if (id_is(id, "SUKP01")) stores[count++] = {0x8022e800u, 0x60000000u}, stores[count++] = {0x8022e838u, 0x60000000u};
    else if (id_is(id, "SUKJ01")) stores[count++] = {0x8022c66cu, 0x60000000u}, stores[count++] = {0x8022c6a4u, 0x60000000u};
    else if (id_is(id, "SUKK01")) stores[count++] = {0x8022dfc4u, 0x60000000u}, stores[count++] = {0x8022dffcu, 0x60000000u};
    if (count == 0) return 0;
    name = id_is(id, "REX") ? "Excite Truck" : "Kirby's Return to Dream Land";
    unsigned missing = 0;
    const unsigned done = store_all(loaded, stores, count, missing);
    report.notes.push_back(std::string(name) + " from the SD card: " + std::to_string(done) + " word(s) patched");
    return done;
}

unsigned gx_region_video_fix(char region, const std::vector<CodeSpan>& loaded, GxReport& report) {
    if (region != 'E' && region != 'J') {
        report.notes.push_back("Region video fix: only for US and Japanese games, left out");
        return 0;
    }
    static const std::uint32_t kSwitch[3] = {0x4182000C, 0x4180001C, 0x48000018};  // beq +12; blt +28; b +24
    const std::uint32_t kReadBit = 0x5400FFFE;                                      // rlwinm r0, r0, 31, 31, 31
    const std::uint32_t value = region == 'E' ? 0x38000000u : 0x38000001u;          // li r0, 0 / li r0, 1
    unsigned done = 0;
    for (const CodeSpan& s : loaded) {
        for (std::size_t at = 0; at + 12 <= s.size; at += 4) {
            if (be32(s.bytes + at) != kSwitch[0] || be32(s.bytes + at + 4) != kSwitch[1] ||
                be32(s.bytes + at + 8) != kSwitch[2])
                continue;
            for (std::size_t read = at; read + 4 <= s.size; read += 4) {
                if (be32(s.bytes + read) != kReadBit) continue;
                put32(s.bytes + read, value);
                report.notes.push_back("Region video fix: the NTSC-J bit read at " +
                                       hex(s.address + static_cast<std::uint32_t>(read)) + " gives " +
                                       (region == 'E' ? "0" : "1"));
                ++done;
                break;
            }
        }
    }
    if (done == 0) report.notes.push_back("Region video fix: the game does not read the NTSC-J bit that way");
    return done;
}

namespace {

bool words_at(const std::uint8_t* p, const std::uint32_t* words, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i)
        if (be32(p + 4 * i) != words[i]) return false;
    return true;
}

}  // namespace

unsigned gx_speaker_off(const std::vector<CodeSpan>& loaded, GxReport& report) {
    static const std::uint32_t kSpeaker[4] = {0x9421FA00, 0x7C0802A6, 0x90010604, 0x39610600};
    unsigned done = 0;
    for (const CodeSpan& s : loaded) {
        for (std::size_t at = 0; at + sizeof(kSpeaker) <= s.size; at += 4) {
            if (!words_at(s.bytes + at, kSpeaker, 4)) continue;
            put32(s.bytes + at, 0x4E800020);  // blr
            report.notes.push_back("Wii Remote speaker off: WPADControlSpeaker at " +
                                   hex(s.address + static_cast<std::uint32_t>(at)) + " returns at once");
            ++done;
            break;
        }
    }
    if (done == 0) report.notes.push_back("Wii Remote speaker off: the game has no WPADControlSpeaker GX knows");
    return done;
}

unsigned gx_rumble_off(const std::vector<CodeSpan>& loaded, GxReport& report) {
    static const std::uint32_t kStart[2] = {0x9421FFF0, 0x7C0802A6};
    static const std::uint32_t kAt68[4] = {0x2C000000, 0x40820020, 0x2C1E0000, 0x40820010};
    static const std::uint32_t kAt148[5] = {0x48000020, 0x7C9E00D0, 0x38000001, 0x7C84F378, 0x54840FFE};
    unsigned done = 0;
    for (const CodeSpan& s : loaded) {
        for (std::size_t at = 0; at + 148 + sizeof(kAt148) <= s.size; at += 4) {
            if (!words_at(s.bytes + at, kStart, 2) || !words_at(s.bytes + at + 68, kAt68, 4) ||
                !words_at(s.bytes + at + 148, kAt148, 5))
                continue;
            put32(s.bytes + at, 0x4E800020);  // blr
            report.notes.push_back("Rumble off: WPADControlMotor at " + hex(s.address + static_cast<std::uint32_t>(at)) +
                                   " returns at once");
            ++done;
            break;
        }
    }
    if (done == 0) report.notes.push_back("Rumble off: the game has no WPADControlMotor GX knows");
    return done;
}

unsigned gx_force_aspect(bool widescreen, const std::vector<CodeSpan>& loaded, GxReport& report) {
    static const std::uint32_t kFirst[5] = {0x9421FFF0, 0x7C0802A6, 0x38800001, 0x90010014, 0x38610008};
    static const std::uint32_t kSecond[15] = {0x2C030000, 0x40820010, 0x38000000, 0x98010008, 0x48000018,
                                              0x88010008, 0x28000001, 0x4182000C, 0x38000000, 0x98010008,
                                              0x80010014, 0x88610008, 0x7C0803A6, 0x38210010, 0x4E800020};
    unsigned done = 0;
    for (const CodeSpan& s : loaded) {
        for (std::size_t at = 0; at + 24 + sizeof(kSecond) <= s.size; at += 4) {
            if (!words_at(s.bytes + at, kFirst, 5) || !words_at(s.bytes + at + 24, kSecond, 15)) continue;
            put32(s.bytes + at + 0x44, widescreen ? 0x38600001u : 0x38600000u);  // li r3, 1 / 0
            report.notes.push_back(std::string("Aspect ratio: ") + (widescreen ? "16:9" : "4:3") + ", the read at " +
                                   hex(s.address + static_cast<std::uint32_t>(at)));
            ++done;
            break;
        }
    }
    if (done == 0) report.notes.push_back("Aspect ratio: the game reads the setting a way GX does not know, left as it is");
    return done;
}

unsigned gx_country_strings(int console_region, char game_region, const std::vector<CodeSpan>& loaded,
                            GxReport& report) {
    // The console's: what the game's tables name now.
    std::uint8_t number = 1;
    const char* from = "US";
    switch (console_region) {
        case 0: number = 0, from = "JP"; break;
        case 2: number = 2, from = "EU"; break;
        case 4: number = 4, from = "KR"; break;
        case 5: number = 5, from = "CN"; break;
        default: break;
    }
    // The game's, by its ID's region letter.
    const char* to = "US";
    switch (game_region) {
        case 'J': to = "JP"; break;
        case 'D': case 'F': case 'H': case 'I': case 'L': case 'M': case 'P': case 'R': case 'S': case 'U':
        case 'V': case 'X': case 'Y': case 'Z': to = "EU"; break;
        case 'K': case 'Q': case 'T': to = "KR"; break;
        case 'W': to = "CN"; break;
        default: break;
    }
    if (std::strcmp(from, to) == 0) {
        report.notes.push_back(std::string("Region strings fix: the game is from the console's region (") + to +
                               "), nothing to change");
        return 0;
    }
    unsigned done = 0;
    for (const CodeSpan& s : loaded) {
        for (std::size_t at = 0; at + 4 <= s.size; at += 4) {
            std::uint8_t* p = s.bytes + at;
            if (p[0] != number || p[1] != std::uint8_t(from[0]) || p[2] != std::uint8_t(from[1]) || p[3] != 0) continue;
            p[1] = std::uint8_t(to[0]);
            p[2] = std::uint8_t(to[1]);
            ++done;
        }
    }
    report.notes.push_back(std::string("Region strings fix: ") + std::to_string(done) + " \"" + from + "\" string(s) now \"" +
                           to + "\"");
    return done;
}

bool gx_fix_480p(const std::vector<CodeSpan>& loaded, GxReport& report) {
    // Where the stb that stores the wrong value is (the word after it is
    // where the branch back lands), and the two instructions that store 3.
    static const std::uint32_t kMkw[6] = {0x38000065, 0x9b810019, 0x38810018, 0x386000e0, 0x98010018, 0x38a00002};
    static const std::uint32_t kMkwFix[2] = {0x38600003, 0x98610019};
    static const std::uint32_t kNsmb[6] = {0x38000065, 0x9801001c, 0x3881001c, 0x386000e0, 0x9b81001d, 0x38a00002};
    static const std::uint32_t kNsmbFix[2] = {0x38a00003, 0x98a1001d};
    const auto matches = [](const std::uint8_t* p, const std::uint32_t* words) {
        for (int i = 0; i < 6; ++i)
            if (be32(p + 4 * i) != words[i]) return false;
        return true;
    };
    const auto bl_prefix = [](const std::uint8_t* p) { return p[0] == 0x4b && p[1] == 0xff; };
    std::uint32_t site = 0;
    const std::uint32_t* fix = nullptr;
    for (const CodeSpan& s : loaded) {
        if (s.address >= 0x80900000u) continue;  // GX looks in 0x80000000-0x80900000
        for (std::size_t i = 4; i + 9 * 4 <= s.size && !site; i += 4) {
            const std::uint8_t* p = s.bytes + i;
            if (!bl_prefix(p - 4) || !bl_prefix(p + 8 * 4)) continue;
            if (matches(p, kMkw)) site = s.address + std::uint32_t(i) + 4, fix = kMkwFix;
            else if (matches(p, kNsmb)) site = s.address + std::uint32_t(i) + 16, fix = kNsmbFix;
        }
        if (site) break;
    }
    if (!site) return false;
    // find_safe_space: a spot in the SDK's video code, 36 bytes past
    // "lwz r0,0(r30 or r31); lis r3,0x8000; lwz ..." where "li r0,1"
    // stands; the instructions go 32 bytes further ("This TV format").
    std::uint32_t space = 0;
    for (const CodeSpan& s : loaded) {
        if (s.address >= 0x80900000u) continue;
        for (std::size_t i = 0; i + 36 + 4 <= s.size && !space; i += 4) {
            const std::uint8_t* p = s.bytes + i;
            if ((be32(p) == 0x801E0000u || be32(p) == 0x801F0000u) && be32(p + 4) == 0x3C608000u && p[8] == 0x83 &&
                be32(p + 36) == 0x38000001u)
                space = s.address + std::uint32_t(i) + 36;
        }
        if (space) break;
    }
    if (!space) {
        report.notes.push_back("480p fix: the game has no spare room for it");
        return false;
    }
    const std::uint32_t patch = space + 32;
    std::uint8_t* code = at(loaded, patch, 12);
    std::uint8_t* from = at(loaded, site, 4);
    if (!code || !from) return false;
    put32(code, fix[0]);
    put32(code + 4, fix[1]);
    put32(from, 0x48000000u + ((patch - site) & 0x3ffffffu));
    put32(code + 8, 0x48000000u + (((site + 4) - (patch + 8)) & 0x3ffffffu));
    report.notes.push_back("480p fix: " + hex(site) + " branches to " + hex(patch));
    return true;
}

std::vector<int> keyboard_slots_first(const std::vector<int>& order, const std::vector<D2xSlot>& slots,
                                      bool sd_card) {
    const auto base_of = [&slots](int slot) {
        for (const D2xSlot& s : slots)
            if (s.slot == slot) return s.base;
        return 0;
    };
    std::vector<int> all = order;
    for (const D2xSlot& s : slots)
        if (std::find(all.begin(), all.end(), s.slot) == all.end() && ios_has_usb_keyboard(s.base))
            all.push_back(s.slot);
    // 0: the keyboard (on a base that suits the SD card when it is in
    // use); 1: no keyboard; 2: the keyboard on a base the SD card may not suit.
    const auto group = [&](int slot) {
        const int base = base_of(slot);
        if (!ios_has_usb_keyboard(base)) return 1;
        return sd_card && base < 56 ? 2 : 0;
    };
    std::vector<int> sorted;
    for (int g = 0; g <= 2; ++g)
        for (int slot : all)
            if (group(slot) == g) sorted.push_back(slot);
    return sorted;
}

bool d2x_base_reads_sd(int base) {
    return base >= 56 && base <= 60;
}

std::vector<int> append_d2x_fallbacks(const std::vector<int>& preferred, const std::vector<D2xSlot>& slots,
                                      int requested_ios, bool sd_card) {
    std::vector<int> order;
    for (int slot : preferred) {
        if (std::find(order.begin(), order.end(), slot) == order.end()) {
            order.push_back(slot);
        }
    }

    std::vector<D2xSlot> extras;
    for (const D2xSlot& slot : slots) {
        if (slot.slot < 200 || slot.slot > 255 || slot.base <= 0 || slot.base > 255) continue;
        if (sd_card && !d2x_base_reads_sd(slot.base)) continue;
        if (std::find(order.begin(), order.end(), slot.slot) == order.end()) {
            extras.push_back(slot);
        }
    }
    const auto distance = [requested_ios](int base) {
        const std::int64_t difference = static_cast<std::int64_t>(base) - requested_ios;
        return difference < 0 ? -difference : difference;
    };
    std::sort(extras.begin(), extras.end(), [&](const D2xSlot& a, const D2xSlot& b) {
        if (requested_ios > 0) {
            const std::int64_t a_distance = distance(a.base);
            const std::int64_t b_distance = distance(b.base);
            if (a_distance != b_distance) return a_distance < b_distance;
        }
        if (a.slot != b.slot) return a.slot < b.slot;
        return a.base < b.base;
    });
    for (const D2xSlot& slot : extras) {
        if (std::find(order.begin(), order.end(), slot.slot) == order.end()) {
            order.push_back(slot.slot);
        }
    }
    return order;
}

std::vector<int> channel_cios_order(const std::string& emu_nand, std::vector<int> order,
                                  const std::vector<D2xSlot>& slots) {
    if (emu_nand.compare(0, 4, "sd:/") != 0) return order;

    // A base-38 FAT mount can fail and keep the card held (#437). Give
    // every known SD-capable base its chance before the other fallbacks.
    std::stable_partition(order.begin(), order.end(), [&slots](int ios) {
        for (const D2xSlot& slot : slots) {
            if (slot.slot == ios) return d2x_base_reads_sd(slot.base);
        }
        return false;
    });
    return order;
}

int gx_pick_cios(const std::string& game_id, int requested, std::vector<D2xSlot> slots, bool sd_card,
                 std::string& why) {
    // Duplicates of a base: the first slot keeps it.
    std::vector<D2xSlot> unique;
    for (const D2xSlot& s : slots) {
        if (s.base <= 0) continue;
        bool seen = false;
        for (const D2xSlot& u : unique) seen = seen || u.base == s.base;
        if (!seen) unique.push_back(s);
    }
    std::sort(unique.begin(), unique.end(), [](const D2xSlot& a, const D2xSlot& b) { return a.base < b.base; });
    const auto slot_of = [&](int base) {
        for (const D2xSlot& s : unique)
            if (s.base == base) return s.slot;
        return 0;
    };
    if (requested <= 0 || unique.empty()) return 0;
    bool restricted = false;
    if (id_is(game_id, "SBV")) {
        if (!slot_of(requested)) {
            const int asked = requested;
            requested = slot_of(58) ? 58 : 38;
            why = "SpongeBob's Boating Bash: no base IOS" + std::to_string(asked) + " cIOS, so base " +
                  std::to_string(requested);
        }
    } else if (id_is(game_id, "RSB")) {
        requested = 56;  // "SSBB mods like Infinite won't work with IOS 38"
        why = "Brawl asks for a base IOS56 cIOS";
    } else if (sd_card) {
        const std::size_t before = unique.size();
        unique.erase(std::remove_if(unique.begin(), unique.end(),
                                    [](const D2xSlot& s) { return !d2x_base_reads_sd(s.base); }),
                     unique.end());
        restricted = unique.size() != before;
        if (unique.empty()) {
            why = "no d2x cIOS with base 56-60, which the SD card needs";
            return 0;
        }
    }
    if (int slot = slot_of(requested)) return slot;
    const auto next = std::lower_bound(unique.begin(), unique.end(), requested,
                                       [](const D2xSlot& s, int r) { return s.base < r; });
    const D2xSlot& pick = next == unique.end() ? unique.back() : *next;
    if (why.empty()) why = "no base IOS" + std::to_string(requested) + " cIOS; the closest is base " + std::to_string(pick.base);
    if (restricted) why += " (bases 56-60 for the SD card)";
    return pick.slot;
}

}  // namespace riftwii

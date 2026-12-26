// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Home's library as the last look at the drives found it, kept on the card
// (sd:/riftwii/homelist.txt): every game, channel, WAD and emulator game.
//
// Home shows it at once at the next start and opens games from it. The
// drives are read again behind it, quietly: a file whose name, size and
// date are the list's is not opened again, and picking something stops that
// check, which goes on once Home is back (wii/menu/homescan.hpp). What the
// check finds replaces the list's entries, so a game deleted since goes and
// a new one joins. A game that went meanwhile says so when it is picked:
// opening one always reads it from its drive.
//
// With Settings > Drives > Look for games at start off (start_scan = off),
// there is no check: the list is Home's library until the player looks for
// games again, and the USB drive is left alone until something needs it.
//
// One entry a line, its fields separated by tabs:
//
//     homelist 4
//     library <tab> whole
//     usb-drive <tab> games
//     names <tab> en
//     channel <tab> 0001000157424d45 <tab> WBME01 <tab> p <tab> wad <tab> A WiiWare game <tab> sd:/wiiware/game.wad <tab> <tab> <tab> 41943040 <tab> 1503238553
//     emulator <tab> app <tab> sd:/apps/rift64 <tab> sd:/apps/rift64/boot.dol <tab> name = Rift64\nsystem = N64
//     rom <tab> 0 <tab> sd:/rift64/roms/A game.z64
//     usb <tab> RMCE01 <tab> 0 <tab> m <tab> Mario Kart Wii <tab> usb:/wbfs/Mario Kart Wii [RMCE01]/RMCE01.wbfs <tab> <tab> 0 <tab> MarioKart Wii
//     sd  <tab> GALE01 <tab> 0 <tab> g <tab> Super Smash Bros. Melee <tab> sd:/games/Melee/game.iso <tab> <tab> 2 <tab> Super Smash Bros Melee
//     end 5
//
// A game: the drive, its ID, its disc number, its marks ("g" a GameCube
// game, "m" a game with mods, "-" neither), the name its tile shows, its
// path, for a patch-only GameCube mod the original it is made from, its
// revision and the title in its disc header (empty when not known).
// A channel: its title ID, tile ID, marks ("p" it can start, "n" not a game,
// "w" its game is on a WFS drive, "h" another copy of the game is shown),
// where it is, its name, the path that
// goes with the place, its banner's path in the NAND, and for a WAD the
// folder of the installed copy it goes into (empty: the settings decide),
// its size and its date. An emulator: where its description came from, its folder, its
// program and the description itself; its games name it by its place among
// the emulators above them. "names" is the language the names are in.
//
// "library" says whether that is everything ("whole"), or something could not
// be read or written ("part"): then the next start looks at the drives in
// full, whatever the USB drive's line says.
// Versions 1 to 3 had no installed channels and no emulator games, and
// their WADs no path: they still fill Home, but not as a whole library.
// The last line counts all entries: a file cut short by a full card or a
// power cut has no such line and is not used.
namespace riftwii {

struct RememberedGame {
    bool usb = false;               // on a USB drive, else on the SD card
    std::string id;
    std::uint8_t disc_number = 0;
    bool gamecube = false;
    bool has_mods = false;          // a pack or code build was found for it
    std::string name;               // as its tile shows it
    std::string path;               // sd:/..., usb:/... or usb<N>:/...
    std::string patch_source;       // a patch-only GameCube mod's original, else empty
    std::uint8_t revision = 0;
    std::string title;              // the disc header's own; empty when not known
};

// Where a channel is: its files are read from there when it is opened.
enum class ChannelPlace {
    Wii,       // the Wii's own memory
    EmuNand,   // an emulated NAND: `path` is its folder
    Wad,       // a WAD file: `path` is the file
    MovedToCard,  // the Wii Menu moved it to the SD card: `path` is its content.bin
};

struct RememberedChannel {
    std::uint64_t title_id = 0;
    std::string game_id;
    bool playable = true;
    bool non_game = false;
    bool wfs = false;
    // Not on Home, as it shows another copy of the game (a WAD of one that
    // is installed): listed so that the next look need not open it to learn
    // that again.
    bool hidden = false;
    ChannelPlace place = ChannelPlace::Wii;
    std::string name;
    std::string path;    // empty for the Wii's own, and in a list before version 4
    std::string banner;  // its banner's path in the NAND; empty without one
    // A WAD of a game that is installed too: that copy's emulated NAND
    // folder, where its save is. Empty otherwise.
    std::string folder;
    // A WAD file's, to tell whether it changed: only compared with the
    // folder's own entry for it (VolumeEntry).
    std::uint64_t size = 0;
    std::uint64_t modified = 0;
};

struct RememberedEmulator {
    bool wiiflow = false;     // read from a WiiFlow plugin file, else from riftwii-emulator.ini
    std::string folder;       // the folder its description was in
    std::string program;      // the DOL it starts
    std::string description;  // that file's text
};

struct RememberedRom {
    std::size_t emulator = 0;  // its place in RememberedHome::emulators
    std::string path;
};

// What the last look found of the USB drive, for a start that keeps the
// list instead of looking again.
enum class RememberedUsb {
    // The list may lack the drive's games (it could not be read, or an
    // older RiftWii wrote the list), or the drive is a disc in a USB DVD
    // drive: look again.
    Unread,
    None,   // no drive, or none to be looked for
    Games,  // read: it can wait until a game needs it
};

struct RememberedHome {
    std::vector<RememberedGame> games;
    std::vector<RememberedChannel> channels;
    std::vector<RememberedEmulator> emulators;
    std::vector<RememberedRom> roms;
    std::string language;  // the names' ("en"); empty in an older list
    RememberedUsb usb = RememberedUsb::Unread;
    // Everything Home lists is in it. Never for a list before version 4.
    bool complete = false;
};

// As many as the drive scans list at most.
constexpr std::size_t kHomeListMaxGames = 8000;
constexpr std::size_t kHomeListMaxChannels = 2048;
constexpr std::size_t kHomeListMaxEmulators = 48;
constexpr std::size_t kHomeListMaxRoms = 2048;
constexpr std::size_t kHomeListMaxBytes = 2u << 20;
constexpr std::size_t kHomeListMaxName = 256;
constexpr std::size_t kHomeListMaxPath = 1024;
constexpr std::size_t kHomeListMaxDescription = 16 * 1024;

// Whether a game can be written as a line and read back the same: an ID
// of one to six plain characters, a name and a path of sensible length
// with no tab, line break or other control character, and a path on the
// drive the game says it is on.
bool remembered_game_valid(const RememberedGame& game);

// The same for a channel and an emulator.
bool remembered_channel_valid(const RememberedChannel& channel);
bool remembered_emulator_valid(const RememberedEmulator& emulator);

// What a finished look says of the USB drive. `off`: Settings has no drive
// looked for. `read`: the drive was read. `disc`: a USB DVD drive's disc,
// another one at any start. `before`: the list the look replaces, null
// without one. A drive that could not be read counts as gone only when the
// list before had nothing of it either: one that did not answer once
// (still spinning up, or a loose plug) is looked for again at the next
// start instead of losing its games for good.
RememberedUsb remembered_usb_after_look(bool off, bool read, bool disc, const RememberedHome* before);

// Always written as version 4. Invalid entries are left out; the count and
// byte limits above apply. A list that lost an entry that way is not
// `complete`.
std::string serialize_home_list(const RememberedHome& home);

// A bad record, a missing or wrong count, or a file past the limits
// returns false and clears all lists. Older versions' lists still load.
bool parse_home_list(const std::string& text, RememberedHome& out);

}  // namespace riftwii

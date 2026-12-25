// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The games and SD WADs Home found last time it read the drives, kept on the card
// (sd:/riftwii/homelist.txt) so the next start can show them at once.
//
// Reading the SD card and a USB drive takes seconds at every start, and
// Home stayed empty until each drive was done. The drives are still read
// at every start, exactly as before: this list only fills Home meanwhile.
// When a drive's part of the scan comes in it replaces the remembered
// games of that drive, so a game deleted since goes and a new one joins.
// Nothing is started from a remembered game: a tile picked while the
// drives are read opens once they are, as on a rescan.
//
// With Settings > Drives > Look for games at start off (start_scan = off),
// the list is Home's library until the player looks for games again: the
// game folders are not read, and a game is opened and checked when picked.
// The USB drive is left alone until a game needs it. That takes more than
// names, so version 3 also has what the last look found of the USB drive
// and each game's own title and revision.
//
// One game a line, its fields separated by tabs:
//
//     homelist 3
//     usb-drive <tab> games
//     wad <tab> 0001000157424d45 <tab> WBME01 <tab> A WiiWare game
//     usb <tab> RMCE01 <tab> 0 <tab> m <tab> Mario Kart Wii <tab> usb:/wbfs/Mario Kart Wii [RMCE01]/RMCE01.wbfs <tab> <tab> 0 <tab> MarioKart Wii
//     sd  <tab> GALE01 <tab> 0 <tab> g <tab> Super Smash Bros. Melee <tab> sd:/games/Melee/game.iso <tab> <tab> 2 <tab> Super Smash Bros Melee
//     end 3
//
// The drive, the game's ID, its disc number, its marks ("g" a GameCube
// game, "m" a game with mods, "-" neither), the name its tile shows, its
// path, for a patch-only GameCube mod the original it is made from, its
// revision and the title in its disc header (empty when not known).
// A WAD line stores its title ID, tile ID and name, but no path: the
// scan must find the WAD before it can be opened. Version 1 had no WADs;
// version 2 had no USB drive line, revisions or titles.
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

struct RememberedWad {
    std::uint64_t title_id = 0;
    std::string game_id;
    std::string name;
};

// What the last look found of the USB drive, for a start that keeps the
// list instead of looking again.
enum class RememberedUsb {
    // The list may lack the drive's games (it could not be read, or an
    // older RiftWii wrote the list), or the drive is a disc in a USB DVD
    // drive: look again.
    Unread,
    None,      // no drive, or none to be looked for
    Games,     // read: it can wait until a game needs it
    // It also had WADs or emulator games, which this list does not hold:
    // the drive is opened at the start to list those.
    Extras,
};

struct RememberedHome {
    std::vector<RememberedGame> games;
    std::vector<RememberedWad> wads;
    RememberedUsb usb = RememberedUsb::Unread;
};

// As many games and SD WADs as the drive scans list at most.
constexpr std::size_t kHomeListMaxGames = 8000;
constexpr std::size_t kHomeListMaxWads = 1024;
constexpr std::size_t kHomeListMaxBytes = 1u << 20;
constexpr std::size_t kHomeListMaxName = 256;
constexpr std::size_t kHomeListMaxPath = 1024;

// Whether a game can be written as a line and read back the same: an ID
// of one to six plain characters, a name and a path of sensible length
// with no tab, line break or other control character, and a path on the
// drive the game says it is on.
bool remembered_game_valid(const RememberedGame& game);

// What a finished look says of the USB drive. `off`: Settings has no drive
// looked for. `read`: the drive was read. `disc`: a USB DVD drive's disc,
// another one at any start. `before`: the list the look replaces, null
// without one. A drive that could not be read counts as gone only when the
// list before had nothing of it either: one that did not answer once
// (still spinning up, or a loose plug) is looked for again at the next
// start instead of losing its games for good.
RememberedUsb remembered_usb_after_look(bool off, bool read, bool disc, bool extras, const RememberedHome* before);

// Invalid entries are left out; the count and byte limits above apply. A
// list that lost a game that way says the drives are to be looked at again
// (RememberedUsb::Unread), as it is not the whole library.
std::string serialize_home_list(const RememberedHome& home);

// A bad record, a missing or wrong count, or a file past the limits
// returns false and clears both lists. Older versions' lists still load.
bool parse_home_list(const std::string& text, RememberedHome& out);

}  // namespace riftwii

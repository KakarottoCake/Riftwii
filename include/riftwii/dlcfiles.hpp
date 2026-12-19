// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/fat32.hpp"

namespace riftwii {

struct DlcContentRecord {
    std::uint32_t id;
    std::uint16_t index;
};

struct DlcContentName {
    bool by_id = false;
    std::uint32_t number = 0;
};

constexpr std::size_t kDlcNoRecord = static_cast<std::size_t>(-1);

// Only a three-digit decimal index or an eight-digit hexadecimal ID is a
// content name. ASCII case is ignored, as it is on the SD card.
bool parse_dlc_content_name(const std::string& name, DlcContentName& out);
std::size_t dlc_content_record(const DlcContentName& name, const std::vector<DlcContentRecord>& records);

struct DlcContentChoice {
    const Fat32Entry* file = nullptr;
    const Fat32Entry* alternate = nullptr; // an .app displaced by an explicit .bin
};

DlcContentChoice choose_dlc_content(const std::vector<Fat32Entry>& files, const DlcContentRecord& record);

// title.tmd wins. Otherwise exactly one .tmd file must be present. The
// returned entry belongs to files; directories never qualify.
bool choose_dlc_tmd(const std::vector<Fat32Entry>& files, const Fat32Entry*& out, std::string& error);

// Downloadable content installed from a WAD (Settings > Games > Manage
// emulated NAND > Install WAD files, wii/storage/dlcinstall.hpp): each title
// goes to the card's private/wii/data/<code> folder, the layout a pack's
// <dlc external="/"> is served from, as <NNN>.bin contents and the WAD's
// own title.tmd. The marker file is written last, inside a staging folder
// that only becomes <code> once everything is in it, so a folder with the
// marker is a whole install and one without is somebody else's (a pack's,
// or the game's own encrypted backups).
constexpr const char* kInstalledDlcRoot = "sd:/private/wii/data";
constexpr const char* kInstalledDlcMarker = "riftwii-dlc.txt";

// The file a content is installed as: its three-digit decimal index
// ("007.bin"), the name the game's requests are matched to first; an
// index past 999 has no such name, so its eight-digit ID (".app").
std::string dlc_content_file_name(std::uint16_t index, std::uint32_t id);

// Whether downloadable-content title `code` belongs to the game `game_id`
// (its ID4 or ID6). The game asks for its titles with its own code's first
// letter in lower case (sZJE for SZJE). A game with more content than one
// title holds (a title lists at most 512, and Rock Band's songs run past
// that) asks for further titles that differ in the third letter only, so
// those are the game's too: same first letter in either case, same second
// and fourth.
bool dlc_title_for_game(const std::string& game_id, const std::string& code);

// One folder of kInstalledDlcRoot as the launch finds it.
struct InstalledDlcFolder {
    std::string name;
    bool is_directory = false;
    bool has_marker = false;  // kInstalledDlcMarker: a whole install
    bool has_tmd = false;     // title.tmd
};
// The folders a launch of `game_id` serves: a whole install of one of its
// titles, sorted by name. Anything else is left alone.
std::vector<std::string> installed_dlc_for_game(const std::string& game_id,
                                                const std::vector<InstalledDlcFolder>& folders);

// What a launch does with installed downloadable content.
enum class InstalledDlcUse {
    None,         // nothing installed for this game
    Served,       // served as a pack's <dlc external="/"> would be
    PackWins,     // a picked pack's <dlc> is served instead
    CardTaken,    // d2x's NAND emulation keeps the SD card: not served
};
InstalledDlcUse choose_installed_dlc_use(bool installed, const std::string& pack_dlc_dir, bool d2x_keeps_card);

}  // namespace riftwii

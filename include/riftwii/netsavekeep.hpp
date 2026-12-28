// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

// After a Wii netplay game played on a copy of the host's save (a guest,
// or anyone when the room picked Saves: Fresh), the first Home screen asks
// whether to keep that save as the game's SD save or delete it. The netplay
// launch leaves a note beside the copy, which goes once that's settled (so a
// Wii switched off at the question asks again); keeping it moves the copy
// into the game's "SD, from Wii save" folder, the one a netplay host plays
// on, and a save already there is kept beside it as a backup the game's
// Saves page can restore (the same data.before-<time>-<n> folders Get a
// save leaves).
namespace riftwii {

// The note beside a game's netplay copy, sd:/riftwii/netplay/save/<ID>.ask
// (empty for a game ID that isn't six letters and digits). It holds the
// game's title ID, which names the copy's data folder.
std::string netplay_ask_path(const std::string& game_id);
// The game ID a file in sd:/riftwii/netplay/save is the note of, or empty.
std::string netplay_ask_game(const std::string& file_name);
std::string netplay_ask_text(std::uint64_t title_id);
bool netplay_ask_read(const std::string& text, std::uint64_t& title_id);

// "/title/<type>/<id>", the part of a save folder under its root that
// title_id's save is in.
inline std::string save_title_dir(std::uint64_t title_id) {
    char path[40];
    std::snprintf(path, sizeof(path), "/title/%08x/%08x", static_cast<unsigned>(title_id >> 32),
                  static_cast<unsigned>(title_id & 0xFFFFFFFFu));
    return path;
}

// A backup of a save: a data.before-<YYYYMMDD-HHMMSS>-<n> folder beside
// its data folder.
struct SaveBackup {
    std::string name;   // the folder's name
    std::string stamp;  // YYYYMMDD-HHMMSS
    unsigned serial = 0;
};
// The backups among a title folder's entries, newest first.
std::vector<SaveBackup> save_backups(const std::vector<std::string>& names);
// "2026-12-19 07:52" for the page, from a stamp.
std::string save_backup_date(const std::string& stamp);
// A save folder's YYYYMMDD-HHMMSS stamp, with digits only on each side.
bool save_timestamp_ok(const std::string& stamp);
// The first unused backup folder for a save made at `timestamp` (as
// save_install_wii_zip names them), or empty when 999 are taken or the
// timestamp isn't YYYYMMDD-HHMMSS.
std::string save_backup_path(const std::string& title_dir, const std::string& timestamp,
                             const std::function<bool(const std::string&)>& exists);

}  // namespace riftwii

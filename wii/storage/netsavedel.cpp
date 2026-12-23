// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The two tiny helpers of netsavepack.hpp that the Home menu calls outside a
// Wii netplay launch (asking whether to keep or delete last session's copy).
// Everything else in netsavepack.cpp lives in the wiinet plugin.
#include "netsavepack.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <cctype>
#include <cerrno>
#include <string>

#include "boundeddir.hpp"

namespace riftwii::wii {
std::string NetplaySaveFolder(const std::string& game_id) {
    if (game_id.size() != 6) return std::string();
    for (const char c : game_id)
        if (!std::isalnum(static_cast<unsigned char>(c))) return std::string();
    return "sd:/riftwii/netplay/save/" + game_id;
}

bool DeleteNetplaySave(const std::string& folder) {
    // Only a game's own folder (six letters and digits): never "." or "..".
    if (folder.size() <= 25 || folder != NetplaySaveFolder(folder.substr(25))) return false;
    remove_save_tree(folder);
    // Gone only when the card says so: a card that can't be read isn't.
    struct stat st;
    return stat(folder.c_str(), &st) != 0 && errno == ENOENT;
}

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The two tiny helpers of netsavepack.hpp that the Home menu calls outside a
// Wii netplay launch (asking whether to keep or delete last session's copy).
// Everything else in netsavepack.cpp lives in the wiinet plugin.
#include "netsavepack.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cctype>
#include <cerrno>
#include <string>
#include <vector>

#include "boundeddir.hpp"
#include "riftwii/checkedalloc.hpp"

namespace riftwii::wii {
namespace {

bool is_dir(const std::string& path) {
    struct stat st = {};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool exists(const std::string& path) {
    struct stat st = {};
    return stat(path.c_str(), &st) == 0;
}

bool remove_tree(const std::string& path) {
    if (DIR* d = opendir(path.c_str())) {
        std::vector<std::string> names;
        unsigned seen = 0;
        while (dirent* e = next_save_entry(d, seen)) {
            const std::string n = e->d_name;
            if (n != "." && n != ".." && !try_push_back(names, n)) break;
        }
        closedir(d);
        for (const std::string& n : names) {
            const std::string child = path + "/" + n;
            if (is_dir(child)) remove_tree(child);
            else unlink(child.c_str());
        }
        rmdir(path.c_str());
    } else {
        unlink(path.c_str());
    }
    return !exists(path);
}

}  // namespace

std::string NetplaySaveFolder(const std::string& game_id) {
    if (game_id.size() != 6) return std::string();
    for (const char c : game_id)
        if (!std::isalnum(static_cast<unsigned char>(c))) return std::string();
    return "sd:/riftwii/netplay/save/" + game_id;
}

bool DeleteNetplaySave(const std::string& folder) {
    // Only a game's own folder (six letters and digits): never "." or "..".
    if (folder.size() <= 25 || folder != NetplaySaveFolder(folder.substr(25))) return false;
    remove_tree(folder);
    // Gone only when the card says so: a card that can't be read isn't.
    struct stat st;
    return stat(folder.c_str(), &st) != 0 && errno == ENOENT;
}

}  // namespace riftwii::wii

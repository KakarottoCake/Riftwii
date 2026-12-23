// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <string>
#include <vector>

#include "riftwii/checkedalloc.hpp"

namespace riftwii::wii {

// readdir for a save folder. On a damaged card a folder can lead back into
// itself and never end, so after this many entries (hidden ones, "." and ".."
// included) it ends as a read that failed. `seen` starts at 0.
constexpr unsigned kMostSaveFolderEntries = 8192;

inline dirent* next_save_entry(DIR* folder, unsigned& seen) {
    if (++seen > kMostSaveFolderEntries) {
        errno = EIO;
        return nullptr;
    }
    return readdir(folder);
}

// One pass over `path` and all it holds, hidden entries too: with `remove` it
// all goes, without it is only read. True when nothing is there, or all of it
// could be read (and removed). A folder deeper than any save's is refused: on
// a damaged card it can hold itself.
inline bool walk_save_tree(const std::string& path, bool remove, unsigned depth) {
    constexpr unsigned kDeepest = 40;
    struct stat st = {};
    // Any other error is a card that didn't answer, not a missing folder.
    if (stat(path.c_str(), &st) != 0) return errno == ENOENT || errno == ENOTDIR;
    if (!S_ISDIR(st.st_mode)) return !remove || unlink(path.c_str()) == 0;
    if (depth > kDeepest) return false;
    DIR* folder = opendir(path.c_str());
    if (folder == nullptr) return false;
    std::vector<std::string> names;
    bool whole = true;
    unsigned seen = 0;
    errno = 0;
    while (dirent* entry = next_save_entry(folder, seen)) {
        const std::string name = entry->d_name;
        if (name != "." && name != ".." && !try_push_back(names, name)) {
            whole = false;
            break;
        }
        errno = 0;
    }
    whole = whole && errno == 0;
    closedir(folder);
    if (!whole) return false;
    for (const std::string& name : names) {
        if (!walk_save_tree(path + "/" + name, remove, depth + 1)) return false;
    }
    return !remove || rmdir(path.c_str()) == 0;
}

// Removes `path` and all it holds. True when it is gone. Read whole first, so
// that a part the card can't give leaves the save as it was.
inline bool remove_save_tree(const std::string& path) {
    if (!walk_save_tree(path, false, 0) || !walk_save_tree(path, true, 0)) return false;
    struct stat st = {};
    return stat(path.c_str(), &st) != 0 && (errno == ENOENT || errno == ENOTDIR);
}

}  // namespace riftwii::wii

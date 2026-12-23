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

// Removes `path` and all it holds, hidden entries too. True when it is gone.
// A folder that can't be read to its end, or one deeper than any save's (on a
// damaged card it can hold itself), stops it before anything of it is removed.
inline bool remove_save_tree(const std::string& path, unsigned depth = 0) {
    constexpr unsigned kDeepest = 40;
    if (depth > kDeepest) return false;
    if (DIR* folder = opendir(path.c_str())) {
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
            const std::string child = path + "/" + name;
            struct stat st = {};
            const bool is_folder = stat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
            if (is_folder ? !remove_save_tree(child, depth + 1) : unlink(child.c_str()) != 0) return false;
        }
        rmdir(path.c_str());
    } else {
        unlink(path.c_str());
    }
    struct stat st = {};
    return stat(path.c_str(), &st) != 0;
}

}  // namespace riftwii::wii

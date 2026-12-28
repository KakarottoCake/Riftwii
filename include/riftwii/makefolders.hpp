// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include <sys/stat.h>

// Inline, so that a plugin can use them without the library's other files.
namespace riftwii {

inline bool folder_exists(const std::string& path) {
    struct stat info = {};
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

// Makes `path` ("sd:/a/b", "rwnand:/a") and every folder above it. False
// when one can't be made; a file with a folder's name doesn't pass for one.
inline bool make_folders(const std::string& path) {
    for (std::size_t slash = path.find('/');; slash = path.find('/', slash + 1)) {
        const bool top = slash != std::string::npos && (slash == 0 || path[slash - 1] == ':');
        const std::string part = path.substr(0, slash);
        if (!top && !folder_exists(part) && mkdir(part.c_str(), 0777) != 0 && !folder_exists(part)) return false;
        if (slash == std::string::npos) return true;
    }
}

// The folders above the file `path`.
inline bool make_folders_for(const std::string& path) { return make_folders(path.substr(0, path.rfind('/'))); }

}  // namespace riftwii

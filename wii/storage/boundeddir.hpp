// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <dirent.h>

#include <cerrno>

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

}  // namespace riftwii::wii

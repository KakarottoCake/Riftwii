// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace riftwii {

inline bool game_id_characters(const std::string& id) {
    for (char letter : id)
        if (!((letter >= 'A' && letter <= 'Z') || (letter >= '0' && letter <= '9'))) return false;
    return true;
}

// Only a disc ID may become a file name in another loader's folders.
inline bool loader_file_id(const std::string& id) {
    return (id.size() == 4 || id.size() == 6) && game_id_characters(id);
}

// Saved choices and tile order also allow five-character IDs.
inline bool saved_game_id(const std::string& id) {
    return id.size() >= 4 && id.size() <= 6 && game_id_characters(id);
}

std::vector<std::string> loader_cover_paths(const std::string& id);

}  // namespace riftwii

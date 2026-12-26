// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/sysfont.hpp"
#include "riftwii/byteorder.hpp"

#include <algorithm>
#include <cstring>

#include "riftwii/bnr.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii {

const std::uint8_t kWiiFontHash[20] = {0x32, 0xb3, 0x39, 0xcb, 0xbb, 0x50, 0x7d, 0x50, 0x27, 0x79,
                                       0x25, 0x9a, 0x78, 0x66, 0x99, 0x5d, 0x03, 0x0b, 0x1d, 0x88};
const std::uint8_t kWiiKoreanFontHash[20] = {0xb7, 0x15, 0x6d, 0xf0, 0xf4, 0xae, 0x07, 0x8f, 0xd1, 0x53,
                                             0x58, 0x3e, 0x93, 0x6e, 0x07, 0xc0, 0x98, 0x77, 0x49, 0x0e};

std::string shared_content_name(const std::uint8_t* map, std::size_t size, const std::uint8_t hash[20]) {
    for (std::size_t at = 0; at + 28 <= size; at += 28)
        if (std::memcmp(map + at + 8, hash, 20) == 0) {
            std::string name(reinterpret_cast<const char*>(map + at), 8);
            for (char c : name)
                if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return "";
            return name;
        }
    return "";
}

bool u8_find_font(const std::uint8_t* data, std::size_t size, std::size_t& offset, std::size_t& length) {
    U8Archive archive;
    std::string error;
    if (!U8Archive::parse(data, size, archive, error)) return false;
    for (const std::string& path : archive.files()) {
        const std::string type = path_fold_case(path.substr(path.size() - std::min<std::size_t>(path.size(), 4)));
        if (type != ".ttf" && type != ".ttc") continue;
        const std::uint8_t* font = nullptr;
        if (!archive.find(path, font, length) || length < 4) return false;
        offset = static_cast<std::size_t>(font - data);
        return true;
    }
    return false;
}

}  // namespace riftwii

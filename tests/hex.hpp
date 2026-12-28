// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

inline std::vector<std::uint8_t> from_hex(const char* text) {
    std::vector<std::uint8_t> out;
    const auto nibble = [](char digit) {
        return digit <= '9' ? digit - '0' : (digit | 0x20) - 'a' + 10;
    };
    for (; text[0] && text[1]; text += 2) {
        out.push_back(static_cast<std::uint8_t>(nibble(text[0]) * 16 + nibble(text[1])));
    }
    return out;
}

template <class Digest>
std::string Hex(const Digest& digest) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    for (std::uint8_t byte : digest) {
        out += kDigits[byte >> 4];
        out += kDigits[byte & 15];
    }
    return out;
}

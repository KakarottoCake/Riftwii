// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/byteorder.hpp"
#include "riftwii/symsearch.hpp"

#include <cstdint>
#include <vector>

inline void append_code(std::vector<std::uint8_t>& bytes, const std::vector<std::uint32_t>& words) {
    std::size_t offset = bytes.size();
    bytes.resize(offset + 4 * words.size());
    for (std::uint32_t word : words) {
        riftwii::put_be32(bytes.data() + offset, word);
        offset += 4;
    }
}

inline std::vector<std::uint8_t> code_bytes(const std::vector<std::uint32_t>& words) {
    std::vector<std::uint8_t> bytes;
    append_code(bytes, words);
    return bytes;
}

template <std::uint32_t Base>
struct PpcText {
    std::vector<std::uint32_t> words;
    std::vector<std::uint8_t> bytes;

    std::uint32_t here() const { return Base + 4 * static_cast<std::uint32_t>(words.size()); }
    void add(std::uint32_t word) { words.push_back(word); }
    void put(std::uint32_t address, std::uint32_t word) { words[(address - Base) / 4] = word; }

    std::vector<riftwii::CodeRange> ranges() {
        bytes = code_bytes(words);
        return {{Base, bytes.data(), bytes.size()}};
    }
};

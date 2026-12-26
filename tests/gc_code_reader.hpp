// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/gclayout.hpp"

#include <cstdint>
#include <initializer_list>
#include <map>

// A game's text, word by word.
struct GcTestText {
    std::map<std::uint32_t, std::uint32_t> words;
    void put(std::uint32_t address, std::initializer_list<std::uint32_t> list) {
        for (std::uint32_t word : list) {
            words[address] = word;
            address += 4;
        }
    }
    riftwii::GcCodeReader reader() const {
        return [this](std::uint32_t address, std::uint32_t& word) {
            auto found = words.find(address);
            if (found == words.end()) return false;
            word = found->second;
            return true;
        };
    }
};

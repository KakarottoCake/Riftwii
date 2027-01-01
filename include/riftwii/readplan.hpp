// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Which parts of a Wii game the `readtest` command reads (test builds only,
// docs/OWN_IOS.md). The game's file table alone decides, so the same game is read
// at the same places whatever serves it: d2x, RiftWii's own piece in IOS or a disc.
#pragma once

#include <cstddef>
#include <cstdint>

#include "riftwii/fst.hpp"

namespace riftwii {

struct ReadTestPart {
    std::uint32_t word_offset = 0;  // in the partition's data, in words
};

inline constexpr std::uint32_t kReadTestBigBytes = 128 * 1024;    // 32 MB in order
inline constexpr std::uint32_t kReadTestBigParts = 256;
inline constexpr std::uint32_t kReadTestSmallBytes = 32 * 1024;   // all over the files
inline constexpr std::uint32_t kReadTestSmallParts = 512;
inline constexpr std::uint32_t kReadTestParts = kReadTestBigParts + kReadTestSmallParts;

// Fills `out` (room for kReadTestParts) with the big reads and behind them the
// small ones, all inside the game's files: what lies between those may be missing in
// an image, and IOS then fails the read. `big` and `small` say how many there are;
// fewer than the constants, or none, for a game with little in it.
void plan_read_test(const Fst& fst, ReadTestPart* out, std::uint32_t& big, std::uint32_t& small);

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

// The card's random seed file (wii/online/entropy.cpp): 32 bytes of seed,
// and, only when the pool it came from had at least one source someone
// outside the Wii can't read or guess, a four-byte mark after them. A file
// without the mark (one from before the mark existed, or one made from the
// clock and the console's ID alone) still goes into the pool, but does not
// count as a source: the next start would otherwise turn "only guessable
// material" into "seeded" just because it had written a file itself.
namespace riftwii::seedfile {

constexpr std::size_t kSeedBytes = 32;
constexpr std::size_t kMarkBytes = 4;
constexpr std::size_t kMaxFileBytes = kSeedBytes + kMarkBytes;

inline const std::uint8_t* mark() {
    static const std::uint8_t bytes[kMarkBytes] = {'R', 'W', 'Q', '1'};
    return bytes;
}

// The bytes to write; returns their count (32, or 36 with the mark).
inline std::size_t encode(const std::uint8_t seed[kSeedBytes], bool qualifying,
                          std::uint8_t out[kMaxFileBytes]) {
    std::memcpy(out, seed, kSeedBytes);
    if (!qualifying) return kSeedBytes;
    std::memcpy(out + kSeedBytes, mark(), kMarkBytes);
    return kMaxFileBytes;
}

// What was read (`size` bytes, at most kMaxFileBytes). False when there is
// no whole seed; `qualifying` is true only for an exact seed-and-mark file.
inline bool decode(const std::uint8_t* data, std::size_t size, std::uint8_t seed[kSeedBytes],
                   bool& qualifying) {
    qualifying = false;
    if (size < kSeedBytes) return false;
    std::memcpy(seed, data, kSeedBytes);
    qualifying = size == kMaxFileBytes && std::memcmp(data + kSeedBytes, mark(), kMarkBytes) == 0;
    return true;
}

}  // namespace riftwii::seedfile

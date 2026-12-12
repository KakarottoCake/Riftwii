// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/seedfile.hpp"

#include <cstring>
#include <iostream>

using namespace riftwii::seedfile;

namespace {

int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

}  // namespace

int main() {
    std::uint8_t seed[kSeedBytes];
    for (std::size_t i = 0; i < kSeedBytes; ++i) seed[i] = static_cast<std::uint8_t>(i + 1);
    std::uint8_t file[kMaxFileBytes + 1];
    std::uint8_t back[kSeedBytes];
    bool qualifying = true;

    // A file made from material anyone could guess carries no mark and does
    // not count, however many starts have passed.
    std::size_t size = encode(seed, false, file);
    EXPECT(size == kSeedBytes);
    EXPECT(decode(file, size, back, qualifying) && !qualifying && std::memcmp(back, seed, kSeedBytes) == 0);

    // One made from a real source does.
    size = encode(seed, true, file);
    EXPECT(size == kMaxFileBytes);
    EXPECT(decode(file, size, back, qualifying) && qualifying && std::memcmp(back, seed, kSeedBytes) == 0);

    // An old file (the seed alone) is a seed that doesn't count.
    EXPECT(decode(seed, kSeedBytes, back, qualifying) && !qualifying);

    // A wrong mark, a mark that is cut short and a short file.
    size = encode(seed, true, file);
    file[kSeedBytes] ^= 1;
    EXPECT(decode(file, size, back, qualifying) && !qualifying);
    file[kSeedBytes] ^= 1;
    EXPECT(decode(file, size - 1, back, qualifying) && !qualifying);
    EXPECT(!decode(file, kSeedBytes - 1, back, qualifying) && !qualifying);
    EXPECT(!decode(file, 0, back, qualifying));

    // Writing from a non-qualifying pool never produces a qualifying file,
    // so a first start with nothing readable stays unseeded on the next.
    std::uint8_t first[kMaxFileBytes];
    const std::size_t first_size = encode(seed, false, first);
    EXPECT(decode(first, first_size, back, qualifying) && !qualifying);

    if (failures) std::cerr << failures << " seedfile checks failed\n";
    return failures ? 1 : 0;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Made-up keys for a Wii Remote's extension, for the tests that read or
// write scrambled bytes. A game's own tables are never in the repository.
#pragma once

#include <cstdint>
#include <utility>
#include <vector>

namespace extensionkey {

// Made-up lookup tables in the layout a game keeps them: a 7 x 6 answer
// table (48 bytes with padding), a key box and eight table boxes, each a
// shuffle of 0..255.
inline std::vector<std::uint8_t> FakeTables() {
    std::vector<std::uint8_t> t(48 + 9 * 256, 0);
    std::uint32_t seed = 12345;
    const auto next = [&]() {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 16) & 0x7FFF;
    };
    for (int i = 0; i < 42; ++i) t[i] = static_cast<std::uint8_t>(next());
    for (int box = 0; box < 9; ++box) {
        std::uint8_t* b = &t[48 + 256 * box];
        for (int i = 0; i < 256; ++i) b[i] = static_cast<std::uint8_t>(i);
        for (int i = 255; i > 0; --i) std::swap(b[i], b[next() % (i + 1)]);
    }
    return t;
}

inline std::uint8_t RotateRight(std::uint8_t v, unsigned n) {
    n &= 7;
    return static_cast<std::uint8_t>((v >> n) | (v << ((8 - n) & 7)));
}

// What a game does: a random part and a row make the key's last six bytes,
// and the two tables it decrypts with.
struct GameKey {
    std::uint8_t written[16];
    std::uint8_t xor_table[8], add_table[8];
};

inline GameKey MakeKey(const std::vector<std::uint8_t>& tables, unsigned row) {
    const std::uint8_t rnd[10] = {0x13, 0x5A, 0xC7, 0x02, 0x99, 0x41, 0xEE, 0x70, 0x3B, 0xD4};
    const std::uint8_t* keybox = &tables[48];
    std::uint8_t t[10], key[6];
    for (int i = 0; i < 10; ++i) t[i] = keybox[rnd[i]];
    const std::uint8_t* ans = &tables[6 * row];
    key[0] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[0] ^ t[5], t[2]) - t[9]) ^ t[4]);
    key[1] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[1] ^ t[1], t[0]) - t[5]) ^ t[7]);
    key[2] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[2] ^ t[6], t[8]) - t[2]) ^ t[0]);
    key[3] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[3] ^ t[4], t[7]) - t[3]) ^ t[2]);
    key[4] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[4] ^ t[1], t[6]) - t[3]) ^ t[4]);
    key[5] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[5] ^ t[7], t[8]) - t[5]) ^ t[9]);
    GameKey k;
    for (int i = 0; i < 10; ++i) k.written[i] = rnd[9 - i];
    for (int i = 0; i < 6; ++i) k.written[10 + i] = key[5 - i];
    const std::uint8_t* a = &tables[48 + 256 * (1 + row)];
    const std::uint8_t* b = a + 256;
    const std::uint8_t add[8] = {
        static_cast<std::uint8_t>(a[key[4]] ^ b[rnd[3]]), static_cast<std::uint8_t>(a[key[2]] ^ b[rnd[5]]),
        static_cast<std::uint8_t>(a[key[5]] ^ b[rnd[7]]), static_cast<std::uint8_t>(a[key[0]] ^ b[rnd[2]]),
        static_cast<std::uint8_t>(a[key[1]] ^ b[rnd[4]]), static_cast<std::uint8_t>(a[key[3]] ^ b[rnd[9]]),
        static_cast<std::uint8_t>(a[rnd[0]] ^ b[rnd[6]]), static_cast<std::uint8_t>(a[rnd[1]] ^ b[rnd[8]])};
    const std::uint8_t xr[8] = {
        static_cast<std::uint8_t>(a[key[0]] ^ b[rnd[1]]), static_cast<std::uint8_t>(a[key[5]] ^ b[rnd[4]]),
        static_cast<std::uint8_t>(a[key[3]] ^ b[rnd[0]]), static_cast<std::uint8_t>(a[key[2]] ^ b[rnd[9]]),
        static_cast<std::uint8_t>(a[key[4]] ^ b[rnd[7]]), static_cast<std::uint8_t>(a[key[1]] ^ b[rnd[8]]),
        static_cast<std::uint8_t>(a[rnd[3]] ^ b[rnd[5]]), static_cast<std::uint8_t>(a[rnd[2]] ^ b[rnd[6]])};
    for (int i = 0; i < 8; ++i) {
        k.add_table[i] = add[i];
        k.xor_table[i] = xr[i];
    }
    return k;
}

inline std::uint8_t GameDecrypt(const GameKey& k, std::uint8_t v, unsigned address) {
    return static_cast<std::uint8_t>((v ^ k.xor_table[address & 7]) + k.add_table[address & 7]);
}

}  // namespace extensionkey

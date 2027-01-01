/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* How a Wii Remote's extension (Nunchuk, Classic Controller) scrambles its
 * bytes: two 8-byte tables made from the key the game wrote, through lookup
 * tables in the game's own data. Shared by the Pro Controller translator
 * and the save states. No initialised arrays and no switches: the blobs
 * must not have .rodata. */
#ifndef RIFTWII_RTCIPHER_H
#define RIFTWII_RTCIPHER_H

#include <stdint.h>

static inline uint8_t rtcipher_rotate_right(uint32_t v, uint32_t n) {
    n &= 7u;
    return (uint8_t)((v >> n) | (v << ((8u - n) & 7u)));
}

/* Which bytes meet in each step, one hex digit a step, the first step's
 * the lowest: an array would need .rodata, and writing the steps out costs
 * the save state blob 400 bytes it doesn't have. */
static inline uint32_t rtcipher_digit(uint32_t digits, uint32_t step) { return (digits >> (4u * step)) & 15u; }

/* The key's 16 bytes (as written from 0xA40040) into the two tables,
 * through the game's lookup tables: the first ten bytes, reversed, are a
 * random part; the last six, reversed, are the key proper, which the
 * random part and one row of the answer table must give back (that row's
 * number picks the pair of table boxes). 0 when no row does. */
static inline int rtcipher_tables(const uint8_t* tables, const uint8_t* written, uint8_t* xor_table,
                                  uint8_t* add_table) {
    const uint8_t* keybox = tables + 48;
    uint8_t part[16];  /* the key proper (0-5), then the random part (6-15) */
    uint8_t t[10];
    uint32_t i, row;
    for (i = 0; i < 16u; ++i) part[i] = written[15u - i];
    for (i = 0; i < 10u; ++i) t[i] = keybox[part[6u + i]];
    for (row = 0; row < 7u; ++row) {
        const uint8_t* ans = tables + 6u * row;
        const uint8_t* first = tables + 48u + 256u * (1u + row);
        const uint8_t* second = first + 256u;
        for (i = 0; i < 6u; ++i) {
            const uint32_t turned = rtcipher_rotate_right(ans[i] ^ t[rtcipher_digit(0x714615u, i)],
                                                          t[rtcipher_digit(0x867802u, i)]);
            const uint8_t lowered = (uint8_t)(turned - t[rtcipher_digit(0x533259u, i)]);
            if ((lowered ^ t[rtcipher_digit(0x942074u, i)]) != part[i]) break;
        }
        if (i != 6u) continue;
        for (i = 0; i < 8u; ++i) {
            add_table[i] = first[part[rtcipher_digit(0x76310524u, i)]] ^ second[part[rtcipher_digit(0xECFA8DB9u, i)]];
            xor_table[i] = first[part[rtcipher_digit(0x89142350u, i)]] ^ second[part[rtcipher_digit(0xCBEDF6A7u, i)]];
        }
        return 1;
    }
    return 0;
}

static inline uint8_t rtcipher_scramble(const uint8_t* xor_table, const uint8_t* add_table, uint8_t v, uint32_t address) {
    const uint32_t i = address & 7u;
    return (uint8_t)((uint8_t)(v - add_table[i]) ^ xor_table[i]);
}

static inline uint8_t rtcipher_plain(const uint8_t* xor_table, const uint8_t* add_table, uint8_t v, uint32_t address) {
    const uint32_t i = address & 7u;
    return (uint8_t)((v ^ xor_table[i]) + add_table[i]);
}

#endif

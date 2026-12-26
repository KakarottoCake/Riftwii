/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_RTBYTES_H
#define RIFTWII_RTBYTES_H

#include <stdint.h>

/* The page and disc formats are big endian even on the test host. */
static inline uint32_t rt_be32(const uint8_t* bytes) {
    return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 | (uint32_t)bytes[2] << 8 | bytes[3];
}

static inline void rt_put_be32(uint8_t* bytes, uint32_t value) {
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

/* Not `inline`: the compiler then copies these loops into every caller, and
 * the GameCube blob grew by 1.3 KB of the game's memory. */
#define RT_ONE_COPY static __attribute__((unused))

RT_ONE_COPY void rt_copy_bytes(uint8_t* dst, const uint8_t* src, uint32_t count) {
    while (count--) *dst++ = *src++;
}

RT_ONE_COPY void rt_fill_bytes(uint8_t* dst, uint8_t value, uint32_t count) {
    while (count--) *dst++ = value;
}

RT_ONE_COPY void rt_clear_bytes(uint8_t* dst, uint32_t count) {
    rt_fill_bytes(dst, 0, count);
}

#endif

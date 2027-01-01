/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A save state's packing (gc_state.h): 40 MB of a game's memory has to go
 * through an SD card that takes a few megabytes a second, so each block is
 * made smaller first, by the console itself, faster than the card writes.
 *
 * It works on whole 32-bit words, as nearly everything in a game's memory
 * (code, pointers, floats, zeros) repeats at word steps, and words are what
 * the processor copies fastest. A packed block is a row of steps:
 *
 *   one word: literals << 24 | copied << 14 | distance
 *   then `literals` words as they are;
 *   then `copied` words are taken from `distance` words back in the output.
 *
 * The file comes back from a card that may have changed it, so unpacking
 * trusts no count in it. Plain functions, so the host tests run them too. */
#ifndef RIFTWII_GC_PACK_H
#define RIFTWII_GC_PACK_H

#include <stdint.h>

#define GC_PACK_BLOCK_WORDS 16384u     /* 64 KiB: the furthest a 14-bit distance reaches */
#define GC_PACK_MAX_LITERALS 255u
#define GC_PACK_MAX_COPY 1023u
#define GC_PACK_TABLE_BITS 12u
#define GC_PACK_TABLE_ENTRIES (1u << GC_PACK_TABLE_BITS)
/* Words that found no match before the search starts to skip ahead: sound
 * and textures do not shrink, and looking at each of their words is slow. */
#define GC_PACK_PATIENCE_SHIFT 6u

static inline uint32_t gc_pack_step(uint32_t literals, uint32_t copied, uint32_t distance) {
    return literals << 24 | copied << 14 | distance;
}

/* Where words that start the same are noted in the table. */
static inline uint32_t gc_pack_slot(uint32_t word) {
    return (word * 0x9E3779B1u) >> (32u - GC_PACK_TABLE_BITS);
}

/* One step with its literals, in[from, from + literals). Returns the words
 * written, or 0 when they would go past `room`. */
static inline uint32_t gc_pack_put(uint32_t* out, uint32_t room, const uint32_t* literals, uint32_t count,
                                   uint32_t copied, uint32_t distance) {
    uint32_t i;
    if (room < count + 1u) return 0;
    out[0] = gc_pack_step(count, copied, distance);
    for (i = 0; i < count; ++i) out[1u + i] = literals[i];
    return count + 1u;
}

/* `words` words (at most GC_PACK_BLOCK_WORDS) from `in`, packed into `out`.
 * Returns the words written, or 0 when they would not fit in `room`: the
 * caller then stores the block as it is. `table` has GC_PACK_TABLE_ENTRIES
 * entries. */
static inline uint32_t gc_pack_words(const uint32_t* in, uint32_t words, uint32_t* out, uint32_t room,
                                     uint16_t* table) {
    uint32_t at = 0;        /* the word looked at */
    uint32_t literal = 0;   /* the first word not written yet */
    uint32_t written = 0;
    uint32_t i;
    for (i = 0; i < GC_PACK_TABLE_ENTRIES; ++i) table[i] = 0;
    while (at < words) {
        const uint32_t word = in[at];
        const uint32_t slot = gc_pack_slot(word);
        const uint32_t seen = table[slot];  /* its place + 1, 0: none */
        uint32_t copied = 0;
        table[slot] = (uint16_t)(at + 1u);
        if (seen != 0) {
            const uint32_t* const earlier = in + (seen - 1u);
            uint32_t most = words - at;
            if (most > GC_PACK_MAX_COPY) most = GC_PACK_MAX_COPY;
            while (copied < most && earlier[copied] == in[at + copied]) ++copied;
        }
        /* A step costs a word: one copied word saves nothing. */
        if (copied >= 2u) {
            uint32_t put;
            while (at - literal > GC_PACK_MAX_LITERALS) {
                put = gc_pack_put(out + written, room - written, in + literal, GC_PACK_MAX_LITERALS, 0, 0);
                if (put == 0) return 0;
                written += put;
                literal += GC_PACK_MAX_LITERALS;
            }
            put = gc_pack_put(out + written, room - written, in + literal, at - literal, copied, at - (seen - 1u));
            if (put == 0) return 0;
            written += put;
            at += copied;
            literal = at;
        } else {
            at += 1u + ((at - literal) >> GC_PACK_PATIENCE_SHIFT);
        }
    }
    while (literal < words) {
        uint32_t count = words - literal;
        uint32_t put;
        if (count > GC_PACK_MAX_LITERALS) count = GC_PACK_MAX_LITERALS;
        put = gc_pack_put(out + written, room - written, in + literal, count, 0, 0);
        if (put == 0) return 0;
        written += put;
        literal += count;
    }
    return written;
}

/* The packed block back into exactly `words` words. Returns 1, or 0 when
 * the block is damaged; nothing outside `out`'s `words` is written then
 * either. */
static inline int gc_unpack_words(const uint32_t* in, uint32_t in_words, uint32_t* out, uint32_t words) {
    uint32_t from = 0;
    uint32_t at = 0;
    while (from < in_words) {
        const uint32_t step = in[from++];
        const uint32_t literals = step >> 24;
        const uint32_t copied = (step >> 14) & GC_PACK_MAX_COPY;
        const uint32_t distance = step & (GC_PACK_BLOCK_WORDS - 1u);
        uint32_t i;
        if (literals > in_words - from || literals > words - at) return 0;
        for (i = 0; i < literals; ++i) out[at + i] = in[from + i];
        from += literals;
        at += literals;
        if (copied > words - at) return 0;
        if (copied != 0 && (distance == 0 || distance > at)) return 0;
        for (i = 0; i < copied; ++i) out[at + i] = out[at + i - distance];
        at += copied;
    }
    return at == words;
}

/* A checksum of whole words, to find a block the card did not keep. */
#define GC_PACK_SUM_START 0x811C9DC5u
static inline uint32_t gc_pack_sum(uint32_t sum, const uint32_t* data, uint32_t words) {
    uint32_t i;
    for (i = 0; i < words; ++i) sum = (sum ^ data[i]) * 0x01000193u;
    return sum;
}

#endif

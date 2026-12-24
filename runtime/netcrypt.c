/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netcrypt.h"

/* RFC 8439. The packet tail need not be word aligned. */
static uint32_t little(const uint8_t* bytes) {
    return bytes[0] | (uint32_t)bytes[1] << 8 | (uint32_t)bytes[2] << 16 | (uint32_t)bytes[3] << 24;
}

static void store(uint8_t* bytes, uint32_t value) {
    for (unsigned index = 0; index < 4; ++index) bytes[index] = value >> (8 * index);
}

static uint32_t rotate(uint32_t word, unsigned count) {
    return (word << count) | (word >> (32 - count));
}

static void quarter(uint32_t* first, uint32_t* second, uint32_t* third, uint32_t* fourth) {
    *first += *second;
    *fourth = rotate(*fourth ^ *first, 16);
    *third += *fourth;
    *second = rotate(*second ^ *third, 12);
    *first += *second;
    *fourth = rotate(*fourth ^ *first, 8);
    *third += *fourth;
    *second = rotate(*second ^ *third, 7);
}

void net_stream(const uint8_t* key, const uint8_t* nonce, uint32_t counter, uint8_t* data, uint32_t size) {
    uint32_t initial[16], block[16];
    initial[0] = 0x61707865;
    initial[1] = 0x3320646e;
    initial[2] = 0x79622d32;
    initial[3] = 0x6b206574;
    for (unsigned index = 0; index < 8; ++index) initial[4 + index] = little(key + 4 * index);
    for (unsigned index = 0; index < 3; ++index) initial[13 + index] = little(nonce + 4 * index);
    while (size) {
        initial[12] = counter++;
        for (unsigned index = 0; index < 16; ++index) block[index] = initial[index];
        for (unsigned round = 0; round < 20; ++round) {
            unsigned step = round & 1;
            for (unsigned column = 0; column < 4; ++column) {
                quarter(block + column, block + 4 + ((column + step) & 3),
                        block + 8 + ((column + 2 * step) & 3), block + 12 + ((column + 3 * step) & 3));
            }
        }
        for (unsigned index = 0; index < 16 && size; ++index) {
            uint32_t word = block[index] + initial[index];
            for (unsigned byte = 0; byte < 4 && size; ++byte, --size) *data++ ^= word >> (8 * byte);
        }
    }
}

/* Five base-2^26 digits. Products past digit four wrap with factor five
 * since 2^130 = 5 modulo the Poly1305 prime. */
#define MASK26 0x3ffffffu
struct poly {
    uint32_t factor[5], sum[5];
};

static void begin(struct poly* state, const uint8_t* key) {
    state->factor[0] = little(key) & MASK26;
    state->factor[1] = (little(key + 3) >> 2) & 0x3ffff03;
    state->factor[2] = (little(key + 6) >> 4) & 0x3ffc0ff;
    state->factor[3] = (little(key + 9) >> 6) & 0x3f03fff;
    state->factor[4] = (little(key + 12) >> 8) & 0xfffff;
    for (unsigned index = 0; index < 5; ++index) state->sum[index] = 0;
}

static void absorb(struct poly* state, const uint8_t* data, uint32_t size, int padded) {
    while (size) {
        uint8_t chunk[17];
        unsigned count = size < 16 ? size : 16;
        for (unsigned index = 0; index < 17; ++index) chunk[index] = index < count ? data[index] : 0;
        chunk[padded ? 16 : count] = 1;
        data += count;
        size -= count;
        uint32_t digits[5];
        for (unsigned index = 0; index < 5; ++index) {
            unsigned bit = index * 26;
            digits[index] = state->sum[index] + ((little(chunk + bit / 8) >> (bit % 8)) & MASK26);
        }
        uint64_t carry = 0;
        for (unsigned place = 0; place < 5; ++place) {
            for (unsigned index = 0; index < 5; ++index) {
                unsigned digit = place + 5 - index;
                uint32_t factor = state->factor[digit >= 5 ? digit - 5 : digit];
                if (index > place) factor *= 5;
                carry += (uint64_t)digits[index] * factor;
            }
            state->sum[place] = (uint32_t)carry & MASK26;
            carry >>= 26;
        }
        uint32_t low = state->sum[0] + (uint32_t)carry * 5;
        state->sum[0] = low & MASK26;
        state->sum[1] += low >> 26;
    }
}

static void finish(struct poly* state, const uint8_t* pad, uint8_t* tag) {
    /* Adding five overflows exactly when the accumulator needs reduction. */
    uint32_t carry = 5;
    for (unsigned index = 0; index < 5; ++index) carry = (state->sum[index] + carry) >> 26;
    carry *= 5;
    uint32_t pending = 0, bits = 0, offset = 0, addition = 0;
    for (unsigned index = 0; index < 5; ++index) {
        carry += state->sum[index];
        uint32_t digit = carry & MASK26;
        carry >>= 26;
        pending |= digit << bits;
        bits += 26;
        while (bits >= 8) {
            addition += (pending & 255) + pad[offset];
            tag[offset++] = addition;
            addition >>= 8;
            pending >>= 8;
            bits -= 8;
        }
    }
}

#ifndef RT_TARGET_PPC
void net_mac(const uint8_t* key, const uint8_t* data, uint32_t size, uint8_t* tag) {
    struct poly state;
    begin(&state, key);
    absorb(&state, data, size, 0);
    finish(&state, key + 16, tag);
}
#endif

void net_tag(const uint8_t* key, const uint8_t* nonce, const uint8_t* aad, uint32_t extra,
             const uint8_t* data, uint32_t size, uint8_t* tag) {
    struct poly state;
    uint8_t one_time[32], lengths[16];
    for (unsigned index = 0; index < sizeof(one_time); ++index) one_time[index] = 0;
    store(lengths + 4, 0);
    store(lengths + 12, 0);
    net_stream(key, nonce, 0, one_time, sizeof(one_time));
    begin(&state, one_time);
    absorb(&state, aad, extra, 1);
    absorb(&state, data, size, 1);
    store(lengths, extra);
    store(lengths + 8, size);
    absorb(&state, lengths, 16, 1);
    finish(&state, one_time + 16, tag);
}

uint32_t net_seal(struct net_link* link, uint8_t* data, uint32_t size, uint32_t capacity) {
    /* In-game encoders all start with a fixed four-byte identifier. The
     * receiver knows it from the socket, so send the sequence in its place. */
    unsigned prefix = link->direction >= NET_GAME ? 4 : 0;
    unsigned overhead = NET_OVERHEAD - prefix;
    if (!link->direction || size <= prefix || capacity < overhead || size > capacity - overhead ||
        link->sent == UINT32_MAX) return 0;
    /* Every send, including a retry of the same frame, consumes a new
     * sequence. Never wrap. Each phase and direction has its own prefix. */
    uint8_t nonce[12] = {0};
    nonce[0] = link->direction;
    store(nonce + 8, ++link->sent);
    store(prefix ? data : data + size, link->sent);
    net_stream(link->key, nonce, 1, data + prefix, size - prefix);
    net_tag(link->key, nonce, 0, 0, data + prefix, size - prefix, data + size + overhead - 16);
    return size + overhead;
}

static uint32_t verify(struct net_link* link, uint8_t* data, uint32_t size, unsigned prefix) {
    if (link->direction && size > NET_OVERHEAD) {
        uint8_t* tag = data + size - 16;
        size -= NET_OVERHEAD;
        uint32_t sequence = little(prefix ? data : data + size);
        data += prefix;
        uint8_t nonce[12] = {0}, expected[16];
        nonce[0] = link->direction ^ 1;
        store(nonce + 8, sequence);
        net_tag(link->key, nonce, 0, 0, data, size, expected);
        uint32_t difference = 0;
        for (unsigned index = 0; index < 16; ++index) difference |= expected[index] ^ tag[index];
        if (!difference && sequence > link->received) {
            link->received = sequence;
            net_stream(link->key, nonce, 1, data, size);
            return size;
        }
    }
    ++link->rejected;
    return 0;
}

uint32_t net_open(struct net_link* link, uint8_t* data, uint32_t size) {
    return verify(link, data, size, 0);
}

uint32_t net_game_open(struct net_link* link, uint8_t* data, uint32_t size, uint32_t magic) {
    uint32_t body = verify(link, data, size, 4);
    if (!body) return 0;
    for (unsigned index = 0; index < 4; ++index) data[index] = magic >> (24 - 8 * index);
    return body + 4;
}

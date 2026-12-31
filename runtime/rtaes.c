/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "rtaes.h"

/* Multiplication in AES's field, GF(2^8) modulo x^8 + x^4 + x^3 + x + 1. */
static uint8_t rtaes_xtime(uint8_t a) {
    return (uint8_t)((a << 1) ^ ((a & 0x80u) ? 0x1Bu : 0u));
}

static uint8_t rtaes_mul(uint8_t a, uint8_t b) {
    uint8_t product = 0;
    while (b != 0) {
        if (b & 1u) product ^= a;
        a = rtaes_xtime(a);
        b >>= 1;
    }
    return product;
}

static uint8_t rtaes_rotl8(uint8_t x, unsigned shift) {
    return (uint8_t)((x << shift) | (x >> (8u - shift)));
}

static uint32_t rtaes_ror(uint32_t x, unsigned shift) {
    return (x >> shift) | (x << (32u - shift));
}

static uint32_t rtaes_load(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void rtaes_store(uint8_t* p, uint32_t w) {
    p[0] = (uint8_t)(w >> 24);
    p[1] = (uint8_t)(w >> 16);
    p[2] = (uint8_t)(w >> 8);
    p[3] = (uint8_t)w;
}

/* The S-box (FIPS-197 5.1.1): each byte's multiplicative inverse, then
 * the affine map. The inverses come in step: p runs through every nonzero
 * byte as powers of 3 while q runs through the same powers of 3's
 * inverse, so q is always p's inverse. */
static void rtaes_sboxes(struct rtaes* aes) {
    uint8_t p = 1;
    uint8_t q = 1;
    do {
        p = (uint8_t)(p ^ rtaes_xtime(p));  /* times 3 */
        q ^= (uint8_t)(q << 1);              /* divided by 3 */
        q ^= (uint8_t)(q << 2);
        q ^= (uint8_t)(q << 4);
        if (q & 0x80u) q ^= 0x09u;
        aes->sbox[p] = (uint8_t)(q ^ rtaes_rotl8(q, 1) ^ rtaes_rotl8(q, 2) ^ rtaes_rotl8(q, 3) ^
                                 rtaes_rotl8(q, 4) ^ 0x63u);
    } while (p != 1);
    aes->sbox[0] = 0x63u;  /* 0 has no inverse: the affine map of 0 */
    {
        unsigned i;
        for (i = 0; i < 256u; ++i) aes->isbox[aes->sbox[i]] = (uint8_t)i;
    }
}

/* A column with `s` in its first row and zeros below, after
 * InvMixColumns: the multipliers 0e, 09, 0d, 0b, one byte each. */
static uint32_t rtaes_inv_mix_one(uint8_t s) {
    return ((uint32_t)rtaes_mul(s, 0x0Eu) << 24) | ((uint32_t)rtaes_mul(s, 0x09u) << 16) |
           ((uint32_t)rtaes_mul(s, 0x0Du) << 8) | rtaes_mul(s, 0x0Bu);
}

/* InvMixColumns of one whole column: td[] undoes the S-box first, so
 * each byte goes through the S-box to cancel that. */
static uint32_t rtaes_inv_mix(const struct rtaes* aes, uint32_t w) {
    return aes->td[aes->sbox[w >> 24]] ^ rtaes_ror(aes->td[aes->sbox[(w >> 16) & 0xFFu]], 8) ^
           rtaes_ror(aes->td[aes->sbox[(w >> 8) & 0xFFu]], 16) ^ rtaes_ror(aes->td[aes->sbox[w & 0xFFu]], 24);
}

void rtaes_setup(struct rtaes* aes, const uint8_t key[16]) {
    uint32_t w[44];
    uint32_t rcon = 0x01000000u;
    unsigned i;
    unsigned round;
    rtaes_sboxes(aes);
    for (i = 0; i < 256u; ++i) aes->td[i] = rtaes_inv_mix_one(aes->isbox[i]);
    /* The key expansion (FIPS-197 5.2). */
    for (i = 0; i < 4u; ++i) w[i] = rtaes_load(key + 4u * i);
    for (i = 4; i < 44u; ++i) {
        uint32_t t = w[i - 1u];
        if (i % 4u == 0) {
            t = (t << 8) | (t >> 24);  /* RotWord */
            t = ((uint32_t)aes->sbox[t >> 24] << 24) | ((uint32_t)aes->sbox[(t >> 16) & 0xFFu] << 16) |
                ((uint32_t)aes->sbox[(t >> 8) & 0xFFu] << 8) | aes->sbox[t & 0xFFu];
            t ^= rcon;
            rcon = (uint32_t)rtaes_xtime((uint8_t)(rcon >> 24)) << 24;
        }
        w[i] = w[i - 4u] ^ t;
    }
    /* The equivalent inverse cipher (FIPS-197 5.3.5): the round keys in
     * reverse, the middle ones through InvMixColumns. */
    for (i = 0; i < 4u; ++i) {
        aes->rk[i] = w[40u + i];
        aes->rk[40u + i] = w[i];
    }
    for (round = 1; round < 10u; ++round) {
        for (i = 0; i < 4u; ++i) aes->rk[4u * round + i] = rtaes_inv_mix(aes, w[40u - 4u * round + i]);
    }
}

static uint32_t rtaes_final(const struct rtaes* aes, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return ((uint32_t)aes->isbox[a >> 24] << 24) | ((uint32_t)aes->isbox[(b >> 16) & 0xFFu] << 16) |
           ((uint32_t)aes->isbox[(c >> 8) & 0xFFu] << 8) | aes->isbox[d & 0xFFu];
}

static void rtaes_decrypt_block(const struct rtaes* aes, const uint8_t in[16], uint8_t out[16]) {
    const uint32_t* td = aes->td;
    const uint32_t* rk = aes->rk;
    uint32_t s0 = rtaes_load(in) ^ rk[0];
    uint32_t s1 = rtaes_load(in + 4) ^ rk[1];
    uint32_t s2 = rtaes_load(in + 8) ^ rk[2];
    uint32_t s3 = rtaes_load(in + 12) ^ rk[3];
    unsigned round;
    for (round = 1; round < 10u; ++round) {
        /* InvShiftRows picks each byte from the column to its left. */
        const uint32_t t0 = td[s0 >> 24] ^ rtaes_ror(td[(s3 >> 16) & 0xFFu], 8) ^
                            rtaes_ror(td[(s2 >> 8) & 0xFFu], 16) ^ rtaes_ror(td[s1 & 0xFFu], 24) ^ rk[4u * round];
        const uint32_t t1 = td[s1 >> 24] ^ rtaes_ror(td[(s0 >> 16) & 0xFFu], 8) ^
                            rtaes_ror(td[(s3 >> 8) & 0xFFu], 16) ^ rtaes_ror(td[s2 & 0xFFu], 24) ^
                            rk[4u * round + 1u];
        const uint32_t t2 = td[s2 >> 24] ^ rtaes_ror(td[(s1 >> 16) & 0xFFu], 8) ^
                            rtaes_ror(td[(s0 >> 8) & 0xFFu], 16) ^ rtaes_ror(td[s3 & 0xFFu], 24) ^
                            rk[4u * round + 2u];
        const uint32_t t3 = td[s3 >> 24] ^ rtaes_ror(td[(s2 >> 16) & 0xFFu], 8) ^
                            rtaes_ror(td[(s1 >> 8) & 0xFFu], 16) ^ rtaes_ror(td[s0 & 0xFFu], 24) ^
                            rk[4u * round + 3u];
        s0 = t0;
        s1 = t1;
        s2 = t2;
        s3 = t3;
    }
    /* The last round has no InvMixColumns. */
    rtaes_store(out, rtaes_final(aes, s0, s3, s2, s1) ^ rk[40]);
    rtaes_store(out + 4, rtaes_final(aes, s1, s0, s3, s2) ^ rk[41]);
    rtaes_store(out + 8, rtaes_final(aes, s2, s1, s0, s3) ^ rk[42]);
    rtaes_store(out + 12, rtaes_final(aes, s3, s2, s1, s0) ^ rk[43]);
}

void rtaes_cbc_decrypt(const struct rtaes* aes, const uint8_t iv[16], const uint8_t* in, uint8_t* out,
                       uint32_t length) {
    const uint8_t* previous = iv;
    uint32_t at;
    for (at = 0; at + 16u <= length; at += 16u) {
        unsigned i;
        rtaes_decrypt_block(aes, in + at, out + at);
        for (i = 0; i < 16u; ++i) out[at + i] ^= previous[i];
        previous = in + at;
    }
}

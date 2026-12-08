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
static void rtaes_sbox(uint8_t sbox[256]) {
    uint8_t p = 1;
    uint8_t q = 1;
    do {
        p = (uint8_t)(p ^ rtaes_xtime(p));  /* times 3 */
        q ^= (uint8_t)(q << 1);              /* divided by 3 */
        q ^= (uint8_t)(q << 2);
        q ^= (uint8_t)(q << 4);
        if (q & 0x80u) q ^= 0x09u;
        sbox[p] = (uint8_t)(q ^ rtaes_rotl8(q, 1) ^ rtaes_rotl8(q, 2) ^ rtaes_rotl8(q, 3) ^
                            rtaes_rotl8(q, 4) ^ 0x63u);
    } while (p != 1);
    sbox[0] = 0x63u;  /* 0 has no inverse: the affine map of 0 */
}

static void rtaes_sboxes(struct rtaes* aes) {
    unsigned i;
    rtaes_sbox(aes->sbox);
    for (i = 0; i < 256u; ++i) aes->isbox[aes->sbox[i]] = (uint8_t)i;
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
    /* The key expansion (FIPS-197 5.2); rtaes_cmac_setup has its own. */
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

/* SubBytes then MixColumns of a column with `s` in its first row and
 * zeros below: the multipliers 02, 01, 01, 03 (FIPS-197 5.1.3). */
static uint32_t rtaes_mix_one(uint8_t s) {
    const uint8_t twice = rtaes_xtime(s);
    return ((uint32_t)twice << 24) | ((uint32_t)s << 16) | ((uint32_t)s << 8) | (uint8_t)(twice ^ s);
}

/* RFC 4493 2.3: doubling in GF(2^128), Rb = 0x87. */
static void rtaes_double(const uint8_t in[16], uint8_t out[16]) {
    const uint8_t carry = (uint8_t)((in[0] & 0x80u) ? 0x87u : 0u);
    unsigned i;
    for (i = 0; i < 15u; ++i) out[i] = (uint8_t)((in[i] << 1) | (in[i + 1u] >> 7));
    out[15] = (uint8_t)((in[15] << 1) ^ carry);
}

/* One block in place (FIPS-197 5.1), with the table of the context. A
 * column of each round is te[] of its four bytes, rotated into their rows,
 * as ShiftRows takes each row's byte from the column to its right. The
 * last round has no MixColumns: it needs the S-box alone, and te[x] holds
 * S(x) in its middle two bytes, so it keeps one byte of each rotated word,
 * the byte one row down from where it belongs, and rotates them up
 * together. One loop for every round keeps the in-game blob small. */
static void rtaes_encrypt_block(const struct rtaes_cmac* m, uint8_t block[16]) {
    const uint32_t* te = m->te;
    const uint32_t* rk = m->rk;
    uint32_t s[4];
    uint32_t t[4];
    unsigned round;
    unsigned c;
    for (c = 0; c < 4u; ++c) s[c] = rtaes_load(block + 4u * c) ^ rk[c];
    for (round = 1; round <= 10u; ++round) {
        rk += 4;
        for (c = 0; c < 4u; ++c) {
            const uint32_t w0 = te[s[c] >> 24];
            const uint32_t w1 = rtaes_ror(te[(s[(c + 1u) & 3u] >> 16) & 0xFFu], 8);
            const uint32_t w2 = rtaes_ror(te[(s[(c + 2u) & 3u] >> 8) & 0xFFu], 16);
            const uint32_t w3 = rtaes_ror(te[s[(c + 3u) & 3u] & 0xFFu], 24);
            t[c] = round < 10u ? w0 ^ w1 ^ w2 ^ w3
                               : rtaes_ror((w0 & 0x00FF0000u) | (w1 & 0x0000FF00u) | (w2 & 0x000000FFu) |
                                               (w3 & 0xFF000000u),
                                           24);
            t[c] ^= rk[c];
        }
        for (c = 0; c < 4u; ++c) s[c] = t[c];
    }
    for (c = 0; c < 4u; ++c) rtaes_store(block + 4u * c, s[c]);
}

void rtaes_cmac_setup(struct rtaes_cmac* m, const uint8_t key[16]) {
    uint8_t sbox[256];
    uint32_t rcon = 0x01000000u;
    unsigned i;
    rtaes_sbox(sbox);
    for (i = 0; i < 256u; ++i) m->te[i] = rtaes_mix_one(sbox[i]);
    /* The key expansion (FIPS-197 5.2), the encryption order. */
    for (i = 0; i < 4u; ++i) m->rk[i] = rtaes_load(key + 4u * i);
    for (i = 4; i < 44u; ++i) {
        uint32_t t = m->rk[i - 1u];
        if (i % 4u == 0) {
            t = (t << 8) | (t >> 24);
            t = ((uint32_t)sbox[t >> 24] << 24) | ((uint32_t)sbox[(t >> 16) & 0xFFu] << 16) |
                ((uint32_t)sbox[(t >> 8) & 0xFFu] << 8) | sbox[t & 0xFFu];
            t ^= rcon;
            rcon = (uint32_t)rtaes_xtime((uint8_t)(rcon >> 24)) << 24;
        }
        m->rk[i] = m->rk[i - 4u] ^ t;
    }
    /* L = AES(K, 0), K1 = 2L, K2 = 2K1. */
    for (i = 0; i < 16u; ++i) m->x[i] = 0;
    rtaes_encrypt_block(m, m->x);
    rtaes_double(m->x, m->k1);
    rtaes_double(m->k1, m->k2);
    rtaes_cmac_start(m);
}

/* Not inlined: each caller's copy would cost the in-game blob more than
 * the call. */
__attribute__((noinline)) void rtaes_cmac_start(struct rtaes_cmac* m) {
    unsigned i;
    for (i = 0; i < 16u; ++i) m->x[i] = 0;
    m->used = 0;
}

/* X = AES(K, X ^ block) (RFC 4493 2.4 step 6). */
static void rtaes_cmac_chain(struct rtaes_cmac* m, const uint8_t* block) {
    unsigned i;
    for (i = 0; i < 16u; ++i) m->x[i] ^= block[i];
    rtaes_encrypt_block(m, m->x);
}

void rtaes_cmac_update(struct rtaes_cmac* m, const uint8_t* data, uint32_t length) {
    while (length != 0) {
        /* A full block is chained in only once more input follows it: the
         * message's last block is mixed with a subkey first. */
        if (m->used == 16u) {
            rtaes_cmac_chain(m, m->block);
            m->used = 0;
        }
        m->block[m->used++] = *data++;
        --length;
    }
}

void rtaes_cmac_finish(struct rtaes_cmac* m, uint8_t mac[16]) {
    /* RFC 4493 2.4: a complete last block takes K1; a short one (or none)
     * is padded with 0x80 and zeros and takes K2. The context then needs
     * rtaes_cmac_start before its next message. */
    const uint8_t* subkey = m->used == 16u ? m->k1 : m->k2;
    unsigned i;
    for (i = 0; i < 16u; ++i) {
        const uint8_t b = i < m->used ? m->block[i] : (uint8_t)(i == m->used ? 0x80u : 0u);
        m->x[i] ^= (uint8_t)(b ^ subkey[i]);
    }
    rtaes_encrypt_block(m, m->x);
    for (i = 0; i < 16u; ++i) mac[i] = m->x[i];
}

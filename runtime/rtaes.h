/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_RTAES_H
#define RIFTWII_RTAES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* AES-128 decryption for the in-game runtime, from FIPS-197: an ISO or
 * WBFS game streamed from a network share (docs/NETSHARES.md) arrives
 * encrypted, as on the disc, and the runtime decrypts each 0x8000-byte
 * cluster's data with the partition's title key. The tables are worked
 * out at setup into the caller's workspace rather than kept as constants,
 * so the blob stays position independent and costs the game no memory
 * unless such a game runs. No heap, no libc. */

struct rtaes {
    uint32_t td[256];   /* InvMixColumns of InvSubBytes, one column: rotated for the other three */
    uint8_t sbox[256];
    uint8_t isbox[256];
    uint32_t rk[44];    /* the decryption round keys (the equivalent inverse cipher's order) */
};

#define RTAES_WORKSPACE_BYTES ((uint32_t)sizeof(struct rtaes))

/* Builds the tables and the round keys for `key`. */
void rtaes_setup(struct rtaes* aes, const uint8_t key[16]);

/* CBC over whole 16-byte blocks: `length` is a multiple of 16, and `in`
 * and `out` do not overlap. */
void rtaes_cbc_decrypt(const struct rtaes* aes, const uint8_t iv[16], const uint8_t* in, uint8_t* out,
                       uint32_t length);

#ifdef __cplusplus
}
#endif

#endif

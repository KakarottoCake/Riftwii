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

/* AES-CMAC (RFC 4493) for SMB 3.0 signing (MS-SMB2 3.1.4.1, #715): the
 * runtime signs the READs it sends to a share that requires signing and
 * checks the signature of each reply. The loader builds the whole context
 * with rtaes_cmac_setup (tables, round keys, subkeys) in MEM2 data, only
 * for such a share; the runtime runs the block cipher and the CMAC. */
struct rtaes_cmac {
    uint32_t te[256];   /* SubBytes then MixColumns, one column: rotated for the other three */
    uint32_t rk[44];    /* the encryption round keys */
    uint8_t k1[16];     /* RFC 4493 2.3's subkeys */
    uint8_t k2[16];
    uint8_t x[16];      /* the chaining value */
    uint8_t block[16];  /* the input's latest block, held back: only finish knows it is the last */
    uint32_t used;      /* bytes in block */
};

#define RTAES_CMAC_BYTES ((uint32_t)sizeof(struct rtaes_cmac))

/* Builds the context for `key` and starts a message. */
void rtaes_cmac_setup(struct rtaes_cmac* m, const uint8_t key[16]);
/* Starts a new message with the same key. */
void rtaes_cmac_start(struct rtaes_cmac* m);
void rtaes_cmac_update(struct rtaes_cmac* m, const uint8_t* data, uint32_t length);
/* The message's MAC. Call rtaes_cmac_start before the next message. */
void rtaes_cmac_finish(struct rtaes_cmac* m, uint8_t mac[16]);

#ifdef __cplusplus
}
#endif

#endif

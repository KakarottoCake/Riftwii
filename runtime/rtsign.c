/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * SMB 3.0 signing of the runtime's READs and their replies (rtsign.h).
 * Written for RiftWii from MS-SMB2 3.1.4.1 (signing a message), 3.2.4.1.1
 * and 3.2.5.1.3 (the client's side), with AES-CMAC (RFC 4493) from
 * rtaes.c.
 */
#include "rtsign.h"

#include "rtaes.h"

#define RTSIGN_HEADER 64u           /* SMB2's header */
#define RTSIGN_FLAGS 16u            /* its Flags field */
#define RTSIGN_SIGNATURE 48u        /* its signature's 16 bytes */
#define RTSIGN_CMD_READ 0x0008u
#define RTSIGN_FLAG_RESPONSE 0x00000001u
#define RTSIGN_FLAG_ASYNC 0x00000002u
#define RTSIGN_FLAG_SIGNED 0x00000008u
#define RTSIGN_STATUS_PENDING 0x00000103u

static uint32_t rtsign_le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The reply's header is all in (`have` bytes in c->head after the
 * marker): every final reply, whatever its status, must be signed, and
 * its CMAC starts here (MS-SMB2 3.2.5.1.3). Only an interim reply,
 * STATUS_PENDING with the async flag (3.3.4.2, the one rtnet skips), is
 * never signed and is let through unchecked; a synchronous STATUS_PENDING
 * is a final reply like any other. An unsigned error reply is refused as
 * a bad signature, which breaks the connection, rather than trusted for
 * its status. A signed error reply is checked as its last byte comes in,
 * and rtnet gives its status out only after that (rtnet.c). */
static int rtsign_header(struct rtnet_conn* c, uint32_t have) {
    uint8_t* h = c->head + 4;
    uint32_t flags;
    uint32_t i;
    /* Not an SMB2 READ reply, or not the one to the READ outstanding (its
     * MessageId): left alone, so rtnet refuses it for its format or its
     * ID (rtnet_smb2_header's checks), which it could not do once a short
     * error reply's status had been given out here, at its last byte,
     * before rtnet looks at the header. */
    if (have < RTSIGN_HEADER || h[0] != 0xFE || h[1] != 'S' || h[2] != 'M' || h[3] != 'B') return 0;
    flags = rtsign_le32(h + RTSIGN_FLAGS);
    if ((rtsign_le32(h + 4) & 0xFFFFu) != RTSIGN_HEADER || (rtsign_le32(h + 12) & 0xFFFFu) != RTSIGN_CMD_READ ||
        (flags & RTSIGN_FLAG_RESPONSE) == 0 || rtsign_le32(h + 24) != (uint32_t)c->expect_id ||
        rtsign_le32(h + 28) != (uint32_t)(c->expect_id >> 32)) {
        return 0;
    }
    if (rtsign_le32(h + 8) == RTSIGN_STATUS_PENDING && (flags & RTSIGN_FLAG_ASYNC) != 0) return 0;
    if ((flags & RTSIGN_FLAG_SIGNED) == 0) return RTNET_ERR_SIGNATURE;
    /* Held until the signature checks: the bytes after the header land
     * over it in rtnet's buffer. */
    c->error_status = rtsign_le32(h + 8);
    for (i = 0; i < 16u; ++i) {
        ((uint8_t*)c->signature)[i] = h[RTSIGN_SIGNATURE + i];
        h[RTSIGN_SIGNATURE + i] = 0;
    }
    rtaes_cmac_start(c->sign);
    rtaes_cmac_update(c->sign, h, have);
    c->signed_reply = 1;
    return 0;
}

int rtsign_hook(struct rtnet_conn* c, uint32_t what, uintptr_t where, uint32_t n) {
    uint32_t mac[4];
    uint32_t difference = 0;
    uint32_t i;
    if (what == RTNET_SIGN_REQUEST) {
        /* MS-SMB2 3.2.4.1.1: the flag first, as the signature covers it,
         * then the CMAC of the message with the signature field zero (the
         * request was built from zeros). A new request ends whatever reply
         * the last one left half read. */
        uint8_t* h = (uint8_t*)where;
        h[RTSIGN_FLAGS] = (uint8_t)RTSIGN_FLAG_SIGNED;  /* Flags, little-endian: the rest are zero */
        rtaes_cmac_start(c->sign);
        rtaes_cmac_update(c->sign, h, n);
        rtaes_cmac_finish(c->sign, h + RTSIGN_SIGNATURE);
        c->signed_reply = 0;
        return 0;
    }
    if (c->state == RTNET_ST_HEAD) {
        int refused;
        /* A new message: an interim reply's real one, too. */
        c->signed_reply = 0;
        if (c->head_have + n != c->head_want) return 0;
        refused = rtsign_header(c, c->head_want);
        if (refused != 0) return refused;
    } else if (c->state == RTNET_ST_SKIP || c->state == RTNET_ST_DATA || c->state == RTNET_ST_TAIL) {
        if (c->signed_reply) rtaes_cmac_update(c->sign, (const uint8_t*)where, n);
    }
    if (!c->signed_reply || c->message_done + n != c->message_len) return 0;
    /* The reply's last byte: its CMAC must be the signature it came with.
     * Every byte is compared, so the time says nothing of where a forged
     * signature first differs. */
    c->signed_reply = 0;
    rtaes_cmac_finish(c->sign, (uint8_t*)mac);
    for (i = 0; i < 4u; ++i) difference |= mac[i] ^ c->signature[i];
    if (difference != 0) return RTNET_ERR_SIGNATURE;
    /* A signed error reply: its status is the server's, given out only
     * now, whether it was all in the header or rtnet took the rest. */
    if (c->error_status != 0) {
        c->status = c->error_status;
        return RTNET_ERR_STATUS;
    }
    return 0;
}

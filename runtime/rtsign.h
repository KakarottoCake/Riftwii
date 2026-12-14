/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_RTSIGN_H
#define RIFTWII_RTSIGN_H

#include <stdint.h>

#include "rtnet.h"

#ifdef __cplusplus
extern "C" {
#endif

/* SMB 3.0 signing for the runtime's READs (#715), as rtnet_conn's
 * sign_hook: with RTNET_SIGN_REQUEST it signs the READ request whose SMB2
 * header is at `where` (`n` bytes); with RTNET_SIGN_RECEIVED it takes the
 * `n` bytes of a reply that just landed at `where`, before rtnet counts
 * them, and returns 0, RTNET_ERR_SIGNATURE, or RTNET_ERR_STATUS with
 * `status` set for a signed error reply whose signature checked. A reply's CMAC starts when
 * its header is complete (the signature field zeroed), takes every byte
 * after it, and is checked as its last byte comes in. Interim replies
 * (STATUS_PENDING with the async flag) are never signed and stay out of
 * it; any other
 * reply without SMB2_FLAGS_SIGNED, an error one included, is refused, and
 * a signed error reply is checked like any other, all of it, before its
 * status is given out (MS-SMB2 3.1.4.1, 3.2.5.1.3). The data of a READ reply lands in the game's buffer as it
 * comes, before its last byte and so before the check: a reply that fails
 * it fails the READ and breaks the connection, so the game never gets a
 * success for those bytes.
 *
 * On the Wii this is its own blob (runtime/sign, riftwii_sign.bin), which
 * the loader copies into the runtime's data area in MEM2 beside the CMAC
 * context, so the MEM1 runtime carries only the two calls. Position
 * independent, no heap, no constant tables. */
int rtsign_hook(struct rtnet_conn* c, uint32_t what, uintptr_t where, uint32_t n);

/* The blob's header (runtime/sign/sign_entry.S). */
#define RTSIGN_MAGIC 0x52575347u  /* "RWSG" */
#define RTSIGN_VERSION 1u
struct rtsign_header {
    uint32_t magic;
    uint32_t version;
    uint32_t size;         /* the blob's bytes, a multiple of 32 */
    uint32_t hook_offset;  /* rtsign_hook, from the blob's start */
};

#ifdef __cplusplus
}
#endif

#endif

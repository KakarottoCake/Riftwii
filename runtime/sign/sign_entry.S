/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The SMB signing blob's header (runtime/rtsign.h): the loader checks it,
 * copies the blob into the runtime's data area in MEM2 and points
 * rtnet_conn's sign_hook at rtsign_hook. */
    .section .text.sign_entry, "ax", @progbits
    .globl _sign_blob_start
_sign_blob_start:
    .long 0x52575347, 1, _sign_blob_end - _sign_blob_start, rtsign_hook - _sign_blob_start

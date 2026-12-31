// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef RIFTWII_NETSHARE_VENDOR_H
#define RIFTWII_NETSHARE_VENDOR_H

#include <stdint.h>
#include "compat/endian.h"

// Windows domain challenges and UTF-16 paths need more than upstream's
// tiny-machine default. A vendor change makes this size configurable.
#define USMB2_SIZE 4096

#define USMB2_FEATURE_OPENDIR
#define USMB2_FEATURE_STAT
#define USMB2_FEATURE_CLOSE
#define USMB2_FEATURE_UNICODE
#define USMB2_FEATURE_NTLM
#define UNFS4_FEATURE_OPENDIR
#define UNFS4_FEATURE_STAT

#ifdef __cplusplus
extern "C" {
#endif

#include "usmb2.h"
#include "unfs4.h"

int rift_share_read(int fd, void* buffer, unsigned int length);
int rift_share_write(int fd, const void* buffer, unsigned int length);
int rift_share_close(int fd);
// `length` random bytes from the connection's transport.
void rift_share_random(int fd, void* buffer, unsigned int length);

// Clears memory that held a password or a key. Written through a volatile
// pointer: the compiler drops a memset of memory that is freed next.
static inline void rift_wipe(void* data, unsigned int length) {
    volatile uint8_t* bytes = (volatile uint8_t*)data;
    while (length-- != 0) *bytes++ = 0;
}

// `max_read` gets the server's MaxReadSize from its NEGOTIATE reply.
struct usmb2_context* rift_smb_context(int fd, const char* user, const char* password, uint32_t* max_read);
int rift_smb_tree(struct usmb2_context* smb, const char* unc);
// A single page of FileDirectoryInformation, decoded by RiftWii rather
// than upstream's small, in-place ASCII/UTF-16 directory buffer.
int rift_smb_directory(struct usmb2_context* smb, uint8_t* handle, uint8_t* data, int capacity);
struct unfs4_context* rift_nfs_context(int fd);

#ifdef __cplusplus
}
#endif
#endif

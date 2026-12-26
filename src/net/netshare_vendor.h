// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef RIFTWII_NETSHARE_VENDOR_H
#define RIFTWII_NETSHARE_VENDOR_H

#include <stdint.h>
#include "compat/endian.h"

// Windows domain challenges and UTF-16 paths need more than upstream's
// tiny-machine default. The sole vendor change makes this size configurable.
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
// `length` unpredictable bytes for the login's key exchange; 0 on success.
int rift_share_random(int fd, uint8_t* out, unsigned int length);
// The NTLM session key of the login in progress ([MS-NLMP] 3.1.5.1.2's
// ExportedSessionKey), from which the SMB signing key comes (#715).
void rift_share_session_key(int fd, const uint8_t key[16]);
// The NTLMSSP flags this login actually offered in NEGOTIATE: the client
// flags, less KEY_EXCH when signing is optional and there is no random
// source. What the CHALLENGE agrees to is cut to this, not to all of them.
uint32_t rift_share_offered_flags(int fd);

// The NTLMSSP flags ([MS-NLMP] 2.2.2.5) RiftWii offers in NEGOTIATE and
// sends, cut to what the CHALLENGE agreed, in AUTHENTICATE: upstream's
// UNICODE, OEM, REQUEST_TARGET, SEAL, NTLM, EXTENDED_SESSIONSECURITY and
// 128, plus SIGN, ALWAYS_SIGN and KEY_EXCH for SMB signing.
#define RIFT_NTLM_CLIENT_FLAGS 0x60088237u
#define RIFT_NTLM_KEY_EXCH 0x40000000u

// `max_read` gets the server's MaxReadSize from its NEGOTIATE reply.
struct usmb2_context* rift_smb_context(int fd, const char* user, const char* password, uint32_t* max_read);
int rift_smb_tree(struct usmb2_context* smb, const char* unc);
// A single page of FileDirectoryInformation, decoded by RiftWii rather
// than upstream's small, in-place ASCII/UTF-16 directory buffer.
int rift_smb_directory(struct usmb2_context* smb, uint8_t* handle, uint8_t* data, int capacity);
struct unfs4_context* rift_nfs_context(int fd);
int rift_nfs_fstat(struct unfs4_context* nfs, uint8_t* fh, struct unfs4_attr* attributes);

#ifdef __cplusplus
}
#endif
#endif

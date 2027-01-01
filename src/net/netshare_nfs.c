// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 Ronnie Sahlberg
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netshare_compat.h"

#include "../../vendor-unfs4/unfs4.c"

struct unfs4_context* rift_nfs_context(int fd) {
    struct unfs4_context* nfs = calloc(1, sizeof(*nfs));
    if (nfs == NULL) return NULL;
    nfs->fd = fd;
    // AUTH_SYS's anonymous account. Servers must grant it read access.
    nfs->uid = 65534;
    nfs->gid = 65534;
    return nfs;
}

// GETATTR on an opened file's handle (the XDR opaque unfs4_open returned),
// for the file that handle names rather than whatever the path says now.
int rift_nfs_fstat(struct unfs4_context* nfs, uint8_t* fh, struct unfs4_attr* attributes) {
    return unfs4_getattr(nfs, put_fh(nfs, unfs4_cmd_hdr(nfs), fh), attributes);
}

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

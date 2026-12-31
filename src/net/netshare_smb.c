// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 Ronnie Sahlberg
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netshare_compat.h"

#include "../../vendor-usmb2/usmb2.c"

struct usmb2_context* rift_smb_context(int fd, const char* user, const char* password, uint32_t* max_read) {
    struct usmb2_context* smb = calloc(1, sizeof(*smb));
    if (smb == NULL) return NULL;
    smb->fd = fd;
    // The public parser and Client validate these lengths before entry.
    strcpy(smb->username, user);
    strcpy(smb->password, password);
    if (usmb2_negotiateprotocol(smb)) {
        memset(smb, 0, sizeof(*smb));
        free(smb);
        return NULL;
    }
    // usmb2 reads a reply's command body to the start of buf (its first 64
    // bytes here). In the NEGOTIATE reply ([MS-SMB2] 2.2.4) Capabilities is
    // at 24, MaxTransactSize at 28 and MaxReadSize, the little-endian word
    // wanted, at 32. A server refuses a READ bigger than it (older Samba and
    // many NAS boxes offer less than 64 KiB).
    *max_read = le32toh(*(const uint32_t*)&smb->buf[32]);
    if (usmb2_sessionsetup(smb)) {
        memset(smb, 0, sizeof(*smb));
        free(smb);
        return NULL;
    }
    return smb;
}

int rift_smb_tree(struct usmb2_context* smb, const char* unc) {
    int result = usmb2_treeconnect(smb, unc);
    // Upstream stores the wire word directly but encodes it as host order
    // in later requests. Convert once for the Wii's big-endian processor.
    smb->tree_id = le32toh(smb->tree_id);
    return result;
}

int rift_smb_directory(struct usmb2_context* smb, uint8_t* handle, uint8_t* data, int capacity) {
    uint8_t* command = usmb2_cmd_hdr(smb);
    uint32_t status;
    command[0] = 0x21;
    command[2] = 1;
    memcpy(command + 8, handle, 16);
    command[24] = 0x60;
    command[26] = 2;
    *(uint32_t*)(command + 28) = htole32(capacity);
    command[32] = '*';
    status = usmb2_build_request(smb, CMD_QUERYDIR, 40, 8, NULL, 0, data, capacity);
    if (status == 0x80000006) return 0;  // STATUS_NO_MORE_FILES
    if (status != 0) return -1;
    return le32toh(*(uint32_t*)(smb->buf + 4));
}

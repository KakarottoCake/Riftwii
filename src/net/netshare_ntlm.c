// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 Ronnie Sahlberg
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netshare_compat.h"

// The hooks of RiftWii's changes to ntlm.c (vendor-usmb2/README.riftwii.md).
#define USMB2_CLIENT_CHALLENGE(smb, out) rift_share_random((smb)->fd, out, 8)
#define USMB2_WIPE(data, length) rift_wipe(data, length)
#define ntlm_generate_auth rift_ntlm_unchecked
#include "../../vendor-usmb2/ntlm.c"
#undef ntlm_generate_auth

static uint16_t little16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t little32(const uint8_t* p) {
    return (uint32_t)little16(p) | ((uint32_t)little16(p + 2) << 16);
}

int ntlm_generate_auth(struct usmb2_context* smb, char* user, char* password) {
    const uint8_t* input;
    uint32_t offset, domain_at, info_at, input_length;
    uint32_t domain_length, info_length, used, position;
    uint32_t output_length;

    // usmb2 shifts the SESSION_SETUP body to buffer offset 0. The checked
    // frame reader has already required a complete security buffer here.
    offset = little16(smb->buf + 4);
    input_length = little16(smb->buf + 6);
    if (offset < 72 || offset % 4 || offset > USMB2_SIZE + 64 - 48) goto bad;
    offset -= 64;
    if (input_length < 48 || input_length > USMB2_SIZE - offset) goto bad;
    input = smb->buf + offset;
    if (memcmp(input, "NTLMSSP\0", 8) != 0 || little32(input + 8) != 2) goto bad;
    domain_length = little16(input + 12);
    domain_at = little32(input + 16);
    info_length = little16(input + 40);
    info_at = little32(input + 44);
    if (domain_length % 2 || domain_at > input_length || domain_length > input_length - domain_at ||
        info_at % 2 || info_at > input_length || info_length > input_length - info_at) goto bad;

    used = 0;
    while (used + 4 <= info_length) {
        const uint8_t* pair = input + info_at + used;
        if (little16(pair) == 0) break;
        position = little16(pair + 2);
        if (position % 2 || position > info_length - used - 4) goto bad;
        used += 4 + position;
    }
    if (used + 4 > info_length) goto bad;
    // Header, domain, ASCII-to-UTF16 user, NT response, appended target
    // name and terminator. Upstream rounds the request to eight bytes.
    output_length = 92 + 72 + domain_length + 2 * strlen(user) + 44 + used + 14 + domain_length + 8;
    if (output_length > USMB2_SIZE - 7) goto bad;
    return rift_ntlm_unchecked(smb, user, password);

bad:
    // Upstream does not propagate a negative auth length safely. Close
    // the exchange and return a harmless, empty auth message instead.
    rift_share_close(smb->fd);
    return 0;
}

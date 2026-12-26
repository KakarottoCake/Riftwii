// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 Ronnie Sahlberg
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netshare_compat.h"

#define ntlm_generate_auth rift_ntlm_unchecked
#include "../../vendor-usmb2/ntlm.c"
#undef ntlm_generate_auth

// NTLMSSP flags ([MS-NLMP] 2.2.2.5) this file reads from the CHALLENGE.
#define RIFT_NTLM_SIGN 0x00000010u
#define RIFT_NTLM_SEAL 0x00000020u

void rift_ntlm_ntowfv2(const char* user, const char* password, const uint8_t* domain,
                       int domain_length, uint8_t out[16]) {
    struct MD5Context context;
    uint8_t ntowfv1[16];
    const uint8_t zero = 0;
    // [MS-NLMP] 3.3.2: NTOWFv1 is MD4 of the UTF-16LE password (ASCII
    // only here: the settings allow printable ASCII), NTOWFv2 an HMAC-MD5
    // with it over the upper case user name and the domain, both UTF-16LE.
    md4Init(&context);
    while (*password) {
        md5Update(&context, (uint8_t*)password++, 1);
        md5Update(&context, (uint8_t*)&zero, 1);
    }
    md5Finalize(&context);
    memcpy(ntowfv1, context.input, 16);
    hmac_md5(&context, (unsigned char*)user, NULL, 0, (unsigned char*)domain, domain_length,
             ntowfv1, 16, out);
    memset(ntowfv1, 0, sizeof(ntowfv1));
    memset(&context, 0, sizeof(context));
}

void rift_ntlm_session_base_key(const uint8_t ntowfv2[16], const uint8_t nt_proof[16], uint8_t out[16]) {
    struct MD5Context context;
    // [MS-NLMP] 3.3.2: SessionBaseKey = HMAC_MD5(NTOWFv2, NTProofStr).
    hmac_md5(&context, NULL, (unsigned char*)nt_proof, 16, NULL, 0, (unsigned char*)ntowfv2, 16, out);
    memset(&context, 0, sizeof(context));
}

void rift_ntlm_rc4(const uint8_t* key, int key_length, uint8_t* data, int length) {
    uint8_t state[256];
    uint8_t swap;
    int i, j, n;
    // RC4 is only here because [MS-NLMP] 3.1.5.1.2 hides the random
    // session key with it; nothing else in RiftWii should use it.
    for (i = 0; i < 256; ++i) state[i] = (uint8_t)i;
    for (i = 0, j = 0; i < 256; ++i) {
        j = (j + state[i] + key[i % key_length]) & 255;
        swap = state[i];
        state[i] = state[j];
        state[j] = swap;
    }
    for (n = 0, i = 0, j = 0; n < length; ++n) {
        i = (i + 1) & 255;
        j = (j + state[i]) & 255;
        swap = state[i];
        state[i] = state[j];
        state[j] = swap;
        data[n] ^= state[(state[i] + state[j]) & 255];
    }
    memset(state, 0, sizeof(state));
}

// Whether an exported (random) session key goes in the AUTHENTICATE message
// ([MS-NLMP] 3.1.5.1.2): KEY_EXCH together with SIGN or SEAL. One answer
// for both the size check and the append, so they cannot drift apart.
static int exchanges_key(uint32_t flags) {
    return (flags & RIFT_NTLM_KEY_EXCH) != 0 && (flags & (RIFT_NTLM_SIGN | RIFT_NTLM_SEAL)) != 0;
}

static uint16_t little16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t little32(const uint8_t* p) {
    return (uint32_t)little16(p) | ((uint32_t)little16(p + 2) << 16);
}

// Upstream builds the AUTHENTICATE message ([MS-NLMP] 2.2.1.3) but keeps
// no session key and sends no negotiated flags (its flag word lands in
// the session key field's offset). SMB signing needs the key (#715), so
// this works it out from what upstream left in the message, and, when
// the server asked for key exchange, replaces it with a random key that
// goes to the server RC4-encrypted ([MS-NLMP] 3.1.5.1.2). `length` is the
// message's length so far; the result is its final length.
static int finish_auth(struct usmb2_context* smb, const char* user, const char* password,
                       uint32_t challenge_flags, int length) {
    uint8_t* message = smb->buf + 4 + 64 + 24;
    const uint32_t domain_length = little16(message + 28);
    const uint32_t domain_at = little32(message + 32);
    const uint32_t proof_at = little32(message + 24);
    uint8_t ntowfv2[16], session_key[16], exported[16];
    // challenge_flags is already cut to what this login offered.
    uint32_t flags = challenge_flags;

    if (length <= 0 || smb->fd < 0) return length;
    // The domain where the message says it is (upstream always puts it at
    // 72, its fixed payload start); the NT response's first 16 bytes are
    // NTProofStr. Both lie inside the length checked by the caller.
    rift_ntlm_ntowfv2(user, password, message + domain_at, (int)domain_length, ntowfv2);
    rift_ntlm_session_base_key(ntowfv2, message + proof_at, session_key);
    memset(ntowfv2, 0, sizeof(ntowfv2));

    // EncryptedRandomSessionKeyFields at 52: empty unless exchanged.
    memset(message + 52, 0, 8);
    // [MS-NLMP] 3.1.5.1.2: a random key is exchanged only when KEY_EXCH
    // comes with SIGN or SEAL; with KEY_EXCH alone the field stays empty
    // and the exported key is the key exchange key itself.
    if (exchanges_key(flags)) {
        // With NTLMv2 the key-exchange key is the session base key.
        if (rift_share_random(smb->fd, exported, sizeof(exported)) != 0) {
            memset(session_key, 0, sizeof(session_key));
            rift_share_close(smb->fd);
            return 0;
        }
        memcpy(message + length, exported, 16);
        rift_ntlm_rc4(session_key, 16, message + length, 16);
        *(uint16_t*)(message + 52) = htole16(16);
        *(uint16_t*)(message + 54) = htole16(16);
        *(uint32_t*)(message + 56) = htole32((uint32_t)length);
        length += 16;
        memcpy(session_key, exported, 16);
        memset(exported, 0, sizeof(exported));
    }
    // NegotiateFlags: what both sides offered ([MS-NLMP] 3.1.5.1.2).
    *(uint32_t*)(message + 60) = htole32(flags);
    rift_share_session_key(smb->fd, session_key);
    memset(session_key, 0, sizeof(session_key));
    return length;
}

int ntlm_generate_auth(struct usmb2_context* smb, char* user, char* password) {
    const uint8_t* input;
    uint32_t offset, domain_at, info_at, input_length;
    uint32_t domain_length, info_length, used, position;
    uint32_t output_length, challenge_flags;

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
    // name and terminator, then the 16-byte encrypted session key added
    // below when the key is exchanged. Upstream rounds the request to
    // eight bytes.
    challenge_flags = little32(input + 20) & rift_share_offered_flags(smb->fd);
    output_length = 92 + 72 + domain_length + 2 * strlen(user) + 44 + used + 14 + domain_length + 8 +
                    (exchanges_key(challenge_flags) ? 16 : 0);
    if (output_length > USMB2_SIZE - 7) goto bad;
    return finish_auth(smb, user, password, challenge_flags, rift_ntlm_unchecked(smb, user, password));

bad:
    // Upstream does not propagate a negative auth length safely. Close
    // the exchange and return a harmless, empty auth message instead.
    rift_share_close(smb->fd);
    return 0;
}

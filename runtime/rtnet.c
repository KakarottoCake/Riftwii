/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * READ requests to a network share and their replies (rtnet.h). Written
 * for RiftWii from the protocols' public specifications: MS-SMB2 for the
 * SMB2 header (2.2.1.2), READ request (2.2.19) and response (2.2.20), and
 * RFC 5531 (ONC RPC), RFC 4506 (XDR) and RFC 7530 (NFSv4.0) for the
 * COMPOUND of PUTFH and READ.
 */
#include "rtnet.h"

enum {
    RTNET_ST_IDLE = 0,
    RTNET_ST_MARK,  /* the 4-byte record marker (NetBIOS length, RPC record mark) */
    RTNET_ST_HEAD,  /* the reply's fixed header, or the whole of a short reply */
    RTNET_ST_SKIP,  /* bytes between the header and the data */
    RTNET_ST_DATA,  /* the data, straight to the caller's buffer */
    RTNET_ST_TAIL,  /* bytes after the data (padding, or the rest of an interim reply) */
    RTNET_ST_DONE,
};

/* SMB2: the header (64) and the READ response's fixed part (16). The
 * data starts right after it on every server seen; DataOffset may place
 * it a little further. */
#define RTNET_SMB2_HEADER 64u
#define RTNET_SMB2_READ_HEAD (RTNET_SMB2_HEADER + 16u)
#define RTNET_SMB2_READ_REQUEST (RTNET_SMB2_HEADER + 49u)
#define RTNET_SMB2_CMD_READ 0x0008u
#define RTNET_SMB2_FLAG_RESPONSE 0x00000001u
#define RTNET_SMB2_FLAG_ASYNC 0x00000002u
#define RTNET_SMB2_FLAG_SIGNED 0x00000008u
#define RTNET_SMB2_SIGNATURE 48u  /* the signature's 16 bytes in the header */
#define RTNET_SMB2_STATUS_PENDING 0x00000103u
/* Bytes a server may put before the data, or after it. */
#define RTNET_SMB2_SLACK 64u
/* Credits each request asks for: a server that grants fewer than it is
 * asked still grants the one the next request needs. */
#define RTNET_SMB2_CREDITS 8u

/* NFS: the RPC reply header with an empty verifier (6 words), the
 * COMPOUND's status, tag and result count (3), PUTFH's result (2) and
 * READ's op, status, eof and data length (4). */
#define RTNET_NFS_READ_HEAD 60u
#define RTNET_NFS_PROGRAM 100003u
#define RTNET_NFS_VERSION 4u
#define RTNET_NFS_COMPOUND 1u
#define RTNET_NFS_AUTH_SYS 1u
#define RTNET_NFS_OP_PUTFH 22u
#define RTNET_NFS_OP_READ 25u
#define RTNET_RPC_LAST_FRAGMENT 0x80000000u

static void rtnet_put_le16(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void rtnet_put_le32(uint8_t* p, uint32_t v) {
    rtnet_put_le16(p, v);
    rtnet_put_le16(p + 2, v >> 16);
}

static void rtnet_put_le64(uint8_t* p, uint64_t v) {
    rtnet_put_le32(p, (uint32_t)v);
    rtnet_put_le32(p + 4, (uint32_t)(v >> 32));
}

static void rtnet_put_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t rtnet_le16(const uint8_t* p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t rtnet_le32(const uint8_t* p) {
    return rtnet_le16(p) | rtnet_le16(p + 2) << 16;
}

static uint64_t rtnet_le64(const uint8_t* p) {
    return (uint64_t)rtnet_le32(p) | (uint64_t)rtnet_le32(p + 4) << 32;
}

static uint32_t rtnet_be32(const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

static void rtnet_zero(uint8_t* p, uint32_t n) {
    uint32_t i;
    for (i = 0; i < n; ++i) p[i] = 0;
}

/* The bytes XDR pads an opaque of `len` bytes with. */
static uint32_t rtnet_xdr_pad(uint32_t len) {
    return (4u - (len & 3u)) & 3u;
}

static uint32_t rtnet_smb2_request(struct rtnet_conn* c, uint64_t offset, uint32_t count, uint8_t* out) {
    uint8_t* h = out + 4;
    uint8_t* b = h + RTNET_SMB2_HEADER;
    rtnet_zero(out, 4u + RTNET_SMB2_READ_REQUEST);
    /* NetBIOS session message: type 0, then a 24-bit length. */
    out[2] = (uint8_t)(RTNET_SMB2_READ_REQUEST >> 8);
    out[3] = (uint8_t)RTNET_SMB2_READ_REQUEST;
    h[0] = 0xFE;
    h[1] = 'S';
    h[2] = 'M';
    h[3] = 'B';
    rtnet_put_le16(h + 4, RTNET_SMB2_HEADER);  /* StructureSize */
    rtnet_put_le16(h + 6, 1u);                 /* CreditCharge: one 64 KiB */
    rtnet_put_le16(h + 12, RTNET_SMB2_CMD_READ);
    rtnet_put_le16(h + 14, RTNET_SMB2_CREDITS); /* CreditRequest */
    rtnet_put_le64(h + 24, c->message_id);
    rtnet_put_le32(h + 36, c->tree_id);
    rtnet_put_le64(h + 40, c->session_id);
    rtnet_put_le16(b, 49u);                   /* StructureSize */
    b[2] = (uint8_t)RTNET_SMB2_READ_HEAD;      /* Padding: where the data should start */
    rtnet_put_le32(b + 4, count);
    rtnet_put_le64(b + 8, offset);
    {
        uint32_t i;
        for (i = 0; i < 16u; ++i) b[16 + i] = c->file_id[i];
    }
    if (c->sign != 0) {
        /* MS-SMB2 3.2.4.1.1: the flag first, as the signature covers it,
         * then the CMAC of the message with the signature field zero
         * (rtnet_zero left it so). */
        h[16] = RTNET_SMB2_FLAG_SIGNED;  /* Flags, little-endian: the rest are zero */
        rtaes_cmac_start(c->sign);
        rtaes_cmac_update(c->sign, h, RTNET_SMB2_READ_REQUEST);
        rtaes_cmac_finish(c->sign, h + RTNET_SMB2_SIGNATURE);
    }
    c->expect_id = c->message_id;
    c->message_id++;
    return 4u + RTNET_SMB2_READ_REQUEST;
}

static uint32_t rtnet_nfs_request(struct rtnet_conn* c, uint64_t offset, uint32_t count, uint8_t* out) {
    uint8_t* p = out + 4;
    const uint32_t fh_pad = rtnet_xdr_pad(c->fh_len);
    uint32_t i;
    uint32_t body;
    /* The RPC call (RFC 5531 9): XID, CALL, RPC version 2, program,
     * version, procedure, AUTH_SYS credentials (no machine name, no other
     * groups), an empty verifier. */
    rtnet_put_be32(p, c->xid);
    rtnet_put_be32(p + 4, 0u);
    rtnet_put_be32(p + 8, 2u);
    rtnet_put_be32(p + 12, RTNET_NFS_PROGRAM);
    rtnet_put_be32(p + 16, RTNET_NFS_VERSION);
    rtnet_put_be32(p + 20, RTNET_NFS_COMPOUND);
    rtnet_put_be32(p + 24, RTNET_NFS_AUTH_SYS);
    rtnet_put_be32(p + 28, 20u);
    rtnet_put_be32(p + 32, 0u);  /* stamp */
    rtnet_put_be32(p + 36, 0u);  /* machine name, empty */
    rtnet_put_be32(p + 40, c->uid);
    rtnet_put_be32(p + 44, c->gid);
    rtnet_put_be32(p + 48, 0u);  /* other groups */
    rtnet_put_be32(p + 52, 0u);  /* verifier: AUTH_NONE */
    rtnet_put_be32(p + 56, 0u);
    /* COMPOUND4args: an empty tag, minor version 0, two operations. */
    rtnet_put_be32(p + 60, 0u);
    rtnet_put_be32(p + 64, 0u);
    rtnet_put_be32(p + 68, 2u);
    rtnet_put_be32(p + 72, RTNET_NFS_OP_PUTFH);
    rtnet_put_be32(p + 76, c->fh_len);
    p += 80;
    for (i = 0; i < c->fh_len; ++i) p[i] = c->fh[i];
    for (i = 0; i < fh_pad; ++i) p[c->fh_len + i] = 0;
    p += c->fh_len + fh_pad;
    /* READ4args: the anonymous stateid (all zeros), offset, count. */
    rtnet_put_be32(p, RTNET_NFS_OP_READ);
    rtnet_zero(p + 4, 16u);
    rtnet_put_be32(p + 20, (uint32_t)(offset >> 32));
    rtnet_put_be32(p + 24, (uint32_t)offset);
    rtnet_put_be32(p + 28, count);
    p += 32;
    body = (uint32_t)(p - (out + 4));
    rtnet_put_be32(out, RTNET_RPC_LAST_FRAGMENT | body);
    c->expect_id = c->xid;
    c->xid++;
    return 4u + body;
}

uint32_t rtnet_begin_read(struct rtnet_conn* c, uint64_t offset, uint32_t count, uintptr_t target,
                          uint8_t* out) {
    uint32_t length;
    if (c == 0 || out == 0 || count == 0 || count > RTNET_MAX_READ) return 0;
    if (c->protocol == RTNET_SMB2) {
        length = rtnet_smb2_request(c, offset, count, out);
    } else if (c->protocol == RTNET_NFS4) {
        if (c->fh_len == 0 || c->fh_len > RTNET_MAX_FH) return 0;
        length = rtnet_nfs_request(c, offset, count, out);
    } else {
        return 0;
    }
    c->state = RTNET_ST_MARK;
    c->want = count;
    c->target = target;
    c->got = 0;
    c->data_len = 0;
    c->message_len = 0;
    c->message_done = 0;
    c->head_want = 0;
    c->head_have = 0;
    c->skip = 0;
    c->tail = 0;
    c->interim = 0;
    c->status = 0;
    c->eof = 0;
    c->mark_have = 0;
    c->signed_reply = 0;
    return length;
}

int rtnet_next(struct rtnet_conn* c, uintptr_t* where, uint32_t* len) {
    uintptr_t head = (uintptr_t)c->head;
    uint32_t n;
    switch (c->state) {
    case RTNET_ST_MARK:
        *where = head + c->mark_have;
        *len = 4u - c->mark_have;
        return RTNET_MORE;
    case RTNET_ST_HEAD:
        *where = head + 4u + c->head_have;
        *len = c->head_want - c->head_have;
        return RTNET_MORE;
    case RTNET_ST_SKIP:
    case RTNET_ST_TAIL:
        /* Thrown away over the header, which is parsed by now. */
        n = c->state == RTNET_ST_SKIP ? c->skip : c->tail;
        if (n > RTNET_HEAD_BYTES - 4u) n = RTNET_HEAD_BYTES - 4u;
        *where = head + 4u;
        *len = n;
        return RTNET_MORE;
    case RTNET_ST_DATA:
        *where = c->target + c->got;
        *len = c->data_len - c->got;
        return RTNET_MORE;
    default:
        return RTNET_ERR_STATE;
    }
}

static int rtnet_fail(struct rtnet_conn* c, int error);

/* The reply is all in: with signing, its CMAC must be the signature it
 * came with. Every byte is compared, so the time says nothing of where a
 * forged signature first differs. */
static int rtnet_signature_ok(struct rtnet_conn* c) {
    uint32_t mac[4];
    uint32_t difference = 0;
    uint32_t i;
    if (!c->signed_reply) return 1;
    rtaes_cmac_finish(c->sign, (uint8_t*)mac);
    for (i = 0; i < 4u; ++i) difference |= mac[i] ^ c->signature[i];
    return difference == 0;
}

/* After the header, the skip, the data or the tail: the next phase with
 * bytes to receive. */
static int rtnet_advance(struct rtnet_conn* c) {
    if (c->state == RTNET_ST_HEAD && c->skip != 0) {
        c->state = RTNET_ST_SKIP;
        return RTNET_MORE;
    }
    if ((c->state == RTNET_ST_HEAD || c->state == RTNET_ST_SKIP) && c->data_len != 0) {
        c->state = RTNET_ST_DATA;
        return RTNET_MORE;
    }
    if (c->state != RTNET_ST_TAIL && c->tail != 0) {
        c->state = RTNET_ST_TAIL;
        return RTNET_MORE;
    }
    if (c->interim) {
        /* The real reply follows the interim one. */
        c->interim = 0;
        c->mark_have = 0;
        c->head_have = 0;
        c->message_done = 0;
        c->state = RTNET_ST_MARK;
        return RTNET_MORE;
    }
    if (!rtnet_signature_ok(c)) return rtnet_fail(c, RTNET_ERR_SIGNATURE);
    c->state = RTNET_ST_DONE;
    c->reads++;
    return RTNET_DONE;
}

static int rtnet_fail(struct rtnet_conn* c, int error) {
    c->state = RTNET_ST_IDLE;
    return error;
}

/* Bytes of the reply after its header: into the CMAC when it is signed. */
static void rtnet_mac(struct rtnet_conn* c, uintptr_t where, uint32_t n) {
    if (c->signed_reply) rtaes_cmac_update(c->sign, (const uint8_t*)where, n);
}

static int rtnet_smb2_header(struct rtnet_conn* c) {
    const uint8_t* h = c->head + 4;
    const uint32_t have = c->head_want;
    uint32_t flags;
    uint32_t status;
    uint32_t data_offset;
    if (have < RTNET_SMB2_HEADER) return rtnet_fail(c, RTNET_ERR_FORMAT);
    if (h[0] != 0xFE || h[1] != 'S' || h[2] != 'M' || h[3] != 'B' || rtnet_le16(h + 4) != RTNET_SMB2_HEADER) {
        return rtnet_fail(c, RTNET_ERR_FORMAT);
    }
    flags = rtnet_le32(h + 16);
    if (rtnet_le16(h + 12) != RTNET_SMB2_CMD_READ || (flags & RTNET_SMB2_FLAG_RESPONSE) == 0) {
        return rtnet_fail(c, RTNET_ERR_FORMAT);
    }
    if (rtnet_le64(h + 24) != c->expect_id) return rtnet_fail(c, RTNET_ERR_ID);
    status = rtnet_le32(h + 8);
    if (status == RTNET_SMB2_STATUS_PENDING && (flags & RTNET_SMB2_FLAG_ASYNC) != 0) {
        /* The server will answer later: the rest of this one goes. */
        c->interim = 1;
        c->pending++;
        c->tail = c->message_len - c->message_done;
        if (c->tail > RTNET_SMB2_SLACK) return rtnet_fail(c, RTNET_ERR_SIZE);
        return rtnet_advance(c);
    }
    if (status != 0) {
        c->status = status;
        return rtnet_fail(c, RTNET_ERR_STATUS);
    }
    if (c->sign != 0) {
        /* The final reply to a signed request must be signed too (MS-SMB2
         * 3.2.5.1.3). Its CMAC starts with the header, the signature field
         * as zeros; the rest goes in as it arrives. Interim replies (above)
         * are never signed and stay out of it. */
        uint32_t i;
        if ((flags & RTNET_SMB2_FLAG_SIGNED) == 0) return rtnet_fail(c, RTNET_ERR_SIGNATURE);
        for (i = 0; i < 16u; ++i) {
            ((uint8_t*)c->signature)[i] = h[RTNET_SMB2_SIGNATURE + i];
            c->head[4u + RTNET_SMB2_SIGNATURE + i] = 0;
        }
        rtaes_cmac_start(c->sign);
        rtaes_cmac_update(c->sign, h, have);
        c->signed_reply = 1;
    }
    if (have < RTNET_SMB2_READ_HEAD || rtnet_le16(h + RTNET_SMB2_HEADER) != 17u) {
        return rtnet_fail(c, RTNET_ERR_FORMAT);
    }
    data_offset = h[RTNET_SMB2_HEADER + 2];
    c->data_len = rtnet_le32(h + RTNET_SMB2_HEADER + 4);
    if (c->data_len > c->want) return rtnet_fail(c, RTNET_ERR_SIZE);
    if (c->data_len == 0) {
        c->skip = 0;
    } else if (data_offset < RTNET_SMB2_READ_HEAD || data_offset - RTNET_SMB2_READ_HEAD > RTNET_SMB2_SLACK) {
        return rtnet_fail(c, RTNET_ERR_FORMAT);
    } else {
        c->skip = data_offset - RTNET_SMB2_READ_HEAD;
    }
    if (c->message_len < RTNET_SMB2_READ_HEAD + c->skip + c->data_len) return rtnet_fail(c, RTNET_ERR_SIZE);
    c->tail = c->message_len - RTNET_SMB2_READ_HEAD - c->skip - c->data_len;
    if (c->tail > RTNET_SMB2_SLACK) return rtnet_fail(c, RTNET_ERR_SIZE);
    return rtnet_advance(c);
}

static int rtnet_nfs_header(struct rtnet_conn* c) {
    const uint8_t* w = c->head + 4;
    const uint32_t have = c->head_want;
    if (have < 12u) return rtnet_fail(c, RTNET_ERR_FORMAT);
    if (rtnet_be32(w) != (uint32_t)c->expect_id) return rtnet_fail(c, RTNET_ERR_ID);
    if (rtnet_be32(w + 4) != 1u) return rtnet_fail(c, RTNET_ERR_FORMAT); /* REPLY */
    if (rtnet_be32(w + 8) != 0u) {
        /* MSG_DENIED: the server refused the call itself. */
        c->status = 0x80000000u | rtnet_be32(w + 8);
        return rtnet_fail(c, RTNET_ERR_STATUS);
    }
    /* A verifier with a body would move everything after it. */
    if (have < 24u || rtnet_be32(w + 16) != 0u) return rtnet_fail(c, RTNET_ERR_FORMAT);
    if (rtnet_be32(w + 20) != 0u) {
        c->status = 0x40000000u | rtnet_be32(w + 20); /* accept_stat */
        return rtnet_fail(c, RTNET_ERR_STATUS);
    }
    if (have < 28u) return rtnet_fail(c, RTNET_ERR_FORMAT);
    if (rtnet_be32(w + 24) != 0u) {
        /* The COMPOUND failed (in PUTFH or READ): its status says why. */
        c->status = rtnet_be32(w + 24);
        return rtnet_fail(c, RTNET_ERR_STATUS);
    }
    if (have < RTNET_NFS_READ_HEAD || rtnet_be32(w + 28) != 0u || rtnet_be32(w + 32) != 2u ||
        rtnet_be32(w + 36) != RTNET_NFS_OP_PUTFH || rtnet_be32(w + 40) != 0u ||
        rtnet_be32(w + 44) != RTNET_NFS_OP_READ || rtnet_be32(w + 48) != 0u) {
        return rtnet_fail(c, RTNET_ERR_FORMAT);
    }
    c->eof = rtnet_be32(w + 52) != 0u;
    c->data_len = rtnet_be32(w + 56);
    if (c->data_len > c->want) return rtnet_fail(c, RTNET_ERR_SIZE);
    c->skip = 0;
    c->tail = rtnet_xdr_pad(c->data_len);
    if (c->message_len != RTNET_NFS_READ_HEAD + c->data_len + c->tail) return rtnet_fail(c, RTNET_ERR_SIZE);
    return rtnet_advance(c);
}

/* The record marker is in: how much header to collect. */
static int rtnet_marked(struct rtnet_conn* c) {
    const uint32_t mark = rtnet_be32(c->head);
    uint32_t full;
    uint32_t largest;
    if (c->protocol == RTNET_SMB2) {
        /* NetBIOS: type 0 (a session message), a 24-bit length. */
        if ((mark >> 24) != 0) return rtnet_fail(c, RTNET_ERR_FORMAT);
        c->message_len = mark & 0x00FFFFFFu;
        full = RTNET_SMB2_READ_HEAD;
        largest = RTNET_SMB2_READ_HEAD + 2u * RTNET_SMB2_SLACK + c->want;
    } else {
        /* One fragment: a reply in several is not one the runtime asks for. */
        if ((mark & RTNET_RPC_LAST_FRAGMENT) == 0) return rtnet_fail(c, RTNET_ERR_FORMAT);
        c->message_len = mark & ~RTNET_RPC_LAST_FRAGMENT;
        full = RTNET_NFS_READ_HEAD;
        largest = RTNET_NFS_READ_HEAD + c->want + 3u;
    }
    if (c->message_len > largest) return rtnet_fail(c, RTNET_ERR_SIZE);
    /* A reply shorter than the fixed header is a refusal: all of it is
     * collected to read its status. */
    c->head_want = c->message_len < full ? c->message_len : full;
    if (c->head_want == 0 || c->head_want > RTNET_HEAD_BYTES - 4u) return rtnet_fail(c, RTNET_ERR_FORMAT);
    c->head_have = 0;
    c->message_done = 0;
    c->state = RTNET_ST_HEAD;
    return RTNET_MORE;
}

int rtnet_received(struct rtnet_conn* c, uint32_t n) {
    uintptr_t where;
    uint32_t room;
    if (rtnet_next(c, &where, &room) != RTNET_MORE) return rtnet_fail(c, RTNET_ERR_STATE);
    if (n == 0) return rtnet_fail(c, RTNET_ERR_CLOSED);
    if (n > room) return rtnet_fail(c, RTNET_ERR_SIZE);
    /* The skip, the data and the tail go into a signed reply's CMAC as
     * they land, before anything else can touch them. The header went in
     * whole when it was checked, which is when signed_reply is set: the
     * marker and header bytes before it never come here with it set. */
    rtnet_mac(c, where, n);
    switch (c->state) {
    case RTNET_ST_MARK:
        c->mark_have += n;
        return c->mark_have < 4u ? RTNET_MORE : rtnet_marked(c);
    case RTNET_ST_HEAD:
        c->head_have += n;
        c->message_done += n;
        if (c->head_have < c->head_want) return RTNET_MORE;
        return c->protocol == RTNET_SMB2 ? rtnet_smb2_header(c) : rtnet_nfs_header(c);
    case RTNET_ST_SKIP:
        c->skip -= n;
        c->message_done += n;
        return c->skip != 0 ? RTNET_MORE : rtnet_advance(c);
    case RTNET_ST_DATA:
        c->got += n;
        c->message_done += n;
        return c->got < c->data_len ? RTNET_MORE : rtnet_advance(c);
    case RTNET_ST_TAIL:
        c->tail -= n;
        c->message_done += n;
        return c->tail != 0 ? RTNET_MORE : rtnet_advance(c);
    default:
        return rtnet_fail(c, RTNET_ERR_STATE);
    }
}

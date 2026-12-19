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

/* SMB2: the header (64) and the READ response's fixed part (16). The
 * data starts right after it on every server seen; DataOffset may place
 * it a little further. */
#define RTNET_SMB2_HEADER 64u
#define RTNET_SMB2_READ_HEAD (RTNET_SMB2_HEADER + 16u)
#define RTNET_SMB2_READ_REQUEST (RTNET_SMB2_HEADER + 49u)
#define RTNET_SMB2_CMD_READ 0x0008u
#define RTNET_SMB2_FLAG_RESPONSE 0x00000001u
#define RTNET_SMB2_FLAG_ASYNC 0x00000002u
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

#ifdef RT_TARGET_PPC
/* The signing code is in MEM2, and a game built with a 2009 or later SDK
 * maps MEM2 for data only: its start-up clears the IBATs (New Super Mario
 * Bros. Wii; include/riftwii/padplace.hpp), so the first call into the code
 * was an instruction fault and the game stopped at its first read. The
 * code is at MEM2's bottom, which DBAT4 maps, or its top, which DBAT7 maps
 * in the SDK's 52 and 56 MiB layouts (DBAT4 maps all of MEM2 in the 64
 * MiB one), and every SDK sets IBATn as DBATn or clears it. So before
 * every signed READ (a restarted game's start-up clearing them again is
 * followed) the BAT pair whose DBAT maps the code, 4 first, then 7, is
 * looked at: an IBAT that is on must hold its DBAT's upper word, so it
 * maps the same block (Resident Evil 4's older SDK maps MEM2's top for
 * code with IBAT7 as DBAT7: nothing changes; RiftWii's own rewrite of a
 * cleared pair, padplace.hpp, copies the DBAT too), and one
 * that is off gets its DBAT's words, as the older SDKs set it, without W
 * and G (not allowed in an IBAT). When neither DBAT maps the code, or the
 * IBAT that is on maps something else, 0: the READ is refused rather than
 * the game crashed. IBAT0 to 3 are not looked at: every SDK maps MEM1 with
 * them (0x80000000 and 0xC0000000, 256 MiB blocks that end below MEM2's
 * 0x90000000), so they never map the code. This is kept this small
 * because the RVZ runtime's MEM1 cap is tight (tools/check_ingame_mem1.py). rtnet_sign_range_plan (rtnet.h) is
 * the same decision for the host tests. "Maps the code" is all of it, from
 * its first instruction `first` to its last word (`first` ^ `span`), in one
 * block: code that ran past its block's end would fault part way through.
 *
 * BATs 4 to 7 exist only while HID4[SBE] (0x02000000) is set; with it
 * clear the processor ignores them, so nothing can map the code. Every
 * Wii SDK sets SBE in its start-up. */
static int rtnet_sign_code_mapped(uint32_t first, uint32_t span) {
    uint32_t hid4, ibat, dbat, lower;
    __asm__ volatile("mfspr %0,1011" : "=r"(hid4));
    if ((hid4 & 0x02000000u) == 0) return 0;
    __asm__ volatile("mfspr %0,568" : "=r"(dbat));
    if (rtnet_bat_covers_span(dbat, first, span)) {
        __asm__ volatile("mfspr %0,560" : "=r"(ibat));
        if ((ibat & 2u) == 0) {
            __asm__ volatile("mfspr %0,569" : "=r"(lower));
            __asm__ volatile("mtspr 561,%0\n\tmtspr 560,%1\n\tisync" : : "r"(lower & ~0x48u), "r"(dbat) : "memory");
            return 1;
        }
    } else {
        __asm__ volatile("mfspr %0,574" : "=r"(dbat));
        if (!rtnet_bat_covers_span(dbat, first, span)) return 0;
        __asm__ volatile("mfspr %0,566" : "=r"(ibat));
        if ((ibat & 2u) == 0) {
            __asm__ volatile("mfspr %0,575" : "=r"(lower));
            __asm__ volatile("mtspr 567,%0\n\tmtspr 566,%1\n\tisync" : : "r"(lower & ~0x48u), "r"(dbat) : "memory");
            return 1;
        }
    }
    return ibat == dbat;
}
#else
#define rtnet_sign_code_mapped(first, span) ((void)(first), (void)(span), 1)
#endif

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
    /* SMB signing: the code in MEM2 signs it (rtsign.h), once the game
     * lets code run there. When no IBAT maps it, calling it would be an
     * instruction fault in the game, so no request goes out: `status` says
     * why (rtnet_begin_read), and the runtime fails the READ as it does
     * for a broken connection (a read error for the game, the reason in
     * its net_last; runtime/resident/rt_hook.c). The reply's bytes go to
     * the same code without another check: the game's start-up, the only
     * thing that clears the IBATs, doesn't run between a READ and its
     * reply, and no reply is awaited unless its READ went out. */
    if (c->sign_hook != 0) {
        /* From its first instruction to its last word: a blob that ran
         * past the end of its block would fault part way through. */
        if (!rtnet_sign_code_mapped((uint32_t)(uintptr_t)c->sign_hook, c->sign_span)) {
            c->status = (uint32_t)RTNET_ERR_SIGN_CODE;
            return 0;
        }
        c->sign_hook(c, RTNET_SIGN_REQUEST, (uintptr_t)h, RTNET_SMB2_READ_REQUEST);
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
#ifndef RT_TARGET_PPC
    /* One READ at a time: bytes of a reply already coming in would be
     * taken for the new one's, and with signing they are in the one CMAC
     * context. The runtime never starts a READ while a reply is being
     * received: its read and its read-ahead share the connection through
     * net_ahead and net_waiter (rt_hook.c), and a READ ends (done, or the
     * connection broken) before the next begins; one IOS refused before
     * anything came back leaves no reply bytes behind. This check is for
     * the host tests, which run rt_hook.c's network path (rvz_tests), so a
     * change that broke the rule would fail there; the Wii build leaves it
     * out to keep the runtime in MEM1 small. */
    if ((c->state == RTNET_ST_MARK && c->mark_have != 0) ||
        (c->state >= RTNET_ST_HEAD && c->state <= RTNET_ST_TAIL)) {
        return 0;
    }
#endif
    if (c->protocol == RTNET_SMB2) {
        length = rtnet_smb2_request(c, offset, count, out);
    } else if (c->protocol == RTNET_NFS4) {
        if (c->fh_len == 0 || c->fh_len > RTNET_MAX_FH) return 0;
        length = rtnet_nfs_request(c, offset, count, out);
    } else {
        return 0;
    }
    /* 0: the SMB2 READ could not be signed (rtnet_smb2_request). One
     * check after both, so the reset below is not built twice. */
    if (length == 0) return 0;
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
    c->state = RTNET_ST_DONE;
    c->reads++;
    return RTNET_DONE;
}

static int rtnet_fail(struct rtnet_conn* c, int error) {
    c->state = RTNET_ST_IDLE;
    return error;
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
    } else if (status != 0 && c->sign_hook == 0) {
        c->status = status;
        return rtnet_fail(c, RTNET_ERR_STATUS);
    }
    if (status != 0) {
        /* An interim reply, or an error on a signed session, whose status
         * is the server's only once the reply's signature has checked, at
         * its last byte: the rest of the reply is taken, and the signing
         * code gives the status out then, as RTNET_ERR_STATUS, or none
         * with RTNET_ERR_SIGNATURE (rtsign.c). (A reply all in the header
         * has been checked before this runs.) */
        c->tail = c->message_len - c->message_done;
        if (c->tail > RTNET_SMB2_SLACK) return rtnet_fail(c, RTNET_ERR_SIZE);
        return rtnet_advance(c);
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
    /* SMB signing: every byte of the reply goes past the code in MEM2
     * (rtsign.h) before it is counted, which checks the signature as the
     * reply's last byte comes in. */
    if (c->sign_hook != 0) {
        const int refused = c->sign_hook(c, RTNET_SIGN_RECEIVED, where, n);
        if (refused != 0) return rtnet_fail(c, refused);
    }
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

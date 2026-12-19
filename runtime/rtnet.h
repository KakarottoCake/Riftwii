/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Reading a game image from a network share while the game runs: the
 * READ requests and the parsing of their replies, for SMB2 (MS-SMB2
 * 2.2.19 and 2.2.20) and NFSv4.0 (RFC 7530, COMPOUND of PUTFH and READ
 * with the anonymous stateid). Freestanding C99 like rtrvz.c, so the host
 * tests and the resident runtime share it.
 *
 * The loader does everything that needs more than a READ before the game
 * starts (the connection, SMB2's negotiate, session and tree connect and
 * the file's open; NFS's lookups), with the vendored clients, and fills a
 * connection with what they left: the socket, the IDs and the file's
 * handle. During play only READs go out, one at a time.
 *
 * A reply can arrive in pieces of any size, so it is taken apart as it
 * comes: rtnet_next() says how many bytes to receive next and where to
 * put them, and rtnet_received() takes what arrived. The data goes
 * straight to the caller's buffer; the rest (headers, padding) to the
 * connection's own.
 */
#ifndef RIFTWII_RTNET_H
#define RIFTWII_RTNET_H

#include <stddef.h>
#include <stdint.h>

#include "rtaes.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RTNET_SMB2 1u
#define RTNET_NFS4 2u

/* The largest READ the runtime asks for: SMB2 charges one credit per
 * 64 KiB, and one credit is all a request carries. */
#define RTNET_MAX_READ 0x10000u
/* An NFS file handle (RFC 7530 allows 128 bytes; Linux uses 28 to 40). */
#define RTNET_MAX_FH 64u
/* A READ request is at most this long (NFS with the largest handle). */
#define RTNET_REQUEST_BYTES 192u
/* The connection's own buffer for headers, short replies and bytes to
 * throw away. */
#define RTNET_HEAD_BYTES 128u

/* rtnet_received() and rtnet_next() results. */
#define RTNET_MORE 1          /* receive more (rtnet_next says what) */
#define RTNET_DONE 0          /* the reply is complete: `got` bytes of data */
#define RTNET_ERR_FORMAT (-1) /* not a reply this connection understands */
#define RTNET_ERR_ID (-2)     /* a reply to another request */
#define RTNET_ERR_STATUS (-3) /* the server refused the read (`status` says why) */
#define RTNET_ERR_SIZE (-4)   /* a length out of bounds */
#define RTNET_ERR_CLOSED (-5) /* the connection ended in the middle of a reply */
#define RTNET_ERR_STATE (-6)  /* called out of order */
#define RTNET_ERR_TIMEOUT (-7) /* the runtime's READ deadline expired */
#define RTNET_ERR_SIGNATURE (-8) /* SMB2: a reply's signature is wrong or missing */
#define RTNET_ERR_SIGN_CODE (-9) /* SMB2: no IBAT maps the signing code in MEM2, so it can't run */

/* The read in progress's phases (rtnet_conn's state). */
enum {
    RTNET_ST_IDLE = 0,
    RTNET_ST_MARK,  /* the 4-byte record marker (NetBIOS length, RPC record mark) */
    RTNET_ST_HEAD,  /* the reply's fixed header, or the whole of a short reply */
    RTNET_ST_SKIP,  /* bytes between the header and the data */
    RTNET_ST_DATA,  /* the data, straight to the caller's buffer */
    RTNET_ST_TAIL,  /* bytes after the data (padding, or the rest of an interim reply) */
    RTNET_ST_DONE,
};

/* What the signing code is called for (rtnet_conn's sign_hook). */
#define RTNET_SIGN_REQUEST 0u   /* `where` is a READ request's SMB2 header, `n` its bytes: sign it */
#define RTNET_SIGN_RECEIVED 1u  /* `n` bytes landed at `where`, not yet counted: 0, or an error */

/* Whether a BAT whose upper word is `upper` is on and maps every address
 * from `first` to `last`: its block (128 KiB << the BL bits set) starts at
 * the BEPI, and one block is contiguous, so its two ends are enough. The
 * signing code runs from MEM2, which a 2009+ SDK maps for data only
 * (rtnet.c). rtnet_bat_covers_span takes `span`, `first` ^ `last`, as the
 * loader works it out for the runtime (rtnet_conn's sign_span); `differ`
 * is the bits above 128 KiB where `first` is not the BEPI or `last` is not
 * `first`, and each may only be one the BL bits cover. Written this way
 * round because the RVZ runtime's MEM1 cap is tight. */
static inline int rtnet_bat_covers_span(uint32_t upper, uint32_t first, uint32_t span) {
    const uint32_t differ = ((first ^ upper) | span) >> 17;
    return (upper & 2u) != 0 && (differ & ~((upper >> 2) & 0x7FFu)) == 0;
}

static inline int rtnet_bat_covers_range(uint32_t upper, uint32_t first, uint32_t last) {
    return rtnet_bat_covers_span(upper, first, first ^ last);
}

/* The same for one address. */
static inline int rtnet_bat_covers(uint32_t upper, uint32_t address) {
    return rtnet_bat_covers_span(upper, address, 0);
}

/* What rtnet.c's rtnet_sign_code_mapped does before a signed READ, for
 * the host tests: from the upper words of IBAT4, IBAT7, DBAT4 and DBAT7
 * (BATs 4 to 7 exist: HID4[SBE] is set), 0 when an IBAT maps the code
 * from its first instruction `first` to its last word `last` already (it
 * is on with its DBAT's upper word, so it maps the same block), 4 or 7
 * when that IBAT is off and gets its DBAT's words, -1 when the READ is
 * refused (an IBAT on with anything else, or no one DBAT's block holds
 * the whole code). The pair whose DBAT maps the code decides, BAT4 first:
 * Resident Evil 4's 52 MiB layout maps MEM2's first 32 MiB with BAT4 and
 * its top with BAT7, both for code; a 2009+ SDK game's start-up clears
 * the IBATs. Code that runs past the end of its block is refused, even
 * where another BAT maps what follows: in no SDK layout do BAT4's and
 * BAT7's blocks meet (BAT6 is between them, or BAT7 is off). */
static inline int rtnet_sign_range_plan(uint32_t ibat4, uint32_t ibat7, uint32_t dbat4, uint32_t dbat7,
                                        uint32_t first, uint32_t last) {
    uint32_t ibat = ibat4;
    int n = 4;
    if (!rtnet_bat_covers_range(dbat4, first, last)) {
        if (!rtnet_bat_covers_range(dbat7, first, last)) return -1;
        ibat = ibat7;
        n = 7;
    }
    if ((ibat & 2u) == 0) return n;
    return ibat == (n == 4 ? dbat4 : dbat7) ? 0 : -1;
}

/* The same for code at one address. */
static inline int rtnet_sign_bat_plan(uint32_t ibat4, uint32_t ibat7, uint32_t dbat4, uint32_t dbat7,
                                      uint32_t code) {
    return rtnet_sign_range_plan(ibat4, ibat7, dbat4, dbat7, code, code);
}

/* SMB2's status for a read at or past the end of the file. */
#define RTNET_SMB2_END_OF_FILE 0xC0000011u

struct rtnet_conn {
    uint32_t protocol;      /* RTNET_SMB2 or RTNET_NFS4 */
    int32_t socket;         /* the IOS socket the loader connected */
    /* SMB2 (loader-filled after the open). */
    uint64_t message_id;    /* the next request's */
    uint64_t session_id;
    uint32_t tree_id;
    uint8_t file_id[16];
    /* SMB signing (#715), when the server requires it, else both 0: the
     * loader's AES-CMAC context for the session's signing key, and the
     * code that signs every READ and checks every reply's signature
     * (MS-SMB2 3.1.4.1; runtime/rtsign.c). Both live in MEM2, in the
     * runtime's data area: the code is its own small blob
     * (riftwii_sign.bin), so the MEM1 runtime carries only the calls. */
    struct rtaes_cmac* sign;
    int (*sign_hook)(struct rtnet_conn* c, uint32_t what, uintptr_t where, uint32_t n);
    uint32_t sign_span;     /* sign_hook, the code's first instruction (runtime/sign/
                             * sign.ld), ^ the address of its last word: the runtime
                             * checks that one BAT maps all of it (rtnet_bat_covers_span) */
    /* NFSv4.0 (loader-filled after the lookups). */
    uint32_t xid;           /* the next request's */
    uint32_t uid;           /* AUTH_SYS, as the loader's lookups sent */
    uint32_t gid;
    uint32_t fh_len;
    uint8_t fh[RTNET_MAX_FH];
    /* The read in progress. */
    uint32_t state;
    uint64_t expect_id;     /* its message ID (SMB2) or XID (NFS) */
    uint32_t want;          /* bytes asked for */
    uintptr_t target;       /* where the data goes */
    uint32_t got;           /* data bytes landed */
    uint32_t data_len;      /* data bytes the reply carries */
    uint32_t message_len;   /* the record's length after its 4-byte marker */
    uint32_t message_done;  /* of those, bytes received */
    uint32_t head_want;     /* bytes of the header phase to collect in `head` */
    uint32_t head_have;
    uint32_t skip;          /* bytes to throw away before the data */
    uint32_t tail;          /* bytes to throw away after it */
    uint32_t interim;       /* SMB2: the reply is an interim one, and the real one follows */
    uint32_t status;        /* the server's status when it refused; after a READ that
                             * couldn't be signed, RTNET_ERR_SIGN_CODE (rtnet_begin_read) */
    uint32_t error_status;  /* SMB2 with signing: the reply's status, held by the signing
                             * code until its signature has checked, then given out as
                             * `status` with RTNET_ERR_STATUS when it isn't 0 (rtsign.c) */
    uint32_t eof;           /* NFS: the server said the file ends with this read */
    uint32_t mark_have;     /* bytes of the 4-byte record marker received */
    uint32_t signed_reply;  /* SMB2: this reply's bytes are going into the CMAC */
    uint32_t signature[4];  /* SMB2: the signature the reply came with, its bytes as they came */
    /* Counters. */
    uint32_t reads;
    uint32_t pending;       /* SMB2 interim "pending" replies passed over */
    uint8_t head[RTNET_HEAD_BYTES] __attribute__((aligned(32)));
};

/* Builds the READ of `count` bytes (1 to RTNET_MAX_READ) at `offset` into
 * `out` (RTNET_REQUEST_BYTES), ready to send, and makes it the read in
 * progress, the data to land at `target`. The request's length, or 0 when
 * the arguments are out of bounds, when the signing code can't run, or
 * (host builds only) when a reply is still coming in. When the signing
 * code can't run, `status` is left at RTNET_ERR_SIGN_CODE (as a
 * uint32_t), where a memory dump of the runtime's state finds it; it is 0
 * once a request is built. */
uint32_t rtnet_begin_read(struct rtnet_conn* c, uint64_t offset, uint32_t count, uintptr_t target,
                          uint8_t* out);

/* What to receive next: `*where` (the data's place, or the connection's
 * head buffer) and at most `*len` bytes. RTNET_MORE, or an error when no
 * read is in progress. */
int rtnet_next(struct rtnet_conn* c, uintptr_t* where, uint32_t* len);

/* `n` bytes arrived where rtnet_next said (0: the server closed the
 * connection). RTNET_MORE, RTNET_DONE (the data is all in place: `got`
 * bytes, fewer than asked only at the end of the file) or an error. */
int rtnet_received(struct rtnet_conn* c, uint32_t n);

#ifdef __cplusplus
}
#endif

#endif

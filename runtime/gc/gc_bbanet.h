/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube Broadband Adapter LAN/internet datagram framing and peer table
 * (docs/GCNET.md, stages 3-4).
 *
 * Platform-free C with no heap, no libc calls and no globals so the
 * same code runs in host tests and inside the GameCube blob's MEM2 body. */
#ifndef RIFTWII_GC_BBANET_H
#define RIFTWII_GC_BBANET_H

#include <stdint.h>

#include "gc_bba.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Unassigned UDP port in the dynamic/private range (49152-65535). */
#define GC_BBA_NET_PORT 53780u

/* Datagram header: "RWBA" (4 bytes), version (1), kind (1),
 * big-endian 16-bit payload length (2), followed by the payload. */
#define GC_BBA_NET_MAGIC0 0x52u /* 'R' */
#define GC_BBA_NET_MAGIC1 0x57u /* 'W' */
#define GC_BBA_NET_MAGIC2 0x42u /* 'B' */
#define GC_BBA_NET_MAGIC3 0x41u /* 'A' */
#define GC_BBA_NET_VERSION 1u
#define GC_BBA_NET_KIND_FRAME 0u
#define GC_BBA_NET_KIND_HELLO 1u
#define GC_BBA_NET_HEADER_BYTES 8u
#define GC_BBA_NET_MIN_FRAME 14u
#define GC_BBA_NET_MAX_DGRAM (GC_BBA_NET_HEADER_BYTES + GC_BBA_MAX_FRAME)

/* Hello payload: game_id (6), disc_rev (1), flags (1), mac (6), reserved (2). */
#define GC_BBA_NET_HELLO_BYTES 16u
#define GC_BBA_NET_HELLO_DGRAM (GC_BBA_NET_HEADER_BYTES + GC_BBA_NET_HELLO_BYTES)

/* DMA-aligned buffer size for one wrapped frame (rounded up to 32 bytes). */
#define GC_BBA_NET_BUF_BYTES 1536u

/* Number of learned MAC -> IPv4 peer entries kept in MEM2 (1 host + 7 joiners). */
#define GC_BBA_NET_PEERS 8u
#define GC_BBA_NET_MAX_JOINERS 7u

/* Transport modes (gc_bbanet_state.mode). */
#define GC_BBA_NET_MODE_LAN 0u
#define GC_BBA_NET_MODE_HOST 1u
#define GC_BBA_NET_MODE_JOIN 2u

/* Recovery states (gc_bbanet_state.link_state). */
#define GC_BBA_NET_STATE_UP 0u
#define GC_BBA_NET_STATE_DOWN 1u
#define GC_BBA_NET_STATE_FAILED 2u

/* Timing bounds (milliseconds) for hellos, peer expiry and recovery. */
#define GC_BBA_NET_HELLO_INTERVAL_MS 1000u
#define GC_BBA_NET_PEER_TIMEOUT_MS 10000u
#define GC_BBA_NET_DROP_DETECT_MS 1000u
#define GC_BBA_NET_RETRY_INTERVAL_MS 2000u
#define GC_BBA_NET_MAX_RETRIES 30u

/* Receive poll interval in 60.75 MHz timebase ticks (~1.5 ms). */
#define GC_BBA_NET_POLL_TICKS 91125u

struct gc_bbanet_peer {
    uint8_t mac[6];
    uint8_t valid;
    uint8_t helloed;
    uint32_t ip;
    uint16_t port;
    uint16_t pad;
    uint32_t seq;
    uint32_t last_seen_ms;
};

struct gc_bbanet_table {
    struct gc_bbanet_peer entries[GC_BBA_NET_PEERS];
    uint32_t next_seq;
};

struct gc_bbanet_hello {
    uint8_t game_id[6];
    uint8_t disc_rev;
    uint8_t flags;
    uint8_t mac[6];
};

struct gc_bbanet_hub_route {
    int deliver_local;
    uint32_t target_count;
    uint32_t target_ips[GC_BBA_NET_PEERS];
    uint16_t target_ports[GC_BBA_NET_PEERS];
};

/* In-game network state placed in MEM2 by the loader. Every DMA buffer
 * starts on a 32-byte cache line and spans whole cache lines so IOS DMA
 * never shares a line with CPU-owned fields. */
struct gc_bbanet_state {
    uint32_t ipc[16] __attribute__((aligned(32)));
    uint32_t vec[8] __attribute__((aligned(32)));
    uint32_t tx_params[16] __attribute__((aligned(32)));
    uint32_t rx_params[8] __attribute__((aligned(32)));
    uint32_t rx_from[8] __attribute__((aligned(32)));
    uint8_t tx_buf[GC_BBA_NET_BUF_BYTES] __attribute__((aligned(32)));
    uint8_t rx_buf[GC_BBA_NET_BUF_BYTES] __attribute__((aligned(32)));
    uint8_t poll_alarm[64] __attribute__((aligned(32)));

    struct gc_bbanet_table peers;
    int32_t socket;
    int32_t net_fd;
    uint32_t local_ip;
    uint32_t broadcast_ip;
    uint8_t mac[6];
    uint8_t mac_pad[2];
    uint32_t tx_pending;
    uint32_t tx_len;
    uint32_t rx_due;
    uint32_t poll_alarm_set;

    /* Diagnostics: counters and last IOS error (< 0, excluding EAGAIN). */
    uint32_t tx_frames;
    uint32_t tx_dropped;
    uint32_t rx_frames;
    uint32_t rx_refused;
    int32_t last_error;

    /* The UDP port frames go to: RiftWii's LAN port, unless a test build's
     * switch file named another (two Dolphins on one PC; 0 means the LAN
     * port). */
    uint32_t peer_port;

    /* Stage 4: internet mode, identity, recovery state and test hook. */
    uint32_t mode;             /* GC_BBA_NET_MODE_* */
    uint32_t host_ip;          /* joiner: resolved host IPv4 (0 in LAN/Host) */
    uint32_t local_port;       /* bound UDP port for recovery (53780 or 0) */
    uint8_t game_id[6];        /* 6-byte game ID from disc header */
    uint8_t disc_rev;          /* disc revision from disc header */
    uint8_t link_pad;

    uint32_t link_state;       /* GC_BBA_NET_STATE_* */
    uint32_t down_drops;       /* frames dropped while link_state != UP */
    uint32_t reconnects;       /* successful socket recoveries */
    uint32_t hello_tx;         /* hellos sent */
    uint32_t hello_rx;         /* valid hellos received */
    uint32_t hello_refused;    /* hellos refused (mismatched game/rev or full) */
    uint32_t forwarded_frames; /* host: frames forwarded to joiners */
    uint32_t consec_errors;    /* consecutive non-EAGAIN socket errors */
    uint32_t down_since_ms;    /* timestamp of first consecutive error */
    uint32_t next_retry_ms;    /* timestamp for next recovery attempt */
    uint32_t reconnect_tries;  /* bounded retry count for current outage */
    uint32_t last_hello_ms;    /* joiner: last hello sent timestamp */
    uint32_t last_expire_ms;   /* host: last peer expiry check timestamp */
    uint32_t test_down_polls;  /* test hook: simulate socket failure for N polls */
};

/* Returns the RWBA packet kind (GC_BBA_NET_KIND_*) if the 8-byte header
 * has valid magic and version, or -1 otherwise. */
int gc_bbanet_kind(const uint8_t* dgram, uint32_t dgram_len);

/* Wraps an Ethernet frame into a RWBA datagram in `out` (supports in-place
 * wrapping where `frame == out + GC_BBA_NET_HEADER_BYTES`). Returns the
 * datagram byte length, or 0 if the frame or output capacity is invalid. */
uint32_t gc_bbanet_encode(uint8_t* out, uint32_t out_max, const uint8_t* frame, uint32_t frame_len);

/* Validates and unwraps a RWBA frame datagram (kind 0). Sets `*out_frame`
 * into `dgram` and `*out_len`, returning 1 on success or 0 if malformed. */
int gc_bbanet_decode(const uint8_t* dgram, uint32_t dgram_len, const uint8_t** out_frame, uint32_t* out_len);

/* Encodes a hello datagram (kind 1) carrying game ID, revision and MAC.
 * Returns GC_BBA_NET_HELLO_DGRAM on success, or 0 on invalid inputs. */
uint32_t gc_bbanet_encode_hello(uint8_t* out, uint32_t out_max, const uint8_t game_id[6], uint8_t disc_rev,
                                const uint8_t mac[6]);

/* Validates and decodes a hello datagram (kind 1). Returns 1 on success. */
int gc_bbanet_decode_hello(const uint8_t* dgram, uint32_t dgram_len, struct gc_bbanet_hello* out);

/* Checks whether a decoded hello matches our game ID and disc revision and
 * does not claim our own MAC. Returns 1 if valid, 0 if refused. */
int gc_bbanet_accept_hello(const struct gc_bbanet_hello* hello, const uint8_t game_id[6], uint8_t disc_rev,
                           const uint8_t own_mac[6]);

/* Resets the peer table to empty. */
void gc_bbanet_table_reset(struct gc_bbanet_table* table);

/* Learns or refreshes the IPv4 address for a received unicast source MAC
 * in LAN mode. Replaces the oldest entry when all 8 slots are full. */
void gc_bbanet_learn(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip);

/* Records or refreshes a joiner in the host's peer table (up to `max_peers`,
 * typically GC_BBA_NET_MAX_JOINERS = 7). Refuses new joiners when full.
 * Returns 1 if learned/refreshed, 0 if invalid or full. */
int gc_bbanet_hub_learn(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                        uint16_t src_port, uint32_t now_ms, uint32_t max_peers);

/* Drops helloed peers silent for at least `timeout_ms`. Returns count dropped. */
uint32_t gc_bbanet_expire_peers(struct gc_bbanet_table* table, uint32_t now_ms, uint32_t timeout_ms);

/* Looks up a verified joiner matching `(src_mac, src_ip, src_port)` and
 * refreshes its `last_seen_ms`. Returns slot index (0..7), or -1 if unknown. */
int gc_bbanet_find_sender(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                          uint16_t src_port, uint32_t now_ms);

/* Decides local delivery and joiner forwarding targets for a frame in hub mode.
 * `sender_index` is the joiner slot from gc_bbanet_find_sender, or -1 for a
 * frame sent by the host's own adapter. */
void gc_bbanet_hub_route_frame(const struct gc_bbanet_table* table, const uint8_t* frame, uint32_t frame_len,
                               int sender_index, const uint8_t own_mac[6], struct gc_bbanet_hub_route* out);

/* Picks the UDP destination IPv4 address for an outgoing frame's
 * destination MAC in LAN mode: broadcast, multicast or unknown goes to
 * `broadcast_ip`, while a known unicast MAC goes directly to its learned IP. */
uint32_t gc_bbanet_dest_ip(const struct gc_bbanet_table* table, const uint8_t dst_mac[6], uint32_t broadcast_ip);

/* Returns 1 when `frame` is large enough for an Ethernet header and its
 * source MAC matches `own_mac` (our own broadcast coming back). */
int gc_bbanet_is_own_frame(const uint8_t* frame, uint32_t frame_len, const uint8_t own_mac[6]);

#ifdef __cplusplus
}
#endif

#endif /* RIFTWII_GC_BBANET_H */

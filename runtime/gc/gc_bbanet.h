/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube Broadband Adapter LAN datagram framing and MAC-to-IP peer table
 * (docs/GCNET.md, stage 3).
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

/* Datagram header: "RWBA" (4 bytes), version (1), reserved (1),
 * big-endian 16-bit Ethernet frame length (2), followed by the frame. */
#define GC_BBA_NET_MAGIC0 0x52u /* 'R' */
#define GC_BBA_NET_MAGIC1 0x57u /* 'W' */
#define GC_BBA_NET_MAGIC2 0x42u /* 'B' */
#define GC_BBA_NET_MAGIC3 0x41u /* 'A' */
#define GC_BBA_NET_VERSION 1u
#define GC_BBA_NET_HEADER_BYTES 8u
#define GC_BBA_NET_MIN_FRAME 14u
#define GC_BBA_NET_MAX_DGRAM (GC_BBA_NET_HEADER_BYTES + GC_BBA_MAX_FRAME)

/* DMA-aligned buffer size for one wrapped frame (rounded up to 32 bytes). */
#define GC_BBA_NET_BUF_BYTES 1536u

/* Number of learned MAC -> IPv4 peer entries kept in MEM2. */
#define GC_BBA_NET_PEERS 8u

/* Receive poll interval in 60.75 MHz timebase ticks (~1.5 ms). */
#define GC_BBA_NET_POLL_TICKS 91125u

struct gc_bbanet_peer {
    uint8_t mac[6];
    uint8_t valid;
    uint8_t pad;
    uint32_t ip;
    uint32_t seq;
};

struct gc_bbanet_table {
    struct gc_bbanet_peer entries[GC_BBA_NET_PEERS];
    uint32_t next_seq;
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
#ifdef RT_TEST_BUILD
    uint32_t netplay;
#endif
};

/* Wraps an Ethernet frame into a RWBA datagram in `out` (supports in-place
 * wrapping where `frame == out + GC_BBA_NET_HEADER_BYTES`). Returns the
 * datagram byte length, or 0 if the frame or output capacity is invalid. */
uint32_t gc_bbanet_encode(uint8_t* out, uint32_t out_max, const uint8_t* frame, uint32_t frame_len);

/* Validates and unwraps a RWBA datagram. Sets `*out_frame` into `dgram`
 * and `*out_len`, returning 1 on success or 0 if malformed. */
int gc_bbanet_decode(const uint8_t* dgram, uint32_t dgram_len, const uint8_t** out_frame, uint32_t* out_len);

/* Resets the peer table to empty. */
void gc_bbanet_table_reset(struct gc_bbanet_table* table);

/* Learns or refreshes the IPv4 address for a received unicast source MAC.
 * Replaces the oldest entry when all 8 slots are full. */
void gc_bbanet_learn(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip);

/* Picks the UDP destination IPv4 address for an outgoing frame's
 * destination MAC: broadcast, multicast or unknown goes to `broadcast_ip`,
 * while a known unicast MAC goes directly to its learned peer IP. */
uint32_t gc_bbanet_dest_ip(const struct gc_bbanet_table* table, const uint8_t dst_mac[6], uint32_t broadcast_ip);

/* Returns 1 when `frame` is large enough for an Ethernet header and its
 * source MAC matches `own_mac` (our own broadcast coming back). */
int gc_bbanet_is_own_frame(const uint8_t* frame, uint32_t frame_len, const uint8_t own_mac[6]);

#ifdef __cplusplus
}
#endif

#endif /* RIFTWII_GC_BBANET_H */

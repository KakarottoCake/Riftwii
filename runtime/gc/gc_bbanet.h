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

static inline void bbanet_copy(uint8_t* dst, const uint8_t* src, uint32_t len) {
    while (len--) *dst++ = *src++;
}

static inline uint16_t bbanet_be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline void bbanet_put16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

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
#define GC_BBA_NET_KIND_BUNDLE 2u
#define GC_BBA_NET_KIND_CHECK 5u /* 3 and 4 are netplay's, 0x10 to 0x1B the meeting server's */
#define GC_BBA_NET_HEADER_BYTES 8u
#define GC_BBA_NET_MIN_FRAME 14u
#define GC_BBA_NET_MAX_DGRAM (GC_BBA_NET_HEADER_BYTES + GC_BBA_MAX_FRAME)

/* Hello payload: game_id (6), disc_rev (1), flags (1), mac (6), reserved (2). */
#define GC_BBA_NET_HELLO_BYTES 16u
#define GC_BBA_NET_HELLO_DGRAM (GC_BBA_NET_HEADER_BYTES + GC_BBA_NET_HELLO_BYTES)
/* The Hello's flags: its sender answers a Check. Builds before Check send 0
 * and look at neither the flags nor a Check. */
#define GC_BBA_NET_HELLO_ANSWERS_CHECK 1u
/* Check payload, a host's question to a joiner it doesn't know yet: proof
 * (8), the joiner's mac (6), reserved (2). No larger than the Hello it
 * answers. The joiner sends the proof back after its Hello's 16 bytes, which
 * shows that it gets what is sent to the address it uses. */
#define GC_BBA_NET_PROOF_BYTES 8u
#define GC_BBA_NET_CHECK_DGRAM (GC_BBA_NET_HEADER_BYTES + GC_BBA_NET_PROOF_BYTES + 8u)
#define GC_BBA_NET_PROVEN_HELLO_DGRAM (GC_BBA_NET_HELLO_DGRAM + GC_BBA_NET_PROOF_BYTES)
/* Hellos sent with a proof before the short form is tried again, when
 * nothing at all comes from the host (another one may have started there). */
#define GC_BBA_NET_PROOF_TRIES 3u

/* Bundled TX queue and kind-2 datagram bounds. */
#define GC_BBA_NET_TX_QUEUE_CAP 4u
#define GC_BBA_NET_BUNDLE_MAX_BYTES 1400u
#define GC_BBA_NET_BUNDLE_HOLD_MS 2u
#define GC_BBA_NET_BUNDLE_MAX_RX 16u

/* Local ARP reply frame size (Ethernet header + 28-byte ARP, zero-padded to 60). */
#define GC_BBA_ARP_REPLY_BYTES 60u

/* DMA-aligned buffer size for one wrapped frame or bundle (rounded up to 32 bytes). */
#define GC_BBA_NET_BUF_BYTES 1536u

/* Number of learned MAC -> IPv4 peer entries kept in MEM2 (1 host + 7 joiners). */
#define GC_BBA_NET_PEERS 8u
#define GC_BBA_NET_MAX_JOINERS 7u
/* Of the host's seats, how many one IPv4 address may hold: a household of
 * four behind one router, and still three left for everyone else. */
#define GC_BBA_NET_SEATS_PER_ADDRESS 4u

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
/* A joiner whose hello was answered still sends one this often while its
 * frames flow: if the host forgot it (restarted, or its entry expired), the
 * host drops those frames and says nothing, so only a hello gets it back in.
 * Half the host's peer timeout, one small packet every five seconds. */
#define GC_BBA_NET_JOIN_REFRESH_MS (GC_BBA_NET_PEER_TIMEOUT_MS / 2u)
#define GC_BBA_NET_DROP_DETECT_MS 1000u
#define GC_BBA_NET_RETRY_INTERVAL_MS 2000u
#define GC_BBA_NET_MAX_RETRIES 30u

/* Receive poll interval in 60.75 MHz timebase ticks (~1.5 ms), fast window
 * after traffic, and ticks per millisecond (60.75 MHz = 60,750 ticks/ms). */
#define GC_BBA_NET_POLL_TICKS 91125u
#define GC_BBA_NET_POLL_FAST_MS 50u
#define GC_BBA_NET_TICKS_PER_MS 60750u

/* A joiner that sent the host's proof back, and one that sent a frame. */
#define GC_BBA_NET_PEER_PROVEN 1u
#define GC_BBA_NET_PEER_SENT_FRAME 2u

struct gc_bbanet_peer {
    uint8_t mac[6];
    uint8_t valid;
    uint8_t helloed;
    uint32_t ip;
    uint16_t port;
    uint16_t flags; /* GC_BBA_NET_PEER_* (host only) */
    uint32_t seq;
    uint32_t last_seen_ms;
};

struct gc_bbanet_table {
    struct gc_bbanet_peer entries[GC_BBA_NET_PEERS];
    uint32_t next_seq;
};

struct gc_bbanet_arp_entry {
    uint8_t mac[6];
    uint8_t ip[4];
    uint8_t valid;
    uint8_t contested; /* two consoles claimed the address: never answered here */
    uint32_t last_seen_ms;
};

struct gc_bbanet_arp_table {
    struct gc_bbanet_arp_entry entries[GC_BBA_NET_PEERS];
};

struct gc_bbanet_tx_slot {
    uint16_t len;
    uint16_t pad;
    uint8_t data[GC_BBA_MAX_FRAME];
};

struct gc_bbanet_tx_queue {
    struct gc_bbanet_tx_slot slots[GC_BBA_NET_TX_QUEUE_CAP];
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    uint32_t first_ms;
};

struct gc_bbanet_hello {
    uint8_t game_id[6];
    uint8_t disc_rev;
    uint8_t flags;
    uint8_t mac[6];
    uint8_t has_proof;
    uint8_t proof[GC_BBA_NET_PROOF_BYTES];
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
    uint8_t mac_pad[6];  /* Keep the fixed Dolphin counter offsets (docs/GCNET.md). */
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

    /* Stage 4b: measurement counters (appended; earlier offsets fixed). */
    uint32_t tx_dgrams;          /* UDP datagrams sent (SO_SENDTO >= 0) */
    uint32_t rx_dgrams;          /* UDP datagrams received (SO_RECVFROM >= 0) */
    uint32_t ios_send_calls;     /* IOS SO_SENDTO calls made by worker */
    uint32_t ios_recv_calls;     /* IOS SO_RECVFROM calls made by worker */
    uint32_t ios_recv_eagain;    /* IOS SO_RECVFROM calls returning EAGAIN */
    uint32_t tx_carried_frames;  /* Ethernet frames carried in sent datagrams */
    uint32_t rx_carried_frames;  /* Ethernet frames carried in received datagrams */
    uint32_t local_arp_replies;  /* ARP requests answered locally from peer table */

    /* Stage 4b: bundling queue, hello suppression, local ARP and poll backoff. */
    uint8_t tx_alarm[64] __attribute__((aligned(32)));
    uint32_t tx_alarm_set;
    uint32_t tx_flush_due;
    uint32_t bundle_hold_ms;     /* 0 disables hold; default GC_BBA_NET_BUNDLE_HOLD_MS */
    uint32_t join_acked;         /* joiner: 1 after host answered hello/frame since connect */
    uint32_t last_tx_to_host_ms; /* joiner: last datagram sent to host */
    uint32_t last_activity_ms;   /* last traffic sent or received (for poll backoff) */
    uint32_t idle_polls;         /* consecutive empty EAGAIN polls */
    uint32_t last_poll_ticks;    /* last armed poll interval in ticks */
    uint32_t peer_last_tx_ms[GC_BBA_NET_PEERS];
    uint8_t peer_tx_seen[GC_BBA_NET_PEERS];
    struct gc_bbanet_arp_table arp;
    struct gc_bbanet_tx_queue tx_q;
    /* A /dev/net/kd/request handle recovery opened but couldn't close yet
     * (its close would have had to wait for a late reply): closed at the
     * next try. -1: none. Last, so the counters the test harness reads at
     * fixed offsets stay where they are. */
    int32_t stale_kd;
    /* Netplay's state (gc_netplay.h) when this launch is a netplay one, else 0. */
    uint32_t netplay;
    uint32_t netmask;            /* LAN mode: the home network's; 0: unknown, sources not checked */
    uint8_t proof_key[8];        /* host: what this launch's proofs are made with */
    uint8_t proof[GC_BBA_NET_PROOF_BYTES]; /* joiner: the host's, while proof_left isn't 0 */
    uint32_t proof_left;
    uint32_t last_check_ms;      /* joiner: the last Check answered at once */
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

/* Encodes 1..max frames into a kind-2 bundle datagram (16-bit big-endian
 * frame length + bytes per frame). Returns total byte length or 0 on error. */
uint32_t gc_bbanet_encode_bundle(uint8_t* out, uint32_t out_max, const uint8_t* const* frames, const uint32_t* lens,
                                 uint32_t count);

/* Packs `count` frames as kind 0 when `count == 1`, or kind 2 when `count >= 2`. */
uint32_t gc_bbanet_pack_frames(uint8_t* out, uint32_t out_max, const uint8_t* const* frames, const uint32_t* lens,
                               uint32_t count);

/* Validates and decodes a kind-2 bundle datagram. Strictly bounds-checks
 * header, payload length, each frame length (14..1518), total consumed bytes,
 * and `1 <= count <= max_frames`. Sets `*out_count = 0` and returns 0 if
 * any check fails. */
int gc_bbanet_decode_bundle(const uint8_t* dgram, uint32_t dgram_len, const uint8_t** out_frames, uint32_t* out_lens,
                            uint32_t max_frames, uint32_t* out_count);

/* TX bundle queue helpers (pure C). */
void gc_bbanet_txq_reset(struct gc_bbanet_tx_queue* q);
int gc_bbanet_txq_push(struct gc_bbanet_tx_queue* q, const uint8_t* frame, uint32_t frame_len, uint32_t now_ms);
uint32_t gc_bbanet_txq_bundle_bytes(const struct gc_bbanet_tx_queue* q);
int gc_bbanet_txq_should_flush(const struct gc_bbanet_tx_queue* q, uint32_t bundle_hold_ms, uint32_t max_bytes,
                               uint32_t now_ms);

/* Whether a received datagram's source address may speak to this console at
 * all: any known one for the internet host (its Hellos decide), the host's
 * own for a joiner (never while the host's isn't known, `host_ip` 0), and
 * one of the home network's in LAN mode, where `netmask` 0 means it couldn't
 * be read and nothing is checked. A joiner doesn't look at the port: a
 * router may send the host's packets from another one than was typed. */
int gc_bbanet_source_ok(uint32_t mode, uint32_t src_ip, uint32_t host_ip, uint32_t local_ip, uint32_t netmask);

/* Encodes a hello datagram (kind 1) carrying game ID, revision and MAC.
 * Returns GC_BBA_NET_HELLO_DGRAM on success, or 0 on invalid inputs. */
uint32_t gc_bbanet_encode_hello(uint8_t* out, uint32_t out_max, const uint8_t game_id[6], uint8_t disc_rev,
                                const uint8_t mac[6]);

/* A joiner's hello: as above, saying that it answers a Check, and with the
 * host's proof at the end when `proof` isn't NULL (GC_BBA_NET_PROVEN_HELLO_DGRAM
 * bytes). */
uint32_t gc_bbanet_encode_join_hello(uint8_t* out, uint32_t out_max, const uint8_t game_id[6], uint8_t disc_rev,
                                     const uint8_t mac[6], const uint8_t* proof);

/* HalfSipHash-2-4 (Aumasson and Bernstein) with an 8-byte result. */
void gc_bbanet_hash(const uint8_t key[8], const uint8_t* data, uint32_t len, uint8_t out[8]);

/* The proof for a joiner at (ip, port) with this MAC: made again from the key
 * when it comes back, so a Check leaves nothing behind on the host. */
void gc_bbanet_make_proof(const uint8_t key[8], uint32_t ip, uint16_t port, const uint8_t mac[6],
                          uint8_t out[GC_BBA_NET_PROOF_BYTES]);

/* Encodes a Check (kind 5) for the joiner whose hello said `mac`. */
uint32_t gc_bbanet_encode_check(uint8_t* out, uint32_t out_max, const uint8_t proof[GC_BBA_NET_PROOF_BYTES],
                                const uint8_t mac[6]);

/* Validates a Check meant for `own_mac` and gives its proof. */
int gc_bbanet_decode_check(const uint8_t* dgram, uint32_t dgram_len, const uint8_t own_mac[6],
                           uint8_t out_proof[GC_BBA_NET_PROOF_BYTES]);

/* What the host does with an accepted hello from (src_ip, src_port). */
#define GC_BBA_NET_ANSWER_SEAT 0u   /* learn it, unproven */
#define GC_BBA_NET_ANSWER_PROVEN 1u /* learn it, proven */
#define GC_BBA_NET_ANSWER_CHECK 2u  /* send a Check and keep nothing */
uint32_t gc_bbanet_host_answer(const struct gc_bbanet_table* table, const struct gc_bbanet_hello* hello,
                               uint32_t src_ip, uint16_t src_port, uint32_t now_ms, const uint8_t key[8]);

/* Validates and decodes a hello datagram (kind 1), with or without a proof.
 * Returns 1 on success. */
int gc_bbanet_decode_hello(const uint8_t* dgram, uint32_t dgram_len, struct gc_bbanet_hello* out);

/* Checks whether a decoded hello matches our game ID and disc revision and
 * does not claim our own MAC. Returns 1 if valid, 0 if refused. */
int gc_bbanet_accept_hello(const struct gc_bbanet_hello* hello, const uint8_t game_id[6], uint8_t disc_rev,
                           const uint8_t own_mac[6]);

/* Returns 1 when a joiner should send a hello: on startup/reconnect, every
 * `interval_ms` while unacknowledged, or after `interval_ms` of no sent traffic. */
int gc_bbanet_joiner_needs_hello(uint32_t hello_tx, uint32_t force_hello, uint32_t join_acked, uint32_t now_ms,
                                 uint32_t last_hello_ms, uint32_t last_tx_to_host_ms, uint32_t interval_ms);

/* Returns 1 when the host should answer a joiner hello (first send to that
 * endpoint, or nothing sent to it for >= `interval_ms`). */
int gc_bbanet_host_needs_hello_reply(uint8_t peer_tx_seen, uint32_t last_tx_ms, uint32_t now_ms,
                                     uint32_t interval_ms);

/* Resets the peer table to empty. */
void gc_bbanet_table_reset(struct gc_bbanet_table* table);

/* Learns or refreshes the IPv4 address for a received unicast source MAC
 * in LAN mode. Replaces the oldest entry when all 8 slots are full. */
void gc_bbanet_learn(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip);

/* Records or refreshes a joiner in the host's peer table (up to `max_peers`,
 * typically GC_BBA_NET_MAX_JOINERS = 7). Refused: a new joiner when the table
 * is full or its address holds GC_BBA_NET_SEATS_PER_ADDRESS seats, a second
 * MAC from one (ip, port), and a MAC whose seat is still in use at another
 * (ip, port). Returns 1 if learned/refreshed, 0 if invalid or refused. */
int gc_bbanet_hub_learn(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                        uint16_t src_port, uint32_t now_ms, uint32_t max_peers);

/* Like gc_bbanet_hub_learn, and reports the slot index and whether
 * this is a newly taken seat (at an endpoint nothing was sent to yet). A
 * `proven` joiner that would be refused takes the seat in its way when the
 * joiner there neither sent a proof nor a frame yet. */
int gc_bbanet_hub_learn_ex(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                           uint16_t src_port, uint32_t now_ms, uint32_t max_peers, int proven, int* out_slot,
                           int* out_endpoint_changed);

/* Drops helloed peers silent for at least `timeout_ms`. Returns count dropped. */
uint32_t gc_bbanet_expire_peers(struct gc_bbanet_table* table, uint32_t now_ms, uint32_t timeout_ms);

/* Looks up a verified joiner matching `(src_mac, src_ip, src_port)` and
 * refreshes its `last_seen_ms`. Returns slot index (0..7), or -1 if unknown. */
int gc_bbanet_find_sender(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                          uint16_t src_port, uint32_t now_ms);

/* Evaluates hub routing for a frame and returns a bitmask of target joiner
 * slots (`bits 0..GC_BBA_NET_PEERS-1`) and local delivery flag. */
void gc_bbanet_hub_route_slots(const struct gc_bbanet_table* table, const uint8_t* frame, uint32_t frame_len,
                                 int sender_index, const uint8_t own_mac[6], int* out_deliver_local,
                                 uint32_t* out_slot_mask);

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

/* Returns 1 when `frame` is large enough for an Ethernet header and its
 * destination MAC matches `own_mac`. */
int gc_bbanet_is_to_own_mac(const uint8_t* frame, uint32_t frame_len, const uint8_t own_mac[6]);

/* Local ARP table & responder (pure C). Learns peer (MAC, IPv4) from accepted
 * incoming ARP packets (IPv4 frames only keep a known pair fresh) and answers
 * outgoing ARP requests for known active peers locally so broadcasts stay off
 * Wi-Fi. An address two consoles claim is left to the network to answer. */
void gc_bbanet_arp_reset(struct gc_bbanet_arp_table* table);
void gc_bbanet_arp_learn_frame(struct gc_bbanet_arp_table* table, const uint8_t* frame, uint32_t frame_len,
                               const uint8_t own_mac[6], uint32_t now_ms);
int gc_bbanet_arp_answer(const struct gc_bbanet_arp_table* table, const uint8_t* frame, uint32_t frame_len,
                         const uint8_t own_mac[6], uint32_t now_ms, uint32_t max_age_ms, uint8_t* out_reply,
                         uint32_t out_max, uint32_t* out_len);

/* Adaptive receive poll interval in 60.75 MHz ticks (1.5 ms during busy
 * windows, backing off up to 9 ms when idle). */
uint32_t gc_bbanet_poll_ticks(uint32_t now_ms, uint32_t last_activity_ms, uint32_t idle_polls);

#ifdef __cplusplus
}
#endif

#endif /* RIFTWII_GC_BBANET_H */

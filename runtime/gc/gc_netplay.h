/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_GC_NETPLAY_H
#define RIFTWII_GC_NETPLAY_H
#include <stdint.h>
#include "../netcrypt.h"
#ifdef __cplusplus
extern "C" {
#endif

#define GC_NET_WINDOW 32u
#define GC_NET_MAGIC 0x52574241u
#define GC_NET_BATCH 24u
#define GC_NET_DELAY_MAX 12u
#define GC_NET_BYTES (64u + GC_NET_BATCH * 53u)
#define GC_NET_INPUT 3u
#define GC_NET_SETUP 4u
#define GC_NET_INTERVAL 60u
#define GC_NET_CHECK_LAG 24u
typedef char gc_net_check_lag_bounds[(GC_NET_CHECK_LAG < GC_NET_INTERVAL && GC_NET_CHECK_LAG < GC_NET_WINDOW) ? 1 : -1];
#define GC_NET_SECOND 60750000u
#define GC_NET_TIMEOUT (10u * GC_NET_SECOND)
/* report.waiting/timeout when the stalled console has no player to name:
 * one that only watches, or a wait for a check rather than for input. */
#define GC_NET_SOMEONE 255u
#define GC_NET_HOST 1u
#define GC_NET_GUEST 2u

static inline uint32_t gc_net_word(const uint8_t* src) {
    return (uint32_t)src[0] << 24 | (uint32_t)src[1] << 16 | (uint32_t)src[2] << 8 | src[3];
}

/* Setup can recognize a peer that has entered the game without consuming
 * any controller data. The game still decodes and checks the full payload. */
static inline int gc_net_input_header(const uint8_t* packet, uint32_t size, uint32_t session,
                                      uint32_t sender, uint32_t delay) {
    return size >= 32u && size <= GC_NET_BYTES && gc_net_word(packet) == GC_NET_MAGIC &&
           packet[4] == 2 && packet[5] == GC_NET_INPUT && (uint32_t)packet[6] * 256 + packet[7] == size - 8 &&
           gc_net_word(packet + 8) == session && (packet[28] & 3u) == sender && (packet[29] & 15u) == delay &&
           (packet[31] & 3u) <= (sender == GC_NET_HOST ? 2u : 1u);
}

enum gc_net_option {
    GC_NET_TRAVEL, GC_NET_FAULT, GC_NET_AT, GC_NET_OUTAGE, GC_NET_LOSS, GC_NET_LAG,
    GC_NET_FIRST, GC_NET_SEATS, GC_NET_TOTAL, GC_NET_LINKS, GC_NET_SLACK, GC_NET_PEERS,
    GC_NET_KEYS = GC_NET_PEERS + 3 * 5,
    GC_NET_OPTIONS = GC_NET_KEYS + 3 * sizeof(struct net_link) / sizeof(uint32_t)
};

struct gc_net_pad {
    uint8_t data[40]; /* Four PADStatus records without error and padding. */
};

struct gc_net_sample {
    struct gc_net_pad pad;
    uint32_t reads;
};

struct gc_net_digest {
    uint32_t random[3], inputs, reads, count, logic, history;
};

/* A fixed-size flight recorder. The SD file is reserved before launch. */
struct gc_net_report {
    uint32_t frame, differences, waiting, timeout;
    struct gc_net_digest own, peer;
    uint8_t pads[180][20];
    struct { uint32_t frame, offset, bytes; } disc[32];
    char message[32];
};

struct gc_net_link {
    struct net_link protection;
    uint32_t ip, port, first, seats, session;
    uint32_t frame_mod;
    uint32_t received, ack, checkpoint, hash, verdict;
    struct gc_net_digest digest;
    struct gc_net_sample samples[GC_NET_WINDOW];
};

struct gc_netplay {
    uint32_t role, delay;
    uint32_t frame, sampled, received, ack, advertised;
    uint32_t hash_frame, hash, peer_frame, comparisons, mismatch;
    uint32_t completed, jitter, last_send, last_poll;
    uint32_t callback, random_word[3], seed;
    struct gc_net_pad live;
    struct gc_net_sample local[GC_NET_WINDOW], remote[GC_NET_WINDOW];
    uint32_t pending_read, direct_stream;
    uint32_t latency, urgent, compared, verdict, peer_verdict;
    char waiting_text[32], mismatch_text[32], timeout_text[32];
    uint32_t input_hash, read_hash, sector, saved;
    uint32_t fault_frame, fault, outage_ms, lose_every, attempts, outage_start;
    uint32_t waits, lag_ticks;
    uint32_t logic_word, history, held_frame, stopped, lag_start;
    struct gc_net_report report __attribute__((aligned(32)));
    uint32_t issued, finished;
    struct { uint32_t issue, offset, bytes, ready, delivery; } trace[512];
    struct { uint32_t frame, thread, ticks, progress; } gates[512];
    uint32_t retrace, thread, queues[512];
    uint32_t dvd_queue, destination, available;
    /* 1 while the read in flight lands in staging: a read bigger than the
     * staging buffer goes straight to the game's buffer, and only its
     * callback waits for release. */
    uint32_t staged;
    uint32_t sdk_end, executing_offset, poll_count;
    uint32_t first, seats, total, links;
    struct gc_net_link peers[3];
    struct gc_net_sample decoded[GC_NET_BATCH];
    /* For a stall whose console can't be named (GC_NET_SOMEONE). */
    char waiting_all_text[32], timeout_all_text[32];
    /* SDK fallback: only a thread can wait. Interrupt samplers leave
     * their input for the thread's next VIWaitForRetrace instead.
     * retrace_gate is set when a callback path gates on VIWaitForRetrace
     * rather than a game-loop update, keeping secondary threads out. */
    uint32_t sdk_input, interrupt_sampler, retrace_gate;
    /* Test harnesses only (written from outside through Dolphin): non-zero
     * holds the game at the gate before that update, past no time limit,
     * so every console can be compared at exactly the same point. Zero
     * lets it go on. Nothing on a console writes it. */
    volatile uint32_t test_hold;
    /* Synchronous calls may wake their caller before the update gate.
     * These hints never decide which reads enter the shared history. */
    uint32_t push, blocking_read, music_read, next_waiter;
    struct gc_net_waiter { uint32_t offset, bytes; } waiters[8];
    /* Background loads (Hudson's Mario Party engine). The game runs a
     * level's setup on the OS idle thread, which only gets time while the
     * game thread sleeps, so each console finishes in its own real time
     * while the game loop draws a loading wipe. The loader changes the
     * idle thread's "finished" value from 2 to GC_NET_LOAD_HELD; load_word
     * is that word. Each console counts the loads it has seen finish
     * (loads_seen) in its samples, and an update whose samples show a
     * load finished on every console writes 2 on all of them at once. */
    uint32_t load_word, loads_seen, loads_released;
    /* One-shot PADReset for local seats whose physical port stayed disabled in
     * EnabledBits after PADInit (games that only call PADReset when PADRead
     * reports PAD_ERR_NO_CONTROLLER, which gc_net_pads hides from the game). */
    uint32_t pad_reset, pad_reset_done;
    /* Set while the game thread is actually waiting inside gc_net_poll for
     * the read it just checked on. Only then may a completion alarm run the
     * callback early; two status checks in an update no longer let a later
     * read's callback interrupt the game at an arbitrary point in the same
     * update, which differed between consoles (Melee's title preload). */
    uint32_t poll_waiting;
    uint8_t staging[0x80000] __attribute__((aligned(32)));
    /* Periodic-alarm controller reader (gc_net_periodic_pad): the game's
     * real-time alarm keeps running its handler for loading and the other
     * per-tick work, while the handler's pad read admits one shared update
     * only when that update's agreed input is ready. On a tick that admits
     * nothing the handler's raw-queue push is skipped, so the queue holds
     * exactly one sample per agreed update. */
    uint32_t periodic, periodic_combined, periodic_ok, periodic_resolved;
    uint32_t periodic_active, periodic_paced, periodic_pushed;
    uint32_t periodic_sampled_for, periodic_sample_ok, periodic_start, periodic_handler;
    /* Netplay's own short alarm keeps the network job moving while the
     * game's handler or a storage job keeps the periodic tick from running. */
    uint32_t poll_queued;
    uint8_t poll_alarm[0x40] __attribute__((aligned(32)));
    /* Small-data slots of the game's two VI retrace callbacks and the
     * agreed update each last ran on. */
    uint32_t retrace_slot[2], retrace_frame[2];
    /* The agreed update whose retrace callbacks have run: a game loop that
     * waits for its callback to move a flag (Soulcalibur II) waits for this
     * instead (gcnative.cpp, find_gc_random_stir). */
    uint32_t retrace_done;
    /* A blocking loader can finish many reads between input samples. */
    uint32_t recorded;
    /* GC_NET_LOCAL_* kinds of disc file this game's reads leave to each
     * console, set by the loader from its per-game list (gc_net_local_files). */
    uint32_t local_files;
    struct gc_net_result { uint32_t offset, bytes, result; } results[4096];
    /* An update waits for the memory card's results (gc_net_card_due), and
     * the time of the last update. */
    uint32_t card_wanted, card_since;
};

/* A sleeping DVD caller cannot drain the queue. The release clock may
 * need several agreed updates before that caller can wake up. */
static inline int gc_net_periodic_can_advance(const struct gc_netplay* play) {
    return !play->periodic_paced || !play->periodic_pushed || play->pending_read;
}

static inline void gc_net_periodic_admit(struct gc_netplay* play) {
    /* Local queue state can delay admission, never veto an agreed pad. */
    play->periodic_ok = 1;
    if (play->periodic_combined && play->periodic_paced) play->periodic_pushed = 1;
}

int gc_net_join_callback(const uint32_t* code, uint32_t base, uint32_t queue);

/* A sample's read word carries two counts: the completed disc reads in
 * the low 24 bits and the finished background loads (mod 256) in the top
 * byte. Each is compared and merged on its own. */
#define GC_NET_READS_MASK 0x00ffffffu
#define GC_NET_LOAD_HELD 3u

static inline uint32_t gc_net_reads_of(uint32_t word) {
    return word & GC_NET_READS_MASK;
}

static inline uint32_t gc_net_loads_of(uint32_t word) {
    return word >> 24;
}

static inline uint32_t gc_net_read_word(uint32_t reads, uint32_t loads) {
    return (reads & GC_NET_READS_MASK) | ((loads & 0xffu) << 24);
}

/* 1 when load count a is behind b, allowing for the byte wrapping. */
static inline int gc_net_loads_behind(uint32_t a, uint32_t b) {
    return ((a - b) & 0x80u) != 0;
}

/* The lower of each count: what every console in the merge has done. */
static inline uint32_t gc_net_min_word(uint32_t a, uint32_t b) {
    const uint32_t reads = gc_net_reads_of(a) < gc_net_reads_of(b) ? gc_net_reads_of(a) : gc_net_reads_of(b);
    const uint32_t loads = gc_net_loads_behind(gc_net_loads_of(a), gc_net_loads_of(b)) ? gc_net_loads_of(a)
                                                                                       : gc_net_loads_of(b);
    return gc_net_read_word(reads, loads);
}

static inline uint32_t gc_net_latency(uint32_t minimum, uint32_t maximum) {
    /* Half the fastest RTT plus the whole observed spread, rounded up. The
     * host only takes up to the longest delay, so a slower link gets that one
     * and waits more often, rather than never connecting. */
    const uint32_t frames = 1 + (maximum - minimum / 2) / 1012500u;
    return frames < GC_NET_DELAY_MAX ? frames : GC_NET_DELAY_MAX;
}

/* Slack: the frames of controller delay added on top of the travel time.
 * They absorb late packets, and a third of them lets a datagram carry more
 * updates, so more slack is smoother but makes the controls feel later. The host picks it (`slack` in
 * netplay.txt) and sends it to every guest, so all consoles agree. Four is a
 * balance: 4 frames (67 ms) more delay, about 30 packets a second
 * (gc_net_period keeps two thirds of the slack for late packets). */
#define GC_NET_SLACK_DEFAULT 4u
#define GC_NET_SLACK_MAX 9u

static inline uint32_t gc_net_slack(uint32_t slack) {
    return slack >= 1u && slack <= GC_NET_SLACK_MAX ? slack : GC_NET_SLACK_DEFAULT;
}

static inline uint32_t gc_net_delay(uint32_t latency, uint32_t slack) {
    const uint32_t delay = latency + gc_net_slack(slack);
    return delay < GC_NET_DELAY_MAX ? delay : GC_NET_DELAY_MAX;
}

uint32_t gc_net_period(uint32_t delay, uint32_t latency);
void gc_net_record(struct gc_netplay* play, const uint8_t* pads);
void gc_net_read(struct gc_netplay* play, uint32_t offset, uint32_t bytes, uint32_t result);
void gc_net_complete_read(struct gc_netplay* play, uint32_t offset, uint32_t bytes, uint32_t result);
void gc_net_note_waiter(struct gc_netplay* play, uint32_t offset, uint32_t bytes);
int gc_net_take_waiter(struct gc_netplay* play, uint32_t offset, uint32_t bytes);
/* Per-game kinds of disc file read by each console on its own
 * (gc_netplay.local_files), on top of the media kinds every game has. */
#define GC_NET_LOCAL_DAT 1u /* .dat */
#define GC_NET_LOCAL_AFS 2u /* .afs (CRI archives) */
int gc_net_media_file(const uint8_t* fst, uint32_t size, uint32_t offset, uint32_t bytes, uint32_t local_files);
int gc_net_wait(struct gc_netplay* play, uint32_t elapsed);
uint32_t gc_net_missing_player(const struct gc_netplay* play);

/* Call with zeroed storage and a negotiated delay of 1..12. */
int gc_net_sample_input(struct gc_netplay* play);
int gc_net_ready(const struct gc_netplay* play);
int gc_net_release_read(const struct gc_netplay* play);
/* Whether a result of the memory card in slot A may reach the game now. The
 * card is served from memory, so it's ready at once on every console, and
 * the update after the game's request waits for the whole chain of results.
 * Between two updates it doesn't come: Mario Party 4 looked for it there,
 * and one console alone took a press on a save file. A game thread asleep
 * without an update for GC_NET_CARD_WAIT waits for the card itself,
 * at the same place on every console, and gets it then. Any other gets it at
 * its next update, unless a second passes without one: then it may be
 * looking for the card itself. While the drive reads (`reading`, until its
 * alarm has counted the read as finished) no time is long enough: each takes
 * its own, so its result goes to the game first. */
#define GC_NET_CARD_WAIT (GC_NET_SECOND / 15u)
int gc_net_card_due(const struct gc_netplay* play, uint32_t now, int asleep, int reading);
/* An update has begun: the next results wait for the one after it. */
void gc_net_card_done(struct gc_netplay* play, uint32_t now);
int gc_net_release_load(const struct gc_netplay* play);
void gc_net_pads(const struct gc_netplay* play, uint8_t* status);
uint32_t gc_net_encode_for(const struct gc_netplay* play, unsigned link, uint8_t* packet);
int gc_net_receive_from(struct gc_netplay* play, unsigned link, const uint8_t* packet, uint32_t size);

/* Opens a received packet in place. Returns the link it came in on, or
 * play->links when no link's key opens it. The key alone names the console:
 * its network can give it another outside port or address in the middle of a
 * game (a phone hotspot does), and the link then sends to wherever its newest
 * packet came from. The same rule as wnet_open_packet's for Wii games, which
 * says why that is safe. IOS can leave the port out (0). */
static inline unsigned gc_net_open(struct gc_netplay* play, uint32_t ip, uint32_t port, uint8_t* packet,
                                   uint32_t* size) {
    unsigned index;
    for (index = 0; index < play->links; ++index) {
        struct gc_net_link* const peer = &play->peers[index];
        const uint32_t plain = net_game_open(&peer->protection, packet, *size, GC_NET_MAGIC);
        if (!plain) continue;
        if (port) {
            peer->ip = ip;
            peer->port = port;
        }
        *size = plain;
        break;
    }
    return index;
}
void gc_net_capture(struct gc_netplay* play, const uint8_t* status);
uint32_t gc_net_send_limit(const struct gc_netplay* play);
void gc_net_checkpoint(struct gc_netplay* play, uint32_t hash);
int gc_net_check_blocks(const struct gc_netplay* play);
int gc_net_due(const struct gc_netplay* play, uint32_t elapsed);
uint32_t gc_net_resolve_word(uint32_t value, uint32_t small_data_base);
int gc_net_frame_gate(struct gc_netplay* play, uint32_t msr, uint32_t thread, uint32_t video_wait);
int gc_net_retrace_due(struct gc_netplay* play, uint32_t which);
uint32_t gc_net_pad_reset_mask(struct gc_netplay* play, uint32_t enabled, const uint8_t* status);

#ifdef __cplusplus
}
#endif
#endif

/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-game Wii netplay blob header, context, and state layout. */
#pragma once

#include <stdint.h>
#include "rtwnet.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RT_WNET_MAGIC 0x52574E54u         /* "RWNT" */
#define RT_WNET_VERSION 1u
#define RT_WNET_CONTEXT_MAGIC 0x52574E58u /* "RWNX" */
#define RT_WNET_CONTEXT_BYTES 164u

#define RT_WNET_FLAG_ACTIVE 0x01u
#define RT_WNET_FLAG_LOW_BW 0x02u
#define RT_WNET_FLAG_CLOCK 0x04u
#define RT_WNET_FLAG_DI_HOLD 0x08u

#define RT_WNET_DI_SLOTS 32u
#define RT_WNET_CKPT_INTERVAL 60u
#define WNET_PRE_CLOCK_SLOTS 4u

struct rt_wnet_header {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t context_offset;

    uint32_t hook_kpad, replay_kpad, continue_kpad;
    uint32_t hook_probe, replay_probe, continue_probe;
    uint32_t hook_unified, replay_unified, continue_unified;
    uint32_t hook_ioctl, replay_ioctl, continue_ioctl;
    uint32_t hook_ostime, replay_ostime, continue_ostime;
    uint32_t hook_ostick, replay_ostick, continue_ostick;
    uint32_t hook_ossystime, replay_ossystime, continue_ossystime;

    uint32_t complete_net;
    uint32_t complete_di;
};

struct rt_wnet_context {
    uint32_t magic;             /* RT_WNET_CONTEXT_MAGIC */
    uint32_t state;             /* MEM2 state pointer */
    uint32_t flags;             /* RT_WNET_FLAG_* */
    uint32_t role;              /* WNET_ROLE_HOST / WNET_ROLE_GUEST */
    uint32_t total_players;     /* 2..4 */
    uint32_t local_count;       /* 1..4 */
    uint32_t local_start;       /* 0 for host, host_count for guest */
    uint32_t delay;             /* lockstep delay in frames */
    uint32_t max_batch;         /* max idle frames batched before send */
    uint32_t peer_ip;           /* IPv4 address (host order, matching Dolphin/libogc) */
    uint32_t peer_port;         /* UDP port (host order) */
    int32_t socket;             /* bound nonblocking UDP socket */
    int32_t net_fd;             /* /dev/net/ip/top fd */
    uint32_t kpad_status_bytes; /* 132, 176, 192, ... */
    uint32_t kpad_takes_error;  /* 1 if internal KPADRead takes err+takes_err */
    uint32_t ioctlv_async;      /* game's IOS_IoctlvAsync for /dev/net/ip/top */
    uint32_t retrace_count_ptr; /* address of VI retraceCount word, 0 if unavailable */
    uint32_t ticks_per_frame;   /* timebase ticks per frame (60750000 / 60 = 1012500) */
    uint32_t clock_seed_hi;     /* agreed 64-bit OSGetTime seed high word */
    uint32_t clock_seed_lo;     /* agreed 64-bit OSGetTime seed low word */
    uint32_t rng_addrs[4];      /* optional watched game RNG words for 60-frame checkpoints */
    uint32_t fault_type;        /* 0 none, 1 RNG bias, 2 hold read extra frame */
    uint32_t fault_frame;       /* frame to trigger test fault */
    uint32_t loss_mod;          /* discard every Nth TX packet when != 0 */
    uint32_t outage_frame;      /* drop TX/RX starting at frame */
    uint32_t outage_frames;     /* outage duration in frames */
    uint32_t complete_net;      /* wnet_complete_net code address */
    uint32_t complete_di;       /* wnet_complete_di code address */
    uint32_t kpad_connect;
    uint32_t kpad_stride;
    uint32_t extension_table;
    uint32_t extension_offset;
    uint32_t local_port;
    uint32_t watcher_count;
    uint32_t watcher_ips[WNET_MAX_WATCHERS];
    uint32_t watcher_ports[WNET_MAX_WATCHERS];
};

struct rt_wnet_di_slot {
    uint8_t state; /* 0=free, 1=inflight, 2=held */
    uint8_t pad[3];
    int32_t result;
    uint32_t cb;
    uint32_t arg;
    uint32_t done_frame;
};

struct rt_wnet_state {
    /* 32-byte aligned DMA buffers FIRST so every DMA buffer starts on a 32-byte line. */
    uint8_t tx_buf[WNET_MAX_PACKET_BYTES]; /* 512 bytes */
    uint8_t rx_buf[WNET_MAX_PACKET_BYTES]; /* 512 bytes */
    uint32_t tx_params[16];                /* 64 bytes */
    uint32_t rx_params[8];                 /* 32 bytes */
    uint32_t rx_from[8];                   /* 32 bytes */
    uint32_t vec[16];                      /* 64 bytes (IOSIoctlVec pairs) */

    struct wnet_sync sync;
    struct wnet_frame_slot cur_slot;
    struct wnet_seat_input prev_seats[WNET_MAX_SEATS];

    uint32_t initialized;
    uint32_t gate_started;
    uint32_t stopped;
    uint32_t desynced;
    uint32_t cur_frame;
    uint32_t main_thread;
    uint32_t chan_seen_mask;
    uint32_t gate_vi;
    uint32_t last_gate_tb;
    uint32_t ticks_per_sec;
    uint32_t in_sampler;
    uint32_t in_wnet;

    /* Nonblocking async IOS_IoctlvAsync completion state. */
    volatile uint32_t net_done;
    volatile int32_t net_res;

    /* /dev/di completion tracking (count-in-the-input rule). */
    uint32_t local_reads_completed;
    uint32_t reads_released;
    struct rt_wnet_di_slot di_slots[RT_WNET_DI_SLOTS];

    /* Checkpoints and diagnostics (readable live from Dolphin memory). */
    uint32_t ckpt_checked;
    uint32_t last_ckpt_frame;
    uint32_t last_local_digest;
    uint32_t last_peer_digest;
    uint32_t desync_frame;
    uint32_t desync_local[WNET_CKPT_WORDS];
    uint32_t desync_peer[WNET_CKPT_WORDS];
    struct wnet_ckpt pending_local_ckpt;
    uint32_t has_pending_local_ckpt;
    struct wnet_ckpt pending_peer_ckpt;
    uint32_t has_pending_peer_ckpt;
    struct wnet_ckpt last_local_ckpt;
    uint32_t has_last_local_ckpt;

    /* Bandwidth & stall counters. */
    uint32_t bw_window_start_frame;
    uint32_t bw_tx_pkts_prev;
    uint32_t bw_tx_bytes_prev;
    uint32_t bw_rx_pkts_prev;
    uint32_t bw_rx_bytes_prev;
    uint32_t last_tx_pps;
    uint32_t last_tx_bps;
    uint32_t last_rx_pps;
    uint32_t last_rx_bps;
    uint32_t stall_count;
    uint32_t total_tx_attempts;
    uint32_t fault_injected;
    uint32_t outage_start_tb;
    uint8_t announced[WNET_MAX_SEATS];
    struct wnet_watch_peer watchers[WNET_MAX_WATCHERS];
    uint32_t watch_last_ack_tb;
    /* Test harnesses only (written from outside through Dolphin): non-zero
     * holds the game at the gate before that frame, past the dead-peer
     * timeout, so two consoles can be compared at exactly the same frame.
     * Zero lets it go on. Nothing on a console writes it. */
    volatile uint32_t test_hold;
    uint32_t sweep_caller;
    /* Virtual game-thread clock: advances a small fixed step on every
     * OSGetTime/OSGetTick call so a busy-wait ends between two controller
     * gates, and never runs behind the agreed frame clock. Cleared at launch;
     * the first live call starts it at the agreed seed. */
    uint32_t virtual_time_lo;
    uint32_t virtual_time_hi;
    /* Before the first controller gate there is no agreed frame yet, but
     * games seed their random numbers (and time their start-up) from the
     * clock. The main thread's reads advance the shared virtual clock above;
     * each other thread gets its own fixed-step counter so a sound or
     * display read cannot shift the main thread's sequence, and its own
     * sequence is a fixed function of how many times that thread read. */
    uint32_t pre_clock_thread[WNET_PRE_CLOCK_SLOTS];
    uint32_t pre_clock_lo[WNET_PRE_CLOCK_SLOTS];
    uint32_t pre_clock_hi[WNET_PRE_CLOCK_SLOTS];
};

/* The game clock advances only when the game thread reads it, and the game
 * calls OSGetTime/OSGetTick in the same order on both consoles, so one fixed
 * step per call stays identical on both. A busy-wait on OSGetTick therefore
 * finishes after a fixed number of reads instead of spinning on a frame
 * counter that only moves at KPADRead. */
static inline uint32_t wnet_clock_step(uint32_t ticks_per_frame) {
    const uint32_t step = ticks_per_frame / 256u;
    return step != 0u ? step : 1u;
}

static inline uint64_t wnet_clock_read(struct rt_wnet_state* state, uint64_t seed, uint32_t frame,
                                       uint32_t ticks_per_frame) {
    uint64_t virtual_time = ((uint64_t)state->virtual_time_hi << 32) | (uint64_t)state->virtual_time_lo;
    const uint64_t frame_time = seed + (uint64_t)frame * (uint64_t)ticks_per_frame;
    const uint64_t advanced = virtual_time + (uint64_t)wnet_clock_step(ticks_per_frame);
    virtual_time = advanced > frame_time ? advanced : frame_time;
    state->virtual_time_lo = (uint32_t)virtual_time;
    state->virtual_time_hi = (uint32_t)(virtual_time >> 32);
    return virtual_time;
}

/* A held read whose agreed release never came (the main thread is blocked
 * inside a load, so no controller gate runs) is let go once four VI frames
 * have passed since the last gate. Also used by the controller read hooks so
 * this escape works with the shared clock switched off. */
static inline int wnet_stale_di_ready(uint32_t vi, uint32_t gate_vi) {
    return (uint32_t)(vi - gate_vi) >= 4u;
}

/* A pre-gate read from a thread other than the main one: its own counter,
 * started at the agreed seed like the main clock and advanced one fixed step
 * per call. Returns seed on the first read, matching wnet_clock_read. */
static inline uint64_t wnet_clock_read_side(struct rt_wnet_state* state, uint64_t seed, uint32_t ticks_per_frame,
                                            uint32_t thread) {
    uint32_t slot;
    uint32_t empty = WNET_PRE_CLOCK_SLOTS;
    for (slot = 0u; slot < WNET_PRE_CLOCK_SLOTS; ++slot) {
        if (state->pre_clock_thread[slot] == thread) {
            uint64_t value = ((uint64_t)state->pre_clock_hi[slot] << 32) | (uint64_t)state->pre_clock_lo[slot];
            value += (uint64_t)wnet_clock_step(ticks_per_frame);
            state->pre_clock_lo[slot] = (uint32_t)value;
            state->pre_clock_hi[slot] = (uint32_t)(value >> 32);
            return value;
        }
        if (empty == WNET_PRE_CLOCK_SLOTS && state->pre_clock_thread[slot] == 0u) empty = slot;
    }
    if (empty == WNET_PRE_CLOCK_SLOTS) {
        /* All slots taken: answer the main clock without advancing it. */
        return ((uint64_t)state->virtual_time_hi << 32) | (uint64_t)state->virtual_time_lo;
    }
    state->pre_clock_thread[empty] = thread;
    state->pre_clock_lo[empty] = (uint32_t)seed;
    state->pre_clock_hi[empty] = (uint32_t)(seed >> 32);
    return seed;
}

/* Galaxy 2 can start another complete controller sweep before the next
 * retrace after a network wait. A separate HOME watcher (Mario Kart Wii)
 * reading channel zero again is not the start of another sweep. */
static inline int wnet_starts_sweep(const struct rt_wnet_state* state, uint32_t channel, uint32_t caller) {
    const uint32_t all_channels = (1u << WNET_MAX_SEATS) - 1u;
    return channel == 0u && state->chan_seen_mask == all_channels && caller == state->sweep_caller;
}

#ifdef __cplusplus
}
#endif

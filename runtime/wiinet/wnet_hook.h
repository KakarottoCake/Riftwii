/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* In-game Wii netplay blob header, context, and state layout. */
#pragma once

#include <stdint.h>
#include "rtppc.h"
#include "rtwnet.h"
#include "netcrypt.h"
#include "wnet_layout.h" /* the marks, RT_WNET_VERSION, RT_WNET_CONTEXT_BYTES */

#ifdef __cplusplus
extern "C" {
#endif

#define RT_WNET_FLAG_ACTIVE 0x01u
#define RT_WNET_FLAG_LOW_BW 0x02u
#define RT_WNET_FLAG_CLOCK 0x04u
#define RT_WNET_FLAG_DI_HOLD 0x08u

#define RT_WNET_DI_SLOTS 32u
#define RT_WNET_CKPT_INTERVAL 60u
#define RT_WNET_CHECK_LAG WNET_CHECK_LAG
/* A waiting console sends again this often: both can be waiting for the
 * same lost packet, and nobody has a new input to send then. At four frames
 * rooms on poor Wi-Fi stood still for up to twice as long in tools/wiinet_sim.cpp. */
#define RT_WNET_RESEND_FRAMES 1u

/* Capture at exactly the old update, but give the report time to travel.
 * Even a peer ahead by the maximum delay cannot replace it before this gate. */
static inline uint32_t wnet_check_due(uint32_t frame, int watcher) {
    const uint32_t lag = watcher ? 0u : RT_WNET_CHECK_LAG;
    if (frame <= lag || (frame - lag) % RT_WNET_CKPT_INTERVAL) return 0u;
    return frame - lag;
}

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
    uint32_t hook_scfind, replay_scfind, continue_scfind;
    uint32_t hook_asyncend, replay_asyncend, continue_asyncend;
    uint32_t hook_loaddone, replay_loaddone, continue_loaddone;
    uint32_t hook_motor, replay_motor, continue_motor;
    uint32_t hook_beat, replay_beat, continue_beat;
    uint32_t hook_spkctrl, replay_spkctrl, continue_spkctrl;
    uint32_t hook_sendstream, replay_sendstream, continue_sendstream;
    uint32_t hook_canstream, replay_canstream, continue_canstream;
    uint32_t hook_spkenabled, replay_spkenabled, continue_spkenabled;
    uint32_t hook_leave, replay_leave, continue_leave;
    uint32_t hook_scene, replay_scene, continue_scene;
    uint32_t hook_info, replay_info, continue_info;
    uint32_t hook_motion, replay_motion, continue_motion;
    uint32_t hook_ipc, replay_ipc, continue_ipc;
    uint32_t hook_gravity, replay_gravity, continue_gravity;
    uint32_t hook_force, replay_force, continue_force;
    uint32_t hook_read, replay_read, continue_read;
    uint32_t hook_format, replay_format, continue_format;
    uint32_t hook_retrace;
    uint32_t movie_picture; /* wnet_on_movie_picture, called by the game itself */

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
    uint32_t draw_queue;        /* OSThreadQueue GXDrawDone sleeps on, 0 if unknown */
    uint32_t fault_frame;       /* a test: the checkpoints are wrong from this frame on, 0xFFFFFFFF never */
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
    uint32_t unified_bytes;
    uint32_t retrace_queue;   /* OSThreadQueue VIWaitForRetrace sleeps on, 0 if unknown */
    uint32_t os_sleep_thread; /* the game's OSSleepThread, set only with the two above */
    uint32_t gx_reset_start;  /* the SDK's graphics reset code (wnet_clock_reset_read), */
    uint32_t gx_reset_bytes;  /* 0 if it wasn't found */
    uint32_t ipc_log_read;    /* where the IOS call log's clock read returns to (wnet_clock_ipc_read), 0: no log */
    uint32_t kpad_read;       /* the game's KPADRead (wnet_in_kpad) */
};

struct rt_wnet_di_slot {
    uint8_t state; /* 0=free, 1=inflight, 2=held, WNET_DI_EARLY, WNET_DI_COMMAND */
    uint8_t pad[3];
    int32_t result;
    uint32_t cb;
    uint32_t arg;
    uint32_t done_frame;
    uint32_t seq; /* start order: reads go back oldest first */
    uint32_t word;  /* where a disc read begins, in words */
    uint32_t bytes; /* its size; 0 for anything else */
};

/* A read begun before the first update. There is no agreed count to hold it
 * for, so it goes back to the game as it ends; the game's clock reads and
 * the first update wait for it instead (wnet_wait_early_reads). */
#define WNET_DI_EARLY 3u

/* Another command, to the drive or to the Wii's file system, followed only
 * for game_loads_in_small_reads. The SDK sends the drive one before each read
 * and starts the read when it is answered, so until then a read the game has
 * asked for doesn't show; the game also waits for the file system's answers
 * when it makes its save. (Commands from 0x100 up are the power button's and
 * others that stay open for good.) */
#define WNET_DI_COMMAND 4u

/* The slots in any of `states` (a bit for each): 1 and 2 are the reads begun
 * since the first update that the game doesn't have back yet. */
static inline uint32_t wnet_reads_out(const struct rt_wnet_di_slot* slots, uint32_t states) {
    uint32_t i, out = 0u;
    for (i = 0u; i < RT_WNET_DI_SLOTS; ++i) {
        const uint8_t state = ((const volatile struct rt_wnet_di_slot*)slots)[i].state;
        if (state != 0u && (states & (1u << state)) != 0u) ++out;
    }
    return out;
}

/* Whether the game is in a long load: a read was out at 60 updates or more,
 * with few in between that had none. Music read during play is out for a
 * few updates a second and never gets there. Counted once per update, from
 * what the game itself did, so it's the same on every console. */
#define WNET_LOAD_STARTS 60u
#define WNET_LOAD_MOST 120u
static inline int wnet_long_load(uint32_t* loading, uint32_t reads_out) {
    const int was = (*loading & 0x100u) != 0u;
    uint32_t count = *loading & 0xFFu;
    if (reads_out != 0u) count += count < WNET_LOAD_MOST ? 1u : 0u;
    else count = count > 2u ? count - 2u : 0u;
    const int is = count != 0u && (was || count >= WNET_LOAD_STARTS);
    *loading = count | (is ? 0x100u : 0u);
    return is && reads_out != 0u;
}

/* With no update for `quiet` retraces, four or more: whether the game thread
 * sleeps until a read comes back. It also sleeps for the graphics chip
 * (GXDrawDone) and for the next picture (VIWaitForRetrace), at the end of any
 * long frame. A read that happened to end right then went back to the game,
 * on the other console only at the agreed update, so a load could end on
 * different updates (seen in Mario Super Sluggers, at both waits). The
 * graphics chip never waits for a read. A game may wait for a read by looking
 * once a picture: that shows once the first such wait seen since the last
 * update (`picture_wait`) is four retraces ago. It is seen when a read ends
 * and when the clock is read, as a read that ends in the first four retraces
 * always had to wait for. */
#define WNET_QUIET_RETRACES 4u
static inline int wnet_sleeps_for_read(const struct rt_wnet_context* c, uint32_t queue, uint32_t now, uint32_t quiet,
                                       uint32_t* picture_wait) {
    if (queue == c->draw_queue) return 0;
    if (queue != c->retrace_queue) return 1;
    if (now - *picture_wait >= quiet) *picture_wait = now; /* that one was before the last update */
    return now - *picture_wait >= WNET_QUIET_RETRACES;
}

/* In the retrace interrupt: whether the game has done what it can for now. No
 * thread is `running`, and its own is `waiting` for the retrace (not for the
 * graphics chip, which ends at any time; the thread that decodes a movie waits
 * for retraces too, and doesn't count), or all sleep until a read comes back
 * at an update. That shows after three retraces with it out and no rest
 * (`waits` counts them): a read can be out in the background while the game
 * draws, which never takes that long. A read that ends by itself
 * (WNET_DI_EARLY, WNET_DI_COMMAND) goes on. */
static inline int wnet_at_rest(const struct rt_wnet_di_slot* slots, uint32_t running, uint32_t waiting,
                               uint32_t* waits) {
    uint32_t i, held = 0u;
    for (i = 0u; i < RT_WNET_DI_SLOTS; ++i) {
        const uint8_t state = ((const volatile struct rt_wnet_di_slot*)slots)[i].state;
        if (state >= WNET_DI_EARLY) return 0;
        held |= state;
    }
    if (running != 0u) return 0;
    if (waiting != 0u) {
        *waits = 0u;
        return 1;
    }
    *waits = held != 0u ? *waits + 1u : 0u;
    return *waits > 3u;
}

/* A busy wait on the clock with clock sync on: the game's clock is frame
 * time and moves only at an update, and Excite Truck's loading screen waits
 * for it to move without reading the controllers, so it waited forever. Once
 * the game thread has read the clock this many times since the last update,
 * the read itself makes the next update (after the next retrace). A normal
 * frame reads the clock a few dozen times at most; the count, not the
 * retraces, picks the read, so both consoles make that update at the same
 * point in the game's code, and the time stays frame time. */
#define WNET_CLOCK_SPIN_READS 1000u
/* For game_loads_in_small_reads: while it loads a level, Donkey Kong Country
 * Returns goes through all its files each frame and reads the clock before
 * each, to stop after a few milliseconds and begin again in the next frame.
 * At 1,000 the clock moved on by a frame inside that round, so it never got
 * to the end and the clouds before the level stayed for good. */
#define WNET_CLOCK_SPIN_READS_MANY 20000u

/* The game thread asking whether a background job is done (Super Mario
 * Galaxy and Galaxy 2's FunctionAsyncExecutor::isEnd, polled every frame while its
 * start-up archives load on another thread). How many updates the job takes
 * depends on each console's spare time, so the real answer can turn true at
 * different updates. Each job the game asks about gets a slot in the order it
 * first asks, the same on every console as long as the answers match; this
 * console marks the slot once it has seen the job done, the mark travels in
 * the input (wnet_agreed_reads), and the answer is yes only at the update
 * every console's mark has reached. A yes frees the slot; it is taken again
 * only once the agreed marks show it clear, so an old mark can't answer for
 * a new job. More jobs than slots wait for one to free. Asking again about
 * a job after its yes takes a slot again and waits one more agreement (one
 * netplay delay). The answer also waits for this console's own job, which a
 * watching console needs: its agreed marks are the players', and it sends
 * none of its own, so it remembers an agreement it saw until its own job is
 * done instead of losing it when the players clear their marks. */
#define WNET_ASYNC_SLOTS 8u
#define WNET_ASYNC_WATCH_SHIFT 8u
static inline int wnet_async_answer(uint32_t names[WNET_ASYNC_SLOTS], uint32_t* local_mask, uint32_t name,
                                         int local_done, uint32_t agreed_mask, int watcher) {
    uint32_t i, slot = WNET_ASYNC_SLOTS, bit, watch_bits;
    if (name == 0u) return local_done;
    watch_bits = *local_mask >> WNET_ASYNC_WATCH_SHIFT;
    for (i = 0u; i < WNET_ASYNC_SLOTS; ++i) {
        if (names[i] == name) {
            slot = i;
            break;
        }
        if (slot == WNET_ASYNC_SLOTS && names[i] == 0u && (agreed_mask & (1u << i)) == 0u &&
            (!watcher || (watch_bits & (1u << i)) == 0u))
            slot = i;
    }
    if (slot == WNET_ASYNC_SLOTS) return 0;
    bit = 1u << slot;
    names[slot] = name;
    if (local_done) *local_mask |= bit;
    if (watcher && (agreed_mask & bit) != 0u) *local_mask |= bit << WNET_ASYNC_WATCH_SHIFT;
    if (!local_done) return 0;
    if ((agreed_mask & bit) == 0u && (!watcher || (watch_bits & bit) == 0u)) return 0;
    names[slot] = 0u;
    *local_mask &= ~(bit | (bit << WNET_ASYNC_WATCH_SHIFT));
    return 1;
}

/* A clock read with interrupts off that must stay real: the clock wrapper
 * (outer, the SDK's __OSGetSystemTime, which calls OSGetTime and is what the
 * alarm code calls), and the plain read the wrapper makes next, which *inner
 * marks. */
static inline int wnet_clock_alarm_read(uint32_t* inner, uint32_t outer) {
    if (!outer && !*inner) return 0;
    *inner = outer;
    return 1;
}

/* A clock read by the SDK's graphics reset (GXAbortFrame, and the same code
 * in its shutdown), told by the address it returns to. It holds the graphics
 * chip in reset for 50 ticks, under a microsecond, and waits on the clock for
 * that by the plain clock read (os_get_system_time), with interrupts off.
 * Shared time stands still between updates, so the reset lasted for 1000 reads
 * and a whole network update ran inside it, with interrupts let in. New Super
 * Mario Bros. Wii goes through it between the HOME menu and the Wii Menu, and
 * a real Wii went black twice out of two on that way; with these reads on the
 * real clock it left twice out of two (a recorder on its SD Gecko showed them
 * just before OSReturnToMenu, with shared play still on). Nothing else happens
 * in these reads. They don't count toward an update either: how many there are
 * depends on each console's own speed, so counting them would move the
 * consoles' updates apart. */
static inline int wnet_clock_reset_read(const struct rt_wnet_context* c, uint32_t caller) {
    return caller - c->gx_reset_start < c->gx_reset_bytes;
}

/* The clock read a newer SDK makes to note each call to IOS in its log. It
 * keeps the real clock and doesn't count toward an update. How many calls
 * there are differs between consoles: the file server reads the SD card
 * through them, and a tester's nearly full card took about 5,800 to find a
 * free cluster when Wii Play: Motion saved a chosen Mii. That made 6 updates
 * on the host alone. An update can't run there either: the call to IOS is
 * half made, with interrupts off (in Dolphin its answer never came). */
static inline int wnet_clock_ipc_read(const struct rt_wnet_context* c, uint32_t caller) {
    return c->ipc_log_read != 0u && caller == c->ipc_log_read;
}

/* The clock and disc-hold hooks that can actually run after installation,
 * as the two policy bits every console must share. The alarm wrapper must
 * install for clock release: without it the SDK's alarm reads the plain
 * clock hook with interrupts off and would get shared netplay time. Holding
 * disc reads also needs its ioctl hook, and a clock hook to release them. */
static inline uint32_t wnet_effective_policy(uint32_t flags, int wrapper_installed, int hold_installed) {
    uint32_t policy = flags & (RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD);
    if (!wrapper_installed) policy &= ~(RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD);
    if (!hold_installed) policy &= ~RT_WNET_FLAG_DI_HOLD;
    return policy;
}

static inline int wnet_clock_read_updates(uint32_t* reads, uint32_t many) {
    if (++*reads < (many ? WNET_CLOCK_SPIN_READS_MANY : WNET_CLOCK_SPIN_READS)) return 0;
    *reads = 0u;
    return 1;
}

struct wnet_music_span {
    uint32_t start_word;
    uint32_t bytes;
};

#define RT_WNET_MUSIC_SPANS 512u

#define WNET_PRE_CLOCK_SLOTS 16u
struct wnet_pre_clock {
    uint32_t thread; /* OSThread address, 0 for a free slot */
    uint32_t reads;
    uint32_t frame; /* the update of the newest read, once play has begun */
    uint32_t masked; /* reads in a row with interrupts off, before play */
};

struct wnet_endpoint {
    uint32_t ip;
    uint16_t port;
    struct net_link link;
};

/* Motion Plus, for a game whose library has it (riftwii/motionplus.hpp),
 * after the state. The owner's console lets the game's library work out the
 * rotation in the seat's own work block, where the game's calls for that
 * seat (center the direction) land on every console; the result is shared
 * like the buttons. */
#define WNET_BUSY_THREADS 4u
#define WNET_LEAD_MOST 7u    /* updates to spare, as much as a vote on the delay can say */
#define WNET_LOWER_AFTER 5u    /* checks, so seconds, before a first step below the measured delay; each retreat */
#define WNET_LOWER_LAST 60u    /* doubles it, up to here. Chosen in tools/wiinet_sim.cpp. */
#define WNET_LATE_COSTS 3u     /* checks taken back by one that had less to spare */
#define WNET_RECENT_CHECKS 30u /* below that delay, WNET_RECENT_WAITS of these with a wait is too often */
#define WNET_RECENT_WAITS 6u
#define WNET_PAUSE_FRAMES 4u   /* TV refreshes from one update to the next: this many is a load, not a slow scene */
struct wnet_motion_state {
    struct wnet_motion ring[WNET_RING_FRAMES * WNET_MAX_SEATS];
    struct wnet_motion local[WNET_MAX_SEATS];
    uint32_t work_pointer;    /* where the game keeps its library's work pointer */
    uint32_t channel_bytes;   /* one channel's part of the work */
    uint32_t ready_offset;    /* in it: a write to the Remote finished */
    uint32_t result_offset;   /* the rotation's place in the KPAD status */
    uint32_t kpad_block;      /* KPAD's per-channel block */
    uint32_t kpad_stride;
    uint32_t wanted_offset;   /* in it: the mode the library puts the channel's own Remote in (a byte) */
    uint32_t callback_offset; /* in it: the library's "mode changed" callback, muted */
    /* What the game writes instead of those two, by seat (the loader points
     * its calls here): a channel's own Remote can be another player's. */
    uint32_t game_cb[WNET_MAX_SEATS];
    uint8_t asked[WNET_MAX_SEATS];
    uint8_t changing[WNET_MAX_SEATS];   /* the game was told a change began */
    uint32_t measuring_offset;
};

/* One request to IOS, a cache line of its own. `done` once IOS answered. */
struct wnet_request {
    uint32_t vec[6];           /* IOSIoctlVec pairs */
    volatile uint32_t done;
    volatile int32_t result;
};

/* One packet on its way out: IOS's until the request is done. */
struct wnet_send {
    uint8_t buf[WNET_MAX_PACKET_BYTES + 32]; /* tag, sequence and DMA alignment */
    uint32_t params[16];
    struct wnet_request request;
};
#define WNET_SENDS 3u /* a host's packets of one update, one for each other player */

struct rt_wnet_state {
    /* 32-byte aligned DMA buffers FIRST so every DMA buffer starts on a 32-byte line. */
    struct wnet_send sends[WNET_SENDS];
    uint8_t rx_buf[WNET_MAX_PACKET_BYTES + 32];
    uint32_t rx_params[8];                 /* 32 bytes */
    uint32_t rx_from[8];                   /* 32 bytes */
    /* Sends and a receive can be with IOS at the same time, also while the
     * game runs on: rx_* belong to IOS until this one is done. */
    struct wnet_request rx;

    /* What the game's library gives for one local Remote, the newest first. */
    uint8_t readings[WNET_KPAD_ASKED * WNET_KPAD_SAMPLE_BYTES] __attribute__((aligned(4)));

    struct wnet_sync sync;
    struct wnet_frame_slot cur_slot;
    struct wnet_seat_input prev_seats[WNET_MAX_SEATS];

    uint32_t gate_started;
    volatile uint32_t stopped;
    uint32_t desynced;
    uint32_t cur_frame;
    uint32_t main_thread;
    uint32_t busy_threads[WNET_BUSY_THREADS]; /* never waited for again until seen asleep (wnet_settle_threads) */
    uint32_t chan_seen_mask;
    uint32_t gate_vi;
    uint32_t last_gate_tb;
    uint32_t released_tb;  /* when the last update was let through */
    uint32_t ticks_per_sec;
    uint32_t in_sampler;
    uint32_t in_wnet;

    uint32_t next_send;        /* the slot of `sends` for the next packet */
    uint32_t rx_waiting;       /* `rx` was left with IOS; its answer is read at the next poll */

    /* /dev/di completion tracking (count-in-the-input rule). */
    uint32_t local_reads_completed;
    uint32_t reads_released;
    uint32_t reads_started;
    volatile uint32_t settle_started; /* freeze watch only, time base or zero outside the wait */
    struct rt_wnet_di_slot di_slots[RT_WNET_DI_SLOTS];

    /* Checkpoints and diagnostics (readable live from Dolphin memory). */
    uint32_t last_ckpt_frame;
    uint32_t last_quarter;
    uint32_t own_pressure;
    uint32_t next_change;  /* the host's decision for its next report */
    uint32_t quiet_checks;
    uint32_t base_delay;
    uint32_t fixed_delay;
    uint32_t lead_goal;    /* updates to spare, on both ends together, before the delay goes below base_delay; 0: never */
    uint32_t lead;         /* the fewest updates the others' input was early by since the last vote (wnet_note_lead) */
    uint32_t lower_after;  /* checks with that much to spare before the next step down */
    uint32_t recent_waits; /* a bit per check: somebody waited in it */
    uint32_t own_lead;     /* `lead` as this console voted it */
    uint32_t early_checks;
    uint32_t pauses;       /* a bit per check, the newest lowest: this console's game stood still in it */
    uint32_t any_pause;    /* the host's: and anybody's */
    struct wnet_ckpt last_local_ckpt;
    uint32_t has_last_local_ckpt;

    uint32_t picture_wait; /* wnet_sleeps_for_read */
    uint8_t announced[WNET_MAX_SEATS];
    struct wnet_watch_peer watchers[WNET_MAX_WATCHERS];
    uint32_t watch_last_ack_tb;
    /* Test harnesses only (written from outside through Dolphin): non-zero
     * holds the game at the gate before that frame, past the dead-peer
     * timeout, so two consoles can be compared at exactly the same frame.
     * Zero lets it go on. Nothing on a console writes it. */
    volatile uint32_t test_hold;
    uint32_t sweep_caller;
    uint32_t clock_reads;      /* game-thread clock reads since the last update */
    uint32_t wnet_thread;      /* the thread in_wnet belongs to (its clock reads are netplay's own) */
    /* Clock reads before the first update, one count per thread:
     * each read moves that thread's clock one fixed
     * step, so how the threads take turns can't change what any of them
     * sees. After the first update only background threads keep stepping
     * per read (wnet_clock_step); the game thread follows the agreed
     * updates. */
    struct wnet_pre_clock pre_clock[WNET_PRE_CLOCK_SLOTS];
    /* Set by the clock wrapper (the SDK's __OSGetSystemTime) called with
     * interrupts off, which is the alarm code: the plain read it makes next
     * stays real too, as the alarm interrupt checks against the real clock. */
    uint32_t sys_inner;
    /* The game's background jobs it asks about (wnet_async_answer), and
     * which of them this console has seen done. */
    uint32_t async_names[WNET_ASYNC_SLOTS];
    /* Watching consoles keep the agreements they saw while their own job was
     * not done yet in the next eight bits, so their later completion can
     * still answer yes; this mask is not sent by a watcher. */
    uint32_t async_local;
    struct wnet_ckpt previous_local_ckpt;
    struct wnet_ckpt peer_ckpts[2][WNET_MAX_PEERS];
    /* The game's WPAD connect and extension callbacks for a guest's own
     * physical channels, saved when netplay mutes their native events. */
    uint32_t native_connect_cb[WNET_MAX_SEATS];
    uint32_t native_ext_cb[WNET_MAX_SEATS];
    /* The game's WPADGetInfoAsync callbacks, told at the next update. */
    uint32_t info_cb[WNET_MAX_SEATS];
    uint32_t speaker_cb[WNET_MAX_SEATS]; /* the same for WPADControlSpeaker */
    uint8_t connected_at[WNET_MAX_SEATS]; /* the update each Remote connected at (its low byte) */
    uint8_t raw_bytes[WNET_MAX_SEATS]; /* set by the game, independent of the physical Remote */
    uint32_t pending_music;
    /* Playing links first, followed by the watchers. Keep their keys in
     * the game's state allocation rather than in the code reservation. */
    struct wnet_endpoint endpoints[WNET_MAX_PEERS + WNET_MAX_WATCHERS];
    uint32_t single_remote_sweep;
    uint32_t connected_sweep; /* game_polls_connected_remotes */
    uint32_t last_channel;    /* the channel read last, for the same */
    uint32_t retrace_work;   /* the game's own retrace callback, behind wnet_hook_retrace */
    uint32_t retrace_waits;  /* wnet_at_rest */
    uint32_t retrace_busy;   /* in retrace_work: an interrupt, but the game's own code */
    uint32_t first_waiting;  /* the SDK's look at the drive's queue (find_first_waiting_read), or 0 */
    uint32_t movie_reading;  /* where the movie player notes that a read is on its way, a word after
                              * the one for a read that failed (find_movie_player) */
    uint32_t announce_early; /* game_loads_until_remote_connects */
    uint32_t small_reads;    /* game_loads_in_small_reads */
    uint32_t loading;        /* wnet_long_load */
    /* Only the spans present in the final disc file table follow the state. */
    uint32_t music_count;
    int16_t tempo_offset;
    int16_t beat_offset;
    struct wnet_music_span* music;
    struct wnet_stats stats __attribute__((aligned(32)));
    char stats_path[64] __attribute__((aligned(32)));
    uint32_t stats_open;
    uint32_t stats_write;
    uint32_t stats_close;
    uint32_t poll_ioctlv; /* the game's IOS_Ioctlv; 0: background threads are not waited for (wnet_settle_threads) */
    uint32_t ios_ioctl; /* the game's IOS_Ioctl, 0 when not found */
    /* A second socket for wnet_change_socket, not bound yet, as IOS's bind
     * request: the socket, 1 (it has an address), the address in IOS's 8-byte
     * form (any address, this console's port) and room for a longer one. */
    uint32_t spare_ready;
    uint32_t spare_bind[9] __attribute__((aligned(32)));
    char network_path[32];
    struct wnet_motion_state* motion; /* null for a game without Motion Plus */
    uint32_t history_saved;
};

/* The host's playing position in samples is sent in steps of about 32 ms, so
 * that it doesn't cost every update a word. */
#define WNET_MUSIC_STEP 1024u

/* The work's header before the first channel: two words. */
#define WNET_MOTION_WORK_HEADER 8u

/* What to tell the game about its request for a Motion Plus mode, as the
 * library does from an interrupt: 0 when a change begins, 1 when the Remote
 * is in the mode it asked for, -1 for nothing new. */
static inline int32_t wnet_motion_news(uint8_t* changing, uint8_t wanted, uint8_t mode, int connected) {
    if (!connected) {
        *changing = 0u;
        return -1;
    }
    if ((mode != wanted) == (*changing != 0u)) return -1;
    *changing = mode != wanted;
    return mode == wanted;
}

/* Threads that timed out stay exempt until observed asleep. Use the
 * same last free slot as the original scan. An address is present at
 * most once, so a match ends the search. */
static inline int wnet_thread_needs_wait(struct rt_wnet_state* st, uint32_t thread, int ready, int give_up) {
    uint32_t* slot;
    uint32_t* free_slot = 0;
    for (slot = st->busy_threads; slot < st->busy_threads + WNET_BUSY_THREADS; ++slot) {
        if (*slot == thread) {
            if (!ready) *slot = 0;
            return 0;
        }
        if (*slot == 0u) free_slot = slot;
    }
    if (!ready || thread == st->main_thread) return 0;
    if (give_up && free_slot) *free_slot = thread;
    return 1;
}

/* Called with interrupts off. Keep the state pointer valid for callbacks
 * that IOS still owns, but never wait for another shared update. */
static inline int wnet_disable_sync(struct rt_wnet_context* context, struct rt_wnet_state* state) {
    if (!(context->flags & RT_WNET_FLAG_ACTIVE)) return 0;
    context->flags = 0u;
    state->stopped = 1u;
    state->gate_started = 0u;
    return 1;
}

/* The virtual seats before the first controller sweep: every seat the
 * session owns starts connected in the neutral rest pose, the same frame
 * 0 the first KPADRead would show. A game that polls WPADProbe before
 * KPADRead would otherwise see the physical controller result (none on a
 * watch-only console) and stop before the gate ever starts. */
/* The pose of a Remote that can't be read just now, connected and at rest.
 * It keeps the Nunchuk or Classic Controller it had: a Remote is busy for a
 * moment whenever its data format is set, and Mario Strikers Charged sets it
 * by the extension it sees. Shown a bare Remote for that moment, some updates
 * later it asked for a bare one's format, which made the Remote busy again:
 * it went round for good, and no button got through. */
static inline void wnet_rest_pose(struct wnet_seat_input* out, const struct wnet_seat_input* previous) {
    uint8_t device = WNET_DEV_CORE;
    if (previous && (previous->dev_type == WNET_DEV_FREESTYLE || previous->dev_type == WNET_DEV_CLASSIC))
        device = previous->dev_type;
    for (uint32_t index = 0; index < sizeof(*out); ++index) ((uint8_t*)out)[index] = 0u;
    out->dev_type = device;
    out->acc_y = -32;
    if (device == WNET_DEV_FREESTYLE) out->fs_acc_y = -32;
}

static inline void wnet_seed_startup_slot(struct wnet_frame_slot* slot, uint32_t total_players) {
    for (uint32_t seat = 0; seat < WNET_MAX_SEATS; ++seat) {
        struct wnet_seat_input* in = &slot->seats[seat];
        for (uint32_t i = 0; i < sizeof(*in); ++i) ((uint8_t*)in)[i] = 0;
        if (seat < total_players) {
            in->dev_type = WNET_DEV_CORE;
            in->wpad_err = 0;
            in->acc_y = -32;
        } else {
            in->dev_type = WNET_DEV_NONE;
            in->wpad_err = -1;
        }
    }
}

/* Seed the cleared state before handoff so the game doesn't need to
 * carry the one-time setup code in its 32 KiB. */
static inline int wnet_prepare_state(const struct rt_wnet_context* context, struct rt_wnet_state* state,
                                     uint32_t ticks_per_sec) {
    struct wnet_seat_map map;
    if (!wnet_seat_map_init(&map, context->role, context->total_players, context->local_count,
                            context->local_start) || context->watcher_count > WNET_MAX_WATCHERS) return 0;
    const uint32_t flags = (context->flags & RT_WNET_FLAG_LOW_BW) ? WNET_FLAG_LOW_BW : 0u;
    wnet_sync_init(&state->sync, &map, context->delay, context->max_batch, flags);
    wnet_seed_startup_slot(&state->cur_slot, context->total_players);
    for (uint32_t seat = 0; seat < WNET_MAX_SEATS; ++seat) {
        state->prev_seats[seat].dev_type = WNET_DEV_NONE;
        state->prev_seats[seat].wpad_err = -1;
    }
    const uint32_t seed = context->delay ? context->delay - 1u : WNET_NO_FRAME;
    for (uint32_t index = 0; index < context->watcher_count; ++index) {
        struct wnet_watch_peer* watcher = &state->watchers[index];
        watcher->ip = context->watcher_ips[index];
        watcher->port = (uint16_t)context->watcher_ports[index];
        watcher->active = 1u;
        watcher->ack_frame = seed;
        watcher->last_sent_frame = seed;
    }
    state->ticks_per_sec = ticks_per_sec;
    state->base_delay = context->delay;
    state->lead = WNET_LEAD_MOST;
    state->lower_after = WNET_LOWER_AFTER;
    /* What stays the same in every request to IOS is set once, here, to keep
     * the code small. No per-call flags (the second word of the parameters,
     * 0): a real Wii's IOS refuses a send that carries flag 4
     * (SO_MSG_NONBLOCK, -63 EOPNOTSUPP), though Dolphin accepts it. The
     * loader already made the sockets non-blocking with fcntl. */
    for (unsigned slot = 0u; slot < WNET_SENDS; ++slot) {
        struct wnet_send* const send = &state->sends[slot];
        send->params[2] = 1u; /* it has an address */
        send->request.vec[3] = 40u;
        send->request.done = 1u;
    }
    state->rx.vec[1] = 8u;
    state->rx.vec[3] = sizeof(state->rx_buf);
    state->rx.vec[5] = 8u;
    state->rx.done = 1u;
    return 1;
}

static inline int32_t wnet_probe_seat(const struct wnet_frame_slot* slot, uint32_t total_players, int32_t chan,
                                      uint32_t* type) {
    const struct wnet_seat_input* seat;
    if (chan < 0 || chan >= (int32_t)total_players) return -1; /* WPAD_ERR_NO_CONTROLLER */
    seat = &slot->seats[chan];
    if (seat->dev_type == WNET_DEV_NONE || seat->wpad_err != 0) {
        return (int32_t)seat->wpad_err != 0 ? (int32_t)seat->wpad_err : -1;
    }
    if (type != 0) *type = (uint32_t)seat->dev_type;
    return 0;
}

/* Two checkpoints can fall in the 64-frame input history. A retry for
 * the earlier one must neither evict the later one nor replace it. */
static inline struct wnet_ckpt* wnet_checkpoints(struct rt_wnet_state* state, uint32_t frame) {
    return state->peer_ckpts[(frame / RT_WNET_CKPT_INTERVAL) & 1u];
}

static inline void wnet_receive_checkpoint(struct rt_wnet_state* state, unsigned peer,
                                           const struct wnet_ckpt* checkpoint) {
    const uint32_t next = state->last_ckpt_frame + RT_WNET_CKPT_INTERVAL;
    if (checkpoint->frame == next || checkpoint->frame == next + RT_WNET_CKPT_INTERVAL)
        wnet_checkpoints(state, checkpoint->frame)[peer] = *checkpoint;
}

static inline int wnet_checkpoints_ready(struct rt_wnet_state* state, uint32_t frame) {
    const struct wnet_ckpt* reports = wnet_checkpoints(state, frame);
    for (unsigned peer = 0; peer < state->sync.peer_count; ++peer) {
        if (reports[peer].frame != frame) return 0;
    }
    return 1;
}

/* Compares this console's last checkpoint with the others' for the same frame. */
static inline void wnet_check_checkpoint(struct rt_wnet_state* st, uint32_t frame) {
    const struct wnet_ckpt* lc = &st->last_local_ckpt;
    const struct wnet_ckpt* reports = wnet_checkpoints(st, frame);
    st->last_ckpt_frame = frame;
    for (unsigned peer = 0; peer < st->sync.peer_count; ++peer) {
        const struct wnet_ckpt* pc = &reports[peer];
        unsigned word = 0;
        if (pc->frame != frame) continue; /* only after a stop: it didn't arrive in time */
        while (word < WNET_CKPT_WORDS && lc->words[word] == pc->words[word]) ++word;
        if (word == WNET_CKPT_WORDS && lc->digest == pc->digest) continue;
        st->desynced = 1u;
        st->stats.reason = WNET_END_OUT_OF_STEP;
        st->stats.reason_frame = frame;
        for (word = 0; word < WNET_CKPT_WORDS; ++word) {
            st->stats.own_words[word] = lc->words[word];
            st->stats.other_words[word] = pc->words[word];
        }
        break;
    }
}

/* Another console went silent. Saves what was sent to the first other one and
 * what came from it: beside that console's own record it shows whose packets
 * got lost, and whether IOS still took and answered them. (Two testers' Mario
 * Super Sluggers ended this way after 2 and 21 minutes, and nothing told
 * why.) A send IOS never answered keeps the -1 of wnet_submit. The packets
 * no link could open are counted in other_words[2] as they come
 * (wnet_open_packet). */
static inline void wnet_note_network(struct rt_wnet_state* st) {
    const struct net_link* const link = &st->endpoints[0].link;
    st->stats.own_words[0] = link->sent;
    st->stats.own_words[1] = (uint32_t)st->sends[0].request.result;
    st->stats.other_words[0] = link->received;
    st->stats.other_words[1] = (uint32_t)st->rx.result;
}

/* A disc read that failed (1 is the drive's "transfer complete"). The game's
 * disc library asks for it again and tells nobody, so it goes back at once and
 * only the one that works counts. Counted like the others, a single failed
 * read on one console left its game a read behind for good: in Mario Super
 * Sluggers it waited in a loading screen that the other had left, and netplay
 * ended 10 seconds later. */
static inline int wnet_read_failed(const struct rt_wnet_di_slot* slot, int32_t result) {
    return slot->bytes != 0u && result != 1;
}

/* `slot` is held for a read that no other console finished in 10 seconds: this
 * console's game made one more. It is about to go back to the game here
 * alone. Taken out of both counts, the next read ends at the same update
 * everywhere again; left in this console's, the others would get theirs
 * before this one has it. If theirs was only slow, they do the same later.
 * Interrupts are off. */
static inline void wnet_note_extra_read(struct rt_wnet_state* st, const struct rt_wnet_di_slot* slot) {
    --st->local_reads_completed;
    --st->reads_released; /* wnet_hand_over counts it */
    if (st->stats.extra_reads++ != 0u) return;
    st->stats.extra_frame = st->cur_frame;
    st->stats.extra_word = slot->word;
    st->stats.extra_bytes = slot->bytes;
}

/* Another console stopped. If it was the first to see that they are out of
 * step, this one hasn't come to that check yet: make it now, so that both
 * save the updates before it. */
static inline void wnet_check_after_stop(struct rt_wnet_state* state) {
    const uint32_t frame = state->last_local_ckpt.frame;
    if (state->stats.reason != WNET_END_PEER_LEFT || !state->has_last_local_ckpt) return;
    if (frame > state->last_ckpt_frame) wnet_check_checkpoint(state, frame);
}

/* At the gate, before any wait: how many of the next updates already have
 * everybody's input. The delay is chosen before the game from a short
 * measurement plus a margin, and every update of it holds each press back;
 * what the others' input is early by is what the connection doesn't need. */
static inline void wnet_note_lead(struct rt_wnet_state* state) {
    uint32_t early = 0u; /* of this update and the next ones; having this one's is no lead yet */
    while (early <= state->lead) {
        const struct wnet_frame_slot* slot = wnet_sync_get_slot(&state->sync, state->cur_frame + early);
        if (slot == 0 || !slot->remote_ready) break;
        ++early;
    }
    if (early <= state->lead) state->lead = early ? early - 1u : 0u;
}

/* At the gate: `ticks` since the last update was let through. A game that
 * loads stands still for longer than any delay makes up for, and then every
 * console waits, each for another. Taken for a bad connection, that kept the
 * delay up for good (a tester's Wii Sports Resort: from 10 to 16). */
static inline void wnet_note_pause(struct rt_wnet_state* state, uint32_t ticks, uint32_t ticks_per_frame) {
    if (ticks >= ticks_per_frame * WNET_PAUSE_FRAMES) state->pauses |= 1u;
}

/* Checks without a wait anywhere before the delay comes down one frame. */
#define RT_WNET_QUIET_CHECKS 120u

/* Freeze the report once, so retransmissions cannot change it: a guest says
 * whether it waited, the host sends what the last check decided. */
static inline void wnet_vote_delay(struct rt_wnet_state* state) {
    const uint32_t waits = state->stats.quarter - state->last_quarter;
    state->last_quarter = state->stats.quarter;
    /* Below the measured delay a single wait counts. */
    const uint32_t many = state->sync.delay < state->base_delay ? 1u : 3u;
    state->own_pressure = waits >= many ? WNET_PKT_RAISE : 0u;
    state->last_local_ckpt.change = state->sync.map.role == WNET_ROLE_HOST ? state->next_change
                                    : (state->pauses & 1u)                 ? WNET_PKT_PAUSED
                                    : state->own_pressure                  ? state->own_pressure
                                                                           : state->lead << WNET_PKT_LEAD_SHIFT;
    state->pauses <<= 1;
    state->next_change = 0u;
    state->own_lead = state->lead;
    state->lead = WNET_LEAD_MOST;
}

static inline uint32_t wnet_bits(uint32_t value) {
    uint32_t count = 0u;
    for (; value != 0u; value &= value - 1u) ++count;
    return count;
}

/* Too little delay makes every console wait, each for another. A console
 * that is loading or drawing a heavy scene is waited for but never waits
 * itself, and more delay would hold back every press without helping: the
 * simulator went from 5 frames to 16 on one console's slow 20 seconds. Long after the last wait the delay
 * comes back down; below the one the connection was measured for only while
 * everybody's input keeps arriving early (lead_goal). */
static inline void wnet_decide_delay(struct rt_wnet_state* state, const struct wnet_ckpt* reports) {
    uint32_t waiting = state->own_pressure != 0u;
    uint32_t least = WNET_LEAD_MOST;
    uint32_t paused = (state->pauses >> 1) & 1u; /* wnet_vote_delay moved it up */
    if (state->fixed_delay) return;
    for (unsigned peer = 0; peer < state->sync.peer_count; ++peer) {
        const uint32_t vote = reports[peer].change;
        const uint32_t lead = vote & WNET_PKT_RAISE ? 0u : vote >> WNET_PKT_LEAD_SHIFT;
        paused |= vote == WNET_PKT_PAUSED;
        waiting += vote == WNET_PKT_RAISE;
        if (lead < least) least = lead;
    }
    /* The others run out of input a little later, maybe in the next check. */
    state->any_pause = state->any_pause << 1 | paused;
    if (state->any_pause & 3u) return;
    /* A console that only waits for a slower one: that one has everybody's
     * input early, so between them there is as much to spare as before. */
    const uint32_t late = waiting != 0u && state->own_lead + least < state->lead_goal;
    if (waiting != 0u) state->quiet_checks = 0u;
    else ++state->quiet_checks;
    /* Below the measured delay: one console's inputs can be early while the
     * other's are just in time, so what counts is both together. A step
     * down takes an update from each. Waits undo it at once, and the next
     * try waits twice as long. */
    state->recent_waits = (state->recent_waits << 1 | late) & ((1u << WNET_RECENT_CHECKS) - 1u);
    if (state->sync.delay < state->base_delay && wnet_bits(state->recent_waits) >= WNET_RECENT_WAITS) {
        state->next_change = WNET_PKT_RAISE;
        state->recent_waits = 0u;
        state->early_checks = 0u;
        state->lower_after = state->lower_after < WNET_LOWER_LAST / 2u ? state->lower_after * 2u : WNET_LOWER_LAST;
        return;
    }
    /* A check that wasn't early takes back a few that were. */
    if (state->own_lead + least >= state->lead_goal) ++state->early_checks;
    else state->early_checks -= state->early_checks < WNET_LATE_COSTS ? state->early_checks : WNET_LATE_COSTS;
    if (waiting > state->sync.peer_count) {
        state->next_change = WNET_PKT_RAISE;
    } else if (state->lead_goal != 0u && state->early_checks >= state->lower_after && state->sync.delay > 1u) {
        state->next_change = WNET_PKT_LOWER;
        state->early_checks = 0u;
    } else if (state->quiet_checks >= RT_WNET_QUIET_CHECKS && state->sync.delay > state->base_delay) {
        state->next_change = WNET_PKT_LOWER;
        state->quiet_checks = 0u;
    }
}

/* Called once, only after every report for this frame passed comparison.
 * No guest can cross the gate without the host's explicit decision. */
static inline void wnet_apply_delay(struct rt_wnet_state* state, uint32_t frame) {
    struct wnet_sync* sync = &state->sync;
    const struct wnet_ckpt* reports = wnet_checkpoints(state, frame);
    uint32_t change = reports[0].change;
    if (sync->map.role == WNET_ROLE_WATCH) return;
    if (sync->map.role == WNET_ROLE_HOST) {
        change = state->last_local_ckpt.change;
        wnet_decide_delay(state, reports);
    }
    if (change == WNET_PKT_LOWER && sync->delay > 1u) {
        /* The next update's input was already sent: wnet_input_due. */
        --sync->delay;
        sync->max_batch = 1u; /* every update goes out at once from here on */
        return;
    }
    if (change != WNET_PKT_RAISE || sync->delay >= WNET_MAX_DELAY) return;
    const uint32_t target = sync->latest_local_frame;
    const struct wnet_frame_slot* last = wnet_sync_get_slot(sync, target);
    if (!last || !last->local_ready) {
        state->stopped = 1u;
        return;
    }
    wnet_sync_record_local(sync, target + 1u, last->seats + sync->map.local_start, last->local_reads);
    ++sync->delay;
}

/* After the delay drops, one update's target already has its input. Never
 * read the controllers for it again: the others may have used what was sent. */
static inline int wnet_input_due(const struct wnet_sync* sync, uint32_t target) {
    return sync->latest_local_frame == WNET_NO_FRAME || target > sync->latest_local_frame;
}

static inline const struct wnet_ckpt* wnet_watch_checkpoint(const struct rt_wnet_state* state, uint32_t ack) {
    if (ack == WNET_NO_FRAME) ack = 0u;
    if (state->previous_local_ckpt.frame > ack) return &state->previous_local_ckpt;
    if (state->has_last_local_ckpt && state->last_local_ckpt.frame > ack) return &state->last_local_ckpt;
    return 0;
}

/* Whether code at `address` is the SDK's KPAD library, which is linked as
 * one piece around KPADRead. */
static inline int wnet_in_kpad(uint32_t kpad_read, uint32_t address) {
    return address - (kpad_read - 0x4000u) < 0x8000u;
}

/* The synchronized axes are in 32nds of a g. Raw Wii Remote samples use
 * 104 counts per g and different axes (rtdeliver_put_acc). */
#define WNET_COUNTS_PER_G 104

/* A stick or trigger in a raw report, from the shared one. The shared one is
 * what the game's KPAD library made of the raw one: nothing up to `rest`,
 * then `span` more for 128 of ours, a full push (32 of 34 game programs hold
 * the pairs 60 and 308 for a Classic Controller's stick, 15 and 71 for a
 * Nunchuk's). Turned back the same way, so that a light push isn't lost. */
static __attribute__((noinline)) int32_t wnet_raw_axis(int32_t value, int32_t rest, int32_t span) {
    if (value == 0) return 0;
    return value * span / 128 + (value < 0 ? -rest : rest);
}

/* Whether the game itself reads through WPAD, not its KPAD library or ours. */
static inline int wnet_game_call(const struct rt_wnet_context* c, const struct rt_wnet_state* st, uint32_t caller) {
    return !st->in_sampler && !wnet_in_kpad(c->kpad_read, caller);
}

/* WPADRead can be the only way to reach the first KPADRead. Use the
 * startup seats as soon as sync is active, just like WPADProbe. */
static inline int wnet_wpad_shared(const struct rt_wnet_context* c, const struct rt_wnet_state* st) {
    return (c->flags & RT_WNET_FLAG_ACTIVE) && !st->stopped;
}

/* The game's report is as big as the format it asked for on `chan`, shared
 * or not. Each family has buttons, acceleration and pointer variants. A
 * later device's size isn't known here: WNET_RAW_UNKNOWN. 0: never asked. */
#define WNET_RAW_UNKNOWN 1u
#define WNET_RAW_FORMATS 9u /* 0 to 8: a bare Remote, a Nunchuk, a Classic Controller */
static inline void wnet_note_format(struct rt_wnet_state* st, int32_t chan, uint32_t format) {
    const uint32_t family = format / 3u;
    if ((uint32_t)chan >= WNET_MAX_SEATS) return;
    st->raw_bytes[chan] = family == 0u ? 42u : family == 1u ? 50u : family == 2u ? 54u : WNET_RAW_UNKNOWN;
}

/* Whether the Remote on `phys` takes the format the game asked for on the
 * seat it plays (noted for that seat already: it can be the same channel).
 * Not when the game put the Remote's own channel in a later device's format:
 * that channel is read as it is, on every console, so its Remote stays as the
 * game set it. If the game asked for none on the Remote's channel, its report
 * there is the shortest one (format 0) from now on, whatever the Remote sends
 * once sharing stops. */
static inline int wnet_move_format(struct rt_wnet_state* st, int32_t phys) {
    if (st->raw_bytes[phys] == WNET_RAW_UNKNOWN) return 0;
    if (st->raw_bytes[phys] == 0u) st->raw_bytes[phys] = 42u;
    return 1;
}

static __attribute__((noinline)) void wnet_copy_bytes(uint8_t* to, const uint8_t* from, uint32_t bytes) {
    while (bytes-- != 0u) *to++ = *from++;
}

/* WPADRead after sharing stopped. The Remote on a channel can still be in the
 * format another seat asked for on it, whose longer report would run past
 * the game's: `native` (the game's own WPADRead) fills a buffer with room
 * for any, and the game gets the `bytes` it has room for. A shorter one
 * leaves the rest of the game's as it was, as WPADRead does. */
typedef void (*wnet_read_fn)(int32_t chan, uint8_t* status);
#define WNET_REPORT_ROOM 256u /* PAD_WPAD_ROOM */
static inline void wnet_read_native(int32_t chan, uint8_t* status, uint32_t bytes, wnet_read_fn native) {
    uint8_t report[WNET_REPORT_ROOM];
    if (bytes < 42u) bytes = 0u; /* never asked for, or a size we don't know: the game's own */
    wnet_copy_bytes(report, status, bytes);
    native(chan, bytes ? report : status);
    wnet_copy_bytes(status, report, bytes);
}

/* An acceleration in the counts and on the axes of the raw report. */
static __attribute__((noinline)) void wnet_put_raw_acc(uint8_t* counts, const int8_t* acc) {
    wnet_put_be16(counts, (uint16_t)(-acc[0] * WNET_COUNTS_PER_G / 32));
    wnet_put_be16(counts + 2, (uint16_t)(acc[2] * WNET_COUNTS_PER_G / 32));
    wnet_put_be16(counts + 4, (uint16_t)(-acc[1] * WNET_COUNTS_PER_G / 32));
}

static __attribute__((noinline)) void wnet_raw_sample(uint8_t* status, uint32_t bytes,
                                                      const struct wnet_seat_input* seat) {
    const int8_t* const sticks = (const int8_t*)seat + offsetof(struct wnet_seat_input, stick_x);
    const uint32_t plugged_in = wnet_ext_bytes(seat->dev_type);
    uint32_t axis;
    wnet_zero(status, bytes);
    wnet_put_be16(status, seat->hold);
    wnet_put_raw_acc(status + 2, (const int8_t*)seat + offsetof(struct wnet_seat_input, acc_x));
    status[40] = seat->dev_type;
    if (plugged_in == WNET_EXT_CLASSIC && bytes >= 54u) {
        wnet_put_be16(status + 42, seat->cl_hold);
        for (axis = 0u; axis < 4u; ++axis)
            wnet_put_be16(status + 44 + axis * 2u, (uint16_t)wnet_raw_axis(sticks[axis], 60, 250));
        status[52] = (uint8_t)wnet_raw_axis(seat->l_trig, 30, 76);
        status[53] = (uint8_t)wnet_raw_axis(seat->r_trig, 30, 76);
    }
    if (plugged_in == WNET_EXT_NUNCHUK && bytes >= 50u) {
        wnet_put_raw_acc(status + 42, (const int8_t*)seat + offsetof(struct wnet_seat_input, fs_acc_x));
        for (axis = 0u; axis < 2u; ++axis) status[48 + axis] = (uint8_t)wnet_raw_axis(sticks[axis], 15, 57);
    }
}

/* The game's report of a shared seat. One that can't be read has zeros, as
 * the game's own WPADRead gives: left as they were, the last buttons would
 * stay held, and a buffer on the stack could differ between consoles. */
static inline void wnet_read_seat(const struct rt_wnet_context* c, const struct rt_wnet_state* st, int32_t chan,
                                  uint8_t* status, uint32_t bytes) {
    const int32_t error = wnet_probe_seat(&st->cur_slot, c->total_players, chan, 0);
    if (bytes < 42u) bytes = 42u;
    if (error) {
        wnet_zero(status, bytes);
        status[40] = WNET_DEV_NONE;
        status[41] = (uint8_t)error;
        return;
    }
    const struct wnet_seat_input* const seat = &st->cur_slot.seats[chan];
    wnet_raw_sample(status, bytes, seat);
    if (seat->dpd_valid) wnet_put_dots(status + 8, seat);
}

/* A Motion Plus report's state: that something is plugged into it, and that
 * this report has its part. Wii Sports Resort's archery takes the Nunchuk's
 * motion only from the readings whose raw report says so. */
#define WNET_RAW_MOTION_STATE 54u
#define WNET_RAW_MOTION_PLUGGED_IN 0x41u
static inline void wnet_unified_sample(uint8_t* status, uint32_t bytes, const struct wnet_seat_input* seat) {
    uint32_t device;
    wnet_raw_sample(status, bytes, seat);
    device = status[40]; /* as the sample has it now: shorter code than from the seat */
    /* 6 and 7. The devices after them never have the Motion Plus format, so
     * no game looks at their state; leaving them out does not fit. */
    if (device > 5u) status[WNET_RAW_MOTION_STATE] = WNET_RAW_MOTION_PLUGGED_IN;
    /* Last: a 56-byte report, from before the Motion Plus, has its format
     * where the longer ones have that state. */
    status[bytes - 2] = wnet_data_format_for(device, 0);
}

/* The SDK fills in as many samples as the game asks for, up to the 16 it
 * keeps itself, so all of them are set here too. Donkey Kong Country Returns
 * asks for one per reading KPADRead gave it and looks for shakes in each:
 * with only the first one set, the rest was what its stack held, and the
 * consoles went apart. */
#define WNET_UNIFIED_SAMPLES 16u
static inline void wnet_unified_samples(uint8_t* status, uint32_t bytes, uint32_t count,
                                        const struct wnet_seat_input* seat) {
    if (count > WNET_UNIFIED_SAMPLES) count = WNET_UNIFIED_SAMPLES;
    for (; count != 0u; --count, status += bytes) wnet_unified_sample(status, bytes, seat);
}

/* Music and movies follow the sound and video hardware, not the controller
 * gate (the loader lists their files, music_spans). One extra
 * refill must not count as the other console finishing a scene load. Wii
 * disc offsets are in words; sizes and the last DMA block are in bytes. */
static inline int wnet_music_read(const struct rt_wnet_state* state, uint32_t start_word, uint32_t bytes) {
    if (bytes == 0u) return 0;
    for (uint32_t index = 0; index < state->music_count; ++index) {
        const struct wnet_music_span* span = &state->music[index];
        if (start_word < span->start_word || bytes > span->bytes) continue;
        if (start_word - span->start_word <= (span->bytes - bytes) / 4u) return 1;
    }
    return 0;
}

static inline int wnet_scfill_nickname(uint8_t* dst, uint32_t len, uint32_t id) {
    uint32_t i;
    if (id != 12u || dst == 0 || len != 22u) return 0;
    for (i = 0u; i < len; ++i) dst[i] = 0u;
    return 1;
}

/* The scheduler can change floating-point ownership while IOS runs. Restore
 * only external interrupts, never the old permission to use those registers. */
#define RT_WNET_MSR_EE 0x8000u
#define RT_WNET_MSR_FP 0x2000u
#define RT_WNET_MSR_RI 0x0002u

/* Whether code runs inside an interrupt handler rather than on a thread,
 * from the running thread (0x800000E4), the current OSContext (0x800000D4)
 * and the MSR. The SDK gives an interrupt's callback a context of its own,
 * while thread code keeps the thread's, so MSR EE alone can't tell them
 * apart: Mario Party 8 runs its main loop with interrupts off. But the
 * interrupt dispatcher runs before that context is made, and the processor
 * clears MSR RI on every exception, which the SDK's handlers leave clear
 * while thread code always has it set. Mario Strikers Charged's dispatcher
 * reads the system clock for each interrupt; taken for the game thread's
 * read, it ran an update (and the Wii Remote read's floating point) inside
 * the handler, where the FPU is off, and the game stopped on its crash
 * screen. */
static inline int wnet_interrupt_context(uint32_t running, uint32_t current_context, uint32_t msr) {
    return running == 0u || current_context != running || (msr & RT_WNET_MSR_RI) == 0u;
}

/* Whether a clock read may hand held disc reads back to the game
 * (wnet_release_stale_di), which runs the game's disc callbacks right there.
 * Thread code and an interrupt's callback in the context the SDK made for it
 * may, as the SDK runs those callbacks from an interrupt. The alarm
 * interrupt reads the clock before it makes that context, with MSR RI still
 * clear: a floating-point instruction there is a fault the SDK can't
 * recover from. Kirby's Return to Dream Land copies a finished read with
 * floating-point loads and stopped on its crash screen ("Non-recoverable
 * Exception 7") on both consoles when the first scene after the title
 * screen loaded while every thread slept. */
static inline int wnet_clock_may_hand_over(uint32_t msr) {
    return (msr & RT_WNET_MSR_RI) != 0u;
}
/* `current` with the interrupt bit of `saved`. If `current` was read with
 * interrupts on, its floating-point registers can be another thread's since
 * (rt_interrupts_off in rtppc.h): the bit for them goes. With interrupts off
 * nothing can come between, and it stays: Wii Party reads the clock in
 * OSInit, before the SDK can hand the registers out. */
static inline uint32_t wnet_with_interrupt_bit(uint32_t current, uint32_t saved) {
    /* EE moved to FP's place: without a branch. */
    const uint32_t stale = (current & RT_WNET_MSR_EE) / (RT_WNET_MSR_EE / RT_WNET_MSR_FP);
    return (current & ~stale & ~RT_WNET_MSR_EE) | (saved & RT_WNET_MSR_EE);
}

/* Galaxy 2 can start another complete controller sweep before the next
 * retrace after a network wait, and Excite Truck's menus go round their loop
 * (one controller sweep and one step of the menu each time) two or three
 * times in some retraces. Each such sweep is a new update, so the game takes
 * the same steps on both consoles; the gate first waits for the retrace, so
 * there is at most one update per retrace (wnet_on_kpad). A separate HOME
 * watcher (Mario Kart Wii) reading channel zero again is not the start of
 * another sweep. */
static inline int wnet_starts_sweep(const struct rt_wnet_state* state, uint32_t channel, uint32_t caller) {
    const uint32_t all_channels = (1u << WNET_MAX_SEATS) - 1u;
    if (channel != 0u || caller != state->sweep_caller) return 0;
    return state->chan_seen_mask == all_channels || (state->single_remote_sweep && state->chan_seen_mask == 1u);
}

/* A game that reads only the channels with a controller, always from the
 * same place and the lowest first: a channel that isn't above the last one
 * read starts its next sweep, and so the next update. No other read does,
 * even in a new retrace: a retrace between two reads of one sweep would make
 * the update start in the middle of it on that console alone. Which channels
 * it reads doesn't matter: for half a second after a Remote's connection
 * blinks at the start, Donkey Kong Country Returns reads only the others. */
static inline int wnet_starts_connected_sweep(struct rt_wnet_state* state, uint32_t channel) {
    const uint32_t last = state->last_channel;
    state->last_channel = channel;
    return channel <= last;
}

/* A channel's first read in the current update. After an update made by
 * clock reads (wnet_spin_update) no channel has been read yet, so the next
 * sweep always gets that update's input, and the sweep after it is the new
 * one. That sweep used to be a new update only when a retrace had passed
 * since, which depends on how long each console takes to draw: Excite
 * Truck's race waits on the clock every frame, and one slow frame gave one
 * console an update more at that point, so a press reached its truck an
 * update earlier there. */
static inline void wnet_read_same_update(struct rt_wnet_state* state, uint32_t channel, uint32_t caller) {
    if (state->chan_seen_mask == 0u && channel == 0u) state->sweep_caller = caller;
    state->chan_seen_mask |= 1u << channel;
}

/* The clock reads of `thread`, added when it has none yet. 0 when every slot
 * is taken: it keeps the real clock. A thread gets one after the first
 * update too: Wii Sports Resort's loader reads the clock for the first time
 * then, to start the game's random numbers. */
static inline struct wnet_pre_clock* wnet_thread_clock(struct wnet_pre_clock* slots, uint32_t thread) {
    uint32_t i;
    for (i = 0u; i < WNET_PRE_CLOCK_SLOTS; ++i) {
        if (slots[i].thread == 0u) slots[i].thread = thread;
        if (slots[i].thread == thread) return &slots[i];
    }
    return 0;
}

#define WNET_CLOCK_STEPS 256u /* reads that make up a frame */

/* A read at update `frame`: how many steps the thread's clock is ahead of
 * the agreed updates now. Updates that went by take up the steps before,
 * so a thread that often looks at the clock doesn't run fast. */
static inline uint32_t wnet_clock_step(struct wnet_pre_clock* clock, uint32_t frame) {
    const uint32_t passed = frame - clock->frame;
    const uint32_t frames_ahead = clock->reads / WNET_CLOCK_STEPS;
    clock->reads = passed > frames_ahead ? 0u : clock->reads - passed * WNET_CLOCK_STEPS;
    clock->frame = frame;
    return ++clock->reads;
}

#define WNET_MASKED_READS 64u

/* A read before play has begun. The SDK reads the clock itself with
 * interrupts off: the disc driver logs each command it issues, on this
 * thread when the drive is idle and from the drive's interrupt when it is
 * still busy. That depends on the disc's timing, and one read more or less
 * gave Wii Party another random seed on each console (it seeds from the clock
 * as it starts). So those reads don't move the clock, unless they come
 * many in a row: a loop that waits for time to pass has to end. */
static inline uint32_t wnet_startup_step(struct wnet_pre_clock* clock, int interrupts_on) {
    if (interrupts_on) clock->masked = 0u;
    else if (++clock->masked <= WNET_MASKED_READS) return clock->reads;
    clock->frame = 0u;
    return ++clock->reads;
}

/* Each start-up read advances the thread by 1/256 of a frame. */
static inline uint64_t wnet_pre_gate_time(uint32_t reads, uint32_t ticks_per_frame) {
    const uint32_t step = ticks_per_frame >= 256u ? ticks_per_frame / 256u : 1u;
    return (uint64_t)reads * step;
}

/* Frame time, ticks past the seed: a TV refresh is 1001/60000 s (59.94 Hz),
 * not 1/60, and games that count frames from the clock expect that (Excite
 * Truck's race asks for one physics step per 16,683 us and runs none on a
 * frame that comes short, then waits on the clock without reading the
 * controllers). */
static inline uint64_t wnet_frame_time(uint32_t frame, uint32_t ticks_per_frame) {
    /* x / 1000 in 32-bit steps (a 64-bit division would bring in libgcc's
     * __udivdi3, about 1 KB of the blob): the high word, then the rest 16
     * bits at a time, each step's dividend under 1000 << 16. */
    const uint64_t x = (uint64_t)frame * ticks_per_frame * 1001u;
    const uint32_t hi = (uint32_t)(x >> 32), lo = (uint32_t)x;
    uint32_t rem = hi % 1000u, t, q1, q0;
    t = (rem << 16) | (lo >> 16);
    q1 = t / 1000u;
    t = ((t % 1000u) << 16) | (lo & 0xFFFFu);
    q0 = t / 1000u;
    return ((uint64_t)(hi / 1000u) << 32) | (q1 << 16) | q0;
}

/* Reserve one frame for start-up. New Super Mario Bros. Wii can poll a
 * different number of times before the first update, then seed its random
 * numbers from the clock. Don't add that local count to every update. If
 * start-up took longer, hold the last reading until frame time catches up
 * rather than letting an elapsed-time subtraction wrap. */
static inline uint64_t wnet_game_time(uint64_t startup, uint64_t elapsed, uint32_t ticks_per_frame) {
    const uint64_t agreed = ticks_per_frame + elapsed;
    return agreed < startup ? startup : agreed;
}

/* IOS can report no source port (0) in a received address; the address
 * still identifies the peer. */
static inline int wnet_peer_endpoint_matches(uint32_t peer_ip, uint16_t peer_port, uint32_t from_ip,
                                             uint16_t from_port) {
    return from_ip == peer_ip && (from_port == 0u || from_port == peer_port);
}

/* Opens a received packet in place. Returns the link it came in on, or
 * `count` when no link's key opens it.
 *
 * The key alone names the console, not the address: a phone hotspot or a
 * shared connection can give a console another outside port, or another
 * address, in the middle of a game. Its packets then come from there and
 * nothing sent to the old one arrives. They used to be ignored, and both
 * consoles gave up after 15 seconds (a tester's Wii U on a hotspot, after 19
 * minutes). The link now sends to wherever its newest packet came from. Only
 * the console that has the key can make a packet that opens, and one that
 * somebody else sends again is refused for its old number. IOS can leave the
 * port out (0): then the address stays as it was. */
static inline uint32_t wnet_open_packet(struct wnet_endpoint* endpoints, uint32_t count, uint32_t from_ip,
                                        uint16_t from_port, uint8_t* packet, uint32_t* size,
                                        struct wnet_stats* stats) {
    uint32_t index;
    for (index = 0u; index < count; ++index) {
        struct wnet_endpoint* const source = &endpoints[index];
        const uint32_t previous = source->link.received;
        const uint32_t plain = net_game_open(&source->link, packet, *size, WNET_MAGIC_INPUT);
        if (!plain) continue;
        if (from_port != 0u && !wnet_peer_endpoint_matches(source->ip, source->port, from_ip, from_port)) {
            source->ip = from_ip;
            source->port = from_port;
            ++stats->moves;
        }
        /* A packet overtaken on the wire is as unusable as one lost. */
        stats->skipped_packets += source->link.received - previous - 1u;
        *size = plain;
        return index;
    }
    /* For wnet_note_network. A link's own count also has every packet that
     * was meant for a later link. */
    ++stats->other_words[2];
    return count;
}

/* WPADInfo: five flags in words (camera, speaker, attachment, battery low,
 * nearly empty), then the battery (4 is full), the player lights, the
 * protocol and the firmware. */
#define WNET_INFO_BYTES 24u
static inline void wnet_seat_info(uint8_t* info, uint32_t device, uint32_t seat) {
    uint32_t i;
    for (i = 0u; i < WNET_INFO_BYTES; ++i) info[i] = 0u;
    info[11] = device != WNET_DEV_CORE;
    info[20] = 4u;
    info[21] = (uint8_t)(1u << seat);
}

/* Whether this update answers a player's speaker request (wnet_on_speaker_control):
 * every WNET_SPEAKER_BEAT updates, counted from the one that Remote connected
 * at. Games ask from an audio interrupt, an update earlier or later on each
 * console, and ask first right after a connection, so both ask well inside
 * the same beat. The beat also gives the real speaker, whose own answer the
 * game no longer hears, about a quarter of a second to switch on before the
 * game asks it to play (not measured on a real Wii Remote). */
#define WNET_SPEAKER_BEAT 16u
static inline int wnet_speaker_due(uint32_t frame, uint8_t connected_at) {
    return ((frame - connected_at) & (WNET_SPEAKER_BEAT - 1u)) == 0u;
}

#ifdef __cplusplus
}
#endif

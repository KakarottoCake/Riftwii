/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Freestanding Wii netplay lockstep core, quantization, seat mapping, and packet codec. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WNET_MAX_SEATS 4u
/* The other console can be a delay ahead and send another delay into
 * our future. Keep that slot, the current one and a delta baseline. */
#define WNET_RING_FRAMES 64u
#define WNET_MAX_DELAY 16u
#if WNET_RING_FRAMES < 2 * WNET_MAX_DELAY + 2 || (WNET_RING_FRAMES & (WNET_RING_FRAMES - 1))
#error Netplay history must cover both delays and wrap with a bit mask
#endif
#define WNET_MAX_BATCH 16u
#define WNET_DEFAULT_DELAY 9u
#define WNET_DEFAULT_BATCH 8u
#define WNET_NO_FRAME 0xFFFFFFFFu

#define WNET_MAGIC_SETUP 0x574E5331u /* "WNS1" */
#define WNET_MAGIC_INPUT 0x574E4931u /* "WNI1" */

#define WNET_ROLE_HOST 1u
#define WNET_ROLE_GUEST 2u
#define WNET_ROLE_WATCH 3u
#define WNET_MAX_WATCHERS 2u
#define WNET_MAX_PEERS 3u

#define WNET_DEV_CORE 0u
#define WNET_DEV_FREESTYLE 1u
#define WNET_DEV_CLASSIC 2u
#define WNET_DEV_NONE 0xFFu

#define WNET_FLAG_LOW_BW 0x01u /* enable every-2nd-frame pointer/acc + RLE + batching */

/* Each update's input carries one word for loads: the disc reads this
 * console has finished (low 24 bits) and which of the game's background
 * jobs it has seen done (top 8 bits, one per slot; wnet_async_answer). The
 * agreed word is the lower read count and the jobs every console has seen
 * done. */
#define WNET_READS_MASK 0x00FFFFFFu
static inline uint32_t wnet_agreed_reads(uint32_t a, uint32_t b) {
    const uint32_t ra = a & WNET_READS_MASK, rb = b & WNET_READS_MASK;
    return (ra < rb ? ra : rb) | (a & b & ~WNET_READS_MASK);
}

#define WNET_PKT_CKPT 0x01u
#define WNET_PKT_STOP 0x02u
#define WNET_PKT_WATCH_ACK 0x04u
#define WNET_PKT_SEAT_MASK 0x08u
#define WNET_PKT_RAISE 0x10u
#define WNET_PKT_LOWER 0x20u
/* A guest's vote uses the same bits its own way: RAISE alone when it waited,
 * else how many updates everybody's input was early, 0 to WNET_LEAD_MOST,
 * or PAUSED when its game stood still (a load) and it can't tell. */
#define WNET_PKT_VOTE 0xF0u
#define WNET_PKT_PAUSED 0xF0u
#define WNET_PKT_LEAD_SHIFT 5u

/* A packet starts at the first update the other side hasn't confirmed and
 * carries as many as fit, so its size also says how long a round trip can be
 * before the packets alone slow the game down: with three players waving a
 * Remote and a Nunchuk each, 13 updates (217 ms), and only 6 (100 ms) in 512
 * bytes. With its headers it stays below the 1,400 bytes a connection carries
 * in one piece. */
#define WNET_MAX_PACKET_BYTES 1024u
#define WNET_CKPT_WORDS 4u

/* KPADStatus offsets (matches runtime/pad/pad_hook.c and Revolution SDK). */
#define WNET_KPAD_HOLD 0x00u
#define WNET_KPAD_TRIG 0x04u
#define WNET_KPAD_RELEASE 0x08u
#define WNET_KPAD_ACC_X 0x0Cu
#define WNET_KPAD_ACC_Y 0x10u
#define WNET_KPAD_ACC_Z 0x14u
#define WNET_KPAD_ACC_VALUE 0x18u
#define WNET_KPAD_ACC_SPEED 0x1Cu
#define WNET_KPAD_POS_X 0x20u
#define WNET_KPAD_POS_Y 0x24u
#define WNET_KPAD_HORIZON_X 0x34u
#define WNET_KPAD_HORIZON_Y 0x38u
#define WNET_KPAD_DIST 0x48u
#define WNET_KPAD_VERTICAL_X 0x54u
#define WNET_KPAD_VERTICAL_Y 0x58u
#define WNET_KPAD_DEV_TYPE 0x5Cu
#define WNET_KPAD_WPAD_ERR 0x5Du
#define WNET_KPAD_DPD_VALID 0x5Eu
#define WNET_KPAD_DATA_FORMAT 0x5Fu
#define WNET_KPAD_FS_STICK_X 0x60u
#define WNET_KPAD_FS_STICK_Y 0x64u
#define WNET_KPAD_FS_ACC_X 0x68u /* x, y, z, length and speed, as at WNET_KPAD_ACC_X */
#define WNET_KPAD_CL_HOLD 0x60u
#define WNET_KPAD_CL_TRIG 0x64u
#define WNET_KPAD_CL_RELEASE 0x68u
#define WNET_KPAD_CL_AXES 0x6Cu
#define WNET_KPAD_EX_END 0x84u
/* The netplay sampler replays the game's KPADRead into a stack buffer of
 * this size, so the loader turns netplay off for a game whose KPAD status
 * is longer (the finder accepts up to 512 bytes; every SDK seen so far
 * uses 192 or less). */
#define WNET_KPAD_SAMPLE_BYTES 256u
/* The 2006 KPAD (a 136-byte status: Excite Truck, Marvel: Ultimate Alliance)
 * has the device type as a whole word at 0x5C, the pointer flag at 0x84, the
 * error at 0x85 and no data format; everything else is where the later ones
 * have it (runtime/pad/pad_hook.c). */
#define WNET_KPAD_2006_BYTES 136u
#define WNET_KPAD_2006_DPD_VALID 0x84u
#define WNET_KPAD_2006_WPAD_ERR 0x85u

/* A Wii Remote reports its motion 200 times a second and KPADRead hands a
 * game every reading since the last call, three or four an update. Wii
 * Sports adds a throw up from them: with only the newest one the quick peak
 * was lost and the rest counted a third (a tester's throws came out weak).
 * So a game that asks for more than one reading gets WNET_KPAD_READINGS an
 * update: the newest and, while the Remote or its Nunchuk moves, the ones
 * before it. Every third update brings one more, as 200 readings a second at
 * 60 updates do: Wii Sports Resort's 3-on-3 basketball takes four steps an
 * update, a reading each, and starts a shot only when the last step had one
 * with B held. With three every time nobody could shoot. */
#define WNET_KPAD_READINGS 3u
#define WNET_KPAD_MOST (WNET_KPAD_READINGS + 1u)
#define WNET_READING_ACC 6u /* a reading's acceleration: x, y, z of the Remote, then of the Nunchuk */
#define WNET_KPAD_ASKED 4u /* asked of the library: as many as an update can bring */
#define WNET_STILL 2       /* in 1/32 g: no reading of the update is further from the newest */

/* Synced and quantized controller snapshot for one seat on one frame (44 bytes). */
struct wnet_seat_input {
    uint16_t hold;      /* Wii Remote buttons */
    uint16_t cl_hold;   /* Classic Controller buttons (also one behind a Motion Plus) */
    int16_t pos_x;      /* 10-bit signed [-511..511], units of 1/256 */
    int16_t pos_y;      /* 10-bit signed [-511..511], units of 1/256 */
    int8_t acc_x;       /* 8-bit signed [-127..127], units of 1/32 g */
    int8_t acc_y;
    int8_t acc_z;
    int8_t fs_acc_x;    /* the Nunchuk's own, right behind the Remote's; zero without one */
    int8_t fs_acc_y;
    int8_t fs_acc_z;
    int8_t stick_x;     /* Nunchuk stick or Classic left stick [-127..127] */
    int8_t stick_y;
    int8_t rstick_x;    /* Classic right stick [-127..127] */
    int8_t rstick_y;
    uint8_t l_trig;     /* Classic L trigger [0..255] */
    uint8_t r_trig;     /* Classic R trigger [0..255] */
    uint8_t dev_type;   /* WNET_DEV_* */
    int8_t wpad_err;    /* 0 connected, -1 no controller, -2 not ready */
    int8_t dpd_valid;   /* 0..2 */
    uint32_t music;     /* Seat zero: tempo, beat and accent, high to low. */
    /* While `moving`: the readings before the newest, the nearest first, each
     * the Remote's x, y, z and the Nunchuk's. All zero while both are still,
     * which costs no traffic. */
    int8_t older[(WNET_KPAD_READINGS - 1u) * WNET_READING_ACC];
    uint8_t moving;
    uint8_t tilt;       /* sensor-bar direction, 64 steps per quadrant, zero when level */
};

/* A Wii Motion Plus reading for one seat on one frame, kept beside the seat
 * inputs only for a game that uses one (wnet_sync.motion): the turning speed
 * and the turned angle, then where the Remote's X and Y axes point. Z follows
 * from those two. `mode` is the Motion Plus mode the Remote is in (WPAD's:
 * 0 off, 4 on, 5 and 7 with a Nunchuk or Classic Controller behind it). */
#define WNET_MOTION_ANGLE 3u
#define WNET_MOTION_AXES 6u
#define WNET_MOTION_VALUES 12u
struct wnet_motion {
    int16_t value[WNET_MOTION_VALUES];
    uint8_t mode;
    uint8_t pad[3]; /* whole words */
} __attribute__((aligned(4)));
#define WNET_MOTION_KPAD_BYTES 60u /* speed, angle, three axes: 15 floats */
#define WNET_MOTION_WIRE_BYTES (1u + WNET_MOTION_VALUES * 2u)
#define WNET_FORMAT_MOTION 16u     /* WPAD's data format with Motion Plus on */

/* Any Motion Plus device WPAD reports: alone, or with an extension. */
static inline int wnet_is_motion_device(uint32_t dev_type) { return dev_type >= 5u && dev_type <= 7u; }

/* What a device adds to a seat in a packet: a Nunchuk's stick, or a Classic
 * Controller's buttons, sticks and triggers. It also tells the two apart
 * wherever that matters, as each is another device behind a Motion Plus: WPAD
 * counts a Nunchuk there as 6 and a Classic Controller as 7, and keeps their
 * sticks and motion in the same place as without one. Wii Sports Resort's
 * archery draws the bow with that Nunchuk. */
#define WNET_EXT_NUNCHUK 2u
#define WNET_EXT_CLASSIC 8u
uint32_t wnet_ext_bytes(uint32_t dev_type);

/* WPAD's data format for a device, with the pointer in it or not. */
uint8_t wnet_data_format_for(uint32_t dev_type, int8_t dpd_valid);

struct wnet_seat_map {
    uint8_t role;         /* host, guest or watcher */
    uint8_t total_players;/* 1..4; a host can play alone for watchers */
    uint8_t local_count;  /* 0 for watchers, 1..4 for players */
    uint8_t local_start;  /* 0 for host or watcher, host_count for guest */
};

#define WNET_STATS_PATH "/shared2/riftwii/waits.bin"
#define WNET_STATS_MAGIC 0x57414938u

/* Why the shared game ended (wnet_stats.reason). */
#define WNET_END_LEFT 0u       /* this console went back to the menu */
#define WNET_END_PEER_LEFT 1u  /* another console said it stopped */
#define WNET_END_NO_ANSWER 2u  /* another console sent nothing for 15 seconds */
#define WNET_END_OUT_OF_STEP 3u
#define WNET_END_DISC 4u /* a disc read took this console more than 5 seconds (wnet_wait_states) */

/* How far the game got (wnet_stats.stage), saved at each step. Two real
 * consoles went dark on the way to the Wii Menu, which Dolphin never does,
 * and a log that only says "nothing was saved" names no step. */
#define WNET_STAGE_PLAYING 1u /* older records saved during play */
#define WNET_STAGE_LEAVING 2u /* it called OSReturnToMenu */
#define WNET_STAGE_STOPPED 3u /* the other consoles were told */
#define WNET_STAGE_CLOSED 4u  /* the game's socket is closed */
#define WNET_STAGE_NETWORK_OFF 5u /* the network is shut down: the rest is the game's own way out */

#define WNET_HISTORY 180u
#define WNET_CHECK_LAG 24u
#define WNET_HISTORY_ROWS (WNET_HISTORY + WNET_CHECK_LAG + 1u)

struct wnet_sample_log {
    uint16_t input;
    uint16_t kpad;
    uint8_t motion;
    uint8_t count;
};

struct wnet_update_log {
    uint32_t random_word;
    uint32_t clock_hi, clock_lo;
    uint16_t started, completed, released, agreed;
    uint8_t delay, wait_ms, pending, busy;
    struct wnet_sample_log seats[WNET_MAX_SEATS];
};

/* Frame numbers are implicit: the failed check identifies the last row. */
struct wnet_history {
    uint32_t address, fpscr, flags, players;
    uint8_t asked[WNET_MAX_SEATS], mode[WNET_MAX_SEATS], changing[WNET_MAX_SEATS];
    uint8_t measuring[WNET_MAX_SEATS]; /* 255 when the library has no measurement flag */
    struct wnet_update_log rows[WNET_HISTORY_ROWS];
    uint32_t checksum;
};

static inline uint32_t wnet_log_hash(uint32_t hash, const void* data, size_t bytes) {
    const uint8_t* next = (const uint8_t*)data;
    /* KPAD can return three large samples per seat. Mix whole words,
     * without assuming that the game's byte buffer is aligned. */
    while (bytes >= 4u) {
        const uint32_t word = ((uint32_t)next[0] << 24) | ((uint32_t)next[1] << 16) |
                              ((uint32_t)next[2] << 8) | next[3];
        hash = (hash ^ word) * 16777619u;
        next += 4;
        bytes -= 4;
    }
    while (bytes--) hash = (hash ^ *next++) * 16777619u;
    return hash ^ (hash >> 16);
}

struct wnet_stats {
    uint32_t magic;
    uint32_t frames;
    uint32_t delay;
    uint32_t waited;
    uint32_t quarter;
    uint32_t whole;
    uint32_t longest_ticks;
    uint32_t skipped_packets;
    uint32_t reason;
    uint32_t reason_frame; /* the check that differed, for WNET_END_OUT_OF_STEP */
    uint32_t stage;        /* WNET_STAGE_* */
    /* Updates that waited for the game's background threads
     * (wnet_settle_threads): how many, the time in all (in units of 64 ticks:
     * 39 minutes passed in one session), the longest, and the TV refreshes
     * given up for them. */
    uint32_t settled;
    uint32_t settle_time;
    uint32_t settle_longest;
    uint32_t settle_refreshes;
    uint32_t own_time; /* netplay's own work at the updates, waits left out, in 16ths of a tick */
    /* Disc reads no other console had finished 10 seconds later
     * (wnet_note_extra_read): how many, and the first one's update, place on
     * the disc in words and size. Then all reads that failed. */
    uint32_t extra_reads;
    uint32_t extra_frame;
    uint32_t extra_word;
    uint32_t extra_bytes;
    uint32_t failed_reads;
    /* WNET_END_OUT_OF_STEP: what the check compared (wnet_ckpt.words), here
     * and on the console that differed. WNET_END_NO_ANSWER: the network's
     * state towards the silent console (wnet_note_network). */
    uint32_t own_words[WNET_CKPT_WORDS];
    uint32_t other_words[WNET_CKPT_WORDS];
    /* The loader's: how the game's Motion Plus was set up. The log ends
     * before the game's program is searched. Whole cache lines for IOS. */
    char motion_plus[60];
    /* How often another console was followed to a new address
     * (wnet_open_packet). In an older build's record a long text above can
     * reach in here. */
    uint32_t moves;
    /* Threads still busy after five seconds, which are no longer waited for:
     * how often, and where the last one was (its priority, its own place and
     * its caller's). */
    uint32_t gave_up;
    uint32_t gave_up_priority;
    uint32_t gave_up_pc;
    uint32_t gave_up_lr;
    /* The update after which the spare socket took over, plus one; 0: never
     * (wnet_change_socket). Then what IOS answered when it was to take the
     * port: below 0, it didn't, and the room ends as without it. */
    uint32_t changed_socket;
    int32_t changed_result;
    struct wnet_history history;
};

static inline uint32_t wnet_history_checksum(const struct wnet_stats* stats) {
    return wnet_log_hash(2166136261u, stats, offsetof(struct wnet_stats, history.checksum));
}

static inline struct wnet_update_log* wnet_record_update(struct wnet_stats* stats, uint32_t frame) {
    struct wnet_update_log* row = &stats->history.rows[frame % WNET_HISTORY_ROWS];
    unsigned index;
    if (stats->reason == WNET_END_OUT_OF_STEP) return NULL;
    for (index = 0; index < sizeof(*row); ++index) ((uint8_t*)row)[index] = 0;
    return row;
}

static inline void wnet_note_wait(struct wnet_stats* stats, uint32_t ticks, uint32_t period) {
    ++stats->waited;
    if (ticks > period / 4u) ++stats->quarter;
    if (ticks > period) ++stats->whole;
    if (ticks > stats->longest_ticks) stats->longest_ticks = ticks;
}

struct wnet_frame_slot {
    uint32_t frame;
    uint32_t local_ready;
    uint32_t remote_ready;
    uint32_t local_reads;
    uint32_t remote_reads;
    /* What each link's peer said its own reads were for this frame, kept
     * for delta decoding from the previous frame after a lost packet. */
    uint32_t peer_reads[WNET_MAX_PEERS];
    struct wnet_seat_input seats[WNET_MAX_SEATS];
};

struct wnet_ckpt {
    uint32_t frame;
    uint32_t digest;
    uint32_t words[WNET_CKPT_WORDS];
    uint32_t change; /* WNET_PKT_VOTE's bits: a guest's vote, or the host's binding RAISE or LOWER. */
};

struct wnet_rx_info {
    uint8_t ckpt_valid;
    uint8_t stop_requested;
    struct wnet_ckpt ckpt;
};

/* One link to another console. `seat_mask` is the set of seats that link
 * delivers to us: a guest's own seats on the host, or every seat the guest
 * does not own on the guest's link to the host. */
struct wnet_peer {
    uint8_t seat_mask;
    uint8_t active;
    uint8_t pad[2];
    uint32_t ack_frame;
    uint32_t recv_frame;
    uint32_t last_sent_frame;
};

struct wnet_sync {
    struct wnet_seat_map map;
    uint8_t delay;
    uint8_t max_batch;
    uint8_t flags;
    uint8_t peer_count;

    uint32_t latest_local_frame;   /* highest target frame sampled locally (WNET_NO_FRAME before first) */
    /* Legacy single-peer mirrors of peer zero's values, so existing
     * two-console callers keep working. Multi-peer callers use peers[]. */
    uint32_t last_sent_frame;      /* highest target frame included in a sent packet */
    uint32_t remote_recv_frame;    /* highest contiguous frame received from peer */

    /* Highest contiguous frame available for each seat, local or received. */
    uint32_t seat_recv[WNET_MAX_SEATS];
    struct wnet_peer peers[WNET_MAX_PEERS];

    /* Motion Plus: WNET_RING_FRAMES rows of WNET_MAX_SEATS readings, beside
     * the ring, and this console's own newest readings by local Remote. Both
     * null for a game without one. */
    struct wnet_motion* motion;
    struct wnet_motion* motion_local;

    struct wnet_frame_slot ring[WNET_RING_FRAMES];
};

/* IEEE-754 big-endian/host-word integer quantization (no FPU dependency). */
int32_t wnet_float_bits_to_fixed(uint32_t bits, int32_t scale, int32_t min_q, int32_t max_q);
uint32_t wnet_fixed_to_float_bits(int32_t q, uint32_t scale);

int16_t wnet_quantize_pos(uint32_t float_bits);
uint32_t wnet_dequantize_pos(int16_t q);
int8_t wnet_quantize_acc(uint32_t float_bits);
uint32_t wnet_dequantize_acc(int8_t q);
int8_t wnet_quantize_stick(uint32_t float_bits);
uint32_t wnet_dequantize_stick(int8_t q);
uint8_t wnet_quantize_trig(uint32_t float_bits);
uint32_t wnet_dequantize_trig(uint8_t q);

/* Seat mapping and player-facing controller prompt. */
int wnet_seat_map_init(struct wnet_seat_map* map, uint32_t role, uint32_t total_players,
                       uint32_t local_count, uint32_t local_start);
int wnet_seat_is_local(const struct wnet_seat_map* map, uint32_t seat);
uint32_t wnet_seat_to_phys(const struct wnet_seat_map* map, uint32_t seat);
size_t wnet_format_seat_note(const struct wnet_seat_map* map, char* buf, size_t cap);

/* Big-endian memory helpers for KPADStatus bytes (same on Wii PPC and host tests). */
uint32_t wnet_be32(const uint8_t* p);
void wnet_put_be32(uint8_t* p, uint32_t v);
uint16_t wnet_be16(const uint8_t* p);
void wnet_put_be16(uint8_t* p, uint16_t v);
void wnet_zero(void* dst, size_t n);

/* The two sensor-bar dots the Wii Remote's camera would see where `seat`
 * points, as WPADRead's first two camera objects (rtdeliver.h's layout: x and
 * y on 1024 x 768, a size of 3, an id): around (512, 384) at the screen's
 * centre, moving against the pointer by up to 384 x 288 at its edge, 137
 * apart along the bar's direction. `objects` starts zeroed. */
void wnet_put_dots(uint8_t* objects, const struct wnet_seat_input* seat);

/* Convert raw KPADStatus <-> quantized wnet_seat_input symmetrically. */
void wnet_kpad_to_input(const uint8_t* kpad_status, uint32_t kpad_status_bytes, int32_t kpad_result,
                        int32_t probe_res, uint32_t probe_dev, const struct wnet_seat_input* previous,
                        struct wnet_seat_input* out);
/* The readings before the newest, from the `kpad_result` statuses KPADRead
 * gave (newest first), into an input wnet_kpad_to_input filled. */
void wnet_add_older_readings(const uint8_t* statuses, uint32_t kpad_status_bytes, int32_t kpad_result,
                             struct wnet_seat_input* out);
/* The statuses of update `frame` for a game that asked for up to `count`:
 * WNET_KPAD_READINGS, in every third update WNET_KPAD_MOST, the newest first
 * as KPADRead gives them. No more than three are shared, so the fourth has the
 * motion of the update before; with no such update (a controller that was just
 * connected or changed) there are three. Each carries the buttons as they
 * changed in this update, as the SDK does it. */
int32_t wnet_input_to_kpads(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev, uint8_t* statuses,
                            uint32_t kpad_status_bytes, uint32_t count, uint32_t frame, int32_t* out_err);
int32_t wnet_input_to_kpad(const struct wnet_seat_input* cur, const struct wnet_seat_input* prev,
                           uint8_t* kpad_status, uint32_t kpad_status_bytes, int32_t* out_err);

/* A reading from and to the KPAD status's rotation (WNET_MOTION_KPAD_BYTES). */
void wnet_kpad_to_motion(const uint8_t* rotation, struct wnet_motion* out);
void wnet_motion_to_kpad(const struct wnet_motion* motion, uint8_t* rotation);
/* A frame's readings by seat, or null without Motion Plus. */
static inline struct wnet_motion* wnet_motion_row(const struct wnet_sync* s, uint32_t frame) {
    return s->motion != 0 ? s->motion + (frame & (WNET_RING_FRAMES - 1u)) * WNET_MAX_SEATS : 0;
}

/* Sync ring and packet encoding/decoding. */
void wnet_sync_init(struct wnet_sync* s, const struct wnet_seat_map* map, uint32_t delay,
                    uint32_t max_batch, uint32_t flags);
int wnet_sync_record_local(struct wnet_sync* s, uint32_t target_frame,
                           const struct wnet_seat_input local_inputs[WNET_MAX_SEATS], uint32_t reads_completed);
int wnet_sync_frame_ready(const struct wnet_sync* s, uint32_t frame);
const struct wnet_frame_slot* wnet_sync_get_slot(const struct wnet_sync* s, uint32_t frame);
int wnet_sync_should_send(const struct wnet_sync* s, uint32_t target_frame, int has_ckpt);

struct wnet_watch_peer {
    uint32_t ip;
    uint16_t port;
    uint8_t active;
    uint8_t dropped;
    uint32_t ack_frame;       /* highest contiguous frame confirmed by watcher */
    uint32_t last_sent_frame; /* highest agreed frame sent to watcher */
    uint32_t last_tx_tb;      /* timebase ticks when host last sent to watcher */
    uint32_t last_rx_tb;      /* timebase ticks when ack_frame last moved on, or later (wnet_watch_should_send) */
};

int wnet_sync_set_peers(struct wnet_sync* s, const uint8_t seat_masks[WNET_MAX_PEERS], uint32_t count);
size_t wnet_encode_packet_peer(struct wnet_sync* s, uint32_t peer, uint8_t* out, size_t cap,
                               const struct wnet_ckpt* ckpt, int stop_flag);
int wnet_decode_packet_peer(struct wnet_sync* s, uint32_t peer, const uint8_t* in, size_t len,
                            struct wnet_rx_info* info);
/* Two-console callers use peer zero; it is the only link they have. */
static inline size_t wnet_encode_packet(struct wnet_sync* s, uint8_t* out, size_t cap,
                                        const struct wnet_ckpt* ckpt, int stop_flag) {
    return wnet_encode_packet_peer(s, 0u, out, cap, ckpt, stop_flag);
}
static inline int wnet_decode_packet(struct wnet_sync* s, const uint8_t* in, size_t len,
                                     struct wnet_rx_info* info) {
    return wnet_decode_packet_peer(s, 0u, in, len, info);
}

void wnet_watch_peer_init(struct wnet_watch_peer* w, uint32_t ip, uint16_t port, uint32_t delay);
/* A packet with four players' Motion Plus holds three updates, so a watcher
 * gets one each update then. */
static inline uint32_t wnet_watch_interval(const struct wnet_sync* s, uint32_t ticks_per_frame) {
    return s->motion != 0 ? ticks_per_frame / 2u : ticks_per_frame * 4u;
}

int wnet_watch_should_send(const struct wnet_sync* s, struct wnet_watch_peer* w, uint32_t agreed_frame,
                           uint32_t now_tb, uint32_t ticks_per_frame);
size_t wnet_encode_watch_packet(const struct wnet_sync* s, struct wnet_watch_peer* w, uint32_t agreed_frame,
                                uint8_t* out, size_t cap, const struct wnet_ckpt* ckpt, int stop_flag);
/* Whether a watcher that is at `frame` can keep all `count` updates from
 * `base` on (none in a packet that only says the host stopped):
 * the ring holds 64, and a later one takes the place of an update the
 * watcher (with a slow disc, say) hasn't played yet. Refused, it isn't
 * acknowledged and the host sends it again. */
static inline int wnet_watch_has_room(uint32_t base, uint32_t count, uint32_t frame) {
    return count == 0u || (int32_t)(base + count - frame) <= (int32_t)WNET_RING_FRAMES;
}
int wnet_decode_watch_packet(struct wnet_sync* s, const uint8_t* in, size_t len, struct wnet_rx_info* info);
size_t wnet_encode_watch_ack(struct wnet_sync* s, uint16_t local_port, uint8_t* out, size_t cap);
int wnet_decode_watch_ack(const uint8_t* in, size_t len, uint32_t* out_ack_frame, uint16_t* out_port);

#ifdef __cplusplus
}
#endif

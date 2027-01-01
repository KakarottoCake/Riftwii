/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Save states for GameCube games: the whole running game kept in one file
 * on the SD card, and put back later (docs/SAVESTATES.md).
 *
 * L, R, Z and Down on the +Control Pad held together save, L, R, Z and Up
 * load (gc_on_pad_read, so any controller the game gets a Z button from).
 * The game stands still while the card works.
 *
 * What makes up a running game here:
 *  - MEM1, and the ARAM, which lives in MEM2 (gc_rt.c). Every sleeping
 *    thread's registers are in MEM1 too (the SDK's OSContext);
 *  - the processor: the thread that reads the pads is the one running, so
 *    gc_entry.S's gc_state_switch keeps its registers, the floating-point
 *    ones (which may be another thread's: the SDK swaps them only when
 *    needed) and the time base, which the OS's alarms count in;
 *  - what the hardware was told that memory does not show again: where the
 *    graphics chip is in its command list, the video, audio, controller
 *    and interrupt registers;
 *  - RiftWii's own part that belongs to the game: its alarms are linked
 *    into the game's alarm queue, and the music it streams.
 * What does not, and stays as it is now: the controllers, the open SD
 * card, and the memory card's contents (gc_state_card_changed).
 *
 * The graphics chip's textures and settings cannot be read back, nor the
 * DSP's own memory. So a state is taken and put back only at a moment when
 * both have finished what they were given (gc_state_game.h's
 * gc_state_unready); the game sends the rest again with its next picture.
 *
 * This header is plain data and plain functions, for the host tests, the
 * loader and the blob; gc_state_game.h is the part that runs in a game. */
#ifndef RIFTWII_GC_STATE_H
#define RIFTWII_GC_STATE_H

#include <stdint.h>

#include "gc_layout.h"
#include "gc_pack.h"
#include "gc_statelog.h"

#define GC_STATE_MAGIC 0x52575354u    /* "RWST" */
#define GC_STATE_VERSION 1u           /* the file's layout: raise it with any change below */
#define GC_STATE_SECTOR 512u

/* The game's memory, both cached. */
#define GC_STATE_MEM1 0x80000000u
#define GC_STATE_MEM1_BYTES 0x01800000u
#define GC_STATE_ARAM 0x90000000u
#define GC_STATE_ARAM_BYTES 0x01000000u

/* The buttons, in the first half-word of a PADStatus. */
#define GC_STATE_BUTTON_DOWN 0x0004u
#define GC_STATE_BUTTON_UP 0x0008u
#define GC_STATE_BUTTONS_HELD 0x0070u  /* Z, R and L */
#define GC_STATE_BUTTON_R 0x0020u
#define GC_STATE_BUTTON_L 0x0040u
#define GC_STATE_BUTTON_START 0x1000u
/* What must read exactly as asked: those, both directions, and Start,
 * whose combo with the three goes back to RiftWii (gc_ports.h). */
#define GC_STATE_BUTTONS_LOOKED_AT 0x107Cu
/* The C-stick at least this far up or down is Up or Down as well: a Wii
 * Remote with a Nunchuk has the C-stick on its +Control Pad. */
#define GC_STATE_CSTICK_FAR 48
#define GC_STATE_PORTS 4u
#define GC_STATE_PAD_BYTES 12u

enum gc_state_action { GC_STATE_NOTHING, GC_STATE_SAVE, GC_STATE_LOAD };

/* What came of it: kept in gc_state.result, written to the trace and shown
 * by the bar's colour. */
enum gc_state_result {
    GC_STATE_OK,
    GC_STATE_NO_CARD_ACCESS,  /* the SD card failed a read or a write */
    GC_STATE_NO_STATE,        /* the file holds no finished state */
    GC_STATE_OTHER_START,     /* a state of another RiftWii version or other options */
    GC_STATE_OTHER_PROGRAM,   /* the game now runs another of its programs */
    GC_STATE_TOO_BIG,         /* packed, it is larger than the file */
    GC_STATE_DAMAGED,         /* a block is not what was written */
    GC_STATE_NOT_READY,       /* the game never stood still long enough */
    GC_STATE_REAL_CARD,       /* the game uses a real memory card: nothing can tell whether it changed */
    GC_STATE_NEEDS_ROOM,      /* the game uses the Wii's extra memory: the next start makes a larger file */
    GC_STATE_UNDER_WAY        /* in the log only: it never came to an end */
};

/* gc_state.unready: what was still going on. */
enum gc_state_busy {
    GC_STATE_IDLE,
    GC_STATE_BUSY_DISC,
    GC_STATE_BUSY_CARD,
    GC_STATE_BUSY_SOUND,
    GC_STATE_BUSY_CONTROLLERS,
    GC_STATE_BUSY_GRAPHICS
};

/* One piece of the state's file on the card, in file order. */
struct gc_state_piece {
    uint32_t sector;
    uint32_t count;
};

/* The registers gc_entry.S's gc_state_switch keeps, in the order of
 * GC_STATE_CPU_* (gc_layout.h). */
struct gc_state_cpu {
    double fpr[32];
    float paired[32][2];
    double fpscr;
    uint32_t gpr[32];     /* r1, r2 and r13 to r31: the rest is the caller's */
    uint32_t lr;
    uint32_t cr;
    uint32_t gqr[8];
    uint32_t sprg[4];
    uint32_t hid2;
    uint32_t tbu;
    uint32_t tbl;
    uint32_t dec;
};

/* A name for the checks, as gc_rt.h's GC_FLAG_CHECK (C99 has no
 * _Static_assert): the array's size goes negative when one fails. */
#define GC_STATE_CHECK(name, condition) typedef char name[(condition) ? 1 : -1]
#define GC_STATE_CPU_AT(member, offset) (__builtin_offsetof(struct gc_state_cpu, member) == (offset))
GC_STATE_CHECK(gc_state_cpu_fpr, GC_STATE_CPU_AT(fpr, GC_STATE_CPU_FPR));
GC_STATE_CHECK(gc_state_cpu_paired, GC_STATE_CPU_AT(paired, GC_STATE_CPU_PAIRED));
GC_STATE_CHECK(gc_state_cpu_fpscr, GC_STATE_CPU_AT(fpscr, GC_STATE_CPU_FPSCR));
GC_STATE_CHECK(gc_state_cpu_gpr, GC_STATE_CPU_AT(gpr, GC_STATE_CPU_GPR));
GC_STATE_CHECK(gc_state_cpu_lr, GC_STATE_CPU_AT(lr, GC_STATE_CPU_LR));
GC_STATE_CHECK(gc_state_cpu_cr, GC_STATE_CPU_AT(cr, GC_STATE_CPU_CR));
GC_STATE_CHECK(gc_state_cpu_gqr, GC_STATE_CPU_AT(gqr, GC_STATE_CPU_GQR));
GC_STATE_CHECK(gc_state_cpu_sprg, GC_STATE_CPU_AT(sprg, GC_STATE_CPU_SPRG));
GC_STATE_CHECK(gc_state_cpu_hid2, GC_STATE_CPU_AT(hid2, GC_STATE_CPU_HID2));
GC_STATE_CHECK(gc_state_cpu_tbu, GC_STATE_CPU_AT(tbu, GC_STATE_CPU_TBU));
GC_STATE_CHECK(gc_state_cpu_tbl, GC_STATE_CPU_AT(tbl, GC_STATE_CPU_TBL));
GC_STATE_CHECK(gc_state_cpu_dec, GC_STATE_CPU_AT(dec, GC_STATE_CPU_DEC));
GC_STATE_CHECK(gc_state_cpu_whole, sizeof(struct gc_state_cpu) == GC_STATE_CPU_BYTES);

#define GC_STATE_VI_WORDS 30u  /* gc_rt.h's GC_VI_HANDOVER_WORDS */

#define GC_STATE_PIPE_BYTES 32u
struct gc_state_hardware {
    uint32_t vi[GC_STATE_VI_WORDS];
    uint16_t cp[16];           /* the graphics chip's list: 0xCC000020 to 0x3E */
    uint16_t cp_control;
    uint16_t pe[5];            /* 0xCC001000 to 0x08: how the CPU's own pixels are drawn */
    uint32_t pe_signals;       /* which of the chip's two signals interrupt the game */
    uint32_t pe_token;         /* the last mark in the list the chip came past (GXReadDrawSync) */
    uint32_t pi_fifo[3];       /* the CPU's end of the list */
    uint32_t pi_mask;
    uint32_t dsp_masks;
    uint32_t audio_start;
    uint32_t audio_control;
    uint32_t ai_control;
    uint32_t ai_volume;
    uint32_t ai_count;         /* the sample that raises the AI's interrupt ... */
    uint32_t ai_samples;       /* ... of those counted so far, which cannot be set */
    uint32_t si_out[4];
    uint32_t si_poll;
    uint32_t si_masks;
    uint32_t exi_masks[3];
    uint32_t locked_cache;     /* 1: the 16 KB of it are in the state too */
    /* What the CPU's gather pipe held: the bytes of the last commands that
     * wait for 32 to be together. */
    uint32_t pipe_bytes;
    uint8_t pipe[GC_STATE_PIPE_BYTES];
    /* What the chip had taken of a command whose rest was still to come
     * (struct gc_list_place): the bytes are in the list, which is a part of
     * the game's memory. */
    uint32_t list_taken;
    uint32_t list_drawing;
    uint32_t list_shape[5];
    uint32_t list_known;       /* a bit for each of them that the list has told */
    uint32_t extra_bytes;      /* the Wii's extra memory in the state, 0: the game had not used it */
};

/* RiftWii's own fields that belong to the game: see gc_state_game.h's
 * gc_state_own, which fills them from their places. */
#define GC_STATE_OWN_WORDS 256u

struct gc_state_kept {
    struct gc_state_cpu cpu;
    struct gc_state_hardware hardware;
    uint32_t own_count;
    uint32_t own[GC_STATE_OWN_WORDS];
} __attribute__((aligned(32)));

/* The file's first sector. The state is only there when `finished` is 1,
 * which is written last. */
struct gc_state_header {
    uint32_t magic;
    uint32_t version;
    uint32_t finished;
    uint32_t start[2];         /* gc_state.start as it was */
    uint32_t program;          /* gc_rt_context.program_current */
    uint32_t disc;             /* the disc in, for a game of two */
    uint32_t card_sum[2];      /* the memory card's contents */
    uint32_t card_bytes;
    uint32_t blocks;
    uint32_t data_bytes;       /* packed, from GC_STATE_DATA_SECTOR on */
    uint32_t sum;              /* of the words above */
};
#define GC_STATE_DATA_SECTOR 8u

/* The sectors between are the log's (gc_statelog.h). */

/* In front of each block. */
struct gc_state_block {
    uint32_t number;
    uint32_t bytes;            /* unpacked */
    uint32_t stored;           /* the same: stored as it is */
    uint32_t sum;              /* of the three above and the stored words (gc_state_block_sum) */
};
#define GC_STATE_BLOCK_SUMMED_WORDS 3u
#define GC_STATE_BLOCK_BYTES (GC_PACK_BLOCK_WORDS * 4u)
/* The sum a block should have, its stored words behind it. A damaged length
 * shows here too: found only while the blocks are put in place, it would
 * cost the player the running game. */
static inline uint32_t gc_state_block_sum(const struct gc_state_block* block) {
    const uint32_t sum = gc_pack_sum(GC_PACK_SUM_START, &block->number, GC_STATE_BLOCK_SUMMED_WORDS);
    return gc_pack_sum(sum, (const uint32_t*)(const void*)(block + 1), block->stored / 4u);
}
#define GC_STATE_STORED_MAX ((uint32_t)sizeof(struct gc_state_block) + GC_STATE_BLOCK_BYTES)
/* The room that holds any state, however badly it packs: 41 MB. */
#define GC_STATE_FILE_BYTES 0x02900000u

/* A GameCube has no MEM2, but a mod made for the Wii may use what RiftWii
 * leaves of it (an Eclipse build keeps its levels' walls and floors there,
 * and crashed after a load that left them as they were). The loader empties
 * it before the game starts, so what is not zero is the game's. It ends well
 * below IOS, whatever IOS runs. Few games do this: only theirs get the
 * larger file, once a save has found it. */
#define GC_STATE_EXTRA_END 0x93000000u
#define GC_STATE_EXTRA_MAX 0x01E00000u  /* from the smallest memory card's end: 30 MB */
#define GC_STATE_FILE_BYTES_EXTRA (GC_STATE_FILE_BYTES + GC_STATE_EXTRA_MAX + 0x00100000u)

/* What goes to or from the card at a time: 64 KB, 128 sectors (in two of
 * gc_state_transfer's requests). */
#define GC_STATE_CHUNK_BYTES 0x10000u
#define GC_STATE_CHUNK_SECTORS (GC_STATE_CHUNK_BYTES / GC_STATE_SECTOR)
#define GC_STATE_LOCKED_CACHE 0xE0000000u
#define GC_STATE_LOCKED_CACHE_BYTES 0x4000u

#define GC_STATE_CARD_RECORD_WORDS 128u
#define GC_STATE_LEAVE_RECORD_WORDS 88u    /* gc_rt.h's GC_LEAVE_BYTES */

/* The memory save states work in, in MEM2, 32-byte aligned. */
struct gc_state_work {
    uint8_t stack[GC_STATE_STACK_BYTES];
    /* The stream between the blocks and the card: a chunk on its way, and
     * room for the block that runs past it. */
    uint8_t stream[GC_STATE_CHUNK_BYTES + ((GC_STATE_STORED_MAX + 31u) & ~31u)] __attribute__((aligned(32)));
    uint16_t table[GC_PACK_TABLE_ENTRIES] __attribute__((aligned(32)));
    uint8_t locked_cache[GC_STATE_LOCKED_CACHE_BYTES] __attribute__((aligned(32)));
    uint8_t sector[GC_STATE_SECTOR] __attribute__((aligned(32)));
    /* RiftWii's two records in MEM1 that belong to this start and not to
     * the state: struct gc_card, with where the card's file is on the SD
     * card now, and the way back's title and ticket. */
    uint32_t card_record[GC_STATE_CARD_RECORD_WORDS];
    uint32_t leave_record[GC_STATE_LEAVE_RECORD_WORDS];
};

struct gc_state {
    uint32_t magic;            /* GC_STATE_MAGIC: set up by the loader */
    /* Loader-filled. */
    uint32_t start[2];         /* what a state must have been saved under to fit this game */
    uint32_t work;             /* struct gc_state_work */
    uint32_t pieces;           /* struct gc_state_piece[piece_count] */
    uint32_t piece_count;
    uint32_t file_sectors;
    uint32_t extra;            /* MEM2 that RiftWii leaves the game, whole blocks */
    uint32_t extra_bytes;
    /* The buttons. */
    uint32_t held;             /* enum gc_state_action held now */
    uint32_t held_since;       /* timebase */
    uint32_t let_go;           /* 1: the combo was let go since the last action */
    uint32_t asked;            /* the action waiting for its moment */
    uint32_t asked_at;
    /* The action under way. */
    uint32_t running;
    uint32_t pipe_bytes;       /* what the running game's gather pipe held */
    uint32_t card_removed;     /* a load found another memory card: the game is told */
    uint32_t broken;           /* a load failed with the game's memory half replaced */
    /* For the trace and a memory dump. */
    uint32_t result;
    uint32_t unready;          /* what the last action waited for (GC_STATE_BUSY_*) */
    uint32_t saves;
    uint32_t loads;
    uint32_t failures;
    uint32_t data_bytes;
    uint32_t ticks;            /* how long the last one took */
    uint32_t waited;           /* and how long it waited for its moment */
    uint32_t mid_picture;      /* 1: the chip was in the middle of a picture */
    uint32_t chip_between;     /* 1: ... and stood between two of its commands */
    uint32_t hidden[GC_STATE_PORTS];  /* buttons kept from the game until they are let go */
    struct gc_state_cpu now __attribute__((aligned(32)));  /* where gc_state_switch goes on */
    struct gc_state_kept kept;
    /* Not a part of a state: a load leaves them alone. */
    struct gc_state_watch watch;
    struct gc_state_log log __attribute__((aligned(32)));
    struct gc_state_still still __attribute__((aligned(32)));
};

/* The buttons looked at that one port's PADStatus holds. */
static inline uint32_t gc_state_port_held(const uint8_t* pad) {
    const int cstick_y = pad[5] < 128u ? (int)pad[5] : (int)pad[5] - 256;
    uint32_t buttons = ((uint32_t)pad[0] << 8 | pad[1]) & GC_STATE_BUTTONS_LOOKED_AT;
    if (cstick_y <= -GC_STATE_CSTICK_FAR) buttons |= GC_STATE_BUTTON_DOWN;
    if (cstick_y >= GC_STATE_CSTICK_FAR) buttons |= GC_STATE_BUTTON_UP;
    return buttons;
}

/* The action one port's PADStatus asks for. */
static inline uint32_t gc_state_port_buttons(const uint8_t* pad) {
    const uint32_t buttons = gc_state_port_held(pad);
    if (pad[10] != 0) return GC_STATE_NOTHING;  /* no controller */
    if (buttons == (GC_STATE_BUTTONS_HELD | GC_STATE_BUTTON_DOWN)) return GC_STATE_SAVE;
    if (buttons == (GC_STATE_BUTTONS_HELD | GC_STATE_BUTTON_UP)) return GC_STATE_LOAD;
    return GC_STATE_NOTHING;
}

/* The action a PADStatus[4] asks for, the first port's that asks. */
static inline uint32_t gc_state_buttons(const uint8_t* status) {
    uint32_t port;
    for (port = 0; port < GC_STATE_PORTS; ++port) {
        const uint32_t action = gc_state_port_buttons(status + GC_STATE_PAD_BYTES * port);
        if (action != GC_STATE_NOTHING) return action;
    }
    return GC_STATE_NOTHING;
}

/* The combo taken out of what the game gets, as soon as L, R and Z are all
 * held (not with Start: that leaves the game): Super Mario Sunshine opens
 * its map with Z, and the states would all have been made in there. What
 * was hidden stays so until it is let go, or the button let go last would
 * look like a new press. The C-stick and the triggers' analog values go too.
 * `hidden` keeps a word for each port. */
static inline void gc_state_hide_buttons(uint8_t* status, uint32_t* hidden) {
    const uint32_t directions = GC_STATE_BUTTON_DOWN | GC_STATE_BUTTON_UP;
    uint32_t port;
    for (port = 0; port < GC_STATE_PORTS; ++port) {
        uint8_t* pad = status + GC_STATE_PAD_BYTES * port;
        const uint32_t held = gc_state_port_held(pad);
        if (pad[10] != 0) continue;  /* no controller, or none for a moment */
        if ((held & (GC_STATE_BUTTONS_HELD | GC_STATE_BUTTON_START)) == GC_STATE_BUTTONS_HELD)
            hidden[port] |= GC_STATE_BUTTONS_HELD | directions;
        hidden[port] &= held;
        pad[1] &= (uint8_t)~hidden[port];
        if (hidden[port] != 0) {
            pad[4] = 0;
            pad[5] = 0;
        }
        if (hidden[port] & GC_STATE_BUTTON_L) pad[6] = 0;
        if (hidden[port] & GC_STATE_BUTTON_R) pad[7] = 0;
    }
}

/* A look at the buttons at `now`: the action to start, once the combo has
 * been held for `hold` ticks. It has to be let go before the next. */
static inline uint32_t gc_state_look(struct gc_state* st, uint32_t action, uint32_t now, uint32_t hold) {
    if (action == GC_STATE_NOTHING) st->let_go = 1;
    if (action != st->held) {
        st->held = action;
        st->held_since = now;
    }
    if (action == GC_STATE_NOTHING || !st->let_go || now - st->held_since < hold) return GC_STATE_NOTHING;
    st->let_go = 0;
    return action;
}

/* Sector `at` of the file on the card, and in `*count` how many of the
 * `*count` wanted follow it there in one piece. 0: past the file. */
static inline uint32_t gc_state_sector(const struct gc_state_piece* pieces, uint32_t piece_count, uint32_t at,
                                       uint32_t* count) {
    uint32_t i;
    for (i = 0; i < piece_count; ++i) {
        if (at < pieces[i].count) {
            if (*count > pieces[i].count - at) *count = pieces[i].count - at;
            return pieces[i].sector + at;
        }
        at -= pieces[i].count;
    }
    *count = 0;
    return 0;
}

static inline uint32_t gc_state_header_sum(const struct gc_state_header* header) {
    return gc_pack_sum(GC_PACK_SUM_START, &header->magic, (uint32_t)__builtin_offsetof(struct gc_state_header, sum) / 4u);
}

/* Whether the file's state can go into this game: GC_STATE_OK, or why
 * not. */
static inline uint32_t gc_state_check(const struct gc_state_header* header, const struct gc_state* st,
                                      uint32_t program) {
    if (header->magic != GC_STATE_MAGIC || header->sum != gc_state_header_sum(header) || header->finished != 1u)
        return GC_STATE_NO_STATE;
    if (header->version != GC_STATE_VERSION || header->start[0] != st->start[0] || header->start[1] != st->start[1])
        return GC_STATE_OTHER_START;
    if (header->program != program) return GC_STATE_OTHER_PROGRAM;
    if (header->data_bytes > (st->file_sectors - GC_STATE_DATA_SECTOR) * GC_STATE_SECTOR) return GC_STATE_DAMAGED;
    return GC_STATE_OK;
}

/* Two sums of the memory card, one of them over the words in pairs, so
 * that a changed save goes unseen only if both agree by chance. */
static inline void gc_state_card_sum(const uint32_t* card, uint32_t words, uint32_t* sums) {
    uint32_t i;
    sums[0] = GC_PACK_SUM_START;
    sums[1] = 0;
    for (i = 0; i < words; ++i) {
        sums[0] = (sums[0] ^ card[i]) * 0x01000193u;
        sums[1] = (sums[1] << 5 | sums[1] >> 27) + card[i];
    }
}

/* A game that goes on from a state believes in the memory card it saw
 * then: the SDK keeps the card's directory in MEM1 and writes it back
 * whole. After a save made since the state, that old directory would wipe
 * the new save. So with a card that is not the state's, the game is told
 * the card was pulled out, and it reads the card again before it uses it. */
static inline int gc_state_card_changed(const struct gc_state_header* header, const uint32_t* sums,
                                        uint32_t card_bytes) {
    return header->card_bytes != card_bytes || header->card_sum[0] != sums[0] || header->card_sum[1] != sums[1];
}

#endif

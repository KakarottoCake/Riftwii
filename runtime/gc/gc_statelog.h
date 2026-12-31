/*
 * SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What the save states of one start of a game came to, and how the game went
 * on after each: two sectors of the state's file, which the next start of
 * that game reads and logs (a game cannot write to RiftWii's log). A game
 * that hangs still gets RiftWii's heartbeat every half a second as long as
 * its interrupts are on, so the second sector tells where it stood.
 *
 * Plain data and decisions, tested on the host; gc_state_game.h does the
 * writing.
 */
#ifndef RIFTWII_GC_STATELOG_H
#define RIFTWII_GC_STATELOG_H

#include <stdint.h>

#define GC_STATE_LOG_MAGIC 0x52574C47u     /* "RWLG" */
#define GC_STATE_STILL_MAGIC 0x5257534Cu   /* "RWSL" */
#define GC_STATE_LOG_SECTOR 1u
#define GC_STATE_STILL_SECTOR 2u
#define GC_STATE_LOG_ENTRIES 8u
#define GC_STATE_BEATS_A_SECOND 2u
/* Still for 5 s, and again for 30 s, is written down with where the game
 * stood. A long loading screen gets there too: the next note tells. */
#define GC_STATE_STILL_FIRST 10u
#define GC_STATE_STILL_AGAIN 60u

/* One save or load. The times after it are counted in heartbeats. */
struct gc_state_log_entry {
    uint32_t what;             /* action << 24 | result << 16 | unready << 8 | GC_STATE_NOTE_* */
    uint32_t at;               /* heartbeats from the game's start to it */
    uint32_t data_bytes;
    uint32_t ticks;            /* how long it took, of the timebase */
    uint32_t waited;           /* ticks from the buttons to the start */
    int32_t error;             /* IOS's last error */
    uint32_t went_on;          /* heartbeats since */
    uint32_t pad_reads;        /* the game's controller reads since */
    uint32_t pads_still;       /* heartbeats without one, up to now */
    uint32_t pads_still_most;  /* and the longest time of that */
    uint32_t drawing_still;    /* the same for the graphics chip's place in its list */
    uint32_t drawing_still_most;
};

/* A sector. `actions` counts all of them: the entries hold the last few. */
struct gc_state_log {
    uint32_t magic;
    uint32_t actions;
    uint32_t beats;            /* heartbeats of this start */
    uint32_t left;             /* 1: the game was left through RiftWii */
    struct gc_state_log_entry entries[GC_STATE_LOG_ENTRIES];
    uint32_t unused[28];
};

#define GC_STATE_CALLS 5u
#define GC_STATE_THREADS 6u

struct gc_state_thread {
    uint32_t address;
    uint32_t state;            /* the OS's: 1 ready, 2 running, 4 waiting; << 16 | the suspend count */
    uint32_t queue;            /* what it waits in */
    uint32_t pc;
    uint32_t calls[GC_STATE_CALLS];  /* its callers, the nearest first */
};

/* A sector: where a game stood that no longer went on. */
struct gc_state_still {
    uint32_t magic;
    uint32_t action;           /* gc_state_log.actions then */
    uint32_t pads_still;
    uint32_t drawing_still;
    uint32_t pc;               /* what the heartbeat interrupted */
    uint32_t lr;
    uint32_t msr;
    uint32_t thread;           /* the running one */
    uint32_t calls[GC_STATE_CALLS];
    uint32_t chip;             /* the graphics chip's status << 16 | its control register */
    uint32_t chip_list[4];     /* where it reads, where the game writes, what lies between, the breakpoint */
    uint32_t interrupts[2];    /* the processor interface's: pending, and let through */
    uint32_t sound;            /* the sound chip's control << 16 | the sound DMA's */
    uint32_t disc;             /* RiftWii's worker job << 16 | the disc read's state */
    uint32_t error;            /* IOS's last error */
    uint32_t beats;
    struct gc_state_thread threads[GC_STATE_THREADS];
    uint32_t unused[50];
};

typedef char gc_state_log_is_a_sector[sizeof(struct gc_state_log) == 512 ? 1 : -1];
typedef char gc_state_still_is_a_sector[sizeof(struct gc_state_still) == 512 ? 1 : -1];

/* What a heartbeat compares with, in MEM2 only. */
struct gc_state_watch {
    uint32_t pad_reads;
    uint32_t drawing;
    uint32_t due;              /* GC_STATE_DUE_*: sectors the worker is to write */
};
#define GC_STATE_DUE_LOG 1u
#define GC_STATE_DUE_STILL 2u

static inline struct gc_state_log_entry* gc_state_log_last(struct gc_state_log* log) {
    return log->actions == 0 ? 0 : &log->entries[(log->actions - 1u) % GC_STATE_LOG_ENTRIES];
}

#define GC_STATE_NOTE_CARD_REMOVED 1u
#define GC_STATE_NOTE_MID_PICTURE 2u
#define GC_STATE_NOTE_CHIP_RESET 4u  /* a load had to reset the graphics chip */
static inline uint32_t gc_state_log_what(uint32_t action, uint32_t result, uint32_t unready, uint32_t notes) {
    return action << 24 | (result & 0xFFu) << 16 | (unready & 0xFFu) << 8 | (notes & 0xFFu);
}

/* A new entry: `result` stands until gc_state_run knows better, should the
 * console freeze or be switched off meanwhile. */
static inline struct gc_state_log_entry* gc_state_log_add(struct gc_state_log* log, uint32_t action, uint32_t result) {
    struct gc_state_log_entry* entry;
    uint32_t* words;
    uint32_t i;
    log->magic = GC_STATE_LOG_MAGIC;
    log->actions++;
    log->left = 0;
    entry = gc_state_log_last(log);
    words = (uint32_t*)(void*)entry;
    for (i = 0; i < sizeof(*entry) / 4u; ++i) words[i] = 0;
    entry->what = gc_state_log_what(action, result, 0, 0);
    entry->at = log->beats;
    return entry;
}

/* Whether the log is written at this many heartbeats after an action: at
 * half a second, 1, 2, 5, 10 and 30 seconds, then once a minute. Often
 * enough to tell when a game stopped, too seldom to slow its loading. */
static inline int gc_state_log_moment(uint32_t went_on) {
    return went_on == 1 || went_on == 2 || went_on == 4 || went_on == 10 || went_on == 20 || went_on == 60 ||
           (went_on != 0 && went_on % 120u == 0);
}

static inline uint32_t gc_state_still_for(uint32_t still, int moved, uint32_t* most) {
    still = moved ? 0 : still + 1u;
    if (still > *most) *most = still;
    return still;
}

/* A heartbeat: `pad_reads` is RiftWii's count, which a load sets back, and
 * `drawing` the chip's place in its list. Adds to watch->due, and returns 1
 * when where the game stands is to be noted now: later it may go on again. */
static inline int gc_state_log_beat(struct gc_state_log* log, struct gc_state_watch* watch, uint32_t pad_reads,
                                    uint32_t drawing) {
    struct gc_state_log_entry* const entry = gc_state_log_last(log);
    const uint32_t pads_before = watch->pad_reads;
    const uint32_t drawing_before = watch->drawing;
    log->beats++;
    watch->pad_reads = pad_reads;
    watch->drawing = drawing;
    if (entry == 0) return 0;
    entry->went_on++;
    if (pad_reads > pads_before) entry->pad_reads += pad_reads - pads_before;
    entry->pads_still = gc_state_still_for(entry->pads_still, pad_reads != pads_before, &entry->pads_still_most);
    entry->drawing_still =
        gc_state_still_for(entry->drawing_still, drawing != drawing_before, &entry->drawing_still_most);
    if (log->left) {
        /* Leaving did not work: the game goes on. */
        log->left = 0;
        watch->due |= GC_STATE_DUE_LOG;
    }
    if (gc_state_log_moment(entry->went_on)) watch->due |= GC_STATE_DUE_LOG;
    if (entry->pads_still == GC_STATE_STILL_FIRST || entry->pads_still == GC_STATE_STILL_AGAIN ||
        entry->drawing_still == GC_STATE_STILL_FIRST || entry->drawing_still == GC_STATE_STILL_AGAIN) {
        watch->due |= GC_STATE_DUE_LOG | GC_STATE_DUE_STILL;
        return 1;
    }
    return 0;
}

#endif

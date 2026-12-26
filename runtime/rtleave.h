/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The way back from a Wii game by a GameCube controller (#224): L, R, Z
 * and Start held, as the GameCube games' way back (runtime/gc), leave the
 * game once no save has been written for a moment. The decisions, kept
 * free of the hardware so the host tests can run them; the pad blob
 * (runtime/pad) calls them from its PADRead and IPC submit hooks. */
#ifndef RIFTWII_RTLEAVE_H
#define RIFTWII_RTLEAVE_H

#include <stdint.h>

#include "rtppc.h"

#define RTLEAVE_BUTTONS 0x1070u  /* Start, L, R, Z (PADStatus button bits) */
#define RTLEAVE_PADS 4u
#define RTLEAVE_STATUS_BYTES 12u /* PADStatus: buttons, sticks, triggers, analog A/B, err, pad */

/* All times are the time base's low word. */
struct rtleave {
    uint32_t hold;      /* ticks the combo is held (loader-filled) */
    uint32_t quiet;     /* ticks a save must have been quiet (loader-filled) */
    uint32_t since;     /* when the hold began (low bit set), 0: not held */
    uint32_t activity;  /* the last save activity (low bit set), 0: none yet */
    /* The game's save requests while they are with IOS: each its block's
     * address with the command in the low bits (the SDK's blocks are 32-byte
     * aligned), 0 for a free slot; and when it was handed over. */
    uint32_t pending[4];
    uint32_t pending_since[4];
    /* Save requests that found no free slot (low bit set), 0: none. A save
     * can keep dozens in flight (Brawl's first, in Dolphin); they are over
     * once the newest save request has its reply: IOS's file system answers
     * in the order it is asked. Else after the cap. */
    uint32_t overflow;
    uint32_t newest;        /* the newest save request, as a slot holds it; 1: one that can't be read back; 0: none or answered */
};
#define RTLEAVE_PENDING_SLOTS 4u

/* A save request counts as with IOS for at most this many quiet windows
 * (10 s with the loader's second): request blocks are reused, so a block
 * that never shows its reply only delays the way back, never blocks it. */
#define RTLEAVE_PENDING_QUIETS 10u

/* Whether a pad in any of the four ports (no error) holds the combo. */
int rtleave_held(const uint8_t* status);

/* Whether the SDK's IPC request `block` (as its submit routine gets it:
 * the command, the fd, then the arguments, buffers as physical addresses)
 * writes a save: a write, a NAND file opened for writing, or a /dev/fs
 * change. `arg0` and `arg1` are the block's first two arguments as
 * memory the caller can read (the path or buffer, then the ioctl's
 * input), 0 where they are no address. Writes other than a save's only
 * make the hold wait longer. */
int rtleave_save_request(const uint32_t* block, const uint8_t* arg0, const uint8_t* arg1);

/* A save was written at `now`. */
void rtleave_note_save(struct rtleave* l, uint32_t now);

/* The save request whose block (its first word, the command) is at
 * `block` went to IOS at `now` with `command` there. IOS's reply replaces
 * that word in memory (with 8, the original command moving into the fd's
 * place); the pad hook reads it back from memory, its cache line flushed
 * first and then read through the game's own address (Cars 2's engine
 * has no uncached view of memory). A block not
 * 32-byte aligned, a command above 7 or no free slot: counted as
 * `overflow` instead, so it still keeps the way back waiting. */
void rtleave_note_pending(struct rtleave* l, uint32_t now, uint32_t block, uint32_t command);

/* The block address a pending slot's `entry` waits on (0: a free slot). */
#define RTLEAVE_PENDING_BLOCK(entry) ((entry) & ~31u)

/* Whether any of the game's save requests is still with IOS, given each
 * slot's command word as it is in memory now (`words`, one per slot,
 * anything for a free one), then the newest request's (`words` has
 * RTLEAVE_PENDING_SLOTS + 1). A slot whose word has changed (the reply, or
 * the block reused) or whose RTLEAVE_PENDING_QUIETS windows have passed is
 * over: freed, and noted as save activity at `now`, so the quiet second
 * counts from its end. `overflow` ends the same way when the newest
 * request's word has changed, or at its cap. */
int rtleave_pending(struct rtleave* l, uint32_t now, const uint32_t* words);

/* The resident runtime's `wrote` while a save write's command is with IOS
 * (its RT_FS_WRITE_WITH_IOS): never quiet then. 0: no write yet; 1: one
 * has gone out, and `resident_last_write` is its last step. */
#define RTLEAVE_RESIDENT_WITH_IOS 2

/* The resident's save state as rtleave_due and rtleave_quiet take it: its
 * `wrote`, but RTLEAVE_RESIDENT_WITH_IOS while its savegame engine has one
 * of the game's requests in hand (`busy`) or queued behind one (`queued`).
 * A save write stamps last_write only at its own transfers, so a write
 * still queued, the reads of the card's tables before its first transfer
 * and a wait for the card behind a mod read leave no stamp at all. */
int rtleave_resident(uint32_t wrote, uint32_t busy, uint32_t queued);

/* 1 when no save was written within `quiet` ticks of `now`, neither
 * through the IPC calls nor by the resident runtime (`resident_wrote`,
 * then its `resident_last_write`), and no save is with IOS right now:
 * neither the resident's nor the game's own pending request (checked
 * with rtleave_pending just before). */
int rtleave_quiet(const struct rtleave* l, uint32_t now, int resident_wrote, uint32_t resident_last_write);

/* At each pad read: 1 when the combo has been held `hold` ticks and no
 * save was written within `quiet` ticks, neither through the IPC calls
 * nor, with saves on the SD card, by the resident runtime
 * (`resident_wrote`, then its `resident_last_write`). While a save holds
 * it back the hold keeps counting; letting go starts it over. */
int rtleave_due(struct rtleave* l, int held, uint32_t now, int resident_wrote, uint32_t resident_last_write);

/* The combo counts as already held long enough at `now`: the next
 * rtleave_due with the combo still held is due as soon as the saves are
 * quiet, and one with it let go starts over. For the hold the HOME Menu by
 * the controller turned into the way back (#387): the player who still
 * holds the combo once the game is judged unable to open its menu leaves
 * with that same hold instead of holding it again. */
void rtleave_held_through(struct rtleave* l, uint32_t now);

/* Whether the way back, asked for at `asked` (low bit set) by a PADRead
 * running on `pad_thread`, leaves from an OSSleepThread on `running`: on
 * the game's main thread at once, as the HOME Menu's Wii Menu button
 * does; on the thread that read the pads once `fallback` ticks have
 * passed without the main thread's sleep doing it. N64 Virtual Console
 * games need that: their emulator's main thread is interrupted every frame
 * but never sleeps, while a second thread reads the pads once a frame
 * (Cruis'n USA, Bomberman Hero, Super Smash Bros., in Dolphin) and then
 * waits: in Cruis'n USA by suspending itself, not by a sleep
 * (rtleave_self_suspend). */
int rtleave_sleep_leaves(uint32_t running, uint32_t main_thread, uint32_t pad_thread, uint32_t asked, uint32_t now,
                         uint32_t fallback);

/* Whether an OSSuspendThread(`thread`) on `running` is the thread that
 * read the pads at the ask (`pad_thread`) suspending itself, to be woken
 * by another (Cruis'n USA's pad-reading thread waits for each frame this
 * way). Such a suspend is a wait like a sleep, and the way back may leave
 * from it under rtleave_sleep_leaves' rules. Any other thread's suspend
 * never leaves: a thread suspending another is busy, and a third thread's
 * own wait is not where the way back was asked for. */
int rtleave_self_suspend(uint32_t thread, uint32_t running, uint32_t pad_thread);

/* Whether a KPAD read made with interrupts off is still the running
 * thread's own code (`running`, 0x800000E4), in a critical section of its
 * (Donkey Kong Country Returns reads its Wii Remotes between
 * OSDisableInterrupts and OSRestoreInterrupts, console 28 Nov), and not an
 * interrupt's callback: the SDK's interrupt handlers make a context of
 * their own current (OSSetCurrentContext) before they call a game's
 * callback, so the current context (`current_context`, 0x800000D4) is then
 * not the running thread's, which its OSThread starts with. */
static inline int rtleave_own_context(uint32_t running, uint32_t current_context) {
    return running != 0 && current_context == running;
}

/* Whether the latest sample (`last_read`, low bit set; 0: none yet) is at
 * most `max_age` ticks old: a KPAD read made with interrupts off can't take
 * a fresh one first, so it leaves only on a recent one, whose check would
 * have taken the ask back had the combo been let go. */
static inline int rtleave_sample_fresh(uint32_t now, uint32_t last_read, uint32_t max_age) {
    return last_read != 0 && rt_elapsed(now, last_read) <= max_age;
}

/* Whether the way back, asked for at `asked` (low bit set) by a read on
 * `pad_thread`, leaves from the game's next KPAD read on `running`: a game
 * whose main thread never sleeps (Excite Truck waits for each frame in a
 * loop, so no sleep ever leaves) leaves from the thread that read the pads
 * once `fallback` ticks have passed, as a sleep there would; only from a
 * call from the thread's own code (`from_thread`: interrupts on, or off in
 * its own context, rtleave_own_context), never from an interrupt handler's.
 * The leave turns interrupts on itself (pad_entry.S), as a sleep's does. */
static inline int rtleave_read_leaves(uint32_t running, uint32_t pad_thread, uint32_t asked, uint32_t now,
                                      uint32_t fallback, int from_thread) {
    if (!from_thread || asked == 0 || pad_thread == 0 || running != pad_thread) return 0;
    return rt_elapsed(now, asked) >= fallback;
}

#endif

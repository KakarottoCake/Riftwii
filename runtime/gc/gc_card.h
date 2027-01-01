/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A memory card in slot A for a GameCube game in Wii mode (gc_card.c),
 * kept in a file on the SD card or a FAT32 USB drive.
 *
 * The game's EXI functions (the bus the card hangs on) are hooked: for
 * channel 0, device 0 the blob answers as a card would, from an image
 * of the whole card in MEM2; the other devices (the clock and SRAM on
 * channel 0, slot B, the serial port) still go to the hardware, except
 * slot B with the real card in slot B used as slot A (real_slot_b),
 * which the game is told is empty. What the
 * game programs or erases goes back to the card file once the card has
 * been quiet for a moment, from the heartbeat.
 *
 * The card's side of the bus, from public documentation (no code taken):
 * the commands 0x52 (read), 0xF1 (erase sector), 0xF2 (program page),
 * 0xF4 (erase all), 0x83 (status), 0x89 (clear status), 0x81 (interrupt
 * on or off), the four address bytes, the ID's size and sector bits, a
 * status of 0x41 (ready, unlocked) so the game skips the unlock (Yet
 * Another GameCube Documentation; Dolphin's memory card device; libogc's
 * card.c, as a reader of the same card). The EXI control block's layout
 * and the SDK's function order come from reading the game's own code. */
#ifndef RIFTWII_GC_CARD_H
#define RIFTWII_GC_CARD_H

#include <stdint.h>

/* The hooked EXI functions, in the blob header's table. */
enum gc_exi_fn {
    GC_EXI_IMM,       /* EXIImm(chan, buf, len, type, callback) */
    GC_EXI_DMA,       /* EXIDma(chan, buf, len, type, callback) */
    GC_EXI_SYNC,      /* EXISync(chan) */
    GC_EXI_SELECT,    /* EXISelect(chan, dev, freq) */
    GC_EXI_DESELECT,  /* EXIDeselect(chan) */
    GC_EXI_LOCK,      /* EXILock(chan, dev, unlocked) */
    GC_EXI_UNLOCK,    /* EXIUnlock(chan) */
    GC_EXI_PROBE,     /* EXIProbe(chan) */
    GC_EXI_PROBE_EX,  /* EXIProbeEx(chan) */
    GC_EXI_ATTACH,    /* EXIAttach(chan, ext) */
    GC_EXI_GET_ID,    /* EXIGetID(chan, dev, id) */
    GC_EXI_HOOKS
};

#define GC_EXI_READ 0u
#define GC_EXI_WRITE 1u
#define GC_EXI_READ_WRITE 2u

/* 251 blocks (16 Mbit), 8 KB sectors, the shortest read latency. */
#define GC_CARD_ID 0x00000010u
#define GC_CARD_BYTES 0x00200000u
#define GC_CARD_SECTOR 0x2000u
#define GC_CARD_MAX_BYTES 0x01000000u
#define GC_CARD_FILE_SECTORS (GC_CARD_MAX_BYTES / 512u)
/* At worst, every 512-byte sector of the largest card is a separate run. */
#define GC_CARD_MAX_RUNS GC_CARD_FILE_SECTORS
#define GC_CARD_IMAGE 0x91000000u  /* MEM2, cached, after the ARAM (gc_rt.c) */

/* flush_error when the write-back itself lost track, which the launch's
 * checks rule out: a dirty sector no piece of the file covers, or sectors
 * counted dirty that the bitmap no longer shows. Saves stop reaching the
 * file then, so the trace shows it instead of nothing (JackW on #664). */
#define GC_CARD_FLUSH_UNMAPPED (-1001)
#define GC_CARD_FLUSH_LOST (-1002)

/* Card sectors [card_sector, card_sector + count) are stored starting at
 * sd_sector, on SD or USB. */
struct gc_card_run {
    uint32_t card_sector;
    uint32_t sd_sector;
    uint32_t count;
};

struct gc_card {
    /* Loader-filled. */
    /* Code, not data: "mflr r0", then "bl" to the blob's gc_stray_entry.
     * Wind Waker and Metroid Prime (USA) were seen executing this struct
     * from its first word in Dolphin, which ran its fields as instructions
     * and ended in a recursion of the game's own exception handler; landing
     * here instead shows the crash screen with the jumper's LR and CTR. */
    uint32_t landing[2];
    uint32_t image;         /* the card in MEM2 */
    uint32_t bytes;         /* a power of two, 0.5 to 16 MB */
    uint32_t on_usb;        /* its extents refer to USB instead of SD */
    uint32_t ecb;           /* the game's EXI control blocks: channel 0's EXI callback first */
    uint32_t run_count;
    const struct gc_card_run* runs;  /* in MEM2, ordered by card sector */
    /* The card's state. */
    uint32_t selected;
    uint32_t locked;
    uint32_t irq_on;
    uint8_t cmd[8];         /* the command's first bytes */
    uint32_t count;         /* bytes the game sent since the select */
    uint32_t address;       /* the next byte read or programmed */
    /* Callbacks, run from an OSAlarm as the EXI interrupt would. */
    uint32_t tc_callback;   /* the DMA's */
    uint32_t exi_pending;   /* a program or erase finished: the game's EXI callback */
    uint32_t alarm_set;
    uint8_t alarm[0x40] __attribute__((aligned(32)));
    /* Bytes not yet in the card file, a bit per 512. The bitmap lives
     * beside the card image in MEM2, keeping large cards out of MEM1. */
    uint8_t* dirty;
    uint32_t dirty_count;
    uint32_t dirty_start;   /* earliest sector that may be dirty */
    uint32_t activity;      /* bumped on every change (a program or an erase), not on polls */
    uint32_t seen_activity; /* activity at the last heartbeat */
    /* For the trace. */
    uint32_t reads;
    uint32_t programs;
    uint32_t erases;
    uint32_t flushes;
    int32_t flush_error;    /* the last failed write's IOS result, or GC_CARD_FLUSH_* */
    uint32_t last_cmd;
    /* The real card in slot B, seen as slot A (loader-filled, 1: on). The
     * game's slot A card commands go to EXI channel 1's registers as they
     * are, byte for byte, instead of to the image, and its own look at
     * slot B finds nothing there, so one card is never reached two ways.
     * The image and its file are not used. */
    uint32_t real_slot_b;
    /* A program or erase on the real card: alarm polls left for the card's
     * interrupt before the game's EXI callback runs (0: not waiting). */
    uint32_t real_wait;
    uint32_t real_timeouts;  /* waits that ran out, for a memory dump */
    /* The stride of the game's EXI control blocks (0x40, or 0x38 for the
     * 2001 SDK), with ecb, so a program switch that restores one restores
     * the other: a game's programs can use different SDKs. */
    uint32_t ecb_stride;
    /* The callback of the game's last EXIAttach on slot A, which the SDK
     * calls when a card is pulled out: a loaded save state calls it when
     * the card is not the one the state knew (gc_state.h). */
    uint32_t ext_callback;
};

/* Both SDK layouts keep the channel flags at byte 12. EXIDetach runs
 * in the game and clears bit 3, even though its callback stays behind. */
#define GC_CARD_ECB_STATE 0x0Cu
#define GC_CARD_ECB_ATTACHED 8u

static inline uint32_t gc_card_removal_callback(const struct gc_card* card, uint32_t flags) {
    return (flags & GC_CARD_ECB_ATTACHED) != 0 ? card->ext_callback : 0;
}

/* The real card's channel and the EXI registers (Wii: 0xCD006800, five
 * words a channel; Yet Another GameCube Documentation's EXI section). */
#define GC_CARD_REAL_CHAN 1u
#define GC_EXI_REG_BASE 0xCD006800u
#define GC_EXI_CSR 0u
#define GC_EXI_MAR 1u
#define GC_EXI_LENGTH 2u
#define GC_EXI_CR 3u
#define GC_EXI_DATA 4u
#define GC_EXI_CSR_MASKS 0x405u  /* the three interrupt masks: kept as they are */
#define GC_EXI_CSR_EXIINT 0x002u /* the device's interrupt (a card's program or erase done); write 1 clears */
#define GC_EXI_CSR_TCINT 0x008u  /* a transfer done; write 1 clears */
#define GC_EXI_CSR_CS0 0x080u    /* device 0 selected */
#define GC_EXI_CSR_EXT 0x1000u   /* a device is plugged in */
#define GC_EXI_CSR_SETUP 0x7F5u  /* the masks, the clock and the selects: what a status clear writes back */
#define GC_EXI_CR_START 1u
#define GC_EXI_CR_DMA 2u

#ifdef RT_TARGET_PPC
struct gc_rt_context;
/* A hooked EXI call: *pass set when the original should run instead. */
uint32_t gc_on_exi(struct gc_rt_context* ctx, uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3,
                   uint32_t a4, uint32_t* pass);
void gc_card_on_alarm(struct gc_rt_context* ctx, struct gc_card* card, uint32_t os_context);
void gc_bba_on_alarm(struct gc_rt_context* ctx, uint32_t os_context);
void gc_bba_kick_alarm(struct gc_rt_context* ctx);
/* Writes the image's changed sectors back to the card file. Without
 * `force` only once a heartbeat has seen no card access (the game is not
 * in the middle of a save); with it at once (leaving the game). */
void gc_card_flush(struct gc_rt_context* ctx, struct gc_card* card, int force);
#endif

#endif

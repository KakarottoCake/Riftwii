/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube games in Wii mode, without the disc drive: the game's
 * DVDLow* functions branch here and are served from the SD card.
 *
 * A GameCube game drives the disc through the DI registers and waits
 * for the DI interrupt; in Wii mode those belong to IOS. So the SDK's
 * low-level commands are replaced: a private-stack worker polls IOS's
 * /dev/sdio/slot0 from short OSAlarms, returning to the game while the
 * card works (the game has no IPC interrupt handler). The command's
 * callback runs from a separate alarm once its bytes and drive time are
 * ready, as the DI interrupt would have run it.
 *
 * Layout (gc_entry.S): the header and short-branch front are copied to
 * MEM1. The assembly, context and C code run together in MEM2.
 * Storage IPC buffers are in struct gc_rt_cold (MEM2), 32-byte aligned; controller
 * requests and the way back have their own loader-placed memory. */
#ifndef RIFTWII_GC_RT_H
#define RIFTWII_GC_RT_H

#include <stdint.h>

#include "gc_crash.h"
#include "gc_layout.h"
#include "gc_load.h"

#define GC_RT_MAGIC 0x52574744u          /* "RWGD" */
#define GC_RT_VERSION 16u                /* also in gc_entry.S's header */
#define GC_RT_CONTEXT_MAGIC 0x52574743u  /* "RWGC" */

/* The way back owns its IPC memory even when storage DMA is quarantined. */
#define GC_LEAVE_REQUEST_OFFSET 0x100u
#define GC_LEAVE_VECTOR_OFFSET 0x140u
#define GC_LEAVE_BYTES 0x160u

/* The DI interrupt types a DVDLow callback takes. */
#define GC_DI_TC 1u     /* transfer complete */
#define GC_DI_DE 2u     /* device error */
/* A completion whose callback is this raises the DI interrupt in the DI
 * stand-in and runs the game's DI interrupt handler (libogc, below). */
#define GC_CB_DI_RAISE 1u

/* gc_rt_run.kind */
#define GC_RUN_SD 0u    /* `source` is a 512-byte sector of the card, `skip` bytes into it */
#define GC_RUN_ZERO 1u
#define GC_RUN_MEM 2u   /* `source` is an address (bytes the loader placed in memory) */
#define GC_RUN_RVZ 3u   /* `source` is the image's disc offset, read from its RVZ (gc_rvz.h; the RVZ build only) */
#define GC_RUN_USB 4u   /* `source` is a 512-byte sector of the USB drive (d2x's /dev/usb2), `skip` bytes into it */

/* One stretch of the game's view of the disc. Sorted by `disc`, no gaps
 * the game reads (a read past the last run fails). */
struct gc_rt_run {
    uint32_t disc;
    uint32_t length;
    uint32_t source;
    uint32_t skip;
    uint32_t kind;
};

/* Big-endian words at the start of the blob: offsets from its start. */
struct gc_rt_header {
    uint32_t magic;
    uint32_t version;
    uint32_t size;            /* code, then the context */
    uint32_t context_offset;
    uint32_t hook_read;       /* DVDLowRead(addr, length, offset, cb) */
    uint32_t hook_seek;       /* DVDLowSeek(offset, cb) */
    uint32_t hook_disk_id;    /* DVDLowReadDiskID(id, cb) */
    uint32_t hook_inquiry;    /* DVDLowInquiry(info, cb) */
    uint32_t hook_cb_r3;      /* DVDLowStopMotor(cb), DVDLowRequestError(cb) */
    uint32_t hook_audio_status;  /* DVDLowRequestAudioStatus(sub, cb) */
    uint32_t hook_cb_r5;      /* DVDLowAudioBufferConfig(on, size, cb) */
    uint32_t hook_audio_stream;  /* DVDLowAudioStream(sub, length, offset, cb) */
    uint32_t alarm_entry;     /* the OSAlarm handler that runs the callback */
    uint32_t hook_ai_dma;     /* AIInitDMA(start, length): the stream mixed in, the Volume boost, then the original */
    uint32_t replay_ai_dma;   /* 16 bytes: AIInitDMA's displaced first word, then padding */
    uint32_t continue_ai_dma; /* 16 bytes: the jump to its second word */
    uint32_t hook_pad_read;   /* PADRead(status): the original, then the test presses (GC_FLAG_PRESS) */
    uint32_t replay_pad_read;
    uint32_t continue_pad_read;
    uint32_t hook_ar_dma;     /* ARStartDMA(type, main, aram, length): copied by the CPU, the original, then gc_after_ar_dma */
    uint32_t replay_ar_dma;
    uint32_t continue_ar_dma;
    uint32_t trace_now;       /* trace(where): a record from the loader, just before the jump */
    uint32_t hook_fatal;      /* __OSUnhandledException(exception, context, dsisr, dar): shown, never returns,
                               * but a floating-point exception goes to the game's own (replay_fatal) */
    uint32_t dsi_entry;       /* an exception before the game's OS has its handlers (the loader's vector stubs) */
    uint32_t exi_hooks;       /* GC_EXI_HOOKS entries (gc_card.h) of three words: hook, replay, continue */
    uint32_t hook_vi_configure;     /* VIConfigure(rm): gc_on_vi_configure picks the mode, then the original */
    uint32_t replay_vi_configure;
    uint32_t continue_vi_configure;
    uint32_t hook_projection;       /* GXSetProjection(mtx, type): a perspective one widened, then the original */
    uint32_t replay_projection;
    uint32_t continue_projection;
    uint32_t stray_entry;     /* a jump into the blob's own data (gc_card.h's landing words call it) */
    uint32_t hook_load_queued;      /* Luigi's Mansion's loader queue post(request): gc_on_load_queued */
    uint32_t hook_load_alloc;       /* its loading thread's alloc(length, alignment) for a buffer: gc_on_load_alloc */
    uint32_t hook_load_callbacks;   /* its loading thread's group(id) before a load's callbacks: gc_on_load_callbacks */
    uint32_t hook_load_callbacks_done; /* and group(old) after them: gc_on_load_callbacks_done */
    uint32_t hook_pad_motor;  /* PADControlMotor(chan, command): the original, then gc_on_pad_motor */
    uint32_t replay_pad_motor;
    uint32_t continue_pad_motor;
    uint32_t hook_reset_system;     /* OSResetSystem(reset, code, menu): gc_on_reset_system, then the original */
    uint32_t replay_reset_system;
    uint32_t continue_reset_system;
    uint32_t hook_hot_reset;        /* the SDK's reset routine (PI's reset register): gc_on_hot_reset, never returns */
    uint32_t alarm_entry_ogc;       /* libogc's alarm callback (handle, arg): gc_on_alarm with arg as the alarm */
    uint32_t di_common;             /* what a DI start slot calls: gc_on_di_start */
    uint32_t di_slots_unused;       /* 0: the DI start slots are a MEM1 piece of the loader's (gc_layout.h) */
    uint32_t hook_boot_dol;         /* __OSBootDolSimple(...): gc_on_boot_dol, then the original */
    uint32_t replay_boot_dol;
    uint32_t continue_boot_dol;
    uint32_t hook_stop_motor;       /* DVDLowStopMotor(cb): gc_on_stop_motor (a two-disc game's change, gc_disc.h) */
    uint32_t hook_si_probe;         /* SIProbe(chan): the original, then gc_on_si_probe (gc_ports_probe) */
    uint32_t replay_si_probe;
    uint32_t continue_si_probe;
    /* A program the game loaded itself starts (gc_programs.h): its first
     * two words jump here with its index in r0; gc_on_program_start, then
     * those two words from the replay slot. */
    uint32_t hook_program;
    uint32_t replay_program;
    uint32_t continue_program;
    uint32_t program_saved;         /* GC_PROGRAM_SAVED_BYTES (gc_layout.h); its stack word loader-written */
    uint32_t replay_fatal;          /* __OSUnhandledException's first word, then the jump to its second */
    uint32_t continue_fatal;
    /* A Triforce arcade game (gc_tri.h): GC_TRI_HOOKS entries of three
     * words, hook, replay and continue, for the arcade SDK functions the
     * loader replaces. */
    uint32_t tri_hooks;
    /* A bonus disc menu's start routine, start(file, args) (gctgc.hpp's
     * find_gc_tgc_menu_start): gc_on_tgc_start, then the original. */
    uint32_t hook_tgc_start;
    uint32_t replay_tgc_start;
    uint32_t continue_tgc_start;
    /* Hook, replay, continue, DI, stray and table offsets refer to the
     * MEM1 front. Full-address callbacks and state use the MEM2 base. */
    uint32_t veneers;
    uint32_t front_bytes;
    uint32_t fatal_report;
    uint32_t hook_net_frame, replay_net_frame, continue_net_frame, hook_net_clock, hook_net_tick;
    uint32_t hook_net_poll, hook_net_push;
#if GC_NETPLAY
    uint32_t hook_net_periodic_pad;
    uint32_t hook_net_periodic_read, hook_net_periodic_push;
    uint32_t replay_net_periodic_read, replay_net_periodic_push, replay_net_periodic_registration;
    uint32_t hook_net_periodic_queue, replay_net_periodic_queue, continue_net_periodic_queue;
    uint32_t hook_net_retrace, hook_net_retrace2;
#endif
};

/* libogc. A game built on libogc (Sonic Riders Tournament Edition, a
 * rebuild compiled with GCC) has no OSSetAlarm and no DVDLow functions to
 * hook: its alarms are SYS_CreateAlarm(&handle) and SYS_SetAlarm(handle,
 * const struct timespec*, cb, arg), and its disc code (libogc's dvd.c)
 * writes the DI's registers itself, many commands of them (the drive's
 * unlock and firmware ones too). So the DI is answered at its registers:
 * the game's DI accesses go to the DI stand-in as for any game, each store
 * that starts a command (DICR, 0xCC00601C, bit 0) jumps to a slot that
 * makes it and calls gc_on_di_start, which carries the command out from
 * the card, and at its end the blob sets the stand-in's DISR as the drive
 * would and runs the game's DI interrupt handler, registered with
 * IRQ_Request(21, handler, arg). The alarm's buffer (GC_ALARM_BYTES) holds
 * the handle in its first word and GC_OGC_ALARM_MADE in its second. */
#define GC_OGC_ALARM_MADE 0x52574F41u  /* "RWOA" */

/* gc_on_fatal's exception numbers (GC_EXCEPTION_EARLY, GC_EXCEPTION_STRAY)
 * and the crash screen are in gc_crash.h. */

/* The trace: a ring of 512-byte records in sd:/riftwii/gc/trace.bin
 * (loader-made, its sectors known), written now and then while the game
 * runs, so a run on a Wii that ends on a black screen says how far it
 * got. Big-endian words. */
#define GC_TRACE_MAGIC 0x52575452u  /* "RWTR" */
enum gc_trace_word {
    GC_TR_MAGIC, GC_TR_SEQ, GC_TR_WHERE, GC_TR_TBU, GC_TR_TBL, GC_TR_COMMANDS, GC_TR_READS, GC_TR_READ_BYTES,
    GC_TR_SD_REQUESTS, GC_TR_FAILURES, GC_TR_LAST_ERROR, GC_TR_LAST_OFFSET, GC_TR_PAD_READS, GC_TR_STREAM_PLAYING,
    GC_TR_STREAM_MIXES, GC_TR_STREAM_REFILLS, GC_TR_AI_DMAS, GC_TR_AR_DMAS, GC_TR_LAST_AR_TYPE, GC_TR_LAST_AR_MAIN,
    GC_TR_LAST_AR_ARAM, GC_TR_LAST_AR_LENGTH, GC_TR_PENDING_CB, GC_TR_ALARMS, GC_TR_BEATS, GC_TR_BEAT_PC,
    GC_TR_BEAT_LR, GC_TR_BEAT_MSR, GC_TR_EXCEPTION, GC_TR_DSISR, GC_TR_DAR,
    GC_TR_PI_CAUSE, GC_TR_PI_MASK, GC_TR_HW_IRQ_FLAG, GC_TR_HW_IRQ_MASK,
    GC_TR_CRASH_R1, GC_TR_CRASH_R3, GC_TR_CRASH_R4, GC_TR_CRASH_R5, GC_TR_CRASH_R31, GC_TR_CRASH_CHAIN, /* 4 words */
    GC_TR_CRASH_WORD = GC_TR_CRASH_CHAIN + 4, /* the word in memory (uncached) at SRR0 */
    GC_TR_GUARD_HITS, GC_TR_GUARD_FIRST_REQUEST, GC_TR_GUARD_FIRST_OFFSET, GC_TR_GUARD_FIRST_VALUE,
    GC_TR_BT_STAGE, GC_TR_BT_ERROR, GC_TR_BT_EVENTS, GC_TR_BT_ACL, GC_TR_BT_LAST_EVENT,
    GC_TR_BT_KEYS, /* stored link keys << 16 | connections */
    GC_TR_BT_REMOTES, /* the first remote: chans << 24 | ready << 16 | ext_step << 8 | ext_kind */
    GC_TR_BT_BUTTONS,
    GC_TR_BT_EVENT_LENGTHS,
    GC_TR_BT_EVENT_LOG, /* 8 words: the first four events' first 8 bytes */
    GC_TR_CARD_READS = GC_TR_BT_EVENT_LOG + 8,
    GC_TR_CARD_WRITES, /* page programs << 16 | sector erases */
    GC_TR_CARD_FLUSHES, GC_TR_CARD_DIRTY, GC_TR_CARD_ERROR,
    GC_TR_CARD_LAST, /* the last command << 24 | accesses */
    GC_TR_VI_CONFIGURES,
    GC_TR_VI_MODE, /* the last VIConfigure: the game's viTVMode << 8 | the one it got; 0x10000: the
                    * picture width asked for was kept, the frame buffer being wider (gc_video.h) */
    GC_TR_PROJECTIONS, /* perspective projections seen with 16:9 on (widened unless GC_FLAG_WIDEN is off) */
    GC_TR_STREAM_STARVED, GC_TR_STREAM_FETCH_BUSY,
    GC_TR_STREAM_BUFFERED, /* ADPCM bytes in the ring ahead of the decoder */
    GC_TR_ORTHOGRAPHICS, /* orthographic projections seen with 16:9 on (left alone) */
    GC_TR_AR_WAITS, /* ARAM transfers whose interrupt was held back (gc_ar_hold) */
    GC_TR_AR_WAIT_LONGEST, /* the longest of those waits, timebase ticks */
    GC_TR_AR_WAIT_TIMEOUTS, /* waits given up: the interrupt did not show in time */
    GC_TR_PROJECTION_CALLERS, /* 16 words: gc_rt_context.projection_callers; with the test remote
                               * (GC_FLAG_FAKE_REMOTE), its results instead (gc_bt.h's fake_log);
                               * with no projection seen (projections 0), the VI's registers 0x00-0x3F */
    /* An RVZ game (gc_rvz.h): groups decoded, the time spent serving its
     * reads (card and decoding, timebase ticks, wraps), and its last
     * error << 24 | failures. */
    GC_TR_RVZ_GROUPS = GC_TR_PROJECTION_CALLERS + 16,
    GC_TR_RVZ_TICKS,
    GC_TR_RVZ_ERROR,
    GC_TR_BT_PORTS, /* each remote slot's port (gc_ports.h), a byte each from slot 0 in the top byte; 0xFF none */
    GC_TR_PAD_ERRS, /* each port's err as the game got it after the remotes' fill, port 1 in the top byte; 0xFF none */
    GC_TR_BT_SHAKES, /* shakes that pressed their button (gc_controls.h), all remotes */
    GC_TR_BT_PROGRESS, /* how far the Bluetooth got: gc_bt.h's GC_BT_SEEN_* bits */
    GC_TR_BT_LINK, /* the last Connection_Complete status << 24 | Authentication_Complete status << 16 |
                    * disconnect reason << 8 | the extension's last error (0x80 | n: its ID read failed) */
    GC_TR_BT_EXT, /* the last extension ID << 16 | the last report mode << 8 | extensions given up */
    GC_TR_BT_REPORTS, /* data reports from every remote */
    GC_TR_BT_RUMBLE, /* PADControlMotor calls << 16 | motor switches << 8 | each remote slot's motor (bit 4-7: slot 0-3 on)
                      * | the ports the game wants rumbling (bits 0-3) */
    GC_TR_BT_PRO_RANGE, /* 4 words, one per Wii U Pro Controller stick axis (left X, right X, left Y, right Y):
                         * the lowest raw 12-bit value seen << 16 | the highest; 0 when no Pro was seen */
    GC_TR_RESTARTS = GC_TR_BT_PRO_RANGE + 4, /* restarts done (gc_on_hot_reset) */
    GC_TR_RESETS, /* the game's OSResetSystem calls << 16 | Reset button presses seen */
    GC_TR_RESET_LAST, /* the game's last OSResetSystem: reset << 8 | menu */
    /* The GameCube adapter (gc_gcad.h): its link (rtgcad.h's GCAD_LINK_*)
     * << 24 | HID version << 16 | the game ports its controllers filled
     * << 8 | the device id's low byte; its reports << 16 | the requests
     * that could not be sent; its last error. */
    GC_TR_GCAD,
    GC_TR_GCAD_REPORTS,
    GC_TR_GCAD_ERROR,
    /* A game on the USB drive: d2x's reads (low 16 bits) << 16 | the failed
     * ones (low 8 bits) << 8 | the keep-alive reads that kept the drive from
     * spinning down (low 8 bits). One word, as the record is full; each
     * count only grows, so two records still tell how many came between. */
    GC_TR_USB,
    /* The audio hardware as the record found it, for a restart that hangs
     * on a Wii (Dolphin does not model the DSP's state across it). */
    GC_TR_DSP_CSR, /* the DSP's control (0x500A) << 16 | the audio DMA's control (0x5036, bit 15: on) */
    GC_TR_DSP_MAIL, /* the CPU's mail to the DSP, upper half (0x5000) << 16 | the DSP's to the CPU, upper half (0x5004);
                     * bit 15 of each: mail waiting. The lower halves are not read: reading takes the mail. */
    GC_TR_AI_CR, /* the audio interface's control (0xCD006C00 in Wii mode) */
    GC_TR_AR_CONFIG, /* the ARAM interface's size (0x5012) << 16 | its refresh (0x501A) */
    GC_TR_AUDIO_RESET, /* the last restart's audio reset (gc_audio_reset): the DSP's control before << 16 |
                        * the waits that ran out << 12 (GC_AUDIO_*_SLOW; 8: the GP was still busy,
                        * GC_RESTART_GP_SLOW) | the DSP's control after (low 12 bits) */
    /* The VI as the record found it, for picture problems only a Wii shows
     * (colours wrong through an HDMI adapter on 18 Oct; Dolphin ignores
     * the clock and the cable bit). */
    GC_TR_VI_DCR_CLOCK, /* the display control (0x02) << 16 | the clock (0x6C; 1: 54 MHz, progressive) */
    GC_TR_VI_SEL_HSW, /* 0x6E (bit 0: a component cable) << 16 | the frame buffer's width and stride (0x48) */
    GC_TR_VI_TFBL, /* the top field's frame buffer register (0x1C) as written */
    GC_TR_WORDS
};
typedef char gc_trace_fits[(GC_TR_WORDS * 4 <= 512) ? 1 : -1];
/* Pad records with SI diagnostics reuse ten crash-only words. A distinct
 * where value keeps older traces readable without treating crash registers
 * as SI data. All four type words are stored without losing error bits. */
#define GC_TR_PAD_SI_TYPES GC_TR_CRASH_R1  /* four words, ports 1-4 */
#define GC_TR_PAD_SISR (GC_TR_CRASH_R1 + 4)
#define GC_TR_PAD_ENABLED_BEFORE (GC_TR_CRASH_R1 + 5)
#define GC_TR_PAD_ENABLED_AFTER (GC_TR_CRASH_R1 + 6)
#define GC_TR_PAD_RAW_ERRS (GC_TR_CRASH_R1 + 7)
#define GC_TR_PAD_NATIVE (GC_TR_CRASH_R1 + 8) /* bits 0-3: native ports; 4-7: played ports (gc_ports_played);
                                               * bit 8: type table available; bit 9: SIProbe hooked */
#define GC_TR_PAD_PROBES (GC_TR_CRASH_R1 + 9) /* SIProbe calls answered as a controller << 16 | all its calls,
                                               * each count's low 16 bits */
/* A disc change's records (GC_TRACE_DISC, gc_disc.h: written at each stop
 * of the motor, each change and when the cover interrupt is raised or
 * left latched) reuse four of them the same way: the disc in (0: disc 1)
 * << 24 | discs changed << 16 | cover interrupts the game took << 8 |
 * changes nobody waited for (each count's low 8 bits), the motor's stops,
 * the DI cover register as the game left it, and the change's state << 24
 * | its alarm queued << 16 | looks at a closed cover. */
#define GC_TR_DISC_STATE GC_TR_CRASH_R1
#define GC_TR_DISC_STOPS (GC_TR_CRASH_R1 + 1)
#define GC_TR_DISC_DICVR (GC_TR_CRASH_R1 + 2)
#define GC_TR_DISC_STEP (GC_TR_CRASH_R1 + 3)
/* LAN play's records (GC_TRACE_BBA) reuse seven crash-only words: what
 * the game sent through the adapter, what IOS refused, what came in and
 * reached the game, what came in and was turned away, the last IOS error,
 * the adapter's state, and frames dropped while the network was down. The
 * log ends when the game starts, so on a real Wii this is the only way to
 * tell "never sent", "IOS refused" and "nothing arrived" apart. */
#define GC_TR_BBA_TX GC_TR_CRASH_R1
#define GC_TR_BBA_TX_DROPPED (GC_TR_CRASH_R1 + 1)
#define GC_TR_BBA_RX (GC_TR_CRASH_R1 + 2)
#define GC_TR_BBA_RX_REFUSED (GC_TR_CRASH_R1 + 3)
#define GC_TR_BBA_LAST_ERROR (GC_TR_CRASH_R1 + 4)
#define GC_TR_BBA_STATE (GC_TR_CRASH_R1 + 5) /* bit 0: adapter ready; bit 1: socket open */
#define GC_TR_BBA_DOWN_DROPS (GC_TR_CRASH_R1 + 6)
/* Heartbeats after a stream request reuse six crash-only words. */
#define GC_TR_STREAM_START GC_TR_CRASH_R1
#define GC_TR_STREAM_LENGTH (GC_TR_CRASH_R1 + 1)
#define GC_TR_STREAM_FETCHED (GC_TR_CRASH_R1 + 2)
#define GC_TR_STREAM_CONSUMED (GC_TR_CRASH_R1 + 3)
#define GC_TR_AI_VR (GC_TR_CRASH_R1 + 4)
#define GC_TR_AI_SC (GC_TR_CRASH_R1 + 5)
/* where: what wrote the record */
#define GC_TRACE_READ 1u
#define GC_TRACE_PAD 2u
#define GC_TRACE_AI 3u
#define GC_TRACE_AR 4u
#define GC_TRACE_JUMP 5u
#define GC_TRACE_BEAT 6u
#define GC_TRACE_FATAL 7u   /* the game crashed: beat_pc/lr/msr are the crash's SRR0, LR, SRR1 */
#define GC_TRACE_COMMAND 8u /* a DVDLow command that is not a read */
#define GC_TRACE_LEAVE 9u   /* the player held HOME: ES_LaunchTitle is next */
#define GC_TRACE_RESTART 10u /* the game is restarted (Reset): MEM1 goes back as it was at the jump */
#define GC_TRACE_EXEC 11u   /* the game switches to another program: exec.txt written, the way back next */
#define GC_TRACE_PAD_SI 12u /* a pad record with the crash-word overlay above */
#define GC_TRACE_DISC 13u   /* a two-disc game's disc change moved on (gc_disc.h) */
#define GC_TRACE_HID 14u    /* crash_r1 overlay: VID/PID, diagnostic, result, pad slot */
#define GC_TRACE_PROGRAM 15u /* a program the game loaded itself starts (gc_programs.h) */
#define GC_TRACE_STREAM 16u /* a heartbeat with disc audio diagnostics */
#define GC_TRACE_BBA 17u    /* crash_r1 overlay: the Broadband Adapter's LAN counts (below) */
/* The last records of the trace go round; the others stay. */
#define GC_TRACE_RING 16u

/* gc_rt_context.vi_shown: the VI's registers 0x00-0x2b (timing, frame
 * buffers) as eleven words, then 0x48 (the fetch width and scaling) and
 * 0x6c (the clock), each word two 16-bit registers. */
#define GC_VI_SAVED_WORDS 13u
/* gc_rt_context.vi_at_jump: the VI's registers 0x00-0x77. */
#define GC_VI_HANDOVER_WORDS 30u

/* gc_rt_context.flags */
#define GC_FLAG_PRESS 1u  /* tests without a controller: port 1 presses A, B and Start in turn */
#define GC_FLAG_CRASH 4u  /* tests of the crash screen: the 600th pad read takes a program exception */
#define GC_FLAG_LEAVE 2u  /* tests of the way back: port 1 holds L, R, Z and Start from the 1800th pad read;
                           * with GC_FLAG_CRASH, the crash screen takes A after twenty seconds */
#define GC_FLAG_REMOTE_RUMBLE 256u  /* Settings' Wii Remote rumble (and the game's own) is on: PADControlMotor rumbles a remote */
#define GC_FLAG_RUMBLE_TEST 512u  /* tests in Dolphin (with the test remote): the game's own PADControlMotor is called
                                   * for the test remote's port, rumble then stop, every 240 pad reads */
#define GC_FLAG_FAKE_REMOTE 2048u  /* tests in Dolphin: a made-up Wii Remote instead of the Bluetooth (gc_bt_fake) */
#define GC_FLAG_FAKE_PRO 1024u  /* with GC_FLAG_FAKE_REMOTE: the made-up controller is a Wii U Pro Controller */
#define GC_FLAG_CRASH_BLACK 64u  /* with GC_FLAG_CRASH: the screen is blanked first, as VISetBlack does (no active lines) */
#define GC_FLAG_STREAM_ONLY 32u  /* tests: AI buffers that carry disc music carry it alone (the game's own sound cleared) */
#define GC_FLAG_PROGRESSIVE 8u  /* 480p: VIConfigure's NTSC interlaced modes become progressive (gc_on_vi_configure) */
#define GC_FLAG_RESET_TEST 128u  /* tests of the restart: a Reset press at the 1500th pad read and at the 3600th */
#define GC_FLAG_EXEC_TEST 4096u  /* tests of a program switch (gc_on_boot_dol) in a game without one: at the 1500th
                                  * pad read, to the disc's own program with one argument, "rwtest" */
#define GC_FLAG_DISC_TEST 8192u  /* tests of a two-disc game's change in Dolphin: the motor is stopped at the 1500th
                                  * pad read and the 2200th (GC_DISC_TEST_*), as DVDLowStopMotor would stop it */
#define GC_DISC_TEST_FIRST 1500u
#define GC_FLAG_SD_SLOW 0x20000u  /* tests: SD requests take at least 1.5 ms plus 0.12 ms per KiB */
#define GC_DISC_TEST_SECOND 2200u  /* early enough that its records stay in the trace's kept part (GC_TRACE_RING) */
#define GC_FLAG_WIDEN 16u  /* 16:9: perspective projections are drawn 3/4 as wide (gc_on_projection); off with the
                            * hook on, the test of the hook alone (sd:/riftwii/gc/test/nowiden): copied, not widened */
#define GC_FLAG_PAD_TRACE_PENDING 32768u  /* diagnostic PAD state to write at the next heartbeat, outside PADRead */
#define GC_FLAG_TRACE_GAMEPLAY 16384u  /* sd:/riftwii/gc/test/trace: repeated SD writes are explicitly requested */
#define GC_FLAG_OLD_REBOOT 0x10000u  /* the program-switch hook is on __OSReboot(resetCode, forceMenu), an SDK before
                                      * __OSBootDolSimple: the program is the offset at GC_OS_BOOT_DOL */
#define GC_OS_BOOT_DOL 0x800030ECu   /* that SDK's OSResetSystem puts OSSetBootDol's offset here (0: none named) */
#define GC_FLAG_HOME_ONLY 0x80000u  /* Settings > Leaving a game, HOME only: L, R, Z and Start held do not leave */
#define GC_FLAG_NO_SI_SAMPLE 0x40000u  /* tests in Dolphin (sd:/riftwii/gc/test/nosisample): the SI's polling
                                        * interrupt is kept off, as a Wii with no GameCube controller plugged in
                                        * never raises it, so the PAD sampling stand-in runs (gc_sample_tick) */
#define GC_FLAG_NO_AR_HOLD 0x100000u  /* diagnostics (sd:/riftwii/gc/test/noarhold): let ARAM DMA interrupts fire
                                       * right away instead of holding ARINTMSK back on an alarm (gc_ar_hold) */

/* Every flag shares the one word, so each must be its own single bit: the
 * sum equals the OR only when no two overlap, and a flag added on a bit that
 * is already taken (as GC_FLAG_DISC_TEST and GC_FLAG_PAD_TRACE_PENDING once
 * were) stops the build. */
#define GC_FLAGS_ALL_OR (GC_FLAG_PRESS | GC_FLAG_CRASH | GC_FLAG_LEAVE | GC_FLAG_REMOTE_RUMBLE | GC_FLAG_RUMBLE_TEST | \
                         GC_FLAG_FAKE_REMOTE | GC_FLAG_FAKE_PRO | GC_FLAG_CRASH_BLACK | GC_FLAG_STREAM_ONLY | \
                         GC_FLAG_PROGRESSIVE | GC_FLAG_RESET_TEST | GC_FLAG_EXEC_TEST | GC_FLAG_DISC_TEST | \
                         GC_FLAG_SD_SLOW | GC_FLAG_WIDEN | GC_FLAG_PAD_TRACE_PENDING | GC_FLAG_TRACE_GAMEPLAY | \
                         GC_FLAG_OLD_REBOOT | GC_FLAG_NO_SI_SAMPLE | GC_FLAG_HOME_ONLY | GC_FLAG_NO_AR_HOLD)
#define GC_FLAGS_ALL_SUM (GC_FLAG_PRESS + GC_FLAG_CRASH + GC_FLAG_LEAVE + GC_FLAG_REMOTE_RUMBLE + GC_FLAG_RUMBLE_TEST + \
                          GC_FLAG_FAKE_REMOTE + GC_FLAG_FAKE_PRO + GC_FLAG_CRASH_BLACK + GC_FLAG_STREAM_ONLY + \
                          GC_FLAG_PROGRESSIVE + GC_FLAG_RESET_TEST + GC_FLAG_EXEC_TEST + GC_FLAG_DISC_TEST + \
                          GC_FLAG_SD_SLOW + GC_FLAG_WIDEN + GC_FLAG_PAD_TRACE_PENDING + GC_FLAG_TRACE_GAMEPLAY + \
                          GC_FLAG_OLD_REBOOT + GC_FLAG_NO_SI_SAMPLE + GC_FLAG_HOME_ONLY + GC_FLAG_NO_AR_HOLD)
/* The runtime is built as C99 (-Wpedantic rejects _Static_assert), so C uses an
 * array whose size goes negative when the check fails. */
#ifdef __cplusplus
#define GC_FLAG_CHECK(name, condition, message) static_assert(condition, message)
#else
#define GC_FLAG_CHECK(name, condition, message) typedef char name[(condition) ? 1 : -1]
#endif
GC_FLAG_CHECK(gc_flags_distinct, GC_FLAGS_ALL_OR == GC_FLAGS_ALL_SUM, "GC_FLAG_* values must be distinct bits");
#define GC_FLAG_IS_BIT(flag) ((flag) != 0u && ((flag) & ((flag) - 1u)) == 0u)

/* The flags that only test runs set (the files in sd:/riftwii/gc/test/). A
 * release build leaves their code out, as it does the test remote (#506):
 * GC_TEST_FLAG reads as 0 there, so the compiler drops each test branch and
 * the game keeps those bytes of MEM1. They are the switches that act for
 * the player, which a release plugin never sets (its player_test_switch).
 * The diagnostics a tester may be asked to switch on on a Wii stay in both
 * builds: GC_FLAG_SD_SLOW, the trace, GC_FLAG_NO_SI_SAMPLE and GC_FLAG_NO_AR_HOLD. */
#define GC_TEST_ONLY_FLAGS (GC_FLAG_PRESS | GC_FLAG_CRASH | GC_FLAG_CRASH_BLACK | GC_FLAG_LEAVE | GC_FLAG_RUMBLE_TEST | \
                            GC_FLAG_STREAM_ONLY | GC_FLAG_RESET_TEST | GC_FLAG_EXEC_TEST | GC_FLAG_DISC_TEST)
#ifdef RT_TEST_BUILD
#define GC_TEST_FLAG(ctx, flag) ((ctx)->flags & (flag) & GC_TEST_ONLY_FLAGS)
#else
#define GC_TEST_FLAG(ctx, flag) ((void)(ctx), 0u)
#endif

/* A function tools/gc_io_emutest.py calls by its symbol in the blob's ELF.
 * The blob is linked with LTO, which may inline such a function into its
 * caller or split it into ".part"/".constprop" copies, leaving no symbol to
 * call with the original arguments; noipa keeps it whole and named. GCC
 * only: clang (host tests on a Mac) has no noipa and needs none. */
#if defined(__GNUC__) && !defined(__clang__)
#define GC_EMUTEST_ENTRY __attribute__((noipa))
#else
#define GC_EMUTEST_ENTRY
#endif
GC_FLAG_CHECK(gc_flags_single_bits, GC_FLAG_IS_BIT(GC_FLAG_PRESS) &&
                  GC_FLAG_IS_BIT(GC_FLAG_CRASH) &&
               GC_FLAG_IS_BIT(GC_FLAG_LEAVE) &&
               GC_FLAG_IS_BIT(GC_FLAG_REMOTE_RUMBLE) &&
               GC_FLAG_IS_BIT(GC_FLAG_RUMBLE_TEST) &&
               GC_FLAG_IS_BIT(GC_FLAG_FAKE_REMOTE) &&
               GC_FLAG_IS_BIT(GC_FLAG_FAKE_PRO) &&
               GC_FLAG_IS_BIT(GC_FLAG_CRASH_BLACK) &&
               GC_FLAG_IS_BIT(GC_FLAG_STREAM_ONLY) &&
               GC_FLAG_IS_BIT(GC_FLAG_PROGRESSIVE) &&
               GC_FLAG_IS_BIT(GC_FLAG_RESET_TEST) &&
               GC_FLAG_IS_BIT(GC_FLAG_EXEC_TEST) &&
               GC_FLAG_IS_BIT(GC_FLAG_DISC_TEST) &&
               GC_FLAG_IS_BIT(GC_FLAG_SD_SLOW) &&
               GC_FLAG_IS_BIT(GC_FLAG_WIDEN) &&
               GC_FLAG_IS_BIT(GC_FLAG_PAD_TRACE_PENDING) &&
               GC_FLAG_IS_BIT(GC_FLAG_TRACE_GAMEPLAY) &&
               GC_FLAG_IS_BIT(GC_FLAG_OLD_REBOOT) &&
               GC_FLAG_IS_BIT(GC_FLAG_NO_SI_SAMPLE) &&
               GC_FLAG_IS_BIT(GC_FLAG_HOME_ONLY) &&
               GC_FLAG_IS_BIT(GC_FLAG_NO_AR_HOLD),
               "GC_FLAG_* values must be single bits");

/* A stopped game's crash record remains available to problem reports
 * without making normal play wait for diagnostic SD writes. */
static inline int gc_trace_allowed(uint32_t flags, uint32_t where) {
    return where == GC_TRACE_FATAL || where == GC_TRACE_HID || where == GC_TRACE_BBA ||
           (flags & GC_FLAG_TRACE_GAMEPLAY) != 0;
}

/* The callers of GXSetProjection that gc_on_projection notes for the
 * trace, the first ones seen: four words each, the return address, the
 * perspective calls from there, and that first matrix's [0][0] and
 * [1][1] (float bits, as the game gave them: their ratio is the shape of
 * the picture it draws, 0.75 for one 4:3 wide). */
#define GC_PROJECTION_CALLERS 4u

/* Disc audio streaming (the drive's own ADPCM, 48 kHz stereo): what the
 * drive would have played into the AI is decoded here and mixed into the
 * game's audio as it goes out. In MEM1 beside the blob (loader-placed).
 *
 * The ADPCM comes off the card into a ring ahead of the decoder. The card
 * is read by worker top-ups queued from PADRead, disc reads, the start
 * of a stream and AIInitDMA when the ring runs low. The AI interrupt
 * only decodes already fetched bytes:
 * waiting for the card there held up the game's next audio buffer. The two
 * sides each own one counter: `fetched` (the card side) and `consumed`
 * (the decoder), so neither waits for the other. */
#define GC_STREAM_CHUNK 0x2000u  /* the most one top-up reads: about 0.15 s of music */
struct gc_rt_stream {
    uint32_t playing;         /* a stream is set (AudioStream with a length) */
    uint32_t start;           /* the stream being read ahead, disc bytes */
    uint32_t length;
    uint32_t pos;             /* the next disc byte to read into the ring */
    uint32_t next_start;      /* read after this one ends (the drive's queue); 0 length: stop */
    uint32_t next_length;
    uint32_t buf;             /* the ring, 32-byte aligned (loader-placed) */
    uint32_t buf_bytes;       /* its size, a multiple of GC_STREAM_CHUNK */
    uint32_t fetched;         /* bytes put into the ring so far (the card side only) */
    uint32_t consumed;        /* bytes decoded from it so far (the decoder only) */
    int32_t hist[4];          /* left hist1, hist2, right hist1, hist2 */
    int16_t left[28];
    int16_t right[28];
    uint32_t sample;          /* the next of left/right to use, 28: decode another block */
    uint32_t phase;           /* 48 to 32 kHz: two of every three samples */
    uint32_t mixes;
    uint32_t refills;
    uint32_t starved;         /* AI buffers the ring ran dry in (part of their music missing) */
    uint32_t fetch_busy;      /* top-ups put off because the card was in use */
    uint32_t ended;           /* the last stream is all in the ring: playing stops when it is decoded */
    uint32_t pad[1];
};

/* The restart (Reset): MEM1 as the loader left it at the jump, kept in
 * MEM2 (riftwii/gcreset.hpp's plan_gc_restart), put back region by region
 * in order. `source` 0: the region is zeroed. */
struct gc_restart_region {
    uint32_t address;
    uint32_t length;
    uint32_t source;
};
#define GC_RESTART_REGIONS 24u

/* OSResetSystem's `reset`. */
#define GC_OS_RESET_RESTART 0u
#define GC_OS_RESET_HOTRESET 1u
#define GC_OS_RESET_SHUTDOWN 2u

/* Luigi's Mansion's loads remembered with the heap they were queued from. */
#define GC_LOAD_SLOTS 8u

/* The OSAlarm the callbacks run from: the SDK's is 0x28 bytes. */
#define GC_ALARM_BYTES 0x40u
/* The PAD sampling stand-in (gc_sample_tick): a tick a frame (the time
 * base's 60.75 MHz / 60), and the ticks in a row without a PADRead before
 * it starts calling the game's sampling. */
#define GC_SAMPLE_TICKS 1012500u
#define GC_SAMPLE_QUIET_TICKS 6u
#define GC_IPC_TIMEOUT 50000000u  /* polls of the IPC registers before giving up */

/* TGC images a bonus disc's menu can start a game from (gc_on_tgc_read).
 * The Mario Kart: Double Dash!! Bonus Disc has 13, its playable demos
 * (Mario Party 5, Sonic Heroes, ...) after the first 8: with room for 8,
 * starting one went unseen and the menu's own loader hung. */
#define GC_TGC_MAX 32u

struct gc_rt_context {
    uint32_t magic;
    /* Loader-filled. */
    uint32_t sdio_fd;         /* /dev/sdio/slot0, the card selected */
    uint32_t sdhc;            /* 1: CMD18 takes a sector, 0: a byte offset */
    uint32_t runs;            /* struct gc_rt_run[run_count] */
    uint32_t run_count;
    uint32_t set_alarm;       /* the game's OSSetAlarm, or libogc's SYS_SetAlarm when ogc_create_alarm is set */
    uint32_t alarm_entry;     /* this blob's alarm handler */
    uint32_t ogc_create_alarm; /* libogc's SYS_CreateAlarm, 0: the SDK's OSSetAlarm is used */
    uint32_t ogc_alarm_entry; /* this blob's libogc alarm callback */
    uint32_t di_handler;      /* libogc: the game's DI interrupt handler (gc_on_di_start), 0: DVDLow hooks */
    uint32_t bounce;          /* 32-byte aligned, bounce_bytes (a multiple of 512) */
    uint32_t bounce_bytes;
    uint32_t delay_ticks;     /* how soon the callback runs */
    uint32_t drive_timing;    /* 1: a read's callback waits as long as a GameCube drive would take (gc_drive_ticks) */
    /* State. */
    uint32_t last_read_end;   /* where the last read ended on the disc, for the seek */
    uint32_t pending_cb;      /* the callback the alarm runs, 0: none */
    uint32_t pending_type;
    /* The read under way (gc_on_read): the alarm copies it from the SD
     * card a piece at a time, after the game's DVDLowRead has returned. */
    uint32_t read_state;      /* GC_READ_* */
    uint32_t read_addr;       /* where the rest goes */
    uint32_t read_length;     /* what is still to copy */
    uint32_t read_offset;     /* the rest's place on the disc */
    uint32_t read_cb;         /* the game's callback once all of it is there */
    uint32_t read_failed;     /* 1: a piece could not be read (the callback gets an error) */
    uint32_t read_started;    /* timebase when the game asked */
    uint32_t read_drive_ticks; /* how long a GameCube drive takes for it; 0: Fast */
    uint32_t alarm_queued;    /* 1: `alarm` is in the OS's queue (gc_arm) */
    /* Luigi's Mansion's file loader (gc_on_load_queued and on), loader-found. */
    uint32_t load_post;       /* post(request): hands the request to the loading thread */
    uint32_t load_group;      /* old = group(id): the heaps' group ID for what is allocated next */
    uint32_t load_alloc;      /* alloc(length, alignment) from the current heap */
    uint32_t loads_steered;   /* buffers allocated from the heap their load was queued from */
    uint32_t load_heap_offset; /* JKRHeap's current heap: its offset from r13 (the game's small data) */
    uint32_t load_saved_heap; /* the temporary heap the callbacks interrupted; 0: no steering */
    uint32_t load_next;       /* the next slot of load_request/load_heap to take */
    uint32_t load_request[GC_LOAD_SLOTS]; /* queued requests (they come from a pool, reused) */
    uint32_t load_heap[GC_LOAD_SLOTS];    /* and the heap current when each was queued */
    /* Counters, for the log and a memory dump. */
    uint32_t commands;
    uint32_t reads;
    uint32_t read_bytes;
    uint32_t sd_requests;
    uint32_t failures;
    int32_t last_error;
    uint32_t last_offset;
    uint32_t di_regs;         /* where the game's DI register reads were sent (its 0xCC006000) */
    uint32_t stream;          /* struct gc_rt_stream */
    uint32_t flags;           /* GC_FLAG_* */
    uint32_t pad_reads;
    uint32_t trace_sector;    /* the trace's first sector, 0: no trace */
    uint32_t trace_count;     /* its records */
    uint32_t trace_buf;       /* 512 bytes, 32-byte aligned */
    uint32_t trace_seq;
    uint32_t card_rca;        /* for CMD13 after a write */
    uint32_t ai_dmas;
    uint32_t ar_dmas;
    uint32_t alarms;
    uint32_t last_ar[4];
    uint32_t storage_busy;    /* owns shared IPC, vectors, bounce and trace buffers */
    uint32_t xfb;             /* the frame on screen at the jump (YUYV), turned blue by a crash; 0: none */
    uint32_t xfb_bytes;
    /* The heartbeat: an OSAlarm of its own every half second once the
     * game reads, noting where the game was when it went off (the
     * decrementer interrupt's saved context), for a run that hangs. */
    uint32_t beat_ticks;      /* loader-filled, 0: no heartbeat */
    uint32_t beats;
    uint32_t beat_pc;
    uint32_t beat_lr;
    uint32_t beat_msr;
    /* The guard: IOS keeps live globals at 0x80003100-0x800031ff on a Wii
     * and writes them while it works (a counter at 0x800031a0 at least),
     * but a GameCube game has code there. The loader's copy of the game's
     * bytes is compared after every IOS request and written back. */
    uint32_t guard_addr;      /* loader-filled, 0: none */
    uint32_t guard_hits;      /* words found changed and put back */
    uint32_t guard_first_request; /* sd_requests when the first was found */
    uint32_t guard_first_offset;
    uint32_t guard_first_value;
    uint32_t guard_copy[64];
    uint32_t bt;              /* struct gc_bt (loader-placed), 0: no Wii Remotes */
    uint32_t card;            /* struct gc_card (loader-placed), 0: the real slot A */
    uint32_t gcad;            /* struct gc_gcad (loader-placed, gc_gcad.h), 0: no GameCube adapter */
    /* A game on the USB drive: its GC_RUN_USB runs (and an RVZ's pieces)
     * are read through d2x's /dev/usb2, which the loader opened under the
     * d2x cIOS the game runs on. d2x's USB driver writes only to MEM2, so
     * they go through the bounce buffer. */
    uint32_t usb_fd;          /* 0xFFFFFFFF: the game is not on USB */
    uint32_t usb_keep_sector; /* a sector of the image, read when the drive has been quiet */
    uint32_t usb_keep_ticks;  /* timebase ticks of quiet before that read, 0: never */
    uint32_t usb_last_read;   /* timebase of the last read from the drive */
    uint32_t usb_requests;
    uint32_t usb_failures;
    uint32_t usb_keepalives;
    /* An RVZ game (the blob's RVZ build): the disc's GC_RUN_RVZ runs are
     * read from it. */
    uint32_t rvz;             /* struct gc_rvz (loader-placed), 0: an ISO */
    uint32_t cold;            /* struct gc_rt_cold (loader-placed in MEM2), never 0 */
    uint32_t rvz_ticks;       /* timebase ticks spent in its reads (card and decoding), wraps */
    uint32_t test_motor;      /* GC_FLAG_RUMBLE_TEST: the game's PADControlMotor (hooked), 0: not found */
    /* The way back to RiftWii: holding HOME (or L, R, Z and Start, unless
     * GC_FLAG_HOME_ONLY) for leave_hold ticks launches the title in
     * leave_buf through /dev/es. */
    uint32_t leave_fd;        /* /dev/es, opened by the loader; 0xFFFFFFFF: no way back */
    uint32_t leave_buf;       /* GC_LEAVE_BYTES, aligned: title at 0, ticket view at 0x20, then private IPC */
    uint32_t leave_hold;      /* timebase ticks */
    uint32_t leave_since;     /* when the hold began (low bit set), 0: not held */
    uint32_t crash_card;      /* the crash screen's card and strip, GC_CRASH_SCREEN_BYTES (loader-placed), 0: none */
    uint32_t leave_card_activity; /* the memory card's activity at the last pad read */
    uint32_t leave_card_quiet;    /* since when the card has had no write or erase (timebase) */
    uint32_t ipc_no_timeout;      /* 1: the request being sent waits for its reply however long (the launch) */
    uint32_t crash_a_was_down;    /* the crash screen: A was down at the last look */
    /* The picture options (the game's Options: 480p, 16:9). */
    uint32_t vi_configures;
    uint32_t vi_mode;         /* GC_TR_VI_MODE */
    uint32_t projections;     /* perspective projections seen (16:9 on) */
    uint32_t orthographics;   /* orthographic ones, left alone */
    /* The ARAM interrupt held back as long as a GameCube's transfer
     * (gc_ar_hold): the transfers held; without the hold, the longest
     * wait for one to be pending (gc_after_ar_dma); the holds let go with
     * the hardware still busy long past their time, or waits that ran out. */
    uint32_t ar_waits;
    uint32_t ar_wait_longest;
    uint32_t ar_wait_timeouts;
    uint32_t vi_width;        /* Picture width (gc_video.h's vi_width): 0 the game's own */
    uint32_t vi_copy[16];     /* the copy of the game's GXRenderModeObj VIConfigure gets (0x3C bytes, gc_video.h) */
    /* The restart (Reset, gc_on_hot_reset), loader-filled: the game's
     * entry, the regions to put back (struct gc_restart_region in MEM2,
     * 0: no restart) and the game's OSResetSystem. */
    uint32_t entry;
    uint32_t restart_regions;
    uint32_t restart_count;
    uint32_t restart_stack;       /* the stack the putting back runs on (MEM2): the game's own is in what is put back */
    uint32_t reset_system;
    uint32_t restarts;
    uint32_t resets_asked;        /* the game's OSResetSystem calls */
    uint32_t reset_last;          /* GC_TR_RESET_LAST */
    /* The Reset button as gc_reset_check sees it at each pad read. */
    uint32_t reset_presses;
    uint32_t reset_down_since;    /* when it went down (low bit set), 0: up */
    uint32_t reset_request_at;    /* when a press ended (low bit set), 0: none waiting */
    uint32_t reset_asked_before;  /* resets_asked then: the game's own call answers the press */
    /* The restart's audio reset (gc_audio_reset): the ARAM interface's
     * size (0x5012) << 16 | refresh (0x501A) and the audio interface's
     * control as they were at the jump, which the first start had. */
    uint32_t ar_config_at_jump;
    uint32_t ai_cr_at_jump;
    uint32_t audio_reset;         /* GC_TR_AUDIO_RESET */
    /* A switch to another program on the disc (gc_on_boot_dol): the one
     * sector of sd:/riftwii/gc/exec.txt, loader-made; 0: switches run as
     * the game makes them. */
    uint32_t exec_sector;
    uint32_t si_type_cache;   /* the game's four SI type words, structurally found; 0: unavailable */
    int32_t pad_enabled_offset; /* EnabledBits relative to the game's r13; 0: unsupported */
    uint32_t pad_enabled_before; /* before the original PADRead, or GC_PORTS_ENABLED_UNKNOWN */
    uint32_t native_ports;      /* controllers identified earlier, until an enabled read finds an unplug */
    uint32_t pad_raw_errs;      /* original PADRead errors, a byte per port, port 1 first */
    uint32_t pad_filled_errs;   /* errors after adapter and remote filling */
    uint32_t pad_played;        /* the ports a remote or the adapter filled in the last PADRead (gc_ports_played) */
    uint32_t pad_idle;          /* the ports a probe finds nothing on (gc_ports_idle_update) */
    uint8_t pad_transfer_reads[4]; /* each port's reads in a row with nothing there */
    uint32_t si_probe;          /* the game's SIProbe, hooked; 0: not found, the game's own answers stand */
    uint32_t si_probes;         /* the game's SIProbe calls */
    uint32_t si_probes_answered; /* those answered as a controller for a remote's or the adapter's port */
    /* A bonus disc's menu starting a game packed in a TGC image on the
     * disc (gc_on_tgc_read): exec.txt's sector again (0: such starts run
     * as the menu makes them), and how many TGCs gc_rt_cold.tgc lists. */
    uint32_t tgc_sector;
    uint32_t tgc_count;
    /* Where the disc ID is read from (DVDLowReadDiskID): 0, or the packed
     * disc's header when the game is one from a TGC image. */
    uint32_t disc_id_offset;
    /* The game's ARStartDMA expects a MEM1 address. Keep the context's
     * remaining offsets stable for trace readers. */
    uint32_t aram_scratch __attribute__((aligned(32)));
    uint32_t reserved_scratch[7];
    uint8_t alarm[GC_ALARM_BYTES] __attribute__((aligned(32)));
    uint8_t beat_alarm[GC_ALARM_BYTES] __attribute__((aligned(32)));
    /* The callback heap policy's four r13 displacements, loader-found:
     * the game's two main heaps, then JKRHeap's system and root heaps.
     * Kept at the end so existing trace/context offsets stay unchanged. */
    uint32_t load_root_heap_offsets[GC_LOAD_ROOT_HEAPS];
    /* A two-disc game: struct gc_disc_change (gc_disc.h, loader-placed in
     * MEM2) with both discs' runs; 0: one disc, and a stop of the motor is
     * only answered. In the bytes the struct's 32-byte alignment pads it
     * to anyway, so the context's size stays the same. */
    uint32_t disc_change;
    /* One cooperative I/O worker, resumed only by io_alarm. Its private
     * stack keeps the read/RVZ/write continuation while IOS works. */
    uint32_t io_stack;        /* loader-filled, GC_IO_STACK_BYTES in MEM2 */
    uint32_t io_sp;
    uint32_t io_caller_sp;
    uint32_t io_running;      /* on the private stack now (not merely waiting) */
    uint32_t io_job;          /* GC_IO_*; nonzero until the worker has returned */
    uint32_t io_ticks;        /* current CPU slice's start */
    uint32_t io_reply;        /* shared-buffer reply collected by another IPC user */
    uint32_t io_pending;      /* shared IPC request's physical address */
    uint32_t read_generation; /* a replacement command invalidates a suspended copy */
    uint32_t stream_generation;
    uint32_t io_maintenance;  /* another bounded card flush is due */
    uint32_t io_buffer;       /* 64 KiB staging: cancelled reads never publish their DMA */
    uint32_t io_queued;
    uint32_t io_trace_where;  /* coalesced diagnostic write, outside game hooks */
    uint32_t read_tgc_watch;  /* a normal read, not ReadDiskID */
    uint32_t ipc_sending;     /* X1 sent, Y2 not yet acknowledged; survives a worker yield */
    uint32_t io_buffers_idle; /* checkpoint/modelled wait: private controller requests may run */
    uint32_t io_stream_restart; /* a leave discarded an unpublished ring top-up */
    uint8_t io_alarm[GC_ALARM_BYTES] __attribute__((aligned(32)));
    /* Programs the game loads itself (gc_programs.h): their struct
     * gc_programs in MEM2 (loader-placed, 0: none), how many have started,
     * the one running (0: the disc's own) and the patches put into reads. */
    uint32_t programs;
    uint32_t program_starts;
    uint32_t program_current;
    uint32_t program_patches;
    /* The PAD sampling stand-in (gc_sample_tick): the program's SDK
     * SamplingHandler(interrupt, context), loader-found (0: none, and the
     * stand-in stays off), pad_reads at its last tick, its ticks in a row
     * with no PADRead from elsewhere, the calls it made, and whether its
     * alarm is in the OS's queue. */
    uint32_t pad_sampling;
    uint32_t sample_reads;
    uint32_t sample_quiet;
    uint32_t samples_stood_in;
    uint32_t sample_queued;
    /* Volume boost (gc_volume.h): the gain in 1/256ths each AI buffer is
     * scaled by in gc_on_ai_dma (loader-filled; 0 or GC_VOLUME_UNITY: off),
     * and the fingerprint (gc_volume_print) of the last buffer handed
     * over, as the AI plays it, so one handed over again unchanged (a mixer
     * that fell behind replays its last) is not made louder twice. */
    uint32_t volume_gain;
    uint32_t volume_last;
    uint32_t volume_buffers;  /* buffers scaled, for a memory dump */
    /* A Triforce arcade game: its boards' struct gc_tri (gc_tri.h,
     * loader-placed in MEM2); 0: a GameCube game. In the bytes the alarm's
     * 32-byte alignment pads to anyway, so the context's size stays. */
    uint32_t tri;
    /* The GameCube controllers' calibrations (rtpadcal.h's table,
     * loader-placed in MEM2), 0: none stored. The Wii's own ports take
     * theirs in gc_on_pad_read, the adapter's and the USB pads' in the
     * driver (gc_gcad's copy of the address). In the bytes sample_alarm's
     * 32-byte alignment pads anyway: the context is full to its room. */
    uint32_t pad_cal;
    uint8_t sample_alarm[GC_ALARM_BYTES] __attribute__((aligned(32)));
};

/* It fits the room gc_entry.S keeps (gc_layout.h); the rest stays zero. */
GC_FLAG_CHECK(gc_rt_context_fits, sizeof(struct gc_rt_context) <= GC_RT_CONTEXT_BYTES,
              "struct gc_rt_context outgrew GC_RT_CONTEXT_BYTES (gc_layout.h): grow it");

/* The part of the blob's state that neither the game nor its hot paths
 * touch, kept in MEM2 (loader-placed, zeroed) so MEM1 keeps only what has
 * to be there: the storage IPC buffers (IOS reads and writes MEM2 as well
 * as MEM1), the VI's registers noted for the crash screen and the
 * hand-over, the projection callers the trace reports, and a crash's
 * registers. 16:9's matrix copy is the one exception, read once a
 * projection by the game's GXSetProjection, which reads MEM2 as well as
 * MEM1. None of it differs between the programs a game loads
 * (gc_programs.h), so it needs no part in their switch, and the loader
 * sets the MEM2 probe (mem2_code, docs/GCMEM2.md), the bonus disc menu's
 * hook and TGC locations, and the crash screen's MEM1 bounds. */
struct gc_rt_cold {
    uint32_t ipc[16] __attribute__((aligned(32)));      /* the IPC request */
    uint32_t vec[8] __attribute__((aligned(32)));       /* three vectors */
    uint32_t request[16] __attribute__((aligned(32)));  /* the SENDCMD block (36 bytes) */
    uint32_t response[8] __attribute__((aligned(32)));
    /* The VI's registers the last time they showed a picture (gc_vi_note):
     * RiftWii's own frame at the jump, then the game's at each heartbeat.
     * A crash puts them back when the screen it finds is blanked, as the
     * SDK keeps it from VIInit until the game's first frame and while it
     * is black (VISetBlack), so the crash screen is seen. */
    uint32_t vi_shown[GC_VI_SAVED_WORDS];
    /* The hand-over to the next title (gc_leave): the VI's registers as
     * RiftWii left them at the jump, the game's TV format interlaced as
     * libogc set it up, noted by gc_on_trace_now and put back blanked
     * (gc_vi_hand_over). Two 16-bit registers a word, from 0x00. */
    uint32_t vi_at_jump[GC_VI_HANDOVER_WORDS];
    uint32_t projection_callers[GC_PROJECTION_CALLERS * 4];
    uint32_t projection[16];  /* 16:9: the widened copy of the game's projection matrix (gc_on_projection) */
    uint32_t exception;       /* set by gc_on_fatal */
    uint32_t dsisr;
    uint32_t dar;
    uint32_t crash_gpr[5];    /* r1, r3, r4, r5, r31 */
    uint32_t crash_chain[4];  /* the saved LRs up the stack: who called whom */
    uint32_t crash_word;
    /* The ARAM interrupt held back (gc_rt.c's gc_ar_hold): the alarm that
     * lets it go, whether that alarm is in the OS's queue, whether the
     * interrupt is held (its ARINTMSK cleared by the blob) and the
     * timebase at which it may come. */
    uint8_t ar_alarm[GC_ALARM_BYTES] __attribute__((aligned(32)));
    uint32_t ar_alarm_queued;
    uint32_t ar_held;
    uint32_t ar_release_at;
    /* Test builds (sd:/riftwii/gc/test/mem2code, docs/GCMEM2.md): a few
     * instructions the loader puts here, in MEM2, that the first pad read
     * calls once the game's OS is up, to prove MEM2 still runs code after
     * OSInit. mem2_code_ran gets what they return (GC_MEM2_CODE_RAN); a
     * MEM2 that no longer runs code stops at the crash screen instead (an
     * ISI at this address). Zero words: no test. */
    uint32_t mem2_code[7] __attribute__((aligned(32)));
    uint32_t mem2_code_ran;
    /* 1: a bonus disc menu's start routine is hooked (gc_on_tgc_start),
     * so the game it starts goes back through RiftWii from there, with
     * the arguments the menu hands it, and its reads of a TGC start
     * nothing (gc_on_tgc_read). The hook clears it as it runs, so a start
     * it could not carry out still has the read rule. Read only then, so
     * it waits here in MEM2. */
    uint32_t tgc_start_hooked;
    /* Each of the disc's TGC images (gc_rt_context.tgc_count of them): its
     * offset on the disc and where its program lies there, loader-found
     * from the disc's FST. Read only by the TGC watch, on a disc read, so
     * MEM2 has them rather than the MEM1 context. */
    uint32_t tgc_offset[GC_TGC_MAX];
    uint32_t tgc_dol_start[GC_TGC_MAX];
    uint32_t tgc_dol_end[GC_TGC_MAX];
    /* Physical addresses for the crash screen when the resident pieces
     * are at the bottom of the arena. These fit in the tail padding. */
    uint32_t crash_resident_start;
    uint32_t crash_resident_end;
    uint32_t crash_top_reserved;
    /* GameCube Broadband Adapter (gc_bba.h, docs/GCNET.md): MEM2 state
     * placed only when the bba test switch is on and the EXI hooks went
     * in (0: no adapter). */
    uint32_t bba;
    uint8_t bba_mac[6];
    uint8_t bba_mac_pad[2];
    uint32_t bba_irq_pending;
    uint32_t bba_ready;
    uint32_t bba_locked;
    uint32_t bba_tc_callback;
    uint32_t bba_tx_dropped;
    uint8_t bba_alarm[GC_ALARM_BYTES] __attribute__((aligned(32)));
    uint32_t bba_alarm_set;
    uint32_t bba_net;               /* struct gc_bbanet_state* (gc_bbanet.h), 0: stage 2 drop mode */
    int32_t bba_socket;             /* UDP socket, -1 when off */
    int32_t bba_net_fd;             /* /dev/net/ip/top fd, -1 when off */
    uint32_t bba_ip;                /* this Wii's IPv4 address */
    uint32_t bba_broadcast_ip;      /* subnet broadcast IPv4 address */
    uint32_t bba_trace_beats;       /* heartbeats since the last LAN record (GC_TRACE_BBA) */
    uint32_t bba_traced_sum;        /* the counts that record held, summed (0: none written) */
    /* EXILock's callback from a caller refused because channel 0 was
     * taken, called when it's free again (0: none waiting). */
    uint32_t bba_unlock_callback;  /* the adapter's EXILock that was refused */
    uint32_t bba_card_waiting;     /* the memory card's EXILock that was refused */
    /* The game's own SDK holds channel 0's lock for device 1 (SRAM and
     * the clock): its EXILock passed through while the channel was free.
     * EXIUnlock names no device, so this says whose an unlock is. */
    uint32_t chan0_dev1_locked;
    uint32_t bba_dev1_waiting;     /* device 1's EXILock that was refused */
    /* Alarms in a row that found only the SDK's lock bit set (device 1's
     * unlock still on its way through the SDK); capped so a bit that stays
     * set can't keep the alarm going. Device 1's next unlock sets the alarm
     * again anyway. */
    uint32_t chan0_sdk_retries;
};
#define GC_MEM2_CODE_RAN 0x52554E21u /* "RUN!" */
/* IOS reads and writes the four request buffers by DMA, whole 32-byte cache
 * lines each: every one starts on a line, and the struct is whole lines, so
 * nothing after it shares the last one (the loader places it 32-aligned). */
#define GC_COLD_LINE(member) (__builtin_offsetof(struct gc_rt_cold, member) % 32u == 0)
GC_FLAG_CHECK(gc_cold_ipc_line, GC_COLD_LINE(ipc), "gc_rt_cold.ipc must start a cache line");
GC_FLAG_CHECK(gc_cold_vec_line, GC_COLD_LINE(vec), "gc_rt_cold.vec must start a cache line");
GC_FLAG_CHECK(gc_cold_request_line, GC_COLD_LINE(request), "gc_rt_cold.request must start a cache line");
GC_FLAG_CHECK(gc_cold_response_line, GC_COLD_LINE(response), "gc_rt_cold.response must start a cache line");
GC_FLAG_CHECK(gc_cold_whole_lines, sizeof(struct gc_rt_cold) % 32u == 0, "gc_rt_cold must be whole cache lines");

/* `cold` is a 32-bit address, as on the Wii; a host test, whose own
 * struct sits above 4 GB, defines GC_HOST_COLD and gives its own.
 * It is never 0 inside the game: the loader always places the block and
 * refuses to start the game unless it is set and 32-byte aligned
 * (gcnative.cpp), so the blob reads through it with no check. */
#ifndef GC_HOST_COLD
static inline struct gc_rt_cold* gc_cold(const struct gc_rt_context* ctx) {
    return (struct gc_rt_cold*)(uintptr_t)ctx->cold;
}
#else
struct gc_rt_cold* gc_cold(const struct gc_rt_context* ctx);
#endif

#ifdef RT_TARGET_PPC
uint32_t gc_on_read(struct gc_rt_context* ctx, uint32_t addr, uint32_t length, uint32_t offset, uint32_t cb);
uint32_t gc_on_load_queued(struct gc_rt_context* ctx, uint32_t request);
uint32_t gc_on_load_alloc(struct gc_rt_context* ctx, uint32_t length, uint32_t alignment, uint32_t request);
uint32_t gc_on_load_callbacks(struct gc_rt_context* ctx, uint32_t group, uint32_t unused, uint32_t request);
uint32_t gc_on_load_callbacks_done(struct gc_rt_context* ctx, uint32_t group);
uint32_t gc_on_disk_id(struct gc_rt_context* ctx, uint32_t id, uint32_t cb);
uint32_t gc_on_inquiry(struct gc_rt_context* ctx, uint32_t info, uint32_t cb);
uint32_t gc_on_done(struct gc_rt_context* ctx, uint32_t cb);
/* A disc command answered without the disc (a Triforce media board's):
 * counted, the DI's immediate register set to `imm` when `with_imm`, and
 * the callback queued with "transfer complete", as gc_on_done does. */
void gc_di_finish(struct gc_rt_context* ctx, uint32_t cb, int with_imm, uint32_t imm);
uint32_t gc_on_stop_motor(struct gc_rt_context* ctx, uint32_t cb);
uint32_t gc_on_audio_status(struct gc_rt_context* ctx, uint32_t sub, uint32_t cb);
uint32_t gc_on_audio_stream(struct gc_rt_context* ctx, uint32_t sub, uint32_t length, uint32_t offset, uint32_t cb);
void gc_on_trace_now(struct gc_rt_context* ctx, uint32_t where);
uint32_t gc_on_ar_dma(struct gc_rt_context* ctx, uint32_t type, uint32_t main, uint32_t aram, uint32_t length);
void gc_after_ar_dma(struct gc_rt_context* ctx);
uint32_t gc_on_pad_read(struct gc_rt_context* ctx, uint32_t status, uint32_t result);
void gc_before_pad_read(struct gc_rt_context* ctx);
void gc_on_pad_motor(struct gc_rt_context* ctx, uint32_t chan, uint32_t command);
uint32_t gc_on_si_probe(struct gc_rt_context* ctx, uint32_t chan, uint32_t type);
uint32_t gc_on_vi_configure(struct gc_rt_context* ctx, uint32_t mode);
void gc_on_reset_system(struct gc_rt_context* ctx, uint32_t* args);
void gc_on_hot_reset(struct gc_rt_context* ctx, uint32_t code);
void gc_on_boot_dol(struct gc_rt_context* ctx, uint32_t* args);
void gc_on_tgc_start(struct gc_rt_context* ctx, uint32_t file, uint32_t args);
void gc_on_program_start(struct gc_rt_context* ctx, uint32_t index);
uint32_t gc_on_projection(struct gc_rt_context* ctx, uint32_t mtx, uint32_t type, uint32_t caller);
void gc_on_ai_dma(struct gc_rt_context* ctx, uint32_t start, uint32_t length);
void gc_on_alarm(struct gc_rt_context* ctx, uint32_t alarm, uint32_t os_context);
void gc_on_di_start(struct gc_rt_context* ctx);
/* Sets `alarm` (GC_ALARM_BYTES) to call the blob `ticks` from now, through
 * OSSetAlarm or libogc's alarms. Shared with gc_card.c. */
int gc_set_alarm(struct gc_rt_context* ctx, void* alarm, uint32_t ticks);
/* The finished disc read's result to the game. */
void gc_deliver(struct gc_rt_context* ctx);
void gc_on_fatal(struct gc_rt_context* ctx, uint32_t exception, uint32_t os_context, uint32_t dsisr, uint32_t dar);
void gc_on_stray(struct gc_rt_context* ctx, uint32_t os_context, uint32_t ctr);
/* Controllers own separate request buffers, so storage ownership only
 * blocks them while filling shared buffers, outside a pending transaction
 * or an explicit decode/modelled-wait checkpoint.
 * A suspended send must keep its doorbell until its own caller takes Y2. */
static inline int gc_ipc_poll_blocked(const struct gc_rt_context* ctx) {
    return ctx->ipc_sending || (ctx->storage_busy && ctx->io_pending == 0 && !ctx->io_buffers_idle);
}
/* Shared with gc_bt.c. */
void gc_flush(uint32_t address, uint32_t length);
void gc_invalidate(uint32_t address, uint32_t length);
void gc_guard(struct gc_rt_context* ctx);
uint32_t gc_irq_off(void);
void gc_irq_restore(uint32_t msr);
/* Private-stack switch: only callee-saved integer state is needed by the
 * soft-float blob. These functions never enable interrupts. */
void gc_io_init(uint32_t* saved_sp, uint32_t stack_top, struct gc_rt_context* ctx);
void gc_io_switch(uint32_t* saved_sp, uint32_t next_sp);
void gc_io_checkpoint(void* io);
/* A request to IOS (its physical address), sent and taken; the replies
 * that come meanwhile go to gc_ipc_route. 0, or -1000 when IOS takes
 * nothing. */
int32_t gc_ipc_send(uint32_t phys, struct gc_rt_context* ctx);
/* A reply nobody is waiting for: the Wii Remotes' reads (gc_bt.c) or the
 * GameCube adapter's requests (gc_gcad.c); anything else (left from the
 * menu) is dropped. */
void gc_ipc_route(struct gc_rt_context* ctx, uint32_t reply);
int32_t gc_usb_write(struct gc_rt_context* ctx, uint32_t sector, uint32_t count, uint32_t buf);
int32_t gc_sd_write(struct gc_rt_context* ctx, uint32_t sector, uint32_t count, uint32_t buf);
int gc_sd_read(struct gc_rt_context* ctx, uint32_t sector, uint32_t count, uint32_t target);
uint32_t gc_ipc_take(void);
void gc_bbanet_kick_worker(struct gc_rt_context* ctx);
uint32_t gc_bbanet_now_ms(void);
#endif

#endif

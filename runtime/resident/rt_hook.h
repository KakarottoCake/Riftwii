/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_RT_HOOK_H
#define RIFTWII_RT_HOOK_H

/*
 * Layout shared by the resident runtime (freestanding, position-independent
 * PowerPC code copied to the top of the MEM1 arena; its table and buffers
 * go to the top of the MEM2 arena) and the loader that installs it.
 * Every field is a 32-bit unsigned (or a struct of them) so the layout is
 * identical on the host, where the C part is unit-tested, and on the
 * console.
 *
 * The blob starts with rt_blob_header. The loader copies the blob, fills the
 * context, writes the four original instructions of the hooked function into
 * the replay slot, patches the continuation slot with an absolute jump to the
 * hooked function + 16, and finally overwrites the hooked function's first
 * four instructions with an absolute jump to the trampoline.
 *
 * Redirection (E3+): when a DVDLowRead touches the redirect table, the hook
 * swaps the game's IPC callback for the runtime's completion entry and
 * remembers the game's callback in a pending record. The disc read runs as
 * usual; on its reply the completion entry rewrites the MEM/ZERO runs in
 * the game's buffer and then tail-calls the game's callback, so the DVD
 * driver always sees an ordinary asynchronous completion.
 *
 * Virtual window (E5+): files the loader resized or created live at
 * partition offsets above any physical disc (word offsets from
 * virtual_start_words). A read there is rewritten to fetch the same length
 * from the partition start, so the drive never sees the virtual offset,
 * and on completion every byte of the buffer is supplied from the table
 * (gaps read as zero).
 *
 * SD-backed runs (E4+): after the disc reply, the completion entry fetches
 * each SD run in chunks through the game's IOS_IoctlvAsync on the
 * /dev/sdio/slot0 fd the loader opened (SENDCMD CMD18 into the record's
 * bounce buffer, then copied into the game's buffer), registering itself
 * as the callback of every request; the game's callback runs when the
 * last chunk has landed. The card is left selected by the loader.
 *
 * DISC runs (E7+): original bytes of a relocated or partially patched
 * file are fetched the same way with a DVDLowRead on the game's /dev/di
 * fd through the unhooked IOS_IoctlAsync entry (the replay slot), 32-byte
 * aligned into the bounce buffer.
 *
 * RVZ games (docs/RVZ.md; the blob built with RT_RVZ): the disc d2x
 * presents holds only the partitions' headers, so no partition read may
 * reach the drive. The hook answers every DVDLowRead itself: it issues a
 * null round trip (rt_rvz_state) with the completion entry as callback,
 * and the completion serves the read from the RVZ on the card. The
 * gaps between the table's entries and its DISC runs are the RVZ's
 * bytes at the same partition offset: a group's entry is read from the
 * group table the loader wrote to the card (sd:/riftwii/rvz/<ID>.groups),
 * its stored bytes are fetched (from the card, or from the USB drive
 * through d2x's /dev/usb2) into a buffer, decoded
 * (Zstandard, rt_zstd.c) and kept, and each window is copied or unpacked
 * (runtime/rtrvz.h) straight into the game's buffer.
 */

#include <stddef.h>
#include <stdint.h>

#include "rtable.h"
#include "rtfs.h"
#include "rtaes.h"
#include "rtnet.h"
#include "rtrvz.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RT_BLOB_MAGIC 0x5257484Bu    /* 'RWHK' */
#define RT_BLOB_VERSION 6u
#define RT_CONTEXT_MAGIC 0x52574358u /* 'RWCX' */

/* The resident table always has these entries, even when a game's DOL did
 * not link one of the SDK forms.  Async commands 1..7 occupy 0..6; sync
 * commands 1..7 occupy 7..13.  Loader installation decides which nonzero
 * SDK entry points are actually patched. */
#define RT_IPC_COMMANDS 7u
#define RT_IPC_ENTRIES 14u
#define RT_IPC_ASYNC(command) ((uint32_t)(command) - 1u)
#define RT_IPC_SYNC(command) (RT_IPC_COMMANDS + (uint32_t)(command) - 1u)
#define RT_IPC_ASYNC_IOCTL RT_IPC_ASYNC(6u)

/* rt_context.flags */
#define RT_FLAG_GECKO 0x1u /* report DI reads over the USB Gecko in EXI channel gecko_channel */
#define RT_FLAG_FS 0x2u    /* route savegame calls through rtfs (docs section 24) */
#define RT_FLAG_BCA 0x4u   /* answer DVDLowReadDiskBca with a retail Wii disc's BCA (the game is an image) */

/* DVDLowReadDiskBca (ioctl 0xDA) returns the disc's 0x40-byte Burst
 * Cutting Area. On a retail Wii disc it is 0x33 zero bytes, then 0x01,
 * then zeros (Dolphin's DVDInterface answers the same); New Super Mario
 * Bros. Wii checks that and stops a few minutes into play when it does not
 * match. d2x answers it from bytes 0x100-0x13F of the image, which images
 * made from a disc dump usually leave zero. */
#define RT_BCA_BYTES 0x40u
#define RT_BCA_MARK 0x33u  /* the byte that is 1 */

/* Outstanding redirected reads. The DVD driver issues one at a time, but
 * the next may start from the previous one's callback before its record is
 * free; each record holds an RT_BOUNCE_BYTES buffer of the game's MEM2. */
#define RT_MAX_PENDING 2u
#define RT_MAX_RUNS 8u    /* pieces of a read held at a time; longer reads are served in windows */
#define RT_GECKO_MAX_FAILURES 32u /* refused bytes after which Gecko reporting turns itself off */
#define RT_BOUNCE_BYTES 0x4000u   /* bytes one SD request fetches (32 sectors), per pending record */
/* Whole sectors of a run that land 32-byte aligned in the game's buffer
 * are read straight there, up to this many per request (64 KiB): no copy
 * out of the bounce buffer, and a quarter of the requests. */
#define RT_DIRECT_SECTORS 128u
/* A pack on the USB drive: d2x's USB driver writes only into MEM2 (these
 * physical addresses) and takes at most 64 sectors (32 KiB) a request, as
 * the menu reads it (wii/storage/umsdev.cpp); a direct read elsewhere goes
 * through the bounce buffer. The game's MEM2 ends where IOS's starts
 * (0x133E0000 physical, docs/ARCHITECTURE.md "Memory"): d2x's own plugins
 * and IPC buffer live above it, so the drive never writes there directly. */
#define RT_USB_DIRECT_SECTORS 64u
#define RT_MEM2_PHYSICAL_START 0x10000000u
#define RT_MEM2_GAME_PHYSICAL_END 0x133E0000u
#define RT_READ_RETRIES 3u        /* a failed SD or disc request is issued again this often */

/* rt_pending.phase */
#define RT_PHASE_DISC 0u     /* waiting for the disc reply */
#define RT_PHASE_SD 1u       /* an SD request is in flight */
#define RT_PHASE_DISC_RUN 2u /* a DVDLowRead for a DISC run is in flight */
#define RT_PHASE_RVZ_START 3u /* RVZ: the null round trip that starts the read */
#define RT_PHASE_RVZ_ENTRY 4u /* RVZ: a sector of the group table is in flight */
#define RT_PHASE_RVZ_GROUP 5u /* RVZ: a piece of a group's stored bytes is in flight */
#define RT_PHASE_SD_WAIT 6u  /* a null round trip while the card finishes a savegame write */
#define RT_PHASE_RVZ_WAIT 7u /* RVZ: a null round trip before a read of the card (as RT_PHASE_SD_WAIT) */
#define RT_PHASE_NO_DRIVE 8u /* a read the table serves whole: the null round trip that starts it */
#define RT_PHASE_NET_SEND 9u  /* RVZ on a network share: a READ request is being sent */
#define RT_PHASE_NET_RECV 10u /* RVZ on a network share: part of its reply is being received */
#define RT_PHASE_NET_POLL 11u /* IOS waits for socket readiness within the READ's deadline */

/* DI results as the DVD driver sees them (wiibrew /dev/di). */
#define RT_DI_SUCCESS 1
#define RT_DI_ERROR 2 /* handed to the game when an SD read fails: the driver's error path, not silence */

struct rt_blob_header {
    uint32_t magic;                        /* RT_BLOB_MAGIC */
    uint32_t version;                      /* RT_BLOB_VERSION */
    uint32_t blob_size;                    /* bytes, header included */
    uint32_t context_offset;               /* struct rt_context */
    uint32_t hook_offset[RT_IPC_ENTRIES];  /* wrapper entry points */
    uint32_t replay_offset[RT_IPC_ENTRIES]; /* 4 displaced instructions, loader-filled */
    uint32_t continue_offset[RT_IPC_ENTRIES]; /* absolute continuation jumps */
    uint32_t complete_di_offset;           /* completion entry the hook installs as the IPC callback */
    uint32_t complete_fs_offset;           /* savegame completion entry (slice 4B3) */
    /* Synchronous IOS_Open's trampoline runs one loader-filled word after
     * popping its own frame, on the way to the replay [0] and on the way
     * back to the caller [1]: a nop when the hook sits on the function's
     * first instruction, `lwz r1,0(r1)` when it sits on the second (after
     * the function's `stwu`, where code that runs that `stwu` itself and
     * enters at +4, Pulsar's IOS_Open "OpenFix", arrives too): the
     * function's frame is then undone, and the replay makes it again. */
    uint32_t open_undo_offset[2];
    /* The game's own Reset: OSRestart's hook, and its 32-byte replay slot
     * (four displaced words, then the continuation), loader-filled. */
    uint32_t os_restart_offset;
    uint32_t os_restart_replay_offset;
};

typedef char rt_blob_header_layout[(sizeof(struct rt_blob_header) == 208u) ? 1 : -1];

/* /dev/sdio/slot0 SENDCMD request (wiibrew, libogc wiisd.c). 36 bytes. */
struct rt_sdio_request {
    uint32_t cmd;
    uint32_t cmd_type;
    uint32_t rsp_type;
    uint32_t arg;
    uint32_t blk_cnt;
    uint32_t blk_size;
    uint32_t dma_addr;
    uint32_t isdma;
    uint32_t pad0;
};

/* One IPC vector. */
struct rt_ioctlv {
    uint32_t data;
    uint32_t len;
};

/*
 * One redirected read in flight. The IPC buffers (request, response,
 * vectors) each sit in their own 32-byte lines because IOS flushes and
 * invalidates them by line; the runs are computed once when the read is
 * taken (the hook and the completion entry may run on an interrupted
 * thread's stack, so no scratch array lives on the stack). 480 bytes.
 */
struct rt_pending {
    uint32_t in_use;
    uint32_t callback;     /* the game's IPC callback (may be 0) */
    uint32_t user_data;    /* the game's user data */
    uint32_t out;          /* the game's destination buffer */
    uint32_t length;       /* bytes requested */
    uint32_t word_offset;  /* disc offset in 4-byte words, as the game asked */
    uint32_t is_virtual;   /* the offset lies in the virtual window: nothing came from the disc */
    uint32_t run_count;
    /* SD chain state. */
    uint32_t phase;        /* RT_PHASE_* */
    uint32_t run_index;    /* run being served */
    uint32_t run_done;     /* bytes of that run already in the game's buffer */
    uint32_t chunk_bytes;  /* bytes of the run the in-flight request delivers */
    uint32_t chunk_skip;   /* bytes to skip at the start of the bounce buffer */
    uint32_t bounce;       /* RT_BOUNCE_BYTES, 32-byte aligned (loader-filled) */
    uint32_t di_result;    /* the disc reply, handed to the game at the end */
    uint32_t covered;      /* bytes of the request the current runs reach: less than `length`
                            * when the read splits into more than RT_MAX_RUNS pieces, which are
                            * then served RT_MAX_RUNS at a time (windows) */
    struct rt_sdio_request request __attribute__((aligned(32)));  /* offset 0x40; aligns the record */
    uint32_t pad_request[7];         /* [0]: waits for the card (RT_PHASE_SD_WAIT); [1]: a read of the card
                                      * on /dev/sdio/slot0 in flight (savegame commands wait for it) */
    uint32_t response[4];            /* offset 0x80 */
    uint32_t pad_response[4];
    struct rt_ioctlv vec[3];         /* offset 0xA0 */
    uint32_t direct;       /* the in-flight SD chunk is read straight into the game's buffer */
    uint32_t pad_vec;
    uint32_t di_command[8];          /* offset 0xC0: DVDLowRead block for DISC runs */
    rt_run runs[RT_MAX_RUNS];        /* offset 0xE0 */
};

/* Async game callbacks are plain C functions taking (result, user_data).
 * The completion entry tail-calls them from the IPC interrupt, as IOS
 * would; the dispatcher calls one directly only as a last resort (no
 * IOS round trip could be issued), and on the host, where the address
 * would truncate, tests observe that through a hook instead. */
typedef void (*rt_game_callback_fn)(int32_t result, uint32_t user_data);

/*
 * Savegame requests (docs section 24). One request runs at a time on the
 * one engine record; the FS completion entry is the callback of every
 * IOS request the runtime issues for it, told by the tag which record
 * to continue:
 *   FILE    the transfer of the in-flight request (tag: &pend); the
 *           completion sets its status, steps the engine, issues the next
 *           transfer or hands the game's callback to the tail call.
 *   SNOOP   an async open of /dev/fs replayed to IOS with our callback in
 *           place of the game's (tag: a snoop slot); the completion learns
 *           the fd and passes the game's callback on.
 *   DELIVER a ready result for an async call that completed without I/O
 *           (tag: a deliver slot), carried by a null IOS round trip (an SD
 *           GETSTATUS through the unhooked async ioctl) so the game's
 *           callback runs from the IPC interrupt after the call returned,
 *           never inside it. A refusal before the intercepted request is
 *           accepted is returned synchronously with no callback. A rare
 *           permanent refusal while carrying an accepted result fails the
 *           save engine closed; it never becomes an inline callback.
 * Arrivals while the engine is busy: async ones queue (RT_FS_QUEUE deep,
 * started from the completion that frees the engine, or from the
 * thread-side completion of a sync or internal request), sync ones wait
 * on the game's thread, each turn a synchronous SD GETSTATUS through the
 * game's IOS_Ioctl so the thread sleeps and the holder runs (a spin with
 * interrupts on without that original), bounded by the time base. Claims
 * of the engine run with interrupts off: the game's own IPC callbacks may
 * issue async calls, so hooks run in both contexts.
 *
 * A rename from outside the directory into it (the SDK's safe write: a
 * file written under /tmp, then moved; Mario Kart Wii's banner.bin and
 * rksys.dat) imports the file: read from NAND in RT_FS_IMPORT_BYTES
 * pieces, written into the card, deleted from NAND. A synchronous
 * rename does that on the game's thread through its synchronous
 * functions (rt_fs_import). An asynchronous rename runs it as a job
 * (rt_fs_job): the NAND side through the game's asynchronous originals
 * (IOS_OpenAsync, IOS_IoctlAsync GetFileStats, IOS_ReadAsync,
 * IOS_CloseAsync, IOS_IoctlAsync Delete; tag: &job.tag, kind JOB), the
 * card side through the engine's async FILE path (the pend's `job` flag
 * returns the completion to the job instead of to a game callback;
 * behind a busy engine the job's request queues like the game's do, so
 * the game's requests interleave with the import and a sync arrival
 * never waits for the whole file), and the game's callback is the tail
 * call of the completion that ends the job. Without the async originals
 * the async hook falls back to the synchronous import when called on a
 * thread, and refuses with -102 from an IPC callback. A rename out of
 * the directory is refused with -102.
 *
 * <savegame clone>: when the loader created the folder at this launch
 * and the package asked for a clone, the NAND save is copied into it
 * (rt_fs_clone) on the game's thread before its first hooked IOS call
 * is answered: the directory is listed and every file read through the
 * game's own synchronous functions (its uid may read its data; the
 * loader's may not) and written into the card the way an import is,
 * NAND untouched. A file's failure skips it; the game's requests then
 * proceed against whatever was copied.
 * The loader marks a folder whose clone is due with a hidden file
 * "riftwii.cln" inside it (clone_pending is set whenever the marker is
 * there); the runtime deletes the marker once the listing was copied to
 * its end, so a clone that did not get that far (power off, a failed
 * listing) is repeated at the next launch. Hidden card entries are
 * invisible to the game's requests (rtfat skips them); the marker's
 * delete is an internal request that asks for them.
 */
#define RT_FS_SNOOPS 2u
#define RT_FS_DELIVERS 4u
#define RT_FS_QUEUE 4u
/* A save transfer is sent this many times at most before its error
 * reaches the game: a single refused or failed command on the card
 * otherwise fails the game's save call, or leaves a save half-written.
 * Four tries within 35 ms were not enough on a Wii U: a read right after
 * a save write failed, then the controller refused (-4) the next tries,
 * and City Folk said it could not access the Wii's memory (a tester's
 * card log, 2610-178). Eight, with the pauses growing to half a second,
 * give the controller about two seconds to come back. */
#define RT_SD_TRANSFER_TRIES 8u
/* /dev/sdio/slot0 takes one card command at a time: a savegame command
 * sent while a read of the mod's files was in flight failed on hardware,
 * and every command after it for a while (the card log of 2.0.4). The
 * savegame engine and the mod reads therefore wait for each other, and a
 * failed command waits before the next one goes out. */
#define RT_SD_CARD_WAITS 65536u        /* null round trips a command waits for the card at most */
#define RT_SD_BACKOFF_TICKS 121500u    /* 2 ms of time base: the pause after a failure (then 8, 32, 128, 512 ms) */
/* rt_fs_state.wrote while a save write's command is with IOS, from the hand
 * over to its answer: the pad hook's way back (runtime/rtleave.h,
 * RTLEAVE_RESIDENT_WITH_IOS) never leaves then, however long IOS takes. */
#define RT_FS_WRITE_WITH_IOS 2u
#define RT_FS_GATE_TRANSFER 1u         /* rt_fs_state.gate: the transfer goes out after the wait */
#define RT_FS_GATE_STATUS 2u           /* the wait's CMD13 goes out after the wait */

/* The card log: one sector of the card (sd:/riftwii/cardlog.bin, which
 * the loader creates before the game and reads back at its next start)
 * where the savegame engine notes what went wrong with the card during
 * the game, so a failure on hardware can be traced to its cause. Words
 * are big-endian (the Wii's own order). The first RT_CARDLOG_RECORDS
 * events are kept; `events` counts them all. When the game leaves, the
 * sector is written even with no event, so the ES content requests the
 * runtime answered for a pack's DLC reach the menu's problem report: the
 * two words after the savegame counters are theirs. */
#define RT_CARDLOG_MAGIC 0x52574344u  /* "RWCD" */
#define RT_CARDLOG_VERSION 2u            /* 2: the ES counters below */
#define RT_CARDLOG_RECORDS 14u            /* two more header words leave room for 14 */
/* Event kinds. */
#define RT_CARDLOG_REFUSED 1u         /* IOS refused to take a save transfer */
#define RT_CARDLOG_FAILED 2u          /* a save transfer failed */
#define RT_CARDLOG_STATUS_FAILED 3u   /* a CMD13 of the wait after a write failed */
#define RT_CARDLOG_WAIT_TIMEOUT 4u    /* the card was still busy when the wait gave up */
#define RT_CARDLOG_CARD_ERROR 5u      /* the card's status carried write-error bits */
#define RT_CARDLOG_GAVE_UP 6u         /* every try failed: the error reached the game */
#define RT_CARDLOG_MOD_READ 7u        /* a read of the mod's files from the card failed */
/* Event flags. */
#define RT_CARDLOG_WRITE 1u           /* the transfer was a write */
#define RT_CARDLOG_ASYNC 2u           /* on the async path (the IPC interrupt) */
#define RT_CARDLOG_MOD_READING 4u     /* a read of the mod's files was in flight */
/* The card access path, in the header. */
#define RT_CARDLOG_PATH_SDSC 0u       /* /dev/sdio/slot0, byte addresses */
#define RT_CARDLOG_PATH_SDHC 1u       /* /dev/sdio/slot0, block addresses */
#define RT_CARDLOG_PATH_D2X 2u        /* d2x's /dev/sdio/sdhc */
#define RT_CARDLOG_NO_WRITE 0xFFFFFFFFu /* since_write: no write had completed */
#define RT_CARDLOG_MAX_ERRORS 4u       /* a card that takes no log write is not asked again */

struct rt_cardlog_record {
    uint8_t kind;          /* RT_CARDLOG_* kind */
    uint8_t attempt;       /* 1-based try of the transfer (0: not a save transfer) */
    uint16_t flags;        /* RT_CARDLOG_WRITE, _ASYNC, _MOD_READING */
    int32_t result;        /* the IPC result (0 when there was none) */
    uint32_t sector;       /* the transfer's first sector */
    uint32_t count;        /* and its sector count */
    uint32_t status;       /* the card's R1 status: the command's own answer, or the last CMD13's */
    uint32_t time;         /* time base (60.75 MHz) when it happened */
    uint32_t since_write;  /* time base ticks since the last save write completed */
    uint32_t polls;        /* CMD13s sent in the wait so far (WAIT_TIMEOUT, STATUS_FAILED) */
};

struct rt_cardlog {
    uint32_t magic;          /* RT_CARDLOG_MAGIC */
    uint32_t version;        /* RT_CARDLOG_VERSION */
    uint32_t events;         /* events noted, kept or not */
    uint32_t path;           /* RT_CARDLOG_PATH_* */
    uint32_t transfers;      /* rt_fs_state's counters when the log was written */
    uint32_t failures;
    uint32_t retries;
    uint32_t settle_polls;
    /* rt_fs_state.dlc's counters as they stood when the log was written:
     * the ES content requests the card answered for the game (a pack's
     * DLC), and what it answered. */
    uint32_t es_requests;
    uint32_t es_refused;
    uint32_t es_short_reads;
    uint32_t es_card_opens;
    uint32_t es_learned;
    uint32_t spare[3];       /* explicit: zero, so the records start at 64 bytes */
    struct rt_cardlog_record records[RT_CARDLOG_RECORDS];
};
/* Both come out of the game's MEM2 arena. Saves are small and written
 * rarely; a smaller transfer only means a few more round trips. */
#define RT_FS_BOUNCE_BYTES 0x4000u    /* one transfer moves up to 32 sectors */
#define RT_FS_IMPORT_BYTES 0x2000u    /* one NAND read of an imported file */
#define RT_FS_CLONE_MAX 512u          /* files a clone copies at most (ReadDir slots held); the rest count as failures */
#define RT_FS_OP_FILE 1u
#define RT_FS_OP_SNOOP 2u
#define RT_FS_OP_DELIVER 3u
#define RT_FS_OP_JOB 4u
#define RT_FS_OP_CLOSE_SNOOP 5u
/* The asynchronous import's stages: each names the completion the job
 * waits for; its handler consumes `last` and issues the next request. */
#define RT_FS_JOB_IDLE 0u
#define RT_FS_JOB_OPENED 1u        /* IOS_OpenAsync(src) answered: the fd */
#define RT_FS_JOB_STATTED 2u       /* GetFileStats answered: the size */
#define RT_FS_JOB_STAGE_CLEANED 3u
#define RT_FS_JOB_RECOVER_DST_OPENED 4u
#define RT_FS_JOB_RECOVER_DST_CLOSED 5u
#define RT_FS_JOB_RECOVER_BACKUP_DONE 6u
#define RT_FS_JOB_STAGE_CREATED 7u
#define RT_FS_JOB_STAGE_OPENED 8u
#define RT_FS_JOB_CHUNK 9u          /* the next piece, or the end of the bytes */
#define RT_FS_JOB_READ_DONE 10u     /* IOS_ReadAsync of a piece answered */
#define RT_FS_JOB_WRITTEN 11u       /* the piece written to the card */
#define RT_FS_JOB_STAGE_CLOSED 12u  /* hidden staged file closed */
#define RT_FS_JOB_SRC_CLOSED 13u    /* NAND source closed */
#define RT_FS_JOB_COMMIT_DST_OPENED 14u
#define RT_FS_JOB_COMMIT_DST_CLOSED 15u
#define RT_FS_JOB_BACKUP_MOVED 16u
#define RT_FS_JOB_STAGE_MOVED 17u
#define RT_FS_JOB_BACKUP_REMOVED 18u
#define RT_FS_JOB_SRC_DELETED 19u   /* Delete(src) answered: done */
#define RT_FS_JOB_CLEANUP 20u       /* after a failure: stage removed, source closed, backup restored */
#define RT_FS_JOB_DONE 21u
#define RT_FS_WAIT_TICKS 607500000u    /* 10 s of the time base (60.75 MHz) a sync call waits for the engine */
#define RT_SDIO_GETSTATUS 0x0Bu        /* the null round trip (wiibrew /dev/sdio, libogc wiisd.c) */
/* d2x's /dev/sdio/sdhc (d2x cIOS sdhc-module): when the game itself is on
 * the SD card, d2x reads it through this device, and a second driver on
 * /dev/sdio/slot0 would fight it for the card. Its ioctlvs take the
 * sector and the count as two 4-byte inputs and the data as the third
 * vector; ISINSERTED takes none and serves as the null round trip. */
#define RT_SD_D2X 2u
#define RT_SDHC_READ 2u
#define RT_SDHC_WRITE 3u
#define RT_SDHC_ISINSERTED 4u
/* d2x's /dev/usb2 (its EHCI module's mass storage, "UMS" ioctls), for
 * packs on the USB drive: READ_SECTORS takes the sector and the count as
 * two 4-byte inputs and the data (in MEM2) as the third vector, as the
 * SDHC device does. */
#define RT_UMS_READ_SECTORS 0x554D5303u

struct rt_fs_pend {
    uint32_t in_use;
    uint32_t kind;       /* RT_FS_OP_* */
    uint32_t callback;   /* SNOOP, DELIVER: the game's IPC callback */
    uint32_t user_data;  /* SNOOP, DELIVER: the game's user data */
    int32_t result;      /* DELIVER: the result to hand over */
    uint32_t job;        /* FILE: the request is the import job's; its completion resumes the job */
    int32_t fd;          /* CLOSE_SNOOP: forget only this fd after a successful completion */
    uint32_t reserved;   /* FILE: CMD13s sent since its write completed (rt_fs_settle_next), 0 = none */
    char path[64];       /* SNOOP: the opened path, for the /dev/fs compare */
    uint32_t status[8] __attribute__((aligned(32)));  /* DELIVER: GETSTATUS's out word, its own line */
};

/* An async request that arrived while the engine was busy. */
struct rt_fs_queued {
    uint32_t in_use;
    uint32_t entry_index;
    uint32_t job;        /* the import job's request (no report, no game callback) */
    struct rtfs_ipc ipc;
};

/* The asynchronous import (one at a time). */
struct rt_fs_job {
    struct rt_fs_pend tag;       /* the NAND requests' tag (kind RT_FS_OP_JOB); in_use while one is in flight */
    uint32_t active;
    uint32_t phase;              /* RT_FS_JOB_* */
    int32_t last;                /* the result the job was resumed with */
    int32_t fs_fd;               /* the game's /dev/fs fd the rename came on */
    int32_t src_fd;              /* the NAND file, -1 = not open */
    int32_t fake_fd;             /* the card file, -1 = not open */
    uint32_t stage_created;      /* hidden stage exists and is removed on failure */
    uint32_t backup_moved;       /* visible destination is held at backup until commit succeeds */
    uint32_t size;
    uint32_t done;
    uint32_t chunk;              /* bytes of the piece in flight */
    int32_t result;              /* the rename's */
    uint32_t callback;           /* the game's */
    uint32_t user_data;
    uint32_t entry_index;
    struct rtfs_ipc ipc;         /* the rename, for the report */
    char src[RTFS_PATH_BYTES] __attribute__((aligned(32)));  /* IOS reads it: its own lines */
    char dst[RTFS_PATH_BYTES] __attribute__((aligned(32)));
    char stage[RTFS_PATH_BYTES] __attribute__((aligned(32)));
    char backup[RTFS_PATH_BYTES] __attribute__((aligned(32)));
    char paths[2u * RTFS_PATH_BYTES] __attribute__((aligned(32)));
};

struct rt_context;
struct rt_fs_state;

/* The game's downloadable content (Riivolution's <dlc>): the card's
 * 00010005 titles, listed by the loader into a table this state points
 * at, and their contents read through ES (/dev/es). The game asks how
 * many contents a title has, opens one by index, reads it and reads its
 * title metadata; the runtime answers those from the card. */
#define RTDLC_MAX_TITLES 16u
#define RTDLC_MAX_FDS 8u
#define RTDLC_MAX_ES_FDS 4u   /* /dev/es descriptors remembered at once */
#define RTDLC_HANDLE_BASE 0x50000000u   /* above any IOS and the file engine's */
#define RTDLC_TITLE_TYPE 0x00010005u
/* A title's TMD, as the pack ships it in the title's folder and as the
 * runtime serves it. Its signature area is 0x140 bytes when RSA-2048
 * signed (0x00010001) and 0x240 when RSA-4096 signed (0x00010000), so
 * everything after it moves with it: the title ID 0x4C into it, the
 * number of contents 0x9E and the content records 0xA4, where libogc's
 * tmd places them. A record is 36 bytes: its content ID, the index it is
 * opened by, its type, its size and its hash. */
#define RTDLC_TMD_RSA2048 0x00010001u
#define RTDLC_TMD_RSA4096 0x00010000u
#define RTDLC_TMD_SIG_2048 0x140u
#define RTDLC_TMD_SIG_4096 0x240u
#define RTDLC_TMD_TITLE_IN 0x4Cu
#define RTDLC_TMD_COUNT_IN 0x9Eu
#define RTDLC_TMD_CONTENTS_IN 0xA4u
#define RTDLC_TMD_CONTENT_BYTES 36u
#define RTDLC_TMD_INDEX_IN 4u      /* a record's index, after its content ID */
#define RTDLC_TMD_SIZE_IN 8u       /* its size, a 64-bit field after the type */
#define RTDLC_VIEW_BYTES 0xD8u            /* a ticket view */
/* Where the title ID of a ticket view starts, as libogc's tikview lays
 * it out: the view at 0, the ticket's ID at 4 and the device type at
 * 0xC come first. */
#define RTDLC_VIEW_TITLE_AT 0x10u
/* Its access mask and the 64-byte content mask after the view's reserved
 * bytes, as libogc's tikview lays them out (0x18 and 0x56): the pack's
 * title is the whole of it, as the real ticket has them (0xFFFF and every
 * bit of a content set). */
#define RTDLC_VIEW_ACCESS_AT 0x18u
#define RTDLC_VIEW_CONTENT_AT 0x56u
#define RTDLC_VIEW_CONTENT_BYTES 0x40u
/* One title of the card (loader-filled). The pack ships its whole TMD:
 * every record and the signature, as a console's own title has it, and
 * that is what the game reads for the title's metadata (0x34/0x35) at
 * `tmd_offset`. `count` is the contents whose <index>.bin file the
 * folder holds, and the game lists and opens those (0x10/0x11/0x24) from
 * a second TMD that holds just their records and the pack's header, at
 * `card_offset`: a record with no file has no song to play there. */
struct rtdlc_title {
    uint32_t title;       /* its title ID's low four bytes, as the folder names them */
    uint32_t count;       /* the contents on the card: the TMD's records with a file */
    uint32_t tmd_size;    /* its TMD's bytes, as the pack ships them */
    uint32_t card_size;   /* the card's contents' TMD: its header and those records */
    uint32_t tmd_offset;  /* where the pack's TMD starts in the state's TMD block */
    uint32_t card_offset; /* where the card's contents' one starts there */
};

/* A content the game has open. */
struct rtdlc_file {
    uint32_t in_use;
    uint32_t title;
    uint32_t content;
    uint32_t size;     /* the content's bytes, as the card's table lists them */
    uint32_t position; /* where the game's next read starts */
    int32_t fd;        /* the file engine's descriptor for the card file */
};

/* Lives in rt_fs_state (the fixed part: nothing is served until the
 * loader lists a folder, and the table stays empty until then). */
struct rtdlc_state {
    uint32_t known;           /* how many of es_fds are the game's /dev/es descriptors */
    int32_t es_fds[RTDLC_MAX_ES_FDS];
    uint32_t titles;
    uint32_t root_len;
    uint32_t requests;        /* ES requests the card answered */
    uint32_t refused;         /* content handles refused (-101) */
    uint32_t short_reads;     /* content reads that ended before their length, the file not ended */
    uint32_t card_opens;      /* content files opened on the card */
    uint32_t learned;         /* /dev/es opens done for the game */
    const struct rtdlc_title* table;  /* loader-filled: the card's titles */
    const uint8_t* tmd;               /* loader-filled: their TMDs, one after another */
    char root[RTFS_PATH_BYTES];        /* the <dlc> folder, no trailing slash; empty = card root */
    char path[RTFS_PATH_BYTES] __attribute__((aligned(32)));  /* an internal request's "file" path */
    struct rtdlc_file files[RTDLC_MAX_FDS];
};

/* Loader-filled: `root` is the folder holding private/wii/data ("", or
 * "/" for the card's root), `titles` the card's titles and `tmd` the
 * block their TMDs start in (the table and the block live in the
 * loader's state block and must outlive the game). Inline: the loader
 * links no runtime code, so it fills the same state in. */
static inline void rtdlc_init(struct rtdlc_state* d, const char* root, const struct rtdlc_title* titles,
                             uint32_t count, const uint8_t* tmd) {
    uint32_t n = 0, i;
    if (d == 0) return;
    d->known = 0;
    for (i = 0; i < RTDLC_MAX_ES_FDS; ++i) d->es_fds[i] = -1;
    d->titles = 0;
    d->root_len = 0;
    d->requests = 0;
    d->refused = 0;
    d->short_reads = 0;
    d->card_opens = 0;
    d->learned = 0;
    d->table = 0;
    d->tmd = 0;
    for (i = 0; i < RTDLC_MAX_FDS; ++i) {
        d->files[i].in_use = 0;
        d->files[i].title = 0;
        d->files[i].content = 0;
        d->files[i].size = 0;
        d->files[i].position = 0;
        d->files[i].fd = -1;
    }
    /* An empty path is the card's root; a longer one (past the engine's
     * 64-byte path field) cannot be served. */
    if (root != 0) {
        while (n < RTFS_PATH_BYTES && root[n] != 0) ++n;
        if (n >= RTFS_PATH_BYTES || (n != 0 && (root[0] != '/' || n > RTFS_PATH_BYTES - 35u))) n = 0;
        while (n > 1 && root[n - 1u] == '/') --n;
        if (n == 1) n = 0;
    }
    d->root_len = n;
    for (i = 0; i < n; ++i) d->root[i] = root[i];
    d->root[n] = 0;
    d->path[0] = 0;
    if (titles == 0 || count == 0) return;
    d->table = titles;
    d->tmd = tmd;
    d->titles = count > RTDLC_MAX_TITLES ? RTDLC_MAX_TITLES : count;
}

/* Whether `path` (the game's IOS_Open path) is the /dev/es device. */
int rtdlc_is_es_device(const char* path);

/* The /dev/es descriptors the game's opens returned (a game can hold
 * more than one), and the game's close of one of them: the content
 * handles are released once it holds none any more. */
void rtdlc_learn_es_fd(struct rtdlc_state* d, int32_t fd);
int rtdlc_es_fd_known(const struct rtdlc_state* d, int32_t fd);
void rtdlc_forget_es_fd(struct rt_context* ctx, struct rt_fs_state* st, int32_t fd);

/* One ES ioctlv on the game's /dev/es, made as libogc's es.c makes it:
 * every argument is a vector of its own, and some answers (a content's fd,
 * the bytes read, the new position) are the call's result. 1 when the
 * card answers it (the out vectors hold the answer and `*result` the
 * call's result), 0 when it goes to IOS (another title, another request,
 * or another layout). */
int rtdlc_ioctlv(struct rt_context* ctx, struct rt_fs_state* st, uint32_t request, uint32_t in_count,
                 uint32_t out_count, uint32_t vectors, uint32_t* result);

/* Savegame FS interception state. Lives in a loader-owned block (MEM2
 * data area on the console, 32-byte aligned) so struct rt_context stays
 * within its embedded slot; the context holds only a pointer. The IPC
 * blocks and bounce buffer sit in their own cache lines (IOS DMA). */
struct rt_fs_state {
    struct rtfs_context fs;
    struct rtfs_request req;       /* the one request in flight */
    struct rtfs_request probe;     /* classification scratch (rtfs_probe) */
    /* Only req drives FAT I/O. The probe has its own parsing scratch but
     * never reads or writes these buffers, including while IOS owns one. */
    uint8_t fat_sector[RTFAT_SECTOR_BYTES] __attribute__((aligned(32)));
    uint8_t sector[RTFAT_SECTOR_BYTES] __attribute__((aligned(32)));
    /* Loader-filled: the game's synchronous functions (their replay
     * slots when hooked), 0 = unknown. */
    uint32_t complete_fs;          /* rt_complete_fs entry address */
    uint32_t open_sync;            /* IOS_Open: /dev/fs call-through, imports */
    uint32_t ioctlv_sync;          /* IOS_Ioctlv: the sync path's transfers */
    uint32_t close_sync;           /* IOS_Close, IOS_Read, IOS_Ioctl: imports */
    uint32_t read_sync;
    uint32_t ioctl_sync;
    uint32_t open_async;           /* IOS_OpenAsync, IOS_CloseAsync, IOS_ReadAsync: the import job */
    uint32_t close_async;          /* (its IOS_IoctlAsync is the context's di_read_entry) */
    uint32_t read_async;
    /* State and counters. */
    uint32_t dead;                 /* an engine anomaly left the card image uncertain: everything answers -114 */
    uint32_t queue_head;
    uint32_t queue_count;
    uint32_t transfers;            /* SD requests issued for FS operations */
    uint32_t failures;             /* of those, refused or failed */
    uint32_t deferred;             /* results carried by a null round trip */
    uint32_t inline_deliveries;    /* retained ABI counter: always zero; callbacks are never inline */
    uint32_t delivery_failures;    /* null delivery refused after retries; engine failed closed */
    uint32_t queued;               /* async arrivals queued behind a busy engine */
    uint32_t waits;                /* sync arrivals that waited */
    uint32_t wait_timeouts;        /* of those, answered -114 after RT_FS_WAIT_TICKS */
    uint32_t fs_fd_learned;        /* /dev/fs fds learned (snoop or sync call-through) */
    uint32_t es_fd_learned;        /* /dev/es fds learned (the game's open, done for it) */
    uint32_t imports;              /* renames into the directory served by importing the file */
    uint32_t import_failures;      /* of those, failed (the destination is then absent) */
    uint32_t import_refused;       /* renames across the boundary refused with -102 */
    uint32_t clone_pending;        /* loader-filled: copy the NAND save in before the first request */
    uint32_t clones;               /* clone runs (0 or 1) */
    uint32_t clone_files;          /* files copied by the clone */
    uint32_t clone_failures;       /* files the clone could not copy, or a clone that could not start */
    uint32_t clone_marker;         /* clone markers deleted (the clone ran to its end) */
    uint32_t import_jobs;          /* of the imports, asynchronous ones (jobs) */
    uint32_t card_rca;             /* loader-filled: the card's address for CMD13 on /dev/sdio/slot0, 0 = no waits */
    uint32_t card_busy;            /* a write went to the card and it has not been seen idle since */
    uint32_t settle_polls;         /* CMD13s sent while waiting for the card after a write */
    uint32_t io_tries;             /* attempts made at the transfer in flight (RT_SD_TRANSFER_TRIES at most) */
    uint32_t io_flags;             /* the transfer in flight: RT_FS_IO_RETRY, RT_FS_IO_CARD_ERROR */
    uint32_t io_retries;           /* transfers sent again after a failure or a card error */
    uint32_t fault_count;          /* RT_FS_FAULT_EVERY builds: transfers seen by the fault injection */
    uint32_t cardlog_lba;          /* loader-filled: the card log's sector (RT_CARDLOG_*), 0 = none */
    uint32_t cardlog_dirty;        /* events noted since the log was last written */
    uint32_t cardlog_writing;      /* the engine is writing the log (its own failures are not noted) */
    uint32_t cardlog_errors;       /* the log's own writes that failed; RT_CARDLOG_MAX_ERRORS stop it */
    uint32_t last_status;          /* the last CMD13's R1 status */
    uint32_t last_write;           /* time base of a save write's last step (out, programming, retry pause, done) */
    uint32_t wrote;                /* 0 none yet; 1 a save write has gone out (last_write is valid);
                                    * RT_FS_WRITE_WITH_IOS while one's command is with IOS */
    uint32_t card_wanted;          /* a savegame command waits for the card: mod reads hold back */
    uint32_t gate;                 /* RT_FS_GATE_*: what the FILE record's null round trip in flight is waiting to send */
    uint32_t gate_polls;           /* null round trips the command has waited so far */
    uint32_t card_waits;           /* null round trips savegame commands waited for the card, in all */
    uint32_t backing_off;          /* a failure's pause runs until not_before */
    uint32_t not_before;           /* time base when the next command may go out */
    uint32_t copy_busy;            /* an import, the import job or the clone owns stats/attr/path and the temp names */
    struct rt_fs_pend pend;
    struct rt_fs_pend snoop[RT_FS_SNOOPS];
    struct rt_fs_pend deliver[RT_FS_DELIVERS];
    struct rt_fs_queued queue[RT_FS_QUEUE];
    struct rt_fs_job job;
    struct rt_sdio_request request __attribute__((aligned(32)));
    uint32_t pad_request[7];
    uint32_t response[8] __attribute__((aligned(32)));
    struct rt_ioctlv vec[3] __attribute__((aligned(32)));
    uint32_t pad_vec[2];
    uint32_t stats[8] __attribute__((aligned(32)));      /* an import's GetFileStats answer */
    struct rtfs_attr_block attr __attribute__((aligned(32)));  /* an import's CreateFile block */
    char path[RTFS_PATH_BYTES] __attribute__((aligned(32)));   /* the clone's path in flight */
    uint32_t count_in[8] __attribute__((aligned(32)));          /* the clone's ReadDir count, in */
    uint32_t count_out[8] __attribute__((aligned(32)));         /* and out, their own lines (IOS DMA) */
    uint32_t wait_status[8] __attribute__((aligned(32)));       /* a sync wait's GETSTATUS out word */
    struct rt_ioctlv dvec[4] __attribute__((aligned(32)));      /* the clone's ReadDir vectors */
    uint8_t bounce[RT_FS_BOUNCE_BYTES] __attribute__((aligned(32)));
    struct rt_cardlog cardlog __attribute__((aligned(32)));  /* one sector, DMAed to the card */
    /* Savegame redirection only, from here to the end: the imports'
     * buffers. With no save directory served (the file
     * device alone) nothing classifies as inside it, so no import or clone
     * runs, and the loader leaves this tail out. */
    /* The card's downloadable content (rtdlc.h): always in the fixed
     * part, empty until the loader lists a <dlc> folder. */
    struct rtdlc_state dlc;
    uint8_t import[RT_FS_IMPORT_BYTES] __attribute__((aligned(32)));
    /* The synchronous import's stage/backup/rename paths. They cannot live
     * on the stack like the job's can in its record: the engine only ever
     * sees 32-bit addresses, and the host stack is not 32-bit addressable.
     * Shared like the other scratch: one sync import runs at a time behind
     * the engine's one-at-a-time rule. */
    char copy_stage[RTFS_PATH_BYTES] __attribute__((aligned(32)));
    char copy_backup[RTFS_PATH_BYTES] __attribute__((aligned(32)));
    char copy_paths[2u * RTFS_PATH_BYTES] __attribute__((aligned(32)));
    /* A clone can still be pending after launch. Keep its listing separate
     * from the import buffer used to copy each file, and omit it only when
     * this launch cannot request a clone. */
    uint8_t names[RT_FS_CLONE_MAX * RTFAT_SLOT_BYTES] __attribute__((aligned(32)));
};

static inline uint32_t rt_fs_state_bytes(uint32_t savegame, uint32_t clone) {
    if (!savegame) return (uint32_t)offsetof(struct rt_fs_state, import);
    if (!clone) return (uint32_t)offsetof(struct rt_fs_state, names);
    return (uint32_t)sizeof(struct rt_fs_state);
}

/* RVZ games. Group table entries (8 bytes, big endian, the loader's
 * copy of the RVZ's own table for the game partition's groups in data
 * order): the file offset / 4, then the stored size with three flags.
 * An ISO or WBFS game from a network share is read the same way: each of
 * its groups is one or more of the disc's clusters as they are stored,
 * encrypted, which the runtime decrypts instead of decoding. */
#define RT_RVZ_MAGIC 0x5257525Au           /* 'RWRZ' */
/* Ten seconds at the Wii's 60.75 MHz time base: allow a slow share, but
 * return a disc error when a sleeping PC or lost Wi-Fi stops a READ. */
#define RT_RVZ_NET_READ_TICKS 607500000u
#define RT_RVZ_COMPRESSED 0x80000000u      /* stored with Zstandard */
#define RT_RVZ_PACKED 0x40000000u          /* RVZ packing after the exception lists */
#define RT_RVZ_ENCRYPTED 0x20000000u       /* whole 0x8000-byte clusters as on the disc */
#define RT_RVZ_SIZE_MASK 0x1FFFFFFFu
#define RT_RVZ_ENTRIES_PER_SECTOR 64u
#define RT_RVZ_MAX_EXTENTS 1024u           /* pieces of the RVZ file on the card */
#define RT_RVZ_TABLE_EXTENTS 32u           /* pieces of the file holding the group table */
#define RT_RVZ_REQUEST_SECTORS 128u        /* one card request moves at most 64 KiB */
#define RT_RVZ_USB_REQUEST_SECTORS 64u     /* d2x's USB driver takes at most 32 KiB per read */
#define RT_RVZ_NO_GROUP 0xFFFFFFFFu
/* A Wii disc's cluster (https://wiibrew.org/wiki/Wii_disc): 0x400 bytes of
 * hashes, whose bytes 0x3D0 to 0x3DF (still encrypted) are the IV for
 * the 0x7C00 bytes of data after them. */
#define RT_CLUSTER_BYTES 0x8000u
#define RT_CLUSTER_HASH_BYTES 0x400u
#define RT_CLUSTER_DATA_BYTES 0x7C00u
#define RT_CLUSTER_IV_AT 0x3D0u

/* One piece of a file on the card: `count` sectors of the file from
 * `file_sector` lie at `device_sector`. */
struct rt_rvz_extent {
    uint32_t file_sector;
    uint32_t device_sector;
    uint32_t count;
};

/* Lives in the loader's MEM2 data block; the context holds its address.
 * The buffers are separate blocks there (32-byte aligned, IOS DMA). */
#define RT_RVZ_NET_SLOTS 6u
#define RT_RVZ_NET_STREAMS 4u

struct rt_rvz_net_cache {
    uint32_t sector;
    uint32_t bytes;
    uint32_t target;
    uint32_t age;
#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
    uint32_t first_group;
    uint32_t unused[2]; /* relative to first_group, independent of the held table */
#endif
};

struct rt_rvz_net_stream {
    uint64_t start;
    uint64_t end;
    uint32_t stride;
    uint32_t reads; /* successful continuations, capped at two */
    uint32_t age;
};

struct rt_rvz_state {
    uint32_t magic;               /* RT_RVZ_MAGIC */
    /* The game partition (loader-filled). Offsets and sizes in KiB: all
     * are multiples of 0x7C00 bytes, and a dual-layer partition's data
     * passes 4 GiB. */
    uint32_t data_kib;            /* its data without hashes; reads past it fail as on a disc */
    uint32_t group_kib;           /* data of a whole group */
    uint32_t split_kib;           /* where the second segment's groups start */
    uint32_t first_groups;        /* groups before `split_kib` */
    uint32_t group_count;         /* entries in the group table */
    uint32_t lists;               /* hash exception lists at the start of each group */
    uint32_t stored_bytes;        /* stored_buffer capacity for compressed, encrypted or speculative bytes */
    uint32_t group_bytes;         /* size of group_buffer */
    uint32_t stored_buffer;       /* compressed/encrypted bytes; on a share, adjacent groups may share a fetch */
    uint32_t group_buffer;        /* a group decoded (or stored uncompressed) */
    uint32_t dctx_buffer;         /* the Zstandard decoder's workspace; for an ISO or WBFS
                                   * (RT_RVZ_ENCRYPTED groups) the AES tables (rtaes.h) */
    uint32_t dctx_bytes;
    uint8_t title_key[16];        /* the game partition's title key, decrypted (ISO or WBFS
                                   * only); the loader's copy, never logged */
    uint32_t table_sector;        /* the table's first sector inside its file */
    uint32_t extent_count;
    uint32_t table_extent_count;
    uint32_t on_usb;              /* 1: the RVZ is on the USB drive, read through the context's
                                   * usb_fd (d2x's /dev/usb2); 0: on the card (sdio_fd). The
                                   * group table is always on the card. */
    uint32_t on_net;              /* 1: the RVZ is on a network share, read through `net` on
                                   * net_fd (IOS's /dev/net/ip/top) with the connection the loader
                                   * opened (rtnet.h). The group table is still on the card. */
    uint32_t net_fd;
    uint64_t net_file_bytes;      /* the RVZ's size: a read stops at its end */
    uint32_t net_max_read;        /* the biggest READ the server takes: whole sectors,
                                   * 512 to RTNET_MAX_READ (SMB's MaxReadSize) */
    /* Runtime state. */
    uint32_t dctx;                /* the decoder, set up at the first compressed group (or the
                                   * AES tables at the first encrypted one); 0 = not yet */
    uint32_t busy;                /* a game read is being served; net_ahead owns speculation separately */
    uint32_t cached_group;        /* RT_RVZ_NO_GROUP: none */
    uint32_t cached_data;         /* address of its exception lists */
    uint32_t cached_bytes;        /* bytes from there */
    uint32_t cached_skip;         /* bytes of exception lists (and padding) before its data */
    uint32_t cached_packed;
    uint32_t cached_start_kib;    /* data offset of its first byte */
    uint32_t cached_payload;      /* data bytes it holds */
    uint32_t entry_sector;        /* table sector in `entries`, RT_RVZ_NO_GROUP: none */
    uint32_t want_entry_sector;   /* the one in flight */
    uint32_t fetch_group;         /* the group whose stored bytes are in flight */
    uint32_t fetch_word0;         /* its entry */
    uint32_t fetch_word1;
    uint32_t fetch_file_sector;   /* first sector of the file to read */
    uint32_t fetch_sectors;
    uint32_t fetch_done;          /* sectors landed */
    uint32_t fetch_last;          /* sectors of the request in flight */
    uint32_t fetch_target;        /* where they land */
    uint32_t fetch_skip;          /* bytes before this group in the fetched buffer */
    uint64_t net_read_end;        /* end of the current partition read */
    uint32_t net_sequential;      /* this read follows the previous successful read */
    uint32_t net_ahead;           /* pending slot + 1 owning the speculative fetch; 0: none */
    uint32_t net_waiter;          /* pending slot + 1 waiting for that fetch; 0: none */
    uint32_t net_slot_bytes;
    uint32_t net_slot;            /* cache slot reserved by the transport */
    uint32_t net_age;             /* LRU clock; unsigned differences handle wrapping */
    uint32_t net_stream;          /* current read's stream slot */
    uint64_t net_read_start;
    struct rt_rvz_net_cache net_cache[RT_RVZ_NET_SLOTS];
    struct rt_rvz_net_stream net_streams[RT_RVZ_NET_STREAMS];
#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
    /* Test-only, modulo 2^32. Time uses the 60.75 MHz Wii time base. */
    uint32_t net_test_reads;
    uint32_t net_test_bytes;
    uint32_t net_test_ahead_reads;
    uint32_t net_test_ahead_hits;
    uint32_t net_test_ahead_misses;
    uint32_t net_test_wait_ticks;
    uint32_t net_test_wait_start;
    uint32_t net_test_waiting;
    uint32_t net_test_refetches;   /* READs overlapping a group completed since launch or history reset */
    uint32_t net_test_seen;       /* address of a zeroed bitmap, one bit per group */
    uint32_t net_test_reset;      /* write 1: clear history before the next READ; runtime acknowledges with 0 */
#endif
    /* Counters. */
    uint32_t reads;               /* DVDLowReads served */
    uint32_t groups_loaded;       /* groups fetched and decoded */
    uint32_t entry_loads;         /* table sectors read */
    uint32_t sd_requests;
    uint32_t failures;            /* reads answered with RT_DI_ERROR */
    uint32_t past_end;            /* of those, reads past the partition's data */
    uint32_t busy_refusals;       /* of those, reads that arrived while another was served */
    uint32_t decode_ticks;        /* time base ticks spent decoding, wraps */
    uint32_t last_error;          /* a code for the last failure (rt_hook.c) */
    /* The read of the card waiting for a savegame command (RT_PHASE_RVZ_WAIT). */
    uint32_t wait_sector;
    uint32_t wait_target;
    uint32_t wait_how;            /* its phase << 16 | sectors */
    /* The network READ in flight (on_net). */
    uint32_t net_request_len;     /* bytes of the request */
    uint32_t net_sent;            /* of those, sent */
    uint32_t net_want;            /* data bytes it asks for */
    uint32_t net_start_ticks;     /* this READ's deadline includes sending and every reply fragment */
    uint32_t net_broken;          /* a reply went wrong: the connection is out of step, so every
                                   * read after fails at once instead of reading the wrong bytes */
    int32_t net_last;             /* the last network result: a socket error, or rtnet's */
    uint32_t net_status;          /* the server's status when it refused a read */
    uint32_t net_reads;           /* READs answered */
    uint32_t net_recvs;           /* receives it took */
    uint32_t net_poll_events;     /* wanted readiness, kept apart from IOS's output */
    uint32_t net_params[10] __attribute__((aligned(32)));  /* sendto's and recv's parameter block */
    uint32_t net_poll[8] __attribute__((aligned(32)));     /* one pollsd, alone on its cache line */
    uint8_t net_request[RTNET_REQUEST_BYTES] __attribute__((aligned(32)));
    struct rtnet_conn net;
    uint32_t entries[RT_RVZ_ENTRIES_PER_SECTOR * 2] __attribute__((aligned(32)));  /* one table sector */
    uint32_t status[8] __attribute__((aligned(32)));  /* the null round trip's out word */
    rtrvz_junk junk;
    /* Last: actual image extents, then actual group-table extents. The
     * loader allocates only those counts (rt_rvz_state_bytes), while the
     * declaration still allows the most fragmented image and table. */
    struct rt_rvz_extent extents[RT_RVZ_MAX_EXTENTS + RT_RVZ_TABLE_EXTENTS];
};

static inline struct rt_rvz_extent* rt_rvz_table_extents(struct rt_rvz_state* state) {
    return state->extents + state->extent_count;
}

/* Counts are bounded by RT_RVZ_MAX_EXTENTS and RT_RVZ_TABLE_EXTENTS at launch. */
#define rt_rvz_state_bytes(extent_count, table_extent_count) \
    ((uint32_t)__builtin_offsetof(struct rt_rvz_state, extents) + \
     ((uint32_t)(extent_count) + (uint32_t)(table_extent_count)) * (uint32_t)sizeof(struct rt_rvz_extent))

#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
static inline uint32_t rt_rvz_net_test_seen_bytes(uint32_t group_count) {
    return group_count / 8u + (group_count % 8u != 0u);
}

static inline uint32_t rt_rvz_net_test_history_reservation(uint32_t group_count) {
    return (rt_rvz_net_test_seen_bytes(group_count) + 31u) & ~31u;
}

/* The loader writes at the staging address but keeps the final address in
 * the state. The runtime also uses this to begin a fresh measurement window,
 * between exchanges so an unfinished fetch cannot mark the old history. */
static inline void rt_rvz_net_test_init_history(struct rt_rvz_state* state, uint32_t final_address,
                                                uint32_t staging_address) {
    uint8_t* seen = (uint8_t*)(uintptr_t)staging_address;
    const uint32_t bytes = rt_rvz_net_test_seen_bytes(state->group_count);
    uint32_t i;
    state->net_test_seen = final_address;
    if (seen) {
        for (i = 0; i < bytes; ++i) seen[i] = 0;
    }
    state->net_test_refetches = 0;
    state->net_test_reset = 0;
}
#endif

/* Shared with the GameCube reader and checked against the decoder struct. */
#include "rtzstd.h"
#define RT_RVZ_DCTX_BYTES RTZSTD_WORKSPACE_BYTES

/* Zstandard for the runtime (rt_zstd.c). The workspace must be 8-byte
 * aligned; the decoder set up in it is returned, or 0 when it does not
 * fit. rt_zstd_decode returns the bytes written, or -1. */
uint32_t rt_zstd_init(uint32_t workspace, uint32_t bytes);
int32_t rt_zstd_decode(uint32_t dctx, uint8_t* dst, uint32_t capacity, const uint8_t* src, uint32_t length);

/* The game's own Reset (the HOME Menu's, the console button's): instead of
 * letting the SDK reload the game, which would drop every change RiftWii
 * made, the runtime writes a launch request to a sector of the card and
 * starts the RiftWii channel, which starts RiftWii, which reads the request
 * and starts the same game again (docs/HEADLESS.md, riftwii/osrestart.hpp).
 * The loader makes sd:/riftwii/restart.txt (a sector of "--idle--" and the
 * request after it, which RiftWii's start skips) and builds the sector the
 * Reset leaves there: the same text with "--launch" for its first line. */
#define RT_RESTART_NONE 0xFFFFFFFFu
struct rt_restart_block {
    uint8_t armed[RT_SECTOR_BYTES];  /* the request as the Reset leaves it */
    uint8_t idle[RT_SECTOR_BYTES];   /* what the sector held; back there when the launch is refused */
    uint8_t title[0x20];             /* the channel's title ID, big-endian, at 0 */
    uint8_t view[0xE0];              /* its ticket view (0xD8 bytes) */
    struct rt_sdio_request request __attribute__((aligned(32)));
    uint32_t pad_request[7];
    uint32_t response[8] __attribute__((aligned(32)));
    struct rt_ioctlv vec[3] __attribute__((aligned(32)));
    uint32_t pad_vec[2];
    char es_path[32];      /* /dev/es, in the block so the runtime needs no absolute string address */
} __attribute__((aligned(32)));

struct rt_restart {
    uint32_t block;        /* loader-filled: a struct rt_restart_block; 0: the game's Reset is left alone */
    uint32_t lba;          /* the request's sector on the card */
    uint32_t open_sync;    /* the game's IOS_Open; ES is opened only when Reset is called */
    uint32_t close_sync;   /* the game's IOS_Close, for a refused launch */
    uint32_t ioctlv_sync;  /* the game's IOS_Ioctlv, as the runtime may call it */
    uint32_t keep;         /* test switch (debug_reset_keep): a launch IOS refused leaves the request armed */
    uint32_t asked;        /* calls of OSRestart seen */
    uint32_t written;      /* requests written to the card */
    uint32_t refused;      /* requests undone: the write or the launch was refused */
    uint32_t last_result;  /* the last IOS result that was not a success */
    /* The game's OSReturnToMenu, set by the loader only when Return to
     * RiftWii points its __OSLaunchMenu at the same channel; 0: the channel
     * is launched directly. Leaving that way, the game shuts its devices
     * down first, as the HOME Menu's Wii Menu button has it do. */
    uint32_t return_to_menu;
};

struct rt_context {
    uint32_t magic;               /* RT_CONTEXT_MAGIC (non-zero so the struct lives in .data) */
    uint32_t flags;               /* RT_FLAG_* */
    uint32_t gecko_channel;       /* EXI channel of the USB Gecko (1 = memory card slot B) */
    uint32_t original_ioctl_async; /* address of the hooked IOS_IoctlAsync, for diagnostics */
    /* Counters, updated by the hook. */
    uint32_t ioctl_async_calls;   /* every IOS_IoctlAsync call seen */
    uint32_t di_reads;            /* DVDLowRead (ioctl 0x71) calls */
    uint32_t di_read_bytes_lo;    /* bytes requested by those reads, 64-bit */
    uint32_t di_read_bytes_hi;
    uint32_t di_fd;               /* the fd the game uses for /dev/di, learned from the first read */
    uint32_t last_di_word_offset; /* of the most recent read */
    uint32_t last_di_length;
    uint32_t gecko_failures;      /* Gecko bytes the adapter did not accept; RT_GECKO_MAX_FAILURES clears the flag */
    /* Redirection. */
    uint32_t table;               /* rt_header* of the redirect table, 0 = none (loader-filled) */
    uint32_t complete_entry;      /* absolute address of the completion entry (loader-filled) */
    uint32_t redirected_reads;    /* reads with at least one MEM/ZERO/SD run */
    uint32_t pending_overflow;    /* reads passed through unexamined because no record was free */
    uint32_t run_overflow;        /* reads that split into > RT_MAX_RUNS pieces (served in windows) */
    uint32_t last_checksum;       /* of the redirected bytes of the last completed read */
    uint32_t completions;         /* completion entry invocations */
    uint32_t virtual_start_words; /* first word offset of the virtual window, 0 = none (loader-filled) */
    uint32_t virtual_reads;       /* reads at or above it, answered without their offset reaching the drive */
    /* SD card (loader-filled). */
    uint32_t sdio_fd;             /* /dev/sdio/slot0 fd, card initialised and selected; 0xFFFFFFFF = none */
    uint32_t sdio_sdhc;           /* 1: CMD18 takes a sector number, 0: a byte offset;
                                     RT_SD_D2X: sdio_fd is d2x's /dev/sdio/sdhc (an SD game) */
    uint32_t ioctlv_async;        /* the game's IOS_IoctlvAsync, 0 = unknown (SD runs then fail) */
    uint32_t sd_requests;         /* SD requests issued */
    uint32_t sd_failures;         /* SD requests refused or failed; the read then completes with RT_DI_ERROR */
    uint32_t usb_fd;              /* d2x's /dev/usb2 fd for RT_KIND_USB runs (loader-filled); 0xFFFFFFFF = none.
                                     USB requests count with the SD ones above. */
    /* Disc (loader-filled entry). */
    uint32_t di_read_entry;       /* the unhooked IOS_IoctlAsync: the blob's replay slot */
    uint32_t disc_requests;       /* DVDLowReads issued for DISC runs */
    uint32_t disc_failures;       /* of those, refused or failed */
    /* Savegame FS interception (loader-filled). */
    uint32_t fs_state;            /* struct rt_fs_state*, 0 = none */
    uint32_t fs_hijacked;         /* synchronous FS calls answered from the card image */
    uint32_t rvz_state;           /* struct rt_rvz_state*, 0 = not an RVZ game (loader-filled) */
    uint32_t vsd_writing;         /* loader-filled: the virtual SD blob's "writing" word, 0 = no blob beside the runtime */
    struct rt_pending pending[RT_MAX_PENDING];
    /* Retries: a failed request is issued again up to RT_READ_RETRIES times. */
    uint32_t read_retries;        /* failed requests issued again */
    uint32_t retry[RT_MAX_PENDING]; /* per record: retries of the request in flight */
    /* RT_FLAG_BCA: BCA reads answered, and where IOS puts its own answer
     * instead of the game's buffer (the 32-byte aligned 0x40 bytes inside,
     * whole cache lines of their own). */
    uint32_t bca_answers;
    uint8_t bca_sink[RT_BCA_BYTES + 32u];
    /* The game's own Reset, taken by the runtime (loader-filled). */
    struct rt_restart restart;
};

/* The 32-byte-aligned slot reserved by rt_entry.S and the loader. */
#define RT_CONTEXT_BYTES 1280u
typedef char rt_context_layout[(sizeof(struct rt_context) <= RT_CONTEXT_BYTES) ? 1 : -1];
/* IOS flushes and invalidates the records' blocks by 32-byte line: each
 * record starts on a line of its own (the context does, see rt_entry.S). */
typedef char rt_pending_layout[(offsetof(struct rt_context, pending) % 32u == 0 && sizeof(struct rt_pending) % 32u == 0) ? 1 : -1];

/*
 * Called by the trampoline with the eight IOS_IoctlAsync arguments
 * (fd, ioctl, in, in_len, out, out_len, callback, user data) saved on the
 * stack as register images (uintptr_t is the register width: 32 bits on
 * the console, wider on the host where this is unit-tested). May rewrite
 * the callback and user data (the trampoline restores the registers from
 * this array). Returns 0 to let the original function run, non-zero to
 * return `*result` to the caller instead (unused so far).
 */
int rt_on_ioctl_async(struct rt_context* ctx, uintptr_t* args, uint32_t* result);

/* RT_FLAG_BCA: a DVDLowReadDiskBca (the eight IOS_IoctlAsync arguments,
 * as above). Writes a retail BCA into the game's buffer and points the
 * request's output at ctx->bca_sink, so IOS's answer lands there and the
 * game's callback runs as before. Returns 1 when it took the request. */
int rt_answer_bca(struct rt_context* ctx, uintptr_t* args);

/* Common entry used by all fourteen wrappers. Async IOS_Ioctl keeps the
 * legacy DI path for disc reads (entry RT_IPC_ASYNC_IOCTL) and otherwise
 * joins the async savegame path; the seven synchronous entries route
 * savegame calls through rtfs when RT_FLAG_FS is set (slice 4B2); every
 * other entry replays its original SDK code. */
int rt_on_ipc(struct rt_context* ctx, uint32_t entry_index, uintptr_t* args, uint32_t* result);

/* Savegame completion entry: IOS invokes it as the callback of every
 * request the runtime issued for the savegame path (see rt_fs_state).
 * Hands back the game's callback and user data for the asm tail call, or
 * a zero callback while more of our own requests are in flight; `result`
 * (in: the IPC result, out: what the game's callback receives) is
 * replaced by the request's result for FILE and DELIVER. */
void rt_on_fs_complete(struct rt_context* ctx, int32_t* result, void* tag,
                       uintptr_t* callback, uintptr_t* user_data);

/* Converts a v3 SDK hook's saved r3..r10 images into the target-width IOS
 * request layout.  Translation only: it neither reads game memory nor
 * invokes rtfs. */
int rt_build_fs_ipc(uint32_t entry_index, const uintptr_t* args, struct rtfs_ipc* out);

/*
 * Called by the completion entry with the IPC result (in/out: what the
 * game's callback will receive) and the pending record it was registered
 * with. Applies the redirect to the buffer, issues SD requests as needed,
 * and hands back the game's callback and user data for the tail call, or
 * a zero callback while an SD request is still in flight.
 */
void rt_on_di_complete(struct rt_context* ctx, int32_t* result, struct rt_pending* record,
                       uintptr_t* callback, uintptr_t* user_data);

/* The game called OSRestart (rt_entry.S's rt_reset_os_restart calls this):
 * the request is written and the RiftWii channel started. Returns the
 * game's OSReturnToMenu, which rt_entry.S then jumps to with interrupts on
 * (it does not return), or 0 when the channel could not be started and the
 * game's own restart goes on. */
uint32_t rt_reset_on_os_restart(struct rt_context* ctx);

/* Exposed for the host tests. */
int rt_is_di_read(uint32_t ioctl, const uint32_t* in, uint32_t in_len);
uint32_t rt_checksum(const uint8_t* bytes, uint32_t length); /* h = h * 31 + byte */

#ifndef RT_TARGET_PPC
extern uint32_t rt_host_rvz_ticks; /* the RVZ clock, advanced by host tests */
/* Host stand-ins for the game's IOS_IoctlvAsync and the unhooked
 * IOS_IoctlAsync (the console calls through rt_context.ioctlv_async and
 * di_read_entry). Tests set them; they return the IPC result. */
extern int32_t (*rt_host_ioctlv_async)(uint32_t fd, uint32_t ioctl, uint32_t in_count, uint32_t out_count,
                                       struct rt_ioctlv* vec, uint32_t callback, struct rt_pending* record);
extern int32_t (*rt_host_ioctl_async)(uint32_t fd, uint32_t ioctl, uint32_t* in, uint32_t in_len, uint32_t out,
                                      uint32_t out_len, uint32_t callback, struct rt_pending* record);
/* Host stand-ins for the console's IOS requests behind the savegame path
 * (the console calls through rt_fs_state.ioctlv_sync / open_sync and the
 * context's ioctlv_async / di_read_entry). A transfer moves io_count
 * 512-byte blocks at lba to/from the 32-bit buffer address (tests point
 * it below 4 GiB). Sync: performed now, 0 on success. Async issue / defer:
 * the test's fake IOS records the request and later calls
 * rt_on_fs_complete with the tag; they return 0 when accepted, negative
 * when refused. Wait: the test's chance to run its fake IOS while a sync
 * arrival waits for the engine. Game callback: observes an inline
 * delivery (the last resort). Null stand-ins refuse. */
extern int32_t (*rt_host_fs_transfer)(uint32_t lba, uint32_t count, uint32_t buffer, uint32_t is_write);
extern int32_t (*rt_host_fs_issue)(uint32_t lba, uint32_t count, uint32_t buffer, uint32_t is_write, void* tag);
extern int32_t (*rt_host_fs_defer)(void* tag);
extern void (*rt_host_fs_wait)(struct rt_context* ctx);
extern int32_t (*rt_host_fs_open_sync)(const char* path, uint32_t mode);
extern int32_t (*rt_host_fs_close_sync)(int32_t fd);
extern int32_t (*rt_host_fs_read_sync)(int32_t fd, uint32_t buffer, uint32_t length);
extern int32_t (*rt_host_fs_ioctl_sync)(int32_t fd, uint32_t request, uint32_t in, uint32_t in_len, uint32_t out,
                                         uint32_t out_len);
extern int32_t (*rt_host_fs_ioctlv_sync)(int32_t fd, uint32_t request, uint32_t in_count, uint32_t out_count,
                                          struct rt_ioctlv* vec);
/* The import job's NAND requests (the console calls through
 * rt_fs_state.open_async / close_async / read_async and the context's
 * di_read_entry): the fake IOS records each and later calls
 * rt_on_fs_complete with the tag and the request's result. */
extern int32_t (*rt_host_fs_open_async)(const char* path, uint32_t mode, uint32_t callback, void* tag);
extern int32_t (*rt_host_fs_close_async)(int32_t fd, uint32_t callback, void* tag);
extern int32_t (*rt_host_fs_read_async)(int32_t fd, uint32_t buffer, uint32_t length, uint32_t callback, void* tag);
extern int32_t (*rt_host_fs_ioctl_async)(int32_t fd, uint32_t request, uint32_t in, uint32_t in_len, uint32_t out,
                                          uint32_t out_len, uint32_t callback, void* tag);
/* The game's own Reset (rt_reset_on_os_restart): the console finds its block
 * at rt_restart.block, a 32-bit address; a host test points here instead. */
extern struct rt_restart_block* rt_host_restart_block;
extern int rt_host_fs_in_thread; /* 1: hooks run as on a thread (interrupts on); 0: as from an IPC callback */
extern void (*rt_host_game_callback)(uint32_t cb, int32_t result, uint32_t user_data);
#endif

#ifdef __cplusplus
}
#endif

#endif

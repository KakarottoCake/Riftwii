/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A game's crash, as the fault blob (runtime/fault) records it: the
 * record it writes to the NAND when the game's exception handler runs,
 * which the menu turns into sd:/riftwii/gamecrash.txt at its next start
 * (riftwii/gamefault.hpp). Big-endian, as the Wii writes it.
 *
 * Sources (no code taken from any of them):
 *  - the PowerPC 750CL user's manual: the exceptions, SRR0/SRR1, DSISR
 *    and DAR, and the EABI stack frame (back chain at 0, saved LR at 4
 *    of the caller's frame);
 *  - YAGCD and Dolphin's behaviour: the OSContext layout (GPRs at 0, CR
 *    0x80, LR 0x84, CTR 0x88, XER 0x8C, SRR0 0x198, SRR1 0x19C) and the
 *    SDK's exception numbers;
 *  - wiibrew, "/dev/fs": CreateDir, CreateFile and the attribute block. */
#ifndef RIFTWII_RTFAULT_H
#define RIFTWII_RTFAULT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RTFAULT_MAGIC 0x52574743u  /* "RWGC" */
#define RTFAULT_VERSION 1u
#define RTFAULT_RECORD_BYTES 512u
#define RTFAULT_FRAMES 24u         /* saved return addresses from the stack */
#define RTFAULT_CODE_WORDS 8u      /* the instructions around SRR0, from SRR0 - 16 */
#define RTFAULT_VERSION_BYTES 24u  /* RiftWii's version, NUL-padded */

/* The SDK's exception numbers (__OSException). */
#define RTFAULT_MACHINE_CHECK 1u
#define RTFAULT_DSI 2u
#define RTFAULT_ISI 3u
#define RTFAULT_ALIGNMENT 5u
#define RTFAULT_PROGRAM 6u
#define RTFAULT_FLOATING_POINT 7u
#define RTFAULT_DECREMENTER 8u
/* Not the SDK's: the game stood still in RiftPlay (fault_on_clock). The
 * registers are the game thread's, as it was put to sleep or interrupted. */
#define RTFAULT_FREEZE 0x100u
/* Where a freeze's own words are in `reserved`: RiftPlay's state from
 * rt_wnet_state.gate_started on, the graphics chip's status, and the game
 * thread's state and attributes, suspend count, queue and mutex it waits on. */
#define RTFAULT_FREEZE_WATCH 0u
#define RTFAULT_FREEZE_WATCH_WORDS 35u
#define RTFAULT_FREEZE_CHIP 35u
#define RTFAULT_FREEZE_THREAD 36u
#define RTFAULT_FREEZE_THREAD_WORDS 4u

/* Only freezes use the last ten stack slots for floating-point state.
 * Older records have no marker. The four doubles start 8-byte aligned. */
#define RTFAULT_FP_MARK 14u
#define RTFAULT_FP_MAGIC 0x46505230u /* FPR0, low bit set for live or SDK-saved values */
#define RTFAULT_FP_VALID 1u
#define RTFAULT_FP_VALUES 15u
#define RTFAULT_FP_OWNER 23u

/* A crash's own words in `reserved`: the start of memory, where the SDK
 * keeps the disc's header (0x00), the current context (0xD4) and the
 * current thread (0xE4), and where a write through an empty physical
 * address lands. Mario Kart Wii crashed with both gone, and the record
 * could not say what had been written there. Older records have no marker. */
#define RTFAULT_LOW_MARK 0u
#define RTFAULT_LOW_MAGIC 0x4C4F574Du /* "LOWM" */
#define RTFAULT_LOW_HEAD 1u           /* 0x80000000 on */
#define RTFAULT_LOW_HEAD_WORDS 16u
#define RTFAULT_LOW_SYSTEM 17u        /* 0x800000C0 on, into the first exception handler */
#define RTFAULT_LOW_SYSTEM_WORDS 22u
#define RTFAULT_LOW_SYSTEM_OFFSET 0xC0u
#define RTFAULT_LOW_THREAD_OFFSET 0xE4u

/* OSContext word offsets. */
#define RTFAULT_CTX_CR 0x20u
#define RTFAULT_CTX_LR 0x21u
#define RTFAULT_CTX_CTR 0x22u
#define RTFAULT_CTX_XER 0x23u
#define RTFAULT_CTX_FPR 0x24u
#define RTFAULT_CTX_SRR0 0x66u
#define RTFAULT_CTX_SRR1 0x67u
#define RTFAULT_CTX_MODE_STATE 0x68u /* low half is OSContext.state */

/* SRR1's floating-point enabled exception bit (a program exception the
 * game's own FP handler may take). */
#define RTFAULT_SRR1_FPE 0x00100000u

struct rtfault_record {
    uint32_t magic;
    uint32_t version;
    char game[8];                      /* 0x80000000: ID, disc number, version */
    uint32_t exception;
    uint32_t srr0, srr1, dsisr, dar;
    uint32_t lr, cr, ctr, xer;
    uint32_t gpr[32];
    uint32_t tb_hi, tb_lo;             /* the time base: the loader sets it to seconds since 2000 */
    uint32_t ticks_per_second;
    uint32_t frame_count;
    uint32_t frames[RTFAULT_FRAMES];
    uint32_t code_count;               /* words of code[] read (0 when SRR0 is not in RAM) */
    uint32_t code[RTFAULT_CODE_WORDS];
    char riftwii[RTFAULT_VERSION_BYTES];
    uint32_t reserved[(RTFAULT_RECORD_BYTES - 352u) / 4u];
};

/* A live snapshot has its own file and DMA buffer. An exception can
 * still be recorded while IOS owns this one. */
#define RTFAULT_WATCH_PATH "/shared2/riftwii/watch.bin"
#define RTFAULT_WATCH_MARK 0x57415443u
#define RTFAULT_CLOCK 1u
#define RTFAULT_RETRACE 2u
#define RTFAULT_NO_RECORDER 4u
#define RTFAULT_NO_ASYNC 8u
#define RTFAULT_NO_SOURCE 16u
#define RTFAULT_THREADS 64u
#define RTFAULT_PICTURE 1u
#define RTFAULT_STALL 2u
struct rtfault_thread {
    uint32_t address, state, priority, pc, lr;
};
struct rtfault_snapshot {
    struct rtfault_record record;
    uint32_t kind, picture, context, caller, count;
    uint32_t reason, stage, settled, refreshes, gave_up, priority, pc, lr;
    uint32_t longest, elapsed, next;
    uint8_t slots[32];
    struct rtfault_thread threads[RTFAULT_THREADS];
};

/* Whether exception `exception` (with SRR1 `srr1`) is a crash worth
 * recording: not the decrementer, not a floating-point exception the
 * game may handle itself. */
int rtfault_is_crash(uint32_t exception, uint32_t srr1);

/* Whether `address` is a word in MEM1 or MEM2 (cached). */
int rtfault_in_ram(uint32_t address);

/* The record from the exception's arguments; `memory_ok` says whether
 * the stack and code may be read at their addresses (the blob, not the
 * host tests). */
void rtfault_fill(struct rtfault_record* r, uint32_t exception, const uint32_t* context, uint32_t dsisr, uint32_t dar,
                  const char* game, uint32_t tb_hi, uint32_t tb_lo, uint32_t ticks_per_second, int memory_ok);

/* "/shared2/riftwii/crash.bin" (26 bytes and its NUL). */
void rtfault_path(char* out);

#ifdef __cplusplus
}
#endif

#endif

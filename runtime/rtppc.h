/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_RTPPC_H
#define RIFTWII_RTPPC_H

#include <stdint.h>

/* Cached MEM1 and MEM2. This checks a single address, not a buffer. */
static inline int rt_in_ram(uint32_t address) {
    return (address >= 0x80000000u && address < 0x81800000u) || (address >= 0x90000000u && address < 0x94000000u);
}

/* Stamps set the low bit so zero means none. Clear it before subtracting:
 * at the same even tick the stamp would be in the future and the difference
 * would wrap. In Dolphin that ended the stand-in at once and let the quiet
 * check leave Brawl mid-save when a reply arrived on the same tick. */
static inline uint32_t rt_elapsed(uint32_t now, uint32_t stamp) {
    return now - (stamp & ~1u);
}

/* Interrupts allowed, and the floating-point registers usable. */
#define RT_MSR_EE 0x8000u
#define RT_MSR_FP 0x2000u

#ifdef RT_TARGET_PPC
/* Writes the CPU's copy of [address, address + length) back to RAM and
 * drops it from the cache, so DMA readers (GX, IOS) see what the game
 * will see, and DMA writers (IOS) are not shadowed by stale lines. */
static inline void rt_flush_range(uintptr_t address, uint32_t length) {
    uintptr_t line = address & ~(uintptr_t)31u;
    const uintptr_t end = address + length;
    while (line < end) {
        __asm__ volatile("dcbf 0, %0" : : "r"(line) : "memory");
        line += 32u;
    }
    __asm__ volatile("sync" : : : "memory");
}

/* Drop stale lines only after IOS has written the buffer. */
static inline void rt_invalidate_range(uintptr_t address, uint32_t length) {
    uintptr_t line = address & ~(uintptr_t)31u;
    const uintptr_t end = address + length;
    for (; line < end; line += 32u) __asm__ volatile("dcbi 0, %0" : : "r"(line) : "memory");
    __asm__ volatile("sync" : : : "memory");
}

static inline void rt_flush(const void* data, uint32_t length) {
    rt_flush_range((uintptr_t)data, length);
}

static inline void rt_invalidate(const void* data, uint32_t length) {
    rt_invalidate_range((uintptr_t)data, length);
}

/* Mask external interrupts (MSR[EE]) as the SDK's OSDisableInterrupts does.
 * Game threads race IPC callbacks for DVD records and PADRead state, and
 * Bluetooth callbacks can log while a game thread is keeping a print.
 *
 * An interrupt can come between the read and the write. The SDK gives the
 * floating-point registers to a thread or callback at its first use of them
 * and takes the permission (MSR[FP]) from the one that had them, so writing
 * the old MSR back would let this thread go on with the other's numbers. The
 * SDK starts its own OSDisableInterrupts again when it was interrupted there,
 * but it doesn't know this copy. So the permission is given up here, for the
 * restore too: the next use asks the SDK for them again, which returns at
 * once if they are still this thread's. (A tester's Wii Party stood still
 * after 68 minutes in a loop that its numbers can't keep busy.)
 *
 * Not for a hook that runs before OSInit is done, as one of the clock can:
 * the SDK can't answer that use yet (fault_on_clock). */
static inline uint32_t rt_interrupts_off(void) {
    uint32_t msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    msr &= ~RT_MSR_FP;
    __asm__ volatile("mtmsr %0" : : "r"(msr & ~RT_MSR_EE) : "memory");
    return msr;
}
static inline void rt_interrupts_restore(uint32_t msr) {
    __asm__ volatile("mtmsr %0" : : "r"(msr) : "memory");
}

static inline uint32_t rt_ticks(void) {
    uint32_t tb;
    __asm__ volatile("mftb %0" : "=r"(tb) : : "memory");
    return tb;
}
#endif

#endif

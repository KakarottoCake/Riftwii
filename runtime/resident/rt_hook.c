/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-FileCopyrightText: libogc contributors <https://github.com/devkitPro/libogc> */
/* SPDX-FileCopyrightText: Dolphin Emulator Project */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Resident runtime, C part. Rules that keep this position-independent and
 * safe to run inside the game's IOS_IoctlAsync and IPC callbacks (possibly
 * from an interrupt handler): no globals (all state lives in the context
 * the trampoline hands us), no string literals or other address-taken
 * data (they would need absolute relocations), no library calls, no
 * allocation, no blocking waits without a bound. The build links the blob
 * at two different addresses and checks the binaries are identical.
 */
#include "rt_hook.h"
#include "rtable.h"

#define RT_DI_READ 0x71u
#define RT_DI_SEEK 0xABu
#define RT_DI_READ_BCA 0xDAu

/* /dev/sdio/slot0 (wiibrew, libogc wiisd.c) */
#define RT_SDIO_SENDCMD 7u
#define RT_SD_CMD_READMULTIBLOCK 0x12u
#define RT_SD_CMD_WRITEMULTIBLOCK 0x19u
#define RT_SD_CMDTYPE_AC 3u
#define RT_SD_RESPONSE_R1 1u
/* CMD13 SEND_STATUS: the R1 card status in the response's first word,
 * the card's state in its bits 9-12 (wiibrew /dev/sdio/slot0, the SD
 * physical layer spec). */
#define RT_SD_CMD_SENDSTATUS 0x0Du
#define RT_SD_STATE_RCV 6u
#define RT_SD_STATE_PRG 7u
#define RT_SD_SETTLE_POLLS 8192u  /* about half a second of CMD13s; the spec allows 250 ms per write */
/* The status bits that report a failed write: OUT_OF_RANGE, ADDRESS_ERROR,
 * BLOCK_LEN_ERROR, WP_VIOLATION, CARD_ECC_FAILED, CC_ERROR, ERROR. The
 * command-level ones (COM_CRC_ERROR, ILLEGAL_COMMAND) describe the
 * previous command, not the data, and are left out. */
#define RT_SD_R1_WRITE_ERRORS 0xE4380000u
#define RT_FS_IO_RETRY 1u       /* the transfer failed: send it again once the card is idle */
#define RT_FS_IO_CARD_ERROR 2u  /* the card reported a write error while settling */

int rt_is_di_read(uint32_t ioctl, const uint32_t* in, uint32_t in_len) {
    /* DVDLowRead: ioctl 0x71 with a 0x20-byte command block whose first
     * word repeats the command number in its top byte (wiibrew /dev/di). */
    return ioctl == RT_DI_READ && in_len == 0x20 && in != 0 && (in[0] >> 24) == RT_DI_READ;
}

static int rt_is_di_seek(uint32_t ioctl, const uint32_t* in, uint32_t in_len) {
    /* DVDLowSeek: the IOS request and the command block both identify the
     * command, and the requested disc word is in command[2]. */
    return ioctl == RT_DI_SEEK && in_len == 0x20 && in != 0 && (in[0] >> 24) == RT_DI_SEEK;
}

uint32_t rt_checksum(const uint8_t* bytes, uint32_t length) {
    uint32_t h = 0;
    uint32_t i;
    for (i = 0; i < length; ++i) h = h * 31u + bytes[i];
    return h;
}

static void rt_zero_bytes(uint8_t* dst, uint32_t bytes) {
    while (bytes--) *dst++ = 0;
}

int rt_build_fs_ipc(uint32_t entry_index, const uintptr_t* args, struct rtfs_ipc* out) {
    const uint32_t command = entry_index % RT_IPC_COMMANDS + 1u;
    const int async = entry_index < RT_IPC_COMMANDS;
    if (out == 0) return 0;
    rt_zero_bytes((uint8_t*)out, (uint32_t)sizeof(*out));
    if (args == 0 || entry_index >= RT_IPC_ENTRIES) return 0;
    out->command = command;
    if (command == RTFS_CMD_OPEN) {
        out->args.open.path = (uint32_t)args[0];
        out->args.open.mode = (uint32_t)args[1];
        if (async) { out->callback = (uint32_t)args[2]; out->user_data = (uint32_t)args[3]; }
        return 1;
    }
    out->fd = (int32_t)(uint32_t)args[0];
    if (command == RTFS_CMD_CLOSE) {
        if (async) { out->callback = (uint32_t)args[1]; out->user_data = (uint32_t)args[2]; }
        return 1;
    }
    if (command == RTFS_CMD_READ || command == RTFS_CMD_WRITE) {
        out->args.readwrite.data = (uint32_t)args[1];
        out->args.readwrite.length = (uint32_t)args[2];
        if (async) { out->callback = (uint32_t)args[3]; out->user_data = (uint32_t)args[4]; }
        return 1;
    }
    if (command == RTFS_CMD_SEEK) {
        out->args.seek.where = (int32_t)(uint32_t)args[1];
        out->args.seek.whence = (uint32_t)args[2];
        if (async) { out->callback = (uint32_t)args[3]; out->user_data = (uint32_t)args[4]; }
        return 1;
    }
    if (command == RTFS_CMD_IOCTL) {
        out->args.ioctl.request = (uint32_t)args[1];
        out->args.ioctl.in = (uint32_t)args[2];
        out->args.ioctl.in_len = (uint32_t)args[3];
        out->args.ioctl.out = (uint32_t)args[4];
        out->args.ioctl.out_len = (uint32_t)args[5];
        if (async) { out->callback = (uint32_t)args[6]; out->user_data = (uint32_t)args[7]; }
        return 1;
    }
    out->args.ioctlv.request = (uint32_t)args[1];
    out->args.ioctlv.in_count = (uint32_t)args[2];
    out->args.ioctlv.out_count = (uint32_t)args[3];
    out->args.ioctlv.vectors = (uint32_t)args[4];
    if (async) { out->callback = (uint32_t)args[5]; out->user_data = (uint32_t)args[6]; }
    return 1;
}

/* --- console-only pieces: EXI/USB Gecko, caches, interrupts, IPC -------- */
#ifdef RT_TARGET_PPC
/* EXI register block (Wii: 0xCD006800), five words per channel:
 * CSR, MAR, LENGTH, CR, DATA. The sequence is the one libogc's EXI_Select /
 * EXI_Imm / EXI_Sync / EXI_Deselect perform for a 2-byte immediate
 * read-write transfer with device 0 at 32 MHz (see NOTICE.md). */
static volatile uint32_t* rt_exi(uint32_t channel, uint32_t reg) {
    return (volatile uint32_t*)(0xCD006800u + channel * 0x14u + reg * 4u);
}

static int rt_gecko_command(uint32_t channel, uint32_t command, uint32_t* reply) {
    volatile uint32_t* csr = rt_exi(channel, 0);
    volatile uint32_t* cr = rt_exi(channel, 3);
    volatile uint32_t* data = rt_exi(channel, 4);
    uint32_t spins = 0;
    *csr = (*csr & 0x405u) | 0x80u | (5u << 4);
    *data = command << 16;
    *cr = (1u << 4) | (2u << 2) | 1u;
    while (*cr & 1u) {
        if (++spins > 200000u) {
            *csr &= 0x405u;
            return 0;
        }
    }
    *reply = *data >> 16;
    *csr &= 0x405u;
    return 1;
}

/* USB Gecko protocol (wiibrew USB Gecko, libogc usbgecko.c): 0xC000 asks
 * whether a byte can be sent, 0xB0xx sends one; bit 0x0400 of the reply
 * means yes / accepted. Lines are written from game threads and from the
 * IPC interrupt handler on the one EXI channel: every reporter prints its
 * whole line with interrupts off, so lines never interleave. */
static int rt_gecko_putc(struct rt_context* ctx, uint32_t ch) {
    uint32_t reply = 0;
    uint32_t tries;
    if (!(ctx->flags & RT_FLAG_GECKO)) return 0;
    for (tries = 0; tries < 100u; ++tries) {
        if (!rt_gecko_command(ctx->gecko_channel, 0xC000u, &reply)) break;
        if (reply & 0x0400u) {
            if (!rt_gecko_command(ctx->gecko_channel, 0xB000u | ((ch & 0xFFu) << 4), &reply)) break;
            if (reply & 0x0400u) return 1;
        }
    }
    /* Nobody is taking the bytes (no adapter, or a stalled host): stop
     * spending interrupt-off time on it. */
    if (++ctx->gecko_failures >= RT_GECKO_MAX_FAILURES) ctx->flags &= ~RT_FLAG_GECKO;
    return 0;
}

/* Writes the CPU's copy of [address, address + length) back to RAM and
 * drops it from the cache, so DMA readers (GX, IOS) see what the game
 * will see, and DMA writers (IOS) are not shadowed by stale lines. */
static void rt_flush_range(uintptr_t address, uint32_t length) {
    uintptr_t line = address & ~(uintptr_t)31u;
    const uintptr_t end = address + length;
    while (line < end) {
        __asm__ volatile("dcbf 0, %0" : : "r"(line) : "memory");
        line += 32u;
    }
    __asm__ volatile("sync" : : : "memory");
}

/* External interrupts off/on around the claim of a pending record: the
 * hook runs on game threads and from the IPC interrupt handler (the DVD
 * driver issues its next command from the completion callback), so the
 * claim must not be interleaved. MSR[EE] is 0x8000; mtmsr is what the
 * SDK's OSDisableInterrupts uses too. */
static uint32_t rt_interrupts_off(void) {
    uint32_t msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    __asm__ volatile("mtmsr %0" : : "r"(msr & ~0x8000u) : "memory");
    return msr;
}
static void rt_interrupts_restore(uint32_t msr) {
    __asm__ volatile("mtmsr %0" : : "r"(msr) : "memory");
}

/* The game's IOS_IoctlvAsync (SDK: fd, ioctl, in count, out count,
 * vectors, callback, user data), reached through the context, so the
 * call is a register-indirect one and the blob stays relocatable. */
typedef int32_t (*rt_ioctlv_async_fn)(uint32_t fd, uint32_t ioctl, uint32_t in_count, uint32_t out_count,
                                       struct rt_ioctlv* vec, uint32_t callback, struct rt_pending* record);
static int32_t rt_ioctlv_async(struct rt_context* ctx, struct rt_pending* record, uint32_t fd, uint32_t ioctl) {
    rt_ioctlv_async_fn fn = (rt_ioctlv_async_fn)(uintptr_t)ctx->ioctlv_async;
    if (fn == 0) return -1;
    return fn(fd, ioctl, 2, 1, record->vec, ctx->complete_entry, record);
}
#ifdef RT_RVZ
/* The same with other vector counts (a socket's send and receive, for an
 * RVZ on a network share). */
static int32_t rt_ioctlv_async_counts(struct rt_context* ctx, struct rt_pending* record, uint32_t fd,
                                      uint32_t ioctl, uint32_t in_count, uint32_t out_count) {
    rt_ioctlv_async_fn fn = (rt_ioctlv_async_fn)(uintptr_t)ctx->ioctlv_async;
    if (fn == 0) return -1;
    return fn(fd, ioctl, in_count, out_count, record->vec, ctx->complete_entry, record);
}
#endif

/* The unhooked IOS_IoctlAsync (the replay slot runs the displaced
 * instructions and continues in the original), for DVDLowReads of our
 * own on the game's /dev/di fd. */
typedef int32_t (*rt_ioctl_async_fn)(uint32_t fd, uint32_t ioctl, uint32_t* in, uint32_t in_len, uint32_t out,
                                     uint32_t out_len, uint32_t callback, struct rt_pending* record);
static int32_t rt_di_read_async(struct rt_context* ctx, struct rt_pending* record, uint32_t length) {
    rt_ioctl_async_fn fn = (rt_ioctl_async_fn)(uintptr_t)ctx->di_read_entry;
    if (fn == 0) return -1;
    return fn(ctx->di_fd, RT_DI_READ, record->di_command, 0x20, record->bounce, length, ctx->complete_entry, record);
}
/* The game's own read again, into its buffer (a retry). */
static int32_t rt_game_read_async(struct rt_context* ctx, struct rt_pending* record) {
    rt_ioctl_async_fn fn = (rt_ioctl_async_fn)(uintptr_t)ctx->di_read_entry;
    if (fn == 0) return -1;
    return fn(ctx->di_fd, RT_DI_READ, record->di_command, 0x20, record->out, record->length, ctx->complete_entry,
              record);
}

/* The savegame path's IOS calls. The transfer request is built in the
 * state's own blocks (rt_fs_build_sendcmd); synchronous ones go through
 * the game's synchronous IOS_Ioctlv, asynchronous ones through its
 * IOS_IoctlvAsync with the FS completion entry and the given record. */
typedef int32_t (*rt_ioctlv_sync_fn)(uint32_t fd, uint32_t ioctl, uint32_t in_count, uint32_t out_count,
                                     struct rt_ioctlv* vec);
typedef int32_t (*rt_open_sync_fn)(const char* path, uint32_t mode);
static int32_t rt_fs_sendcmd_call(struct rt_context* ctx, struct rt_fs_state* st, int async) {
    /* slot0: SENDCMD (request in, data and response out); d2x: sector and
     * count in, then the data out for a read or in for a write. */
    const int d2x = ctx->sdio_sdhc == RT_SD_D2X;
    const int write = st->req.fat.io_write != 0;
    const uint32_t ioctl = d2x ? (write ? RT_SDHC_WRITE : RT_SDHC_READ) : RT_SDIO_SENDCMD;
    const uint32_t in_count = d2x && write ? 3u : 2u;
    const uint32_t out_count = d2x && write ? 0u : 1u;
    if (ctx->sdio_fd == 0xFFFFFFFFu) return RTFAT_EIO;
    if (async) {
        rt_ioctlv_async_fn fn = (rt_ioctlv_async_fn)(uintptr_t)ctx->ioctlv_async;
        if (fn == 0) return RTFAT_EIO;
        return fn(ctx->sdio_fd, ioctl, in_count, out_count, st->vec, st->complete_fs, (struct rt_pending*)&st->pend);
    } else {
        rt_ioctlv_sync_fn fn = (rt_ioctlv_sync_fn)(uintptr_t)st->ioctlv_sync;
        if (fn == 0) return RTFAT_EIO;
        return fn(ctx->sdio_fd, ioctl, in_count, out_count, st->vec);
    }
}
/* The null round trip: SD GETSTATUS through the unhooked IOS_IoctlAsync,
 * its 4-byte answer landing in the slot's own line. */
static int32_t rt_fs_getstatus_async(struct rt_context* ctx, struct rt_fs_state* st, struct rt_fs_pend* slot) {
    rt_ioctl_async_fn fn = (rt_ioctl_async_fn)(uintptr_t)ctx->di_read_entry;
    if (ctx->sdio_fd == 0xFFFFFFFFu) return -1;
    if (ctx->sdio_sdhc == RT_SD_D2X) {
        /* d2x's device answers ioctlvs only. */
        rt_ioctlv_async_fn vfn = (rt_ioctlv_async_fn)(uintptr_t)ctx->ioctlv_async;
        if (vfn == 0) return -1;
        return vfn(ctx->sdio_fd, RT_SDHC_ISINSERTED, 0, 0, st->vec, st->complete_fs, (struct rt_pending*)slot);
    }
    if (fn == 0) return -1;
    rt_flush_range((uintptr_t)slot->status, sizeof(slot->status));
    return fn(ctx->sdio_fd, RT_SDIO_GETSTATUS, 0, 0, (uint32_t)(uintptr_t)slot->status, 4, st->complete_fs,
              (struct rt_pending*)slot);
}
static int32_t rt_fs_open_sync(struct rt_fs_state* st, uint32_t path, uint32_t mode) {
    rt_open_sync_fn fn = (rt_open_sync_fn)(uintptr_t)st->open_sync;
    return fn((const char*)(uintptr_t)path, mode);
}
typedef int32_t (*rt_close_sync_fn)(int32_t fd);
typedef int32_t (*rt_read_sync_fn)(int32_t fd, void* buffer, uint32_t length);
typedef int32_t (*rt_ioctl_sync_fn)(int32_t fd, uint32_t request, const void* in, uint32_t in_len, void* out,
                                    uint32_t out_len);
static int32_t rt_fs_close_sync(struct rt_fs_state* st, int32_t fd) {
    return ((rt_close_sync_fn)(uintptr_t)st->close_sync)(fd);
}
static int32_t rt_fs_read_sync(struct rt_fs_state* st, int32_t fd, uint32_t buffer, uint32_t length) {
    return ((rt_read_sync_fn)(uintptr_t)st->read_sync)(fd, (void*)(uintptr_t)buffer, length);
}
static int32_t rt_fs_ioctl_sync(struct rt_fs_state* st, int32_t fd, uint32_t request, uint32_t in, uint32_t in_len,
                                uint32_t out, uint32_t out_len) {
    return ((rt_ioctl_sync_fn)(uintptr_t)st->ioctl_sync)(fd, request, (const void*)(uintptr_t)in, in_len,
                                                           (void*)(uintptr_t)out, out_len);
}
static int32_t rt_fs_ioctlv_sync(struct rt_fs_state* st, int32_t fd, uint32_t request, uint32_t in_count,
                                 uint32_t out_count, struct rt_ioctlv* vec) {
    return ((rt_ioctlv_sync_fn)(uintptr_t)st->ioctlv_sync)((uint32_t)fd, request, in_count, out_count, vec);
}
/* The import job's NAND requests through the game's asynchronous
 * originals (SDK forms), the FS completion entry their callback. */
typedef int32_t (*rt_open_async_fn)(const char* path, uint32_t mode, uint32_t callback, void* tag);
typedef int32_t (*rt_close_async_fn)(int32_t fd, uint32_t callback, void* tag);
typedef int32_t (*rt_read_async_fn)(int32_t fd, void* buffer, uint32_t length, uint32_t callback, void* tag);
static int32_t rt_fs_open_async(struct rt_fs_state* st, const char* path, uint32_t mode, void* tag) {
    return ((rt_open_async_fn)(uintptr_t)st->open_async)(path, mode, st->complete_fs, tag);
}
static int32_t rt_fs_close_async(struct rt_fs_state* st, int32_t fd, void* tag) {
    return ((rt_close_async_fn)(uintptr_t)st->close_async)(fd, st->complete_fs, tag);
}
static int32_t rt_fs_read_async(struct rt_fs_state* st, int32_t fd, uint32_t buffer, uint32_t length, void* tag) {
    return ((rt_read_async_fn)(uintptr_t)st->read_async)(fd, (void*)(uintptr_t)buffer, length, st->complete_fs, tag);
}
static int32_t rt_fs_ioctl_async(struct rt_context* ctx, struct rt_fs_state* st, int32_t fd, uint32_t request,
                                 uint32_t in, uint32_t in_len, uint32_t out, uint32_t out_len, void* tag) {
    rt_ioctl_async_fn fn = (rt_ioctl_async_fn)(uintptr_t)ctx->di_read_entry;
    if (fn == 0) return -1;
    return fn((uint32_t)fd, request, (uint32_t*)(uintptr_t)in, in_len, out, out_len, st->complete_fs,
              (struct rt_pending*)tag);
}
/* CMD13 in the state's request, its answer in the state's response line
 * (a plain SENDCMD, no DMA: libogc's wiisd.c sends status requests the
 * same way). */
static int32_t rt_fs_status_call(struct rt_context* ctx, struct rt_fs_state* st, int async) {
    if (async) {
        rt_ioctl_async_fn fn = (rt_ioctl_async_fn)(uintptr_t)ctx->di_read_entry;
        if (fn == 0) return -1;
        return fn(ctx->sdio_fd, RT_SDIO_SENDCMD, (uint32_t*)(void*)&st->request, sizeof(st->request),
                  (uint32_t)(uintptr_t)st->response, 16, st->complete_fs, (struct rt_pending*)&st->pend);
    }
    if (st->ioctl_sync == 0) return -1;
    return rt_fs_ioctl_sync(st, (int32_t)ctx->sdio_fd, RT_SDIO_SENDCMD, (uint32_t)(uintptr_t)&st->request,
                            sizeof(st->request), (uint32_t)(uintptr_t)st->response, 16);
}
/* A disc read's null round trip while the card is busy (GETSTATUS asks
 * the host controller, not the card). */
static int32_t rt_sd_wait_trip(struct rt_context* ctx, struct rt_pending* record) {
    rt_ioctl_async_fn fn = (rt_ioctl_async_fn)(uintptr_t)ctx->di_read_entry;
    if (fn == 0) return -1;
    rt_flush_range((uintptr_t)record->response, sizeof(record->response));
    return fn(ctx->sdio_fd, RT_SDIO_GETSTATUS, 0, 0, (uint32_t)(uintptr_t)record->response, 4, ctx->complete_entry,
              record);
}
/* On a thread (external interrupts on) rather than inside an interrupt
 * handler: synchronous IOS calls may sleep here. MSR[EE] is 0x8000. */
static int rt_fs_in_thread(void) {
    uint32_t msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    return (msr & 0x8000u) != 0;
}
static uint32_t rt_fs_ticks(void) {
    uint32_t tb;
    __asm__ volatile("mftb %0" : "=r"(tb) : : "memory");
    return tb;
}
/* One turn of a sync arrival's wait: a synchronous SD GETSTATUS through
 * the game's IOS_Ioctl. The SDK sleeps this thread until IOS answers,
 * and the SD device answers in order, so the reply comes after the
 * transfer of the request ahead: the thread holding the engine (another
 * game thread inside its own sync call, or the IPC interrupt) gets the
 * CPU meanwhile. Without the original the wait spins (interrupts on:
 * the IPC interrupt still drives async requests ahead). */
static void rt_fs_wait_tick(struct rt_context* ctx, struct rt_fs_state* st) {
    if (ctx->sdio_sdhc == RT_SD_D2X) {
        if (st->ioctlv_sync != 0 && ctx->sdio_fd != 0xFFFFFFFFu) {
            ((rt_ioctlv_sync_fn)(uintptr_t)st->ioctlv_sync)(ctx->sdio_fd, RT_SDHC_ISINSERTED, 0, 0, st->vec);
        }
        return;
    }
    if (st->ioctl_sync == 0 || ctx->sdio_fd == 0xFFFFFFFFu) return;
    rt_flush_range((uintptr_t)st->wait_status, sizeof(st->wait_status));
    rt_fs_ioctl_sync(st, (int32_t)ctx->sdio_fd, RT_SDIO_GETSTATUS, 0, 0, (uint32_t)(uintptr_t)st->wait_status, 4);
}
#else
uint32_t rt_host_rvz_ticks = 0;
int32_t (*rt_host_ioctlv_async)(uint32_t fd, uint32_t ioctl, uint32_t in_count, uint32_t out_count,
                                struct rt_ioctlv* vec, uint32_t callback, struct rt_pending* record) = 0;
int32_t (*rt_host_ioctl_async)(uint32_t fd, uint32_t ioctl, uint32_t* in, uint32_t in_len, uint32_t out,
                                uint32_t out_len, uint32_t callback, struct rt_pending* record) = 0;
int32_t (*rt_host_fs_transfer)(uint32_t lba, uint32_t count, uint32_t buffer, uint32_t is_write) = 0;
int32_t (*rt_host_fs_issue)(uint32_t lba, uint32_t count, uint32_t buffer, uint32_t is_write, void* tag) = 0;
int32_t (*rt_host_fs_defer)(void* tag) = 0;
void (*rt_host_fs_wait)(struct rt_context* ctx) = 0;
int32_t (*rt_host_fs_open_sync)(const char* path, uint32_t mode) = 0;
int32_t (*rt_host_fs_close_sync)(int32_t fd) = 0;
int32_t (*rt_host_fs_read_sync)(int32_t fd, uint32_t buffer, uint32_t length) = 0;
int32_t (*rt_host_fs_ioctl_sync)(int32_t fd, uint32_t request, uint32_t in, uint32_t in_len, uint32_t out,
                                  uint32_t out_len) = 0;
int32_t (*rt_host_fs_ioctlv_sync)(int32_t fd, uint32_t request, uint32_t in_count, uint32_t out_count,
                                   struct rt_ioctlv* vec) = 0;
int32_t (*rt_host_fs_open_async)(const char* path, uint32_t mode, uint32_t callback, void* tag) = 0;
int32_t (*rt_host_fs_close_async)(int32_t fd, uint32_t callback, void* tag) = 0;
int32_t (*rt_host_fs_read_async)(int32_t fd, uint32_t buffer, uint32_t length, uint32_t callback, void* tag) = 0;
int32_t (*rt_host_fs_ioctl_async)(int32_t fd, uint32_t request, uint32_t in, uint32_t in_len, uint32_t out,
                                   uint32_t out_len, uint32_t callback, void* tag) = 0;
int rt_host_fs_in_thread = 1;
struct rt_restart_block* rt_host_restart_block = 0;
void (*rt_host_game_callback)(uint32_t cb, int32_t result, uint32_t user_data) = 0;
static int32_t rt_fs_open_async(struct rt_fs_state* st, const char* path, uint32_t mode, void* tag) {
    return rt_host_fs_open_async == 0 ? -1 : rt_host_fs_open_async(path, mode, st->complete_fs, tag);
}
static int32_t rt_fs_close_async(struct rt_fs_state* st, int32_t fd, void* tag) {
    return rt_host_fs_close_async == 0 ? -1 : rt_host_fs_close_async(fd, st->complete_fs, tag);
}
static int32_t rt_fs_read_async(struct rt_fs_state* st, int32_t fd, uint32_t buffer, uint32_t length, void* tag) {
    return rt_host_fs_read_async == 0 ? -1 : rt_host_fs_read_async(fd, buffer, length, st->complete_fs, tag);
}
static int32_t rt_fs_ioctl_async(struct rt_context* ctx, struct rt_fs_state* st, int32_t fd, uint32_t request,
                                 uint32_t in, uint32_t in_len, uint32_t out, uint32_t out_len, void* tag) {
    (void)ctx;
    return rt_host_fs_ioctl_async == 0 ? -1
                                       : rt_host_fs_ioctl_async(fd, request, in, in_len, out, out_len, st->complete_fs, tag);
}
static int32_t rt_fs_ioctlv_sync(struct rt_fs_state* st, int32_t fd, uint32_t request, uint32_t in_count,
                                 uint32_t out_count, struct rt_ioctlv* vec) {
    (void)st;
    return rt_host_fs_ioctlv_sync == 0 ? -1 : rt_host_fs_ioctlv_sync(fd, request, in_count, out_count, vec);
}
static int32_t rt_fs_close_sync(struct rt_fs_state* st, int32_t fd) {
    (void)st;
    return rt_host_fs_close_sync == 0 ? -1 : rt_host_fs_close_sync(fd);
}
static int32_t rt_fs_read_sync(struct rt_fs_state* st, int32_t fd, uint32_t buffer, uint32_t length) {
    (void)st;
    return rt_host_fs_read_sync == 0 ? -1 : rt_host_fs_read_sync(fd, buffer, length);
}
static int32_t rt_fs_ioctl_sync(struct rt_fs_state* st, int32_t fd, uint32_t request, uint32_t in, uint32_t in_len,
                                uint32_t out, uint32_t out_len) {
    (void)st;
    return rt_host_fs_ioctl_sync == 0 ? -1 : rt_host_fs_ioctl_sync(fd, request, in, in_len, out, out_len);
}
static int rt_fs_in_thread(void) {
    return rt_host_fs_in_thread;
}
static int32_t rt_fs_sendcmd_call(struct rt_context* ctx, struct rt_fs_state* st, int async) {
    const struct rtfat_op* op = &st->req.fat;
    (void)ctx;
    if (async) {
        if (rt_host_fs_issue == 0) return -1;
        return rt_host_fs_issue(op->io_lba, op->io_count, op->io_buffer, op->io_write, &st->pend);
    }
    if (rt_host_fs_transfer == 0) return -1;
    return rt_host_fs_transfer(op->io_lba, op->io_count, op->io_buffer, op->io_write);
}
static int32_t rt_fs_getstatus_async(struct rt_context* ctx, struct rt_fs_state* st, struct rt_fs_pend* slot) {
    (void)ctx;
    (void)st;
    return rt_host_fs_defer == 0 ? -1 : rt_host_fs_defer(slot);
}
static int32_t rt_fs_status_call(struct rt_context* ctx, struct rt_fs_state* st, int async) {
    (void)ctx;
    (void)st;
    (void)async;
    return -1;
}
static int32_t rt_sd_wait_trip(struct rt_context* ctx, struct rt_pending* record) {
    if (rt_host_ioctl_async == 0) return -1;
    return rt_host_ioctl_async(ctx->sdio_fd, RT_SDIO_GETSTATUS, 0, 0, (uint32_t)(uintptr_t)record->response, 4,
                               ctx->complete_entry, record);
}
static int32_t rt_fs_open_sync(struct rt_fs_state* st, uint32_t path, uint32_t mode) {
    (void)st;
    return rt_host_fs_open_sync == 0 ? -1 : rt_host_fs_open_sync((const char*)(uintptr_t)path, mode);
}
/* Eight waits, then the timeout. */
static uint32_t rt_fs_ticks(void) {
    static uint32_t ticks = 0;
    ticks += RT_FS_WAIT_TICKS / 8u + 1u;
    return ticks;
}
static void rt_fs_wait_tick(struct rt_context* ctx, struct rt_fs_state* st) {
    (void)st;
    if (rt_host_fs_wait != 0) rt_host_fs_wait(ctx);
}
static int32_t rt_di_read_async(struct rt_context* ctx, struct rt_pending* record, uint32_t length) {
    if (ctx->di_read_entry == 0 || rt_host_ioctl_async == 0) return -1;
    return rt_host_ioctl_async(ctx->di_fd, RT_DI_READ, record->di_command, 0x20, record->bounce, length,
                               ctx->complete_entry, record);
}
static int32_t rt_game_read_async(struct rt_context* ctx, struct rt_pending* record) {
    if (ctx->di_read_entry == 0 || rt_host_ioctl_async == 0) return -1;
    return rt_host_ioctl_async(ctx->di_fd, RT_DI_READ, record->di_command, 0x20, record->out, record->length,
                               ctx->complete_entry, record);
}
static int rt_gecko_putc(struct rt_context* ctx, uint32_t ch) {
    (void)ch;
    return (ctx->flags & RT_FLAG_GECKO) != 0;
}
static void rt_flush_range(uintptr_t address, uint32_t length) {
    (void)address;
    (void)length;
}
static uint32_t rt_interrupts_off(void) {
    return 0;
}
static void rt_interrupts_restore(uint32_t msr) {
    (void)msr;
}
static int32_t rt_ioctlv_async(struct rt_context* ctx, struct rt_pending* record, uint32_t fd, uint32_t ioctl) {
    if (ctx->ioctlv_async == 0 || rt_host_ioctlv_async == 0) return -1;
    return rt_host_ioctlv_async(fd, ioctl, 2, 1, record->vec, ctx->complete_entry, record);
}
#ifdef RT_RVZ
static int32_t rt_ioctlv_async_counts(struct rt_context* ctx, struct rt_pending* record, uint32_t fd,
                                      uint32_t ioctl, uint32_t in_count, uint32_t out_count) {
    if (ctx->ioctlv_async == 0 || rt_host_ioctlv_async == 0) return -1;
    return rt_host_ioctlv_async(fd, ioctl, in_count, out_count, record->vec, ctx->complete_entry, record);
}
#endif
#endif

static void rt_gecko_hex(struct rt_context* ctx, uint32_t value) {
    int shift;
    for (shift = 28; shift >= 0; shift -= 4) {
        const uint32_t digit = (value >> shift) & 0xFu;
        rt_gecko_putc(ctx, digit < 10u ? '0' + digit : 'a' + digit - 10u);
    }
}

/* Own copies: the blob links against nothing. */
#ifdef RT_TARGET_PPC
/* The compiler lowers some struct copies in the FAT engine to memcpy even
 * with -fno-builtin, so the blob provides it. PPC-only: host builds use
 * libc, where a second definition would collide at the link. Keep the
 * definition through LTO: copy lowering can introduce calls afterwards. */
__attribute__((used, externally_visible))
void* memcpy(void* dst, const void* src, __SIZE_TYPE__ n) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    while (n--) *d++ = *s++;
    return dst;
}
#endif
/* Words when both ends are word aligned, as a game's read buffer and a
 * decoded RVZ group usually are: a quarter of the loads and stores of
 * the byte loop, on copies of up to a whole group per read. */
static void rt_copy(uint8_t* dst, const uint8_t* src, uint32_t n) {
    if ((((uintptr_t)dst | (uintptr_t)src) & 3u) == 0) {
        for (; n >= 4; n -= 4, dst += 4, src += 4) {
            uint32_t word;
            __builtin_memcpy(&word, src, 4);
            __builtin_memcpy(dst, &word, 4);
        }
    }
    while (n--) *dst++ = *src++;
}
static void rt_zero(uint8_t* dst, uint32_t n) {
    while (n--) *dst++ = 0;
}

/* Splits `length` bytes at partition byte `offset` against the table into
 * `runs`. Returns the number of runs and sets *covered to the bytes they
 * reach: all of `length`, or less when the read needs more than
 * RT_MAX_RUNS pieces (the completion serves the rest window by window).
 * Returns -1 when the read must pass through untouched (no table, error). */
static int rt_split(const struct rt_context* ctx, uint64_t offset, uint32_t length, rt_run* runs,
                    uint32_t* covered, int* touched) {
    uint32_t count = 0;
    uint32_t i;
    int rc;
    *touched = 0;
    *covered = 0;
    if (ctx->table == 0) return -1;
    rc = rt_lookup((const rt_header*)(uintptr_t)ctx->table, offset, length, runs, RT_MAX_RUNS, &count);
    if (rc == RT_ERR_RUNS && count == RT_MAX_RUNS) {
        /* The runs written are valid; a gap and a table piece alternate at
         * worst, so a full window always holds one of ours. */
        const rt_run* last = &runs[count - 1];
        *covered = (uint32_t)(last->vstart + last->length - offset);
    } else if (rc != RT_OK) {
        return -1;
    } else {
        *covered = length;
    }
    for (i = 0; i < count; ++i) {
        if (runs[i].kind != RT_KIND_PASSTHROUGH) *touched = 1;
    }
    return (int)count;
}

/* Takes a free pending record, or returns 0. */
static struct rt_pending* rt_claim_pending(struct rt_context* ctx) {
    struct rt_pending* rec = 0;
    const uint32_t msr = rt_interrupts_off();
    uint32_t i;
    for (i = 0; i < RT_MAX_PENDING; ++i) {
        if (!ctx->pending[i].in_use) {
            rec = &ctx->pending[i];
            rec->in_use = 1;
            break;
        }
    }
    rt_interrupts_restore(msr);
    return rec;
}

#ifdef RT_RVZ
static int rt_rvz_on_read(struct rt_context* ctx, struct rt_rvz_state* st, uintptr_t* args, uint32_t* result,
                          uint32_t word_offset, uint32_t length);
static struct rt_rvz_state* rt_rvz_of(const struct rt_context* ctx);
#endif

/* A request that does nothing on the card's device (d2x's ISINSERTED,
 * or GETSTATUS on /dev/sdio/slot0, which asks the host controller, not
 * the card), with the completion entry as its callback: a read the drive
 * need not see then starts from the IPC interrupt, like a disc reply. */
static int32_t rt_null_trip(struct rt_context* ctx, struct rt_pending* record) {
    if (ctx->sdio_fd == 0xFFFFFFFFu) return -1;
    if (ctx->sdio_sdhc != RT_SD_D2X) return rt_sd_wait_trip(ctx, record);
#ifdef RT_TARGET_PPC
    {
        rt_ioctlv_async_fn vfn = (rt_ioctlv_async_fn)(uintptr_t)ctx->ioctlv_async;
        if (vfn == 0) return -1;
        return vfn(ctx->sdio_fd, RT_SDHC_ISINSERTED, 0, 0, record->vec, ctx->complete_entry, record);
    }
#else
    if (rt_host_ioctlv_async == 0) return -1;
    return rt_host_ioctlv_async(ctx->sdio_fd, RT_SDHC_ISINSERTED, 0, 0, record->vec, ctx->complete_entry, record);
#endif
}

/* Whether the drive must read for these runs: a gap (passthrough) keeps
 * the disc's own bytes, which only the game's read brings. */
static int rt_needs_drive(const rt_run* runs, int count) {
    int i;
    for (i = 0; i < count; ++i) {
        if (runs[i].kind == RT_KIND_PASSTHROUGH) return 1;
    }
    return 0;
}

int rt_on_ioctl_async(struct rt_context* ctx, uintptr_t* args, uint32_t* result) {
    const uint32_t fd = (uint32_t)args[0];
    const uint32_t ioctl = (uint32_t)args[1];
    const uint32_t* in = (const uint32_t*)args[2];
    const uint32_t in_len = (uint32_t)args[3];
    (void)result;
    ctx->ioctl_async_calls++;
    if (rt_is_di_seek(ioctl, in, in_len) && ctx->virtual_start_words != 0 && in[2] >= ctx->virtual_start_words) {
        /* A seek is normally followed by the read we redirect below.  A
         * virtual file has no drive address, so keep the original async IOS
         * call and callback but make its seek land on a known readable word. */
        uint32_t* command = (uint32_t*)args[2];
        command[2] = 0;
        rt_flush_range((uintptr_t)command, 0x20);
    }
    if (rt_is_di_read(ioctl, in, in_len)) {
        const uint32_t length = in[1];
        const uint32_t word_offset = in[2];
        const uint32_t lo = ctx->di_read_bytes_lo + length;
        if (lo < ctx->di_read_bytes_lo) ctx->di_read_bytes_hi++;
        ctx->di_read_bytes_lo = lo;
        ctx->di_reads++;
        ctx->di_fd = fd;
        ctx->last_di_word_offset = word_offset;
        ctx->last_di_length = length;
        if (ctx->flags & RT_FLAG_GECKO) {
            /* "R<word offset>:<length>@<buffer>\n", hex, no literals: where
             * a read lands tells a game's loads apart (main.dol's sections,
             * the file table). */
            const uint32_t msr = rt_interrupts_off();
            rt_gecko_putc(ctx, 'R');
            rt_gecko_hex(ctx, word_offset);
            rt_gecko_putc(ctx, ':');
            rt_gecko_hex(ctx, length);
            rt_gecko_putc(ctx, '@');
            rt_gecko_hex(ctx, (uint32_t)args[4]);
            rt_gecko_putc(ctx, '\n');
            rt_interrupts_restore(msr);
        }
        /* What we serve is written `length` bytes long into the game's
         * buffer: a buffer shorter than the read is left to IOS, which
         * refuses it, rather than written past. */
        if ((uint32_t)args[5] < length) return 0;
#ifdef RT_RVZ
        {
            struct rt_rvz_state* st = rt_rvz_of(ctx);
            if (st != 0) return rt_rvz_on_read(ctx, st, args, result, word_offset, length);
        }
#endif
        if (ctx->table != 0) {
            const int in_window = ctx->virtual_start_words != 0 && word_offset >= ctx->virtual_start_words;
            struct rt_pending* rec = rt_claim_pending(ctx);
            if (rec == 0) {
                ctx->pending_overflow++;
            } else {
                int touched = 0;
                uint32_t covered = 0;
                const int count = rt_split(ctx, (uint64_t)word_offset << 2, length, rec->runs, &covered, &touched);
                if (count < 0) {
                    rec->in_use = 0; /* passes through; a virtual read then fails at the drive, honestly */
                } else if (!touched && !in_window) {
                    rec->in_use = 0; /* nothing of ours in this read */
                } else {
                    if (covered < length) ctx->run_overflow++; /* served in windows */
                    rec->run_count = (uint32_t)count;
                    rec->covered = covered;
                    rec->callback = (uint32_t)args[6];
                    rec->user_data = (uint32_t)args[7];
                    rec->out = (uint32_t)args[4];
                    rec->length = length;
                    rec->word_offset = word_offset;
                    rec->is_virtual = (uint32_t)in_window;
                    rec->phase = RT_PHASE_DISC;
                    rec->run_index = 0;
                    rec->run_done = 0;
                    rec->chunk_bytes = 0;
                    rec->chunk_skip = 0;
                    rec->di_result = 0;
                    ctx->retry[rec - ctx->pending] = 0;
                    if (in_window || (covered == length && !rt_needs_drive(rec->runs, count))) {
                        /* Every byte comes from the table (a virtual read's
                         * gaps are zeros): the drive is left alone, as a
                         * disc with the mod's files on it would be. */
                        rec->phase = RT_PHASE_NO_DRIVE;
                        if (rt_null_trip(ctx, rec) >= 0) {
                            if (in_window) ctx->virtual_reads++;
                            ctx->redirected_reads++;
                            *result = 0; /* queued, as IOS answers an accepted request */
                            return 1;
                        }
                        rec->phase = RT_PHASE_DISC; /* no device for the round trip: the drive's read */
                    }
                    if (in_window) {
                        /* The drive must never see the virtual offset: fetch the
                         * same length from the partition start instead (always
                         * readable) and replace every byte on completion. The
                         * command block is the game's; flush our change so the
                         * DMA to IOS carries it whatever the SDK flushed before. */
                        uint32_t* command = (uint32_t*)args[2];
                        command[2] = 0;
                        rt_flush_range((uintptr_t)command, 0x20);
                        ctx->virtual_reads++;
                    }
                    args[6] = (uintptr_t)ctx->complete_entry;
                    args[7] = (uintptr_t)rec;
                    ctx->redirected_reads++;
                }
            }
        }
    }
    return 0;
}

/* --- savegame requests --------------------------------------------------- */
/* The records, their tags and the serialization rules: rt_fs_state in
 * rt_hook.h. Everything here runs on game threads and inside the IPC
 * interrupt alike. */

#define RT_FS_ADVANCE_DONE 0
#define RT_FS_ADVANCE_ISSUED 1
#define RT_FS_ADMIT_BEGUN 1
#define RT_FS_ADMIT_QUEUED 2
#define RT_FS_ADMIT_FULL 3

static struct rt_fs_state* rt_fs_of(const struct rt_context* ctx) {
    if ((ctx->flags & RT_FLAG_FS) == 0 || ctx->fs_state == 0) return 0;
    return (struct rt_fs_state*)(uintptr_t)ctx->fs_state;
}

/* "F<entry>:<fd or path>[/<ioctl>]:<result>\n" over the Gecko for an
 * answered call ('P' as the result of one whose transfers are in flight)
 * and "C:<result>\n" when such a one completes. */
static void rt_fs_report(struct rt_context* ctx, uint32_t entry_index, const struct rtfs_ipc* ipc, int32_t result,
                         int pending) {
    uint32_t msr;
    if (!(ctx->flags & RT_FLAG_GECKO)) return;
    msr = rt_interrupts_off();
    rt_gecko_putc(ctx, 'F');
    rt_gecko_hex(ctx, entry_index);
    rt_gecko_putc(ctx, ':');
    if (ipc->command == RTFS_CMD_OPEN) {
        const char* p = (const char*)(uintptr_t)ipc->args.open.path;
        uint32_t i;
        for (i = 0; p != 0 && i < RTFS_PATH_BYTES && p[i] != 0; ++i) rt_gecko_putc(ctx, (uint32_t)(uint8_t)p[i]);
    } else {
        rt_gecko_hex(ctx, (uint32_t)ipc->fd);
        if (ipc->command == RTFS_CMD_IOCTL) {
            /* "/<request>,<in len>,<out len>[,<text at the start of the in
             * buffer>[,<text at its 64th byte>]]": the ISFS paths. */
            const char* p = (const char*)(uintptr_t)ipc->args.ioctl.in;
            const uint32_t in_len = ipc->args.ioctl.in_len;
            uint32_t at;
            rt_gecko_putc(ctx, '/');
            rt_gecko_hex(ctx, ipc->args.ioctl.request);
            rt_gecko_putc(ctx, ',');
            rt_gecko_hex(ctx, in_len);
            rt_gecko_putc(ctx, ',');
            rt_gecko_hex(ctx, ipc->args.ioctl.out_len);
            for (at = 0; p != 0 && at + RTFS_PATH_BYTES <= in_len && at < 2 * RTFS_PATH_BYTES; at += RTFS_PATH_BYTES) {
                uint32_t i;
                rt_gecko_putc(ctx, ',');
                for (i = 0; i < RTFS_PATH_BYTES && p[at + i] >= 0x20 && p[at + i] < 0x7F; ++i) {
                    rt_gecko_putc(ctx, (uint32_t)(uint8_t)p[at + i]);
                }
            }
        } else if (ipc->command == RTFS_CMD_IOCTLV) {
            /* "/<request>,<in count>,<out count>,<len of each vector>[,<first vector as text>]" */
            const struct rtfs_iovec* v = (const struct rtfs_iovec*)(uintptr_t)ipc->args.ioctlv.vectors;
            const uint32_t n = ipc->args.ioctlv.in_count + ipc->args.ioctlv.out_count;
            uint32_t i;
            rt_gecko_putc(ctx, '/');
            rt_gecko_hex(ctx, ipc->args.ioctlv.request);
            rt_gecko_putc(ctx, ',');
            rt_gecko_hex(ctx, ipc->args.ioctlv.in_count);
            rt_gecko_putc(ctx, ',');
            rt_gecko_hex(ctx, ipc->args.ioctlv.out_count);
            for (i = 0; v != 0 && i < n && i < 4; ++i) {
                rt_gecko_putc(ctx, ',');
                rt_gecko_hex(ctx, v[i].len);
            }
            if (v != 0 && n != 0 && v[0].data != 0) {
                const char* p = (const char*)(uintptr_t)v[0].data;
                rt_gecko_putc(ctx, ',');
                for (i = 0; i < RTFS_PATH_BYTES && i < v[0].len && p[i] >= 0x20 && p[i] < 0x7F; ++i) {
                    rt_gecko_putc(ctx, (uint32_t)(uint8_t)p[i]);
                }
            }
        }
    }
    rt_gecko_putc(ctx, ':');
    if (pending) rt_gecko_putc(ctx, 'P');
    else rt_gecko_hex(ctx, (uint32_t)result);
    rt_gecko_putc(ctx, '\n');
    rt_interrupts_restore(msr);
}

static void rt_fs_report_done(struct rt_context* ctx, int32_t result) {
    uint32_t msr;
    if (!(ctx->flags & RT_FLAG_GECKO)) return;
    msr = rt_interrupts_off();
    rt_gecko_putc(ctx, 'C');
    rt_gecko_putc(ctx, ':');
    rt_gecko_hex(ctx, (uint32_t)result);
    rt_gecko_putc(ctx, '\n');
    rt_interrupts_restore(msr);
}

/* The SENDCMD for the engine's pending transfer (CMD18 read, CMD25 write:
 * wiibrew /dev/sdio, libogc wiisd.c), in the state's own lines, flushed
 * for IOS along with the buffer the card DMAs from or into. */
static void rt_fs_build_sendcmd(struct rt_context* ctx, struct rt_fs_state* st) {
    const struct rtfat_op* op = &st->req.fat;
    struct rt_sdio_request* rq = &st->request;
    const uint32_t bytes = op->io_count * RT_SECTOR_BYTES;
    if (ctx->sdio_sdhc == RT_SD_D2X) {
        /* The request's first two words hold the sector and the count. */
        rq->cmd = op->io_lba;
        rq->cmd_type = op->io_count;
        st->vec[0].data = (uint32_t)(uintptr_t)&rq->cmd;
        st->vec[0].len = 4;
        st->vec[1].data = (uint32_t)(uintptr_t)&rq->cmd_type;
        st->vec[1].len = 4;
        st->vec[2].data = op->io_buffer;
        st->vec[2].len = bytes;
        rt_flush_range((uintptr_t)rq, sizeof(*rq));
        rt_flush_range((uintptr_t)st->vec, sizeof(st->vec));
        rt_flush_range((uintptr_t)op->io_buffer, bytes);
        return;
    }
    rq->cmd = op->io_write ? RT_SD_CMD_WRITEMULTIBLOCK : RT_SD_CMD_READMULTIBLOCK;
    rq->cmd_type = RT_SD_CMDTYPE_AC;
    rq->rsp_type = RT_SD_RESPONSE_R1;
    rq->arg = ctx->sdio_sdhc ? op->io_lba : op->io_lba * RT_SECTOR_BYTES;
    rq->blk_cnt = op->io_count;
    rq->blk_size = RT_SECTOR_BYTES;
    rq->dma_addr = op->io_buffer;
    rq->isdma = 1;
    rq->pad0 = 0;
    st->vec[0].data = (uint32_t)(uintptr_t)rq;
    st->vec[0].len = sizeof(*rq);
    st->vec[1].data = op->io_buffer;
    st->vec[1].len = bytes;
    st->vec[2].data = (uint32_t)(uintptr_t)st->response;
    st->vec[2].len = 16;
    rt_flush_range((uintptr_t)rq, sizeof(*rq));
    rt_flush_range((uintptr_t)st->vec, sizeof(st->vec));
    rt_flush_range((uintptr_t)op->io_buffer, bytes);
}

/* After a write on /dev/sdio/slot0 the card goes on programming its
 * flash; a command sent meanwhile is refused, and a disc read of the
 * mods landing there (Newer streams its music from the card) failed and
 * took the savegame down with it. libogc's driver deselects the card
 * after every transfer (an R1b command, which waits out the busy card);
 * d2x's /dev/sdio/sdhc waits too. Here the engine asks the card's status
 * (CMD13) after each write until it has left the receive and programming
 * states, and `card_busy` holds the disc engine's card reads back until
 * then. Not for d2x's device, nor without the card's address. */
static int rt_sd_settles(const struct rt_context* ctx, const struct rt_fs_state* st) {
    return ctx->sdio_sdhc != RT_SD_D2X && st->card_rca != 0 && ctx->sdio_fd != 0xFFFFFFFFu;
}

static void rt_fs_build_status(struct rt_fs_state* st) {
    struct rt_sdio_request* rq = &st->request;
    uint32_t i;
    rq->cmd = RT_SD_CMD_SENDSTATUS;
    rq->cmd_type = RT_SD_CMDTYPE_AC;
    rq->rsp_type = RT_SD_RESPONSE_R1;
    rq->arg = st->card_rca << 16;
    rq->blk_cnt = 0;
    rq->blk_size = 0;
    rq->dma_addr = 0;
    rq->isdma = 0;
    rq->pad0 = 0;
    for (i = 0; i < 4; ++i) st->response[i] = 0;
    rt_flush_range((uintptr_t)rq, sizeof(*rq));
    rt_flush_range((uintptr_t)st->response, sizeof(st->response));
}

/* Whether a read of the card on /dev/sdio/slot0 is in flight for one of
 * the disc engine's records (the mod's files, an RVZ): the flag
 * rt_issue_sd_read sets and rt_on_di_complete clears.
 * RT_CARDLOG_MOD_READING or 0. */
static uint32_t rt_mod_reading(const struct rt_context* ctx) {
    uint32_t i;
    for (i = 0; i < RT_MAX_PENDING; ++i) {
        if (ctx->pending[i].pad_request[1] != 0) return RT_CARDLOG_MOD_READING;
    }
    return 0;
}

/* Notes an event in the card log (rt_hook.h); rt_cardlog_flush writes it
 * to the card once the engine is free. */
static void rt_cardlog_note(struct rt_context* ctx, struct rt_fs_state* st, uint32_t kind, int32_t result,
                            uint32_t sector, uint32_t count, uint32_t attempt, uint32_t flags, uint32_t status,
                            uint32_t polls) {
    uint32_t msr;
    if (st->cardlog_lba == 0) return;
    flags |= rt_mod_reading(ctx);
    msr = rt_interrupts_off();
    if (st->cardlog.events < RT_CARDLOG_RECORDS) {
        struct rt_cardlog_record* r = &st->cardlog.records[st->cardlog.events];
        const uint32_t now = rt_fs_ticks();
        r->kind = (uint8_t)kind;
        r->attempt = (uint8_t)attempt;
        r->flags = (uint16_t)flags;
        r->result = result;
        r->sector = sector;
        r->count = count;
        r->status = status;
        r->time = now;
        r->since_write = st->wrote ? now - st->last_write : RT_CARDLOG_NO_WRITE;
        r->polls = polls;
    }
    st->cardlog.events++;
    st->cardlog_dirty = 1;
    rt_interrupts_restore(msr);
}

/* An event of the engine's transfer in flight. The log's own write notes
 * nothing: its failures would only ask for another write. */
static void rt_cardlog_transfer(struct rt_context* ctx, struct rt_fs_state* st, uint32_t kind, int32_t result,
                                int async, uint32_t status, uint32_t polls) {
    const struct rtfat_op* op = &st->req.fat;
    if (st->cardlog_writing) return;
    rt_cardlog_note(ctx, st, kind, result, op->io_lba, op->io_count, st->io_tries,
                    (op->io_write ? RT_CARDLOG_WRITE : 0u) | (async ? RT_CARDLOG_ASYNC : 0u), status, polls);
}

/* The R1 status the card gave for the engine's last command on
 * /dev/sdio/slot0 (d2x answers none: 0). */
static uint32_t rt_fs_command_status(const struct rt_context* ctx, struct rt_fs_state* st) {
    if (ctx->sdio_sdhc == RT_SD_D2X) return 0;
    rt_flush_range((uintptr_t)st->response, sizeof(st->response)); /* drops the line: IOS wrote it */
    return st->response[0];
}

/* A save write is under way or went through: the time the card log
 * measures from, and the one the pad hook's way back waits a quiet second
 * after. Stamped at every step of a write (it goes out, the card is still
 * programming it, a pause before it goes again, it is done), so no gap
 * between stamps comes near that second. */
static void rt_fs_wrote(struct rt_fs_state* st) {
    if (!st->req.fat.io_write || st->cardlog_writing) return;
    st->last_write = rt_fs_ticks();
    st->wrote = 1;
}

/* A save write's command came back from IOS, whatever its result: no
 * longer RT_FS_WRITE_WITH_IOS. The stamps above still hold the way back
 * a quiet second after. */
static void rt_fs_write_back(struct rt_fs_state* st) {
    if (st->wrote == RT_FS_WRITE_WITH_IOS) st->wrote = 1;
}

/* The answer of the CMD13 just completed: still receiving or programming?
 * A write error the card reports on the way is kept for the transfer. */
static int rt_fs_card_writing(struct rt_context* ctx, struct rt_fs_state* st, uint32_t polls) {
    uint32_t state;
    rt_flush_range((uintptr_t)st->response, sizeof(st->response)); /* drops the line: IOS wrote it */
    st->last_status = st->response[0];
    if (st->req.fat.io_write && (st->response[0] & RT_SD_R1_WRITE_ERRORS) != 0 &&
        !(st->io_flags & RT_FS_IO_CARD_ERROR)) {
        st->io_flags |= RT_FS_IO_CARD_ERROR;
        rt_cardlog_transfer(ctx, st, RT_CARDLOG_CARD_ERROR, 0, !rt_fs_in_thread(), st->response[0], polls);
    }
    state = (st->response[0] >> 9) & 15u;
    if (state != RT_SD_STATE_RCV && state != RT_SD_STATE_PRG) return 0;
    /* Still programming a save write: it is still under way for the way
     * back's quiet check, as at every step of a write (rt_fs_mark_busy). */
    rt_fs_wrote(st);
    return 1;
}

/* Marks the card busy right before a savegame transfer goes out: mod
 * reads wait until it is done (a write: until the card has programmed
 * it). Interrupts off, together with the send. */
static void rt_fs_mark_busy(struct rt_context* ctx, struct rt_fs_state* st) {
    if (rt_sd_settles(ctx, st)) st->card_busy = 1;
    /* A save write counts from when it goes out as well as when it is
     * done: the pad hook's way back (runtime/rtleave.c) reads last_write
     * as "a save is under way" and must not take the time a transfer is
     * in flight, the first of a save above all, for quiet. */
    rt_fs_wrote(st);
    /* And while its command is with IOS, the way back doesn't leave at all
     * (a stamp can't bound how long IOS takes); rt_fs_write_back ends it
     * at the answer. */
    if (st->req.fat.io_write && !st->cardlog_writing) st->wrote = RT_FS_WRITE_WITH_IOS;
}

/* Whether the pause after a failed command still runs. */
static int rt_fs_backing_off(struct rt_fs_state* st) {
    if (!st->backing_off) return 0;
    if ((int32_t)(st->not_before - rt_fs_ticks()) > 0) return 1;
    st->backing_off = 0;
    return 0;
}

/* The virtual SD blob beside the runtime, passing the card through to the
 * game, has written to it and not yet seen it idle: the card refuses a read
 * until it has programmed the write (BUG-05). */
static int rt_vsd_writing(const struct rt_context* ctx) {
    return ctx->vsd_writing != 0 && *(volatile const uint32_t*)(uintptr_t)ctx->vsd_writing != 0;
}

/* Whether the card reads of `rt_issue_sd_chunk` and `rt_rvz_card_read`
 * wait in null round trips before they go out, and whether one must now. */
static int rt_card_gated(const struct rt_context* ctx, struct rt_fs_state* fs) {
    return (fs != 0 && rt_sd_settles(ctx, fs)) || ctx->vsd_writing != 0;
}

static int rt_card_held(const struct rt_context* ctx, struct rt_fs_state* fs) {
    if (rt_vsd_writing(ctx)) return 1;
    return fs != 0 && rt_sd_settles(ctx, fs) && (fs->card_busy || fs->card_wanted || rt_fs_backing_off(fs));
}

/* Starts the pause after a failed command: the next command waits 2 ms
 * after a first failure, 8 ms after a second, 32 ms after a third, 128
 * after a fourth and 512 ms after every one after that. A command sent
 * into the controller's error state at once fails too (the card log of
 * 2.0.4: four tries within a millisecond, all failed). */
static void rt_fs_back_off(struct rt_fs_state* st) {
    uint32_t shift = st->io_tries > 0u ? 2u * (st->io_tries - 1u) : 0u;
    if (shift > 8u) shift = 8u;
    st->not_before = rt_fs_ticks() + (RT_SD_BACKOFF_TICKS << shift);
    st->backing_off = 1;
    /* A save write that failed is still under way: the pause before it
     * goes again (512 ms at most) stays inside the way back's quiet second. */
    rt_fs_wrote(st);
}

/* Whether a savegame command must wait before it goes to the card: a
 * read is in flight on it, the virtual SD blob beside the runtime has a
 * write the card is still programming (it refuses a command then,
 * BUG-05), or a failure's pause runs. /dev/sdio/slot0 only (d2x's
 * device serves one request at a time itself). */
static int rt_fs_card_blocked(const struct rt_context* ctx, struct rt_fs_state* st) {
    if (!rt_sd_settles(ctx, st)) return 0;
    return rt_mod_reading(ctx) != 0 || rt_vsd_writing(ctx) || rt_fs_backing_off(st);
}

/* One turn of an asynchronous wait for the card: a null round trip with
 * the FILE record as its tag; its completion sends what `gate` names.
 * 1 when in flight, 0 when the command should go out now (waited
 * long enough, or the round trip was refused). Interrupts off. */
static int rt_fs_gate_async(struct rt_context* ctx, struct rt_fs_state* st, uint32_t gate) {
    if (st->gate_polls >= RT_SD_CARD_WAITS) return 0;
    st->gate_polls++;
    st->card_waits++;
    st->card_wanted = 1;
    st->gate = gate;
    if (rt_fs_getstatus_async(ctx, st, &st->pend) >= 0) return 1;
    st->gate = 0;
    return 0;
}

/* The synchronous wait for the card, on the caller's thread: returns
 * with interrupts off (the caller marks the card busy and restores
 * them) once the card is free or the wait is over. */
static uint32_t rt_fs_gate_sync(struct rt_context* ctx, struct rt_fs_state* st) {
    const int can_wait = rt_fs_in_thread();
    uint32_t waited = 0;
    uint32_t msr;
    for (;;) {
        msr = rt_interrupts_off();
        if (!can_wait || waited >= RT_SD_CARD_WAITS || !rt_fs_card_blocked(ctx, st)) break;
        st->card_wanted = 1;
        rt_interrupts_restore(msr);
        waited++;
        st->card_waits++;
        rt_fs_wait_tick(ctx, st);
    }
    st->card_wanted = 0;
    return msr;
}

#ifdef RT_FS_FAULT_EVERY
/* Test builds (make RT_DEFINES=-DRT_FS_FAULT_EVERY=n): every n-th save
 * transfer is reported failed, as a card that refused it would be, so the
 * retries can be watched in an emulator whose card never fails. */
static int rt_fs_fault(struct rt_fs_state* st) {
    return ++st->fault_count % (uint32_t)(RT_FS_FAULT_EVERY) == 0u;
}
#else
#define rt_fs_fault(st) 0
#endif

/* The synchronous wait, on the caller's thread. */
static void rt_fs_settle_sync(struct rt_context* ctx, struct rt_fs_state* st) {
    uint32_t i;
    if (rt_sd_settles(ctx, st)) {
        for (i = 0; i < RT_SD_SETTLE_POLLS; ++i) {
            int32_t r;
            rt_interrupts_restore(rt_fs_gate_sync(ctx, st));
            rt_fs_build_status(st);
            st->settle_polls++;
            r = rt_fs_status_call(ctx, st, 0);
            if (r < 0) {
                rt_cardlog_transfer(ctx, st, RT_CARDLOG_STATUS_FAILED, r, 0, st->last_status, i + 1u);
                break;
            }
            if (!rt_fs_card_writing(ctx, st, i + 1u)) break;
        }
        if (i == RT_SD_SETTLE_POLLS) {
            rt_cardlog_transfer(ctx, st, RT_CARDLOG_WAIT_TIMEOUT, 0, 0, st->last_status, i);
        }
    }
    st->card_busy = 0;
}

/* The next CMD13 of the asynchronous wait, or a wait for the card before
 * it (RT_FS_GATE_STATUS). 1 when one is in flight, 0 when it was refused
 * (the card is then taken as idle). */
static int rt_fs_status_send(struct rt_context* ctx, struct rt_fs_state* st) {
    int32_t r;
    const uint32_t msr = rt_interrupts_off();
    if (rt_fs_card_blocked(ctx, st) && rt_fs_gate_async(ctx, st, RT_FS_GATE_STATUS)) {
        rt_interrupts_restore(msr);
        return 1;
    }
    st->gate_polls = 0;
    st->card_wanted = 0;
    rt_fs_build_status(st);
    st->settle_polls++;
    st->pend.reserved++;
    r = rt_fs_status_call(ctx, st, 1);
    rt_interrupts_restore(msr);
    if (r < 0) {
        rt_cardlog_transfer(ctx, st, RT_CARDLOG_STATUS_FAILED, r, 1, st->last_status, st->pend.reserved);
        st->pend.reserved = 0;
        st->card_busy = 0;
        return 0;
    }
    return 1;
}

/* The asynchronous wait, as the FILE record's next request (pend.reserved
 * counts its CMD13s). 1 when one is in flight, 0 when the card is taken
 * as idle. */
static int rt_fs_settle_next(struct rt_context* ctx, struct rt_fs_state* st, int32_t last) {
    if (st->pend.reserved != 0 && last < 0) {
        rt_cardlog_transfer(ctx, st, RT_CARDLOG_STATUS_FAILED, last, 1, st->last_status, st->pend.reserved);
    }
    if (st->pend.reserved != 0 && (last < 0 || !rt_fs_card_writing(ctx, st, st->pend.reserved))) {
        st->pend.reserved = 0;
        st->card_busy = 0;
        return 0;
    }
    if (!rt_sd_settles(ctx, st) || st->pend.reserved >= RT_SD_SETTLE_POLLS) {
        if (st->pend.reserved >= RT_SD_SETTLE_POLLS) {
            rt_cardlog_transfer(ctx, st, RT_CARDLOG_WAIT_TIMEOUT, 0, 1, st->last_status, st->pend.reserved);
        }
        st->pend.reserved = 0;
        st->card_busy = 0;
        return 0;
    }
    return rt_fs_status_send(ctx, st);
}

/* Whether the transfer that just ended (and whose card wait is over) is
 * sent again: it failed, or the card reported a write error, and tries
 * remain. A card error on the last try is not turned into a failure: the
 * write itself was accepted, and bits that are set on every write would
 * otherwise fail every save. */
static int rt_fs_should_retry(struct rt_fs_state* st) {
    const uint32_t flags = st->io_flags;
    st->io_flags = 0;
    if (!(flags & (RT_FS_IO_RETRY | RT_FS_IO_CARD_ERROR))) return 0;
    if (st->io_tries >= RT_SD_TRANSFER_TRIES) return 0;
    st->io_retries++;
    return 1;
}

/* Performs the engine's pending transfer on the caller's thread and
 * records its status, sending it again while it fails and tries remain. */
static void rt_fs_transfer_sync(struct rt_context* ctx, struct rt_fs_state* st) {
    int32_t r;
    uint32_t msr;
    do {
        rt_fs_build_sendcmd(ctx, st);
        msr = rt_fs_gate_sync(ctx, st);
        rt_fs_mark_busy(ctx, st);
        rt_interrupts_restore(msr);
        r = rt_fs_sendcmd_call(ctx, st, 0);
        rt_fs_write_back(st);
        if (r >= 0 && rt_fs_fault(st)) r = RTFAT_EIO;
        st->transfers++;
        st->io_tries++;
        if (r < 0) {
            st->failures++;
            st->io_flags |= RT_FS_IO_RETRY;
            rt_cardlog_transfer(ctx, st, RT_CARDLOG_FAILED, r, 0, rt_fs_command_status(ctx, st), 0);
            rt_fs_back_off(st);
        } else {
            rt_fs_wrote(st);
        }
        st->req.fat.io_status = r < 0 ? r : 0;
        /* After a write, and before a failed transfer goes again, the card
         * must be done with whatever it was doing. */
        if (st->req.fat.io_write || r < 0) rt_fs_settle_sync(ctx, st);
        else st->card_busy = 0;
    } while (rt_fs_should_retry(st));
    if (r < 0) rt_cardlog_transfer(ctx, st, RT_CARDLOG_GAVE_UP, r, 0, st->last_status, 0);
}

/* Issues the engine's pending transfer with the FILE record as its tag,
 * after a wait for the card when it is in use (RT_FS_GATE_TRANSFER): 1
 * when in flight (the completion continues), 0 when refused on every
 * try (the status then fails the request on its next step). */
static int rt_fs_issue_async(struct rt_context* ctx, struct rt_fs_state* st) {
    int32_t r;
    uint32_t msr;
    for (;;) {
        rt_fs_build_sendcmd(ctx, st);
        msr = rt_interrupts_off();
        if (rt_fs_card_blocked(ctx, st) && rt_fs_gate_async(ctx, st, RT_FS_GATE_TRANSFER)) {
            rt_interrupts_restore(msr);
            return 1;
        }
        st->gate_polls = 0;
        st->card_wanted = 0;
        rt_fs_mark_busy(ctx, st);
        r = rt_fs_sendcmd_call(ctx, st, 1);
        if (r < 0) {
            st->card_busy = 0;
            rt_fs_write_back(st);  /* refused: IOS never took it */
        }
        rt_interrupts_restore(msr);
        st->transfers++;
        st->io_tries++;
        if (r >= 0) return 1;
        st->failures++;
        rt_cardlog_transfer(ctx, st, RT_CARDLOG_REFUSED, r, 1, st->last_status, 0);
        rt_fs_back_off(st);
        if (st->io_tries >= RT_SD_TRANSFER_TRIES) break;
        st->io_retries++;
    }
    rt_cardlog_transfer(ctx, st, RT_CARDLOG_GAVE_UP, r, 1, st->last_status, 0);
    st->req.fat.io_status = r;
    return 0;
}

/* The card log's write is over: the engine is free again. */
static void rt_cardlog_end(struct rt_fs_state* st) {
    const uint32_t msr = rt_interrupts_off();
    st->cardlog_writing = 0;
    st->fs.busy = 0;
    rt_interrupts_restore(msr);
}

/* The card log's header, as it goes out: the savegame engine's own
 * counters and the ES content requests the runtime answered for the game (a
 * pack's DLC), so the menu's problem report says what the card answered as
 * well as what went wrong with it. */
static void rt_cardlog_fill(struct rt_context* ctx, struct rt_fs_state* st) {
    const struct rtdlc_state* d = &st->dlc;
    st->cardlog.magic = RT_CARDLOG_MAGIC;
    st->cardlog.version = RT_CARDLOG_VERSION;
    st->cardlog.path = ctx->sdio_sdhc == RT_SD_D2X ? RT_CARDLOG_PATH_D2X
                       : ctx->sdio_sdhc            ? RT_CARDLOG_PATH_SDHC
                                                   : RT_CARDLOG_PATH_SDSC;
    st->cardlog.transfers = st->transfers;
    st->cardlog.failures = st->failures;
    st->cardlog.retries = st->io_retries;
    st->cardlog.settle_polls = st->settle_polls;
    st->cardlog.es_requests = d->requests;
    st->cardlog.es_refused = d->refused;
    st->cardlog.es_short_reads = d->short_reads;
    st->cardlog.es_card_opens = d->card_opens;
    st->cardlog.es_learned = d->learned;
}

/* Writes the card log to its sector when events are waiting and the
 * engine is free, claiming the engine as a request would (the game's
 * requests wait or queue behind it). `sync`: on the caller's thread;
 * otherwise issued with the FILE record, rt_on_fs_complete ending it. */
static void rt_cardlog_flush(struct rt_context* ctx, struct rt_fs_state* st, int sync) {
    struct rtfat_op* op = &st->req.fat;
    uint32_t msr;
    if (!st->cardlog_dirty || st->cardlog_lba == 0 || st->dead || st->cardlog_errors >= RT_CARDLOG_MAX_ERRORS) return;
    msr = rt_interrupts_off();
    if (st->fs.busy || st->queue_count != 0 || st->pend.in_use || st->cardlog_writing) {
        rt_interrupts_restore(msr);
        return;
    }
    st->fs.busy = 1;
    st->cardlog_writing = 1;
    st->cardlog_dirty = 0;
    rt_interrupts_restore(msr);
    rt_cardlog_fill(ctx, st);
    op->io_lba = st->cardlog_lba;
    op->io_count = 1;
    op->io_buffer = (uint32_t)(uintptr_t)&st->cardlog;
    op->io_write = 1;
    op->io_status = 0;
    st->io_tries = 0;
    st->io_flags = 0;
    if (sync) {
        rt_fs_transfer_sync(ctx, st);
        if (op->io_status < 0) {
            st->cardlog_dirty = 1; /* again after the next request */
            st->cardlog_errors++;
        }
        rt_cardlog_end(st);
        return;
    }
    st->pend.in_use = 1;
    st->pend.kind = RT_FS_OP_FILE;
    st->pend.job = 0;
    if (!rt_fs_issue_async(ctx, st)) {
        st->pend.in_use = 0;
        st->cardlog_dirty = 1;
        st->cardlog_errors++;
        rt_cardlog_end(st);
    }
}

/* Runs the request in flight until it is complete (DONE: result in
 * req.result, engine released) or a transfer is in flight (ISSUED).
 * An engine step that neither completes nor asks for I/O, or one that
 * never ends, marks the state dead: the card image may be half-updated,
 * so every later request answers -114 rather than touching it or NAND. */
static int rt_fs_advance(struct rt_context* ctx, struct rt_fs_state* st, int sync) {
    struct rtfs_request* req = &st->req;
    uint32_t guard;
    for (guard = 0; guard < ((uint32_t)1 << 20); ++guard) {
        const int step = rtfs_step(&st->fs, req);
        if (step == RTFAT_DONE) {
            /* Bytes read into the game's buffer went through the cache;
             * write them back in case the game invalidates the buffer as
             * it would after a DMA. */
            if (req->action == RTFS_ACTION_READ && req->result > 0) {
                rt_flush_range((uintptr_t)req->fat.buffer, (uint32_t)req->result);
            }
            return RT_FS_ADVANCE_DONE;
        }
        if (step != RTFAT_IO) break;
        st->io_tries = 0;
        st->io_flags = 0;
        if (sync) rt_fs_transfer_sync(ctx, st);
        else if (rt_fs_issue_async(ctx, st)) return RT_FS_ADVANCE_ISSUED;
    }
    st->dead = 1;
    req->result = RTFAT_EIO;
    req->classification = RTFS_COMPLETE;
    req->active = 0;
    st->fs.busy = 0;
    return RT_FS_ADVANCE_DONE;
}

/* Hands `result` to the game's callback of an async call that completed
 * without I/O through a null IOS round trip.  The hook must never invoke
 * a game callback before its IOS API returned.  A transient immediate
 * IOS refusal is retried while the private slot remains claimed.  If all
 * bounded attempts fail, no callback is made and the save engine is
 * failed closed: an accepted request cannot safely be completed inline. */
static int rt_fs_deliver(struct rt_context* ctx, struct rt_fs_state* st, uint32_t cb, uint32_t ud, int32_t result) {
    struct rt_fs_pend* slot = 0;
    uint32_t msr;
    uint32_t i;
    if (cb == 0) return 1;
    msr = rt_interrupts_off();
    for (i = 0; i < RT_FS_DELIVERS && slot == 0; ++i) {
        if (!st->deliver[i].in_use) slot = &st->deliver[i];
    }
    if (slot != 0) {
        slot->in_use = 1;
        slot->kind = RT_FS_OP_DELIVER;
        slot->callback = cb;
        slot->user_data = ud;
        slot->result = result;
    }
    rt_interrupts_restore(msr);
    if (slot != 0) {
        /* IOS can reject a request before taking ownership.  Retrying
         * here does not duplicate a callback: only an accepted GETSTATUS
         * owns the slot and can reach rt_on_fs_complete. */
        for (i = 0; i < 3u; ++i) {
            if (rt_fs_getstatus_async(ctx, st, slot) >= 0) {
                st->deferred++;
                return 1;
            }
        }
        {
            const uint32_t clear_msr = rt_interrupts_off();
            slot->in_use = 0;
            rt_interrupts_restore(clear_msr);
        }
    }
    st->delivery_failures++;
    st->dead = 1;
    return 0;
}

/* Takes the engine for `ipc` when it is free with nothing queued ahead
 * (BEGUN: the request is begun, its classification in st->req), else
 * queues the arrival when allowed (QUEUED) or reports FULL. Interrupts
 * off: hooks run in both contexts. */
static int rt_fs_admit(struct rt_fs_state* st, uint32_t entry_index, const struct rtfs_ipc* ipc, int may_queue,
                       int job) {
    const uint32_t msr = rt_interrupts_off();
    int r = RT_FS_ADMIT_FULL;
    if (!st->fs.busy && st->queue_count == 0) {
        st->req.fat.bounce = (uint32_t)(uintptr_t)st->bounce;
        st->req.fat.bounce_bytes = RT_FS_BOUNCE_BYTES;
        st->req.fat.fast_io = 1; /* IOS DMAs into and out of the game's buffers, as it does for NAND */
        rtfs_begin(&st->fs, &st->req, ipc);
        st->req.fat.fat_sector = st->fat_sector;
        st->req.fat.sector = st->sector;
        r = RT_FS_ADMIT_BEGUN;
    } else if (may_queue && st->queue_count < RT_FS_QUEUE) {
        struct rt_fs_queued* q = &st->queue[(st->queue_head + st->queue_count) % RT_FS_QUEUE];
        q->in_use = 1;
        q->entry_index = entry_index;
        q->job = (uint32_t)job;
        q->ipc = *ipc;
        st->queue_count++;
        r = RT_FS_ADMIT_QUEUED;
    }
    rt_interrupts_restore(msr);
    return r;
}

/* rtfs_probe under interrupts off (the scratch record is shared by both
 * contexts); the classification and result come back in the arguments. */
static void rt_fs_probe(struct rt_fs_state* st, const struct rtfs_ipc* ipc, uint32_t* classification) {
    const uint32_t msr = rt_interrupts_off();
    rtfs_probe(&st->fs, &st->probe, ipc);
    *classification = st->probe.classification;
    rt_interrupts_restore(msr);
}

#define RT_FS_JOB_WAIT 0
#define RT_FS_JOB_ENDED 1
static int rt_fs_job_run(struct rt_context* ctx, struct rt_fs_state* st);
static void rt_fs_job_end(struct rt_context* ctx, struct rt_fs_state* st);

/* Starts the requests queued behind the engine once it is free: each
 * runs until its first transfer is in flight (the completion continues
 * it) or completes at once (its result deferred to the game's callback,
 * or, for the import job's request, resuming the job). With nothing
 * left to start, the card log goes out if it has news. */
static void rt_fs_start_queued(struct rt_context* ctx, struct rt_fs_state* st) {
    while (st->queue_count != 0 && !st->fs.busy) {
        struct rt_fs_queued q;
        int32_t r;
        const uint32_t msr = rt_interrupts_off();
        q = st->queue[st->queue_head];
        st->queue[st->queue_head].in_use = 0;
        st->queue_head = (st->queue_head + 1u) % RT_FS_QUEUE;
        st->queue_count--;
        if (!st->dead) {
            st->req.fat.bounce = (uint32_t)(uintptr_t)st->bounce;
            st->req.fat.bounce_bytes = RT_FS_BOUNCE_BYTES;
            st->req.fat.fast_io = 1; /* IOS DMAs into and out of the game's buffers, as it does for NAND */
            rtfs_begin(&st->fs, &st->req, &q.ipc);
            st->req.fat.fat_sector = st->fat_sector;
            st->req.fat.sector = st->sector;
        }
        rt_interrupts_restore(msr);
        if (st->dead) {
            r = RTFAT_EIO;
        } else if (st->req.classification == RTFS_PASS_THROUGH) {
            /* Ours when it arrived, not any more (the fd was forgotten
             * meanwhile): nothing can replay it now. */
            r = RTFAT_EINVAL;
        } else {
            if (st->req.classification == RTFS_NEEDS_IO) {
                st->pend.in_use = 1;
                st->pend.kind = RT_FS_OP_FILE;
                st->pend.job = q.job;
                if (rt_fs_advance(ctx, st, 0) == RT_FS_ADVANCE_ISSUED) {
                    if (!q.job) rt_fs_report(ctx, q.entry_index, &q.ipc, 0, 1);
                    return;
                }
                st->pend.in_use = 0;
                st->pend.job = 0;
            }
            r = st->req.result;
        }
        if (q.job) {
            st->job.last = r;
            if (rt_fs_job_run(ctx, st) == RT_FS_JOB_ENDED) {
                rt_fs_job_end(ctx, st);
                rt_fs_deliver(ctx, st, st->job.callback, st->job.user_data, st->job.result);
            }
            continue;
        }
        rt_fs_report(ctx, q.entry_index, &q.ipc, r, 0);
        rt_fs_deliver(ctx, st, q.ipc.callback, q.ipc.user_data, r);
    }
    rt_cardlog_flush(ctx, st, 0);
}

/* Waits for the engine on the game's thread, each turn sleeping in a
 * null SD round trip (rt_fs_wait_tick) so the holder can run, bounded.
 * 1 when it came free. */
static int rt_fs_wait(struct rt_context* ctx, struct rt_fs_state* st) {
    const uint32_t start = rt_fs_ticks();
    const volatile uint32_t* busy = &st->fs.busy;         /* changed by the IPC interrupt: */
    const volatile uint32_t* queued = &st->queue_count;   /* re-read every turn */
    /* A synchronous IOS request issued from the IPC interrupt can wait
     * for the very completion that needs this interrupt.  Refuse before
     * trying the GETSTATUS sleep in that context. */
    if (!rt_fs_in_thread()) {
        st->wait_timeouts++;
        return 0;
    }
    st->waits++;
    while (*busy || *queued != 0) {
        rt_fs_wait_tick(ctx, st);
        if (rt_fs_ticks() - start > RT_FS_WAIT_TICKS) {
            st->wait_timeouts++;
            return 0;
        }
    }
    return 1;
}

static int rt_dlc_content_path(const struct rtdlc_state* d, const struct rtdlc_title* t, uint32_t index,
                               char* out);

/* Admits one of the runtime's own requests. A DLC content open (`title`
 * not 0) writes its path into the shared d->path right before each try,
 * with interrupts off: another of the game's threads may have opened a
 * content while this one waited, and the engine copies the path when it
 * admits the request, so it must still be this request's then. */
static int rt_fs_admit_internal(struct rt_fs_state* st, const struct rtfs_ipc* ipc, const struct rtdlc_title* title,
                                uint32_t index) {
    uint32_t msr;
    int admit;
    if (title == 0) return rt_fs_admit(st, 0, ipc, 0, 0);
    msr = rt_interrupts_off();
    admit = rt_dlc_content_path(&st->dlc, title, index, st->dlc.path) ? rt_fs_admit(st, 0, ipc, 0, 0) : -1;
    rt_interrupts_restore(msr);
    return admit;
}

/* Runs one of the runtime's own requests on the engine, on the game's
 * thread: waits for the engine, performs the transfers inline. */
static int32_t rt_fs_run_internal_ex(struct rt_context* ctx, struct rt_fs_state* st, const struct rtfs_ipc* ipc,
                                     const struct rtdlc_title* title, uint32_t index) {
    int admit;
    if (st->dead) return RTFAT_EIO;
    /* The runtime's own requests (the DLC's content opens) read the card
     * through the "file" device paths: the loader refuses a pack whose
     * "file" device is off, so it is on whenever a pack is loaded. */
    admit = rt_fs_admit_internal(st, ipc, title, index);
    while (admit != RT_FS_ADMIT_BEGUN) {
        if (admit < 0) return RTFAT_EINVAL;
        if (!rt_fs_wait(ctx, st)) return RTFAT_EIO;
        admit = rt_fs_admit_internal(st, ipc, title, index);
    }
    if (st->req.classification == RTFS_PASS_THROUGH) return RTFAT_EINVAL;
    if (st->req.classification == RTFS_NEEDS_IO) rt_fs_advance(ctx, st, 1);
    {
        /* Async arrivals queued meanwhile (from the game's IPC callbacks)
         * start now: only a completion drains the queue otherwise. */
        const int32_t r = st->req.result;
        rt_fs_start_queued(ctx, st);
        return r;
    }
}

static int32_t rt_fs_run_internal(struct rt_context* ctx, struct rt_fs_state* st, const struct rtfs_ipc* ipc) {
    return rt_fs_run_internal_ex(ctx, st, ipc, 0, 0);
}

/* Whether the game's synchronous functions an import or a clone needs
 * are known. */
static int rt_fs_has_sync_originals(const struct rt_fs_state* st) {
    return st->open_sync != 0 && st->close_sync != 0 && st->read_sync != 0 && st->ioctl_sync != 0;
}

/* The importer owns two hidden, flat-directory names.  The staged file
 * receives every NAND byte before the visible destination is touched;
 * a pre-existing destination is moved to the hidden backup only for the
 * short commit window.  The names are short enough for the strict ISFS
 * filename adapter and are cleaned/recovered before each import. */
static int rt_fs_internal_path(const struct rt_fs_state* st, char* out, const char* name) {
    uint32_t i, at = st->fs.prefix_len;
    if (at + 1u >= RTFS_PATH_BYTES) return 0;
    for (i = 0; i < at; ++i) out[i] = st->fs.data_prefix[i];
    out[at++] = '/';
    for (i = 0; name[i] != 0; ++i) {
        if (at + 1u >= RTFS_PATH_BYTES) return 0;
        out[at++] = name[i];
    }
    out[at] = 0;
    return 1;
}

static int32_t rt_fs_card_delete(struct rt_context* ctx, struct rt_fs_state* st, int32_t fs_fd, const char* path,
                                 uint32_t hidden) {
    struct rtfs_ipc ipc;
    rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
    ipc.command = RTFS_CMD_IOCTL;
    ipc.fd = fs_fd;
    ipc.hidden = hidden;
    ipc.args.ioctl.request = RTFS_IOCTL_DELETE;
    ipc.args.ioctl.in = (uint32_t)(uintptr_t)path;
    ipc.args.ioctl.in_len = RTFS_PATH_BYTES;
    return rt_fs_run_internal(ctx, st, &ipc);
}

static int32_t rt_fs_card_create(struct rt_context* ctx, struct rt_fs_state* st, int32_t fs_fd, const char* path,
                                 uint32_t hidden) {
    struct rtfs_ipc ipc;
    uint32_t i;
    rt_zero_bytes((uint8_t*)&st->attr, sizeof(st->attr));
    for (i = 0; i < RTFS_PATH_BYTES - 1u && path[i] != 0; ++i) st->attr.filepath[i] = path[i];
    st->attr.ownerperm = 3;
    st->attr.groupperm = 3;
    st->attr.otherperm = 3;
    rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
    ipc.command = RTFS_CMD_IOCTL;
    ipc.fd = fs_fd;
    ipc.hidden = hidden;
    ipc.args.ioctl.request = RTFS_IOCTL_CREATEFILE;
    ipc.args.ioctl.in = (uint32_t)(uintptr_t)&st->attr;
    ipc.args.ioctl.in_len = sizeof(st->attr);
    return rt_fs_run_internal(ctx, st, &ipc);
}

static int32_t rt_fs_card_open(struct rt_context* ctx, struct rt_fs_state* st, const char* path, uint32_t mode,
                               uint32_t hidden) {
    struct rtfs_ipc ipc;
    rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
    ipc.command = RTFS_CMD_OPEN;
    ipc.hidden = hidden;
    ipc.args.open.path = (uint32_t)(uintptr_t)path;
    ipc.args.open.mode = mode;
    return rt_fs_run_internal(ctx, st, &ipc);
}

/* `paths` is two adjacent RTFS_PATH_BYTES strings, source then destination. */
static int32_t rt_fs_card_rename(struct rt_context* ctx, struct rt_fs_state* st, int32_t fs_fd, char* paths,
                                 uint32_t hidden) {
    struct rtfs_ipc ipc;
    rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
    ipc.command = RTFS_CMD_IOCTL;
    ipc.fd = fs_fd;
    ipc.hidden = hidden;
    ipc.args.ioctl.request = RTFS_IOCTL_RENAME;
    ipc.args.ioctl.in = (uint32_t)(uintptr_t)paths;
    ipc.args.ioctl.in_len = 2u * RTFS_PATH_BYTES;
    return rt_fs_run_internal(ctx, st, &ipc);
}

/* The import's hidden names, spelled out: string literals would land in
 * .rodata and break the blob's position independence. */
static void rt_stage_name(char* out) {
    out[0] = '.'; out[1] = 'r'; out[2] = 'w'; out[3] = 's'; out[4] = 't';
    out[5] = 'a'; out[6] = 'g'; out[7] = 'e'; out[8] = '.'; out[9] = 't';
    out[10] = 'm'; out[11] = 'p'; out[12] = 0;
}
static void rt_backup_name(char* out) {
    out[0] = '.'; out[1] = 'r'; out[2] = 'w'; out[3] = 'b'; out[4] = 'a';
    out[5] = 'c'; out[6] = 'k'; out[7] = '.'; out[8] = 't'; out[9] = 'm';
    out[10] = 'p'; out[11] = 0;
}

/* Copies a NAND file through a hidden stage.  Its old card destination
 * is not moved until every byte and both close calls completed.  During
 * commit it is held under a hidden backup name, so a failed stage rename
 * can restore it.  An interrupted backup is recovered before the next
 * import: when the visible destination exists it wins; otherwise the
 * backup is restored. */
static int32_t rt_fs_copy_in(struct rt_context* ctx, struct rt_fs_state* st, int32_t fs_fd, const char* src,
                             const char* dst, int move) {
    struct rtfs_ipc ipc;
    /* State-resident, not stack: the engine addresses path buffers through
     * 32-bit fields, and the host stack is not 32-bit addressable. */
    char* stage = st->copy_stage;
    char* backup = st->copy_backup;
    char* paths = st->copy_paths;
    char stage_name[13], backup_name[12];
    int32_t src_fd, fake_fd = -1, r, close_r, old_fd;
    uint32_t size = 0, done, i, have_backup = 0;
    rt_stage_name(stage_name);
    rt_backup_name(backup_name);
    if (!rt_fs_internal_path(st, stage, stage_name) || !rt_fs_internal_path(st, backup, backup_name)) {
        return RTFAT_EINVAL;
    }
    src_fd = rt_fs_open_sync(st, (uint32_t)(uintptr_t)src, 1);
    if (src_fd < 0) return src_fd;
    rt_flush_range((uintptr_t)st->stats, sizeof(st->stats));
    r = rt_fs_ioctl_sync(st, src_fd, RTFS_IOCTL_GETFILESTATS, 0, 0, (uint32_t)(uintptr_t)st->stats, 8);
    if (r >= 0) {
        size = st->stats[0];
        /* A stale stage was never committed. It is always disposable. */
        r = rt_fs_card_delete(ctx, st, fs_fd, stage, 1);
        if (r == RTFAT_ENOENT) r = RTFAT_OK;
    }
    if (r >= 0) {
        /* Recover an interrupted commit's backup deterministically. */
        old_fd = rt_fs_card_open(ctx, st, dst, 1, 0);
        if (old_fd >= 0) {
            rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc)); ipc.command = RTFS_CMD_CLOSE; ipc.fd = old_fd;
            r = rt_fs_run_internal(ctx, st, &ipc);
            if (r >= 0) {
                r = rt_fs_card_delete(ctx, st, fs_fd, backup, 1);
                if (r == RTFAT_ENOENT) r = RTFAT_OK;
            }
        } else if (old_fd == RTFAT_ENOENT) {
            for (i = 0; i < RTFS_PATH_BYTES; ++i) { paths[i] = backup[i]; paths[RTFS_PATH_BYTES + i] = dst[i]; }
            r = rt_fs_card_rename(ctx, st, fs_fd, paths, 2);
            if (r == RTFAT_ENOENT) r = RTFAT_OK;
        } else r = old_fd;
    }
    if (r >= 0) r = rt_fs_card_create(ctx, st, fs_fd, stage, 1);
    if (r >= 0) r = fake_fd = rt_fs_card_open(ctx, st, stage, 2, 1);
    /* The bytes, a piece at a time: NAND into the import buffer (flushed
     * first, so no stale line of the previous piece shadows the DMA),
     * the buffer into the card. */
    for (done = 0; r >= 0 && done < size;) {
        uint32_t n = size - done;
        if (n > RT_FS_IMPORT_BYTES) n = RT_FS_IMPORT_BYTES;
        rt_flush_range((uintptr_t)st->import, n);
        r = rt_fs_read_sync(st, src_fd, (uint32_t)(uintptr_t)st->import, n);
        if (r >= 0 && r != (int32_t)n) r = RTFAT_EIO;
        if (r < 0) break;
        rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
        ipc.command = RTFS_CMD_WRITE;
        ipc.fd = fake_fd;
        ipc.args.readwrite.data = (uint32_t)(uintptr_t)st->import;
        ipc.args.readwrite.length = n;
        r = rt_fs_run_internal(ctx, st, &ipc);
        if (r >= 0 && r != (int32_t)n) r = RTFAT_ENOSPC;
        done += n;
    }
    if (fake_fd >= 0) {
        rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
        ipc.command = RTFS_CMD_CLOSE;
        ipc.fd = fake_fd;
        close_r = rt_fs_run_internal(ctx, st, &ipc);
        if (r >= 0 && close_r < 0) r = close_r;
    }
    close_r = rt_fs_close_sync(st, src_fd);
    if (r >= 0 && close_r < 0) r = close_r;
    if (r < 0) {
        /* The old destination has not moved. The stage is hidden and is
         * removed when its close succeeded, otherwise recovered next run. */
        if (fake_fd >= 0 && close_r >= 0) rt_fs_card_delete(ctx, st, fs_fd, stage, 1);
        return r;
    }
    /* Commit: keep a recoverable old destination until the staged one is
     * visible. `hidden=1` hides the backup; `hidden=2` clears the hidden
     * bit when the stage becomes the game file. */
    old_fd = rt_fs_card_open(ctx, st, dst, 1, 0);
    if (old_fd >= 0) {
        rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc)); ipc.command = RTFS_CMD_CLOSE; ipc.fd = old_fd;
        r = rt_fs_run_internal(ctx, st, &ipc);
        if (r < 0) return r;
        for (i = 0; i < RTFS_PATH_BYTES; ++i) { paths[i] = dst[i]; paths[RTFS_PATH_BYTES + i] = backup[i]; }
        r = rt_fs_card_rename(ctx, st, fs_fd, paths, 1);
        if (r < 0) return r;
        have_backup = 1;
    } else if (old_fd != RTFAT_ENOENT) return old_fd;
    for (i = 0; i < RTFS_PATH_BYTES; ++i) { paths[i] = stage[i]; paths[RTFS_PATH_BYTES + i] = dst[i]; }
    r = rt_fs_card_rename(ctx, st, fs_fd, paths, 2);
    if (r < 0) {
        if (have_backup) {
            for (i = 0; i < RTFS_PATH_BYTES; ++i) { paths[i] = backup[i]; paths[RTFS_PATH_BYTES + i] = dst[i]; }
            rt_fs_card_rename(ctx, st, fs_fd, paths, 2);
        }
        return r;
    }
    if (have_backup) {
        r = rt_fs_card_delete(ctx, st, fs_fd, backup, 1);
        if (r < 0) return r; /* source remains until old backup cleanup is known */
    }
    if (!move) return RTFAT_OK;
    /* It is a rename, not a best-effort copy: a failed NAND delete is
     * reported while both the source and the new card destination remain. */
    return rt_fs_ioctl_sync(st, fs_fd, RTFS_IOCTL_DELETE, (uint32_t)(uintptr_t)src, RTFS_PATH_BYTES, 0, 0);
}

/* The synchronous import, the asynchronous import job and the clone share
 * one set of scratch (st->stats, st->attr, st->path) and the temp names
 * .rwstage.tmp/.rwback.tmp. A game thread and an IPC callback can both
 * start one, so the scratch is claimed with interrupts off, and a second
 * copy is refused rather than run over the first: a GETFILESTATS answer
 * overwritten mid-import committed a truncated save (BUG-08). */
static int rt_fs_claim_copy(struct rt_fs_state* st) {
    const uint32_t msr = rt_interrupts_off();
    const int claimed = st->copy_busy == 0;
    if (claimed) st->copy_busy = 1;
    rt_interrupts_restore(msr);
    return claimed;
}

static void rt_fs_release_copy(struct rt_fs_state* st) { st->copy_busy = 0; }

/* A rename from outside the redirected directory into it (rt_hook.h):
 * the NAND file `src` becomes the card file `dst`, then leaves NAND.
 * `fs_fd` is the game's /dev/fs fd the rename came on. */
static int32_t rt_fs_import(struct rt_context* ctx, struct rt_fs_state* st, int32_t fs_fd, const char* src,
                            const char* dst) {
    int32_t r;
    if (!rt_fs_has_sync_originals(st) || !rt_fs_claim_copy(st)) {
        st->import_refused++;
        return RTFAT_EACCESS;
    }
    st->imports++;
    r = rt_fs_copy_in(ctx, st, fs_fd, src, dst, 1);
    rt_fs_release_copy(st);
    if (r < 0) st->import_failures++;
    return r;
}

/* ---- the asynchronous import job (rt_hook.h) ---- */

static int rt_fs_has_async_originals(const struct rt_context* ctx, const struct rt_fs_state* st) {
    return st->open_async != 0 && st->close_async != 0 && st->read_async != 0 && ctx->di_read_entry != 0;
}

/* Submits one of the job's engine requests: ENDED with job.last set when
 * it completed at once, WAIT when its first transfer is in flight or it
 * queued behind the game's requests (a completion resumes the job). */
static int rt_fs_job_engine(struct rt_context* ctx, struct rt_fs_state* st, const struct rtfs_ipc* ipc) {
    struct rt_fs_job* j = &st->job;
    int admit;
    if (st->dead) {
        j->last = RTFAT_EIO;
        return RT_FS_JOB_ENDED;
    }
    admit = rt_fs_admit(st, 0, ipc, 1, 1);
    if (admit == RT_FS_ADMIT_QUEUED) {
        st->queued++;
        return RT_FS_JOB_WAIT;
    }
    if (admit == RT_FS_ADMIT_FULL) {
        j->last = RTFAT_EIO;
        return RT_FS_JOB_ENDED;
    }
    if (st->req.classification == RTFS_PASS_THROUGH) {
        j->last = RTFAT_EINVAL;
        return RT_FS_JOB_ENDED;
    }
    if (st->req.classification == RTFS_NEEDS_IO) {
        st->pend.in_use = 1;
        st->pend.kind = RT_FS_OP_FILE;
        st->pend.job = 1;
        if (rt_fs_advance(ctx, st, 0) == RT_FS_ADVANCE_ISSUED) return RT_FS_JOB_WAIT;
        st->pend.in_use = 0;
        st->pend.job = 0;
    }
    j->last = st->req.result;
    return RT_FS_JOB_ENDED;
}

/* The job's NAND request just issued: WAIT when in flight, else its
 * refusal is the answer the job goes on with. */
static int rt_fs_job_issued(struct rt_fs_job* j, int32_t r) {
    if (r >= 0) return RT_FS_JOB_WAIT;
    j->tag.in_use = 0;
    j->last = r;
    return RT_FS_JOB_ENDED;
}

static void rt_fs_job_fail(struct rt_fs_job* j, int32_t r) {
    j->result = r;
    j->phase = RT_FS_JOB_CLEANUP;
}

/* Runs the job from its stage with job.last, until a request is in
 * flight (WAIT) or the job is over (ENDED: job.result). Each stage sets
 * the next before issuing, so a completion resumes at the right place;
 * a request that completes at once loops on here. */
static int rt_fs_job_run(struct rt_context* ctx, struct rt_fs_state* st) {
    struct rt_fs_job* j = &st->job;
    struct rtfs_ipc ipc;
    for (;;) {
        int32_t r, fd;
        uint32_t i;
        rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
        switch (j->phase) {
            case RT_FS_JOB_OPENED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->src_fd = j->last;
                rt_flush_range((uintptr_t)st->stats, sizeof(st->stats));
                j->phase = RT_FS_JOB_STATTED;
                j->tag.in_use = 1;
                r = rt_fs_ioctl_async(ctx, st, j->src_fd, RTFS_IOCTL_GETFILESTATS, 0, 0, (uint32_t)(uintptr_t)st->stats, 8,
                                      &j->tag);
                if (rt_fs_job_issued(j, r) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_STATTED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->size = st->stats[0];
                j->done = 0;
                /* A previous interrupted stage is disposable.  A stale
                 * backup is recovered in the following states. */
                ipc.command = RTFS_CMD_IOCTL;
                ipc.fd = j->fs_fd;
                ipc.hidden = 1;
                ipc.args.ioctl.request = RTFS_IOCTL_DELETE;
                ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->stage;
                ipc.args.ioctl.in_len = RTFS_PATH_BYTES;
                j->phase = RT_FS_JOB_STAGE_CLEANED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_STAGE_CLEANED:
                if (j->last < 0 && j->last != RTFAT_ENOENT) { rt_fs_job_fail(j, j->last); break; }
                ipc.command = RTFS_CMD_OPEN;
                ipc.args.open.path = (uint32_t)(uintptr_t)j->dst;
                ipc.args.open.mode = 1;
                j->phase = RT_FS_JOB_RECOVER_DST_OPENED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_RECOVER_DST_OPENED:
                if (j->last >= 0) {
                    j->fake_fd = j->last;
                    ipc.command = RTFS_CMD_CLOSE;
                    ipc.fd = j->fake_fd;
                    j->phase = RT_FS_JOB_RECOVER_DST_CLOSED;
                    if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                    break;
                }
                if (j->last != RTFAT_ENOENT) { rt_fs_job_fail(j, j->last); break; }
                for (i = 0; i < RTFS_PATH_BYTES; ++i) {
                    j->paths[i] = j->backup[i]; j->paths[RTFS_PATH_BYTES + i] = j->dst[i];
                }
                ipc.command = RTFS_CMD_IOCTL;
                ipc.fd = j->fs_fd;
                ipc.hidden = 2;
                ipc.args.ioctl.request = RTFS_IOCTL_RENAME;
                ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->paths;
                ipc.args.ioctl.in_len = 2u * RTFS_PATH_BYTES;
                j->phase = RT_FS_JOB_RECOVER_BACKUP_DONE;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_RECOVER_DST_CLOSED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->fake_fd = -1;
                ipc.command = RTFS_CMD_IOCTL;
                ipc.fd = j->fs_fd;
                ipc.hidden = 1;
                ipc.args.ioctl.request = RTFS_IOCTL_DELETE;
                ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->backup;
                ipc.args.ioctl.in_len = RTFS_PATH_BYTES;
                j->phase = RT_FS_JOB_RECOVER_BACKUP_DONE;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_RECOVER_BACKUP_DONE:
                if (j->last < 0 && j->last != RTFAT_ENOENT) { rt_fs_job_fail(j, j->last); break; }
                rt_zero_bytes((uint8_t*)&st->attr, sizeof(st->attr));
                for (i = 0; i < RTFS_PATH_BYTES - 1 && j->stage[i] != 0; ++i) st->attr.filepath[i] = j->stage[i];
                st->attr.ownerperm = 3;
                st->attr.groupperm = 3;
                st->attr.otherperm = 3;
                ipc.command = RTFS_CMD_IOCTL;
                ipc.fd = j->fs_fd;
                ipc.hidden = 1;
                ipc.args.ioctl.request = RTFS_IOCTL_CREATEFILE;
                ipc.args.ioctl.in = (uint32_t)(uintptr_t)&st->attr;
                ipc.args.ioctl.in_len = sizeof(st->attr);
                j->phase = RT_FS_JOB_STAGE_CREATED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_STAGE_CREATED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->stage_created = 1;
                ipc.command = RTFS_CMD_OPEN;
                ipc.hidden = 1;
                ipc.args.open.path = (uint32_t)(uintptr_t)j->stage;
                ipc.args.open.mode = 2;
                j->phase = RT_FS_JOB_STAGE_OPENED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_STAGE_OPENED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->fake_fd = j->last;
                j->phase = RT_FS_JOB_CHUNK;
                break;
            case RT_FS_JOB_CHUNK:
                if (j->done < j->size) {
                    /* A piece off NAND into the import buffer (flushed first,
                     * so no stale line shadows the DMA). */
                    uint32_t n = j->size - j->done;
                    if (n > RT_FS_IMPORT_BYTES) n = RT_FS_IMPORT_BYTES;
                    j->chunk = n;
                    rt_flush_range((uintptr_t)st->import, n);
                    j->phase = RT_FS_JOB_READ_DONE;
                    j->tag.in_use = 1;
                    r = rt_fs_read_async(st, j->src_fd, (uint32_t)(uintptr_t)st->import, n, &j->tag);
                    if (rt_fs_job_issued(j, r) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                    break;
                }
                fd = j->fake_fd;
                j->fake_fd = -1;
                ipc.command = RTFS_CMD_CLOSE;
                ipc.fd = fd;
                j->phase = RT_FS_JOB_STAGE_CLOSED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_READ_DONE:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                if (j->last != (int32_t)j->chunk) { rt_fs_job_fail(j, RTFAT_EIO); break; }
                ipc.command = RTFS_CMD_WRITE;
                ipc.fd = j->fake_fd;
                ipc.args.readwrite.data = (uint32_t)(uintptr_t)st->import;
                ipc.args.readwrite.length = j->chunk;
                j->phase = RT_FS_JOB_WRITTEN;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_WRITTEN:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                if (j->last != (int32_t)j->chunk) { rt_fs_job_fail(j, RTFAT_ENOSPC); break; }
                j->done += j->chunk;
                j->phase = RT_FS_JOB_CHUNK;
                break;
            case RT_FS_JOB_STAGE_CLOSED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->fake_fd = -1;
                fd = j->src_fd;
                j->phase = RT_FS_JOB_SRC_CLOSED;
                j->tag.in_use = 1;
                r = rt_fs_close_async(st, fd, &j->tag);
                if (rt_fs_job_issued(j, r) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_SRC_CLOSED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->src_fd = -1;
                ipc.command = RTFS_CMD_OPEN;
                ipc.args.open.path = (uint32_t)(uintptr_t)j->dst;
                ipc.args.open.mode = 1;
                j->phase = RT_FS_JOB_COMMIT_DST_OPENED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_COMMIT_DST_OPENED:
                if (j->last >= 0) {
                    j->fake_fd = j->last;
                    ipc.command = RTFS_CMD_CLOSE;
                    ipc.fd = j->fake_fd;
                    j->phase = RT_FS_JOB_COMMIT_DST_CLOSED;
                    if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                    break;
                }
                if (j->last != RTFAT_ENOENT) { rt_fs_job_fail(j, j->last); break; }
                for (i = 0; i < RTFS_PATH_BYTES; ++i) {
                    j->paths[i] = j->stage[i]; j->paths[RTFS_PATH_BYTES + i] = j->dst[i];
                }
                ipc.command = RTFS_CMD_IOCTL; ipc.fd = j->fs_fd; ipc.hidden = 2;
                ipc.args.ioctl.request = RTFS_IOCTL_RENAME;
                ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->paths; ipc.args.ioctl.in_len = 2u * RTFS_PATH_BYTES;
                j->phase = RT_FS_JOB_STAGE_MOVED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_COMMIT_DST_CLOSED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->fake_fd = -1;
                for (i = 0; i < RTFS_PATH_BYTES; ++i) {
                    j->paths[i] = j->dst[i]; j->paths[RTFS_PATH_BYTES + i] = j->backup[i];
                }
                ipc.command = RTFS_CMD_IOCTL; ipc.fd = j->fs_fd; ipc.hidden = 1;
                ipc.args.ioctl.request = RTFS_IOCTL_RENAME;
                ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->paths; ipc.args.ioctl.in_len = 2u * RTFS_PATH_BYTES;
                j->phase = RT_FS_JOB_BACKUP_MOVED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_BACKUP_MOVED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->backup_moved = 1;
                for (i = 0; i < RTFS_PATH_BYTES; ++i) {
                    j->paths[i] = j->stage[i]; j->paths[RTFS_PATH_BYTES + i] = j->dst[i];
                }
                ipc.command = RTFS_CMD_IOCTL; ipc.fd = j->fs_fd; ipc.hidden = 2;
                ipc.args.ioctl.request = RTFS_IOCTL_RENAME;
                ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->paths; ipc.args.ioctl.in_len = 2u * RTFS_PATH_BYTES;
                j->phase = RT_FS_JOB_STAGE_MOVED;
                if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_STAGE_MOVED:
                if (j->last < 0) { rt_fs_job_fail(j, j->last); break; }
                j->stage_created = 0;
                if (j->backup_moved) {
                    ipc.command = RTFS_CMD_IOCTL; ipc.fd = j->fs_fd; ipc.hidden = 1;
                    ipc.args.ioctl.request = RTFS_IOCTL_DELETE;
                    ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->backup; ipc.args.ioctl.in_len = RTFS_PATH_BYTES;
                    j->phase = RT_FS_JOB_BACKUP_REMOVED;
                    if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                    break;
                }
                rt_flush_range((uintptr_t)j->src, sizeof(j->src));
                j->phase = RT_FS_JOB_SRC_DELETED; j->tag.in_use = 1;
                r = rt_fs_ioctl_async(ctx, st, j->fs_fd, RTFS_IOCTL_DELETE, (uint32_t)(uintptr_t)j->src, RTFS_PATH_BYTES,
                                      0, 0, &j->tag);
                if (rt_fs_job_issued(j, r) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_BACKUP_REMOVED:
                if (j->last < 0) { j->result = j->last; j->phase = RT_FS_JOB_DONE; break; }
                j->backup_moved = 0;
                rt_flush_range((uintptr_t)j->src, sizeof(j->src));
                j->phase = RT_FS_JOB_SRC_DELETED; j->tag.in_use = 1;
                r = rt_fs_ioctl_async(ctx, st, j->fs_fd, RTFS_IOCTL_DELETE, (uint32_t)(uintptr_t)j->src, RTFS_PATH_BYTES,
                                      0, 0, &j->tag);
                if (rt_fs_job_issued(j, r) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                break;
            case RT_FS_JOB_SRC_DELETED:
                j->result = j->last < 0 ? j->last : RTFAT_OK;
                j->phase = RT_FS_JOB_DONE;
                break;
            case RT_FS_JOB_CLEANUP:
                /* The visible destination is untouched until commit. */
                if (j->fake_fd >= 0) {
                    fd = j->fake_fd;
                    j->fake_fd = -1;
                    ipc.command = RTFS_CMD_CLOSE;
                    ipc.fd = fd;
                    if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                    break;
                }
                if (j->stage_created) {
                    j->stage_created = 0;
                    ipc.command = RTFS_CMD_IOCTL;
                    ipc.fd = j->fs_fd;
                    ipc.hidden = 1;
                    ipc.args.ioctl.request = RTFS_IOCTL_DELETE;
                    ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->stage;
                    ipc.args.ioctl.in_len = RTFS_PATH_BYTES;
                    if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                    break;
                }
                if (j->src_fd >= 0) {
                    fd = j->src_fd;
                    j->src_fd = -1;
                    j->tag.in_use = 1;
                    r = rt_fs_close_async(st, fd, &j->tag);
                    if (rt_fs_job_issued(j, r) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                    break;
                }
                if (j->backup_moved) {
                    j->backup_moved = 0;
                    for (i = 0; i < RTFS_PATH_BYTES; ++i) {
                        j->paths[i] = j->backup[i]; j->paths[RTFS_PATH_BYTES + i] = j->dst[i];
                    }
                    ipc.command = RTFS_CMD_IOCTL; ipc.fd = j->fs_fd; ipc.hidden = 2;
                    ipc.args.ioctl.request = RTFS_IOCTL_RENAME;
                    ipc.args.ioctl.in = (uint32_t)(uintptr_t)j->paths; ipc.args.ioctl.in_len = 2u * RTFS_PATH_BYTES;
                    if (rt_fs_job_engine(ctx, st, &ipc) == RT_FS_JOB_WAIT) return RT_FS_JOB_WAIT;
                    break;
                }
                j->phase = RT_FS_JOB_DONE;
                break;
            default:
                return RT_FS_JOB_ENDED;
        }
    }
}

/* The job is over: counted, its C line printed. The caller hands the
 * result to the game's callback (a tail call from a completion, or a
 * null round trip). */
static void rt_fs_job_end(struct rt_context* ctx, struct rt_fs_state* st) {
    struct rt_fs_job* j = &st->job;
    j->active = 0;
    rt_fs_release_copy(st);
    j->phase = RT_FS_JOB_IDLE;
    if (j->result < 0) st->import_failures++;
    rt_fs_report_done(ctx, j->result);
}

/* Resumes the job with a completion's result. When it ends, the game's
 * callback pair and the rename's result go out through the completion's
 * tail call. */
static void rt_fs_job_resume(struct rt_context* ctx, struct rt_fs_state* st, int32_t last, int32_t* result,
                             uintptr_t* callback, uintptr_t* user_data) {
    struct rt_fs_job* j = &st->job;
    j->last = last;
    if (rt_fs_job_run(ctx, st) != RT_FS_JOB_ENDED) return;
    rt_fs_job_end(ctx, st);
    *result = j->result;
    *callback = (uintptr_t)j->callback;
    *user_data = (uintptr_t)j->user_data;
}

/* Starts the asynchronous import of the rename `ipc` (src -> dst) on the
 * game's /dev/fs fd it came on. 0 when it cannot (a job is running, or
 * the async originals are unknown: the caller falls back), 1 when it is
 * in flight (the game's callback follows from a completion), 2 when it
 * ended at once (job.result, ended: the caller delivers). */
static int rt_fs_job_start(struct rt_context* ctx, struct rt_fs_state* st, uint32_t entry_index,
                           const struct rtfs_ipc* ipc, const char* src, const char* dst) {
    struct rt_fs_job* j = &st->job;
    uint32_t i;
    int32_t r;
    if (!rt_fs_has_async_originals(ctx, st)) return 0;
    /* The scratch is free only while no job is active either (copy_busy is
     * held from here to rt_fs_job_end). */
    if (!rt_fs_claim_copy(st)) return 0;
    rt_zero_bytes((uint8_t*)j, sizeof(*j));
    j->active = 1;
    j->tag.kind = RT_FS_OP_JOB;
    j->fs_fd = ipc->fd;
    j->src_fd = -1;
    j->fake_fd = -1;
    j->callback = ipc->callback;
    j->user_data = ipc->user_data;
    j->entry_index = entry_index;
    j->ipc = *ipc;
    for (i = 0; i < RTFS_PATH_BYTES - 1 && src[i] != 0; ++i) j->src[i] = src[i];
    for (i = 0; i < RTFS_PATH_BYTES - 1 && dst[i] != 0; ++i) j->dst[i] = dst[i];
    {
        char stage_name[13], backup_name[12];
        rt_stage_name(stage_name);
        rt_backup_name(backup_name);
        if (!rt_fs_internal_path(st, j->stage, stage_name) ||
            !rt_fs_internal_path(st, j->backup, backup_name)) {
            j->active = 0;
            rt_fs_release_copy(st);
            return 0;
        }
    }
    st->imports++;
    st->import_jobs++;
    rt_flush_range((uintptr_t)j->src, sizeof(j->src));
    j->phase = RT_FS_JOB_OPENED;
    j->tag.in_use = 1;
    r = rt_fs_open_async(st, j->src, 1, &j->tag);
    if (rt_fs_job_issued(j, r) == RT_FS_JOB_WAIT) return 1;
    if (rt_fs_job_run(ctx, st) == RT_FS_JOB_WAIT) return 1;
    rt_fs_job_end(ctx, st);
    return 2;
}

/* "K:<path>:<result>\n" over the Gecko for each file a clone copies. */
static void rt_fs_report_clone(struct rt_context* ctx, const char* path, int32_t result) {
    uint32_t i, msr;
    if (!(ctx->flags & RT_FLAG_GECKO)) return;
    msr = rt_interrupts_off();
    rt_gecko_putc(ctx, 'K');
    rt_gecko_putc(ctx, ':');
    for (i = 0; i < RTFS_PATH_BYTES && path[i] != 0; ++i) rt_gecko_putc(ctx, (uint32_t)(uint8_t)path[i]);
    rt_gecko_putc(ctx, ':');
    rt_gecko_hex(ctx, (uint32_t)result);
    rt_gecko_putc(ctx, '\n');
    rt_interrupts_restore(msr);
}

/* The clone ran to its end: the loader's marker (rt_hook.h) goes so the
 * next launch does not repeat it. An internal delete of a hidden entry;
 * `fs_fd` is the fd the engine classifies as /dev/fs. */
static void rt_fs_clone_unmark(struct rt_context* ctx, struct rt_fs_state* st, int32_t fs_fd) {
    struct rtfs_ipc ipc;
    char* p = st->path;
    uint32_t at = st->fs.prefix_len, k;
    int32_t r;
    if (at + 13 > RTFS_PATH_BYTES) return;
    rt_zero_bytes((uint8_t*)p, RTFS_PATH_BYTES);
    for (k = 0; k < at; ++k) p[k] = st->fs.data_prefix[k];
    p[at + 0] = '/'; p[at + 1] = 'r'; p[at + 2] = 'i'; p[at + 3] = 'f'; p[at + 4] = 't'; p[at + 5] = 'w';
    p[at + 6] = 'i'; p[at + 7] = 'i'; p[at + 8] = '.'; p[at + 9] = 'c'; p[at + 10] = 'l'; p[at + 11] = 'n';
    rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
    ipc.command = RTFS_CMD_IOCTL;
    ipc.fd = fs_fd;
    ipc.hidden = 1;
    ipc.args.ioctl.request = RTFS_IOCTL_DELETE;
    ipc.args.ioctl.in = (uint32_t)(uintptr_t)p;
    ipc.args.ioctl.in_len = RTFS_PATH_BYTES;
    r = rt_fs_run_internal(ctx, st, &ipc);
    if (r >= 0) st->clone_marker++;
    rt_fs_report_clone(ctx, p, r);
}

/* <savegame clone> (rt_hook.h): the NAND data directory copied into the
 * folder, once, on the game's thread. Its own /dev/fs fd, opened and
 * closed here; the listing through the game's synchronous IOS_Ioctlv
 * (ReadDir: the path and a count in, the names one after another, each
 * NUL-terminated, in a buffer of 13 bytes per name, and the count out);
 * each name copied by rt_fs_copy_in with the same path on both sides
 * (NAND through the original IOS_Open, the card through the engine,
 * which classifies by the game's /dev/fs fd once that is known). */
static void rt_fs_clone_run(struct rt_context* ctx, struct rt_fs_state* st) {
    int32_t fd, engine_fd, r;
    uint32_t count, i, n;
    int listed = 0;
    char* p = st->path;
    if (!rt_fs_has_sync_originals(st) || st->ioctlv_sync == 0) {
        st->clone_failures++;
        return;
    }
    st->clones++;
    rt_zero_bytes((uint8_t*)p, RTFS_PATH_BYTES);
    p[0] = '/'; p[1] = 'd'; p[2] = 'e'; p[3] = 'v'; p[4] = '/'; p[5] = 'f'; p[6] = 's';
    fd = rt_fs_open_sync(st, (uint32_t)(uintptr_t)p, 0);
    if (fd < 0) {
        st->clone_failures++;
        rt_fs_report_clone(ctx, p, fd);
        return;
    }
    engine_fd = st->fs.fs_fd >= 0 ? st->fs.fs_fd : fd;
    /* The listing. A missing directory is an empty save: nothing to copy. */
    rt_zero_bytes((uint8_t*)p, RTFS_PATH_BYTES);
    for (i = 0; i < st->fs.prefix_len && i < RTFS_PATH_BYTES - 1; ++i) p[i] = st->fs.data_prefix[i];
    st->count_in[0] = 0;
    st->count_out[0] = 0;
    rt_flush_range((uintptr_t)st->count_in, sizeof(st->count_in));
    rt_flush_range((uintptr_t)st->count_out, sizeof(st->count_out));
    st->dvec[0].data = (uint32_t)(uintptr_t)p;
    st->dvec[0].len = RTFS_PATH_BYTES;
    st->dvec[1].data = (uint32_t)(uintptr_t)st->count_out;
    st->dvec[1].len = 4;
    rt_flush_range((uintptr_t)st->dvec, sizeof(st->dvec));
    r = rt_fs_ioctlv_sync(st, fd, RTFS_IOCTL_READDIR, 1, 1, st->dvec);
    count = r < 0 ? 0 : st->count_out[0];
    if (r < 0 && r != RTFAT_ENOENT) st->clone_failures++;
    else listed = 1;
    rt_fs_report_clone(ctx, p, r < 0 ? r : (int32_t)count);
    if (count > RT_FS_CLONE_MAX) {
        /* More names than the listing holds: the ones past the cap are
         * not copied, and each is a failure the counters show. */
        st->clone_failures += count - RT_FS_CLONE_MAX;
        count = RT_FS_CLONE_MAX;
    }
    if (count != 0) {
        st->count_in[0] = count;
        rt_flush_range((uintptr_t)st->count_in, sizeof(st->count_in));
        rt_flush_range((uintptr_t)st->count_out, sizeof(st->count_out));
        rt_zero_bytes(st->names, sizeof(st->names));
        rt_flush_range((uintptr_t)st->names, sizeof(st->names));
        st->dvec[1].data = (uint32_t)(uintptr_t)st->count_in;
        st->dvec[1].len = 4;
        st->dvec[2].data = (uint32_t)(uintptr_t)st->names;
        st->dvec[2].len = count * RTFAT_SLOT_BYTES;
        st->dvec[3].data = (uint32_t)(uintptr_t)st->count_out;
        st->dvec[3].len = 4;
        rt_flush_range((uintptr_t)st->dvec, sizeof(st->dvec));
        r = rt_fs_ioctlv_sync(st, fd, RTFS_IOCTL_READDIR, 2, 2, st->dvec);
        if (r < 0) {
            st->clone_failures++;
            listed = 0;
            count = 0;
        } else if (st->count_out[0] < count) {
            count = st->count_out[0];
        }
    }
    for (n = 0, i = 0; n < count && i < count * RTFAT_SLOT_BYTES; ++n) {
        const char* name = (const char*)st->names + i;
        uint32_t at = st->fs.prefix_len;
        uint32_t len = 0;
        while (i + len < count * RTFAT_SLOT_BYTES && name[len] != 0) len++;
        i += len + 1;
        if (len == 0 || len > RTFAT_NAME_MAX || at + 1 + len >= RTFS_PATH_BYTES) continue;
        rt_zero_bytes((uint8_t*)p, RTFS_PATH_BYTES);
        {
            uint32_t k;
            for (k = 0; k < at; ++k) p[k] = st->fs.data_prefix[k];
            p[at++] = '/';
            for (k = 0; k < len; ++k) p[at + k] = name[k];
        }
        r = rt_fs_copy_in(ctx, st, engine_fd, p, p, 0);
        if (r < 0) st->clone_failures++;
        else st->clone_files++;
        rt_fs_report_clone(ctx, p, r);
    }
    if (listed) rt_fs_clone_unmark(ctx, st, engine_fd);
    rt_fs_close_sync(st, fd);
}

/* The clone runs once, on the first game call that finds both the clone
 * pending and the copy scratch free; one that finds an import in progress
 * leaves it pending for a later call. Claimed with interrupts off, so two
 * threads never both run it (BUG-08). */
static void rt_fs_clone(struct rt_context* ctx, struct rt_fs_state* st) {
    const uint32_t msr = rt_interrupts_off();
    const int claimed = st->clone_pending != 0 && st->copy_busy == 0;
    if (claimed) {
        st->clone_pending = 0;
        st->copy_busy = 1;
    }
    rt_interrupts_restore(msr);
    if (!claimed) return;
    rt_fs_clone_run(ctx, st);
    rt_fs_release_copy(st);
}

/* Whether an ISFS rename crosses the directory's boundary: 1 inward
 * (`src` outside, `dst` a file name inside: an import), -1 outward,
 * 0 for anything else (the engine's business, or not ours). */
static int rt_fs_rename_kind(const struct rt_fs_state* st, const struct rtfs_ipc* ipc, const char** src,
                             const char** dst) {
    char name[RTFAT_NAME_MAX + 1];
    int p, q;
    if (ipc->command != RTFS_CMD_IOCTL || ipc->args.ioctl.request != RTFS_IOCTL_RENAME) return 0;
    if (ipc->args.ioctl.in == 0 || ipc->args.ioctl.in_len < 2u * RTFS_PATH_BYTES) return 0;
    if (ipc->fd < 0 || ipc->fd >= (int32_t)RTFS_FD_BASE || (st->fs.fs_fd >= 0 && ipc->fd != st->fs.fs_fd)) return 0;
    *src = (const char*)(uintptr_t)ipc->args.ioctl.in;
    *dst = *src + RTFS_PATH_BYTES;
    p = rtfs_path_type(&st->fs, *src, name);
    q = rtfs_path_type(&st->fs, *dst, name);
    if (p == RTFS_PATH_OUTSIDE && q == RTFS_PATH_FILE) return 1;
    if (p == RTFS_PATH_FILE && q == RTFS_PATH_OUTSIDE) return -1;
    return 0;
}

/* A synchronous SDK call: answered on the caller's thread, transfers
 * performed inline. Returns 0 to replay the original. */
static int rt_on_sync_fs(struct rt_context* ctx, uint32_t entry_index, uintptr_t* args, uint32_t* result) {
    struct rtfs_ipc ipc;
    struct rt_fs_state* st = rt_fs_of(ctx);
    uint32_t classification;
    if (st == 0) return 0;
    if (st->clone_pending) rt_fs_clone(ctx, st); /* the game's first call: on its thread */
    if (!rt_build_fs_ipc(entry_index, args, &ipc)) return 0;
    if (ipc.command == RTFS_CMD_OPEN && rtdlc_is_es_device((const char*)(uintptr_t)ipc.args.open.path)) {
        /* The game opening /dev/es: done for it through the original, so
         * the fd is known from then on. */
        int32_t fd = rt_fs_open_sync(st, ipc.args.open.path, ipc.args.open.mode);
        if (fd >= 0) {
            rtdlc_learn_es_fd(&st->dlc, fd);
            st->es_fd_learned++;
        }
        *result = (uint32_t)fd;
        return 1;
    }
    if (ipc.command == RTFS_CMD_CLOSE && rtdlc_es_fd_known(&st->dlc, ipc.fd)) {
        /* A close of /dev/es: done for it through the original, then the
         * fd is forgotten. */
        int32_t r = rt_fs_close_sync(st, ipc.fd);
        if (r >= 0) rtdlc_forget_es_fd(ctx, st, ipc.fd);
        *result = (uint32_t)r;
        return 1;
    }
    if (ipc.command == RTFS_CMD_IOCTLV && rtdlc_es_fd_known(&st->dlc, ipc.fd)) {
        /* The content requests of the card's titles (rtdlc_ioctlv). */
        uint32_t r = 0;
        if (rtdlc_ioctlv(ctx, st, ipc.args.ioctlv.request, ipc.args.ioctlv.in_count,
                         ipc.args.ioctlv.out_count, ipc.args.ioctlv.vectors, &r)) {
            ctx->fs_hijacked++;
            *result = r;
            return 1;
        }
    }
    if (ipc.command == RTFS_CMD_OPEN && rtfs_is_fs_device((const char*)(uintptr_t)ipc.args.open.path)) {
        /* The game opening /dev/fs: done for it through the original, so
         * the fd is known from then on. */
        int32_t fd;
        if (st->open_sync == 0) return 0;
        fd = rt_fs_open_sync(st, ipc.args.open.path, ipc.args.open.mode);
        if (fd >= 0) {
            rtfs_learn_fs_fd(&st->fs, fd);
            st->fs_fd_learned++;
        }
        *result = (uint32_t)fd;
        return 1;
    }
    if (ipc.command == RTFS_CMD_CLOSE && ipc.fd >= 0 && ipc.fd == st->fs.fs_fd) {
        /* Call the saved original ourselves so a rejected close cannot
         * discard the only real /dev/fs descriptor we know. */
        int32_t r;
        if (st->close_sync == 0) return 0;
        r = rt_fs_close_sync(st, ipc.fd);
        if (r >= 0 && st->fs.fs_fd == ipc.fd) st->fs.fs_fd = -1;
        *result = (uint32_t)r;
        return 1;
    }
    {
        const char* src;
        const char* dst;
        const int kind = rt_fs_rename_kind(st, &ipc, &src, &dst);
        if (kind != 0) {
            int32_t r = RTFAT_EACCESS;
            if (kind > 0) r = rt_fs_import(ctx, st, ipc.fd, src, dst);
            else st->import_refused++;
            rtfs_learn_fs_fd(&st->fs, ipc.fd);
            *result = (uint32_t)r;
            ctx->fs_hijacked++;
            rt_fs_report(ctx, entry_index, &ipc, r, 0);
            return 1;
        }
    }
    rt_fs_probe(st, &ipc, &classification);
    if (classification == RTFS_PASS_THROUGH) return 0;
    if (st->dead) {
        *result = (uint32_t)RTFAT_EIO;
        ctx->fs_hijacked++;
        rt_fs_report(ctx, entry_index, &ipc, RTFAT_EIO, 0);
        return 1;
    }
    while (rt_fs_admit(st, entry_index, &ipc, 0, 0) != RT_FS_ADMIT_BEGUN) {
        if (!rt_fs_wait(ctx, st)) {
            /* The engine never came free: the request ahead is stuck
             * (nothing can be answered from the card meanwhile). */
            *result = (uint32_t)RTFAT_EIO;
            ctx->fs_hijacked++;
            rt_fs_report(ctx, entry_index, &ipc, RTFAT_EIO, 0);
            return 1;
        }
    }
    if (st->req.classification == RTFS_PASS_THROUGH) return 0;
    if (st->req.classification == RTFS_NEEDS_IO) rt_fs_advance(ctx, st, 1);
    *result = (uint32_t)st->req.result;
    ctx->fs_hijacked++;
    rt_fs_report(ctx, entry_index, &ipc, st->req.result, 0);
    rt_fs_start_queued(ctx, st); /* async arrivals queued behind this one */
    return 1;
}

/* An asynchronous SDK call: accepted (0) and answered through the game's
 * callback later, from the IPC interrupt. Returns 0 to replay the
 * original. */
static int rt_on_async_fs(struct rt_context* ctx, uint32_t entry_index, uintptr_t* args, uint32_t* result) {
    struct rtfs_ipc ipc;
    struct rt_fs_state* st = rt_fs_of(ctx);
    uint32_t classification;
    uint32_t i;
    int admit;
    if (st == 0) return 0;
    if (st->clone_pending && rt_fs_in_thread()) rt_fs_clone(ctx, st);
    if (!rt_build_fs_ipc(entry_index, args, &ipc)) return 0;
    if (ipc.command == RTFS_CMD_OPEN && rtfs_is_fs_device((const char*)(uintptr_t)ipc.args.open.path)) {
        /* The game opening /dev/fs: replayed to IOS under observation,
         * our completion in place of the game's callback learns the fd.
         * Claimed with interrupts off like every other slot: hooks run
         * on the game's thread and in its IPC callbacks, and two
         * overlapping opens must never take the same slot (one game's
         * callback would be lost). */
        struct rt_fs_pend* slot = 0;
        const uint32_t msr = rt_interrupts_off();
        for (i = 0; i < RT_FS_SNOOPS && slot == 0; ++i) {
            if (!st->snoop[i].in_use) slot = &st->snoop[i];
        }
        if (slot != 0) {
            slot->in_use = 1;
            slot->kind = RT_FS_OP_SNOOP;
            slot->callback = ipc.callback;
            slot->user_data = ipc.user_data;
            slot->fd = -1;
        }
        rt_interrupts_restore(msr);
        if (slot == 0) return 0; /* every slot taken: replayed unobserved */
        /* Call the saved original explicitly: a direct tail replay gives
         * us no way to release this slot when IOS rejects immediately. */
        if (st->open_async == 0) {
            const uint32_t clear_msr = rt_interrupts_off();
            slot->in_use = 0;
            rt_interrupts_restore(clear_msr);
            return 0;
        }
        {
            const int32_t r = rt_fs_open_async(st, (const char*)(uintptr_t)ipc.args.open.path, ipc.args.open.mode, slot);
            if (r >= 0) {
                *result = 0;
                return 1;
            }
            {
                const uint32_t clear_msr = rt_interrupts_off();
                slot->in_use = 0;
                rt_interrupts_restore(clear_msr);
            }
            *result = (uint32_t)r;
            return 1;
        }
    }
    if (ipc.command == RTFS_CMD_CLOSE && ipc.fd >= 0 && ipc.fd == st->fs.fs_fd) {
        struct rt_fs_pend* slot = 0;
        const uint32_t msr = rt_interrupts_off();
        for (i = 0; i < RT_FS_SNOOPS && slot == 0; ++i) {
            if (!st->snoop[i].in_use) slot = &st->snoop[i];
        }
        if (slot != 0) {
            slot->in_use = 1;
            slot->kind = RT_FS_OP_CLOSE_SNOOP;
            slot->callback = ipc.callback;
            slot->user_data = ipc.user_data;
            slot->fd = ipc.fd;
        }
        rt_interrupts_restore(msr);
        if (slot == 0 || st->close_async == 0) {
            if (slot != 0) {
                const uint32_t clear_msr = rt_interrupts_off();
                slot->in_use = 0;
                rt_interrupts_restore(clear_msr);
            }
            return 0;
        }
        {
            const int32_t r = rt_fs_close_async(st, ipc.fd, slot);
            if (r >= 0) {
                *result = 0;
                return 1;
            }
            {
                const uint32_t clear_msr = rt_interrupts_off();
                slot->in_use = 0;
                rt_interrupts_restore(clear_msr);
            }
            *result = (uint32_t)r;
            return 1;
        }
    }
    {
        const char* src;
        const char* dst;
        const int kind = rt_fs_rename_kind(st, &ipc, &src, &dst);
        if (kind != 0) {
            /* An import: the asynchronous job when the game's async
             * originals are known; else the synchronous import on a
             * thread, and a refusal from an IPC callback. */
            int32_t r = RTFAT_EACCESS;
            int started = 0;
            rtfs_learn_fs_fd(&st->fs, ipc.fd);
            ctx->fs_hijacked++;
            if (kind > 0) {
                started = rt_fs_job_start(ctx, st, entry_index, &ipc, src, dst);
                if (started == 2) r = st->job.result;
                else if (started == 0 && rt_fs_in_thread()) r = rt_fs_import(ctx, st, ipc.fd, src, dst);
                else if (started == 0) st->import_refused++;
            } else {
                st->import_refused++;
            }
            if (started == 1) {
                rt_fs_report(ctx, entry_index, &ipc, 0, 1);
                *result = 0;
                return 1;
            }
            /* Accepted like any other async answer: the result, refusal
             * included, goes to the callback (or EIO when no delivery can
             * be scheduled), never back through the call. */
            rt_fs_report(ctx, entry_index, &ipc, r, 0);
            *result = rt_fs_deliver(ctx, st, ipc.callback, ipc.user_data, r) ? 0u : (uint32_t)RTFAT_EIO;
            return 1;
        }
    }
    rt_fs_probe(st, &ipc, &classification);
    if (classification == RTFS_PASS_THROUGH) return 0;
    ctx->fs_hijacked++;
    if (st->dead) {
        /* This request has not been accepted yet.  Do not claim success
         * if a delivery cannot be scheduled. */
        const int delivered = rt_fs_deliver(ctx, st, ipc.callback, ipc.user_data, RTFAT_EIO);
        rt_fs_report(ctx, entry_index, &ipc, RTFAT_EIO, 0);
        *result = delivered ? 0u : (uint32_t)RTFAT_EIO;
        return 1;
    }
    admit = rt_fs_admit(st, entry_index, &ipc, 1, 0);
    if (admit == RT_FS_ADMIT_QUEUED) {
        st->queued++;
        *result = 0;
        return 1;
    }
    if (admit == RT_FS_ADMIT_FULL) {
        /* Refused at the call, as IOS refuses when its queue is full: no
         * callback follows. */
        *result = (uint32_t)RTFAT_EACCESS;
        rt_fs_report(ctx, entry_index, &ipc, RTFAT_EACCESS, 0);
        return 1;
    }
    if (st->req.classification == RTFS_PASS_THROUGH) {
        ctx->fs_hijacked--;
        return 0;
    }
    if (st->req.classification == RTFS_NEEDS_IO) {
        st->pend.in_use = 1;
        st->pend.kind = RT_FS_OP_FILE;
        if (rt_fs_advance(ctx, st, 0) == RT_FS_ADVANCE_ISSUED) {
            rt_fs_report(ctx, entry_index, &ipc, 0, 1);
            *result = 0;
            return 1;
        }
        st->pend.in_use = 0;
    }
    if (!rt_fs_deliver(ctx, st, st->req.callback, st->req.user_data, st->req.result)) {
        rt_fs_report(ctx, entry_index, &ipc, RTFAT_EIO, 0);
        *result = (uint32_t)RTFAT_EIO;
        return 1;
    }
    rt_fs_report(ctx, entry_index, &ipc, st->req.result, 0);
    *result = 0;
    rt_fs_start_queued(ctx, st); /* an immediate result also frees the engine */
    return 1;
}

void rt_on_fs_complete(struct rt_context* ctx, int32_t* result, void* tag, uintptr_t* callback,
                       uintptr_t* user_data) {
    struct rt_fs_state* st = rt_fs_of(ctx);
    uint32_t i;
    *callback = 0;
    if (st == 0) return;
    for (i = 0; i < RT_FS_SNOOPS; ++i) {
        struct rt_fs_pend* slot = &st->snoop[i];
        if (tag != (void*)slot || !slot->in_use) continue;
        if (slot->kind == RT_FS_OP_SNOOP && *result >= 0) {
            rtfs_learn_fs_fd(&st->fs, *result);
            st->fs_fd_learned++;
        }
        if (slot->kind == RT_FS_OP_CLOSE_SNOOP && *result >= 0 && st->fs.fs_fd == slot->fd) st->fs.fs_fd = -1;
        slot->in_use = 0;
        *callback = (uintptr_t)slot->callback;
        *user_data = (uintptr_t)slot->user_data;
        return;
    }
    for (i = 0; i < RT_FS_DELIVERS; ++i) {
        struct rt_fs_pend* slot = &st->deliver[i];
        if (tag != (void*)slot || !slot->in_use) continue;
        *result = slot->result;
        *callback = (uintptr_t)slot->callback;
        *user_data = (uintptr_t)slot->user_data;
        slot->in_use = 0;
        return;
    }
    if (tag == (void*)&st->pend && st->pend.in_use) {
        struct rtfs_request* req = &st->req;
        if (st->gate == RT_FS_GATE_TRANSFER) {
            /* A wait for the card: the transfer now, or another wait. */
            st->gate = 0;
            if (rt_fs_issue_async(ctx, st)) return;
            goto transfer_over; /* refused on every try: noted, its status fails the request */
        }
        if (st->gate == RT_FS_GATE_STATUS) {
            /* A wait before the wait's CMD13: it now, or another wait. */
            st->gate = 0;
            if (rt_fs_status_send(ctx, st)) return;
        } else if (st->pend.reserved != 0) {
            /* A CMD13 after the transfer: another, or the wait is over. */
            if (rt_fs_settle_next(ctx, st, *result)) return;
        } else {
            rt_fs_write_back(st);  /* the transfer's answer, success or not */
            if (*result >= 0 && rt_fs_fault(st)) *result = RTFAT_EIO;
            if (*result < 0) {
                st->failures++;
                st->io_flags |= RT_FS_IO_RETRY;
                rt_cardlog_transfer(ctx, st, RT_CARDLOG_FAILED, *result, 1, rt_fs_command_status(ctx, st), 0);
                rt_fs_back_off(st);
            } else {
                rt_fs_wrote(st);
            }
            req->fat.io_status = *result < 0 ? *result : 0;
            /* A write waits for the card; so does a failed transfer before
             * it goes again. A read that went through frees the card. */
            if ((req->fat.io_write || *result < 0) && rt_fs_settle_next(ctx, st, 0)) return;
            st->card_busy = 0;
        }
        /* The transfer again (the engine goes on when it is refused on
         * every try: its status then fails the request). */
        if (rt_fs_should_retry(st)) {
            if (rt_fs_issue_async(ctx, st)) return;
        } else if (req->fat.io_status < 0) {
            rt_cardlog_transfer(ctx, st, RT_CARDLOG_GAVE_UP, req->fat.io_status, 1, st->last_status, 0);
        }
    transfer_over:
        if (st->cardlog_writing) {
            /* The card log's write, not a request: nothing to answer. */
            if (req->fat.io_status < 0) {
                st->cardlog_dirty = 1;
                st->cardlog_errors++;
            }
            st->pend.in_use = 0;
            rt_cardlog_end(st);
            rt_fs_start_queued(ctx, st);
            return;
        }
        if (rt_fs_advance(ctx, st, 0) == RT_FS_ADVANCE_ISSUED) return;
        st->pend.in_use = 0;
        if (st->pend.job) {
            /* The import job's card request: the job goes on. */
            st->pend.job = 0;
            rt_fs_job_resume(ctx, st, req->result, result, callback, user_data);
        } else {
            *result = req->result;
            *callback = (uintptr_t)req->callback;
            *user_data = (uintptr_t)req->user_data;
            rt_fs_report_done(ctx, req->result);
        }
        rt_fs_start_queued(ctx, st);
        return;
    }
    if (tag == (void*)&st->job.tag && st->job.tag.in_use) {
        /* One of the job's NAND requests. */
        st->job.tag.in_use = 0;
        rt_fs_job_resume(ctx, st, *result, result, callback, user_data);
        rt_fs_start_queued(ctx, st);
        return;
    }
    /* An unknown tag: nothing to continue, nothing to call. */
}

int rt_answer_bca(struct rt_context* ctx, uintptr_t* args) {
    const uint32_t ioctl = (uint32_t)args[1];
    const uint32_t* in = (const uint32_t*)args[2];
    const uint32_t in_len = (uint32_t)args[3];
    uint8_t* out = (uint8_t*)args[4];
    const uint32_t out_len = (uint32_t)args[5];
    uintptr_t sink;
    uint32_t i;
    if (!(ctx->flags & RT_FLAG_BCA) || ioctl != RT_DI_READ_BCA || in_len != 0x20 || in == 0 ||
        (in[0] >> 24) != RT_DI_READ_BCA || out == 0 || out_len <= RT_BCA_MARK) {
        return 0;
    }
    for (i = 0; i < out_len && i < RT_BCA_BYTES; ++i) out[i] = i == RT_BCA_MARK ? 1u : 0u;
    rt_flush_range((uintptr_t)out, i);
    sink = ((uintptr_t)ctx->bca_sink + 31u) & ~(uintptr_t)31u;
    args[4] = sink;
    args[5] = RT_BCA_BYTES;
    ctx->bca_answers++;
    return 1;
}

/* --- the game's downloadable content over /dev/es ------------------------ */

/* ES requests, as libogc's es.c makes them: every argument is a vector of
 * its own, and some answers come back as the call's result rather than in
 * an out buffer (a content's fd from 0x24, the bytes read from 0x0A, the
 * new position from 0x23). A request with another layout is not the
 * card's: IOS answers it as it would have without the pack. */
#define RTDLC_GETCONTENTSCNT 0x10u   /* in: title u64; out: count u32 */
#define RTDLC_GETCONTENTS 0x11u      /* in: title u64, count u32; out: the indices, u32 each */
#define RTDLC_GETVIEWCNT 0x12u       /* in: title u64; out: count u32 */
#define RTDLC_GETVIEWS 0x13u         /* in: title u64, count u32; out: the views, 0xD8 each */
#define RTDLC_SEEKCONTENT 0x23u      /* in: fd s32, where s32, whence s32; result: the position */
#define RTDLC_OPENTITLECONTENT 0x24u /* in: title u64, view 0xD8, index u32; result: the fd s32 */
#define RTDLC_READCONTENT 0x0Au      /* in: fd s32; out: the bytes; result: the bytes read */
#define RTDLC_CLOSECONTENT 0x0Bu     /* in: fd s32; result: 0 */
#define RTDLC_GETTMDSIZE 0x34u       /* in: title u64; out: size u32 */
#define RTDLC_GETTMD 0x35u           /* in: title u64, size u32; out: the TMD */

#define RTDLC_MAX_IN 3u
#define RTDLC_MAX_OUT 1u

static uint32_t rt_dlc_rd32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t rt_dlc_rd16(const uint8_t* p) { return ((uint32_t)p[0] << 8) | (uint32_t)p[1]; }

static uint64_t rt_dlc_rd64(const uint8_t* p) {
    return ((uint64_t)rt_dlc_rd32(p) << 32) | rt_dlc_rd32(p + 4);
}

static void rt_dlc_wr32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static void rt_dlc_wr64(uint8_t* p, uint64_t v) {
    rt_dlc_wr32(p, (uint32_t)(v >> 32));
    rt_dlc_wr32(p + 4, (uint32_t)v);
}

static uint64_t rt_dlc_id(const uint8_t* in) {
    return ((uint64_t)rt_dlc_rd32(in) << 32) | rt_dlc_rd32(in + 4);
}

static const struct rtdlc_title* rt_dlc_title_of(const struct rtdlc_state* d, uint64_t id) {
    uint32_t i;
    const uint32_t type = (uint32_t)(id >> 32);
    const uint32_t code = (uint32_t)id;
    if (type != RTDLC_TITLE_TYPE || d->table == 0) return 0;
    for (i = 0; i < d->titles; ++i) {
        if (d->table[i].title == code) return &d->table[i];
    }
    return 0;
}

/* The title's TMD: the pack's own bytes, in the loader's block. */
static const uint8_t* rt_dlc_tmd_of(const struct rtdlc_state* d, const struct rtdlc_title* t) {
    if (d->tmd == 0 || t->tmd_size == 0) return 0;
    return d->tmd + t->tmd_offset;
}

/* The card's contents' own TMD: the pack's header and one record per file
 * the folder holds. The game lists and opens the contents from this one, so
 * a record whose file the folder lacks (no song to play) is not in it. */
static const uint8_t* rt_dlc_card_of(const struct rtdlc_state* d, const struct rtdlc_title* t) {
    if (d->tmd == 0 || t->card_size == 0) return 0;
    return d->tmd + t->card_offset;
}

/* Its signature area: 0x140 bytes for an RSA-2048 signed TMD, 0x240 for
 * an RSA-4096 one. The loader reads no other. */
static uint32_t rt_dlc_tmd_header(const struct rtdlc_title* t, const uint8_t* tmd) {
    if (t == 0 || tmd == 0 || t->tmd_size < 4u) return 0;
    if (rt_dlc_rd32(tmd) == RTDLC_TMD_RSA2048) return RTDLC_TMD_SIG_2048;
    if (rt_dlc_rd32(tmd) == RTDLC_TMD_RSA4096) return RTDLC_TMD_SIG_4096;
    return 0;
}

/* One of the TMD's content records, or 0 past its end. */
static const uint8_t* rt_dlc_record(const uint8_t* tmd, uint32_t header, uint32_t tmd_size, uint32_t i) {
    const uint32_t at = header + RTDLC_TMD_CONTENTS_IN + i * RTDLC_TMD_CONTENT_BYTES;
    if (at > tmd_size || tmd_size - at < RTDLC_TMD_CONTENT_BYTES) return 0;
    return tmd + at;
}

/* The record of the content the game opens by `index`, or 0 when the
 * card does not hold the content. */
static const uint8_t* rt_dlc_record_of(const struct rtdlc_state* d, const struct rtdlc_title* t,
                                       uint32_t index) {
    const uint8_t* tmd = rt_dlc_card_of(d, t);
    const uint32_t header = rt_dlc_tmd_header(t, tmd);
    uint32_t i;
    if (header == 0) return 0;
    for (i = 0; i < t->count; ++i) {
        const uint8_t* c = rt_dlc_record(tmd, header, t->card_size, i);
        if (c == 0) return 0;
        if (rt_dlc_rd16(c + RTDLC_TMD_INDEX_IN) == index) return c;
    }
    return 0;
}

/* "file" plus <dlc root>/private/wii/data/<title>/<found filename>, into the
 * state's path buffer: the engine addresses it through 32-bit fields. */
static int rt_dlc_content_path(const struct rtdlc_state* d, const struct rtdlc_title* t, uint32_t index,
                               char* out) {
    uint32_t at = 0, i;
    const uint8_t* tmd = rt_dlc_card_of(d, t);
    const uint8_t* record = rt_dlc_record_of(d, t, index);
    const uint32_t header = rt_dlc_tmd_header(t, tmd);
    const uint8_t* name;
    uint32_t ordinal, length = 0;
    if (record == 0) return 0;
    ordinal = (uint32_t)(record - tmd - header - RTDLC_TMD_CONTENTS_IN) / RTDLC_TMD_CONTENT_BYTES;
    name = tmd + t->card_size + ordinal * RTDLC_CONTENT_NAME_BYTES;
    while (length < RTDLC_CONTENT_NAME_BYTES && name[length] != 0) ++length;
    if (length == 0 || length == RTDLC_CONTENT_NAME_BYTES ||
        d->root_len + 28u + length > RTFS_PATH_BYTES) return 0;
    /* Spelled out like the import's hidden names: string literals would
     * land in .rodata and break the blob's position independence. */
    out[at++] = 'f'; out[at++] = 'i'; out[at++] = 'l'; out[at++] = 'e';
    for (i = 0; i < d->root_len; ++i) out[at++] = d->root[i];
    out[at++] = '/'; out[at++] = 'p'; out[at++] = 'r'; out[at++] = 'i'; out[at++] = 'v';
    out[at++] = 'a'; out[at++] = 't'; out[at++] = 'e'; out[at++] = '/'; out[at++] = 'w';
    out[at++] = 'i'; out[at++] = 'i'; out[at++] = '/'; out[at++] = 'd'; out[at++] = 'a';
    out[at++] = 't'; out[at++] = 'a'; out[at++] = '/';
    out[at++] = (char)((t->title >> 24) & 0xFFu);
    out[at++] = (char)((t->title >> 16) & 0xFFu);
    out[at++] = (char)((t->title >> 8) & 0xFFu);
    out[at++] = (char)(t->title & 0xFFu);
    out[at++] = '/';
    for (i = 0; i < length; ++i) out[at++] = (char)name[i];
    out[at] = 0;
    return 1;
}

/* A slot's in_use: taken by an open still in flight, then open. Only an
 * open slot is a handle the game holds. */
#define RTDLC_SLOT_RESERVED 2u
#define RTDLC_SLOT_OPEN 1u

static struct rtdlc_file* rt_dlc_file_of(struct rtdlc_state* d, uint32_t handle) {
    uint32_t slot;
    if (handle < RTDLC_HANDLE_BASE) return 0;
    slot = handle - RTDLC_HANDLE_BASE;
    return slot < RTDLC_MAX_FDS && d->files[slot].in_use == RTDLC_SLOT_OPEN ? &d->files[slot] : 0;
}

/* Takes a free slot for an open, with interrupts off: the open waits for
 * the card, and another of the game's threads may open a content
 * meanwhile, so the slot is claimed before the wait, not after it. */
static struct rtdlc_file* rt_dlc_file_reserve(struct rtdlc_state* d, uint32_t* slot) {
    struct rtdlc_file* file = 0;
    const uint32_t msr = rt_interrupts_off();
    uint32_t i;
    for (i = 0; i < RTDLC_MAX_FDS; ++i) {
        if (d->files[i].in_use) continue;
        d->files[i].in_use = RTDLC_SLOT_RESERVED;
        *slot = i;
        file = &d->files[i];
        break;
    }
    rt_interrupts_restore(msr);
    return file;
}

static int32_t rt_dlc_internal(struct rt_context* ctx, struct rt_fs_state* st, uint32_t command, int32_t fd,
                               uint32_t data, uint32_t length, int32_t where, uint32_t whence) {
    struct rtfs_ipc ipc;
    rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
    ipc.command = command;
    ipc.fd = fd;
    /* The union's members overlap: an open's path and mode are the same
     * fields as a read's buffer and length, so only the command's own are
     * filled (a seek's zero (where, whence) would zero an open's path). */
    if (command == RTFS_CMD_SEEK) {
        ipc.args.seek.where = where;
        ipc.args.seek.whence = whence;
    } else {
        ipc.args.readwrite.data = data;
        ipc.args.readwrite.length = length;
    }
    return rt_fs_run_internal(ctx, st, &ipc);
}

static int rt_dlc_open(struct rt_context* ctx, struct rt_fs_state* st, struct rtdlc_title* t, uint32_t index,
                       struct rtdlc_file** out_file, uint32_t* slot) {
    struct rtdlc_state* d = &st->dlc;
    const uint8_t* record;
    struct rtdlc_file* file;
    struct rtfs_ipc ipc;
    int32_t fd;
    record = rt_dlc_record_of(d, t, index);
    if (record == 0) return 0;
    file = rt_dlc_file_reserve(d, slot);
    if (file == 0) return 0;
    /* The open's union: its path is the buffer, and its mode the access
     * the file device takes (0 read, 1 write, 2 both), not the engine's
     * mode bit: a pack's open went to IOS with access 1 (write), so its
     * content could not even be read. The path is written into the
     * buffer as the engine admits the open (rt_fs_admit_internal). */
    rt_zero_bytes((uint8_t*)&ipc, sizeof(ipc));
    ipc.command = RTFS_CMD_OPEN;
    ipc.fd = -1;
    ipc.args.readwrite.data = (uint32_t)(uintptr_t)d->path;
    ipc.args.readwrite.length = 0u; /* read */
    fd = rt_fs_run_internal_ex(ctx, st, &ipc, t, index);
    if (fd < 0) {
        file->in_use = 0;
        return 0;
    }
    file->title = t->title;
    file->content = index;
    /* The size its TMD gives it: what the game reads it to. */
    {
        const uint64_t size = rt_dlc_rd64(record + RTDLC_TMD_SIZE_IN);
        file->size = size > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)size;
    }
    file->position = 0;
    file->fd = fd;
    /* The game closed its last /dev/es while this open waited for the
     * card: the close skipped this slot, so it is released here, or the
     * file would stay open with no descriptor left to close it. The
     * check and the publish happen with interrupts off, so a close
     * cannot fall between them. */
    {
        const uint32_t msr = rt_interrupts_off();
        const int orphaned = d->known == 0;
        /* Published last: the slot is a handle once every field is set. */
        if (!orphaned) file->in_use = RTDLC_SLOT_OPEN;
        rt_interrupts_restore(msr);
        if (orphaned) {
            rt_dlc_internal(ctx, st, RTFS_CMD_CLOSE, fd, 0, 0, 0, 0);
            file->fd = -1;
            file->in_use = 0;
            return 0;
        }
    }
    *out_file = file;
    d->card_opens++;
    return 1;
}

/* One of the call's in vectors: its data and length. */
static int rt_dlc_in(const struct rtfs_iovec* v, uint32_t in_count, uint32_t i, uint32_t need,
                     const uint8_t** data, uint32_t* len) {
    if (v == 0 || in_count > RTDLC_MAX_IN || i >= in_count) return 0;
    if (v[i].data == 0 || v[i].len < need) return 0;
    *data = (const uint8_t*)(uintptr_t)v[i].data;
    *len = v[i].len;
    return 1;
}

/* An out vector: the vectors after the in ones (libogc passes none for
 * the calls that answer in their result). */
static int rt_dlc_out(const struct rtfs_iovec* v, uint32_t in_count, uint32_t out_count, uint32_t i,
                      uint32_t need, uint8_t** data, uint32_t* len) {
    const struct rtfs_iovec* o;
    if (v == 0 || in_count > RTDLC_MAX_IN || out_count > RTDLC_MAX_OUT || i >= out_count) return 0;
    o = v + in_count;
    if (o[i].data == 0 || o[i].len < need) return 0;
    *data = (uint8_t*)(uintptr_t)o[i].data;
    *len = o[i].len;
    return 1;
}

/* 0x10: how many contents the title has. 1 when the card holds it. */
static int rt_dlc_content_count(struct rtdlc_state* d, const struct rtfs_iovec* v, uint32_t in_count,
                                uint32_t out_count, int32_t* result) {
    const uint8_t* title;
    uint8_t* out;
    uint32_t title_len, out_len;
    const struct rtdlc_title* t;
    /* libogc's layout: 1 in, 1 out; any other goes to IOS. */
    if (in_count != 1u || out_count != 1u) return 0;
    if (!rt_dlc_in(v, in_count, 0, 8u, &title, &title_len)) return 0;
    if (!rt_dlc_out(v, in_count, out_count, 0, 4u, &out, &out_len)) return 0;
    t = rt_dlc_title_of(d, rt_dlc_id(title));
    if (t == 0) return 0;
    rt_dlc_wr32(out, t->count);
    *result = 0;
    return 1;
}

/* 0x11: which contents the title has. */
static int rt_dlc_contents(struct rtdlc_state* d, const struct rtfs_iovec* v, uint32_t in_count,
                           uint32_t out_count, int32_t* result) {
    const uint8_t* title;
    const uint8_t* num;
    uint8_t* out;
    uint32_t title_len, num_len, out_len, want, i;
    const struct rtdlc_title* t;
    const uint8_t* tmd;
    uint32_t header;
    /* libogc's layout: 2 in, 1 out; any other goes to IOS. */
    if (in_count != 2u || out_count != 1u) return 0;
    if (!rt_dlc_in(v, in_count, 0, 8u, &title, &title_len)) return 0;
    if (!rt_dlc_in(v, in_count, 1, 4u, &num, &num_len)) return 0;
    if (!rt_dlc_out(v, in_count, out_count, 0, 4u, &out, &out_len)) return 0;
    t = rt_dlc_title_of(d, rt_dlc_id(title));
    if (t == 0) return 0;
    want = rt_dlc_rd32(num);
    if (want > out_len / 4u) want = out_len / 4u;
    if (want > t->count) want = t->count;
    tmd = rt_dlc_card_of(d, t);
    header = rt_dlc_tmd_header(t, tmd);
    if (header == 0) return 0;
    for (i = 0; i < want; ++i) {
        const uint8_t* c = rt_dlc_record(tmd, header, t->card_size, i);
        if (c == 0) break;
        rt_dlc_wr32(out + i * 4u, rt_dlc_rd32(c));  /* its content ID */
    }
    *result = 0;
    return 1;
}

/* 0x12: one view (the card's is the title's own). */
static int rt_dlc_view_count(struct rtdlc_state* d, const struct rtfs_iovec* v, uint32_t in_count,
                             uint32_t out_count, int32_t* result) {
    const uint8_t* title;
    uint8_t* out;
    uint32_t title_len, out_len;
    /* libogc's layout: 1 in, 1 out; any other goes to IOS. */
    if (in_count != 1u || out_count != 1u) return 0;
    if (!rt_dlc_in(v, in_count, 0, 8u, &title, &title_len)) return 0;
    if (!rt_dlc_out(v, in_count, out_count, 0, 4u, &out, &out_len)) return 0;
    if (rt_dlc_title_of(d, rt_dlc_id(title)) == 0) return 0;
    rt_dlc_wr32(out, 1);
    *result = 0;
    return 1;
}

/* 0x13: that view. Its title ID is what the open checks read, and its
 * masks are all ones, as the real ticket has them: the title's contents
 * are the pack's, so every bit of a content set is on. */
static int rt_dlc_views(struct rtdlc_state* d, const struct rtfs_iovec* v, uint32_t in_count,
                        uint32_t out_count, int32_t* result) {
    const uint8_t* title;
    const uint8_t* num;
    uint8_t* out;
    uint32_t title_len, num_len, out_len, i;
    const struct rtdlc_title* t;
    /* libogc's layout: 2 in, 1 out; any other goes to IOS. */
    if (in_count != 2u || out_count != 1u) return 0;
    if (!rt_dlc_in(v, in_count, 0, 8u, &title, &title_len)) return 0;
    if (!rt_dlc_in(v, in_count, 1, 4u, &num, &num_len)) return 0;
    if (!rt_dlc_out(v, in_count, out_count, 0, RTDLC_VIEW_BYTES, &out, &out_len)) return 0;
    t = rt_dlc_title_of(d, rt_dlc_id(title));
    if (t == 0) return 0;
    rt_zero_bytes(out, RTDLC_VIEW_BYTES);
    rt_dlc_wr64(out + RTDLC_VIEW_TITLE_AT, ((uint64_t)RTDLC_TITLE_TYPE << 32) | (uint64_t)t->title);
    out[RTDLC_VIEW_ACCESS_AT] = 0xFF;
    out[RTDLC_VIEW_ACCESS_AT + 1u] = 0xFF;
    for (i = 0; i < RTDLC_VIEW_CONTENT_BYTES; ++i) out[RTDLC_VIEW_CONTENT_AT + i] = 0xFF;
    *result = 0;
    return 1;
}

/* 0x34: the title metadata's size. */
static int rt_dlc_tmd_size(struct rtdlc_state* d, const struct rtfs_iovec* v, uint32_t in_count,
                           uint32_t out_count, int32_t* result) {
    const uint8_t* title;
    uint8_t* out;
    uint32_t title_len, out_len;
    const struct rtdlc_title* t;
    /* libogc's layout: 1 in, 1 out; any other goes to IOS. */
    if (in_count != 1u || out_count != 1u) return 0;
    if (!rt_dlc_in(v, in_count, 0, 8u, &title, &title_len)) return 0;
    if (!rt_dlc_out(v, in_count, out_count, 0, 4u, &out, &out_len)) return 0;
    t = rt_dlc_title_of(d, rt_dlc_id(title));
    if (t == 0) return 0;
    rt_dlc_wr32(out, t->tmd_size);
    *result = 0;
    return 1;
}

/* 0x35: the title metadata itself. */
static int rt_dlc_tmd_read(struct rtdlc_state* d, const struct rtfs_iovec* v, uint32_t in_count,
                           uint32_t out_count, int32_t* result) {
    const uint8_t* title;
    const uint8_t* size_in;
    uint8_t* out;
    uint32_t title_len, size_len, out_len, size;
    const struct rtdlc_title* t;
    const uint8_t* tmd;
    /* libogc's layout: 2 in, 1 out; any other goes to IOS. */
    if (in_count != 2u || out_count != 1u) return 0;
    if (!rt_dlc_in(v, in_count, 0, 8u, &title, &title_len)) return 0;
    if (!rt_dlc_in(v, in_count, 1, 4u, &size_in, &size_len)) return 0;
    if (!rt_dlc_out(v, in_count, out_count, 0, 1u, &out, &out_len)) return 0;
    t = rt_dlc_title_of(d, rt_dlc_id(title));
    if (t == 0) return 0;
    tmd = rt_dlc_tmd_of(d, t);
    if (tmd == 0) return 0;
    size = rt_dlc_rd32(size_in);
    if (size > out_len) size = out_len;
    if (size > t->tmd_size) size = t->tmd_size;
    rt_copy(out, tmd, size);
    *result = 0;
    return 1;
}

/* 0x24: open one content by index. The fd is the call's result, as
 * libogc's ES_OpenTitleContent returns it. A content the card lacks goes
 * to IOS, which answers it as it would have without the pack. */
static int rt_dlc_open_content(struct rt_context* ctx, struct rt_fs_state* st, const struct rtfs_iovec* v,
                               uint32_t in_count, uint32_t out_count, int32_t* result) {
    struct rtdlc_state* d = &st->dlc;
    const uint8_t* title;
    const uint8_t* view;
    const uint8_t* idx;
    uint32_t title_len, view_len, idx_len, index, slot;
    struct rtdlc_title* t;
    struct rtdlc_file* file;
    if (!rt_dlc_in(v, in_count, 0, 8u, &title, &title_len)) return 0;
    if (!rt_dlc_in(v, in_count, 1, RTDLC_VIEW_BYTES, &view, &view_len)) return 0;
    if (!rt_dlc_in(v, in_count, 2, 4u, &idx, &idx_len)) return 0;
    if (out_count != 0) return 0;
    t = (struct rtdlc_title*)rt_dlc_title_of(d, rt_dlc_id(title));
    if (t == 0) return 0;
    index = rt_dlc_rd32(idx);
    if (rt_dlc_record_of(d, t, index) == 0) return 0;
    if (!rt_dlc_open(ctx, st, t, index, &file, &slot)) {
        d->refused++;
        *result = -101;  /* EINVAL: the card could not open it */
        return 1;
    }
    *result = (int32_t)(RTDLC_HANDLE_BASE + slot);
    return 1;
}

/* 0x0A: read the content the handle names, from the card. The bytes read
 * are the call's result. */
static int rt_dlc_read_content(struct rt_context* ctx, struct rt_fs_state* st, const struct rtfs_iovec* v,
                               uint32_t in_count, uint32_t out_count, int32_t* result) {
    struct rtdlc_state* d = &st->dlc;
    const uint8_t* fd_in;
    uint8_t* out;
    uint32_t fd_len, out_len;
    struct rtdlc_file* file;
    if (!rt_dlc_in(v, in_count, 0, 4u, &fd_in, &fd_len)) return 0;
    if (!rt_dlc_out(v, in_count, out_count, 0, 1u, &out, &out_len)) return 0;
    if (out_count != 1u || out_len == 0) return 0;
    file = rt_dlc_file_of(d, rt_dlc_rd32(fd_in));
    if (file == 0) return 0; /* not one of the card's handles: IOS's */
    {
        /* The content ends at its TMD's size, as IOS serves it: a file
         * the loader found longer (kept padding) is read no further. */
        const uint32_t left = file->position < file->size ? file->size - file->position : 0u;
        const uint32_t want = out_len < left ? out_len : left;
        int32_t read;
        if (want == 0) {
            *result = 0;
            return 1;
        }
        read = rt_dlc_internal(ctx, st, RTFS_CMD_READ, file->fd, (uint32_t)(uintptr_t)out, want, 0, 0);
        *result = read;
        if (read < 0) {
            d->refused++;
        } else {
            file->position += (uint32_t)read;
            /* The engine fills the whole request unless the file ends
             * inside it (runtime/rtfat.c stops at the file's size), and
             * the loader refuses a file shorter than its TMD's size, so a
             * shorter answer is the engine's failure, not IOS's way of
             * reading a content. */
            if ((uint32_t)read < want) d->short_reads++;
        }
    }
    return 1;
}

/* 0x23: move the read position. The new one is the call's result. */
static int rt_dlc_seek_content(struct rt_context* ctx, struct rt_fs_state* st, const struct rtfs_iovec* v,
                               uint32_t in_count, uint32_t out_count, int32_t* result) {
    const uint8_t* fd_in;
    const uint8_t* where;
    const uint8_t* whence;
    uint32_t fd_len, where_len, whence_len;
    struct rtdlc_file* file;
    if (!rt_dlc_in(v, in_count, 0, 4u, &fd_in, &fd_len)) return 0;
    if (!rt_dlc_in(v, in_count, 1, 4u, &where, &where_len)) return 0;
    if (!rt_dlc_in(v, in_count, 2, 4u, &whence, &whence_len)) return 0;
    if (out_count != 0) return 0;
    file = rt_dlc_file_of(&st->dlc, rt_dlc_rd32(fd_in));
    if (file == 0) return 0;
    {
        uint32_t origin = rt_dlc_rd32(whence);
        int32_t offset = (int32_t)rt_dlc_rd32(where);
        int32_t moved;
        /* The content ends at its TMD's size, not at a longer file's end
         * (the read stops there too): every origin's target is worked out
         * here, and one outside 0 to that size is refused as IOS refuses
         * a seek past a NAND file's end. Tell and flush go to the engine
         * as they are. */
        if (origin == RTFS_SEEK_SET || origin == RTFS_SEEK_CUR || origin == RTFS_SEEK_END) {
            int64_t target = (int64_t)offset;
            if (origin == RTFS_SEEK_CUR) target += (int64_t)file->position;
            if (origin == RTFS_SEEK_END) target += (int64_t)file->size;
            if (target < 0 || target > (int64_t)file->size) {
                *result = RTFAT_EINVAL;
                return 1;
            }
            offset = (int32_t)target;
            origin = RTFS_SEEK_SET;
        }
        moved = rt_dlc_internal(ctx, st, RTFS_CMD_SEEK, file->fd, 0, 0, offset, origin);
        *result = moved;
        /* The seek's answer is the new position; Riivolution's flush
         * origin answers 0 without moving. */
        if (moved >= 0 && origin != RTFS_RIIVO_SYNC) file->position = (uint32_t)moved;
    }
    return 1;
}

/* 0x0B: release the handle. */
static int rt_dlc_close_content(struct rt_context* ctx, struct rt_fs_state* st, const struct rtfs_iovec* v,
                                uint32_t in_count, uint32_t out_count, int32_t* result) {
    const uint8_t* fd_in;
    uint32_t fd_len;
    struct rtdlc_file* file;
    if (!rt_dlc_in(v, in_count, 0, 4u, &fd_in, &fd_len)) return 0;
    if (out_count != 0) return 0;
    file = rt_dlc_file_of(&st->dlc, rt_dlc_rd32(fd_in));
    if (file == 0) return 0;
    rt_dlc_internal(ctx, st, RTFS_CMD_CLOSE, file->fd, 0, 0, 0, 0);
    file->in_use = 0;
    file->fd = -1;
    *result = 0;
    return 1;
}

int rtdlc_is_es_device(const char* path) {
    /* "/dev/es", spelled out: the runtime keeps no string literals. */
    return path != 0 && path[0] == '/' && path[1] == 'd' && path[2] == 'e' && path[3] == 'v' &&
           path[4] == '/' && path[5] == 'e' && path[6] == 's' && path[7] == 0;
}

void rtdlc_learn_es_fd(struct rtdlc_state* d, int32_t fd) {
    if (d == 0 || fd < 0) return;
    if (rtdlc_es_fd_known(d, fd)) return;
    /* A game opens /dev/es once or twice; past four at once the fifth
     * one's requests go to IOS, as they did before the first open. */
    if (d->known >= RTDLC_MAX_ES_FDS) return;
    d->es_fds[d->known++] = fd;
    d->learned++;
}

int rtdlc_es_fd_known(const struct rtdlc_state* d, int32_t fd) {
    uint32_t i;
    if (d == 0) return 0;
    for (i = 0; i < d->known; ++i) {
        if (d->es_fds[i] == fd) return 1;
    }
    return 0;
}

void rtdlc_forget_es_fd(struct rt_context* ctx, struct rt_fs_state* st, int32_t fd) {
    struct rtdlc_state* d;
    uint32_t i;
    if (st == 0) return;
    d = &st->dlc;
    for (i = 0; i < d->known; ++i) {
        if (d->es_fds[i] != fd) continue;
        d->es_fds[i] = d->es_fds[d->known - 1u];
        d->es_fds[--d->known] = -1;
        break;
    }
    /* The content handles belong to the game's use of /dev/es as a
     * whole, so closing one of two descriptors keeps the other's
     * reads working; they are released in the file engine once the
     * game holds none, so it never runs out of them. */
    if (d->known != 0) return;
    for (i = 0; i < RTDLC_MAX_FDS; ++i) {
        /* A slot an open still waits on is that open's to finish. */
        if (d->files[i].in_use != RTDLC_SLOT_OPEN) continue;
        rt_dlc_internal(ctx, st, RTFS_CMD_CLOSE, d->files[i].fd, 0, 0, 0, 0);
        d->files[i].in_use = 0;
        d->files[i].fd = -1;
    }
}

int rtdlc_ioctlv(struct rt_context* ctx, struct rt_fs_state* st, uint32_t request, uint32_t in_count,
                 uint32_t out_count, uint32_t vectors, uint32_t* result) {
    struct rtdlc_state* d;
    const struct rtfs_iovec* v;
    int32_t r = 0;
    int handled;
    if (ctx == 0 || st == 0 || vectors == 0 || result == 0) return 0;
    d = &st->dlc;
    if (!d->known) return 0;
    v = (const struct rtfs_iovec*)(uintptr_t)vectors;
    switch (request) {
        case RTDLC_GETCONTENTSCNT: handled = rt_dlc_content_count(d, v, in_count, out_count, &r); break;
        case RTDLC_GETCONTENTS: handled = rt_dlc_contents(d, v, in_count, out_count, &r); break;
        case RTDLC_GETVIEWCNT: handled = rt_dlc_view_count(d, v, in_count, out_count, &r); break;
        case RTDLC_GETVIEWS: handled = rt_dlc_views(d, v, in_count, out_count, &r); break;
        case RTDLC_GETTMDSIZE: handled = rt_dlc_tmd_size(d, v, in_count, out_count, &r); break;
        case RTDLC_GETTMD: handled = rt_dlc_tmd_read(d, v, in_count, out_count, &r); break;
        case RTDLC_OPENTITLECONTENT: handled = rt_dlc_open_content(ctx, st, v, in_count, out_count, &r); break;
        case RTDLC_READCONTENT: handled = rt_dlc_read_content(ctx, st, v, in_count, out_count, &r); break;
        case RTDLC_SEEKCONTENT: handled = rt_dlc_seek_content(ctx, st, v, in_count, out_count, &r); break;
        case RTDLC_CLOSECONTENT: handled = rt_dlc_close_content(ctx, st, v, in_count, out_count, &r); break;
        default: handled = 0; break;
    }
    if (!handled) return 0;
    d->requests++;
    *result = (uint32_t)r;
    return 1;
}
int rt_on_ipc(struct rt_context* ctx, uint32_t entry_index, uintptr_t* args, uint32_t* result) {
    if (entry_index == RT_IPC_ASYNC_IOCTL) {
        /* Disc reads and seeks keep their hook; every other async ioctl
         * joins the savegame path. ISFS request numbers never collide
         * with 0x71 or 0xAB, so the checks below read no game memory for
         * them. */
        const uint32_t ioctl = (uint32_t)args[1];
        const uint32_t* in = (const uint32_t*)args[2];
        const uint32_t in_len = (uint32_t)args[3];
        if (rt_is_di_read(ioctl, in, in_len) || rt_is_di_seek(ioctl, in, in_len)) {
            return rt_on_ioctl_async(ctx, args, result);
        }
        /* The BCA request still goes to IOS (into the sink), so the game's
         * callback runs from IOS's reply as for any other command. */
        if (rt_answer_bca(ctx, args)) return 0;
        return rt_on_async_fs(ctx, entry_index, args, result);
    }
    if (entry_index >= RT_IPC_COMMANDS) return rt_on_sync_fs(ctx, entry_index, args, result);
    return rt_on_async_fs(ctx, entry_index, args, result);
}

/* Where a run of `record` lands in the game's buffer. */
static uint8_t* rt_run_destination(const struct rt_pending* record, const rt_run* run) {
    return (uint8_t*)(uintptr_t)record->out + (uint32_t)(run->vstart - ((uint64_t)record->word_offset << 2));
}

/* Issues the next chunk of the current DISC run: a DVDLowRead of the
 * 32-byte aligned span around the wanted bytes into the bounce buffer. */
static int rt_issue_disc_chunk(struct rt_context* ctx, struct rt_pending* record) {
    const rt_run* run = &record->runs[record->run_index];
    const uint64_t k_di_bytes = UINT64_C(1) << 34;  /* 32-bit DVD word offset */
    uint32_t remaining;
    uint64_t first;
    uint64_t start;
    uint64_t end;
    uint64_t aligned_end;
    uint32_t length;
    uint32_t i;
    if (run->length > UINT32_MAX || record->run_done > run->length ||
        run->source > UINT64_MAX - record->run_done) {
        ctx->disc_failures++;
        return -1;
    }
    remaining = (uint32_t)(run->length - record->run_done);
    if (remaining == 0) return 0;
    first = run->source + record->run_done;  /* partition byte wanted first */
    if (first >= k_di_bytes || (uint64_t)remaining > k_di_bytes - first) {
        /* /dev/di encodes a full 34-bit byte offset in its 32-bit word
         * field.  Do not let a malformed or out-of-range DISC entry wrap. */
        ctx->disc_failures++;
        return -1;
    }
    start = first & ~UINT64_C(31);
    record->chunk_skip = (uint32_t)(first - start);
    record->chunk_bytes = remaining;
    if (record->chunk_bytes > RT_BOUNCE_BYTES - record->chunk_skip) {
        record->chunk_bytes = RT_BOUNCE_BYTES - record->chunk_skip;
    }
    end = first + record->chunk_bytes;
    aligned_end = (end + 31u) & ~UINT64_C(31);
    if (aligned_end > k_di_bytes) {
        ctx->disc_failures++;
        return -1;
    }
    length = (uint32_t)(aligned_end - start);
    for (i = 0; i < 8; ++i) record->di_command[i] = 0;
    record->di_command[0] = RT_DI_READ << 24;
    record->di_command[1] = length;
    record->di_command[2] = (uint32_t)(start >> 2);
    rt_flush_range((uintptr_t)record->di_command, sizeof(record->di_command));
    rt_flush_range((uintptr_t)record->bounce, length);
    record->phase = RT_PHASE_DISC_RUN;
    ctx->disc_requests++;
    if (rt_di_read_async(ctx, record, length) < 0) {
        ctx->disc_failures++;
        return -1;
    }
    return 1;
}

/* A failed read of the mod's files from the card, for the card log. */
static void rt_cardlog_mod_read(struct rt_context* ctx, struct rt_pending* record, int32_t result) {
    struct rt_fs_state* st = rt_fs_of(ctx);
    const struct rt_sdio_request* rq = &record->request;
    uint32_t sector;
    uint32_t count;
    uint32_t status = 0;
    if (st == 0) return;
    if (ctx->sdio_sdhc == RT_SD_D2X) {
        sector = rq->cmd;
        count = rq->cmd_type;
    } else {
        sector = ctx->sdio_sdhc ? rq->arg : rq->arg / RT_SECTOR_BYTES;
        count = rq->blk_cnt;
        rt_flush_range((uintptr_t)record->response, sizeof(record->response));
        status = record->response[0];
    }
    rt_cardlog_note(ctx, st, RT_CARDLOG_MOD_READ, result, sector, count, 0, RT_CARDLOG_ASYNC, status, 0);
    rt_cardlog_flush(ctx, st, 0);
}

/* Reads `sectors` sectors from `sector` of the card (or, for `usb`, of
 * the USB drive) into `target` (32-byte aligned) for `record`, which
 * moves to `phase`. 1 when the request is in flight, -1 on an IPC
 * refusal. */
static int rt_issue_sd_read(struct rt_context* ctx, struct rt_pending* record, int usb, uint32_t sector,
                            uint32_t sectors, uint32_t target, uint32_t phase) {
    struct rt_sdio_request* rq = &record->request;
    const uint32_t fd = usb ? ctx->usb_fd : ctx->sdio_fd;
    const uint32_t ioctl = usb ? RT_UMS_READ_SECTORS : ctx->sdio_sdhc == RT_SD_D2X ? RT_SDHC_READ : RT_SDIO_SENDCMD;
    if (usb || ctx->sdio_sdhc == RT_SD_D2X) {
        /* d2x's /dev/sdio/sdhc and /dev/usb2: sector and count in, the data out. */
        rq->cmd = sector;
        rq->cmd_type = sectors;
        record->vec[0].data = (uint32_t)(uintptr_t)&rq->cmd;
        record->vec[0].len = 4;
        record->vec[1].data = (uint32_t)(uintptr_t)&rq->cmd_type;
        record->vec[1].len = 4;
        record->vec[2].data = target;
        record->vec[2].len = sectors * RT_SECTOR_BYTES;
    } else {
        rq->cmd = RT_SD_CMD_READMULTIBLOCK;
        rq->cmd_type = RT_SD_CMDTYPE_AC;
        rq->rsp_type = RT_SD_RESPONSE_R1;
        rq->arg = ctx->sdio_sdhc ? sector : sector * RT_SECTOR_BYTES;
        rq->blk_cnt = sectors;
        rq->blk_size = RT_SECTOR_BYTES;
        rq->dma_addr = target;
        rq->isdma = 1;
        rq->pad0 = 0;
        record->vec[0].data = (uint32_t)(uintptr_t)rq;
        record->vec[0].len = sizeof(*rq);
        record->vec[1].data = target;
        record->vec[1].len = sectors * RT_SECTOR_BYTES;
        record->vec[2].data = (uint32_t)(uintptr_t)record->response;
        record->vec[2].len = sizeof(record->response);
    }
    rt_flush_range((uintptr_t)rq, sizeof(*rq));
    rt_flush_range((uintptr_t)record->vec, sizeof(record->vec));
    rt_flush_range((uintptr_t)target, sectors * RT_SECTOR_BYTES); /* no stale lines over the DMA target */
    record->phase = phase;
    ctx->sd_requests++;
    /* A read of /dev/sdio/slot0 in flight: savegame commands wait for it. */
    record->pad_request[1] = !usb && ctx->sdio_sdhc != RT_SD_D2X ? 1u : 0u;
    if (fd == 0xFFFFFFFFu || rt_ioctlv_async(ctx, record, fd, ioctl) < 0) {
        record->pad_request[1] = 0;
        ctx->sd_failures++;
        if (!usb) rt_cardlog_mod_read(ctx, record, -1);
        return -1;
    }
    return 1;
}

/* A chunk of the current run has landed: moved from the bounce buffer
 * into the game's, unless it was read straight there. */
static void rt_take_chunk(struct rt_pending* record) {
    const rt_run* run = &record->runs[record->run_index];
    uint8_t* dst = rt_run_destination(record, run) + record->run_done;
    if (!record->direct) {
        rt_copy(dst, (const uint8_t*)(uintptr_t)record->bounce + record->chunk_skip, record->chunk_bytes);
        rt_flush_range((uintptr_t)dst, record->chunk_bytes);
    }
    record->run_done += record->chunk_bytes;
}

/* Issues the next SD chunk of the current run. Returns 1 when a request
 * is in flight, 0 when the run is complete or not an SD run, -1 on an IPC
 * refusal. */
static int rt_issue_sd_chunk(struct rt_context* ctx, struct rt_pending* record) {
    const rt_run* run = &record->runs[record->run_index];
    const uint32_t remaining = (uint32_t)run->length - record->run_done;
    const uint32_t byte_in_sectors = run->skip + record->run_done; /* from the start of sector `source` */
    const uint32_t sector = (uint32_t)run->source + byte_in_sectors / RT_SECTOR_BYTES;
    const uint32_t skip = byte_in_sectors % RT_SECTOR_BYTES;
    const uint32_t destination = (uint32_t)(uintptr_t)(rt_run_destination(record, run) + record->run_done);
    const uint32_t physical = destination & 0x3FFFFFFFu;
    const int usb = run->kind == RT_KIND_USB;
    uint32_t want = skip + remaining;
    uint32_t sectors;
    uint32_t target = record->bounce;
    record->direct = 0;
    if (run->kind == RT_KIND_DISC) return rt_issue_disc_chunk(ctx, record);
    if ((run->kind != RT_KIND_SD && run->kind != RT_KIND_USB) || remaining == 0) return 0;
    if (skip == 0 && remaining >= RT_SECTOR_BYTES && destination % 32u == 0 &&
        (!usb || (physical >= RT_MEM2_PHYSICAL_START && physical <= RT_MEM2_GAME_PHYSICAL_END - RT_SECTOR_BYTES))) {
        /* Whole sectors, aligned for IOS's DMA: straight into the game's
         * buffer, as the drive itself would deliver them. A partial sector
         * at either end still goes through the bounce buffer. */
        sectors = remaining / RT_SECTOR_BYTES;
        if (sectors > RT_DIRECT_SECTORS) sectors = RT_DIRECT_SECTORS;
        if (usb) {
            /* d2x's USB driver only writes into MEM2, in at most 32 KB:
             * every sector of the request lands below MEM2's end. */
            const uint32_t room = (RT_MEM2_GAME_PHYSICAL_END - physical) / RT_SECTOR_BYTES;
            if (sectors > RT_USB_DIRECT_SECTORS) sectors = RT_USB_DIRECT_SECTORS;
            if (sectors > room) sectors = room;
        }
        record->direct = 1;
        record->chunk_skip = 0;
        record->chunk_bytes = sectors * RT_SECTOR_BYTES;
        target = destination;
    } else {
        if (want > RT_BOUNCE_BYTES) want = RT_BOUNCE_BYTES;
        sectors = (want + RT_SECTOR_BYTES - 1) / RT_SECTOR_BYTES;
        record->chunk_skip = skip;
        record->chunk_bytes = sectors * RT_SECTOR_BYTES - skip;
        if (record->chunk_bytes > remaining) record->chunk_bytes = remaining;
    }
    if (run->kind == RT_KIND_SD) {
        /* Not while a savegame write is still being programmed (rt_sd_settles):
         * checked and issued with interrupts off, so a write cannot slip in
         * between. pad_request[0] counts the waits (the request line is
         * only ever flushed, never dropped). */
        struct rt_fs_state* fs = rt_fs_of(ctx);
        if (rt_card_gated(ctx, fs)) {
            const uint32_t msr = rt_interrupts_off();
            int r;
            if (rt_card_held(ctx, fs) && record->pad_request[0] < RT_SD_CARD_WAITS) {
                record->pad_request[0]++;
                record->phase = RT_PHASE_SD_WAIT;
                r = rt_sd_wait_trip(ctx, record) < 0 ? -1 : 1;
            } else {
                record->pad_request[0] = 0;
                r = rt_issue_sd_read(ctx, record, 0, sector, sectors, target, RT_PHASE_SD);
            }
            rt_interrupts_restore(msr);
            return r;
        }
    }
    return rt_issue_sd_read(ctx, record, run->kind == RT_KIND_USB, sector, sectors, target, RT_PHASE_SD);
}

/* The runtime's bytes of a completed read, in buffer order, for the
 * diagnostics (MEM, ZERO, SD runs and virtual gaps). */
static uint32_t rt_checksum_runs(const struct rt_pending* record) {
    uint32_t checksum = 0;
    uint32_t i;
    for (i = 0; i < record->run_count; ++i) {
        const rt_run* run = &record->runs[i];
        const uint8_t* bytes = rt_run_destination(record, run);
        uint32_t k;
        if (run->kind == RT_KIND_PASSTHROUGH && !record->is_virtual) continue;
        for (k = 0; k < (uint32_t)run->length; ++k) checksum = checksum * 31u + bytes[k];
    }
    return checksum;
}

/* Everything of the current window that comes from memory; its SD and
 * DISC runs are fetched afterwards. */
static void rt_fill_memory_runs(struct rt_pending* record) {
    uint32_t i;
    for (i = 0; i < record->run_count; ++i) {
        const rt_run* run = &record->runs[i];
        uint8_t* dst = rt_run_destination(record, run);
        const uint32_t n = (uint32_t)run->length;
        if (run->kind == RT_KIND_MEM) {
            rt_copy(dst, (const uint8_t*)(uintptr_t)run->source, n);
        } else if (run->kind == RT_KIND_ZERO || (run->kind == RT_KIND_PASSTHROUGH && record->is_virtual)) {
            rt_zero(dst, n); /* nothing on the disc belongs in a virtual gap */
        } else {
            continue; /* PASSTHROUGH: the disc already filled it; SD and DISC: fetched later */
        }
        rt_flush_range((uintptr_t)dst, n);
    }
    record->run_index = 0;
    record->run_done = 0;
}

/* Moves a read that needs more than RT_MAX_RUNS pieces on to its next
 * window. Returns 1 when one is ready (memory runs already filled), 0
 * when the read is fully covered, -1 when the table lookup fails. */
static int rt_next_window(struct rt_context* ctx, struct rt_pending* record) {
    const uint32_t done = record->covered;
    uint32_t covered = 0;
    int touched = 0;
    int count;
    if (done >= record->length) return 0;
    count = rt_split(ctx, ((uint64_t)record->word_offset << 2) + done, record->length - done, record->runs,
                     &covered, &touched);
    if (count <= 0 || covered == 0) return -1;
    record->run_count = (uint32_t)count;
    record->covered = done + covered;
    rt_fill_memory_runs(record);
    return 1;
}

#ifdef RT_RVZ
/* --- RVZ games (rt_hook.h: rt_rvz_state) ---------------------------------- */
#define RT_RVZ_ERR_PAST_END 1u
#define RT_RVZ_ERR_ENTRY 2u
#define RT_RVZ_ERR_SD 3u
#define RT_RVZ_ERR_TOO_BIG 4u
#define RT_RVZ_ERR_DECODER 5u
#define RT_RVZ_ERR_DECODE 6u
#define RT_RVZ_ERR_LISTS 7u
#define RT_RVZ_ERR_DATA 8u
#define RT_RVZ_ERR_EXTENT 9u
#define RT_RVZ_ERR_START 10u
#define RT_RVZ_ERR_NET 11u

static struct rt_rvz_state* rt_rvz_of(const struct rt_context* ctx) {
    struct rt_rvz_state* st = (struct rt_rvz_state*)(uintptr_t)ctx->rvz_state;
    return st != 0 && st->magic == RT_RVZ_MAGIC ? st : 0;
}

static uint32_t rt_rvz_ticks(void) {
#ifdef RT_TARGET_PPC
    uint32_t tb;
    __asm__ volatile("mftb %0" : "=r"(tb) : : "memory");
    return tb;
#else
    return rt_host_rvz_ticks;
#endif
}

#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
/* Out of line in test builds: inlined at its six calls, the network-wait
 * counters made the test build's RVZ runtime a few hundred bytes bigger
 * than it needs to be, against the same MEM1 cap as the release build's
 * (tools/check_ingame_mem1.py). The release build's is empty. */
__attribute__((noinline))
#endif
static void rt_rvz_net_wait(struct rt_rvz_state* st, int waiting) {
#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
    if (waiting && !st->net_test_waiting) {
        st->net_test_wait_start = rt_rvz_ticks();
        st->net_test_waiting = 1;
    } else if (!waiting && st->net_test_waiting) {
        st->net_test_wait_ticks += rt_rvz_ticks() - st->net_test_wait_start;
        st->net_test_waiting = 0;
    }
#else
    (void)st;
    (void)waiting;
#endif
}

static void rt_rvz_net_evict(struct rt_rvz_state* st, uint32_t slot) {
    struct rt_rvz_net_cache* cache = &st->net_cache[slot];
#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
    uint32_t i;
    for (i = 0; i < 2u; ++i) {
        uint32_t unused = cache->unused[i];
        while (unused) {
            st->net_test_ahead_misses++;
            unused &= unused - 1u;
        }
        cache->unused[i] = 0;
    }
#endif
    cache->bytes = 0;
}

static void rt_rvz_net_discard(struct rt_rvz_state* st) {
    uint32_t i;
    for (i = 0; i < RT_RVZ_NET_SLOTS; ++i) rt_rvz_net_evict(st, i);
}

static uint32_t rt_rvz_net_room(const struct rt_rvz_state* st) {
    return st->net_slot_bytes ? st->net_slot_bytes : st->stored_bytes;
}

static uint32_t rt_rvz_net_find(const struct rt_rvz_state* st, uint64_t byte, uint32_t size) {
    uint32_t i;
    for (i = 0; i < RT_RVZ_NET_SLOTS; ++i) {
        const struct rt_rvz_net_cache* cache = &st->net_cache[i];
        const uint64_t start = (uint64_t)cache->sector * RT_SECTOR_BYTES;
        if (cache->bytes && byte >= start && byte - start <= cache->bytes &&
            size <= cache->bytes - (uint32_t)(byte - start)) return i;
    }
    return RT_RVZ_NET_SLOTS;
}

/* Exclude the slot whose CPU-owned bytes are still being decoded. Every
 * other slot is independently reusable, including while a stream seeks. */
static uint32_t rt_rvz_net_reserve(struct rt_rvz_state* st, uint32_t protect) {
    const uint32_t room = rt_rvz_net_room(st);
    uint32_t count = room ? st->stored_bytes / room : 1u;
    uint32_t oldest = RT_RVZ_NET_SLOTS;
    uint32_t i;
    if (count > RT_RVZ_NET_SLOTS) count = RT_RVZ_NET_SLOTS;
    for (i = 0; i < count; ++i) {
        if (i == protect) continue;
        if (st->net_cache[i].bytes == 0) return i;
        if (oldest == RT_RVZ_NET_SLOTS ||
            st->net_age - st->net_cache[i].age > st->net_age - st->net_cache[oldest].age) oldest = i;
    }
    return oldest;
}

/* A contiguous read can change size. A stream with gaps must repeat its
 * positive stride twice before we predict it; unrelated seeks start cold.
 * The bounded learning window is eight groups, never a disc-wide guess. */
static void rt_rvz_net_track(struct rt_rvz_state* st, uint64_t start, uint32_t length) {
    uint32_t chosen = RT_RVZ_NET_STREAMS;
    uint32_t oldest = 0;
    uint64_t nearest = ~(uint64_t)0;
    uint64_t window = (uint64_t)st->group_kib * 1024u * 8u;
    uint32_t i;
    for (i = 0; i < RT_RVZ_NET_STREAMS; ++i) {
        const struct rt_rvz_net_stream* stream = &st->net_streams[i];
        if (!stream->age || st->net_age - stream->age > st->net_age - st->net_streams[oldest].age) oldest = i;
        if (!stream->age || start <= stream->start) continue;
        if (start == stream->end || (stream->stride && start - stream->start == stream->stride)) {
            chosen = i;
            break;
        }
        /* A nearby seek may teach a cold stream a stride, but must not
         * replace a continuation that the game has already established. */
        if (stream->reads == 0 && start >= stream->end && start - stream->start <= window &&
            start - stream->end < nearest) {
            nearest = start - stream->end;
            chosen = i;
        }
    }
    if (chosen == RT_RVZ_NET_STREAMS) {
        chosen = oldest;
        st->net_streams[chosen].age = 0;
    }
    {
        struct rt_rvz_net_stream* stream = &st->net_streams[chosen];
        const uint64_t stride = start - stream->start;
        const int follows = stream->age &&
            (start == stream->end || (stride <= 0xFFFFFFFFu && stride == stream->stride));
        st->net_sequential = follows && stream->reads >= 1u;
        if (!follows) stream->reads = 0;
        stream->stride = stream->age && start != stream->end && stride <= window && stride <= 0xFFFFFFFFu
                             ? (uint32_t)stride : 0;
        st->net_stream = chosen;
    }
    st->net_read_start = start;
    st->net_read_end = start + length;
}

/* Word `i` of the table sector held (big endian on the card). */
static uint32_t rt_rvz_entry_word(const struct rt_rvz_state* st, uint32_t i) {
    const uint8_t* p = (const uint8_t*)st->entries + 4u * i;
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* The card sector holding sector `file_sector` of a file, and how many of
 * the file's sectors follow it there. 0 when the file has no such sector. */
static int rt_rvz_locate(const struct rt_rvz_extent* extents, uint32_t count, uint32_t file_sector,
                         uint32_t* device, uint32_t* run) {
    uint32_t lo = 0;
    uint32_t hi = count;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2u;
        if (extents[mid].file_sector + extents[mid].count <= file_sector) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    if (lo >= count || file_sector < extents[lo].file_sector) return 0;
    *device = extents[lo].device_sector + (file_sector - extents[lo].file_sector);
    *run = extents[lo].count - (file_sector - extents[lo].file_sector);
    return 1;
}

/* The group holding the partition data's KiB `kib`: its index, first
 * KiB and size in bytes (the last group of each segment may be short). */
static void rt_rvz_group_of(const struct rt_rvz_state* st, uint32_t kib, uint32_t* group, uint32_t* start_kib,
                            uint32_t* payload) {
    uint32_t end;
    if (kib < st->split_kib) {
        *group = kib / st->group_kib;
        *start_kib = *group * st->group_kib;
        end = st->split_kib;
    } else {
        const uint32_t j = (kib - st->split_kib) / st->group_kib;
        *group = st->first_groups + j;
        *start_kib = st->split_kib + j * st->group_kib;
        end = st->data_kib;
    }
    *payload = (end - *start_kib < st->group_kib ? end - *start_kib : st->group_kib) << 10;
}

static int rt_rvz_fail(struct rt_rvz_state* st, uint32_t code) {
    st->last_error = code;
    return -1;
}

/* The null round trip that starts a read: the completion entry then runs
 * from the IPC interrupt, where every read ends, as with a disc reply. */
static int32_t rt_rvz_null_trip(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record) {
    if (ctx->sdio_fd == 0xFFFFFFFFu) return -1;
#ifdef RT_TARGET_PPC
    if (ctx->sdio_sdhc == RT_SD_D2X) {
        rt_ioctlv_async_fn vfn = (rt_ioctlv_async_fn)(uintptr_t)ctx->ioctlv_async;
        if (vfn == 0) return -1;
        return vfn(ctx->sdio_fd, RT_SDHC_ISINSERTED, 0, 0, record->vec, ctx->complete_entry, record);
    } else {
        rt_ioctl_async_fn fn = (rt_ioctl_async_fn)(uintptr_t)ctx->di_read_entry;
        if (fn == 0) return -1;
        rt_flush_range((uintptr_t)st->status, sizeof(st->status));
        return fn(ctx->sdio_fd, RT_SDIO_GETSTATUS, 0, 0, (uint32_t)(uintptr_t)st->status, 4, ctx->complete_entry,
                  record);
    }
#else
    if (ctx->sdio_sdhc == RT_SD_D2X) {
        if (rt_host_ioctlv_async == 0) return -1;
        return rt_host_ioctlv_async(ctx->sdio_fd, RT_SDHC_ISINSERTED, 0, 0, record->vec, ctx->complete_entry, record);
    }
    if (rt_host_ioctl_async == 0) return -1;
    return rt_host_ioctl_async(ctx->sdio_fd, RT_SDIO_GETSTATUS, 0, 0, (uint32_t)(uintptr_t)st->status, 4,
                               ctx->complete_entry, record);
#endif
}

/* A partition read of an RVZ game, taken whole: nothing reaches the
 * drive. Returns 1 (the hook answers the call). */
static int rt_rvz_on_read(struct rt_context* ctx, struct rt_rvz_state* st, uintptr_t* args, uint32_t* result,
                          uint32_t word_offset, uint32_t length) {
    const int in_window = ctx->virtual_start_words != 0 && word_offset >= ctx->virtual_start_words;
    struct rt_pending* rec = 0;
    uint32_t msr;
    uint32_t busy;
    int count = -1;
    uint32_t covered = 0;
    msr = rt_interrupts_off();
    busy = st->busy;
    if (!busy) st->busy = 1;
    rt_interrupts_restore(msr);
    if (!busy) rec = rt_claim_pending(ctx);
    if (rec == 0) {
        /* The DVD driver issues one read at a time; a second one cannot be
         * served while the cache is being refilled. IOS's own refusal. */
        if (!busy) st->busy = 0;
        st->busy_refusals++;
        st->failures++;
        *result = (uint32_t)-1;
        return 1;
    }
    if (ctx->table != 0) {
        int touched = 0;
        count = rt_split(ctx, (uint64_t)word_offset << 2, length, rec->runs, &covered, &touched);
    }
    if (count < 0) {
        /* No table (or none that answers): all of it is the RVZ's. */
        rec->runs[0].vstart = (uint64_t)word_offset << 2;
        rec->runs[0].length = length;
        rec->runs[0].source = 0;
        rec->runs[0].skip = 0;
        rec->runs[0].kind = RT_KIND_PASSTHROUGH;
        count = 1;
        covered = length;
    }
    if (covered < length) ctx->run_overflow++;
    rec->run_count = (uint32_t)count;
    rec->covered = covered;
    rec->callback = (uint32_t)args[6];
    rec->user_data = (uint32_t)args[7];
    rec->out = (uint32_t)args[4];
    rec->length = length;
    rec->word_offset = word_offset;
    rec->is_virtual = (uint32_t)in_window;
    rec->phase = RT_PHASE_RVZ_START;
    rec->run_index = 0;
    rec->run_done = 0;
    rec->chunk_bytes = 0;
    rec->chunk_skip = 0;
    rec->di_result = RT_DI_SUCCESS;
    /* Train only when a run actually asks for disc bytes. A memory-only
     * replacement must leave every network stream's history alone. */
    st->net_stream = RT_RVZ_NET_STREAMS;
    st->net_sequential = 0;
    if (in_window) ctx->virtual_reads++;
    if (rt_rvz_null_trip(ctx, st, rec) < 0) {
        rec->in_use = 0;
        st->busy = 0;
        st->failures++;
        st->last_error = RT_RVZ_ERR_START;
        *result = (uint32_t)-1;
        return 1;
    }
    ctx->redirected_reads++;
    *result = 0; /* queued, as IOS answers an accepted request */
    return 1;
}

/* A read of the card for the RVZ (its group table, or a group on the
 * card), in `phase`: on /dev/sdio/slot0 it waits for a savegame command
 * as a mod's reads do (rt_issue_sd_chunk), in null round trips that come
 * back as RT_PHASE_RVZ_WAIT. 1: in flight, -1: refused. */
static int rt_rvz_card_read(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record,
                            uint32_t sector, uint32_t sectors, uint32_t target, uint32_t phase) {
    struct rt_fs_state* fs = rt_fs_of(ctx);
    if (rt_card_gated(ctx, fs)) {
        const uint32_t msr = rt_interrupts_off();
        int r;
        if (rt_card_held(ctx, fs) && record->pad_request[0] < RT_SD_CARD_WAITS) {
            record->pad_request[0]++;
            st->wait_sector = sector;
            st->wait_target = target;
            st->wait_how = phase << 16 | sectors;
            record->phase = RT_PHASE_RVZ_WAIT;
            r = rt_sd_wait_trip(ctx, record) < 0 ? -1 : 1;
        } else {
            record->pad_request[0] = 0;
            r = rt_issue_sd_read(ctx, record, 0, sector, sectors, target, phase);
        }
        rt_interrupts_restore(msr);
        return r;
    }
    return rt_issue_sd_read(ctx, record, 0, sector, sectors, target, phase);
}

/* An RVZ on a network share (docs/NETSHARES.md): each piece of a group is
 * one READ on the connection the loader opened, sent and received through
 * IOS's /dev/net/ip/top like the card's reads, from the IPC interrupt.
 * The request numbers and vector layouts are IOS's (libogc's net_send and
 * net_recv send the same). */
#define RT_NET_RECVFROM 12u
#define RT_NET_SENDTO 13u
#define RT_NET_POLL 11u
#define RT_NET_POLLIN 0x0003u
#define RT_NET_POLLOUT 0x0008u
#define RT_NET_POLLHUP 0x0040u
#define RT_NET_POLL_FAILED 0x00E0u /* POLLERR | POLLHUP | POLLNVAL */
/* IOS waits in an async timed POLL before every send/receive. Each wait
 * gets only the READ's remaining time, so silence costs one pending poll,
 * not repeated IPC calls. Keep per-call nonblocking flag 4 and raw EAGAIN
 * -6 (before libogc's errno conversion): a spurious readiness notification
 * polls again instead of hanging in send/recv or retrying them in a loop.
 * libogc's network_wii.c / headers and Dolphin's IOS/Network/IP/Top.cpp
 * document the layout and behavior. Only completed calls can end a READ,
 * so IOS cannot still be writing into its buffers after a disc error. */
#define RT_NET_MSG_NONBLOCK 4u
#define RT_NET_EAGAIN (-6)

/* A network failure: the connection may be out of step with its replies,
 * so every read after this one fails at once (a disc error to the game)
 * rather than taking another reply's bytes for its own. Out of line: LTO
 * inlined it at every one of its calls, which cost the RVZ runtime more
 * of its MEM1 cap than one call each (tools/check_ingame_mem1.py). */
__attribute__((noinline))
static int rt_rvz_net_broke(struct rt_rvz_state* st, int32_t why) {
    st->net_broken = 1;
    rt_rvz_net_discard(st);
    st->net_last = why;
    return rt_rvz_fail(st, RT_RVZ_ERR_NET);
}

/* IOS refused the submission, so it will not call back or touch the
 * buffers. Until any request bytes were sent, the socket is still in step.
 * A refusal partway through an exchange cannot safely abandon its reply. */
static int rt_rvz_net_refused(struct rt_rvz_state* st, int32_t why) {
    if (st->net_sent != 0) return rt_rvz_net_broke(st, why);
    /* The server never saw this ID. Reuse it, rather than consume SMB's
     * granted message-number window on repeated local IPC refusals. */
    if (st->net.protocol == RTNET_SMB2) st->net.message_id = st->net.expect_id;
    else st->net.xid = (uint32_t)st->net.expect_id;
    st->net_last = why;
    return rt_rvz_fail(st, RT_RVZ_ERR_NET);
}

/* POLL (ioctl 11): input is an 8-byte big-endian millisecond timeout
 * (high word 0, low word remaining ms); output is an in/out pollsd array,
 * each entry three 32-bit words: socket, events, revents. Its byte length
 * gives the entry count. Both buffers must outlive the async request. */
static int rt_rvz_net_poll(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record,
                           uint32_t events) {
    const uint32_t elapsed = rt_rvz_ticks() - st->net_start_ticks;
    uint32_t remaining_ticks;
    int32_t queued;
    if (elapsed >= RT_RVZ_NET_READ_TICKS) return rt_rvz_net_broke(st, RTNET_ERR_TIMEOUT);
    remaining_ticks = RT_RVZ_NET_READ_TICKS - elapsed;
    st->net_params[0] = 0;
    /* Round up so even the final fraction of a millisecond waits at least 1 ms. */
    st->net_params[1] = (remaining_ticks + 60749u) / 60750u;
    st->net_poll_events = events;
    st->net_poll[0] = (uint32_t)st->net.socket;
    st->net_poll[1] = events;
    st->net_poll[2] = 0;
    rt_flush_range((uintptr_t)st->net_params, 8);
    rt_flush_range((uintptr_t)st->net_poll, sizeof(st->net_poll));
    record->phase = RT_PHASE_NET_POLL;
#ifdef RT_TARGET_PPC
    {
        rt_ioctl_async_fn fn = (rt_ioctl_async_fn)(uintptr_t)ctx->di_read_entry;
        queued = fn == 0 ? -1 : fn(st->net_fd, RT_NET_POLL, st->net_params, 8,
                                    (uint32_t)(uintptr_t)st->net_poll, 12, ctx->complete_entry, record);
    }
#else
    queued = ctx->di_read_entry == 0 || rt_host_ioctl_async == 0 ? -1
        : rt_host_ioctl_async(st->net_fd, RT_NET_POLL, st->net_params, 8,
                               (uint32_t)(uintptr_t)st->net_poll, 12, ctx->complete_entry, record);
#endif
    if (queued < 0) return rt_rvz_net_refused(st, queued);
    return 1;
}

/* Sends the rest of the request. 1: in flight. */
static int rt_rvz_net_send(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record) {
    int32_t queued;
    st->net_params[0] = (uint32_t)st->net.socket;
    st->net_params[1] = RT_NET_MSG_NONBLOCK;
    st->net_params[2] = 0; /* no destination: the socket is connected */
    record->vec[0].data = (uint32_t)(uintptr_t)(st->net_request + st->net_sent);
    record->vec[0].len = st->net_request_len - st->net_sent;
    record->vec[1].data = (uint32_t)(uintptr_t)st->net_params;
    record->vec[1].len = sizeof(st->net_params);
    rt_flush_range((uintptr_t)st->net_request, sizeof(st->net_request));
    rt_flush_range((uintptr_t)st->net_params, sizeof(st->net_params));
    rt_flush_range((uintptr_t)record->vec, sizeof(record->vec));
    record->phase = RT_PHASE_NET_SEND;
    queued = rt_ioctlv_async_counts(ctx, record, st->net_fd, RT_NET_SENDTO, 2, 0);
    if (queued < 0) return rt_rvz_net_refused(st, queued);
    return 1;
}

/* Receives the next part of the reply where rtnet says. 1: in flight. */
static int rt_rvz_net_recv(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record) {
    uintptr_t where = 0;
    uint32_t len = 0;
    if (rtnet_next(&st->net, &where, &len) != RTNET_MORE || len == 0) return rt_rvz_net_broke(st, RTNET_ERR_STATE);
    st->net_params[0] = (uint32_t)st->net.socket;
    st->net_params[1] = RT_NET_MSG_NONBLOCK;
    record->vec[0].data = (uint32_t)(uintptr_t)st->net_params;
    record->vec[0].len = 8;
    record->vec[1].data = (uint32_t)where;
    record->vec[1].len = len;
    record->vec[2].data = 0; /* no sender's address wanted */
    record->vec[2].len = 0;
    rt_flush_range((uintptr_t)st->net_params, sizeof(st->net_params));
    rt_flush_range((uintptr_t)record->vec, sizeof(record->vec));
    rt_flush_range(where, len); /* no stale lines over what IOS writes */
    record->phase = RT_PHASE_NET_RECV;
    st->net_recvs++;
    if (rt_ioctlv_async_counts(ctx, record, st->net_fd, RT_NET_RECVFROM, 1, 2) < 0) {
        return rt_rvz_net_broke(st, -1);
    }
    return 1;
}

/* Starts the READ of the group's next piece: at most what the server
 * takes (64 KiB, or less for an SMB server's MaxReadSize), and never past
 * the end of the file. 1: in flight. */
static int rt_rvz_net_fetch(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record) {
    const uint64_t offset = ((uint64_t)st->fetch_file_sector + st->fetch_done) * RT_SECTOR_BYTES;
    uint32_t sectors = st->fetch_sectors - st->fetch_done;
    uint32_t bytes;
    if (st->net_broken) return rt_rvz_fail(st, RT_RVZ_ERR_NET);
    if (offset >= st->net_file_bytes) return rt_rvz_fail(st, RT_RVZ_ERR_EXTENT);
    if (st->net_max_read < RT_SECTOR_BYTES || st->net_max_read > RTNET_MAX_READ) {
        return rt_rvz_net_broke(st, RTNET_ERR_STATE);
    }
    if (sectors > st->net_max_read / RT_SECTOR_BYTES) sectors = st->net_max_read / RT_SECTOR_BYTES;
    bytes = sectors * RT_SECTOR_BYTES;
    if (st->net_file_bytes - offset < bytes) bytes = (uint32_t)(st->net_file_bytes - offset);
    st->fetch_last = sectors;
    st->net_want = bytes;
    /* No request: out of bounds, or the signing code can't run, when this
     * call sets net.status to RTNET_ERR_SIGN_CODE (rtnet.h); either way the
     * game gets a read error, as for a broken connection, and net_last
     * says which. Set here first, so no earlier READ's status is taken for
     * this one's (a READ that goes out sets it to 0). */
    st->net.status = (uint32_t)RTNET_ERR_STATE;
    st->net_request_len = rtnet_begin_read(&st->net, offset, bytes,
                                           st->fetch_target + st->fetch_done * RT_SECTOR_BYTES, st->net_request);
    if (st->net_request_len == 0) return rt_rvz_net_broke(st, (int32_t)st->net.status);
    st->net_sent = 0;
    st->net_start_ticks = rt_rvz_ticks();
    st->sd_requests++;
    if (!st->net_ahead) rt_rvz_net_wait(st, 1);
    /* A speculative first send is nonblocking too. Queue it before CPU
     * decoding, without needing a poll completion to get it onto the wire. */
    if (st->net_ahead) return rt_rvz_net_send(ctx, st, record);
    return rt_rvz_net_poll(ctx, st, record, RT_NET_POLLOUT);
}

/* A poll, send or receive came back with `result`. 1: the next one is in
 * flight; 0: the piece has all landed; -1: the read fails. */
static int rt_rvz_net_step(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record,
                           int32_t result) {
    int r;
    /* Unsigned subtraction also works across the low time-base word's
     * wrap. Progress and SMB interim replies do not restart the deadline. */
    if (rt_rvz_ticks() - st->net_start_ticks >= RT_RVZ_NET_READ_TICKS) {
        return rt_rvz_net_broke(st, RTNET_ERR_TIMEOUT);
    }
    if (record->phase == RT_PHASE_NET_POLL) {
        if (result < 0) return rt_rvz_net_broke(st, result);
        /* Ready wins over an error or hang-up in the same answer: the last
         * of a reply can arrive with the close, and the receive then hands
         * over what is left (or reports the end) itself. */
        if (result > 0 && (st->net_poll[2] & st->net_poll_events) != 0) {
            return st->net_poll_events == RT_NET_POLLOUT ? rt_rvz_net_send(ctx, st, record)
                                                         : rt_rvz_net_recv(ctx, st, record);
        }
        /* A hang-up alone while waiting for the reply: the share may have
         * closed right after sending the rest of it, which can still be
         * waiting here. The receive hands it over, or returns 0 at the end. */
        if (result > 0 && st->net_poll_events == RT_NET_POLLIN &&
            (st->net_poll[2] & RT_NET_POLL_FAILED) == RT_NET_POLLHUP) {
            return rt_rvz_net_recv(ctx, st, record);
        }
        if ((st->net_poll[2] & RT_NET_POLL_FAILED) != 0) return rt_rvz_net_broke(st, RTNET_ERR_CLOSED);
        return rt_rvz_net_poll(ctx, st, record, st->net_poll_events);
    }
    if (result == RT_NET_EAGAIN) {
        const uint32_t events = record->phase == RT_PHASE_NET_SEND ? RT_NET_POLLOUT : RT_NET_POLLIN;
        /* Nothing to hand over after a hang-up: the socket is closed, and
         * polling it again would only report the hang-up again. */
        if ((st->net_poll[2] & RT_NET_POLLHUP) != 0) return rt_rvz_net_broke(st, RTNET_ERR_CLOSED);
        return rt_rvz_net_poll(ctx, st, record, events);
    }
    if (result < 0) return rt_rvz_net_broke(st, result);
    if (record->phase == RT_PHASE_NET_SEND) {
        if (result == 0) return rt_rvz_net_broke(st, RTNET_ERR_CLOSED);
        st->net_sent += (uint32_t)result;
        if (st->net_sent > st->net_request_len) return rt_rvz_net_broke(st, RTNET_ERR_SIZE);
#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
        if (st->net_sent == st->net_request_len) {
            st->net_test_reads++;
            if (st->net_ahead) st->net_test_ahead_reads++;
        }
#endif
        const uint32_t events = st->net_sent < st->net_request_len ? RT_NET_POLLOUT : RT_NET_POLLIN;
        return rt_rvz_net_poll(ctx, st, record, events);
    }
    {
        const uint32_t previous = st->net.got;
        r = rtnet_received(&st->net, (uint32_t)result);
#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
        st->net_test_bytes += st->net.got - previous;
#else
        (void)previous;
#endif
    }
    if (r == RTNET_MORE) return rt_rvz_net_poll(ctx, st, record, RT_NET_POLLIN);
    if (r != RTNET_DONE) {
        st->net_status = st->net.status;
        return rt_rvz_net_broke(st, r);
    }
    st->net_reads++;
    if (st->net.got == st->net_want) return 0;
    /* A server may send fewer bytes than asked without being at the end
     * of the file (RFC 7530 16.25; one that caps reads below 64 KiB): the
     * whole sectors that came count as the piece, and the next READ asks
     * for the rest. Less than a sector is no progress at all. */
    if (st->net.got < RT_SECTOR_BYTES) return rt_rvz_net_broke(st, RTNET_ERR_SIZE);
    st->fetch_last = st->net.got / RT_SECTOR_BYTES;
    return 0;
}

/* Issues the next piece of the group being fetched. 1: in flight. */
static int rt_rvz_fetch_piece(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record) {
    uint32_t device = 0;
    uint32_t run = 0;
    uint32_t n = st->fetch_sectors - st->fetch_done;
    if (st->on_net) return rt_rvz_net_fetch(ctx, st, record);
    if (!rt_rvz_locate(st->extents, st->extent_count, st->fetch_file_sector + st->fetch_done, &device, &run)) {
        return rt_rvz_fail(st, RT_RVZ_ERR_EXTENT);
    }
    if (n > run) n = run;
    if (n > RT_RVZ_REQUEST_SECTORS) n = RT_RVZ_REQUEST_SECTORS;
    if (st->on_usb != 0 && n > RT_RVZ_USB_REQUEST_SECTORS) n = RT_RVZ_USB_REQUEST_SECTORS;
    st->fetch_last = n;
    st->sd_requests++;
    if ((st->on_usb != 0 ? rt_issue_sd_read(ctx, record, 1, device, n,
                                            st->fetch_target + st->fetch_done * RT_SECTOR_BYTES,
                                            RT_PHASE_RVZ_GROUP)
                         : rt_rvz_card_read(ctx, st, record, device, n,
                                            st->fetch_target + st->fetch_done * RT_SECTOR_BYTES,
                                            RT_PHASE_RVZ_GROUP)) < 0) {
        return rt_rvz_fail(st, RT_RVZ_ERR_SD);
    }
    return 1;
}

/* Bound the work spent on a prediction. Most replaced groups need one
 * lookup; unusually fragmented overlays can simply forgo this shortcut. */
static int rt_rvz_net_replaced(const struct rt_context* ctx, uint64_t start, uint32_t length) {
    uint32_t i;
    if (ctx->table == 0) return 0;
    for (i = 0; i < RT_MAX_RUNS && length != 0; ++i) {
        rt_run run;
        uint32_t count = 0;
        const int rc = rt_lookup((const rt_header*)(uintptr_t)ctx->table, start, length, &run, 1, &count);
        if ((rc != RT_OK && rc != RT_ERR_RUNS) || count != 1 || run.length == 0 ||
            run.kind == RT_KIND_PASSTHROUGH || run.kind == RT_KIND_DISC) return 0;
        start += run.length;
        length -= (uint32_t)run.length;
    }
    return length == 0;
}

/* Extend a transformed group's fetch over adjacent groups that this run
 * already asks for. The stored buffer keeps their bytes while each group
 * is decoded into the separate group buffer. Never read another table
 * sector just to batch or cross a hole in a WBFS. The caller supplies the
 * run's end, or the partition's end for a confirmed sequential stream. */
static void rt_rvz_net_batch(const struct rt_context* ctx, struct rt_rvz_state* st, uint32_t group,
                              uint32_t start_kib, uint32_t payload, uint64_t requested_end, uint32_t room) {
    uint32_t next_group = group + 1u;
    uint32_t next_start_kib = start_kib + (payload >> 10);
    const uint64_t first_byte = (uint64_t)st->fetch_file_sector * RT_SECTOR_BYTES;
    uint64_t end_byte = (uint64_t)st->fetch_word0 * 4u + (st->fetch_word1 & RT_RVZ_SIZE_MASK);
    uint32_t limit = room;
    if (limit > st->net_max_read) limit = st->net_max_read;
    while (next_group < st->group_count && next_start_kib < st->data_kib &&
           ((uint64_t)next_start_kib << 10) < requested_end &&
           next_group / RT_RVZ_ENTRIES_PER_SECTOR == st->entry_sector) {
        const uint32_t slot = next_group % RT_RVZ_ENTRIES_PER_SECTOR;
        const uint32_t word0 = rt_rvz_entry_word(st, 2u * slot);
        const uint32_t word1 = rt_rvz_entry_word(st, 2u * slot + 1u);
        const uint32_t size = word1 & RT_RVZ_SIZE_MASK;
        const uint64_t byte = (uint64_t)word0 * 4u;
        const uint64_t next_end = byte + size;
        uint32_t mapped_group;
        uint32_t mapped_start;
        uint32_t next_payload;
        uint32_t sectors;
        if (rt_rvz_net_find(st, byte, size) != RT_RVZ_NET_SLOTS ||
            size == 0 || !(word1 & (RT_RVZ_COMPRESSED | RT_RVZ_ENCRYPTED)) ||
            byte != ((end_byte + 3u) & ~(uint64_t)3u) || next_end > st->net_file_bytes ||
            next_end - first_byte > limit) break;
        sectors = (uint32_t)((next_end - first_byte + RT_SECTOR_BYTES - 1u) / RT_SECTOR_BYTES);
        if (sectors > limit / RT_SECTOR_BYTES) break;
        rt_rvz_group_of(st, next_start_kib, &mapped_group, &mapped_start, &next_payload);
        if (mapped_group != next_group || mapped_start != next_start_kib || next_payload == 0) break;
        if (rt_rvz_net_replaced(ctx, (uint64_t)next_start_kib << 10, next_payload)) break;
        st->fetch_sectors = sectors;
        end_byte = next_end;
        next_start_kib += next_payload >> 10;
        next_group++;
    }
}

static int rt_rvz_decode(struct rt_rvz_state* st, uint32_t group, uint32_t word1,
                          uint32_t target, uint32_t skip);

/* Predict only the active stream. Never bring in a table sector for a
 * guess, and never repeat a group already resident in any stored slot. */
static void rt_rvz_net_ahead(struct rt_context* ctx, struct rt_rvz_state* st, uint32_t protect) {
    const struct rt_rvz_net_stream* stream;
    uint64_t at = st->net_read_end;
    uint64_t requested_end;
    uint32_t group;
    uint32_t start_kib;
    uint32_t payload;
    uint32_t word0 = 0;
    uint32_t word1 = 0;
    uint32_t size = 0;
    uint32_t sectors;
    uint32_t slot;
    uint32_t room = rt_rvz_net_room(st);
    uint64_t byte = 0;
    struct rt_pending* ahead;
    if (!st->on_net || st->net_stream >= RT_RVZ_NET_STREAMS ||
        !st->net_sequential || st->net_broken || st->net_ahead) return;
    stream = &st->net_streams[st->net_stream];
    if (stream->stride && st->net_read_start + stream->stride > at) at = st->net_read_start + stream->stride;
    requested_end = at + (st->net_read_end - st->net_read_start);
    if (at == st->net_read_end) {
        const uint64_t decoded_end = ((uint64_t)st->cached_start_kib << 10) + st->cached_payload;
        if (at <= decoded_end && decoded_end - at <= 0x4000u && requested_end <= decoded_end) {
            requested_end = decoded_end + 1u;
        }
    }
    while (at < requested_end && (at >> 10) < st->data_kib) {
        rt_rvz_group_of(st, (uint32_t)(at >> 10), &group, &start_kib, &payload);
        if (group >= st->group_count || payload == 0 ||
            group / RT_RVZ_ENTRIES_PER_SECTOR != st->entry_sector) return;
        if (rt_rvz_net_replaced(ctx, (uint64_t)start_kib << 10, payload)) {
            at = ((uint64_t)start_kib << 10) + payload;
            continue;
        }
        word0 = rt_rvz_entry_word(st, 2u * (group % RT_RVZ_ENTRIES_PER_SECTOR));
        word1 = rt_rvz_entry_word(st, 2u * (group % RT_RVZ_ENTRIES_PER_SECTOR) + 1u);
        size = word1 & RT_RVZ_SIZE_MASK;
        byte = (uint64_t)word0 * 4u;
        if (byte + size > st->net_file_bytes) return;
        if (group != st->cached_group) {
            if (size == 0) return;
            if (rt_rvz_net_find(st, byte, size) == RT_RVZ_NET_SLOTS) break;
        }
        at = ((uint64_t)start_kib << 10) + payload;
    }
    if (at >= requested_end || (at >> 10) >= st->data_kib) return;
    if (at == st->net_read_end || !stream->stride || stream->stride <= st->net_read_end - st->net_read_start) {
        requested_end = (uint64_t)st->data_kib << 10;
        if ((word1 & RT_RVZ_ENCRYPTED) && st->net_read_end - st->net_read_start <= RT_CLUSTER_DATA_BYTES &&
            room > RT_CLUSTER_BYTES) room = RT_CLUSTER_BYTES;
    }
    sectors = ((uint32_t)(byte % RT_SECTOR_BYTES) + size + RT_SECTOR_BYTES - 1u) / RT_SECTOR_BYTES;
    if (sectors > room / RT_SECTOR_BYTES || sectors > st->net_max_read / RT_SECTOR_BYTES) return;
    slot = rt_rvz_net_reserve(st, protect);
    if (slot == RT_RVZ_NET_SLOTS) return;
    ahead = rt_claim_pending(ctx);
    if (ahead == 0) return;
    rt_rvz_net_evict(st, slot);
    st->net_slot = slot;
    st->fetch_group = group;
    st->fetch_word0 = word0;
    st->fetch_word1 = word1;
    st->fetch_file_sector = (uint32_t)(byte / RT_SECTOR_BYTES);
    st->fetch_sectors = sectors;
    st->fetch_done = 0;
    st->fetch_skip = (uint32_t)(byte % RT_SECTOR_BYTES);
    st->fetch_target = st->stored_buffer + slot * rt_rvz_net_room(st);
    rt_rvz_net_batch(ctx, st, group, start_kib, payload, requested_end, room);
    st->net_ahead = (uint32_t)(ahead - ctx->pending) + 1u;
    if (rt_rvz_net_fetch(ctx, st, ahead) < 0) {
        ahead->in_use = 0;
        st->net_ahead = 0;
    }
}

static int rt_rvz_decode_ready(struct rt_context* ctx, struct rt_rvz_state* st,
                                uint32_t group, uint32_t word1, uint32_t target, uint32_t skip) {
    const uint64_t group_end = ((uint64_t)st->cached_start_kib << 10) + st->cached_payload;
    if (st->on_net && st->net_read_end <= group_end) {
        const uint32_t word0 = rt_rvz_entry_word(st, 2u * (group % RT_RVZ_ENTRIES_PER_SECTOR));
        const uint32_t slot = rt_rvz_net_find(st, (uint64_t)word0 * 4u, word1 & RT_RVZ_SIZE_MASK);
        /* Start the next transfer while AES/Zstandard consumes this slot.
         * The transport may replace fetch_*; decode keeps its own arguments. */
        rt_rvz_net_ahead(ctx, st, slot);
    }
    return rt_rvz_decode(st, group, word1, target, skip);
}

/* Makes `group` (entry in the held table sector) the cached one: at once
 * for a group of zeros, else by fetching its stored bytes (1: in flight). */
static int rt_rvz_begin_group(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record,
                              uint32_t group, uint32_t start_kib, uint32_t payload, uint64_t requested_end) {
    const uint32_t slot = group % RT_RVZ_ENTRIES_PER_SECTOR;
    const uint32_t word0 = rt_rvz_entry_word(st, 2u * slot);
    const uint32_t word1 = rt_rvz_entry_word(st, 2u * slot + 1u);
    const uint32_t size = word1 & RT_RVZ_SIZE_MASK;
    uint64_t byte;
    uint32_t skip;
    st->cached_group = RT_RVZ_NO_GROUP; /* the buffers are about to change */
    st->cached_start_kib = start_kib;
    st->cached_payload = payload;
    if (size == 0) {
        /* Every byte zero, no exceptions (docs/RVZ.md: rvz_group_t). */
        st->cached_data = 0;
        st->cached_bytes = 0;
        st->cached_skip = 0;
        st->cached_packed = 0;
        st->cached_group = group;
        return 0;
    }
    byte = (uint64_t)word0 * 4u;
    /* A share's file has an exact length: a group whose stored bytes end
     * past it would decode from whatever the buffer held before. */
    if (st->on_net && byte + size > st->net_file_bytes) return rt_rvz_fail(st, RT_RVZ_ERR_EXTENT);
    skip = (uint32_t)(byte % RT_SECTOR_BYTES);
    if (st->on_net) {
        const uint32_t index = rt_rvz_net_find(st, byte, size);
        if (st->net_broken) return rt_rvz_fail(st, RT_RVZ_ERR_NET);
        if (index != RT_RVZ_NET_SLOTS) {
            struct rt_rvz_net_cache* cache = &st->net_cache[index];
            const uint32_t cached_skip = (uint32_t)(byte - (uint64_t)cache->sector * RT_SECTOR_BYTES);
            cache->age = ++st->net_age;
#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
            /* Unsigned: a group before first_group wraps to a large value. */
            const uint32_t relative = group - cache->first_group;
            if (relative < 64u) {
                const uint32_t bit = 1u << (relative % 32u);
                if (cache->unused[relative / 32u] & bit) {
                    st->net_test_ahead_hits++;
                    cache->unused[relative / 32u] &= ~bit;
                }
            }
#endif
            /* fetch_* and the IPC buffers still belong to read-ahead.
             * Decode a retained slot without changing either of them. */
            return rt_rvz_decode_ready(ctx, st, group, word1, cache->target, cached_skip);
        }
    }
    st->fetch_group = group;
    st->fetch_word0 = word0;
    st->fetch_word1 = word1;
    st->fetch_file_sector = (uint32_t)(byte / RT_SECTOR_BYTES);
    st->fetch_sectors = (skip + size + RT_SECTOR_BYTES - 1u) / RT_SECTOR_BYTES;
    st->fetch_done = 0;
    st->fetch_skip = skip;
    {
        /* A compressed group or encrypted clusters land in the stored
         * buffer and are decoded or decrypted into the group buffer. */
        const int transformed = (word1 & (RT_RVZ_COMPRESSED | RT_RVZ_ENCRYPTED)) != 0;
        const uint32_t slot_room = rt_rvz_net_room(st);
        const int use_stored = transformed || (st->on_net && st->fetch_sectors <= slot_room / RT_SECTOR_BYTES);
        const uint32_t room = use_stored ? slot_room : st->group_bytes;
        if (size > room || st->fetch_sectors * RT_SECTOR_BYTES > room) return rt_rvz_fail(st, RT_RVZ_ERR_TOO_BIG);
        st->fetch_target = use_stored ? st->stored_buffer : st->group_buffer;
        if (st->on_net) {
            const uint32_t index = rt_rvz_net_reserve(st, RT_RVZ_NET_SLOTS);
            if (index == RT_RVZ_NET_SLOTS) return rt_rvz_fail(st, RT_RVZ_ERR_TOO_BIG);
            rt_rvz_net_evict(st, index);
            st->net_slot = index;
            if (use_stored) st->fetch_target = st->stored_buffer + index * slot_room;
            if (transformed) rt_rvz_net_batch(ctx, st, group, start_kib, payload, requested_end, room);
        }
    }
    return rt_rvz_fetch_piece(ctx, st, record);
}

/* An ISO's or WBFS's clusters have landed: each cluster's 0x7C00 bytes of
 * data, decrypted with the title key and the IV at 0x3D0 of its (still
 * encrypted) hash block (riftwii/wiicrypt.hpp), go back to back into the
 * group buffer. The hashes are not checked, as the game never reads them. */
static int rt_rvz_decrypt(struct rt_rvz_state* st, uint32_t group, uint32_t word1,
                           uint32_t target, uint32_t skip) {
    const uint32_t size = word1 & RT_RVZ_SIZE_MASK;
    const uint32_t clusters = size / RT_CLUSTER_BYTES;
    const uint8_t* stored = (const uint8_t*)(uintptr_t)target + skip;
    uint8_t* data = (uint8_t*)(uintptr_t)st->group_buffer;
    uint32_t c;
    uint32_t t0;
    if (size % RT_CLUSTER_BYTES != 0 || clusters * RT_CLUSTER_DATA_BYTES > st->group_bytes ||
        clusters * RT_CLUSTER_DATA_BYTES < st->cached_payload || st->dctx_bytes < RTAES_WORKSPACE_BYTES) {
        return rt_rvz_fail(st, RT_RVZ_ERR_DATA);
    }
    if (st->dctx == 0) {
        rtaes_setup((struct rtaes*)(uintptr_t)st->dctx_buffer, st->title_key);
        st->dctx = st->dctx_buffer;
    }
    t0 = rt_rvz_ticks();
    for (c = 0; c < clusters; ++c) {
        const uint8_t* cluster = stored + c * RT_CLUSTER_BYTES;
        rtaes_cbc_decrypt((const struct rtaes*)(uintptr_t)st->dctx, cluster + RT_CLUSTER_IV_AT,
                          cluster + RT_CLUSTER_HASH_BYTES, data + c * RT_CLUSTER_DATA_BYTES, RT_CLUSTER_DATA_BYTES);
    }
    st->decode_ticks += rt_rvz_ticks() - t0;
    st->cached_data = (uint32_t)(uintptr_t)data;
    st->cached_bytes = clusters * RT_CLUSTER_DATA_BYTES;
    st->cached_skip = 0;
    st->cached_packed = 0;
    st->cached_group = group;
    st->groups_loaded++;
    return 0;
}

/* The fetched group's stored bytes have all landed: decode them. */
static int rt_rvz_decode(struct rt_rvz_state* st, uint32_t group, uint32_t word1,
                          uint32_t target, uint32_t skip) {
    const uint32_t size = word1 & RT_RVZ_SIZE_MASK;
    const int compressed = (word1 & RT_RVZ_COMPRESSED) != 0;
    const uint8_t* data;
    uint32_t bytes;
    uint32_t lists = 0;
    if (word1 & RT_RVZ_ENCRYPTED) return rt_rvz_decrypt(st, group, word1, target, skip);
    if (compressed) {
        uint32_t t0;
        int32_t got;
        if (st->dctx == 0) st->dctx = rt_zstd_init(st->dctx_buffer, st->dctx_bytes);
        if (st->dctx == 0) return rt_rvz_fail(st, RT_RVZ_ERR_DECODER);
        t0 = rt_rvz_ticks();
        got = rt_zstd_decode(st->dctx, (uint8_t*)(uintptr_t)st->group_buffer, st->group_bytes,
                             (const uint8_t*)(uintptr_t)target + skip, size);
        st->decode_ticks += rt_rvz_ticks() - t0;
        if (got < 0) return rt_rvz_fail(st, RT_RVZ_ERR_DECODE);
        data = (const uint8_t*)(uintptr_t)st->group_buffer;
        bytes = (uint32_t)got;
    } else {
        /* Speculative raw groups land in stored_buffer too. Keep the
         * decoded cache independent before the next fetch reuses it. */
        if (target != st->group_buffer) {
            if (size > st->group_bytes) return rt_rvz_fail(st, RT_RVZ_ERR_TOO_BIG);
            rt_copy((uint8_t*)(uintptr_t)st->group_buffer,
                      (const uint8_t*)(uintptr_t)target + skip, size);
            data = (const uint8_t*)(uintptr_t)st->group_buffer;
        } else {
            data = (const uint8_t*)(uintptr_t)target + skip;
        }
        bytes = size;
    }
    /* Groups stored as they are pad their exception lists to 4 bytes. */
    if (rtrvz_exception_bytes(data, bytes, st->lists, !compressed, &lists) != RTRVZ_OK) {
        return rt_rvz_fail(st, RT_RVZ_ERR_LISTS);
    }
    if (!(word1 & RT_RVZ_PACKED) && bytes - lists < st->cached_payload) {
        return rt_rvz_fail(st, RT_RVZ_ERR_DATA);
    }
    st->cached_data = (uint32_t)(uintptr_t)data;
    st->cached_bytes = bytes;
    st->cached_skip = lists;
    st->cached_packed = (word1 & RT_RVZ_PACKED) != 0;
    st->cached_group = group;
    st->groups_loaded++;
    return 0;
}

/* Copies bytes [within, within + n) of the cached group's data to dst. */
static int rt_rvz_copy(struct rt_rvz_state* st, uint32_t within, uint8_t* dst, uint32_t n) {
    const uint8_t* data = (const uint8_t*)(uintptr_t)st->cached_data + st->cached_skip;
    const uint32_t available = st->cached_bytes - st->cached_skip;
    if (st->cached_data == 0) {
        rt_zero(dst, n);
        return 0;
    }
    if (st->cached_packed) {
        if (rtrvz_unpack(data, available, (uint64_t)st->cached_start_kib << 10, within, dst, n, &st->junk) !=
            RTRVZ_OK) {
            return rt_rvz_fail(st, RT_RVZ_ERR_DATA);
        }
        return 0;
    }
    if (within > available || n > available - within) return rt_rvz_fail(st, RT_RVZ_ERR_DATA);
    rt_copy(dst, data + within, n);
    return 0;
}

/* Serves the current run from the RVZ as far as the cache reaches.
 * 1: a request is in flight; 0: the run is done; -1: it failed. */
static int rt_rvz_serve_run(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record) {
    const rt_run* run = &record->runs[record->run_index];
    const uint64_t base = run->kind == RT_KIND_DISC ? run->source : run->vstart;
    if (st->on_net && st->net_stream == RT_RVZ_NET_STREAMS) {
        rt_rvz_net_track(st, (uint64_t)record->word_offset << 2, record->length);
    }
    while (record->run_done < run->length) {
        const uint64_t at = base + record->run_done;
        uint8_t* dst = rt_run_destination(record, run) + record->run_done;
        uint32_t within;
        uint32_t group = 0;
        uint32_t start_kib = 0;
        uint32_t payload = 0;
        uint32_t n;
        if ((at >> 10) >= st->data_kib) {
            /* Past the partition's data: the drive's own refusal. */
            st->past_end++;
            return rt_rvz_fail(st, RT_RVZ_ERR_PAST_END);
        }
        rt_rvz_group_of(st, (uint32_t)(at >> 10), &group, &start_kib, &payload);
        within = (uint32_t)(at - ((uint64_t)start_kib << 10));
        if (group >= st->group_count || payload == 0) return rt_rvz_fail(st, RT_RVZ_ERR_ENTRY);
        if (st->cached_group != group) {
            const uint32_t sector = group / RT_RVZ_ENTRIES_PER_SECTOR;
            int rc;
            if (st->net_ahead) {
                int retained = 0;
                if (st->entry_sector == sector) {
                    const uint32_t slot = group % RT_RVZ_ENTRIES_PER_SECTOR;
                    const uint64_t byte = (uint64_t)rt_rvz_entry_word(st, 2u * slot) * 4u;
                    const uint32_t size = rt_rvz_entry_word(st, 2u * slot + 1u) & RT_RVZ_SIZE_MASK;
                    retained = size == 0 || rt_rvz_net_find(st, byte, size) != RT_RVZ_NET_SLOTS;
                }
                if (!retained) {
                    /* Only the transport and the shared table must wait.
                     * Decoded bytes and complete stored slots are CPU-owned. */
                    st->net_waiter = (uint32_t)(record - ctx->pending) + 1u;
                    record->phase = RT_PHASE_SD_WAIT;
                    rt_rvz_net_wait(st, 1);
                    return 1;
                }
            }
            if (st->entry_sector != sector) {
                uint32_t device = 0;
                uint32_t contiguous = 0;
                if (!rt_rvz_locate(rt_rvz_table_extents(st), st->table_extent_count, st->table_sector + sector, &device,
                                   &contiguous)) {
                    return rt_rvz_fail(st, RT_RVZ_ERR_EXTENT);
                }
                st->entry_sector = RT_RVZ_NO_GROUP;
                st->want_entry_sector = sector;
                st->entry_loads++;
                st->sd_requests++;
                if (rt_rvz_card_read(ctx, st, record, device, 1, (uint32_t)(uintptr_t)st->entries,
                                     RT_PHASE_RVZ_ENTRY) < 0) {
                    return rt_rvz_fail(st, RT_RVZ_ERR_SD);
                }
                return 1;
            }
            rc = rt_rvz_begin_group(ctx, st, record, group, start_kib, payload, base + run->length);
            if (rc != 0) return rc;
        }
        n = (uint32_t)(run->length - record->run_done);
        if (n > payload - within) n = payload - within;
        if (rt_rvz_copy(st, within, dst, n) < 0) return -1;
        rt_flush_range((uintptr_t)dst, n);
        record->run_done += n;
    }
    return 0;
}

/* A piece of the group being fetched has landed: the next piece (1: in
 * flight), or the group decoded (0), or -1. */
static int rt_rvz_piece_landed(struct rt_context* ctx, struct rt_rvz_state* st, struct rt_pending* record) {
    const uint32_t group = st->fetch_group;
    const uint32_t word1 = st->fetch_word1;
    const uint32_t target = st->fetch_target;
    const uint32_t skip = st->fetch_skip;
    st->fetch_done += st->fetch_last;
    if (st->fetch_done < st->fetch_sectors) return rt_rvz_fetch_piece(ctx, st, record) > 0 ? 1 : -1;
    if (st->on_net) {
        const uint64_t byte = (uint64_t)st->fetch_file_sector * RT_SECTOR_BYTES;
        uint32_t bytes = st->fetch_sectors * RT_SECTOR_BYTES;
        if (st->net_file_bytes - byte < bytes) bytes = (uint32_t)(st->net_file_bytes - byte);
        {
            struct rt_rvz_net_cache* cache = &st->net_cache[st->net_slot];
            cache->sector = st->fetch_file_sector;
            cache->bytes = target == st->group_buffer ? 0 : bytes;
            cache->target = target;
            cache->age = ++st->net_age;
#if defined(RT_TEST_BUILD) || defined(RIFTWII_TEST_BUILD)
            uint32_t next;
            cache->first_group = group;
            /* Only a read-ahead marks its groups unused; nothing else
             * happens in the loop. */
            for (next = group; st->net_ahead && next < st->group_count &&
                 next / RT_RVZ_ENTRIES_PER_SECTOR == st->entry_sector; ++next) {
                const uint32_t entry = next % RT_RVZ_ENTRIES_PER_SECTOR;
                const uint64_t entry_byte = (uint64_t)rt_rvz_entry_word(st, 2u * entry) * 4u;
                const uint32_t size = rt_rvz_entry_word(st, 2u * entry + 1u) & RT_RVZ_SIZE_MASK;
                const uint32_t relative = next - group;
                if (size == 0 || entry_byte < byte || entry_byte + size > byte + bytes) break;
                cache->unused[relative / 32u] |= 1u << (relative % 32u);
            }
#endif
        }
        if (st->net_ahead) return 0; /* speculation stays encrypted until used */
        rt_rvz_net_wait(st, 0);
    }
    return rt_rvz_decode_ready(ctx, st, group, word1, target, skip) < 0 ? -1 : 0;
}

/* The completion entry for an RVZ game's reads. */
static void rt_rvz_complete(struct rt_context* ctx, struct rt_rvz_state* st, int32_t* result,
                            struct rt_pending* record, uintptr_t* callback, uintptr_t* user_data) {
    if (st->net_ahead == (uint32_t)(record - ctx->pending) + 1u) {
        const int step = rt_rvz_net_step(ctx, st, record, *result);
        const int next = step == 0 ? rt_rvz_piece_landed(ctx, st, record) : step;
        *callback = 0;
        if (next > 0) return;
        record->in_use = 0;
        st->net_ahead = 0;
        rt_rvz_net_wait(st, 0);
        if (st->net_waiter == 0) return;
        record = &ctx->pending[st->net_waiter - 1u];
        st->net_waiter = 0;
        if (record->phase != RT_PHASE_RVZ_START) record->phase = RT_PHASE_SD_WAIT;
        /* A speculative error is visible only when the normal path needs
         * uncached bytes. The connection itself remains broken. */
        *result = RT_DI_SUCCESS;
    }
    if (record->phase == RT_PHASE_RVZ_START) {
        rt_fill_memory_runs(record); /* MEM and ZERO runs, zeros in virtual gaps */
    } else if (record->phase == RT_PHASE_RVZ_WAIT) {
        /* Its read of the card now, or another wait. */
        if (rt_rvz_card_read(ctx, st, record, st->wait_sector, st->wait_how & 0xFFFFu, st->wait_target,
                             st->wait_how >> 16) > 0) {
            *callback = 0;
            return;
        }
        ctx->sd_failures++;
        st->last_error = RT_RVZ_ERR_SD;
        record->di_result = RT_DI_ERROR;
    } else if (record->phase == RT_PHASE_SD_WAIT) {
        /* A mod's chunk waited for the card: the loop below issues it. */
    } else if (record->phase == RT_PHASE_NET_SEND || record->phase == RT_PHASE_NET_RECV ||
               record->phase == RT_PHASE_NET_POLL) {
        /* A socket's answer is a readiness count, byte count, or error below zero. */
        const int step = rt_rvz_net_step(ctx, st, record, *result);
        const int next = step == 0 ? rt_rvz_piece_landed(ctx, st, record) : step;
        if (next > 0) {
            *callback = 0;
            return;
        }
        if (next < 0) record->di_result = RT_DI_ERROR;
    } else if (*result < 0) {
        ctx->sd_failures++;
        st->last_error = RT_RVZ_ERR_SD;
        record->di_result = RT_DI_ERROR;
    } else if (record->phase == RT_PHASE_RVZ_ENTRY) {
        st->entry_sector = st->want_entry_sector;
    } else if (record->phase == RT_PHASE_RVZ_GROUP) {
        const int next = rt_rvz_piece_landed(ctx, st, record);
        if (next > 0) {
            *callback = 0;
            return;
        }
        if (next < 0) record->di_result = RT_DI_ERROR;
    } else if (record->phase == RT_PHASE_SD) {
        /* A chunk of one of the table's SD or USB runs (a mod's file). */
        rt_take_chunk(record);
    }

    while (record->di_result == RT_DI_SUCCESS) {
        const rt_run* run;
        int issued = 0;
        if (record->run_index >= record->run_count) {
            const int next = rt_next_window(ctx, record);
            if (next == 0) break;
            if (next < 0) {
                record->di_result = RT_DI_ERROR;
                break;
            }
            continue;
        }
        run = &record->runs[record->run_index];
        if (run->kind == RT_KIND_SD || run->kind == RT_KIND_USB) {
            issued = rt_issue_sd_chunk(ctx, record);
        } else if (run->kind == RT_KIND_DISC || (run->kind == RT_KIND_PASSTHROUGH && !record->is_virtual)) {
            issued = rt_rvz_serve_run(ctx, st, record);
        }
        if (issued > 0) {
            *callback = 0;
            return;
        }
        if (issued < 0) {
            record->di_result = RT_DI_ERROR;
            break;
        }
        record->run_index++;
        record->run_done = 0;
    }

    *result = (int32_t)record->di_result;
    *callback = (uintptr_t)record->callback;
    *user_data = (uintptr_t)record->user_data;
    if (record->di_result != RT_DI_SUCCESS) st->failures++;
    st->reads++;
    rt_rvz_net_wait(st, 0);
    if (st->on_net && st->net_stream < RT_RVZ_NET_STREAMS) {
        struct rt_rvz_net_stream* stream = &st->net_streams[st->net_stream];
        if (record->di_result == RT_DI_SUCCESS) {
            if (stream->age && stream->reads < 2u) stream->reads++;
            stream->start = st->net_read_start;
            stream->end = st->net_read_end;
            stream->age = ++st->net_age;
        } else {
            stream->reads = 0;
            st->net_sequential = 0;
        }
    }
    if (ctx->flags & RT_FLAG_GECKO) {
        /* "Z<word offset>:<length>:<result>:<groups loaded>\n" */
        const uint32_t msr = rt_interrupts_off();
        rt_gecko_putc(ctx, 'Z');
        rt_gecko_hex(ctx, record->word_offset);
        rt_gecko_putc(ctx, ':');
        rt_gecko_hex(ctx, record->length);
        rt_gecko_putc(ctx, ':');
        rt_gecko_hex(ctx, record->di_result == RT_DI_SUCCESS ? 0u : st->last_error);
        rt_gecko_putc(ctx, ':');
        rt_gecko_hex(ctx, st->groups_loaded);
        rt_gecko_putc(ctx, '\n');
        rt_interrupts_restore(msr);
    }
    record->in_use = 0;
    st->busy = 0;
    if (st->on_net && st->cached_group != RT_RVZ_NO_GROUP) {
        rt_rvz_net_ahead(ctx, st, RT_RVZ_NET_SLOTS);
    }
}
#endif

/* The game's read issued again as it asked, into its own buffer. */
static int rt_reissue_game_read(struct rt_context* ctx, struct rt_pending* record) {
    uint32_t i;
    for (i = 0; i < 8; ++i) record->di_command[i] = 0;
    record->di_command[0] = RT_DI_READ << 24;
    record->di_command[1] = record->length;
    record->di_command[2] = record->word_offset;
    rt_flush_range((uintptr_t)record->di_command, sizeof(record->di_command));
    return rt_game_read_async(ctx, record) < 0 ? -1 : 1;
}

void rt_on_di_complete(struct rt_context* ctx, int32_t* result, struct rt_pending* record, uintptr_t* callback,
                       uintptr_t* user_data) {
    uint32_t slot;
    ctx->completions++;
    record->pad_request[1] = 0; /* its read of the card, if any, is over */
#ifdef RT_RVZ
    {
        struct rt_rvz_state* st = rt_rvz_of(ctx);
        if (st != 0) {
            rt_rvz_complete(ctx, st, result, record, callback, user_data);
            return;
        }
    }
#endif
    slot = (uint32_t)(record - ctx->pending);
    if (slot >= RT_MAX_PENDING) slot = 0;
    if (record->phase == RT_PHASE_NO_DRIVE) {
        /* The null round trip: nothing of the drive's to wait for. */
        record->di_result = RT_DI_SUCCESS;
        rt_fill_memory_runs(record);
    } else if (record->phase == RT_PHASE_SD_WAIT) {
        /* The card was finishing a savegame write: the chunk now, or
         * another wait. */
        const int issued = rt_issue_sd_chunk(ctx, record);
        if (issued > 0) {
            *callback = 0;
            return;
        }
        ctx->sd_failures++;
        record->di_result = RT_DI_ERROR;
        record->run_index = record->run_count;
    } else if (record->phase == RT_PHASE_DISC) {
        /* A virtual read's stand-in at the partition start: every byte of
         * the answer comes from the table, so the drive's verdict on it
         * does not matter. */
        if (*result != RT_DI_SUCCESS && record->is_virtual) *result = RT_DI_SUCCESS;
        if (*result != RT_DI_SUCCESS && ctx->retry[slot] < RT_READ_RETRIES) {
            ctx->retry[slot]++;
            ctx->read_retries++;
            if (rt_reissue_game_read(ctx, record) > 0) {
                *callback = 0;
                return;
            }
        }
        record->di_result = (uint32_t)*result;
        if (*result == RT_DI_SUCCESS) {
            ctx->retry[slot] = 0;
            rt_fill_memory_runs(record);
        } else {
            record->run_index = record->run_count; /* nothing to fetch for a failed read */
        }
    } else {
        /* An SD or DISC chunk landed (or failed). IPC results are 0 for a
         * successful SD request and RT_DI_SUCCESS for a DVDLowRead. */
        const rt_run* run = &record->runs[record->run_index];
        const int failed = record->phase == RT_PHASE_SD ? *result < 0 : *result != RT_DI_SUCCESS;
        if (failed) {
            if (record->phase == RT_PHASE_SD) ctx->sd_failures++;
            else ctx->disc_failures++;
            if (record->phase == RT_PHASE_SD && run->kind == RT_KIND_SD) rt_cardlog_mod_read(ctx, record, *result);
            /* The same chunk again (run_done has not moved), a few times:
             * a card or drive that misses once usually answers next time. */
            if (ctx->retry[slot] < RT_READ_RETRIES) {
                ctx->retry[slot]++;
                ctx->read_retries++;
                if (rt_issue_sd_chunk(ctx, record) > 0) {
                    *callback = 0;
                    return;
                }
            }
            if (record->phase == RT_PHASE_SD) {
                record->di_result = RT_DI_ERROR;
            } else {
                record->di_result = *result > 0 ? (uint32_t)*result : RT_DI_ERROR; /* the drive's own verdict */
            }
            record->run_index = record->run_count;
        } else {
            ctx->retry[slot] = 0;
            rt_take_chunk(record);
        }
    }

    /* Next SD or DISC work, if any, window by window. Every failure above
     * leaves a di_result other than success, which ends the loop. */
    while (record->di_result == RT_DI_SUCCESS) {
        int issued;
        if (record->run_index >= record->run_count) {
            const int next = rt_next_window(ctx, record);
            if (next == 0) break;
            if (next < 0) {
                record->di_result = RT_DI_ERROR;
                break;
            }
            continue;
        }
        issued = rt_issue_sd_chunk(ctx, record);
        if (issued > 0) {
            *callback = 0; /* still busy: the IPC dispatcher just returns */
            return;
        }
        if (issued < 0) {
            record->di_result = RT_DI_ERROR;
            break;
        }
        record->run_index++;
        record->run_done = 0;
    }

    /* Done: hand the game its completion. */
    *result = (int32_t)record->di_result;
    *callback = (uintptr_t)record->callback;
    *user_data = (uintptr_t)record->user_data;
    if (record->di_result == RT_DI_SUCCESS && (ctx->flags & RT_FLAG_GECKO)) {
        /* Diagnostics only (they read the buffer back): "M<word
         * offset>:<length>:<checksum of the redirected bytes>\n" */
        const uint32_t msr = rt_interrupts_off();
        ctx->last_checksum = rt_checksum_runs(record);
        rt_gecko_putc(ctx, 'M');
        rt_gecko_hex(ctx, record->word_offset);
        rt_gecko_putc(ctx, ':');
        rt_gecko_hex(ctx, record->length);
        rt_gecko_putc(ctx, ':');
        rt_gecko_hex(ctx, ctx->last_checksum);
        rt_gecko_putc(ctx, '\n');
        rt_interrupts_restore(msr);
    }
    record->in_use = 0;
}

/* --- the game's own Reset ------------------------------------------------ */
/* riftwii/osrestart.hpp has the whole story: instead of the SDK's restart,
 * which would load the disc's main.dol over the game and take every change
 * RiftWii made with it, the Reset leaves a launch request on the card and
 * goes to the RiftWii channel, which starts RiftWii, which starts the game
 * again with the same packs. Both steps are IOS calls from the game's
 * thread, through the game's own synchronous IOS_Ioctlv. */

#define RT_ES_LAUNCH_TITLE 0x08u
#define RT_ES_TITLE_BYTES 8u
#define RT_ES_VIEW_BYTES 0xD8u
/* The card goes on programming the sector after its write is accepted; the
 * title launch that follows ends with IOS being reloaded, which would
 * reset the card. 50 ms of the time base (60.75 MHz) is far longer than a
 * sector takes. */
#define RT_RESTART_SETTLE_TICKS 3037500u

/* Waits for the card to finish programming a sector it has accepted. */
static void rt_restart_settle(void) {
    const uint32_t start = rt_fs_ticks();
    while (rt_fs_ticks() - start < RT_RESTART_SETTLE_TICKS) {
    }
}

static int32_t rt_restart_call(struct rt_restart* rs, uint32_t fd, uint32_t ioctl, uint32_t in_count,
                               uint32_t out_count, struct rt_ioctlv* vec) {
#ifdef RT_TARGET_PPC
    return ((rt_ioctlv_sync_fn)(uintptr_t)rs->ioctlv_sync)(fd, ioctl, in_count, out_count, vec);
#else
    (void)rs;
    return rt_host_fs_ioctlv_sync == 0 ? -1 : rt_host_fs_ioctlv_sync((int32_t)fd, ioctl, in_count, out_count, vec);
#endif
}

/* "X<what>:<value>\n" over the Gecko, for the Reset's steps. */
static void rt_restart_report(struct rt_context* ctx, uint32_t what, uint32_t value) {
    uint32_t msr;
    if ((ctx->flags & RT_FLAG_GECKO) == 0) return;
    msr = rt_interrupts_off();
    rt_gecko_putc(ctx, 'X');
    rt_gecko_putc(ctx, what);
    rt_gecko_putc(ctx, ':');
    rt_gecko_hex(ctx, value);
    rt_gecko_putc(ctx, '\n');
    rt_interrupts_restore(msr);
}

/* One sector of the card, from `sector` (a line-aligned 512 bytes of the
 * block), at `lba`, written as the savegame engine writes one
 * (rt_fs_build_sendcmd): a CMD25 of one block on /dev/sdio/slot0, or
 * d2x's sector and count. */
static int32_t rt_restart_write(struct rt_context* ctx, struct rt_restart* rs, struct rt_restart_block* blk,
                                const uint8_t* sector, uint32_t lba) {
    struct rt_sdio_request* rq = &blk->request;
    uint32_t ioctl;
    uint32_t in_count;
    uint32_t out_count;
    if (ctx->sdio_fd == RT_RESTART_NONE) return RTFAT_EIO;
    if (ctx->sdio_sdhc == RT_SD_D2X) {
        rq->cmd = lba;
        rq->cmd_type = 1u;
        blk->vec[0].data = (uint32_t)(uintptr_t)&rq->cmd;
        blk->vec[0].len = 4;
        blk->vec[1].data = (uint32_t)(uintptr_t)&rq->cmd_type;
        blk->vec[1].len = 4;
        blk->vec[2].data = (uint32_t)(uintptr_t)sector;
        blk->vec[2].len = RT_SECTOR_BYTES;
        ioctl = RT_SDHC_WRITE;
        in_count = 3u;
        out_count = 0u;
    } else {
        uint32_t i;
        rq->cmd = RT_SD_CMD_WRITEMULTIBLOCK;
        rq->cmd_type = RT_SD_CMDTYPE_AC;
        rq->rsp_type = RT_SD_RESPONSE_R1;
        rq->arg = ctx->sdio_sdhc ? lba : lba * RT_SECTOR_BYTES;
        rq->blk_cnt = 1u;
        rq->blk_size = RT_SECTOR_BYTES;
        rq->dma_addr = (uint32_t)(uintptr_t)sector;
        rq->isdma = 1u;
        rq->pad0 = 0;
        for (i = 0; i < 4u; ++i) blk->response[i] = 0;
        blk->vec[0].data = (uint32_t)(uintptr_t)rq;
        blk->vec[0].len = sizeof(*rq);
        blk->vec[1].data = (uint32_t)(uintptr_t)sector;
        blk->vec[1].len = RT_SECTOR_BYTES;
        blk->vec[2].data = (uint32_t)(uintptr_t)blk->response;
        blk->vec[2].len = 16;
        ioctl = RT_SDIO_SENDCMD;
        in_count = 2u;
        out_count = 1u;
        rt_flush_range((uintptr_t)blk->response, sizeof(blk->response));
    }
    rt_flush_range((uintptr_t)rq, sizeof(*rq));
    rt_flush_range((uintptr_t)blk->vec, sizeof(blk->vec));
    rt_flush_range((uintptr_t)sector, RT_SECTOR_BYTES);
    return rt_restart_call(rs, ctx->sdio_fd, ioctl, in_count, out_count, blk->vec);
}

/* The card log written when the game leaves: without it, a game that
 * served a pack's DLC and had no trouble with the card would leave
 * nothing for the menu's problem report to show, and a tester's report
 * could not say whether the card answered. It is written as the Reset
 * writes its request (below), through the game's own IOS calls: the
 * savegame engine may be gone with the game's own devices. */
static void rt_cardlog_at_reset(struct rt_context* ctx, struct rt_fs_state* st, struct rt_restart* rs,
                               struct rt_restart_block* blk) {
    const struct rtdlc_state* d;
    if (st == 0) return;
    d = &st->dlc;
    if (st->cardlog_lba == 0 || (st->cardlog.events == 0 && d->requests == 0)) return;
    rt_cardlog_fill(ctx, st);
    st->cardlog_dirty = 0;  /* written now, not by the engine later */
    if (rt_restart_write(ctx, rs, blk, (const uint8_t*)(uintptr_t)&st->cardlog, st->cardlog_lba) < 0) {
        st->cardlog_errors++;
        return;
    }
    rt_restart_settle();
}

/* ES_LaunchTitle of the channel: the title ID and its ticket view the
 * loader left in the block. Does not return when IOS takes it. */
static int32_t rt_restart_launch(struct rt_restart* rs, struct rt_restart_block* blk, int32_t es_fd) {
    blk->vec[0].data = (uint32_t)(uintptr_t)blk->title;
    blk->vec[0].len = RT_ES_TITLE_BYTES;
    blk->vec[1].data = (uint32_t)(uintptr_t)blk->view;
    blk->vec[1].len = RT_ES_VIEW_BYTES;
    rt_flush_range((uintptr_t)blk->title, sizeof(blk->title));
    rt_flush_range((uintptr_t)blk->view, sizeof(blk->view));
    rt_flush_range((uintptr_t)blk->vec, sizeof(blk->vec));
    return rt_restart_call(rs, (uint32_t)es_fd, RT_ES_LAUNCH_TITLE, 2, 0, blk->vec);
}

/* ES has only three contexts. Keep them available to the game (Retro
 * Rewind opens ES to sign its authentication salt), rather than reserving
 * one from the launch until a Reset that might never happen. */
static int32_t rt_restart_open_es(struct rt_restart* rs, struct rt_restart_block* blk) {
    rt_flush_range((uintptr_t)blk->es_path, sizeof(blk->es_path));
#ifdef RT_TARGET_PPC
    return ((rt_open_sync_fn)(uintptr_t)rs->open_sync)(blk->es_path, 0);
#else
    (void)rs;
    return rt_host_fs_open_sync == 0 ? -1 : rt_host_fs_open_sync(blk->es_path, 0);
#endif
}

static void rt_restart_close_es(struct rt_restart* rs, int32_t es_fd) {
#ifdef RT_TARGET_PPC
    ((rt_close_sync_fn)(uintptr_t)rs->close_sync)(es_fd);
#else
    (void)rs;
    if (rt_host_fs_close_sync != 0) rt_host_fs_close_sync(es_fd);
#endif
}

uint32_t rt_reset_on_os_restart(struct rt_context* ctx) {
    struct rt_restart* rs = &ctx->restart;
#ifdef RT_TARGET_PPC
    struct rt_restart_block* blk = (struct rt_restart_block*)(uintptr_t)rs->block;
#else
    struct rt_restart_block* blk = rs->block != 0 ? rt_host_restart_block : 0;
#endif
    int32_t result;
    int32_t es_fd;
    rs->asked++;
    rt_restart_report(ctx, 'R', rs->asked);
    /* Nothing to go by (the loader leaves the Reset alone when the card, the
     * channel or the game's IOS calls are missing), a thread that cannot
     * wait for IOS (an interrupt handler), or a launch IOS already refused:
     * the game's own restart goes on, as it would without RiftWii. */
    if (blk == 0 || rs->lba == 0 || rs->open_sync == 0 || rs->close_sync == 0 || rs->ioctlv_sync == 0 ||
        rs->refused != 0 || !rt_fs_in_thread()) {
        return 0;
    }
    /* What the card answered for a pack's DLC, and what went wrong with
     * it: the menu's problem report shows both. */
    rt_cardlog_at_reset(ctx, rt_fs_of(ctx), rs, blk);
    /* With Return to RiftWii patched in, the game leaves through its own
     * OSReturnToMenu, which shuts its devices down (the disc, Bluetooth,
     * USB, the NAND) before __OSLaunchMenu starts the channel, as the HOME
     * Menu's Wii Menu button and the GameCube pad's way back do. Started
     * directly from here with all of them still running, the channel's
     * launch could hang on a Wii U (a black screen, the request armed). */
    if (rs->return_to_menu != 0) {
        result = rt_restart_write(ctx, rs, blk, blk->armed, rs->lba);
        rt_restart_report(ctx, 'W', (uint32_t)result);
        if (result < 0) {
            rs->last_result = (uint32_t)result;
            rs->refused++;
            if (rt_restart_write(ctx, rs, blk, blk->idle, rs->lba) >= 0) rt_restart_settle();
            return 0;
        }
        rs->written++;
        rt_restart_settle();
        rt_restart_report(ctx, 'M', rs->return_to_menu);
        return rs->return_to_menu;
    }
    /* Open before arming the request: a refused open must not leave a
     * request for a later, unrelated start of RiftWii to consume. */
    es_fd = rt_restart_open_es(rs, blk);
    rt_restart_report(ctx, 'E', (uint32_t)es_fd);
    if (es_fd < 0) {
        rs->last_result = (uint32_t)es_fd;
        rs->refused++;
        return 0;
    }
    result = rt_restart_write(ctx, rs, blk, blk->armed, rs->lba);
    rt_restart_report(ctx, 'W', (uint32_t)result);
    if (result < 0) {
        rs->last_result = (uint32_t)result;
        rs->refused++;
        /* In case part of it landed; the game's own restart that follows can
         * take the card down while it still programs this sector, so wait
         * as after the armed write. */
        if (rt_restart_write(ctx, rs, blk, blk->idle, rs->lba) >= 0) rt_restart_settle();
        rt_restart_close_es(rs, es_fd);
        return 0;
    }
    rs->written++;
    rt_restart_settle();
    result = rt_restart_launch(rs, blk, es_fd);
    rt_restart_close_es(rs, es_fd);
    /* Still here: IOS said no (the channel went, or its ticket). The request
     * goes back to idle, so no later start of RiftWii takes it up, and the
     * game's own restart goes on. */
    rt_restart_report(ctx, 'L', (uint32_t)result);
    rs->last_result = (uint32_t)result;
    rs->refused++;
    if (!rs->keep && rt_restart_write(ctx, rs, blk, blk->idle, rs->lba) >= 0) rt_restart_settle();
    return 0;
}

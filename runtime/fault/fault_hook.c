/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game crash blob's C side (fault_hook.h). */
#include "fault_hook.h"

#include "../rtppc.h"

typedef char rt_fault_context_size_check[sizeof(struct rt_fault_context) == RT_FAULT_CONTEXT_BYTES ? 1 : -1];

void fault_on_exception(struct rt_fault_context* c, uint32_t exception, uint32_t* context, uint32_t dsisr,
                        uint32_t dar);
void fault_on_ioctl(struct rt_fault_context* c, uint32_t* args);
void fault_on_clock(struct rt_fault_context* c);

/* IOS IPC (wiibrew "Hardware/IPC"): PPC message, control, ARM message;
 * the Broadway interrupt flags (the IPC bit is 30). */
#define IPC_PPCMSG (*(volatile uint32_t*)0xCD000000u)
#define IPC_PPCCTRL (*(volatile uint32_t*)0xCD000004u)
#define IPC_ARMMSG (*(volatile uint32_t*)0xCD000008u)
#define PPC_IRQ_FLAG (*(volatile uint32_t*)0xCD000030u)
#define CTRL_X1 0x01u   /* a request is waiting for IOS */
#define CTRL_Y2 0x02u   /* IOS took it */
#define CTRL_Y1 0x04u   /* IOS answered */
#define CTRL_X2 0x08u   /* the answer was taken */
#define CTRL_KEEP 0x30u /* the interrupt enables */

#define IOS_OPEN 1u
#define IOS_CLOSE 2u
#define IOS_WRITE 4u
#define IOS_IOCTL 6u

#define FAULT_STEP_FS 1u
#define FAULT_STEP_DIR 2u
#define FAULT_STEP_FILE 3u
#define FAULT_STEP_OPEN 4u
#define FAULT_STEP_WRITE 5u
#define FAULT_STEP_DONE 6u

#define TIMED_OUT (-0x7FFF)

#ifdef RTFAULT_HOST_TEST
#include "fault_host.h"
#else
static void flush(const void* data, uint32_t length) { rt_flush(data, length); }

static uint32_t physical(const void* p) { return (uint32_t)(uintptr_t)p & 0x3FFFFFFFu; }

static void control(uint32_t bits) { IPC_PPCCTRL = (IPC_PPCCTRL & CTRL_KEEP) | bits; }

/* Takes whatever IOS has signalled: an acknowledgement, or an answer
 * (handed back at once). Returns the answer's request, or 0. */
static uint32_t take_signals(void) {
    uint32_t answered = 0;
    const uint32_t ctrl = IPC_PPCCTRL;
    if (ctrl & CTRL_Y2) {
        control(CTRL_Y2);
        PPC_IRQ_FLAG = 0x40000000u;
    }
    if (ctrl & CTRL_Y1) {
        answered = IPC_ARMMSG;
        control(CTRL_Y1);
        PPC_IRQ_FLAG = 0x40000000u;
        control(CTRL_X2);
    }
    return answered;
}

/* One request, sent and waited for (a second at most for each wait).
 * Its result, or TIMED_OUT. */
static int32_t call(struct rt_fault_context* c, uint32_t* request) {
    const uint32_t limit = c->ticks_per_second;
    const uint32_t phys = physical(request);
    uint32_t start = rt_ticks();
    flush(request, 64u);
    /* A request of the game's IOS has not taken yet goes first. */
    while (IPC_PPCCTRL & CTRL_X1) {
        take_signals();
        if (rt_ticks() - start > limit) return TIMED_OUT;
    }
    IPC_PPCMSG = phys;
    control(CTRL_X1);
    start = rt_ticks();
    for (;;) {
        if (take_signals() == phys) {
            rt_invalidate(request, 64u);
            return (int32_t)request[1];
        }
        if (rt_ticks() - start > limit) return TIMED_OUT;
    }
}

static void fault_time_base(uint32_t* hi, uint32_t* lo) {
    uint32_t again;
    do {
        __asm__ volatile("mftbu %0" : "=r"(*hi));
        __asm__ volatile("mftb %0" : "=r"(*lo));
        __asm__ volatile("mftbu %0" : "=r"(again));
    } while (*hi != again);
}

/* The SDK's current context: a thread's own, or an interrupt handler's
 * while one runs. */
static uint32_t current_context(void) { return *(volatile uint32_t*)0x800000D4u; }

static uint32_t fp_owner(void) { return *(volatile uint32_t*)0x800000D8u; }

/* The SDK saves the owner's registers only when another context needs
 * them. With interrupts already masked, enable stores without triggering
 * the unavailable exception or changing ownership. */
static inline void store_live_fp(uint32_t* values) {
    uint32_t msr;
    __asm__ volatile("mfmsr %0" : "=r"(msr));
    __asm__ volatile("mtmsr %0; isync; stfd 0,0(%1); stfd 1,8(%1); "
                     "stfd 29,16(%1); stfd 30,24(%1); mtmsr %2; isync"
                     : : "r"(msr | 0x2000u), "b"(values), "r"(msr) : "memory");
}

/* The command processor's status: which of its parts are idle, and whether
 * it stopped at a breakpoint (YAGCD, 5.1). */
static uint32_t chip_status(void) { return *(volatile uint16_t*)0xCC000000u; }

/* The disc's header, which starts with the game's ID. */
static const char* disc_header(void) { return (const char*)(uintptr_t)0x80000000u; }
#endif

static int32_t request(struct rt_fault_context* c, struct rt_fault_state* st, uint32_t command, int32_t fd,
                       uint32_t a0, uint32_t a1, uint32_t a2) {
    uint32_t i;
    for (i = 0; i < 16u; ++i) st->request[i] = 0;
    st->request[0] = command;
    st->request[2] = (uint32_t)fd;
    st->request[3] = a0;
    st->request[4] = a1;
    st->request[5] = a2;
    return call(c, st->request);
}

/* Construct each request in its DMA buffer, then wait before reusing
 * it. The attribute's path is unaligned by design; IOS reads the whole
 * aligned block. Once both creates finish, the same bytes hold an aligned
 * path for Open, so no second path allocation is needed. */
static int32_t create(struct rt_fault_context* c, struct rt_fault_state* st, int32_t fs, uint32_t operation) {
    uint32_t i;
    char* path = (char*)st->io.attr + 6;
    for (i = 0; i < sizeof(st->io.attr); ++i) st->io.attr[i] = 0;
    if (operation == FS_CREATE_DIR) rtshot_dir(path);
    else rtfault_path(path);
    st->io.attr[70] = 3;
    st->io.attr[71] = 3;
    st->io.attr[72] = 3;
    flush(st->io.attr, sizeof(st->io.attr));
    return request(c, st, IOS_IOCTL, fs, operation, physical(st->io.attr), RTSHOT_FS_ATTR_BYTES);
}

static void save(struct rt_fault_context* c, struct rt_fault_state* st) {
    int32_t fs, fd, result;
    uint32_t operation;
    st->io.path[0] = '/';
    st->io.path[1] = 'd';
    st->io.path[2] = 'e';
    st->io.path[3] = 'v';
    st->io.path[4] = '/';
    st->io.path[5] = 'f';
    st->io.path[6] = 's';
    st->io.path[7] = 0;
    flush(st->io.path, sizeof(st->io.path));
    c->step = FAULT_STEP_FS;
    fs = request(c, st, IOS_OPEN, 0, physical(st->io.path), 0, 0);
    c->result = fs;
    if (fs < 0) return;

    /* The folder and file use the same request shape and error rule. */
    for (operation = FS_CREATE_DIR; ; operation = FS_CREATE_FILE) {
        c->step = operation == FS_CREATE_DIR ? FAULT_STEP_DIR : FAULT_STEP_FILE;
        result = create(c, st, fs, operation);
        c->result = result;
        if ((result < 0 && result != FS_EXISTS) || operation == FS_CREATE_FILE) break;
    }
    request(c, st, IOS_CLOSE, fs, 0, 0, 0);
    if (result < 0 && result != FS_EXISTS) return;

    c->step = FAULT_STEP_OPEN;
    rtfault_path(st->io.path);
    flush(st->io.path, sizeof(st->io.path));
    fd = request(c, st, IOS_OPEN, 0, physical(st->io.path), FS_OPEN_WRITE, 0);
    c->result = fd;
    if (fd < 0) return;
    c->step = FAULT_STEP_WRITE;
    flush(&st->record, sizeof(st->record));
    result = request(c, st, IOS_WRITE, fd, physical(&st->record), sizeof(st->record), 0);
    c->result = result;
    request(c, st, IOS_CLOSE, fd, 0, 0, 0);
    if (result == (int32_t)sizeof(st->record)) c->step = FAULT_STEP_DONE;
}

/* Only launches with the freeze watch have this part of the blob. */
#define FREEZE_WATCH __attribute__((section(".rt_tail"), noinline))

/* OSThread word offsets, after its context (the SDK's public header). */
#define THREAD_STATE 0xB2u
#define THREAD_SUSPEND 0xB3u
#define THREAD_QUEUE 0xB7u
#define THREAD_MUTEX 0xBCu

/* What a freeze's record says beside the registers (rtfault.h). */
FREEZE_WATCH static void note_freeze(struct rtfault_record* record, const uint32_t* watch, const uint32_t* thread) {
    uint32_t* own = record->reserved;
    uint32_t* values = record->frames + RTFAULT_FP_VALUES;
    const uint32_t owner = fp_owner();
    uint32_t i;
    if (record->frame_count > RTFAULT_FP_MARK) record->frame_count = RTFAULT_FP_MARK;
    record->frames[RTFAULT_FP_OWNER] = owner;
    if (owner == (uint32_t)(uintptr_t)thread) {
        record->frames[RTFAULT_FP_MARK] = RTFAULT_FP_MAGIC | RTFAULT_FP_VALID;
        store_live_fp(values);
    } else {
        /* A context that has never been saved can still hold old data. */
        record->frames[RTFAULT_FP_MARK] = RTFAULT_FP_MAGIC | (thread[RTFAULT_CTX_MODE_STATE] & RTFAULT_FP_VALID);
        for (i = 0; i < 4u; ++i) {
            values[i] = thread[RTFAULT_CTX_FPR + i];
            values[4u + i] = thread[RTFAULT_CTX_FPR + 2u * 29u + i];
        }
    }
    for (i = 0; i < RTFAULT_FREEZE_WATCH_WORDS; ++i) own[RTFAULT_FREEZE_WATCH + i] = watch[i];
    own[RTFAULT_FREEZE_CHIP] = chip_status();
    own[RTFAULT_FREEZE_THREAD] = thread[THREAD_STATE];
    own[RTFAULT_FREEZE_THREAD + 1u] = thread[THREAD_SUSPEND];
    own[RTFAULT_FREEZE_THREAD + 2u] = thread[THREAD_QUEUE];
    own[RTFAULT_FREEZE_THREAD + 3u] = thread[THREAD_MUTEX];
}

/* The start of memory as the crash left it (rtfault.h). */
static void note_low_memory(struct rtfault_record* record) {
    const volatile uint32_t* low = (const volatile uint32_t*)(uintptr_t)0x80000000u;
    uint32_t i;
    record->reserved[RTFAULT_LOW_MARK] = RTFAULT_LOW_MAGIC;
    for (i = 0; i < RTFAULT_LOW_HEAD_WORDS; ++i) record->reserved[RTFAULT_LOW_HEAD + i] = low[i];
    low += RTFAULT_LOW_SYSTEM_OFFSET / 4u;
    for (i = 0; i < RTFAULT_LOW_SYSTEM_WORDS; ++i) record->reserved[RTFAULT_LOW_SYSTEM + i] = low[i];
}

void fault_on_exception(struct rt_fault_context* c, uint32_t exception, uint32_t* context, uint32_t dsisr,
                        uint32_t dar) {
    struct rt_fault_state* st = (struct rt_fault_state*)(uintptr_t)c->state;
    uint32_t hi, lo, i;
    if (c->done || (exception != RTFAULT_FREEZE && !rtfault_is_crash(exception, context[RTFAULT_CTX_SRR1]))) return;
    c->done = 1;
    fault_time_base(&hi, &lo);
    rtfault_fill(&st->record, exception, context, dsisr, dar, disc_header(), hi, lo, c->ticks_per_second, 1);
    for (i = 0; i < RTFAULT_VERSION_BYTES; ++i) st->record.riftwii[i] = c->version[i];
    if (exception == RTFAULT_FREEZE)
        note_freeze(&st->record, (const uint32_t*)(uintptr_t)c->watch, context);
    else
        note_low_memory(&st->record);
    save(c, st);
}

/* RiftPlay let no update through for too long: where the game thread stands
 * goes into the record. Once only, and only with sharing still on: when it
 * ends, the updates end too and the game goes on alone. A game that is only
 * slow counts as well: the other consoles gave this one up after 15 seconds,
 * so its room is over by then. */
FREEZE_WATCH void fault_on_clock(struct rt_fault_context* c) {
    const volatile uint32_t* watch = (const volatile uint32_t*)(uintptr_t)c->watch;
    /* Not in the game's own start-up: rt_interrupts_off says why. */
    if (watch[RT_FAULT_WATCH_UPDATE] == 0u) return;
    /* Off for the look as well: an update let through between the two
     * reads of the time would make the difference wrap. */
    const uint32_t msr = rt_interrupts_off();
    const uint32_t thread = watch[RT_FAULT_WATCH_THREAD];
    /* The game thread's own read: its context is from its last sleep, so
     * another thread's or an interrupt's read is waited for. */
    if (!c->done && !watch[RT_FAULT_WATCH_STOPPED] &&
        rt_ticks() - watch[RT_FAULT_WATCH_RELEASED] >= RT_FAULT_FREEZE_SECONDS * c->ticks_per_second &&
        rtfault_in_ram(thread) && rtfault_in_ram(thread + THREAD_MUTEX * 4u) && current_context() != thread) {
        fault_on_exception(c, RTFAULT_FREEZE, (uint32_t*)(uintptr_t)thread, 0, 0);
    }
    rt_interrupts_restore(msr);
}

/* IOS_IoctlAsync's eight arguments: a DVDLowReadDiskBca gets the retail
 * BCA (all zero but byte 0x33, which is 1) in the game's buffer, and its
 * output moves to the sink, so IOS answers as usual without touching it. */
void fault_on_ioctl(struct rt_fault_context* c, uint32_t* args) {
    const uint32_t* in = (const uint32_t*)(uintptr_t)args[2];
    uint8_t* out = (uint8_t*)(uintptr_t)args[4];
    const uint32_t out_len = args[5];
    uint32_t i;
    if (!(c->flags & RT_FAULT_FLAG_BCA) || args[1] != RT_FAULT_DI_READ_BCA || args[3] != 0x20u || in == 0 ||
        (in[0] >> 24) != RT_FAULT_DI_READ_BCA || out == 0 || out_len <= RT_FAULT_BCA_MARK) {
        return;
    }
    for (i = 0; i < out_len && i < RT_FAULT_BCA_BYTES; ++i) out[i] = 0;
    out[RT_FAULT_BCA_MARK] = 1;
    flush(out, i);
    args[4] = c->bca_sink;
    args[5] = RT_FAULT_BCA_BYTES;
    c->bca_answers++;
}

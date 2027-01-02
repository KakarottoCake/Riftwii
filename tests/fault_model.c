// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <string.h>
#include "smallblob_model.h"
#define RTFAULT_HOST_TEST
#ifdef FAULT_LEGACY
#include "fixtures/small-blobs/legacy_fault_hook.c"
#define fault_model_run legacy_fault_model_run
#else
#include "../runtime/fault/fault_hook.c"
#endif
static struct fault_model_trace* model_trace;
static uint32_t model_failure_at;
static int32_t model_failure;
static int32_t call(struct rt_fault_context* context, uint32_t* request) {
    struct shot_model_event* event = &model_trace->events[model_trace->count++];
    const uint8_t* data = (const uint8_t*)(uintptr_t)(request[3] | 0x80000000u);
    (void)context;
    event->kind = request[0];
    event->fd = request[2];
    event->length = request[4];
    if (request[0] == IOS_OPEN) strcpy((char*)event->data, (const char*)data);
    if (request[0] == IOS_IOCTL) {
        data = (const uint8_t*)(uintptr_t)(request[4] | 0x80000000u);
        event->command = request[3];
        event->length = request[5];
        memcpy(event->data, data, request[5]);
    }
    if (request[0] == IOS_WRITE) {
        /* Retain both halves of the 512-byte record in separate events. */
        memcpy(event->data, data, 256u);
        memcpy(model_trace->events[7].data, data + 256, 256u);
    }
    if (model_trace->count == model_failure_at) return model_failure;
    if (request[0] == IOS_OPEN) return request[4] ? 11 : 10;
    if (request[0] == IOS_WRITE) return request[4];
    return 0;
}
void fault_model_run(void* memory, uint32_t failure_at, int32_t failure, struct fault_model_trace* trace) {
    struct rt_fault_context context;
    struct rt_fault_state* state = memory;
    uint32_t args[8];
    uint32_t* input = (uint32_t*)((uint8_t*)memory + 0x11000);
    uint8_t* output = (uint8_t*)memory + 0x10000;
    uint32_t length, i;
    memset(&context, 0, sizeof(context));
    memset(state, 0xa5, sizeof(*state));
    memset(trace, 0, sizeof(*trace));
    context.state = (uint32_t)(uintptr_t)state;
    for (i = 0; i < sizeof(state->record); ++i) ((uint8_t*)&state->record)[i] = (uint8_t)(i * 13u);
    model_trace = trace;
    model_failure_at = failure_at;
    model_failure = failure;
    save(&context, state);
    trace->step = context.step;
    trace->result = context.result;

    /* Include undersized, exact and oversized BCA replies. Guard bytes
     * after the bounded answer must remain untouched. */
    context.flags = RT_FAULT_FLAG_BCA;
    context.bca_sink = 0x91234560u;
    input[0] = RT_FAULT_DI_READ_BCA << 24;
    for (length = 0; length <= 96u; ++length) {
        memset(output, 0xa5, 96u);
        memset(args, 0, sizeof(args));
        args[1] = RT_FAULT_DI_READ_BCA;
        args[2] = (uint32_t)(uintptr_t)input;
        args[3] = 32;
        args[4] = (uint32_t)(uintptr_t)output;
        args[5] = length;
#ifdef FAULT_LEGACY
        legacy_fault_on_ioctl(&context, args);
#else
        fault_on_ioctl(&context, args);
#endif
        memcpy(trace->bca[length], output, 96u);
    }
    trace->answers = context.bca_answers;
    trace->output = args[4];
    trace->output_length = args[5];
}
#ifndef FAULT_LEGACY
static unsigned watch_calls, watch_failure;
static int model_open_async(uint32_t path, int mode, uint32_t callback, void* context) {
    (void)path;
    (void)callback;
    (void)context;
    watch_calls = mode == 2 ? 1 : 100;
    return watch_failure == 1 ? -1 : 0;
}
static int model_write_async(int fd, void* data, int bytes, uint32_t callback, void* context) {
    (void)callback;
    if (fd == 11 && data == snapshot(context) && bytes == sizeof(struct rtfault_snapshot)) ++watch_calls;
    return watch_failure == 2 ? -1 : 0;
}
static int model_close_async(int fd, uint32_t callback, void* context) {
    (void)callback;
    (void)context;
    if (fd == 11) ++watch_calls;
    return 0;
}

/* RiftPlay's state holds its word numbers, the game thread a frame on its
 * stack and the numbers of its own words. */
void freeze_model_run(void* memory, const struct freeze_model_script* script, struct freeze_model_trace* trace) {
    static struct fault_model_trace requests;
    struct rt_fault_context context;
    struct rt_fault_state* state = memory;
    uint32_t* watch = (uint32_t*)((uint8_t*)memory + 0x12000);
    uint32_t* thread = (uint32_t*)((uint8_t*)memory + 0x13000);
    uint32_t* stack = (uint32_t*)((uint8_t*)memory + 0x14000);
    uint32_t i;
    memset(&context, 0, sizeof(context));
    memset(state, 0xa5, sizeof(*state));
    memset(&requests, 0, sizeof(requests));
    for (i = 0; i < RTFAULT_FREEZE_WATCH_WORDS; ++i) watch[i] = 0x100u + i;
    for (i = 0; i < 0xC0u; ++i) thread[i] = 0x1000u + i;
    watch[RT_FAULT_WATCH_STOPPED] = script->stopped;
    watch[RT_FAULT_WATCH_UPDATE] = script->update;
    watch[RT_FAULT_WATCH_RELEASED] = script->released;
    watch[RT_FAULT_WATCH_THREAD] = (uint32_t)(uintptr_t)thread;
    stack[0] = (uint32_t)(uintptr_t)(stack + 4);
    stack[4] = 0;
    stack[5] = 0x80123456u;
    /* Exercise a deep stack as well as the short saved-context case. */
    if (script->owns_fp) {
        for (i = 1; i < RTFAULT_FRAMES; ++i) {
            stack[4 * i] = (uint32_t)(uintptr_t)(stack + 4 * (i + 1));
            stack[4 * (i + 1) + 1] = 0x80010000u + i * 4;
        }
    } else {
        thread[RTFAULT_CTX_MODE_STATE] |= RTFAULT_FP_VALID;
    }
    thread[1] = (uint32_t)(uintptr_t)stack;
    thread[RTFAULT_CTX_SRR0] = (uint32_t)(uintptr_t)memory + 0x15000u; /* the code around it is read too */
    context.state = (uint32_t)(uintptr_t)state;
    context.ticks_per_second = 60750000u;
    context.done = script->done;
    context.watch = (uint32_t)(uintptr_t)watch;
    struct wnet_stats* stats = (struct wnet_stats*)((uint8_t*)memory + 0x16000);
    stats->gave_up = 4;
    stats->reason = WNET_END_DISC;
    context.ipc_log_read = 0x80123440u;
    context.stats = (uint32_t)(uintptr_t)stats;
    host_head = (uint32_t)(uintptr_t)thread;
    thread[0x2FC / 4] = script->cycle ? host_head : 0;
    watch_calls = 0;
    watch_failure = script->failure;
    host_image = 123;
    host_ticks = script->now;
    host_context = (uint32_t)(uintptr_t)(script->own_read ? thread : thread + 0x400);
    host_fp_owner = script->owns_fp ? (uint32_t)(uintptr_t)thread : host_context;
    model_trace = &requests;
    model_failure_at = 0;
    if (script->picture) {
        host_ticks -= 30u * context.ticks_per_second;
        watch[RT_FAULT_WATCH_RELEASED] = host_ticks;
        fault_on_clock(&context, 0);
        host_ticks = script->now;
        watch[RT_FAULT_WATCH_RELEASED] = host_ticks;
        if (script->picture == 2) ++host_image;
    }
    fault_on_clock(&context, context.ipc_log_read);
    fault_on_clock(&context, 0x80123450u);
    fault_on_clock(&context, 0);
    if (context.pending == OPENING) fault_complete(11, &context);
    if (context.pending == 12) fault_complete(sizeof(struct rtfault_snapshot), &context);
    if (context.pending == CLOSED && watch_calls == 3) fault_complete(0, &context);
    trace->requests = watch_calls;
    trace->step = requests.count;
    trace->interrupts = host_interrupts;
    memcpy(trace->record, snapshot(&context), sizeof(trace->record));
    fault_on_clock(&context, 0);
    if (watch_calls != trace->requests) trace->requests = 0xFFFFFFFFu;
}
#endif

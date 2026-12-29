/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* RiftWii's process in IOS: it registers /dev/riftwii and answers what the
 * loader asks of it. It never opens or asks the disc drive's device: that
 * one's program waits for this one, so neither would ever go on. */

#include "iosrt.h"
#include "iosrt_disc.h"
#include "iosrt_ios.h"

/* The loader fills this in the file; it is never written here. */
__attribute__((section(".config"))) const volatile struct iosrt_config iosrt_config = {0};

static uint32_t queue_room[8];

static int32_t copy_state(void *out, uint32_t out_bytes) {
    const uint32_t *const from = (const uint32_t *)&iosrt_state;
    uint32_t *const to = out;
    uint32_t i;
    if (out == 0 || ((uint32_t)out & 31) != 0 || out_bytes < sizeof(iosrt_state)) return IOSRT_BAD_REQUEST;
    for (i = 0; i < sizeof(iosrt_state) / 4; ++i) to[i] = from[i];
    ios_sync_after_write(out, sizeof(iosrt_state));
    return 0;
}

static int32_t answer(const struct ios_request *request) {
    if (request->command == IOS_OPEN || request->command == IOS_CLOSE) return 0;
    if (request->command != IOS_IOCTL) return IOSRT_UNKNOWN_REQUEST;
    switch (request->ioctl.command) {
    case IOSRT_ASK_MAGIC: return (int32_t)IOSRT_MAGIC;
    case IOSRT_ASK_VERSION: return (int32_t)IOSRT_VERSION;
    case IOSRT_ASK_START_NUMBER: return (int32_t)iosrt_config.start_number;
    case IOSRT_ASK_STATE: return copy_state(request->ioctl.out, request->ioctl.out_bytes);
    default: return IOSRT_UNKNOWN_REQUEST;
    }
}

/* Returning ends the process: a program that can't work must not keep the
 * processor busy. */
void iosrt_main(void) {
    struct ios_request *request = 0;
    const int32_t queue = ios_create_queue(queue_room, 8);
    if (queue < 0 || ios_register_device(IOSRT_DEVICE, queue) < 0) return;
    while (ios_receive(queue, &request, 0) >= 0) ios_reply(request, answer(request));
}

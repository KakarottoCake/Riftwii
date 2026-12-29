/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef IOSRT_IOS_H
#define IOSRT_IOS_H

/* IOS's calls (iosrt_entry.S) and what it sends a device's program. */

#include <stdint.h>

enum { IOS_OPEN = 1, IOS_CLOSE = 2, IOS_IOCTL = 6 };

struct ios_request {
    uint32_t command; /* one of the above */
    int32_t result;
    int32_t handle;
    struct { /* of an ioctl */
        uint32_t command;
        const uint32_t *in;
        uint32_t in_bytes;
        void *out;
        uint32_t out_bytes;
    } ioctl;
};

int32_t ios_create_queue(uint32_t *room, uint32_t messages);
int32_t ios_receive(int32_t queue, struct ios_request **request, uint32_t flags);
int32_t ios_register_device(const char *name, int32_t queue);
int32_t ios_reply(struct ios_request *request, int32_t result);
/* Writes what the program put in memory out of its data cache. */
void ios_sync_after_write(const void *from, uint32_t bytes);

#endif

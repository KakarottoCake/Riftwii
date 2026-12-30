/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef IOSRT_IOS_H
#define IOSRT_IOS_H

/* IOS's calls (iosrt_entry.S) and what it sends a device's program. */

#include <stdint.h>

enum { IOS_OPEN = 1, IOS_CLOSE = 2, IOS_IOCTL = 6, IOS_IOCTLV = 7 };

struct ios_vector {
    void *data;
    uint32_t bytes;
};

struct ios_request {
    uint32_t command; /* one of the above */
    int32_t result;
    int32_t handle;
    union {
        const char *name; /* of an open */
        struct {
            uint32_t command;
            const uint32_t *in;
            uint32_t in_bytes;
            void *out;
            uint32_t out_bytes;
        } ioctl;
        struct {
            uint32_t command, ins, outs;
            const struct ios_vector *vectors;
        } ioctlv;
    } of;
};

int32_t ios_create_queue(uint32_t *room, uint32_t messages);
/* A message is one word; from a device's queue it is a struct ios_request. */
#define IOS_DO_NOT_WAIT 1u
int32_t ios_receive(int32_t queue, uint32_t *message, uint32_t flags);
/* Sends `message` to the queue once, after that time. */
int32_t ios_create_timer(uint32_t microseconds, uint32_t repeat_microseconds, int32_t queue, uint32_t message);
int32_t ios_destroy_timer(int32_t timer);
int32_t ios_register_device(const char *name, int32_t queue);
int32_t ios_reply(struct ios_request *request, int32_t result);
int32_t ios_open(const char *name, uint32_t mode);
int32_t ios_close(int32_t handle);
int32_t ios_ioctl(int32_t handle, uint32_t command, const void *in, uint32_t in_bytes, void *out, uint32_t out_bytes);
int32_t ios_ioctlv(int32_t handle, uint32_t command, uint32_t ins, uint32_t outs, struct ios_vector *vectors);
/* The same, but they come back at once. The answer is `result` of the request
 * whose address is sent to the queue when it is there; none if this is negative.
 * Not so the open: by all that is known, its call waits for the device like
 * ios_open, and only gives the answer in this way. No timer can end that. */
int32_t ios_open_async(const char *name, uint32_t mode, int32_t queue, struct ios_request *answer);
int32_t ios_close_async(int32_t handle, int32_t queue, struct ios_request *answer);
int32_t ios_ioctl_async(int32_t handle, uint32_t command, const void *in, uint32_t in_bytes, void *out,
                        uint32_t out_bytes, int32_t queue, struct ios_request *answer);
int32_t ios_ioctlv_async(int32_t handle, uint32_t command, uint32_t ins, uint32_t outs, struct ios_vector *vectors,
                         int32_t queue, struct ios_request *answer);
/* Drops what the data cache has of memory that something else wrote. */
void ios_sync_before_read(const void *from, uint32_t bytes);
/* Writes what the program put in memory out of its data cache. */
void ios_sync_after_write(const void *from, uint32_t bytes);

#endif

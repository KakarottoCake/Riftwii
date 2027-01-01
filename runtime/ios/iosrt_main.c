/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* RiftWii's process in IOS: it registers /dev/riftwii and answers what the
 * loader asks of it, and the card's and the USB drive's devices for others (iosrt_shared.c). The only
 * devices it ever opens are the card's (iosrt_card.c) and the USB drives'
 * (iosrt_usb.c). It must never open or ask the disc drive's: that one's
 * program waits for this one, so neither would ever go on. */

#include "iosrt.h"
#include "iosrt_card.h"
#include "iosrt_disc.h"
#include "iosrt_image.h"
#include "iosrt_ios.h"
#include "iosrt_shared.h"
#include "iosrt_usb.h"

/* The loader fills this in the file; it is never written here. */
__attribute__((section(".config"))) const volatile struct iosrt_config iosrt_config = {0};

static uint32_t queue_room[8];

/* The caller's memory is only written in whole cache lines of its own. */
static int has_room(const struct ios_request *request, uint32_t bytes) {
    return request->of.ioctl.out != 0 && ((uint32_t)request->of.ioctl.out & 31) == 0 && request->of.ioctl.out_bytes >= bytes;
}

static int32_t copy_state(const struct ios_request *request) {
    const uint32_t *const from = (const uint32_t *)&iosrt_state;
    uint32_t *const to = request->of.ioctl.out;
    uint32_t i;
    if (!has_room(request, sizeof(iosrt_state))) return IOSRT_BAD_REQUEST;
    for (i = 0; i < sizeof(iosrt_state) / 4; ++i) to[i] = from[i];
    ios_sync_after_write(to, sizeof(iosrt_state));
    return 0;
}

/* The range the loader asks for. A whole cache line of its own, since what the cache
 * has of it is dropped: it can be from another range that was there before. */
static int take_range(const struct ios_request *request, struct iosrt_card_range *out) {
    const volatile struct iosrt_card_range *const from = (const volatile struct iosrt_card_range *)request->of.ioctl.in;
    if (from == 0 || ((uint32_t)from & 31) != 0 || request->of.ioctl.in_bytes != sizeof(*out)) return 0;
    ios_sync_before_read((const void *)from, 32);
    /* Taken once and checked after, so nobody can change it in between. */
    out->sector = from->sector;
    out->count = from->count;
    return 1;
}

static int32_t sum_sectors(const struct ios_request *request, int32_t (*check)(uint32_t, uint32_t),
                           int32_t (*read)(uint32_t, uint32_t, uint32_t)) {
    struct iosrt_card_range range;
    struct iosrt_sum sum = {0, 0};
    struct iosrt_sum *const to = request->of.ioctl.out;
    uint32_t sector, count, i;
    int32_t result = 0;
    if (iosrt_state.disc.set || !has_room(request, sizeof(sum)) || !take_range(request, &range))
        return IOSRT_BAD_REQUEST;
    sector = range.sector;
    count = range.count;
    /* The whole range, before any of it. */
    result = check(sector, count);
    while (result == 0 && count != 0) {
        const uint32_t now = count < IOSRT_CARD_ROOM_SECTORS ? count : IOSRT_CARD_ROOM_SECTORS;
        result = read(sector, now, 0);
        if (result != 0) break;
        for (i = 0; i < now * IOSRT_SECTOR_BYTES / 4; ++i) iosrt_sum_word(&sum, iosrt_card_room[i]);
        sector += now;
        count -= now;
    }
    if (result != 0) return result;
    *to = sum;
    ios_sync_after_write(to, sizeof(sum));
    return 0;
}

static int32_t start_drive(const struct ios_request *request) {
    const struct iosrt_drive *const wanted = (const struct iosrt_drive *)request->of.ioctl.in;
    /* Whole cache lines of its own, since what the cache has of it is dropped. */
    if (wanted == 0 || ((uint32_t)wanted & 31) != 0 || request->of.ioctl.in_bytes != sizeof(*wanted))
        return IOSRT_BAD_REQUEST;
    /* Never a drive while the card may be written (iosrt_image_allow). */
    if (iosrt_state.shared.writable_sectors != 0) return IOSRT_BAD_REQUEST;
    ios_sync_before_read(wanted, 32);
    return iosrt_drive_start(wanted);
}

/* Only for the detours (iosrt_disc.c), which run on this processor too. What they ask
 * for may still be in the cache alone, so here it must not be dropped. */
static int32_t read_disc(const struct ios_request *request) {
    const struct iosrt_card_range *const range = (const struct iosrt_card_range *)request->of.ioctl.in;
    if (range == 0 || ((uint32_t)range & 3) != 0 || request->of.ioctl.in_bytes != sizeof(*range))
        return IOSRT_BAD_REQUEST;
    return iosrt_image_read(range->sector, range->count);
}

/* What an open is answered with, and each later request then comes with. */
enum { OWN_HANDLE = 0, SHARED_HANDLE = 1, SHARED_DRIVE_HANDLE = 2 };

static int is_name(const char *name, const char *wanted) {
    if (name == 0) return 0;
    while (*wanted != 0 && *name == *wanted) ++name, ++wanted;
    return *name == *wanted;
}

static int32_t answer(const struct ios_request *request) {
    if (request->command == IOS_OPEN) {
        if (is_name(request->of.name, IOSRT_SHARED_CARD)) {
            ++iosrt_state.shared.opens;
            return SHARED_HANDLE;
        }
        if (!is_name(request->of.name, IOSRT_SHARED_DRIVE)) return OWN_HANDLE;
        /* Without a drive it is as if the device were not there, as without d2x. */
        if (!iosrt_state.drive.started) return IOSRT_DRIVE_ERROR;
        ++iosrt_state.shared_drive.opens;
        return SHARED_DRIVE_HANDLE;
    }
    if (request->command == IOS_CLOSE) return 0;
    if (request->handle == SHARED_HANDLE)
        return request->command == IOS_IOCTLV ? iosrt_shared_request(request) : IOSRT_UNKNOWN_REQUEST;
    if (request->handle == SHARED_DRIVE_HANDLE)
        return request->command == IOS_IOCTLV ? iosrt_shared_drive_request(request) : IOSRT_UNKNOWN_REQUEST;
    if (request->command != IOS_IOCTL) return IOSRT_UNKNOWN_REQUEST;
    switch (request->of.ioctl.command) {
    case IOSRT_ASK_MAGIC: return (int32_t)IOSRT_MAGIC;
    case IOSRT_ASK_VERSION: return (int32_t)IOSRT_VERSION;
    case IOSRT_ASK_START_NUMBER: return (int32_t)iosrt_config.start_number;
    case IOSRT_ASK_STATE: return copy_state(request);
    /* Not while a USB request may still write to the room they share. */
    case IOSRT_CARD_START: return iosrt_drive_is_busy() ? IOSRT_BAD_REQUEST : iosrt_card_start();
    case IOSRT_CARD_SUM:
        return iosrt_drive_is_busy() ? IOSRT_BAD_REQUEST : sum_sectors(request, iosrt_card_check, iosrt_card_read);
    case IOSRT_CARD_STOP: return iosrt_state.disc.set ? IOSRT_BAD_REQUEST : iosrt_card_stop();
    case IOSRT_DISC_SET:
        return iosrt_image_set((const struct iosrt_disc_list *)request->of.ioctl.in, request->of.ioctl.in_bytes);
    case IOSRT_DISC_CLEAR: return iosrt_image_clear();
    case IOSRT_DISC_READ: return read_disc(request);
    case IOSRT_DRIVE_START: return start_drive(request);
    case IOSRT_DRIVE_SUM: return sum_sectors(request, iosrt_drive_check, iosrt_drive_read);
    case IOSRT_DRIVE_STOP: return iosrt_state.disc.set ? IOSRT_BAD_REQUEST : iosrt_drive_stop();
    case IOSRT_WRITES_ALLOW:
        return iosrt_image_allow((const struct iosrt_writes *)request->of.ioctl.in, request->of.ioctl.in_bytes);
    default: return IOSRT_UNKNOWN_REQUEST;
    }
}

/* Returning ends the process: a program that can't work must not keep the
 * processor busy. */
void iosrt_main(void) {
    uint32_t message = 0;
    const int32_t queue = ios_create_queue(queue_room, 8);
    if (queue < 0 || ios_register_device(IOSRT_DEVICE, queue) < 0) return;
    /* Without these the program still does the rest: the loader asks. */
    iosrt_state.shared.registered = ios_register_device(IOSRT_SHARED_CARD, queue) >= 0;
    iosrt_state.shared_drive.registered = ios_register_device(IOSRT_SHARED_DRIVE, queue) >= 0;
    while (ios_receive(queue, &message, 0) >= 0) {
        struct ios_request *const request = (struct ios_request *)message;
        ios_reply(request, answer(request));
    }
}

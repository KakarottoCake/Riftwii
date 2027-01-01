/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-FileCopyrightText: 2009-2022 Waninkoko, davebaol, blackb0x (d2x cIOS)
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* The card and the USB drive for others while RiftWii's program has them, so that
 * neither ever has two drivers (iosrt.h). The devices' names and requests are d2x's
 * (cios-lib's sdhc_server, usb-module). Unlike there, a close leaves the card or the
 * drive as it is, and only the loader starts and stops it: a game may be reading from
 * it. Requests are answered one after the other, those for the game's disc too.
 *
 * iosrt_card_room is never used here: the disc drive's thread may still copy from
 * it when the next request is answered. The card writes into the caller's memory. The
 * drive never does: IOS may keep a request that had no answer and still write then, so
 * its sectors come into a room of this file and are copied. */

#include "iosrt_shared.h"

#include "iosrt_card.h"
#include "iosrt_disc.h"
#include "iosrt_usb.h"

#define DRIVE_ROOM_SECTORS 16u
static uint32_t drive_room[DRIVE_ROOM_SECTORS * IOSRT_SECTOR_BYTES / 4] __attribute__((aligned(32)));

/* Another processor's memory: whatever the cache has of it is old. */
static void look_again(uint32_t at, uint32_t bytes) {
    const uint32_t from = at & ~31u;
    ios_sync_before_read((const void *)from, ((at + bytes + 31) & ~31u) - from);
}

/* The caller's vectors. Taken once and then checked, so nobody can change them in between. */
static int take_vectors(const struct ios_request *request, uint32_t ins, uint32_t outs, struct ios_vector *vectors) {
    const struct ios_vector *const from = request->of.ioctlv.vectors;
    uint32_t i;
    if (request->of.ioctlv.ins != ins || request->of.ioctlv.outs != outs || from == 0 || ((uint32_t)from & 3) != 0 ||
        !iosrt_is_games((uint32_t)from, (ins + outs) * sizeof(*vectors)))
        return 0;
    look_again((uint32_t)from, (ins + outs) * sizeof(*vectors));
    for (i = 0; i < ins + outs; ++i) vectors[i] = ((const volatile struct ios_vector *)from)[i];
    return 1;
}

static int is_word(const struct ios_vector *vector) {
    const uint32_t at = (uint32_t)vector->data;
    return vector->bytes == 4 && at != 0 && (at & 3) == 0 && iosrt_is_games(at, 4);
}

static int take_word(const struct ios_vector *vector, uint32_t *out) {
    if (!is_word(vector)) return 0;
    look_again((uint32_t)vector->data, 4);
    *out = *(const volatile uint32_t *)vector->data;
    return 1;
}

/* What a read asks for, and where to: whole cache lines, as others look at them
 * behind this processor's cache. */
static int take_read(const struct ios_request *request, uint32_t most, uint32_t *sector, uint32_t *count,
                     uint32_t *to) {
    struct ios_vector vectors[3];
    if (!take_vectors(request, 2, 1, vectors) || !take_word(&vectors[0], sector) || !take_word(&vectors[1], count))
        return 0;
    *to = (uint32_t)vectors[2].data;
    return *count != 0 && *count <= most && vectors[2].bytes >= *count * IOSRT_SECTOR_BYTES && *to != 0 &&
           (*to & 31) == 0 && iosrt_is_games(*to, *count * IOSRT_SECTOR_BYTES);
}

static int32_t read_card(const struct ios_request *request) {
    struct iosrt_shared_state *const shared = &iosrt_state.shared;
    uint32_t sector, count, to;
    if (!take_read(request, IOSRT_SHARED_MOST_SECTORS, &sector, &count, &to)) return IOSRT_BAD_REQUEST;
    ++shared->reads;
    if (iosrt_card_read_to(sector, count, (uint32_t *)to) != 0) {
        ++shared->failed;
        return IOSRT_CARD_ERROR;
    }
    shared->sectors += count;
    return 0;
}

static int32_t read_drive(const struct ios_request *request) {
    struct iosrt_shared_state *const shared = &iosrt_state.shared_drive;
    uint32_t sector, count, to, done, i;
    int32_t result;
    if (!take_read(request, IOSRT_SHARED_DRIVE_MOST_SECTORS, &sector, &count, &to)) return IOSRT_BAD_REQUEST;
    ++shared->reads;
    /* The whole range, before any of it. */
    result = iosrt_drive_check(sector, count);
    for (done = 0; result == 0 && done < count;) {
        const uint32_t now = count - done < DRIVE_ROOM_SECTORS ? count - done : DRIVE_ROOM_SECTORS;
        uint32_t *const out = (uint32_t *)(to + done * IOSRT_SECTOR_BYTES);
        result = iosrt_drive_read_own(sector + done, now, drive_room);
        if (result != 0) break;
        for (i = 0; i < now * (IOSRT_SECTOR_BYTES / 4); ++i) out[i] = drive_room[i];
        ios_sync_after_write(out, now * IOSRT_SECTOR_BYTES);
        done += now;
    }
    if (result != 0) {
        ++shared->failed;
        return IOSRT_DRIVE_ERROR;
    }
    shared->sectors += count;
    return 0;
}

/* The number of sectors as d2x gives it: past 2^31 it looks like an error. */
static int32_t tell_capacity(const struct ios_request *request) {
    struct ios_vector vector;
    if (!take_vectors(request, 0, 1, &vector) || !is_word(&vector)) return IOSRT_BAD_REQUEST;
    if (!iosrt_state.drive.started) return IOSRT_DRIVE_ERROR;
    look_again((uint32_t)vector.data, 4); /* the rest of its line goes back as it is */
    *(volatile uint32_t *)vector.data = IOSRT_SECTOR_BYTES;
    ios_sync_after_write(vector.data, 4);
    return (int32_t)(iosrt_drive_last_sector() + 1);
}

static int32_t count_bad(struct iosrt_shared_state *shared, int32_t result) {
    if (result == IOSRT_BAD_REQUEST || result == IOSRT_UNKNOWN_REQUEST) ++shared->bad_requests;
    return result;
}

int32_t iosrt_shared_request(const struct ios_request *request) {
    int32_t result = IOSRT_UNKNOWN_REQUEST;
    switch (request->of.ioctlv.command) {
    case IOSRT_SHARED_INIT:
    case IOSRT_SHARED_INSERTED: return iosrt_state.card.started ? 0 : IOSRT_CARD_ERROR;
    case IOSRT_SHARED_READ: result = read_card(request); break;
    case IOSRT_SHARED_WRITE: ++iosrt_state.shared.writes; return IOSRT_READ_ONLY;
    default: break;
    }
    return count_bad(&iosrt_state.shared, result);
}

int32_t iosrt_shared_drive_request(const struct ios_request *request) {
    int32_t result = IOSRT_UNKNOWN_REQUEST;
    switch (request->of.ioctlv.command) {
    case IOSRT_SHARED_DRIVE_REQUEST + IOSRT_SHARED_DRIVE_INIT:
        return iosrt_state.drive.started ? 0 : IOSRT_DRIVE_ERROR;
    case IOSRT_SHARED_DRIVE_REQUEST + IOSRT_SHARED_DRIVE_CAPACITY: result = tell_capacity(request); break;
    case IOSRT_SHARED_DRIVE_REQUEST + IOSRT_SHARED_DRIVE_READ: result = read_drive(request); break;
    case IOSRT_SHARED_DRIVE_REQUEST + IOSRT_SHARED_DRIVE_WRITE:
        ++iosrt_state.shared_drive.writes;
        return IOSRT_READ_ONLY;
    default: break;
    }
    return count_bad(&iosrt_state.shared_drive, result);
}

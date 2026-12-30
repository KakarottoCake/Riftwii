/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */

#include "iosrt_image.h"

#include "iosrt_card.h"
#include "iosrt_disc.h"
#include "iosrt_ios.h"
#include "iosrt_shared.h"
#include "iosrt_usb.h"

static struct iosrt_disc_piece pieces[IOSRT_DISC_PIECES];
static uint32_t device; /* of the image, IOSRT_ON_CARD or IOSRT_ON_DRIVE */
/* The places no write may touch, in what the disc's list left of its room. */
static struct iosrt_card_range *kept;
static uint32_t kept_count;

/* Each piece starts where the last one ended and the last one ends with the
 * disc, so no sector is without an answer and none has two. */
static int is_whole(uint32_t count, uint32_t sectors) {
    int32_t (*const check)(uint32_t, uint32_t) = device == IOSRT_ON_DRIVE ? iosrt_drive_check : iosrt_card_check;
    uint32_t i, at = 0;
    for (i = 0; i < count; ++i) {
        const struct iosrt_disc_piece *const piece = &pieces[i];
        if (piece->at != at || piece->sectors == 0 || piece->sectors > sectors - at) return 0;
        if (piece->card_sector != IOSRT_DISC_HOLE && check(piece->card_sector, piece->sectors) != 0) return 0;
        at += piece->sectors;
    }
    return at == sectors;
}

int32_t iosrt_image_set(const struct iosrt_disc_list *list, uint32_t bytes) {
    const uint32_t *from;
    uint32_t *const to = (uint32_t *)pieces;
    uint32_t count, sectors, i;
    /* Whole cache lines of its own, since what the cache has of it is dropped. */
    if (list == 0 || ((uint32_t)list & 31) != 0 || bytes < sizeof(*list) ||
        bytes > sizeof(*list) + sizeof(pieces) || iosrt_state.disc.set || iosrt_drive_is_busy() ||
        iosrt_state.detour != IOSRT_INSTALLED || iosrt_config.read_hash == 0)
        return IOSRT_BAD_REQUEST;
    ios_sync_before_read(list, (bytes + 31) & ~31u);
    count = list->pieces;
    sectors = list->sectors;
    if (count == 0 || count > IOSRT_DISC_PIECES || bytes != sizeof(*list) + count * sizeof(pieces[0]) ||
        sectors == 0 || sectors > IOSRT_DISC_MOST_SECTORS)
        return IOSRT_BAD_REQUEST;
    device = list->device;
    if (device == IOSRT_ON_CARD ? !iosrt_state.card.started
                                : device != IOSRT_ON_DRIVE || !iosrt_state.drive.started)
        return IOSRT_BAD_REQUEST;
    /* Taken first and checked after, so nobody can change it in between. */
    from = (const uint32_t *)(list + 1);
    for (i = 0; i < count * (sizeof(pieces[0]) / 4); ++i) to[i] = from[i];
    if (!is_whole(count, sectors)) return IOSRT_BAD_REQUEST;
    iosrt_disc_forget();
    iosrt_state.disc.sectors = sectors;
    iosrt_state.disc.pieces = count;
    iosrt_state.disc.set = 1;
    return 0;
}

int32_t iosrt_image_clear(void) {
    iosrt_shared_allow(0, 0);
    kept_count = 0;
    iosrt_state.disc.set = 0;
    return 0;
}

int32_t iosrt_image_allow(const struct iosrt_writes *list, uint32_t bytes) {
    const uint32_t *from;
    uint32_t *to;
    uint32_t first, count, places, most, i;
    iosrt_shared_allow(0, 0);
    kept_count = 0;
    /* A game on a USB drive writes nothing, to the card neither: its pieces are not the
     * card's sectors, so they could not be kept clear of. */
    if (!iosrt_state.disc.set || device != IOSRT_ON_CARD || iosrt_state.drive.started || iosrt_drive_is_busy() ||
        list == 0 || ((uint32_t)list & 31) != 0 || bytes < sizeof(*list))
        return IOSRT_BAD_REQUEST;
    /* The room that the disc's list left; the loader's ios_write_places() is the same sum. */
    most = (IOSRT_DISC_PIECES - iosrt_state.disc.pieces) * sizeof(pieces[0]) / sizeof(*kept);
    if (bytes - sizeof(*list) > most * sizeof(*kept)) return IOSRT_BAD_REQUEST;
    /* The cache may still have what was there before. */
    ios_sync_before_read(list, (bytes + 31) & ~31u);
    first = list->first;
    count = list->count;
    places = list->places;
    /* `places` can't wrap that: it is held against `most` first. */
    if (places > most || bytes != sizeof(*list) + places * sizeof(*kept)) return IOSRT_BAD_REQUEST;
    if (count == 0) return 0;
    if (places == 0) return IOSRT_BAD_REQUEST; /* a game has files */
    /* Taken first and checked after, as above. */
    kept = (struct iosrt_card_range *)&pieces[iosrt_state.disc.pieces];
    from = (const uint32_t *)(list + 1);
    to = (uint32_t *)kept;
    for (i = 0; i < places * (sizeof(*kept) / 4); ++i) to[i] = from[i];
    for (i = 0; i < places; ++i)
        if (iosrt_card_check(kept[i].sector, kept[i].count) != 0) return IOSRT_BAD_REQUEST;
    kept_count = places;
    return iosrt_shared_allow(first, count);
}

/* Neither can wrap: both were checked as sectors a card can have. */
static int meet(uint32_t a, uint32_t a_count, uint32_t b, uint32_t b_count) {
    return a < b ? b - a < a_count : a - b < b_count;
}

int iosrt_image_is_at(uint32_t sector, uint32_t count) {
    uint32_t i;
    for (i = 0; i < kept_count; ++i)
        if (meet(sector, count, kept[i].sector, kept[i].count)) return 1;
    for (i = 0; i < iosrt_state.disc.pieces; ++i) {
        const struct iosrt_disc_piece *const piece = &pieces[i];
        if (piece->card_sector != IOSRT_DISC_HOLE && meet(sector, count, piece->card_sector, piece->sectors)) return 1;
    }
    return 0;
}

int32_t iosrt_image_read(uint32_t sector, uint32_t count) {
    uint32_t low = 0, high, done = 0;
    if (!iosrt_state.disc.set || count == 0 || count > IOSRT_CARD_ROOM_SECTORS ||
        sector >= iosrt_state.disc.sectors || count > iosrt_state.disc.sectors - sector)
        return IOSRT_BAD_REQUEST;
    /* What IOS still writes to the room must not end up in a read, not even in one
     * of a gap. */
    if (iosrt_drive_is_busy()) return IOSRT_DRIVE_ERROR;
    /* The last piece that starts at or before it. */
    high = iosrt_state.disc.pieces;
    while (high - low > 1) {
        const uint32_t middle = low + (high - low) / 2;
        if (pieces[middle].at <= sector) low = middle;
        else high = middle;
    }
    for (; done < count; ++low) {
        const uint32_t inside = sector + done - pieces[low].at;
        uint32_t now = pieces[low].sectors - inside, i;
        if (now > count - done) now = count - done;
        if (pieces[low].card_sector == IOSRT_DISC_HOLE) {
            for (i = 0; i < now * (IOSRT_SECTOR_BYTES / 4); ++i)
                iosrt_card_room[done * (IOSRT_SECTOR_BYTES / 4) + i] = 0;
        } else {
            const uint32_t from = pieces[low].card_sector + inside;
            const int32_t result =
                device == IOSRT_ON_DRIVE ? iosrt_drive_read(from, now, done) : iosrt_card_read(from, now, done);
            if (result != 0) return result;
        }
        done += now;
    }
    return 0;
}

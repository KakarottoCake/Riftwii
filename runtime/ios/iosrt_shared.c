/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-FileCopyrightText: 2009-2022 Waninkoko, davebaol, blackb0x (d2x cIOS)
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* The card for others while RiftWii's program has it, so that it never has two
 * drivers (iosrt.h). The device's name and requests are d2x's (cios-lib's
 * sdhc_server). Unlike there, a close leaves the card as it is, and only the
 * loader starts and stops it: a game may be reading from it. Requests are
 * answered one after the other, those for the game's disc too.
 *
 * iosrt_card_room is never used here: the disc drive's thread may still copy from
 * it when the next request is answered. The card writes into the caller's memory. */

#include "iosrt_shared.h"

#include "iosrt_card.h"
#include "iosrt_disc.h"

/* Another processor's memory: whatever the cache has of it is old. */
static void look_again(uint32_t at, uint32_t bytes) {
    const uint32_t from = at & ~31u;
    ios_sync_before_read((const void *)from, ((at + bytes + 31) & ~31u) - from);
}

static int take_word(const struct ios_vector *vector, uint32_t *out) {
    const uint32_t at = (uint32_t)vector->data;
    if (vector->bytes != 4 || at == 0 || (at & 3) != 0 || !iosrt_is_games(at, 4)) return 0;
    look_again(at, 4);
    *out = *(const volatile uint32_t *)at;
    return 1;
}

static int32_t read_sectors(const struct ios_request *request) {
    const struct ios_vector *const from = request->of.ioctlv.vectors;
    struct iosrt_shared_state *const shared = &iosrt_state.shared;
    struct ios_vector vectors[3];
    uint32_t sector, count, to, i;
    if (request->of.ioctlv.ins != 2 || request->of.ioctlv.outs != 1 || from == 0 || ((uint32_t)from & 3) != 0 ||
        !iosrt_is_games((uint32_t)from, sizeof(vectors)))
        return IOSRT_BAD_REQUEST;
    look_again((uint32_t)from, sizeof(vectors));
    /* Taken once and then checked, so nobody can change them in between. */
    for (i = 0; i < 3; ++i) vectors[i] = ((const volatile struct ios_vector *)from)[i];
    if (!take_word(&vectors[0], &sector) || !take_word(&vectors[1], &count)) return IOSRT_BAD_REQUEST;
    to = (uint32_t)vectors[2].data;
    /* Whole cache lines, as the card writes behind both processors' caches. */
    if (count == 0 || count > IOSRT_SHARED_MOST_SECTORS || vectors[2].bytes < count * IOSRT_SECTOR_BYTES || to == 0 ||
        (to & 31) != 0 || !iosrt_is_games(to, count * IOSRT_SECTOR_BYTES))
        return IOSRT_BAD_REQUEST;
    ++shared->reads;
    if (iosrt_card_read_to(sector, count, (uint32_t *)to) != 0) {
        ++shared->failed;
        return IOSRT_CARD_ERROR;
    }
    shared->sectors += count;
    return 0;
}

int32_t iosrt_shared_request(const struct ios_request *request) {
    int32_t result = IOSRT_UNKNOWN_REQUEST;
    switch (request->of.ioctlv.command) {
    case IOSRT_SHARED_INIT:
    case IOSRT_SHARED_INSERTED: return iosrt_state.card.started ? 0 : IOSRT_CARD_ERROR;
    case IOSRT_SHARED_READ: result = read_sectors(request); break;
    case IOSRT_SHARED_WRITE: ++iosrt_state.shared.writes; return IOSRT_READ_ONLY;
    default: break;
    }
    if (result == IOSRT_BAD_REQUEST || result == IOSRT_UNKNOWN_REQUEST) ++iosrt_state.shared.bad_requests;
    return result;
}

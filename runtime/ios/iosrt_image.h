/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef IOSRT_IMAGE_H
#define IOSRT_IMAGE_H

#include "iosrt.h"

/* A game's disc made of pieces of the card. On RiftWii's own thread only, but
 * for iosrt_state.disc.set, which the disc drive's thread reads. */

/* Takes the list, `bytes` long, and checks all of it before it counts. */
int32_t iosrt_image_set(const struct iosrt_disc_list *list, uint32_t bytes);
int32_t iosrt_image_clear(void);
/* IOSRT_WRITES_ALLOW: takes and checks that list the same way. Any answer but 0, and
 * no write is allowed, whatever was before. */
int32_t iosrt_image_allow(const struct iosrt_writes *list, uint32_t bytes);
/* Whether any of these sectors of the card is the image's, or in a place given with
 * the writes. */
int iosrt_image_is_at(uint32_t sector, uint32_t count);
/* Those sectors of the disc into iosrt_card_room. */
int32_t iosrt_image_read(uint32_t sector, uint32_t count);

#endif

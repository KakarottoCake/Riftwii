/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef IOSRT_CARD_H
#define IOSRT_CARD_H

#include "iosrt.h"

/* The SD card through IOS's own /dev/sdio/slot0. Only RiftWii's process calls
 * these: a handle is only good for the process that opened it. Each answers with 0, IOSRT_BAD_REQUEST for a range
 * no card has, or IOSRT_CARD_ERROR, with iosrt_state.card saying why. */

/* What was read last. */
extern uint32_t iosrt_card_room[IOSRT_CARD_ROOM_SECTORS * IOSRT_SECTOR_BYTES / 4];

int32_t iosrt_card_start(void);
int32_t iosrt_card_stop(void);
/* Whether this many sectors from there on can be on the card. */
int32_t iosrt_card_check(uint32_t sector, uint32_t count);
/* Into iosrt_card_room, from its sector `room_at` on. */
int32_t iosrt_card_read(uint32_t sector, uint32_t count, uint32_t room_at);
/* To other memory, which the caller has checked: whole cache lines. */
int32_t iosrt_card_read_to(uint32_t sector, uint32_t count, uint32_t *to);
/* From other memory, the same. Whether these sectors may be written is the caller's
 * to know (iosrt_shared.c, the only one). 0 only once the card says that it is done. */
int32_t iosrt_card_write_from(uint32_t sector, uint32_t count, uint32_t *from);

#endif

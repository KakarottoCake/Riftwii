/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef IOSRT_USB_H
#define IOSRT_USB_H

#include "iosrt.h"

/* A USB drive through IOS58's own /dev/usb/ven. Only RiftWii's process calls
 * these. There is no way to write to a drive here. Each answers with 0,
 * IOSRT_BAD_REQUEST, or IOSRT_DRIVE_ERROR, with iosrt_state.drive saying why. */

/* START STOP UNIT, for a drive that says it waits for that: answer at once, start,
 * and never the bit for loading or ejecting. Without the start bit it would stop the
 * drive, so these bytes are only ever sent as they are. */
#define IOSRT_WAKE_DRIVE {0x1B010000u, 0x01000000u, 0}
#define IOSRT_WAITS_TO_START 0x020402u /* that sense */

/* Only the drive RiftWii describes, and only when there is one of it. */
int32_t iosrt_drive_start(const struct iosrt_drive *wanted);
/* 0 only once nothing of IOS's can still write to the program's memory and its
 * USB driver has closed the handle. After an error it may be asked again. */
int32_t iosrt_drive_stop(void);
/* Whether IOS still owes an answer, and so may still write to iosrt_card_room. */
int iosrt_drive_is_busy(void);
/* As iosrt_card_check and iosrt_card_read, and into the same room. */
int32_t iosrt_drive_check(uint32_t sector, uint32_t count);
int32_t iosrt_drive_read(uint32_t sector, uint32_t count, uint32_t room_at);
/* The same into another room, which must be the program's own for good: a request that
 * IOS never answers may still write there later. In whole cache lines. */
int32_t iosrt_drive_read_own(uint32_t sector, uint32_t count, uint32_t *room);
uint32_t iosrt_drive_last_sector(void);

#endif

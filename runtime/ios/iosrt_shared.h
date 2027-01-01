/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef IOSRT_SHARED_H
#define IOSRT_SHARED_H

#include "iosrt_ios.h"

/* An ioctlv of IOSRT_SHARED_CARD. 0, or an error: one of iosrt.h's. */
int32_t iosrt_shared_request(const struct ios_request *request);
int32_t iosrt_shared_drive_request(const struct ios_request *request);
/* From iosrt_image_allow only, or with no sectors the end of it. */
int32_t iosrt_shared_allow(uint32_t first, uint32_t count);

#endif

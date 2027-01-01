/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef IOSRT_DISC_H
#define IOSRT_DISC_H

#include "iosrt.h"

extern const volatile struct iosrt_config iosrt_config;
/* Written by the kernel's call and by the disc drive's program. */
extern struct iosrt_state iosrt_state;

/* From the kernel, after each module it has loaded: `header` is that module's. */
void iosrt_module_loaded(uint32_t header);

/* Nothing counted, no error and no offset left of an earlier image. Only while
 * none is set. */
void iosrt_disc_forget(void);

/* Whether all of it is the game's memory, in MEM1 or MEM2. */
int iosrt_is_games(uint32_t at, uint32_t bytes);

/* In place of the disc drive program's own two routines, on its thread. */
int32_t iosrt_disc_ioctl(uint32_t *request, int32_t handle);
int32_t iosrt_disc_command(uint32_t *command, uint32_t *out, uint32_t out_bytes);

#endif

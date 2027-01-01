// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The pretend clock of tests/oggplayer_tests.cpp.
#pragma once
#include <gccore.h>

#ifdef __cplusplus
extern "C" {
#endif
u64 gettime(void);
u64 millisecs_to_ticks(u64 milliseconds);
#ifdef __cplusplus
}
#endif

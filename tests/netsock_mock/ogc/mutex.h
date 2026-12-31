// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <network.h>

// libogc's mutexes, as the menu's socket sends take one (netsock.cpp's
// SendLock): the host tests run one thread, so locking always succeeds.
using mutex_t = u32;
#define LWP_MUTEX_NULL 0xffffffffu
inline s32 LWP_MutexInit(mutex_t* mutex, bool) {
    *mutex = 1;
    return 0;
}
inline s32 LWP_MutexLock(mutex_t) { return 0; }
inline s32 LWP_MutexUnlock(mutex_t) { return 0; }

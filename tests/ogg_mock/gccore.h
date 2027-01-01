// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// What vendor-libgui/source/oggplayer.c needs of libogc, on a pretend clock
// (tests/oggplayer_tests.cpp).
#pragma once
#include <stdint.h>
#include <unistd.h>

typedef uint8_t u8;
typedef int32_t s32;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int lwp_t;
typedef int lwpq_t;
#define LWP_THREAD_NULL (-1)
#define LWP_TQUEUE_NULL (-1)

#ifdef __cplusplus
extern "C" {
#endif
s32 LWP_CreateThread(lwp_t* thread, void* entry, void* argument, void* stack, u32 stack_bytes, u8 priority);
s32 LWP_JoinThread(lwp_t thread, void** value);
s32 LWP_InitQueue(lwpq_t* queue);
void LWP_CloseQueue(lwpq_t queue);
s32 LWP_ThreadSleep(lwpq_t queue);
void LWP_ThreadSignal(lwpq_t queue);
int mock_usleep(unsigned microseconds);
#ifdef __cplusplus
}
#endif

// The player's waits move the pretend clock on.
#define usleep mock_usleep

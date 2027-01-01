// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// runtime/rtfat.c as it is, for a host without memory below 4 GiB (high_memory.hpp).
#include "high_memory.hpp"

#include "rtbytes.h"
#include "rtfat.h"
// It is C: `op->state = a ? S_ENTRY_TERM : op->next_state` is fine there, and GCC's -Wextra
// warns of it in C++ only.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wextra"
#endif
#define uintptr_t HighAddress
#include "../runtime/rtfat.c"

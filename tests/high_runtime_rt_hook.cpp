// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// runtime/resident/rt_hook.c as it is, for a host without memory below 4 GiB
// (high_memory.hpp). What takes addresses takes them as HighAddress here.
#include "high_memory.hpp"

#include "resident/rt_hook.h"
#include "rtbytes.h"
#include "rtfs.h"
#define uintptr_t HighAddress
#include "../runtime/resident/rt_hook.c"

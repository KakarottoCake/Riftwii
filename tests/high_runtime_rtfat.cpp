// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// runtime/rtfat.c as it is, for a host without memory below 4 GiB (high_memory.hpp).
#include "high_memory.hpp"

#include "rtbytes.h"
#include "rtfat.h"
#define uintptr_t HighAddress
#include "../runtime/rtfat.c"

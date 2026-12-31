// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <gccore.h>
// The test's own clock (d2xsd_tests.cpp): ticks are milliseconds.
u64 gettime();
u64 ticks_to_millisecs(u64 ticks);

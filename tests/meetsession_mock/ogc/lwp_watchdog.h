// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

using u64 = std::uint64_t;

extern u64 meetsession_test_time;

inline u64 gettime() { return meetsession_test_time; }
inline u64 ticks_to_millisecs(u64 ticks) { return ticks; }

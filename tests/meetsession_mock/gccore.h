// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

using u32 = std::uint32_t;

constexpr u32 PAD_BUTTON_B = 0x0002;

u32 PAD_ScanPads();
u32 PAD_ButtonsHeld(int channel);

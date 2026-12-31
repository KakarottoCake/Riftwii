// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

using s32 = std::int32_t;
using u32 = std::uint32_t;

constexpr s32 WPAD_ERR_NONE = 0;
constexpr u32 WPAD_BUTTON_B = 0x0008;
constexpr u32 WPAD_CLASSIC_BUTTON_B = 0x0100;

s32 WPAD_Probe(int channel, u32* type);
void WPAD_ScanPads();
u32 WPAD_ButtonsHeld(int channel);

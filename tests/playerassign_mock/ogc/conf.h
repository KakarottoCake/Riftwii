// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2008 Hector Martin (libogc conf_pads interface)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

using s32 = std::int32_t;
using u32 = std::uint32_t;
constexpr s32 CONF_BIGARRAY = 1;
constexpr s32 CONF_EBADVALUE = -0x6006;

struct conf_pad_device {
    std::uint8_t bdaddr[6];
    char name[64];
};

struct conf_pads {
    std::uint8_t num_registered;
    conf_pad_device registered[10];
    conf_pad_device active[4];
    conf_pad_device balance_board;
    conf_pad_device unknown;
};

s32 CONF_GetType(const char* name);
s32 CONF_GetLength(const char* name);
s32 CONF_GetPadDevices(conf_pads* pads);
s32 CONF_SetPadDevices(const conf_pads* pads);
s32 CONF_SaveChanges();

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

constexpr std::uint32_t kGcLeft = 0x0001, kGcRight = 0x0002, kGcDown = 0x0004, kGcUp = 0x0008;
constexpr std::uint32_t kGcZ = 0x0010, kGcR = 0x0020, kGcL = 0x0040;
constexpr std::uint32_t kGcA = 0x0100, kGcB = 0x0200, kGcX = 0x0400, kGcY = 0x0800, kGcStart = 0x1000;
constexpr std::uint32_t kWrLeft = 0x0001, kWrRight = 0x0002, kWrDown = 0x0004, kWrUp = 0x0008, kWrPlus = 0x0010;
constexpr std::uint32_t kWr2 = 0x0100, kWr1 = 0x0200, kWrB = 0x0400, kWrA = 0x0800, kWrMinus = 0x1000;

// Four PADStatus records. Error -1 means no controller is plugged in.
struct Pads {
    std::uint8_t s[48]{};

    Pads() {
        for (int port = 0; port < 4; ++port) s[port * 12 + 10] = 0xFF;
    }

    std::uint8_t* plug(int port, std::uint32_t buttons = 0) {
        std::uint8_t* status = s + port * 12;
        status[0] = static_cast<std::uint8_t>(buttons >> 8);
        status[1] = static_cast<std::uint8_t>(buttons);
        status[10] = 0;
        return status;
    }

    std::uint8_t* plug(int index, std::uint32_t buttons, int stick_x, int stick_y) {
        auto* status = plug(index, buttons);
        status[2] = static_cast<std::uint8_t>(stick_x);
        status[3] = static_cast<std::uint8_t>(stick_y);
        return status;
    }

    Pads& port(int index, std::uint32_t buttons, int stick_x = 0, int stick_y = 0) {
        plug(index, buttons, stick_x, stick_y);
        return *this;
    }
};

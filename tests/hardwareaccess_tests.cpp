// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/hardwareaccess.hpp"

#include <iostream>

using namespace riftwii;

int main() {
    int failures = 0;
    const auto expect = [&](std::uint32_t value, bool ctgpr, GameHardwareAccess want) {
        if (game_hardware_access(value, ctgpr) == want) return;
        std::cerr << "FAILED: register 0x" << std::hex << value << std::dec << ", CTGP-R " << ctgpr << std::endl;
        ++failures;
    };
    // The menu's access, carried into a game under the menu's IOS.
    expect(0xFFFFFFFF, false, GameHardwareAccess::TurnedOff);
    expect(0xFFFFFFFF, true, GameHardwareAccess::Kept);
    // Gone with an IOS reload, or never there: the register is left alone.
    for (const std::uint32_t off : {0x00000000u, 0x00000001u, 0x7FFFFFFFu, 0xFFFFFFFEu}) {
        expect(off, false, GameHardwareAccess::AlreadyOff);
        expect(off, true, GameHardwareAccess::AlreadyOff);
    }
    if (failures == 0) std::cout << "hardwareaccess: all passed" << std::endl;
    return failures == 0 ? 0 : 1;
}

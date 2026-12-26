// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gcwii_pads.hpp"

#include <cstring>

// Each controller form compiles this test with its own runtime and check macros.
static void TestClassicHomeMenuPointer() {
    // A Classic Controller opens HOME on its own channel. The menu follows
    // the left stick even in forms that use the right stick for pointing.
    rthome h;
    std::memset(&h, 0, sizeof(h));
    h.press = 50;
    h.wait = 1000;
    h.linger = 100;
    h.channel = RTHOME_NO_CHANNEL;
    std::uint8_t pad[12] = {};
    pad[0] = static_cast<std::uint8_t>(kGcStart >> 8);  // HOME held, as Start
    EXPECT_EQ(rthome_ask(&h, 1, 1, pad, kGcStart, 10), 1);
    EXPECT_EQ(rthome_stand_in(&h, 10), 1u);  // on its number's channel
    EXPECT_EQ(rthome_stand_in(&h, 60), 1u);  // HOME pressed, the game's turn
    rthome_menu_frame(&h, 70);
    EXPECT_EQ(rthome_menu_open(&h), 1);
    std::uint32_t hold, trig, release;
    std::int32_t axes[6], pointer[2];
    // Each PADRead: port 1 as the Classic Controller is placed there, HOME
    // still held (the press's own, not taken again), then let go; the left
    // stick full right, the right stick full left.
    std::uint32_t t = 80;
    for (int i = 0; i < 8; ++i, t += 16) {
        Pads ports;
        std::uint8_t* p = ports.plug(1, i < 2 ? kGcStart : 0, 100, 0);
        p[4] = static_cast<std::uint8_t>(static_cast<std::int8_t>(-100));
        rthome_pads_map(&h, ports.s, t, 1u << 1, 0u, RTHOME_PORT_MAP_SAME);
        rthome_classic(&h, t, &hold, &trig, &release, axes);
        rthome_menu_frame(&h, t);
        rthome_remote(&h, &hold, &trig, &release, pointer);
        EXPECT_EQ(hold & RTHOME_WR_HOME, 0u);
    }
    EXPECT_TRUE(pointer[0] > 0);  // right, with the left stick
    EXPECT_EQ(pointer[1], 0);
    // The right stick alone moves it no further.
    const std::int32_t at = pointer[0];
    for (int i = 0; i < 4; ++i, t += 16) {
        Pads ports;
        std::uint8_t* p = ports.plug(1);
        p[4] = static_cast<std::uint8_t>(static_cast<std::int8_t>(-100));
        p[5] = static_cast<std::uint8_t>(static_cast<std::int8_t>(100));
        rthome_pads_map(&h, ports.s, t, 1u << 1, 0u, RTHOME_PORT_MAP_SAME);
        rthome_classic(&h, t, &hold, &trig, &release, axes);
        rthome_menu_frame(&h, t);
        rthome_remote(&h, &hold, &trig, &release, pointer);
    }
    EXPECT_EQ(pointer[0], at);
    EXPECT_EQ(pointer[1], 0);
    // a (A as it plays) picks in the menu: the Wii Remote's A, not the
    // sideways layout's 2 (console, 5 Dec: A did nothing there).
    Pads pick;
    pick.plug(1, kGcA);
    rthome_pads_map(&h, pick.s, t, 1u << 1, 0u, RTHOME_PORT_MAP_SAME);
    rthome_classic(&h, t, &hold, &trig, &release, axes);
    rthome_menu_frame(&h, t);
    rthome_remote(&h, &hold, &trig, &release, pointer);
    EXPECT_EQ(trig & RTHOME_WR_A, static_cast<std::uint32_t>(RTHOME_WR_A));
    EXPECT_EQ(trig & kWr2, 0u);
    t += 16;
    // HOME pressed again closes the menu: the Wii Remote's HOME, newly.
    Pads again;
    again.plug(1, kGcStart);
    rthome_pads_map(&h, again.s, t, 1u << 1, 0u, RTHOME_PORT_MAP_SAME);
    rthome_classic(&h, t, &hold, &trig, &release, axes);
    rthome_remote(&h, &hold, &trig, &release, pointer);
    EXPECT_EQ(trig & RTHOME_WR_HOME, static_cast<std::uint32_t>(RTHOME_WR_HOME));
}

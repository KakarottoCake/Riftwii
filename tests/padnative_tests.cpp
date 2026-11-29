// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Wii's own GameCube ports in a game with no PADRead (runtime/rtnative.h):
// the SI's input words turned into a PADStatus against an origin taken at
// rest, X+Y+Start for a new one, and a port with no controller.
#include <cstdint>
#include <cstring>
#include <iostream>

extern "C" {
#include "rtgcad.h"
#include "rtnative.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

const std::uint32_t kTicksPerMs = 60750;

// The SI's first input word: the buttons' two bytes (the always-set bit in
// the second), then stick x and y.
std::uint32_t High(std::uint16_t buttons, std::uint8_t x, std::uint8_t y) {
    return (std::uint32_t(buttons) << 16) | 0x00800000u | (std::uint32_t(x) << 8) | y;
}
// The second: C-stick x and y, then L and R.
std::uint32_t Low(std::uint8_t cx, std::uint8_t cy, std::uint8_t l, std::uint8_t r) {
    return (std::uint32_t(cx) << 24) | (std::uint32_t(cy) << 16) | (std::uint32_t(l) << 8) | r;
}

struct Port {
    struct rtnative_port p;
    std::uint8_t status[RTNATIVE_STATUS_BYTES];
    Port() {
        std::memset(&p, 0, sizeof(p));
        std::memset(status, 0, sizeof(status));
    }
    int Read(std::uint32_t high, std::uint32_t low, std::uint32_t ms) {
        return rtnative_port(&p, high, low, ms * kTicksPerMs, kTicksPerMs, status);
    }
    std::uint16_t Buttons() const { return std::uint16_t((status[0] << 8) | status[1]); }
    int StickX() const { return static_cast<std::int8_t>(status[2]); }
    int StickY() const { return static_cast<std::int8_t>(status[3]); }
};

// No answer (ERRSTAT): no controller, and the port forgets its origin.
void TestNoController() {
    Port port;
    EXPECT_EQ(port.Read(0x80000000u, 0, 10), 0);
    EXPECT_EQ(port.status[10], 0xFF);
    // All ones (the error bit) and all zeros (no always-set bit): none.
    EXPECT_EQ(port.Read(0xFFFFFFFFu, 0xFFFFFFFFu, 20), 0);
    EXPECT_EQ(port.status[10], 0xFF);
    EXPECT_EQ(port.Read(0, 0, 30), 0);
    EXPECT_EQ(port.status[10], 0xFF);
}

// A controller at rest a little off the middle: three steady readings make
// its origin, so it then reads as centred; buttons pass through.
void TestOriginAtRest() {
    Port port;
    const std::uint32_t low = Low(126, 131, 20, 22);
    EXPECT_TRUE(port.Read(High(0, 133, 124), low, 10) & RTNATIVE_PRESENT);
    EXPECT_EQ(port.status[10], 0);
    EXPECT_EQ(port.StickX(), 0);  // no origin yet: reads at rest
    port.Read(High(0, 133, 124), low, 26);
    port.Read(High(0, 134, 124), low, 42);
    EXPECT_EQ(port.p.has_origin, 1);
    port.Read(High(0x0100, 134, 124), low, 58);  // A
    EXPECT_EQ(port.Buttons(), 0x0100);
    EXPECT_EQ(port.StickX(), 0);
    EXPECT_EQ(port.StickY(), 0);
    port.Read(High(0, 200, 60), low, 74);
    EXPECT_EQ(port.StickX(), 66);
    EXPECT_EQ(port.StickY(), -64);
    // The always-set bit and the origin bit never show as buttons.
    port.Read(High(0x2000, 134, 124), low, 90);
    EXPECT_EQ(port.Buttons(), 0);
}

// A stick held from the start never settles: after the wait it takes the
// middle (the trigger, at rest, its own reading).
void TestOriginWait() {
    Port port;
    const std::uint32_t low = Low(128, 128, 30, 0);
    port.Read(High(0, 250, 128), low, 0);
    port.Read(High(0, 250, 128), low, 200);
    EXPECT_EQ(port.p.has_origin, 0);
    port.Read(High(0, 250, 128), low, 520);
    EXPECT_EQ(port.p.has_origin, 1);
    EXPECT_EQ(port.p.origin[0], 128);
    EXPECT_EQ(port.p.origin[4], 30);
    EXPECT_EQ(port.StickX(), 122);
}

// X+Y+Start held three seconds: the sticks where they are become the
// middle, once per hold.
void TestRecalibrate() {
    Port port;
    const std::uint32_t low = Low(128, 128, 0, 0);
    for (std::uint32_t ms = 0; ms < 60; ms += 16) port.Read(High(0, 128, 128), low, ms);
    EXPECT_EQ(port.p.has_origin, 1);
    port.Read(High(0x1C00, 150, 128), low, 100);
    port.Read(High(0x1C00, 150, 128), low, 2000);
    EXPECT_EQ(port.p.origin[0], 128);
    port.Read(High(0x1C00, 150, 128), low, 3200);
    EXPECT_EQ(port.p.origin[0], 150);
    port.Read(High(0, 150, 128), low, 3300);
    EXPECT_EQ(port.StickX(), 0);
}

// Movement: a button or a player's step on a stick counts, a wobble doesn't,
// and a controller just plugged in isn't a player yet.
void TestMoved() {
    Port port;
    const std::uint32_t low = Low(128, 128, 0, 0);
    EXPECT_FALSE(port.Read(High(0x0100, 128, 128), low, 0) & RTNATIVE_MOVED);
    for (std::uint32_t ms = 16; ms < 80; ms += 16) port.Read(High(0, 128, 128), low, ms);
    EXPECT_FALSE(port.Read(High(0, 130, 127), low, 96) & RTNATIVE_MOVED);
    EXPECT_TRUE(port.Read(High(0, 160, 127), low, 112) & RTNATIVE_MOVED);
    EXPECT_TRUE(port.Read(High(0x0200, 160, 127), low, 128) & RTNATIVE_MOVED);
}

}  // namespace

int main() {
    TestNoController();
    TestOriginAtRest();
    TestOriginWait();
    TestRecalibrate();
    TestMoved();
    if (g_failures == 0) {
        std::cout << "ALL PAD NATIVE TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}

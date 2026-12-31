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
    // Eased along two steps a read: it counts once it has gone ten from the
    // reading last counted, then starts again from there.
    std::uint32_t ms = 144;
    int moved = 0;
    for (std::uint8_t x = 162; x <= 168; x += 2, ms += 16) moved |= port.Read(High(0x0200, x, 127), low, ms);
    EXPECT_FALSE(moved & RTNATIVE_MOVED);  // 168: eight from 160
    EXPECT_TRUE(port.Read(High(0x0200, 170, 127), low, ms) & RTNATIVE_MOVED);
    EXPECT_FALSE(port.Read(High(0x0200, 172, 127), low, ms + 16) & RTNATIVE_MOVED);
}

// The wait's end: an axis that only just came to rest (never steady) takes
// the middle, not its reading; the steady ones keep theirs.
void TestOriginUnsettledAxis() {
    Port port;
    const std::uint32_t low = Low(128, 128, 0, 0);
    port.Read(High(0, 250, 130), low, 0);
    port.Read(High(0, 250, 130), low, 200);
    port.Read(High(0, 150, 130), low, 520);  // X at rest at last, Y steady throughout
    port.Read(High(0, 128, 130), low, 540);
    EXPECT_EQ(port.StickX(), 0);  // X's origin the middle
    EXPECT_EQ(port.StickY(), 0);  // Y's origin its steady 130
}

}  // namespace

// A port with a controller is asked at every read; an empty one (or one
// never asked) every RTNATIVE_PROBE_MS, so a controller plugged in is found.
void TestAsk() {
    struct rtnative n;
    std::memset(&n, 0, sizeof(n));
    EXPECT_TRUE(rtnative_ask(&n, 0, 10 * kTicksPerMs, kTicksPerMs));   // never asked
    rtnative_take(&n, 0, RTNATIVE_NO_ANSWER, 0, 0, 10 * kTicksPerMs);
    EXPECT_FALSE(rtnative_ask(&n, 0, 20 * kTicksPerMs, kTicksPerMs));
    EXPECT_FALSE(rtnative_ask(&n, 0, (10 + RTNATIVE_PROBE_MS - 1) * kTicksPerMs, kTicksPerMs));
    EXPECT_TRUE(rtnative_ask(&n, 0, (10 + RTNATIVE_PROBE_MS) * kTicksPerMs, kTicksPerMs));
    // Too busy to send: tried again at the next read, no wait.
    rtnative_take(&n, 0, RTNATIVE_NOT_ASKED, 0, 0, (10 + RTNATIVE_PROBE_MS) * kTicksPerMs);
    EXPECT_TRUE(rtnative_ask(&n, 0, (11 + RTNATIVE_PROBE_MS) * kTicksPerMs, kTicksPerMs));
    // Answered "no controller" just now: not again until the next probe time.
    rtnative_take(&n, 0, RTNATIVE_NO_ANSWER, 0, 0, (11 + RTNATIVE_PROBE_MS) * kTicksPerMs);
    EXPECT_FALSE(rtnative_ask(&n, 0, (20 + RTNATIVE_PROBE_MS) * kTicksPerMs, kTicksPerMs));
    // A controller answers: asked at every read from then on.
    rtnative_take(&n, 0, RTNATIVE_ANSWERED, High(0, 128, 128), Low(128, 128, 0, 0), (21 + RTNATIVE_PROBE_MS) * kTicksPerMs);
    EXPECT_TRUE(rtnative_ask(&n, 0, (22 + RTNATIVE_PROBE_MS) * kTicksPerMs, kTicksPerMs));
    EXPECT_TRUE(rtnative_ask(&n, 0, (23 + RTNATIVE_PROBE_MS) * kTicksPerMs, kTicksPerMs));
    // Another port is its own.
    EXPECT_TRUE(rtnative_ask(&n, 1, (23 + RTNATIVE_PROBE_MS) * kTicksPerMs, kTicksPerMs));
}

// A port's words after a transfer: an answer kept, no answer as no
// controller, not asked (busy, or late) the last words standing.
void TestTake() {
    struct rtnative n;
    std::memset(&n, 0, sizeof(n));
    const std::uint32_t h = High(0x0100, 128, 128), l = Low(128, 128, 0, 0);
    rtnative_take(&n, 2, RTNATIVE_ANSWERED, h, l, 10 * kTicksPerMs);
    EXPECT_EQ(n.high[2], h);
    EXPECT_EQ(n.low[2], l);
    rtnative_take(&n, 2, RTNATIVE_NOT_ASKED, 0, 0, 20 * kTicksPerMs);
    EXPECT_EQ(n.high[2], h);
    EXPECT_EQ(n.low[2], l);
    rtnative_take(&n, 2, RTNATIVE_NO_ANSWER, 0, 0, 30 * kTicksPerMs);
    Port port;
    EXPECT_EQ(port.Read(n.high[2], n.low[2], 30), 0);
    EXPECT_EQ(port.status[10], 0xFF);
    // Gone: the port waits for the next probe.
    EXPECT_FALSE(rtnative_ask(&n, 2, 40 * kTicksPerMs, kTicksPerMs));
}

// The read command carries each port's motor (the stand-in's rumble,
// #658): the third byte's low bit, as the SDK's polling command has it.
void TestMotorCommand() {
    struct rtnative n;
    std::memset(&n, 0, sizeof(n));
    EXPECT_TRUE(rtnative_command(&n, 0) == 0x40030000u);
    n.motor = 1u << 2;
    EXPECT_TRUE(rtnative_command(&n, 2) == 0x40030100u);
    EXPECT_TRUE(rtnative_command(&n, 0) == 0x40030000u);
    EXPECT_TRUE(rtnative_command(&n, 3) == 0x40030000u);
    // A channel past the four: motor off.
    n.motor = 0xFFFFFFFFu;
    EXPECT_TRUE(rtnative_command(&n, 4) == 0x40030000u);
}

int main() {
    TestMotorCommand();
    TestNoController();
    TestOriginAtRest();
    TestOriginWait();
    TestRecalibrate();
    TestMoved();
    TestOriginUnsettledAxis();
    TestAsk();
    TestTake();
    if (g_failures == 0) {
        std::cout << "ALL PAD NATIVE TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// GameCube controllers as a sideways Wii Remote (runtime/rtgcwii.h with
// RT_PAD_FORM_SIDEWAYS, #587): #587's default sideways layout, the D-pad
// (and the control stick past half way) turned as the screen shows it held
// sideways, the C-stick tilting the remote while the game has the camera off
// and moving the pointer while it's on, and R shaking it. This test compiles
// rtgcwii.c and rthome.c itself, with the form's define, as the pad builds
// that carry it do.
#include <cstdint>
#include <cstring>
#include <iostream>

extern "C" {
#include "rtdeliver.h"
#include "rtgcad.h"
#include "rtgcwii.h"
#include "rthome.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto expect_a_ = (a); const auto expect_b_ = (b); if (expect_a_ != expect_b_) { std::cerr << "FAILED: " #a " == " #b " (" << expect_a_ << " != " << expect_b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

constexpr std::uint32_t kGcLeft = 0x0001, kGcRight = 0x0002, kGcDown = 0x0004, kGcUp = 0x0008;
constexpr std::uint32_t kGcZ = 0x0010, kGcR = 0x0020, kGcL = 0x0040;
constexpr std::uint32_t kGcA = 0x0100, kGcB = 0x0200, kGcX = 0x0400, kGcY = 0x0800, kGcStart = 0x1000;
constexpr std::uint32_t kWrLeft = 0x0001, kWrRight = 0x0002, kWrDown = 0x0004, kWrUp = 0x0008, kWrPlus = 0x0010;
constexpr std::uint32_t kWr2 = 0x0100, kWr1 = 0x0200, kWrB = 0x0400, kWrA = 0x0800, kWrMinus = 0x1000;
constexpr std::uint32_t kGrace = 300;

struct Pads {
    std::uint8_t s[48];
    Pads() {
        std::memset(s, 0, sizeof(s));
        for (int i = 0; i < 4; ++i) s[i * 12 + 10] = 0xFF;
    }
    std::uint8_t* plug(int port, std::uint32_t buttons = 0) {
        std::uint8_t* p = s + port * 12;
        p[0] = static_cast<std::uint8_t>(buttons >> 8);
        p[1] = static_cast<std::uint8_t>(buttons);
        p[10] = 0;
        return p;
    }
};

rtgcwii fresh() {
    rtgcwii w;
    std::memset(&w, 0, sizeof(w));
    w.slot.grace = kGrace;
    w.shape.pointer_show = 2000;
    return w;
}

std::uint32_t map(std::uint32_t buttons, int stick_x = 0, int stick_y = 0) {
    std::uint8_t pad[12] = {};
    pad[0] = static_cast<std::uint8_t>(buttons >> 8);
    pad[1] = static_cast<std::uint8_t>(buttons);
    pad[2] = static_cast<std::uint8_t>(static_cast<std::int8_t>(stick_x));
    pad[3] = static_cast<std::uint8_t>(static_cast<std::int8_t>(stick_y));
    return rtgcwii_map_sideways(pad);
}

// The buttons, one by one: A 2, B 1, X A, Y B, Z -, Start +; L and R
// nothing (R is the shake, L the pointer's switch).
void TestButtons() {
    const struct {
        std::uint32_t gc, wii;
    } cases[] = {{kGcA, kWr2},    {kGcB, kWr1},         {kGcX, kWrA}, {kGcY, kWrB},
                 {kGcZ, kWrMinus}, {kGcStart, kWrPlus}, {kGcL, 0u},   {kGcR, 0u}};
    for (const auto& c : cases) EXPECT_EQ(map(c.gc), c.wii);
}

// The D-pad turned as the screen shows it held sideways (D-pad on the
// left): screen left is the remote's Up, right its Down, up its Right,
// down its Left; the control stick past half way the same.
void TestTurnedDpad() {
    EXPECT_EQ(map(kGcLeft), kWrUp);
    EXPECT_EQ(map(kGcRight), kWrDown);
    EXPECT_EQ(map(kGcUp), kWrRight);
    EXPECT_EQ(map(kGcDown), kWrLeft);
    EXPECT_EQ(map(0, -72, 0), kWrUp);
    EXPECT_EQ(map(0, 72, 0), kWrDown);
    EXPECT_EQ(map(0, 0, 72), kWrRight);
    EXPECT_EQ(map(0, 0, -72), kWrLeft);
    EXPECT_EQ(map(0, 72, 72), kWrDown | kWrRight);  // a diagonal
    EXPECT_EQ(map(0, 20, 0), 0u);                    // under half way: nothing
}

// Tilt: the C-stick held right steers right (gravity from -Y towards -Z),
// left the other way; gravity's length stays 1 g; centred, the remote lies
// still.
void TestTilt() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0);
    rtgcwii_pads(&w, p.s, 1);
    rtshape_out f;
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc[0], 0);
    EXPECT_EQ(f.acc[1], -RTHOME_AXIS_FULL);
    EXPECT_EQ(f.acc[2], 0);
    // KPAD's acc_vertical level too (cos 1, sin 0).
    EXPECT_EQ(f.vertical[0], RTHOME_AXIS_FULL);
    EXPECT_EQ(f.vertical[1], 0);
    s[4] = 72;  // C-stick full right
    rtgcwii_pads(&w, p.s, 17);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc[0], 0);
    EXPECT_EQ(f.acc[2], -RTGCWII_TILT_SIN);
    // acc_vertical turns with the tilt, as KPAD works it out from acc:
    // (sqrt(x^2 + y^2), -z) over acc's length (New Super Mario Bros. Wii's
    // tilting platforms read it; awesome, console 29 Nov).
    EXPECT_TRUE(f.vertical[1] >= RTGCWII_TILT_SIN && f.vertical[1] <= RTGCWII_TILT_SIN + 1);
    EXPECT_TRUE(f.vertical[0] > 0 && f.vertical[0] < RTHOME_AXIS_FULL);
    EXPECT_TRUE(f.vertical[0] >= -f.acc[1] && f.vertical[0] <= -f.acc[1] + 1);
    EXPECT_TRUE(f.acc[1] < 0);
    const int len2 = f.acc[1] * f.acc[1] + f.acc[2] * f.acc[2];
    EXPECT_TRUE(len2 <= RTHOME_AXIS_FULL * RTHOME_AXIS_FULL && len2 > (RTHOME_AXIS_FULL - 1) * (RTHOME_AXIS_FULL - 1));
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);
    EXPECT_EQ(f.pointer_shown, 0);
    s[4] = static_cast<std::uint8_t>(-72);  // full left
    rtgcwii_pads(&w, p.s, 33);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc[2], RTGCWII_TILT_SIN);
    EXPECT_TRUE(f.vertical[1] <= -RTGCWII_TILT_SIN && f.vertical[1] >= -RTGCWII_TILT_SIN - 1);
    s[4] = static_cast<std::uint8_t>(-36);  // half left: about half as far
    rtgcwii_pads(&w, p.s, 49);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_TRUE(f.acc[2] > 0 && f.acc[2] < RTGCWII_TILT_SIN);
    // The Nunchuk's fields stay at rest in this form.
    EXPECT_EQ(f.stick[0], 0);
    EXPECT_EQ(f.fs_acc[1], -RTHOME_AXIS_FULL);
}

// The camera on (a pointer menu): the C-stick moves the pointer instead,
// and the remote lies still; off again: tilt again.
void TestCamera() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0);
    rtgcwii_camera(&w, 0, 1);
    s[4] = 72;
    rtgcwii_pads(&w, p.s, 1);
    rtgcwii_pads(&w, p.s, 17);
    rtshape_out f;
    rtgcwii_sideways(&w, 0, 17, &f);
    EXPECT_EQ(f.pointer_shown, 1);
    EXPECT_EQ(f.pointer[0], 2 * RTGCWII_POINTER_STEP);
    EXPECT_EQ(f.acc[2], 0);
    EXPECT_EQ(f.acc[1], -RTHOME_AXIS_FULL);
    rtgcwii_camera(&w, 0, 0);
    rtgcwii_pads(&w, p.s, 33);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.pointer_shown, 0);
    EXPECT_EQ(f.acc[2], -RTGCWII_TILT_SIN);
    EXPECT_EQ(f.pointer[0], 0);  // hidden: not reported
}

// While the game's HOME Menu runs (rtshape.menu), the pointer the camera
// shows follows the control stick, as the hand of whoever opened the menu
// does, and the C-stick leaves it alone.
void TestPointerInHomeMenu() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0);
    rtshape_out f;
    rtgcwii_camera(&w, 0, 1);
    w.shape.menu = 1;
    s[2] = 72;  // control stick full right
    rtgcwii_pads(&w, p.s, 1);
    rtgcwii_sideways(&w, 0, 1, &f);
    EXPECT_EQ(f.pointer_shown, 1);
    EXPECT_EQ(f.pointer[0], RTGCWII_POINTER_STEP);
    s[2] = 0;
    s[4] = 72;  // C-stick full right
    rtgcwii_pads(&w, p.s, 17);
    rtgcwii_sideways(&w, 0, 17, &f);
    EXPECT_EQ(f.pointer[0], RTGCWII_POINTER_STEP);
    w.shape.menu = 0;
    rtgcwii_pads(&w, p.s, 33);
    rtgcwii_sideways(&w, 0, 33, &f);
    EXPECT_EQ(f.pointer[0], 2 * RTGCWII_POINTER_STEP);
}

// While the game's HOME Menu runs, A and B (2 and 1 held sideways) are the
// Wii Remote's A and B, the buttons that menu takes (console, 13 Dec: a
// DualSense's Circle picked nothing in Super Paper Mario's). A press keeps
// what it began as until let go: the one that closes the menu doesn't
// reach the game as a 2, one held from the game doesn't pick in the menu.
void TestAbInHomeMenu() {
    rtgcwii w = fresh();
    Pads p;
    rtshape_out f;
    std::uint32_t t = 1;
    auto read = [&](std::uint32_t buttons) {
        p.plug(0, buttons);
        rtgcwii_pads(&w, p.s, t);
        rtgcwii_sideways(&w, 0, t, &f);
        t += 16;
        return f.hold & (kWr2 | kWr1 | kWrA | kWrB);
    };
    w.shape.menu = 1;
    EXPECT_EQ(read(0), 0u);
    EXPECT_EQ(read(kGcA), kWrA);
    EXPECT_EQ(read(0), 0u);
    EXPECT_EQ(read(kGcB), kWrB);
    EXPECT_EQ(read(kGcX), kWrA);  // X is A as ever
    // A pressed in the menu, still held as it closes: A until let go.
    EXPECT_EQ(read(kGcA), kWrA);
    w.shape.menu = 0;
    EXPECT_EQ(read(kGcA), kWrA);
    EXPECT_EQ(read(0), 0u);
    EXPECT_EQ(read(kGcA), kWr2);
    // Held from the game as the menu opens: 2 and 1 until let go.
    EXPECT_EQ(read(kGcA | kGcB), kWr2 | kWr1);
    w.shape.menu = 1;
    EXPECT_EQ(read(kGcA | kGcB), kWr2 | kWr1);
    EXPECT_EQ(read(kGcB), kWr1);
    EXPECT_EQ(read(kGcA | kGcB), kWrA | kWr1);
    EXPECT_EQ(read(0), 0u);
    EXPECT_EQ(read(kGcB), kWrB);
    // Unplugged with A held in the menu: plugged in again outside it, 2.
    EXPECT_EQ(read(kGcA), kWrA);
    Pads none;
    for (int i = 0; i < 40; ++i, t += 16) rtgcwii_pads(&w, none.s, t);
    w.shape.menu = 0;
    EXPECT_EQ(read(0), 0u);
    EXPECT_EQ(read(kGcA), kWr2);
}

// The camera on but the pointer not wanted (Super Paper Mario and Metroid:
// Other M change their controls whenever the pointer is seen): off screen
// until the C-stick moves it, then seen for pointer_show ticks after it
// last moved; L tapped alone keeps it on until tapped again; L with
// anything else (the GameCube combo) or L with the camera off leaves the
// switch alone. The tilt stays off while the camera is on.
void TestPointerOnDemand() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0);
    rtgcwii_camera(&w, 0, 1);
    rtgcwii_pads(&w, p.s, 1);
    rtshape_out f;
    rtgcwii_sideways(&w, 0, 1, &f);
    EXPECT_EQ(f.pointer_shown, 0);  // the camera on, nothing asked: off screen
    EXPECT_EQ(f.acc[2], 0);
    s[4] = 72;
    rtgcwii_pads(&w, p.s, 101);
    rtgcwii_sideways(&w, 0, 101, &f);
    EXPECT_EQ(f.pointer_shown, 1);  // the C-stick moved it
    EXPECT_EQ(f.pointer[0], RTGCWII_POINTER_STEP);
    s[4] = 0;
    rtgcwii_pads(&w, p.s, 1000);
    rtgcwii_sideways(&w, 0, 1000, &f);
    EXPECT_EQ(f.pointer_shown, 1);  // still, within pointer_show
    rtgcwii_pads(&w, p.s, 2101);
    rtgcwii_sideways(&w, 0, 2101, &f);
    EXPECT_EQ(f.pointer_shown, 0);  // gone after it
    // L tapped alone: on to stay, where it was left.
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 2200);
    rtgcwii_sideways(&w, 0, 2200, &f);
    EXPECT_EQ(f.pointer_shown, 0);  // turns as it is let go
    EXPECT_EQ(f.hold, 0u);          // L is no Wii Remote button
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 2300);
    rtgcwii_sideways(&w, 0, 2300, &f);
    EXPECT_EQ(f.pointer_shown, 1);
    EXPECT_EQ(f.pointer[0], RTGCWII_POINTER_STEP);
    rtgcwii_pads(&w, p.s, 60000);
    rtgcwii_sideways(&w, 0, 60000, &f);
    EXPECT_EQ(f.pointer_shown, 1);
    // The analog L pulled lightly (a quarter of a GameCube controller's
    // travel) taps it too: off again.
    s[6] = 60;
    rtgcwii_pads(&w, p.s, 60100);
    s[6] = 0;
    rtgcwii_pads(&w, p.s, 60200);
    rtgcwii_sideways(&w, 0, 60200, &f);
    EXPECT_EQ(f.pointer_shown, 0);
    // L with the combo's other buttons: the switch stays as it was.
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 60300);
    p.plug(0, kGcL | kGcR | kGcZ | kGcStart);
    rtgcwii_pads(&w, p.s, 60400);
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 60500);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 60600);
    rtgcwii_sideways(&w, 0, 60600, &f);
    EXPECT_EQ(f.pointer_shown, 0);
    // Let go of L and A on the same sample: not alone, nothing turns.
    p.plug(0, kGcL | kGcA);
    rtgcwii_pads(&w, p.s, 60700);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 60800);
    rtgcwii_sideways(&w, 0, 60800, &f);
    EXPECT_EQ(f.pointer_shown, 0);
    // The camera off: L counts for nothing, and the C-stick tilts.
    rtgcwii_camera(&w, 0, 0);
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 60900);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 61000);
    rtgcwii_camera(&w, 0, 1);
    rtgcwii_pads(&w, p.s, 61100);
    rtgcwii_sideways(&w, 0, 61100, &f);
    EXPECT_EQ(f.pointer_shown, 0);
    // L still down as the camera comes back on (the combo's L+R, then R let
    // go with the camera off): letting go of it turns nothing; it takes a
    // new tap.
    rtgcwii_camera(&w, 0, 0);
    p.plug(0, kGcL | kGcR);
    rtgcwii_pads(&w, p.s, 61110);
    rtgcwii_sideways(&w, 0, 61110, &f);
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 61120);
    rtgcwii_sideways(&w, 0, 61120, &f);
    rtgcwii_camera(&w, 0, 1);
    rtgcwii_pads(&w, p.s, 61130);
    rtgcwii_sideways(&w, 0, 61130, &f);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 61140);
    rtgcwii_sideways(&w, 0, 61140, &f);
    EXPECT_EQ(f.pointer_shown, 0);
    // The camera off and on again between two reports while L is held: the
    // hold counts for nothing either.
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 61150);
    rtgcwii_sideways(&w, 0, 61150, &f);
    rtgcwii_camera(&w, 0, 0);
    rtgcwii_camera(&w, 0, 1);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 61160);
    rtgcwii_sideways(&w, 0, 61160, &f);
    EXPECT_EQ(f.pointer_shown, 0);
    // On, then the controller unplugged and back: off again.
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 61200);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 61300);
    rtgcwii_sideways(&w, 0, 61300, &f);
    EXPECT_EQ(f.pointer_shown, 1);
    Pads none;
    rtgcwii_pads(&w, none.s, 61300 + 2 * kGrace);
    rtgcwii_pads(&w, p.s, 62000);
    rtgcwii_pads(&w, p.s, 62100);
    rtgcwii_sideways(&w, 0, 62100, &f);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    EXPECT_EQ(f.pointer_shown, 0);
    // Plugged in with L already held: letting go of it is no tap.
    rtgcwii_pads(&w, none.s, 62100 + 2 * kGrace);
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 63000);
    rtgcwii_sideways(&w, 0, 63000, &f);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 63100);
    rtgcwii_sideways(&w, 0, 63100, &f);
    EXPECT_EQ(f.pointer_shown, 0);
}

// R (or its analog trigger pushed about a fifth of the way) shakes it; X doesn't.
void TestShake() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0, kGcX);
    rtgcwii_pads(&w, p.s, 1);
    rtshape_out f;
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);
    p.plug(0, kGcR);
    rtgcwii_pads(&w, p.s, 17);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc_value, RTGCWII_SHAKE_VALUE);
    EXPECT_EQ(f.acc[0], -RTGCWII_SHAKE_G);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 33);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);
    s[7] = 60;  // the analog R pulled about a quarter of a GameCube controller's travel
    rtgcwii_pads(&w, p.s, 49);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc_value, RTGCWII_SHAKE_VALUE);
    // Shaking wins over tilt (the swing's next count, on its ramp), turned
    // with it (TestShakeTurnsWithTilt).
    s[4] = 72;
    rtgcwii_pads(&w, p.s, 65);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc_speed, RTGCWII_SHAKE_SPEED);
    EXPECT_TRUE(f.acc[1] != f.acc[0]);
    // Still held: the swing moves on down its ramp, not stuck at the peak
    // (CodeRabbit on #650).
    rtgcwii_pads(&w, p.s, 81);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc[0], -RTGCWII_SHAKE_G * 5 / 6);
}

int s16_at(const std::uint8_t* p);  // a raw report's signed 16 bits (below)

// The shake's part along up (the tilt's opposite, over RTHOME_AXIS_FULL).
int along_up(const std::int32_t acc[3], const std::int32_t tilt[3]) {
    return -(acc[0] * tilt[0] + acc[1] * tilt[1] + acc[2] * tilt[2]) / RTHOME_AXIS_FULL;
}

bool near(int a, int b, int slack) { return a - b <= slack && b - a <= slack; }

// Tilted, the shake turns with the Wii Remote: held level it is (v, v, -v),
// so turned it keeps x at v and v along the tilted up, whichever way it
// leans. Unturned, tilted right it lay almost across up (about -v/4 along
// it) and Fluidity took no jump from it, tilted left it jumped (awesome,
// console 14 Dec; Dolphin, 15 Dec). Its strength stays the same.
void TestShakeTurnsWithTilt() {
    for (int way = -1; way <= 1; ++way) {
        rtgcwii w = fresh();
        Pads p;
        std::uint8_t* s = p.plug(0);
        s[4] = static_cast<std::uint8_t>(static_cast<std::int8_t>(72 * way));  // C-stick: left, centre, right
        rtgcwii_pads(&w, p.s, 1);
        rtshape_out still;
        rtgcwii_sideways(&w, 0, 0, &still);
        p.plug(0, kGcR);
        s[4] = static_cast<std::uint8_t>(static_cast<std::int8_t>(72 * way));
        rtgcwii_pads(&w, p.s, 17);
        rtshape_out f;
        rtgcwii_sideways(&w, 0, 0, &f);
        const int v = -static_cast<int>(RTGCWII_SHAKE_G);  // the first count: the negative top
        EXPECT_EQ(f.vertical[1], still.vertical[1]);  // acc_vertical keeps the tilt under the shake
        EXPECT_EQ(f.acc[0], v);
        EXPECT_TRUE(near(along_up(f.acc, still.acc), v, 3));
        const int len2 = f.acc[0] * f.acc[0] + f.acc[1] * f.acc[1] + f.acc[2] * f.acc[2];
        EXPECT_TRUE(near(len2, 3 * v * v, 3 * v * v / 100));
        if (way == 0) {
            EXPECT_EQ(f.acc[1], v);  // level: as it always was
            EXPECT_EQ(f.acc[2], -v);
        } else {
            EXPECT_TRUE(f.acc[2] != -v);
        }
    }
}

// The raw samples (rtgcwii_unified) turn the same way: a sample from during
// the shake has it turned with the tilt, one from before it the tilt alone,
// not the Wii Remote lying level.
void TestRawShakeTurnsWithTilt() {
    rtgcwii w = fresh();
    w.shape.shake_flip = 40;
    Pads p;
    std::uint8_t* s = p.plug(0);
    s[4] = 72;  // tilted right
    for (std::uint32_t t = 900; t < 1000; t += 10) rtgcwii_pads(&w, p.s, t);
    p.plug(0, kGcR);
    s[4] = 72;
    for (std::uint32_t t = 1000; t <= 1100; t += 10) rtgcwii_pads(&w, p.s, t);
    constexpr std::uint32_t kBytes = 66, kCount = 16;
    std::uint8_t out[kBytes * kCount];
    w.format[0] = 1;
    EXPECT_EQ(rtgcwii_unified(&w, 0, out, kBytes, kCount, 1100, 40, 0), kCount);
    // Raw axes are KPAD's (-x, z, -y): back to KPAD's, over RTHOME_AXIS_FULL.
    auto kpad = [](const std::uint8_t* e, std::int32_t acc[3]) {
        acc[0] = -s16_at(e + 2) * RTHOME_AXIS_FULL / static_cast<int>(RTGCWII_ACC_G);
        acc[1] = -s16_at(e + 6) * RTHOME_AXIS_FULL / static_cast<int>(RTGCWII_ACC_G);
        acc[2] = s16_at(e + 4) * RTHOME_AXIS_FULL / static_cast<int>(RTGCWII_ACC_G);
    };
    std::int32_t tilt[3], acc[3];
    kpad(out + (kCount - 1) * kBytes, tilt);  // 600 ticks back, before the shake
    EXPECT_TRUE(near(tilt[2], -static_cast<int>(RTGCWII_TILT_SIN), 2));
    EXPECT_TRUE(tilt[1] < 0 && tilt[1] > -RTHOME_AXIS_FULL);
    kpad(out, acc);  // now, during it
    EXPECT_TRUE(acc[0] != 0);
    // Within a twentieth: a raw report has 104 steps a g (unturned, tilted
    // right, about -acc[0] / 4).
    EXPECT_TRUE(near(along_up(acc, tilt), acc[0], (acc[0] < 0 ? -acc[0] : acc[0]) / 20));
}

// The words, and a channel with no stand-in.
void TestWords() {
    rtgcwii w = fresh();
    Pads p;
    p.plug(0, kGcA | kGcLeft);
    rtgcwii_pads(&w, p.s, 1);
    rtgcwii_pads(&w, p.s, 17);
    rtshape_out f;
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.hold, kWr2 | kWrUp);
    rtgcwii_sideways(&w, 1, 0, &f);
    EXPECT_EQ(f.hold, 0u);
    EXPECT_EQ(f.acc[1], -RTHOME_AXIS_FULL);
    EXPECT_EQ(f.pointer_shown, 0);
}

int s16_at(const std::uint8_t* p) { return static_cast<std::int16_t>((p[0] << 8) | p[1]); }

// The raw status for a game that reads WPAD itself (rtgcwii_wpad_status): a
// bare Wii Remote's 42 bytes, its buttons, lying flat (+z up, one g), no
// camera objects until the camera is on; then, with the format the game
// asked for (2: with the camera) or KPAD's switch, the two dots around the
// camera's centre, moving against the pointer, and the other two empty.
void TestWpadStatus() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0, kGcA | kGcUp);
    rtgcwii_pads(&w, p.s, 1);
    std::uint8_t out[RTGCWII_WPAD_FS_BYTES + 4];
    std::memset(out, 0xEE, sizeof(out));
    EXPECT_EQ(rtgcwii_wpad_status(&w, 0, out, 1, 0, w.format[0]), RTGCWII_WPAD_CORE_BYTES);
    EXPECT_EQ((out[0] << 8) | out[1], static_cast<int>(kWr2 | kWrRight));
    EXPECT_EQ(s16_at(out + 2), 0);
    EXPECT_EQ(s16_at(out + 4), 0);
    EXPECT_EQ(s16_at(out + 6), RTGCWII_ACC_G);
    for (int i = 8; i < 40; ++i) EXPECT_EQ(out[i], 0);
    EXPECT_EQ(out[40], 0);  // a bare Wii Remote
    EXPECT_EQ(out[41], 0);  // no error
    EXPECT_EQ(out[RTGCWII_WPAD_CORE_BYTES], 0xEE);  // nothing past the status
    // Tilted right by the C-stick (camera off): along the remote's length.
    s[4] = 72;
    rtgcwii_pads(&w, p.s, 17);
    rtgcwii_wpad_status(&w, 0, out, 17, 0, w.format[0]);
    EXPECT_EQ(s16_at(out + 4), -RTGCWII_TILT_SIN * RTGCWII_ACC_G / RTHOME_AXIS_FULL);
    EXPECT_TRUE(s16_at(out + 6) > 0);
    // The game asked for the camera's format: the dots, centred while the
    // pointer is, and the C-stick now moves the pointer (right: dots left).
    s[4] = 0;
    w.format[0] = 2;
    rtgcwii_pads(&w, p.s, 33);
    rtgcwii_wpad_status(&w, 0, out, 33, 0, w.format[0]);
    // The camera on, the pointer not wanted yet: no dots seen.
    EXPECT_EQ(s16_at(out + 12), 0);
    EXPECT_EQ(s16_at(out + 20), 0);
    // L tapped alone: the pointer on.
    s[0] = 0;
    s[1] = static_cast<std::uint8_t>(kGcL);
    rtgcwii_pads(&w, p.s, 34);
    s[1] = 0;
    rtgcwii_pads(&w, p.s, 35);
    rtgcwii_wpad_status(&w, 0, out, 35, 0, w.format[0]);
    EXPECT_EQ(s16_at(out + 8), 512 + RTGCWII_DOT_APART / 2 + 1);
    EXPECT_EQ(s16_at(out + 10), 384);
    EXPECT_EQ(s16_at(out + 12), static_cast<int>(RTGCWII_DOT_SIZE));
    EXPECT_EQ(out[14], 0);
    EXPECT_EQ(s16_at(out + 16), 512 - RTGCWII_DOT_APART / 2);
    EXPECT_EQ(out[22], 1);
    EXPECT_EQ(s16_at(out + 24), 0);
    EXPECT_EQ(s16_at(out + 26), 767);
    EXPECT_EQ(s16_at(out + 28), 0);  // nothing seen
    EXPECT_EQ(out[30], 2);
    EXPECT_EQ(out[38], 3);
    s[4] = 72;
    s[5] = 72;  // C-stick right and up
    rtgcwii_pads(&w, p.s, 49);
    rtgcwii_wpad_status(&w, 0, out, 49, 0, w.format[0]);
    EXPECT_TRUE(s16_at(out + 8) < 512 + RTGCWII_DOT_APART / 2 + 1);
    EXPECT_TRUE(s16_at(out + 10) > 384);  // pointing up: the bar lower in the camera's view
    EXPECT_EQ(s16_at(out + 6), RTGCWII_ACC_G);  // the camera on: no tilt
    // Camera off again, but KPAD's switch on: still the dots.
    w.format[0] = 1;
    rtgcwii_wpad_status(&w, 0, out, 49, 1, w.format[0]);
    EXPECT_EQ(s16_at(out + 12), static_cast<int>(RTGCWII_DOT_SIZE));
    rtgcwii_wpad_status(&w, 0, out, 49, 0, w.format[0]);
    EXPECT_EQ(s16_at(out + 12), 0);
    // A channel with no stand-in: nothing written.
    std::memset(out, 0xEE, sizeof(out));
    EXPECT_EQ(rtgcwii_wpad_status(&w, 1, out, 49, 0, w.format[1]), 0u);
    EXPECT_EQ(out[0], 0xEE);
    // A raw read doesn't take a press from the game's next KPAD read: X
    // pressed, read raw first, is still new (A's trig) at the KPAD read.
    {
        rtgcwii w2 = fresh();
        Pads p2;
        p2.plug(0, 0);
        rtgcwii_pads(&w2, p2.s, 1);
        rtshape_out f;
        rtgcwii_sideways(&w2, 0, 0, &f);
        p2.plug(0, kGcX);
        rtgcwii_pads(&w2, p2.s, 17);
        rtgcwii_wpad_status(&w2, 0, out, 17, 0, w2.format[0]);
        EXPECT_EQ((out[0] << 8) | out[1], static_cast<int>(kWrA));
        // The same sample: the KPAD read still sees A as new.
        rtgcwii_sideways(&w2, 0, 0, &f);
        EXPECT_EQ(f.trig, kWrA);
        // A raw read on a later sample, X still held, then the KPAD read
        // works its words out again: no new press, nothing lost or doubled.
        rtgcwii_pads(&w2, p2.s, 33);
        rtgcwii_wpad_status(&w2, 0, out, 33, 0, w2.format[0]);
        rtgcwii_sideways(&w2, 0, 0, &f);
        EXPECT_EQ(f.hold, kWrA);
        EXPECT_EQ(f.trig, 0u);
    }
    {
        // X pressed between two KPAD reads, read raw first on its own
        // sample: still new at the next KPAD read (it works its words out
        // again from what the game was last given).
        rtgcwii w3 = fresh();
        Pads p3;
        p3.plug(0, 0);
        rtgcwii_pads(&w3, p3.s, 1);
        rtshape_out f;
        rtgcwii_sideways(&w3, 0, 0, &f);
        p3.plug(0, kGcX);
        rtgcwii_pads(&w3, p3.s, 17);
        // The raw read itself works and gives the press (CodeRabbit on #650).
        std::uint8_t raw[RTGCWII_WPAD_CORE_BYTES];
        std::memset(raw, 0, sizeof(raw));
        EXPECT_EQ(rtgcwii_wpad_status(&w3, 0, raw, 17, 0, w3.format[0]), RTGCWII_WPAD_CORE_BYTES);
        EXPECT_TRUE((((raw[0] << 8) | raw[1]) & kWrA) != 0);
        rtgcwii_pads(&w3, p3.s, 33);
        rtgcwii_sideways(&w3, 0, 0, &f);
        EXPECT_EQ(f.trig, kWrA);
    }
}

// Telling again (rtgcwii_retell): a channel told and not read since is told
// again every retell_ticks, at most RTGCWII_RETELLS times; one the game read
// isn't; its controller unplugged and back starts afresh. Off at 0.
void TestClassicHomeMenuPointer() {
    // A real Classic Controller's HOME in this form asks for the HOME Menu's
    // stand-in on the number it plays as (rthome_ask, as the GameCube
    // controller choice does on its channel), so the menu runs as the
    // combo's does: its pointer follows the left stick (the control stick
    // the Classic Controller plays as), not the right stick that is this
    // form's own pointer (console, 5 Dec: New Super Mario Bros. Wii's HOME
    // Menu moved only on the right stick).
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
        std::uint8_t* p = ports.plug(1, i < 2 ? kGcStart : 0);
        p[2] = static_cast<std::uint8_t>(static_cast<std::int8_t>(100));
        p[4] = static_cast<std::uint8_t>(static_cast<std::int8_t>(-100));
        rthome_pads_own(&h, ports.s, t, 1u << 1, 0u);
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
        rthome_pads_own(&h, ports.s, t, 1u << 1, 0u);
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
    rthome_pads_own(&h, pick.s, t, 1u << 1, 0u);
    rthome_classic(&h, t, &hold, &trig, &release, axes);
    rthome_menu_frame(&h, t);
    rthome_remote(&h, &hold, &trig, &release, pointer);
    EXPECT_EQ(trig & RTHOME_WR_A, static_cast<std::uint32_t>(RTHOME_WR_A));
    EXPECT_EQ(trig & kWr2, 0u);
    t += 16;
    // HOME pressed again closes the menu: the Wii Remote's HOME, newly.
    Pads again;
    again.plug(1, kGcStart);
    rthome_pads_own(&h, again.s, t, 1u << 1, 0u);
    rthome_classic(&h, t, &hold, &trig, &release, axes);
    rthome_remote(&h, &hold, &trig, &release, pointer);
    EXPECT_EQ(trig & RTHOME_WR_HOME, static_cast<std::uint32_t>(RTHOME_WR_HOME));
}

void TestRetell() {
    rtgcwii w = fresh();
    Pads p;
    p.plug(0);
    rtgcwii_pads(&w, p.s, 1);
    std::uint32_t chan = 9;
    std::int32_t reason = 9;
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 0u);
    EXPECT_EQ(reason, 0);
    rtgcwii_retell(&w, 10);  // off
    rtgcwii_retell(&w, 100000);
    EXPECT_EQ(w.slot.told, 1u);
    EXPECT_EQ(w.slot.retell, 0u);  // nothing queued while it's off (CodeRabbit on #650)
    w.slot.retell_ticks = 100;
    rtgcwii_retell(&w, 200);  // notes when
    rtgcwii_retell(&w, 299);
    EXPECT_EQ(w.slot.told, 1u);
    EXPECT_EQ(w.slot.retell, 0u);  // not due yet, a tick short (CodeRabbit on #650)
    rtgcwii_retell(&w, 300);
    EXPECT_EQ(w.slot.told, 1u);  // still told...
    EXPECT_EQ(w.slot.retell, 1u);  // ...and due to be told again
    EXPECT_EQ(w.slot.retells[0], 1u);
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(reason, 0);
    // Read now: never again.
    rtgcwii_heard(&w, 0);
    rtgcwii_retell(&w, 400);
    rtgcwii_retell(&w, 1000);
    EXPECT_EQ(w.slot.told, 1u);
    EXPECT_EQ(w.slot.retell, 0u);  // nothing due again once read
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 0);
    // At most RTGCWII_RETELLS times while it stays.
    w.slot.heard = 0;
    std::uint32_t t = 2000;
    for (unsigned i = 0; i < 2 * RTGCWII_RETELLS; ++i) {
        rtgcwii_retell(&w, t);
        rtgcwii_retell(&w, t + 100);
        rtgcwii_next_change(&w, 0, 0, &chan, &reason);
        t += 200;
    }
    EXPECT_EQ(w.slot.retells[0], RTGCWII_RETELLS);
    // Unplugged: forgotten, so the next controller is told again as new.
    Pads none;
    rtgcwii_pads(&w, none.s, t + kGrace);
    rtgcwii_retell(&w, t + kGrace);
    EXPECT_EQ(w.slot.retells[0], 0u);
    EXPECT_EQ(w.slot.heard, 0u);
    // A read before the callback was told (a WPADRead) doesn't count as
    // heard once it is: the new "connected" clears it.
    {
        rtgcwii w3 = fresh();
        Pads p3;
        p3.plug(0);
        rtgcwii_pads(&w3, p3.s, 1);
        rtgcwii_heard(&w3, 0);
        EXPECT_EQ(rtgcwii_next_change(&w3, 0, 0, &chan, &reason), 1);
        EXPECT_EQ(w3.slot.heard, 0u);
    }
    // Due to be told again, but unplugged first: told it's gone, not left
    // connected in the game (CodeRabbit CLI, #15).
    {
        rtgcwii w4 = fresh();
        Pads p4;
        p4.plug(0);
        rtgcwii_pads(&w4, p4.s, 1);
        EXPECT_EQ(rtgcwii_next_change(&w4, 0, 0, &chan, &reason), 1);
        w4.slot.retell_ticks = 100;
        rtgcwii_retell(&w4, 200);
        rtgcwii_retell(&w4, 300);
        EXPECT_EQ(w4.slot.retell, 1u);
        Pads none4;
        rtgcwii_pads(&w4, none4.s, 300 + 2 * kGrace);
        EXPECT_EQ(rtgcwii_on(&w4, 0), 0);
        chan = 9;
        reason = 9;
        EXPECT_EQ(rtgcwii_next_change(&w4, 0, 0, &chan, &reason), 1);
        EXPECT_EQ(chan, 0u);
        EXPECT_EQ(reason, -1);
        EXPECT_EQ(w4.slot.told, 0u);
        EXPECT_EQ(w4.slot.retell, 0u);
    }
    // A channel still to be told isn't counted.
    rtgcwii w2 = fresh();
    w2.slot.retell_ticks = 100;
    rtgcwii_pads(&w2, p.s, 1);
    rtgcwii_retell(&w2, 1);
    rtgcwii_retell(&w2, 500);
    EXPECT_EQ(w2.slot.retells[0], 0u);
    EXPECT_EQ(w2.slot.told_at[0], 0u);
}

// The game's own layout (#658 step 5), as the loader copies it in: the
// sideways form's built-in table with Y as 1 and A as 2 (New Super Mario
// Bros. Wii's run button), X as the shake and R as nothing, and the sticks
// swapped (Excite Truck's tilt on the main stick).
void TestPackLayout() {
    rtgcwii w = fresh();
    const std::uint32_t table[RTSHAPE_LAYOUT_BUTTONS] = {
        kWrUp,    // left: the remote's Up (held sideways)
        kWrDown,  // right
        kWrLeft,  // down
        kWrRight, // up
        kWrMinus, // z
        0,        // r: nothing
        0,        // l
        0,        // (no button)
        kWr2,     // a
        kWrB,     // b
        RTSHAPE_LAYOUT_SHAKE,  // x
        kWr1,     // y
        kWrPlus,  // start
    };
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) w.shape.layout[k] = table[k];
    w.shape.layout_on = 1;
    Pads p;
    std::uint8_t* s = p.plug(0, kGcY | kGcA);
    rtgcwii_pads(&w, p.s, 1);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWr1 | kWr2);  // Y runs, A jumps
    // A USB pad's - and HOME stay its own with a layout on, so the HOME Menu
    // still opens (CodeRabbit CLI)...
    w.extra[0] = GCAD_EXTRA_MINUS | GCAD_EXTRA_HOME;
    rtgcwii_pads(&w, p.s, 5);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWr1 | kWr2 | kWrMinus | 0x8000u);
    // ...and an Xbox 360 pad's Guide, which also holds the combo in the
    // GameCube status, is HOME alone: the table's Z (-) and Start (+) aren't
    // read from it.
    p.plug(0, kGcStart | kGcL | kGcR | kGcZ);
    w.extra[0] = GCAD_EXTRA_HOME;
    rtgcwii_pads(&w, p.s, 9);
    EXPECT_EQ(rtgcwii_hold(&w, 0), 0x8000u);
    w.extra[0] = 0;
    // Sticks not swapped yet: the control stick past half way is the D-pad.
    p.plug(0, 0);
    s[2] = static_cast<std::uint8_t>(-72);  // control stick full left
    rtgcwii_pads(&w, p.s, 17);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWrUp);
    // Swapped: the control stick tilts, the C-stick is the D-pad.
    w.shape.layout_sticks = RTSHAPE_STICKS_SWAP;
    s[2] = 72;  // control stick full right
    rtgcwii_pads(&w, p.s, 33);
    rtshape_out f;
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(rtgcwii_hold(&w, 0), 0u);  // no D-pad from the control stick now
    EXPECT_EQ(f.acc[2], -RTGCWII_TILT_SIN);  // steering right
    s[2] = 0;
    s[4] = static_cast<std::uint8_t>(-72);  // C-stick full left
    rtgcwii_pads(&w, p.s, 49);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWrUp);  // the D-pad's screen left
    EXPECT_EQ(f.acc[2], 0);                 // no tilt from the C-stick
    s[4] = 0;
    // The shake follows the table: R (button or analog) no longer shakes, X does.
    p.plug(0, kGcR);
    s[7] = 200;
    rtgcwii_pads(&w, p.s, 65);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);
    EXPECT_EQ(rtgcwii_hold(&w, 0), 0u);
    p.plug(0, kGcX);
    s[7] = 0;
    rtgcwii_pads(&w, p.s, 81);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(f.acc_value, RTGCWII_SHAKE_VALUE);
    EXPECT_EQ(rtgcwii_hold(&w, 0), 0u);  // the shake presses no button
    // Off again: the built-in layout (R shakes, Y is B, A is 2).
    w.shape.layout_on = 0;
    p.plug(0, kGcY | kGcA);
    rtgcwii_pads(&w, p.s, 97);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWrB | kWr2);
}

// Contexts in the stand-in (#658 step 5, part 2): a chord (B held: the
// sticks trade jobs, Wario Land: Shake It!'s aimed throw) and a memory value
// (a game-mode byte, then the same through a pointer), picked once a sample
// from the controller's own sample, the first that holds winning.
void TestPackContexts() {
    rtgcwii w = fresh();
    const std::uint32_t plain[RTSHAPE_LAYOUT_BUTTONS] = {
        kWrUp, kWrDown, kWrLeft, kWrRight, kWrMinus, RTSHAPE_LAYOUT_SHAKE, 0, 0, kWr2, kWr1, kWrA, kWrB, kWrPlus,
    };
    // The contexts' area, as the loader puts it after the state.
    rtshape_context contexts[2];
    std::memset(contexts, 0, sizeof(contexts));
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) {
        w.shape.layout[k] = plain[k];
        contexts[0].layout[k] = plain[k];
        contexts[1].layout[k] = plain[k];
    }
    w.shape.layout_on = 1;
    // Context 1: B held, the sticks swapped.
    contexts[0].when = RTSHAPE_WHEN_HELD;
    contexts[0].value = kGcB;
    contexts[0].sticks = RTSHAPE_STICKS_SWAP;
    // Context 2: the byte at 0x80400000 is 2: A is the Wii Remote's A.
    contexts[1].when = RTSHAPE_WHEN_EQUAL;
    contexts[1].bytes = 1;
    contexts[1].address = 0x80400000u;
    contexts[1].value = 2;
    contexts[1].layout[8] = kWrA;
    w.shape.contexts = 2;
    w.shape.context = contexts;
    std::uint8_t memory[16] = {};
    rtshape_test_memory = memory;
    rtshape_test_memory_at = 0x80400000u;
    rtshape_test_memory_bytes = sizeof(memory);

    Pads p;
    std::uint8_t* s = p.plug(0, kGcB);
    s[2] = 72;  // control stick full right, B held: the throw's aim
    rtgcwii_pads(&w, p.s, 1);
    rtshape_out f;
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(w.shape.active[0], 1u);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWr1);         // B still grabs (1); no D-pad from the stick
    EXPECT_EQ(f.acc[2], -RTGCWII_TILT_SIN);       // the main stick tilts
    // B let go: the plain layout, the stick is the D-pad again (screen right: the remote's Down).
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 17);
    rtgcwii_sideways(&w, 0, 0, &f);
    EXPECT_EQ(w.shape.active[0], 0u);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWrDown);
    EXPECT_EQ(f.acc[2], 0);
    s[2] = 0;
    // An Xbox 360 pad's Guide holds the combo (L, R, Z and Start) in the
    // GameCube status: a context held on Z doesn't read it (CodeRabbit CLI).
    contexts[0].value = kGcZ;
    p.plug(0, kGcStart | kGcL | kGcR | kGcZ);
    w.extra[0] = GCAD_EXTRA_HOME;
    rtgcwii_pads(&w, p.s, 21);
    EXPECT_EQ(w.shape.active[0], 0u);
    w.extra[0] = 0;
    contexts[0].value = kGcB;
    // The game-mode byte becomes 2: A is the Wii Remote's A there.
    memory[0] = 2;
    p.plug(0, kGcA);
    rtgcwii_pads(&w, p.s, 33);
    EXPECT_EQ(w.shape.active[0], 2u);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWrA);
    // Both hold: the first in the file wins (B held).
    p.plug(0, kGcA | kGcB);
    rtgcwii_pads(&w, p.s, 49);
    EXPECT_EQ(w.shape.active[0], 1u);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWr2 | kWr1);
    // Through a pointer: the word at 0x80400004 points at the value, + 8.
    contexts[1].when = RTSHAPE_WHEN_EQUAL | RTSHAPE_WHEN_POINTER;
    contexts[1].address = 0x80400004u;
    contexts[1].offset = 8;
    p.plug(0, kGcA);
    rtgcwii_pads(&w, p.s, 65);
    EXPECT_EQ(w.shape.active[0], 0u);  // the pointer is 0: no match
    memory[4] = 0x80; memory[5] = 0x40; memory[6] = 0x00; memory[7] = 0x00;  // -> 0x80400000 + 8
    memory[8] = 2;
    rtgcwii_pads(&w, p.s, 81);
    EXPECT_EQ(w.shape.active[0], 2u);
    EXPECT_EQ(rtgcwii_hold(&w, 0), kWrA);
    // A pointer outside memory: no match.
    memory[4] = 0x70;
    rtgcwii_pads(&w, p.s, 97);
    EXPECT_EQ(w.shape.active[0], 0u);
    // Nor one outside memory that the offset would carry back in
    // (0x7FFFFFFC + 0x400004 = 0x80400000, the value 2 there; CodeRabbit CLI).
    memory[4] = 0x7F; memory[5] = 0xFF; memory[6] = 0xFF; memory[7] = 0xFC;
    memory[0] = 2;
    contexts[1].offset = 0x400004u;
    rtgcwii_pads(&w, p.s, 98);
    EXPECT_EQ(w.shape.active[0], 0u);
    // Nor an offset that wraps past the top of the address space.
    memory[4] = 0x80; memory[5] = 0x40; memory[6] = 0x00; memory[7] = 0x00;
    contexts[1].offset = 0x80000000u;  // 0x80400000 + 0x80000000 wraps to 0x00400000
    rtgcwii_pads(&w, p.s, 99);
    EXPECT_EQ(w.shape.active[0], 0u);
    contexts[1].offset = 8;
    memory[5] = 0x40; memory[6] = 0x00; memory[7] = 0x00;
    // Unplugged: the slot forgets its context.
    memory[4] = 0x80;
    rtgcwii_pads(&w, p.s, 113);
    EXPECT_EQ(w.shape.active[0], 2u);
    p.s[10] = 0xFF;  // no controller in port 1
    for (std::uint32_t t = 200; t < 200 + 2 * kGrace; t += 16) rtgcwii_pads(&w, p.s, t);
    EXPECT_EQ(w.shape.active[0], 0u);
    // No area (a layout without contexts): nothing is picked.
    w.shape.context = nullptr;
    // (The clock goes on from the unplugging, and the controller is back
    // first, so nothing picked isn't just the slot still empty; CodeRabbit CLI.)
    p.plug(0, kGcB);
    rtgcwii_pads(&w, p.s, 200 + 2 * kGrace);
    rtgcwii_pads(&w, p.s, 216 + 2 * kGrace);
    EXPECT_TRUE(rtgcwii_on(&w, 0));
    EXPECT_EQ(w.shape.active[0], 0u);
    rtshape_test_memory = nullptr;
}


// The layout's shake (part 3): a burst of shake_burst frames per press that
// plays out after a quick tap, comes again after the rest while held, each
// one starting the other way, at the layout's peak; without options the
// held wave as before.
void TestShakeBurst() {
    const std::uint32_t F = RTSHAPE_TICKS_PER_FRAME;
    rtgcwii w = fresh();
    const std::uint32_t plain[RTSHAPE_LAYOUT_BUTTONS] = {
        kWrUp, kWrDown, kWrLeft, kWrRight, kWrMinus, RTSHAPE_LAYOUT_SHAKE, 0, 0, kWr2, kWr1, kWrA, kWrB, kWrPlus,
    };
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) w.shape.layout[k] = plain[k];
    w.shape.layout_on = 1;
    w.shape.shake_burst = 10;
    w.shape.shake_peak = 512;  // 2.0 g
    Pads p;
    rtshape_out f;
    // A tap of two frames: the burst still plays its ten.
    p.plug(0, kGcR);
    rtgcwii_pads(&w, p.s, 1 * F);
    rtgcwii_sideways(&w, 0, 1 * F, &f);
    EXPECT_TRUE(f.acc_value > RTHOME_AXIS_FULL);
    const std::int32_t first_start = f.acc[0];
    EXPECT_TRUE(first_start == 512 || first_start == -512);  // the peak, not 3.4 g
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 3 * F);
    rtgcwii_sideways(&w, 0, 3 * F, &f);
    EXPECT_TRUE(f.acc_value > RTHOME_AXIS_FULL);  // let go, still swinging
    rtgcwii_pads(&w, p.s, 12 * F);
    rtgcwii_sideways(&w, 0, 12 * F, &f);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);  // ten frames over: at rest
    // Held: the next burst at once, starting the other way; held past it, a rest; then the next.
    p.plug(0, kGcR);
    rtgcwii_pads(&w, p.s, 20 * F);
    rtgcwii_sideways(&w, 0, 20 * F, &f);
    EXPECT_TRUE(f.acc_value > RTHOME_AXIS_FULL);
    EXPECT_EQ(f.acc[0], -first_start);
    rtgcwii_pads(&w, p.s, 31 * F);
    rtgcwii_sideways(&w, 0, 31 * F, &f);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);  // resting though held
    rtgcwii_pads(&w, p.s, 39 * F);
    rtgcwii_sideways(&w, 0, 39 * F, &f);
    EXPECT_TRUE(f.acc_value > RTHOME_AXIS_FULL);  // 10 + 8 frames on: the next burst
    EXPECT_EQ(f.acc[0], first_start);
    // A tap, let go, then pressed again before a sample saw the burst end:
    // the second burst begins as the first ends, no rest, from its first count
    // (CodeRabbit CLI).
    rtgcwii t = fresh();
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) t.shape.layout[k] = plain[k];
    t.shape.layout_on = 1;
    t.shape.shake_burst = 10;
    Pads r;
    r.plug(0, kGcR);
    rtgcwii_pads(&t, r.s, 1 * F);
    rtgcwii_sideways(&t, 0, 1 * F, &f);
    const std::int32_t tap_start = f.acc[0];
    r.plug(0, 0);
    rtgcwii_pads(&t, r.s, 3 * F);
    r.plug(0, kGcR);
    rtgcwii_pads(&t, r.s, 12 * F);
    rtgcwii_sideways(&t, 0, 12 * F, &f);
    EXPECT_TRUE(f.acc_value > RTHOME_AXIS_FULL);  // shaking at once, not resting till frame 19
    EXPECT_EQ(f.acc[0], -tap_start);              // from its first count, the other way round
    // Two taps inside one burst: the second's burst still plays as the first ends
    // (CodeRabbit CLI), and one tap alone plays only its own.
    rtgcwii u = fresh();
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) u.shape.layout[k] = plain[k];
    u.shape.layout_on = 1;
    u.shape.shake_burst = 10;
    Pads v;
    const std::uint32_t taps[] = {kGcR, 0, kGcR, 0};
    const std::uint32_t at[] = {1, 3, 5, 7};
    for (unsigned k = 0; k < 4; ++k) {
        v.plug(0, taps[k]);
        rtgcwii_pads(&u, v.s, at[k] * F);
    }
    rtgcwii_pads(&u, v.s, 12 * F);
    rtgcwii_sideways(&u, 0, 12 * F, &f);
    EXPECT_TRUE(f.acc_value > RTHOME_AXIS_FULL);  // the second tap's burst
    rtgcwii_pads(&u, v.s, 23 * F);
    rtgcwii_sideways(&u, 0, 23 * F, &f);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);  // and no third
    // The waiting tap's burst begins with R up already: a tap during it
    // waits in its turn, as one during the first did (GitHub CodeRabbit on
    // fork #30).
    rtgcwii u2 = fresh();
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) u2.shape.layout[k] = plain[k];
    u2.shape.layout_on = 1;
    u2.shape.shake_burst = 10;
    const std::uint32_t taps2[] = {kGcR, 0, kGcR, 0, 0, kGcR, 0};
    const std::uint32_t at2[] = {1, 3, 5, 7, 11, 12, 13};
    for (unsigned k = 0; k < 7; ++k) {
        v.plug(0, taps2[k]);
        rtgcwii_pads(&u2, v.s, at2[k] * F);
    }
    rtgcwii_pads(&u2, v.s, 22 * F);
    rtgcwii_sideways(&u2, 0, 22 * F, &f);
    EXPECT_TRUE(f.acc_value > RTHOME_AXIS_FULL);  // the third tap's burst, after the second's
    // No options: the held wave, as without a layout (shakes as long as R is held, the usual peak).
    rtgcwii h = fresh();
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) h.shape.layout[k] = plain[k];
    h.shape.layout_on = 1;
    Pads q;
    q.plug(0, kGcR);
    for (std::uint32_t t = 1; t <= 60; t += 5) rtgcwii_pads(&h, q.s, t * F);
    rtgcwii_sideways(&h, 0, 60 * F, &f);
    EXPECT_TRUE(f.acc_value > RTHOME_AXIS_FULL);
}


// The gesture player (part 4): a press plays the gesture once from its first
// moment by time, holding doesn't repeat it, a looping one starts again while
// held; KPAD's raw samples get each sample's own moment; the button's Wii
// buttons beside it still press.
void TestGesturePlayer() {
    const std::uint32_t F = RTSHAPE_TICKS_PER_FRAME;
    static const std::int16_t swing[] = {0, -256, 0, 100, -200, 50, 300, 0, -100, 0, -256, 0};
    rtshape_gesture table[2] = {};
    table[0].moments = 4;
    table[0].ticks = 2 * F;  // a moment every two frames
    table[0].flags = RTSHAPE_GESTURE_REMOTE;
    table[0].samples = swing;
    table[1] = table[0];
    table[1].flags = RTSHAPE_GESTURE_REMOTE | RTSHAPE_GESTURE_LOOP;
    table[1].moments = 2;
    rtgcwii w = fresh();
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) w.shape.layout[k] = 0;
    w.shape.layout[8] = (1u << RTSHAPE_LAYOUT_GESTURE_SHIFT) | kWrA;  // A: the swing, and A
    w.shape.layout[9] = 2u << RTSHAPE_LAYOUT_GESTURE_SHIFT;           // B: the loop
    w.shape.layout_on = 1;
    w.shape.gestures = 2;
    w.shape.gesture = table;
    Pads p;
    rtshape_out f;
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 1 * F);  // plugged in, nothing held
    p.plug(0, kGcA);
    rtgcwii_pads(&w, p.s, 10 * F);
    rtgcwii_sideways(&w, 0, 10 * F, &f);
    EXPECT_EQ(f.hold & kWrA, kWrA);
    EXPECT_EQ(f.hold & RTSHAPE_LAYOUT_GESTURE, 0u);  // never a Wii button
    EXPECT_EQ(f.acc[0], 0);
    EXPECT_EQ(f.acc[1], -256);
    EXPECT_EQ(f.acc_value, 256);
    EXPECT_EQ(f.acc_speed, 0);
    rtgcwii_pads(&w, p.s, 12 * F);
    rtgcwii_sideways(&w, 0, 12 * F, &f);
    EXPECT_EQ(f.acc[0], 100);  // moment 1, by time
    EXPECT_EQ(f.acc[2], 50);
    EXPECT_EQ(f.acc_speed, 125);  // |(100, 56, 50)|
    // Near 1 g (229 of 256): KPAD's tilt reading from it (CodeRabbit CLI).
    EXPECT_EQ(f.vertical[0], 249);
    EXPECT_EQ(f.vertical[1], -55);
    // KPAD's raw samples: three of them, a frame apart, back from now.
    {
        constexpr std::uint32_t kEntry = RTGCWII_WPAD_FS_BYTES + 2;
        std::uint8_t entries[3 * kEntry];
        EXPECT_EQ(rtgcwii_unified(&w, 0, entries, kEntry, 3, 12 * F, F, 0), 3u);
        // Each entry's x as WPAD has it (GitHub CodeRabbit on fork #30): the
        // newest moment 1's 100, a frame back moment 0's 0.
        const auto x_of = [&](std::uint32_t i) {
            const std::uint8_t* e = entries + i * kEntry;
            return static_cast<std::int16_t>((e[2] << 8) | e[3]);
        };
        EXPECT_EQ(x_of(0), -100 * RTDELIVER_ACC_G / RTHOME_AXIS_FULL);
        EXPECT_EQ(x_of(1), 0);
    }
    std::int32_t acc[3], fs[3];
    EXPECT_EQ(rtshape_gesture_at(&w.shape, 0, 12 * F, F, acc, fs), RTSHAPE_GESTURE_REMOTE);
    EXPECT_EQ(acc[0], 0);  // a frame back: still moment 0
    // Before it began: none, so the form's own motion (or a shake held
    // then) stays, not rest over it (CodeRabbit CLI).
    EXPECT_EQ(rtshape_gesture_at(&w.shape, 0, 12 * F, 3 * F, acc, fs), 0u);
    // Held past its end: done, the tilt's rest again, not repeated.
    rtgcwii_pads(&w, p.s, 18 * F);
    EXPECT_EQ(w.shape.gesture_play[0], 0u);
    // A raw sample from before its end still gets its moment (CodeRabbit CLI).
    EXPECT_EQ(rtshape_gesture_at(&w.shape, 0, 18 * F, 3 * F, acc, fs), RTSHAPE_GESTURE_REMOTE);
    EXPECT_EQ(acc[0], 300);
    EXPECT_EQ(rtshape_gesture_at(&w.shape, 0, 18 * F, 0, acc, fs), 0u);  // from its end on: none
    rtgcwii_pads(&w, p.s, 30 * F);
    rtgcwii_sideways(&w, 0, 30 * F, &f);
    EXPECT_EQ(w.shape.gesture_play[0], 0u);
    EXPECT_EQ(f.acc[0], 0);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);  // the form's own rest
    EXPECT_EQ(rtshape_gesture_at(&w.shape, 0, 30 * F, 0, acc, fs), 0u);
    // B: a looping gesture, held: again from the start.
    p.plug(0, kGcB);
    rtgcwii_pads(&w, p.s, 40 * F);
    EXPECT_EQ(w.shape.gesture_play[0], 2u);
    rtgcwii_pads(&w, p.s, 45 * F);  // 5 frames in, 4 a time round: its moment 0 again
    EXPECT_EQ(w.shape.gesture_play[0], 2u);
    EXPECT_EQ(w.shape.gesture_at[0], 0u);
    // A raw sample from the round before: its moment 1, not rest (CodeRabbit CLI).
    EXPECT_EQ(rtshape_gesture_at(&w.shape, 0, 45 * F, 2 * F, acc, fs), RTSHAPE_GESTURE_REMOTE);
    EXPECT_EQ(acc[0], 100);
    rtgcwii_pads(&w, p.s, 47 * F);
    EXPECT_EQ(w.shape.gesture_at[0], 1u);
    p.plug(0, 0);
    rtgcwii_pads(&w, p.s, 47 * F + F / 2);  // let go: plays to its end
    EXPECT_EQ(w.shape.gesture_play[0], 2u);
    rtgcwii_pads(&w, p.s, 53 * F);
    EXPECT_EQ(w.shape.gesture_play[0], 0u);
    // A press of B cuts the swing short: raw samples from before B began still
    // get the swing's moments (CodeRabbit CLI).
    {
        rtgcwii c = fresh();
        for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) c.shape.layout[k] = w.shape.layout[k];
        c.shape.layout_on = 1;
        c.shape.gestures = 2;
        c.shape.gesture = table;
        Pads cp;
        cp.plug(0, 0);
        rtgcwii_pads(&c, cp.s, 1 * F);
        cp.plug(0, kGcA);
        rtgcwii_pads(&c, cp.s, 10 * F);
        cp.plug(0, kGcA | kGcB);
        rtgcwii_pads(&c, cp.s, 14 * F);
        EXPECT_EQ(c.shape.gesture_play[0], 2u);
        EXPECT_EQ(rtshape_gesture_at(&c.shape, 0, 14 * F + F / 2, F, acc, fs), RTSHAPE_GESTURE_REMOTE);
        EXPECT_EQ(acc[0], 100);  // the swing's moment 1, 3.5 frames into it
        // A loop held about 18 s: its start moves on, keeping enough rounds that a
        // raw sample 7 frames back still gets a moment, not rest (CodeRabbit CLI).
        const std::uint32_t long_after = 14 * F + 0x40000000u + 3u * F;
        rtgcwii_pads(&c, cp.s, long_after - F);
        rtgcwii_pads(&c, cp.s, long_after);
        EXPECT_EQ(c.shape.gesture_play[0], 2u);
        EXPECT_EQ(rtshape_gesture_at(&c.shape, 0, long_after, 7 * F, acc, fs), RTSHAPE_GESTURE_REMOTE);
        EXPECT_TRUE(acc[0] == 0 || acc[0] == 100);  // one of the loop's two moments
        EXPECT_TRUE((long_after - (c.shape.gesture_from[0] & ~1u)) < 0x40000000u);  // moved on
    }
    // Plugged in with A already held: no press (rtshape_arrived), so no gesture.
    rtgcwii h = fresh();
    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) h.shape.layout[k] = w.shape.layout[k];
    h.shape.layout_on = 1;
    h.shape.gestures = 2;
    h.shape.gesture = table;
    Pads q;
    q.plug(0, kGcA);
    rtgcwii_pads(&h, q.s, 54 * F);
    rtgcwii_pads(&h, q.s, 56 * F);
    EXPECT_EQ(h.shape.gesture_play[0], 0u);
    // Reports dropped while it plays (a repeated sample, within the grace
    // period): it still moves on by time and ends when it should, and the
    // held A presses nothing new (GitHub CodeRabbit on #837).
    {
        rtgcwii d = fresh();
        d.slot.grace = 100 * F;
        for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) d.shape.layout[k] = w.shape.layout[k];
        d.shape.layout_on = 1;
        d.shape.gestures = 2;
        d.shape.gesture = table;
        Pads dp;
        dp.plug(0, 0);
        rtgcwii_pads(&d, dp.s, 1 * F);
        dp.plug(0, kGcA);
        rtgcwii_pads(&d, dp.s, 10 * F);
        EXPECT_EQ(d.shape.gesture_play[0], 1u);
        Pads dropped;  // no report from port 0
        rtgcwii_pads(&d, dropped.s, 12 * F);
        EXPECT_EQ(d.shape.gesture_play[0], 1u);
        EXPECT_EQ(d.shape.gesture_at[0], 1u);  // moment 1, by time
        rtgcwii_pads(&d, dropped.s, 18 * F);
        EXPECT_EQ(d.shape.gesture_play[0], 0u);  // ended, 8 frames on
        EXPECT_EQ(d.slot.present & 1u, 1u);      // still plugged in
        rtgcwii_pads(&d, dropped.s, 20 * F);
        EXPECT_EQ(d.shape.gesture_play[0], 0u);  // A held, not newly pressed
    }
    // Unplugged: forgotten.
    p.plug(0, kGcA);
    rtgcwii_pads(&w, p.s, 60 * F);
    EXPECT_EQ(w.shape.gesture_play[0], 1u);
    rtshape_reset(&w.shape, 0);
    EXPECT_EQ(w.shape.gesture_play[0], 0u);
    EXPECT_EQ(w.shape.gesture_down[0], 0u);
}

}  // namespace

int main() {
    TestButtons();
    TestTurnedDpad();
    TestTilt();
    TestCamera();
    TestPointerOnDemand();
    TestPointerInHomeMenu();
    TestAbInHomeMenu();
    TestShake();
    TestShakeTurnsWithTilt();
    TestRawShakeTurnsWithTilt();
    TestWords();
    TestWpadStatus();
    TestRetell();
    TestClassicHomeMenuPointer();
    TestPackLayout();
    TestPackContexts();
    TestShakeBurst();
    TestGesturePlayer();
    if (g_failures == 0) std::cout << "gcwii_sideways: all passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}

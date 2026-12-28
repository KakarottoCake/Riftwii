// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// GameCube controllers as a Wii Remote + Nunchuk (runtime/rtgcwii.h with
// RT_PAD_FORM_NUNCHUK, #587): #587's default Nunchuk layout, the analog
// triggers as the Nunchuk's buttons, the pointer following the C-stick and
// hiding after a while, and X shaking the Wii Remote (the axes flipping
// every few samples). This test compiles rtgcwii.c and rthome.c itself,
// with the form's define, as the pad builds that carry it do.
#include <cstdint>
#include <cstring>
#include <iostream>

extern "C" {
#include "rtgcwii.h"
#include "rthome.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto expect_a_ = (a); const auto expect_b_ = (b); if (expect_a_ != expect_b_) { std::cerr << "FAILED: " #a " == " #b " (" << expect_a_ << " != " << expect_b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

#include "gcwii_home.hpp"

namespace {

constexpr std::uint32_t kNcZ = 0x2000, kNcC = 0x4000;
constexpr std::uint32_t kGrace = 300;     // ticks (1 a millisecond here)
constexpr std::uint32_t kShowFor = 2000;  // the pointer's time shown

rtgcwii fresh() {
    rtgcwii w;
    std::memset(&w, 0, sizeof(w));
    w.slot.grace = kGrace;
    w.shape.pointer_show = kShowFor;
    return w;
}

// The buttons, one by one, and the triggers pushed about a fifth of the way.
void TestMapping() {
    rtsrc_sample sample;
    std::uint8_t pad[12] = {};
    const struct {
        std::uint32_t gc, wii;
    } cases[] = {{kGcA, kWrA},       {kGcB, kWrB},         {kGcY, kWr2},       {kGcZ, kWrMinus},
                 {kGcStart, kWrPlus}, {kGcL, kNcZ},         {kGcR, kNcC},       {kGcLeft, kWrLeft},
                 {kGcRight, kWrRight}, {kGcUp, kWrUp},      {kGcDown, kWrDown}, {kGcX, 0u}};
    for (const auto& c : cases) {
        pad[0] = static_cast<std::uint8_t>(c.gc >> 8);
        pad[1] = static_cast<std::uint8_t>(c.gc);
        rtsrc_decode(pad, &sample);
        EXPECT_EQ(rtshape_nunchuk_buttons(&sample), c.wii);
    }
    pad[0] = pad[1] = 0;
    pad[6] = 47;  // L just short of the point
    rtsrc_decode(pad, &sample);
    EXPECT_EQ(rtshape_nunchuk_buttons(&sample), 0u);
    pad[6] = 48;
    rtsrc_decode(pad, &sample);
    EXPECT_EQ(rtshape_nunchuk_buttons(&sample), kNcZ);
    pad[6] = 0;
    pad[7] = 200;
    rtsrc_decode(pad, &sample);
    EXPECT_EQ(rtshape_nunchuk_buttons(&sample), kNcC);
    pad[7] = 0;
    // A USB pad's - and HOME (rtsrc's copy keeps them in byte 11) as the
    // Wii Remote's own; with HOME held (an Xbox 360 pad's Guide), the combo
    // it also holds in the GameCube status is left out.
    pad[11] = 0x10 | 0x20;  // GCAD_EXTRA_MINUS | GCAD_EXTRA_HOME
    rtsrc_decode(pad, &sample);
    EXPECT_EQ(rtshape_nunchuk_buttons(&sample), kWrMinus | 0x8000u);
    pad[0] = static_cast<std::uint8_t>((kGcStart | kGcA) >> 8);
    pad[1] = static_cast<std::uint8_t>(kGcL | kGcR | kGcZ | kGcA);
    pad[11] = 0x20;
    rtsrc_decode(pad, &sample);
    EXPECT_EQ(rtshape_nunchuk_buttons(&sample), kWrA | 0x8000u);
    EXPECT_EQ(rtshape_sideways_buttons(&sample), kWr2 | 0x8000u);  // held sideways, A is 2
}

// The words for the game: newly pressed once, then held, then let go.
void TestWords() {
    rtgcwii w = fresh();
    Pads p;
    p.plug(0);
    rtgcwii_pads(&w, p.s, 1);
    rtshape_out f;
    rtgcwii_wii_remote(&w, 0, 1, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.hold, 0u);
    p.plug(0, kGcA | kGcL);
    rtgcwii_pads(&w, p.s, 17);
    rtgcwii_wii_remote(&w, 0, 17, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.hold, kWrA | kNcZ);
    EXPECT_EQ(f.trig, kWrA | kNcZ);
    rtgcwii_wii_remote(&w, 0, 18, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);  // a second read of the same sample
    EXPECT_EQ(f.trig, kWrA | kNcZ);
    p.plug(0, kGcL);
    rtgcwii_pads(&w, p.s, 33);
    rtgcwii_wii_remote(&w, 0, 33, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.hold, kNcZ);
    EXPECT_EQ(f.trig, 0u);
    EXPECT_EQ(f.release, kWrA);
    // A channel with no stand-in: a still controller, nothing held.
    rtgcwii_wii_remote(&w, 1, 33, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.hold, 0u);
    EXPECT_EQ(f.acc[1], -RTHOME_AXIS_FULL);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);
    EXPECT_EQ(f.pointer_shown, 0);
}

// The stick as the Nunchuk's, the controllers still.
void TestStickAndRest() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0);
    s[2] = 72;  // full right
    s[3] = static_cast<std::uint8_t>(-72);
    rtgcwii_pads(&w, p.s, 1);
    rtshape_out f;
    rtgcwii_wii_remote(&w, 0, 1, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.stick[0], RTHOME_AXIS_FULL);
    EXPECT_EQ(f.stick[1], -RTHOME_AXIS_FULL);
    EXPECT_EQ(f.acc[0], 0);
    EXPECT_EQ(f.acc[1], -RTHOME_AXIS_FULL);
    EXPECT_EQ(f.fs_acc[1], -RTHOME_AXIS_FULL);
    EXPECT_EQ(f.fs_acc_value, RTHOME_AXIS_FULL);
    EXPECT_EQ(f.acc_speed, 0);
}

// The pointer moves with the C-stick, stops at the edge, and hides a
// while after the C-stick lets go.
void TestPointer() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0);
    s[4] = 59;  // C-stick full right
    rtgcwii_pads(&w, p.s, 100);
    rtshape_out f;
    rtgcwii_wii_remote(&w, 0, 100, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer[0], RTSHAPE_POINTER_STEP);
    EXPECT_EQ(f.pointer[1], 0);
    EXPECT_EQ(f.pointer_shown, 1);
    for (int i = 0; i < 40; ++i) rtgcwii_pads(&w, p.s, 101 + i);
    rtgcwii_wii_remote(&w, 0, 140, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer[0], RTSHAPE_POINTER_EDGE);
    // Up on the C-stick is up on the screen: y goes negative.
    s[4] = 0;
    s[5] = 59;
    rtgcwii_pads(&w, p.s, 200);
    rtgcwii_wii_remote(&w, 0, 200, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer[1], -RTSHAPE_POINTER_STEP);
    // Let go: it stays where it was, shown until kShowFor has passed.
    s[5] = 0;
    rtgcwii_pads(&w, p.s, 300);
    rtgcwii_wii_remote(&w, 0, 300 + kShowFor - 101, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer_shown, 1);
    EXPECT_EQ(f.pointer[0], RTSHAPE_POINTER_EDGE);
    rtgcwii_wii_remote(&w, 0, 200 + kShowFor, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer_shown, 0);
    // Hidden for good: a sample after its time clears the mark, so the
    // time base wrapping round (about every 70 s) doesn't show it again.
    rtgcwii_pads(&w, p.s, 200 + kShowFor);
    rtgcwii_wii_remote(&w, 0, 200 + kShowFor + 1, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer_shown, 0);
    rtgcwii_pads(&w, p.s, 200 + 4u * kShowFor);
    rtgcwii_wii_remote(&w, 0, 0xFFFFFFFFu, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);  // past the wrap
    EXPECT_EQ(f.pointer_shown, 0);
    rtgcwii_wii_remote(&w, 0, 250, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);  // an hour of ticks later, wrapped round
    EXPECT_EQ(f.pointer_shown, 0);
    EXPECT_EQ(f.pointer[0], RTSHAPE_POINTER_EDGE);  // still where it was left
}

// While the game's HOME Menu runs (rtshape.menu), the pointer follows the
// control stick, as the hand of whoever opened the menu does (Mario Kart
// Wii's second hand moved only with the right stick; Grant, 5 Dec), and
// the C-stick leaves it alone; once the menu is gone, the C-stick again.
void TestPointerInHomeMenu() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0);
    rtshape_out f;
    w.shape.menu = 1;
    s[2] = 72;  // control stick full right
    rtgcwii_pads(&w, p.s, 100);
    rtgcwii_wii_remote(&w, 0, 100, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer[0], RTSHAPE_POINTER_STEP);
    EXPECT_EQ(f.pointer[1], 0);
    EXPECT_EQ(f.pointer_shown, 1);
    EXPECT_EQ(f.stick[0], RTHOME_AXIS_FULL);  // the Nunchuk's stick as ever
    // Up on the control stick is up on the screen.
    s[2] = 0;
    s[3] = 72;
    rtgcwii_pads(&w, p.s, 116);
    rtgcwii_wii_remote(&w, 0, 116, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer[1], -RTSHAPE_POINTER_STEP);
    // The C-stick does nothing to it meanwhile.
    s[3] = 0;
    s[4] = 59;
    rtgcwii_pads(&w, p.s, 132);
    rtgcwii_wii_remote(&w, 0, 132, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer[0], RTSHAPE_POINTER_STEP);
    EXPECT_EQ(f.pointer[1], -RTSHAPE_POINTER_STEP);
    // The menu gone: the C-stick moves it, the control stick doesn't.
    w.shape.menu = 0;
    rtgcwii_pads(&w, p.s, 148);
    rtgcwii_wii_remote(&w, 0, 148, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer[0], 2 * RTSHAPE_POINTER_STEP);
    s[4] = 0;
    s[2] = 72;
    rtgcwii_pads(&w, p.s, 164);
    rtgcwii_wii_remote(&w, 0, 164, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer[0], 2 * RTSHAPE_POINTER_STEP);
}

// With shake_flip (the loader's 33 ms), the shake keeps time, not samples:
// read every 4 ms or every 16 ms, the swing turns about every two
// shake_flips (a whole swing RTSHAPE_SHAKE_PERIOD counts, four a flip),
// and every read while it's held has the steady speed (Wario Land: Shake
// It!'s earthquake punch wants motion every frame).
void TestShakeKeepsTime() {
    for (std::uint32_t step : {4u, 16u}) {
        rtgcwii w = fresh();
        w.shape.shake_flip = 33;
        Pads p;
        p.plug(0, kGcX);
        rtshape_out f;
        int turns = 0, reads = 0, moving = 0;
        std::int32_t last = 0;
        for (std::uint32_t t = 1000; t < 1000 + 330; t += step) {
            rtgcwii_pads(&w, p.s, t);
            rtgcwii_wii_remote(&w, 0, t, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
            if (t > 1000 && ((last < 0) != (f.acc[0] < 0))) ++turns;
            if (t > 1000 && f.acc[0] != last) ++moving;
            ++reads;
            EXPECT_EQ(f.acc_speed, RTSHAPE_SHAKE_SPEED);
            last = f.acc[0];
        }
        EXPECT_TRUE(turns >= 4 && turns <= 6);  // 330 ms over a half-swing of about 66 ms, whatever the step
        if (step == 16) EXPECT_TRUE(moving * 3 >= (reads - 1) * 2);  // a read a frame: it moves on most
    }
    // Samples every 10 ms, reads every 20 ms (off the samples): every read
    // while it's held has the speed (CodeRabbit CLI, #610).
    {
        rtgcwii w = fresh();
        w.shape.shake_flip = 40;
        Pads p;
        p.plug(0, kGcX);
        rtshape_out f;
        int reads = 0, with_speed = 0;
        for (std::uint32_t t = 1000; t < 1000 + 400; t += 10) {
            rtgcwii_pads(&w, p.s, t);
            if ((t / 10) % 2 == 1) {
                rtgcwii_wii_remote(&w, 0, t + 5, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
                ++reads;
                if (f.acc_speed == RTSHAPE_SHAKE_SPEED) ++with_speed;
            }
        }
        EXPECT_EQ(with_speed, reads);
    }
    // X pressed for a single sample, let go before any read: that read
    // still gets the speed (CodeRabbit CLI, #610).
    {
        rtgcwii w = fresh();
        Pads p;
        p.plug(0, kGcX);
        rtshape_out f;
        rtgcwii_pads(&w, p.s, 1000);
        p.plug(0);
        rtgcwii_pads(&w, p.s, 1016);
        rtgcwii_wii_remote(&w, 0, 1016, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
        EXPECT_EQ(f.acc_speed, RTSHAPE_SHAKE_SPEED);
        rtgcwii_wii_remote(&w, 0, 1032, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
        EXPECT_EQ(f.acc_speed, 0);
    }
    // A step, then X let go before any read: the next read still gets the
    // jump in speed, at rest; the read after doesn't (fork #23).
    {
        rtgcwii w = fresh();
        Pads p;
        p.plug(0, kGcX);
        rtshape_out f;
        std::uint32_t t = 1000;
        for (std::uint32_t i = 0; i < RTSHAPE_SHAKE_FLIP; ++i) rtgcwii_pads(&w, p.s, t += 16);
        p.plug(0);
        rtgcwii_pads(&w, p.s, t += 16);
        rtgcwii_wii_remote(&w, 0, t, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
        EXPECT_EQ(f.acc_speed, RTSHAPE_SHAKE_SPEED);
        EXPECT_EQ(f.acc[1], -RTHOME_AXIS_FULL);
        rtgcwii_wii_remote(&w, 0, t + 16, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
        EXPECT_EQ(f.acc_speed, 0);
    }
}

// X held shakes the Wii Remote: the axes swing as a trapezoid between
// +-RTSHAPE_SHAKE_G, moving every sample on the ramps and holding each peak
// for a few (Batman: The Brave and the Bold's 3.2 g is always seen), the
// speed steady; let go, it's still.
void TestShake() {
    rtgcwii w = fresh();
    Pads p;
    p.plug(0, kGcX);
    rtshape_out f;
    int moving = 0, at_top = 0, at_bottom = 0, run = 0, longest = 0;
    std::int32_t last = 0;
    for (std::uint32_t i = 0; i < 2 * RTSHAPE_SHAKE_PERIOD; ++i) {
        rtgcwii_pads(&w, p.s, 1 + i * 16);
        rtgcwii_wii_remote(&w, 0, 1 + i * 16, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
        EXPECT_TRUE(f.acc[0] >= -RTSHAPE_SHAKE_G && f.acc[0] <= RTSHAPE_SHAKE_G);
        EXPECT_EQ(f.acc[1], f.acc[0]);
        EXPECT_EQ(f.acc[2], -f.acc[0]);
        EXPECT_EQ(f.acc_speed, RTSHAPE_SHAKE_SPEED);
        if (f.acc[0] == RTSHAPE_SHAKE_G || f.acc[0] == -RTSHAPE_SHAKE_G) EXPECT_EQ(f.acc_value, RTSHAPE_SHAKE_VALUE);
        if (f.acc[0] == RTSHAPE_SHAKE_G) ++at_top;
        if (f.acc[0] == -RTSHAPE_SHAKE_G) ++at_bottom;
        run = (i > 0 && f.acc[0] == last && (f.acc[0] == RTSHAPE_SHAKE_G || f.acc[0] == -RTSHAPE_SHAKE_G)) ? run + 1 : 1;
        if (run > longest) longest = run;
        if (i > 0 && f.acc[0] != last) ++moving;
        last = f.acc[0];
        EXPECT_EQ(f.fs_acc_value, f.acc_value);  // the Nunchuk shakes with it
        EXPECT_EQ(f.fs_acc[0], f.acc[0]);
    }
    EXPECT_TRUE(at_top >= 4 && at_bottom >= 4);  // both peaks, every swing
    EXPECT_EQ(longest, static_cast<int>(RTSHAPE_SHAKE_TOP));  // each peak held a few samples, no longer
    EXPECT_TRUE(moving >= static_cast<int>(2 * RTSHAPE_SHAKE_PERIOD) * 2 / 3);  // moving on most samples
    EXPECT_EQ(f.hold, 0u);  // X itself presses nothing
    p.plug(0);
    rtgcwii_pads(&w, p.s, 1000);
    rtgcwii_wii_remote(&w, 0, 1000, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);
    EXPECT_EQ(f.acc[1], -RTHOME_AXIS_FULL);
}

// The game turning the camera on shows the pointer with no C-stick, and
// off hides it again (unless the C-stick has just moved it).
void TestCamera() {
    rtgcwii w = fresh();
    Pads p;
    p.plug(0);
    rtgcwii_pads(&w, p.s, 10);
    rtshape_out f;
    rtgcwii_wii_remote(&w, 0, 10, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer_shown, 0);
    rtgcwii_camera(&w, 0, 1);  // KPADEnableDPD(0)
    rtgcwii_wii_remote(&w, 0, 5000, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer_shown, 1);
    EXPECT_EQ(f.pointer[0], 0);  // the middle of the screen, until the C-stick moves it
    rtgcwii_wii_remote(&w, 1, 5000, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer_shown, 0);  // another channel's camera is its own
    rtgcwii_camera(&w, 0, 0);
    rtgcwii_wii_remote(&w, 0, 5001, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
    EXPECT_EQ(f.pointer_shown, 0);
    rtgcwii_camera(&w, 9, 3);  // no such channel: nothing
    EXPECT_EQ(w.shape.camera, 0u);
}

// The status's floats with no cap at 1: the shake's 3.4 g and the
// distance at rest reach the game as themselves (rthome_float_bits stops at
// 1, which would turn the shake into a still Wii Remote).
void TestFloatBits() {
    auto as_float = [](std::uint32_t bits) { float f; std::memcpy(&f, &bits, sizeof f); return f; };
    EXPECT_EQ(rtdeliver_float_bits(0), 0u);
    EXPECT_EQ(as_float(rtdeliver_float_bits(RTHOME_AXIS_FULL)), 1.0f);
    EXPECT_EQ(as_float(rtdeliver_float_bits(-RTHOME_AXIS_FULL / 2)), -0.5f);
    EXPECT_EQ(as_float(rtdeliver_float_bits(RTSHAPE_SHAKE_G)), 3.3984375f);
    EXPECT_EQ(as_float(rtdeliver_float_bits(-RTSHAPE_SHAKE_G)), -3.3984375f);
    EXPECT_EQ(as_float(rtdeliver_float_bits(RTSHAPE_SHAKE_VALUE)), 5.890625f);
    EXPECT_EQ(as_float(rtdeliver_float_bits(498)), 1.9453125f);
    EXPECT_EQ(as_float(rtdeliver_float_bits(1)), 1.0f / 256.0f);
    EXPECT_EQ(as_float(rtdeliver_float_bits(0x40000000)), 4194304.0f);  // past 2^23: shifted right
    EXPECT_EQ(as_float(rtdeliver_float_bits(INT32_MIN)), -8388608.0f);  // the most negative: -2^31 / 256
    for (std::int32_t n = -RTHOME_AXIS_FULL; n <= RTHOME_AXIS_FULL; ++n)
        EXPECT_EQ(rtdeliver_float_bits(n), rthome_float_bits(n));  // the same up to 1
}

// The raw status for a game that reads WPAD itself (rtgcwii_wpad_status):
// a Wii Remote with a Nunchuk (device 1), the Nunchuk's Z and C among the
// buttons; its stick and acceleration only once the game asked for a
// Nunchuk format (WPADRead then copies WPADFSStatus's 50 bytes).
void TestWpadStatus() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0, kGcA | kGcL);
    s[2] = 72;  // the stick full right
    rtgcwii_pads(&w, p.s, 1);
    std::uint8_t out[RTDELIVER_WPAD_FS_BYTES + 2];
    std::memset(out, 0xEE, sizeof(out));
    EXPECT_EQ(rtgcwii_wpad_status(&w, 0, out, 1, 0, w.format[0]), RTDELIVER_WPAD_CORE_BYTES);
    EXPECT_EQ((out[0] << 8) | out[1], static_cast<int>(kWrA | kNcZ));
    EXPECT_EQ(out[40], 1);
    EXPECT_EQ(out[RTDELIVER_WPAD_CORE_BYTES], 0xEE);
    w.format[0] = 4;  // Nunchuk with acceleration
    EXPECT_EQ(rtgcwii_wpad_status(&w, 0, out, 1, 0, w.format[0]), RTDELIVER_WPAD_FS_BYTES);
    EXPECT_EQ(static_cast<std::int16_t>((out[46] << 8) | out[47]), RTDELIVER_ACC_G);  // the Nunchuk lying still
    EXPECT_EQ(static_cast<std::int8_t>(out[48]), RTDELIVER_FS_STICK_FULL);
    EXPECT_EQ(static_cast<std::int8_t>(out[49]), 0);
    EXPECT_EQ(out[RTDELIVER_WPAD_FS_BYTES], 0xEE);
    for (int i = 8; i < 40; ++i) EXPECT_EQ(out[i], 0);  // camera off
    // ...and the camera: the whole 50-byte report, into fresh output, so
    // format 4's bytes can't stand in for it (CodeRabbit on #650).
    w.format[0] = 5;
    std::memset(out, 0, sizeof(out));
    EXPECT_EQ(rtgcwii_wpad_status(&w, 0, out, 1, 0, w.format[0]), RTDELIVER_WPAD_FS_BYTES);
    EXPECT_EQ(static_cast<std::int16_t>((out[12] << 8) | out[13]), static_cast<int>(RTDELIVER_DOT_SIZE));
    EXPECT_EQ(static_cast<std::int8_t>(out[48]), RTDELIVER_FS_STICK_FULL);
}

// A game with no PADRead of its own calls WPADRead with a buffer sized for
// the core format (42 bytes). The pad code's poll inside that read runs the
// game's connect callback, which asks for a Nunchuk format (4, 50 bytes) on
// the stand-in's channel (pad_on_set_format notes it at once). The report
// for this read is still the 42 bytes the buffer was sized for (the format
// pad_wread_format took as WPADRead started; the same holds for a format
// asked for by another thread once WPAD's own read is back); before the fix
// all 50 went in, 8 past the buffer. The next read gets the Nunchuk's 50.
void TestWpadStatusFormatChangedInRead() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0, kGcA);
    s[2] = 72;  // the stick full right
    rtgcwii_pads(&w, p.s, 1);
    struct GameMemory {
        std::uint8_t report[RTDELIVER_WPAD_CORE_BYTES];  // WPADStatus, as the game declared it
        std::uint8_t next[RTDELIVER_WPAD_FS_BYTES - RTDELIVER_WPAD_CORE_BYTES];  // whatever the game keeps after it
    } game;
    std::memset(&game, 0xEE, sizeof(game));
    const std::uint32_t sized_for = rtgcwii_read_format(&w, 0);  // taken when the game called WPADRead
    EXPECT_EQ(sized_for, 0u);
    w.format[0] = 4;  // the connect callback, during the poll: a Nunchuk with acceleration
    EXPECT_EQ(rtgcwii_wpad_status(&w, 0, game.report, 1, 0, sized_for), RTDELIVER_WPAD_CORE_BYTES);
    EXPECT_EQ((game.report[0] << 8) | game.report[1], static_cast<int>(kWrA));
    EXPECT_EQ(game.report[40], 1);  // still a Wii Remote with a Nunchuk
    for (std::size_t i = 0; i < sizeof(game.next); ++i) EXPECT_EQ(game.next[i], 0xEE);  // untouched
    // The game's next read, with a buffer for the format it now asked for.
    std::uint8_t fs[RTDELIVER_WPAD_FS_BYTES + 1];
    std::memset(fs, 0xEE, sizeof(fs));
    EXPECT_EQ(rtgcwii_wpad_status(&w, 0, fs, 2, 0, w.format[0]), RTDELIVER_WPAD_FS_BYTES);
    EXPECT_EQ(static_cast<std::int8_t>(fs[48]), RTDELIVER_FS_STICK_FULL);
    EXPECT_EQ(fs[RTDELIVER_WPAD_FS_BYTES], 0xEE);
}

// The game has the Nunchuk's format (4, 50 bytes) and asks for a bare Wii
// Remote's (0, 42 bytes), sizing its WPADRead buffer for the new one before
// WPAD's WPADSetDataFormat comes back (pad_on_format_ask noted the ask,
// rtslot_game_asks). A read meanwhile gets 42 bytes, not the 50 of the
// format it still has (CodeRabbit on #680). Once the call is back, the
// format it took counts. An ask for a longer format changes nothing until
// WPAD takes it, and with two asks under way the shorter bounds the read
// until both are back.
void TestWpadStatusPendingShorterFormat() {
    rtgcwii w = fresh();
    Pads p;
    std::uint8_t* s = p.plug(0, kGcA);
    s[2] = 72;  // the stick full right
    rtgcwii_pads(&w, p.s, 1);
    // The hooks' side of a WPADSetDataFormat on the stand-in's channel:
    // pad_on_format_ask as it starts, pad_on_set_format as it comes back
    // (WPAD refuses it, no Wii Remote there; the stand-in takes it as done).
    const auto asks = [&w](std::uint32_t chan, std::uint32_t format) {
        rtslot_game_asks(&w.classic_wpad, chan, format, 0);
    };
    const auto back = [&w](std::uint32_t chan, std::uint32_t format) {
        rtslot_game_format_result(&w.classic_wpad, chan, format, format, -1, 1);
        rtslot_game_format_shown(&w.classic_wpad, chan, format);
        w.format[chan] = format;
    };
    asks(0, 4);
    back(0, 4);  // taken earlier: a Nunchuk with acceleration
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 4u);
    struct GameMemory {
        std::uint8_t report[RTDELIVER_WPAD_CORE_BYTES];  // sized for the bare Wii Remote's format it asks for
        std::uint8_t next[RTDELIVER_WPAD_FS_BYTES - RTDELIVER_WPAD_CORE_BYTES];  // whatever the game keeps after it
    } game;
    std::memset(&game, 0xEE, sizeof(game));
    asks(0, 0);  // WPADSetDataFormat(0, 0) under way
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 0u);
    EXPECT_EQ(rtgcwii_wpad_status(&w, 0, game.report, 1, 0, rtgcwii_read_format(&w, 0)), RTDELIVER_WPAD_CORE_BYTES);
    EXPECT_EQ((game.report[0] << 8) | game.report[1], static_cast<int>(kWrA));
    for (std::size_t i = 0; i < sizeof(game.next); ++i) EXPECT_EQ(game.next[i], 0xEE);  // untouched
    back(0, 0);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 0u);
    // An ask for a longer format: the buffer may still be the short one.
    asks(0, 5);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 0u);
    back(0, 5);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 5u);
    // Two asks under way, the longer first: the shorter bounds the read
    // until both are back, whichever WPAD took last.
    asks(0, 3);
    asks(0, 1);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 1u);
    back(0, 3);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 1u);
    back(0, 1);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 1u);
    // A Classic Controller's format asked for while the game has a
    // Nunchuk's: its report (54 bytes) is longer than the Nunchuk's (50),
    // so the read stays sized for the Nunchuk's (CodeRabbit on #680).
    asks(0, 4);
    back(0, 4);
    asks(0, 6);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 4u);
    EXPECT_EQ(rtslot_report_bytes(rtgcwii_read_format(&w, 0)), 50u);
    back(0, 6);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 6u);
    // And the other way round, the Nunchuk's the shorter.
    asks(0, 4);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 4u);
    back(0, 4);
    // The shorter first, then the longer: the shorter still bounds the read
    // while either is under way, whichever comes back first (CodeRabbit
    // CLI).
    back(0, 5);
    asks(0, 0);
    asks(0, 4);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 0u);
    back(0, 4);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 0u);
    back(0, 0);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 0u);
    back(0, 5);
    asks(0, 0);
    asks(0, 4);
    back(0, 0);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 0u);
    back(0, 4);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 4u);
    // A later device's format under way (its size not known) leaves the
    // read as it is.
    back(0, 5);
    asks(0, 9);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 5u);
    back(0, 9);
    // Another channel's ask isn't this one's.
    back(0, 5);
    asks(1, 0);
    EXPECT_EQ(rtgcwii_read_format(&w, 0), 5u);
}

// KPAD's raw samples for the stand-in (rtgcwii_unified), newest first, a
// sample every 5 ticks here: with X held the shake swings through them
// (Donkey Kong Country Returns reads these), each entry the raw report then
// the data format in its last-but-one byte; samples from before the shake
// began are at rest.
void TestUnified() {
    rtgcwii w = fresh();
    w.shape.shake_flip = 40;
    Pads p;
    p.plug(0, kGcX);
    for (std::uint32_t t = 1000; t <= 1100; t += 10) rtgcwii_pads(&w, p.s, t);
    constexpr std::uint32_t kBytes = 66, kCount = 16;
    std::uint8_t out[kBytes * kCount];
    w.format[0] = 3;
    const std::uint32_t written = rtgcwii_unified(&w, 0, out, kBytes, kCount, 1100, 5, 0);
    EXPECT_EQ(written, kCount);
    if (written != kCount) return;  // nothing more to decode
    int plus = 0, minus = 0;
    for (std::uint32_t i = 0; i < kCount; ++i) {
        const std::uint8_t* e = out + i * kBytes;
        const std::int16_t x = static_cast<std::int16_t>((e[2] << 8) | e[3]);
        if (x > 0) ++plus;
        if (x < 0) ++minus;
        // The Nunchuk's part swings with it (a Nunchuk format).
        EXPECT_EQ(static_cast<std::int16_t>((e[42] << 8) | e[43]), x);
        EXPECT_EQ(e[40], 1);  // a Wii Remote with a Nunchuk
        EXPECT_EQ(e[kBytes - 2], 3);
    }
    EXPECT_TRUE(plus > 0 && minus > 0);  // the swing, across 80 ticks of samples
    // Not the stand-in's channel: nothing written.
    EXPECT_EQ(rtgcwii_unified(&w, 1, out, kBytes, kCount, 1100, 5, 0), 0u);
    // A game that never asked for a data format (Donkey Kong Country
    // Returns): the Nunchuk's part is there all the same, shaking with the
    // Wii Remote, never zeros.
    // (Into fresh output: the format-3 call's samples can't pass for these;
    // CodeRabbit on #650.)
    w.format[0] = 0;
    std::memset(out, 0, sizeof(out));
    EXPECT_EQ(rtgcwii_unified(&w, 0, out, kBytes, kCount, 1100, 5, 0), kCount);
    for (std::uint32_t i = 0; i < kCount; ++i) {
        const std::uint8_t* e = out + i * kBytes;
        const std::int16_t x = static_cast<std::int16_t>((e[2] << 8) | e[3]);
        EXPECT_EQ(static_cast<std::int16_t>((e[42] << 8) | e[43]), x);
        const std::int16_t nz = static_cast<std::int16_t>((e[46] << 8) | e[47]);
        EXPECT_TRUE(nz != 0);
        EXPECT_EQ(e[kBytes - 2], 5);  // the entry says it has the Nunchuk's part
    }
    // Samples from before the shake began: the Wii Remote at rest (1 g on z),
    // the Nunchuk's part all zeros: the slot never had a real Nunchuk, so
    // the game has no calibration for one and any steady value reads as
    // the Nunchuk moving (Batman: The Brave and the Bold's heavy attack).
    EXPECT_EQ(rtgcwii_unified(&w, 0, out, kBytes, kCount, 1100, 40, 0), kCount);
    {
        const std::uint8_t* old = out + (kCount - 1) * kBytes;  // 600 ticks back
        EXPECT_EQ(static_cast<std::int16_t>((old[6] << 8) | old[7]), static_cast<int>(RTDELIVER_ACC_G));
        for (int k = 42; k < 48; ++k) EXPECT_EQ(old[k], 0);
    }
    // No shake at all: the Nunchuk's part stays zeros in every sample.
    {
        rtgcwii q = fresh();
        Pads still;
        still.plug(0);
        for (std::uint32_t t = 1000; t <= 1100; t += 10) rtgcwii_pads(&q, still.s, t);
        EXPECT_EQ(rtgcwii_unified(&q, 0, out, kBytes, kCount, 1100, 5, 0), kCount);
        for (std::uint32_t i = 0; i < kCount; ++i)
            for (int k = 42; k < 48; ++k) EXPECT_EQ(out[i * kBytes + k], 0);
    }
    // WPADRead still gets exactly the format the game asked for.
    std::uint8_t report[RTDELIVER_WPAD_FS_BYTES + 1] = {};
    report[RTDELIVER_WPAD_CORE_BYTES] = 0xEE;
    EXPECT_EQ(rtgcwii_wpad_status(&w, 0, report, 1100, 0, w.format[0]), RTDELIVER_WPAD_CORE_BYTES);
    EXPECT_EQ(report[RTDELIVER_WPAD_CORE_BYTES], 0xEE);
}

void TestHomeOnlyNoCombo() {
    // Leaving a game set to HOME only, in a Wii Remote choice: a GameCube
    // controller's combo never starts the HOME Menu, however long it's held
    // (even at the time base's wrap), while a Classic Controller's HOME
    // still does, on the number it plays as (CodeRabbit on #670: without the
    // HOME Menu by the controller, its HOME was the stand-in Wii Remote's,
    // and the game's HOME Menu took that pointer, not the left stick).
    const auto fresh_home = [](std::uint32_t hold) {
        rthome h;
        std::memset(&h, 0, sizeof(h));
        h.hold = hold;
        h.press = 50;
        h.wait = 1000;
        h.linger = 100;
        h.channel = RTHOME_NO_CHANNEL;
        return h;
    };
    Pads held;
    held.plug(0, kGcL | kGcR | kGcZ | kGcStart);
    // An ordinary hold time starts it (the setup reaches the combo).
    rthome timed = fresh_home(100);
    rthome_pads_map(&timed, held.s, 10, 0u, 0u, RTHOME_PORT_MAP_SAME);
    rthome_pads_map(&timed, held.s, 200, 0u, 0u, RTHOME_PORT_MAP_SAME);
    EXPECT_TRUE(timed.phase != static_cast<std::uint32_t>(RTHOME_IDLE));
    // No combo: not after a long hold, nor at the wrap's last tick.
    rthome never = fresh_home(RTHOME_NO_COMBO);
    rthome_pads_map(&never, held.s, 10, 0u, 0u, RTHOME_PORT_MAP_SAME);
    rthome_pads_map(&never, held.s, 200000, 0u, 0u, RTHOME_PORT_MAP_SAME);
    rthome_pads_map(&never, held.s, 9, 0u, 0u, RTHOME_PORT_MAP_SAME);  // 9 - 10 wraps to 0xFFFFFFFF
    EXPECT_EQ(never.phase, static_cast<std::uint32_t>(RTHOME_IDLE));
    // The Classic Controller's HOME, as the GameCube controller it plays as
    // on number 2: the stand-in starts there at once.
    std::uint8_t pad[12] = {};
    pad[0] = static_cast<std::uint8_t>(kGcStart >> 8);
    EXPECT_EQ(rthome_ask(&never, 1, 1, pad, kGcStart, 200010), 1);
    EXPECT_EQ(rthome_stand_in(&never, 200010), 1u);
}

// A Wii Remote gesture and the shake together (part 4): KPAD's raw samples
// get the gesture on the Wii Remote and the shake still on the Nunchuk
// (CodeRabbit CLI: the gesture had stopped the shake on both).
void TestGestureKeepsNunchukShake() {
    static const std::int16_t push[] = {100, 0, 0, 100, 0, 0};
    rtshape_gesture g = {};
    g.moments = 2;
    g.ticks = 1000;
    g.flags = RTSHAPE_GESTURE_REMOTE;
    g.samples = push;
    rtgcwii w = fresh();
    w.shape.shake_flip = 40;
    w.shape.layout_on = 1;
    w.shape.layout[10] = RTSHAPE_LAYOUT_SHAKE;                       // X shakes
    w.shape.layout[8] = 1u << RTSHAPE_LAYOUT_GESTURE_SHIFT;          // A plays the gesture
    w.shape.gestures = 1;
    w.shape.gesture = &g;
    Pads p;
    p.plug(0);
    rtgcwii_pads(&w, p.s, 990);
    p.plug(0, kGcX | kGcA);
    for (std::uint32_t t = 1000; t <= 1100; t += 10) rtgcwii_pads(&w, p.s, t);
    constexpr std::uint32_t kBytes = 66, kCount = 16;
    std::uint8_t out[kBytes * kCount];
    w.format[0] = 3;
    const std::uint32_t got = rtgcwii_unified(&w, 0, out, kBytes, kCount, 1100, 5, 0);
    EXPECT_EQ(got, kCount);
    if (got != kCount) return;  // nothing written to check (CodeRabbit CLI)
    int nunchuk_moving = 0;
    const std::int16_t first_x = static_cast<std::int16_t>((out[2] << 8) | out[3]);
    for (std::uint32_t i = 0; i < kCount; ++i) {
        const std::uint8_t* e = out + i * kBytes;
        EXPECT_EQ(static_cast<std::int16_t>((e[2] << 8) | e[3]), first_x);  // the gesture's moment, every sample
        if (((e[42] << 8) | e[43]) != 0) ++nunchuk_moving;
    }
    EXPECT_TRUE(first_x < 0);  // +x as the raw report has it (rtdeliver_put_acc: its x is the other way)
    EXPECT_TRUE(nunchuk_moving > 0);
}

// A layout's `shake remote` (X here), `shake nunchuk` (R) and `shake` (Y),
// each on a button of its own.
rtgcwii fresh_one_hand() {
    rtgcwii w = fresh();
    w.shape.shake_flip = 40;
    w.shape.layout_on = 1;
    w.shape.layout[10] = RTSHAPE_LAYOUT_SHAKE_REMOTE;
    w.shape.layout[5] = RTSHAPE_LAYOUT_SHAKE_NUNCHUK;
    w.shape.layout[11] = RTSHAPE_LAYOUT_SHAKE;
    return w;
}

// A layout can shake one hand alone (Twilight Princess swings the sword with
// the Wii Remote and spins with the Nunchuk): the other rests, in KPAD's
// status and in its raw samples; plain `shake` still moves both together.
void TestShakeOneHand() {
    const struct {
        std::uint32_t button;
        bool remote, nunchuk;
    } cases[] = {{kGcX, true, false}, {kGcR, false, true}, {kGcY, true, true}, {kGcX | kGcR, true, true}};
    for (const auto& c : cases) {
        rtgcwii w = fresh_one_hand();
        Pads p;
        p.plug(0, c.button);
        rtshape_out f;
        for (std::uint32_t t = 1000; t <= 1100; t += 10) {
            rtgcwii_pads(&w, p.s, t);
            rtgcwii_wii_remote(&w, 0, t, &f, RTGCWII_TAKE_WORDS | RTGCWII_TAKE_STEP);
            EXPECT_EQ(f.hold, 0u);  // a shake presses no Wii button
            EXPECT_EQ(f.acc_speed, c.remote ? RTSHAPE_SHAKE_SPEED : 0);
            EXPECT_EQ(f.fs_acc_speed, c.nunchuk ? RTSHAPE_SHAKE_SPEED : 0);
            if (!c.remote) EXPECT_EQ(f.acc_value, RTHOME_AXIS_FULL);
            if (!c.nunchuk) EXPECT_EQ(f.fs_acc_value, RTHOME_AXIS_FULL);
            if (c.remote && c.nunchuk) EXPECT_EQ(f.fs_acc[0], f.acc[0]);  // together
        }
        constexpr std::uint32_t kBytes = 66, kCount = 16;
        std::uint8_t out[kBytes * kCount];
        const std::uint32_t got = rtgcwii_unified(&w, 0, out, kBytes, kCount, 1100, 5, 0);
        EXPECT_EQ(got, kCount);
        if (got != kCount) continue;
        int remote_moving = 0, nunchuk_moving = 0;
        for (std::uint32_t i = 0; i < kCount; ++i) {
            const std::uint8_t* e = out + i * kBytes;
            if (((e[2] << 8) | e[3]) != 0) ++remote_moving;
            for (int k = 42; k < 48; ++k) {
                if (e[k] == 0) continue;
                ++nunchuk_moving;
                break;
            }
        }
        EXPECT_EQ(remote_moving, c.remote ? static_cast<int>(kCount) : 0);
        EXPECT_EQ(nunchuk_moving, c.nunchuk ? static_cast<int>(kCount) : 0);
    }
}

// The hands keep their own time: the Nunchuk's shake starts from its own
// first count while the Wii Remote's goes on, one let go leaves the other
// swinging, and with a burst a quick tap of each plays each to its own end.
// Unplugged, both are forgotten.
void TestShakeHandsApart() {
    {
        rtgcwii w = fresh_one_hand();
        Pads p;
        p.plug(0, kGcX);
        rtgcwii_pads(&w, p.s, 1000);
        rtgcwii_pads(&w, p.s, 1050);
        p.plug(0, kGcX | kGcR);
        rtgcwii_pads(&w, p.s, 1060);
        EXPECT_EQ(w.shape.shake[0], 7u);                        // from 1, a count every ten ticks
        EXPECT_EQ(w.shape.shake[RTSHAPE_NUNCHUK_HAND(0)], 1u);  // its first
        p.plug(0, kGcR);
        rtgcwii_pads(&w, p.s, 1070);
        EXPECT_EQ(w.shape.shake[0], 0u);
        EXPECT_EQ(w.shape.shake[RTSHAPE_NUNCHUK_HAND(0)], 1u + 1u);
        EXPECT_EQ(w.shape.shake[1], 0u);  // the next player's hands never move
        EXPECT_EQ(w.shape.shake[RTSHAPE_NUNCHUK_HAND(1)], 0u);
        rtshape_reset(&w.shape, 0);
        EXPECT_EQ(w.shape.shake[RTSHAPE_NUNCHUK_HAND(0)], 0u);
        EXPECT_EQ(w.shape.shake_jump, 0u);
    }
    {
        constexpr std::uint32_t kFrame = RTSHAPE_TICKS_PER_FRAME;
        rtgcwii w = fresh_one_hand();
        w.shape.shake_flip = 2 * kFrame;
        w.shape.shake_burst = 10;
        Pads p;
        const auto at = [&](std::uint32_t frame, std::uint32_t buttons, bool remote, bool nunchuk) {
            p.plug(0, buttons);
            rtgcwii_pads(&w, p.s, 1000 + frame * kFrame);
            EXPECT_EQ(w.shape.shake[0] != 0, remote);
            EXPECT_EQ(w.shape.shake[RTSHAPE_NUNCHUK_HAND(0)] != 0, nunchuk);
        };
        at(1, kGcX, true, false);
        at(2, 0, true, false);
        at(6, kGcR, true, true);    // the Nunchuk's tap begins at once, inside the other's burst
        at(7, 0, true, true);
        at(12, 0, false, true);     // the Wii Remote's ten frames are over
        at(15, 0, false, true);
        at(17, 0, false, false);    // and the Nunchuk's
    }
}

// KPAD's raw samples between two gestures carry neither: each sample gets
// the gesture playing at its own time, and one between them the form's own
// motion (CodeRabbit CLI: the newest one's gesture had been copied there).
void TestGestureNotBetweenTwo() {
    static const std::int16_t push[] = {100, 0, 0, 100, 0, 0};
    rtshape_gesture g = {};
    g.moments = 2;
    g.ticks = 100;  // 200 ticks long
    g.flags = RTSHAPE_GESTURE_REMOTE;
    g.samples = push;
    rtgcwii w = fresh();
    w.shape.layout_on = 1;
    w.shape.layout[8] = 1u << RTSHAPE_LAYOUT_GESTURE_SHIFT;  // A plays the gesture
    w.shape.gestures = 1;
    w.shape.gesture = &g;
    Pads p;
    p.plug(0);
    rtgcwii_pads(&w, p.s, 990);
    p.plug(0, kGcA);
    rtgcwii_pads(&w, p.s, 1000);  // the first begins
    p.plug(0);
    for (std::uint32_t t = 1050; t <= 1250; t += 50) rtgcwii_pads(&w, p.s, t);  // and ends at 1200
    p.plug(0, kGcA);
    rtgcwii_pads(&w, p.s, 1300);  // the second begins
    constexpr std::uint32_t kBytes = 66, kCount = 16;
    std::uint8_t out[kBytes * kCount];
    w.format[0] = 3;
    // 16 samples 20 ticks apart back from 1350: 1350-1310 the second, 1290-1210 between, 1190-1050 the first.
    const std::uint32_t got = rtgcwii_unified(&w, 0, out, kBytes, kCount, 1350, 20, 0);
    EXPECT_EQ(got, kCount);
    if (got != kCount) return;
    const auto x_of = [&](std::uint32_t i) {
        const std::uint8_t* e = out + i * kBytes;
        return static_cast<std::int16_t>((e[2] << 8) | e[3]);
    };
    EXPECT_TRUE(x_of(0) < 0);   // the second's push
    EXPECT_EQ(x_of(5), 0);      // between: the form's own motion, no push
    EXPECT_TRUE(x_of(10) < 0);  // the first's push
}


}  // namespace

int main() {
    TestHomeOnlyNoCombo();
    TestUnified();
    TestGestureKeepsNunchukShake();
    TestGestureNotBetweenTwo();
    TestShakeOneHand();
    TestShakeHandsApart();
    TestShakeKeepsTime();
    TestMapping();
    TestWords();
    TestStickAndRest();
    TestPointer();
    TestPointerInHomeMenu();
    TestShake();
    TestCamera();
    TestFloatBits();
    TestWpadStatus();
    TestClassicHomeMenuPointer();
    TestWpadStatusFormatChangedInRead();
    TestWpadStatusPendingShorterFormat();
    if (g_failures == 0) std::cout << "gcwii_nunchuk: all passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}

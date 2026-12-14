// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A real Classic Controller as a source (runtime/rtsrc.h, #658): KPAD's
// floats read without floating point, the buttons and sticks as a GameCube
// controller's, the sample written as a PADStatus that reads back the same,
// and each Classic Controller filling the first free port's PADStatus (kept
// for the session) where no GameCube controller is, until it goes or its
// samples stop.
#include <cstdint>
#include <cstring>
#include <iostream>

extern "C" {
#include "rthome.h"
#include "rtsrc.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
// As EXPECT_EQ, and the test stops there on a failure (what follows
// depends on it).
#define ASSERT_EQ(a, b) do { const int assert_failures_ = g_failures; EXPECT_EQ(a, b); if (g_failures != assert_failures_) return; } while (0)
#define EXPECT_EQ(a, b) do { const auto expect_a_ = (a); const auto expect_b_ = (b); if (expect_a_ != expect_b_) { std::cerr << "FAILED: " #a " == " #b " (" << expect_a_ << " != " << expect_b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

constexpr std::uint32_t kGrace = 100;

std::uint32_t bits(float f) {
    std::uint32_t b;
    std::memcpy(&b, &f, sizeof(b));
    return b;
}

// A Classic Controller's six axes as KPAD's floats.
struct Axes {
    std::uint32_t b[6];
};
Axes axes(float lx, float ly, float rx, float ry, float l, float r) {
    return Axes{{bits(lx), bits(ly), bits(rx), bits(ry), bits(l), bits(r)}};
}
Axes rest() { return axes(0, 0, 0, 0, 0, 0); }

rtsrc_sample classic(std::uint32_t hold, const Axes& a) {
    rtsrc_sample s;
    rtsrc_classic_decode(hold, a.b, &s);
    return s;
}

// Four PADStatuses, every port reporting no controller.
struct Ports {
    std::uint8_t b[RTSRC_PORTS * RTSRC_PAD_BYTES];
    Ports() {
        std::memset(b, 0, sizeof(b));
        for (std::uint32_t p = 0; p < RTSRC_PORTS; ++p) b[p * RTSRC_PAD_BYTES + RTSRC_PAD_ERR] = 0xFF;
    }
    std::uint8_t* port(std::uint32_t p) { return b + p * RTSRC_PAD_BYTES; }
    std::uint32_t buttons(std::uint32_t p) { return (static_cast<std::uint32_t>(port(p)[0]) << 8) | port(p)[1]; }
};

rtsrc_classic fresh() {
    rtsrc_classic c;
    std::memset(&c, 0, sizeof(c));
    return c;
}

void TestFloats() {
    EXPECT_EQ(rtsrc_float_numerator(bits(0.0f)), 0);
    EXPECT_EQ(rtsrc_float_numerator(bits(-0.0f)), 0);
    EXPECT_EQ(rtsrc_float_numerator(bits(1.0f)), RTHOME_AXIS_FULL);
    EXPECT_EQ(rtsrc_float_numerator(bits(-1.0f)), -RTHOME_AXIS_FULL);
    EXPECT_EQ(rtsrc_float_numerator(bits(0.5f)), 128);
    EXPECT_EQ(rtsrc_float_numerator(bits(-0.25f)), -64);
    EXPECT_EQ(rtsrc_float_numerator(bits(0.7f)), 179);  // 179.2, rounded
    EXPECT_EQ(rtsrc_float_numerator(bits(0.003f)), 1);  // 0.77, rounded up
    EXPECT_EQ(rtsrc_float_numerator(bits(0.001f)), 0);  // 0.26, rounded down
    EXPECT_EQ(rtsrc_float_numerator(bits(1e-30f)), 0);
    // Past full (KPAD clamps, but a game's own scale might not): full.
    EXPECT_EQ(rtsrc_float_numerator(bits(1.5f)), RTHOME_AXIS_FULL);
    EXPECT_EQ(rtsrc_float_numerator(bits(-3e9f)), -RTHOME_AXIS_FULL);
    EXPECT_EQ(rtsrc_float_numerator(0x7F800000u), RTHOME_AXIS_FULL);   // infinity
    EXPECT_EQ(rtsrc_float_numerator(0xFF800000u), -RTHOME_AXIS_FULL);  // minus infinity
    EXPECT_EQ(rtsrc_float_numerator(0x7FC00000u), 0);                  // not a number: rest
    // Every step from -1 to 1 in 1/256ths comes back as itself.
    for (int n = -RTHOME_AXIS_FULL; n <= RTHOME_AXIS_FULL; ++n)
        EXPECT_EQ(rtsrc_float_numerator(bits(static_cast<float>(n) / RTHOME_AXIS_FULL)), n);
}

void TestButtons() {
    const struct {
        std::uint32_t classic, gamecube;
    } map[] = {
        {RTHOME_CL_A, RTSRC_A},         {RTHOME_CL_B, RTSRC_B},       {RTHOME_CL_X, RTSRC_X},
        {RTHOME_CL_Y, RTSRC_Y},         {RTHOME_CL_L, RTSRC_L},       {RTHOME_CL_R, RTSRC_R},
        {RTHOME_CL_ZR, RTSRC_Z},        {RTHOME_CL_PLUS, RTSRC_START}, {RTHOME_CL_UP, RTSRC_UP},
        {RTHOME_CL_DOWN, RTSRC_DOWN},   {RTHOME_CL_LEFT, RTSRC_LEFT}, {RTHOME_CL_RIGHT, RTSRC_RIGHT},
        // ZL is Z too, - is Start too (Grant, 30 Nov).
        {RTHOME_CL_ZL, RTSRC_Z},        {RTHOME_CL_MINUS, RTSRC_START},
        // No GameCube button: dropped.
        {RTHOME_CL_HOME, 0},
    };
    std::uint32_t all_classic = 0, all_gamecube = 0;
    for (const auto& m : map) {
        EXPECT_EQ(classic(m.classic, rest()).buttons, m.gamecube);
        all_classic |= m.classic;
        all_gamecube |= m.gamecube;
    }
    // Every button at once holds L, R, Z and Start: the combo, which a
    // Classic Controller doesn't have, so Start goes (TestNoCombo).
    EXPECT_EQ(classic(all_classic, rest()).buttons, all_gamecube & ~static_cast<std::uint32_t>(RTSRC_START));
    EXPECT_EQ(classic(0, rest()).buttons, 0u);
    // Written as PADStatus' word, high byte first.
    rtsrc_sample s = classic(RTHOME_CL_A | RTHOME_CL_PLUS | RTHOME_CL_ZR, rest());
    std::uint8_t pad[RTSRC_PAD_BYTES];
    std::memset(pad, 0xEE, sizeof(pad));
    rtsrc_encode(&s, pad);
    EXPECT_EQ(pad[0], (RTSRC_A | RTSRC_START | RTSRC_Z) >> 8);
    EXPECT_EQ(pad[1], (RTSRC_A | RTSRC_START | RTSRC_Z) & 0xFFu);
    EXPECT_EQ(pad[RTSRC_PAD_ERR], 0);  // a report, no error
    EXPECT_EQ(pad[8], 0);              // analog A and B at rest
    EXPECT_EQ(pad[9], 0);
    EXPECT_EQ(pad[11], 0);
    for (int k = 2; k < 8; ++k) EXPECT_EQ(pad[k], 0);  // sticks centred, triggers up
}

void TestSticksAndTriggers() {
    // Left stick to the control stick, right stick to the C-stick, full
    // tilt as rthome.c reads a GameCube controller's full tilt (72 and 59).
    rtsrc_sample s = classic(0, axes(1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 0.5f));
    EXPECT_EQ(s.axes[0], RTHOME_AXIS_FULL);
    EXPECT_EQ(s.axes[1], -RTHOME_AXIS_FULL);
    EXPECT_EQ(s.axes[4], RTHOME_AXIS_FULL);
    EXPECT_EQ(s.axes[5], 128);
    std::uint8_t pad[RTSRC_PAD_BYTES];
    rtsrc_encode(&s, pad);
    EXPECT_EQ(static_cast<int8_t>(pad[2]), 72);
    EXPECT_EQ(static_cast<int8_t>(pad[3]), -72);
    EXPECT_EQ(static_cast<int8_t>(pad[4]), -59);
    EXPECT_EQ(static_cast<int8_t>(pad[5]), 59);
    EXPECT_EQ(pad[6], 180);
    EXPECT_EQ(pad[7], 90);
    // A click with no analog travel (a Classic Controller Pro): a full press.
    s = classic(RTHOME_CL_L | RTHOME_CL_R, axes(0, 0, 0, 0, 0, 0.25f));
    rtsrc_encode(&s, pad);
    EXPECT_EQ(pad[6], 180);
    EXPECT_EQ(pad[7], 180);
    // A negative trigger reading (none expected) is rest.
    s = classic(0, axes(0, 0, 0, 0, -0.5f, 0));
    EXPECT_EQ(s.axes[4], 0);
    // The sample read back (rtsrc_decode, rthome's reading) is the one given:
    // within a step of the stick's range, never centred where it wasn't.
    for (int n = -RTHOME_AXIS_FULL; n <= RTHOME_AXIS_FULL; ++n) {
        rtsrc_sample in;
        std::memset(&in, 0, sizeof(in));
        for (int k = 0; k < 4; ++k) in.axes[k] = n;
        in.axes[4] = in.axes[5] = n < 0 ? -n : n;
        rtsrc_encode(&in, pad);
        rtsrc_sample back;
        rtsrc_decode(pad, &back);
        for (int k = 0; k < 6; ++k) {
            // As far from centre or a step further, on the same side.
            const int32_t want = in.axes[k] < 0 ? -in.axes[k] : in.axes[k];
            const int32_t got = back.axes[k] < 0 ? -back.axes[k] : back.axes[k];
            EXPECT_TRUE(got - want >= 0 && got - want <= 5);
            EXPECT_EQ(back.axes[k] < 0, in.axes[k] < 0);
            EXPECT_EQ(back.axes[k] == 0, in.axes[k] == 0);
        }
    }
}

void TestFillsEmptyPorts() {
    rtsrc_classic c = fresh();
    const rtsrc_sample a = classic(RTHOME_CL_A, axes(0.5f, 0, 0, 0, 0, 0));
    EXPECT_EQ(rtsrc_classic_read(&c, 1, 1, &a, 10), RTSRC_ARRIVED);
    EXPECT_EQ(rtsrc_classic_read(&c, 1, 1, &a, 20), RTSRC_REPORT);
    EXPECT_EQ(c.present, 2u);
    EXPECT_EQ(c.taken[1], 2u);
    // The first free port, port 1, though it's on Wii Remote 2; the other
    // ports stay empty.
    Ports ports;
    EXPECT_EQ(rtsrc_classic_fill(&c, ports.b, kGrace, 30, 0, 0u), 1u);
    EXPECT_EQ(c.port[1], 1u);
    EXPECT_EQ(ports.port(0)[RTSRC_PAD_ERR], 0);
    EXPECT_EQ(ports.buttons(0), static_cast<std::uint32_t>(RTSRC_A));
    EXPECT_TRUE(static_cast<int8_t>(ports.port(0)[2]) > 0);
    for (std::uint32_t p : {1u, 2u, 3u}) EXPECT_EQ(ports.port(p)[RTSRC_PAD_ERR], 0xFF);
    EXPECT_EQ(c.filled, 1u);
    // A read with nothing new: the last sample stands.
    EXPECT_EQ(rtsrc_classic_read(&c, 1, 0, nullptr, 50), RTSRC_REPEAT);
    Ports again;
    EXPECT_EQ(rtsrc_classic_fill(&c, again.b, kGrace, 60, 0, 0u), 1u);
    EXPECT_EQ(again.buttons(0), static_cast<std::uint32_t>(RTSRC_A));
}

void TestPlaysBesideAGameCubeController() {
    rtsrc_classic c = fresh();
    const rtsrc_sample b = classic(RTHOME_CL_B, rest());
    rtsrc_classic_read(&c, 0, 1, &b, 10);
    Ports ports;
    // A GameCube controller in port 1 (the console's or the adapter's): its
    // report stays, and the Classic Controller on Wii Remote 1 takes port 2,
    // so both play.
    ports.port(0)[RTSRC_PAD_ERR] = 0;
    ports.port(0)[0] = static_cast<std::uint8_t>(RTSRC_X >> 8);
    EXPECT_EQ(rtsrc_classic_fill(&c, ports.b, kGrace, 20, 0, 0u), 2u);
    EXPECT_EQ(ports.buttons(0), static_cast<std::uint32_t>(RTSRC_X));
    EXPECT_EQ(ports.buttons(1), static_cast<std::uint32_t>(RTSRC_B));
    EXPECT_EQ(c.port[0], 2u);
    // Kept for the session: with port 1 free again it stays in port 2.
    Ports free_now;
    EXPECT_EQ(rtsrc_classic_fill(&c, free_now.b, kGrace, 30, 0, 0u), 2u);
    EXPECT_EQ(free_now.port(0)[RTSRC_PAD_ERR], 0xFF);
    // A GameCube controller plugged into port 2 later comes first; the
    // Classic Controller moves to the lowest free port, port 1.
    Ports taken;
    taken.port(1)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&c, taken.b, kGrace, 40, 0, 0u), 1u);
    EXPECT_EQ(taken.buttons(1), 0u);
    EXPECT_EQ(taken.buttons(0), static_cast<std::uint32_t>(RTSRC_B));
    EXPECT_EQ(c.present, 1u);
    EXPECT_EQ(c.port[0], 1u);
    EXPECT_EQ(c.filled, 3u);
    // Every port taken by GameCube controllers: it waits, still plugged in,
    // and keeps its port for when one is free.
    Ports full;
    for (std::uint32_t p = 0; p < RTSRC_PORTS; ++p) full.port(p)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&c, full.b, kGrace, 50, 0, 0u), 0u);
    EXPECT_EQ(c.port[0], 1u);
    EXPECT_EQ(c.present, 1u);
}

void TestAdapterAfterClassic() {
    // The Classic Controller seen before the adapter's controller came up
    // (the adapter starts after the game's Wii Remotes): it took port 1;
    // once the adapter's controller is there, it moves to port 2 and both
    // play (Dolphin, Mario Kart Wii, 30 Nov: it never played before this).
    rtsrc_classic c = fresh();
    const rtsrc_sample a = classic(RTHOME_CL_A, rest());
    rtsrc_classic_read(&c, 0, 1, &a, 10);
    Ports early;
    EXPECT_EQ(rtsrc_classic_fill(&c, early.b, kGrace, 20, 0, 0u), 1u);
    EXPECT_EQ(c.port[0], 1u);
    Ports later;
    later.port(0)[RTSRC_PAD_ERR] = 0;
    later.port(0)[0] = static_cast<std::uint8_t>(RTSRC_X >> 8);
    EXPECT_EQ(rtsrc_classic_fill(&c, later.b, kGrace, 30, 0, 0u), 2u);
    EXPECT_EQ(later.buttons(0), static_cast<std::uint32_t>(RTSRC_X));
    EXPECT_EQ(later.buttons(1), static_cast<std::uint32_t>(RTSRC_A));
    EXPECT_EQ(c.port[0], 2u);
}

void TestPortsInChannelOrder() {
    rtsrc_classic c = fresh();
    const rtsrc_sample a = classic(RTHOME_CL_A, rest());
    const rtsrc_sample y = classic(RTHOME_CL_Y, rest());
    // Wii Remotes 3 and 1 both have one at the first PADRead, port 2 has a
    // GameCube controller: Wii Remote 1's takes port 1, Wii Remote 3's port 3.
    rtsrc_classic_read(&c, 2, 1, &y, 10);
    rtsrc_classic_read(&c, 0, 1, &a, 11);
    Ports ports;
    ports.port(1)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&c, ports.b, kGrace, 20, 0, 0u), 1u | 4u);
    EXPECT_EQ(ports.buttons(0), static_cast<std::uint32_t>(RTSRC_A));
    EXPECT_EQ(ports.buttons(2), static_cast<std::uint32_t>(RTSRC_Y));
    // Taken off and put back: the same port, though port 2 is free now.
    EXPECT_EQ(rtsrc_classic_read(&c, 2, -1, nullptr, 30), RTSRC_GONE);
    Ports gone;
    EXPECT_EQ(rtsrc_classic_fill(&c, gone.b, kGrace, 31, 0, 0u), 1u);
    EXPECT_EQ(gone.port(2)[RTSRC_PAD_ERR], 0xFF);
    EXPECT_EQ(rtsrc_classic_read(&c, 2, 1, &y, 40), RTSRC_ARRIVED);
    Ports back;
    EXPECT_EQ(rtsrc_classic_fill(&c, back.b, kGrace, 41, 0, 0u), 1u | 4u);
    EXPECT_EQ(back.buttons(2), static_cast<std::uint32_t>(RTSRC_Y));
}

void TestAbsentPortReclaimed() {
    // Wii Remote 1's Classic Controller holds port 1, then is taken off;
    // with GameCube controllers in ports 2 to 4, Wii Remote 2's takes port 1
    // rather than wait for ever, and Wii Remote 1's, put back, finds none
    // free (CodeRabbit CLI).
    rtsrc_classic c = fresh();
    const rtsrc_sample a = classic(RTHOME_CL_A, rest());
    const rtsrc_sample b = classic(RTHOME_CL_B, rest());
    rtsrc_classic_read(&c, 0, 1, &a, 10);
    Ports first;
    EXPECT_EQ(rtsrc_classic_fill(&c, first.b, kGrace, 20, 0, 0u), 1u);
    EXPECT_EQ(rtsrc_classic_read(&c, 0, -1, nullptr, 30), RTSRC_GONE);
    rtsrc_classic_read(&c, 1, 1, &b, 40);
    Ports three;
    for (std::uint32_t p = 1; p < RTSRC_PORTS; ++p) three.port(p)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&c, three.b, kGrace, 50, 0, 0u), 1u);
    EXPECT_EQ(three.buttons(0), static_cast<std::uint32_t>(RTSRC_B));
    EXPECT_EQ(c.port[1], 1u);
    EXPECT_EQ(c.port[0], 0u);
    rtsrc_classic_read(&c, 0, 1, &a, 60);
    Ports again;
    for (std::uint32_t p = 1; p < RTSRC_PORTS; ++p) again.port(p)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&c, again.b, kGrace, 70, 0, 0u), 1u);
    EXPECT_EQ(again.buttons(0), static_cast<std::uint32_t>(RTSRC_B));
    EXPECT_EQ(c.playing, 2u);
}

void TestNoFreePort() {
    rtsrc_classic c = fresh();
    const rtsrc_sample a = classic(RTHOME_CL_A, rest());
    rtsrc_classic_read(&c, 0, 1, &a, 10);
    // Four GameCube controllers: no port for it yet, and none given; it
    // isn't playing (its Wii Remote then stays the game's, pad_hook.c).
    Ports full;
    for (std::uint32_t p = 0; p < RTSRC_PORTS; ++p) full.port(p)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&c, full.b, kGrace, 20, 0, 0u), 0u);
    EXPECT_EQ(c.port[0], 0u);
    EXPECT_EQ(c.playing, 0u);
    for (std::uint32_t p = 0; p < RTSRC_PORTS; ++p) EXPECT_EQ(full.buttons(p), 0u);
    // Port 4 frees up: it takes that one.
    Ports three;
    for (std::uint32_t p = 0; p < 3; ++p) three.port(p)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&c, three.b, kGrace, 30, 0, 0u), 8u);
    EXPECT_EQ(c.port[0], 4u);
    EXPECT_EQ(c.playing, 1u);
    EXPECT_EQ(three.buttons(3), static_cast<std::uint32_t>(RTSRC_A));
}

void TestGoneAndStale() {
    rtsrc_classic c = fresh();
    const rtsrc_sample a = classic(RTHOME_CL_A, rest());
    rtsrc_classic_read(&c, 2, 1, &a, 1000);
    // Taken off (or another device, or no controller): gone at once.
    EXPECT_EQ(rtsrc_classic_read(&c, 2, -1, nullptr, 1010), RTSRC_GONE);
    EXPECT_EQ(c.present, 0u);
    EXPECT_EQ(rtsrc_classic_read(&c, 2, -1, nullptr, 1020), RTSRC_NOTHING);
    EXPECT_EQ(rtsrc_classic_read(&c, 2, 0, nullptr, 1030), RTSRC_NOTHING);
    Ports ports;
    EXPECT_EQ(rtsrc_classic_fill(&c, ports.b, kGrace, 1040, 0, 0u), 0u);
    // The game pauses its Wii Remote reads: past the grace period the
    // buttons let go rather than stay held, but the controller stays
    // plugged in (Mario Kart Wii stops the game for a GameCube controller
    // that goes), until a read says it's gone.
    rtsrc_classic_read(&c, 2, 1, &a, 2000);
    c.hold[2] = RTHOME_CL_MINUS | RTHOME_CL_HOME;  // its raw buttons, as the pad code notes them
    EXPECT_EQ(rtsrc_classic_fill(&c, ports.b, kGrace, 2000 + kGrace - 1, 0, 0u), 1u);
    EXPECT_EQ(ports.buttons(0), static_cast<std::uint32_t>(RTSRC_A));
    EXPECT_EQ(c.hold[2], static_cast<std::uint32_t>(RTHOME_CL_MINUS | RTHOME_CL_HOME));
    Ports later;
    EXPECT_EQ(rtsrc_classic_fill(&c, later.b, kGrace, 2000 + 50 * kGrace, 0, 0u), 1u);
    for (int k = 0; k < static_cast<int>(RTSRC_PAD_BYTES); ++k) EXPECT_EQ(later.port(0)[k], 0);
    // Its raw buttons go with the sample, so the clock wrapping back to
    // its last sample's time can't bring its -, + or HOME back (CodeRabbit
    // on #670).
    EXPECT_EQ(c.hold[2], 0u);
    {
        // The same with every port taken (no port to play in): cleared all
        // the same, so a port freed after the clock wraps back to the old
        // sample's time gets nothing pressed (CodeRabbit on #670).
        rtsrc_classic f = fresh();
        rtsrc_classic_read(&f, 0, 1, &a, 5000);
        f.hold[0] = RTHOME_CL_MINUS | RTHOME_CL_HOME;
        Ports full;
        for (std::uint32_t p = 0; p < RTSRC_PORTS; ++p) full.port(p)[RTSRC_PAD_ERR] = 0;
        EXPECT_EQ(rtsrc_classic_fill(&f, full.b, kGrace, 5000 + kGrace, 0, 0u), 0u);
        EXPECT_EQ(f.hold[0], 0u);
        Ports freed;
        EXPECT_EQ(rtsrc_classic_fill(&f, freed.b, kGrace, 5000, 0, 0u), 1u);  // the clock back at the sample's time
        EXPECT_EQ(freed.buttons(0), 0u);
    }
    EXPECT_EQ(c.present, 4u);
    // A new sample: its buttons again.
    rtsrc_classic_read(&c, 2, 1, &a, 9000);
    Ports back;
    EXPECT_EQ(rtsrc_classic_fill(&c, back.b, kGrace, 9001, 0, 0u), 1u);
    EXPECT_EQ(back.buttons(0), static_cast<std::uint32_t>(RTSRC_A));
    EXPECT_EQ(rtsrc_classic_read(&c, 2, -1, nullptr, 9002), RTSRC_GONE);
    // The time base's low word wrapping between two samples changes nothing
    // (Wii Remote 4's takes port 2: port 1 stays Wii Remote 3's).
    rtsrc_classic_read(&c, 3, 1, &a, 0xFFFFFFF0u);
    Ports wrapped;
    EXPECT_EQ(rtsrc_classic_fill(&c, wrapped.b, kGrace, 0x20u, 0, 0u), 2u);
    EXPECT_EQ(wrapped.buttons(1), static_cast<std::uint32_t>(RTSRC_A));
    // No such channel.
    EXPECT_EQ(rtsrc_classic_read(&c, 4, 1, &a, 10), RTSRC_NOTHING);
    EXPECT_EQ(c.present, 8u);
}

// (Its data format moved to slot ownership: tests/rtslot_wpad_tests.cpp.)

}  // namespace

void TestNoCombo() {
    // L, R, Z and Start together never reach the port (the HOME Menu and
    // the way back are HOME's on a Classic Controller): Start goes, by
    // either of its buttons and either Z.
    const std::uint32_t lrz = RTSRC_L | RTSRC_R | RTSRC_Z;
    EXPECT_EQ(classic(RTHOME_CL_L | RTHOME_CL_R | RTHOME_CL_ZR | RTHOME_CL_PLUS, rest()).buttons, lrz);
    EXPECT_EQ(classic(RTHOME_CL_L | RTHOME_CL_R | RTHOME_CL_ZL | RTHOME_CL_MINUS, rest()).buttons, lrz);
    // Any three of them stay as they are.
    EXPECT_EQ(classic(RTHOME_CL_L | RTHOME_CL_R | RTHOME_CL_PLUS, rest()).buttons,
              static_cast<std::uint32_t>(RTSRC_L | RTSRC_R | RTSRC_START));
    EXPECT_EQ(classic(RTHOME_CL_R | RTHOME_CL_ZR | RTHOME_CL_PLUS, rest()).buttons,
              static_cast<std::uint32_t>(RTSRC_R | RTSRC_Z | RTSRC_START));
}

void TestHomeAsk() {
    // A Classic Controller's HOME starts the HOME Menu's stand-in at once on
    // its own channel, carrying its port's status, with the buttons held at
    // the press ignored until let go.
    rthome h;
    std::memset(&h, 0, sizeof(h));
    h.press = 50;
    h.wait = 1000;
    h.linger = 100;
    h.channel = RTHOME_NO_CHANNEL;
    std::uint8_t pad[RTSRC_PAD_BYTES] = {};
    pad[0] = static_cast<std::uint8_t>((RTSRC_START | RTSRC_A) >> 8);  // HOME held, as Start, and A
    EXPECT_EQ(rthome_ask(&h, 4, 0, pad, RTSRC_START, 10), 0);  // no such channel
    EXPECT_EQ(rthome_ask(&h, 2, 1, pad, RTSRC_START | RTSRC_A, 10), 1);
    EXPECT_EQ(h.phase, static_cast<std::uint32_t>(RTHOME_PRESSING));
    EXPECT_EQ(h.channel, 2u);
    EXPECT_EQ(h.port, 1u);
    EXPECT_EQ(h.stale, static_cast<std::uint32_t>(RTSRC_START | RTSRC_A));
    EXPECT_EQ(h.pad[0], pad[0]);
    EXPECT_EQ(rthome_stand_in(&h, 20), 2u);
    // One at a time: another ask while it is up changes nothing.
    EXPECT_EQ(rthome_ask(&h, 0, 0, pad, 0, 30), 0);
    EXPECT_EQ(h.channel, 2u);
    // Stale buttons not held at the press aren't kept stale.
    rthome other;
    std::memset(&other, 0, sizeof(other));
    std::uint8_t start_only[RTSRC_PAD_BYTES] = {};
    start_only[0] = static_cast<std::uint8_t>(RTSRC_START >> 8);
    EXPECT_EQ(rthome_ask(&other, 0, 3, start_only, RTSRC_START | RTSRC_A, 10), 1);
    EXPECT_EQ(other.stale, static_cast<std::uint32_t>(RTSRC_START));
}

void TestHomeOnlyNoCombo() {
    // Leaving a game set to HOME only: a GameCube controller's combo never
    // starts the HOME Menu, however long it's held, even where the time
    // base has wrapped round to just short of when it began.
    Ports held;
    held.port(0)[RTSRC_PAD_ERR] = 0;
    held.port(0)[0] = static_cast<std::uint8_t>(RTSRC_COMBO >> 8);
    held.port(0)[1] = static_cast<std::uint8_t>(RTSRC_COMBO & 0xFF);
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
    // An ordinary hold time starts it (the setup reaches the combo).
    rthome timed = fresh_home(100);
    rthome_pads_own(&timed, held.b, 10, 0u, 0u);
    rthome_pads_own(&timed, held.b, 200, 0u, 0u);
    EXPECT_EQ(timed.phase != static_cast<std::uint32_t>(RTHOME_IDLE), true);
    // No combo: not after a long hold, nor at the wrap's last tick.
    rthome never = fresh_home(RTHOME_NO_COMBO);
    rthome_pads_own(&never, held.b, 10, 0u, 0u);
    rthome_pads_own(&never, held.b, 200000, 0u, 0u);
    rthome_pads_own(&never, held.b, 9, 0u, 0u);  // 9 - 10 wraps to 0xFFFFFFFF
    EXPECT_EQ(never.phase, static_cast<std::uint32_t>(RTHOME_IDLE));
}

// A WPAD report (WPADCLStatus) with a Classic Controller: buttons, the
// left and right sticks' x and y, the analog L and R.
struct Report {
    std::uint8_t b[RTSRC_RAW_BYTES + 2] = {};
    Report(std::uint32_t hold = 0, int lx = 0, int ly = 0, int rx = 0, int ry = 0, int lt = 0, int rt = 0) {
        b[RTSRC_RAW_DEVICE] = RTSRC_RAW_CLASSIC;
        put(RTSRC_RAW_CL, static_cast<int>(hold));
        put(RTSRC_RAW_CL + 2, lx);
        put(RTSRC_RAW_CL + 4, ly);
        put(RTSRC_RAW_CL + 6, rx);
        put(RTSRC_RAW_CL + 8, ry);
        b[RTSRC_RAW_CL + 10] = static_cast<std::uint8_t>(lt);
        b[RTSRC_RAW_CL + 11] = static_cast<std::uint8_t>(rt);
    }
    void put(std::uint32_t at, int v) {
        b[at] = static_cast<std::uint8_t>((v >> 8) & 0xFF);
        b[at + 1] = static_cast<std::uint8_t>(v & 0xFF);
    }
};

// The PADStatus a report gives (rtsrc_classic_raw, then rtsrc_encode).
static void Encoded(const Report& r, std::uint8_t pad[RTSRC_PAD_BYTES]) {
    rtsrc_sample s{};
    std::uint32_t hold = 0;
    for (unsigned k = 0; k < RTSRC_PAD_BYTES; ++k) pad[k] = 0;
    ASSERT_EQ(rtsrc_classic_raw(r.b, &s, &hold), 1);
    rtsrc_encode(&s, pad);
}

void TestRawAsKpadReadsIt() {
    // Each reading taken from WPAD comes out as the game's own KPAD read of
    // the same Classic Controller gave it (Dolphin, Mario Kart Wii, 30 Nov:
    // WPAD's raw value beside KPAD's, both as port 1's PADStatus).
    std::uint8_t pad[RTSRC_PAD_BYTES];
    const struct {
        int raw;
        int control, cstick;  // the bytes KPAD's reading gave
    } sticks[] = {{496, 72, 59}, {-512, -72, -59}, {368, 72, 59}, {256, 59, 49}, {128, 27, 24}, {48, 0, 0}, {0, 0, 0}};
    for (const auto& k : sticks) {
        Encoded(Report(0, k.raw, 0, 0, 0), pad);
        EXPECT_EQ(static_cast<int8_t>(pad[2]), k.control);
        Encoded(Report(0, 0, k.raw, 0, 0), pad);
        EXPECT_EQ(static_cast<int8_t>(pad[3]), k.control);
        Encoded(Report(0, 0, 0, k.raw, 0), pad);
        EXPECT_EQ(static_cast<int8_t>(pad[4]), k.cstick);
        Encoded(Report(0, 0, 0, 0, k.raw), pad);
        EXPECT_EQ(static_cast<int8_t>(pad[5]), k.cstick);
    }
    // A diagonal is kept inside the circle: 352 each way read as 54 each.
    Encoded(Report(0, 352, 352), pad);
    EXPECT_EQ(static_cast<int8_t>(pad[2]), 54);
    EXPECT_EQ(static_cast<int8_t>(pad[3]), 54);
    // Just past full with a step to the side, 308 and 61 (256 and 1), is
    // kept inside the circle too, and full alone stays full (CodeRabbit on
    // #680: the root rounded down had left it outside).
    {
        rtsrc_sample edge{};
        std::uint32_t edge_hold = 0;
        ASSERT_EQ(rtsrc_classic_raw(Report(0, 308, 61).b, &edge, &edge_hold), 1);
        EXPECT_TRUE(edge.axes[0] * edge.axes[0] + edge.axes[1] * edge.axes[1] <= RTHOME_AXIS_FULL * RTHOME_AXIS_FULL);
        ASSERT_EQ(rtsrc_classic_raw(Report(0, 308, 0).b, &edge, &edge_hold), 1);
        EXPECT_EQ(edge.axes[0], RTHOME_AXIS_FULL);
        EXPECT_EQ(edge.axes[1], 0);
    }
    // The analog triggers: 248 full (180), 128 at 118, 64 at 41, 20 at rest.
    const struct {
        int raw, byte;
    } triggers[] = {{248, 180}, {128, 118}, {64, 41}, {20, 0}};
    for (const auto& k : triggers) {
        Encoded(Report(0, 0, 0, 0, 0, k.raw, k.raw), pad);
        EXPECT_EQ(pad[6], k.byte);
        EXPECT_EQ(pad[7], k.byte);
    }
    // Buttons as the KPAD read's (TestButtons), the combo's Start dropped.
    rtsrc_sample s{};
    std::uint32_t hold = 0;
    ASSERT_EQ(rtsrc_classic_raw(Report(RTHOME_CL_A | RTHOME_CL_ZL | RTHOME_CL_MINUS | RTHOME_CL_HOME).b, &s, &hold), 1);
    EXPECT_EQ(s.buttons, static_cast<std::uint32_t>(RTSRC_A | RTSRC_Z | RTSRC_START));
    EXPECT_EQ(hold, static_cast<std::uint32_t>(RTHOME_CL_A | RTHOME_CL_ZL | RTHOME_CL_MINUS | RTHOME_CL_HOME));
    ASSERT_EQ(rtsrc_classic_raw(Report(RTHOME_CL_L | RTHOME_CL_R | RTHOME_CL_ZR | RTHOME_CL_PLUS).b, &s, &hold), 1);
    EXPECT_EQ(s.buttons, static_cast<std::uint32_t>(RTSRC_L | RTSRC_R | RTSRC_Z));
}

void TestRawDevices() {
    rtsrc_sample s;
    std::uint32_t hold = 0;
    Report r(RTHOME_CL_A);
    // No controller: gone; a bare Wii Remote or a Nunchuk: gone.
    r.b[RTSRC_RAW_ERROR] = 0xFF;
    EXPECT_EQ(rtsrc_classic_raw(r.b, &s, &hold), -1);
    r.b[RTSRC_RAW_ERROR] = 0;
    r.b[RTSRC_RAW_DEVICE] = 0;
    EXPECT_EQ(rtsrc_classic_raw(r.b, &s, &hold), -1);
    r.b[RTSRC_RAW_DEVICE] = 1;
    EXPECT_EQ(rtsrc_classic_raw(r.b, &s, &hold), -1);
    // A device WPAD is still working out, or a report with another error
    // (busy: Dolphin showed one): nothing new.
    r.b[RTSRC_RAW_DEVICE] = 253;
    EXPECT_EQ(rtsrc_classic_raw(r.b, &s, &hold), 0);
    r.b[RTSRC_RAW_DEVICE] = RTSRC_RAW_CLASSIC;
    r.b[RTSRC_RAW_ERROR] = 0xFE;
    EXPECT_EQ(rtsrc_classic_raw(r.b, &s, &hold), 0);
    // Such an error with any device byte (stale or unwritten then) is
    // nothing new, not a Classic Controller taken off (CodeRabbit CLI).
    r.b[RTSRC_RAW_DEVICE] = 0;
    EXPECT_EQ(rtsrc_classic_raw(r.b, &s, &hold), 0);
}

void TestWiiRemoteNumbers() {
    // The Wii Remote choices: a Classic Controller's own number first; a
    // GameCube controller keeps its port's (Grant, 30 Nov), the Classic
    // Controller then takes the lowest free; never a real Wii Remote's.
    rtsrc_classic c = fresh();
    const rtsrc_sample a = classic(RTHOME_CL_A, rest());
    rtsrc_classic_read(&c, 2, 1, &a, 10);
    Ports none;
    EXPECT_EQ(rtsrc_classic_fill(&c, none.b, kGrace, 20, 1, 0u), 4u);  // its own: Wii Remote 3
    EXPECT_EQ(c.port[2], 3u);
    rtsrc_classic d = fresh();
    rtsrc_classic_read(&d, 0, 1, &a, 10);
    Ports gc;
    gc.port(0)[RTSRC_PAD_ERR] = 0;  // a GameCube controller in port 1 is player 1
    EXPECT_EQ(rtsrc_classic_fill(&d, gc.b, kGrace, 20, 1, 0u), 2u);
    EXPECT_EQ(d.port[0], 2u);
    // A real Wii Remote on number 2: the Classic Controller moves to 3. A
    // fresh status, so only the real Wii Remote keeps it off 2 (CodeRabbit
    // on #670: the first fill had left 2 looking taken).
    Ports gc2;
    gc2.port(0)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&d, gc2.b, kGrace, 30, 1, 2u), 4u);
    EXPECT_EQ(d.port[0], 3u);
    // Two Classic Controllers in the same read, on Wii Remotes 1 and 2, with
    // a GameCube controller as player 1: Wii Remote 2's keeps its own 2, and
    // Wii Remote 1's takes 3, not 2 (CodeRabbit on #670).
    rtsrc_classic e = fresh();
    rtsrc_classic_read(&e, 0, 1, &a, 10);
    rtsrc_classic_read(&e, 1, 1, &a, 10);
    Ports gc3;
    gc3.port(0)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&e, gc3.b, kGrace, 20, 1, 0u), 6u);
    EXPECT_EQ(e.port[1], 2u);
    EXPECT_EQ(e.port[0], 3u);
    // The GameCube controller choice has no own numbers: the lowest free, in
    // channel order.
    rtsrc_classic f = fresh();
    rtsrc_classic_read(&f, 0, 1, &a, 10);
    rtsrc_classic_read(&f, 1, 1, &a, 10);
    Ports gc4;
    gc4.port(0)[RTSRC_PAD_ERR] = 0;
    EXPECT_EQ(rtsrc_classic_fill(&f, gc4.b, kGrace, 20, 0, 0u), 6u);
    EXPECT_EQ(f.port[0], 2u);
    EXPECT_EQ(f.port[1], 3u);
}

// The other way (rtsrc_classic_put): a stand-in's sticks and triggers put in
// a raw Classic Controller report read back as they were, within one step
// (Mario Kart Wii reads a Classic Controller's sticks from its raw reports,
// KPADGetUnifiedWpadStatus; console, 12 Dec: a DualSense's steering was
// dead there with the buttons alone). The buttons stay as they were.
static void TestRawPutReadsBack() {
    const std::int32_t cases[][6] = {
        {0, 0, 0, 0, 0, 0},
        {RTHOME_AXIS_FULL, 0, 0, -RTHOME_AXIS_FULL, 0, 0},
        {-RTHOME_AXIS_FULL / 2, RTHOME_AXIS_FULL / 2, 100, -37, RTHOME_AXIS_FULL, 64},  // inside the circle KPAD keeps a pair in
        {1, -1, 181, -181, 1, RTHOME_AXIS_FULL},
    };
    for (const auto& axes : cases) {
        Report r(RTHOME_CL_A | RTHOME_CL_ZR);
        rtsrc_classic_put(r.b + RTSRC_RAW_CL, axes);
        rtsrc_sample s{};
        std::uint32_t hold = 0;
        ASSERT_EQ(rtsrc_classic_raw(r.b, &s, &hold), 1);
        EXPECT_EQ(hold, static_cast<std::uint32_t>(RTHOME_CL_A | RTHOME_CL_ZR));
        for (unsigned k = 0; k < 6; ++k) {
            const std::int32_t d = s.axes[k] - axes[k];
            EXPECT_TRUE(d >= -1 && d <= 1);
            EXPECT_EQ(s.axes[k] == 0, axes[k] == 0);  // at rest exactly when it was
        }
    }
    // Full left and up: the raw values KPAD reads as full (308 from the
    // centre, a trigger at 180).
    const std::int32_t full[6] = {-RTHOME_AXIS_FULL, RTHOME_AXIS_FULL, 0, 0, RTHOME_AXIS_FULL, 0};
    Report f;
    rtsrc_classic_put(f.b + RTSRC_RAW_CL, full);
    EXPECT_EQ(static_cast<std::int16_t>((f.b[RTSRC_RAW_CL + 2] << 8) | f.b[RTSRC_RAW_CL + 3]), -308);
    EXPECT_EQ(static_cast<std::int16_t>((f.b[RTSRC_RAW_CL + 4] << 8) | f.b[RTSRC_RAW_CL + 5]), 308);
    EXPECT_EQ(static_cast<int>(f.b[RTSRC_RAW_CL + 10]), 180);
    // A corner past the circle (a USB pad's stick pushed into it): read back
    // on the circle's edge, the same direction, as KPAD keeps a pair.
    const std::int32_t corner[6] = {RTHOME_AXIS_FULL, -RTHOME_AXIS_FULL, 0, 0, 0, 0};
    Report k;
    rtsrc_classic_put(k.b + RTSRC_RAW_CL, corner);
    rtsrc_sample back{};
    std::uint32_t back_hold = 0;
    ASSERT_EQ(rtsrc_classic_raw(k.b, &back, &back_hold), 1);
    EXPECT_EQ(back.axes[0], 180);
    EXPECT_EQ(back.axes[1], -180);
}

int main() {
    TestFloats();
    TestButtons();
    TestSticksAndTriggers();
    TestFillsEmptyPorts();
    TestPlaysBesideAGameCubeController();
    TestAdapterAfterClassic();
    TestPortsInChannelOrder();
    TestAbsentPortReclaimed();
    TestWiiRemoteNumbers();
    TestNoFreePort();
    TestNoCombo();
    TestHomeAsk();
    TestHomeOnlyNoCombo();
    TestRawAsKpadReadsIt();
    TestRawPutReadsBack();
    TestRawDevices();
    TestGoneAndStale();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "rtsrc classic tests passed" << std::endl;
    return 0;
}

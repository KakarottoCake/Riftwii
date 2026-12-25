// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// GameCube controllers as Classic Controllers (runtime/rtgcwii.h, #587):
// a controller in port N stands in on channel N-1 while it's plugged in,
// a short gap doesn't unplug it, a real controller on the channel wins and
// the stand-in comes back after it, the game's connect callback hears of
// each change once, and the buttons and sticks follow #587's default
// layout. Also the HOME Menu's stand-in taking the player's own channel.
#include <cstdint>
#include <cstring>
#include <iostream>

extern "C" {
#include "rtgcad.h"
#include "rtgcwii.h"
#include "rthome.h"
#include "rtshot.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto expect_a_ = (a); const auto expect_b_ = (b); if (expect_a_ != expect_b_) { std::cerr << "FAILED: " #a " == " #b " (" << expect_a_ << " != " << expect_b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

constexpr std::uint32_t kGcA = 0x0100;
constexpr std::uint32_t kGcB = 0x0200;
constexpr std::uint32_t kGcZ = 0x0010;
constexpr std::uint32_t kGcStart = 0x1000;
constexpr std::uint32_t kGcCombo = 0x1070;  // Start, L, R, Z
constexpr std::uint32_t kGrace = 300;        // ticks (1 a millisecond here)

// Four PADStatus entries; a port with no controller reports error -1.
struct Pads {
    std::uint8_t s[48];
    Pads() {
        std::memset(s, 0, sizeof(s));
        for (int i = 0; i < 4; ++i) s[i * 12 + 10] = 0xFF;
    }
    void plug(int port, std::uint32_t buttons = 0, std::int8_t stick_x = 0) {
        std::uint8_t* p = s + port * 12;
        p[0] = static_cast<std::uint8_t>(buttons >> 8);
        p[1] = static_cast<std::uint8_t>(buttons);
        p[2] = static_cast<std::uint8_t>(stick_x);
        p[10] = 0;
    }
    void unplug(int port) { s[port * 12 + 10] = 0xFF; }
};

rtgcwii fresh() {
    rtgcwii w;
    std::memset(&w, 0, sizeof(w));
    w.slot.grace = kGrace;
    return w;
}

void TestComesAndGoes() {
    rtgcwii w = fresh();
    Pads pads;
    std::uint32_t leave = 0, join = 0;
    rtgcwii_pads(&w, pads.s, 1000);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 0u);

    // Port 2 plugged in: channel 1 (port N is channel N-1), told once.
    pads.plug(1);
    rtgcwii_pads(&w, pads.s, 1016);
    EXPECT_EQ(rtgcwii_on(&w, 1), 1);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 2u);
    EXPECT_EQ(leave, 0u);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 0u);

    // A dropped report or two: still there.
    pads.unplug(1);
    rtgcwii_pads(&w, pads.s, 1100);
    EXPECT_EQ(rtgcwii_on(&w, 1), 1);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(leave, 0u);
    // Back before the grace period ended: nothing to tell.
    pads.plug(1);
    rtgcwii_pads(&w, pads.s, 1200);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(leave | join, 0u);

    // Unplugged for longer: gone, told once.
    pads.unplug(1);
    rtgcwii_pads(&w, pads.s, 1300);
    rtgcwii_pads(&w, pads.s, 1300 + kGrace);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(leave, 2u);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(leave, 0u);
}

void TestRealControllerWins() {
    rtgcwii w = fresh();
    Pads pads;
    std::uint32_t leave = 0, join = 0;
    pads.plug(0);
    rtgcwii_pads(&w, pads.s, 1000);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 1u);

    // A real Wii Remote on channel 0: the stand-in steps aside, and the
    // game isn't told the channel's controller left (it has one there).
    rtgcwii_probed(&w, 0, 0);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(leave | join, 0u);
    // A busy answer changes nothing.
    rtgcwii_probed(&w, 0, -2);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);

    // The Wii Remote turned off (the game's library told the game): the
    // stand-in is back and announced afresh.
    rtgcwii_probed(&w, 0, -1);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 1u);
}

void TestButtonsAndSticks() {
    rtgcwii w = fresh();
    Pads pads;
    std::uint32_t hold = 0, trig = 0, release = 0;
    std::int32_t axes[6];
    // Plugged in with A already held: held, not newly pressed.
    pads.plug(0, kGcA, 72);
    rtgcwii_pads(&w, pads.s, 1000);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_A);
    EXPECT_EQ(trig, 0u);
    EXPECT_EQ(axes[0], RTHOME_AXIS_FULL);  // full tilt right
    EXPECT_EQ(axes[1], 0);

    // B and Z pressed, A let go: Start is +, Z is ZR (#587's layout).
    pads.plug(0, kGcB | kGcZ | kGcStart);
    rtgcwii_pads(&w, pads.s, 1016);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_B | RTHOME_CL_ZR | RTHOME_CL_PLUS);
    EXPECT_EQ(trig, RTHOME_CL_B | RTHOME_CL_ZR | RTHOME_CL_PLUS);
    EXPECT_EQ(release, RTHOME_CL_A);
    // A second read before the next PADRead: the same words (a game may
    // read twice a frame and must still see the press).
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(trig, RTHOME_CL_B | RTHOME_CL_ZR | RTHOME_CL_PLUS);

    // A channel without the stand-in reads nothing.
    rtgcwii_classic(&w, 3, &hold, &trig, &release, axes);
    EXPECT_EQ(hold | trig | release, 0u);
}

// A USB pad's buttons beyond a GameCube controller's (rtgcwii.extra, from
// gcad_pad.extra) by name and position, as a Wii U Pro Controller's: with
// its shoulders known, L, R, ZL and ZR are its own (the GameCube L, R and Z
// left out) and the analog L and R follow L and R; - and HOME either way;
// a dropped report keeps them; the game's padding byte is never read.
void TestUsbExtraButtons() {
    constexpr std::uint32_t kGcL = 0x0040, kGcR = 0x0020;
    rtgcwii w = fresh();
    Pads pads;
    std::uint32_t hold = 0, trig = 0, release = 0;
    std::int32_t axes[6];
    // A Switch Pro with ZL, ZR and R held: the GameCube status has L, R
    // and Z (ZL and ZR all the way, R as Z), the extras ZL, ZR and R.
    pads.plug(0, kGcL | kGcR | kGcZ | kGcA);
    pads.s[6] = pads.s[7] = 255;  // the GameCube L and R all the way
    w.extra[0] = GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_ZL | GCAD_EXTRA_ZR | GCAD_EXTRA_R;
    rtgcwii_pads(&w, pads.s, 1000);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_A | RTHOME_CL_ZL | RTHOME_CL_ZR | RTHOME_CL_R);
    EXPECT_EQ(axes[4], 0);                 // L not held: its analog at rest
    EXPECT_EQ(axes[5], RTHOME_AXIS_FULL);  // R held: all the way
    // A dropped report within grace: the same buttons, extras included.
    pads.unplug(0);
    w.extra[0] = 0;
    rtgcwii_pads(&w, pads.s, 1016);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_A | RTHOME_CL_ZL | RTHOME_CL_ZR | RTHOME_CL_R);
    // - and L.
    pads.plug(0);
    pads.s[6] = pads.s[7] = 0;
    w.extra[0] = GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_L | GCAD_EXTRA_MINUS;
    rtgcwii_pads(&w, pads.s, 1032);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_L | RTHOME_CL_MINUS);
    EXPECT_EQ(axes[4], RTHOME_AXIS_FULL);
    // An Xbox 360 pad's Guide: the combo in the GameCube status (for the
    // way back), HOME alone as a Classic Controller.
    pads.plug(0, kGcCombo);
    w.extra[0] = GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HOME;
    rtgcwii_pads(&w, pads.s, 1048);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_HOME);
    // A Switch Pro's HOME adds no combo: + held with it stays +.
    pads.plug(0, kGcStart);
    w.extra[0] = GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HOME;
    rtgcwii_pads(&w, pads.s, 1052);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_HOME | RTHOME_CL_PLUS);
    // A pad whose shoulders aren't known (a controller.ini without RiftWii's
    // keys): the GameCube shape, Z as ZR, and its Power button as -.
    pads.plug(0, kGcL | kGcZ);
    w.extra[0] = GCAD_EXTRA_MINUS;
    rtgcwii_pads(&w, pads.s, 1064);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_L | RTHOME_CL_ZR | RTHOME_CL_MINUS);
    // A GameCube controller: whatever the game left in the PADStatus' spare
    // byte, no extras.
    pads.plug(1, kGcB);
    pads.s[12 + 11] = 0xFF;
    rtgcwii_pads(&w, pads.s, 1080);
    rtgcwii_classic(&w, 1, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_B);
    // With a layout on (a player's own file on Default reaches a USB pad
    // too): the table maps the GameCube buttons, and - and HOME stay the
    // pad's own, so the HOME Menu still opens (CodeRabbit CLI).
    w.shape.layout_on = 1;
    w.shape.layout[8] = RTHOME_CL_X;  // A presses X
    pads.plug(0, kGcA);
    w.extra[0] = GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_MINUS | GCAD_EXTRA_HOME;
    rtgcwii_pads(&w, pads.s, 1100);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_X | RTHOME_CL_MINUS | RTHOME_CL_HOME);
    // Its shoulders stay its own too: the top L (no GameCube button) and R
    // (the GameCube Z here) aren't the layout's (CodeRabbit CLI).
    w.shape.layout[4] = RTHOME_CL_A;  // Z presses A
    pads.plug(0, kGcA | kGcZ);
    w.extra[0] = GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_L | GCAD_EXTRA_R;
    rtgcwii_pads(&w, pads.s, 1116);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_X | RTHOME_CL_L | RTHOME_CL_R);
    w.shape.layout[4] = 0;
    w.shape.layout_on = 0;
    w.extra[0] = 0;
    // Connected only: no extras either.
    rtgcwii quiet = fresh();
    quiet.slot.inputless = 1;
    quiet.extra[0] = GCAD_EXTRA_HOME | GCAD_EXTRA_MINUS;
    pads.plug(0);
    rtgcwii_pads(&quiet, pads.s, 2000);
    rtgcwii_classic(&quiet, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, 0u);
}

// "Connected only" (a pack does the controls): the controller still comes
// and goes and the game is told so, but the stand-in's input stays at rest,
// and a Wii Remote seen on the channel (the pack's own answers) doesn't
// take it back.
void TestConnectedOnly() {
    rtgcwii w = fresh();
    w.slot.inputless = 1;
    Pads pads;
    std::uint32_t leave = 0, join = 0, hold = 0, trig = 0, release = 0;
    std::int32_t axes[6];
    pads.plug(0, kGcA | kGcB, 72);
    rtgcwii_pads(&w, pads.s, 1000);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 1u);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold | trig | release, 0u);
    EXPECT_EQ(axes[0], 0);  // the stick at rest, though tilted
    // The pack answering WPADProbe, or filling KPAD: still the stand-in's.
    rtgcwii_probed(&w, 0, 0);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    rtgcwii_kpad_read(&w, 0, 2, RTGCWII_NO_ERROR, 1010);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(leave | join, 0u);
    // Unplugged: gone, as usual.
    pads.unplug(0);
    rtgcwii_pads(&w, pads.s, 1000 + kGrace + 1);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(leave, 1u);
    // A real Wii Remote found on a slot with no GameCube controller behind
    // it keeps that slot: a GameCube controller plugged in there later
    // doesn't take it (CodeRabbit CLI).
    rtgcwii_probed(&w, 1, 0);
    pads.plug(1, kGcA, 72);
    rtgcwii_pads(&w, pads.s, 1000 + kGrace + 2);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    // That Wii Remote found again: its count of empty reads starts over
    // (fork #25), so a later empty read doesn't end a run the probe broke.
    w.slot.empty_since[1] = 1001;
    w.slot.empty_reads[1] = 5;
    rtgcwii_probed(&w, 1, 0);
    EXPECT_EQ(w.slot.empty_since[1], 0u);
    EXPECT_EQ(w.slot.empty_reads[1], 0u);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
}

// The HOME Menu's stand-in on a port that already has a permanent one
// takes that port's channel, not a free one.
void TestHomeOnOwnChannel() {
    rthome h;
    std::memset(&h, 0, sizeof(h));
    h.hold = 100;
    h.press = 50;
    h.wait = 1000;
    h.linger = 100;
    h.channel = RTHOME_NO_CHANNEL;
    h.selected = RTHOME_NO_SELECTION;
    // Every channel probed, 0 and 1 free.
    for (std::uint32_t c = 0; c < 4; ++c) rthome_probed(&h, c, c < 2 ? -1 : 0);
    Pads pads;
    pads.plug(1, kGcCombo);
    rthome_pads_own(&h, pads.s, 1000, 1u << 1, 0u);  // port 2's controller stands in on channel 1
    rthome_pads_own(&h, pads.s, 1200, 1u << 1, 0u);
    EXPECT_EQ(rthome_stand_in(&h, 1200), 1u);
}

// Default's USB pads play numbers apart from their ports
// (rthome_pads_map): the combo on a USB pad's port starts the HOME Menu on
// the number that pad plays, even with real Wii Remotes on all the others;
// on a port with no USB pad (the adapter's controller) never on a player's.
void TestHomeOnUsbPadsNumber() {
    const auto fresh_home = [] {
        rthome h;
        std::memset(&h, 0, sizeof(h));
        h.hold = 100;
        h.press = 50;
        h.wait = 1000;
        h.linger = 100;
        h.channel = RTHOME_NO_CHANNEL;
        h.selected = RTHOME_NO_SELECTION;
        // Every channel probed: real Wii Remotes on 0, 2 and 3.
        for (std::uint32_t c = 0; c < 4; ++c) rthome_probed(&h, c, c == 1 ? -1 : 0);
        return h;
    };
    const std::uint32_t real = (1u << 0) | (1u << 2) | (1u << 3);
    const std::uint32_t map = 0xFFF1u;  // port 1's USB pad plays number 2
    rthome h = fresh_home();
    Pads pads;
    pads.plug(0, kGcCombo);
    rthome_pads_map(&h, pads.s, 1000, 1u << 1, real, map);
    rthome_pads_map(&h, pads.s, 1200, 1u << 1, real, map);
    EXPECT_EQ(rthome_stand_in(&h, 1200), 1u);
    // The same combo on the adapter's port 4: no number of its own, and
    // every other is a player's.
    rthome a = fresh_home();
    Pads adapter;
    adapter.plug(3, kGcCombo);
    rthome_pads_map(&a, adapter.s, 1000, 1u << 1, real, map);
    rthome_pads_map(&a, adapter.s, 1200, 1u << 1, real, map);
    EXPECT_EQ(rthome_stand_in(&a, 1200), RTHOME_NO_CHANNEL);
}

// A port marked RTHOME_PORT_NO_COMBO (a USB pad whose own HOME opens the
// HOME Menu, pad_home_check): its combo starts nothing, however long it's
// held; the same combo on another port still does.
void TestHomeComboSkipsOwnHome() {
    const auto fresh_home = [] {
        rthome h;
        std::memset(&h, 0, sizeof(h));
        h.hold = 100;
        h.press = 50;
        h.wait = 1000;
        h.linger = 100;
        h.channel = RTHOME_NO_CHANNEL;
        h.selected = RTHOME_NO_SELECTION;
        for (std::uint32_t c = 0; c < 4; ++c) rthome_probed(&h, c, -1);
        return h;
    };
    // Port 0's USB pad plays number 1 and has its own HOME; port 1 is the
    // adapter's GameCube controller, with no number of its own.
    const std::uint32_t map = 0xFFF0u | RTHOME_PORT_NO_COMBO;
    rthome h = fresh_home();
    Pads pads;
    pads.plug(0, kGcCombo);
    rthome_pads_map(&h, pads.s, 1000, 1u << 0, 0u, map);
    rthome_pads_map(&h, pads.s, 1200, 1u << 0, 0u, map);
    rthome_pads_map(&h, pads.s, 5000, 1u << 0, 0u, map);
    EXPECT_EQ(rthome_stand_in(&h, 5000), RTHOME_NO_CHANNEL);
    rthome g = fresh_home();
    Pads adapter;
    adapter.plug(0, kGcCombo);
    adapter.plug(1, kGcCombo);
    rthome_pads_map(&g, adapter.s, 1000, 1u << 0, 0u, map);
    rthome_pads_map(&g, adapter.s, 1200, 1u << 0, 0u, map);
    EXPECT_EQ(rthome_stand_in(&g, 1200), 1u);  // port 1's, on the lowest free number
}

// When the blob calls the game's PADRead itself: only when the game hasn't
// within 50 ms, at most every 8 ms, and never fooled by the time base's low
// word wrapping (a signed difference 35 s after the game's one PADRead
// looked recent, and Dragon Knight's save screens took no presses).
void TestShouldRead() {
    constexpr std::uint32_t kTicksPerMs = 1000;  // the tests' clock
    rtgcwii w = fresh();
    // The game never called PADRead: read, then not again within 8 ms.
    EXPECT_EQ(rtgcwii_should_read(&w, 1000000, kTicksPerMs), 1);
    EXPECT_EQ(rtgcwii_should_read(&w, 1000000 + 7 * kTicksPerMs, kTicksPerMs), 0);
    EXPECT_EQ(rtgcwii_should_read(&w, 1000000 + 9 * kTicksPerMs, kTicksPerMs), 1);
    // The game reads its pads itself: the blob stays out while it does.
    rtgcwii_read_by(&w, 2000000, 0);
    EXPECT_EQ(rtgcwii_should_read(&w, 2000000 + 20 * kTicksPerMs, kTicksPerMs), 0);
    // The blob's own reads don't count as the game's.
    rtgcwii_read_by(&w, 2000000 + 30 * kTicksPerMs, 1);
    EXPECT_EQ(rtgcwii_should_read(&w, 2000000 + 60 * kTicksPerMs, kTicksPerMs), 1);
    // The game called it once, long ago (more than half the time base's
    // range): still stale, and forgotten, not "just now".
    rtgcwii v = fresh();
    rtgcwii_read_by(&v, 0x10000000u, 0);
    EXPECT_EQ(rtgcwii_should_read(&v, 0x10000000u + 0x90000000u, kTicksPerMs), 1);
    EXPECT_EQ(v.game_read, 0u);
    // ... and once forgotten, the low word coming round again can't bring it back.
    EXPECT_EQ(rtgcwii_should_read(&v, 0x10000000u + 9 * kTicksPerMs, kTicksPerMs), 1);
    // Not while its own call is under way (the game's PADRead runs the hook).
    v.reading = 1;
    EXPECT_EQ(rtgcwii_should_read(&v, 0x20000000u, kTicksPerMs), 0);
}

// A press the blob read at a WPADProbe, before the game's next KPAD read,
// still reaches the game as newly pressed, even after another sample of it
// held; and a game whose connect callback wasn't set yet is told later.
void TestPressBetweenReadsAndLateCallback() {
    rtgcwii w = fresh();
    Pads pads;
    std::uint32_t hold = 0, trig = 0, release = 0;
    std::int32_t axes[6];
    pads.plug(0);
    rtgcwii_pads(&w, pads.s, 1000);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(trig, 0u);
    pads.plug(0, kGcA);
    rtgcwii_pads(&w, pads.s, 1010);  // at a probe
    rtgcwii_pads(&w, pads.s, 1020);  // at the KPAD read, A still held
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(trig, RTHOME_CL_A);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);  // read twice
    EXPECT_EQ(trig, RTHOME_CL_A);
    rtgcwii_pads(&w, pads.s, 1036);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(trig, 0u);  // held, already got
    EXPECT_EQ(rtgcwii_hold(&w, 0), RTHOME_CL_A);

    std::uint32_t leave = 0, join = 0;
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 1u);
    rtgcwii_not_told(&w, 0);  // no callback yet
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 1u);
    rtgcwii_connect_change(&w, &leave, &join);
    EXPECT_EQ(join, 0u);
    // A channel number past the four is ignored, not shifted out of range.
    rtgcwii_probed(&w, 40, 0);
    EXPECT_EQ(w.slot.real, 0u);
}

// The connect callback hears one change at a time, from what is true now;
// a KPAD read that brings samples marks a real controller before any
// WPADProbe, and "no controller" from the read gives the channel back; the
// HOME Menu's stand-in never takes another player's channel.
void TestOneChangeAtATimeAndKpadRead() {
    rtgcwii w = fresh();
    Pads pads;
    pads.plug(0);
    pads.plug(2);
    rtgcwii_pads(&w, pads.s, 1000);
    std::uint32_t chan = 99;
    std::int32_t reason = 5;
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 0u);
    EXPECT_EQ(reason, 0);
    // A nested read unplugs port 1 before port 3 is told: the next change
    // comes from the state now, so channel 0 goes, then channel 2 joins.
    pads.unplug(0);
    rtgcwii_pads(&w, pads.s, 1000 + kGrace);
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 0u);
    EXPECT_EQ(reason, -1);
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 2u);
    EXPECT_EQ(reason, 0);
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 0);

    // A real Wii Remote's samples on channel 2: it wins at once.
    rtgcwii_kpad_read(&w, 2, 1, RTGCWII_NO_ERROR, 2000);
    EXPECT_EQ(rtgcwii_on(&w, 2), 0);
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 0);  // its library tells the game
    // No samples this frame isn't "gone"; the read's "no controller" is.
    rtgcwii_kpad_read(&w, 2, 0, RTGCWII_NO_ERROR, 2001);
    EXPECT_EQ(rtgcwii_on(&w, 2), 0);
    rtgcwii_kpad_read(&w, 2, 0, -1, 2002);
    EXPECT_EQ(rtgcwii_on(&w, 2), 1);
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 2u);
    EXPECT_EQ(reason, 0);

    // The HOME Menu's stand-in for port 1 (a real Wii Remote on channel 0,
    // so not its own) skips channel 1, which port 2's stand-in holds, even
    // though the game never asked about channel 1.
    rthome h;
    std::memset(&h, 0, sizeof(h));
    h.hold = 100;
    h.press = 50;
    h.wait = 1000;
    h.linger = 100;
    h.channel = RTHOME_NO_CHANNEL;
    h.selected = RTHOME_NO_SELECTION;
    rthome_probed(&h, 0, 0);
    Pads combo;
    combo.plug(0, kGcCombo);
    rthome_pads_own(&h, combo.s, 1000, 1u << 1, 0u);
    rthome_pads_own(&h, combo.s, 1200, 1u << 1, 0u);
    EXPECT_EQ(rthome_stand_in(&h, 1200), 2u);
    // A real Wii Remote found on channel 2 by KPAD reads since its last
    // probe: the HOME stand-in takes channel 3 instead (CodeRabbit, fork #22).
    rthome r;
    std::memset(&r, 0, sizeof(r));
    r.hold = 100;
    r.press = 50;
    r.wait = 1000;
    r.linger = 100;
    r.channel = RTHOME_NO_CHANNEL;
    r.selected = RTHOME_NO_SELECTION;
    rthome_probed(&r, 0, 0);
    rthome_probed(&r, 2, -1);
    rthome_pads_own(&r, combo.s, 1000, 1u << 1, 1u << 2);
    rthome_pads_own(&r, combo.s, 1200, 1u << 1, 1u << 2);
    EXPECT_EQ(rthome_stand_in(&r, 1200), 3u);
}

// A KPAD read with no error output: a real controller's reads that bring no
// samples give the channel back only after `grace` and enough reads in a
// row (a short gap, or a pause in the game's reading, doesn't count), with
// no WPADProbe needed.
void TestEmptyReadsWithoutError() {
    rtgcwii w = fresh();
    Pads pads;
    pads.plug(1);
    rtgcwii_pads(&w, pads.s, 1000);
    rtgcwii_kpad_read(&w, 1, 2, RTGCWII_NO_ERROR, 1000);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    // A long pause between two empty reads: still there.
    rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, 1010);
    rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, 1010 + 10 * kGrace);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    // Samples again start the count over.
    rtgcwii_kpad_read(&w, 1, 1, RTGCWII_NO_ERROR, 5000);
    std::uint32_t t = 5000;
    for (std::uint32_t i = 0; i + 1 < RTGCWII_EMPTY_READS; ++i) {
        t += kGrace;  // long enough, but too few reads yet
        rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, t);
    }
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, t + 1);
    EXPECT_EQ(rtgcwii_on(&w, 1), 1);
    // Many reads in a row inside the grace period aren't enough either.
    rtgcwii_kpad_read(&w, 1, 1, RTGCWII_NO_ERROR, 20000);
    for (std::uint32_t i = 0; i < 2 * RTGCWII_EMPTY_READS; ++i) {
        rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, 20000 + i);
    }
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    // A burst of empty reads, a pause past the grace period, one more: the
    // pause doesn't count, so the controller stays (CodeRabbit on #609).
    rtgcwii_kpad_read(&w, 1, 1, RTGCWII_NO_ERROR, 24000);
    for (std::uint32_t i = 0; i + 1 < RTGCWII_EMPTY_READS; ++i) rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, 24000 + i);
    rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, 24000 + 2 * kGrace);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    // A channel with no real controller is untouched by empty reads.
    rtgcwii_kpad_read(&w, 3, 0, RTGCWII_NO_ERROR, 30000);
    EXPECT_EQ(w.slot.empty_since[3], 0u);
    // A controller that leaves and another that comes in the middle of a
    // count: the new one's count starts over, so one empty read later,
    // past the old grace period, it is still there.
    rtgcwii_kpad_read(&w, 1, 1, RTGCWII_NO_ERROR, 40000);
    t = 40000;
    for (std::uint32_t i = 0; i + 1 < RTGCWII_EMPTY_READS; ++i) {
        t += 1;
        rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, t);
    }
    rtgcwii_probed(&w, 1, -1);
    rtgcwii_probed(&w, 1, 0);
    // The probes started the count over (not a gap's timeout): nothing
    // counted right after them, and the next empty read is the first.
    EXPECT_EQ(w.slot.empty_since[1], 0u);
    EXPECT_EQ(w.slot.empty_reads[1], 0u);
    rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, t + 1);
    EXPECT_EQ(w.slot.empty_reads[1], 1u);
    rtgcwii_kpad_read(&w, 1, 0, RTGCWII_NO_ERROR, t + 2 * kGrace);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
}

// A channel whose callback isn't set yet is passed over for this pass; the
// next channel's change is still told.
void TestSkipMissingCallback() {
    rtgcwii w = fresh();
    Pads pads;
    pads.plug(0);
    pads.plug(1);
    rtgcwii_pads(&w, pads.s, 1000);
    std::uint32_t chan = 99;
    std::int32_t reason = 5;
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 0u);
    rtgcwii_not_told(&w, 0);  // channel 0's callback isn't set
    EXPECT_EQ(rtgcwii_next_change(&w, 1u, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 1u);
    EXPECT_EQ(reason, 0);
    EXPECT_EQ(rtgcwii_next_change(&w, 3u, 0, &chan, &reason), 0);
    // Next pass: channel 0 again.
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 0u);

    // A "gone" that couldn't be told stays pending.
    pads.unplug(1);
    rtgcwii_pads(&w, pads.s, 1000 + kGrace);
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 1u);
    EXPECT_EQ(reason, -1);
    rtgcwii_still_told(&w, 1);
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);
    EXPECT_EQ(chan, 1u);
    EXPECT_EQ(reason, -1);
}

// A dropped report doesn't give a press again; a channel the HOME Menu's
// stand-in holds isn't reported gone until it lets go.
void TestDroppedReportAndHomeKeep() {
    rtgcwii w = fresh();
    Pads pads;
    std::uint32_t hold = 0, trig = 0, release = 0;
    std::int32_t axes[6];
    pads.plug(0);
    rtgcwii_pads(&w, pads.s, 1000);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    pads.plug(0, kGcA);
    rtgcwii_pads(&w, pads.s, 1016);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(trig, RTHOME_CL_A);
    pads.unplug(0);                    // a dropped report
    rtgcwii_pads(&w, pads.s, 1032);
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(trig, 0u);               // not pressed again
    EXPECT_EQ(hold, RTHOME_CL_A);      // still held

    std::uint32_t chan = 99;
    std::int32_t reason = 5;
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);  // channel 0 joined
    rtgcwii_pads(&w, pads.s, 1032 + kGrace);                       // unplugged for good
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 1u, &chan, &reason), 0);  // the HOME Menu's stand-in has it
    EXPECT_EQ(rtgcwii_next_change(&w, 0, 0, &chan, &reason), 1);   // let go: gone now
    EXPECT_EQ(reason, -1);
}

// RiftPlay (rtgcwii.shared): a controller in any port plays the lowest free
// Wii Remote number, keeps it while it plays, and leaves a real Wii Remote's
// number alone.
void TestSharedPorts() {
    rtgcwii w = fresh();
    w.shared = 1;
    Pads pads;
    std::uint32_t now = 1000;
    const auto read = [&](int only_press) {
        // Each read brings the ports as they are plugged in, as PADRead does.
        Pads now_read = pads;
        if (only_press >= 0) now_read.s[only_press * 12] = 0x01;  // A
        rtgcwii_share_ports(&w, now_read.s);
        rtgcwii_pads(&w, now_read.s, now);
        now += 16;
        return now_read;
    };

    // One controller in port 2, as the tester's: Wii Remote 1, with its
    // buttons, its rumble back to port 2 and nothing on number 2.
    pads.plug(1);
    w.extra[1] = 5;
    read(1);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    EXPECT_EQ(rtgcwii_hold(&w, 0) != 0u, true);
    EXPECT_EQ(static_cast<unsigned>(w.extra[0]), 5u);
    EXPECT_EQ(static_cast<unsigned>(w.extra[1]), 0u);
    EXPECT_EQ(rtgcwii_motor_source(&w, 0, 0), RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor_source(&w, 1, 0), RTGCWII_MOTOR_NONE);

    // A second one in port 1 comes later: number 2, the first keeps its own.
    pads.plug(0);
    read(0);
    EXPECT_EQ(rtgcwii_on(&w, 1), 1);
    EXPECT_EQ(rtgcwii_hold(&w, 0), 0u);
    EXPECT_EQ(rtgcwii_hold(&w, 1) != 0u, true);
    EXPECT_EQ(rtgcwii_motor_source(&w, 1, 0), RTGCWII_MOTOR_PORT(0));

    // A dropped report keeps the number; a controller gone for longer than
    // the grace period frees it, and the other one still keeps its own.
    pads.unplug(1);
    read(0);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    EXPECT_EQ(rtgcwii_hold(&w, 1) != 0u, true);
    now += kGrace;
    read(-1);
    read(0);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    EXPECT_EQ(rtgcwii_hold(&w, 1) != 0u, true);
    EXPECT_EQ(rtgcwii_motor_source(&w, 0, 0), RTGCWII_MOTOR_NONE);
    // One in port 4 takes the freed number.
    pads.plug(3);
    read(3);
    EXPECT_EQ(rtgcwii_hold(&w, 0) != 0u, true);
    EXPECT_EQ(rtgcwii_hold(&w, 1), 0u);
    EXPECT_EQ(rtgcwii_motor_source(&w, 0, 0), RTGCWII_MOTOR_PORT(3));

    // A real Wii Remote 1 wins its number: that controller moves to the next
    // free one, and the statuses never show a controller twice.
    rtgcwii_probed(&w, 0, 0);
    const Pads moved = read(3);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    EXPECT_EQ(rtgcwii_hold(&w, 2) != 0u, true);
    EXPECT_EQ(static_cast<unsigned>(moved.s[0 * 12 + 10]), 0xFFu);
    EXPECT_EQ(static_cast<unsigned>(moved.s[1 * 12 + 10]), 0u);
    EXPECT_EQ(static_cast<unsigned>(moved.s[2 * 12 + 10]), 0u);
    EXPECT_EQ(static_cast<unsigned>(moved.s[3 * 12 + 10]), 0xFFu);

    // Four controllers and a real Wii Remote 1: one has no number, and is dropped.
    pads.plug(1);
    pads.plug(2);
    const Pads full = read(-1);
    EXPECT_EQ(static_cast<unsigned>(full.s[0 * 12 + 10]), 0xFFu);
    EXPECT_EQ(static_cast<unsigned>(full.s[3 * 12 + 10]), 0u);
    EXPECT_EQ(rtgcwii_motor_source(&w, 3, 0), RTGCWII_MOTOR_PORT(1));

    // Not in RiftPlay: port N is Wii Remote N, as always.
    rtgcwii plain = fresh();
    Pads second;
    second.plug(1);
    rtgcwii_pads(&plain, second.s, 1000);
    EXPECT_EQ(rtgcwii_on(&plain, 0), 0);
    EXPECT_EQ(rtgcwii_motor_source(&plain, 1, 0), RTGCWII_MOTOR_PORT(1));
}

}  // namespace

// A real controller's channels are checked with the game's WPADProbe every
// 250 ms while one is real, whether or not the game reads them (#609).
static void TestRealCheckDue() {
    rtgcwii w{};
    const std::uint32_t ms = 10;  // ticks per ms
    EXPECT_TRUE(!rtgcwii_real_check_due(&w, 1000, ms));  // no real controller: nothing to check
    w.slot.real = 1u << 2;
    EXPECT_TRUE(rtgcwii_real_check_due(&w, 1000, ms));
    EXPECT_TRUE(!rtgcwii_real_check_due(&w, 1000 + 249 * ms, ms));
    EXPECT_TRUE(rtgcwii_real_check_due(&w, 1000 + 250 * ms, ms));
    // The Wii Remote found gone: the channel is the stand-in's again.
    rtgcwii_probed(&w, 2, -1);
    EXPECT_TRUE(w.slot.real == 0);
    EXPECT_TRUE(!rtgcwii_real_check_due(&w, 1000 + 600 * ms, ms));
}

// The HOME Menu's stand-in keeps the shape it took its channel in (Cake's
// review of #610): taken as a Classic Controller (no GameCube controller
// there), a GameCube controller plugged into that port while the HOME Menu
// is open doesn't make it a Wii Remote; taken as this stand-in's, an
// unplug under the menu doesn't make it a Classic Controller. The next
// take looks again.
void TestHomeKeepsShapeAcrossPlug() {
    rtgcwii w = fresh();
    Pads pads;
    rtgcwii_pads(&w, pads.s, 1000);
    rtgcwii_home_took(&w, 0);
    EXPECT_EQ(rtgcwii_home_keeps_shape(&w, 0), 0);
    pads.plug(0);
    rtgcwii_pads(&w, pads.s, 1016);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    EXPECT_TRUE((rtgcwii_shaped(&w) & 1u) != 0);  // the game would know it as the stand-in's now...
    EXPECT_EQ(rtgcwii_home_keeps_shape(&w, 0), 0);  // ...but the open HOME Menu stays a Classic Controller

    // The next HOME Menu takes it as the stand-in's; unplugged under it, it keeps that.
    rtgcwii_home_took(&w, 0);
    EXPECT_EQ(rtgcwii_home_keeps_shape(&w, 0), 1);
    pads.unplug(0);
    rtgcwii_pads(&w, pads.s, 1016 + 2 * kGrace);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    EXPECT_EQ(rtgcwii_home_keeps_shape(&w, 0), 1);
    EXPECT_EQ(rtgcwii_home_keeps_shape(&w, 1), 0);

    // No channel taken: none keeps a shape.
    rtgcwii_home_took(&w, RTGCWII_CHANNELS);
    EXPECT_EQ(rtgcwii_home_keeps_shape(&w, 0), 0);
}

// A game whose connect callback is the later WPAD's has its sleeps read
// the pads only while it is quiet (rtgcwii_quiet_due): none until 5 s after
// the first sleep that asks, if it never reads a Wii controller itself;
// none within 3 s of its last read of one.
void TestQuietDue() {
    rtgcwii w = fresh();
    const std::uint32_t ms = 1;  // ticks a millisecond here
    EXPECT_EQ(rtgcwii_quiet_due(&w, 1000, ms), 0);  // notes when
    EXPECT_EQ(rtgcwii_quiet_due(&w, 1000 + 4999, ms), 0);
    EXPECT_EQ(rtgcwii_quiet_due(&w, 1000 + 5000, ms), 1);
    rtgcwii_wii_read(&w, 7000);
    EXPECT_EQ(rtgcwii_quiet_due(&w, 7000 + 2999, ms), 0);
    EXPECT_EQ(rtgcwii_quiet_due(&w, 7000 + 3000, ms), 1);
    rtgcwii_wii_read(&w, 11000);  // reading again: quiet again only after 3 s
    EXPECT_EQ(rtgcwii_quiet_due(&w, 12000, ms), 0);
    // Once quiet, quiet until the next read, even when the time base comes
    // round to just after the old timestamp (CodeRabbit CLI, #616).
    EXPECT_EQ(rtgcwii_quiet_due(&w, 14000, ms), 1);
    EXPECT_EQ(rtgcwii_quiet_due(&w, 11010u, ms), 1);  // a wrapped clock: as if 10 ticks after the old read
    rtgcwii_wii_read(&w, 20000);
    EXPECT_EQ(rtgcwii_quiet_due(&w, 20100, ms), 0);
}

// Each probe result counts (rtgcwii_probe_count), busy doesn't: a caller
// that took the count before a slow probe applies its answer only if no
// newer one came in between (CodeRabbit on #610).
void TestProbeCount() {
    rtgcwii w = fresh();
    EXPECT_EQ(rtgcwii_probe_count(&w, 1), 0u);
    rtgcwii_probed(&w, 1, 0);
    EXPECT_EQ(rtgcwii_probe_count(&w, 1), 1u);
    rtgcwii_probed(&w, 1, -2);  // busy: no answer
    EXPECT_EQ(rtgcwii_probe_count(&w, 1), 1u);
    rtgcwii_probed(&w, 1, -1);
    EXPECT_EQ(rtgcwii_probe_count(&w, 1), 2u);
    EXPECT_EQ(rtgcwii_probe_count(&w, 0), 0u);
    EXPECT_EQ(rtgcwii_probe_count(&w, RTGCWII_CHANNELS), 0u);
}

// The stand-in's rumble (#658, rtgcwii_motor): on goes only to the stand-in's
// own controller while the console allows rumble, off goes wherever it went,
// and a slot given up, or a controller pulled out, has its rumble turned off
// at the next PADRead (rtgcwii_motor_check).
void TestRumble() {
    rtgcwii w = fresh();
    Pads pads;
    pads.plug(1);
    rtgcwii_pads(&w, pads.s, 1000);
    // Port 2 (slot 1) plays: its motor; slot 0 has nothing to rumble.
    EXPECT_EQ(rtgcwii_motor_source(&w, 1, 0), RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor_source(&w, 0, 0), RTGCWII_MOTOR_NONE);
    EXPECT_EQ(rtgcwii_motor_source(&w, RTGCWII_CHANNELS, 0), RTGCWII_MOTOR_NONE);
    // On, on the stand-in's slot.
    rtgcwii_motor_steps m = rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(m.stop, 0u);
    EXPECT_EQ(m.start, RTGCWII_MOTOR_PORT(1));
    // On again: told again (the game's own PADControlMotor may have stopped it).
    m = rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(m.stop, 0u);
    EXPECT_EQ(m.start, RTGCWII_MOTOR_PORT(1));
    // Off: where it went.
    m = rtgcwii_motor(&w, 1, 0, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(m.stop, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(m.start, 0u);
    // Off again: nothing on, nothing to do.
    m = rtgcwii_motor(&w, 1, 0, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(m.stop, 0u);
    EXPECT_EQ(m.start, 0u);
    // A pulse: on, off, on, each passed on as it comes.
    EXPECT_EQ(rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1)).start, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor(&w, 1, 0, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1)).stop, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1)).start, RTGCWII_MOTOR_PORT(1));
    rtgcwii_motor(&w, 1, 0, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    // A PADRead's check gives the motor to stop and clears the slot's
    // record (pad_motor_checks stops it then and there); the game's next on
    // records it again.
    EXPECT_EQ(rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1)).start, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor_check(&w, 1, RTSLOT_REAL, RTGCWII_MOTOR_PORT(1), 1), RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(w.motor_to[1], RTGCWII_MOTOR_NONE);
    rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(w.motor_to[1], RTGCWII_MOTOR_PORT(1));
    rtgcwii_motor(&w, 1, 0, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    // The console's rumble setting off: on goes nowhere.
    m = rtgcwii_motor(&w, 1, 1, 0, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(m.start, 0u);
    EXPECT_EQ(m.stop, 0u);
    // A real Wii Remote's slot rumbles itself (WPAD's original); the HOME
    // Menu's stand-in and nobody rumble nothing.
    EXPECT_EQ(rtgcwii_motor(&w, 1, 1, 1, RTSLOT_REAL, RTGCWII_MOTOR_PORT(1)).start, 0u);
    EXPECT_EQ(rtgcwii_motor(&w, 1, 1, 1, RTSLOT_HOME, RTGCWII_MOTOR_PORT(1)).start, 0u);
    EXPECT_EQ(rtgcwii_motor(&w, 1, 1, 1, RTSLOT_NOBODY, RTGCWII_MOTOR_PORT(1)).start, 0u);
    // A slot past the four: nothing.
    m = rtgcwii_motor(&w, RTGCWII_CHANNELS, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(m.start, 0u);
    // On, then a real Wii Remote takes the slot: the game's off reaches the
    // GameCube controller all the same.
    rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    m = rtgcwii_motor(&w, 1, 0, 1, RTSLOT_REAL, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(m.stop, RTGCWII_MOTOR_PORT(1));
    // At a PADRead: while the stand-in still plays it, nothing to stop.
    rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor_check(&w, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1), 1), RTGCWII_MOTOR_NONE);
    // A real Wii Remote took it: off, once.
    EXPECT_EQ(rtgcwii_motor_check(&w, 1, RTSLOT_REAL, RTGCWII_MOTOR_PORT(1), 1), RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor_check(&w, 1, RTSLOT_REAL, RTGCWII_MOTOR_PORT(1), 1), RTGCWII_MOTOR_NONE);
    // The controller pulled out (no motor plays the slot now): off.
    rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor_check(&w, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_NONE, 1), RTGCWII_MOTOR_PORT(1));
    // The console's rumble turned off meanwhile: off.
    rtgcwii_motor(&w, 1, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor_check(&w, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(1), 0), RTGCWII_MOTOR_PORT(1));
    EXPECT_EQ(rtgcwii_motor_check(&w, RTGCWII_CHANNELS, RTSLOT_REAL, RTGCWII_MOTOR_NONE, 1), RTGCWII_MOTOR_NONE);
    // The slot's motor changed while on (another controller plays it now):
    // the old one off, the new one on.
    rtgcwii_motor(&w, 2, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_PORT(2));
    m = rtgcwii_motor(&w, 2, 1, 1, RTSLOT_STANDIN, RTGCWII_MOTOR_REMOTE(3));
    EXPECT_EQ(m.stop, RTGCWII_MOTOR_PORT(2));
    EXPECT_EQ(m.start, RTGCWII_MOTOR_REMOTE(3));
    // A real Classic Controller playing as slot 0 (its own Wii Remote on
    // channel 3): no motor of its own; its Wii Remote's only when asked.
    w.classic.playing = 1u << 3;
    w.classic.port[3] = 1;
    EXPECT_EQ(rtgcwii_motor_source(&w, 0, 0), RTGCWII_MOTOR_NONE);
    EXPECT_EQ(rtgcwii_motor_source(&w, 0, 1), RTGCWII_MOTOR_REMOTE(3));
    // One that plays no port now isn't the slot's.
    w.classic.playing = 0;
    EXPECT_EQ(rtgcwii_motor_source(&w, 0, 1), RTGCWII_MOTOR_NONE);
    // Settings > GameCube rumble Off: no GameCube controller rumbles; a
    // Classic Controller's own Wii Remote is a Wii Remote's rumble.
    w.ports_motor_off = 1;
    EXPECT_EQ(rtgcwii_motor_source(&w, 1, 0), RTGCWII_MOTOR_NONE);
    w.classic.playing = 1u << 3;
    EXPECT_EQ(rtgcwii_motor_source(&w, 0, 1), RTGCWII_MOTOR_REMOTE(3));
    w.ports_motor_off = 0;
    w.classic.playing = 0;
    EXPECT_TRUE(RTGCWII_MOTOR_IS_PORT(RTGCWII_MOTOR_PORT(3)));
    EXPECT_TRUE(!RTGCWII_MOTOR_IS_PORT(RTGCWII_MOTOR_REMOTE(0)));
    EXPECT_TRUE(RTGCWII_MOTOR_IS_REMOTE(RTGCWII_MOTOR_REMOTE(3)));
    EXPECT_TRUE(!RTGCWII_MOTOR_IS_REMOTE(RTGCWII_MOTOR_NONE));
}

// "Controllers act as" on Default (rtgcwii.usb_only): the stand-in plays
// only the ports a USB pad fills (port_link), placed by rtgcwii_usb_place;
// the adapter's port stays free for the game, as a GameCube controller, and
// a USB pad that goes leaves its channel as usual.
void TestUsbOnlyOnDefault() {
#if RTGCWII_USB_ONLY
    rtgcwii w = fresh();
    w.usb_only = 1;
    Pads pads;
    pads.plug(0, kGcA);  // the adapter's controller
    pads.plug(1, kGcA);  // a USB pad, USB link 1
    w.port_link[1] = 1;
    rtgcwii_usb_place(&w);
    rtgcwii_pads(&w, pads.s, 1000);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);  // the USB pad, on the lowest free number
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    EXPECT_EQ(rtgcwii_usb_ports(&w, 0xFu), 1u << 1);  // only its port is hidden from the game
    // With every port: both play, port N as Wii Remote N (a chosen form or a pack's).
    rtgcwii all = fresh();
    rtgcwii_pads(&all, pads.s, 1000);
    EXPECT_EQ(rtgcwii_on(&all, 0), 1);
    EXPECT_EQ(rtgcwii_on(&all, 1), 1);
    // The USB pad unplugged: its channel goes after the grace period; the
    // adapter's port never took one.
    pads.unplug(1);
    w.port_link[1] = 0;
    rtgcwii_usb_place(&w);
    rtgcwii_pads(&w, pads.s, 1016);
    rtgcwii_usb_place(&w);
    rtgcwii_pads(&w, pads.s, 1016 + kGrace);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
#endif
}

// Default's USB pads take the lowest free Wii Remote numbers
// (rtgcwii_usb_place) and keep them: through a move up a port (a USB pad
// seen before the adapter's controller was ready), a dropped report and
// another pad's coming and going; one moves when a real controller takes its
// number, and a number is free again after the grace period.
void TestUsbLowestFreeNumber() {
#if RTGCWII_USB_ONLY
    rtgcwii w = fresh();
    w.usb_only = 1;
    Pads pads;
    std::uint8_t* const link = w.port_link;
    const auto read = [&](std::uint32_t t) {
        rtgcwii_usb_place(&w);
        rtgcwii_pads(&w, pads.s, t);
    };
    // A DualSense (USB link 1) seen first, in port 1, then the adapter's
    // controller ready: the DualSense moves to port 2 and stays Wii Remote 1.
    pads.plug(0, kGcA);
    link[0] = 1;
    read(1000);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    pads.plug(0, kGcB);
    pads.plug(1, kGcA);
    link[0] = 0;
    link[1] = 1;
    read(1016);
    EXPECT_EQ(rtgcwii_on(&w, 0), 1);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    EXPECT_EQ(rtgcwii_usb_port(&w, 0), 1u);
    EXPECT_EQ(rtgcwii_usb_ports(&w, rtslot_pad_hidden(&w.slot)), 1u << 1);  // port 2 hidden, port 1 the game's
    {
        // Its screenshot combo (L and R held, then Down) is in port 2: the
        // pad code watches the ports, not the numbers, so Wii Remote 1's
        // bit alone would miss it (CodeRabbit).
        std::uint8_t down[4] = {}, masking[4] = {}, status[48] = {};
        const auto combo_on_port2 = [&](std::uint32_t ports) {
            std::uint8_t d[4] = {}, m[4] = {};
            std::memcpy(d, down, sizeof d);
            std::memcpy(m, masking, sizeof m);
            status[12 + 0] = 0;
            status[12 + 1] = std::uint8_t(RTSHOT_PAD_L | RTSHOT_PAD_R);
            rtshot_pad_combo(d, m, status, ports);
            status[12 + 1] = std::uint8_t(RTSHOT_PAD_L | RTSHOT_PAD_R | RTSHOT_PAD_DOWN);
            return rtshot_pad_combo(d, m, status, ports);
        };
        EXPECT_EQ(combo_on_port2(rtgcwii_usb_ports(&w, rtslot_pad_hidden(&w.slot))), 1);
        EXPECT_EQ(combo_on_port2(rtslot_pad_hidden(&w.slot)), 0);
    }
    std::uint32_t hold = 0, trig = 0, release = 0;
    std::int32_t axes[6];
    rtgcwii_classic(&w, 0, &hold, &trig, &release, axes);
    EXPECT_EQ(hold, RTHOME_CL_A);  // its buttons, not the adapter's B
    // A second USB pad (link 2), port 3: Wii Remote 2.
    pads.plug(2);
    link[2] = 2;
    read(1032);
    EXPECT_EQ(rtgcwii_on(&w, 1), 1);
    EXPECT_EQ(rtgcwii_usb_port(&w, 1), 2u);
    // A dropped report on the first: it keeps Wii Remote 1.
    pads.unplug(1);
    link[1] = 0;
    read(1048);
    pads.plug(1, kGcA);
    link[1] = 1;
    read(1064);
    EXPECT_EQ(rtgcwii_usb_port(&w, 0), 1u);
    // A real Wii Remote takes number 1: the first USB pad moves to the
    // lowest number free (3; 2 is the other pad's).
    w.slot.real |= 1u;
    read(1080);
    EXPECT_EQ(rtgcwii_usb_port(&w, 2), 1u);
    EXPECT_EQ(rtgcwii_on(&w, 2), 1);
    w.slot.real &= ~1u;
    // Number 1's stand-in went with it at once: the real one gone again
    // within the grace period, the pad's last report doesn't come back on
    // number 1 while the pad plays number 3.
    read(1088);
    EXPECT_EQ(rtgcwii_on(&w, 0), 0);
    EXPECT_EQ(rtgcwii_usb_port(&w, 0), RTGCWII_CHANNELS);
    EXPECT_EQ(rtgcwii_on(&w, 2), 1);
    // The second unplugged for good: number 2 goes after the grace period,
    // and a new USB pad (link 3) then takes the lowest free number.
    pads.unplug(2);
    link[2] = 0;
    read(1096);
    read(1096 + kGrace);
    read(1096 + kGrace + 16);
    EXPECT_EQ(rtgcwii_on(&w, 1), 0);
    EXPECT_EQ(rtgcwii_usb_port(&w, 1), RTGCWII_CHANNELS);
    pads.plug(3);
    link[3] = 3;
    read(2000);
    EXPECT_EQ(rtgcwii_usb_port(&w, 0), 3u);  // number 1 is free again
    // The adapter's controller alone: never placed.
    rtgcwii v = fresh();
    v.usb_only = 1;
    Pads only;
    only.plug(0);
    rtgcwii_usb_place(&v);
    rtgcwii_pads(&v, only.s, 1000);
    EXPECT_EQ(rtslot_standin_slots(&v.slot), 0u);
#endif
}

int main() {
    TestRumble();
    TestProbeCount();
    TestComesAndGoes();
    TestQuietDue();
    TestHomeKeepsShapeAcrossPlug();
    TestRealControllerWins();
    TestButtonsAndSticks();
    TestUsbExtraButtons();
    TestHomeOnOwnChannel();
    TestHomeOnUsbPadsNumber();
    TestHomeComboSkipsOwnHome();
    TestShouldRead();
    TestRealCheckDue();
    TestPressBetweenReadsAndLateCallback();
    TestOneChangeAtATimeAndKpadRead();
    TestEmptyReadsWithoutError();
    TestSkipMissingCallback();
    TestDroppedReportAndHomeKeep();
    TestConnectedOnly();
    TestUsbOnlyOnDefault();
    TestUsbLowestFreeNumber();
    TestSharedPorts();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "gcwii tests passed" << std::endl;
    return 0;
}

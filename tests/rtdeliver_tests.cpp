// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Delivery (runtime/rtdeliver.h): what the game asked for, in its
// library's layout. Newly pressed is against what the game's KPAD read
// last got; a raw report is as long as the data format the game asked for.
#include <cstdint>
#include <cstring>
#include <iostream>

extern "C" {
#include "rtdeliver.h"
#include "rthome.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto expect_a_ = (a); const auto expect_b_ = (b); if (expect_a_ != expect_b_) { std::cerr << "FAILED: " #a " == " #b " (" << expect_a_ << " != " << expect_b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

rtdeliver fresh() {
    rtdeliver d;
    std::memset(&d, 0, sizeof(d));
    return d;
}

// A press between two of the game's reads, taken at a WPADProbe the game
// never reads in between, still counts at its next read; a second read of
// the same sample sees the same words.
void TestWordsAgainstLastGot() {
    rtdeliver d = fresh();
    std::uint32_t trig = 0, release = 0;
    rtdeliver_take(&d, 0, 1, 0x8, &trig, &release);
    EXPECT_EQ(trig, 0x8u);
    rtdeliver_take(&d, 0, 1, 0x8, &trig, &release);  // same sample: same words
    EXPECT_EQ(trig, 0x8u);
    rtdeliver_take(&d, 0, 3, 0x8, &trig, &release);  // held on: not new
    EXPECT_EQ(trig, 0u);
    rtdeliver_take(&d, 0, 4, 0x0, &trig, &release);
    EXPECT_EQ(release, 0x8u);
    // Plugged in holding a button: not newly pressed.
    rtdeliver_arrived(&d, 1, 0x10);
    rtdeliver_take(&d, 1, 1, 0x10, &trig, &release);
    EXPECT_EQ(trig, 0u);
    rtdeliver_gone(&d, 1);
    rtdeliver_take(&d, 1, 2, 0x10, &trig, &release);
    EXPECT_EQ(trig, 0x10u);
    rtdeliver_take(&d, 7, 1, 0x10, &trig, &release);  // no such slot
    EXPECT_EQ(trig, 0u);
}

// KPAD's own count, as its code has it (Super Paper Mario's KPADRead): the
// reports counted since the buttons last changed, and the count at which
// the next repeat is due.
struct Kpad {
    std::uint32_t count = 0, next = 0;
    std::uint32_t read(std::uint32_t hold, std::uint32_t moved, std::uint32_t trig, std::uint32_t samples,
                       std::uint32_t delay, std::uint32_t pulse) {
        if (moved != 0) {
            count = 0;
            next = delay;
            return trig != 0 && pulse != 0 ? RTDELIVER_REPEAT : 0u;
        }
        if (hold == 0) return 0;
        count += samples;
        if (count < next) return 0;
        next += pulse;
        return RTDELIVER_REPEAT;
    }
};

constexpr std::uint32_t kReport = RTDELIVER_REPORT_TICKS;

// One read: its sample, the buttons, the time, its room; the words as the
// game gets them.
std::uint32_t repeat_read(rtdeliver& d, std::uint32_t sample, std::uint32_t hold, std::uint32_t now, std::uint32_t timing,
                          std::uint32_t room = 16) {
    std::uint32_t trig = 0, release = 0;
    d.now = now;
    d.room = room;
    d.timing = timing;
    const std::uint32_t held = rtdeliver_take(&d, 0, sample, hold, &trig, &release);
    // The bit is in the held word alone, with the buttons unchanged.
    EXPECT_EQ(held & ~RTDELIVER_REPEAT, hold);
    EXPECT_EQ((trig | release) & RTDELIVER_REPEAT, 0u);
    return held & RTDELIVER_REPEAT;
}

// The game reads once a frame; the bit comes on the same frames as KPAD's.
void TestRepeatAsKpad() {
    const std::uint32_t frames[] = {1013512u, 1012500u, 1215000u, 2027025u, 303750u};
    const std::uint32_t timings[][2] = {{75, 25}, {80, 20}, {100, 1}, {0, 10}, {40, 200}};
    for (std::uint32_t frame : frames) {
        for (const auto& timing : timings) {
            rtdeliver d = fresh();
            Kpad kpad;
            std::uint32_t now = 0xFFF00000u, taken = now, before = 0, bits = 0;  // the time base's low word wraps on the way
            d.counted[0] = now;
            for (std::uint32_t i = 1; i < 400; ++i) {
                // Held, tapped, a second button with it, and one of the two let go.
                const std::uint32_t hold = i < 10 ? 0u : i < 150 ? 8u : i < 160 ? 0u : i < 163 ? 1u : i < 180 ? 0u
                                         : i < 250 ? 4u : i < 300 ? 0xCu : 8u;
                now += frame;
                const std::uint32_t samples = (now - taken) / kReport;
                taken += samples * kReport;
                const std::uint32_t want = kpad.read(hold, hold ^ before, hold & ~before, samples, timing[0], timing[1]);
                EXPECT_EQ(repeat_read(d, i, hold, now, timing[0] << 16 | timing[1]), want);
                // A second read of the same sample, a little later: the same.
                EXPECT_EQ(repeat_read(d, i, hold, now + 1000, timing[0] << 16 | timing[1]), want);
                bits += want != 0;
                before = hold;
            }
            EXPECT_TRUE(bits >= 4);
        }
    }
}

void TestRepeatEdges() {
    rtdeliver d = fresh();
    // No KPADSetBtnRepeat in the game, or KPAD's own start (40000 and 0):
    // never, not even on a press, however long it is held.
    EXPECT_EQ(repeat_read(d, 1, 8, kReport, 0), 0u);
    EXPECT_EQ(repeat_read(d, 2, 0, 2 * kReport, 40000u << 16), 0u);
    EXPECT_EQ(repeat_read(d, 3, 8, 3 * kReport, 40000u << 16), 0u);
    std::uint32_t now = 3 * kReport, sample = 3;
    for (std::uint32_t i = 0; i < 2600; ++i) EXPECT_EQ(repeat_read(d, ++sample, 8, now += 16 * kReport, 40000u << 16), 0u);
    // Asked for while a button is held already: the delay starts at that
    // read, as KPADSetBtnRepeat starts KPAD's count over.
    const std::uint32_t timing = 10u << 16 | 4u;
    EXPECT_EQ(repeat_read(d, ++sample, 0, now += kReport, 40000u << 16), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, 40000u << 16), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, timing), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 9 * kReport, timing), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, timing), RTDELIVER_REPEAT);
    // Another timing under the same hold: its own delay, then its own pulse.
    const std::uint32_t slower = 14u << 16 | 6u;
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 4 * kReport, slower), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 13 * kReport, slower), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, slower), RTDELIVER_REPEAT);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 5 * kReport, slower), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, slower), RTDELIVER_REPEAT);
    EXPECT_EQ(repeat_read(d, ++sample, 0, now += kReport, timing), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, timing), RTDELIVER_REPEAT);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 9 * kReport, timing), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, timing), RTDELIVER_REPEAT);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 3 * kReport, timing), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, timing), RTDELIVER_REPEAT);
    // Room for one status a read: one report counted, the rest dropped.
    for (std::uint32_t i = 0; i < 3; ++i) EXPECT_EQ(repeat_read(d, ++sample, 8, now += 3 * kReport, timing, 1), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 3 * kReport, timing, 1), RTDELIVER_REPEAT);
    // A long time without a read (loading) counts as one read's worth, so
    // the repeats don't pile up.
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 5000 * kReport, timing), RTDELIVER_REPEAT);  // 4 - 16 + 4
    for (std::uint32_t i = 0; i < 2; ++i) EXPECT_EQ(repeat_read(d, ++sample, 8, now += 3 * kReport, timing), RTDELIVER_REPEAT);
    // Nothing held: no bit.
    EXPECT_EQ(repeat_read(d, ++sample, 0, now += 100 * kReport, timing), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 0, now += 100 * kReport, timing), 0u);
    // One of two buttons let go: the delay starts over, with no bit for it,
    // and what was let go doesn't carry the bit the held word had.
    EXPECT_EQ(repeat_read(d, ++sample, 0xC, now += kReport, timing), RTDELIVER_REPEAT);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, timing), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += 9 * kReport, timing), 0u);
    EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, timing), RTDELIVER_REPEAT);
}

// A controller plugged in with a button held: no press, so no bit until the
// game's delay is over, on a new slot and on one another controller left.
void TestRepeatArrival() {
    rtdeliver d = fresh();
    const std::uint32_t timing = 10u << 16 | 4u;
    std::uint32_t now = 100 * kReport, sample = 0;
    for (int again = 0; again < 2; ++again) {
        rtdeliver_arrived(&d, 0, 8);
        EXPECT_EQ(repeat_read(d, ++sample, 8, now += 50 * kReport, timing), 0u);
        EXPECT_EQ(repeat_read(d, ++sample, 8, now += 9 * kReport, timing), 0u);
        EXPECT_EQ(repeat_read(d, ++sample, 8, now += kReport, timing), RTDELIVER_REPEAT);
        EXPECT_EQ(repeat_read(d, ++sample, 8, now += 3 * kReport, timing), 0u);
        rtdeliver_gone(&d, 0);
    }
}

rtshape_out still() {
    rtshape_out f;
    std::memset(&f, 0, sizeof(f));
    rtshape_rest(&f);
    return f;
}

void TestReportLength() {
    rtshape_out f = still();
    f.hold = 0x0800;  // A
    std::uint8_t out[RTDELIVER_WPAD_FS_BYTES + 4];
    std::memset(out, 0xEE, sizeof(out));
    EXPECT_EQ(rtdeliver_wpad(&f, 1, 0, 1, out), RTDELIVER_WPAD_CORE_BYTES);
    EXPECT_EQ(out[0], 0x08);
    EXPECT_EQ(out[40], 1);                        // a Wii Remote with a Nunchuk
    EXPECT_EQ(out[RTDELIVER_WPAD_CORE_BYTES], 0xEE);  // nothing past the format's report
    EXPECT_EQ(rtdeliver_wpad(&f, 4, 0, 1, out), RTDELIVER_WPAD_FS_BYTES);
    // The Nunchuk at rest: 1 g along -Y is +1 g on WPAD's z (out[46..47]).
    EXPECT_EQ(static_cast<std::int16_t>((out[46] << 8) | out[47]), RTDELIVER_ACC_G);
}

// #616 (CodeRabbit): the sideways Wii Remote told a Nunchuk format worked
// gets a report that long, the Nunchuk's part zeros, the device a bare Wii
// Remote.
void TestSidewaysNunchukFormat() {
    rtshape_out f = still();
    std::uint8_t out[RTDELIVER_WPAD_FS_BYTES];
    std::memset(out, 0xEE, sizeof(out));
    EXPECT_EQ(rtdeliver_wpad(&f, 5, 1, 0, out), RTDELIVER_WPAD_FS_BYTES);
    EXPECT_EQ(out[40], 0);
    for (std::uint32_t i = 42; i < RTDELIVER_WPAD_FS_BYTES; ++i) EXPECT_EQ(out[i], 0);
    // Camera on, pointer hidden: two dots of size 0.
    EXPECT_EQ(out[13], 0);
    EXPECT_TRUE(rtdeliver_format_has_camera(5));
    EXPECT_TRUE(!rtdeliver_format_has_camera(4));
}

void TestDotsFollowPointer() {
    rtshape_out f = still();
    f.pointer_shown = 1;
    std::uint8_t out[RTDELIVER_WPAD_CORE_BYTES];
    rtdeliver_wpad(&f, 2, 1, 0, out);
    const int x0 = (out[8] << 8) | out[9];
    f.pointer[0] = RTHOME_POINTER_FULL / 2;  // pointing right
    rtdeliver_wpad(&f, 2, 1, 0, out);
    const int x1 = (out[8] << 8) | out[9];
    EXPECT_TRUE(x1 < x0);  // the dots move against the pointer
    EXPECT_EQ(out[13], RTDELIVER_DOT_SIZE);
}

}  // namespace

int main() {
    TestWordsAgainstLastGot();
    TestRepeatAsKpad();
    TestRepeatEdges();
    TestRepeatArrival();
    TestReportLength();
    TestSidewaysNunchukFormat();
    TestDotsFollowPointer();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "rtdeliver tests passed" << std::endl;
    return 0;
}

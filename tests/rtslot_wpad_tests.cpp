// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Slot ownership for slots RiftWii reads itself (runtime/rtslot.h: a real
// Classic Controller, #658): who set each slot's data format, what to ask
// WPAD for, and how much of a report the game's own reads may get. Each
// test is a past review finding on the Classic Controllers pull request
// (CodeRabbit CLI rounds and its fork review copy, #27), written as the
// situation and the outcome it needs.
#include <cstdint>
#include <cstring>
#include <iostream>

extern "C" {
#include "rtslot.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto expect_a_ = (a); const auto expect_b_ = (b); if (expect_a_ != expect_b_) { std::cerr << "FAILED: " #a " == " #b " (" << expect_a_ << " != " << expect_b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

constexpr std::uint32_t kInterval = 100;  // ticks (1 a millisecond here)
constexpr std::uint32_t kNo = RTSLOT_NO_FORMAT;

rtslot_wpad fresh() {
    rtslot_wpad s;
    std::memset(&s, 0, sizeof(s));
    return s;
}

// The game's whole WPADSetDataFormat call: its ask as it starts, then WPAD's
// answer.
void game_call(rtslot_wpad& s, std::uint32_t slot, std::uint32_t format, int classic, std::int32_t result,
               std::uint32_t now) {
    const std::uint32_t asked = rtslot_game_asks(&s, slot, format, classic);
    rtslot_game_format_result(&s, slot, format, asked, result, 1, now);
}

std::uint32_t read_bytes(const rtslot_wpad& s, std::uint32_t slot, int present, rtslot_read* how) {
    std::uint32_t bytes = 0;
    *how = rtslot_game_read(&s, slot, 0, present, 0, &bytes);
    return bytes;
}

// The game is shown nothing on a slot only where its Classic Controller
// plays and RiftWii can read it without the game; as a GameCube controller,
// only with the HOME Menu by the controller in. One with no port to play in
// keeps its Wii Remote (CodeRabbit CLI).
void TestHidden() {
    EXPECT_TRUE(rtslot_classic_hidden(0x2u, 1, 1, 1, 1));
    EXPECT_TRUE(!rtslot_classic_hidden(0x2u, 1, 1, 1, 0));  // no HOME Menu by the controller
    EXPECT_TRUE(rtslot_classic_hidden(0x2u, 1, 1, 0, 0));   // the Wii Remote choices: always
    EXPECT_TRUE(!rtslot_classic_hidden(0x2u, 1, 0, 0, 1));  // no way to read it without the game
    EXPECT_TRUE(!rtslot_classic_hidden(0x2u, 0, 1, 0, 1));  // not playing (no port)
    EXPECT_TRUE(!rtslot_classic_hidden(0xFFu, 4, 1, 0, 1)); // past the four slots
}

// A bare Wii Remote's and a Nunchuk's formats match the Classic
// Controller's; its own and a later device's aren't changed (CodeRabbit).
void TestClassicFormat() {
    EXPECT_EQ(rtslot_classic_format(0), 6u);
    EXPECT_EQ(rtslot_classic_format(1), 7u);
    EXPECT_EQ(rtslot_classic_format(2), 8u);
    EXPECT_EQ(rtslot_classic_format(3), 6u);
    EXPECT_EQ(rtslot_classic_format(4), 7u);
    EXPECT_EQ(rtslot_classic_format(5), 8u);
    for (std::uint32_t f = 6; f < 20; ++f) EXPECT_EQ(rtslot_classic_format(f), kNo);
}

// Asked at most once an interval a slot; nothing to ask for a format with
// the Classic Controller's data already, and that leaves the clock alone.
void TestClassicAskInterval() {
    rtslot_wpad s = fresh();
    EXPECT_EQ(rtslot_classic_ask(&s, 0, 0, kInterval, 10), 6u);
    EXPECT_EQ(rtslot_classic_ask(&s, 1, 1, kInterval, 10), 7u);
    EXPECT_EQ(rtslot_classic_ask(&s, 2, 2, kInterval, 10), 8u);
    EXPECT_EQ(rtslot_classic_ask(&s, 2, 2, kInterval, 10 + kInterval - 1), kNo);
    EXPECT_EQ(rtslot_classic_ask(&s, 2, 2, kInterval, 10 + kInterval), 8u);
    EXPECT_EQ(rtslot_classic_ask(&s, 3, 7, kInterval, 10), kNo);
    EXPECT_EQ(rtslot_classic_ask(&s, 3, 8, kInterval, 10), kNo);
    EXPECT_EQ(s.asked[3], 0u);
    EXPECT_EQ(rtslot_classic_ask(&s, 0, 5, kInterval, 10 + kInterval), 8u);  // a Nunchuk's
    EXPECT_EQ(rtslot_classic_ask(&s, 4, 0, kInterval, 10), kNo);             // past the four slots
}

// The game's bare ask becomes the Classic Controller's where RiftWii reads
// one (Mario Kart Wii: every other KPAD sample came without its buttons);
// while the game's HOME Menu runs, the game's ask stands. A later device's is
// never changed. The game's ask is noted either way, and an ask of
// RiftWii's due there is dropped (the game's stands: CodeRabbit CLI).
void TestGameAsksConverted() {
    rtslot_wpad s = fresh();
    s.due = 0xFu;
    EXPECT_EQ(rtslot_game_asks(&s, 0, 0, 1), 6u);
    EXPECT_EQ(rtslot_game_asks(&s, 1, 4, 1), 7u);
    EXPECT_EQ(rtslot_game_asks(&s, 2, 1, 0), 1u);    // HOME Menu running, or no Classic Controller
    EXPECT_EQ(rtslot_game_asks(&s, 3, 10, 1), 10u);  // a later device's
    EXPECT_EQ(s.asking[0], 0u);
    EXPECT_EQ(s.asking[1], 4u);
    EXPECT_EQ(s.asking[3], 10u);
    EXPECT_EQ(s.due, 0u);
}

// A format becomes the slot's only once WPAD takes it, RiftWii's where the
// game's ask was changed and the game's where not (CodeRabbit). A refused
// call leaves the format noted before (CodeRabbit CLI), and a Classic
// Controller there has its own asked for again.
void TestGameFormatResult() {
    rtslot_wpad s = fresh();
    game_call(s, 0, 0, 1, 0, 20);
    EXPECT_EQ(s.format[0], 6u);
    EXPECT_EQ(s.game[0], 0u);
    EXPECT_EQ(s.ours, 0x1u);
    EXPECT_EQ(s.asked[0], 21u);
    // The game asks for a Classic Controller's itself: the game's.
    game_call(s, 0, 7, 1, 0, 30);
    EXPECT_EQ(s.format[0], 7u);
    EXPECT_EQ(s.game[0], 7u);
    EXPECT_EQ(s.ours, 0u);
    // Refused: nothing changes but the ask being due again.
    game_call(s, 0, 1, 1, -2, 40);
    EXPECT_EQ(s.format[0], 7u);
    EXPECT_EQ(s.game[0], 7u);
    EXPECT_EQ(s.due, 0x1u);
    // Refused with no Classic Controller there: nothing due.
    s.due = 0;
    const std::uint32_t asked = rtslot_game_asks(&s, 1, 1, 0);
    rtslot_game_format_result(&s, 1, 1, asked, -2, 0, 50);
    EXPECT_EQ(s.due, 0u);
}

// The game's WPADRead copy is bounded by the smaller of the format WPAD last
// took for the game and the one its latest call asked for, so two calls at
// once, taken in either order, can't make the copy larger than the game's
// buffer (CodeRabbit on fork #27).
void TestTwoCallsEitherOrder() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    // The game asks for a Classic Controller's itself (7), and a second call
    // for a bare Wii Remote's (1) starts before the first is taken.
    const std::uint32_t first = rtslot_game_asks(&s, 0, 7, 1);
    const std::uint32_t second = rtslot_game_asks(&s, 0, 1, 0);
    rtslot_game_format_result(&s, 0, 7, first, 0, 1, 10);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    EXPECT_EQ(how, RTSLOT_READ_COPY);
    // The second taken last: still a bare Wii Remote's.
    rtslot_game_format_result(&s, 0, 1, second, 0, 1, 11);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    // And the other way round: the bare one taken first, then the larger.
    rtslot_wpad t = fresh();
    const std::uint32_t a = rtslot_game_asks(&t, 0, 1, 0);
    const std::uint32_t b = rtslot_game_asks(&t, 0, 7, 0);
    rtslot_game_format_result(&t, 0, 1, a, 0, 1, 10);
    EXPECT_EQ(read_bytes(t, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    rtslot_game_format_result(&t, 0, 7, b, 0, 1, 11);
    EXPECT_EQ(read_bytes(t, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
    EXPECT_EQ(how, RTSLOT_READ_COPY);
}

// A refused call stops bounding the copy unless a newer call has asked
// since (CodeRabbit CLI).
void TestRefusedCallStopsBounding() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    game_call(s, 0, 7, 0, 0, 10);  // the game's own Classic Controller format
    const std::uint32_t refused = rtslot_game_asks(&s, 0, 1, 0);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);  // while it's under way
    rtslot_game_format_result(&s, 0, 1, refused, -2, 1, 11);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
    // A newer call (a Nunchuk's) asked before the refused one came back:
    // that one still bounds the copy.
    const std::uint32_t old_call = rtslot_game_asks(&s, 0, 1, 0);
    (void)rtslot_game_asks(&s, 0, 4, 0);
    rtslot_game_format_result(&s, 0, 1, old_call, -2, 1, 12);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);
}

// Two calls asking for the same format at once, the older refused: the
// newer, still under way, keeps bounding the copy (CodeRabbit on #670: the
// refusal had put the larger accepted format back).
void TestSameFormatCallsOverlap() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    game_call(s, 0, 7, 0, 0, 10);  // the game's own Classic Controller format, taken
    const std::uint32_t older = rtslot_game_asks(&s, 0, 1, 0);
    const std::uint32_t newer = rtslot_game_asks(&s, 0, 1, 0);
    rtslot_game_format_result(&s, 0, 1, older, -2, 1, 11);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    rtslot_game_format_result(&s, 0, 1, newer, -2, 1, 12);  // both refused: the taken one again
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
    // An older call for 7 and a newer for 1: the newer refused first, then
    // the older taken: once neither is under way, the taken 7 bounds the
    // reads again, not the refused 1 (CodeRabbit CLI).
    const std::uint32_t old7 = rtslot_game_asks(&s, 0, 7, 0);
    const std::uint32_t new1 = rtslot_game_asks(&s, 0, 1, 0);
    rtslot_game_format_result(&s, 0, 1, new1, -2, 1, 13);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);  // the older still under way
    rtslot_game_format_result(&s, 0, 7, old7, 0, 1, 14);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
}

// A due ask the interval holds back stays due, and goes once the interval
// is over (CodeRabbit on #670: it had been dropped).
void TestDueKeptWhileThrottled() {
    rtslot_wpad s = fresh();
    rtslot_classic_found(&s, 0, 1);
    EXPECT_EQ(rtslot_due_format(&s, 0, 1, 0, 0, kInterval, 10), 6u);
    rtslot_own_format_result(&s, 0, 6, -2);  // refused: still a bare one
    rtslot_classic_found(&s, 0, 1);
    EXPECT_EQ(rtslot_due_format(&s, 0, 1, 0, 0, kInterval, 50), kNo);
    EXPECT_EQ(s.due, 0x1u);
    EXPECT_EQ(rtslot_due_format(&s, 0, 1, 0, 0, kInterval, 10 + kInterval), 6u);
    EXPECT_EQ(s.due, 0u);
    // Nothing to ask (its own format already): not kept due.
    s.format[1] = 7;
    s.due = 0x2u;
    EXPECT_EQ(rtslot_due_format(&s, 1, 1, 0, 0, kInterval, 10), kNo);
    EXPECT_EQ(s.due, 0u);
}

// A later device's format (past 8, size not known here) leaves the bound to
// the other note; both later devices', the game's read runs as it is
// (CodeRabbit CLI).
void TestLaterDeviceFormat() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    s.game[0] = 10;
    s.asking[0] = 1;
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    EXPECT_EQ(how, RTSLOT_READ_COPY);
    s.game[0] = 4;
    s.asking[0] = 11;
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);
    s.game[0] = 10;
    s.asking[0] = 12;
    (void)read_bytes(s, 0, 1, &how);
    EXPECT_EQ(how, RTSLOT_READ_GAMES);
}

// The game's read: shown nothing, an empty slot's; no Classic Controller
// and a format that isn't RiftWii's, the original as it is; RiftWii's
// Classic Controller format, a bare Wii Remote's look within the game's
// format's size, even after the Classic Controller left (still in the
// larger format until the game's is back: CodeRabbit CLI).
void TestGameRead() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    std::uint32_t bytes = 0;
    EXPECT_EQ(rtslot_game_read(&s, 0, 1, 1, 0, &bytes), RTSLOT_READ_EMPTY);
    (void)read_bytes(s, 0, 0, &how);
    EXPECT_EQ(how, RTSLOT_READ_GAMES);
    game_call(s, 0, 4, 1, 0, 10);  // a Nunchuk's, changed to the Classic Controller's 7
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);
    EXPECT_EQ(how, RTSLOT_READ_AS_REMOTE);
    EXPECT_EQ(read_bytes(s, 0, 0, &how), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);  // taken off, format still ours
    EXPECT_EQ(how, RTSLOT_READ_AS_REMOTE);
    EXPECT_EQ(rtslot_game_read(&s, 4, 0, 1, 0, &bytes), RTSLOT_READ_GAMES);  // past the four slots
}

// A Classic Controller playing as a GameCube controller in a port, with the
// game's own Classic Controller format and the HOME Menu by the controller
// off (so the slot isn't hidden): the game's WPADRead gets a bare Wii
// Remote's look, not the Classic Controller's input a second time beside
// the port's (CodeRabbit on #670). With no port to play in, the game's
// copy is the Classic Controller as it is.
void TestPlayingNotTwice() {
    rtslot_wpad s = fresh();
    std::uint32_t bytes = 0;
    game_call(s, 0, 7, 1, 0, 10);  // the game's own 7
    EXPECT_EQ(rtslot_game_read(&s, 0, 0, 1, 1, &bytes), RTSLOT_READ_AS_REMOTE);
    EXPECT_EQ(bytes, (std::uint32_t)RTSLOT_REPORT_CLASSIC);
    EXPECT_EQ(rtslot_game_read(&s, 0, 0, 1, 0, &bytes), RTSLOT_READ_COPY);
    EXPECT_EQ(rtslot_game_read(&s, 0, 0, 0, 1, &bytes), RTSLOT_READ_GAMES);  // gone: nothing to hide
}

// RiftWii's own ask: taken, the slot's (RiftWii's for a Classic
// Controller's, the game's for the way back); a refused Classic Controller
// ask notes its bare match so the same one is asked again (8 from 2, not the
// plain 6: CodeRabbit); a refused way back leaves the Classic Controller's
// noted, so it is asked again (CodeRabbit CLI).
void TestOwnFormatResult() {
    rtslot_wpad s = fresh();
    rtslot_own_format_result(&s, 0, 8, -2);
    EXPECT_EQ(s.format[0], 2u);
    EXPECT_EQ(rtslot_classic_ask(&s, 0, s.format[0], kInterval, 10), 8u);
    rtslot_own_format_result(&s, 0, 8, 0);
    EXPECT_EQ(s.format[0], 8u);
    EXPECT_EQ(s.ours, 0x1u);
    rtslot_own_format_result(&s, 0, 2, -2);  // the way back, refused
    EXPECT_EQ(s.format[0], 8u);
    EXPECT_EQ(s.ours, 0x1u);
    rtslot_own_format_result(&s, 0, 2, 0);  // taken: the game's
    EXPECT_EQ(s.format[0], 2u);
    EXPECT_EQ(s.ours, 0u);
    // A Classic Controller put back on where the game took a Classic
    // Controller's 6 for itself: RiftWii's ask of the same 6 leaves it the
    // game's, so no way back changes it (CodeRabbit CLI on #670).
    rtslot_wpad g = fresh();
    game_call(g, 0, 6, 1, 0, 1000);
    EXPECT_EQ(g.game[0], 6u);
    EXPECT_EQ(g.ours, 0u);
    rtslot_classic_gone(&g, 0);
    rtslot_classic_found(&g, 0, 1);
    EXPECT_EQ(rtslot_due_format(&g, 0, 1, 0, 6, kInterval, 1000 + 2 * kInterval), 6u);
    rtslot_own_format_result(&g, 0, 6, 0);
    EXPECT_EQ(g.format[0], 6u);
    EXPECT_EQ(g.ours, 0u);
    EXPECT_EQ(rtslot_due_format(&g, 0, 0, 1, 6, kInterval, 1000 + 4 * kInterval), kNo);
}

// A bare format in a KPAD status within an interval of a Classic
// Controller's being taken is a sample from before the switch, not the
// slot's (CodeRabbit CLI); after it, it is.
void TestBareSampleAfterSwitch() {
    rtslot_wpad s = fresh();
    game_call(s, 0, 0, 1, 0, 1000);  // 6 taken at 1000
    rtslot_format_seen(&s, 0, 0, kInterval, 1050);
    EXPECT_EQ(s.format[0], 6u);
    rtslot_format_seen(&s, 0, 0, kInterval, 1000 + kInterval);
    EXPECT_EQ(s.format[0], 0u);
    rtslot_format_seen(&s, 1, 7, kInterval, 1050);  // a Classic Controller's always
    EXPECT_EQ(s.format[1], 7u);
}

// Found, a Classic Controller has its own format asked for where the slot's
// isn't one of its own, and only where asking is on at all (the loader
// found WPAD's hooks; CodeRabbit on fork #27); gone, nothing is asked and,
// put back, it may report in WPAD's first format again (CodeRabbit CLI).
void TestFoundAndGone() {
    rtslot_wpad s = fresh();
    rtslot_classic_found(&s, 0, 1);
    EXPECT_EQ(s.due, 0x1u);
    rtslot_classic_found(&s, 1, 0);  // asking off: the game's own
    EXPECT_EQ(s.due, 0x1u);
    s.format[2] = 7;
    rtslot_classic_found(&s, 2, 1);  // its own already
    EXPECT_EQ(s.due, 0x1u);
    s.ours = 0x5u;
    rtslot_classic_gone(&s, 2);
    EXPECT_EQ(s.format[2], 0u);
    EXPECT_EQ(s.ours, 0x1u);
    rtslot_classic_gone(&s, 0);
    EXPECT_EQ(s.due, 0u);
}

// The due ask waits while the game's HOME Menu runs (its format stands),
// and goes after.
void TestDueWaitsForHomeMenu() {
    rtslot_wpad s = fresh();
    rtslot_classic_found(&s, 0, 1);
    EXPECT_EQ(rtslot_due_format(&s, 0, 0, 0, 0, kInterval, 10), kNo);
    EXPECT_EQ(s.due, 0x1u);
    EXPECT_EQ(rtslot_due_format(&s, 0, 1, 0, 0, kInterval, 20), 6u);
    EXPECT_EQ(s.due, 0u);
    EXPECT_EQ(rtslot_due_format(&s, 0, 1, 0, 0, kInterval, 30), kNo);  // nothing due
}

// The Wii Remote choices: a Classic Controller the stand-in no longer plays
// for (four GameCube controllers took every number) gets the game's own
// format back, but only from a Classic Controller's one RiftWii set (a
// later device's, or one the game asked for itself, stays: CodeRabbit), at
// most once an interval (CodeRabbit CLI); the game's own back, a Classic
// Controller's included (CodeRabbit CLI on #670), WPAD's 1 for a later
// device's.
void TestWayBack() {
    rtslot_wpad s = fresh();
    s.format[0] = 7;
    EXPECT_EQ(rtslot_due_format(&s, 0, 0, 1, 4, kInterval, 10), kNo);  // the game's own 7
    s.ours = 0x1u;
    EXPECT_EQ(rtslot_due_format(&s, 0, 0, 1, 4, kInterval, 10), 4u);
    EXPECT_EQ(rtslot_due_format(&s, 0, 0, 1, 4, kInterval, 10 + kInterval - 1), kNo);
    EXPECT_EQ(rtslot_due_format(&s, 0, 0, 1, 8, kInterval, 10 + kInterval), 8u);  // the game's own Classic
    rtslot_own_format_result(&s, 0, 8, -2);  // refused: RiftWii's 7 still there
    EXPECT_EQ(s.format[0], 7u);
    EXPECT_EQ(s.ours, 0x1u);
    EXPECT_EQ(rtslot_due_format(&s, 0, 0, 1, 10, kInterval, 10 + 2 * kInterval), 1u);  // a later device's
    EXPECT_EQ(rtslot_due_format(&s, 0, 0, 0, 4, kInterval, 10 + 3 * kInterval), kNo);  // still played for
    s.format[0] = 10;
    EXPECT_EQ(rtslot_due_format(&s, 0, 0, 1, 4, kInterval, 10 + 4 * kInterval), kNo);  // a later device's
}

// The Wii Remote choices leave the game's WPADRead out where the slot is
// hidden, and where a Classic Controller still reports in its own larger
// format RiftWii set (CodeRabbit CLI); not in one the game asked for itself
// (CodeRabbit).
void TestKeepsRead() {
    rtslot_wpad s = fresh();
    EXPECT_TRUE(rtslot_keeps_read(&s, 0, 1, 0));
    EXPECT_TRUE(!rtslot_keeps_read(&s, 0, 0, 1));
    s.format[0] = 7;
    EXPECT_TRUE(!rtslot_keeps_read(&s, 0, 0, 1));  // the game's own
    s.ours = 0x1u;
    EXPECT_TRUE(rtslot_keeps_read(&s, 0, 0, 1));
    EXPECT_TRUE(!rtslot_keeps_read(&s, 0, 0, 0));  // no Classic Controller
    s.format[0] = 1;
    EXPECT_TRUE(!rtslot_keeps_read(&s, 0, 0, 1));  // back in a bare one
    EXPECT_TRUE(!rtslot_keeps_read(&s, 4, 0, 1));
}

}  // namespace

int main() {
    TestHidden();
    TestClassicFormat();
    TestClassicAskInterval();
    TestGameAsksConverted();
    TestGameFormatResult();
    TestTwoCallsEitherOrder();
    TestRefusedCallStopsBounding();
    TestLaterDeviceFormat();
    TestSameFormatCallsOverlap();
    TestDueKeptWhileThrottled();
    TestGameRead();
    TestPlayingNotTwice();
    TestOwnFormatResult();
    TestBareSampleAfterSwitch();
    TestFoundAndGone();
    TestDueWaitsForHomeMenu();
    TestWayBack();
    TestKeepsRead();
    if (g_failures) {
        std::cerr << g_failures << " rtslot_wpad check(s) failed" << std::endl;
        return 1;
    }
    std::cout << "rtslot_wpad tests passed" << std::endl;
    return 0;
}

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
    rtslot_game_format_result(&s, slot, format, asked, result, now);
}

// Whether the slot may report in a Classic Controller's format of RiftWii's
// (or one not known), as the runtime checks it (rtslot_maybe_ours).
bool ours(const rtslot_wpad& s, std::uint32_t slot) { return rtslot_maybe_ours(&s, slot) != 0; }

// RiftWii's own ask on a slot, as pad_classic_formats makes it: the
// reconcile step's answer, sent, and WPAD's result noted.
std::uint32_t poll(rtslot_wpad& s, std::uint32_t slot, int classic, std::int32_t result, std::uint32_t now) {
    const std::uint32_t ask = rtslot_reconcile(&s, slot, classic, 0, kInterval, now);
    if (ask != kNo) rtslot_own_format_result(&s, slot, ask, result);
    return ask;
}

std::uint32_t read_bytes(const rtslot_wpad& s, std::uint32_t slot, int present, rtslot_read* how) {
    std::uint32_t bytes = 0;
    *how = rtslot_game_read(&s, slot, 0, present, 0, &bytes);
    return bytes;
}

// The game is shown nothing on a slot only where RiftWii can read its
// Classic Controller without the game. As a GameCube controller, only where
// it plays in a port, with the HOME Menu by the controller in: one with no
// port keeps its Wii Remote (CodeRabbit CLI). In the Wii Remote choices,
// wherever one is, with a number or none: shown, one with none took its
// Wii Remote's number from whoever played as it (Grant, 3 Dec: whoever is
// playing keeps the seat; CodeRabbit on #670).
void TestHidden() {
    EXPECT_TRUE(rtslot_classic_hidden(0x2u, 0x2u, 1, 1, 1, 1));
    EXPECT_TRUE(!rtslot_classic_hidden(0x2u, 0x2u, 1, 1, 1, 0));  // no HOME Menu by the controller
    EXPECT_TRUE(!rtslot_classic_hidden(0x0u, 0x2u, 1, 1, 1, 1));  // GameCube choice, no port: the game's own
    EXPECT_TRUE(rtslot_classic_hidden(0x2u, 0x2u, 1, 1, 0, 0));   // the Wii Remote choices: always
    EXPECT_TRUE(rtslot_classic_hidden(0x0u, 0x2u, 1, 1, 0, 0));   // ... a fifth with no number too
    EXPECT_TRUE(!rtslot_classic_hidden(0x2u, 0x2u, 1, 0, 0, 1));  // no way to read it without the game
    EXPECT_TRUE(!rtslot_classic_hidden(0x0u, 0x0u, 1, 1, 0, 1));  // no Classic Controller there
    EXPECT_TRUE(!rtslot_classic_hidden(0xFFu, 0xFFu, 4, 1, 0, 1)); // past the four slots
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

// The game's bare ask becomes the Classic Controller's where RiftWii reads
// one (Mario Kart Wii: every other KPAD sample came without its buttons);
// while the game's HOME Menu runs, the game's ask stands. A later device's is
// never changed. The game's ask is noted either way.
void TestGameAsksConverted() {
    rtslot_wpad s = fresh();
    EXPECT_EQ(rtslot_game_asks(&s, 0, 0, 1), 6u);
    EXPECT_EQ(rtslot_game_asks(&s, 1, 4, 1), 7u);
    EXPECT_EQ(rtslot_game_asks(&s, 2, 1, 0), 1u);    // HOME Menu running, or no Classic Controller
    EXPECT_EQ(rtslot_game_asks(&s, 3, 10, 1), 10u);  // a later device's
    EXPECT_EQ(s.asking[0], 0u);
    EXPECT_EQ(s.asking[1], 4u);
    EXPECT_EQ(s.asking[3], 10u);
}

// A format becomes the slot's only once WPAD takes it, RiftWii's where the
// game's ask was changed and the game's where not (CodeRabbit). A refused
// call leaves the format noted before (CodeRabbit CLI); the next poll asks
// for the Classic Controller's again.
void TestGameFormatResult() {
    rtslot_wpad s = fresh();
    game_call(s, 0, 0, 1, 0, 20);
    EXPECT_EQ(s.format[0], 6u);
    EXPECT_EQ(s.game[0], 0u);
    EXPECT_TRUE(ours(s, 0));
    EXPECT_EQ(s.asked[0], 21u);
    // The game asks for a Classic Controller's itself: the game's.
    game_call(s, 0, 7, 1, 0, 30);
    EXPECT_EQ(s.format[0], 7u);
    EXPECT_EQ(s.game[0], 7u);
    EXPECT_TRUE(!ours(s, 0));
    // Refused: nothing changes.
    game_call(s, 0, 1, 1, -2, 40);
    EXPECT_EQ(s.format[0], 7u);
    EXPECT_EQ(s.game[0], 7u);
    EXPECT_EQ(s.pending[0], 0u);
    // A bare call of the game's refused under a Classic Controller: the
    // slot still has the bare one, and the next poll asks for the Classic
    // Controller's.
    rtslot_wpad r = fresh();
    game_call(r, 0, 1, 0, 0, 10);
    game_call(r, 0, 2, 1, -2, 20);
    EXPECT_EQ(r.format[0], 1u);
    EXPECT_EQ(poll(r, 0, 1, 0, 30), 7u);
}

// Taken off, a Classic Controller's format of RiftWii's is no longer known:
// the next poll gives the game's back, or, put back on first, asks for the
// Classic Controller's again (a read through WPADRead never shows the
// format, and WPAD may have gone back to its first; CodeRabbit CLI). The
// game's own Classic Controller format stays known.
void TestClassicGone() {
    rtslot_wpad s = fresh();
    game_call(s, 0, 0, 1, 0, 10);  // 6 for the game's 0
    rtslot_classic_gone(&s, 0);
    EXPECT_EQ(s.format[0], RTSLOT_FORMAT_UNKNOWN);
    EXPECT_EQ(poll(s, 0, 1, 0, 10 + kInterval), 6u);  // put back on before any poll
    rtslot_classic_gone(&s, 0);
    EXPECT_EQ(poll(s, 0, 0, 0, 10 + 2 * kInterval), 0u);  // or not
    EXPECT_EQ(s.format[0], 0u);
    rtslot_wpad g = fresh();
    game_call(g, 0, 7, 1, 0, 10);  // the game's own 7
    rtslot_classic_gone(&g, 0);
    EXPECT_EQ(g.format[0], 7u);
    rtslot_classic_gone(&g, 4);  // past the four slots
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
    rtslot_game_format_result(&s, 0, 7, first, 0, 10);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    EXPECT_EQ(how, RTSLOT_READ_COPY);
    // The second taken last: still a bare Wii Remote's.
    rtslot_game_format_result(&s, 0, 1, second, 0, 11);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    // And the other way round: the bare one taken first, then the larger.
    rtslot_wpad t = fresh();
    const std::uint32_t a = rtslot_game_asks(&t, 0, 1, 0);
    const std::uint32_t b = rtslot_game_asks(&t, 0, 7, 0);
    rtslot_game_format_result(&t, 0, 1, a, 0, 10);
    EXPECT_EQ(read_bytes(t, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    rtslot_game_format_result(&t, 0, 7, b, 0, 11);
    EXPECT_EQ(read_bytes(t, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
    EXPECT_EQ(how, RTSLOT_READ_COPY);
}

// A refused call stops bounding the copy once no other call is under way
// (CodeRabbit CLI); while one is, the smallest asked still bounds it, as
// the older smaller call may be the one WPAD ends with (CodeRabbit on fork
// #30).
void TestRefusedCallStopsBounding() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    game_call(s, 0, 7, 0, 0, 10);  // the game's own Classic Controller format
    const std::uint32_t refused = rtslot_game_asks(&s, 0, 1, 0);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);  // while it's under way
    rtslot_game_format_result(&s, 0, 1, refused, -2, 11);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
    // A newer call (a Nunchuk's) asked before the older bare one came back
    // refused: the bare one's size bounds the copy until the newer is back.
    const std::uint32_t old_call = rtslot_game_asks(&s, 0, 1, 0);
    const std::uint32_t new_call = rtslot_game_asks(&s, 0, 4, 0);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    rtslot_game_format_result(&s, 0, 1, old_call, -2, 12);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    rtslot_game_format_result(&s, 0, 4, new_call, 0, 13);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);
}

// A larger ask while a smaller one is under way doesn't widen the bound
// (CodeRabbit on fork #30: the newer ask had replaced the older's).
void TestSmallerCallUnderWayBounds() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    game_call(s, 0, 7, 0, 0, 10);
    (void)rtslot_game_asks(&s, 0, 1, 0);
    (void)rtslot_game_asks(&s, 0, 7, 0);
    EXPECT_EQ(s.asking[0], 1u);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    // A later device's (size unknown) gives way to a known one either way.
    rtslot_wpad l = fresh();
    (void)rtslot_game_asks(&l, 0, 12, 0);
    (void)rtslot_game_asks(&l, 0, 4, 0);
    EXPECT_EQ(l.asking[0], 4u);
    (void)rtslot_game_asks(&l, 1, 4, 0);
    (void)rtslot_game_asks(&l, 1, 12, 0);
    EXPECT_EQ(l.asking[1], 4u);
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
    rtslot_game_format_result(&s, 0, 1, older, -2, 11);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    rtslot_game_format_result(&s, 0, 1, newer, -2, 12);  // both refused: the taken one again
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
    // An older call for 7 and a newer for 1: the newer refused first, then
    // the older taken: once neither is under way, the taken 7 bounds the
    // reads again, not the refused 1 (CodeRabbit CLI).
    const std::uint32_t old7 = rtslot_game_asks(&s, 0, 7, 0);
    const std::uint32_t new1 = rtslot_game_asks(&s, 0, 1, 0);
    rtslot_game_format_result(&s, 0, 1, new1, -2, 13);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CORE);  // the older still under way
    rtslot_game_format_result(&s, 0, 7, old7, 0, 14);
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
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
    // The size alone (the Wii Remote choices' bound): 0 for both later
    // devices' and past the four slots, else the smaller format's.
    EXPECT_EQ(rtslot_game_bytes(&s, 0), 0u);
    EXPECT_EQ(rtslot_game_bytes(&s, 4), 0u);
    s.game[0] = 7;
    s.asking[0] = 4;
    EXPECT_EQ(rtslot_game_bytes(&s, 0), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);
    s.asking[0] = 12;
    EXPECT_EQ(rtslot_game_bytes(&s, 0), (std::uint32_t)RTSLOT_REPORT_CLASSIC);
}

// The game's call refused by WPAD (no Wii Remote) but given as done by the
// stand-in: the game's reads are bounded by what it asked for, and what the
// slot reports in stays as WPAD last took it (CodeRabbit on #670: a
// Nunchuk's 50 bytes had stayed the bound after a bare Wii Remote's 42).
void TestGameFormatShown() {
    rtslot_wpad s = fresh();
    (void)rtslot_game_asks(&s, 0, 4, 0);
    rtslot_game_format_result(&s, 0, 4, 4, 0, 100);
    EXPECT_EQ(rtslot_game_bytes(&s, 0), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);
    (void)rtslot_game_asks(&s, 0, 1, 0);
    rtslot_game_format_result(&s, 0, 1, 1, RTSLOT_WPAD_NO_CONTROLLER, 200);
    EXPECT_EQ(rtslot_game_bytes(&s, 0), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);
    rtslot_game_format_shown(&s, 0, 1);
    EXPECT_EQ(rtslot_game_bytes(&s, 0), (std::uint32_t)RTSLOT_REPORT_CORE);
    EXPECT_EQ(s.format[0], 4);
    rtslot_game_format_shown(&s, 4, 1);  // no such slot: nothing
}

// The game's read: shown nothing, an empty slot's; no Classic Controller
// and a format that isn't RiftWii's, a copy within the game's format's size
// (RiftWii may ask for a Classic Controller's format before WPAD copies:
// CodeRabbit on #670); RiftWii's
// Classic Controller format, a bare Wii Remote's look within the game's
// format's size, even after the Classic Controller left (still in the
// larger format until the game's is back: CodeRabbit CLI).
void TestGameRead() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    std::uint32_t bytes = 0;
    EXPECT_EQ(rtslot_game_read(&s, 0, 1, 1, 0, &bytes), RTSLOT_READ_EMPTY);
    EXPECT_EQ(read_bytes(s, 0, 0, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    EXPECT_EQ(how, RTSLOT_READ_COPY);
    game_call(s, 0, 4, 1, 0, 10);  // a Nunchuk's, changed to the Classic Controller's 7
    EXPECT_EQ(read_bytes(s, 0, 1, &how), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);
    EXPECT_EQ(how, RTSLOT_READ_AS_REMOTE);
    EXPECT_EQ(read_bytes(s, 0, 0, &how), (std::uint32_t)RTSLOT_REPORT_NUNCHUK);  // taken off, format still RiftWii's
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
    EXPECT_EQ(rtslot_game_read(&s, 0, 0, 0, 1, &bytes), RTSLOT_READ_COPY);  // gone: nothing to hide
    EXPECT_EQ(bytes, (std::uint32_t)RTSLOT_REPORT_CLASSIC);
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

// The game's own Classic Controller switched from 7 to 8: a status from
// before the switch showing 7 within the interval doesn't make the slot
// RiftWii's, which would read it as a bare Wii Remote (CodeRabbit on
// #680); after the interval, a 7 shown is the slot's.
void TestStaleClassicSampleAfterSwitch() {
    rtslot_wpad s = fresh();
    game_call(s, 2, 7, 0, 0, 1000);
    game_call(s, 2, 8, 0, 0, 2000);
    rtslot_format_seen(&s, 2, 7, kInterval, 2050);
    EXPECT_EQ(s.format[2], 8u);
    EXPECT_TRUE(!ours(s, 2));
    rtslot_format_seen(&s, 2, 8, kInterval, 2060);
    EXPECT_EQ(s.format[2], 8u);
    rtslot_format_seen(&s, 2, 7, kInterval, 2000 + kInterval);
    EXPECT_EQ(s.format[2], 7u);
}

// A Classic Controller that plays for RiftWii has its own format asked for,
// the game's own with the Classic Controller's data (a Nunchuk's 4 as 7),
// until WPAD takes it. One the game asked for itself stays the game's, and
// a later device's isn't changed (CodeRabbit; CodeRabbit CLI on #670:
// RiftWii's ask of the game's own 6 had marked it RiftWii's).
void TestReconcileAsksClassic() {
    rtslot_wpad s = fresh();
    EXPECT_EQ(poll(s, 0, 1, 0, 10), 6u);
    EXPECT_EQ(s.format[0], 6u);
    EXPECT_TRUE(ours(s, 0));
    EXPECT_EQ(rtslot_reconcile(&s, 0, 1, 0, kInterval, 10 + 2 * kInterval), kNo);  // taken: nothing more
    game_call(s, 1, 4, 0, 0, 10);  // the game's Nunchuk format, before the Classic Controller came
    EXPECT_EQ(poll(s, 1, 1, 0, 20), 7u);
    game_call(s, 2, 6, 0, 0, 10);  // the game's own Classic Controller format
    EXPECT_EQ(rtslot_reconcile(&s, 2, 1, 0, kInterval, 10 + 2 * kInterval), kNo);
    EXPECT_TRUE(!ours(s, 2));
    game_call(s, 3, 12, 0, 0, 10);  // a later device's
    EXPECT_EQ(rtslot_reconcile(&s, 3, 1, 0, kInterval, 20), kNo);
    EXPECT_EQ(rtslot_reconcile(&s, 4, 1, 0, kInterval, 20), kNo);  // past the four slots
}

// A refused ask (WPAD busy) is asked again by a later poll, once the
// interval is over (CodeRabbit CLI: a busy refusal; on #670: an ask the
// interval held back had been dropped).
void TestRefusedAskedAgain() {
    rtslot_wpad s = fresh();
    EXPECT_EQ(poll(s, 0, 1, -2, 10), 6u);
    EXPECT_EQ(s.format[0], 0u);
    EXPECT_EQ(s.busy, 0u);
    EXPECT_EQ(poll(s, 0, 1, 0, 10 + kInterval - 1), kNo);
    EXPECT_EQ(poll(s, 0, 1, 0, 10 + kInterval), 6u);
    EXPECT_EQ(s.format[0], 6u);
}

// One call at a time on a slot: none of RiftWii's while the game's own is
// under way (its format stands: CodeRabbit CLI), nor a second while its own
// is (CodeRabbit CLI on #670: an ask of RiftWii's racing the game's).
void TestOneCallAtATime() {
    rtslot_wpad s = fresh();
    const std::uint32_t asked = rtslot_game_asks(&s, 0, 0, 0);
    EXPECT_EQ(rtslot_reconcile(&s, 0, 1, 0, kInterval, 10), kNo);
    rtslot_game_format_result(&s, 0, 0, asked, 0, 11);
    EXPECT_EQ(rtslot_reconcile(&s, 0, 1, 0, kInterval, 12), 6u);
    EXPECT_EQ(rtslot_reconcile(&s, 0, 1, 0, kInterval, 12 + 2 * kInterval), kNo);  // its own under way
    rtslot_own_format_result(&s, 0, 6, 0);
    EXPECT_EQ(s.busy, 0u);
    EXPECT_EQ(s.format[0], 6u);
}

// Nothing is asked while the game's HOME Menu runs (its format stands then),
// and the ask goes after.
void TestHoldsForHomeMenu() {
    rtslot_wpad s = fresh();
    EXPECT_EQ(rtslot_reconcile(&s, 0, 1, 1, kInterval, 10), kNo);
    EXPECT_EQ(s.asked[0], 0u);
    EXPECT_EQ(rtslot_reconcile(&s, 0, 1, 0, kInterval, 20), 6u);
}

// A Classic Controller taken off its Wii Remote, or with nowhere to play
// (four GameCube controllers): the game's own format back from a Classic
// Controller's of RiftWii's, a Classic Controller's or a later device's of
// the game's included, asked again while WPAD refuses (CodeRabbit CLI, and
// on #670: taken off, the format had been forgotten and the game's WPADRead
// got the larger report). Meanwhile the game's reads stay within its own
// format's size, and the Wii Remote choices leave its WPADRead out.
void TestGameFormatBack() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    game_call(s, 0, 1, 1, 0, 10);  // the game's 1, taken as the Classic Controller's 7
    EXPECT_EQ(s.format[0], 7u);
    // Taken off: no Classic Controller there now.
    EXPECT_EQ(read_bytes(s, 0, 0, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    EXPECT_EQ(how, RTSLOT_READ_AS_REMOTE);
    EXPECT_TRUE(ours(s, 0));
    EXPECT_EQ(poll(s, 0, 0, -2, 10 + kInterval), 1u);  // refused
    EXPECT_EQ(s.format[0], 7u);
    EXPECT_EQ(poll(s, 0, 0, 0, 10 + 2 * kInterval), 1u);
    EXPECT_EQ(s.format[0], 1u);
    EXPECT_TRUE(!ours(s, 0));
    EXPECT_EQ(read_bytes(s, 0, 0, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    EXPECT_EQ(how, RTSLOT_READ_COPY);
    EXPECT_EQ(rtslot_reconcile(&s, 0, 0, 0, kInterval, 10 + 4 * kInterval), kNo);
    // The game's own Classic Controller format back, and a later device's.
    rtslot_wpad g = fresh();
    game_call(g, 0, 8, 0, 0, 10);
    g.format[0] = 7;  // RiftWii's 7 there
    EXPECT_EQ(poll(g, 0, 0, 0, 10 + kInterval), 8u);
    game_call(g, 1, 12, 0, 0, 10);
    g.format[1] = 6;
    EXPECT_EQ(poll(g, 1, 0, 0, 10 + kInterval), 12u);
    // A format that isn't a Classic Controller's stays as it is, whoever's.
    g.format[2] = 4;
    EXPECT_EQ(rtslot_reconcile(&g, 2, 0, 0, kInterval, 10 + kInterval), kNo);
}

// No Wii Remote on the slot: RiftWii's ask finds nothing, and what the slot
// reports in isn't known (one put back on may come back in RiftWii's larger
// format: CodeRabbit CLI on #670), so the game's reads stay bounded and the
// game's format is asked for again until WPAD takes it or a KPAD status
// shows what the slot reports in.
void TestNoController() {
    rtslot_wpad s = fresh();
    rtslot_read how;
    game_call(s, 0, 1, 1, 0, 10);  // 7 for the game's 1
    EXPECT_EQ(poll(s, 0, 0, RTSLOT_WPAD_NO_CONTROLLER, 10 + kInterval), 1u);
    EXPECT_EQ(s.format[0], RTSLOT_FORMAT_UNKNOWN);
    EXPECT_EQ(read_bytes(s, 0, 0, &how), (std::uint32_t)RTSLOT_REPORT_CORE);
    EXPECT_EQ(how, RTSLOT_READ_AS_REMOTE);
    EXPECT_TRUE(ours(s, 0));
    EXPECT_EQ(poll(s, 0, 0, 0, 10 + 2 * kInterval), 1u);  // the Wii Remote back
    EXPECT_EQ(s.format[0], 1u);
    EXPECT_TRUE(!ours(s, 0));
    // Or a KPAD status shows it.
    rtslot_wpad k = fresh();
    (void)poll(k, 0, 1, RTSLOT_WPAD_NO_CONTROLLER, 10);
    rtslot_format_seen(&k, 0, 0, kInterval, 10 + kInterval);
    EXPECT_EQ(k.format[0], 0u);
    // With a Classic Controller playing there, its format is asked for.
    rtslot_wpad c = fresh();
    (void)poll(c, 0, 1, RTSLOT_WPAD_NO_CONTROLLER, 10);
    EXPECT_EQ(poll(c, 0, 1, 0, 10 + kInterval), 6u);
}

// A call of the game's starting while RiftWii's own ask is under way: either
// may reach WPAD last, so once both are back what the slot reports in isn't
// known, and the next poll asks for what it should be, the game's newer
// format included (CodeRabbit CLI on #670: RiftWii's give-back landing after
// the game's 8 had left the game in 1).
void TestOvertakenAsk() {
    rtslot_wpad s = fresh();
    game_call(s, 0, 1, 1, 0, 10);  // 7 for the game's 1
    // Taken off: the give-back to 1 goes out...
    EXPECT_EQ(rtslot_reconcile(&s, 0, 0, 0, kInterval, 10 + kInterval), 1u);
    // ...while the game asks for a Classic Controller's 8 itself, taken.
    const std::uint32_t asked = rtslot_game_asks(&s, 0, 8, 0);
    rtslot_game_format_result(&s, 0, 8, asked, 0, 10 + kInterval);
    rtslot_own_format_result(&s, 0, 1, 0);  // the give-back taken too
    EXPECT_EQ(s.format[0], RTSLOT_FORMAT_UNKNOWN);
    EXPECT_EQ(s.overtaken, 0u);
    EXPECT_EQ(poll(s, 0, 0, 0, 10 + 2 * kInterval), 8u);
    EXPECT_EQ(s.format[0], 8u);
    EXPECT_TRUE(!ours(s, 0));
    // The same overlap, then a KPAD status in the give-back's 1 before
    // the next reconcile: the game's 8 is still asked for (CodeRabbit on
    // #670: the seen 1 had been taken as the game's own).
    rtslot_wpad k = fresh();
    game_call(k, 0, 1, 1, 0, 10);
    EXPECT_EQ(rtslot_reconcile(&k, 0, 0, 0, kInterval, 10 + kInterval), 1u);
    const std::uint32_t asked4 = rtslot_game_asks(&k, 0, 8, 0);
    rtslot_game_format_result(&k, 0, 8, asked4, 0, 10 + kInterval);
    rtslot_own_format_result(&k, 0, 1, 0);
    // A status KPAD kept from before the give-back landed, in the game's 8,
    // then one in 1 (CodeRabbit CLI): still owed.
    rtslot_format_seen(&k, 0, 8, kInterval, 10 + 2 * kInterval);
    rtslot_format_seen(&k, 0, 1, kInterval, 10 + 3 * kInterval);
    EXPECT_EQ(k.format[0], 1u);
    EXPECT_EQ(poll(k, 0, 0, 0, 10 + 3 * kInterval), 8u);
    EXPECT_EQ(k.format[0], 8u);
    EXPECT_EQ(k.restore, 0u);
    rtslot_format_seen(&k, 0, 1, kInterval, 10 + 5 * kInterval);
    EXPECT_EQ(poll(k, 0, 0, 0, 10 + 5 * kInterval), kNo);  // nothing owed: a native 1 stays
    // The same overlap, then only the stale status in the game's 8 before
    // the next reconcile, WPAD really in the give-back's 1: the 8 is still
    // asked for, though the slot seems to report in it (KakarottoCake on
    // #670), and only until WPAD takes it.
    rtslot_wpad st = fresh();
    game_call(st, 0, 1, 1, 0, 10);
    EXPECT_EQ(rtslot_reconcile(&st, 0, 0, 0, kInterval, 10 + kInterval), 1u);
    const std::uint32_t asked5 = rtslot_game_asks(&st, 0, 8, 0);
    rtslot_game_format_result(&st, 0, 8, asked5, 0, 10 + kInterval);
    rtslot_own_format_result(&st, 0, 1, 0);
    rtslot_format_seen(&st, 0, 8, kInterval, 10 + 2 * kInterval);
    EXPECT_EQ(st.format[0], 8u);
    EXPECT_EQ(rtslot_reconcile(&st, 0, 0, 0, kInterval, 10 + 2 * kInterval), 8u);
    rtslot_own_format_result(&st, 0, 8, -2);  // refused: still owed
    EXPECT_EQ(st.restore, 1u);
    EXPECT_EQ(rtslot_reconcile(&st, 0, 0, 0, kInterval, 10 + 2 * kInterval + 1), kNo);  // one an interval
    EXPECT_EQ(poll(st, 0, 0, 0, 10 + 3 * kInterval), 8u);
    EXPECT_EQ(st.restore, 0u);
    EXPECT_EQ(poll(st, 0, 0, 0, 10 + 4 * kInterval), kNo);  // taken: nothing more
    // The other order: RiftWii's give-back comes back taken first, the
    // game's call after (WPAD may have taken either last).
    rtslot_wpad o = fresh();
    game_call(o, 0, 1, 1, 0, 10);
    EXPECT_EQ(rtslot_reconcile(&o, 0, 0, 0, kInterval, 10 + kInterval), 1u);
    const std::uint32_t asked3 = rtslot_game_asks(&o, 0, 8, 0);
    rtslot_own_format_result(&o, 0, 1, 0);
    EXPECT_EQ(o.format[0], RTSLOT_FORMAT_UNKNOWN);
    rtslot_game_format_result(&o, 0, 8, asked3, 0, 10 + kInterval);
    EXPECT_EQ(o.format[0], RTSLOT_FORMAT_UNKNOWN);
    EXPECT_EQ(o.overtaken, 0u);
    EXPECT_EQ(poll(o, 0, 0, 0, 10 + 2 * kInterval), 8u);
    EXPECT_EQ(o.format[0], 8u);
    // A later call of the game's, nothing overlapping: taken as it is.
    game_call(o, 0, 1, 0, 0, 10 + 3 * kInterval);
    EXPECT_EQ(o.format[0], 1u);
    // Refused, RiftWii's ask leaves the game's taken format as it is.
    rtslot_wpad r = fresh();
    game_call(r, 0, 1, 1, 0, 10);
    EXPECT_EQ(rtslot_reconcile(&r, 0, 0, 0, kInterval, 10 + kInterval), 1u);
    const std::uint32_t asked2 = rtslot_game_asks(&r, 0, 8, 0);
    rtslot_game_format_result(&r, 0, 8, asked2, 0, 10 + kInterval);
    rtslot_own_format_result(&r, 0, 1, -2);
    EXPECT_EQ(r.format[0], 8u);
}

// A slot may report in a Classic Controller's format of RiftWii's where it
// does, or where its format isn't known (CodeRabbit CLI); not in one the
// game asked for itself (CodeRabbit).
void TestMaybeOurs() {
    rtslot_wpad s = fresh();
    EXPECT_TRUE(!ours(s, 0));
    game_call(s, 0, 7, 0, 0, 10);
    EXPECT_TRUE(!ours(s, 0));  // the game's own
    s.format[0] = 8;
    EXPECT_TRUE(ours(s, 0));
    s.format[0] = RTSLOT_FORMAT_UNKNOWN;
    EXPECT_TRUE(ours(s, 0));  // not known
    s.format[0] = 1;
    EXPECT_TRUE(!ours(s, 0));  // back in a bare one
}

// Each format's report size as WPADRead copies it, which caps a Classic
// Controller channel's read at the format taken as the read started
// (pad_classic_keeps_read; CodeRabbit on #680); none for a later device's.
// The sizes are written out, not taken from rtslot.h, so a wrong constant
// there fails here.
void TestReportBytes() {
    EXPECT_EQ(rtslot_report_bytes(0), 42u);
    EXPECT_EQ(rtslot_report_bytes(2), 42u);
    EXPECT_EQ(rtslot_report_bytes(3), 50u);
    EXPECT_EQ(rtslot_report_bytes(5), 50u);
    EXPECT_EQ(rtslot_report_bytes(6), 54u);
    EXPECT_EQ(rtslot_report_bytes(8), 54u);
    EXPECT_EQ(rtslot_report_bytes(9), 0u);
    EXPECT_EQ(rtslot_report_bytes(RTSLOT_FORMAT_UNKNOWN), 0u);
}

}  // namespace

// The game's reads of a channel stopped: a stamp `quiet` old is cleared, so
// it stays stopped after the time base wraps (about 70 s on the console),
// where comparing times would make it look new again (CodeRabbit CLI on
// #670).
static void TestReadsStopped() {
    const uint32_t quiet = 50;
    uint32_t stamp = 0;
    EXPECT_EQ(rtslot_reads_stopped(&stamp, 1000, quiet), 1);  // never read
    stamp = 1000u | 1u;
    EXPECT_EQ(rtslot_reads_stopped(&stamp, 1000 + quiet - 1, quiet), 0);
    EXPECT_EQ(stamp, 1000u | 1u);
    EXPECT_EQ(rtslot_reads_stopped(&stamp, 1000 + quiet, quiet), 1);
    EXPECT_EQ(stamp, 0u);
    // A whole wrap later, just past where the old stamp would look new.
    EXPECT_EQ(rtslot_reads_stopped(&stamp, 1000u + 10u, quiet), 1);
    // Across the wrap: read just before it, checked just after.
    stamp = 0xFFFFFFF0u | 1u;
    EXPECT_EQ(rtslot_reads_stopped(&stamp, 0x00000010u, quiet), 0);
    EXPECT_EQ(rtslot_reads_stopped(&stamp, 0x00000030u, quiet), 1);
    EXPECT_EQ(stamp, 0u);
}

int main() {
    TestReadsStopped();
    TestHidden();
    TestClassicFormat();
    TestGameAsksConverted();
    TestGameFormatResult();
    TestTwoCallsEitherOrder();
    TestRefusedCallStopsBounding();
    TestSmallerCallUnderWayBounds();
    TestLaterDeviceFormat();
    TestSameFormatCallsOverlap();
    TestGameRead();
    TestPlayingNotTwice();
    TestBareSampleAfterSwitch();
    TestStaleClassicSampleAfterSwitch();
    TestReconcileAsksClassic();
    TestRefusedAskedAgain();
    TestOneCallAtATime();
    TestHoldsForHomeMenu();
    TestGameFormatBack();
    TestNoController();
    TestClassicGone();
    TestOvertakenAsk();
    TestMaybeOurs();
    TestReportBytes();
    TestGameFormatShown();
    if (g_failures) {
        std::cerr << g_failures << " rtslot_wpad check(s) failed" << std::endl;
        return 1;
    }
    std::cout << "rtslot_wpad tests passed" << std::endl;
    return 0;
}

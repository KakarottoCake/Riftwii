// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "riftwii/hook.hpp"
#include "riftwii/wiinetconfig.hpp"
#include "riftwii/wiinethistory.hpp"
#include "riftwii/wiinetsearch.hpp"
#include "rtwnet.h"
#include "wiinet/wnet_hook.h"

namespace {

// A page with a permanently ready worker pays the five-second wait
// once. A different address on each page can pay it on every update.
void test_background_pages() {
    auto st = std::make_unique<rt_wnet_state>();
    st->main_thread = 100;
    const auto waits = [&](unsigned address) {
        if (!wnet_thread_needs_wait(st.get(), address, 1, 0)) return 0;
        assert(wnet_thread_needs_wait(st.get(), address, 1, 1));
        return 5;
    };
    assert(waits(100) == 0);
    assert(waits(1) == 5 && waits(1) == 0);
    assert(waits(2) == 5 && waits(2) == 0);
    // Each was seen asleep before its next turn.
    for (unsigned page = 0; page < 6; ++page) {
        const auto worker = 1 + page % 2;
        assert(!wnet_thread_needs_wait(st.get(), worker, 0, 0));
        assert(waits(worker) == 5);
    }
    assert(waits(3) == 5 && waits(4) == 5);
    // Missing from the list is different from being seen asleep.
    assert(waits(5) == 5 && waits(5) == 5);
    assert(!wnet_thread_needs_wait(st.get(), 3, 0, 0));
    assert(waits(5) == 5 && waits(5) == 0);
    // The host has one finished read and waits for the guest's count.
    // A worker waiting for that callback can still be ready throughout.
    st->di_slots[0].state = 2;
    assert(wnet_agreed_reads(1, 0) == 0 && wnet_reads_out(st->di_slots, 1u << 1) == 0);
    assert(waits(6) == 5);
    assert(wnet_agreed_reads(1, 1) == 1 && wnet_reads_out(st->di_slots, 1u << 2) == 1);
}

// The first console to see a split tells the others to stop, before they
// have made that check themselves.
void test_check_after_stop() {
    auto state = std::make_unique<rt_wnet_state>();
    const auto start = [&](std::uint32_t reason) {
        *state = {};
        state->sync.peer_count = 2;
        state->stopped = 1;
        state->stats.reason = reason;
        state->last_ckpt_frame = 540;
        state->has_last_local_ckpt = 1;
        state->last_local_ckpt.frame = 600;
        state->last_local_ckpt.words[0] = 7;
        for (unsigned peer = 0; peer < 2; ++peer) wnet_checkpoints(state.get(), 600)[peer] = state->last_local_ckpt;
    };
    // Someone left while everybody agreed: no split.
    start(WNET_END_PEER_LEFT);
    wnet_check_after_stop(state.get());
    assert(!state->desynced && state->stats.reason == WNET_END_PEER_LEFT);
    // One console differs, and the other's report never came.
    start(WNET_END_PEER_LEFT);
    wnet_checkpoints(state.get(), 600)[0].frame = 480;
    wnet_checkpoints(state.get(), 600)[0].words[0] = 1;
    wnet_checkpoints(state.get(), 600)[1].words[0] = 8;
    wnet_check_after_stop(state.get());
    assert(state->desynced && state->stats.reason == WNET_END_OUT_OF_STEP && state->stats.reason_frame == 600);
    assert(state->stats.own_words[0] == 7 && state->stats.other_words[0] == 8);
    // Neither arrived, the check was made already, or nobody answered.
    start(WNET_END_PEER_LEFT);
    for (unsigned peer = 0; peer < 2; ++peer) wnet_checkpoints(state.get(), 600)[peer] = {};
    wnet_check_after_stop(state.get());
    assert(!state->desynced);
    start(WNET_END_PEER_LEFT);
    state->last_ckpt_frame = 600;
    wnet_checkpoints(state.get(), 600)[0].words[0] = 8;
    wnet_check_after_stop(state.get());
    assert(!state->desynced);
    start(WNET_END_NO_ANSWER);
    wnet_checkpoints(state.get(), 600)[0].words[0] = 8;
    wnet_check_after_stop(state.get());
    assert(!state->desynced && state->stats.reason == WNET_END_NO_ANSWER);
    // Then the report says how far the packets got, and what IOS answered.
    state->endpoints[0].link.sent = 500;
    state->endpoints[0].link.received = 420;
    state->stats.other_words[2] = 3;  // counted as they come (wnet_open_packet)
    state->sends[0].request.result = -1;
    state->rx.result = -6;
    wnet_note_network(state.get());
    const wnet_stats& stats = state->stats;
    assert(stats.own_words[0] == 500 && static_cast<std::int32_t>(stats.own_words[1]) == -1);
    assert(stats.other_words[0] == 420 && static_cast<std::int32_t>(stats.other_words[1]) == -6);
    assert(stats.other_words[2] == 3);
}

// One failed read made the host's Mario Super Sluggers a read behind: only a
// disc read that worked counts. Held load marks and file calls have no size,
// and their results mean other things.
void test_failed_read() {
    rt_wnet_di_slot slot{};
    slot.bytes = 524288;
    assert(!wnet_read_failed(&slot, 1));
    assert(wnet_read_failed(&slot, 2) && wnet_read_failed(&slot, -1) && wnet_read_failed(&slot, 0));
    slot.bytes = 0;
    assert(!wnet_read_failed(&slot, 0) && !wnet_read_failed(&slot, -106) && !wnet_read_failed(&slot, 64));
}

// Two testers' Mario Super Sluggers: the host's game had one disc read more
// than the guest's. It goes back to the game here alone, out of both counts,
// so that later reads end at the same update on both consoles again.
void test_extra_read() {
    const auto state = std::make_unique<rt_wnet_state>();
    rt_wnet_di_slot slot{};
    slot.word = 0x0123456;
    slot.bytes = 32768;
    state->cur_frame = 39343;
    state->reads_released = 210;
    state->local_reads_completed = 211;
    const std::uint32_t others = 210;
    wnet_note_extra_read(state.get(), &slot);
    ++state->reads_released;  // wnet_hand_over
    assert(state->reads_released == others && state->local_reads_completed == others);
    assert(state->stats.extra_reads == 1 && state->stats.extra_frame == 39343);
    assert(state->stats.extra_word == 0x0123456 && state->stats.extra_bytes == 32768);
    // The next read of both: agreed only once this console has it too.
    assert(wnet_agreed_reads(state->local_reads_completed, others + 1) == state->reads_released);
    ++state->local_reads_completed;
    assert(wnet_agreed_reads(state->local_reads_completed, others + 1) == state->reads_released + 1);
    // The report keeps the first one.
    slot.word = 7;
    state->cur_frame = 50000;
    wnet_note_extra_read(state.get(), &slot);
    assert(state->stats.extra_reads == 2 && state->stats.extra_frame == 39343);
    assert(state->stats.extra_word == 0x0123456 && !state->stopped);
}

std::string recorded_text(wnet_stats& stats) {
    std::string text;
    stats.history.checksum = wnet_history_checksum(&stats);
    assert(riftwii::print_wiinet_history(stats, sizeof(stats), [&](const char* block) {
        assert(std::strlen(block) < 1024);
        text += block;
    }));
    return text;
}

void test_update_history() {
    wnet_stats stats{};
    stats.magic = WNET_STATS_MAGIC;
    stats.history.players = 4;
    stats.frames = 600 + WNET_CHECK_LAG;
    for (unsigned frame = 0; frame <= stats.frames; ++frame) {
        auto* row = wnet_record_update(&stats, frame);
        assert(row && !row->seats[0].count);
        row->random_word = frame;
        row->seats[0].count = 3;
    }
    stats.reason_frame = 600;
    stats.reason = WNET_END_OUT_OF_STEP;
    assert(!wnet_record_update(&stats, 600 + WNET_HISTORY_ROWS));
    assert(stats.history.rows[600 % WNET_HISTORY_ROWS].random_word == 600);
    const auto text = recorded_text(stats);
    assert(text.find("local only") != std::string::npos);
    assert(text.find("@420 ") == std::string::npos && text.find("@601 ") == std::string::npos);
    assert(text.find("@421 ") < text.find("@600 ") && text.size() < 13 * 1024);
    const auto reject = [](const char*) { assert(false); };
    assert(!riftwii::print_wiinet_history(stats, sizeof(stats) - 1, reject));
    stats.history.rows[0].started++;
    assert(!riftwii::print_wiinet_history(stats, sizeof(stats), reject));
    stats.history.rows[0].started--;

    // The first differing character must fall in the named field, even
    // after wrap and the extra updates spent waiting for the other check.
    for (unsigned offset : {24u, 18u, 12u}) {
        auto peer = stats;
        auto& changed = peer.history.rows[477 % WNET_HISTORY_ROWS];
        if (offset == 24) changed.seats[0].input = 0xfff;
        if (offset == 18) changed.released = 0xffff;
        if (offset == 12) changed.random_word ^= 0xffffffffu;
        const auto other = recorded_text(peer);
        const auto start = text.find("@477 ") + 5;
        assert(text.compare(0, start + offset, other, 0, start + offset) == 0);
        assert(text[start + offset] != other[start + offset]);
    }
}

void test_controller_sweep() {
    rt_wnet_state state{};
    constexpr uint32_t controller = 0x804cf884u;
    constexpr uint32_t watcher = 0x8000781cu;
    state.sweep_caller = controller;
    state.chan_seen_mask = 1u;
    assert(!wnet_starts_sweep(&state, 0, controller));
    for (uint32_t channel = 1; channel < WNET_MAX_SEATS; ++channel) {
        assert(!wnet_starts_sweep(&state, channel, controller));
        state.chan_seen_mask |= 1u << channel;
    }
    assert(!wnet_starts_sweep(&state, 0, watcher));
    assert(wnet_starts_sweep(&state, 0, controller));

    assert(!wnet_starts_sweep(&state, 1, controller));

    state.single_remote_sweep = 1u;
    state.chan_seen_mask = 1u;
    assert(wnet_starts_sweep(&state, 0, controller));
    assert(!wnet_starts_sweep(&state, 0, watcher));
    assert(!wnet_starts_sweep(&state, 1, controller));

    // A game that reads only the connected channels: every sweep is one
    // update, whichever channels are in it.
    state.last_channel = 1u;
    for (const uint32_t channel : {0u, 0u, 1u, 0u, 1u, 1u, 1u, 0u, 1u, 0u, 2u, 3u, 2u}) {
        const bool starts = channel <= state.last_channel;
        assert(wnet_starts_connected_sweep(&state, channel) == starts && state.last_channel == channel);
    }

    // After an update made by clock reads: one sweep reads that update, and
    // the next one from the same place starts a new one.
    state.single_remote_sweep = 0u;
    state.chan_seen_mask = 0u;
    state.sweep_caller = 0u;
    for (uint32_t channel = 0; channel < WNET_MAX_SEATS; ++channel) {
        assert((state.chan_seen_mask & (1u << channel)) == 0u);
        wnet_read_same_update(&state, channel, controller);
    }
    assert(state.sweep_caller == controller);
    assert(wnet_starts_sweep(&state, 0, controller));
    assert(!wnet_starts_sweep(&state, 0, watcher));

    // An update that began on another channel isn't given a sweep's place.
    state.chan_seen_mask = 2u;
    state.sweep_caller = 0u;
    wnet_read_same_update(&state, 0, controller);
    assert(state.sweep_caller == 0u && state.chan_seen_mask == 3u);
}

// The load word: the lower read count, and the jobs both consoles have seen
// done.
void test_agreed_reads() {
    assert(wnet_agreed_reads(5u, 9u) == 5u);
    assert(wnet_agreed_reads(0x03000009u, 0x01000005u) == 0x01000005u);
    assert(wnet_agreed_reads(0x02000003u, 0x01000007u) == 3u);
}

// A background job is done only at the update both consoles' marks agree on;
// a freed slot isn't taken again while the agreed marks still show it.
void test_async_answer() {
    uint32_t names[WNET_ASYNC_SLOTS] = {};
    uint32_t local = 0;
    const uint32_t a = 0x80700000u, b = 0x80700010u;
    assert(!wnet_async_answer(names, &local, a, 0, 0u, 0) && names[0] == a && local == 0u);
    assert(!wnet_async_answer(names, &local, a, 1, 0u, 0) && local == 1u);   /* done here, not agreed yet */
    assert(!wnet_async_answer(names, &local, b, 1, 0u, 0) && names[1] == b && local == 3u);
    assert(wnet_async_answer(names, &local, a, 1, 1u, 0) && names[0] == 0u && local == 2u);
    assert(!wnet_async_answer(names, &local, a, 1, 1u, 0) && names[0] == 0u && names[2] == a);  /* slot 0 still agreed */
    assert(wnet_async_answer(names, &local, b, 1, 3u, 0) && names[1] == 0u);
    assert(!wnet_async_answer(names, &local, b, 0, 0u, 0) && names[0] == b);  /* clear again: slot 0 reused */
    assert(!wnet_async_answer(names, &local, b, 0, 1u, 0) && names[0] == b);  /* agreed (a watcher), own job not done */
    assert(wnet_async_answer(names, &local, b, 1, 1u, 0) && names[0] == 0u && (local & 1u) == 0u);
    assert(wnet_async_answer(names, &local, 0u, 1, 0u, 0) && !wnet_async_answer(names, &local, 0u, 0, 0u, 0));
    for (uint32_t i = 0; i < WNET_ASYNC_SLOTS; ++i) names[i] = 0x80800000u + i * 4u;
    assert(!wnet_async_answer(names, &local, 0x80900000u, 1, 0xFFu, 0));  /* no free slot: wait */

    // A watcher that sees the players' agreement before its own job ends
    // keeps it: when the players clear their marks, its later local finish
    // still answers yes. A ready job still answers yes immediately.
    uint32_t watch_names[WNET_ASYNC_SLOTS] = {};
    uint32_t watch_local = 0;
    assert(!wnet_async_answer(watch_names, &watch_local, a, 0, 0u, 1) &&
           watch_names[0] == a && watch_local == 0u);
    assert(!wnet_async_answer(watch_names, &watch_local, a, 0, 1u, 1) &&
           watch_names[0] == a && ((watch_local >> WNET_ASYNC_WATCH_SHIFT) & 1u) != 0u);
    assert(!wnet_async_answer(watch_names, &watch_local, a, 0, 0u, 1) &&
           watch_names[0] == a);
    assert(wnet_async_answer(watch_names, &watch_local, a, 1, 0u, 1) &&
           watch_names[0] == 0u && watch_local == 0u);
    assert(!wnet_async_answer(watch_names, &watch_local, b, 1, 0u, 1) &&
           watch_names[0] == b && (watch_local & 1u) != 0u);
    assert(wnet_async_answer(watch_names, &watch_local, b, 1, 1u, 1) &&
           watch_names[0] == 0u && watch_local == 0u);
}

// With interrupts off, the clock wrapper (the alarm code's read) and the plain
// read it makes next stay real; other reads with interrupts off are the
// game's own and stay shared.
void test_clock_alarm_read() {
    uint32_t inner = 0;
    assert(!wnet_clock_alarm_read(&inner, 0u));
    assert(wnet_clock_alarm_read(&inner, 1u) && inner == 1u);
    assert(wnet_clock_alarm_read(&inner, 0u) && inner == 0u);
    assert(!wnet_clock_alarm_read(&inner, 0u));
    assert(wnet_clock_alarm_read(&inner, 1u) && wnet_clock_alarm_read(&inner, 1u) && inner == 1u);

    // Clock release and disc holding need the alarm wrapper; holding also
    // needs its ioctl hook. A console without them falls back to both off.
    const uint32_t both = RT_WNET_FLAG_ACTIVE | RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD;
    assert(wnet_effective_policy(both, 1, 1) == (RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD));
    assert(wnet_effective_policy(both, 1, 0) == RT_WNET_FLAG_CLOCK);
    assert(wnet_effective_policy(both, 0, 1) == 0u);
    assert(wnet_effective_policy(both, 0, 0) == 0u);
    assert(wnet_effective_policy(RT_WNET_FLAG_ACTIVE, 1, 1) == 0u);
}

// The game thread's clock reads with interrupts off, in the order of
// wnet_on_ostime and wnet_clock_value: true for the real clock.
struct MaskedReads {
    rt_wnet_context context{};
    uint32_t inner = 0, reads = 0, updates = 0;
    bool real(uint32_t outer, uint32_t caller) {
        if (wnet_clock_reset_read(&context, caller) || wnet_clock_ipc_read(&context, caller)) return true;
        if (wnet_clock_alarm_read(&inner, outer)) return true;
        updates += wnet_clock_read_updates(&reads, 0);
        return false;
    }
};

// The graphics reset's waits keep the real clock, make no update and don't
// count toward one, however long a console takes over them. Everything else
// is as without it.
void test_clock_graphics_reset() {
    constexpr uint32_t kStart = 0x80105000u, kBytes = 0x320u, kGame = 0x80200000u;
    MaskedReads fast, slow;
    for (MaskedReads* console : {&fast, &slow}) {
        console->context.gx_reset_start = kStart;
        console->context.gx_reset_bytes = kBytes;
        // Super Mario Galaxy 2's own reads with interrupts off stay shared.
        for (uint32_t i = 0; i < 10; ++i) assert(!console->real(0u, kGame));
    }
    for (uint32_t i = 0; i < 6; ++i) assert(fast.real(0u, kStart + 0x40u));
    for (uint32_t i = 0; i < 5000; ++i) assert(slow.real(0u, kStart + 0x40u));
    assert(fast.updates == 0u && slow.updates == 0u && fast.reads == 10u && slow.reads == 10u);
    // So both make their next update at the same read.
    for (uint32_t i = 11; i < WNET_CLOCK_SPIN_READS; ++i) assert(!fast.real(0u, kGame) && !slow.real(0u, kGame));
    assert(fast.updates == 0u && slow.updates == 0u);
    assert(!fast.real(0u, kGame) && !slow.real(0u, kGame) && fast.updates == 1u && slow.updates == 1u);

    // The alarm code's pair stays real, and the reset leaves its mark alone.
    assert(slow.real(1u, kGame) && slow.inner == 1u);
    assert(slow.real(0u, kStart + 4u) && slow.inner == 1u);
    assert(slow.real(0u, kGame) && slow.inner == 0u);

    assert(wnet_clock_reset_read(&slow.context, kStart) && wnet_clock_reset_read(&slow.context, kStart + kBytes - 4u));
    assert(!wnet_clock_reset_read(&slow.context, kStart - 4u) && !wnet_clock_reset_read(&slow.context, kStart + kBytes));

    // A game without a known reset: no address is one.
    MaskedReads unknown;
    assert(!unknown.real(0u, 0u) && !unknown.real(0u, kStart + 0x40u) && unknown.reads == 2u);
}

// The SDK's log of its calls to IOS: one console's file server may make
// thousands more of them, and both still update at the same read.
void test_clock_ipc_log() {
    constexpr uint32_t kLog = 0x8019A030u, kGame = 0x80200000u;
    MaskedReads quick, full;
    quick.context.ipc_log_read = full.context.ipc_log_read = kLog;
    for (uint32_t i = 0; i < 40; ++i) assert(quick.real(0u, kLog));
    for (uint32_t i = 0; i < 5822; ++i) assert(full.real(0u, kLog));
    assert(quick.updates == 0u && full.updates == 0u && quick.reads == 0u && full.reads == 0u);
    for (uint32_t i = 1; i < WNET_CLOCK_SPIN_READS; ++i) assert(!quick.real(0u, kGame) && !full.real(0u, kGame));
    assert(!quick.real(0u, kGame) && !full.real(0u, kGame) && quick.updates == 1u && full.updates == 1u);
    // Only that one read; and without a log no address is it.
    assert(!full.real(0u, kLog - 4u) && !full.real(0u, kLog + 4u));
    MaskedReads none;
    assert(!none.real(0u, 0u) && !none.real(0u, kLog) && none.reads == 2u);
}

// Finding that read: a search over 96 lines, the clock, 48-byte names.
void test_find_ipc_log() {
    constexpr uint32_t kBase = 0x80100000u, kClock = 0x20u;
    std::vector<uint8_t> code(0x1000, 0);
    const auto put = [&](uint32_t at, uint32_t word) { wnet_put_be32(code.data() + at, word); };
    const auto call = [&](uint32_t at, uint32_t target) { put(at, 0x48000001u | ((target - at) & 0x03FFFFFCu)); };
    const uint32_t clock[] = {0x7C6D42E6u, 0x7C8C42E6u, 0x7CAD42E6u, 0x7C032800u, 0x4082FFF0u, 0x4E800020u};
    for (uint32_t i = 0; i < 6; ++i) put(kClock + 4 * i, clock[i]);
    const auto log = [&](uint32_t at) {  // the distances of Wii Play: Motion's
        put(at, 0x38000060u);            // li r0, 96
        put(at + 0x14, 0x7C0903A6u);     // mtctr r0
        call(at + 0x84, kClock);
        put(at + 0xA8, 0x1FBB0030u);     // mulli r29, r27, 48
    };
    const std::vector<riftwii::CodeRange> text = {{kBase, code.data(), code.size()}};
    const auto found = [&]() { return riftwii::find_wiinet_game_symbols(text, text, kBase).ipc_log_read; };
    assert(found() == 0u);
    log(0x200);
    assert(found() == kBase + 0x288u);
    log(0x600);  // two of them: which one is not known
    assert(found() == 0u);
    std::fill(code.begin() + 0x600, code.begin() + 0x700, 0);
    assert(found() == kBase + 0x288u);
    put(0x2A8, 0x1FBB0060u);  // names of another size
    assert(found() == 0u);
    log(0x200);
    call(0x284, 0x800);  // the call isn't to the clock
    assert(found() == 0u);
    log(0x200);
    put(0x200, 0x38000040u);  // 64 lines
    assert(found() == 0u);
    log(0x200);
    put(0x214, 0x60000000u);  // not a loop's count
    assert(found() == 0u);
}

template <std::size_t Count>
void put_words(uint8_t* destination, const uint32_t (&words)[Count]) {
    for (std::size_t index = 0; index < Count; ++index)
        wnet_put_be32(destination + index * 4, words[index]);
}

// Finding the loop that loads one file at once.
void test_find_force_load_loop() {
    const uint32_t words[] = {0x93E10008u, 0x7F83E378u, 0x38810008u, 0x38A00000u, 0x48000BD9u,
                              0x2C030000u, 0x4182FFE8u, 0x807E0000u, 0x2C030000u, 0x4182FFDCu};
    std::vector<uint8_t> code(0x200, 0);
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, code.data(), code.size()}};
    assert(riftwii::find_force_load_loop(text) == 0u);
    put_words(code.data() + 0x40, words);
    assert(riftwii::find_force_load_loop(text) == 0x80100040u);
    put_words(code.data() + 0x100, words);
    assert(riftwii::find_force_load_loop(text) == 0u);
}

// Finding the wait before the first controller is read.
void test_find_controller_start_wait() {
    const uint32_t words[] = {0x38000078u, 0x900D8C18u, 0x38000000u, 0x900D8C1Cu, 0x38000000u, 0x900D8C20u,
                              0x480B6091u, 0x7C7E1B78u, 0x3C608001u, 0x3863A94Cu, 0x480C5DADu};
    std::vector<uint8_t> code(0x200, 0);
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, code.data(), code.size()}};
    assert(riftwii::find_controller_start_wait(text) == 0u);
    put_words(code.data() + 0x40, words);
    assert(riftwii::find_controller_start_wait(text) == 0x80100040u);
    put_words(code.data() + 0x100, words);
    assert(riftwii::find_controller_start_wait(text) == 0u);
}

// Mario Strikers Charged's wait for the graphics chip, as in its US release.
void test_find_draw_wait() {
    constexpr uint32_t kText = 0x80100000u, kClock = 0x80100200u, kBranch = 0x80100300u, kAt = 0x80100040u;
    const auto call = [](uint32_t from, uint32_t to) { return 0x48000001u | ((to - from) & 0x03FFFFFCu); };
    const auto wait = [&](uint32_t at, uint32_t first, uint32_t second) {
        return std::vector<uint32_t>{call(at, first), 0x7C7D1B78u, 0x3BC00001u, 0x3FE08053u, 0x48000050u,
                                        call(at + 0x14u, second), 0x7C641B78u, 0x7FA3EB78u, 0x4BF3D5BDu, 0xC00DF004u,
                                        0xFC010040u, 0x40810034u, 0x9BCDEFFCu, 0x387F5554u, 0x4CC63182u, 0x4804870Du};
    };
    std::vector<uint8_t> code(0x400, 0);
    const std::vector<riftwii::CodeRange> text = {{kText, code.data(), code.size()}};
    const auto put = [&](uint32_t at, const std::vector<uint32_t>& words) {
        for (size_t i = 0; i < words.size(); ++i)
            for (int b = 0; b < 4; ++b) code[at - kText + 4 * i + b] = static_cast<uint8_t>(words[i] >> (24 - 8 * b));
    };
    const auto put_word = [&](uint32_t at, uint32_t word) {
        for (int b = 0; b < 4; ++b) code[at - kText + b] = static_cast<uint8_t>(word >> (24 - 8 * b));
    };
    assert(riftwii::find_draw_wait(text, kClock) == 0u);
    put(kAt, wait(kAt, kClock, kClock));
    assert(riftwii::find_draw_wait(text, kClock) == kAt);
    assert(riftwii::find_draw_wait(text, 0u) == 0u); /* no clock found: nothing to keep apart from it */
    assert(riftwii::find_draw_wait(text, kClock + 4u) == 0u);
    /* The game goes through a branch to the clock. */
    put_word(kBranch, call(kBranch, kClock) & ~1u);
    put(kAt, wait(kAt, kBranch, kBranch));
    assert(riftwii::find_draw_wait(text, kClock) == kAt);
    put(kAt, wait(kAt, kClock, kBranch)); /* or only one of the two does */
    assert(riftwii::find_draw_wait(text, kClock) == kAt);
    put(kAt, wait(kAt, kBranch, kClock));
    assert(riftwii::find_draw_wait(text, kClock) == kAt);
    put(kAt, wait(kAt, kBranch, kBranch + 4u)); /* the second read is something else */
    assert(riftwii::find_draw_wait(text, kClock) == 0u);
    put(kAt, wait(kAt, kBranch, kBranch));
    put_word(kBranch, call(kBranch, kClock + 8u) & ~1u); /* a branch to something else */
    assert(riftwii::find_draw_wait(text, kClock) == 0u);
    put(kAt, wait(kAt, kClock, kClock));
    put(0x80100100u, wait(0x80100100u, kClock, kClock)); /* twice: not the code this knows */
    assert(riftwii::find_draw_wait(text, kClock) == 0u);
}

// London 2012's check for a hung graphics chip, as in its US release.
void test_find_hung_chip_check() {
    const uint32_t words[] = {0x48367F45u, 0x3CA00006u, 0x3BA00000u, 0x38C51A80u, 0x6C608000u, 0x6FA58000u, 0x7C662010u,
                              0x7CA50110u, 0x7CA00110u, 0x7CA500D1u, 0x4082009Cu, 0x482E63C5u, 0x482E6201u, 0x482E63CDu};
    std::vector<uint8_t> code(0x200, 0);
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, code.data(), code.size()}};
    assert(riftwii::find_hung_chip_check(text) == 0u);
    put_words(code.data() + 0x40, words);
    assert(riftwii::find_hung_chip_check(text) == 0x80100068u);
    /* The branch it becomes goes to the same place, always. */
    assert(words[10] == 0x4082009Cu && riftwii::kChipNeverHung == (0x48000000u | (words[10] & 0xFFFCu)));
    code[0x4F] = 0x81; /* another limit */
    assert(riftwii::find_hung_chip_check(text) == 0u);
    put_words(code.data() + 0x40, words);
    put_words(code.data() + 0x100, words); /* twice: not the code this knows */
    assert(riftwii::find_hung_chip_check(text) == 0u);
}

void test_find_sequence_position() {
    static_assert(riftwii::kWiinetSetupVersion == 21);
    const uint32_t words[] = {0x88030085u, 0x2C000000u, 0x4082000Cu, 0x38600000u,
                              0x4E800020u, 0x80630270u, 0x4E800020u, 0};
    const uint32_t detach[] = {0x80830000u, 0x2C040000u, 0x41820018u, 0x80040274u,
                               0x7C001840u, 0x4082000Cu, 0x38000000u, 0x90040274u,
                               0x80030000u, 0x2C000000u, 0x4D820020u, 0x38000000u,
                               0x90030000u, 0x4E800020u, 0, 0};
    constexpr uint32_t base = 0x80108320u;
    std::vector<uint8_t> code(0x400, 0);
    const std::vector<riftwii::CodeRange> text = {{base, code.data(), code.size()}};
    assert(riftwii::find_sequence_position(text) == 0);
    put_words(code.data(), words);
    assert(riftwii::find_sequence_position(text) == 0);
    put_words(code.data() + 0x300, detach);
    assert(riftwii::find_sequence_position(text) == base);
    code[3] = 0x89;
    code[23] = 0x74;
    assert(riftwii::find_sequence_position(text) == base);
    code[0x30F] = 0x78;
    assert(riftwii::find_sequence_position(text) == 0);
    code[0x30F] = 0x74;
    put_words(code.data() + 0x80, words);
    assert(riftwii::find_sequence_position(text) == 0);
    const auto patch = riftwii::sequence_patch(base);
    assert(patch.position[0] == 0x3860FFFFu && patch.position[1] == 0x4E800020u);
    assert(patch.position[6] == 0x3BE0FFFFu);
    const uint32_t target = (patch.detach[12] << 16) | (patch.detach[13] & 0xFFFFu);
    constexpr uint32_t return_address = 0x8033B390u;
    assert((0x48000000u | ((target - return_address) & 0x03FFFFFFu)) == 0x4BDCCFA9u);
    assert(riftwii::kSequenceDetachOffset + 60u + patch.detach[15] - 0x4C000000u == 8u);
}

// Wii Party's operator new, as in its US release, and what it becomes.
void test_find_operator_new() {
    const uint32_t words[] = {0x9421FFD0u, 0x7C0802A6u, 0x2C030000u, 0x90010034u, 0x93E1002Cu, 0x7C3F0B78u, 0x93C10028u,
                              0x7C7E1B78u, 0x40820008u, 0x3BC00004u, 0x7FC3F378u, 0x4BE81771u, 0x2C030000u, 0x40820054u,
                              0x818D9438u, 0x2C0C0000u, 0x41820010u, 0x7D8903A6u, 0x4E800421u, 0x4BFFFFDCu, 0x3C808023u,
                              0x3C608020u, 0x38840BF0u, 0x3CA0801Cu, 0x909F0008u, 0x38636ECCu, 0x389F0008u, 0x38A57A4Cu,
                              0x480027EDu, 0x4BFFFFB4u, 0x48000010u, 0x387F0010u, 0x480020D9u, 0x48000000u, 0x7FEAFB78u};
    std::vector<uint8_t> code(0x200, 0);
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, code.data(), code.size()}};
    assert(riftwii::find_operator_new(text) == 0u);
    put_words(code.data() + 0x40, words);
    assert(riftwii::find_operator_new(text) == 0x80100040u);
    /* The branch that went to the end goes to the four words before it, and they run on into it. */
    constexpr uint32_t kGoesOn = riftwii::kNewGoesOnAt, kSpare = riftwii::kNewSpareAt, kEnd = 34u * 4u;
    assert(words[kGoesOn / 4u] == (0x40820000u | (kEnd - kGoesOn)));
    assert(riftwii::kNewGoesOnWord == (0x40820000u | (kSpare - kGoesOn)));
    assert(kSpare + sizeof(riftwii::kNewSpareWords) == kEnd);
    assert(riftwii::kNewSpareWords[1] == (0x40820000u | (kEnd - (kSpare + 4u))));
    /* An object of 884 bytes, the word at 876 of it. */
    assert((riftwii::kNewSpareWords[0] & 0xFFFFu) == 884u && (riftwii::kNewSpareWords[3] & 0xFFFFu) == 876u);
    code[0x40 + 13 * 4 + 3] = 0x50; /* another length */
    assert(riftwii::find_operator_new(text) == 0u);
    put_words(code.data() + 0x40, words);
    put_words(code.data() + 0x100, words); /* twice: not the code this knows */
    assert(riftwii::find_operator_new(text) == 0u);
}

// Wii Party's look at a stopped tune, as in its US release, and what it becomes.
void test_find_tune_gone() {
    const uint32_t words[] = {0x880D8939u, 0x888D8938u, 0x7C000034u, 0x80AD8930u, 0x5400D97Eu, 0x7C800039u, 0x41820014u,
                              0x80850E40u, 0x5460103Au, 0x7C64002Eu, 0x48000008u, 0x38600000u, 0x2C030000u, 0x41820060u,
                              0x80030000u, 0x2C000000u, 0x4082000Cu, 0x38600000u, 0x48000040u, 0x8803002Cu, 0x2C000000u,
                              0x4182000Cu, 0x38600001u, 0x4800002Cu, 0x80030020u, 0x2C000000u, 0x4182000Cu, 0x38600002u,
                              0x48000018u, 0x8803002Du, 0x38600003u, 0x2C000000u, 0x41820008u, 0x38600004u, 0x7C600034u,
                              0x5403D97Eu, 0x4E800020u, 0x38600000u, 0x4E800020u};
    std::vector<uint8_t> code(0x400, 0);
    const auto put_word = [&](uint32_t at, uint32_t word) {
        for (int i = 0; i < 4; ++i) code[at + static_cast<uint32_t>(i)] = static_cast<uint8_t>(word >> (24 - 8 * i));
    };
    const auto put = [&](uint32_t at) {
        for (uint32_t word : words) {
            put_word(at, word);
            at += 4;
        }
    };
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, code.data(), code.size()}};
    assert(riftwii::find_tune_gone(text).address == 0u);
    put(0x200);
    assert(riftwii::find_tune_gone(text).address == 0u); /* nothing to stop a tune with */
    put_word(0x1F0, 0x38800001u); /* li r4, 1 */
    put_word(0x1F4, 0x4BFFFE4Du); /* bl 0x80100040: some other call with a 1 */
    assert(riftwii::find_tune_gone(text).address == 0u);
    put_word(0x130, 0x807E0000u); /* lwz r3, 0(r30): the tune's sound */
    put_word(0x134, 0x2C030000u); /* cmpwi r3, 0 */
    put_word(0x138, 0x4182000Cu); /* beq past the call */
    put_word(0x13C, 0x38800001u); /* li r4, 1 */
    put_word(0x140, 0x4BFFFEE1u); /* bl 0x80100020: the library's stop */
    const riftwii::TuneGone found = riftwii::find_tune_gone(text);
    assert(found.address == 0x80100240u);
    /* Its branches: to "gone" (li r3, 1) and to the old "li r3, 0; blr". */
    assert(found.words[0] == 0x41820034u && found.words[0x34u / 4u] == 0x38600001u);
    const uint32_t says_no = found.address + 3u * 4u + (found.words[3] & 0xFFFCu);
    assert(says_no == 0x80100200u + 37u * 4u && words[37] == 0x38600000u);
    assert(found.words[9] == (0x48000001u | ((0x80100020u - (found.address + 36u)) & 0x03FFFFFCu)));
    /* It ends before the part of the function that stays. */
    assert(found.address + 4u * riftwii::TuneGone::kWords <= says_no);
    put(0x300);
    assert(riftwii::find_tune_gone(text).address == 0u);
}

// Finding what the loops that wait for a file ask.
void test_find_read_status() {
    std::vector<uint8_t> code(0x400, 0);
    // A loop at `at` whose call goes to `target` (offsets from the start).
    const auto put = [&](uint32_t at, uint32_t target) {
        const uint32_t call = 0x48000001u | ((target - (at + 20)) & 0x03FFFFFCu);
        for (uint32_t word : {0x800D8D48u, 0x2C000000u, 0x41820008u, 0x480047B5u, 0x38610088u, call, 0x2C030000u,
                              0x4082FFE4u})
            for (int i = 0; i < 4; ++i) code[at++] = static_cast<uint8_t>(word >> (24 - 8 * i));
    };
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, code.data(), code.size()}};
    assert(riftwii::find_read_status(text) == 0u);
    put(0x40, 0x300);
    assert(riftwii::find_read_status(text) == 0u);  // not the start of such a function
    uint32_t at = 0x300;
    for (uint32_t word : {0x9421FFE0u, 0x7C0802A6u, 0x90010024u})
        for (int i = 0; i < 4; ++i) code[at++] = static_cast<uint8_t>(word >> (24 - 8 * i));
    assert(riftwii::find_read_status(text) == 0x8010030Cu);
    put(0x100, 0x300);
    assert(riftwii::find_read_status(text) == 0x8010030Cu);
    // In that function, two calls; only the second one's answer is compared with 0.
    at = 0x30C;
    for (uint32_t word : {0x480000F5u, 0x800D9510u, 0x480000EDu, 0x2C030000u, 0x4E800020u, 0x480000E1u, 0x2C030000u})
        for (int i = 0; i < 4; ++i) code[at++] = static_cast<uint8_t>(word >> (24 - 8 * i));
    assert(riftwii::find_first_waiting_read(text, 0x8010030Cu) == 0x80100400u);
    assert(riftwii::find_first_waiting_read(text, 0u) == 0u);
    put(0x200, 0x320);
    assert(riftwii::find_read_status(text) == 0u);
}

// A movie by the picture: five pictures in twelve retraces.
void test_find_movie_player() {
    std::vector<uint8_t> code(0x800, 0);
    const auto put = [&](uint32_t at, std::initializer_list<uint32_t> words) {
        for (uint32_t word : words)
            for (int i = 0; i < 4; ++i) code[at++] = static_cast<uint8_t>(word >> (24 - 8 * i));
    };
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, code.data(), code.size()}};
    put(0x40, {0x3C608023u, 0x386377E0u, 0x3C608023u, 0x386377E0u, 0x80030190u, 0x1C00000Cu, 0x7C630214u, 0x80030174u,
               0x2C000000u, 0x40820158u, 0x3BE00000u});
    assert(riftwii::find_movie_player(text).pace == 0u);
    put(0x280, {0xA80D916Cu, 0x2C000002u, 0x4182002Cu, 0x38600000u, 0x4BFFDC7Du, 0x2C030001u, 0x40820014u, 0x3C60801Du,
                0x386329D4u, 0x4CC63182u, 0x480523FDu, 0x48065C2Du, 0x4BFFFFD0u});
    put(0x100, {0x3860FFFFu, 0x48000018u, 0x4BFAC12Du, 0x800D914Cu, 0x2C000000u, 0x4182FFF4u, 0x806D9148u});
    put(0x140, {0x3BA0FFFFu, 0x48000018u, 0x4BFAB8EDu, 0x800D914Cu, 0x2C000000u, 0x4182FFF4u, 0x83AD9148u});
    put(0x300, {0x38C02000u, 0x4805A5A1u, 0x906D9170u, 0x38000000u, 0x900D9178u, 0x38000001u, 0xB00D9164u});
    assert(riftwii::find_movie_player(text).pace == 0u);  // no previews yet
    // The previews, laid out as in Mario Party 8 (0x8006B0C8 to 0x8006B15C, and 0x8006BE18).
    put(0x4C8, {0x4181FFE4u}), put(0x500, {0x4181FFD0u});
    put(0x540, {0x7C1D0040u, 0x41800008u, 0x3BA00000u, 0x4BFA0B91u, 0x80010008u, 0x7C030040u, 0x4080FF04u, 0x4BFFFFF0u});
    put(0x600, {0x3B600000u, 0x4800000Cu, 0x3B7B0001u, 0x4BFA7299u, 0x806D9180u, 0x3863005Cu, 0x4805FFD1u, 0x2C030000u,
                0x4082FFE8u});
    const auto pace = riftwii::find_movie_player(text);
    assert(pace.pace == 0x80100040u);
    assert(pace.pace_words[0] == 0x808D9178u && pace.pace_words[4] == 0x908D9178u);
    assert(pace.yields[0] == 0x80100108u && pace.yields[1] == 0x80100148u);
    // The player is at 0x802377E0.
    assert(pace.loop == 0x80100294u && pace.reading == 0x80237890u);
    const auto goes_to = [&](std::size_t n) {
        const auto& change = pace.preview[n];
        const bool conditional = (change.word >> 26) == 16u;
        const uint32_t sign = conditional ? 0x8000u : 0x02000000u, bits = conditional ? 0xFFFCu : 0x03FFFFFCu;
        return change.address + (((change.word & bits) ^ sign) - sign);
    };
    const uint32_t retrace_wait = 0x80100280u + 44u + 0x65C2Cu;
    assert(pace.preview[0].address == 0x8010054Cu && goes_to(0) == retrace_wait && goes_to(1) == retrace_wait);
    assert(goes_to(2) == 0x80100554u + 4u - 0xFCu);  // where its bge went: 0x80100558 - 0xFC
    assert(pace.preview[3].address == 0x80100558u && goes_to(3) == retrace_wait);
    assert(goes_to(4) == 0x801004ACu);  // the first look: 0x801004C8 - 0x1C
    assert(pace.preview[5].address == 0x801004C8u && goes_to(5) == 0x80100558u);
    assert(pace.preview[6].address == 0x80100500u && goes_to(6) == 0x80100558u);
    assert(pace.preview[7].address == 0x80100600u && goes_to(7) == 0x8010060Cu + 0xFFFA7298u);
    for (std::size_t n = 8; n < 11; ++n)
        assert(pace.preview[n].address == 0x80100600u + 4 * (n - 7) && pace.preview[n].word == 0x60000000u);
    // "Not yet" goes where it went: 0x24 + 0x158 from the start of the check.
    assert((pace.pace_words[5] >> 16) == 0x4080u && 0x14u + (pace.pace_words[5] & 0xFFFCu) == 0x24u + 0x158u);
    int32_t word = 0;
    unsigned pictures = 0, wait = 0, longest = 0;
    for (unsigned retrace = 0; retrace < 1200; ++retrace) {
        word += static_cast<int16_t>(pace.pace_words[1] & 0xFFFFu);
        const bool picture = word < 0;
        if (picture) word += static_cast<int16_t>(pace.pace_words[3] & 0xFFFFu);
        assert(retrace != 0 || picture);
        wait = picture ? 0 : wait + 1;
        longest = std::max(longest, wait);
        pictures += picture;
    }
    assert(pictures == 500 && longest == 2);
    put(0x380, {0x806D9178u});  // the word has another use
    assert(riftwii::find_movie_player(text).pace == 0u);
}

// Whether a sleeping game thread waits for a read: Mario Super Sluggers' own
// queues, and the retraces of its loads.
void test_sleeps_for_read() {
    constexpr uint32_t kDraw = 0x80796B78u, kPicture = 0x80796948u, kDisc = 0x80797120u;
    rt_wnet_context context{};
    context.draw_queue = kDraw;
    context.retrace_queue = kPicture;
    uint32_t picture_wait = 0, update = 5000;
    const auto waits = [&](uint32_t queue, uint32_t now) {
        return wnet_sleeps_for_read(&context, queue, now, now - update, &picture_wait) != 0;
    };
    // Any other queue: the disc's, or that of a thread which waits for the disc.
    assert(waits(kDisc, update + 4) && waits(kDisc, update + 90));
    // The graphics chip ends by itself, however long the frame was.
    for (uint32_t now = update + 4; now < update + 120; ++now) assert(!waits(kDraw, now));
    // One picture at the end of a long frame, after the wait for the chip.
    assert(!waits(kPicture, update + 40) && !waits(kPicture, update + 41));
    // The next update; its long frame ends in such a wait again.
    update += 42;
    assert(!waits(kDraw, update + 30) && !waits(kPicture, update + 31) && !waits(kPicture, update + 32));
    // Picture after picture without an update: it waits for the read, and for the next ones too.
    assert(!waits(kPicture, update + 34) && waits(kPicture, update + 35) && waits(kPicture, update + 36));
    assert(!waits(kDraw, update + 37) && waits(kPicture, update + 60));
    // An update in between starts the count again, also as the retrace count wraps around.
    update = 0xFFFFFFFAu;
    assert(!waits(kPicture, update + 5) && !waits(kPicture, update + 8) && waits(kPicture, update + 9));
    // A game whose waits weren't found: each counts as one for a read, as before.
    context.draw_queue = context.retrace_queue = 0;
    assert(waits(kDraw, update + 20) && waits(kPicture, update + 20));
}

// Finding GXDrawDone's queue, with Mario Super Sluggers' distances and Kirby's
// Return to Dream Land's, where the wait is a function of its own.
void test_draw_queue_finder() {
    constexpr uint32_t kBase = 0x80100000u, kSleep = 0x100u;
    std::vector<uint8_t> code(0x1000, 0);
    const auto put = [&](uint32_t at, uint32_t word) { wnet_put_be32(code.data() + at, word); };
    const auto call = [&](uint32_t at, uint32_t target) { put(at, 0x48000001u | ((target - at) & 0x03FFFFFCu)); };
    put(0x0, 0x3DA08030u);  // lis r13, 0x8030
    put(0x4, 0x39AD0000u);  // addi r13, r13, 0
    put(0x8, 0x4E800020u);
    const uint32_t sleep[] = {0x9421FFF0u, 0x7C0802A6u, 0x90010014u, 0x7C7E1B78u, 0x48000001u, 0x3C808000u,
                              0x38000004u, 0x808400E4u, 0xB00402C8u, 0x93C402DCu, 0x80BE0000u, 0x4E800020u};
    put(kSleep - 4, 0x4E800020u);
    for (uint32_t i = 0; i < 12; ++i) put(kSleep + 4 * i, sleep[i]);
    const auto draw_done = [&](uint32_t at, uint32_t wait, uint32_t queue, uint32_t compare) {
        put(at, 0x3C804500u);              // lis r4, 0x4500
        put(at + 8, 0x38040002u);          // addi r0, r4, 2
        put(wait, 0x386D0000u | queue);    // addi r3, r13, queue
        call(wait + 4, kSleep);
        put(wait + 8, 0x880D09C0u);        // lbz r0, 0x9C0(r13)
        put(wait + 12, compare);
        put(wait + 16, 0x4182FFF0u);       // beq back
    };
    const std::vector<riftwii::CodeRange> text = {{kBase, code.data(), code.size()}};
    const auto wake = [&]() { return riftwii::find_wiinet_game_symbols(text, text, kBase).retrace_call; };
    put(0x600, 0x83ED0010u);
    put(0x604, 0x386D0020u);
    call(0x608, kSleep);
    put(0x60C, 0x800D0010u);
    put(0x610, 0x7C1F0040u);
    put(0x614, 0x4182FFF0u);
    put(0x700, 0x900D0010u);
    // Mario Sports Mix's distance from the count to the wakeup.
    put(0xB0C, 0x386D0020u);
    call(0xB10, 0xF00);
    assert(wake() == kBase + 0xB10);
    put(0xB00, 0x4E800020u);  // another function
    assert(wake() == 0);
    put(0xB00, 0);
    put(0xB14, 0x386D0020u);
    call(0xB18, 0xF00);
    assert(wake() == 0);
    put(0xB14, 0);
    assert(wake() == kBase + 0xB10);
    put(0x700, 0x900D0014u);
    assert(wake() == 0);
    const auto queue = [&]() { return riftwii::find_wiinet_game_symbols(text, text, kBase).draw_queue_addr; };
    assert(queue() == 0u);
    draw_done(0x200, 0x200 + 0x6C, 0x09B8u, 0x2C000000u);  // cmpwi
    assert(queue() == 0x803009B8u);
    draw_done(0x400, 0x400 + 0xA4, 0x09B8u, 0x28000000u);  // cmplwi; the same queue again
    assert(queue() == 0x803009B8u);
    draw_done(0x400, 0x400 + 0xA4, 0x09C8u, 0x28000000u);  // another queue: which one is not known
    assert(queue() == 0u);
    std::fill(code.begin() + 0x400, code.begin() + 0x500, 0);
    assert(queue() == 0x803009B8u);
    put(0x208, 0x38040003u);  // another command
    assert(queue() == 0u);
    put(0x208, 0x38040002u);
    put(0x200, 0x3C804700u);  // another register
    assert(queue() == 0u);
    put(0x200, 0x3C804500u);
    call(0x270, 0x180);  // not OSSleepThread
    assert(queue() == 0u);
    call(0x270, kSleep);
    put(0x278, 0x2C030000u);  // the comparison isn't of the flag
    assert(queue() == 0u);
    put(0x278, 0x2C000000u);
    assert(queue() == 0x803009B8u);
}

// Whether a retrace finds the game at rest.
void test_at_rest() {
    constexpr uint32_t kThread = 0x80500000u;
    rt_wnet_di_slot slots[RT_WNET_DI_SLOTS] = {};
    uint32_t waits = 0;
    const auto at_rest = [&](uint32_t running, uint32_t waiting) {
        return wnet_at_rest(slots, running, waiting, &waits) != 0;
    };
    assert(at_rest(0u, kThread));         // it waits for this retrace
    assert(!at_rest(0u, 0u));             // for the graphics chip
    assert(!at_rest(kThread, 0u));        // it works
    assert(!at_rest(kThread, kThread));   // another thread does
    for (uint8_t state : {uint8_t(1), uint8_t(2)}) {
        slots[RT_WNET_DI_SLOTS - 1].state = state;  // a read that comes back at an update
        // The game may go on drawing for a while.
        assert(!at_rest(0u, 0u) && !at_rest(0u, 0u) && !at_rest(0u, 0u));
        assert(at_rest(0u, 0u) && at_rest(0u, 0u));
        assert(at_rest(0u, kThread) && !at_rest(0u, 0u) && !at_rest(0u, 0u));
        slots[RT_WNET_DI_SLOTS - 1].state = 0;  // it came back, and the next one starts over
        assert(!at_rest(0u, 0u));
        slots[RT_WNET_DI_SLOTS - 1].state = state;
        for (int i = 0; i < 9; ++i) assert(!at_rest(kThread, 0u));  // it unpacks what came before
        assert(at_rest(0u, kThread));
    }
    for (uint8_t state : {uint8_t(WNET_DI_EARLY), uint8_t(WNET_DI_COMMAND)}) {
        slots[1].state = state;
        assert(!at_rest(0u, kThread) && !at_rest(0u, 0u));
    }
}

// Finding WPADGetAccGravityUnit: three halves stored twice behind one
// register, a channel and two calls.
void test_find_acc_gravity_unit() {
    std::vector<uint8_t> code(0x400, 0);
    const auto put = [&](uint32_t at, uint32_t word) { wnet_put_be32(code.data() + at, word); };
    const auto function = [&](uint32_t at) {
        const uint32_t words[] = {0x9421FFE0u, 0x5460103Au, 0x48000101u,                 // stwu, slwi r0, r3, 2, bl
                                  0xB01F0000u, 0xB01F0002u, 0xB01F0004u,                 // sth r0, 0/2/4(r31)
                                  0xB01F0000u, 0xB01F0002u, 0xB01F0004u, 0x48000101u, 0x4E800020u};
        for (uint32_t word : words) put(at, word), at += 4;
    };
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, code.data(), code.size()}};
    assert(riftwii::find_acc_gravity_unit(text) == 0u);
    function(0x80);
    assert(riftwii::find_acc_gravity_unit(text) == 0x80100080u);
    put(0x84, 0x60000000u);  // no channel
    assert(riftwii::find_acc_gravity_unit(text) == 0u);
    function(0x80);
    put(0x90, 0xB01F0006u);  // something else
    assert(riftwii::find_acc_gravity_unit(text) == 0u);
    function(0x80);
    function(0x200);  // two of them: neither is sure
    assert(riftwii::find_acc_gravity_unit(text) == 0u);
    assert(wnet_in_kpad(0x804A8550u, 0x804A9790u) && wnet_in_kpad(0x804A8550u, 0x804A8000u));
    assert(!wnet_in_kpad(0x804A8550u, 0x803861C4u) && !wnet_in_kpad(0x804A8550u, 0x804CAC50u));
}

// Finding the function every IOS call ends in: called after the request is
// loaded from the stack, by all of the library's calls alike.
void test_find_ipc_send() {
    constexpr uint32_t kBase = 0x80100000u, kSend = 0x100u, kIoctl = 0xD00u;
    std::vector<uint8_t> code(0x2000, 0);
    const auto put = [&](uint32_t at, uint32_t word) { wnet_put_be32(code.data() + at, word); };
    const auto call = [&](uint32_t at, uint32_t target) { put(at, 0x48000001u | ((target - at) & 0x03FFFFFCu)); };
    const auto library_call = [&](uint32_t at, uint32_t target) {
        put(at, 0x80610008u);      // lwz r3, 8(r1)
        put(at + 4, 0x7FA4EB78u);  // mr r4, r29
        call(at + 8, target);
    };
    const std::vector<riftwii::CodeRange> text = {{kBase, code.data(), code.size()}};
    const auto found = [&]() { return riftwii::find_ipc_send(text, kBase + kIoctl); };
    put(kSend, 0x9421FFE0u);
    assert(found() == 0u);
    for (uint32_t at = 0x700; at <= 0xD00; at += 0x100) library_call(at + 0x80, kSend);
    assert(found() == kBase + kSend);
    library_call(kIoctl + 0x80, 0x200);  // this one goes elsewhere: the others don't
    assert(found() == 0u);
    assert(riftwii::find_ipc_send(text, 0) == 0u && riftwii::find_ipc_send(text, kBase + 0x4000u) == 0u);
}

// Finding that code: the reset register set, a wait on the clock, cleared,
// another wait, all in one function.
void test_find_graphics_reset() {
    constexpr uint32_t kBase = 0x80100000u, kClock = 0x20u;
    std::vector<uint8_t> code(0x1000, 0);
    const auto put = [&](uint32_t at, uint32_t word) { wnet_put_be32(code.data() + at, word); };
    const auto call = [&](uint32_t at, uint32_t target) { put(at, 0x48000001u | ((target - at) & 0x03FFFFFCu)); };
    const uint32_t clock[] = {0x7C6D42E6u, 0x7C8C42E6u, 0x7CAD42E6u, 0x7C032800u, 0x4082FFF0u, 0x4E800020u};
    for (uint32_t i = 0; i < 6; ++i) put(kClock + 4 * i, clock[i]);
    // A function of 0x40 bytes that does so.
    const auto reset = [&](uint32_t at) {
        put(at + 0x00, 0x9421FFE0u);  // stwu r1, -32(r1)
        call(at + 0x04, kClock);      // the wait for the copy before it
        put(at + 0x08, 0x3C60CC00u);  // lis r3, 0xCC00
        put(at + 0x0C, 0x38000001u);  // li r0, 1
        put(at + 0x10, 0x90033018u);  // stw r0, 0x3018(r3)
        call(at + 0x14, kClock);
        put(at + 0x18, 0x7C9E2378u);  // mr r30, r4
        call(at + 0x1C, kClock);
        put(at + 0x20, 0x3C60CC00u);
        put(at + 0x24, 0x3BA00000u);  // li r29, 0
        put(at + 0x28, 0x93A33018u);  // stw r29, 0x3018(r3)
        call(at + 0x2C, kClock);
        call(at + 0x30, kClock);
        put(at + 0x34, 0x60000000u);
        put(at + 0x38, 0x38210020u);  // addi r1, r1, 32
        put(at + 0x3C, 0x4E800020u);
    };
    const std::vector<riftwii::CodeRange> text = {{kBase, code.data(), code.size()}};
    const auto found = [&](uint32_t start, uint32_t bytes) {
        const riftwii::WiinetGameSymbols syms = riftwii::find_wiinet_game_symbols(text, text, kBase);
        assert(syms.os_get_system_time == kBase + kClock);
        return syms.gx_reset_start == start && syms.gx_reset_bytes == bytes;
    };
    assert(found(0, 0));
    reset(0x200);
    assert(found(kBase + 0x200, 0x40));
    // The shutdown's copy next to it, 12 bytes of padding between them.
    reset(0x24C);
    assert(found(kBase + 0x200, 0x8C));
    put(0x240, 0x60000000u);  // a nop is padding too
    assert(found(kBase + 0x200, 0x8C));
    // Code between them may read the shared clock: nothing is taken.
    call(0x244, kClock);
    assert(found(0, 0));
    put(0x240, 0);
    put(0x244, 0);
    // One far away isn't the SDK's pair: nothing is taken.
    reset(0x800);
    assert(found(0, 0));
    std::fill(code.begin() + 0x800, code.begin() + 0x840, 0);
    std::fill(code.begin() + 0x24C, code.begin() + 0x28C, 0);
    assert(found(kBase + 0x200, 0x40));
    // Another register, no wait while the reset is on, or never let go.
    put(0x210, 0x90033014u);
    assert(found(0, 0));
    reset(0x200);
    put(0x214, 0x60000000u);
    put(0x21C, 0x60000000u);
    assert(found(0, 0));
    reset(0x200);
    put(0x224, 0x3BA00001u);
    assert(found(0, 0));
    // The register holds something else by the time of the store: a load
    // over the chip's address, a move over the 1, a call after the address.
    reset(0x200);
    put(0x204, 0x3C60CC00u);  // lis r3, 0xCC00
    put(0x208, 0x80610008u);  // lwz r3, 8(r1)
    assert(found(0, 0));
    put(0x204, 0x38000001u);  // li r0, 1
    put(0x208, 0x3C60CC00u);
    assert(found(kBase + 0x200, 0x40));
    put(0x20C, 0x7C802378u);  // mr r0, r4
    assert(found(0, 0));
    reset(0x200);
    put(0x218, 0x3C60CC00u);  // before the second wait's call
    put(0x220, 0x60000000u);
    assert(found(0, 0));
    // Code that ends in the middle of it.
    reset(0x200);
    const std::vector<riftwii::CodeRange> cut = {{kBase, code.data(), 0x230}};
    assert(riftwii::find_wiinet_game_symbols(cut, cut, kBase).gx_reset_bytes == 0u);
}

// A busy wait on the clock makes an update after a fixed number of reads
// (the same read on both consoles); a normal frame's few reads don't.
void test_clock_spin_and_frame_time() {
    uint32_t reads = 0;
    for (uint32_t i = 1; i < WNET_CLOCK_SPIN_READS; ++i) assert(!wnet_clock_read_updates(&reads, 0));
    assert(wnet_clock_read_updates(&reads, 0));
    assert(reads == 0u);
    for (uint32_t i = 1; i < WNET_CLOCK_SPIN_READS; ++i) assert(!wnet_clock_read_updates(&reads, 0));
    assert(wnet_clock_read_updates(&reads, 0));
    for (uint32_t i = 1; i < WNET_CLOCK_SPIN_READS_MANY; ++i) assert(!wnet_clock_read_updates(&reads, 1));
    assert(wnet_clock_read_updates(&reads, 1) && reads == 0);

    // Frame time runs at the TV's 59.94 Hz: one frame is 16,683 us, never short.
    assert(wnet_frame_time(0, 1012500u) == 0u);
    assert(wnet_frame_time(2, 1012500u) == 2027025u);
    assert(wnet_frame_time(5178816, 1012500u) == 5248794751200ull);  // a day of frames, no overflow
    for (uint32_t f = 1; f < 100000; f += 997) {
        const uint64_t us = wnet_frame_time(f, 1012500u) * 1000000u / 60750000u;
        assert(us >= 16683ull * f);
    }

    // Before the first update each main-thread read is 1/256 of a frame, so
    // a game's start-up seed is the same on both consoles and the clock never
    // runs backwards into the frame time that follows.
    // The disc driver's own reads, with interrupts off, don't move the clock.
    wnet_pre_clock startup{};
    assert(wnet_startup_step(&startup, 1) == 1u && wnet_startup_step(&startup, 0) == 1u);
    assert(wnet_startup_step(&startup, 0) == 1u && wnet_startup_step(&startup, 1) == 2u);
    // A loop with interrupts off that waits for time to pass still ends.
    for (uint32_t read = 0; read < WNET_MASKED_READS; ++read) assert(wnet_startup_step(&startup, 0) == 2u);
    assert(wnet_startup_step(&startup, 0) == 3u && wnet_startup_step(&startup, 0) == 4u);
    assert(wnet_startup_step(&startup, 1) == 5u && wnet_startup_step(&startup, 0) == 5u);
    assert(wnet_pre_gate_time(0, 1012500u) == 0u);
    assert(wnet_pre_gate_time(1, 1012500u) == 3955u);
    assert(wnet_pre_gate_time(256, 1012500u) <= 1012500u);
    assert(wnet_pre_gate_time(0xFFFFFFFFu, 1012500u) == 3955ull * 0xFFFFFFFFull);  // no overflow
    assert(wnet_pre_gate_time(3, 100u) == 3u);

    // NSMBW hashed the clock after 81 and 83 start-up reads respectively.
    const uint64_t host = wnet_pre_gate_time(81, 1012500u);
    const uint64_t guest = wnet_pre_gate_time(83, 1012500u);
    const uint64_t elapsed = wnet_frame_time(47, 1012500u);
    assert(wnet_game_time(host, 0, 1012500u) == 1012500u);
    assert(wnet_game_time(host, elapsed, 1012500u) == wnet_game_time(guest, elapsed, 1012500u));
    const uint64_t slow = wnet_pre_gate_time(300, 1012500u);
    assert(wnet_game_time(slow, 0, 1012500u) == slow);
    assert(wnet_game_time(slow, elapsed, 1012500u) == elapsed + 1012500u);

    // Each thread keeps its own start-up count, so the order threads read in
    // can't change what one of them sees; a thread that finds every slot
    // taken isn't listed.
    struct wnet_pre_clock slots[WNET_PRE_CLOCK_SLOTS] = {};
    struct wnet_pre_clock* a = wnet_thread_clock(slots, 0x80500000u);
    struct wnet_pre_clock* b = wnet_thread_clock(slots, 0x80600000u);
    assert(a != nullptr && b != nullptr && a != b);
    assert(wnet_clock_step(a, 0) == 1u && wnet_clock_step(a, 0) == 2u && wnet_clock_step(b, 0) == 1u);
    assert(wnet_thread_clock(slots, 0x80500000u) == a && wnet_thread_clock(slots, 0x80600000u)->reads == 1u);
    for (uint32_t t = 2; t < WNET_PRE_CLOCK_SLOTS; ++t) assert(wnet_thread_clock(slots, 0x80700000u + t) != nullptr);
    assert(wnet_thread_clock(slots, 0x80800000u) == nullptr);
    assert(wnet_thread_clock(slots, 0x80500000u)->reads == 2u);

    // Once updates pass, they take up the steps a thread was ahead: its
    // clock never goes back, and doesn't run fast however often it reads.
    uint32_t frame = 5, before = 0;
    for (uint32_t read = 0; read < 100000; ++read) {
        if (read % 40 == 0) ++frame;
        if (read % 9000 == 0) frame += 3;
        const uint32_t now = frame * WNET_CLOCK_STEPS + wnet_clock_step(a, frame);
        assert(now > before && now <= (frame + 1) * WNET_CLOCK_STEPS);
        before = now;
    }
    // A thread that waits on the clock while the game stands still gets there.
    for (uint32_t read = 0; read < 1000; ++read) wnet_clock_step(b, frame);
    assert(b->reads == 1000u && wnet_clock_step(b, frame + 1) == 1000u - WNET_CLOCK_STEPS + 1u);
    assert(wnet_clock_step(b, frame + 9) == 1u);
}

// Use steady samples to separate travel time from the extra allowance for jitter.
static unsigned sampled_delay(const riftwii::WiinetConfig& config, const std::vector<uint32_t>& trips_ms) {
    riftwii::WiinetTrips trips[riftwii::kMaxWiinetPeers]{};
    assert(trips_ms.size() == config.peer_count);
    for (unsigned peer = 0; peer < config.peer_count; ++peer) {
        for (unsigned sample = 0; sample < 12; ++sample) trips[peer].add(trips_ms[peer]);
    }
    return riftwii::wiinet_sampled_delay(config, trips);
}

void test_setup_config() {
    riftwii::WiinetConfig config;
    std::string error;
    auto parse = [&](const std::string& text) {
        return riftwii::parse_wiinet_config(text, config, error);
    };
    assert(parse("role=host\nport=53800\npeer=127.0.0.1:53801\nseats=2\nslack=3\n"));
    assert(config.enabled && config.local_count == 2 && config.peer_ports[0] == 53801);
    assert(sampled_delay(config, {10}) == 3);
    assert(sampled_delay(config, {0}) == 2);
    assert(parse("role host\nlocal 1\ndelay 5"));
    assert(config.local_count == 1 && wiinet_sampled_delay(config, nullptr) == 5);
    assert(parse("role host\nlocal 1"));
    assert(config.delay == 0 && sampled_delay(config, {20}) == 3);
    assert(sampled_delay(config, {150}) == 7);
    assert(parse("role host\nplayers 3\nlocal_seats 2\nslack 2\ndelay 0"));
    assert(config.local_count == 2 && sampled_delay(config, {160}) == 6);
    assert(sampled_delay(config, {500}) == WNET_MAX_DELAY);
    assert(parse("role host\nslack 8"));
    assert(sampled_delay(config, {20}) == 5);
    /* Idle frames are batched only with 6 or more frames spare after the
     * trip: delay 9 over a home network (one update each way) sends in twos. */
    assert(riftwii::wiinet_batch(WNET_DEFAULT_BATCH, WNET_DEFAULT_DELAY, 20) == 2);
    assert(riftwii::wiinet_batch(2, WNET_DEFAULT_DELAY, 20) == 2);
    assert(riftwii::wiinet_batch(WNET_DEFAULT_BATCH, 9, 150) == 1);
    /* Normal over the internet (US-Europe, 198 ms): every frame goes out. */
    assert(riftwii::wiinet_batch(WNET_DEFAULT_BATCH, 11, 198) == 1);
    /* Normal on a home network (delay 5): every frame too. */
    assert(riftwii::wiinet_batch(WNET_DEFAULT_BATCH, 5, 5) == 1);
    assert(riftwii::wiinet_batch(WNET_DEFAULT_BATCH, 2, 500) == 1);
    assert(riftwii::wiinet_batch(0, 12, 0) == 1);
    for (unsigned delay = 1; delay <= WNET_MAX_DELAY; ++delay) {
        for (unsigned rtt = 0; rtt <= 400; rtt += 10) {
            const unsigned batch = riftwii::wiinet_batch(WNET_DEFAULT_BATCH, static_cast<std::uint8_t>(delay), rtt);
            assert(batch >= 1 && batch <= WNET_DEFAULT_BATCH);
        }
    }
    assert(!parse("role guest\nseats 257"));
    assert(!parse("role guest\nseats 2\nplayers 2"));
    assert(!parse("role host\nslack -1"));
    assert(!parse("role host\nport 65536"));
    assert(!parse("role host\nport 0"));
    assert(!parse("role guest\nport 12x"));
    assert(parse("role guest\nport 65535"));
    /* A bad number is refused, never wrapped or read as 0 (0 is "off" for the
     * test switches, so the run would pass without its fault). */
    for (const char* bad : {"batch 256", "batch 257", "batch -1", "batch abc", "fault x 240", "fault 1 x", "fault 1",
                            "fault 2 240", "fault 4 240"})
        assert(!parse(std::string("role host\nseats 1\n") + bad) && !error.empty());
    assert(parse("role host\nseats 1\nbatch 0") && config.max_batch == 0);
    assert(parse("role host\nseats 1\nbatch 255") && config.max_batch == 255);
    assert(parse("role host\nseats 1\nfault 1 240"));
    assert(config.fault_type == 1 && config.fault_frame == 240);
    assert(parse("role host\nseats 1\nfault 0"));
    assert(config.fault_type == 0);
    // Written on Windows: CRLF endings, tabs, a comment, no final newline.
    assert(parse("role\thost\r\n# a comment\r\nport 53800\r\npeer\t127.0.0.1:53801  \r\nseats 2"));
    assert(config.enabled && config.local_count == 2 && config.local_port == 53800 && config.peer_ports[0] == 53801);
    assert(!parse("role host\r\nseats\r\n"));  // a key with no value is refused, CR or not
    // The save everyone starts from: the host's unless the room says fresh.
    assert(parse("role host\nseats 1") && !config.fresh_save);
    assert(parse("role host\nseats 1\nsave fresh") && config.fresh_save);
    assert(parse("role guest\nseats 1\nsave FRESH") && config.fresh_save);
    assert(parse("role host\nseats 1\nsave host") && !config.fresh_save);
    assert(!parse("role host\nseats 1\nsave mine"));

    // A host lists one peer line per guest. The longest trip sets the
    // relay's delay: two one-way legs through the host plus the relay margin.
    assert(parse("role host\nport 53800\npeer 192.168.1.21:53801\npeer 192.168.1.22:53802\n"
                 "peer 192.168.1.23:53803\nplayers 4\nlocal 1\nslack 4\n"));
    assert(config.peer_count == 3);
    assert(config.peer_ips[0] == ((192u << 24) | (168u << 16) | (1u << 8) | 21u));
    assert(config.peer_ports[1] == 53802 && config.peer_ports[2] == 53803);
    assert(config.peer_ips[2] == ((192u << 24) | (168u << 16) | (1u << 8) | 23u));
    assert(riftwii::wiinet_relays(config));
    assert(!riftwii::wiinet_needs_port_map(config, 0xC0A8010Au, 0xFFFFFF00u));
    config.peer_ips[2] = 0xCB007107u;
    assert(riftwii::wiinet_needs_port_map(config, 0xC0A8010Au, 0xFFFFFF00u));
    config.peer_ips[2] = ((192u << 24) | (168u << 16) | (1u << 8) | 23u);
    assert(sampled_delay(config, {20, 160, 40}) == 2 * 5 + 4);
    config.delay = 5;
    assert(wiinet_sampled_delay(config, nullptr) == 5);
    config.delay = 0;
    // The batch spare counts the relay's second leg too.
    assert(riftwii::wiinet_batch(8, 12, 100, true) == 1);
    assert(riftwii::wiinet_batch(8, 12, 100, false) == 2);
    // A single peer keeps the two-console delay.
    assert(parse("role host\nlocal 1\npeer 192.168.1.21:53801\nslack 4\n"));
    assert(config.peer_count == 1 && !riftwii::wiinet_relays(config));
    assert(config.peer_ips[0] == ((192u << 24) | (168u << 16) | (1u << 8) | 21u));
    assert(sampled_delay(config, {160}) == 7);
    // A guest knows the first seat of its range from the setup.
    assert(parse("role guest\nlocal 1\nstart 1\nplayers 3\npeer 192.168.1.20:53801\n"));
    assert(config.local_start == 1 && config.peer_count == 1 && !riftwii::wiinet_relays(config));
    assert(sampled_delay(config, {160}) == 7);
    assert(!parse("role host\nlocal 1\npeer 1.1.1.1\npeer 1.1.1.2\npeer 1.1.1.3\npeer 1.1.1.4\n"));
    assert(!parse("role guest\nlocal 1\npeer 1.1.1.1\npeer 1.1.1.2\n"));
    assert(!parse("role guest\nlocal 1\nstart 4\nplayers 4\n"));
    assert(!parse("role guest\nlocal 2\nstart 2\nplayers 3\n"));
    // Hand-written hex, flag, and IPv4 parsers (no sscanf/strtoul in plugin).
    assert(parse("role host\nlocal 1\nrng 0x80123456 80abcdef\nclock 0\ndi_hold 0\nlow_bw 0\n"));
    assert(config.rng_addrs[0] == 0x80123456u && config.rng_addrs[1] == 0x80ABCDEFu);
    assert(config.rng_addrs[2] == 0u && config.rng_addrs[3] == 0u);
    assert(!config.clock_sync && !config.di_hold && !config.low_bw);
    assert(parse("role host\nlocal 1\nrng FFFFFFFF\nclock 1\ndi_hold 1\nlow_bw 1\n"));
    assert(config.rng_addrs[0] == 0xFFFFFFFFu && config.clock_sync && config.di_hold && config.low_bw);
    assert(!parse("role host\nlocal 1\npeer 256.0.0.1:53801\n"));
    assert(!parse("role host\nlocal 1\npeer 192.168.1:53801\n"));
    assert(!parse("role host\nlocal 1\npeer 192.168.1.1x:53801\n"));
    assert(!parse("role host\nlocal 1\npeer 192.168.1.1.2\n"));
    assert(!parse("role host\nlocal 1\npeer 192.168.1.1:0\n"));
    assert(!parse("role host\nlocal 1\npeer 192.168.1.1:65536\n"));
}

uint32_t float_bits(float v) {
    uint32_t b = 0;
    std::memcpy(&b, &v, sizeof(b));
    return b;
}

float bits_float(uint32_t b) {
    float v = 0.0f;
    std::memcpy(&v, &b, sizeof(v));
    return v;
}

void test_quantization() {
    assert(wnet_quantize_pos(float_bits(0.0f)) == 0);
    assert(wnet_dequantize_pos(0) == 0u);

    const int16_t p1 = wnet_quantize_pos(float_bits(1.0f));
    assert(p1 == 256);
    assert(wnet_dequantize_pos(p1) == 0x3F800000u);

    const int16_t pm1 = wnet_quantize_pos(float_bits(-1.0f));
    assert(pm1 == -256);
    assert(wnet_dequantize_pos(pm1) == 0xBF800000u);

    assert(wnet_quantize_pos(float_bits(5.0f)) == 511);
    assert(wnet_quantize_pos(float_bits(-5.0f)) == -511);
    assert(wnet_quantize_pos(0x7FC00000u) == 0); /* NaN */

    /* Acceleration: 8-bit signed, 1/32 g units */
    assert(wnet_quantize_acc(float_bits(-1.0f)) == -32);
    assert(wnet_dequantize_acc(-32) == 0xBF800000u);
    const int8_t ax = wnet_quantize_acc(float_bits(0.75f));
    assert(ax == 24);
    assert(std::fabs(bits_float(wnet_dequantize_acc(ax)) - 0.75f) < 1e-4f);
    assert(wnet_quantize_acc(float_bits(10.0f)) == 127);
    assert(wnet_quantize_acc(float_bits(-10.0f)) == -127);

    /* Sticks & triggers: 8-bit */
    assert(wnet_quantize_stick(float_bits(1.0f)) == 127);
    assert(wnet_dequantize_stick(127) == 0x3F800000u);
    assert(wnet_quantize_stick(float_bits(-1.0f)) == -127);
    assert(wnet_dequantize_stick(-127) == 0xBF800000u);
    assert(wnet_quantize_trig(float_bits(1.0f)) == 255);
    assert(wnet_dequantize_trig(255) == 0x3F800000u);
    assert(wnet_quantize_trig(float_bits(-0.5f)) == 0);
}

void test_kpad_tilt() {
    // Settled SMNE01 readings without a sensor bar, rounded to the wire's 1/32 g.
    struct Pose {
        int8_t acc_x, acc_y, acc_z;
        float magnitude, vertical_x, vertical_y;
    };
    const Pose poses[] = {
        {0, -32, 0, 1.0f, 1.0f, 0.0f},
        {-32, 0, 0, 1.0f, 1.0f, 0.0f},
        {32, 0, 0, 1.0f, 1.0f, 0.0f},
        {0, -28, 13, 0.9724f, 0.9097f, -0.4153f},
        {0, -28, -13, 0.9724f, 0.9097f, 0.4153f},
        {-10, -26, 13, 0.9540f, 0.9060f, -0.4233f},
        {0, 0, 32, 1.0f, 0.0f, -1.0f},
        {0, 0, -32, 1.0f, 0.0f, 1.0f},
        {0, 0, 0, 0.0f, 1.0f, 0.0f},
    };
    for (uint32_t size : {132u, WNET_KPAD_2006_BYTES, 176u, 192u}) {
        for (const Pose& pose : poses) {
            wnet_seat_input input{};
            input.acc_x = pose.acc_x;
            input.acc_y = pose.acc_y;
            input.acc_z = pose.acc_z;
            uint8_t status[192];
            assert(wnet_input_to_kpad(&input, &input, status, size, nullptr) == 1);
            const auto field = [&](uint32_t offset) { return bits_float(wnet_be32(status + offset)); };
            assert(std::fabs(field(WNET_KPAD_ACC_VALUE) - pose.magnitude) < 0.016f);
            assert(field(WNET_KPAD_ACC_SPEED) == 0.0f);
            assert(field(WNET_KPAD_HORIZON_X) == 1.0f);
            assert(field(WNET_KPAD_HORIZON_Y) == 0.0f);
            assert(field(WNET_KPAD_DIST) == 1.0f);
            assert(std::fabs(field(WNET_KPAD_VERTICAL_X) - pose.vertical_x) < 0.016f);
            assert(std::fabs(field(WNET_KPAD_VERTICAL_Y) - pose.vertical_y) < 0.016f);
        }
    }
}

void test_kpad_roundtrip_symmetry() {
    uint8_t raw[176];
    std::memset(raw, 0, sizeof(raw));
    wnet_put_be32(raw + WNET_KPAD_HOLD, 0x0904u);
    wnet_put_be32(raw + WNET_KPAD_POS_X, float_bits(0.45f));
    wnet_put_be32(raw + WNET_KPAD_POS_Y, float_bits(-0.625f));
    wnet_put_be32(raw + WNET_KPAD_ACC_X, float_bits(0.125f));
    wnet_put_be32(raw + WNET_KPAD_ACC_Y, float_bits(-1.0f));
    wnet_put_be32(raw + WNET_KPAD_ACC_Z, float_bits(0.0f));
    raw[WNET_KPAD_DEV_TYPE] = WNET_DEV_FREESTYLE;
    raw[WNET_KPAD_WPAD_ERR] = 0;
    raw[WNET_KPAD_DPD_VALID] = 2;
    wnet_put_be32(raw + WNET_KPAD_FS_STICK_X, float_bits(0.5f));
    wnet_put_be32(raw + WNET_KPAD_FS_STICK_Y, float_bits(-0.75f));

    wnet_seat_input in{};
    wnet_kpad_to_input(raw, sizeof(raw), 1, 0, WNET_DEV_FREESTYLE, nullptr, &in);
    assert(in.dev_type == WNET_DEV_FREESTYLE);
    assert(in.hold == 0x0904u);
    assert(in.dpd_valid == 2);

    uint8_t out_a[176];
    int32_t err_a = 99;
    const int32_t cnt_a = wnet_input_to_kpad(&in, nullptr, out_a, sizeof(out_a), &err_a);
    assert(cnt_a == 1 && err_a == 0);
    assert(wnet_be32(out_a + WNET_KPAD_TRIG) == 0x0904u);
    assert(wnet_be32(out_a + WNET_KPAD_RELEASE) == 0u);
    assert(out_a[WNET_KPAD_DATA_FORMAT] == 5u);

    /* Classic Controller roundtrip (MKWii 132-byte status). */
    uint8_t cl[132];
    std::memset(cl, 0, sizeof(cl));
    cl[WNET_KPAD_DEV_TYPE] = WNET_DEV_CLASSIC;
    wnet_put_be32(cl + WNET_KPAD_CL_HOLD, 0x0010u);
    wnet_put_be32(cl + WNET_KPAD_CL_AXES, float_bits(-0.8f));
    wnet_put_be32(cl + WNET_KPAD_CL_AXES + 16u, float_bits(1.0f));
    wnet_seat_input cl_in{};
    wnet_kpad_to_input(cl, sizeof(cl), 1, 0, WNET_DEV_CLASSIC, nullptr, &cl_in);
    assert(cl_in.dev_type == WNET_DEV_CLASSIC);
    assert(cl_in.cl_hold == 0x0010u);
    assert(cl_in.l_trig == 255);
    uint8_t cl_out[132];
    int32_t cl_err = 99;
    assert(wnet_input_to_kpad(&cl_in, nullptr, cl_out, sizeof(cl_out), &cl_err) == 1);
    assert(cl_err == 0);
    assert(cl_out[WNET_KPAD_DATA_FORMAT] == 7u);
    assert(wnet_be32(cl_out + WNET_KPAD_CL_HOLD) == 0x0010u);

    raw[WNET_KPAD_WPAD_ERR] = 0xfe;
    wnet_seat_input transient{};
    wnet_kpad_to_input(raw, 132, 1, 0, WNET_DEV_CORE, nullptr, &transient);
    assert(transient.dev_type == WNET_DEV_CORE && transient.wpad_err == 0);
    assert(transient.hold == 0 && transient.acc_y == -32 && transient.dpd_valid == 0);

    /* Disconnected remote returns 0 samples and err = -1. */
    wnet_seat_input none{};
    wnet_kpad_to_input(raw, sizeof(raw), 0, -1, WNET_DEV_NONE, nullptr, &none);
    assert(none.dev_type == WNET_DEV_NONE);
    assert(wnet_input_to_kpad(&none, nullptr, out_a, sizeof(out_a), &err_a) == 0);
    assert(err_a == -1 && out_a[WNET_KPAD_DEV_TYPE] == WNET_DEV_NONE);
}

// The 2006 KPAD's 136-byte status (Excite Truck, Marvel: Ultimate Alliance):
// the device type is a word at 0x5C, the pointer flag at 0x84 and the error
// at 0x85; the 2007 places (0x5D-0x5F) must stay untouched on the way back.
void test_kpad_2006_layout() {
    uint8_t raw[WNET_KPAD_2006_BYTES];
    std::memset(raw, 0, sizeof(raw));
    wnet_put_be32(raw + WNET_KPAD_HOLD, 0x0800u);
    wnet_put_be32(raw + WNET_KPAD_POS_X, float_bits(0.25f));
    wnet_put_be32(raw + WNET_KPAD_ACC_Y, float_bits(-1.0f));
    wnet_put_be32(raw + WNET_KPAD_DEV_TYPE, WNET_DEV_FREESTYLE);
    raw[WNET_KPAD_2006_DPD_VALID] = 2;
    raw[WNET_KPAD_2006_WPAD_ERR] = 0;
    wnet_put_be32(raw + WNET_KPAD_FS_STICK_X, float_bits(0.5f));
    wnet_put_be32(raw + WNET_KPAD_FS_STICK_Y, float_bits(-0.75f));

    wnet_seat_input in{};
    wnet_kpad_to_input(raw, sizeof(raw), 1, 0, WNET_DEV_FREESTYLE, nullptr, &in);
    assert(in.dev_type == WNET_DEV_FREESTYLE && in.wpad_err == 0);
    assert(in.hold == 0x0800u && in.dpd_valid == 2);
    assert(in.stick_x > 0 && in.stick_y < 0);

    uint8_t out[WNET_KPAD_2006_BYTES];
    int32_t err = 99;
    assert(wnet_input_to_kpad(&in, nullptr, out, sizeof(out), &err) == 1 && err == 0);
    assert(wnet_be32(out + WNET_KPAD_DEV_TYPE) == WNET_DEV_FREESTYLE);
    assert(out[WNET_KPAD_2006_DPD_VALID] == 2 && out[WNET_KPAD_2006_WPAD_ERR] == 0);
    assert(wnet_be32(out + WNET_KPAD_HOLD) == 0x0800u);
    wnet_seat_input back{};
    wnet_kpad_to_input(out, sizeof(out), 1, 0, WNET_DEV_FREESTYLE, nullptr, &back);
    assert(std::memcmp(&back, &in, sizeof(in)) == 0);

    // A sample with an error: only the probe's device counts.
    raw[WNET_KPAD_2006_WPAD_ERR] = 0xfe;
    wnet_seat_input transient{};
    wnet_kpad_to_input(raw, sizeof(raw), 1, 0, WNET_DEV_CORE, nullptr, &transient);
    assert(transient.dev_type == WNET_DEV_CORE && transient.hold == 0 && transient.dpd_valid == 0);

    // A Wii Remote that's gone: the error goes where a 2006 game looks.
    wnet_seat_input none{};
    wnet_kpad_to_input(raw, sizeof(raw), 0, -1, WNET_DEV_NONE, nullptr, &none);
    assert(wnet_input_to_kpad(&none, nullptr, out, sizeof(out), &err) == 0 && err == -1);
    assert(wnet_be32(out + WNET_KPAD_DEV_TYPE) == WNET_DEV_NONE && out[WNET_KPAD_2006_WPAD_ERR] == 0xFFu);
}

void test_seat_map() {
    wnet_seat_map host{}, guest{};
    assert(wnet_seat_map_init(&host, WNET_ROLE_HOST, 4, 2, 0));
    assert(wnet_seat_map_init(&guest, WNET_ROLE_GUEST, 4, 2, 2));

    assert(wnet_seat_is_local(&host, 0) && wnet_seat_to_phys(&host, 0) == 0);
    assert(wnet_seat_is_local(&host, 1) && wnet_seat_to_phys(&host, 1) == 1);
    assert(!wnet_seat_is_local(&host, 2) && wnet_seat_to_phys(&host, 2) == 0xFFu);

    assert(!wnet_seat_is_local(&guest, 0) && !wnet_seat_is_local(&guest, 1));
    assert(wnet_seat_is_local(&guest, 2) && wnet_seat_to_phys(&guest, 2) == 0);
    assert(wnet_seat_is_local(&guest, 3) && wnet_seat_to_phys(&guest, 3) == 1);

    char buf[160];
    wnet_seat_map p2_only{};
    assert(wnet_seat_map_init(&p2_only, WNET_ROLE_GUEST, 2, 1, 1));
    /* A start so high that start + count wraps is refused, not seat 255. */
    wnet_seat_map wrapped{};
    assert(!wnet_seat_map_init(&wrapped, WNET_ROLE_GUEST, 2, 1, UINT32_MAX));
    assert(!wnet_seat_map_init(&wrapped, WNET_ROLE_GUEST, 2, 1, 2));
    wnet_format_seat_note(&p2_only, buf, sizeof(buf));
    assert(std::strcmp(buf, "You are player 2. Use Wii Remote 1; it plays as player 2. Other Wii Remotes are turned off.") == 0);

    wnet_format_seat_note(&guest, buf, sizeof(buf));
    assert(std::strcmp(buf, "You are players 3-4. Use Wii Remotes 1-2; they play as players 3-4. Other Wii Remotes are turned off.") == 0);
}

void test_lockstep_exchange_and_loss() {
    wnet_seat_map host_map{}, guest_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&guest_map, WNET_ROLE_GUEST, 2, 1, 1));

    wnet_sync host{}, guest{};
    wnet_sync_init(&host, &host_map, 8, 7, WNET_FLAG_LOW_BW);
    wnet_sync_init(&guest, &guest_map, 8, 7, WNET_FLAG_LOW_BW);

    /* Startup frames 0..7 are pre-ready on both consoles. */
    for (uint32_t f = 0; f < 8; ++f) {
        assert(wnet_sync_frame_ready(&host, f));
        assert(wnet_sync_frame_ready(&guest, f));
        for (const auto* sync : {&host, &guest}) {
            const auto* slot = wnet_sync_get_slot(sync, f);
            for (unsigned seat = 0; seat < 2; ++seat) {
                const auto& input = slot->seats[seat];
                assert(input.dev_type == WNET_DEV_CORE && input.wpad_err == 0);
                assert(input.hold == 0 && input.acc_y == -32);
            }
            assert(slot->seats[2].dev_type == WNET_DEV_NONE);
            assert(slot->seats[3].dev_type == WNET_DEV_NONE);
        }
    }
    assert(!wnet_sync_frame_ready(&host, 8));

    uint8_t pkt[WNET_MAX_PACKET_BYTES];
    wnet_rx_info rx{};
    uint32_t idle_pkts = 0, idle_bytes = 0;
    bool dropped = false;

    /* Run 120 idle frames (2 seconds at 60 fps): batching keeps idle < 10 pkt/s & < 1 KB/s. */
    for (uint32_t tick = 0; tick < 120; ++tick) {
        const uint32_t target = tick + 8;
        wnet_seat_input h_in[WNET_MAX_SEATS]{}, g_in[WNET_MAX_SEATS]{};
        h_in[0].dev_type = WNET_DEV_CORE;
        h_in[0].acc_y = -32;
        g_in[0].dev_type = WNET_DEV_CORE;
        g_in[0].acc_y = -32;

        wnet_sync_record_local(&host, target, h_in, 0);
        wnet_sync_record_local(&guest, target, g_in, 0);

        if (wnet_sync_should_send(&host, target, 0)) {
            const size_t n = wnet_encode_packet(&host, pkt, sizeof(pkt), nullptr, 0);
            assert(n > 0);
            if (tick >= 16) {
                ++idle_pkts;
                idle_bytes += static_cast<uint32_t>(n);
            }
            /* Intentionally drop 1 packet around tick 40 to test recovery. */
            if (!dropped && tick >= 40) {
                dropped = true;
            } else {
                assert(wnet_decode_packet(&guest, pkt, n, &rx));
            }
        }
        if (wnet_sync_should_send(&guest, target, 0)) {
            const size_t n = wnet_encode_packet(&guest, pkt, sizeof(pkt), nullptr, 0);
            assert(n > 0);
            assert(wnet_decode_packet(&host, pkt, n, &rx));
        }
        if (tick == 55) {
            assert(dropped);
            for (uint32_t f = 8; f <= 55; ++f) {
                const wnet_frame_slot* hs = wnet_sync_get_slot(&host, f);
                const wnet_frame_slot* gs = wnet_sync_get_slot(&guest, f);
                assert(hs != nullptr && gs != nullptr && hs->local_ready && hs->remote_ready &&
                       gs->local_ready && gs->remote_ready);
                assert(hs->seats[0].hold == gs->seats[0].hold);
                assert(hs->seats[1].hold == gs->seats[1].hold);
            }
        }
    }
    assert(idle_pkts <= 18);
    assert(idle_bytes < 500);

    /* Ensure frames 56..120 converged identically on both consoles too. */
    for (uint32_t f = 65; f <= 120; ++f) {
        const wnet_frame_slot* hs = wnet_sync_get_slot(&host, f);
        const wnet_frame_slot* gs = wnet_sync_get_slot(&guest, f);
        assert(hs != nullptr && gs != nullptr && hs->local_ready && hs->remote_ready && gs->local_ready && gs->remote_ready);
        assert(hs->seats[0].hold == gs->seats[0].hold);
        assert(hs->seats[1].hold == gs->seats[1].hold);
    }

    /* Check pointer and acceleration every frame, along with the read count. */
    for (uint32_t f = 128; f < 136; ++f) {
        wnet_seat_input h_in[WNET_MAX_SEATS]{}, g_in[WNET_MAX_SEATS]{};
        h_in[0].dev_type = WNET_DEV_CORE;
        h_in[0].hold = static_cast<uint16_t>(f & 1 ? 0x0100u : 0x0200u); /* button every frame */
        h_in[0].pos_x = static_cast<int16_t>(f * 3);                       /* pointer moves every frame */
        h_in[0].acc_y = static_cast<int8_t>(-32 + (f - 128) * 4);
        g_in[0].dev_type = WNET_DEV_CORE;
        g_in[0].acc_y = -32;

        wnet_sync_record_local(&host, f, h_in, f >= 132 ? 2u : 1u);
        wnet_sync_record_local(&guest, f, g_in, 0u);

        wnet_ckpt ckpt{};
        const wnet_ckpt* ckpt_ptr = nullptr;
        if (f == 132) {
            ckpt.frame = 120;
            ckpt.digest = 0xCAFEBABEu;
            ckpt.words[0] = 0x11223344u;
            ckpt_ptr = &ckpt;
        }
        const size_t n = wnet_encode_packet(&host, pkt, sizeof(pkt), ckpt_ptr, 0);
        assert(n > 0);
        assert(wnet_decode_packet(&guest, pkt, n, &rx));
        if (f == 132) {
            assert(rx.ckpt_valid == 1 && rx.ckpt.frame == 120 && rx.ckpt.digest == 0xCAFEBABEu && rx.ckpt.words[0] == 0x11223344u);
        }
        const wnet_frame_slot* gs = wnet_sync_get_slot(&guest, f);
        const wnet_frame_slot* hs = wnet_sync_get_slot(&host, f);
        assert(gs != nullptr && hs != nullptr);
        assert(gs->seats[0].hold == hs->seats[0].hold);
        assert(gs->seats[0].pos_x == hs->seats[0].pos_x);
        /* The accelerometer is never held: a shake is its change between frames. */
        assert(hs->seats[0].acc_y == static_cast<int8_t>(-32 + (f - 128) * 4));
        assert(gs->seats[0].acc_y == hs->seats[0].acc_y);
        /* Nor is the pointer: a new place every frame. */
        assert(hs->seats[0].pos_x == static_cast<int16_t>(f * 3));
        assert(gs->remote_reads == (f >= 132 ? 2u : 1u));
    }
}

void test_sampled_delay() {
    riftwii::WiinetConfig config;
    riftwii::WiinetTrips trips[3];
    for (unsigned probe = 0; probe < 100; ++probe) {
        trips[0].add(12);
        trips[1].add(probe % 5 ? 100 : 160);
    }
    trips[0].add(19000);
    trips[0].add(800);
    assert(wiinet_sampled_delay(config, trips) == 3);
    config.peer_count = 2;
    assert(wiinet_sampled_delay(config, trips) == 12);
    config.peer_count = 3;
    assert(wiinet_sampled_delay(config, trips) == WNET_MAX_DELAY);
    config.delay = 5;
    assert(wiinet_sampled_delay(config, trips) == 5);
    assert(wnet_check_due(60, true) == 60);
    assert(!wnet_check_due(60, false));
    assert(wnet_check_due(60 + RT_WNET_CHECK_LAG, false) == 60);
}

void test_delay_vote() {
    rt_wnet_state host{}, guest{};
    wnet_seat_map map{};
    assert(wnet_seat_map_init(&map, WNET_ROLE_HOST, 3, 1, 0));
    wnet_sync_init(&host.sync, &map, 4, 1, 0);
    assert(wnet_seat_map_init(&map, WNET_ROLE_GUEST, 3, 2, 1));
    wnet_sync_init(&guest.sync, &map, 4, 1, 0);
    wnet_seat_input inputs[WNET_MAX_SEATS]{};
    inputs[0].hold = 7;
    inputs[1].hold = 9;
    assert(wnet_sync_record_local(&host.sync, 4, inputs, 3));
    assert(wnet_sync_record_local(&guest.sync, 4, inputs, 5));
    host.sync.peer_count = 2;
    host.base_delay = guest.base_delay = 4;
    // Only the host waited: the other console is slow, not the network.
    host.stats.quarter = 3;
    wnet_vote_delay(&host);
    wnet_apply_delay(&host, 0);
    assert(!host.next_change && host.sync.delay == 4);
    // One guest didn't wait, so the others wait for it: still no change.
    host.own_pressure = host.peer_ckpts[0][1].change = WNET_PKT_RAISE;
    wnet_decide_delay(&host, host.peer_ckpts[0]);
    assert(!host.next_change);
    // Every console waited: the host's next report raises the delay.
    host.peer_ckpts[0][0].change = WNET_PKT_RAISE;
    host.stats.quarter = 6;
    wnet_vote_delay(&host);
    assert(!host.last_local_ckpt.change);
    host.peer_ckpts[0][1].change = WNET_PKT_RAISE;
    wnet_apply_delay(&host, 0);
    host.peer_ckpts[0][0].change = host.peer_ckpts[0][1].change = 0;
    assert(host.next_change == WNET_PKT_RAISE);
    host.last_local_ckpt.frame = 60;
    wnet_vote_delay(&host);
    host.sync.peer_count = 1;
    uint8_t packet[WNET_MAX_PACKET_BYTES];
    wnet_rx_info info{};
    const auto bytes = wnet_encode_packet(&host.sync, packet, sizeof(packet), &host.last_local_ckpt, 0);
    assert(bytes && !wnet_checkpoints_ready(&guest, 60));
    assert(wnet_decode_packet(&guest.sync, packet, bytes, &info));
    wnet_receive_checkpoint(&guest, 0, &info.ckpt);
    assert(wnet_checkpoints_ready(&guest, 60));
    wnet_apply_delay(&guest, 60);
    const auto* repeat = wnet_sync_get_slot(&guest.sync, 5);
    assert(guest.sync.delay == 5 && repeat && repeat->local_reads == 5);
    assert(repeat->seats[1].hold == 7 && repeat->seats[2].hold == 9);
    guest.last_ckpt_frame = 60;
    wnet_receive_checkpoint(&guest, 0, &info.ckpt);
    assert(!wnet_checkpoints_ready(&guest, 120));
    // The way back down leaves the input already sent for update 5 alone.
    guest.peer_ckpts[1][0].change = WNET_PKT_LOWER;
    wnet_apply_delay(&guest, 60);
    assert(guest.sync.delay == 4 && !wnet_input_due(&guest.sync, 1 + 4) && wnet_input_due(&guest.sync, 2 + 4));
    // Quiet checks lower it, but never under the measured delay.
    host.sync.peer_count = 2;
    host.own_pressure = 0;
    host.sync.delay = 5;
    for (unsigned check = 0; check < RT_WNET_QUIET_CHECKS; ++check) wnet_decide_delay(&host, host.peer_ckpts[0]);
    assert(host.next_change == WNET_PKT_LOWER);
    host.next_change = 0;
    host.sync.delay = 4;
    for (unsigned check = 0; check < 2 * RT_WNET_QUIET_CHECKS; ++check) wnet_decide_delay(&host, host.peer_ckpts[0]);
    assert(!host.next_change);
    host.fixed_delay = 1;
    host.own_pressure = host.peer_ckpts[0][0].change = host.peer_ckpts[0][1].change = WNET_PKT_RAISE;
    wnet_decide_delay(&host, host.peer_ckpts[0]);
    assert(!host.next_change);
}

// The rule that takes the delay below the measured one.
void test_early_inputs() {
    rt_wnet_state host{};
    host.sync.peer_count = 1;
    host.sync.map.role = WNET_ROLE_HOST;
    host.sync.map.total_players = 2;
    host.base_delay = host.sync.delay = 7;
    host.lead_goal = 3;
    host.lead = WNET_LEAD_MOST;
    host.lower_after = WNET_LOWER_AFTER;
    wnet_ckpt* guest = host.peer_ckpts[0];
    const auto check = [&host, guest](std::uint32_t own, std::uint32_t vote) {
        host.own_lead = own;
        guest->change = vote;
        host.next_change = 0;
        wnet_decide_delay(&host, guest);
        return host.next_change;
    };
    constexpr std::uint32_t kOne = 1u << WNET_PKT_LEAD_SHIFT;
    constexpr std::uint32_t kTwo = 2u << WNET_PKT_LEAD_SHIFT;
    // One update to spare on each end isn't enough; three together are.
    for (unsigned i = 0; i < 100; ++i) assert(!check(1, kOne));
    host.quiet_checks = 0;
    for (unsigned i = 1; i < WNET_LOWER_AFTER; ++i) assert(!check(2, kOne));
    assert(check(1, kTwo) == WNET_PKT_LOWER);
    // Waits below the measured delay bring it back, and the next try waits longer.
    host.sync.delay = 6;
    for (unsigned i = 1; i < WNET_RECENT_WAITS; ++i) assert(!check(2, WNET_PKT_RAISE));
    assert(check(2, WNET_PKT_RAISE) == WNET_PKT_RAISE && host.lower_after == 2 * WNET_LOWER_AFTER);
    host.sync.delay = 7;
    for (unsigned i = 1; i < 2 * WNET_LOWER_AFTER; ++i) assert(!check(2, kTwo));
    // A check with nothing to spare takes back a few, not all of them.
    assert(!check(0, kTwo));
    for (unsigned i = 0; i < WNET_LATE_COSTS; ++i) assert(!check(2, kTwo));
    assert(check(2, kTwo) == WNET_PKT_LOWER);
    // A pause for a load on either console, and the check after it, say
    // nothing: waits in them neither raise the delay nor keep it up.
    host.recent_waits = host.early_checks = host.quiet_checks = 0;
    host.sync.delay = 6;
    for (unsigned i = 0; i < 20; ++i) {
        host.own_pressure = WNET_PKT_RAISE;
        assert(!check(0, WNET_PKT_PAUSED));
        assert(!check(0, WNET_PKT_RAISE));
    }
    assert(!host.recent_waits && !host.quiet_checks);
    host.own_pressure = 0;
    assert(!check(0, 0));
    host.sync.delay = 7;
    // One console waits for a slower one, which has everybody's input early:
    // the delay still comes down, and stays down.
    host.lower_after = WNET_LOWER_AFTER;
    host.early_checks = host.quiet_checks = 0;
    host.own_pressure = WNET_PKT_RAISE;
    for (unsigned i = 1; i < WNET_LOWER_AFTER; ++i) assert(!check(0, 5u << WNET_PKT_LEAD_SHIFT));
    assert(check(0, 5u << WNET_PKT_LEAD_SHIFT) == WNET_PKT_LOWER);
    host.sync.delay = 6;
    for (unsigned i = 0; i < 2 * WNET_RECENT_WAITS; ++i) assert(check(0, 5u << WNET_PKT_LEAD_SHIFT) != WNET_PKT_RAISE);
    host.own_pressure = 0;
    host.sync.delay = 7;
    // A delay set by netplay.txt has no goal and stays.
    host.lead_goal = 0;
    host.quiet_checks = 0;
    for (unsigned i = 0; i < 100; ++i) assert(!check(2, kTwo));

    // What a console votes: the updates it already had everybody's input for.
    rt_wnet_state own{};
    own.lead = WNET_LEAD_MOST;
    own.sync.map.role = WNET_ROLE_GUEST;
    own.sync.delay = own.base_delay = 7;
    own.cur_frame = 10;
    const auto arrived = [&own](std::uint32_t frame) {
        wnet_frame_slot& slot = own.sync.ring[frame % WNET_RING_FRAMES];
        slot.frame = frame;
        slot.remote_ready = 1;
    };
    for (const std::uint32_t frame : {10u, 11u, 12u, 13u}) arrived(frame);
    wnet_note_lead(&own);
    assert(own.lead == 3);
    own.cur_frame = 12;  // 12 and 13 are here
    wnet_note_lead(&own);
    assert(own.lead == 1);
    own.cur_frame = 11;  // the fewest counts
    wnet_note_lead(&own);
    assert(own.lead == 1);
    wnet_vote_delay(&own);
    assert(own.last_local_ckpt.change == 1u << WNET_PKT_LEAD_SHIFT && own.lead == WNET_LEAD_MOST);
    own.cur_frame = 14;
    wnet_note_lead(&own);
    wnet_vote_delay(&own);
    assert(own.last_local_ckpt.change == 0);
    // A slow scene is no pause, a load is, and only in its own report.
    wnet_note_pause(&own, 2 * 1000, 1000);
    wnet_vote_delay(&own);
    assert(own.last_local_ckpt.change != WNET_PKT_PAUSED);
    wnet_note_pause(&own, WNET_PAUSE_FRAMES * 1000, 1000);
    own.stats.quarter += 3;
    wnet_vote_delay(&own);
    assert(own.last_local_ckpt.change == WNET_PKT_PAUSED);
    wnet_vote_delay(&own);
    assert(own.last_local_ckpt.change != WNET_PKT_PAUSED);

    riftwii::WiinetConfig config;
    assert(riftwii::wiinet_lead_goal(config) == 3);
    config.slack = 2;
    assert(riftwii::wiinet_lead_goal(config) == 2);
    config.slack = 8;
    assert(riftwii::wiinet_lead_goal(config) == 4);
    config.delay = 5;
    assert(riftwii::wiinet_lead_goal(config) == 0);
}

void test_checkpoint_order() {
    rt_wnet_state state{};
    wnet_ckpt current{}, future{}, stale{};
    current.frame = 60;
    future.frame = 120;
    state.sync.peer_count = 3;
    wnet_receive_checkpoint(&state, 0, &current);
    wnet_receive_checkpoint(&state, 0, &future);
    wnet_receive_checkpoint(&state, 0, &stale);
    assert(wnet_checkpoints(&state, 60)[0].frame == 60 && wnet_checkpoints(&state, 120)[0].frame == 120);
    wnet_receive_checkpoint(&state, 2, &current);
    wnet_receive_checkpoint(&state, 2, &current);
    assert(!wnet_checkpoints_ready(&state, 60));
    wnet_receive_checkpoint(&state, 1, &current);
    assert(wnet_checkpoints_ready(&state, 60));
    assert(!wnet_checkpoints_ready(&state, 120));
    state.previous_local_ckpt = current;
    state.last_local_ckpt = future;
    state.has_last_local_ckpt = 1;
    assert(wnet_watch_checkpoint(&state, 59)->frame == 60);
    assert(wnet_watch_checkpoint(&state, 60)->frame == 120);
    assert(!wnet_watch_checkpoint(&state, 120));
}

void test_unified_samples() {
    wnet_seat_input seat{};
    seat.acc_x = 16;
    seat.acc_y = -32;
    seat.acc_z = 64;
    for (unsigned bytes : {56u, 66u}) {
        uint8_t sample[67];
        std::memset(sample, 0xff, sizeof(sample));
        wnet_unified_sample(sample, bytes, &seat);
        assert(sample[bytes] == 0xff && sample[bytes - 1] == 0 && sample[bytes - 2] == 1);
        assert(static_cast<int16_t>(wnet_be16(sample + 2)) == -52);
        assert(wnet_be16(sample + 4) == 208 && wnet_be16(sample + 6) == 104);
        if (bytes == 66) assert(sample[54] == 0);
    }
    // Behind a Motion Plus: the Nunchuk's part is there and marked as such
    // (Wii Sports Resort's archery skips a reading that isn't).
    uint8_t motion[64];
    seat.dev_type = 6;
    seat.fs_acc_y = -32;
    seat.stick_x = 127;
    wnet_unified_sample(motion, sizeof(motion), &seat);
    assert(motion[40] == 6 && motion[41] == 0 && motion[62] == WNET_FORMAT_MOTION && motion[63] == 0);
    assert((motion[54] & 0x41) == 0x41 && wnet_be16(motion + 46) == 104 && motion[48] == 71);
    seat.dev_type = 7;
    seat.cl_hold = 0x4321;
    wnet_unified_sample(motion, sizeof(motion), &seat);
    assert(motion[40] == 7 && motion[62] == WNET_FORMAT_MOTION && wnet_be16(motion + 42) == 0x4321);
    assert((motion[54] & 0x41) == 0x41);
    // The older, 56-byte report has its format where the mark would go.
    for (uint8_t device : {uint8_t{6}, uint8_t{7}}) {
        seat.dev_type = device;
        wnet_unified_sample(motion, 56, &seat);
        assert(motion[40] == device && motion[54] == WNET_FORMAT_MOTION && motion[55] == 0);
    }
    seat.dev_type = 5;  // nothing behind it
    wnet_unified_sample(motion, sizeof(motion), &seat);
    assert(motion[40] == 5 && motion[62] == WNET_FORMAT_MOTION && wnet_be16(motion + 42) == 0 && motion[54] == 0);
    seat.dev_type = WNET_DEV_CORE;

    // Every sample the game asks for is set, and nothing behind them.
    uint8_t samples[3 * 66 + 1];
    std::memset(samples, 0xff, sizeof(samples));
    wnet_unified_samples(samples, 66, 3, &seat);
    assert(std::memcmp(samples, samples + 66, 66) == 0 && std::memcmp(samples, samples + 132, 66) == 0);
    assert(wnet_be16(samples + 132 + 4) == 208 && samples[198] == 0xff);
    std::vector<uint8_t> many(17 * 66, 0xff);  // the SDK never gives more than 16
    wnet_unified_samples(many.data(), 66, 32, &seat);
    assert(wnet_be16(&many[15 * 66 + 4]) == 208 && many[16 * 66] == 0xff);
}

void test_raw_wpad() {
    rt_wnet_context context{};
    rt_wnet_state state{};
    context.total_players = 2;
    context.kpad_read = 0x80400000;
    constexpr uint32_t game = 0x80100000;
    assert(!wnet_wpad_shared(&context, &state));
    context.flags = RT_WNET_FLAG_ACTIVE;
    assert(wnet_seat_map_init(&state.sync.map, WNET_ROLE_GUEST, 2, 1, 1));
    wnet_seed_startup_slot(&state.cur_slot, 2);

    // As wnet_on_format does: the agreed seat decides, wherever its Remote is.
    auto set_format = [&](int chan, unsigned format) {
        assert(format < WNET_RAW_FORMATS);
        const int32_t result = wnet_probe_seat(&state.cur_slot, context.total_players, chan, nullptr);
        if (result == 0) wnet_note_format(&state, chan, format);
        return result;
    };

    // A guest must get past the host's format request before the first KPADRead.
    assert(wnet_wpad_shared(&context, &state) && wnet_game_call(&context, &state, game));
    assert(!wnet_game_call(&context, &state, context.kpad_read + 0x100));
    state.in_sampler = 1;
    assert(!wnet_game_call(&context, &state, game));
    state.in_sampler = 0;
    assert(wnet_seat_to_phys(&state.sync.map, 0) == 0xff);
    assert(set_format(0, 2) == 0);
    assert(wnet_seat_to_phys(&state.sync.map, 1) == 0);
    assert(set_format(1, 5) == 0);

    uint8_t sample[55];
    auto read = [&](int chan, unsigned bytes) {
        std::memset(sample, 0xa5, sizeof(sample));
        wnet_read_seat(&context, &state, chan, sample, chan >= 0 && chan < 4 ? state.raw_bytes[chan] : 0);
        for (unsigned i = bytes; i < sizeof(sample); ++i) assert(sample[i] == 0xa5);
    };
    auto& host = state.cur_slot.seats[0];
    host.hold = 0x0804;
    host.acc_x = 16;
    host.acc_z = -64;
    read(0, 42);
    assert(wnet_be16(sample) == 0x0804 && sample[40] == WNET_DEV_CORE && sample[41] == 0);
    assert(static_cast<int16_t>(wnet_be16(sample + 2)) == -52);
    assert(static_cast<int16_t>(wnet_be16(sample + 4)) == -208 && wnet_be16(sample + 6) == 104);

    auto& guest = state.cur_slot.seats[1];
    guest.dev_type = WNET_DEV_FREESTYLE;
    guest.stick_x = -90;
    guest.stick_y = 36;
    guest.fs_acc_y = -32;
    read(1, 50);
    assert(sample[40] == WNET_DEV_FREESTYLE && sample[41] == 0);
    assert(wnet_be16(sample + 42) == 0 && wnet_be16(sample + 44) == 0 && wnet_be16(sample + 46) == 104);
    // As the game counts a Nunchuk's stick: from 15, 56 more for a full push.
    assert(static_cast<int8_t>(sample[48]) == -55 && sample[49] == 31);
    // Its movement, on the same axes as the Remote's own.
    guest.fs_acc_x = 16;
    guest.fs_acc_z = -64;
    read(1, 50);
    assert(static_cast<int16_t>(wnet_be16(sample + 42)) == -52 && wnet_be16(sample + 46) == 104);
    assert(static_cast<int16_t>(wnet_be16(sample + 44)) == -208 && wnet_be16(sample + 2) == 0);
    guest.stick_x = 127;
    guest.stick_y = -127;
    read(1, 50);
    assert(sample[48] == 71 && static_cast<int8_t>(sample[49]) == -71);
    uint8_t unified[56];
    wnet_unified_sample(unified, sizeof(unified), &guest);
    assert(std::memcmp(sample, unified, 50) == 0 && unified[54] == 4);
    for (unsigned i = 50; i < 54; ++i) assert(unified[i] == 0);
    // Every push of a stick or trigger comes back as the game read it from
    // the player's own report (KPAD: nothing up to `rest`, then `span`).
    const auto game_reads = [](int raw, int rest, int span, int full) {
        const int past = std::max(std::abs(raw) - rest, 0);
        const int value = std::min((past * full + span / 2) / span, full);
        return raw < 0 ? -value : value;
    };
    for (int push = -127; push <= 127; ++push) {
        assert(std::abs(game_reads(wnet_raw_axis(push, 15, 57), 15, 56, 127) - push) <= 2);
        assert(std::abs(game_reads(wnet_raw_axis(push, 60, 250), 60, 248, 127) - push) <= 1);
    }
    for (int pull = 0; pull <= 255; ++pull)
        assert(std::abs(game_reads(wnet_raw_axis(pull, 30, 76), 30, 150, 255) - pull) <= 2);

    // A changed device cannot enlarge the buffer the game already allocated.
    host.dev_type = WNET_DEV_CLASSIC;
    host.cl_hold = 0x4321;
    host.stick_x = -127;
    host.stick_y = 89;
    host.rstick_x = 41;
    host.rstick_y = -9;
    host.l_trig = 128;
    host.r_trig = 255;
    read(0, 42);
    assert(set_format(0, 5) == 0);
    read(0, 50);
    assert(set_format(0, 8) == 0);
    read(0, 54);
    assert(sample[40] == WNET_DEV_CLASSIC && sample[41] == 0 && wnet_be16(sample + 42) == 0x4321);
    // Games count a Classic Controller's stick from 60 and take 308 for a
    // full push, and its triggers from 30 to 180.
    assert(static_cast<int16_t>(wnet_be16(sample + 44)) == -308 && wnet_be16(sample + 46) == 233);
    assert(wnet_be16(sample + 48) == 140 && static_cast<int16_t>(wnet_be16(sample + 50)) == -77);
    assert(sample[52] == 106 && sample[53] == 181);
    wnet_unified_sample(unified, sizeof(unified), &host);
    assert(std::memcmp(sample, unified, 54) == 0 && unified[54] == 7 && unified[55] == 0);
    assert(set_format(0, 2) == 0);
    read(0, 42);

    // The camera's two dots, where the seat points; none when it doesn't.
    auto dot = [&](unsigned index, unsigned x, unsigned y) {
        const uint8_t* object = sample + 8 + 8 * index;
        return wnet_be16(object) == x && wnet_be16(object + 2) == y && wnet_be16(object + 4) == 3 &&
               object[6] == index && object[7] == 0;
    };
    auto no_dots = [&](unsigned from) {
        for (unsigned i = 8 + 8 * from; i < 40; ++i) {
            if (sample[i] != 0) return false;
        }
        return true;
    };
    assert(no_dots(0));
    host.dpd_valid = 2;
    read(0, 42);
    assert(dot(0, 512 + 69, 384) && dot(1, 512 - 68, 384) && no_dots(2));
    host.pos_x = 256;   // the right edge
    host.pos_y = -256;  // the top
    read(0, 42);
    assert(dot(0, 128 + 69, 672) && dot(1, 128 - 68, 672));
    host.pos_x = host.pos_y = 0;
    host.tilt = 64;  // a quarter turn
    read(0, 42);
    assert(dot(0, 512, 384 + 69) && dot(1, 512, 384 - 68));
    host.tilt = 0;
    host.pos_x = 340;  // one dot past the camera's edge
    read(0, 42);
    assert(dot(0, 2 + 69, 384) && no_dots(1));
    host.pos_x = 511;
    read(0, 42);
    assert(no_dots(0));
    host.dpd_valid = 0;

    guest.wpad_err = -2;
    read(1, 50);
    assert(sample[41] == 0xfe);
    host.dev_type = WNET_DEV_NONE;
    guest.wpad_err = -1;
    for (int chan : {-1, 0, 1, 2, 4}) {
        assert(set_format(chan, 8) == -1);
        const unsigned bytes = chan == 1 ? 50 : 42;  // the format asked for above
        read(chan, bytes);
        assert(sample[40] == WNET_DEV_NONE && sample[41] == 0xff);
        // Nothing stays held, whatever the seat or the buffer had.
        for (unsigned i = 0; i < bytes; ++i) assert(sample[i] == 0 || i == 40 || i == 41);
    }
    state.stopped = 1;
    assert(!wnet_wpad_shared(&context, &state));

    // Sharing stopped: this console's Remote is still in the 54-byte format
    // player 2's seat asked for, and the game's buffer for player 1 is 42.
    static unsigned native_bytes;
    const wnet_read_fn native = [](int32_t chan, uint8_t* status) {
        for (unsigned i = 0; i < native_bytes; ++i) status[i] = static_cast<uint8_t>(0x10 + chan);
    };
    auto read_native = [&](int chan, unsigned bytes) {
        std::memset(sample, 0xa5, sizeof(sample));
        wnet_read_native(chan, sample, chan >= 0 && chan < 4 ? state.raw_bytes[chan] : 0, native);
        for (unsigned i = 0; i < sizeof(sample); ++i) assert(sample[i] == (i < bytes ? 0x10 + chan : 0xa5));
    };
    native_bytes = 54;
    wnet_note_format(&state, 0, 2);
    read_native(0, 42);
    wnet_note_format(&state, 0, 4);
    read_native(0, 50);
    wnet_note_format(&state, 0, 8);
    read_native(0, 54);
    native_bytes = 42;  // a shorter report leaves the rest as it was
    read_native(0, 42);
    // No format of the game's, or a later device's, whose size isn't known:
    // WPADRead as it is.
    native_bytes = 55;
    wnet_note_format(&state, 0, 9);
    read_native(0, 55);
    read_native(3, 55);
    // Player 2's seat, played by the Remote on channel 3, is set: channel 3
    // has the shortest report from then on. The Remote of a channel in a later
    // device's format isn't touched for another seat, and the channel stays
    // the console's own, but the game can set that channel itself again.
    assert(wnet_move_format(&state, 3));
    read_native(3, 42);
    assert(!wnet_move_format(&state, 0));
    assert(state.raw_bytes[0] == WNET_RAW_UNKNOWN);
    read_native(0, 55);
    wnet_note_format(&state, 0, 4);
    assert(wnet_move_format(&state, 0));
    read_native(0, 50);
    wnet_note_format(&state, 4, 2);
    wnet_note_format(&state, -1, 2);
    read_native(4, 55);
}

void test_busy_remote() {
    // A Remote that is busy while its data format is set stands still with
    // the extension it had. Shown a bare Remote instead, Mario Strikers
    // Charged set the format again, which made it busy again, for good.
    wnet_seat_input before{}, pose;
    auto rest = [&](const wnet_seat_input* previous) {
        std::memset(&pose, 0xa5, sizeof(pose));
        wnet_rest_pose(&pose, previous);
        wnet_seat_input expected{};
        expected.dev_type = pose.dev_type;
        expected.acc_y = -32;
        if (pose.dev_type == WNET_DEV_FREESTYLE) expected.fs_acc_y = -32;  // the Nunchuk lies still too
        assert(std::memcmp(&pose, &expected, sizeof(pose)) == 0);
        return static_cast<int>(pose.dev_type);
    };
    assert(rest(nullptr) == WNET_DEV_CORE);
    before.hold = 0x0800;
    before.stick_x = 90;
    for (int device : {static_cast<int>(WNET_DEV_CORE), static_cast<int>(WNET_DEV_FREESTYLE), static_cast<int>(WNET_DEV_CLASSIC)}) {
        before.dev_type = static_cast<uint8_t>(device);
        assert(rest(&before) == device);
        const wnet_seat_input first = pose;
        assert(rest(&first) == device);  // and for as long as it stays busy
    }
    // A Remote that was gone, or in a Wii Motion Plus mode, is a bare one.
    for (int device : {static_cast<int>(WNET_DEV_NONE), 5, 7}) {
        before.dev_type = static_cast<uint8_t>(device);
        assert(rest(&before) == WNET_DEV_CORE);
    }
}

void test_pointer_tilt() {
    static_assert(sizeof(wnet_seat_input) == 44);
    wnet_seat_map host_map{}, guest_map{}, watch_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&guest_map, WNET_ROLE_GUEST, 2, 1, 1));
    assert(wnet_seat_map_init(&watch_map, WNET_ROLE_WATCH, 2, 0, 0));
    wnet_sync host{}, guest{}, watch{};
    wnet_sync_init(&host, &host_map, 1, 8, WNET_FLAG_LOW_BW);
    wnet_sync_init(&guest, &guest_map, 1, 8, WNET_FLAG_LOW_BW);
    wnet_sync_init(&watch, &watch_map, 1, 8, WNET_FLAG_LOW_BW);
    wnet_watch_peer watcher{};
    wnet_watch_peer_init(&watcher, 0x7F000001u, 53802u, 1u);

    constexpr double radians = 3.141592653589793 / 180.0;
    uint32_t frame = 0;
    const auto turn = [&](double degrees, uint8_t valid) {
        const auto& previous = wnet_sync_get_slot(&guest, frame)->seats[1];
        ++frame;
        uint8_t raw[2][192]{};
        for (auto& status : raw) {
            status[WNET_KPAD_DPD_VALID] = valid;
            wnet_put_be32(status + WNET_KPAD_ACC_Y, float_bits(-1.0f));
            wnet_put_be32(status + WNET_KPAD_HORIZON_X, float_bits(std::cos(degrees * radians)));
            wnet_put_be32(status + WNET_KPAD_HORIZON_Y, float_bits(std::sin(degrees * radians)));
        }
        wnet_seat_input seats[WNET_MAX_SEATS]{};
        seats[0].acc_y = -32;
        assert(wnet_sync_record_local(&host, frame, seats, 0));
        wnet_kpad_to_input(raw[0], 192, 2, 0, WNET_DEV_CORE, &previous, &seats[0]);
        wnet_add_older_readings(raw[0], 192, 2, &seats[0]);
        assert(wnet_sync_record_local(&guest, frame, seats, 0));

        uint8_t packet[WNET_MAX_PACKET_BYTES];
        wnet_rx_info info{};
        const size_t bytes = wnet_encode_packet(&guest, packet, sizeof(packet), nullptr, 0);
        assert(bytes >= 17 && packet[15] == 1);
        if (bytes == 19) {
            // Only tilt changed. Neither a short buffer nor a truncated
            // datagram may leave a partial frame behind.
            assert(!wnet_encode_packet(&guest, packet, bytes - 1, nullptr, 0));
            assert(wnet_encode_packet(&guest, packet, bytes, nullptr, 0) == bytes);
            assert(!wnet_decode_packet(&host, packet, bytes - 1, &info));
            assert(!wnet_sync_frame_ready(&host, frame));
        }
        assert(wnet_decode_packet(&host, packet, bytes, &info));
        guest.peers[0].ack_frame = frame;
        const size_t relayed = wnet_encode_watch_packet(&host, &watcher, frame, packet, sizeof(packet), nullptr, 0);
        assert(wnet_decode_watch_packet(&watch, packet, relayed, &info));
        watcher.ack_frame = frame;

        uint8_t local[192], remote[192];
        const auto& recorded = wnet_sync_get_slot(&guest, frame)->seats[1];
        assert(wnet_input_to_kpad(&recorded, &previous, local, sizeof(local), nullptr));
        for (const auto* receiver : {&host, &watch}) {
            const auto& received = wnet_sync_get_slot(receiver, frame)->seats[1];
            const auto& prior = wnet_sync_get_slot(receiver, frame - 1)->seats[1];
            assert(received.tilt == recorded.tilt);
            assert(wnet_input_to_kpad(&received, &prior, remote, sizeof(remote), nullptr));
            assert(std::memcmp(local, remote, sizeof(local)) == 0);
        }
        const double horizontal = bits_float(wnet_be32(local + WNET_KPAD_HORIZON_X));
        const double vertical = bits_float(wnet_be32(local + WNET_KPAD_HORIZON_Y));
        if (valid) {
            const double angle = std::atan2(vertical, horizontal) / radians;
            assert(std::abs(std::remainder(angle - degrees, 360.0)) < 1.0);
            assert(std::abs(std::hypot(horizontal, vertical) - 1.0) < 0.000001);
        } else {
            assert(recorded.tilt == 0 && horizontal == 1.0 && vertical == 0.0);
        }
        return bytes;
    };

    assert(turn(90, 2) == 22);
    assert(turn(90.85, 2) == 17);
    assert(turn(89.15, 2) == 17);
    assert(turn(132, 2) == 19);
    assert(turn(132, 0) == 21);
    for (int tenth = 0; tenth <= 3600; ++tenth) turn(tenth / 10.0, 1);
}

void test_extension_change() {
    wnet_seat_map host_map{}, guest_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&guest_map, WNET_ROLE_GUEST, 2, 1, 1));
    wnet_sync host{}, guest{};
    wnet_sync_init(&host, &host_map, 1, 1, 0);
    wnet_sync_init(&guest, &guest_map, 1, 1, 0);
    wnet_seat_input seats[WNET_MAX_SEATS]{};
    seats[0].dev_type = WNET_DEV_CLASSIC;
    seats[0].cl_hold = 7;
    seats[0].rstick_y = 12;
    assert(wnet_sync_record_local(&host, 1, seats, 0));
    seats[0] = {};
    seats[0].dev_type = WNET_DEV_CORE;
    assert(wnet_sync_record_local(&host, 2, seats, 0));
    uint8_t packet[WNET_MAX_PACKET_BYTES];
    const size_t length = wnet_encode_packet(&host, packet, sizeof(packet), nullptr, 0);
    assert(length > 16 && packet[15] == 2);
    wnet_rx_info info{};
    const auto before = guest;
    assert(!wnet_decode_packet(&guest, packet, length - 1, &info));
    assert(std::memcmp(&guest, &before, sizeof(guest)) == 0);
    assert(wnet_decode_packet(&guest, packet, length, &info));
    const auto* slot = wnet_sync_get_slot(&guest, 2);
    assert(slot && slot->seats[0].cl_hold == 0 && slot->seats[0].rstick_y == 0);
}

// A Remote's motion between two updates: a throw's quick peak reaches every
// console's game, a still Remote costs nothing, and a press shows in one update.
void test_motion_readings() {
    constexpr uint32_t size = 132u;
    const auto put = [](uint8_t* statuses, uint32_t at, float x, float y, float z, uint32_t hold) {
        uint8_t* const status = statuses + at * size;
        std::memset(status, 0, size);
        status[WNET_KPAD_DEV_TYPE] = WNET_DEV_CORE;
        wnet_put_be32(status + WNET_KPAD_HOLD, hold);
        wnet_put_be32(status + WNET_KPAD_ACC_X, float_bits(x));
        wnet_put_be32(status + WNET_KPAD_ACC_Y, float_bits(y));
        wnet_put_be32(status + WNET_KPAD_ACC_Z, float_bits(z));
    };
    const auto read = [&](const uint8_t* statuses, int32_t count) {
        struct wnet_seat_input input;
        wnet_kpad_to_input(statuses, size, count, 0, WNET_DEV_CORE, nullptr, &input);
        wnet_add_older_readings(statuses, size, count, &input);
        return input;
    };
    const auto field = [](const uint8_t* statuses, uint32_t at, uint32_t offset) {
        return bits_float(wnet_be32(statuses + at * size + offset));
    };

    struct wnet_seat_map map_host, map_guest;
    assert(wnet_seat_map_init(&map_host, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&map_guest, WNET_ROLE_GUEST, 2, 1, 1));
    struct wnet_sync host, guest;
    wnet_sync_init(&host, &map_host, 2, 1, WNET_FLAG_LOW_BW);
    wnet_sync_init(&guest, &map_guest, 2, 1, WNET_FLAG_LOW_BW);
    struct wnet_seat_input inputs[WNET_MAX_SEATS] = {};
    uint8_t packet[WNET_MAX_PACKET_BYTES], asked[4 * size];
    struct wnet_rx_info info;
    const auto share = [&](uint32_t frame, const struct wnet_seat_input& input) {
        inputs[0] = input;
        assert(wnet_sync_record_local(&host, frame, inputs, 0));
        assert(wnet_sync_record_local(&guest, frame, inputs, 0));
        const size_t bytes = wnet_encode_packet(&host, packet, sizeof(packet), nullptr, 0);
        assert(bytes && !wnet_decode_packet(&guest, packet, bytes - 1, &info));
        assert(wnet_decode_packet(&guest, packet, bytes, &info));
        const size_t back = wnet_encode_packet(&guest, packet, sizeof(packet), nullptr, 0);
        assert(back && wnet_decode_packet(&host, packet, back, &info));
        const struct wnet_frame_slot* const slot = wnet_sync_get_slot(&guest, frame);
        assert(slot && std::memcmp(&slot->seats[0], &input, sizeof(input)) == 0);
        return bytes;
    };

    // At rest, with the little noise a real Remote has.
    for (uint32_t at = 0; at < 4; ++at) put(asked, at, 0.03f * float(at % 2), -1.0f, 0.0f, 0u);
    const struct wnet_seat_input rest = read(asked, 4);
    assert(!rest.moving && rest.older[0] == 0 && rest.older[5] == 0);
    share(2, rest);
    const size_t still_bytes = share(3, rest);

    // A throw with a button pressed in the update: its peak is the oldest of
    // four readings, over before the newest.
    put(asked, 0, 0.0f, -1.5f, 0.5f, 0x0400u);
    put(asked, 1, 0.0f, -2.0f, 1.0f, 0x0400u);
    put(asked, 2, 0.0f, -2.5f, 1.5f, 0u);
    put(asked, 3, 0.0f, -3.5f, 1.5f, 0u);
    const struct wnet_seat_input swing = read(asked, 4);
    assert(swing.moving);
    share(4, swing);
    const size_t moving_bytes = share(5, swing);
    assert(moving_bytes == still_bytes + 1u + 2u * 3u);  // what changed, and the Remote's two readings
    assert(share(6, rest) > 0);                                       // still again: none carried over

    uint8_t out[WNET_KPAD_READINGS * size + 4];
    std::memset(out, 0xEE, sizeof(out));
    int32_t err = -9;
    assert(wnet_input_to_kpads(&swing, &rest, out, size, 16u, 1u, &err) == int32_t(WNET_KPAD_READINGS) && err == 0);
    assert(out[WNET_KPAD_READINGS * size] == 0xEE);
    assert(field(out, 0, WNET_KPAD_ACC_Y) == -1.5f && field(out, 1, WNET_KPAD_ACC_Y) == -2.0f);
    assert(field(out, 2, WNET_KPAD_ACC_Y) == -3.5f);  // the peak, not the weaker reading beside it
    assert(std::fabs(field(out, 1, WNET_KPAD_ACC_SPEED) - std::hypot(1.5f, 0.5f)) < 0.01f);
    assert(std::fabs(field(out, 0, WNET_KPAD_ACC_SPEED) - std::hypot(0.5f, 0.5f)) < 0.01f);
    // Every reading shows the press, as the SDK gives it: Wii Sports baseball
    // ends on the second newest and never saw one in the newest alone.
    const auto buttons_in_every_reading = [&](uint32_t hold, uint32_t pressed, uint32_t released) {
        for (uint32_t at = 0; at < WNET_KPAD_READINGS; ++at) {
            const uint8_t* const reading = out + at * size;
            assert(wnet_be32(reading + WNET_KPAD_HOLD) == hold);
            assert(wnet_be32(reading + WNET_KPAD_TRIG) == pressed);
            assert(wnet_be32(reading + WNET_KPAD_RELEASE) == released);
        }
    };
    buttons_in_every_reading(0x0400u, 0x0400u, 0u);
    assert(wnet_input_to_kpads(&swing, &swing, out, size, 16u, 1u, &err) == int32_t(WNET_KPAD_READINGS));
    buttons_in_every_reading(0x0400u, 0u, 0u);  // held: pressed in one update only
    assert(wnet_input_to_kpads(&rest, &swing, out, size, 16u, 1u, &err) == int32_t(WNET_KPAD_READINGS));
    buttons_in_every_reading(0u, 0u, 0x0400u);

    // One reading for a game that asks for one, and never past what it asked.
    std::memset(out, 0xEE, sizeof(out));
    assert(wnet_input_to_kpads(&swing, &rest, out, size, 1u, 1u, &err) == 1 && out[size] == 0xEE);
    assert(field(out, 0, WNET_KPAD_ACC_Y) == -1.5f);
    assert(wnet_input_to_kpads(&swing, &rest, out, size, 2u, 1u, &err) == 2 && out[2 * size] == 0xEE);

    // A still Remote gives as many readings, all alike.
    assert(wnet_input_to_kpads(&rest, &rest, out, size, 16u, 1u, &err) == int32_t(WNET_KPAD_READINGS));
    assert(field(out, 2, WNET_KPAD_ACC_Y) == -1.0f && field(out, 2, WNET_KPAD_ACC_SPEED) == 0.0f);

    // No Remote: no readings, as before.
    struct wnet_seat_input none = {};
    none.dev_type = WNET_DEV_NONE;
    none.wpad_err = -1;
    assert(wnet_input_to_kpads(&none, &rest, out, size, 16u, 1u, &err) == 0 && err == -1);
    // One that comes back in mid-swing: what it holds is new in every reading,
    // and its speed is right from the second oldest on.
    assert(wnet_input_to_kpads(&swing, &none, out, size, 16u, 1u, &err) == int32_t(WNET_KPAD_READINGS) && err == 0);
    buttons_in_every_reading(0x0400u, 0x0400u, 0u);
    assert(field(out, 2, WNET_KPAD_ACC_SPEED) == 0.0f);
    assert(std::fabs(field(out, 1, WNET_KPAD_ACC_SPEED) - std::hypot(1.5f, 0.5f)) < 0.01f);
    assert(std::fabs(field(out, 0, WNET_KPAD_ACC_SPEED) - std::hypot(0.5f, 0.5f)) < 0.01f);

    // Every third update brings four, as 200 readings a second do, the last
    // with the motion of the update before. Wii Sports Resort's 3-on-3
    // basketball starts a shot only in an update whose fourth step has a
    // reading with B held: with three every time nobody could shoot.
    uint8_t four[WNET_KPAD_MOST * size + 4];
    uint32_t given = 0;
    for (uint32_t frame = 600; frame < 660; ++frame) {
        std::memset(four, 0xEE, sizeof(four));
        const int32_t readings = wnet_input_to_kpads(&swing, &swing, four, size, 16u, frame, &err);
        assert(readings == int32_t(frame % 3u == 0u ? WNET_KPAD_MOST : WNET_KPAD_READINGS) && err == 0);
        assert(four[uint32_t(readings) * size] == 0xEE);
        for (int32_t at = 0; at < readings; ++at) assert(wnet_be32(four + uint32_t(at) * size) == 0x0400u);
        given += uint32_t(readings);
    }
    assert(given == 200u);
    assert(wnet_input_to_kpads(&swing, &rest, four, size, 16u, 3u, &err) == 4);
    assert(field(four, 0, WNET_KPAD_ACC_Y) == -1.5f && field(four, 1, WNET_KPAD_ACC_Y) == -2.0f);
    assert(field(four, 2, WNET_KPAD_ACC_Y) == -3.5f && field(four, 3, WNET_KPAD_ACC_Y) == -1.0f);
    assert(field(four, 3, WNET_KPAD_ACC_SPEED) == 0.0f);
    // The three shared ones are the same as in an update without the fourth, the peak in one of them only.
    assert(wnet_input_to_kpads(&swing, &rest, out, size, 16u, 1u, &err) == 3 && std::memcmp(four, out, 3u * size) == 0);
    // Never more than asked for, and three from a controller that wasn't there the update before.
    std::memset(four, 0xEE, sizeof(four));
    assert(wnet_input_to_kpads(&swing, &rest, four, size, 3u, 3u, &err) == 3 && four[3 * size] == 0xEE);
    assert(wnet_input_to_kpads(&swing, &rest, four, size, 4u, 1u, &err) == 3 && four[3 * size] == 0xEE);
    assert(wnet_input_to_kpads(&swing, &none, four, size, 16u, 3u, &err) == 3 && four[3 * size] == 0xEE);
    assert(wnet_input_to_kpads(&none, &rest, four, size, 16u, 3u, &err) == 0 && err == -1);

    // Fewer readings than usual (Bluetooth hiccup) still work.
    const struct wnet_seat_input two = read(asked, 2);
    assert(two.older[1] == -64 && two.older[WNET_READING_ACC + 1u] == -64 && !read(asked, 1).moving);
}

// A punch with the Nunchuk alone (Wii Sports boxing): its movement reaches
// every console's game in each reading, with its peak, while the Remote lies
// still. Before, the packets left it out and that hand never moved.
// The same with a Motion Plus between the two (Wii Sports Resort's archery),
// which WPAD reports as devices of its own: the bow hardly drew.
void test_nunchuk_motion(uint32_t size, bool with_motion_plus) {
    const uint8_t nunchuk = with_motion_plus ? 6u : WNET_DEV_FREESTYLE;
    const uint8_t alone = with_motion_plus ? 5u : WNET_DEV_CORE;
    const uint32_t ex = size == 192u ? 16u : 0u;  // where that library keeps an extension's part
    const auto put = [&](uint8_t* statuses, uint32_t at, uint8_t device, float x, float y, float z) {
        uint8_t* const status = statuses + at * size;
        std::memset(status, 0, size);
        status[WNET_KPAD_DEV_TYPE] = device;
        wnet_put_be32(status + WNET_KPAD_ACC_Y, float_bits(-1.0f));
        const float pull[3] = {x, y, z};
        for (uint32_t axis = 0; axis < 3u; ++axis)
            wnet_put_be32(status + ex + WNET_KPAD_FS_ACC_X + axis * 4u, float_bits(pull[axis]));
    };
    const auto read = [&](const uint8_t* statuses, uint8_t device) {
        struct wnet_seat_input input;
        wnet_kpad_to_input(statuses, size, 4, 0, device, nullptr, &input);
        wnet_add_older_readings(statuses, size, 4, &input);
        return input;
    };
    struct wnet_seat_map map_host, map_guest;
    assert(wnet_seat_map_init(&map_host, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&map_guest, WNET_ROLE_GUEST, 2, 1, 1));
    struct wnet_sync host, guest;
    wnet_sync_init(&host, &map_host, 2, 1, WNET_FLAG_LOW_BW);
    wnet_sync_init(&guest, &map_guest, 2, 1, WNET_FLAG_LOW_BW);
    struct wnet_seat_input inputs[WNET_MAX_SEATS] = {};
    uint8_t packet[WNET_MAX_PACKET_BYTES], asked[4 * 240];
    struct wnet_rx_info info;
    // What the guest's game gets is what the host's own game gets.
    const auto share = [&](uint32_t frame, const struct wnet_seat_input& input) {
        inputs[0] = input;
        assert(wnet_sync_record_local(&host, frame, inputs, 0));
        assert(wnet_sync_record_local(&guest, frame, inputs, 0));
        const size_t bytes = wnet_encode_packet(&host, packet, sizeof(packet), nullptr, 0);
        // A packet cut short anywhere is refused, never read past its end.
        for (size_t cut = 1; cut < bytes; ++cut) {
            const std::vector<uint8_t> part(packet, packet + cut);
            assert(!wnet_decode_packet(&guest, part.data(), part.size(), &info));
        }
        assert(bytes && wnet_decode_packet(&guest, packet, bytes, &info));
        const size_t back = wnet_encode_packet(&guest, packet, sizeof(packet), nullptr, 0);
        assert(back && wnet_decode_packet(&host, packet, back, &info));
        const struct wnet_frame_slot* const slot = wnet_sync_get_slot(&guest, frame);
        assert(slot && std::memcmp(&slot->seats[0], &input, sizeof(input)) == 0);
        return bytes;
    };

    for (uint32_t at = 0; at < 4; ++at) put(asked, at, nunchuk, 0.0f, -1.0f, 0.0f);
    const struct wnet_seat_input rest = read(asked, nunchuk);
    assert(!rest.moving && rest.fs_acc_x == 0 && rest.fs_acc_y == -32 && rest.fs_acc_z == 0);
    share(2, rest);
    const size_t still_bytes = share(3, rest);

    // The peak is the third of four readings: the stronger of the two oldest.
    put(asked, 0, nunchuk, 0.5f, -1.0f, 0.25f);
    put(asked, 1, nunchuk, 1.0f, -1.0f, 1.0f);
    put(asked, 2, nunchuk, 2.0f, -1.0f, 2.0f);
    put(asked, 3, nunchuk, 0.25f, -1.0f, 0.5f);
    const struct wnet_seat_input punch = read(asked, nunchuk);
    assert(punch.moving && punch.acc_y == -32);
    share(4, punch);
    assert(share(5, punch) == still_bytes + 1u + sizeof(punch.older));

    uint8_t out[WNET_KPAD_READINGS * 240];
    int32_t err = -9;
    const auto field = [&](uint32_t at, uint32_t offset) {
        return bits_float(wnet_be32(out + at * size + ex + WNET_KPAD_FS_ACC_X + offset));
    };
    assert(wnet_input_to_kpads(&punch, &rest, out, size, 16u, 1u, &err) == int32_t(WNET_KPAD_READINGS) && err == 0);
    assert(field(0, 0) == 0.5f && field(0, 4) == -1.0f && field(0, 8) == 0.25f);
    assert(field(1, 0) == 1.0f && field(1, 8) == 1.0f);
    assert(field(2, 0) == 2.0f && field(2, 4) == -1.0f && field(2, 8) == 2.0f);
    // Its length and its speed, as KPAD keeps them for the Remote.
    assert(std::fabs(field(2, 12) - 3.0f) < 0.01f);
    assert(std::fabs(field(1, 16) - std::hypot(1.0f, 1.0f)) < 0.01f);
    assert(std::fabs(field(2, 16) - std::hypot(2.0f, 2.0f)) < 0.01f);
    for (uint32_t at = 0; at < WNET_KPAD_READINGS; ++at) {
        const uint8_t* const remote = out + at * size;
        assert(bits_float(wnet_be32(remote + WNET_KPAD_ACC_Y)) == -1.0f);
        assert(bits_float(wnet_be32(remote + WNET_KPAD_ACC_SPEED)) == 0.0f);
    }

    // Unplugged: nothing of it stays behind on either console.
    for (uint32_t at = 0; at < 4; ++at) put(asked, at, alone, 2.0f, -1.0f, 2.0f);
    const struct wnet_seat_input bare = read(asked, alone);
    assert(!bare.moving && bare.fs_acc_x == 0 && bare.fs_acc_y == 0 && bare.fs_acc_z == 0);
    share(6, bare);
    // Plugged in again, held at an angle: no speed from a hand that wasn't there.
    for (uint32_t at = 0; at < 4; ++at) put(asked, at, nunchuk, 1.0f, 0.0f, 0.0f);
    const struct wnet_seat_input back = read(asked, nunchuk);
    share(7, back);
    assert(wnet_input_to_kpads(&back, &bare, out, size, 1u, 1u, &err) == 1);
    assert(field(0, 0) == 1.0f && field(0, 12) == 1.0f && field(0, 16) == 0.0f);

    // Plugged in and punching at once: its speed is right from the second oldest on.
    assert(wnet_input_to_kpads(&punch, &bare, out, size, 16u, 1u, &err) == int32_t(WNET_KPAD_READINGS));
    assert(field(2, 16) == 0.0f && std::fabs(field(1, 16) - std::hypot(1.0f, 1.0f)) < 0.01f);
    assert(std::fabs(field(0, 16) - std::hypot(0.5f, 0.75f)) < 0.01f);

    // The fourth reading has the Nunchuk's motion of the update before; one just plugged in has none.
    uint8_t four[WNET_KPAD_MOST * size + 4];
    std::memset(four, 0xEE, sizeof(four));
    assert(wnet_input_to_kpads(&punch, &back, four, size, 16u, 3u, &err) == int32_t(WNET_KPAD_MOST));
    assert(four[WNET_KPAD_MOST * size] == 0xEE);
    assert(wnet_input_to_kpads(&punch, &back, out, size, 16u, 1u, &err) == 3 && std::memcmp(four, out, 3u * size) == 0);
    const uint8_t* const last = four + 3u * size + ex + WNET_KPAD_FS_ACC_X;
    assert(bits_float(wnet_be32(last)) == 1.0f && bits_float(wnet_be32(last + 16)) == 0.0f);
    assert(wnet_input_to_kpads(&punch, &bare, four, size, 16u, 3u, &err) == 3);
    if (with_motion_plus) return;  // unread for a moment, it is a bare one (test_busy_remote)
    // A Remote that can't be read for a moment: its Nunchuk rests.
    struct wnet_seat_input waiting;
    wnet_rest_pose(&waiting, &back);
    assert(waiting.dev_type == WNET_DEV_FREESTYLE && waiting.fs_acc_x == 0 && waiting.fs_acc_y == -32);
}

// The sticks and buttons behind a Motion Plus reach the other console's game
// too, and each still has the device its own console reports.
void test_sticks_behind_motion_plus() {
    struct wnet_seat_map map_host, map_guest;
    assert(wnet_seat_map_init(&map_host, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&map_guest, WNET_ROLE_GUEST, 2, 1, 1));
    struct wnet_sync host, guest;
    wnet_sync_init(&host, &map_host, 2, 1, WNET_FLAG_LOW_BW);
    wnet_sync_init(&guest, &map_guest, 2, 1, WNET_FLAG_LOW_BW);
    const auto share = [&](uint32_t frame, uint8_t device, const uint8_t* status, uint32_t bytes, uint8_t* out) {
        struct wnet_seat_input inputs[WNET_MAX_SEATS] = {};
        wnet_kpad_to_input(status, bytes, 1, 0, device, nullptr, &inputs[0]);
        assert(wnet_sync_record_local(&host, frame, inputs, 0));
        assert(wnet_sync_record_local(&guest, frame, inputs, 0));
        uint8_t packet[WNET_MAX_PACKET_BYTES];
        struct wnet_rx_info info;
        const size_t sent = wnet_encode_packet(&host, packet, sizeof(packet), nullptr, 0);
        assert(sent && wnet_decode_packet(&guest, packet, sent, &info));
        const struct wnet_frame_slot* const slot = wnet_sync_get_slot(&guest, frame);
        assert(slot && std::memcmp(&slot->seats[0], &inputs[0], sizeof(inputs[0])) == 0);
        int32_t err = -9;
        assert(wnet_input_to_kpad(&slot->seats[0], nullptr, out, bytes, &err) == 1 && err == 0);
        assert(out[WNET_KPAD_DEV_TYPE] == device && out[WNET_KPAD_DATA_FORMAT] == WNET_FORMAT_MOTION);
    };
    uint8_t status[240] = {}, out[240];
    status[WNET_KPAD_DEV_TYPE] = 6;
    wnet_put_be32(status + WNET_KPAD_ACC_Y, float_bits(-1.0f));
    wnet_put_be32(status + WNET_KPAD_FS_STICK_X, float_bits(1.0f));
    wnet_put_be32(status + WNET_KPAD_FS_STICK_Y, float_bits(-0.5f));
    share(2, 6, status, sizeof(status), out);
    assert(bits_float(wnet_be32(out + WNET_KPAD_FS_STICK_X)) > 0.98f);
    assert(std::fabs(bits_float(wnet_be32(out + WNET_KPAD_FS_STICK_Y)) + 0.5f) < 0.01f);

    std::memset(status, 0, sizeof(status));
    status[WNET_KPAD_DEV_TYPE] = 7;
    wnet_put_be32(status + WNET_KPAD_ACC_Y, float_bits(-1.0f));
    wnet_put_be32(status + WNET_KPAD_CL_HOLD, 0x0010u);
    wnet_put_be32(status + WNET_KPAD_CL_AXES, float_bits(-1.0f));
    wnet_put_be32(status + WNET_KPAD_CL_AXES + 16u, float_bits(1.0f));
    share(3, 7, status, sizeof(status), out);
    assert(wnet_be32(out + WNET_KPAD_CL_HOLD) == 0x0010u);
    assert(bits_float(wnet_be32(out + WNET_KPAD_CL_AXES)) < -0.98f);
    assert(bits_float(wnet_be32(out + WNET_KPAD_CL_AXES + 16u)) > 0.98f);
}

// How slow a connection can be before the game slows down, in updates to a
// packet, with every player waving both hands and the pointer all the time.
void test_updates_in_a_packet() {
    const uint32_t at_least[] = {24u, 19u, 13u};  // for one, two and three players sent
    for (unsigned players = 1; players <= 3; ++players) {
        wnet_seat_map map{};
        assert(wnet_seat_map_init(&map, WNET_ROLE_HOST, players + 1, players, 0));
        wnet_sync host{};
        wnet_sync_init(&host, &map, 8, 7, 0);
        for (uint32_t f = 8; f <= 40; ++f) {
            wnet_seat_input inputs[WNET_MAX_SEATS]{};
            for (unsigned seat = 0; seat < players; ++seat) {
                wnet_seat_input& in = inputs[seat];
                in.dev_type = WNET_DEV_FREESTYLE;
                in.dpd_valid = 2;
                in.pos_x = static_cast<int16_t>(f * 3);
                in.tilt = static_cast<uint8_t>(f * 13);
                in.acc_x = in.fs_acc_x = static_cast<int8_t>(f);
                in.moving = 1;
                for (int8_t& pull : in.older) pull = static_cast<int8_t>(f + seat);
            }
            assert(wnet_sync_record_local(&host, f, inputs, f / 8));
        }
        uint8_t packet[WNET_MAX_PACKET_BYTES];
        assert(wnet_encode_packet(&host, packet, sizeof(packet), nullptr, 0) > 0);
        assert(packet[15] >= at_least[players - 1]);
    }
}

// Three players with Classic Controllers, every button, stick and the
// pointer changing each frame: about 60 bytes a frame, so 24 unacked frames
// don't fit in one 1,024-byte packet. The packet carries what fits, and the
// rest follows once the peer acks it.
void test_full_packets() {
    wnet_seat_map host_map{}, guest_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 4, 3, 0));
    assert(wnet_seat_map_init(&guest_map, WNET_ROLE_GUEST, 4, 1, 3));
    wnet_sync host{}, guest{};
    wnet_sync_init(&host, &host_map, 8, 7, 0);
    wnet_sync_init(&guest, &guest_map, 8, 7, 0);

    // A hiccup: frames 8..40 recorded with nothing sent.
    for (uint32_t f = 8; f <= 40; ++f) {
        wnet_seat_input h_in[WNET_MAX_SEATS]{}, g_in[WNET_MAX_SEATS]{};
        for (unsigned seat = 0; seat < 3; ++seat) {
            wnet_seat_input& in = h_in[seat];
            in.dev_type = WNET_DEV_CLASSIC;
            in.hold = static_cast<uint16_t>(f * 7 + seat);
            in.cl_hold = static_cast<uint16_t>(f * 13 + seat);
            in.pos_x = static_cast<int16_t>(f * 3 - 100);
            in.pos_y = static_cast<int16_t>(100 - f * 2);
            in.acc_x = static_cast<int8_t>(f);
            in.acc_y = static_cast<int8_t>(-static_cast<int>(f));
            in.acc_z = static_cast<int8_t>(f / 2);
            in.stick_x = static_cast<int8_t>(f + seat);
            in.stick_y = static_cast<int8_t>(f - seat);
            in.rstick_x = static_cast<int8_t>(f * 2);
            in.rstick_y = static_cast<int8_t>(f * 3);
            in.l_trig = static_cast<uint8_t>(f * 5);
            in.r_trig = static_cast<uint8_t>(f * 6);
            in.dpd_valid = 2;
            in.tilt = static_cast<uint8_t>(f * 13 + seat);
            g_in[seat].dev_type = WNET_DEV_CORE;
            g_in[seat].acc_y = -32;
        }
        assert(wnet_sync_record_local(&host, f, h_in, f));
        assert(wnet_sync_record_local(&guest, f, g_in, 0));
    }

    uint8_t pkt[WNET_MAX_PACKET_BYTES];
    wnet_rx_info rx{};
    bool cut = false;
    for (int round = 0; round < 8 && guest.remote_recv_frame != 40; ++round) {
        const size_t n = wnet_encode_packet(&host, pkt, sizeof(pkt), nullptr, 0);
        assert(n > 16 && n <= sizeof(pkt));
        if (pkt[15] < WNET_MAX_BATCH + 8u && wnet_be32(pkt + 8) + pkt[15] - 1u < 40u) cut = true;
        assert(wnet_decode_packet(&guest, pkt, n, &rx));
        // The guest's packets carry its ack.
        const size_t back = wnet_encode_packet(&guest, pkt, sizeof(pkt), nullptr, 0);
        assert(back > 0);
        assert(wnet_decode_packet(&host, pkt, back, &rx));
    }
    assert(cut);
    assert(guest.remote_recv_frame == 40);
    for (uint32_t f = 8; f <= 40; ++f) {
        const wnet_frame_slot* hs = wnet_sync_get_slot(&host, f);
        const wnet_frame_slot* gs = wnet_sync_get_slot(&guest, f);
        assert(hs != nullptr && gs != nullptr && gs->remote_ready && gs->remote_reads == f);
        for (unsigned seat = 0; seat < 3; ++seat) {
            assert(std::memcmp(&hs->seats[seat], &gs->seats[seat], sizeof(wnet_seat_input)) == 0);
        }
    }
}

// The host is inside one long wait. It can repeat the last input but
// cannot supply the next update until it gets out of the wait.
void test_guest_during_host_wait() {
    wnet_seat_map host_map{}, guest_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&guest_map, WNET_ROLE_GUEST, 2, 1, 1));
    wnet_sync host{}, guest{};
    wnet_sync_init(&host, &host_map, 7, 1, 0);
    wnet_sync_init(&guest, &guest_map, 7, 1, 0);
    wnet_seat_input input[WNET_MAX_SEATS]{};
    input[0].dev_type = WNET_DEV_CORE;
    assert(wnet_sync_record_local(&host, 7, input, 0));
    assert(wnet_sync_record_local(&guest, 7, input, 1));
    assert(wnet_sync_record_local(&guest, 8, input, 1));
    uint8_t packet[WNET_MAX_PACKET_BYTES];
    const auto bytes = wnet_encode_packet(&host, packet, sizeof(packet), nullptr, 0);
    wnet_rx_info rx{};
    assert(bytes && wnet_decode_packet(&guest, packet, bytes, &rx));
    assert(wnet_sync_frame_ready(&guest, 7));
    for (unsigned refresh = 0; refresh < 15 * 60; refresh += 4) {
        wnet_decode_packet(&guest, packet, bytes, &rx);
        assert(!wnet_sync_frame_ready(&guest, 8));
    }
    assert(wnet_sync_record_local(&host, 8, input, 1));
    const auto resumed = wnet_encode_packet(&host, packet, sizeof(packet), nullptr, 0);
    assert(resumed && wnet_decode_packet(&guest, packet, resumed, &rx));
    assert(wnet_sync_frame_ready(&guest, 8));
}

// A packet that arrives over a second late, after 64 newer frames: its
// frames' ring slots now hold newer frames, which it must leave alone.
void test_late_packet() {
    wnet_seat_map host_map{}, guest_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&guest_map, WNET_ROLE_GUEST, 2, 1, 1));
    wnet_sync host{}, guest{};
    wnet_sync_init(&host, &host_map, 8, 7, 0);
    wnet_sync_init(&guest, &guest_map, 8, 7, 0);

    uint8_t pkt[WNET_MAX_PACKET_BYTES], late[WNET_MAX_PACKET_BYTES];
    size_t late_bytes = 0;
    wnet_rx_info rx{};
    for (uint32_t f = 8; f <= 90; ++f) {
        wnet_seat_input h_in[WNET_MAX_SEATS]{}, g_in[WNET_MAX_SEATS]{};
        h_in[0].dev_type = WNET_DEV_CORE;
        h_in[0].hold = static_cast<uint16_t>(f);
        g_in[0].dev_type = WNET_DEV_CORE;
        g_in[0].hold = static_cast<uint16_t>(f * 2);
        assert(wnet_sync_record_local(&host, f, h_in, 0));
        assert(wnet_sync_record_local(&guest, f, g_in, 0));
        const size_t n = wnet_encode_packet(&host, pkt, sizeof(pkt), nullptr, 0);
        assert(n > 0);
        if (f == 12) {
            std::memcpy(late, pkt, n);
            late_bytes = n;
        }
        assert(wnet_decode_packet(&guest, pkt, n, &rx));
        const size_t back = wnet_encode_packet(&guest, pkt, sizeof(pkt), nullptr, 0);
        assert(back > 0);
        assert(wnet_decode_packet(&host, pkt, back, &rx));
    }
    assert(late_bytes > 0 && wnet_be32(late + 8) + late[15] - 1u == 12u);

    wnet_decode_packet(&guest, late, late_bytes, &rx);
    // Frames 12 + 64 = 76 and around it: still the guest's own and the
    // host's, as before the late packet.
    for (uint32_t f = 70; f <= 90; ++f) {
        const wnet_frame_slot* gs = wnet_sync_get_slot(&guest, f);
        assert(gs != nullptr && gs->local_ready && gs->remote_ready);
        assert(gs->seats[0].hold == f && gs->seats[1].hold == f * 2);
    }
    assert(guest.remote_recv_frame == 90);
}

void test_finder_patterns() {
    std::vector<uint8_t> code(0x1000, 0);
    auto put32 = [&](size_t off, uint32_t w) {
        wnet_put_be32(code.data() + off, w);
    };
    const uint32_t base = 0x80100000u;

    /* __OSGetSystemTime at 0x80100100 */
    put32(0x100, 0x7C6D42E6u);
    put32(0x104, 0x7C8C42E6u);
    put32(0x108, 0x7CAD42E6u);
    put32(0x10C, 0x7C032800u);
    put32(0x110, 0x4082FFF0u);
    put32(0x114, 0x4E800020u);

    /* OSGetTick at 0x80100120 */
    put32(0x120, 0x7C6C42E6u);
    put32(0x124, 0x4E800020u);

    /* OSGetTime at 0x80100130 calling __OSGetSystemTime (0x80100100) + __OSStartTime 0x800030D8 */
    put32(0x130, 0x9421FFE0u);
    put32(0x134, 0x7C0802A6u);
    put32(0x138, 0x4BFFFFC9u); /* bl 0x80100100 */
    put32(0x13C, 0x3CC08000u); /* lis r6, 0x8000 */
    put32(0x140, 0x80A630DCu); /* lwz r5, 0x30DC(r6) */
    put32(0x144, 0x800630D8u); /* lwz r0, 0x30D8(r6) */
    put32(0x148, 0x4E800020u);

    /* Entry stub setting r13 to 0x80300000 at 0x80100000 */
    put32(0x000, 0x3DA08030u); /* lis r13, 0x8030 */
    put32(0x004, 0x39AD0000u); /* addi r13, r13, 0 */
    put32(0x008, 0x4E800020u);

    /* LCG constants at sdata 0x802FFFC0 (r13 - 0x40), function at 0x80100200, caller at 0x80100240. */
    std::vector<uint8_t> sdata(0x200, 0);
    auto put_s32 = [&](size_t off, uint32_t w) {
        wnet_put_be32(sdata.data() + off, w);
    };
    put_s32(0xC0, 0x0019660Du);
    put_s32(0xC4, 0x3C6EF35Fu);
    put32(0x200, 0x80030000u); /* lwz r0, 0(r3) */
    put32(0x204, 0x80ADFFC0u); /* lwz r5, -0x40(r13) */
    put32(0x208, 0x80CDFFC4u); /* lwz r6, -0x3C(r13) */
    put32(0x20C, 0x4E800020u);
    put32(0x240, 0x386D0020u); /* addi r3, r13, 0x20 -> 0x80300020 */
    put32(0x244, 0x4BFFFFBDu); /* bl 0x80100200 */

    /* A short framed leaf must not borrow the next function's argument saves. */
    put32(0x2E0, 0x9421FFF0u);
    put32(0x2E4, 0x38600000u);
    put32(0x2E8, 0x38210010u);
    put32(0x2EC, 0x4E800020u);

    /* SCFindByteArrayItem at 0x80100300: saves (dst, len, id), looks the
     * item id up in the SYSCONF table, parses it, checks the length, then
     * copies the item through r4 into r3 and returns 1. */
    put32(0x300, 0x9421FFC0u); /* stwu r1, -64(r1) */
    put32(0x304, 0x7C0802A6u); /* mflr r0 */
    put32(0x308, 0x90010044u); /* stw r0, 68(r1) */
    put32(0x30C, 0x7C7B1B78u); /* mr r27, r3 */
    put32(0x310, 0x7C9C2378u); /* mr r28, r4 */
    put32(0x314, 0x7CBD2B78u); /* mr r29, r5 */
    put32(0x318, 0x3BE00000u); /* li r31, 0 */
    put32(0x31C, 0x48000001u); /* bl (stack check) */
    put32(0x320, 0x7C7E1B78u); /* mr r30, r3 */
    put32(0x324, 0x38000000u); /* li r0, 0 */
    put32(0x328, 0x7C1B0040u); /* cmplw r27, r0 */
    put32(0x32C, 0x41820088u);
    put32(0x330, 0x800DB3DCu); /* lwz r0, -19492(r13) */
    put32(0x334, 0x3CA08039u); /* lis r5, 0x8039 */
    put32(0x338, 0x38A562E0u); /* addi r5, r5, 0x62e0 */
    put32(0x33C, 0x7C1D0040u); /* cmplw r29, r0 */
    put32(0x340, 0x4080003Cu);
    put32(0x344, 0x806DB3E0u); /* lwz r3, -19488(r13) */
    put32(0x348, 0x2C030000u); /* cmpwi r3, 0 */
    put32(0x34C, 0x41820030u);
    put32(0x350, 0x7C1D00D0u); /* neg r0, r29 */
    put32(0x354, 0x7C651A14u); /* add r3, r5, r3 */
    put32(0x358, 0x5400083Cu); /* slwi r0, r0, 1 */
    put32(0x35C, 0x7C03022Eu); /* lhzx r0, r3, r0 */
    put32(0x360, 0x2C000000u); /* cmpwi r0, 0 */
    put32(0x364, 0x41820018u);
    put32(0x368, 0x7C05022Eu); /* lhzx r0, r5, r0 */
    put32(0x36C, 0x38810008u); /* addi r4, r1, 8 */
    put32(0x370, 0x7C650214u); /* add r3, r5, r0 */
    put32(0x374, 0x48000001u); /* bl item parser */
    put32(0x378, 0x2C030000u); /* cmpwi r3, 0 */
    put32(0x37C, 0x41820030u);
    put32(0x380, 0x88010011u); /* lbz r0, 17(r1) */
    put32(0x384, 0x2C000000u); /* cmpwi r0, 0 */
    put32(0x388, 0x41820024u);
    put32(0x38C, 0x80010018u); /* lwz r0, 24(r1) */
    put32(0x390, 0x7C00E040u); /* cmplw r0, r28 */
    put32(0x394, 0x40820018u);
    put32(0x398, 0x80810020u); /* lwz r4, 32(r1) */
    put32(0x39C, 0x7F63DB78u); /* mr r3, r27 */
    put32(0x3A0, 0x7F85E378u); /* mr r5, r28 */
    put32(0x3A4, 0x48000001u); /* bl memcpy */
    put32(0x3A8, 0x3BE00001u); /* li r31, 1 */

    std::vector<riftwii::CodeRange> text = {{base, code.data(), code.size()}};
    std::vector<riftwii::CodeRange> all = {text[0], {0x802FFF00u, sdata.data(), sdata.size()}};
    const riftwii::WiinetGameSymbols syms = riftwii::find_wiinet_game_symbols(text, all, base);
    assert(syms.os_get_system_time == 0x80100100u);
    assert(syms.os_get_tick == 0x80100120u);
    assert(syms.os_get_time == 0x80100130u);
    assert(syms.rng_seed == 0x80300020u);
    assert(syms.sc_find_byte_array == 0x80100300u);

    // A halfword seed below r13. Both stores and the load must agree,
    // and the checkpoint must be able to read it as an aligned word.
    put_s32(0xC0, 0);
    put32(0x400, 0xB06DFFE0u);
    put32(0x404, 0x4E800020u);
    put32(0x408, 0x9421FFF0u);
    put32(0x40C, 0xA08DFFE0u);
    put32(0x410, 0x7C800E70u);
    put32(0x438, 0x40820010u);
    put32(0x43C, 0x38030101u);
    put32(0x440, 0xB001000Au);
    put32(0x444, 0x5403043Eu);
    put32(0x448, 0xB06DFFE0u);
    put32(0x44C, 0x8861000Au);
    const auto seed = [&] { return riftwii::find_wiinet_game_symbols(text, all, base).rng_seed; };
    assert(seed() == 0x802FFFE0u);
    put32(0x448, 0xB06DFFE2u);
    assert(seed() == 0);
    put32(0x400, 0xB06DFFE2u);
    assert(seed() == 0);
    put32(0x40C, 0xA08DFFE2u);
    assert(seed() == 0);

    /* A branch around an early return keeps the copy in this function. */
    put32(0x37C, 0x41820008u);
    put32(0x380, 0x4E800020u);
    put32(0x384, 0x88010011u);
    assert(riftwii::find_wiinet_game_symbols(text, all, base).sc_find_byte_array == 0x80100300u);
    put32(0x32C, 0x60000000u);
    put32(0x37C, 0x60000000u);
    assert(riftwii::find_wiinet_game_symbols(text, all, base).sc_find_byte_array == 0u);

    /* The MSL C library's rand(): state = state * 1103515245 + 12345 in
     * small data. Its seed must be found from the constants and the store. */
    {
        std::vector<uint8_t> msl_code(0x1000, 0);
        auto put_msl = [&](size_t off, uint32_t w) {
        wnet_put_be32(msl_code.data() + off, w);
        };
        put_msl(0x000, 0x3DA08030u); /* lis r13, 0x8030 */
        put_msl(0x004, 0x39AD0000u); /* addi r13, r13, 0 */
        put_msl(0x500, 0x3C6041C6u); /* lis r3, 0x41C6 */
        put_msl(0x504, 0x808DFF00u); /* lwz r4, -256(r13) */
        put_msl(0x508, 0x38034E6Du); /* addi r0, r3, 0x4E6D */
        put_msl(0x50C, 0x7C6401D6u); /* mullw r3, r4, r0 */
        put_msl(0x510, 0x38033039u); /* addi r0, r3, 12345 */
        put_msl(0x514, 0x900DFF00u); /* stw r0, -256(r13) */
        put_msl(0x518, 0x5403847Eu); /* rlwinm r3, r0, 16, 17, 31 */
        put_msl(0x51C, 0x4E800020u); /* blr */
        std::vector<uint8_t> msl_sdata(0x100, 0);
        const std::vector<riftwii::CodeRange> msl_text = {{base, msl_code.data(), msl_code.size()}};
        const std::vector<riftwii::CodeRange> msl_all = {
            msl_text[0], {0x802FFF00u, msl_sdata.data(), msl_sdata.size()}};
        assert(riftwii::find_wiinet_game_symbols(msl_text, msl_all, base).rng_seed == 0x802FFF00u);
        put_msl(0x514, 0x900DFF04u); /* the store's offset must match the load's */
        assert(riftwii::find_wiinet_game_symbols(msl_text, msl_all, base).rng_seed == 0u);

        /* A game that starts in code of its own (Mario & Sonic at the
         * Olympic Winter Games), with the start-up code past what is read
         * from the entry: the seed is still found, and only the seed uses
         * that base. Without r2 set beside r13 it isn't start-up code. */
        put_msl(0x514, 0x900DFF00u);
        put_msl(0x000, 0x4E800020u);
        put_msl(0x004, 0x4E800020u);
        put_msl(0x600, 0x3C408031u); /* lis r2, 0x8031 */
        put_msl(0x604, 0x38420000u); /* addi r2, r2, 0 */
        put_msl(0x608, 0x3DA08030u); /* lis r13, 0x8030 */
        put_msl(0x60C, 0x39AD0000u); /* addi r13, r13, 0 */
        const riftwii::WiinetGameSymbols own_start = riftwii::find_wiinet_game_symbols(msl_text, msl_all, base);
        assert(own_start.rng_seed == 0x802FFF00u);
        assert(own_start.small_data_base == 0u);
        put_msl(0x600, 0x60000000u);
        assert(riftwii::find_wiinet_game_symbols(msl_text, msl_all, base).rng_seed == 0u);
    }

    /* Wii Party's own generator (Schrage's multiply by 16807), the
     * instructions of its US release. Its state comes first in the check, the
     * library's rand() second. */
    {
        std::vector<uint8_t> code(0x1000, 0);
        auto put = [&](size_t off, uint32_t w) {
            code[off + 0] = static_cast<uint8_t>(w >> 24);
            code[off + 1] = static_cast<uint8_t>(w >> 16);
            code[off + 2] = static_cast<uint8_t>(w >> 8);
            code[off + 3] = static_cast<uint8_t>(w);
        };
        auto put_draw = [&](size_t off, uint32_t offset) {
            const uint32_t words[] = {
                0x80AD0000u | offset, /* lwz r5, state(r13) */
                0x2C050000u,          /* cmpwi r5, 0 */
                0x40820010u,          /* bne +16 */
                0x60000000u,          /* (the clock, for the first state) */
                0x6C65D826u, 0x68A5BC89u,
                0x3C80069Cu,          /* lis r4, 1692 */
                0x3C600002u,          /* lis r3, 2 */
                0x380416BDu,          /* addi r0, r4, 5821 */
                0x7C802816u,          /* mulhwu r4, r0, r5 */
                0x3803F31Du,          /* addi r0, r3, -3299 */
                0x7C642850u,          /* subf r3, r4, r5 */
                0x5463F87Eu,          /* srwi r3, r3, 1 */
                0x7C632214u,          /* add r3, r3, r4 */
                0x5463843Eu,          /* srwi r3, r3, 16 */
                0x7C0301D6u,          /* mullw r0, r3, r0 */
                0x7C002850u,          /* subf r0, r0, r5 */
                0x1C630B14u,          /* mulli r3, r3, 2836 */
                0x1C0041A7u,          /* mulli r0, r0, 16807 */
                0x7C601850u,          /* subf r3, r0, r3 */
                0x906D0000u | offset, /* stw r3, state(r13) */
            };
            for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i) put(off + 4 * i, words[i]);
        };
        put(0x000, 0x3DA08030u); /* lis r13, 0x8030 */
        put(0x004, 0x39AD0000u); /* addi r13, r13, 0 */
        put_draw(0x300, 0x8A38u);
        put_draw(0x400, 0x8A38u);
        const uint32_t library_rand[] = {0x3C6041C6u, 0x808DFF00u, 0x38034E6Du, 0x7C6401D6u,
                                         0x38033039u, 0x900DFF00u, 0x5403847Eu, 0x4E800020u};
        for (size_t i = 0; i < 8; ++i) put(0x500 + 4 * i, library_rand[i]);
        const std::vector<riftwii::CodeRange> text = {{base, code.data(), code.size()}};
        auto found = riftwii::find_wiinet_game_symbols(text, text, base);
        assert(found.rng_seed == 0x802F8A38u);
        assert(found.rng_other == 0x802FFF00u);
        put_draw(0x400, 0x8A3Cu); /* two states: neither is the game's one seed */
        found = riftwii::find_wiinet_game_symbols(text, text, base);
        assert(found.rng_seed == 0x802FFF00u);
        assert(found.rng_other == 0u);
        put_draw(0x400, 0x8A38u);
        put(0x300, 0x80AD8A3Cu); /* loaded from elsewhere than it is stored: only the other draw counts */
        assert(riftwii::find_schrage_rng_seed(text, 0x80300000u) == 0x802F8A38u);
    }

    /* Verify mftb r3 (0x7C6C42E6, tbr=268 -> ra field 12) is displaceable with scratch r12,
     * while mftb r12 (0x7D8C42E6) is rejected because rd == 12. */
    std::string why;
    assert(riftwii::displaceable(0x7C6C42E6u, 12u, why));
    assert(!riftwii::displaceable(0x7D8C42E6u, 12u, why));

    /* Low-BW batching holds background read-count changes until max_batch, while flushing on button change. */
    wnet_sync sync{};
    wnet_seat_map map{};
    assert(wnet_seat_map_init(&map, WNET_ROLE_HOST, 2u, 1u, 0u));
    wnet_sync_init(&sync, &map, 9u, 8u, WNET_FLAG_LOW_BW);
    wnet_seat_input in[WNET_MAX_SEATS]{};
    in[0].dev_type = WNET_DEV_CORE;
    /* Match the startup rest pose so only the disc count changes. */
    in[0].acc_y = -32;
    assert(wnet_sync_record_local(&sync, 9u, in, 1u));
    sync.last_sent_frame = 9u;
    assert(wnet_sync_record_local(&sync, 10u, in, 2u));
    assert(wnet_sync_should_send(&sync, 10u, 0) == 0);
    in[0].hold = 0x0100u;
    assert(wnet_sync_record_local(&sync, 11u, in, 2u));
    assert(wnet_sync_should_send(&sync, 11u, 0) == 1);
}

void test_async_end_finder() {
    /* The background-job check's shape with made-up offsets, addresses and
     * call targets: the finder must ignore those and keep the rest. */
    const std::uint32_t shape[] = {
        0x9421FFD0u, 0x7C0802A6u, 0x90010034u, 0x39610030u, 0x48123455u, 0x3CA08012u, 0x7C7E1B78u,
        0x7C9D2378u, 0x38651230u, 0x48100011u, 0x801E0200u, 0x3BFE0010u, 0x5400103Au, 0x7C7E0214u,
        0x3BC30010u, 0x48000008u, 0x3BFF0004u, 0x7C1FF040u, 0x41820020u, 0x807F0000u, 0x7FA4EB78u,
        0x8063000Cu, 0x4BF00001u, 0x7C600034u, 0x5400D97Fu, 0x4182FFDCu, 0x3C608012u, 0x83DF0000u,
        0x38631230u, 0x48100101u, 0x887E0010u,
    };
    const std::size_t words = sizeof(shape) / sizeof(shape[0]);
    std::vector<std::uint8_t> code(0x400, 0);
    auto put = [&code](std::size_t offset, std::uint32_t value) {
        wnet_put_be32(code.data() + offset, value);
    };
    for (std::size_t index = 0; index < words; ++index) put(0x100 + 4 * index, shape[index]);
    const std::vector<riftwii::CodeRange> text = {{0x80400000u, code.data(), code.size()}};
    assert(riftwii::find_async_end(text) == 0x80400100u);

    /* A second copy: no way to tell which is the job check, so none. */
    for (std::size_t index = 0; index < words; ++index) put(0x200 + 4 * index, shape[index]);
    assert(riftwii::find_async_end(text) == 0u);

    /* One copy with a different register: not the same function. */
    put(0x200 + 4 * 6, 0x7C7F1B78u); /* mr r31, r3 */
    assert(riftwii::find_async_end(text) == 0x80400100u);
    put(0x100 + 4 * 20, 0x7FA5EB78u); /* mr r5, r29 */
    assert(riftwii::find_async_end(text) == 0u);
}

// The few instructions DVDFastOpen is made of, run on a small memory, so the
// rewritten end can be compared with the original one by what it does.
struct FileOpenMachine {
    static constexpr std::uint32_t kInfo = 0x100, kTable = 0x200, kSmallData = 0x400;
    std::uint32_t r[32] = {};
    std::vector<std::uint32_t> memory = std::vector<std::uint32_t>(0x200, 0xDEADBEEFu);

    std::uint32_t& at(std::uint32_t address) {
        assert(address % 4 == 0 && address / 4 < memory.size());
        return memory[address / 4];
    }

    // Returns r3, with `info` as the caller's DVDFileInfo of leftovers.
    std::uint32_t run(const std::vector<std::uint32_t>& code, std::uint32_t file) {
        int compared = 0;
        r[3] = file;
        r[4] = kInfo;
        r[13] = kSmallData;
        for (std::size_t pc = 0, steps = 0; steps < 64; ++steps) {
            assert(pc < code.size());
            const std::uint32_t word = code[pc];
            const unsigned d = word >> 21 & 31, a = word >> 16 & 31, b = word >> 11 & 31;
            const std::int32_t value = static_cast<std::int16_t>(word);
            std::size_t next = pc + 1;
            const auto sign = [](std::int64_t v) { return v < 0 ? -1 : v > 0 ? 1 : 0; };
            switch (word >> 26) {
            case 7: r[d] = r[a] * static_cast<std::uint32_t>(value); break;
            case 11: compared = sign(std::int64_t{static_cast<std::int32_t>(r[a])} - value); break;
            case 14: r[d] = (a ? r[a] : 0u) + static_cast<std::uint32_t>(value); break;
            case 16: {
                const unsigned bit = a & 3u;
                const bool set = bit == 0 ? compared < 0 : compared == 0;
                assert(bit == 0 || bit == 2);
                if (set == (d == 12)) next = pc + value / 4;
                break;
            }
            case 19: return r[3];
            case 21:
                assert(word == 0x5400000Fu);
                r[0] &= 0xFF000000u;
                compared = r[0] == 0 ? 0 : -1;
                break;
            case 31:
                if ((word >> 1 & 0x3FF) == 32) compared = sign(std::int64_t{r[a]} - std::int64_t{r[b]});
                else if ((word >> 1 & 0x3FF) == 266) r[d] = r[a] + r[b];
                else if ((word >> 1 & 0x3FF) == 23) r[d] = at(r[a] + r[b]);
                else if ((word >> 1 & 0x3FF) == 536) r[a] = r[d] >> r[b];
                else assert(false);
                break;
            case 32: r[d] = at(r[a] + static_cast<std::uint32_t>(value)); break;
            case 36: at(r[a] + static_cast<std::uint32_t>(value)) = r[d]; break;
            default: assert(false);
            }
            pc = next;
        }
        assert(false);
        return 0;
    }
};

void test_file_open_end() {
    // DVDFastOpen as in eleven games' programs, with their own small-data places.
    const std::vector<std::uint32_t> code = {
        0x2C030000u, 0x41800024u, 0x800D0008u, 0x7C030040u, 0x40800018u, 0x1CE3000Cu, 0x806D0010u,
        0x7C03382Eu, 0x5400000Fu, 0x4182000Cu, 0x38600000u, 0x4E800020u, 0x7C633A14u, 0x80AD0060u,
        0x80C30004u, 0x38000000u, 0x38600001u, 0x7CC52C30u, 0x90A40030u, 0x80AD0010u, 0x7CA53A14u,
        0x80A50008u, 0x90A40034u, 0x90040038u, 0x9004000Cu, 0x4E800020u,
    };
    std::vector<std::uint8_t> bytes(16 + code.size() * 4 + 16);
    const auto fill = [&](const std::vector<std::uint32_t>& words, std::size_t offset) {
        for (std::size_t i = 0; i < words.size(); ++i) wnet_put_be32(bytes.data() + offset + i * 4, words[i]);
    };
    fill(code, 16);
    const std::vector<riftwii::CodeRange> text = {{0x80100000u, bytes.data(), bytes.size()}};
    const riftwii::FileOpenEnd end = riftwii::find_file_open_end(text);
    assert(end.address == 0x80100000u + 16 + 9 * 4);
    std::vector<std::uint32_t> changed = code;
    for (std::size_t i = 0; i < riftwii::kFileOpenWords; ++i) {
        assert(end.before[i] == code[9 + i]);
        changed[9 + i] = end.after[i];
    }
    const auto open = [](const std::vector<std::uint32_t>& program, std::uint32_t file, FileOpenMachine& m) {
        m.at(FileOpenMachine::kSmallData + 8) = 3;     // entries
        m.at(FileOpenMachine::kSmallData + 0x10) = FileOpenMachine::kTable;
        m.at(FileOpenMachine::kSmallData + 0x60) = 2;  // the place is kept in words
        const std::uint32_t table[] = {0x01000000u, 0u, 3u, 0x01000001u, 0u, 3u, 0x00000005u, 0x1000u, 0x4321u};
        for (std::size_t i = 0; i < 9; ++i) m.at(FileOpenMachine::kTable + static_cast<std::uint32_t>(i) * 4) = table[i];
        return m.run(program, file);
    };
    // A file on the disc: the same answer, and every word of memory the same.
    {
        FileOpenMachine before, after;
        assert(open(code, 2, before) == 1 && open(changed, 2, after) == 1);
        assert(before.memory == after.memory);
        assert(after.at(FileOpenMachine::kInfo + 0x30) == 0x400u && after.at(FileOpenMachine::kInfo + 0x34) == 0x4321u);
    }
    // Not found (-1), past the table, a folder: still "no", now with nothing to read.
    for (const std::uint32_t file : {0xFFFFFFFFu, 3u, 1u}) {
        FileOpenMachine before, after;
        assert(open(code, file, before) == 0 && open(changed, file, after) == 0);
        assert(before.at(FileOpenMachine::kInfo + 0x34) == 0xDEADBEEFu);
        assert(after.at(FileOpenMachine::kInfo + 0x30) == 0 && after.at(FileOpenMachine::kInfo + 0x34) == 0);
        before.at(FileOpenMachine::kInfo + 0x30) = before.at(FileOpenMachine::kInfo + 0x34) = 0;
        assert(before.memory == after.memory);
    }
    // One other instruction, or a second copy: nothing to change.
    wnet_put_be32(bytes.data() + 16 + 17 * 4, 0x7CC52830u);
    assert(riftwii::find_file_open_end(text).address == 0);
    fill(code, 16);
    assert(riftwii::find_file_open_end({text[0], text[0]}).address == 0);
}

void test_scene_poll() {
    // Synthetic loading loop and receive helper in separate code ranges.
    const uint32_t loop[] = {
        0x806D0100, 0x38800001, 0x48001001, 0x806D0100, 0x48002001, 0x80630050,
        0x38810008, 0x4BFFFFE5, 0x80010008, 0x7C7F1B78, 0x2C000000, 0x4182FFD4,
        0x806D0100, 0x48003001, 0x7C1F1840, 0x4082FFC4,
    };
    const uint32_t receive[] = {
        0x9421FFE0, 0x7C0802A6, 0x2C030000, 0x90010024, 0x38000000, 0x93E1001C,
        0x7C9F2378, 0x90010008, 0x38000000, 0x41820014, 0x38810008, 0x38A00000,
        0x48004001, 0x7C601B78, 0x2C1F0000, 0x41820008, 0x901F0000,
    };
    uint8_t code[sizeof(loop)], helper[sizeof(receive)];
    for (size_t index = 0; index < sizeof(loop) / 4; ++index) {
        wnet_put_be32(code + 4 * index, loop[index]);
    }
    for (size_t index = 0; index < sizeof(receive) / 4; ++index) {
        wnet_put_be32(helper + 4 * index, receive[index]);
    }
    const riftwii::CodeRange scene{0x80401000u, code, sizeof(code)};
    const riftwii::CodeRange poll{0x80400000u, helper, sizeof(helper)};
    assert(!riftwii::find_scene_poll({scene}));
    wnet_put_be32(code + 7 * 4, 0x4BFFEFE5u);
    assert(riftwii::find_scene_poll({scene, poll}) == scene.address + 24);
    assert(!riftwii::find_scene_poll({scene, poll, scene}));
    wnet_put_be32(helper + 9 * 4, 0x60000000u);
    assert(!riftwii::find_scene_poll({scene, poll}));

    // A queued message stays available across polls until the last player
    // has finished and that agreement comes back in the delayed input.
    uint32_t names[4][WNET_ASYNC_SLOTS] = {};
    uint32_t masks[4] = {};
    for (unsigned player = 0; player < 4; ++player) {
        assert(!wnet_async_answer(names[player], &masks[player], 100 + player, player != 0, 0, 0));
    }
    assert(!(masks[0] & masks[1] & masks[2] & masks[3]));
    assert(!wnet_async_answer(names[0], &masks[0], 100, 1, 0, 0));
    const auto agreed = masks[0] & masks[1] & masks[2] & masks[3];
    for (unsigned player = 0; player < 4; ++player) {
        assert(wnet_async_answer(names[player], &masks[player], 100 + player, 1, agreed, 0));
        assert(!masks[player]);
    }
}

void test_music_beat_finder() {
    const uint32_t words[] = {
        0x9421fff0, 0x7c0802a6, 0x90010014, 0x806d1234, 0x48001001, 0x5460043f,
        0xb06dff80, 0x4082000c, 0x38000078, 0xb00dff80, 0x806d1234, 0x48002001,
        0x986d0081, 0x806d1234, 0x48003001, 0x986d0082, 0x806d1234, 0x48004001,
        0x986d0083, 0x48005001, 0x2c030000, 0x41820024,
    };
    uint8_t code[sizeof(words)];
    for (size_t index = 0; index < sizeof(words) / 4; ++index) {
        wnet_put_be32(code + 4 * index, words[index]);
    }
    const riftwii::CodeRange range{0x80401000u, code, sizeof(code)};
    const auto site = riftwii::find_music_beat({range});
    assert(site.store == 0x80401048u && site.tempo_offset == -128 && site.beat_offset == 129);
    assert(!riftwii::find_music_beat({range, range}).store);
    wnet_put_be32(code + 15 * 4, 0x986d0084);
    assert(!riftwii::find_music_beat({range}).store);
}

void test_music_position_finder() {
    /* Wii Play: Motion (US) from 0x8007eb40. */
    const uint32_t words[] = {0x3be00000, 0x7fe0fe70, 0x7fff0078, 0x48000008, 0x3be00000, 0x7fe3fb78, 0x83e1004c,
                              0x83c10048, 0x83a10044, 0x80010054, 0x7c0803a6, 0x38210050, 0x4e800020};
    uint8_t code[sizeof(words)];
    for (size_t index = 0; index < sizeof(words) / 4; ++index) wnet_put_be32(code + 4 * index, words[index]);
    const riftwii::CodeRange range{0x8007eb40u, code, sizeof(code)};
    const auto site = riftwii::find_music_position({range});
    assert(site.store == 0x8007eb58u && !site.tempo_offset && !site.beat_offset);
    assert(!riftwii::find_music_beat({range}).store);
    assert(!riftwii::find_music_position({range, range}).store);
}

void test_music_history() {
    wnet_seat_map host_map{}, guest_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&guest_map, WNET_ROLE_GUEST, 2, 1, 1));
    wnet_sync host{}, guest{};
    wnet_sync_init(&host, &host_map, 3, 8, WNET_FLAG_LOW_BW);
    wnet_sync_init(&guest, &guest_map, 3, 8, WNET_FLAG_LOW_BW);
    wnet_seat_input input[WNET_MAX_SEATS]{};
    input[0].acc_y = -32;
    uint8_t packet[WNET_MAX_PACKET_BYTES];
    wnet_rx_info received{};
    const uint32_t samples[] = {0x01230000, 0x01230000, 0x01230000, 0x01230281, 0x01230000};
    for (uint32_t frame = 3; frame < 8; ++frame) {
        input[0].music = samples[frame - 3];
        assert(wnet_sync_record_local(&host, frame, input, 0));
        const size_t bytes = wnet_encode_packet(&host, packet, sizeof(packet), nullptr, 0);
        // Lose every packet except the final resend. Two identical updates
        // cost one run byte; each music change costs two headers and a word.
        if (frame != 7) continue;
        assert(bytes == 16 + 3 * 6 + 1);
        assert(!wnet_decode_packet(&guest, packet, bytes - 1, &received));
        assert(!wnet_sync_get_slot(&guest, 3));
        assert(wnet_decode_packet(&guest, packet, bytes, &received));
    }
    for (uint32_t frame = 0; frame < 8; ++frame) {
        const uint32_t expected = frame < 3 ? 0 : samples[frame - 3];
        assert(wnet_sync_get_slot(&host, frame)->seats[0].music == expected);
        assert(wnet_sync_get_slot(&guest, frame)->seats[0].music == expected);
    }
}

void test_load_done_finder() {
    std::vector<uint8_t> code(0x400, 0);
    auto put = [&](std::size_t at, uint32_t word) {
        wnet_put_be32(code.data() + at, word);
    };
    /* New Super Mario Bros. Wii (US) at 0x8016b4d0. */
    const uint32_t shape[] = {0x38000001u, 0x98030008u, 0x806DADACu, 0x38630028u, 0x48000000u | 0x4A8A0u};
    for (std::size_t index = 0; index < 5; ++index) put(0x100 + 4 * index, shape[index]);
    const std::vector<riftwii::CodeRange> text = {{0x80400000u, code.data(), code.size()}};
    assert(riftwii::find_load_done(text) == 0x80400100u);

    /* A call instead of the tail branch: not the same step. */
    put(0x200, shape[0]);
    put(0x204, shape[1]);
    put(0x208, 0x806D1234u);
    put(0x20C, shape[3]);
    put(0x210, 0x48000001u);
    assert(riftwii::find_load_done(text) == 0x80400100u);

    /* A second copy: no way to tell which is the loader's, so none. */
    put(0x210, 0x48000010u);
    assert(riftwii::find_load_done(text) == 0u);
}

void test_nickname_item() {
    uint8_t dst[22];
    std::memset(dst, 0xA5, sizeof(dst));
    assert(wnet_scfill_nickname(dst, sizeof(dst), 12u) == 1);
    for (uint8_t b : dst) assert(b == 0u);

    std::memset(dst, 0xA5, sizeof(dst));
    assert(wnet_scfill_nickname(dst, sizeof(dst), 11u) == 0);  // another item passes through
    assert(wnet_scfill_nickname(dst, sizeof(dst), 13u) == 0);
    assert(wnet_scfill_nickname(dst, 20u, 12u) == 0);  // not the NIK length
    assert(wnet_scfill_nickname(nullptr, sizeof(dst), 12u) == 0);
    for (uint8_t b : dst) assert(b == 0xA5u);
}

void test_music_reads() {
    rt_wnet_state state{};
    wnet_music_span spans[2]{};
    state.music = spans;
    constexpr uint32_t title = 0x3ea70000u;
    constexpr uint32_t opening = 0x3cf71000u;
    assert(!wnet_music_read(&state, title, 64u));
    state.music[0] = {title, 0x30000u};
    state.music[1] = {opening, 0x8000u};
    state.music_count = 2u;

    // A refill from the previous song may overlap the next song's first read.
    assert(wnet_music_read(&state, opening, 64u));
    assert(wnet_music_read(&state, title + 0x1000u, 0x4000u));
    assert(wnet_music_read(&state, opening + 0x1000u, 0x4000u));
    assert(!wnet_music_read(&state, opening + 0x1001u, 0x4000u));
    assert(!wnet_music_read(&state, opening + 0x2000u, 32u));
    assert(!wnet_music_read(&state, title - 1u, 32u));
    assert(!wnet_music_read(&state, title, 0u));
    assert(!wnet_music_read(&state, title, UINT32_MAX));
    assert(!wnet_music_read(&state, UINT32_MAX, 32u));
}

void test_stream_headers() {
    std::uint8_t header[] = {'R', 'S', 'T', 'M', 0xFE, 0xFF, 1, 0, 0, 0, 1, 0};
    assert(riftwii::wiinet_stream_header(header, sizeof(header), 256));
    assert(!riftwii::wiinet_stream_header(header, 11, 256));
    assert(!riftwii::wiinet_stream_header(header, sizeof(header), 255));
    header[10] = 0;
    assert(!riftwii::wiinet_stream_header(header, sizeof(header), 256));
    header[10] = 1;
    header[4] = 0xFF;
    header[5] = 0xFE;
    assert(!riftwii::wiinet_stream_header(header, sizeof(header), 256));
    for (const char* magic : {"THP", "BIKi", "MOC5"}) {
        std::memcpy(header, magic, 4);
        assert(riftwii::wiinet_stream_header(header, sizeof(header), 256));
    }
    for (const char* magic : {"THPX", "MORE", "DATA"}) {
        std::memcpy(header, magic, 4);
        assert(!riftwii::wiinet_stream_header(header, sizeof(header), 256));
    }
}

// Mario Party 9 has more songs and movies than the list has room for; its
// menu song was left out and slowed every load.
void test_stream_spans() {
    std::vector<std::uint8_t> bytes;
    std::string names(1, '\0');
    const auto word = [&](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    };
    struct File { const char* name; std::uint32_t offset, size; };
    const File files[] = {
        {"c.brstm", 0x3000, 0x1000}, {"a.brstm", 0x1000, 0xFF1}, {"data.arc", 0x4000, 0x1000},
        {"b.BRSTM", 0x2000, 0x1000}, {"d.mo", 0x5000, 0x800},     {"e.thp", 0x9000, 0x20},
        {"empty.brstm", 0x9800, 0},   {"f.bik", 0xC000, 0x40},
    };
    const std::uint32_t count = 1 + sizeof(files) / sizeof(files[0]);
    word(0x01000000u), word(0), word(count);
    for (const File& file : files) {
        word(static_cast<std::uint32_t>(names.size())), word(file.offset / 4), word(file.size);
        names += std::string(file.name) + '\0';
    }
    bytes.insert(bytes.end(), names.begin(), names.end());
    riftwii::Fst fst;
    std::string error;
    assert(riftwii::Fst::parse(bytes.data(), bytes.size(), true, fst, error));
    bool full = true;
    const auto spans = riftwii::find_wiinet_streams(fst, 8, full);
    assert(!full && spans.size() == 4);
    assert(spans[0].start_word == 0x1000 / 4 && spans[0].bytes == 0x3000);
    assert(spans[1].start_word == 0x5000 / 4 && spans[1].bytes == 0x800);
    assert(spans[2].start_word == 0x9000 / 4 && spans[2].bytes == 0x20);
    assert(spans[3].start_word == 0xC000 / 4 && spans[3].bytes == 0x40);
    assert(riftwii::find_wiinet_streams(fst, 2, full).size() == 2 && full);

    std::uint32_t index = 0;
    assert(fst.create_file("/song.er", 0xD000, 64, index, error));
    assert(fst.set_file_extent(index, 0x200008000ull, 63, error));
    assert(fst.create_file("/data.er", 0x200008040ull, 64, index, error));
    const std::vector<riftwii::WiinetPackFile> files_by_content = {
        {0x4000 / 4, true}, {0xC000 / 4, false}, {0x80002000, true}, {0x80002010, false},
    };
    const auto patched = riftwii::find_wiinet_streams(fst, 8, full, files_by_content);
    assert(!full && patched.size() == 3);
    assert(patched[0].start_word == 0x1000 / 4 && patched[0].bytes == 0x4800);
    assert(patched[1].start_word == 0x9000 / 4);
    assert(patched[2].start_word == 0x80002000 && patched[2].bytes == 64);
    assert(riftwii::find_wiinet_streams(fst, 2, full, files_by_content).size() == 2 && full);
}

// The answer to "what is this Remote's battery" is the same on every console.
void test_seat_info() {
    std::uint8_t info[WNET_INFO_BYTES];
    std::memset(info, 0xA5, sizeof(info));
    wnet_seat_info(info, WNET_DEV_CORE, 1);
    for (unsigned i = 0; i < 20; ++i) assert(info[i] == 0);
    assert(info[20] == 4 && info[21] == 2 && info[22] == 0 && info[23] == 0);
    wnet_seat_info(info, WNET_DEV_FREESTYLE, 0);
    assert(info[8] == 0 && info[11] == 1 && info[20] == 4 && info[21] == 1);
}

void test_rand_state_seed() {
    constexpr std::uint32_t base = 0x80010000u, small_data = 0x80275800u;
    std::vector<std::uint32_t> code = {
        0x3C8041C6u, 0x80A30000u, 0x38044E6Du, 0x7C8501D6u, 0x38043039u, 0x90030000u, 0x5403847Eu, 0x4E800020u,
        0x386D8B90u, 0x90010014u, 0x4BFFFFD9u,  // addi r3,r13,-29808; stw r0,20(r1); bl rand_r
        0x7FE3FB78u, 0x4BFFFFD1u,               // mr r3,r31; bl rand_r: another object's own state
        0x386D8B90u, 0x4BFFFFC9u,
    };
    const auto find = [&] {
        std::vector<std::uint8_t> bytes;
        for (std::uint32_t word : code)
            for (int shift = 24; shift >= 0; shift -= 8) bytes.push_back(static_cast<std::uint8_t>(word >> shift));
        return riftwii::find_rand_state_seed({{base, bytes.data(), bytes.size()}}, small_data);
    };
    assert(find() == 0x8026E390u);
    code[13] = 0x386D8B94u;  // a second seed
    assert(find() == 0);
    code[13] = 0x386D8B90u;
    code[0] = 0x3C8041C7u;
    assert(find() == 0);
}

void test_interrupt_restore() {
    constexpr uint32_t floating_point = 0x2000u;
    constexpr uint32_t interrupts = 0x8000u;
    constexpr uint32_t other_bits = 0x1032u;

    // The registers can have gone to another thread or callback between the
    // read of the machine state and its write, so the write never claims them:
    // not when interrupts go off, nor when they come back on.
    const uint32_t before = other_bits | interrupts | floating_point;
    assert(wnet_with_interrupt_bit(before, 0u) == other_bits);
    assert(wnet_with_interrupt_bit(before, before) == (other_bits | interrupts));
    assert(wnet_with_interrupt_bit(before, before & ~interrupts) == other_bits);
    // With interrupts off nothing can come in between, and OSInit needs the
    // registers before the SDK can hand them out: they stay as they are.
    assert(wnet_with_interrupt_bit(other_bits | floating_point, interrupts) == before);
    assert(wnet_with_interrupt_bit(other_bits | floating_point, 0u) == (other_bits | floating_point));
    // Only the interrupt bit comes from the saved state.
    assert(wnet_with_interrupt_bit(other_bits, floating_point | 0x0100u) == other_bits);
}

void test_probe_before_kpad() {
    // A game that polls WPADProbe before any KPADRead sees the seeded
    // connected seats, so a watch-only console does not stop at a
    // disconnected physical probe before the gate can start.
    rt_wnet_state state{};
    rt_wnet_context context{};
    context.role = WNET_ROLE_WATCH;
    context.total_players = 3;
    assert(wnet_prepare_state(&context, &state, 60750000u));
    // The words of a request to IOS that never change are set here, not by the
    // code in the game: the address of a send, and the sizes on both ways.
    for (const wnet_send& send : state.sends) {
        assert(send.params[1] == 0u && send.params[2] == 1u);
        assert(send.request.vec[3] == 40u && send.request.done == 1u);
    }
    assert(state.rx.vec[1] == 8u && state.rx.vec[3] == sizeof(state.rx_buf) && state.rx.vec[5] == 8u);
    assert(state.spare_ready == 0u);  // until the loader has a second socket
    for (int32_t chan = 0; chan < 3; ++chan) {
        uint32_t type = 99;
        assert(wnet_probe_seat(&state.cur_slot, 3u, chan, &type) == 0);
        assert(type == WNET_DEV_CORE);
    }
    assert(wnet_probe_seat(&state.cur_slot, 3u, 3, nullptr) == -1);
    assert(wnet_probe_seat(&state.cur_slot, 3u, -1, nullptr) == -1);
}

void test_stop_session() {
    rt_wnet_context host{};
    host.role = WNET_ROLE_HOST;
    host.flags = RT_WNET_FLAG_ACTIVE | RT_WNET_FLAG_CLOCK | RT_WNET_FLAG_DI_HOLD;
    host.total_players = 3;
    host.local_count = 2;
    host.delay = 6;
    host.watcher_count = 1;
    host.watcher_ports[0] = 53792;
    rt_wnet_state state{};
    assert(wnet_prepare_state(&host, &state, 60750000u));
    assert(state.sends[0].request.done && state.sends[WNET_SENDS - 1].request.done && state.rx.done && !state.gate_started);
    assert(state.watchers[0].active && state.watchers[0].ack_frame == 5);
    assert(state.watchers[0].port == 53792 && !state.watchers[1].active);
    assert(wnet_sync_frame_ready(&state.sync, 5));
    // Donkey Kong Country Returns: a long chain of reads is told from music
    // that is read now and then during play.
    {
        std::uint32_t loading = 0;
        for (unsigned update = 0; update < 6000; ++update) assert(!wnet_long_load(&loading, update % 60 < 12));
        loading = 0;
        for (unsigned update = 1; update < WNET_LOAD_STARTS; ++update) assert(!wnet_long_load(&loading, 1));
        for (unsigned update = 0; update < 600; ++update) assert(wnet_long_load(&loading, 1));
        // A pause between two reads doesn't end it; no reads for a second does.
        assert(!wnet_long_load(&loading, 0) && wnet_long_load(&loading, 1));
        for (unsigned update = 0; update < 60; ++update) assert(!wnet_long_load(&loading, 0));
        assert(loading == 0 && !wnet_long_load(&loading, 1));
    }
    // Only a read from before the first update is waited for at the start.
    state.di_slots[RT_WNET_DI_SLOTS - 1].state = WNET_DI_EARLY;
    assert(wnet_reads_out(state.di_slots, 6u) == 0);
    state.di_slots[RT_WNET_DI_SLOTS - 1].state = WNET_DI_COMMAND;
    assert(wnet_reads_out(state.di_slots, 6u) == 0);
    assert(wnet_reads_out(state.di_slots, 1u << WNET_DI_COMMAND) == 1);
    state.di_slots[RT_WNET_DI_SLOTS - 1].state = 0;
    state.gate_started = 1;
    state.di_slots[0].state = 1;
    state.di_slots[1].state = 2;
    assert(wnet_reads_out(state.di_slots, 6u) == 2 && wnet_reads_out(state.di_slots, 2u) == 1);
    assert(wnet_sync_record_local(&state.sync, 6, state.cur_slot.seats, 0));
    assert(wnet_disable_sync(&host, &state));
    assert(!host.flags && state.stopped && !state.gate_started);
    assert(state.di_slots[0].state == 1 && state.di_slots[1].state == 2);
    assert(!wnet_disable_sync(&host, &state));

    // The last frame can still carry STOP after local gating is disabled.
    uint8_t packet[WNET_MAX_PACKET_BYTES];
    const size_t bytes = wnet_encode_packet(&state.sync, packet, sizeof(packet), nullptr, 1);
    wnet_seat_map guest{};
    assert(wnet_seat_map_init(&guest, WNET_ROLE_GUEST, 3, 1, 2));
    wnet_sync receiver{};
    wnet_sync_init(&receiver, &guest, 6, 1, 0);
    wnet_rx_info received{};
    assert(wnet_decode_packet(&receiver, packet, bytes, &received));
    assert(received.stop_requested);
}

// Four testers' Wii Sports: one console's disc gave trouble before its first
// update, and one's receive was never answered. A console that leaves that
// early has no input of its own yet, and the others must still hear it.
void test_leaving_before_first_update() {
    std::unique_ptr<rt_wnet_state> states[4];
    for (unsigned console = 0; console < 4; ++console) {
        rt_wnet_context context{};
        context.role = console == 0 ? WNET_ROLE_HOST : WNET_ROLE_GUEST;
        context.total_players = 4;
        context.local_count = 1;
        context.local_start = console;
        context.delay = 16;
        states[console] = std::make_unique<rt_wnet_state>();
        assert(wnet_prepare_state(&context, states[console].get(), 60750000u));
    }
    const uint8_t guests[WNET_MAX_PEERS] = {2u, 4u, 8u};
    assert(wnet_sync_set_peers(&states[0]->sync, guests, 3));
    uint8_t packet[WNET_MAX_PACKET_BYTES];
    wnet_rx_info received{};
    for (unsigned guest = 1; guest < 4; ++guest) {
        std::size_t bytes = wnet_encode_packet_peer(&states[guest]->sync, 0, packet, sizeof(packet), nullptr, 1);
        received = {};
        assert(wnet_decode_packet_peer(&states[0]->sync, guest - 1, packet, bytes, &received));
        assert(received.stop_requested);
        // The host leaves in turn, which is how the other guests hear of it.
        bytes = wnet_encode_packet_peer(&states[0]->sync, guest - 1, packet, sizeof(packet), nullptr, 1);
        received = {};
        assert(wnet_decode_packet_peer(&states[guest]->sync, 0, packet, bytes, &received));
        assert(received.stop_requested);
    }
}

void test_clock_start() {
    using riftwii::wiinet_clock_start;
    const std::uint64_t seed = 1000000;
    // No report (an older build), or a clock ahead of the host's: unchanged.
    assert(wiinet_clock_start(seed, seed, seed + 50, 0, 10) == seed);
    assert(wiinet_clock_start(seed, seed, seed + 50, seed + 500, 10) == seed);
    // A clock 300 ticks behind when heard: the start moves back by that and the margin.
    assert(wiinet_clock_start(seed, seed, seed + 50, seed + 50 - 300, 10) == seed - 310);
    // The earliest of several answers wins, whatever order they come in.
    std::uint64_t start = seed;
    start = wiinet_clock_start(start, seed, seed + 50, seed + 50 - 300, 10);
    start = wiinet_clock_start(start, seed, seed + 60, seed + 60 - 100, 10);
    assert(start == seed - 310);
    // A clock further back than the host's whole value is ignored.
    assert(wiinet_clock_start(seed, seed, seed + 50, 1, seed) == seed);
}

void test_packet_peer_range() {
    // In a three-player session each player console owns one range and
    // must send every seat of the other console in a packet. A packet
    // with only one of the two remote seats used to pass the bounds and
    // overlap checks and mark the frame ready without the omitted seat.
    wnet_seat_map receiver_map{}, sender_map{};
    assert(wnet_seat_map_init(&receiver_map, WNET_ROLE_HOST, 3u, 1u, 0u));
    assert(wnet_seat_map_init(&sender_map, WNET_ROLE_GUEST, 3u, 1u, 1u));
    wnet_sync receiver{}, sender{};
    wnet_sync_init(&receiver, &receiver_map, 0u, 1u, 0u);
    wnet_sync_init(&sender, &sender_map, 0u, 1u, 0u);
    wnet_seat_input input[WNET_MAX_SEATS]{};
    input[0].dev_type = WNET_DEV_CORE;
    input[0].acc_y = -32;
    input[0].hold = 0x0100u;
    assert(wnet_sync_record_local(&sender, 0u, input, 0u));
    uint8_t packet[WNET_MAX_PACKET_BYTES];
    const size_t n = wnet_encode_packet(&sender, packet, sizeof(packet), nullptr, 0);
    assert(n > 16u && packet[13] == 1u && packet[14] == 1u);
    wnet_rx_info rx{};
    const wnet_sync before = receiver;
    assert(!wnet_decode_packet(&receiver, packet, n, &rx));
    assert(receiver.remote_recv_frame == before.remote_recv_frame);
    assert(std::memcmp(&receiver, &before, sizeof(receiver)) == 0);

    // A second seat makes the sender own the rest of the remote range.
    wnet_seat_map complete_map{};
    assert(wnet_seat_map_init(&complete_map, WNET_ROLE_GUEST, 3u, 2u, 1u));
    wnet_sync complete{};
    wnet_sync_init(&complete, &complete_map, 0u, 1u, 0u);
    wnet_seat_input both[WNET_MAX_SEATS]{};
    both[0].dev_type = WNET_DEV_CORE;
    both[0].acc_y = -32;
    both[0].hold = 0x0100u;
    both[1] = both[0];
    both[1].hold = 0x0200u;
    assert(wnet_sync_record_local(&complete, 0u, both, 0u));
    const size_t full = wnet_encode_packet(&complete, packet, sizeof(packet), nullptr, 0);
    assert(full > 16u && packet[13] == 1u && packet[14] == 2u);
    assert(wnet_decode_packet(&receiver, packet, full, &rx));
    const wnet_frame_slot* slot = wnet_sync_get_slot(&receiver, 0u);
    assert(slot != nullptr && slot->remote_ready && slot->seats[1].hold == 0x0100u);
}

struct StarConsole {
    wnet_seat_map map{};
    wnet_sync sync{};
    uint32_t start = 0;
    uint32_t count = 0;
    uint32_t cur_frame = 0;
    uint32_t committed = 0;
    std::vector<uint8_t> arrived;
};

wnet_seat_input star_input(uint32_t seat, uint32_t frame) {
    wnet_seat_input q{};
    const uint32_t kind = (seat + frame / 400u) % 3u;
    q.dev_type = kind == 0u ? WNET_DEV_CORE : (kind == 1u ? WNET_DEV_FREESTYLE : WNET_DEV_CLASSIC);
    q.wpad_err = 0;
    q.hold = static_cast<uint16_t>((frame * 37u + seat * 101u + 5u) & 0x1FFFu);
    q.pos_x = static_cast<int16_t>(static_cast<int32_t>((frame * 11u + seat * 53u) % 1023u) - 511);
    q.pos_y = static_cast<int16_t>(static_cast<int32_t>((frame * 17u + seat * 29u + 100u) % 1023u) - 511);
    q.dpd_valid = static_cast<int8_t>((frame + seat) % 3u);
    if (q.dpd_valid) q.tilt = static_cast<uint8_t>(frame * 17u + seat);
    q.acc_x = static_cast<int8_t>(static_cast<int32_t>((frame * 5u + seat * 19u) % 255u) - 127);
    q.acc_y = static_cast<int8_t>(static_cast<int32_t>((frame * 3u + seat * 7u + 50u) % 255u) - 127);
    q.acc_z = static_cast<int8_t>(static_cast<int32_t>((frame * 7u + seat * 13u) % 255u) - 127);
    if (q.dev_type == WNET_DEV_FREESTYLE) {
        q.stick_x = static_cast<int8_t>(static_cast<int32_t>((frame * 9u + seat * 31u) % 255u) - 127);
        q.stick_y = static_cast<int8_t>(static_cast<int32_t>((frame * 4u + seat * 11u + 80u) % 255u) - 127);
    } else if (q.dev_type == WNET_DEV_CLASSIC) {
        q.cl_hold = static_cast<uint16_t>((frame * 23u + seat * 41u + 3u) & 0x0FFFu);
        q.stick_x = static_cast<int8_t>(static_cast<int32_t>((frame * 6u + seat * 13u) % 255u) - 127);
        q.stick_y = static_cast<int8_t>(static_cast<int32_t>((frame * 8u + seat * 17u + 20u) % 255u) - 127);
        q.rstick_x = static_cast<int8_t>(static_cast<int32_t>((frame * 10u + seat * 23u + 40u) % 255u) - 127);
        q.rstick_y = static_cast<int8_t>(static_cast<int32_t>((frame * 12u + seat * 29u + 60u) % 255u) - 127);
        q.l_trig = static_cast<uint8_t>((frame * 5u + seat * 9u) & 0xFFu);
        q.r_trig = static_cast<uint8_t>((frame * 7u + seat * 3u + 11u) & 0xFFu);
    }
    if (seat == 0u) q.music = 0x00780000u | (((frame / 17u) & 0xFFu) << 8) | ((frame / 7u) & 0xFFu);
    return q;
}

wnet_seat_input star_rest() {
    wnet_seat_input q{};
    q.dev_type = WNET_DEV_CORE;
    q.wpad_err = 0;
    q.acc_y = -32;
    return q;
}

uint32_t star_reads(uint32_t console, uint32_t frame) {
    const uint32_t low = (frame * (console + 1u) + console * 17u) & WNET_READS_MASK;
    const uint32_t high = 0xFFu & ~(1u << ((console + frame / 37u) & 7u));
    return low | (high << 24);
}

void build_star_expected(uint32_t total, uint32_t delay, uint32_t frames,
                         std::vector<wnet_seat_input>& expected) {
    expected.assign(static_cast<size_t>(total) * frames, wnet_seat_input{});
    for (uint32_t seat = 0u; seat < total; ++seat) {
        for (uint32_t frame = 0u; frame < frames; ++frame) {
            wnet_seat_input& e = expected[static_cast<size_t>(seat) * frames + frame];
            if (frame < delay) {
                e = star_rest();
                continue;
            }
            e = star_input(seat, frame);
        }
    }
}

void run_star_room(std::vector<uint32_t> counts, const std::vector<uint32_t>& one_way,
                   bool low_bw, uint32_t frames) {
    const uint32_t consoles = static_cast<uint32_t>(counts.size());
    uint32_t total = 0u;
    for (uint32_t count : counts) total += count;
    assert(total == 4u && consoles >= 3u && consoles <= 4u);
    assert(one_way.size() == counts.size() && one_way[0] == 0u);

    riftwii::WiinetConfig cfg;
    cfg.role = WNET_ROLE_HOST;
    cfg.enabled = true;
    cfg.peer_count = static_cast<uint8_t>(consoles - 1u);
    cfg.slack = 4;
    std::vector<uint32_t> trips_ms;
    for (uint32_t guest = 1; guest < consoles; ++guest) trips_ms.push_back(one_way[guest] * 32u);
    const uint32_t delay = sampled_delay(cfg, trips_ms);
    assert(delay >= 1u && delay <= WNET_MAX_DELAY);
    assert(riftwii::wiinet_relays(cfg) == (consoles > 2u));

    std::vector<wnet_seat_input> expected;
    build_star_expected(total, delay, frames, expected);

    std::vector<StarConsole> c(consoles);
    uint32_t start = 0u;
    for (uint32_t index = 0u; index < consoles; ++index) {
        c[index].start = start;
        c[index].count = counts[index];
        start += counts[index];
        assert(wnet_seat_map_init(&c[index].map, index == 0u ? WNET_ROLE_HOST : WNET_ROLE_GUEST, total,
                                  counts[index], c[index].start));
        wnet_sync_init(&c[index].sync, &c[index].map, delay, 8u,
                       low_bw ? WNET_FLAG_LOW_BW : 0u);
        c[index].arrived.assign(static_cast<size_t>(total) * frames, 0u);
        for (uint32_t seat = 0u; seat < total; ++seat) {
            for (uint32_t frame = 0u; frame < delay && frame < frames; ++frame) {
                c[index].arrived[static_cast<size_t>(seat) * frames + frame] = 1u;
            }
        }
    }
    uint8_t masks[WNET_MAX_PEERS]{};
    for (uint32_t g = 1u; g < consoles; ++g) {
        masks[g - 1u] = static_cast<uint8_t>(((1u << counts[g]) - 1u) << c[g].start);
    }
    assert(wnet_sync_set_peers(&c[0].sync, masks, consoles - 1u));

    const uint32_t all_mask = (1u << total) - 1u;
    const auto local_mask = [&](uint32_t index) {
        return ((1u << c[index].count) - 1u) << c[index].start;
    };
    const auto record_local = [&](uint32_t index, uint32_t target) {
        wnet_seat_input in[WNET_MAX_SEATS]{};
        for (uint32_t i = 0u; i < c[index].count; ++i) {
            in[i] = star_input(c[index].start + i, target);
        }
        assert(wnet_sync_record_local(&c[index].sync, target, in, star_reads(index, target)));
    };
    for (uint32_t index = 0u; index < consoles; ++index) record_local(index, delay);

    struct Event {
        uint32_t at;
        uint32_t from;
        uint32_t to;
        std::vector<uint8_t> data;
    };
    std::vector<Event> pending;
    uint32_t sequence = 0u;
    const auto schedule = [&](uint32_t tick, uint32_t from, uint32_t to, uint8_t* buf, size_t bytes) {
        if (bytes == 0u) return;
        ++sequence;
        if ((sequence % 17u) == 5u) return;  // loss
        uint32_t latency = one_way[from == 0u ? to : from];
        if ((sequence % 23u) == 0u) latency += 3u;       // reorder behind newer packets
        else if ((sequence % 7u) == 0u) latency += 1u;   // a hiccup
        Event event;
        event.at = tick + latency;
        event.from = from;
        event.to = to;
        event.data.assign(buf, buf + bytes);
        pending.push_back(std::move(event));
    };

    uint8_t buf[WNET_MAX_PACKET_BYTES];
    wnet_rx_info info{};
    const uint32_t max_ticks = frames + delay + 2000u;
    for (uint32_t tick = 0u; tick < max_ticks; ++tick) {
        bool all_done = true;
        for (uint32_t index = 0u; index < consoles; ++index) {
            if (c[index].committed < frames) all_done = false;
        }
        if (all_done) break;

        for (uint32_t index = 0u; index < consoles; ++index) {
            if (index == 0u) {
                for (uint32_t g = 1u; g < consoles; ++g) {
                    const size_t n = wnet_encode_packet_peer(&c[0].sync, g - 1u, buf, sizeof(buf), nullptr, 0);
                    schedule(tick, 0u, g, buf, n);
                }
            } else {
                const size_t n = wnet_encode_packet(&c[index].sync, buf, sizeof(buf), nullptr, 0);
                schedule(tick, index, 0u, buf, n);
            }
        }

        for (size_t pos = 0u; pos < pending.size();) {
            if (pending[pos].at > tick) {
                ++pos;
                continue;
            }
            Event event = std::move(pending[pos]);
            pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(pos));
            if (event.to == 0u) {
                assert(wnet_decode_packet_peer(&c[0].sync, event.from - 1u, event.data.data(),
                                               event.data.size(), &info));
            } else {
                assert(wnet_decode_packet(&c[event.to].sync, event.data.data(), event.data.size(), &info));
            }
            const uint32_t base = wnet_be32(event.data.data() + 8u);
            const uint32_t count = event.data[15];
            const uint32_t mask = event.to == 0u ? masks[event.from - 1u] : (all_mask & ~local_mask(event.to));
            if (count > 0u) {
                for (uint32_t frame = base; frame < base + count && frame < frames; ++frame) {
                    for (uint32_t seat = 0u; seat < total; ++seat) {
                        if ((mask & (1u << seat)) != 0u) {
                            c[event.to].arrived[static_cast<size_t>(seat) * frames + frame] = 1u;
                        }
                    }
                }
            }
        }

        for (uint32_t index = 0u; index < consoles; ++index) {
            if (c[index].committed >= frames) continue;
            const uint32_t frame = c[index].cur_frame;
            assert(frame == c[index].committed);
            if (!wnet_sync_frame_ready(&c[index].sync, frame)) continue;
            const uint32_t mask = local_mask(index);
            if (frame >= delay) {
                for (uint32_t seat = 0u; seat < total; ++seat) {
                    if ((mask & (1u << seat)) == 0u) {
                        assert(c[index].arrived[static_cast<size_t>(seat) * frames + frame] != 0u);
                    }
                }
            }
            const wnet_frame_slot* slot = wnet_sync_get_slot(&c[index].sync, frame);
            assert(slot != nullptr && slot->local_ready != 0u && slot->remote_ready != 0u);
            for (uint32_t seat = 0u; seat < total; ++seat) {
                assert(std::memcmp(&slot->seats[seat],
                                   &expected[static_cast<size_t>(seat) * frames + frame],
                                   sizeof(wnet_seat_input)) == 0);
            }
            if (frame < delay) {
                assert(slot->local_reads == 0u && slot->remote_reads == 0u);
            } else {
                uint32_t agreed = star_reads(0u, frame);
                for (uint32_t other = 1u; other < consoles; ++other) {
                    agreed = wnet_agreed_reads(agreed, star_reads(other, frame));
                }
                assert(wnet_agreed_reads(slot->local_reads, slot->remote_reads) == agreed);
            }
            ++c[index].cur_frame;
            ++c[index].committed;
            if (c[index].cur_frame < frames) record_local(index, c[index].cur_frame + delay);
        }
    }
    for (uint32_t index = 0u; index < consoles; ++index) {
        assert(c[index].committed == frames);
    }
}

void test_star_three_and_four_consoles() {
    // 3 consoles, mixed seats 1+1+2, loss, reordering, one slow guest, RLE.
    run_star_room({1u, 1u, 2u}, {0u, 1u, 4u}, true, 3000u);
    // 4 consoles, one seat each, loss, reordering, one slow guest.
    run_star_room({1u, 1u, 1u, 1u}, {0u, 1u, 2u, 5u}, false, 3000u);
    // The host's own two seats with remote seats on both sides.
    run_star_room({2u, 1u, 1u}, {0u, 2u, 3u}, true, 2200u);
}

void test_interrupt_context() {
    constexpr uint32_t kThread = 0x805d4ed8u;
    constexpr uint32_t kHandlerContext = 0x806f7650u;
    // Thread code, interrupts on or (Mario Party 8's main loop) off.
    assert(!wnet_interrupt_context(kThread, kThread, 0xB032u));
    assert(!wnet_interrupt_context(kThread, kThread, 0x3032u));
    // An interrupt's callback, in the context the SDK made for it.
    assert(wnet_interrupt_context(kThread, kHandlerContext, 0x3032u));
    // The dispatcher before that context exists: RI clear (Mario Strikers
    // Charged's crash record showed MSR 0x1030 there).
    assert(wnet_interrupt_context(kThread, kThread, 0x1030u));
    // No thread running yet.
    assert(wnet_interrupt_context(0u, 0u, 0xB032u));

    // Held disc reads go back from thread code (interrupts on or off) and
    // from an interrupt's callback in its own context, never from the alarm
    // interrupt's clock read before that context exists (Kirby's Return to
    // Dream Land's crash record: MSR 0x1030 at the fault).
    assert(wnet_clock_may_hand_over(0xB032u));
    assert(wnet_clock_may_hand_over(0x3032u));
    assert(!wnet_clock_may_hand_over(0x1030u));
}

void test_peer_endpoints() {
    constexpr uint32_t kPeerIp = 0x0A000002u;
    constexpr uint32_t kOtherIp = 0x0A000003u;
    assert(wnet_peer_endpoint_matches(kPeerIp, 53801u, kPeerIp, 53801u));
    // IOS can report no source port (0): the address still names the peer.
    assert(wnet_peer_endpoint_matches(kPeerIp, 53801u, kPeerIp, 0u));
    assert(!wnet_peer_endpoint_matches(kPeerIp, 53801u, kPeerIp, 53802u));
    assert(!wnet_peer_endpoint_matches(kPeerIp, 53801u, kOtherIp, 53801u));
    assert(!wnet_peer_endpoint_matches(kPeerIp, 53801u, kOtherIp, 0u));

}

// A Remote that connects at update 1003 and whose speaker the game asks for
// from an audio interrupt: at 1004 on one console, at 1006 on the other. Both
// hear the answer at 1019, and to the next request at 1035.
void test_speaker_answers() {
    const auto answered = [](uint32_t asked, uint32_t connected) {
        uint32_t frame = asked + 1u;
        while (!wnet_speaker_due(frame, static_cast<uint8_t>(connected))) ++frame;
        return frame;
    };
    for (uint32_t late = 0u; late < 15u; ++late) {
        assert(answered(1003u + late, 1003u) == 1019u);
        assert(answered(1019u + late, 1003u) == 1035u);
        // The count goes on past the remembered low byte and the counter's end.
        assert(answered(256u * 500u + 250u + late, 250u) == 256u * 500u + 266u);
        assert(answered(0xFFFFFFF8u + late, 0xF8u) == 8u);
    }
}

}  // namespace

int main() {
    test_update_history();
    test_background_pages();
    test_check_after_stop();
    test_failed_read();
    test_extra_read();
    wnet_stats stats{};
    for (unsigned ticks : {1u, 25u, 26u, 101u, 100u}) wnet_note_wait(&stats, ticks, 100u);
    assert(stats.waited == 5 && stats.quarter == 3 && stats.whole == 1 && stats.longest_ticks == 101);
    test_clock_start();
    test_controller_sweep();
    test_agreed_reads();
    test_async_answer();
    test_clock_alarm_read();
    test_clock_graphics_reset();
    test_find_graphics_reset();
    test_clock_ipc_log();
    test_find_ipc_log();
    test_find_ipc_send();
    test_find_acc_gravity_unit();
    test_find_force_load_loop();
    test_find_controller_start_wait();
    test_find_draw_wait();
    test_find_hung_chip_check();
    test_find_sequence_position();
    test_find_operator_new();
    test_find_tune_gone();
    test_find_read_status();
    test_find_movie_player();
    test_at_rest();
    test_clock_spin_and_frame_time();
    test_setup_config();
    test_quantization();
    test_kpad_tilt();
    test_kpad_roundtrip_symmetry();
    test_kpad_2006_layout();
    test_seat_map();
    test_lockstep_exchange_and_loss();
    test_extension_change();
    test_pointer_tilt();
    test_early_inputs();
    test_checkpoint_order();
    test_sampled_delay();
    test_delay_vote();
    test_unified_samples();
    test_raw_wpad();
    test_busy_remote();
    test_sleeps_for_read();
    test_draw_queue_finder();
    test_motion_readings();
    for (const uint32_t status_bytes : {132u, 176u, 192u}) test_nunchuk_motion(status_bytes, false);
    for (const uint32_t status_bytes : {176u, 192u, 240u}) test_nunchuk_motion(status_bytes, true);
    test_sticks_behind_motion_plus();
    test_updates_in_a_packet();
    test_full_packets();
    test_guest_during_host_wait();
    test_late_packet();
    test_finder_patterns();
    test_async_end_finder();
    test_file_open_end();
    test_scene_poll();
    test_load_done_finder();
    test_music_beat_finder();
    test_music_position_finder();
    test_music_history();
    test_nickname_item();
    test_music_reads();
    test_stream_headers();
    test_stream_spans();
    test_seat_info();
    test_rand_state_seed();
    test_interrupt_restore();
    test_leaving_before_first_update();
    test_interrupt_context();
    test_peer_endpoints();
    test_speaker_answers();
    test_packet_peer_range();
    test_star_three_and_four_consoles();
    test_stop_session();
    test_probe_before_kpad();
    std::printf("wiinetplay_tests: all checks passed\n");
    return 0;
}

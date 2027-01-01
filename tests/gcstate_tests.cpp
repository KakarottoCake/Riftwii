// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// GameCube save states (runtime/gc/gc_state.h, gc_pack.h): the packing, the
// buttons, the file's pieces and what a state is checked for. What runs in
// a game (gc_state_game.h) is tested in an emulator.
#include "gc_list.h"
#include "gc_state.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <random>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

using Words = std::vector<std::uint32_t>;
constexpr std::uint32_t kGuard = 0xA5A5A5A5u;

Words pack(const Words& in, std::uint32_t room) {
    std::vector<std::uint16_t> table(GC_PACK_TABLE_ENTRIES);
    Words out(room + 1, kGuard);
    const std::uint32_t words = gc_pack_words(in.data(), in.size(), out.data(), room, table.data());
    EXPECT_EQ(out[room], kGuard);  // never past its room
    out.resize(words);
    return out;
}

// Packs and unpacks; the packed size, 0 when it did not fit.
std::uint32_t there_and_back(const Words& in) {
    const Words packed = pack(in, in.size());
    if (packed.empty()) return 0;
    Words back(in.size() + 1, kGuard);
    EXPECT_TRUE(gc_unpack_words(packed.data(), packed.size(), back.data(), in.size()));
    EXPECT_EQ(back[in.size()], kGuard);
    back.pop_back();
    EXPECT_TRUE(back == in);
    return packed.size();
}

void test_pack_sizes() {
    // An empty block of memory almost vanishes: a step for every 1,023 words.
    const std::uint32_t zeros = there_and_back(Words(GC_PACK_BLOCK_WORDS, 0));
    EXPECT_TRUE(zeros > 0 && zeros < 40);
    // Repeats of a row, such as a list of like structures.
    Words rows(GC_PACK_BLOCK_WORDS);
    for (std::uint32_t i = 0; i < rows.size(); ++i) rows[i] = i % 24 == 0 ? i : (i % 24) * 0x01010101u;
    const std::uint32_t packed = there_and_back(rows);
    EXPECT_TRUE(packed > 0 && packed < rows.size() / 4);
    // Noise does not fit in its own size: stored as it is by the caller.
    std::mt19937 random(1);
    Words noise(GC_PACK_BLOCK_WORDS);
    for (std::uint32_t& word : noise) word = random();
    EXPECT_EQ(there_and_back(noise), 0u);
}

void test_pack_shapes() {
    std::mt19937 random(2);
    for (std::uint32_t words : {1u, 2u, 3u, 254u, 255u, 256u, 257u, 511u, 1023u, 1024u, 1025u, 16383u, 16384u}) {
        there_and_back(Words(words, 0));
        there_and_back(Words(words, 0xFFFFFFFFu));
        for (int round = 0; round < 40; ++round) {
            // Runs of new, repeated and copied words in every mix, with
            // values that crowd into few table slots.
            Words in;
            const std::uint32_t values = 1u + random() % 9u;
            while (in.size() < words) {
                const std::uint32_t run = 1u + random() % (random() % 3 == 0 ? 1400u : 12u);
                const std::uint32_t kind = random() % 3;
                const bool nothing_to_copy = in.empty();
                const std::uint32_t from = nothing_to_copy ? 0 : random() % in.size();
                const std::uint32_t value = random() % values;
                for (std::uint32_t i = 0; i < run && in.size() < words; ++i)
                    in.push_back(kind == 0 ? random() : kind == 1 || nothing_to_copy ? value : in[from + i]);
            }
            there_and_back(in);
            // A room too small is noticed, whatever its size.
            const Words whole = pack(in, words * 2 + 8);
            EXPECT_TRUE(!whole.empty());
            // What only fits a bigger room (there_and_back skips it) still
            // has to come back as it was.
            Words back(words);
            EXPECT_TRUE(gc_unpack_words(whole.data(), whole.size(), back.data(), words));
            EXPECT_TRUE(back == in);
            for (std::uint32_t less : {1u, 2u, 100u})
                if (whole.size() > less) EXPECT_TRUE(pack(in, whole.size() - less).empty());
        }
    }
}

void test_unpack_damaged() {
    Words out(65, kGuard);
    const auto refused = [&](const Words& in) { return gc_unpack_words(in.data(), in.size(), out.data(), 64) == 0; };
    EXPECT_TRUE(refused({}));                                       // nothing for 64 words
    EXPECT_TRUE(refused({gc_pack_step(4, 0, 0), 1, 2, 3}));         // literals past the input
    EXPECT_TRUE(refused({gc_pack_step(0, 64, 1)}));                 // a copy from before the start
    EXPECT_TRUE(refused({gc_pack_step(1, 63, 0), 7}));              // a copy of itself
    EXPECT_TRUE(refused({gc_pack_step(1, 63, 2), 7}));
    EXPECT_TRUE(refused({gc_pack_step(1, 64, 1), 7}));              // one word too many
    EXPECT_TRUE(refused({gc_pack_step(1, 62, 1), 7}));              // one too few
    EXPECT_TRUE(!refused({gc_pack_step(1, 63, 1), 7}));
    // Any change to a packed block either is refused or stays inside the
    // output; the block's sum is what tells the rest.
    std::mt19937 random(3);
    Words in(4096);
    for (std::uint32_t i = 0; i < in.size(); ++i) in[i] = (i / 7) * (i % 3);
    const Words packed = pack(in, in.size());
    Words back(in.size() + 1);
    for (int round = 0; round < 20000; ++round) {
        Words damaged = packed;
        damaged[random() % damaged.size()] ^= 1u << (random() % 32);
        back[in.size()] = kGuard;
        (void)gc_unpack_words(damaged.data(), damaged.size(), back.data(), in.size());
        EXPECT_EQ(back[in.size()], kGuard);
        EXPECT_TRUE(gc_pack_sum(GC_PACK_SUM_START, damaged.data(), damaged.size()) !=
                    gc_pack_sum(GC_PACK_SUM_START, packed.data(), packed.size()));
    }
}

// A damaged header of a block shows in its sum like damaged data does, so a
// load refuses the file before it replaces anything.
void test_block_sum() {
    Words words(sizeof(gc_state_block) / 4 + 8, 0x1234u);
    auto* const block = reinterpret_cast<gc_state_block*>(words.data());
    block->number = 7;
    block->bytes = GC_STATE_BLOCK_BYTES;
    block->stored = 8 * 4;
    const std::uint32_t whole = gc_state_block_sum(block);
    block->bytes = GC_STATE_BLOCK_BYTES - 4;
    EXPECT_TRUE(gc_state_block_sum(block) != whole);
    block->bytes = GC_STATE_BLOCK_BYTES;
    block->number = 8;
    EXPECT_TRUE(gc_state_block_sum(block) != whole);
    block->number = 7;
    block->stored = 7 * 4;
    EXPECT_TRUE(gc_state_block_sum(block) != whole);
    block->stored = 8 * 4;
    EXPECT_EQ(gc_state_block_sum(block), whole);
    words.back() ^= 1u;
    EXPECT_TRUE(gc_state_block_sum(block) != whole);
}

struct Pads {
    std::uint8_t status[GC_STATE_PORTS * GC_STATE_PAD_BYTES] = {};

    Pads() {
        for (std::uint32_t port = 1; port < GC_STATE_PORTS; ++port) at(port)[10] = 0xFF;  // only port 1 is in
    }
    std::uint8_t* at(std::uint32_t port) { return status + port * GC_STATE_PAD_BYTES; }
    void press(std::uint32_t port, std::uint32_t buttons) {
        at(port)[0] = static_cast<std::uint8_t>(buttons >> 8);
        at(port)[1] = static_cast<std::uint8_t>(buttons);
        at(port)[6] = at(port)[7] = 200;
    }
};

void test_buttons() {
    Pads pads;
    EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_NOTHING);
    pads.press(0, 0x0074);
    EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_SAVE);
    pads.press(0, 0x0078);
    EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_LOAD);
    // Another button with it does not matter, but Start is the way back's.
    pads.press(0, 0x0178);
    EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_LOAD);
    for (std::uint32_t buttons : {0x1078u, 0x1070u, 0x0070u, 0x0068u, 0x0058u, 0x0038u, 0x007Cu, 0x0008u}) {
        pads.press(0, buttons);
        EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_NOTHING);
    }
    // The C-stick, as a Wii Remote with a Nunchuk gives it: far enough, and
    // not against the +Control Pad.
    const struct { int cstick; std::uint32_t buttons; std::uint32_t action; } sticks[] = {
        {-128, 0x0070, GC_STATE_SAVE},   {-48, 0x0070, GC_STATE_SAVE},   {-47, 0x0070, GC_STATE_NOTHING},
        {127, 0x0070, GC_STATE_LOAD},    {48, 0x0070, GC_STATE_LOAD},    {47, 0x0070, GC_STATE_NOTHING},
        {-100, 0x0074, GC_STATE_SAVE},   {-100, 0x0078, GC_STATE_NOTHING}, {-100, 0x0060, GC_STATE_NOTHING},
        {100, 0x1070, GC_STATE_NOTHING}};
    for (const auto& stick : sticks) {
        pads.press(0, stick.buttons);
        pads.at(0)[5] = static_cast<std::uint8_t>(stick.cstick);
        EXPECT_EQ(gc_state_buttons(pads.status), stick.action);
    }
    pads.at(0)[5] = 0;
    // Any port with a controller, and none without.
    pads.press(0, 0);
    pads.press(2, 0x0074);
    EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_NOTHING);
    pads.at(2)[10] = 0;
    EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_SAVE);
}

void test_hidden_buttons() {
    Pads pads;
    pads.press(0, 0x0170);
    pads.at(0)[5] = 0x90;  // the C-stick down
    pads.at(1)[10] = 0;
    pads.press(1, 0x0024);  // not the combo: another player's R and Down
    std::uint32_t hidden[GC_STATE_PORTS] = {};
    gc_state_hide_buttons(pads.status, hidden);
    EXPECT_EQ(static_cast<int>(pads.at(0)[0]), 1);  // A stays
    EXPECT_EQ(static_cast<int>(pads.at(0)[1]), 0);
    EXPECT_EQ(static_cast<int>(pads.at(0)[5]), 0);
    EXPECT_EQ(static_cast<int>(pads.at(0)[6]), 0);
    EXPECT_EQ(static_cast<int>(pads.at(0)[7]), 0);
    EXPECT_EQ(static_cast<int>(pads.at(1)[1]), 0x24);
    EXPECT_EQ(static_cast<int>(pads.at(1)[6]), 200);
}

// What the game sees of a combo pressed and let go one button at a time.
void test_hidden_until_let_go() {
    Pads pads;
    std::uint32_t hidden[GC_STATE_PORTS] = {};
    const auto seen = [&](std::uint32_t buttons) {
        pads.press(0, buttons);
        gc_state_hide_buttons(pads.status, hidden);
        return static_cast<std::uint32_t>(pads.at(0)[0]) << 8 | pads.at(0)[1];
    };
    EXPECT_EQ(seen(0x0040), 0x0040u);  // L
    EXPECT_EQ(seen(0x0060), 0x0060u);  // and R: a game's own business
    EXPECT_EQ(seen(0x0070), 0u);       // and Z, before any direction
    pads.press(0, 0x0070);
    pads.at(0)[5] = 20;  // the C-stick a little off its middle: no camera nudge
    gc_state_hide_buttons(pads.status, hidden);
    EXPECT_EQ(static_cast<int>(pads.at(0)[5]), 0);
    EXPECT_EQ(seen(0x0074), 0u);
    EXPECT_EQ(seen(0x0014), 0u);       // L and R let go first: Z is no new press
    EXPECT_EQ(seen(0x0010), 0u);
    EXPECT_EQ(seen(0x0000), 0u);
    EXPECT_EQ(seen(0x0010), 0x0010u);  // now it is
    EXPECT_EQ(seen(0x1070), 0x1070u);  // with Start: the way out of the game
    EXPECT_EQ(seen(0x0000), 0u);
    // A port that has no controller for a moment does not forget.
    EXPECT_EQ(seen(0x0070), 0u);
    pads.press(0, 0);
    pads.at(0)[10] = 0xFF;
    gc_state_hide_buttons(pads.status, hidden);
    pads.at(0)[10] = 0;
    EXPECT_EQ(seen(0x0010), 0u);
}

void test_look() {
    gc_state st{};
    const std::uint32_t hold = 100;
    // Held from the very first read (a game started with the buttons down):
    // it has to be let go once.
    EXPECT_EQ(gc_state_look(&st, GC_STATE_SAVE, 10, hold), GC_STATE_NOTHING);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_SAVE, 500, hold), GC_STATE_NOTHING);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_NOTHING, 501, hold), GC_STATE_NOTHING);
    // Held long enough, once.
    EXPECT_EQ(gc_state_look(&st, GC_STATE_SAVE, 600, hold), GC_STATE_NOTHING);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_SAVE, 699, hold), GC_STATE_NOTHING);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_SAVE, 700, hold), GC_STATE_SAVE);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_SAVE, 900, hold), GC_STATE_NOTHING);
    // Rolling the thumb from Down to Up is no second action.
    EXPECT_EQ(gc_state_look(&st, GC_STATE_LOAD, 1000, hold), GC_STATE_NOTHING);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_LOAD, 1200, hold), GC_STATE_NOTHING);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_NOTHING, 1201, hold), GC_STATE_NOTHING);
    // The time base's low word wraps.
    EXPECT_EQ(gc_state_look(&st, GC_STATE_LOAD, 0xFFFFFFF0u, hold), GC_STATE_NOTHING);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_LOAD, 0x00000010u, hold), GC_STATE_NOTHING);
    EXPECT_EQ(gc_state_look(&st, GC_STATE_LOAD, 0x00000054u, hold), GC_STATE_LOAD);
}

void test_pieces() {
    const gc_state_piece pieces[] = {{1000, 8}, {5000, 1}, {200, 100}};
    const auto at = [&](std::uint32_t sector, std::uint32_t want, std::uint32_t& got) {
        got = want;
        return gc_state_sector(pieces, 3, sector, &got);
    };
    std::uint32_t got = 0;
    EXPECT_EQ(at(0, 128, got), 1000u);
    EXPECT_EQ(got, 8u);
    EXPECT_EQ(at(7, 128, got), 1007u);
    EXPECT_EQ(got, 1u);
    EXPECT_EQ(at(8, 128, got), 5000u);
    EXPECT_EQ(got, 1u);
    EXPECT_EQ(at(9, 5, got), 200u);
    EXPECT_EQ(got, 5u);
    EXPECT_EQ(at(108, 5, got), 299u);
    EXPECT_EQ(got, 1u);
    EXPECT_EQ(at(109, 5, got), 0u);  // past the file
    EXPECT_EQ(got, 0u);
}

void test_check() {
    gc_state st{};
    st.start[0] = 11;
    st.start[1] = 22;
    st.file_sectors = 100;
    gc_state_header good{};
    good.magic = GC_STATE_MAGIC;
    good.version = GC_STATE_VERSION;
    good.finished = 1;
    good.start[0] = 11;
    good.start[1] = 22;
    good.program = 3;
    good.data_bytes = (100 - GC_STATE_DATA_SECTOR) * GC_STATE_SECTOR;
    const auto check = [&](gc_state_header header) {
        header.sum = gc_state_header_sum(&header);
        return gc_state_check(&header, &st, 3);
    };
    EXPECT_EQ(check(good), GC_STATE_OK);
    gc_state_header other = good;
    other.finished = 0;  // the console was switched off while it saved
    EXPECT_EQ(check(other), GC_STATE_NO_STATE);
    EXPECT_EQ(check(gc_state_header{}), GC_STATE_NO_STATE);  // a new file
    other = good;
    other.version++;
    EXPECT_EQ(check(other), GC_STATE_OTHER_START);
    other = good;
    other.start[1]++;
    EXPECT_EQ(check(other), GC_STATE_OTHER_START);
    other = good;
    other.program = 0;
    EXPECT_EQ(check(other), GC_STATE_OTHER_PROGRAM);
    other = good;
    other.data_bytes++;
    EXPECT_EQ(check(other), GC_STATE_DAMAGED);
    other = good;
    other.sum = gc_state_header_sum(&other);
    other.card_bytes++;
    EXPECT_EQ(gc_state_check(&other, &st, 3), GC_STATE_NO_STATE);  // a sum that is not its own
}

void test_card() {
    Words card(GC_STATE_BLOCK_BYTES / 4, 0xFFFFFFFFu);
    gc_state_header header{};
    header.card_bytes = card.size() * 4;
    gc_state_card_sum(card.data(), card.size(), header.card_sum);
    std::uint32_t now[2];
    gc_state_card_sum(card.data(), card.size(), now);
    EXPECT_TRUE(!gc_state_card_changed(&header, now, header.card_bytes));
    EXPECT_TRUE(gc_state_card_changed(&header, now, header.card_bytes * 2));  // another card's size
    EXPECT_TRUE(gc_state_card_changed(&header, now, 0));                      // no card now
    card[100] = 0;  // a save
    gc_state_card_sum(card.data(), card.size(), now);
    EXPECT_TRUE(gc_state_card_changed(&header, now, header.card_bytes));
    std::swap(card[100], card[101]);  // the same words in another order
    std::uint32_t swapped[2];
    gc_state_card_sum(card.data(), card.size(), swapped);
    EXPECT_TRUE(swapped[0] != now[0] || swapped[1] != now[1]);
}

// The file holds a state in which nothing could be packed.
void test_file_room() {
    const std::uint64_t blocks = (GC_STATE_MEM1_BYTES + GC_STATE_ARAM_BYTES) / GC_STATE_BLOCK_BYTES;
    const std::uint64_t others = 3 * ((GC_STATE_STORED_MAX + 31u) & ~31u);  // the kept part, the music ring, the locked cache
    const std::uint64_t data = blocks * ((GC_STATE_STORED_MAX + 31u) & ~31u) + others;
    EXPECT_TRUE(GC_STATE_DATA_SECTOR * GC_STATE_SECTOR + data + GC_STATE_CHUNK_BYTES <= GC_STATE_FILE_BYTES);
    EXPECT_EQ(GC_STATE_FILE_BYTES % GC_STATE_SECTOR, 0u);
    // ... and the larger one, the most of the Wii's extra memory with it.
    const std::uint64_t extra = GC_STATE_EXTRA_MAX / GC_STATE_BLOCK_BYTES * ((GC_STATE_STORED_MAX + 31u) & ~31u);
    EXPECT_TRUE(GC_STATE_DATA_SECTOR * GC_STATE_SECTOR + data + extra + GC_STATE_CHUNK_BYTES <=
                GC_STATE_FILE_BYTES_EXTRA);
    EXPECT_EQ(GC_STATE_FILE_BYTES_EXTRA % GC_STATE_SECTOR, 0u);
    EXPECT_EQ(GC_STATE_EXTRA_END - GC_STATE_EXTRA_MAX, 0x91200000u);  // behind the smallest memory card
    EXPECT_TRUE(sizeof(gc_state_header) <= GC_STATE_SECTOR && GC_STATE_STILL_SECTOR < GC_STATE_DATA_SECTOR);
}

// ---- The log ----------------------------------------------------------

void test_log_entries() {
    gc_state_log log{};
    EXPECT_TRUE(gc_state_log_last(&log) == nullptr);
    log.beats = 7;
    log.left = 1;
    for (std::uint32_t number = 1; number <= GC_STATE_LOG_ENTRIES + 2; ++number) {
        gc_state_log_entry* const entry = gc_state_log_add(&log, GC_STATE_LOAD, GC_STATE_UNDER_WAY);
        EXPECT_TRUE(entry == gc_state_log_last(&log));
        EXPECT_TRUE(entry == &log.entries[(number - 1) % GC_STATE_LOG_ENTRIES]);
        EXPECT_EQ(entry->went_on, 0u);  // an older entry's place starts over
        entry->went_on = number;
    }
    EXPECT_EQ(log.magic, GC_STATE_LOG_MAGIC);
    EXPECT_EQ(log.left, 0u);
    EXPECT_EQ(log.entries[2].went_on, 3u);
    EXPECT_EQ(log.entries[1].what >> 24, static_cast<std::uint32_t>(GC_STATE_LOAD));
    EXPECT_EQ(log.entries[1].what >> 16 & 0xFF, static_cast<std::uint32_t>(GC_STATE_UNDER_WAY));
    EXPECT_EQ(log.entries[1].at, 7u);
    EXPECT_EQ(gc_state_log_what(1, 2, 3, 1), 0x01020301u);
}

void test_log_beats() {
    gc_state_log log{};
    gc_state_watch watch{};
    std::uint32_t reads = 1000;
    std::uint32_t drawing = 5;
    const auto beat = [&] {
        watch.due = 0;
        gc_state_log_beat(&log, &watch, reads, drawing);
        return watch.due;
    };
    // Without a save or load nothing is written, however long.
    for (int i = 0; i < 300; ++i) EXPECT_EQ(beat(), 0u);
    EXPECT_EQ(log.beats, 300u);
    gc_state_log_entry* const entry = gc_state_log_add(&log, GC_STATE_LOAD, GC_STATE_OK);
    EXPECT_EQ(entry->at, 300u);
    std::vector<std::uint32_t> written;
    for (std::uint32_t i = 1; i <= 250; ++i) {
        reads += 30;
        drawing += 32;
        if (beat() != 0) written.push_back(i);
        EXPECT_EQ(watch.due & GC_STATE_DUE_STILL, 0u);
    }
    EXPECT_TRUE((written == std::vector<std::uint32_t>{1, 2, 4, 10, 20, 60, 120, 240}));
    EXPECT_EQ(entry->went_on, 250u);
    EXPECT_EQ(entry->pad_reads, 250u * 30);
    EXPECT_EQ(entry->pads_still_most, 0u);
    // A load sets the count of reads back: the game reads all the same.
    reads = 10;
    drawing += 32;
    beat();
    EXPECT_EQ(entry->pads_still, 0u);
    EXPECT_EQ(entry->pad_reads, 250u * 30);
    // The game hangs while the chip draws on, then goes on.
    for (std::uint32_t i = 1; i <= 70; ++i) {
        drawing += 32;
        const std::uint32_t due = beat();
        EXPECT_EQ((due & GC_STATE_DUE_STILL) != 0, i == GC_STATE_STILL_FIRST || i == GC_STATE_STILL_AGAIN);
    }
    EXPECT_EQ(entry->pads_still, 70u);
    EXPECT_EQ(entry->drawing_still_most, 0u);
    reads++;
    beat();
    EXPECT_EQ(entry->pads_still, 0u);
    EXPECT_EQ(entry->pads_still_most, 70u);
    EXPECT_EQ(entry->drawing_still, 1u);
    // The chip alone.
    for (std::uint32_t i = 2; i <= GC_STATE_STILL_FIRST; ++i) {
        reads++;
        EXPECT_EQ((beat() & GC_STATE_DUE_STILL) != 0, i == GC_STATE_STILL_FIRST);
    }
    // Left, and IOS said no.
    log.left = 1;
    reads++;
    drawing++;
    EXPECT_EQ(beat() & GC_STATE_DUE_LOG, GC_STATE_DUE_LOG);
    EXPECT_EQ(log.left, 0u);
}

// ---- The graphics chip's list -----------------------------------------

using Bytes = std::vector<std::uint8_t>;

void put_number(Bytes& out, std::uint32_t value, int bytes) {
    while (bytes-- != 0) out.push_back(static_cast<std::uint8_t>(value >> (8 * bytes)));
}

void put_cp(Bytes& out, std::uint32_t reg, std::uint32_t word) {
    out.push_back(GC_LIST_CP);
    put_number(out, reg, 1);
    put_number(out, word, 4);
}

void put_finish(Bytes& out) {
    out.push_back(GC_LIST_BP);
    put_number(out, 0x45000002u, 4);
}

// Format 1: a position of three floats and a colour of four bytes in the
// list, a normal by a number of two bytes, and one texture place of two
// half-words. 12 + 4 + 2 + 4 bytes.
constexpr std::uint32_t kVertexBytes = 22;
constexpr std::uint32_t kParts = 1u << 9 | 3u << 11 | 1u << 13;
constexpr std::uint32_t kTextures = 1u;
constexpr std::uint32_t kSizes = 1u | 4u << 1 | 5u << 14 | 1u << 21 | 3u << 22;

void put_shape(Bytes& out) {
    put_cp(out, 0x50, kParts);
    put_cp(out, 0x60, kTextures);
    put_cp(out, 0x71, kSizes);
}

// A command that draws, sets something or does nothing.
void put_command(Bytes& out, std::mt19937& random) {
    const auto bytes = [&](std::uint32_t count) {
        for (std::uint32_t i = 0; i < count; ++i) out.push_back(static_cast<std::uint8_t>(random() % 0x60u));
    };
    switch (random() % 7) {
        case 0: out.push_back(GC_LIST_NOTHING); break;
        case 1: out.push_back(GC_LIST_VERTEX_CACHE); break;
        case 2: out.push_back(GC_LIST_BP); bytes(4); out[out.size() - 4] = 0x28; break;
        case 3: put_cp(out, 0x30, random()); break;
        case 4: {
            const std::uint32_t words = 1u + random() % 16u;
            out.push_back(GC_LIST_XF);
            put_number(out, words - 1u, 2);
            put_number(out, random() & 0xFFFFu, 2);
            bytes(4 * words);
            break;
        }
        case 5: out.push_back(static_cast<std::uint8_t>(0x20u + 8u * (random() % 4u))); bytes(4); break;
        default: {
            const std::uint32_t vertices = random() % 40u;
            out.push_back(static_cast<std::uint8_t>(0x91u + 8u * (random() % 4u)));
            put_number(out, vertices, 2);
            bytes(vertices * kVertexBytes);
        }
    }
}

// `list` as the newest part of a ring, the chip `behind` bytes behind the
// CPU; what is told about the chip's place.
bool place_in_ring(const Bytes& list, std::uint32_t behind, std::uint32_t write, const Bytes& memory,
                   gc_list_place& place) {
    constexpr std::uint32_t kRing = 0x20000;
    Bytes ring(kRing, 0xFF);  // no command, and no mark
    for (std::size_t i = 0; i < list.size(); ++i) ring[(write + kRing - list.size() + i) % kRing] = list[i];
    std::memset(&place, 0xEE, sizeof(place));
    return gc_list_find_place(ring.data(), kRing, (write + kRing - behind) % kRing, write, memory.data(),
                              static_cast<std::uint32_t>(memory.size()), &place) != 0;
}

void test_list_places() {
    std::mt19937 random(7);
    const Bytes no_memory;
    gc_list_place place;
    for (int round = 0; round < 400; ++round) {
        Bytes list;
        put_finish(list);
        put_shape(list);
        std::vector<std::size_t> starts;
        for (int i = 0; i < 60; ++i) {
            starts.push_back(list.size());
            put_command(list, random);
        }
        const std::size_t end = list.size();
        const std::uint32_t write = random() % 0x20000u;  // often across the ring's end
        // The chip anywhere in the commands: what it took of the last one.
        const std::size_t cut = starts[0] + random() % (end - starts[0] + 1);
        std::size_t start = 0;
        for (std::size_t at : starts)
            if (at <= cut) start = at;
        if (cut == end) start = end;
        EXPECT_TRUE(place_in_ring(list, static_cast<std::uint32_t>(end - cut), write, no_memory, place));
        EXPECT_EQ(place.taken, cut - start);
        if (place.taken != 0) {
            EXPECT_EQ(place.drawing, list[start] >= GC_LIST_DRAW ? 1u : 0u);
            if (place.drawing) {
                EXPECT_EQ(place.shape[0], kParts);
                EXPECT_EQ(place.shape[1], kTextures);
                EXPECT_EQ(place.shape[2], kSizes);
                EXPECT_EQ(place.known & 7u, 7u);
            }
        }
    }
}

void test_marks_in_data() {
    const Bytes finish = {0x61, 0x45, 0, 0, 2};
    const Bytes copy = {0x61, 0x4B, 0, 0, 0, 0x61, 0x52, 0, 0x48, 0};
    gc_list_place place;
    for (const auto& tail : {Bytes{}, finish, copy}) {
        Bytes list = finish;
        list.insert(list.end(), {GC_LIST_XF, 0, 15, 0, 0});
        list.resize(5 + 59 - tail.size(), 0);
        list.insert(list.end(), tail.begin(), tail.end());
        EXPECT_TRUE(place_in_ring(list, 0, 3, {}, place));
        EXPECT_EQ(place.taken, 59u);
        EXPECT_TRUE(!gc_list_between_pictures(list.data(), list.size(), 0));
    }
    // An older walk that loses the vertex size cannot rule out a mark.
    Bytes list = finish;
    list.insert(list.end(), {0x99, 0, 1});
    list.insert(list.end(), copy.begin(), copy.end());
    EXPECT_TRUE(place_in_ring(list, 0, 3, {}, place));
    EXPECT_EQ(place.taken, 0u);
    EXPECT_TRUE(gc_list_between_pictures(list.data(), list.size(), 0));
}

void test_list_marks() {
    const Bytes no_memory;
    gc_list_place place;
    // No mark at all: nothing to go by.
    Bytes list;
    put_shape(list);
    EXPECT_TRUE(!place_in_ring(list, 0, 500, no_memory, place));
    EXPECT_TRUE(!gc_list_find_place(list.data(), 0, 0, 0, nullptr, 0, &place));
    // How vertices look, told a picture before the last mark.
    put_finish(list);
    put_shape(list);
    put_finish(list);
    list.push_back(0x99);
    put_number(list, 3, 2);
    for (int i = 0; i < 40; ++i) list.push_back(1);
    EXPECT_TRUE(place_in_ring(list, 0, 30, no_memory, place));
    EXPECT_EQ(place.taken, 43u);
    EXPECT_EQ(place.drawing, 1u);
    // Corners told by number alone need no sizes: what the list did not
    // tell of them is not known, rather than 0.
    list.clear();
    put_finish(list);
    for (const std::uint32_t reg : {0x50u, 0x60u, 0x81u}) {
        list.push_back(GC_LIST_CP);
        list.push_back(static_cast<std::uint8_t>(reg));
        put_number(list, reg == 0x50u ? 2u << 9 : reg == 0x60u ? 0u : 0x1234u, 4);
    }
    list.push_back(0x99);
    put_number(list, 3, 2);
    list.push_back(1);
    EXPECT_TRUE(place_in_ring(list, 0, 30, no_memory, place));
    EXPECT_EQ(place.taken, 4u);
    EXPECT_EQ(place.known, 0b01011u);
    EXPECT_EQ(place.shape[3], 0x1234u);
    // ... and never told.
    list.clear();
    put_finish(list);
    list.push_back(0x99);
    put_number(list, 3, 2);
    EXPECT_TRUE(!place_in_ring(list, 0, 30, no_memory, place));
    // A counted place is a mark, two different numbers are not.
    for (const bool same : {true, false}) {
        list.clear();
        list.push_back(GC_LIST_BP);
        put_number(list, 0x48001234u, 4);
        list.push_back(GC_LIST_BP);
        put_number(list, same ? 0x47001234u : 0x47001235u, 4);
        list.push_back(GC_LIST_BP);
        list.push_back(0x20);
        EXPECT_EQ(place_in_ring(list, 0, 9000, no_memory, place), same);
        if (same) EXPECT_EQ(place.taken, 2u);
    }
    // So is a picture's copy to the screen, but not one to a texture.
    for (const bool to_screen : {true, false}) {
        list.clear();
        list.push_back(GC_LIST_BP);
        put_number(list, 0x4B03260Bu, 4);
        list.push_back(GC_LIST_BP);
        put_number(list, to_screen ? 0x52004803u : 0x52000803u, 4);
        list.push_back(GC_LIST_XF);
        EXPECT_EQ(place_in_ring(list, 0, 77, no_memory, place), to_screen);
        if (to_screen) EXPECT_EQ(place.taken, 1u);
    }
    // A called list tells how vertices look; one outside memory does not.
    Bytes memory(64, 0);
    Bytes called;
    put_shape(called);
    std::copy(called.begin(), called.end(), memory.begin() + 32);
    for (const std::uint32_t address : {0x80000020u, 0x00000020u, 0x00000040u, 0x0000002Fu}) {
        list.clear();
        put_finish(list);
        list.push_back(GC_LIST_CALL);
        put_number(list, address, 4);
        put_number(list, 18, 4);
        list.push_back(0x99);
        put_number(list, 1, 2);
        list.push_back(7);
        const bool told = (address & 0xFFu) == 0x20u;
        EXPECT_EQ(place_in_ring(list, 0, 100, memory, place), told);
        if (told) EXPECT_EQ(place.taken, 4u);
    }
}

// A long list called again and again is given up in time, a short one not.
void test_list_effort() {
    gc_list_place place;
    const Bytes memory(0x10000, GC_LIST_NOTHING);
    for (const std::uint32_t calls : {3u, 5u}) {
        Bytes list;
        put_finish(list);
        for (std::uint32_t i = 0; i < calls; ++i) {
            list.push_back(GC_LIST_CALL);
            put_number(list, 0x80000000u, 4);
            put_number(list, 0x10000u, 4);
        }
        EXPECT_EQ(place_in_ring(list, 0, 100, memory, place), calls * 0x10000u < GC_LIST_COMMANDS_MAX);
    }
}

// The sizes of a vertex's parts, each against the SDK's description.
void test_vertex_sizes() {
    gc_list_shape shape{};
    shape.known = 0xFFFFFFFFu;
    const auto bytes = [&](std::uint32_t parts, std::uint32_t textures, std::uint32_t a, std::uint32_t b = 0,
                           std::uint32_t c = 0) {
        shape.word[0] = parts;
        shape.word[1] = textures;
        shape.word[2 + 5] = a;
        shape.word[10 + 5] = b;
        shape.word[18 + 5] = c;
        return gc_list_vertex(&shape, 5);
    };
    EXPECT_EQ(bytes(0x1FF, 0, 0), 9u);                             // nine numbers of matrices
    EXPECT_EQ(bytes(1u << 9, 0, 0), 2u);                           // two bytes
    EXPECT_EQ(bytes(1u << 9, 0, 1u | 3u << 1), 6u);                // three half-words
    EXPECT_EQ(bytes(2u << 9, 0, 1u | 4u << 1), 1u);                // by a number of a byte
    EXPECT_EQ(bytes(3u << 9, 0, 1u | 4u << 1), 2u);                // ... of two
    EXPECT_EQ(bytes(1u << 11, 0, 4u << 10), 12u);                  // a normal in floats
    EXPECT_EQ(bytes(1u << 11, 0, 1u << 9 | 1u << 10), 9u);         // with its two tangents, in bytes
    EXPECT_EQ(bytes(3u << 11, 0, 1u << 9), 2u);                    // by one number for all three
    EXPECT_EQ(bytes(3u << 11, 0, 1u << 9 | 1u << 31), 6u);         // by three
    const std::uint32_t colors[] = {2, 3, 4, 2, 3, 4};
    for (std::uint32_t format = 0; format < 6; ++format) {
        EXPECT_EQ(bytes(1u << 13, 0, format << 14), colors[format]);
        EXPECT_EQ(bytes(1u << 15, 0, format << 18), colors[format]);
    }
    // Each texture place alone: one byte, then two floats.
    const struct { int word; int shift; } places[] = {{0, 21}, {1, 0}, {1, 9}, {1, 18}, {1, 27}, {2, 5}, {2, 14}, {2, 23}};
    for (int i = 0; i < 8; ++i) {
        const std::uint32_t two_floats = (1u | 4u << 1) << places[i].shift;
        EXPECT_EQ(bytes(0, 1u << (2 * i), 0), 1u);
        EXPECT_EQ(bytes(0, 1u << (2 * i), places[i].word == 0 ? two_floats : 0, places[i].word == 1 ? two_floats : 0,
                        places[i].word == 2 ? two_floats : 0), 8u);
        EXPECT_EQ(bytes(0, 3u << (2 * i), 0), 2u);
        // Only what a vertex depends on has to be told.
        shape.known = 3u | 1u << (2 + 8 * places[i].word + 5);
        EXPECT_EQ(bytes(0, 1u << (2 * i), 0), 1u);
        shape.known = ~(1u << (2 + 8 * places[i].word + 5));
        EXPECT_EQ(bytes(0, 1u << (2 * i), 0), 0u);
        shape.known = 0xFFFFFFFFu;
    }
}

}  // namespace

void put_copy(Bytes& out, std::uint32_t copy) {
    out.push_back(GC_LIST_BP);
    put_number(out, 0x4B00B7A0u, 4);
    out.push_back(GC_LIST_BP);
    put_number(out, 0x52000000u | copy, 4);
}

void test_between_pictures() {
    constexpr std::uint32_t kRing = 0x20000;
    const auto between = [&](const Bytes& list, std::uint32_t read) {
        Bytes ring(kRing, 0xFF);
        for (std::size_t i = 0; i < list.size(); ++i) ring[(read + kRing - list.size() + i) % kRing] = list[i];
        return gc_list_between_pictures(ring.data(), kRing, read) != 0;
    };
    for (const std::uint32_t read : {0x10000u, 40u, 0u}) {  // across the ring's end too
        Bytes list;
        put_shape(list);
        EXPECT_TRUE(!between(list, read));  // no picture yet
        put_copy(list, 0x4800);             // to the screen, and emptied
        EXPECT_TRUE(between(list, read));
        put_finish(list);
        put_shape(list);
        list.insert(list.end(), 40, 0);
        EXPECT_TRUE(between(list, read));  // settings draw nothing
        Bytes drawn = list;
        drawn.push_back(0x99);
        put_number(drawn, 3, 2);
        drawn.insert(drawn.end(), 40, 1);
        EXPECT_TRUE(!between(drawn, read));
        Bytes called = list;
        called.push_back(GC_LIST_CALL);
        put_number(called, 0x100, 4);
        put_number(called, 0x20, 4);
        EXPECT_TRUE(!between(called, read));
        Bytes copied = list;
        put_copy(copied, 0x0800);  // into a texture
        EXPECT_TRUE(!between(copied, read));
        Bytes kept = list;
        put_copy(kept, 0x4000);  // to the screen, but not emptied
        EXPECT_TRUE(!between(kept, read));
        Bytes far = list;
        far.insert(far.end(), GC_LIST_BETWEEN_MAX, 0);
        EXPECT_TRUE(!between(far, read));
    }
    EXPECT_TRUE(!gc_list_between_pictures(nullptr, 0, 0));
}

int main() {
    test_pack_sizes();
    test_pack_shapes();
    test_unpack_damaged();
    test_block_sum();
    test_buttons();
    test_hidden_buttons();
    test_hidden_until_let_go();
    test_look();
    test_pieces();
    test_check();
    test_card();
    test_file_room();
    test_vertex_sizes();
    test_list_places();
    test_marks_in_data();
    test_list_marks();
    test_list_effort();
    test_between_pictures();
    test_log_entries();
    test_log_beats();
    if (g_failures == 0) std::cout << "All GameCube save state tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

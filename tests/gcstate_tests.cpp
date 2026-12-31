// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// GameCube save states (runtime/gc/gc_state.h, gc_pack.h): the packing, the
// buttons, the file's pieces and what a state is checked for. What runs in
// a game (gc_state_game.h) is tested in an emulator.
#include "gc_state.h"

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
                const std::uint32_t from = in.empty() ? 0 : random() % in.size();
                const std::uint32_t value = random() % values;
                for (std::uint32_t i = 0; i < run && in.size() < words; ++i)
                    in.push_back(kind == 0 ? random() : kind == 1 || in.empty() ? value : in[from + i]);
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
    // Any port with a controller, and none without.
    pads.press(0, 0);
    pads.press(2, 0x0074);
    EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_NOTHING);
    pads.at(2)[10] = 0;
    EXPECT_EQ(gc_state_buttons(pads.status), GC_STATE_SAVE);
}

void test_hidden_buttons() {
    Pads pads;
    pads.press(0, 0x0174);
    pads.at(1)[10] = 0;
    pads.press(1, 0x0024);  // not the combo: another player's R and Down
    gc_state_hide_buttons(pads.status);
    EXPECT_EQ(static_cast<int>(pads.at(0)[0]), 1);  // A stays
    EXPECT_EQ(static_cast<int>(pads.at(0)[1]), 0);
    EXPECT_EQ(static_cast<int>(pads.at(0)[6]), 0);
    EXPECT_EQ(static_cast<int>(pads.at(0)[7]), 0);
    EXPECT_EQ(static_cast<int>(pads.at(1)[1]), 0x24);
    EXPECT_EQ(static_cast<int>(pads.at(1)[6]), 200);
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
    EXPECT_TRUE(sizeof(gc_state_header) <= GC_STATE_SECTOR && sizeof(gc_state_report) <= GC_STATE_SECTOR);
}

}  // namespace

int main() {
    test_pack_sizes();
    test_pack_shapes();
    test_unpack_damaged();
    test_buttons();
    test_hidden_buttons();
    test_look();
    test_pieces();
    test_check();
    test_card();
    test_file_room();
    if (g_failures == 0) std::cout << "All GameCube save state tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

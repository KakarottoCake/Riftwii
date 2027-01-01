// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/symsearch.hpp"
#include "riftwii/wiistate.hpp"
#include "extensionkey.hpp"
#include "rtstate.h"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

int failures = 0;
#define CHECK(test) do { if (!(test)) { std::cerr << __LINE__ << " failed " #test << std::endl; ++failures; } } while (0)

void placement_and_buttons() {
    rtstate_layout layout{};
    CHECK(!rtstate_place(&layout, 0x90000001, 0x90100000, 1024, 4));
    CHECK(!rtstate_place(&layout, 0x90000001, 0x90040400, 1024, 5));
    CHECK(!rtstate_place(&layout, 0x90000001, 0x90100000, RTSTATE_CODE_BYTES + 1, 5));
    CHECK(rtstate_place(&layout, 0x90000001, 0x90100000, 1024, 5));
    CHECK(layout.code == 0x90000020 && layout.arena_low == 0x90040420);
    rtstate_hold hold{};
    CHECK(rtstate_buttons(&hold, 0xFFFFFFFF, 0x1014, 0) == RTSTATE_NONE);
    CHECK(rtstate_buttons(&hold, RTSTATE_SECOND - 2, 0x1014, 0) == RTSTATE_NONE);
    CHECK(rtstate_buttons(&hold, RTSTATE_SECOND - 1, 0x1014, 0) == RTSTATE_SAVE);
    CHECK(rtstate_buttons(&hold, RTSTATE_SECOND, 0x1018, 0) == RTSTATE_NONE);
    rtstate_buttons(&hold, 0, 0, 0);
    rtstate_buttons(&hold, 0, 0x1400, 1);
    CHECK(rtstate_buttons(&hold, RTSTATE_SECOND, 0x5401, 1) == RTSTATE_NONE);
    CHECK(rtstate_buttons(&hold, RTSTATE_SECOND, 0x1401, 1) == RTSTATE_LOAD);
}

void hooks() {
    std::vector<std::uint8_t> bytes;
    auto emit = [&](std::uint32_t word) {
        for (int i = 24; i >= 0; i -= 8) bytes.push_back(static_cast<std::uint8_t>(word >> i));
    };
    // Synthetic idle loop with padding, then an indexed register read.
    for (auto w : {0x90A600E4u, 0x48000011u, 0x60000000u, 0x80EDFF00u,
                   0x2C070000u, 0x4182FFF8u, 0x48000009u, 0x5460103Au,
                   0x3C60CD00u, 0x7C63002Eu, 0x4E800020u}) emit(w);
    // Invent a controller status ring walker with a 176-byte stride.
    for (auto w : {0x9421FFC0u, 0x7C0802A6u, 0x1C0300B0u, 0x3BFFFF50u,
                   0x3BFFFF50u, 0x3BFFFF50u, 0x981F005Cu, 0x981F005Du, 0x4E800020u}) emit(w);
    riftwii::CodeRange code{0x80100000, bytes.data(), bytes.size()};
    std::string error;
    auto found = riftwii::find_state_hooks({code}, error);
    CHECK(found.idle == code.address + 4 && found.reply == code.address + 28);
    CHECK(found.buttons == code.address + 44 && !found.submit && !error.empty());
    auto duplicate = code;
    duplicate.address += 256;
    found = riftwii::find_state_hooks({code, duplicate}, error);
    CHECK(!found.idle && !found.reply && !found.buttons);
    bytes[17] = 6;  // compare a different register
    code.size = 43;
    found = riftwii::find_state_hooks({code}, error);
    CHECK(!found.idle && !found.reply);
}

void moment() {
    std::uint8_t fifo[] = {0x61, 0x4B, 0, 0, 0, 0x61, 0x52, 0, 0x48, 0, 0};
    rtstate_wait wait{};
    rtstate_sample s{};
    s.disc_idle = s.graphics_idle = s.requests_ready = 1;
    s.ring = fifo;
    s.ring_bytes = sizeof(fifo);
    s.playing = 0x800C;
    s.left = 7;
    CHECK(rtstate_moment(&wait, &s) == RTSTATE_WAIT && !wait.quiet);
    s.left = 6;
    CHECK(rtstate_moment(&wait, &s) == RTSTATE_WAIT && wait.quiet);
    s.now = 60750;
    s.mail_from = 0x8000;
    CHECK(rtstate_moment(&wait, &s) == RTSTATE_WAIT && !wait.quiet);
    s.mail_from = 0;
    for (auto csr : {0x200u, 0x18u, 0x60u, 0x180u}) {
        s.dsp_control = csr;
        CHECK(rtstate_moment(&wait, &s) == RTSTATE_WAIT && !wait.quiet);
    }
    s.dsp_control = 0;
    CHECK(rtstate_moment(&wait, &s) == RTSTATE_WAIT);
    s.now += 60749;
    CHECK(rtstate_moment(&wait, &s) == RTSTATE_WAIT);
    ++s.now;
    CHECK(rtstate_moment(&wait, &s) == RTSTATE_READY);
    fifo[10] = 0x80;
    CHECK(rtstate_moment(&wait, &s) == RTSTATE_WAIT);
    s.now = 4 * RTSTATE_SECOND;
    CHECK(rtstate_moment(&wait, &s) == RTSTATE_TIMEOUT);
}

void replies() {
    rtstate_pending p{};
    rtstate_request live[] = {{1, 0x1000, 0x1800, 32}, {7, 0x2000, 0x4000, 256}, {7, 0x3000, 0x5000, 1024}};
    CHECK(rtstate_submit(&p, 6, 0x1000, live, 0) == 0);
    CHECK(rtstate_submit(&p, 7, 1, live + 1, 1) == 1);
    CHECK(!rtstate_pairs(&p, live));
    CHECK(rtstate_submit(&p, 7, 2, live + 2, 1) == 2);
    CHECK(!rtstate_pairs(&p, live));
    p.writable[0] = {0x1000, 0x6400};
    CHECK(rtstate_pairs(&p, live));
    CHECK(rtstate_submit(&p, 7, 2, live + 2, 1) < 0);
    CHECK(!rtstate_pairs(&p, live));
    CHECK(rtstate_other_done(&p) && !rtstate_other_done(&p));
    CHECK(rtstate_retarget(&p, live));
    live[1].fd = 8;
    CHECK(!rtstate_retarget(&p, live));
    live[1].fd = 7;
    live[1].bytes = RTSTATE_REPLY_BYTES + 1;
    CHECK(!rtstate_retarget(&p, live));
    live[1].bytes = 256;
    std::uint8_t data[] = {1, 2, 3};
    CHECK(!rtstate_hold_reply(&p, 2, 1025, data));
    CHECK(rtstate_hold_reply(&p, 2, 3, data));
    CHECK(!rtstate_hold_reply(&p, 2, 3, data));
    live[0].output = live[1].header;
    CHECK(!rtstate_retarget(&p, live));
    live[0].output = 0x1800;
    live[2].output = live[1].header;
    CHECK(!rtstate_retarget(&p, live));
    live[2].output = 0x6020;  // starts inside, ends outside
    CHECK(!rtstate_retarget(&p, live));
    live[2].output = 0x6000;
    CHECK(rtstate_retarget(&p, live));
    CHECK(p.request[2].output == 0x6000);
    CHECK(rtstate_hold_reply(&p, 1, -4, nullptr));
    auto smaller = p;
    live[2].bytes = 2;
    CHECK(rtstate_retarget(&smaller, live));
    std::uint32_t header[4] = {0, 0, 0, 123};
    std::uint8_t bounded[] = {0, 0, 99};
    CHECK(rtstate_deliver(&smaller, header, bounded, 2));
    CHECK(header[1] == 3 && bounded[1] == 2 && bounded[2] == 99);
    std::uint8_t out[3]{};
    CHECK(!rtstate_deliver(&p, header, out, 2));
    CHECK(rtstate_deliver(&p, header, out, 3));
    CHECK(header[1] == 3 && header[3] == 123 && out[2] == 3);
    CHECK(rtstate_deliver(&p, header, nullptr, 0) && header[1] == 0xFFFFFFFC);
    CHECK(!rtstate_deliver(&p, header, out, 3));
}

void files() {
    rtstate_files live{};
    rtstate_file_reply(&live, 1, 0, 3, "/game", 2);
    const auto saved = live;
    rtstate_file_reply(&live, 2, 3, -1, nullptr, 0);
    CHECK(rtstate_same_files(&live, &saved));
    rtstate_file_reply(&live, 3, 3, 8, nullptr, 0);
    CHECK(!rtstate_same_files(&live, &saved));
    rtstate_file_reply(&live, 5, 3, 0, nullptr, 0);
    CHECK(rtstate_same_files(&live, &saved));
    rtstate_file_reply(&live, 4, 3, 8, nullptr, 0);
    rtstate_file_reply(&live, 5, 3, 0, nullptr, 0);
    CHECK(!rtstate_same_files(&live, &saved));
    live = saved;
    rtstate_file_reply(&live, 2, 3, 0, nullptr, 0);
    CHECK(!rtstate_same_files(&live, &saved));
    rtstate_file_reply(&live, 1, 0, 3, "/game", 2);
    CHECK(!rtstate_same_files(&live, &saved));
    rtstate_file_reply(&live, 1, 0, 32, "/game", 2);
    CHECK(!rtstate_same_files(&live, &live));
}

struct Card {
    std::vector<std::uint8_t> file;
    std::vector<std::uint8_t> memory;
    unsigned end = 0;
    unsigned writes = 0;
    bool allow = true;
    bool interrupt = false;
    bool fail_save = false;

    static int transfer(void* context, int writing, std::uint32_t at, void* buffer, std::uint32_t bytes) {
        auto& card = *static_cast<Card*>(context);
        if (at > card.file.size() || bytes > card.file.size() - at) return 0;
        if (writing) {
            if (card.fail_save && at) return 0;
            std::memcpy(card.file.data() + at, buffer, bytes);
            if (at) card.end = at + bytes;
        } else {
            if (card.interrupt && card.writes) return 0;
            std::memcpy(buffer, card.file.data() + at, bytes);
        }
        return 1;
    }

    static int copy(void* context, int replacing, std::uint32_t at, std::uint32_t* buffer, std::uint32_t bytes) {
        auto& card = *static_cast<Card*>(context);
        if (at > card.memory.size() || bytes > card.memory.size() - at) return 0;
        if (replacing) {
            ++card.writes;
            std::memcpy(card.memory.data() + at, buffer, bytes);
        } else {
            std::memcpy(buffer, card.memory.data() + at, bytes);
        }
        return 1;
    }

    static int ready(void* context, const rtstate_request*) {
        return static_cast<Card*>(context)->allow;
    }
};

void storage() {
    rtstate_run runs[] = {{800, 10}, {1024, RTSTATE_FILE_BYTES / 512 - 10}};
    std::uint32_t sector = 0;
    CHECK(rtstate_map(runs, 2, 200000));
    CHECK(rtstate_transfer(runs, 2, 8, 100, &sector) == 2 && sector == 808);
    CHECK(rtstate_transfer(runs, 2, 10, 100, &sector) == 64 && sector == 1024);
    runs[1].sector = 809;
    CHECK(!rtstate_map(runs, 2, 200000));
    CHECK(!rtstate_map(runs, 1, 200000));
    Card card;
    card.file.resize(140000);
    card.memory.resize(65540);
    card.memory.back() = 42;
    auto original = card.memory;
    rtstate_identity id{};
    const rtstate_io io{&card, Card::transfer, Card::copy, Card::ready};
    std::vector<std::uint32_t> scratch((rtstate_scratch_bytes() + 3) / 4);
    auto stream = [&](int saving) {
        return rtstate_stream(reinterpret_cast<rtstate_scratch*>(scratch.data()), &io, &id, 65540, saving);
    };
    CHECK(stream(1) == RTSTATE_DONE);
    CHECK(card.end > RTSTATE_HEADER_BYTES && card.end < 65540);
    card.memory[0] = 99;
    card.file.at(card.end - 1) ^= 1;
    CHECK(stream(0) == RTSTATE_REFUSED && !card.writes && card.memory[0] == 99);
    card.file.at(card.end - 1) ^= 1;
    card.file[RTSTATE_HEADER_BYTES + 4] ^= 1;
    CHECK(stream(0) == RTSTATE_REFUSED && !card.writes);
    card.file[RTSTATE_HEADER_BYTES + 4] ^= 1;
    ++id.files.writes;
    CHECK(stream(0) == RTSTATE_REFUSED && !card.writes);
    --id.files.writes;
    card.allow = false;
    CHECK(stream(0) == RTSTATE_REFUSED && !card.writes);
    card.allow = true;
    CHECK(stream(0) == RTSTATE_DONE && card.writes == 2 && card.memory == original);
    card.writes = 0;
    card.interrupt = true;
    CHECK(stream(0) == RTSTATE_INTERRUPTED && card.writes == 1);
    card.interrupt = false;
    card.fail_save = true;
    CHECK(stream(1) == RTSTATE_REFUSED);
    CHECK(stream(0) == RTSTATE_REFUSED);
}

void fragments() {
    rtstate_run runs[] = {{2, 1}, {5, RTSTATE_FILE_BYTES / 512 - 1}};
    std::vector<std::uint8_t> disk(80 * 512, 0x77);
    std::vector<std::uint8_t> buffer(32768);
    std::vector<std::uint8_t> source(34000, 0x18);
    std::vector<std::uint8_t> read(source.size());
    rtstate_card card{runs, 2, buffer.data(), disk.data(),
        [](void* context, int writing, std::uint32_t first, std::uint32_t count, std::uint8_t* data) {
            if (!count || count > 64 || first > 80 - count) return 0;
            auto* sector = static_cast<std::uint8_t*>(context) + 512 * first;
            if (writing) std::memcpy(sector, data, count * 512);
            else std::memcpy(data, sector, count * 512);
            return 1;
        }};
    CHECK(rtstate_card_bytes(&card, 1, 510, source.data(), 34000));
    CHECK(rtstate_card_bytes(&card, 0, 510, read.data(), 34000));
    CHECK(read == source);
    CHECK(disk[3 * 512 - 3] == 0x77 && disk[3 * 512] == 0x77 && disk[5 * 512 - 1] == 0x77);
    CHECK(disk[5 * 512 + 33998] == 0x77);
    CHECK(!rtstate_card_bytes(&card, 1, RTSTATE_FILE_BYTES - 1, source.data(), 2));
}

void remote_sessions() {
    rtstate_remote live{};
    live.players = 1;
    std::uint8_t input[31]{0, 0x21, 27, 0, 23, 0, 0x41, 0, 0xA1, 0x33};
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(live.links[0].route == 0x01000041);
    const auto saved = live;
    CHECK(rtstate_remote_check(&live, &saved, true, false, false) == RTSTATE_FINISHED);
    input[9] = 0x35;
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(rtstate_remote_check(&live, &saved, true, false, false) == RTSTATE_REMOTE_CHANGED);
    CHECK(rtstate_remote_check(&live, &live, true, false, false) == RTSTATE_REMOTE_RESTART);
    CHECK(rtstate_remote_check(&live, &live, false, true, false) == RTSTATE_FINISHED);
    live = saved;
    live.types[0] = 1;
    CHECK(rtstate_remote_check(&live, &live, true, false, false) == RTSTATE_REMOTE_RESTART);
    live = saved;
    live.players |= 2;
    CHECK(rtstate_remote_check(&live, &live, false, true, false) == RTSTATE_REMOTE_CHANGED);
    live = saved;
    input[9] = 0x33;
    input[6] = 0x43;
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(rtstate_remote_check(&live, &saved, false, true, false) == RTSTATE_REMOTE_CHANGED);
    live = saved;
    const std::uint8_t disconnect[] = {5, 4, 0, 0, 1, 0};
    rtstate_remote_reply(&live, 2, disconnect, sizeof(disconnect));
    input[6] = 0x41;
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(live.links[0].route == saved.links[0].route);
    CHECK(rtstate_remote_check(&live, &saved, false, true, false) == RTSTATE_REMOTE_CHANGED);

    auto four = [](const int* order) {
        rtstate_remote group{};
        group.players = 15;
        for (int i = 0; i < 4; ++i) {
            const auto player = static_cast<std::uint8_t>(order[i]);
            group.types[player] = player;
            std::uint8_t report[31]{player, 0x21, 27, 0, 23, 0, 0x41, 0, 0xA1, 0x20};
            report[12] = (16 << player) | (player ? 2 : 0);
            rtstate_remote_reply(&group, 1, report, sizeof(report));
            report[9] = 0x33 + player;
            rtstate_remote_reply(&group, 1, report, sizeof(report));
        }
        return group;
    };
    int order[]{0, 1, 2, 3};
    const auto group = four(order);
    do {
        live = four(order);
        CHECK(rtstate_remote_check(&live, &group, false, true, false) == RTSTATE_FINISHED);
        CHECK(rtstate_remote_check(&live, &group, true, false, false) == RTSTATE_REMOTE_PLAYERS);
        live.types[3] = 0;
        CHECK(rtstate_remote_check(&live, &group, false, true, false) == RTSTATE_REMOTE_CHANGED);
        live = four(order);
        live.links[2].status ^= 4;
        CHECK(rtstate_remote_check(&live, &group, false, true, false) == RTSTATE_REMOTE_SETTINGS);
        live = four(order);
        live.links[1].report ^= 1;
        CHECK(rtstate_remote_check(&live, &group, false, true, false) == RTSTATE_REMOTE_CHANGED);
        live = four(order);
        live.links[0] = live.links[3];
        CHECK(rtstate_remote_check(&live, &group, false, true, false) == RTSTATE_REMOTE_CHANGED);
        live.links[0] = {};
        CHECK(rtstate_remote_check(&live, &group, false, true, false) == RTSTATE_REMOTE_CHANGED);
    } while (std::next_permutation(order, order + 4));
    live = group;
    input[0] = 4;
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(rtstate_remote_check(&live, &live, false, true, false) == RTSTATE_REMOTE_CHANGED);
}

// A Nunchuk after a restart: it scrambles with this session's key, and the
// loaded game must read the very same stick and buttons with the old one.
std::vector<std::uint8_t> remote_packet(std::initializer_list<int> report, std::size_t bytes) {
    std::vector<std::uint8_t> packet{0, 0x21, 0, 0, 0, 0, 0x41, 0};
    for (int value : report) packet.push_back(static_cast<std::uint8_t>(value));
    packet.resize(8 + bytes, 0);
    return packet;
}

void write_register(rtstate_cipher& cipher, std::uint32_t address, const std::uint8_t* data, unsigned size) {
    auto packet = remote_packet({0xA2, 0x16, 0x04, static_cast<int>(address >> 16), static_cast<int>(address >> 8 & 255),
                                 static_cast<int>(address & 255), static_cast<int>(size)}, 23);
    std::copy(data, data + size, packet.begin() + 15);
    rtstate_cipher_sent(&cipher, packet.data(), static_cast<std::uint32_t>(packet.size()));
}

void write_key(rtstate_cipher& cipher, const extensionkey::GameKey& key) {
    const std::uint8_t start = 0xAA;
    write_register(cipher, 0xA400F0, &start, 1);
    write_register(cipher, 0xA40040, key.written, 6);
    write_register(cipher, 0xA40046, key.written + 6, 6);
    write_register(cipher, 0xA4004C, key.written + 12, 4);
}

void extension_keys() {
    const auto tables = extensionkey::FakeTables();
    for (unsigned row = 0; row < 7; ++row) {
        const auto key = extensionkey::MakeKey(tables, row);
        rtstate_cipher cipher{};
        cipher.tables = reinterpret_cast<std::uintptr_t>(tables.data());
        write_key(cipher, key);
        CHECK(std::memcmp(cipher.links[0].live.xor_table, key.xor_table, 8) == 0);
        CHECK(std::memcmp(cipher.links[0].live.add_table, key.add_table, 8) == 0);
    }
    const auto saved_key = extensionkey::MakeKey(tables, 2);
    const auto live_key = extensionkey::MakeKey(tables, 5);
    const auto fresh = [&] {
        rtstate_cipher cipher{};
        cipher.tables = reinterpret_cast<std::uintptr_t>(tables.data());
        return cipher;
    };
    const auto scramble = [](const extensionkey::GameKey& key, std::uint8_t value, unsigned at) {
        return static_cast<std::uint8_t>(static_cast<std::uint8_t>(value - key.add_table[at & 7]) ^ key.xor_table[at & 7]);
    };
    rtstate_remote remote{};
    remote.links[0] = {0x01000041, 31 << 8 | 0x35, 0x102};
    auto before = fresh();
    write_key(before, saved_key);
    CHECK(before.links[0].live.mode == RTSTATE_CIPHER_KEYED);
    rtstate_saved_keys saved{};
    rtstate_cipher_save(&before, &remote, &saved);

    auto live = fresh();
    CHECK(!rtstate_cipher_load(&live, &remote, &saved, 1, 0));  // nothing known about this session yet
    write_key(live, live_key);
    const struct { int report; unsigned first, size; } layouts[] = {
        {0x32, 12, 8}, {0x34, 12, 19}, {0x35, 15, 16}, {0x36, 22, 9}, {0x37, 25, 6}, {0x3D, 10, 21}};
    const auto read = [&](const extensionkey::GameKey& expected) {
        for (const auto& layout : layouts) {
            auto packet = remote_packet({0xA1, layout.report}, 23);
            for (unsigned i = 8 + 2; i < packet.size(); ++i) packet[i] = static_cast<std::uint8_t>(i * 7);
            const auto plain = packet;
            for (unsigned i = 0; i < layout.size; ++i)
                packet[layout.first + i] = scramble(live_key, plain[layout.first + i], i);
            rtstate_cipher_reply(&live, 1, packet.data(), static_cast<std::uint32_t>(packet.size()));
            for (unsigned i = 0; i < layout.size; ++i)
                CHECK(extensionkey::GameDecrypt(expected, packet[layout.first + i], i) == plain[layout.first + i]);
            // Buttons, motion and the pointer are never touched.
            CHECK(std::equal(packet.begin(), packet.begin() + layout.first, plain.begin()));
        }
    };
    read(live_key);  // before the load nothing changes
    CHECK(rtstate_cipher_load(&live, &remote, &saved, 1, 0));
    read(live_key);  // asking alone changes nothing either
    CHECK(rtstate_cipher_load(&live, &remote, &saved, 1, 1));
    read(saved_key);

    // The game goes on setting other things: the camera, the speaker, the
    // extension's data format. The Nunchuk must stay readable.
    const std::uint8_t setting[] = {0x41, 3};
    write_register(live, 0xB00030, setting, 1);
    write_register(live, 0xA20009, setting, 1);
    write_register(live, 0xA400FE, setting + 1, 1);
    read(saved_key);

    // A register read, such as the calibration at 0xA40020.
    auto ask = remote_packet({0xA2, 0x17, 0x04, 0xA4, 0x00, 0x23, 0x00, 0x10}, 8);
    rtstate_cipher_sent(&live, ask.data(), static_cast<std::uint32_t>(ask.size()));
    auto answer = remote_packet({0xA1, 0x21, 0, 0, 0xF0, 0x00, 0x23}, 23);
    for (unsigned i = 0; i < 16; ++i) answer[15 + i] = scramble(live_key, static_cast<std::uint8_t>(i + 50), 0x23 + i);
    const auto answered = answer;
    rtstate_cipher_reply(&live, 1, answer.data(), static_cast<std::uint32_t>(answer.size()));
    for (unsigned i = 0; i < 16; ++i) CHECK(extensionkey::GameDecrypt(saved_key, answer[15 + i], 0x23 + i) == i + 50);
    // The same answer to a read of the Remote's own memory stays as it is.
    ask[10] = 0;
    rtstate_cipher_sent(&live, ask.data(), static_cast<std::uint32_t>(ask.size()));
    answer = answered;
    rtstate_cipher_reply(&live, 1, answer.data(), static_cast<std::uint32_t>(answer.size()));
    CHECK(answer == answered);

    // A state made now holds the key the game reads with, not the Nunchuk's.
    rtstate_saved_keys again{};
    rtstate_cipher_save(&live, &remote, &again);
    CHECK(std::memcmp(&again, &saved, sizeof(saved)) == 0);
    // The game sets the Nunchuk up anew: both sides agree again.
    write_key(live, live_key);
    read(live_key);

    // A new key without the usual start, and a load while half of it is
    // there: refused, in the same session too.
    rtstate_saved_keys now{};
    rtstate_cipher_save(&live, &remote, &now);
    CHECK(rtstate_cipher_load(&live, &remote, &now, 0, 0));
    write_register(live, 0xA40040, saved_key.written, 6);
    CHECK(!rtstate_cipher_load(&live, &remote, &now, 0, 0));
    write_register(live, 0xA40046, saved_key.written + 6, 6);
    write_register(live, 0xA4004C, saved_key.written + 12, 4);
    CHECK(std::memcmp(live.links[0].game.xor_table, saved_key.xor_table, 8) == 0);
    write_key(live, live_key);

    // From scrambled to plain, as a newer SDK starts its extensions.
    const std::uint8_t plain_start = 0x55;
    auto plain = fresh();
    write_register(plain, 0xA400F0, &plain_start, 1);
    CHECK(rtstate_cipher_load(&plain, &remote, &saved, 1, 1));
    auto packet = remote_packet({0xA1, 0x32, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8}, 12);
    rtstate_cipher_reply(&plain, 1, packet.data(), static_cast<std::uint32_t>(packet.size()));
    for (unsigned i = 0; i < 8; ++i) CHECK(extensionkey::GameDecrypt(saved_key, packet[12 + i], i) == i + 1);

    // Without the game's tables, and after the Remote left, nothing is promised.
    auto blind = fresh();
    blind.tables = 0;
    write_key(blind, live_key);
    // ... but without a restart the key is still the same one.
    rtstate_saved_keys unread{};
    rtstate_cipher_save(&blind, &remote, &unread);
    CHECK(rtstate_cipher_load(&blind, &remote, &unread, 0, 1));
    CHECK(!rtstate_cipher_load(&blind, &remote, &unread, 1, 0));
    CHECK(!rtstate_cipher_load(&blind, &remote, &saved, 1, 0));
    std::uint8_t left[] = {5, 4, 0, 0, 1, 0x13};
    rtstate_cipher_reply(&live, 2, left, sizeof(left));
    CHECK(live.links[0].handle == 0);
    CHECK(!rtstate_cipher_load(&live, &remote, &saved, 1, 0));
    // Cut short or oversized packets are left alone.
    for (std::uint32_t size = 0; size < 40; ++size) {
        std::vector<std::uint8_t> noise(size, 0xA1);
        rtstate_cipher_sent(&live, noise.data(), size);
        rtstate_cipher_reply(&live, 1, noise.data(), size);
    }

    rtstate_remote one{};
    one.links[0] = remote.links[0];
    one.players = 1;
    one.types[0] = 1;
    CHECK(rtstate_remote_check(&one, &one, true, false, false) == RTSTATE_REMOTE_RESTART);
    CHECK(rtstate_remote_check(&one, &one, false, false, false) == RTSTATE_REMOTE_RESTART);
    CHECK(rtstate_remote_check(&one, &one, true, true, false) == RTSTATE_FINISHED);
}

// Two players after a restart: the connections must lead to the same two
// Remotes, or the players would change places.
void same_remotes() {
    const auto connect = [](rtstate_cipher& cipher, std::uint8_t handle, std::uint8_t remote) {
        std::uint8_t event[] = {3, 11, 0, handle, 1, 0x10, 0x20, 0x30, 0x40, 0x50, remote, 1, 0};
        rtstate_cipher_reply(&cipher, 2, event, sizeof(event));
    };
    rtstate_remote pair{};
    pair.players = 3;
    pair.links[0] = {0x01000041, 15 << 8 | 0x30, 0x110};
    pair.links[1] = {0x01010041, 15 << 8 | 0x30, 0x120};
    rtstate_cipher before{};
    connect(before, 0, 0xAA);
    connect(before, 1, 0xBB);
    rtstate_saved_keys saved{};
    rtstate_cipher_save(&before, &pair, &saved);

    rtstate_cipher again{};
    connect(again, 1, 0xBB);
    CHECK(!rtstate_same_remotes(&again, &pair, &saved));  // the first one is missing
    connect(again, 0, 0xAA);
    CHECK(rtstate_same_remotes(&again, &pair, &saved));
    rtstate_cipher swapped{};
    connect(swapped, 0, 0xBB);
    connect(swapped, 1, 0xAA);
    CHECK(!rtstate_same_remotes(&swapped, &pair, &saved));
    // A connection whose start was never seen proves nothing.
    rtstate_cipher unseen{};
    rtstate_saved_keys nothing{};
    std::uint8_t write[24] = {0, 0x21, 0, 0, 0, 0, 0x41, 0, 0xA2, 0x17, 4, 0xA4, 0, 0, 0, 16};
    rtstate_cipher_sent(&unseen, write, sizeof(write));
    write[0] = 1;
    rtstate_cipher_sent(&unseen, write, sizeof(write));
    rtstate_cipher_save(&unseen, &pair, &nothing);
    CHECK(!rtstate_same_remotes(&unseen, &pair, &nothing));

    CHECK(rtstate_remote_check(&pair, &pair, true, false, false) == RTSTATE_REMOTE_PLAYERS);
    CHECK(rtstate_remote_check(&pair, &pair, true, false, true) == RTSTATE_FINISHED);
}

void action_history() {
    rtstate_history history{};
    static_assert(sizeof(history) == 512);
    for (unsigned i = 1; i <= 10; ++i) {
        rtstate_record record{RTSTATE_LOAD, RTSTATE_REPLACING, i, 13};
        rtstate_log(&history, &record, false);
        record.result = RTSTATE_FINISHED;
        record.elapsed_ms = 28;
        rtstate_log(&history, &record, true);
    }
    CHECK(history.magic == RTSTATE_MAGIC);
    for (unsigned i = 0; i < 8; ++i) {
        CHECK(history.recent[i].result == RTSTATE_FINISHED);
        CHECK(history.recent[i].wait_ms == i + 3);
        CHECK(history.recent[i].elapsed_ms == 28);
    }
}

void eligibility() {
    riftwii::WiiStateOptions options;
    CHECK(wii_state_refusal("SMNE01", options));
    options.enabled = true;
    CHECK(!wii_state_refusal("SMNE01", options));
    CHECK(!wii_state_refusal("RZTE01", options));
    CHECK(wii_state_refusal("RMCE01", options));
    CHECK(wii_state_refusal("????", options));
    CHECK(wii_state_refusal("RZDE01", options));
    for (bool* flag : {&options.riftplay, &options.lan, &options.code_build, &options.channel, &options.virtual_sd,
                       &options.sd_image, &options.resident, &options.card_busy}) {
        *flag = true;
        CHECK(wii_state_refusal("RZTE01", options));
        *flag = false;
    }
}

}  // namespace

int main() {
    placement_and_buttons();
    hooks();
    moment();
    replies();
    files();
    storage();
    fragments();
    remote_sessions();
    extension_keys();
    same_remotes();
    action_history();
    eligibility();
    return failures != 0;
}

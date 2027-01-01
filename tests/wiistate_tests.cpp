// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/symsearch.hpp"
#include "riftwii/wiistate.hpp"
#include "rtstate.h"

#include <cstring>
#include <iostream>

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
    live.devices = 1;
    std::uint8_t input[31]{0, 0x21, 27, 0, 23, 0, 0x41, 0, 0xA1, 0x33};
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(live.route == 0x01000041);
    const auto saved = live;
    CHECK(rtstate_remote_check(&live, &saved, true) == RTSTATE_FINISHED);
    input[9] = 0x35;
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(rtstate_remote_check(&live, &saved, true) == RTSTATE_REMOTE_CHANGED);
    CHECK(rtstate_remote_check(&live, &live, true) == RTSTATE_REMOTE_RESTART);
    CHECK(rtstate_remote_check(&live, &live, false) == RTSTATE_FINISHED);
    live = saved;
    live.devices |= 0x100;
    CHECK(rtstate_remote_check(&live, &live, true) == RTSTATE_REMOTE_RESTART);
    live = saved;
    live.devices |= 2;
    CHECK(rtstate_remote_check(&live, &live, false) == RTSTATE_REMOTE_CHANGED);
    live = saved;
    input[9] = 0x33;
    input[6] = 0x43;
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(rtstate_remote_check(&live, &saved, false) == RTSTATE_REMOTE_CHANGED);
    live = saved;
    const std::uint8_t disconnect[] = {5, 4, 0, 0, 1, 0};
    rtstate_remote_reply(&live, 2, disconnect, sizeof(disconnect));
    input[6] = 0x41;
    rtstate_remote_reply(&live, 1, input, sizeof(input));
    CHECK(live.route == saved.route);
    CHECK(rtstate_remote_check(&live, &saved, false) == RTSTATE_REMOTE_CHANGED);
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
    action_history();
    eligibility();
    return failures != 0;
}

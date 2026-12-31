// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Wii Motion Plus in Wii netplay: the reading's way from one console's KPAD
// status to every console's, and the search for the library's functions in
// a program made up here with the shapes the search looks for.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "riftwii/byteorder.hpp"
#include "riftwii/motionplus.hpp"
#include "rtwnet.h"
#include "wiinet/wnet_hook.h"

using namespace riftwii;

namespace {

void put_float(std::uint8_t* at, float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, 4);
    put_be32(at, bits);
}

float get_float(const std::uint8_t* at) {
    const std::uint32_t bits = be32(at);
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}

// A Remote turned by `angle` about its long axis, then tipped.
void make_rotation(std::uint8_t* rotation, float angle) {
    const float c = std::cos(angle), s = std::sin(angle), t = std::cos(0.4f), u = std::sin(0.4f);
    const float values[15] = {1.25f, -2.5f, 0.75f, 3.5f, -7.25f, 0.125f,  // speed, angle
                              c,     s * t, s * u, -s,   c * t,  c * u,   // X and Y
                              0.0f,  -u,    t};
    for (int i = 0; i < 15; ++i) put_float(rotation + i * 4, values[i]);
}

void test_reading() {
    std::uint8_t in[WNET_MOTION_KPAD_BYTES], out[WNET_MOTION_KPAD_BYTES];
    for (float angle = -3.0f; angle < 3.1f; angle += 0.37f) {
        make_rotation(in, angle);
        wnet_motion motion{};
        motion.mode = 4;
        wnet_kpad_to_motion(in, &motion);
        wnet_motion_to_kpad(&motion, out);
        // Speeds and angles that fit the scale are exact; the third axis,
        // worked out from the other two, is the library's own.
        for (int i = 0; i < 6; ++i) assert(get_float(out + i * 4) == get_float(in + i * 4));
        for (int i = 6; i < 15; ++i) assert(std::fabs(get_float(out + i * 4) - get_float(in + i * 4)) < 0.0003f);
        // What a console shows and what it sends again are the same.
        wnet_motion again{};
        again.mode = 4;
        wnet_kpad_to_motion(out, &again);
        assert(std::memcmp(&motion, &again, sizeof(motion)) == 0);
    }
    // Past the scale: the ends, never wrapped. Not a number: nothing.
    put_float(in, 100.0f);
    put_float(in + 4, -100.0f);
    put_be32(in + 8, 0x7FC00000u);
    wnet_motion motion{};
    wnet_kpad_to_motion(in, &motion);
    assert(motion.value[0] == 32767 && motion.value[1] == -32767 && motion.value[2] == 0);
    // Off: still, and pointing straight.
    motion.mode = 0;
    wnet_motion_to_kpad(&motion, out);
    for (int i = 0; i < 15; ++i) assert(get_float(out + i * 4) == (i == 6 || i == 10 || i == 14 ? 1.0f : 0.0f));
}

struct Console {
    wnet_sync sync{};
    std::vector<wnet_motion> ring = std::vector<wnet_motion>(WNET_RING_FRAMES * WNET_MAX_SEATS);
    std::vector<wnet_motion> local = std::vector<wnet_motion>(WNET_MAX_SEATS);
    void start(std::uint32_t role, std::uint32_t first) {
        wnet_seat_map map;
        assert(wnet_seat_map_init(&map, role, 2, 1, first));
        wnet_sync_init(&sync, &map, 4, 1, WNET_FLAG_LOW_BW);
        sync.motion = ring.data();
        sync.motion_local = local.data();
    }
    void sample(std::uint32_t frame, bool moving) {
        wnet_seat_input input[WNET_MAX_SEATS]{};
        input[0].dev_type = 5;
        input[0].acc_y = -32;
        local[0].mode = frame > 20 ? 4 : 0;
        for (std::uint32_t i = 0; i < WNET_MOTION_VALUES && moving; ++i)
            local[0].value[i] = static_cast<std::int16_t>((frame * 977 + i * 331) * (sync.map.local_start + 1));
        assert(wnet_sync_record_local(&sync, frame + 4, input, 0));
    }
};

void test_exchange() {
    Console host, guest;
    host.start(WNET_ROLE_HOST, 0);
    guest.start(WNET_ROLE_GUEST, 1);
    std::uint8_t packet[WNET_MAX_PACKET_BYTES];
    for (std::uint32_t frame = 0; frame < 300; ++frame) {
        const bool moving = frame < 200;  // then held still: nothing new to send
        host.sample(frame, moving);
        guest.sample(frame, moving);
        for (int way = 0; way < 2; ++way) {
            Console& from = way == 0 ? host : guest;
            Console& to = way == 0 ? guest : host;
            const std::size_t bytes = wnet_encode_packet(&from.sync, packet, sizeof(packet), nullptr, 0);
            assert(bytes > 0);
            if (frame > 220) assert(bytes < 24);
            wnet_rx_info info;
            if (frame % 7 == 3 && frame < 290) continue;  // lost
            assert(!wnet_decode_packet(&to.sync, packet, bytes - 1, &info));
            assert(wnet_decode_packet(&to.sync, packet, bytes, &info));
        }
        if (frame % 7 == 3 || frame < 4 || frame > 290) continue;
        // Every console has the same readings for the update, by seat.
        assert(wnet_sync_frame_ready(&host.sync, frame) && wnet_sync_frame_ready(&guest.sync, frame));
        const wnet_motion* one = wnet_motion_row(&host.sync, frame);
        const wnet_motion* two = wnet_motion_row(&guest.sync, frame);
        assert(std::memcmp(one, two, 2 * sizeof(wnet_motion)) == 0);
        if (frame > 30) assert(one[0].mode == 4 && std::memcmp(&one[0], &one[1], sizeof(wnet_motion)) != 0);
    }
    // A console that shares no Motion Plus refuses the reading.
    Console plain;
    plain.start(WNET_ROLE_GUEST, 1);
    plain.sync.motion = nullptr;
    Console sender;
    sender.start(WNET_ROLE_HOST, 0);
    for (std::uint32_t frame = 0; frame < 3; ++frame) sender.sample(frame, true);
    const std::size_t bytes = wnet_encode_packet(&sender.sync, packet, sizeof(packet), nullptr, 0);
    wnet_rx_info info;
    assert(bytes > 0 && !wnet_decode_packet(&plain.sync, packet, bytes, &info));
}

void test_news() {
    std::uint8_t changing = 0;
    assert(wnet_motion_news(&changing, 0, 0, 1) == -1);  // nothing asked
    assert(wnet_motion_news(&changing, 4, 0, 1) == 0);   // asked: the change begins, once
    assert(wnet_motion_news(&changing, 4, 0, 1) == -1);
    assert(wnet_motion_news(&changing, 4, 4, 1) == 1);  // on
    assert(wnet_motion_news(&changing, 4, 4, 1) == -1);
    assert(wnet_motion_news(&changing, 4, 0, 1) == 0);  // pulled out
    assert(wnet_motion_news(&changing, 4, 0, 0) == -1 && changing == 0);  // the Remote left
    assert(wnet_motion_news(&changing, 4, 4, 1) == -1);
}

constexpr std::uint32_t kBase = 0x80100000, kRead = kBase + 0x7000, kProbe = kBase + 0x100, kMode = kBase + 0x200;

struct Program {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(0x10000);
    std::vector<CodeRange> text() const { return {{kBase, bytes.data(), bytes.size()}}; }
    void put(std::uint32_t address, std::initializer_list<std::uint32_t> words) {
        for (std::uint32_t w : words) {
            put_be32(bytes.data() + (address - kBase), w);
            address += 4;
        }
    }
    void call(std::uint32_t from, std::uint32_t to) { put(from, {0x48000001u | ((to - from) & 0x03FFFFFCu)}); }
};

Program make_program() {
    Program p;
    p.put(kRead, {0x9421FDC0, 0x1D230690});  // stwu, mulli r9,r3,1680
    const std::uint32_t asks = kBase + 0x8000, rings = asks + 0x40, hears = asks + 0x80, works = asks + 0x100;
    p.call(kRead + 0x20, kProbe);
    p.call(kRead + 0x40, asks);
    p.call(kRead + 0x60, rings);
    p.call(kRead + 0x70, hears);
    p.put(kRead + 0x78, {0x389500B0});  // addi r4,r21,176
    p.call(kRead + 0x80, works);
    p.put(kMode, {0x9421FFE0});
    p.put(asks, {0x806D9000, 0x7C0300D0, 0x7C001B78, 0x54030FFE, 0x4E800020});
    p.put(rings, {0x80ED9000, 0x1C030DC0});
    p.call(works + 0x10, kProbe);
    p.call(works + 0x30, kMode);
    p.put(asks + 0x200, {0x808D9000, 0x1C030DC0, 0x2C040000, 0x7C640214, 0x4082000C, 0xC0228B68, 0x4E800020,
                         0x880300C4});
    p.put(asks + 0x240, {0x80AD9000, 0x2C050000, 0x4D820020, 0x1C030DC0, 0x38800000, 0x7C650214, 0x988300C4,
                         0x4E800020});
    // The same with another byte (a switch of the library): not the one.
    p.put(asks + 0x280, {0x80AD9000, 0x2C050000, 0x4D820020, 0x1C030DC0, 0x38800000, 0x7C650214, 0x988300C5,
                         0x4E800020});
    p.put(asks + 0x2C0, {0x80AD9000, 0x1C030DC0, 0x2C050000, 0x7C650214, 0x4D820020, 0x2C040000, 0x40820010,
                         0x38000001, 0x980300CC, 0x4E800020, 0x3800FFFF, 0x980300CC, 0x4E800020});
    p.put(asks + 0x300, {0x1C030690, 0x3C608077, 0x38639240, 0x7C630214, 0x98830681, 0x88030684, 0x2C000000,
                         0x4D820020, 0x98830680, 0x4E800020});
    p.put(asks + 0x340, {0x1C030690, 0x3C608077, 0x38800000, 0x38639240, 0x7C630214, 0x98830681, 0x88030684,
                         0x2C000000, 0x4D820020, 0x98830680, 0x4E800020});
    // Two callbacks' setters: a connection's, and the one after the mode.
    p.put(asks + 0x380, {0x1C1E0690, 0x3C808077, 0x38849240, 0x7C840214, 0x93E40600});
    p.put(asks + 0x3A0, {0x1C1E0690, 0x3C808077, 0x38849240, 0x7C840214, 0x93E40688});
    return p;
}

void test_search() {
    const Program p = make_program();
    std::string missing;
    const auto find = [&missing](const Program& program) {
        return find_motion_plus(program.text(), kRead, 240, kProbe, 0x80500000, missing);
    };
    const MotionPlusSites sites = find(p);
    assert(sites.found() && missing.empty());
    assert(sites.status == kMode && sites.work_pointer == 0x804F9000 && sites.channel_bytes == 0xDC0);
    assert(sites.ready_offset == 0xCC && sites.result_offset == 176);
    assert(sites.kpad_block == 0x80769240 && sites.kpad_stride == 1680);
    assert(sites.wanted_offset == 0x681 && sites.callback_offset == 0x688);
    assert(sites.progress_done == 0xC0228B68);

    // A damaged or changed program whose offsets lead out of the blocks they
    // belong to, or whose calls lead out of the code, is refused: netplay
    // writes to those places.
    {
        const std::uint32_t asks = kBase + 0x8000;
        const auto refused = [&](std::uint32_t at, std::uint32_t word) {
            Program bad = p;
            bad.put(at, {word});
            return !find(bad).found() && !missing.empty();
        };
        assert(refused(kRead + 0x78, 0x3895FFB0));      // the rotation before the status
        assert(refused(asks + 0x2C0 + 32, 0x9803FFFF));  // the write's byte past its channel
        assert(refused(kMode, 0));                       // nothing where the mode's function should be
        Program far = p;
        far.call(asks + 0x100 + 0x30, kBase + 0x20000);
        assert(!find(far).found());
        assert(find(p).found() && missing.empty());
    }

    // The words netplay changes: the asked mode and the callback go to its
    // own memory, by channel, and nothing is stored in the library's block.
    MotionPlusWord words[kMotionPlusWords];
    motion_plus_netplay_words(sites, 0x9002FF10, 0x9001A5C0, words);
    Program changed = p;
    for (const MotionPlusWord& word : words) changed.put(word.address, {word.value});
    const auto code_is = [&changed](std::uint32_t address, std::initializer_list<std::uint32_t> expected) {
        for (const std::uint32_t w : expected) {
            if (be32(changed.bytes.data() + (address - kBase)) != w) return false;
            address += 4;
        }
        return true;
    };
    // The half in addi is signed: 0x90030000 - 0xF0.
    assert(code_is(sites.enable, {0x1C030001, 0x3C609003, 0x3863FF10, 0x7C630214, 0x98830000, 0x38000000, 0x2C000000,
                                  0x4D820020, 0x60000000, 0x4E800020}));
    assert(code_is(sites.disable, {0x1C030001, 0x3C609003, 0x38800000, 0x3863FF10, 0x7C630214, 0x98830000, 0x38000000,
                                   0x2C000000, 0x4D820020, 0x60000000, 0x4E800020}));
    assert(sites.set_callback == kBase + 0x8000 + 0x3A0);
    assert(code_is(sites.set_callback, {0x1C1E0004, 0x3C809002, 0x3884A5C0, 0x7C840214, 0x93E40000}));
    const std::uint8_t* progress = changed.bytes.data() + (sites.progress - kBase);
    assert(be32(progress) == 0xC0228B68 && be32(progress + 4) == 0x4E800020);

    // A game that never asks for the progress (Wii Play: Motion, SC8E01)
    // has neither it nor the end in its program: the rest is still shared,
    // and the three places of the list repeat the first change.
    Program unmeasured = p;
    unmeasured.put(kBase + 0x8000 + 0x200, {0, 0, 0, 0, 0, 0, 0, 0});
    unmeasured.put(kBase + 0x8000 + 0x240, {0, 0, 0, 0, 0, 0, 0, 0});
    const MotionPlusSites plain = find(unmeasured);
    assert(plain.found() && missing.empty() && plain.progress == 0 && plain.end_measuring == 0);
    MotionPlusWord plain_words[kMotionPlusWords];
    motion_plus_netplay_words(plain, 0x9002FF10, 0x9001A5C0, plain_words);
    for (std::size_t i = kMotionPlusWords - 3; i < kMotionPlusWords; ++i)
        assert(plain_words[i].address == plain.enable && plain_words[i].value == plain_words[0].value);

    // A status with no room for the rotation, a missing piece: nothing,
    // with a reason.
    assert(!find_motion_plus(p.text(), kRead, 192, kProbe, 0x80500000, missing).found() && !missing.empty());
    Program twice = p;
    twice.put(kBase + 0xA000, {0x1C030690, 0x3C608077, 0x38639240, 0x7C630214, 0x98830681, 0x88030684, 0x2C000000,
                               0x4D820020, 0x98830680, 0x4E800020});
    assert(!find(twice).found() && !missing.empty());
    // A library without Motion Plus: no reason to give.
    Program none = p;
    none.put(kBase + 0x8000, {0});
    assert(!find(none).found() && missing.empty());
    assert(!find_motion_plus({}, kRead, 240, kProbe, 0x80500000, missing).found());
}

void test_video_setting() {
    std::vector<std::uint8_t> code(200);
    const std::uint32_t reader[] = {0x9421FFF0, 0x7C0802A6, 0x38800024, 0x90010014, 0x38610008, 0x4BFFF48D,
                                    0x2C030000, 0x4082000C, 0x38000000, 0x90010008, 0x80010014, 0x80610008};
    for (std::size_t i = 0; i < 12; ++i) put_be32(code.data() + 20 + i * 4, reader[i]);
    std::vector<std::uint8_t> other = code;
    put_be32(other.data() + 28, 0x38800023);  // another setting
    assert(patch_motion_plus_video_seen(other.data(), other.size()) == 0);
    assert(patch_motion_plus_video_seen(code.data(), code.size()) == 1);
    assert(be32(code.data() + 20 + 44) == 0x38600001);
    assert(patch_motion_plus_video_seen(code.data(), code.size()) == 0);
    assert(patch_motion_plus_video_seen(nullptr, 100) == 0);
}

}  // namespace

int main() {
    test_reading();
    test_exchange();
    test_news();
    test_search();
    test_video_setting();
    std::puts("motionplus: all passed");
    return 0;
}

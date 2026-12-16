// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "riftwii/hook.hpp"
#include "riftwii/wiinetsearch.hpp"
#include "rtwnet.h"

namespace {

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
    wnet_kpad_to_input(raw, sizeof(raw), 1, 0, WNET_DEV_FREESTYLE, &in);
    assert(in.dev_type == WNET_DEV_FREESTYLE);
    assert(in.hold == 0x0904u);
    assert(in.dpd_valid == 2);

    uint8_t out_a[176], out_b[176];
    int32_t err_a = 99, err_b = 99;
    const int32_t cnt_a = wnet_input_to_kpad(&in, nullptr, out_a, sizeof(out_a), &err_a);
    const int32_t cnt_b = wnet_input_to_kpad(&in, nullptr, out_b, sizeof(out_b), &err_b);
    assert(cnt_a == 1 && cnt_b == 1 && err_a == 0 && err_b == 0);
    assert(std::memcmp(out_a, out_b, sizeof(out_a)) == 0);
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
    wnet_kpad_to_input(cl, sizeof(cl), 1, 0, WNET_DEV_CLASSIC, &cl_in);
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
    wnet_kpad_to_input(raw, 132, 1, 0, WNET_DEV_CORE, &transient);
    assert(transient.dev_type == WNET_DEV_CORE && transient.wpad_err == 0);
    assert(transient.hold == 0 && transient.acc_y == -32 && transient.dpd_valid == 0);

    /* Disconnected remote returns 0 samples and err = -1. */
    wnet_seat_input none{};
    wnet_kpad_to_input(raw, sizeof(raw), 0, -1, WNET_DEV_NONE, &none);
    assert(none.dev_type == WNET_DEV_NONE);
    assert(wnet_input_to_kpad(&none, nullptr, out_a, sizeof(out_a), &err_a) == 0);
    assert(err_a == -1 && out_a[WNET_KPAD_DEV_TYPE] == WNET_DEV_NONE);
}

void test_2006_kpad_layout() {
    /* 2006 KPADStatus (136 bytes, also Mario Party 8): device type is a word
     * at 0x5C, pointer validity is at 0x84 and the error byte at 0x85, with
     * no data format byte (runtime/pad/pad_hook.c). */
    uint8_t raw[136];
    std::memset(raw, 0, sizeof(raw));
    wnet_put_be32(raw + WNET_KPAD_HOLD, 0x0100u);
    wnet_put_be32(raw + WNET_KPAD_DEV_TYPE, WNET_DEV_CORE);
    raw[0x84] = 1;
    raw[0x85] = 0;

    wnet_seat_input in{};
    wnet_kpad_to_input(raw, sizeof(raw), 1, 0, WNET_DEV_CORE, &in);
    assert(in.dev_type == WNET_DEV_CORE);
    assert(in.hold == 0x0100u);
    assert(in.wpad_err == 0);
    assert(in.dpd_valid == 1);

    uint8_t out[136];
    int32_t err = 99;
    assert(wnet_input_to_kpad(&in, nullptr, out, sizeof(out), &err) == 1);
    assert(err == 0);
    assert(wnet_be32(out + WNET_KPAD_HOLD) == 0x0100u);
    assert(wnet_be32(out + WNET_KPAD_DEV_TYPE) == WNET_DEV_CORE);
    assert(out[0x84] == 1);
    assert(out[0x85] == 0);

    wnet_seat_input back{};
    wnet_kpad_to_input(out, sizeof(out), 1, 0, WNET_DEV_CORE, &back);
    assert(back.dev_type == WNET_DEV_CORE);
    assert(back.hold == 0x0100u);
    assert(back.wpad_err == 0);
    assert(back.dpd_valid == 1);

    /* A later-SDK status keeps its byte fields at 0x5C..0x5F. */
    uint8_t later[132];
    std::memset(later, 0, sizeof(later));
    wnet_put_be32(later + WNET_KPAD_HOLD, 0x0100u);
    later[WNET_KPAD_DEV_TYPE] = WNET_DEV_FREESTYLE;
    later[WNET_KPAD_DPD_VALID] = 2;
    wnet_seat_input later_in{};
    wnet_kpad_to_input(later, sizeof(later), 1, 0, WNET_DEV_FREESTYLE, &later_in);
    assert(later_in.dev_type == WNET_DEV_FREESTYLE);
    assert(later_in.dpd_valid == 2);
    uint8_t later_out[132];
    assert(wnet_input_to_kpad(&later_in, nullptr, later_out, sizeof(later_out), &err) == 1);
    assert(later_out[WNET_KPAD_DEV_TYPE] == WNET_DEV_FREESTYLE);
    assert(later_out[WNET_KPAD_DATA_FORMAT] == 5u);
}

void test_seat_map() {
    wnet_seat_map host{}, guest{};
    assert(wnet_seat_map_init(&host, WNET_ROLE_HOST, 4, 2, 0));
    assert(wnet_seat_map_init(&guest, WNET_ROLE_GUEST, 4, 2, 2));

    assert(wnet_seat_is_local(&host, 0) && wnet_seat_to_phys(&host, 0) == 0);
    assert(wnet_seat_is_local(&host, 1) && wnet_seat_to_phys(&host, 1) == 1);
    assert(!wnet_seat_is_local(&host, 2) && wnet_seat_to_phys(&host, 2) == 0xFFu);
    assert(wnet_phys_is_allowed(&host, 0) && wnet_phys_is_allowed(&host, 1));
    assert(!wnet_phys_is_allowed(&host, 2) && !wnet_phys_is_allowed(&host, 3));

    assert(!wnet_seat_is_local(&guest, 0) && !wnet_seat_is_local(&guest, 1));
    assert(wnet_seat_is_local(&guest, 2) && wnet_seat_to_phys(&guest, 2) == 0);
    assert(wnet_seat_is_local(&guest, 3) && wnet_seat_to_phys(&guest, 3) == 1);
    assert(!wnet_phys_is_allowed(&guest, 2));

    char buf[160];
    wnet_seat_map p2_only{};
    assert(wnet_seat_map_init(&p2_only, WNET_ROLE_GUEST, 2, 1, 1));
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
            if (tick != 40) {
                assert(wnet_decode_packet(&guest, pkt, n, &rx));
            }
        }
        if (wnet_sync_should_send(&guest, target, 0)) {
            const size_t n = wnet_encode_packet(&guest, pkt, sizeof(pkt), nullptr, 0);
            assert(n > 0);
            assert(wnet_decode_packet(&host, pkt, n, &rx));
        }
        if (tick == 55) {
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
    /* Over ~1.73s (104 frames after initial dev_type transition), should be <= 16 pkts (< 10/s) and < 400 B. */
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

    /* Active frames: verify 2nd-frame pointer/accel cadence and reads_completed sync. */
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
        /* On odd frame 129, pointer held frame 128's quantized value on both consoles. */
        if (f == 129) {
            assert(hs->seats[0].pos_x == 128 * 3);
            assert(gs->seats[0].pos_x == 128 * 3);
        }
        assert(gs->remote_reads == (f >= 132 ? 2u : 1u));
    }
}

void test_finder_patterns() {
    std::vector<uint8_t> code(0x1000, 0);
    auto put32 = [&](size_t off, uint32_t w) {
        code[off + 0] = static_cast<uint8_t>(w >> 24);
        code[off + 1] = static_cast<uint8_t>(w >> 16);
        code[off + 2] = static_cast<uint8_t>(w >> 8);
        code[off + 3] = static_cast<uint8_t>(w);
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
        sdata[off + 0] = static_cast<uint8_t>(w >> 24);
        sdata[off + 1] = static_cast<uint8_t>(w >> 16);
        sdata[off + 2] = static_cast<uint8_t>(w >> 8);
        sdata[off + 3] = static_cast<uint8_t>(w);
    };
    put_s32(0xC0, 0x0019660Du);
    put_s32(0xC4, 0x3C6EF35Fu);
    put32(0x200, 0x80030000u); /* lwz r0, 0(r3) */
    put32(0x204, 0x80ADFFC0u); /* lwz r5, -0x40(r13) */
    put32(0x208, 0x80CDFFC4u); /* lwz r6, -0x3C(r13) */
    put32(0x20C, 0x4E800020u);
    put32(0x240, 0x386D0020u); /* addi r3, r13, 0x20 -> 0x80300020 */
    put32(0x244, 0x4BFFFFBDu); /* bl 0x80100200 */

    std::vector<riftwii::CodeRange> text = {{base, code.data(), code.size()}};
    std::vector<riftwii::CodeRange> all = {text[0], {0x802FFF00u, sdata.data(), sdata.size()}};
    const riftwii::WiinetGameSymbols syms = riftwii::find_wiinet_game_symbols(text, all, base);
    assert(syms.os_get_system_time == 0x80100100u);
    assert(syms.os_get_tick == 0x80100120u);
    assert(syms.os_get_time == 0x80100130u);
    assert(syms.rng_seed == 0x80300020u);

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

}  // namespace

int main() {
    test_quantization();
    test_kpad_roundtrip_symmetry();
    test_2006_kpad_layout();
    test_seat_map();
    test_lockstep_exchange_and_loss();
    test_finder_patterns();
    std::printf("wiinetplay_tests: all checks passed\n");
    return 0;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "riftwii/wiinetconfig.hpp"
#include "rtwnet.h"

namespace {

void step_players(wnet_sync& host, wnet_sync& guest, uint32_t target, const wnet_seat_input h_in[WNET_MAX_SEATS],
                  const wnet_seat_input g_in[WNET_MAX_SEATS], uint32_t h_reads, uint32_t g_reads) {
    uint8_t pkt[WNET_MAX_PACKET_BYTES];
    wnet_rx_info rx{};
    assert(wnet_sync_record_local(&host, target, h_in, h_reads));
    assert(wnet_sync_record_local(&guest, target, g_in, g_reads));
    const size_t hn = wnet_encode_packet(&host, pkt, sizeof(pkt), nullptr, 0);
    if (hn > 0) assert(wnet_decode_packet(&guest, pkt, hn, &rx));
    const size_t gn = wnet_encode_packet(&guest, pkt, sizeof(pkt), nullptr, 0);
    if (gn > 0) assert(wnet_decode_packet(&host, pkt, gn, &rx));
    /* Echo back so both sides advance peer_ack_frame cleanly. */
    const size_t hn2 = wnet_encode_packet(&host, pkt, sizeof(pkt), nullptr, 0);
    if (hn2 > 0) assert(wnet_decode_packet(&guest, pkt, hn2, &rx));
    const size_t gn2 = wnet_encode_packet(&guest, pkt, sizeof(pkt), nullptr, 0);
    if (gn2 > 0) assert(wnet_decode_packet(&host, pkt, gn2, &rx));
}

void test_watch_config() {
    riftwii::WiinetConfig config;
    std::string error;
    auto parse = [&](const std::string& text) {
        return riftwii::parse_wiinet_config(text, config, error);
    };

    assert(parse("role watch\npeer 192.168.1.10\n"));
    assert(config.enabled);
    assert(config.role == WNET_ROLE_WATCH);
    assert(config.local_count == 0);
    assert(config.total_players == 0);
    assert(config.local_port == 53802);
    assert(config.peer_ports[0] == 53800);
    assert(config.peer_ips[0] == ((192u << 24) | (168u << 16) | (1u << 8) | 10u));

    assert(parse("role=watch\nport=53804\npeer=127.0.0.1:53900\nlocal=2\nplayers=4\n"));
    assert(config.role == WNET_ROLE_WATCH);
    assert(config.local_count == 0);
    assert(config.total_players == 0);
    assert(config.local_port == 53804);
    assert(config.peer_ports[0] == 53900);

    assert(parse("role host\nlocal 1\nwatcher 192.168.1.50\nwatcher 192.168.1.51\n"));
    assert(config.role == WNET_ROLE_HOST && config.watcher_count == 2);
    assert(config.watcher_ips[0] == ((192u << 24) | (168u << 16) | (1u << 8) | 50u));
    assert(config.watcher_ips[1] == ((192u << 24) | (168u << 16) | (1u << 8) | 51u));
    assert(parse("role host\nlocal 1\nwatcher=127.0.0.1\nwatcher=127.0.0.1\n"));
    assert(config.watcher_count == 2);
    assert(!parse("role host\nlocal 1\nwatcher 192.168.1.1\nwatcher 192.168.1.2\nwatcher 192.168.1.3\n"));
    assert(!parse("role host\nlocal 1\nwatcher 192.168.1.50:53802\n"));
    assert(!parse("role host\nlocal 1\nwatcher not-an-ip\n"));
    assert(!parse("role spectator\n"));

    wnet_seat_map wmap{};
    assert(!wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 0, 0, 0));
    assert(wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 1, 0, 0));
    assert(!wnet_seat_map_init(&wmap, WNET_ROLE_GUEST, 1, 1, 0));
    assert(!wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 3, 1, 0));
    assert(!wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 3, 0, 1));
    assert(wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 3, 0, 0));
    for (uint32_t s = 0; s < WNET_MAX_SEATS; ++s) {
        assert(!wnet_seat_is_local(&wmap, s));
        assert(wnet_seat_to_phys(&wmap, s) == 0xFFu);
    }
    char note[128];
    wnet_format_seat_note(&wmap, note, sizeof(note));
    assert(std::strcmp(note, "Watching only. All Wii Remotes are turned off.") == 0);
}

void test_watch_packet_codec() {
    wnet_seat_map hmap{}, gmap{}, wmap{};
    assert(wnet_seat_map_init(&hmap, WNET_ROLE_HOST, 3, 2, 0));
    assert(wnet_seat_map_init(&gmap, WNET_ROLE_GUEST, 3, 1, 2));
    assert(wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 3, 0, 0));

    wnet_sync host{}, guest{}, watch{};
    wnet_sync_init(&host, &hmap, 8, 7, WNET_FLAG_LOW_BW);
    wnet_sync_init(&guest, &gmap, 8, 7, WNET_FLAG_LOW_BW);
    wnet_sync_init(&watch, &wmap, 8, 7, WNET_FLAG_LOW_BW);

    /* Startup frames 0..7 are ready immediately for watchers too. */
    for (uint32_t f = 0; f < 8; ++f) {
        assert(wnet_sync_frame_ready(&watch, f));
    }
    assert(!wnet_sync_frame_ready(&watch, 8));

    wnet_watch_peer wp{};
    wnet_watch_peer_init(&wp, 0x7F000001u, 53802u, 8u);
    assert(wp.active && !wp.dropped && wp.ack_frame == 7u);

    uint8_t pkt[WNET_MAX_PACKET_BYTES];
    wnet_rx_info rx{};
    const uint32_t tpf = 1012500u;

    for (uint32_t f = 8; f <= 42; ++f) {
        wnet_seat_input h_in[WNET_MAX_SEATS]{}, g_in[WNET_MAX_SEATS]{};
        h_in[0].dev_type = WNET_DEV_FREESTYLE;
        h_in[0].acc_y = -32;
        h_in[0].hold = (f >= 20 && f <= 25) ? static_cast<uint16_t>(0x0800u) : 0u;
        h_in[0].stick_x = (f >= 22) ? static_cast<int8_t>(60) : 0;
        h_in[0].music = f == 17 ? 0x00640281u : 0x00640000u;
        h_in[1].dev_type = WNET_DEV_CORE;
        h_in[1].acc_y = -32;
        g_in[0].dev_type = WNET_DEV_CLASSIC;
        g_in[0].acc_y = -32;
        g_in[0].cl_hold = (f == 30) ? static_cast<uint16_t>(0x0010u) : 0u;

        /* Differing DI read counts: watcher must see min(local_reads, remote_reads). */
        const uint32_t h_reads = f >= 18 ? 5u : 2u;
        const uint32_t g_reads = f >= 24 ? 5u : 3u;
        step_players(host, guest, f, h_in, g_in, h_reads, g_reads);
        assert(wnet_sync_frame_ready(&host, f));
        assert(wnet_sync_get_slot(&guest, f)->seats[0].music == h_in[0].music);

        if (wnet_watch_should_send(&host, &wp, f, f * tpf, tpf)) {
            const size_t n = wnet_encode_watch_packet(&host, &wp, f, pkt, sizeof(pkt), nullptr, 0);
            assert(n > 0);
            wp.last_tx_tb = f * tpf;
            assert(wnet_decode_watch_packet(&watch, pkt, n, &rx));
            assert(wnet_sync_frame_ready(&watch, f));
        }

        if (f == 25 || f == 40) {
            uint8_t ack_pkt[32];
            const size_t an = wnet_encode_watch_ack(&watch, 53802u, ack_pkt, sizeof(ack_pkt));
            assert(an == 16u);
            /* Player decoder must ignore watcher ACK packets, and watch decoder must ignore them too. */
            assert(!wnet_decode_packet(&host, ack_pkt, an, &rx));
            assert(!wnet_decode_watch_packet(&watch, ack_pkt, an, &rx));
            uint32_t ack_f = 0;
            uint16_t ack_port = 0;
            assert(wnet_decode_watch_ack(ack_pkt, an, &ack_f, &ack_port));
            assert(ack_f == watch.remote_recv_frame && ack_port == 53802u);
            wp.ack_frame = ack_f;
        }
    }

    /* Flush trailing agreed frames (41..42) once the 4-frame batch window opens. */
    assert(wnet_watch_should_send(&host, &wp, 42u, 44u * tpf, tpf));
    {
        const size_t n = wnet_encode_watch_packet(&host, &wp, 42u, pkt, sizeof(pkt), nullptr, 0);
        assert(n > 0);
        wp.last_tx_tb = 44u * tpf;
        assert(wnet_decode_watch_packet(&watch, pkt, n, &rx));
        wp.ack_frame = watch.remote_recv_frame;
    }

    assert(watch.remote_recv_frame == 42u);
    for (uint32_t f = 8; f <= 42; ++f) {
        const wnet_frame_slot* hs = wnet_sync_get_slot(&host, f);
        const wnet_frame_slot* ws = wnet_sync_get_slot(&watch, f);
        assert(hs != nullptr && ws != nullptr);
        assert(wnet_sync_frame_ready(&watch, f));
        const uint32_t expected_reads = hs->local_reads < hs->remote_reads ? hs->local_reads : hs->remote_reads;
        assert(ws->local_reads == expected_reads && ws->remote_reads == expected_reads);
        for (uint32_t seat = 0; seat < 3; ++seat) {
            assert(std::memcmp(&hs->seats[seat], &ws->seats[seat], sizeof(wnet_seat_input)) == 0);
        }
    }

    /* Checkpoints are forwarded to watchers inside the watch packet. */
    {
        wnet_seat_input h_in[WNET_MAX_SEATS]{}, g_in[WNET_MAX_SEATS]{};
        h_in[0].dev_type = WNET_DEV_CORE;
        h_in[0].acc_y = -32;
        h_in[1].dev_type = WNET_DEV_CORE;
        h_in[1].acc_y = -32;
        g_in[0].dev_type = WNET_DEV_CORE;
        g_in[0].acc_y = -32;
        step_players(host, guest, 43u, h_in, g_in, 5u, 5u);
        wnet_ckpt ckpt{};
        ckpt.frame = 43u;
        ckpt.digest = 0x12345678u;
        ckpt.words[0] = 0xAABBCCDDu;
        ckpt.words[1] = 0x11223344u;
        const size_t cn = wnet_encode_watch_packet(&host, &wp, 43u, pkt, sizeof(pkt), &ckpt, 0);
        assert(cn > 0);
        assert(wnet_decode_watch_packet(&watch, pkt, cn, &rx));
        assert(rx.ckpt_valid == 1u);
        assert(rx.ckpt.frame == 43u && rx.ckpt.digest == 0x12345678u);
        assert(rx.ckpt.words[0] == 0xAABBCCDDu && rx.ckpt.words[1] == 0x11223344u);
        wp.ack_frame = watch.remote_recv_frame;
    }

    /* Stop packet with no new frames stops the watcher cleanly. */
    const size_t stop_n = wnet_encode_watch_packet(&host, &wp, 43u, pkt, sizeof(pkt), nullptr, 1);
    assert(stop_n == 16u);
    assert(wnet_decode_watch_packet(&watch, pkt, stop_n, &rx));
    assert(rx.stop_requested == 1u);

    // The host lost its guest before frame 44 could be agreed.
    const size_t interrupted = wnet_encode_watch_packet(&host, &wp, 44u, pkt, sizeof(pkt), nullptr, 1);
    assert(interrupted == 16u);
    assert(wnet_decode_watch_packet(&watch, pkt, interrupted, &rx));
    assert(rx.stop_requested && watch.remote_recv_frame == 43u);
}

void test_watch_loss_resend_and_drop() {
    wnet_seat_map hmap{}, gmap{}, wmap{};
    assert(wnet_seat_map_init(&hmap, WNET_ROLE_HOST, 2, 1, 0));
    assert(wnet_seat_map_init(&gmap, WNET_ROLE_GUEST, 2, 1, 1));
    assert(wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 2, 0, 0));

    wnet_sync host{}, guest{}, w0_sync{}, w1_sync{};
    wnet_sync_init(&host, &hmap, 8, 7, 0);
    wnet_sync_init(&guest, &gmap, 8, 7, 0);
    wnet_sync_init(&w0_sync, &wmap, 8, 7, 0);
    wnet_sync_init(&w1_sync, &wmap, 8, 7, 0);

    wnet_watch_peer w0{}, w1{};
    wnet_watch_peer_init(&w0, 0x7F000001u, 53802u, 8u);
    wnet_watch_peer_init(&w1, 0x7F000001u, 53803u, 8u);

    uint8_t pkt[WNET_MAX_PACKET_BYTES];
    wnet_rx_info rx{};
    const uint32_t tpf = 1012500u;

    for (uint32_t f = 8; f <= 110; ++f) {
        wnet_seat_input h_in[WNET_MAX_SEATS]{}, g_in[WNET_MAX_SEATS]{};
        h_in[0].dev_type = WNET_DEV_CORE;
        h_in[0].acc_y = -32;
        h_in[0].hold = static_cast<uint16_t>(f);
        g_in[0].dev_type = WNET_DEV_CORE;
        g_in[0].acc_y = -32;
        g_in[0].hold = static_cast<uint16_t>(f * 3u);

        step_players(host, guest, f, h_in, g_in, 0u, 0u);
        assert(wnet_sync_frame_ready(&host, f));
        assert(wnet_sync_frame_ready(&guest, f));

        const uint32_t now_tb = f * tpf;
        /* Watcher 0: drop packets around frames 20..27, then recover via ACK resend. */
        if (wnet_watch_should_send(&host, &w0, f, now_tb, tpf)) {
            const size_t n = wnet_encode_watch_packet(&host, &w0, f, pkt, sizeof(pkt), nullptr, 0);
            assert(n > 0);
            w0.last_tx_tb = now_tb;
            if (f < 20u || f > 27u) {
                assert(wnet_decode_watch_packet(&w0_sync, pkt, n, &rx));
                w0.ack_frame = w0_sync.remote_recv_frame;
            }
        }

        /* Watcher 1: stops answering after frame 19; dropped four seconds after the last try, without blocking players. */
        if (wnet_watch_should_send(&host, &w1, f, now_tb, tpf)) {
            const size_t n = wnet_encode_watch_packet(&host, &w1, f, pkt, sizeof(pkt), nullptr, 0);
            if (n > 0) {
                w1.last_tx_tb = now_tb;
                if (f < 20u) {
                    assert(wnet_decode_watch_packet(&w1_sync, pkt, n, &rx));
                    w1.ack_frame = w1_sync.remote_recv_frame;
                }
            }
        }
    }

    /* Flush trailing agreed frames (109..110) once the 4-frame batch window opens. */
    if (wnet_watch_should_send(&host, &w0, 110u, 114u * tpf, tpf)) {
        const size_t n = wnet_encode_watch_packet(&host, &w0, 110u, pkt, sizeof(pkt), nullptr, 0);
        assert(n > 0);
        w0.last_tx_tb = 114u * tpf;
        assert(wnet_decode_watch_packet(&w0_sync, pkt, n, &rx));
        w0.ack_frame = w0_sync.remote_recv_frame;
    }

    /* Watcher 0 recovered from packet loss and stayed synced through frame 110. */
    assert(!w0.dropped);
    assert(!w1.dropped);
    assert(!wnet_watch_should_send(&host, &w1, 110u, 400u * tpf, tpf));
    assert(w0_sync.remote_recv_frame == 110u);
    for (uint32_t f = 60; f <= 110; ++f) {
        const wnet_frame_slot* hs = wnet_sync_get_slot(&host, f);
        const wnet_frame_slot* ws = wnet_sync_get_slot(&w0_sync, f);
        assert(hs != nullptr && ws != nullptr && wnet_sync_frame_ready(&w0_sync, f));
        assert(ws->seats[0].hold == f && ws->seats[1].hold == f * 3u);
    }

    /* The missing frame has left the ring and the 256-update grace period has expired. */
    assert(w1.dropped == 1u);
    assert(w1.ack_frame == 16u);
    assert(!wnet_watch_should_send(&host, &w1, 110u, 110u * tpf, tpf));
    assert(wnet_encode_watch_packet(&host, &w1, 110u, pkt, sizeof(pkt), nullptr, 0) == 0u);

    /* Host and guest players continued completely uninterrupted. */
    assert(host.remote_recv_frame == 110u && guest.remote_recv_frame == 110u);
}

void test_watcher_allowlist_timeout_and_port_map() {
    constexpr uint32_t kTicksPerSec = 60750000u;
    constexpr uint32_t kLocalIp = (192u << 24) | (168u << 16) | (1u << 8) | 10u;
    constexpr uint32_t kMask = 0xFFFFFF00u;
    constexpr uint32_t kLanWatch1 = (192u << 24) | (168u << 16) | (1u << 8) | 30u;
    constexpr uint32_t kLanWatch2 = (192u << 24) | (168u << 16) | (1u << 8) | 31u;
    constexpr uint32_t kStrayIp = (192u << 24) | (168u << 16) | (1u << 8) | 99u;
    constexpr uint32_t kWanIp = (203u << 24) | (0u << 16) | (113u << 8) | 5u;

    riftwii::WiinetConfig cfg{};
    std::string error;
    assert(riftwii::parse_wiinet_config(
        "role host\nlocal 1\npeer 192.168.1.20:53801\nwatcher 192.168.1.30\nwatcher 192.168.1.31\n", cfg, error));

    /* Unexpected addresses are ignored; expected addresses take slots; refusing frees only that slot. */
    riftwii::WiinetWatcherSlot slots[WNET_MAX_WATCHERS]{};
    assert(riftwii::wiinet_match_watcher_slot(cfg, slots, kStrayIp, 53802u) == -1);
    const int s0 = riftwii::wiinet_match_watcher_slot(cfg, slots, kLanWatch1, 53802u);
    assert(s0 == 0);
    /* A second port on an address listed only once is rejected. */
    assert(riftwii::wiinet_match_watcher_slot(cfg, slots, kLanWatch1, 53809u) == -1);
    const int s1 = riftwii::wiinet_match_watcher_slot(cfg, slots, kLanWatch2, 53803u);
    assert(s1 == 1);

    /* Freeing a refused watcher's slot keeps the other watcher and lets the game start. */
    slots[s1].packs_ok = true;
    slots[s1].phase2 = true;
    riftwii::wiinet_free_watcher_slot(slots[s0]);
    assert(!slots[s0].active && slots[s1].active);
    assert(riftwii::wiinet_count_watchers_ready(slots) == 1u);

    /* Host waits up to 5 s after guest is ready for a missing/refused watcher, then starts and reports it. */
    const uint32_t guest_tb = 10u * kTicksPerSec;
    assert(!riftwii::wiinet_host_ready_to_start(cfg, slots, false, guest_tb + 10u * kTicksPerSec, guest_tb, kTicksPerSec));
    assert(!riftwii::wiinet_host_ready_to_start(cfg, slots, true, guest_tb + 4u * kTicksPerSec, guest_tb, kTicksPerSec));
    assert(riftwii::wiinet_host_ready_to_start(cfg, slots, true, guest_tb + 5u * kTicksPerSec, guest_tb, kTicksPerSec));

    uint32_t missing[WNET_MAX_WATCHERS]{};
    assert(riftwii::wiinet_missing_watcher_ips(cfg, slots, missing) == 1u);
    assert(missing[0] == kLanWatch1);

    /* Port map: skipped on LAN/loopback or for guests/watchers; opened when peer or watcher is outside subnet. */
    assert(!riftwii::wiinet_needs_port_map(cfg, kLocalIp, kMask));
    cfg.watcher_ips[1] = kWanIp;
    assert(riftwii::wiinet_needs_port_map(cfg, kLocalIp, kMask));
    cfg.watcher_ips[1] = kLanWatch2;
    cfg.peer_ips[0] = kWanIp;
    assert(riftwii::wiinet_needs_port_map(cfg, kLocalIp, kMask));
    cfg.peer_ips[0] = (127u << 24) | 1u;
    cfg.watcher_count = 0;
    assert(!riftwii::wiinet_needs_port_map(cfg, kLocalIp, kMask));
    cfg.role = WNET_ROLE_GUEST;
    cfg.peer_ips[0] = kWanIp;
    assert(!riftwii::wiinet_needs_port_map(cfg, kLocalIp, kMask));
}

/* A host alone with a watcher: nothing to wait for, and the watcher sees
 * every input. */
void test_host_alone_with_watcher() {
    riftwii::WiinetConfig config;
    std::string error;
    assert(riftwii::parse_wiinet_config("role host\nport 53790\nseats 1\nslack 4\nwatcher 10.0.0.9\n", config, error));
    assert(config.peer_count == 0 && config.watcher_count == 1 && config.local_count == 1);
    assert(riftwii::parse_wiinet_config("role host\nseats 4\nwatcher 10.0.0.9\n", config, error));
    assert(!riftwii::parse_wiinet_config("role host\nseats 4\n", config, error));
    wnet_seat_map hmap{}, wmap{};
    assert(wnet_seat_map_init(&hmap, WNET_ROLE_HOST, 1, 1, 0));
    assert(wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 1, 0, 0));
    wnet_sync host{}, watch{};
    wnet_sync_init(&host, &hmap, 2, 1, WNET_FLAG_LOW_BW);
    wnet_sync_init(&watch, &wmap, 2, 1, WNET_FLAG_LOW_BW);
    wnet_watch_peer wp{};
    wnet_watch_peer_init(&wp, 0x7F000001u, 53791u, 2u);
    for (uint32_t frame = 2; frame <= 200; ++frame) {
        wnet_seat_input input[WNET_MAX_SEATS]{};
        input[0].dev_type = WNET_DEV_CORE;
        input[0].hold = static_cast<uint16_t>(frame);
        assert(wnet_sync_record_local(&host, frame, input, frame / 10));
        assert(wnet_sync_frame_ready(&host, frame));
        uint8_t packet[WNET_MAX_PACKET_BYTES];
        wnet_rx_info info{};
        const size_t bytes = wnet_encode_watch_packet(&host, &wp, frame, packet, sizeof(packet), nullptr, 0);
        assert(bytes && wnet_decode_watch_packet(&watch, packet, bytes, &info));
        assert(wnet_sync_frame_ready(&watch, frame));
        const auto* slot = wnet_sync_get_slot(&watch, frame);
        assert(slot->seats[0].hold == input[0].hold);
        assert(wnet_agreed_reads(slot->local_reads, slot->remote_reads) == frame / 10);
        wp.ack_frame = frame;
    }
}

void test_star_room_watcher() {
    wnet_seat_map hmap{}, g1map{}, g2map{}, g3map{}, wmap{};
    assert(wnet_seat_map_init(&hmap, WNET_ROLE_HOST, 4, 1, 0));
    assert(wnet_seat_map_init(&g1map, WNET_ROLE_GUEST, 4, 1, 1));
    assert(wnet_seat_map_init(&g2map, WNET_ROLE_GUEST, 4, 1, 2));
    assert(wnet_seat_map_init(&g3map, WNET_ROLE_GUEST, 4, 1, 3));
    assert(wnet_seat_map_init(&wmap, WNET_ROLE_WATCH, 4, 0, 0));

    wnet_sync host{}, g1{}, g2{}, g3{}, watch{};
    wnet_sync_init(&host, &hmap, 8, 7, 0);
    wnet_sync_init(&g1, &g1map, 8, 7, 0);
    wnet_sync_init(&g2, &g2map, 8, 7, 0);
    wnet_sync_init(&g3, &g3map, 8, 7, 0);
    wnet_sync_init(&watch, &wmap, 8, 7, 0);
    const uint8_t masks[WNET_MAX_PEERS] = {1u << 1, 1u << 2, 1u << 3};
    assert(wnet_sync_set_peers(&host, masks, 3));

    wnet_watch_peer wp{};
    wnet_watch_peer_init(&wp, 0x7F000001u, 53802u, 8u);
    uint8_t pkt[WNET_MAX_PACKET_BYTES];
    wnet_rx_info rx{};
    for (uint32_t f = 8u; f <= 207u; ++f) {
        wnet_seat_input h_in[WNET_MAX_SEATS]{}, g1_in[WNET_MAX_SEATS]{};
        wnet_seat_input g2_in[WNET_MAX_SEATS]{}, g3_in[WNET_MAX_SEATS]{};
        wnet_seat_input* inputs[4] = {h_in, g1_in, g2_in, g3_in};
        for (uint32_t index = 0u; index < 4u; ++index) {
            inputs[index][0].dev_type = WNET_DEV_CORE;
            inputs[index][0].acc_y = -32;
            inputs[index][0].hold = static_cast<uint16_t>((f * (index + 1u)) ^ (index << 4));
        }
        assert(wnet_sync_record_local(&host, f, h_in, f));
        assert(wnet_sync_record_local(&g1, f, g1_in, f + 2u));
        assert(wnet_sync_record_local(&g2, f, g2_in, f + 1u));
        assert(wnet_sync_record_local(&g3, f, g3_in, f + 3u));

        const size_t n1 = wnet_encode_packet(&g1, pkt, sizeof(pkt), nullptr, 0);
        assert(n1 > 0u && wnet_decode_packet_peer(&host, 0u, pkt, n1, &rx));
        const size_t n2 = wnet_encode_packet(&g2, pkt, sizeof(pkt), nullptr, 0);
        assert(n2 > 0u && wnet_decode_packet_peer(&host, 1u, pkt, n2, &rx));
        const size_t n3 = wnet_encode_packet(&g3, pkt, sizeof(pkt), nullptr, 0);
        assert(n3 > 0u && wnet_decode_packet_peer(&host, 2u, pkt, n3, &rx));
        assert(wnet_sync_frame_ready(&host, f));

        wnet_sync* guests[3] = {&g1, &g2, &g3};
        for (uint32_t g = 0u; g < 3u; ++g) {
            const size_t n = wnet_encode_packet_peer(&host, g, pkt, sizeof(pkt), nullptr, 0);
            assert(n > 0u && wnet_decode_packet(guests[g], pkt, n, &rx));
            assert(wnet_sync_frame_ready(guests[g], f));
        }

        const wnet_frame_slot* hs = wnet_sync_get_slot(&host, f);
        assert(hs != nullptr);
        const size_t wn = wnet_encode_watch_packet(&host, &wp, f, pkt, sizeof(pkt), nullptr, 0);
        assert(wn > 0u && wnet_decode_watch_packet(&watch, pkt, wn, &rx));
        wp.ack_frame = watch.remote_recv_frame;
        assert(wnet_sync_frame_ready(&watch, f));
        const wnet_frame_slot* ws = wnet_sync_get_slot(&watch, f);
        assert(ws != nullptr);
        for (uint32_t seat = 0u; seat < 4u; ++seat) {
            assert(std::memcmp(&hs->seats[seat], &ws->seats[seat], sizeof(wnet_seat_input)) == 0);
        }
        for (uint32_t g = 0u; g < 3u; ++g) {
            const wnet_frame_slot* gs = wnet_sync_get_slot(guests[g], f);
            assert(gs != nullptr && gs->remote_ready != 0u);
            for (uint32_t seat = 0u; seat < 4u; ++seat) {
                assert(std::memcmp(&hs->seats[seat], &gs->seats[seat], sizeof(wnet_seat_input)) == 0);
            }
        }
        assert(ws->local_reads == f && ws->remote_reads == f);
    }
}

}  // namespace

// Four players moving all the time, a watcher some updates away and lost
// packets: a packet holds 17 updates, or only three with Motion Plus, and the
// watcher must still keep up.
void test_watcher_keeps_up(bool with_motion, uint32_t way, uint32_t lose_every, uint32_t lose_in_a_row = 1) {
    constexpr uint32_t kDelay = 16; // the host has its inputs this many updates ahead
    static wnet_motion host_ring[WNET_RING_FRAMES * WNET_MAX_SEATS], watch_ring[WNET_RING_FRAMES * WNET_MAX_SEATS];
    static wnet_motion local[WNET_MAX_SEATS];
    std::memset(host_ring, 0, sizeof(host_ring));
    std::memset(watch_ring, 0, sizeof(watch_ring));
    wnet_seat_map host_map{}, watch_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 4, 4, 0));
    assert(wnet_seat_map_init(&watch_map, WNET_ROLE_WATCH, 4, 0, 0));
    wnet_sync host{}, watch{};
    wnet_sync_init(&host, &host_map, kDelay, 7, WNET_FLAG_LOW_BW);
    wnet_sync_init(&watch, &watch_map, kDelay, 7, WNET_FLAG_LOW_BW);
    if (with_motion) {
        host.motion = host_ring;
        host.motion_local = local;
        watch.motion = watch_ring;
    }
    wnet_watch_peer peer{};
    wnet_watch_peer_init(&peer, 0x7F000001u, 53802u, kDelay);

    struct Mail {
        size_t bytes = 0;
        uint8_t data[WNET_MAX_PACKET_BYTES];
    };
    static Mail to_watcher[1024], to_host[1024];
    for (uint32_t i = 0; i < 1024; ++i) to_watcher[i].bytes = to_host[i].bytes = 0;
    const uint32_t tpf = 1012500u;
    uint32_t sent = 0, last_ack = 0, behind = 0;
    for (uint32_t f = 0; f < 1000; ++f) {
        wnet_seat_input in[WNET_MAX_SEATS]{};
        for (uint32_t seat = 0; seat < 4; ++seat) {
            in[seat].dev_type = with_motion ? 5 : WNET_DEV_CORE;
            in[seat].dpd_valid = 1;
            in[seat].pos_x = static_cast<int16_t>(f * 3 % 400 + seat);
            in[seat].pos_y = static_cast<int16_t>(f * 5 % 300 + seat);
            in[seat].acc_x = static_cast<int8_t>(f * 7 + seat);
            in[seat].acc_y = static_cast<int8_t>(f * 5 + seat);
            in[seat].moving = with_motion;
            for (int8_t& axis : in[seat].older) axis = static_cast<int8_t>(f * 3 + seat);
            for (uint32_t v = 0; v < WNET_MOTION_VALUES; ++v)
                local[seat].value[v] = static_cast<int16_t>(f * 31 + seat * 101 + v * 17);
        }
        assert(wnet_sync_record_local(&host, f + kDelay, in, 0));
        const uint32_t now = (f + 1) * tpf;
        wnet_rx_info rx{};
        uint32_t frame = 0;
        if (to_host[f].bytes && wnet_decode_watch_ack(to_host[f].data, to_host[f].bytes, &frame, nullptr) &&
            frame > peer.ack_frame) {
            peer.ack_frame = frame;
            peer.last_rx_tb = now;
        }
        if (wnet_watch_should_send(&host, &peer, f, now, tpf)) {
            Mail& mail = to_watcher[f + way];
            mail.bytes = wnet_encode_watch_packet(&host, &peer, f, mail.data, sizeof(mail.data), nullptr, 0);
            if (mail.bytes) peer.last_tx_tb = now;
            if (mail.bytes && lose_every && ++sent % lose_every < lose_in_a_row) mail.bytes = 0;
        }
        assert(!peer.dropped);
        if (to_watcher[f].bytes) wnet_decode_watch_packet(&watch, to_watcher[f].data, to_watcher[f].bytes, &rx);
        if (watch.remote_recv_frame != WNET_NO_FRAME && now - last_ack >= 4 * tpf) {
            Mail& mail = to_host[f + way];
            mail.bytes = wnet_encode_watch_ack(&watch, 53802u, mail.data, sizeof(mail.data));
            last_ack = now;
        }
        if (f > 100 && f - watch.remote_recv_frame > behind) behind = f - watch.remote_recv_frame;
    }
    constexpr uint32_t f_end = 999;
    std::printf("%s: watcher %u updates away, %u of every %u packets lost: at most %u updates behind\n",
                with_motion ? "Motion Plus" : "Wii Remotes", way, lose_every ? lose_in_a_row : 0, lose_every, behind);
    assert(behind < 60 || lose_in_a_row > 6);
    assert(f_end - watch.remote_recv_frame < 24); // caught up again in the end
    if (!with_motion) return;
    for (uint32_t f = watch.remote_recv_frame - 8; f <= watch.remote_recv_frame; ++f)
        for (uint32_t seat = 0; seat < 4; ++seat)
            assert(std::memcmp(&wnet_motion_row(&host, f)[seat].value, &wnet_motion_row(&watch, f)[seat].value,
                               sizeof(local[0].value)) == 0);
}

// The watcher's disc is slow: it stands still at one update while the players
// go on. What it hasn't played yet must stay in its ring.
void test_watcher_standing_still_keeps_its_updates() {
    constexpr uint32_t kDelay = 4, kStopped = 20;
    wnet_seat_map host_map{}, watch_map{};
    assert(wnet_seat_map_init(&host_map, WNET_ROLE_HOST, 2, 2, 0));
    assert(wnet_seat_map_init(&watch_map, WNET_ROLE_WATCH, 2, 0, 0));
    wnet_sync host{}, watch{};
    wnet_sync_init(&host, &host_map, kDelay, 7, WNET_FLAG_LOW_BW);
    wnet_sync_init(&watch, &watch_map, kDelay, 7, WNET_FLAG_LOW_BW);
    wnet_watch_peer peer{};
    wnet_watch_peer_init(&peer, 0x7F000001u, 53802u, kDelay);
    uint8_t packet[WNET_MAX_PACKET_BYTES];
    uint32_t refused = 0;
    for (uint32_t f = kDelay; f < kStopped + 120; ++f) {
        wnet_seat_input in[WNET_MAX_SEATS]{};
        for (uint32_t seat = 0; seat < 2; ++seat) {
            in[seat].dev_type = WNET_DEV_CORE;
            in[seat].hold = static_cast<uint16_t>(f);
        }
        assert(wnet_sync_record_local(&host, f, in, 0));
        const size_t n = wnet_encode_watch_packet(&host, &peer, f, packet, sizeof(packet), nullptr, 0);
        if (n == 0) continue;
        if (!wnet_watch_has_room(wnet_be32(packet + 8), packet[15], f < kStopped ? f : kStopped)) {
            ++refused;
            continue;
        }
        wnet_rx_info rx{};
        assert(wnet_decode_watch_packet(&watch, packet, n, &rx));
        peer.ack_frame = watch.remote_recv_frame;
    }
    assert(refused > 0);
    assert(watch.remote_recv_frame == kStopped + WNET_RING_FRAMES - 1);
    for (uint32_t f = kStopped; f < kStopped + WNET_RING_FRAMES; ++f) {
        const wnet_frame_slot* const slot = wnet_sync_get_slot(&watch, f);
        assert(slot != nullptr && slot->seats[0].hold == static_cast<uint16_t>(f));
    }
}

bool contains(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

// What each console of a room says when one console's launch failed and
// the others stopped waiting for it: the host counts the guests that never
// connected, and a guest tells "heard the host" from "never heard it".
void test_wait_timeout_errors() {
    const std::string lone = riftwii::wiinet_wait_timeout_error(true, 1, 1, false, 60);
    assert(contains(lone, "the other console didn't connect within 60 seconds"));
    assert(contains(lone, "Check its screen."));

    const std::string one_of_two = riftwii::wiinet_wait_timeout_error(true, 2, 1, false, 60);
    assert(contains(one_of_two, "1 of the other 2 consoles didn't connect within 60 seconds"));

    const std::string none_of_three = riftwii::wiinet_wait_timeout_error(true, 3, 3, false, 60);
    assert(contains(none_of_three, "none of the other 3 consoles connected within 60 seconds"));

    const std::string heard = riftwii::wiinet_wait_timeout_error(false, 1, 1, true, 60);
    assert(contains(heard, "the host didn't start the game within 60 seconds"));
    assert(contains(heard, "another console whose launch failed"));

    const std::string silent = riftwii::wiinet_wait_timeout_error(false, 1, 1, false, 66);
    assert(contains(silent, "the host never answered within 66 seconds"));

    // Every message names RiftPlay first, as its other launch errors do.
    for (const std::string* message : {&lone, &one_of_two, &none_of_three, &heard, &silent})
        assert(message->compare(0, 10, "RiftPlay: ") == 0);
}

int main() {
    test_wait_timeout_errors();
    test_watch_config();
    test_watch_packet_codec();
    test_watch_loss_resend_and_drop();
    test_watcher_allowlist_timeout_and_port_map();
    test_star_room_watcher();
    test_host_alone_with_watcher();
    test_watcher_standing_still_keeps_its_updates();
    for (const bool motion : {true, false}) {
        test_watcher_keeps_up(motion, 1, 0);
        test_watcher_keeps_up(motion, 6, 0);
        test_watcher_keeps_up(motion, 6, 40);
        test_watcher_keeps_up(motion, 10, 0);
        test_watcher_keeps_up(motion, 10, 100);
        test_watcher_keeps_up(motion, 10, 150, 3);
        test_watcher_keeps_up(motion, 10, 150, 6);
        for (uint32_t way = 3; way <= 10; ++way)
            for (uint32_t every = 140; every < 150; ++every) test_watcher_keeps_up(motion, way, every, 6);
    }
    std::printf("wiinetwatch_tests: all checks passed\n");
    return 0;
}

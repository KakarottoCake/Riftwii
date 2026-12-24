// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Host tests for GameCube Broadband Adapter LAN framing and peer table
// (runtime/gc/gc_bbanet.h, docs/GCNET.md stage 3).
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <vector>

extern "C" {
#include "gc_bbanet.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto expect_a_ = (a); const auto expect_b_ = (b); if (expect_a_ != expect_b_) { std::cerr << "FAILED: " #a " == " #b " (" << expect_a_ << " != " << expect_b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

constexpr std::uint32_t kBroadcastIp = 0xC0A801FFu;  // 192.168.1.255
constexpr std::uint8_t kOwnMac[6] = {0x00, 0x09, 0xBF, 0x11, 0x22, 0x33};

std::vector<std::uint8_t> make_eth(const std::uint8_t dst[6], const std::uint8_t src[6], std::uint32_t len,
                                   std::uint8_t seed) {
    std::vector<std::uint8_t> frame(len, 0u);
    for (std::uint32_t i = 0; i < len; ++i) {
        frame[i] = static_cast<std::uint8_t>((seed + i) & 0xFFu);
    }
    if (len >= 6u) {
        std::memcpy(frame.data(), dst, 6u);
    }
    if (len >= 12u) {
        std::memcpy(frame.data() + 6u, src, 6u);
    }
    if (len >= 14u) {
        frame[12] = 0x08u;
        frame[13] = 0x00u;
    }
    return frame;
}

void TestConstantsAndLayout() {
    EXPECT_TRUE(GC_BBA_NET_PORT > 49152u && GC_BBA_NET_PORT <= 65535u);
    EXPECT_EQ(offsetof(gc_bbanet_state, ipc) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, vec) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, tx_params) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, rx_params) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, rx_from) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, tx_buf) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, rx_buf) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, poll_alarm) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, peers) % 32u, 0u);
    EXPECT_EQ(offsetof(gc_bbanet_state, test_down_polls), 3692u);
    EXPECT_EQ(offsetof(gc_bbanet_state, tx_dgrams), offsetof(gc_bbanet_state, test_down_polls) + 4u);
    EXPECT_EQ(offsetof(gc_bbanet_state, rx_dgrams), offsetof(gc_bbanet_state, tx_dgrams) + 4u);
    EXPECT_EQ(offsetof(gc_bbanet_state, ios_send_calls), offsetof(gc_bbanet_state, rx_dgrams) + 4u);
    EXPECT_EQ(offsetof(gc_bbanet_state, ios_recv_calls), offsetof(gc_bbanet_state, ios_send_calls) + 4u);
    EXPECT_EQ(offsetof(gc_bbanet_state, ios_recv_eagain), offsetof(gc_bbanet_state, ios_recv_calls) + 4u);
    EXPECT_EQ(offsetof(gc_bbanet_state, tx_carried_frames), offsetof(gc_bbanet_state, ios_recv_eagain) + 4u);
    EXPECT_EQ(offsetof(gc_bbanet_state, rx_carried_frames), offsetof(gc_bbanet_state, tx_carried_frames) + 4u);
    EXPECT_EQ(offsetof(gc_bbanet_state, local_arp_replies), offsetof(gc_bbanet_state, rx_carried_frames) + 4u);
    EXPECT_EQ(offsetof(gc_bbanet_state, tx_alarm) % 32u, 0u);
    EXPECT_TRUE(GC_BBA_NET_BUF_BYTES >= GC_BBA_NET_MAX_DGRAM);
}

void TestEncodeDecodeRoundTrip() {
    const std::uint8_t dst[6] = {0x00, 0x09, 0xBF, 0xAA, 0xBB, 0xCC};
    for (const std::uint32_t len : {14u, 60u, 300u, static_cast<std::uint32_t>(GC_BBA_MAX_FRAME)}) {
        const std::vector<std::uint8_t> frame = make_eth(dst, kOwnMac, len, 0x20u);
        std::vector<std::uint8_t> dgram(GC_BBA_NET_MAX_DGRAM, 0u);
        const std::uint32_t encoded =
            gc_bbanet_encode(dgram.data(), static_cast<std::uint32_t>(dgram.size()), frame.data(), len);
        EXPECT_EQ(encoded, GC_BBA_NET_HEADER_BYTES + len);
        EXPECT_EQ(dgram[0], 'R');
        EXPECT_EQ(dgram[1], 'W');
        EXPECT_EQ(dgram[2], 'B');
        EXPECT_EQ(dgram[3], 'A');
        EXPECT_EQ(dgram[4], GC_BBA_NET_VERSION);
        EXPECT_EQ(dgram[5], 0u);
        EXPECT_EQ((static_cast<std::uint32_t>(dgram[6]) << 8) | dgram[7], len);

        const std::uint8_t* decoded = nullptr;
        std::uint32_t decoded_len = 0u;
        EXPECT_EQ(gc_bbanet_decode(dgram.data(), encoded, &decoded, &decoded_len), 1);
        EXPECT_EQ(decoded_len, len);
        EXPECT_EQ(std::memcmp(decoded, frame.data(), len), 0);
    }

    // In-place wrapping where the frame already sits at out + 8.
    std::array<std::uint8_t, GC_BBA_NET_BUF_BYTES> inplace{};
    const std::vector<std::uint8_t> frame = make_eth(dst, kOwnMac, 128u, 0x55u);
    std::memcpy(inplace.data() + GC_BBA_NET_HEADER_BYTES, frame.data(), frame.size());
    const std::uint32_t encoded =
        gc_bbanet_encode(inplace.data(), static_cast<std::uint32_t>(inplace.size()),
                         inplace.data() + GC_BBA_NET_HEADER_BYTES, 128u);
    EXPECT_EQ(encoded, GC_BBA_NET_HEADER_BYTES + 128u);
    const std::uint8_t* decoded = nullptr;
    std::uint32_t decoded_len = 0u;
    EXPECT_EQ(gc_bbanet_decode(inplace.data(), encoded, &decoded, &decoded_len), 1);
    EXPECT_EQ(decoded_len, 128u);
    EXPECT_EQ(std::memcmp(decoded, frame.data(), 128u), 0);
}

void TestEncodeAndDecodeRefusals() {
    const std::uint8_t dst[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::vector<std::uint8_t> valid = make_eth(dst, kOwnMac, 64u, 0x10u);
    std::array<std::uint8_t, GC_BBA_NET_BUF_BYTES> buf{};

    // Encode refusals.
    EXPECT_EQ(gc_bbanet_encode(nullptr, sizeof(buf), valid.data(), 64u), 0u);
    EXPECT_EQ(gc_bbanet_encode(buf.data(), sizeof(buf), nullptr, 64u), 0u);
    EXPECT_EQ(gc_bbanet_encode(buf.data(), sizeof(buf), valid.data(), 13u), 0u);
    EXPECT_EQ(gc_bbanet_encode(buf.data(), sizeof(buf), valid.data(), GC_BBA_MAX_FRAME + 1u), 0u);
    EXPECT_EQ(gc_bbanet_encode(buf.data(), GC_BBA_NET_HEADER_BYTES + 63u, valid.data(), 64u), 0u);

    // Valid baseline datagram for mutation tests.
    const std::uint32_t dlen =
        gc_bbanet_encode(buf.data(), static_cast<std::uint32_t>(buf.size()), valid.data(), 64u);
    EXPECT_EQ(dlen, GC_BBA_NET_HEADER_BYTES + 64u);

    const std::uint8_t* out_frame = nullptr;
    std::uint32_t out_len = 0u;

    // Null arguments.
    EXPECT_EQ(gc_bbanet_decode(nullptr, dlen, &out_frame, &out_len), 0);
    EXPECT_EQ(gc_bbanet_decode(buf.data(), dlen, nullptr, &out_len), 0);
    EXPECT_EQ(gc_bbanet_decode(buf.data(), dlen, &out_frame, nullptr), 0);

    // Wrong magic (each byte tested).
    for (std::size_t i = 0; i < 4u; ++i) {
        auto bad = buf;
        bad[i] ^= 0x01u;
        EXPECT_EQ(gc_bbanet_decode(bad.data(), dlen, &out_frame, &out_len), 0);
    }

    // Wrong version.
    {
        auto bad = buf;
        bad[4] = GC_BBA_NET_VERSION + 1u;
        EXPECT_EQ(gc_bbanet_decode(bad.data(), dlen, &out_frame, &out_len), 0);
        bad[4] = 0u;
        EXPECT_EQ(gc_bbanet_decode(bad.data(), dlen, &out_frame, &out_len), 0);
    }

    // Length under 14 or over GC_BBA_MAX_FRAME (even if datagram size matches).
    {
        auto bad = buf;
        bad[6] = 0u;
        bad[7] = 13u;
        EXPECT_EQ(gc_bbanet_decode(bad.data(), GC_BBA_NET_HEADER_BYTES + 13u, &out_frame, &out_len), 0);

        const std::uint32_t too_big = GC_BBA_MAX_FRAME + 1u;
        std::vector<std::uint8_t> big(GC_BBA_NET_HEADER_BYTES + too_big, 0u);
        std::memcpy(big.data(), buf.data(), 6u);
        big[6] = static_cast<std::uint8_t>(too_big >> 8);
        big[7] = static_cast<std::uint8_t>(too_big & 0xFFu);
        EXPECT_EQ(gc_bbanet_decode(big.data(), static_cast<std::uint32_t>(big.size()), &out_frame, &out_len), 0);
    }

    // Declared length disagrees with datagram length (shorter or longer).
    EXPECT_EQ(gc_bbanet_decode(buf.data(), dlen - 1u, &out_frame, &out_len), 0);
    EXPECT_EQ(gc_bbanet_decode(buf.data(), dlen + 1u, &out_frame, &out_len), 0);

    // Non-frame packet kind must be rejected by gc_bbanet_decode.
    {
        auto hello_kind = buf;
        hello_kind[5] = GC_BBA_NET_KIND_HELLO;
        EXPECT_EQ(gc_bbanet_kind(hello_kind.data(), dlen), static_cast<int>(GC_BBA_NET_KIND_HELLO));
        EXPECT_EQ(gc_bbanet_decode(hello_kind.data(), dlen, &out_frame, &out_len), 0);
        hello_kind[5] = 2u;
        EXPECT_EQ(gc_bbanet_decode(hello_kind.data(), dlen, &out_frame, &out_len), 0);
    }
}

void TestHelloEncodeDecodeAndAccept() {
    const std::uint8_t game_id[6] = {'G', 'M', '4', 'E', '0', '1'};
    const std::uint8_t other_id[6] = {'G', 'M', '4', 'P', '0', '1'};
    const std::uint8_t joiner_mac[6] = {0x00, 0x09, 0xBF, 0xAA, 0xBB, 0x02};
    const std::uint8_t mcast_mac[6] = {0x01, 0x09, 0xBF, 0xAA, 0xBB, 0x02};
    std::array<std::uint8_t, GC_BBA_NET_BUF_BYTES> buf{};

    EXPECT_EQ(gc_bbanet_encode_hello(nullptr, buf.size(), game_id, 0u, joiner_mac), 0u);
    EXPECT_EQ(gc_bbanet_encode_hello(buf.data(), GC_BBA_NET_HELLO_DGRAM - 1u, game_id, 0u, joiner_mac), 0u);
    EXPECT_EQ(gc_bbanet_encode_hello(buf.data(), buf.size(), game_id, 0u, mcast_mac), 0u);

    const std::uint32_t hlen = gc_bbanet_encode_hello(buf.data(), buf.size(), game_id, 1u, joiner_mac);
    EXPECT_EQ(hlen, GC_BBA_NET_HELLO_DGRAM);
    EXPECT_EQ(gc_bbanet_kind(buf.data(), hlen), static_cast<int>(GC_BBA_NET_KIND_HELLO));

    gc_bbanet_hello hello{};
    EXPECT_EQ(gc_bbanet_decode_hello(buf.data(), hlen, &hello), 1);
    EXPECT_EQ(std::memcmp(hello.game_id, game_id, 6u), 0);
    EXPECT_EQ(hello.disc_rev, 1u);
    EXPECT_EQ(std::memcmp(hello.mac, joiner_mac, 6u), 0);

    // Refusals: wrong size, wrong kind, wrong payload length, multicast MAC.
    EXPECT_EQ(gc_bbanet_decode_hello(buf.data(), hlen - 1u, &hello), 0);
    EXPECT_EQ(gc_bbanet_decode_hello(buf.data(), hlen + 1u, &hello), 0);
    {
        auto bad = buf;
        bad[5] = GC_BBA_NET_KIND_FRAME;
        EXPECT_EQ(gc_bbanet_decode_hello(bad.data(), hlen, &hello), 0);
    }
    {
        auto bad = buf;
        bad[7] = GC_BBA_NET_HELLO_BYTES - 1u;
        EXPECT_EQ(gc_bbanet_decode_hello(bad.data(), hlen, &hello), 0);
    }
    {
        auto bad = buf;
        bad[16] |= 0x01u;
        EXPECT_EQ(gc_bbanet_decode_hello(bad.data(), hlen, &hello), 0);
    }

    // Acceptance: matches game ID and disc revision, rejects mismatches and own MAC.
    EXPECT_EQ(gc_bbanet_accept_hello(&hello, game_id, 1u, kOwnMac), 1);
    EXPECT_EQ(gc_bbanet_accept_hello(&hello, other_id, 1u, kOwnMac), 0);
    EXPECT_EQ(gc_bbanet_accept_hello(&hello, game_id, 0u, kOwnMac), 0);
    EXPECT_EQ(gc_bbanet_accept_hello(&hello, game_id, 1u, joiner_mac), 0);
}

void TestHubTableExpiryAndRouting() {
    gc_bbanet_table table{};
    gc_bbanet_table_reset(&table);

    std::array<std::array<std::uint8_t, 6>, GC_BBA_NET_MAX_JOINERS> macs{};
    for (std::uint32_t i = 0; i < GC_BBA_NET_MAX_JOINERS; ++i) {
        macs[i] = {0x00, 0x09, 0xBF, 0x01, 0x00, static_cast<std::uint8_t>(0x10u + i)};
        EXPECT_EQ(gc_bbanet_hub_learn(&table, macs[i].data(), 0xC6336410u + i,
                                      static_cast<std::uint16_t>(40000u + i), 1000u + i * 100u,
                                      GC_BBA_NET_MAX_JOINERS),
                  1);
    }
    // 8th joiner refused while all 7 slots are active.
    const std::uint8_t mac8[6] = {0x00, 0x09, 0xBF, 0x01, 0x00, 0x99};
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac8, 0xC6336499u, 49999u, 2000u, GC_BBA_NET_MAX_JOINERS), 0);

    // Invalid inputs refused.
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac8, 0u, 49999u, 2000u, GC_BBA_NET_MAX_JOINERS), 0);
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac8, 0xC6336499u, 0u, 2000u, GC_BBA_NET_MAX_JOINERS), 0);

    // Sender lookup checks MAC + IP + port together and refreshes last_seen_ms.
    EXPECT_EQ(gc_bbanet_find_sender(&table, macs[0].data(), 0xC6336410u, 40000u, 5000u), 0);
    EXPECT_EQ(gc_bbanet_find_sender(&table, macs[0].data(), 0xC6336410u, 40099u, 5000u), -1);
    EXPECT_EQ(gc_bbanet_find_sender(&table, macs[0].data(), 0xC6336499u, 40000u, 5000u), -1);
    EXPECT_EQ(gc_bbanet_find_sender(&table, macs[1].data(), 0xC6336410u, 40000u, 5000u), -1);

    // Expire joiners silent >= 10 seconds at t=11250:
    // joiner 0 was refreshed at 5000 (6250ms silent -> kept)
    // joiner 1 at 1100 (10150ms -> dropped)
    // joiner 2 at 1200 (10050ms -> dropped)
    // joiners 3..6 at 1300..1600 (< 10000ms -> kept)
    EXPECT_EQ(gc_bbanet_expire_peers(&table, 11250u, GC_BBA_NET_PEER_TIMEOUT_MS), 2u);
    EXPECT_EQ(gc_bbanet_find_sender(&table, macs[1].data(), 0xC6336411u, 40001u, 11250u), -1);
    EXPECT_EQ(gc_bbanet_find_sender(&table, macs[2].data(), 0xC6336412u, 40002u, 11250u), -1);

    // Freed slot allows mac8 to join, and wraparound expiry works too.
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac8, 0xC6336499u, 49999u, 0xFFFFFF00u, GC_BBA_NET_MAX_JOINERS), 1);
    EXPECT_EQ(gc_bbanet_find_sender(&table, mac8, 0xC6336499u, 49999u, 0xFFFFFF00u), 1);
    EXPECT_EQ(gc_bbanet_expire_peers(&table, 0x00003000u, GC_BBA_NET_PEER_TIMEOUT_MS) >= 1u, true);
    // mac8 itself must be gone: last seen at 0xFFFFFF00, 12,544 ms before
    // 0x3000 across the wrap. The count above passes on older joiners alone.
    EXPECT_EQ(gc_bbanet_find_sender(&table, mac8, 0xC6336499u, 49999u, 0x00003000u), -1);

    // Hub routing tests with 3 active joiners (slots 0, 1, 2).
    gc_bbanet_table_reset(&table);
    const std::uint8_t j0[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x10};
    const std::uint8_t j1[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x11};
    const std::uint8_t j2[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x12};
    const std::uint8_t unk[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0xFE};
    const std::uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::uint8_t mcast[6] = {0x01, 0x00, 0x5E, 0x00, 0x00, 0x01};
    gc_bbanet_hub_learn(&table, j0, 0x0A000001u, 10001u, 100u, GC_BBA_NET_MAX_JOINERS);
    gc_bbanet_hub_learn(&table, j1, 0x0A000002u, 10002u, 100u, GC_BBA_NET_MAX_JOINERS);
    gc_bbanet_hub_learn(&table, j2, 0x0A000003u, 10003u, 100u, GC_BBA_NET_MAX_JOINERS);

    gc_bbanet_hub_route route{};

    // Broadcast from j0 -> host adapter + j1 + j2 (not j0).
    auto f = make_eth(bcast, j0, 60u, 1u);
    gc_bbanet_hub_route_frame(&table, f.data(), static_cast<std::uint32_t>(f.size()), 0, kOwnMac, &route);
    EXPECT_EQ(route.deliver_local, 1);
    EXPECT_EQ(route.target_count, 2u);
    EXPECT_EQ(route.target_ips[0], 0x0A000002u);
    EXPECT_EQ(route.target_ports[0], 10002u);
    EXPECT_EQ(route.target_ips[1], 0x0A000003u);
    EXPECT_EQ(route.target_ports[1], 10003u);

    // Multicast from j1 -> host adapter + j0 + j2.
    f = make_eth(mcast, j1, 60u, 2u);
    gc_bbanet_hub_route_frame(&table, f.data(), static_cast<std::uint32_t>(f.size()), 1, kOwnMac, &route);
    EXPECT_EQ(route.deliver_local, 1);
    EXPECT_EQ(route.target_count, 2u);
    EXPECT_EQ(route.target_ips[0], 0x0A000001u);
    EXPECT_EQ(route.target_ips[1], 0x0A000003u);

    // Unicast from j0 to host -> host adapter only, no forwarding.
    f = make_eth(kOwnMac, j0, 60u, 3u);
    gc_bbanet_hub_route_frame(&table, f.data(), static_cast<std::uint32_t>(f.size()), 0, kOwnMac, &route);
    EXPECT_EQ(route.deliver_local, 1);
    EXPECT_EQ(route.target_count, 0u);

    // Unicast from j0 to j2 -> only j2, not local.
    f = make_eth(j2, j0, 60u, 4u);
    gc_bbanet_hub_route_frame(&table, f.data(), static_cast<std::uint32_t>(f.size()), 0, kOwnMac, &route);
    EXPECT_EQ(route.deliver_local, 0);
    EXPECT_EQ(route.target_count, 1u);
    EXPECT_EQ(route.target_ips[0], 0x0A000003u);
    EXPECT_EQ(route.target_ports[0], 10003u);

    // Unicast from j0 to unknown MAC -> forwarded to j1 + j2, not local.
    f = make_eth(unk, j0, 60u, 5u);
    gc_bbanet_hub_route_frame(&table, f.data(), static_cast<std::uint32_t>(f.size()), 0, kOwnMac, &route);
    EXPECT_EQ(route.deliver_local, 0);
    EXPECT_EQ(route.target_count, 2u);

    // Host's own outgoing broadcast (sender_index = -1) -> all 3 joiners, not local.
    f = make_eth(bcast, kOwnMac, 60u, 6u);
    gc_bbanet_hub_route_frame(&table, f.data(), static_cast<std::uint32_t>(f.size()), -1, kOwnMac, &route);
    EXPECT_EQ(route.deliver_local, 0);
    EXPECT_EQ(route.target_count, 3u);

    // Host's own outgoing unicast to j1 -> only j1, not local.
    f = make_eth(j1, kOwnMac, 60u, 7u);
    gc_bbanet_hub_route_frame(&table, f.data(), static_cast<std::uint32_t>(f.size()), -1, kOwnMac, &route);
    EXPECT_EQ(route.deliver_local, 0);
    EXPECT_EQ(route.target_count, 1u);
    EXPECT_EQ(route.target_ips[0], 0x0A000002u);
}

void TestPeerLearningReplacementAndRouting() {
    gc_bbanet_table table{};
    gc_bbanet_table_reset(&table);

    const std::uint8_t broadcast_mac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::uint8_t multicast_mac[6] = {0x01, 0x00, 0x5E, 0x00, 0x00, 0x01};
    const std::uint8_t ipv6_mcast_mac[6] = {0x33, 0x33, 0x00, 0x00, 0x00, 0x01};
    const std::uint8_t unknown_mac[6] = {0x00, 0x09, 0xBF, 0x99, 0x99, 0x99};

    EXPECT_EQ(gc_bbanet_dest_ip(&table, broadcast_mac, kBroadcastIp), kBroadcastIp);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, multicast_mac, kBroadcastIp), kBroadcastIp);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, ipv6_mcast_mac, kBroadcastIp), kBroadcastIp);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, unknown_mac, kBroadcastIp), kBroadcastIp);

    // Fill all 8 entries.
    std::array<std::array<std::uint8_t, 6>, GC_BBA_NET_PEERS> macs{};
    for (std::uint32_t i = 0; i < GC_BBA_NET_PEERS; ++i) {
        macs[i] = {0x00, 0x09, 0xBF, 0x00, 0x01, static_cast<std::uint8_t>(0x10u + i)};
        gc_bbanet_learn(&table, macs[i].data(), 0xC0A80110u + i);
    }
    for (std::uint32_t i = 0; i < GC_BBA_NET_PEERS; ++i) {
        EXPECT_EQ(gc_bbanet_dest_ip(&table, macs[i].data(), kBroadcastIp), 0xC0A80110u + i);
    }

    // Refresh peer 0 with a new IP: peer 1 is now the oldest.
    gc_bbanet_learn(&table, macs[0].data(), 0xC0A80164u);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, macs[0].data(), kBroadcastIp), 0xC0A80164u);

    // Adding a 9th peer replaces peer 1 (oldest), leaving peer 0 and 2..7 intact.
    const std::uint8_t mac9[6] = {0x00, 0x09, 0xBF, 0x00, 0x01, 0x99};
    gc_bbanet_learn(&table, mac9, 0xC0A80199u);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, mac9, kBroadcastIp), 0xC0A80199u);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, macs[1].data(), kBroadcastIp), kBroadcastIp);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, macs[0].data(), kBroadcastIp), 0xC0A80164u);
    for (std::uint32_t i = 2; i < GC_BBA_NET_PEERS; ++i) {
        EXPECT_EQ(gc_bbanet_dest_ip(&table, macs[i].data(), kBroadcastIp), 0xC0A80110u + i);
    }

    // Multicast/broadcast destination still uses broadcast_ip even after learning.
    gc_bbanet_learn(&table, multicast_mac, 0xC0A801AAu);
    gc_bbanet_learn(&table, macs[2].data(), 0u);
    gc_bbanet_learn(&table, macs[2].data(), 0xFFFFFFFFu);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, multicast_mac, kBroadcastIp), kBroadcastIp);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, broadcast_mac, kBroadcastIp), kBroadcastIp);
    EXPECT_EQ(gc_bbanet_dest_ip(&table, macs[2].data(), kBroadcastIp), 0xC0A80112u);
}

void TestOwnFrameFilter() {
    const std::uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::uint8_t peer[6] = {0x00, 0x09, 0xBF, 0xAA, 0xBB, 0xCC};

    const std::vector<std::uint8_t> own = make_eth(bcast, kOwnMac, 60u, 0x01u);
    const std::vector<std::uint8_t> other = make_eth(bcast, peer, 60u, 0x02u);

    EXPECT_EQ(gc_bbanet_is_own_frame(own.data(), static_cast<std::uint32_t>(own.size()), kOwnMac), 1);
    EXPECT_EQ(gc_bbanet_is_own_frame(other.data(), static_cast<std::uint32_t>(other.size()), kOwnMac), 0);
    EXPECT_EQ(gc_bbanet_is_own_frame(own.data(), 13u, kOwnMac), 0);
    EXPECT_EQ(gc_bbanet_is_own_frame(nullptr, 60u, kOwnMac), 0);
    EXPECT_EQ(gc_bbanet_is_own_frame(own.data(), 60u, nullptr), 0);
}

std::vector<std::uint8_t> make_arp_frame(const std::uint8_t dst[6], const std::uint8_t src[6], std::uint16_t oper,
                                         const std::uint8_t sha[6], const std::uint8_t spa[4],
                                         const std::uint8_t tha[6], const std::uint8_t tpa[4]) {
    std::vector<std::uint8_t> frame(60u, 0u);
    std::memcpy(frame.data(), dst, 6u);
    std::memcpy(frame.data() + 6u, src, 6u);
    frame[12] = 0x08u;
    frame[13] = 0x06u;
    frame[15] = 1u;     // htype = Ethernet
    frame[16] = 0x08u;  // ptype = IPv4
    frame[18] = 6u;
    frame[19] = 4u;
    frame[20] = static_cast<std::uint8_t>(oper >> 8);
    frame[21] = static_cast<std::uint8_t>(oper & 0xFFu);
    std::memcpy(frame.data() + 22u, sha, 6u);
    std::memcpy(frame.data() + 28u, spa, 4u);
    std::memcpy(frame.data() + 32u, tha, 6u);
    std::memcpy(frame.data() + 38u, tpa, 4u);
    return frame;
}

std::vector<std::uint8_t> make_ipv4_frame(const std::uint8_t dst[6], const std::uint8_t src[6],
                                          const std::uint8_t src_ip[4], const std::uint8_t dst_ip[4]) {
    std::vector<std::uint8_t> frame(60u, 0u);
    std::memcpy(frame.data(), dst, 6u);
    std::memcpy(frame.data() + 6u, src, 6u);
    frame[12] = 0x08u;
    frame[13] = 0x00u;
    frame[14] = 0x45u;
    frame[23] = 17u;
    std::memcpy(frame.data() + 26u, src_ip, 4u);
    std::memcpy(frame.data() + 30u, dst_ip, 4u);
    return frame;
}

void TestBundleEncodeDecodeAndHostileInputs() {
    const std::uint8_t dst[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const std::vector<std::uint8_t> f0 = make_eth(dst, kOwnMac, 14u, 0x10u);
    const std::vector<std::uint8_t> f1 = make_eth(dst, kOwnMac, 60u, 0x20u);
    const std::vector<std::uint8_t> f2 = make_eth(dst, kOwnMac, 300u, 0x30u);
    const std::vector<std::uint8_t> f3 = make_eth(dst, kOwnMac, 500u, 0x40u);

    std::array<std::uint8_t, GC_BBA_NET_BUF_BYTES> dgram{};
    const std::uint8_t* ptrs[4] = {f0.data(), f1.data(), f2.data(), f3.data()};
    const std::uint32_t lens[4] = {14u, 60u, 300u, 500u};

    // pack_frames uses kind 0 for 1 frame and kind 2 for 2..4 frames.
    const std::uint32_t single_len =
        gc_bbanet_pack_frames(dgram.data(), static_cast<std::uint32_t>(dgram.size()), ptrs, lens, 1u);
    EXPECT_EQ(single_len, GC_BBA_NET_HEADER_BYTES + 14u);
    EXPECT_EQ(gc_bbanet_kind(dgram.data(), single_len), static_cast<int>(GC_BBA_NET_KIND_FRAME));

    const std::uint32_t bundle_len =
        gc_bbanet_pack_frames(dgram.data(), static_cast<std::uint32_t>(dgram.size()), ptrs, lens, 4u);
    EXPECT_EQ(bundle_len, GC_BBA_NET_HEADER_BYTES + 2u + 14u + 2u + 60u + 2u + 300u + 2u + 500u);
    EXPECT_EQ(gc_bbanet_kind(dgram.data(), bundle_len), static_cast<int>(GC_BBA_NET_KIND_BUNDLE));

    const std::uint8_t* out_frames[GC_BBA_NET_BUNDLE_MAX_RX]{};
    std::uint32_t out_lens[GC_BBA_NET_BUNDLE_MAX_RX]{};
    std::uint32_t out_count = 99u;
    EXPECT_EQ(gc_bbanet_decode_bundle(dgram.data(), bundle_len, out_frames, out_lens, GC_BBA_NET_BUNDLE_MAX_RX,
                                      &out_count),
              1);
    EXPECT_EQ(out_count, 4u);
    for (std::uint32_t i = 0; i < 4u; ++i) {
        EXPECT_EQ(out_lens[i], lens[i]);
        EXPECT_EQ(std::memcmp(out_frames[i], ptrs[i], lens[i]), 0);
    }

    // Kind 0 decoder must reject kind 2 bundles.
    const std::uint8_t* single_out = nullptr;
    std::uint32_t single_out_len = 0u;
    EXPECT_EQ(gc_bbanet_decode(dgram.data(), bundle_len, &single_out, &single_out_len), 0);

    // Hostile / malformed inputs must all be rejected cleanly with out_count == 0.
    EXPECT_EQ(gc_bbanet_decode_bundle(nullptr, bundle_len, out_frames, out_lens, 4u, &out_count), 0);
    EXPECT_EQ(out_count, 0u);
    EXPECT_EQ(gc_bbanet_decode_bundle(dgram.data(), bundle_len, out_frames, out_lens, 0u, &out_count), 0);
    EXPECT_EQ(gc_bbanet_decode_bundle(dgram.data(), bundle_len, out_frames, out_lens, 3u, &out_count), 0);
    EXPECT_EQ(out_count, 0u);

    // Wrong magic / version / kind.
    {
        auto bad = dgram;
        bad[0] ^= 0xFFu;
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), bundle_len, out_frames, out_lens, 16u, &out_count), 0);
        bad = dgram;
        bad[4] = 99u;
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), bundle_len, out_frames, out_lens, 16u, &out_count), 0);
        bad = dgram;
        bad[5] = GC_BBA_NET_KIND_FRAME;
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), bundle_len, out_frames, out_lens, 16u, &out_count), 0);
    }

    // Declared payload length disagrees with datagram length (shorter, longer, 0xFFFF).
    {
        auto bad = dgram;
        bad[7] = static_cast<std::uint8_t>(bad[7] - 1u);
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), bundle_len, out_frames, out_lens, 16u, &out_count), 0);
        bad = dgram;
        bad[6] = 0xFFu;
        bad[7] = 0xFFu;
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), bundle_len, out_frames, out_lens, 16u, &out_count), 0);
    }

    // Trailing 1 byte or truncated 2-byte frame header at end of datagram.
    EXPECT_EQ(gc_bbanet_decode_bundle(dgram.data(), bundle_len - 1u, out_frames, out_lens, 16u, &out_count), 0);
    {
        std::array<std::uint8_t, GC_BBA_NET_BUF_BYTES> bad = dgram;
        const std::uint32_t trunc_len = GC_BBA_NET_HEADER_BYTES + 2u + 14u + 1u;
        bad[6] = 0u;
        bad[7] = static_cast<std::uint8_t>(trunc_len - GC_BBA_NET_HEADER_BYTES);
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), trunc_len, out_frames, out_lens, 16u, &out_count), 0);
        EXPECT_EQ(out_count, 0u);
    }

    // Per-frame length < 14, > 1518, or extending 1 byte past end after a valid first frame.
    {
        std::array<std::uint8_t, GC_BBA_NET_BUF_BYTES> bad{};
        const std::uint32_t one = gc_bbanet_encode_bundle(bad.data(), static_cast<std::uint32_t>(bad.size()),
                                                          ptrs, lens, 2u);
        EXPECT_TRUE(one > 0u);
        // Corrupt second frame's length to extend 1 byte past datagram end.
        const std::uint32_t second_hdr = GC_BBA_NET_HEADER_BYTES + 2u + 14u;
        bad[second_hdr] = 0u;
        bad[second_hdr + 1u] = 61u;
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), one, out_frames, out_lens, 16u, &out_count), 0);
        EXPECT_EQ(out_count, 0u);

        // Second frame length = 0xFFFF.
        bad[second_hdr] = 0xFFu;
        bad[second_hdr + 1u] = 0xFFu;
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), one, out_frames, out_lens, 16u, &out_count), 0);

        // First frame length = 13 (< 14).
        bad[GC_BBA_NET_HEADER_BYTES] = 0u;
        bad[GC_BBA_NET_HEADER_BYTES + 1u] = 13u;
        bad[6] = 0u;
        bad[7] = 15u;
        EXPECT_EQ(gc_bbanet_decode_bundle(bad.data(), GC_BBA_NET_HEADER_BYTES + 15u, out_frames, out_lens, 16u,
                                          &out_count),
                  0);
    }

    // Reject bundle with 17 frames (> GC_BBA_NET_BUNDLE_MAX_RX).
    {
        std::vector<std::uint8_t> big(GC_BBA_NET_HEADER_BYTES + 17u * (2u + 14u), 0u);
        big[0] = 'R';
        big[1] = 'W';
        big[2] = 'B';
        big[3] = 'A';
        big[4] = GC_BBA_NET_VERSION;
        big[5] = GC_BBA_NET_KIND_BUNDLE;
        const std::uint32_t plen = static_cast<std::uint32_t>(big.size()) - GC_BBA_NET_HEADER_BYTES;
        big[6] = static_cast<std::uint8_t>(plen >> 8);
        big[7] = static_cast<std::uint8_t>(plen & 0xFFu);
        for (std::uint32_t i = 0; i < 17u; ++i) {
            big[GC_BBA_NET_HEADER_BYTES + i * 16u + 1u] = 14u;
        }
        EXPECT_EQ(gc_bbanet_decode_bundle(big.data(), static_cast<std::uint32_t>(big.size()), out_frames, out_lens,
                                          GC_BBA_NET_BUNDLE_MAX_RX, &out_count),
                  0);
        EXPECT_EQ(out_count, 0u);
    }

    // Encode bundle refusals: null, count 0, > max, bad frame len, short output buffer.
    EXPECT_EQ(gc_bbanet_encode_bundle(nullptr, 1500u, ptrs, lens, 2u), 0u);
    EXPECT_EQ(gc_bbanet_encode_bundle(dgram.data(), 1500u, ptrs, lens, 0u), 0u);
    EXPECT_EQ(gc_bbanet_encode_bundle(dgram.data(), 1500u, ptrs, lens, GC_BBA_NET_BUNDLE_MAX_RX + 1u), 0u);
    EXPECT_EQ(gc_bbanet_encode_bundle(dgram.data(), bundle_len - 1u, ptrs, lens, 4u), 0u);
    {
        const std::uint32_t bad_lens[2] = {13u, 60u};
        EXPECT_EQ(gc_bbanet_encode_bundle(dgram.data(), 1500u, ptrs, bad_lens, 2u), 0u);
    }
}

void TestTxQueueAndFlushTriggers() {
    gc_bbanet_tx_queue q{};
    gc_bbanet_txq_reset(&q);
    const std::uint8_t dst[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    const auto small = make_eth(dst, kOwnMac, 60u, 1u);

    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 100u), 0);
    EXPECT_EQ(gc_bbanet_txq_push(&q, small.data(), 60u, 100u), 1);
    EXPECT_EQ(q.count, 1u);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 100u), 0);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 101u), 0);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 102u), 1);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 0u, GC_BBA_NET_BUNDLE_MAX_BYTES, 100u), 1);

    // Filling to 4 frames triggers immediate flush at t=100.
    EXPECT_EQ(gc_bbanet_txq_push(&q, small.data(), 60u, 100u), 1);
    EXPECT_EQ(gc_bbanet_txq_push(&q, small.data(), 60u, 100u), 1);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 100u), 0);
    EXPECT_EQ(gc_bbanet_txq_push(&q, small.data(), 60u, 100u), 1);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 100u), 1);
    EXPECT_EQ(gc_bbanet_txq_push(&q, small.data(), 60u, 100u), 0);

    // Passing ~1400 bytes triggers immediate flush even with < 4 frames.
    gc_bbanet_txq_reset(&q);
    const auto med = make_eth(dst, kOwnMac, 700u, 2u);
    EXPECT_EQ(gc_bbanet_txq_push(&q, med.data(), 700u, 200u), 1);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 200u), 0);
    EXPECT_EQ(gc_bbanet_txq_push(&q, med.data(), 700u, 200u), 1);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 200u), 1);

    // A single frame so large that no 14-byte frame could bundle with it flushes immediately.
    gc_bbanet_txq_reset(&q);
    const auto big = make_eth(dst, kOwnMac, 1380u, 3u);
    EXPECT_EQ(gc_bbanet_txq_push(&q, big.data(), 1380u, 300u), 1);
    EXPECT_EQ(gc_bbanet_txq_should_flush(&q, 2u, GC_BBA_NET_BUNDLE_MAX_BYTES, 300u), 1);
}

void TestHelloTimingAndHostSuppression() {
    // Joiner: first hello always needed; retries every 1s until join_acked.
    EXPECT_EQ(gc_bbanet_joiner_needs_hello(0u, 0u, 0u, 100u, 0u, 0u, 1000u), 1);
    EXPECT_EQ(gc_bbanet_joiner_needs_hello(1u, 1u, 1u, 500u, 450u, 450u, 1000u), 1);
    EXPECT_EQ(gc_bbanet_joiner_needs_hello(1u, 0u, 0u, 1050u, 100u, 900u, 1000u), 0);
    EXPECT_EQ(gc_bbanet_joiner_needs_hello(1u, 0u, 0u, 1100u, 100u, 900u, 1000u), 1);

    // Once acknowledged, active traffic suppresses idle hellos indefinitely.
    EXPECT_EQ(gc_bbanet_joiner_needs_hello(1u, 0u, 1u, 5000u, 100u, 4500u, 1000u), 0);
    EXPECT_EQ(gc_bbanet_joiner_needs_hello(1u, 0u, 1u, 5500u, 100u, 4500u, 1000u), 1);
    // Frames flowing still send a hello once the refresh has passed, so a
    // host that forgot this joiner hears from it again.
    EXPECT_EQ(gc_bbanet_joiner_needs_hello(1u, 0u, 1u, 5200u, 100u, 5100u, 1000u), 1);
    EXPECT_EQ(gc_bbanet_joiner_needs_hello(1u, 0u, 1u, 5000u, 100u, 4950u, 1000u), 0);

    // Host: replies on unseen/new endpoint or >= 1s since last TX to that joiner.
    EXPECT_EQ(gc_bbanet_host_needs_hello_reply(0u, 900u, 950u, 1000u), 1);
    EXPECT_EQ(gc_bbanet_host_needs_hello_reply(1u, 900u, 1500u, 1000u), 0);
    EXPECT_EQ(gc_bbanet_host_needs_hello_reply(1u, 900u, 1900u, 1000u), 1);

    // hub_learn_ex reports endpoint changes accurately.
    gc_bbanet_table table{};
    gc_bbanet_table_reset(&table);
    const std::uint8_t j0[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x10};
    int slot = -1;
    int changed = 0;
    EXPECT_EQ(gc_bbanet_hub_learn_ex(&table, j0, 0x0A000001u, 5000u, 100u, 7u, 0, &slot, &changed), 1);
    EXPECT_EQ(slot, 0);
    EXPECT_EQ(changed, 1);
    EXPECT_EQ(gc_bbanet_hub_learn_ex(&table, j0, 0x0A000001u, 5000u, 1100u, 7u, 0, &slot, &changed), 1);
    EXPECT_EQ(slot, 0);
    EXPECT_EQ(changed, 0);
}

// A seat stays with the address that took it until that address has been
// silent for the whole peer timeout.
void TestSeatStaysWithItsAddress() {
    gc_bbanet_table table{};
    gc_bbanet_table_reset(&table);
    const std::uint8_t mac[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x10};
    int slot = -1;
    int changed = 0;
    EXPECT_EQ(gc_bbanet_hub_learn_ex(&table, mac, 0x0A000001u, 5000u, 100u, 7u, 0, &slot, &changed), 1);
    // Another address, and another port of the same address.
    EXPECT_EQ(gc_bbanet_hub_learn_ex(&table, mac, 0x0A000002u, 5000u, 200u, 7u, 0, &slot, &changed), 0);
    EXPECT_EQ(slot, -1);
    EXPECT_EQ(changed, 0);
    EXPECT_EQ(gc_bbanet_hub_learn_ex(&table, mac, 0x0A000001u, 5001u, 200u, 7u, 0, &slot, &changed), 0);
    EXPECT_EQ(gc_bbanet_find_sender(&table, mac, 0x0A000001u, 5000u, 300u), 0);
    EXPECT_EQ(gc_bbanet_find_sender(&table, mac, 0x0A000002u, 5000u, 300u), -1);
    // A refused hello does not keep the seat alive, nor does it end it early.
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac, 0x0A000002u, 5000u, 300u + GC_BBA_NET_PEER_TIMEOUT_MS - 1u, 7u), 0);
    // Silent for the timeout: the joiner is let in from its new address, and
    // the host has sent nothing there yet.
    EXPECT_EQ(gc_bbanet_hub_learn_ex(&table, mac, 0x0A000002u, 5000u, 300u + GC_BBA_NET_PEER_TIMEOUT_MS, 7u, 0, &slot,
                                     &changed),
              1);
    EXPECT_EQ(slot, 0);
    EXPECT_EQ(changed, 1);
    EXPECT_EQ(gc_bbanet_find_sender(&table, mac, 0x0A000001u, 5000u, 10400u), -1);
    EXPECT_EQ(gc_bbanet_find_sender(&table, mac, 0x0A000002u, 5000u, 10400u), 0);
}

// The published HalfSipHash-2-4 results (key 00..07, input 00, 01, ...).
void TestHashMatchesItsPublishedResults() {
    const std::uint8_t key[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    const std::uint8_t input[1] = {0};
    const std::uint8_t empty[8] = {0x21, 0x8D, 0x1F, 0x59, 0xB9, 0xB8, 0x3C, 0xC8};
    const std::uint8_t one[8] = {0xBE, 0x55, 0x24, 0x12, 0xF8, 0x38, 0x73, 0x15};
    std::uint8_t out[8] = {};
    gc_bbanet_hash(key, input, 0u, out);
    EXPECT_TRUE(std::memcmp(out, empty, 8) == 0);
    gc_bbanet_hash(key, input, 1u, out);
    EXPECT_TRUE(std::memcmp(out, one, 8) == 0);
}

// The Hello, Check, Hello round trip, and that both older ends still work.
void TestCheckRoundTrip() {
    const std::uint8_t game[6] = {'G', 'M', '4', 'E', '0', '1'};
    const std::uint8_t mac[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x10};
    const std::uint8_t key[8] = {9, 8, 7, 6, 5, 4, 3, 2};
    const std::uint32_t ip = 0xC6336407u;
    std::uint8_t plain[64] = {};
    std::uint8_t dgram[64] = {};
    gc_bbanet_table table{};
    gc_bbanet_table_reset(&table);
    gc_bbanet_hello hello{};

    // An older host reads the first Hello as its own kind: the same 24 bytes
    // but for the flags, which it doesn't look at.
    EXPECT_EQ(gc_bbanet_encode_hello(plain, sizeof(plain), game, 1u, mac), 24u);
    EXPECT_EQ(gc_bbanet_encode_join_hello(dgram, sizeof(dgram), game, 1u, mac, nullptr), 24u);
    EXPECT_EQ(dgram[15], GC_BBA_NET_HELLO_ANSWERS_CHECK);
    dgram[15] = 0u;
    EXPECT_TRUE(std::memcmp(plain, dgram, 24u) == 0);

    // An older joiner's Hello is seated without a Check.
    EXPECT_EQ(gc_bbanet_decode_hello(plain, 24u, &hello), 1);
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip, 5000u, 100u, key), GC_BBA_NET_ANSWER_SEAT);

    // This build's gets a Check no larger than itself.
    EXPECT_EQ(gc_bbanet_encode_join_hello(dgram, sizeof(dgram), game, 1u, mac, nullptr), 24u);
    EXPECT_EQ(gc_bbanet_decode_hello(dgram, 24u, &hello), 1);
    EXPECT_EQ(hello.has_proof, 0);
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip, 5000u, 100u, key), GC_BBA_NET_ANSWER_CHECK);
    std::uint8_t made[8] = {};
    std::uint8_t proof[8] = {};
    std::uint8_t check[64] = {};
    gc_bbanet_make_proof(key, ip, 5000u, mac, made);
    EXPECT_EQ(gc_bbanet_encode_check(check, sizeof(check), made, mac), 24u);
    EXPECT_EQ(gc_bbanet_kind(check, 24u), static_cast<int>(GC_BBA_NET_KIND_CHECK));
    const std::uint8_t other_mac[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x11};
    EXPECT_EQ(gc_bbanet_decode_check(check, 24u, other_mac, proof), 0);
    EXPECT_EQ(gc_bbanet_decode_check(check, 23u, mac, proof), 0);
    EXPECT_EQ(gc_bbanet_decode_check(check, 24u, mac, proof), 1);

    // The proof comes back: good for this MAC at this address and port, with
    // this launch's key.
    EXPECT_EQ(gc_bbanet_encode_join_hello(dgram, sizeof(dgram), game, 1u, mac, proof), 32u);
    EXPECT_EQ(gc_bbanet_decode_hello(dgram, 31u, &hello), 0);
    EXPECT_EQ(gc_bbanet_decode_hello(dgram, 24u, &hello), 0);
    EXPECT_EQ(gc_bbanet_decode_hello(dgram, 32u, &hello), 1);
    EXPECT_EQ(hello.has_proof, 1);
    EXPECT_EQ(gc_bbanet_accept_hello(&hello, game, 1u, kOwnMac), 1);
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip, 5000u, 100u, key), GC_BBA_NET_ANSWER_PROVEN);
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip, 5001u, 100u, key), GC_BBA_NET_ANSWER_CHECK);
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip + 1u, 5000u, 100u, key), GC_BBA_NET_ANSWER_CHECK);
    const std::uint8_t next_key[8] = {1};
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip, 5000u, 100u, next_key), GC_BBA_NET_ANSWER_CHECK);

    // Seated: its later Hellos need nothing, with or without the proof.
    EXPECT_EQ(gc_bbanet_hub_learn_ex(&table, mac, ip, 5000u, 100u, 7u, 1, nullptr, nullptr), 1);
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip, 5000u, 200u, next_key), GC_BBA_NET_ANSWER_SEAT);
    hello.has_proof = 0u;
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip, 5000u, 200u, key), GC_BBA_NET_ANSWER_SEAT);
    EXPECT_EQ(gc_bbanet_host_answer(&table, &hello, ip, 5000u, 100u + GC_BBA_NET_PEER_TIMEOUT_MS, key),
              GC_BBA_NET_ANSWER_CHECK);
}

// A joiner that sent the proof back gets in past seats nobody plays from, and
// never takes one that is played from or was proven.
void TestProvenJoinerGetsIn() {
    gc_bbanet_table table{};
    gc_bbanet_table_reset(&table);
    std::uint8_t mac[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x00};
    const auto seat = [&](std::uint8_t id, std::uint32_t ip, std::uint16_t port, int proven) {
        mac[5] = id;
        return gc_bbanet_hub_learn_ex(&table, mac, ip, port, 100u, 7u, proven, nullptr, nullptr);
    };
    const auto frame_from = [&](std::uint8_t id, std::uint32_t ip, std::uint16_t port) {
        mac[5] = id;
        return gc_bbanet_find_sender(&table, mac, ip, port, 100u);
    };
    for (std::uint8_t i = 1; i <= 7; ++i) EXPECT_EQ(seat(i, i, 5000u, 0), 1);
    EXPECT_TRUE(frame_from(1, 1u, 5000u) >= 0);
    EXPECT_EQ(seat(20, 20u, 5000u, 0), 0);
    // Six quiet unproven seats yield, one after the other; then it is full.
    for (std::uint8_t i = 0; i < 6; ++i) EXPECT_EQ(seat(static_cast<std::uint8_t>(20 + i), 20u + i, 5000u, 1), 1);
    EXPECT_EQ(seat(30, 30u, 5000u, 1), 0);
    EXPECT_TRUE(frame_from(1, 1u, 5000u) >= 0);
    for (std::uint8_t i = 0; i < 6; ++i) EXPECT_TRUE(frame_from(static_cast<std::uint8_t>(20 + i), 20u + i, 5000u) >= 0);

    // Its own MAC, its own (ip, port) and its own address's seats, held by
    // quiet unproven ones, are no hindrance either.
    gc_bbanet_table_reset(&table);
    EXPECT_EQ(seat(1, 1u, 5000u, 0), 1);
    EXPECT_EQ(seat(1, 2u, 5000u, 1), 1);
    EXPECT_EQ(frame_from(1, 1u, 5000u), -1);
    EXPECT_EQ(seat(2, 3u, 5000u, 0), 1);
    EXPECT_EQ(seat(3, 3u, 5000u, 1), 1);
    EXPECT_EQ(frame_from(2, 3u, 5000u), -1);
    for (std::uint8_t i = 0; i < 3; ++i) EXPECT_EQ(seat(static_cast<std::uint8_t>(10 + i), 3u, static_cast<std::uint16_t>(6000u + i), 0), 1);
    EXPECT_EQ(seat(13, 3u, 6003u, 0), 0);
    EXPECT_EQ(seat(13, 3u, 6003u, 1), 1);
    // A proven seat stays where it is while it is in use.
    EXPECT_EQ(seat(1, 9u, 5000u, 1), 0);
    EXPECT_EQ(seat(40, 2u, 5000u, 1), 0);
}

// Which source addresses each mode listens to.
void TestSourceAddresses() {
    const std::uint32_t own = 0xC0A8010Au;     // 192.168.1.10
    const std::uint32_t near = 0xC0A80114u;    // 192.168.1.20
    const std::uint32_t other = 0xC0A80214u;   // 192.168.2.20
    const std::uint32_t far = 0xC6336407u;     // 198.51.100.7
    const std::uint32_t mask24 = 0xFFFFFF00u;
    // A joiner: its host only, and nobody while the host isn't known.
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_JOIN, far, far, own, mask24), 1);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_JOIN, near, far, own, mask24), 0);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_JOIN, far, 0u, own, mask24), 0);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_JOIN, 0u, 0u, own, mask24), 0);
    // An internet host: anyone with an address.
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_HOST, far, 0u, own, mask24), 1);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_HOST, 0u, 0u, own, mask24), 0);
    // LAN: the home network, whatever its size; anyone when it isn't known.
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_LAN, near, 0u, own, mask24), 1);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_LAN, other, 0u, own, mask24), 0);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_LAN, far, 0u, own, mask24), 0);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_LAN, 0u, 0u, own, mask24), 0);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_LAN, other, 0u, own, 0xFFFF0000u), 1);
    EXPECT_EQ(gc_bbanet_source_ok(GC_BBA_NET_MODE_LAN, far, 0u, own, 0u), 1);
}

// One address never holds every seat, and one socket never holds two.
void TestSeatsPerAddress() {
    gc_bbanet_table table{};
    gc_bbanet_table_reset(&table);
    std::uint8_t mac[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x10};
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac, 0x0A000001u, 5000u, 100u, 7u), 1);
    mac[5] = 0x11;
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac, 0x0A000001u, 5000u, 100u, 7u), 0);
    unsigned seated = 1;
    for (unsigned i = 1; i < 20; ++i) {
        mac[5] = static_cast<std::uint8_t>(0x10 + i);
        seated += static_cast<unsigned>(
            gc_bbanet_hub_learn(&table, mac, 0x0A000001u, static_cast<std::uint16_t>(5000 + i), 100u, 7u));
    }
    EXPECT_EQ(seated, GC_BBA_NET_SEATS_PER_ADDRESS);
    // Friends elsewhere still get in.
    mac[5] = 0x80;
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac, 0x0A000002u, 5000u, 200u, 7u), 1);
    // A seated console's own hellos still count at the limit.
    mac[5] = 0x11;
    EXPECT_EQ(gc_bbanet_hub_learn(&table, mac, 0x0A000001u, 5001u, 300u, 7u), 1);
}

void TestLocalArpAndOwnMac() {
    const std::uint8_t peer_mac[6] = {0x00, 0x09, 0xBF, 0xAA, 0xBB, 0x01};
    const std::uint8_t peer_ip[4] = {169u, 254u, 10u, 20u};
    const std::uint8_t own_ip[4] = {169u, 254u, 10u, 10u};
    const std::uint8_t zero_ip[4] = {0u, 0u, 0u, 0u};
    const std::uint8_t zero_mac[6] = {0u, 0u, 0u, 0u, 0u, 0u};
    const std::uint8_t bcast[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};

    // Own-MAC destination helper.
    const auto to_self = make_eth(kOwnMac, peer_mac, 60u, 1u);
    const auto to_peer = make_eth(peer_mac, kOwnMac, 60u, 1u);
    EXPECT_EQ(gc_bbanet_is_to_own_mac(to_self.data(), 60u, kOwnMac), 1);
    EXPECT_EQ(gc_bbanet_is_to_own_mac(to_peer.data(), 60u, kOwnMac), 0);
    EXPECT_EQ(gc_bbanet_is_to_own_mac(to_self.data(), 13u, kOwnMac), 0);

    gc_bbanet_arp_table arp{};
    gc_bbanet_arp_reset(&arp);

    // Learn peer IP -> MAC from an incoming ARP packet; an IPv4 packet with
    // the same pair keeps it fresh.
    const auto peer_arp = make_arp_frame(bcast, peer_mac, 1u, peer_mac, peer_ip, zero_mac, own_ip);
    gc_bbanet_arp_learn_frame(&arp, peer_arp.data(), static_cast<std::uint32_t>(peer_arp.size()), kOwnMac, 500u);
    const auto peer_udp = make_ipv4_frame(bcast, peer_mac, peer_ip, own_ip);
    gc_bbanet_arp_learn_frame(&arp, peer_udp.data(), static_cast<std::uint32_t>(peer_udp.size()), kOwnMac, 1000u);

    // Outgoing normal ARP request asking for peer_ip should be answered locally.
    const auto arp_req = make_arp_frame(bcast, kOwnMac, 1u, kOwnMac, own_ip, zero_mac, peer_ip);
    std::array<std::uint8_t, GC_BBA_ARP_REPLY_BYTES> reply{};
    std::uint32_t reply_len = 0u;
    EXPECT_EQ(gc_bbanet_arp_answer(&arp, arp_req.data(), static_cast<std::uint32_t>(arp_req.size()), kOwnMac, 2000u,
                                   GC_BBA_NET_PEER_TIMEOUT_MS, reply.data(),
                                   static_cast<std::uint32_t>(reply.size()), &reply_len),
              1);
    EXPECT_EQ(reply_len, GC_BBA_ARP_REPLY_BYTES);
    EXPECT_EQ(std::memcmp(reply.data(), kOwnMac, 6u), 0);
    EXPECT_EQ(std::memcmp(reply.data() + 6u, peer_mac, 6u), 0);
    EXPECT_EQ(reply[21], 2u);  // ARP reply
    EXPECT_EQ(std::memcmp(reply.data() + 22u, peer_mac, 6u), 0);
    EXPECT_EQ(std::memcmp(reply.data() + 28u, peer_ip, 4u), 0);
    EXPECT_EQ(std::memcmp(reply.data() + 32u, kOwnMac, 6u), 0);
    EXPECT_EQ(std::memcmp(reply.data() + 38u, own_ip, 4u), 0);

    // Link-local DAD probe (spa == 0.0.0.0) and gratuitous ARP (spa == tpa) are NOT answered locally.
    const auto dad_probe = make_arp_frame(bcast, kOwnMac, 1u, kOwnMac, zero_ip, zero_mac, peer_ip);
    EXPECT_EQ(gc_bbanet_arp_answer(&arp, dad_probe.data(), static_cast<std::uint32_t>(dad_probe.size()), kOwnMac, 2000u,
                                   GC_BBA_NET_PEER_TIMEOUT_MS, reply.data(),
                                   static_cast<std::uint32_t>(reply.size()), &reply_len),
              0);
    const auto grat_arp = make_arp_frame(bcast, kOwnMac, 1u, kOwnMac, peer_ip, zero_mac, peer_ip);
    EXPECT_EQ(gc_bbanet_arp_answer(&arp, grat_arp.data(), static_cast<std::uint32_t>(grat_arp.size()), kOwnMac, 2000u,
                                   GC_BBA_NET_PEER_TIMEOUT_MS, reply.data(),
                                   static_cast<std::uint32_t>(reply.size()), &reply_len),
              0);

    // Expired entry (>= 10 s) is NOT answered locally.
    EXPECT_EQ(gc_bbanet_arp_answer(&arp, arp_req.data(), static_cast<std::uint32_t>(arp_req.size()), kOwnMac, 10999u,
                                   GC_BBA_NET_PEER_TIMEOUT_MS, reply.data(),
                                   static_cast<std::uint32_t>(reply.size()), &reply_len),
              1);
    EXPECT_EQ(gc_bbanet_arp_answer(&arp, arp_req.data(), static_cast<std::uint32_t>(arp_req.size()), kOwnMac, 11000u,
                                   GC_BBA_NET_PEER_TIMEOUT_MS, reply.data(),
                                   static_cast<std::uint32_t>(reply.size()), &reply_len),
              0);

    // ARP learning from ARP request refreshes entry; spoofed sha != eth_src is ignored.
    const std::uint8_t other_mac[6] = {0x00, 0x09, 0xBF, 0xAA, 0xBB, 0x99};
    const auto spoof_arp = make_arp_frame(bcast, peer_mac, 1u, other_mac, peer_ip, zero_mac, own_ip);
    gc_bbanet_arp_learn_frame(&arp, spoof_arp.data(), static_cast<std::uint32_t>(spoof_arp.size()), kOwnMac, 12000u);
    EXPECT_EQ(gc_bbanet_arp_answer(&arp, arp_req.data(), static_cast<std::uint32_t>(arp_req.size()), kOwnMac, 12500u,
                                   GC_BBA_NET_PEER_TIMEOUT_MS, reply.data(),
                                   static_cast<std::uint32_t>(reply.size()), &reply_len),
              0);

    const auto valid_arp = make_arp_frame(bcast, peer_mac, 1u, peer_mac, peer_ip, zero_mac, own_ip);
    gc_bbanet_arp_learn_frame(&arp, valid_arp.data(), static_cast<std::uint32_t>(valid_arp.size()), kOwnMac, 13000u);
    EXPECT_EQ(gc_bbanet_arp_answer(&arp, arp_req.data(), static_cast<std::uint32_t>(arp_req.size()), kOwnMac, 13500u,
                                   GC_BBA_NET_PEER_TIMEOUT_MS, reply.data(),
                                   static_cast<std::uint32_t>(reply.size()), &reply_len),
              1);
}

// The local ARP answer names a console only when nothing speaks against it:
// an IPv4 packet names nobody, and an address two consoles claim is left to
// the network until one has had it to itself for the peer timeout.
void TestArpAddressWithTwoClaims() {
    const std::uint8_t mac_a[6] = {0x00, 0x09, 0xBF, 0xAA, 0xBB, 0x01};
    const std::uint8_t mac_b[6] = {0x00, 0x09, 0xBF, 0xAA, 0xBB, 0x02};
    const std::uint8_t ip_a[4] = {169u, 254u, 10u, 20u};
    const std::uint8_t ip_a2[4] = {169u, 254u, 10u, 21u};
    const std::uint8_t own_ip[4] = {169u, 254u, 10u, 10u};
    const std::uint8_t zero_mac[6] = {0u, 0u, 0u, 0u, 0u, 0u};
    const std::uint8_t bcast[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
    gc_bbanet_arp_table arp{};
    gc_bbanet_arp_reset(&arp);
    // Who the local answer names for `ip`: 1 = A, 2 = B, 0 = nobody.
    const auto answer = [&](const std::uint8_t* ip, std::uint32_t now) {
        const auto ask = make_arp_frame(bcast, kOwnMac, 1u, kOwnMac, own_ip, zero_mac, ip);
        std::array<std::uint8_t, GC_BBA_ARP_REPLY_BYTES> reply{};
        std::uint32_t len = 0u;
        if (!gc_bbanet_arp_answer(&arp, ask.data(), static_cast<std::uint32_t>(ask.size()), kOwnMac, now,
                                  GC_BBA_NET_PEER_TIMEOUT_MS, reply.data(),
                                  static_cast<std::uint32_t>(reply.size()), &len))
            return 0;
        return std::memcmp(reply.data() + 6u, mac_a, 6u) == 0 ? 1 : 2;
    };
    const auto claim = [&](const std::uint8_t* mac, const std::uint8_t* ip, std::uint32_t now) {
        const auto frame = make_arp_frame(bcast, mac, 1u, mac, ip, zero_mac, own_ip);
        gc_bbanet_arp_learn_frame(&arp, frame.data(), static_cast<std::uint32_t>(frame.size()), kOwnMac, now);
    };
    const auto packet = [&](const std::uint8_t* mac, const std::uint8_t* ip, std::uint32_t now) {
        const auto frame = make_ipv4_frame(bcast, mac, ip, own_ip);
        gc_bbanet_arp_learn_frame(&arp, frame.data(), static_cast<std::uint32_t>(frame.size()), kOwnMac, now);
    };

    packet(mac_a, ip_a, 100u);
    EXPECT_EQ(answer(ip_a, 200u), 0);
    claim(mac_a, ip_a, 300u);
    EXPECT_EQ(answer(ip_a, 400u), 1);
    // B sends packets from A's address: A is still the one named.
    packet(mac_b, ip_a, 500u);
    EXPECT_EQ(answer(ip_a, 600u), 1);
    // B claims it by ARP: nobody is named, whoever speaks last or how often.
    claim(mac_b, ip_a, 700u);
    EXPECT_EQ(answer(ip_a, 800u), 0);
    claim(mac_b, ip_a, 900u);
    EXPECT_EQ(answer(ip_a, 1000u), 0);
    claim(mac_a, ip_a, 1100u);
    packet(mac_a, ip_a, 1200u);
    EXPECT_EQ(answer(ip_a, 1300u), 0);
    // Only A for the whole timeout: A is named again.
    claim(mac_a, ip_a, 5000u);
    EXPECT_EQ(answer(ip_a, 5100u), 0);
    claim(mac_a, ip_a, 1100u + GC_BBA_NET_PEER_TIMEOUT_MS);
    EXPECT_EQ(answer(ip_a, 11200u), 1);
    // A console that takes another address is not named for its old one.
    claim(mac_a, ip_a2, 11300u);
    EXPECT_EQ(answer(ip_a2, 11400u), 1);
    EXPECT_EQ(answer(ip_a, 11400u), 0);
    // A ninth console takes the entry unused for the longest.
    std::uint8_t mac_n[6] = {0x00, 0x09, 0xBF, 0xAA, 0xCC, 0x00};
    std::uint8_t ip_n[4] = {169u, 254u, 20u, 1u};
    for (std::uint8_t n = 1; n <= GC_BBA_NET_PEERS; ++n) {
        mac_n[5] = n;
        ip_n[3] = n;
        claim(mac_n, ip_n, 11500u + n);
        EXPECT_EQ(answer(ip_n, 11600u), 2);
    }
    EXPECT_EQ(answer(ip_a2, 11600u), 0);
}

void TestAdaptivePollBackoffAndHubSlots() {
    EXPECT_EQ(gc_bbanet_poll_ticks(100u, 80u, 10u), GC_BBA_NET_POLL_TICKS);
    EXPECT_EQ(gc_bbanet_poll_ticks(149u, 100u, 5u), GC_BBA_NET_POLL_TICKS);
    EXPECT_EQ(gc_bbanet_poll_ticks(150u, 100u, 0u), GC_BBA_NET_POLL_TICKS * 2u);
    EXPECT_EQ(gc_bbanet_poll_ticks(160u, 100u, 1u), GC_BBA_NET_POLL_TICKS * 2u);
    EXPECT_EQ(gc_bbanet_poll_ticks(170u, 100u, 2u), GC_BBA_NET_POLL_TICKS * 4u);
    EXPECT_EQ(gc_bbanet_poll_ticks(180u, 100u, 3u), GC_BBA_NET_POLL_TICKS * 4u);
    EXPECT_EQ(gc_bbanet_poll_ticks(190u, 100u, 4u), GC_BBA_NET_POLL_TICKS * 6u);
    EXPECT_EQ(gc_bbanet_poll_ticks(190u, 190u, 0u), GC_BBA_NET_POLL_TICKS);

    gc_bbanet_table table{};
    gc_bbanet_table_reset(&table);
    const std::uint8_t j0[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x10};
    const std::uint8_t j1[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0x11};
    const std::uint8_t bcast[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
    gc_bbanet_hub_learn(&table, j0, 0x0A000001u, 10001u, 100u, 7u);
    gc_bbanet_hub_learn(&table, j1, 0x0A000002u, 10002u, 100u, 7u);

    int local = 0;
    std::uint32_t mask = 0u;
    const auto bcast_from_j0 = make_eth(bcast, j0, 60u, 1u);
    gc_bbanet_hub_route_slots(&table, bcast_from_j0.data(), 60u, 0, kOwnMac, &local, &mask);
    EXPECT_EQ(local, 1);
    EXPECT_EQ(mask, 2u);

    const auto unicast_to_j1 = make_eth(j1, j0, 60u, 2u);
    gc_bbanet_hub_route_slots(&table, unicast_to_j1.data(), 60u, 0, kOwnMac, &local, &mask);
    EXPECT_EQ(local, 0);
    EXPECT_EQ(mask, 2u);
}

// A meeting-server Punch (RWBA kind 0x1B, 34 bytes) that reaches the game's
// socket after the menu handed it over: gc_rt.c's receive loop reads the
// kind and only acts on hello (1), frame (0) and bundle (2); every other
// kind goes to its last branch, which counts it in rx_refused and sends
// nothing. That branch can't run on the host (it is the IOS worker), so
// this checks what it relies on: the kind is read as 0x1B and no decoder
// takes the datagram for one of its own.
void TestMeetingPunchIsNotOurs() {
    uint8_t punch[34] = {'R', 'W', 'B', 'A', 1, 0x1B, 0, 26};
    std::memcpy(punch + 8, "KART42QX", 8);
    EXPECT_EQ(gc_bbanet_kind(punch, sizeof(punch)), 0x1B);
    const uint8_t* frame = nullptr;
    uint32_t frame_len = 0;
    EXPECT_EQ(gc_bbanet_decode(punch, sizeof(punch), &frame, &frame_len), 0);
    const uint8_t* frames[GC_BBA_NET_BUNDLE_MAX_RX];
    uint32_t lens[GC_BBA_NET_BUNDLE_MAX_RX];
    uint32_t count = 99;
    EXPECT_EQ(gc_bbanet_decode_bundle(punch, sizeof(punch), frames, lens, GC_BBA_NET_BUNDLE_MAX_RX, &count), 0);
    EXPECT_EQ(count, 0u);
    struct gc_bbanet_hello hello;
    EXPECT_EQ(gc_bbanet_decode_hello(punch, sizeof(punch), &hello), 0);
}

}  // namespace

int main() {
    TestConstantsAndLayout();
    TestMeetingPunchIsNotOurs();
    TestEncodeDecodeRoundTrip();
    TestEncodeAndDecodeRefusals();
    TestHelloEncodeDecodeAndAccept();
    TestHubTableExpiryAndRouting();
    TestPeerLearningReplacementAndRouting();
    TestOwnFrameFilter();
    TestBundleEncodeDecodeAndHostileInputs();
    TestTxQueueAndFlushTriggers();
    TestHelloTimingAndHostSuppression();
    TestSeatStaysWithItsAddress();
    TestSeatsPerAddress();
    TestSourceAddresses();
    TestHashMatchesItsPublishedResults();
    TestCheckRoundTrip();
    TestProvenJoinerGetsIn();
    TestLocalArpAndOwnMac();
    TestArpAddressWithTwoClaims();
    TestAdaptivePollBackoffAndHubSlots();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "gcbbanet tests passed" << std::endl;
    return 0;
}

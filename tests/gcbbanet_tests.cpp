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

}  // namespace

int main() {
    TestConstantsAndLayout();
    TestEncodeDecodeRoundTrip();
    TestEncodeAndDecodeRefusals();
    TestHelloEncodeDecodeAndAccept();
    TestHubTableExpiryAndRouting();
    TestPeerLearningReplacementAndRouting();
    TestOwnFrameFilter();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "gcbbanet tests passed" << std::endl;
    return 0;
}

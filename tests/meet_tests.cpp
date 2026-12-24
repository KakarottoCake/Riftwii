// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The meeting server's client (riftwii/meet.hpp). The byte vectors were
// made by RiftWii/riftwii-meet's own encoder (proto.Encode, merged main
// 848335e; Create and the two long Created at main 229c404, protocol
// version 2) from synthetic values, so the two sides agree on the wire.
#include "riftwii/meet.hpp"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { const auto a_ = (a); const auto b_ = (b); if (a_ != b_) { std::cerr << "FAILED: " #a " == " #b " (" << a_ << " != " << b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace vec {
// Challenge, 24 bytes
const std::uint8_t kChallenge[] = {
    0x52,0x57,0x42,0x41,0x01,0x1a,0x00,0x10,0xa0,0xa1,0xa2,0xa3,
    0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,0xac,0xad,0xae,0xaf,
};
// Created, 44 bytes: a version 1 server's, with no nonce
const std::uint8_t kCreated[] = {
    0x52,0x57,0x42,0x41,0x01,0x11,0x00,0x24,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x00,0x08,0x00,0x1e,
    0x00,0x0a,0xcb,0x00,0x71,0x05,0xd2,0x14,
};
// Created, 53 bytes: the long form, nonce 71..78, an unlisted room
const std::uint8_t kCreatedUnlisted[] = {
    0x52,0x57,0x42,0x41,0x01,0x11,0x00,0x2d,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x00,0x08,0x00,0x1e,
    0x00,0x0a,0xcb,0x00,0x71,0x05,0xd2,0x14,0x71,0x72,0x73,0x74,
    0x75,0x76,0x77,0x78,0x00,
};
// Created, 53 bytes: the same for a public room
const std::uint8_t kCreatedPublic[] = {
    0x52,0x57,0x42,0x41,0x01,0x11,0x00,0x2d,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x00,0x08,0x00,0x1e,
    0x00,0x0a,0xcb,0x00,0x71,0x05,0xd2,0x14,0x71,0x72,0x73,0x74,
    0x75,0x76,0x77,0x78,0x01,
};
// Joined, 90 bytes
const std::uint8_t kJoined[] = {
    0x52,0x57,0x42,0x41,0x01,0x13,0x00,0x52,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x03,0x00,0x1e,0x00,
    0x0a,0xc6,0x33,0x64,0x07,0x9c,0x42,0x00,0x05,0x02,0x00,0x01,
    0xcb,0x00,0x71,0x05,0xd2,0x14,0x00,0x00,0x00,0x00,0x00,0x00,
    0x51,0x52,0x53,0x54,0x55,0x56,0x57,0x58,0x02,0x04,0xc6,0x33,
    0x64,0x07,0x9c,0x41,0xc0,0xa8,0x01,0x14,0xd2,0x14,0x61,0x62,
    0x63,0x64,0x65,0x66,0x67,0x68,
};
// Error, 10 bytes
const std::uint8_t kError[] = {
    0x52,0x57,0x42,0x41,0x01,0x14,0x00,0x02,0x12,0x02,
};
// PeerJoin, 40 bytes
const std::uint8_t kPeerJoin[] = {
    0x52,0x57,0x42,0x41,0x01,0x15,0x00,0x20,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x00,0x06,0x04,0x00,0x64,0x40,0x00,0x09,
    0x04,0xd2,0x00,0x00,0x00,0x00,0x00,0x00,0x61,0x62,0x63,0x64,
    0x65,0x66,0x67,0x68,
};
// PeerGone, 40 bytes
const std::uint8_t kPeerGone[] = {
    0x52,0x57,0x42,0x41,0x01,0x15,0x00,0x20,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x00,0x07,0x02,0x02,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,
};
// Room, 41 bytes
const std::uint8_t kRoom[] = {
    0x52,0x57,0x42,0x41,0x01,0x17,0x00,0x21,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x00,0x08,0x01,0x00,0x01,0xcb,0x00,0x71,
    0x05,0xd2,0x14,0x00,0x00,0x00,0x00,0x00,0x00,0x51,0x52,0x53,
    0x54,0x55,0x56,0x57,0x58,
};
// Closed, 17 bytes
const std::uint8_t kClosed[] = {
    0x52,0x57,0x42,0x41,0x01,0x19,0x00,0x09,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x01,
};
// PunchReply, 34 bytes
const std::uint8_t kPunchReply[] = {
    0x52,0x57,0x42,0x41,0x01,0x1b,0x00,0x1a,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x00,0x01,0x51,0x52,0x53,0x54,0x55,0x56,
    0x57,0x58,0x71,0x72,0x73,0x74,0x75,0x76,0x77,0x78,
};
// Create, 52 bytes (nonce 71..78)
const std::uint8_t kCreate[] = {
    0x52,0x57,0x42,0x41,0x01,0x10,0x00,0x2c,0xa0,0xa1,0xa2,0xa3,
    0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,0xac,0xad,0xae,0xaf,
    0x01,0x47,0x4d,0x34,0x45,0x30,0x31,0x01,0x08,0x00,0x00,0x00,
    0x00,0xc0,0xa8,0x01,0x1e,0xd2,0x14,0x01,0x71,0x72,0x73,0x74,
    0x75,0x76,0x77,0x78,
};
// Join, 50 bytes
const std::uint8_t kJoin[] = {
    0x52,0x57,0x42,0x41,0x01,0x12,0x00,0x2a,0xa0,0xa1,0xa2,0xa3,
    0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,0xac,0xad,0xae,0xaf,
    0x4b,0x41,0x52,0x54,0x34,0x32,0x51,0x58,0x02,0x47,0x4d,0x34,
    0x45,0x30,0x31,0x01,0xde,0xad,0xbe,0xef,0x0a,0x00,0x00,0x02,
    0xc3,0x50,
};
// Keepalive, 33 bytes
const std::uint8_t kKeepalive[] = {
    0x52,0x57,0x42,0x41,0x01,0x16,0x00,0x19,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x03,
};
// Leave, 33 bytes
const std::uint8_t kLeave[] = {
    0x52,0x57,0x42,0x41,0x01,0x18,0x00,0x19,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x03,
};
// Punch, 34 bytes
const std::uint8_t kPunch[] = {
    0x52,0x57,0x42,0x41,0x01,0x1b,0x00,0x1a,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x03,0x00,0x51,0x52,0x53,0x54,0x55,0x56,
    0x57,0x58,0x71,0x72,0x73,0x74,0x75,0x76,0x77,0x78,
};
// Protocol version 3 (riftwii-meet branch room-join-limits), same values.
// Challenge3, 24 bytes
const std::uint8_t kChallenge3[] = {
    0x52,0x57,0x42,0x41,0x01,0x1a,0x00,0x10,0xa0,0xa1,0xa2,0xa3,
    0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,0x52,0x57,0x4d,0x33,
};
// Create3, 52 bytes
const std::uint8_t kCreate3[] = {
    0x52,0x57,0x42,0x41,0x01,0x10,0x00,0x2c,0xa0,0xa1,0xa2,0xa3,
    0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,0x52,0x57,0x4d,0x33,
    0x01,0x47,0x4d,0x34,0x45,0x30,0x31,0x01,0x08,0x00,0x00,0x00,
    0x00,0xc0,0xa8,0x01,0x1e,0xd2,0x14,0x03,0x71,0x72,0x73,0x74,
    0x75,0x76,0x77,0x78,
};
// Created3, 53 bytes
const std::uint8_t kCreated3[] = {
    0x52,0x57,0x42,0x41,0x01,0x11,0x00,0x2d,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x00,0x08,0x00,0x1e,
    0x00,0x0a,0xcb,0x00,0x71,0x05,0xd2,0x14,0x71,0x72,0x73,0x74,
    0x75,0x76,0x77,0x78,0x03,
};
// Join3, 58 bytes
const std::uint8_t kJoin3[] = {
    0x52,0x57,0x42,0x41,0x01,0x12,0x00,0x32,0xa0,0xa1,0xa2,0xa3,
    0xa4,0xa5,0xa6,0xa7,0xa8,0xa9,0xaa,0xab,0x52,0x57,0x4d,0x33,
    0x4b,0x41,0x52,0x54,0x34,0x32,0x51,0x58,0x01,0x47,0x4d,0x34,
    0x45,0x30,0x31,0x01,0x00,0x00,0x00,0x00,0xc0,0xa8,0x01,0x1e,
    0xd2,0x14,0x71,0x72,0x73,0x74,0x75,0x76,0x77,0x78,
};
// Joined3, 76 bytes
const std::uint8_t kJoined3[] = {
    0x52,0x57,0x42,0x41,0x01,0x13,0x00,0x44,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x03,0x00,0x1e,0x00,
    0x0a,0xc6,0x33,0x64,0x07,0x9c,0x42,0x00,0x05,0x01,0x00,0x01,
    0xcb,0x00,0x71,0x05,0xd2,0x14,0x00,0x00,0x00,0x00,0x00,0x00,
    0x51,0x52,0x53,0x54,0x55,0x56,0x57,0x58,0x71,0x72,0x73,0x74,
    0x75,0x76,0x77,0x78,
};
// Error3, 18 bytes
const std::uint8_t kError3[] = {
    0x52,0x57,0x42,0x41,0x01,0x14,0x00,0x0a,0x12,0x03,0x71,0x72,
    0x73,0x74,0x75,0x76,0x77,0x78,
};
// Keepalive3, 34 bytes
const std::uint8_t kKeepalive3[] = {
    0x52,0x57,0x42,0x41,0x01,0x16,0x00,0x1a,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,0x03,0x01,
};
// Room3, 57 bytes
const std::uint8_t kRoom3[] = {
    0x52,0x57,0x42,0x41,0x01,0x17,0x00,0x31,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x00,0x08,0x01,0x00,0x01,0xcb,0x00,0x71,
    0x05,0xd2,0x14,0x00,0x00,0x00,0x00,0x00,0x00,0x51,0x52,0x53,
    0x54,0x55,0x56,0x57,0x58,0x30,0x31,0x32,0x33,0x34,0x35,0x36,
    0x37,0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,
};
// Peer3, 56 bytes
const std::uint8_t kPeer3[] = {
    0x52,0x57,0x42,0x41,0x01,0x15,0x00,0x30,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x00,0x06,0x04,0x00,0x64,0x01,0x00,0x09,
    0x04,0xd2,0x00,0x00,0x00,0x00,0x00,0x00,0x61,0x62,0x63,0x64,
    0x65,0x66,0x67,0x68,0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,
    0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,
};
// Closed3, 33 bytes
const std::uint8_t kClosed3[] = {
    0x52,0x57,0x42,0x41,0x01,0x19,0x00,0x19,0x4b,0x41,0x52,0x54,
    0x34,0x32,0x51,0x58,0x01,0x30,0x31,0x32,0x33,0x34,0x35,0x36,
    0x37,0x38,0x39,0x3a,0x3b,0x3c,0x3d,0x3e,0x3f,
};
}  // namespace vec

namespace {

using namespace riftwii::meet;

using Bytes = std::vector<std::uint8_t>;

template <std::size_t N>
Bytes bytes_of(const std::uint8_t (&a)[N]) {
    return Bytes(a, a + N);
}

bool same(const Datagram& d, const Bytes& b) {
    return d.size == b.size() && std::memcmp(d.bytes.data(), b.data(), b.size()) == 0;
}

constexpr std::uint32_t ip4(unsigned a, unsigned b, unsigned c, unsigned d) {
    return (a << 24) | (b << 16) | (c << 8) | d;
}

const Addr kServer{ip4(198, 18, 0, 1), kServerPort};
const Addr kHostPublic{ip4(203, 0, 113, 5), 53780};
const Addr kPeer2Public{ip4(198, 51, 100, 7), 40001};
const Addr kPeer2Local{ip4(192, 168, 1, 20), 53780};

std::array<std::uint8_t, 8> test_nonce() {
    std::array<std::uint8_t, 8> n{};
    for (std::size_t i = 0; i < n.size(); ++i) n[i] = static_cast<std::uint8_t>(0x71 + i);
    return n;
}

RoomRequest lan_request() {
    RoomRequest r;
    r.mode = kModeLan;
    std::memcpy(r.game.data(), "GM4E01", 6);
    r.disc_rev = 1;
    r.max_players = 8;
    r.local = Addr{ip4(192, 168, 1, 30), 53780};
    return r;
}

struct Sent {
    Addr to;
    Datagram d;
};

class ListSink : public Sink {
public:
    void send(const Addr& to, const Datagram& d) override { sent.push_back({to, d}); }
    std::vector<Sent> sent;
    std::size_t count_to(const Addr& to, std::uint8_t kind) const {
        std::size_t n = 0;
        for (const Sent& s : sent) n += (s.to == to && s.d.bytes[5] == kind) ? 1 : 0;
        return n;
    }
};

void feed(Client& c, const Bytes& b, const Addr& from, std::uint32_t now, Sink& sink) {
    c.receive(b.data(), b.size(), from, now, sink);
}

void TestCodes() {
    Code c{};
    EXPECT_TRUE(parse_room_code("KART-42QX", c));
    EXPECT_EQ(format_room_code(c), std::string("KART-42QX"));
    EXPECT_TRUE(parse_room_code("kart42qx", c));
    EXPECT_EQ(format_room_code(c), std::string("KART-42QX"));
    EXPECT_TRUE(parse_room_code(" kart 42qx ", c));
    // Every way a friend might type or read out the same code.
    for (const char* typed : {"kart-42qx", "Kart-42Qx", "KART42QX", "kart 42qx", "  KART - 42QX  ", "k a r t 4 2 q x",
                              "KA-RT-42-QX", "\tKART\t42QX\t", "KART--42QX"}) {
        Code again{};
        EXPECT_TRUE(parse_room_code(typed, again));
        EXPECT_EQ(format_room_code(again), std::string("KART-42QX"));
    }
    EXPECT_TRUE(parse_room_code("KART-42QX-", c));  // a trailing dash is only a separator
    EXPECT_FALSE(parse_room_code("   ", c));
    EXPECT_FALSE(parse_room_code("KART\n42QX", c));  // a line break is not a separator
    EXPECT_FALSE(parse_room_code("KART-42Q0", c));  // 0 is not in the alphabet
    EXPECT_FALSE(parse_room_code("KART-42QI", c));
    EXPECT_FALSE(parse_room_code("KART-42O1", c));
    EXPECT_FALSE(parse_room_code("KART-42Q", c));
    EXPECT_FALSE(parse_room_code("KART-42QXZ", c));
    EXPECT_FALSE(parse_room_code("KART.42QX", c));
    EXPECT_FALSE(parse_room_code("", c));

    EXPECT_TRUE(is_private_ipv4(ip4(10, 1, 2, 3)));
    EXPECT_TRUE(is_private_ipv4(ip4(172, 16, 0, 1)));
    EXPECT_TRUE(is_private_ipv4(ip4(172, 31, 255, 1)));
    EXPECT_FALSE(is_private_ipv4(ip4(172, 32, 0, 1)));
    EXPECT_TRUE(is_private_ipv4(ip4(192, 168, 0, 1)));
    EXPECT_TRUE(is_private_ipv4(ip4(169, 254, 3, 4)));
    EXPECT_FALSE(is_private_ipv4(ip4(8, 8, 8, 8)));
    EXPECT_FALSE(is_private_ipv4(ip4(100, 64, 0, 1)));  // carrier-grade NAT space is not a LAN
    EXPECT_EQ(log_ip(ip4(203, 0, 113, 5)), std::string("203.0.x.x"));

    EXPECT_TRUE(usable_public(Addr{ip4(203, 0, 113, 5), 53780}));
    EXPECT_TRUE(usable_public(Addr{ip4(192, 168, 1, 2), 53780}));  // a server on the same LAN sees private ones
    EXPECT_FALSE(usable_public(Addr{ip4(203, 0, 113, 5), 0}));
    EXPECT_FALSE(usable_public(Addr{0, 53780}));
    EXPECT_FALSE(usable_public(Addr{ip4(0, 1, 2, 3), 53780}));
    EXPECT_FALSE(usable_public(Addr{ip4(127, 0, 0, 1), 53780}));
    EXPECT_FALSE(usable_public(Addr{ip4(224, 0, 0, 1), 53780}));
    EXPECT_FALSE(usable_public(Addr{ip4(240, 0, 0, 1), 53780}));
    EXPECT_FALSE(usable_public(Addr{0xFFFFFFFFu, 53780}));
}

void TestDecodeReference() {
    Message m;
    Bytes b = bytes_of(vec::kChallenge);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.kind, kChallenge);
    EXPECT_EQ(m.cookie[0], 0xA0);
    EXPECT_EQ(m.cookie[15], 0xAF);

    b = bytes_of(vec::kCreated);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(format_room_code(m.code), std::string("KART-42QX"));
    EXPECT_EQ(m.member_id, 0);
    EXPECT_EQ(m.max_players, 8);
    EXPECT_EQ(m.timeout_s, 30);
    EXPECT_EQ(m.keepalive_s, 10);
    EXPECT_TRUE(m.pub == kHostPublic);
    EXPECT_FALSE(m.has_nonce);

    b = bytes_of(vec::kCreatedPublic);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(format_room_code(m.code), std::string("KART-42QX"));
    EXPECT_TRUE(m.pub == kHostPublic);
    EXPECT_TRUE(m.has_nonce);
    EXPECT_TRUE(m.nonce == test_nonce());
    EXPECT_EQ(m.created_flags, kCreatePublic);
    b = bytes_of(vec::kCreatedUnlisted);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_TRUE(m.has_nonce);
    EXPECT_EQ(m.created_flags, 0);

    b = bytes_of(vec::kJoined);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.member_id, 3);
    EXPECT_EQ(m.gen, 5);
    EXPECT_EQ(m.peer_count, 2);
    EXPECT_EQ(m.peers[0].id, 0);
    EXPECT_EQ(m.peers[0].flags, kPeerHost);
    EXPECT_TRUE(m.peers[0].pub == kHostPublic);
    EXPECT_EQ(m.peers[0].pair[0], 0x51);
    EXPECT_EQ(m.peers[1].flags, kPeerSameNat);
    EXPECT_TRUE(m.peers[1].local == kPeer2Local);
    EXPECT_TRUE(m.pub == (Addr{ip4(198, 51, 100, 7), 40002}));

    b = bytes_of(vec::kError);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.for_kind, kJoin);
    EXPECT_EQ(m.reason, kErrNoSuchRoom);

    b = bytes_of(vec::kPeerJoin);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.gen, 6);
    EXPECT_EQ(m.peers[0].id, 4);

    b = bytes_of(vec::kPeerGone);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.peers[0].flags, kPeerGone);

    b = bytes_of(vec::kRoom);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.gen, 8);
    EXPECT_EQ(m.peer_count, 1);

    b = bytes_of(vec::kClosed);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.reason, 1);

    b = bytes_of(vec::kPunchReply);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.punch_flags, 1);
    EXPECT_TRUE(m.nonce == test_nonce());
}

void TestDecodeRefuses() {
    Message m;
    Bytes b = bytes_of(vec::kJoined);
    EXPECT_FALSE(decode(b.data(), b.size() - 1, m));  // short by a byte, and the length says otherwise
    Bytes longer = b;
    longer.push_back(0);
    EXPECT_FALSE(decode(longer.data(), longer.size(), m));
    longer[7] = static_cast<std::uint8_t>(longer[7] + 1);  // length now matches, payload too long for its count
    EXPECT_FALSE(decode(longer.data(), longer.size(), m));

    Bytes bad = b;
    bad[4] = 2;  // another version
    EXPECT_FALSE(decode(bad.data(), bad.size(), m));
    bad = b;
    bad[0] = 'X';
    EXPECT_FALSE(decode(bad.data(), bad.size(), m));
    bad = b;
    bad[45] = 8;  // eight peers: more than a room can list
    EXPECT_FALSE(decode(bad.data(), bad.size(), m));
    bad = b;
    bad[8] = '0';  // not in the code alphabet
    EXPECT_FALSE(decode(bad.data(), bad.size(), m));

    // A local address in an entry without the same-NAT flag.
    bad = bytes_of(vec::kPeerJoin);
    bad[26] = 192;
    bad[27] = 168;
    EXPECT_FALSE(decode(bad.data(), bad.size(), m));

    // Requests from consoles are never accepted by a console.
    bad = bytes_of(vec::kKeepalive);
    EXPECT_FALSE(decode(bad.data(), bad.size(), m));
    bad = bytes_of(vec::kCreate);
    EXPECT_FALSE(decode(bad.data(), bad.size(), m));

    // In-game LAN play kinds share the envelope and are not ours.
    const std::uint8_t hello[] = {'R', 'W', 'B', 'A', 1, 1, 0, 0};
    EXPECT_FALSE(decode(hello, sizeof(hello), m));

    std::vector<std::uint8_t> huge(kMaxDatagram + 1, 0);
    EXPECT_FALSE(decode(huge.data(), huge.size(), m));
    EXPECT_FALSE(decode(nullptr, 0, m));
}

void TestEncodeReference() {
    std::array<std::uint8_t, kCookieLen> cookie{};
    for (std::size_t i = 0; i < cookie.size(); ++i) cookie[i] = static_cast<std::uint8_t>(0xA0 + i);
    Code code{};
    EXPECT_TRUE(parse_room_code("KART-42QX", code));
    std::array<std::uint8_t, kTokenLen> token{};
    for (std::size_t i = 0; i < token.size(); ++i) token[i] = static_cast<std::uint8_t>(0x30 + i);
    Secret pair{};
    for (std::size_t i = 0; i < pair.size(); ++i) pair[i] = static_cast<std::uint8_t>(0x51 + i);

    Datagram d;
    RoomRequest create = lan_request();
    create.is_public = true;
    encode_create(cookie, create, test_nonce(), false, d);
    EXPECT_TRUE(same(d, bytes_of(vec::kCreate)));

    RoomRequest join = lan_request();
    join.mode = kModeNetplay;
    join.pack_hash = 0xDEADBEEFu;
    join.local = Addr{ip4(10, 0, 0, 2), 50000};
    encode_join(cookie, code, join, nullptr, d);
    EXPECT_TRUE(same(d, bytes_of(vec::kJoin)));

    encode_member(kKeepalive, code, token, 3, false, d);
    EXPECT_TRUE(same(d, bytes_of(vec::kKeepalive)));
    encode_member(kLeave, code, token, 3, false, d);
    EXPECT_TRUE(same(d, bytes_of(vec::kLeave)));
    encode_punch(code, 3, false, pair, test_nonce(), d);
    EXPECT_TRUE(same(d, bytes_of(vec::kPunch)));

    // A public or portless local address is never reported.
    RoomRequest odd = lan_request();
    odd.local = Addr{ip4(8, 8, 8, 8), 53780};
    encode_create(cookie, odd, test_nonce(), false, d);
    EXPECT_EQ(d.bytes[8 + 16 + 1 + 6 + 1 + 1 + 4], 0);
    EXPECT_EQ(d.bytes[8 + 16 + 1 + 6 + 1 + 1 + 4 + 5], 0);
}

// The request and its cookie round trip, up to where the server would answer.
void ask_to_create(Client& c, Sink& sink) {
    c.create(0, sink);
    feed(c, bytes_of(vec::kChallenge), kServer, 5, sink);
}
void ask_to_join(Client& c, const Code& code, Sink& sink) {
    c.join(code, 0, sink);
    feed(c, bytes_of(vec::kChallenge), kServer, 5, sink);
}

// A joiner: the cookie round trip, the room list, the Punch to the host and
// a same-NAT peer, and the keepalive and Leave.
void TestJoinFlow() {
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    Code code{};
    EXPECT_TRUE(parse_room_code("kart-42qx", code));
    c.join(code, 1000, sink);
    EXPECT_TRUE(c.state() == Client::State::asking);
    EXPECT_EQ(sink.sent.size(), 1u);
    EXPECT_EQ(sink.sent[0].d.bytes[5], kJoin);
    EXPECT_EQ(sink.sent[0].d.bytes[8], 0);  // zero cookie first

    // A Joined from anyone but the server is ignored, and so is one before
    // the server's Challenge: no request carried its cookie yet.
    feed(c, bytes_of(vec::kJoined), kHostPublic, 1010, sink);
    EXPECT_TRUE(c.state() == Client::State::asking);
    feed(c, bytes_of(vec::kJoined), kServer, 1015, sink);
    EXPECT_TRUE(c.state() == Client::State::asking);

    feed(c, bytes_of(vec::kChallenge), kServer, 1020, sink);
    EXPECT_EQ(sink.sent.size(), 2u);
    EXPECT_EQ(sink.sent[1].d.bytes[8], 0xA0);  // the cookie goes back
    EXPECT_EQ(sink.sent[1].d.bytes[23], 0xAF);

    feed(c, bytes_of(vec::kJoined), kServer, 1030, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);
    EXPECT_EQ(c.member_id(), 3);
    EXPECT_EQ(c.member_count(), 2u);
    const Member* host = c.find(0);
    EXPECT_TRUE(host != nullptr);
    const Member* peer2 = c.find(2);
    EXPECT_TRUE(peer2 != nullptr && peer2->entry.local == kPeer2Local);

    sink.sent.clear();
    c.tick(1040, sink);
    EXPECT_EQ(sink.count_to(kHostPublic, kPunch), 1u);
    EXPECT_EQ(sink.count_to(kPeer2Public, kPunch), 1u);
    c.tick(1090, sink);  // not yet 100 ms
    EXPECT_EQ(sink.sent.size(), 2u);
    c.tick(1140, sink);
    EXPECT_EQ(sink.count_to(kPeer2Local, kPunch), 1u);  // the local address in turn
    EXPECT_EQ(sink.count_to(kHostPublic, kPunch), 2u);  // the host has no local: public again

    // Punches that must not count: from an address the entry doesn't
    // allow, and with the wrong pair secret.
    feed(c, bytes_of(vec::kPunchReply), Addr{ip4(203, 0, 113, 6), 53780}, 1150, sink);
    EXPECT_FALSE(c.find(0)->open);
    Bytes wrong = bytes_of(vec::kPunchReply);
    wrong[18] ^= 0xFF;
    feed(c, wrong, kHostPublic, 1150, sink);
    EXPECT_FALSE(c.find(0)->open);

    feed(c, bytes_of(vec::kPunchReply), kHostPublic, 1160, sink);
    EXPECT_TRUE(c.find(0)->open);
    EXPECT_TRUE(c.find(0)->path == kHostPublic);
    EXPECT_EQ(c.connected_count(), 1u);
    EXPECT_EQ(c.opened_path_count(), 1u);
    EXPECT_TRUE(c.opened_path(0).path == kHostPublic);
    EXPECT_TRUE(c.opened_within(1160 + 1999, 2000));
    EXPECT_FALSE(c.opened_within(1160 + 2000, 2000));

    // Peer 2 punches us from its LAN address: answered there, and open.
    Datagram from2;
    encode_punch(code, 2, false, peer2->entry.pair, std::array<std::uint8_t, 8>{9, 9, 9, 9, 9, 9, 9, 9}, from2);
    sink.sent.clear();
    c.receive(from2.bytes.data(), from2.size, kPeer2Local, 1170, sink);
    EXPECT_EQ(sink.count_to(kPeer2Local, kPunch), 1u);
    EXPECT_EQ(sink.sent[0].d.bytes[17], 1);  // the reply flag
    EXPECT_EQ(sink.sent[0].d.bytes[26], 9);  // their nonce echoed
    EXPECT_TRUE(c.find(2)->open);
    EXPECT_TRUE(c.find(2)->path == kPeer2Local);

    // Open paths stop being punched; the keepalive is the reference one.
    sink.sent.clear();
    c.tick(1300, sink);
    EXPECT_TRUE(sink.sent.empty());
    c.tick(11030, sink);
    EXPECT_EQ(sink.sent.size(), 1u);
    EXPECT_TRUE(sink.sent[0].to == kServer);
    EXPECT_TRUE(same(sink.sent[0].d, bytes_of(vec::kKeepalive)));

    sink.sent.clear();
    c.leave(sink);
    EXPECT_TRUE(same(sink.sent[0].d, bytes_of(vec::kLeave)));
    EXPECT_TRUE(c.state() == Client::State::closed);
}

void TestRefusedAndSilent() {
    ListSink sink;
    Client refused(kServer, lan_request(), test_nonce());
    Code code{};
    EXPECT_TRUE(parse_room_code("KART42QX", code));
    refused.join(code, 0, sink);
    // Before the Challenge an Error is an earlier attempt's: not this one's.
    feed(refused, bytes_of(vec::kError), kServer, 5, sink);
    EXPECT_TRUE(refused.state() == Client::State::asking);
    feed(refused, bytes_of(vec::kChallenge), kServer, 8, sink);
    feed(refused, bytes_of(vec::kError), kServer, 10, sink);
    EXPECT_TRUE(refused.state() == Client::State::failed);
    EXPECT_TRUE(refused.failure() == Client::Failure::refused);
    EXPECT_EQ(refused.error_reason(), kErrNoSuchRoom);

    // An Error for the other request kind is not ours.
    Client create(kServer, lan_request(), test_nonce());
    create.create(0, sink);
    feed(create, bytes_of(vec::kChallenge), kServer, 5, sink);
    feed(create, bytes_of(vec::kError), kServer, 10, sink);
    EXPECT_TRUE(create.state() == Client::State::asking);

    // Nobody answers: a retry each second, then no_answer.
    ListSink quiet;
    Client lonely(kServer, lan_request(), test_nonce());
    lonely.create(0, quiet);
    for (std::uint32_t t = 50; t <= 7000; t += 50) lonely.tick(t, quiet);
    EXPECT_TRUE(lonely.state() == Client::State::failed);
    EXPECT_TRUE(lonely.failure() == Client::Failure::no_answer);
    EXPECT_EQ(quiet.sent.size(), 6u);
}

// The host's view: Created, then members come and go in roster order.
void TestHostRoster() {
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    ask_to_create(c, sink);
    feed(c, bytes_of(vec::kCreatedUnlisted), kServer, 10, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);
    EXPECT_EQ(format_room_code(c.code()), std::string("KART-42QX"));
    EXPECT_EQ(c.member_count(), 0u);
    EXPECT_EQ(c.max_players(), 8);
    EXPECT_FALSE(c.opened_within(10, 2000));

    // A Room list at generation 5: the Joined vector's list as a Room. Its
    // host entry is this console itself and is skipped; member 2 is added.
    Bytes joined = bytes_of(vec::kJoined);
    Bytes room5;
    const std::uint8_t head[] = {'R', 'W', 'B', 'A', 1, kRoom, 0, 0};
    room5.insert(room5.end(), head, head + 8);
    room5.insert(room5.end(), joined.begin() + 8, joined.begin() + 16);   // code
    room5.insert(room5.end(), joined.begin() + 43, joined.end());          // gen, count, entries
    room5[6] = 0;
    room5[7] = static_cast<std::uint8_t>(room5.size() - 8);
    feed(c, room5, kServer, 20, sink);
    EXPECT_EQ(c.member_count(), 1u);
    EXPECT_TRUE(c.find(0) == nullptr);

    // The reference Peer gives member 4 a carrier-grade NAT address
    // (100.64.0.9) as its public one: refused. The same with a public one.
    feed(c, bytes_of(vec::kPeerJoin), kServer, 30, sink);
    EXPECT_TRUE(c.find(4) == nullptr);
    Bytes peer_join = bytes_of(vec::kPeerJoin);
    const std::uint8_t public4[4] = {198, 51, 100, 44};
    std::memcpy(peer_join.data() + 20, public4, 4);
    feed(c, peer_join, kServer, 30, sink);  // gen 6: member 4 joins
    EXPECT_EQ(c.member_count(), 2u);
    EXPECT_TRUE(c.find(4) != nullptr);

    feed(c, bytes_of(vec::kPeerGone), kServer, 40, sink);  // gen 7: member 2 left
    EXPECT_EQ(c.member_count(), 1u);
    EXPECT_TRUE(c.find(2) == nullptr);

    // The gen-5 list again (late): older than the last full list, ignored,
    // and member 2 stays gone.
    feed(c, room5, kServer, 50, sink);
    EXPECT_TRUE(c.find(2) == nullptr);
    EXPECT_EQ(c.member_count(), 1u);

    // A Peer join no newer than the last full list is ignored.
    Bytes stale = peer_join;
    stale[16] = 0;
    stale[17] = 5;
    stale[18] = 9;  // a member 9 the list would already show
    feed(c, stale, kServer, 55, sink);
    EXPECT_TRUE(c.find(9) == nullptr);

    // Member 4 never answers the Punch: after five seconds it is unreachable.
    for (std::uint32_t t = 60; t <= 5200; t += 50) c.tick(t, sink);
    EXPECT_EQ(c.unreachable_count(), 1u);
    EXPECT_EQ(c.connected_count(), 0u);

    // Gen 8 lists only the host's own entry: member 4 is not in it and
    // nothing newer was seen, so it is gone.
    feed(c, bytes_of(vec::kRoom), kServer, 5210, sink);
    EXPECT_TRUE(c.find(4) == nullptr);
    EXPECT_EQ(c.member_count(), 0u);

    // A Closed for another code is ignored; ours closes the room.
    Bytes other = bytes_of(vec::kClosed);
    other[8] = 'Z';
    feed(c, other, kServer, 5300, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);
    feed(c, bytes_of(vec::kClosed), kServer, 5310, sink);
    for (std::uint32_t t = 5320; t <= 6800; t += 20) c.tick(t, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);
    c.tick(5310 + kCloseConfirmMs, sink);
    EXPECT_TRUE(c.state() == Client::State::closed);
    EXPECT_EQ(c.closed_reason(), 1);
}

// The host's Punch and its Closed in one batch (it pressed Start just as
// the path opened): the room is closed, and the path to the host is still
// there for the joiner to use (meetsession.cpp reads it after Closed).
void TestPunchThenClosed() {
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    Code code{};
    EXPECT_TRUE(parse_room_code("KART42QX", code));
    ask_to_join(c, code, sink);
    feed(c, bytes_of(vec::kJoined), kServer, 10, sink);
    EXPECT_TRUE(c.find(0) != nullptr);
    EXPECT_FALSE(c.opened_path_of(0).has_value());
    Datagram punch;
    encode_punch(code, 0, false, c.find(0)->entry.pair, std::array<std::uint8_t, 8>{4, 4, 4, 4, 4, 4, 4, 4}, punch);
    c.receive(punch.bytes.data(), punch.size, kHostPublic, 20, sink);
    feed(c, bytes_of(vec::kClosed), kServer, 21, sink);
    c.tick(21 + kCloseConfirmMs, sink);
    EXPECT_TRUE(c.state() == Client::State::closed);
    EXPECT_TRUE(c.opened_path_of(0) == kHostPublic);
}

// The host's PunchReply after the server's Closed (they travel different
// ways): the joiner still takes it, and only from its host.
void TestReplyAfterClosed() {
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    Code code{};
    EXPECT_TRUE(parse_room_code("KART42QX", code));
    ask_to_join(c, code, sink);
    feed(c, bytes_of(vec::kJoined), kServer, 10, sink);
    for (std::uint32_t t = 20; t <= 1100; t += 50) c.tick(t, sink);  // punching the host
    feed(c, bytes_of(vec::kClosed), kServer, 1120, sink);
    c.tick(1120 + kCloseConfirmMs, sink);
    EXPECT_TRUE(c.state() == Client::State::closed);
    // Member 2's Punch after Closed is not taken.
    Datagram from2;
    encode_punch(code, 2, false, c.find(2)->entry.pair, std::array<std::uint8_t, 8>{}, from2);
    c.receive(from2.bytes.data(), from2.size, kPeer2Public, 2630, sink);
    EXPECT_FALSE(c.find(2)->open);
    // A reply with the wrong secret neither.
    Bytes wrong = bytes_of(vec::kPunchReply);
    wrong[18] ^= 0xFF;
    feed(c, wrong, kHostPublic, 2640, sink);
    EXPECT_FALSE(c.opened_path_of(0).has_value());
    feed(c, bytes_of(vec::kPunchReply), kHostPublic, 2650, sink);
    EXPECT_TRUE(c.opened_path_of(0) == kHostPublic);
    EXPECT_TRUE(c.state() == Client::State::closed);
}

// A room whose 7 other seats fill, then turn over: a full list that drops
// member 1 and adds member 8 keeps 8 (the absent one goes first). Every
// path is kept although its member left (a joiner leaves once its path is
// open, and the host's launch must reach it): with the per-id table, for
// all 255 joiners a room can ever have.
Bytes room_list(const Code& code, std::uint16_t gen, std::uint8_t first, std::uint8_t last) {
    Bytes b = {'R', 'W', 'B', 'A', 1, kRoom, 0, 0};
    b.insert(b.end(), code.begin(), code.end());
    b.push_back(static_cast<std::uint8_t>(gen >> 8));
    b.push_back(static_cast<std::uint8_t>(gen));
    b.push_back(static_cast<std::uint8_t>(last - first + 1));
    for (unsigned id = first; id <= last; ++id) {
        const std::uint16_t port = static_cast<std::uint16_t>(40000 + id);
        const std::uint8_t entry[22] = {static_cast<std::uint8_t>(id), 0, 198, 51, 100, static_cast<std::uint8_t>(id),
                                        static_cast<std::uint8_t>(port >> 8), static_cast<std::uint8_t>(port),
                                        0, 0, 0, 0, 0, 0,
                                        static_cast<std::uint8_t>(id), 1, 2, 3, 4, 5, 6, 7};
        b.insert(b.end(), entry, entry + 22);
    }
    b[7] = static_cast<std::uint8_t>(b.size() - 8);
    return b;
}

void punch_from(Client& c, std::uint8_t id, std::uint32_t now, Sink& sink) {
    const Secret pair = {id, 1, 2, 3, 4, 5, 6, 7};
    Datagram d;
    encode_punch(c.code(), id, false, pair, std::array<std::uint8_t, 8>{}, d);
    c.receive(d.bytes.data(), d.size, Addr{ip4(198, 51, 100, id), static_cast<std::uint16_t>(40000 + id)}, now, sink);
}

// A Closed is checked with the server: while it still lists the room, the
// room stays open.
void TestClosedIsConfirmed() {
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    Code code{};
    EXPECT_TRUE(parse_room_code("KART42QX", code));
    ask_to_join(c, code, sink);
    feed(c, bytes_of(vec::kJoined), kServer, 10, sink);
    const std::uint32_t start = 6000;
    c.tick(start, sink);
    for (std::uint32_t t = start; t < start + 60000; t += 10) {
        const std::size_t before = sink.count_to(kServer, kKeepalive);
        feed(c, bytes_of(vec::kClosed), kServer, t, sink);
        c.tick(t, sink);
        // The server answers every second Keepalive (the others are lost).
        const std::size_t asked = sink.count_to(kServer, kKeepalive);
        if (asked != before && asked % 2 == 0) {
            Bytes list = bytes_of(vec::kRoom);
            feed(c, list, kServer, t + 5, sink);
        }
    }
    EXPECT_TRUE(c.state() == Client::State::in_room);
    // At most two questions a second.
    EXPECT_TRUE(sink.count_to(kServer, kKeepalive) <= 121u);
    // The host is there as long as the room, whatever a list leaves out.
    EXPECT_TRUE(c.find(0) != nullptr);
}

// A member's entry stays as it was first given, and one id is punched for
// three times five seconds at most, however often the lists change.
void TestMembersStayAsGiven() {
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    ask_to_create(c, sink);
    feed(c, bytes_of(vec::kCreatedUnlisted), kServer, 10, sink);
    feed(c, room_list(c.code(), 1, 1, 1), kServer, 20, sink);
    const Addr first = c.find(1)->entry.pub;
    Bytes other = room_list(c.code(), 2, 1, 1);
    other[24] = 77;  // the public address's last number
    other[33] ^= 0xFF;  // the pair secret
    feed(c, other, kServer, 30, sink);
    EXPECT_TRUE(c.find(1)->entry.pub == first);
    EXPECT_EQ(c.find(1)->entry.pair[0], 1);
    std::uint16_t gen = 3;
    std::uint32_t t = 40;
    for (int round = 0; round < 20; ++round) {
        for (std::uint32_t end = t + 6000; t < end; t += 50) c.tick(t, sink);
        feed(c, room_list(c.code(), gen++, 2, 2), kServer, t, sink);  // 1 left out
        EXPECT_TRUE(c.find(1) == nullptr);
        feed(c, room_list(c.code(), gen++, 1, 2), kServer, t, sink);  // and back
        EXPECT_TRUE(c.find(1) != nullptr);
    }
    EXPECT_TRUE(sink.count_to(first, kPunch) >= 3u * 45u);
    EXPECT_TRUE(sink.count_to(first, kPunch) <= 3u * 51u);
    // Its own Punch still opens the path.
    punch_from(c, 1, t, sink);
    EXPECT_TRUE(c.find(1)->open);
}

std::optional<Addr> joiner_path(std::uint8_t id) {
    return Addr{ip4(198, 51, 100, id), static_cast<std::uint16_t>(40000 + id)};
}

void TestRosterTurnsOver() {
    std::vector<PathSlot> table(kPathSlots, PathSlot{});
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    c.attach_path_table(table.data());
    ask_to_create(c, sink);
    feed(c, bytes_of(vec::kCreatedUnlisted), kServer, 10, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);
    feed(c, room_list(c.code(), 1, 1, 7), kServer, 20, sink);
    EXPECT_EQ(c.member_count(), 7u);
    for (std::uint8_t id = 1; id <= 7; ++id) punch_from(c, id, 30, sink);
    EXPECT_EQ(c.opened_path_count(), 7u);

    feed(c, room_list(c.code(), 2, 2, 8), kServer, 40, sink);
    EXPECT_EQ(c.member_count(), 7u);
    EXPECT_TRUE(c.find(1) == nullptr);
    EXPECT_TRUE(c.find(8) != nullptr);
    punch_from(c, 8, 50, sink);
    EXPECT_EQ(c.opened_path_count(), 8u);
    EXPECT_TRUE(c.opened_path_of(1) == joiner_path(1));  // the departed joiner's path survives
    EXPECT_TRUE(c.opened_path_of(8) == joiner_path(8));

    // Member 1 listed again (a list had only left it out): its own slot,
    // not a second path.
    feed(c, room_list(c.code(), 3, 1, 7), kServer, 60, sink);
    punch_from(c, 1, 70, sink);
    EXPECT_EQ(c.opened_path_count(), 8u);

    // Guests 9..24 come and go, seven at a time: all 24 paths are kept.
    std::uint16_t gen = 4;
    std::uint32_t now = 80;
    const auto turn_over = [&](unsigned last) {
        for (unsigned id = 9; id <= last; ++id) {
            const std::uint8_t first = static_cast<std::uint8_t>(id - 6);
            feed(c, room_list(c.code(), gen++, first, static_cast<std::uint8_t>(id)), kServer, ++now, sink);
            punch_from(c, static_cast<std::uint8_t>(id), ++now, sink);
        }
    };
    turn_over(24);
    EXPECT_EQ(c.opened_path_count(), 24u);
    bool all = true;
    for (unsigned id = 1; id <= 24; ++id) all = all && c.opened_path_of(static_cast<std::uint8_t>(id)) == joiner_path(static_cast<std::uint8_t>(id));
    EXPECT_TRUE(all);

    // A fresh room run to its last id, 255: every joiner's path is there.
    Client full(kServer, lan_request(), test_nonce());
    full.attach_path_table(table.data());
    ask_to_create(full, sink);
    feed(full, bytes_of(vec::kCreatedUnlisted), kServer, 10, sink);
    EXPECT_EQ(full.opened_path_count(), 0u);  // the table is cleared for the new room
    feed(full, room_list(full.code(), 1, 1, 7), kServer, 20, sink);
    for (std::uint8_t id = 1; id <= 7; ++id) punch_from(full, id, 30, sink);
    gen = 2;
    for (unsigned id = 8; id <= 255; ++id) {
        feed(full, room_list(full.code(), gen++, static_cast<std::uint8_t>(id - 6), static_cast<std::uint8_t>(id)), kServer, ++now, sink);
        punch_from(full, static_cast<std::uint8_t>(id), ++now, sink);
    }
    EXPECT_EQ(full.opened_path_count(), 255u);
    all = true;
    for (unsigned id = 1; id <= 255; ++id) all = all && full.opened_path_of(static_cast<std::uint8_t>(id)) == joiner_path(static_cast<std::uint8_t>(id));
    EXPECT_TRUE(all);
    EXPECT_TRUE(full.opened_path(0).id == 1 && full.opened_path(254).id == 255);
}

// Without a table a client keeps only the host's path (a joiner's need):
// a host's friends' paths are counted as not kept, never half-kept, which
// is why the Wii's host room doesn't open without one.
void TestPathsWithoutTable() {
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    ask_to_create(c, sink);
    feed(c, bytes_of(vec::kCreatedUnlisted), kServer, 10, sink);
    EXPECT_FALSE(c.has_path_table());
    feed(c, room_list(c.code(), 1, 1, 7), kServer, 20, sink);
    for (std::uint8_t id = 1; id <= 7; ++id) punch_from(c, id, 30, sink);
    EXPECT_EQ(c.connected_count(), 7u);
    EXPECT_EQ(c.opened_path_count(), 0u);
    EXPECT_EQ(c.untracked_path_count(), 7u);
    EXPECT_FALSE(c.opened_path_of(1).has_value());
}

// A same-NAT entry whose local address is not private: the server should
// never send it, and the console never punches it.
void TestHostileLocal() {
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    Code code{};
    EXPECT_TRUE(parse_room_code("KART42QX", code));
    ask_to_join(c, code, sink);
    Bytes joined = bytes_of(vec::kJoined);
    joined[76] = 8;
    joined[77] = 8;
    joined[78] = 8;
    joined[79] = 8;
    feed(c, joined, kServer, 10, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);
    EXPECT_TRUE(c.find(2) != nullptr && c.find(2)->entry.local == Addr{});
    sink.sent.clear();
    for (std::uint32_t t = 20; t <= 6000; t += 20) c.tick(t, sink);
    for (const Sent& s : sink.sent) EXPECT_TRUE(s.to.ip != ip4(8, 8, 8, 8));
    // About 50 punches to each public address, nothing more.
    EXPECT_TRUE(sink.count_to(kPeer2Public, kPunch) <= 51u);
}

// Entries whose public address is nowhere, loopback, broadcast or this
// Wii's own are dropped: nothing is ever sent there.
void TestHostilePublic() {
    Code code{};
    EXPECT_TRUE(parse_room_code("KART42QX", code));
    const std::uint8_t bad[][6] = {
        {0, 0, 0, 0, 0xD2, 0x14},          // 0.0.0.0:53780
        {127, 0, 0, 1, 0xD2, 0x14},        // loopback
        {255, 255, 255, 255, 0xD2, 0x14},  // broadcast
        {198, 51, 100, 9, 0, 0},           // port 0
        {198, 51, 100, 7, 0x9C, 0x42},     // this Wii's own public address (40002)
        {10, 0, 0, 5, 0xD2, 0x14},         // private, in the public field
        {172, 16, 4, 1, 0xD2, 0x14},
        {192, 168, 1, 20, 0xD2, 0x14},
        {169, 254, 3, 3, 0xD2, 0x14},
        {100, 64, 0, 9, 0xD2, 0x14},       // carrier-grade NAT
        {100, 127, 255, 1, 0xD2, 0x14},
    };
    for (const auto& addr : bad) {
        ListSink sink;
        Client c(kServer, lan_request(), test_nonce());
        ask_to_join(c, code, sink);
        Bytes joined = bytes_of(vec::kJoined);
        std::memcpy(joined.data() + 70, addr, 6);  // member 2's public address
        feed(c, joined, kServer, 10, sink);
        EXPECT_TRUE(c.state() == Client::State::in_room);
        EXPECT_TRUE(c.find(0) != nullptr);
        EXPECT_TRUE(c.find(2) == nullptr);
    }
    // A same-NAT local hint that is this Wii's own LAN address is dropped.
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    ask_to_join(c, code, sink);
    Bytes joined = bytes_of(vec::kJoined);
    const std::uint8_t own_lan[6] = {192, 168, 1, 30, 53780 >> 8, 53780 & 255};
    std::memcpy(joined.data() + 76, own_lan, 6);
    feed(c, joined, kServer, 10, sink);
    EXPECT_TRUE(c.find(2) != nullptr && c.find(2)->entry.local == Addr{});
    // The same address with another port is another Dolphin on the same
    // computer: kept, as the router may not loop its public address back.
    Client second(kServer, lan_request(), test_nonce());
    ask_to_join(second, code, sink);
    joined[81] ^= 1;
    feed(second, joined, kServer, 10, sink);
    const Addr neighbour{ip4(192, 168, 1, 30), 53780 ^ 1};
    EXPECT_TRUE(second.find(2) != nullptr && second.find(2)->entry.local == neighbour);
}

// A host takes only the Created for the Create in flight: same nonce, same
// public flag. An earlier attempt's reply can reach the next attempt's
// socket (same port), and a version 1 server's reply names no attempt.
Bytes relength(Bytes b) {
    b[6] = static_cast<std::uint8_t>((b.size() - kHeaderBytes) >> 8);
    b[7] = static_cast<std::uint8_t>(b.size() - kHeaderBytes);
    return b;
}

std::array<std::uint8_t, 8> other_nonce() {
    std::array<std::uint8_t, 8> n = test_nonce();
    n[7] ^= 0xFF;
    return n;
}

void TestCreatedForThisAttempt() {
    ListSink sink;

    // The Create sent carries this attempt's nonce.
    {
        Client c(kServer, lan_request(), test_nonce());
        ask_to_create(c, sink);
        EXPECT_EQ(sink.sent.back().d.size, 52u);
        EXPECT_TRUE(std::memcmp(sink.sent.back().d.bytes.data() + 44, test_nonce().data(), 8) == 0);
    }

    // An earlier attempt asked for a public room
    // (its nonce other_nonce()); this one, unlisted. The old Public Created
    // arrives first and is ignored; the right one is taken.
    {
        Client c(kServer, lan_request(), test_nonce());
        ask_to_create(c, sink);
        Bytes stale = bytes_of(vec::kCreatedPublic);
        const auto old = other_nonce();
        std::memcpy(stale.data() + 44, old.data(), old.size());
        feed(c, stale, kServer, 10, sink);
        EXPECT_TRUE(c.state() == Client::State::asking);
        EXPECT_EQ(c.dropped_created(), 1);
        feed(c, bytes_of(vec::kCreatedUnlisted), kServer, 20, sink);
        EXPECT_TRUE(c.state() == Client::State::in_room);
        EXPECT_EQ(format_room_code(c.code()), std::string("KART-42QX"));
    }

    // The same with the old reply unlisted and this attempt public.
    {
        RoomRequest pub = lan_request();
        pub.is_public = true;
        Client c(kServer, pub, test_nonce());
        ask_to_create(c, sink);
        Bytes stale = bytes_of(vec::kCreatedUnlisted);
        const auto old = other_nonce();
        std::memcpy(stale.data() + 44, old.data(), old.size());
        feed(c, stale, kServer, 10, sink);
        EXPECT_TRUE(c.state() == Client::State::asking);
        // Right nonce, wrong flag: not this request's room either.
        feed(c, bytes_of(vec::kCreatedUnlisted), kServer, 15, sink);
        EXPECT_TRUE(c.state() == Client::State::asking);
        feed(c, bytes_of(vec::kCreatedPublic), kServer, 20, sink);
        EXPECT_TRUE(c.state() == Client::State::in_room);
    }

    // Right nonce, wrong flag the other way round.
    {
        Client c(kServer, lan_request(), test_nonce());
        ask_to_create(c, sink);
        feed(c, bytes_of(vec::kCreatedPublic), kServer, 10, sink);
        EXPECT_TRUE(c.state() == Client::State::asking);
    }

    // A version 1 server's Created (no nonce) is never taken: the attempt
    // runs out as no answer, as against a server that drops the long Create.
    {
        ListSink quiet;
        Client c(kServer, lan_request(), test_nonce());
        ask_to_create(c, quiet);
        feed(c, bytes_of(vec::kCreated), kServer, 10, quiet);
        EXPECT_TRUE(c.state() == Client::State::asking);
        EXPECT_EQ(c.dropped_created(), 1);
        for (std::uint32_t t = 50; t <= 7000; t += 50) c.tick(t, quiet);
        EXPECT_TRUE(c.failure() == Client::Failure::no_answer);
    }

    // Backed out and opened again on the same port: the earlier attempt's
    // Error for its Create arrives before this attempt's Challenge and is
    // dropped; this attempt's room still comes.
    {
        Client c(kServer, lan_request(), test_nonce());
        c.create(0, sink);
        Bytes old_error = bytes_of(vec::kError);
        old_error[8] = kCreate;
        old_error[9] = kErrRateLimited;
        feed(c, old_error, kServer, 5, sink);
        EXPECT_TRUE(c.state() == Client::State::asking);
        feed(c, bytes_of(vec::kChallenge), kServer, 8, sink);
        EXPECT_EQ(sink.sent.back().d.bytes[5], kCreate);
        feed(c, bytes_of(vec::kCreatedUnlisted), kServer, 10, sink);
        EXPECT_TRUE(c.state() == Client::State::in_room);
    }

    // A Created after the room is up changes nothing.
    {
        Client c(kServer, lan_request(), test_nonce());
        ask_to_create(c, sink);
        feed(c, bytes_of(vec::kCreatedUnlisted), kServer, 10, sink);
        Bytes again = bytes_of(vec::kCreatedUnlisted);
        again[8] = '9';  // another code
        feed(c, again, kServer, 20, sink);
        EXPECT_EQ(format_room_code(c.code()), std::string("KART-42QX"));
    }

    // Decoding: only 44 or 53 bytes, and no unknown flag bit.
    Message m;
    Bytes unknown = bytes_of(vec::kCreatedPublic);
    unknown.back() = 0x05;
    EXPECT_FALSE(decode(unknown.data(), unknown.size(), m));
    for (std::size_t extra : {1u, 7u, 8u, 10u}) {
        Bytes b = bytes_of(vec::kCreated);
        b.insert(b.end(), extra, 0);
        b = relength(b);
        EXPECT_FALSE(decode(b.data(), b.size(), m));
    }
    Bytes cut = bytes_of(vec::kCreatedPublic);
    cut.pop_back();
    cut = relength(cut);
    EXPECT_FALSE(decode(cut.data(), cut.size(), m));
}

}  // namespace

// The version 3 forms, against the server's own encoder.
void TestTaggedReference() {
    std::array<std::uint8_t, kCookieLen> cookie{};
    Message m;
    Bytes b = bytes_of(vec::kChallenge3);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    cookie = m.cookie;
    Code code{};
    EXPECT_TRUE(parse_room_code("KART-42QX", code));
    RoomRequest request = lan_request();
    const auto nonce = test_nonce();
    Datagram d;
    encode_join(cookie, code, request, &nonce, d);
    EXPECT_TRUE(same(d, bytes_of(vec::kJoin3)));
    request.is_public = true;
    encode_create(cookie, request, nonce, true, d);
    EXPECT_TRUE(same(d, bytes_of(vec::kCreate3)));
    std::array<std::uint8_t, kTokenLen> token{};
    for (std::size_t i = 0; i < token.size(); ++i) token[i] = static_cast<std::uint8_t>(0x30 + i);
    encode_member(kKeepalive, code, token, 3, true, d);
    EXPECT_TRUE(same(d, bytes_of(vec::kKeepalive3)));

    b = bytes_of(vec::kCreated3);
    EXPECT_TRUE(decode(b.data(), b.size(), m));
    EXPECT_EQ(m.created_flags, kCreatePublic | kCreateTagged);
    for (const Bytes& with_nonce : {bytes_of(vec::kJoined3), bytes_of(vec::kError3)}) {
        EXPECT_TRUE(decode(with_nonce.data(), with_nonce.size(), m));
        EXPECT_TRUE(m.has_nonce && m.nonce == nonce);
    }
    for (const Bytes& with_tag : {bytes_of(vec::kRoom3), bytes_of(vec::kPeer3), bytes_of(vec::kClosed3)}) {
        EXPECT_TRUE(decode(with_tag.data(), with_tag.size(), m));
        EXPECT_TRUE(m.has_tag && m.token == token);
        // Any other length is refused.
        Bytes cut(with_tag.begin(), with_tag.end() - 1);
        cut[7] = static_cast<std::uint8_t>(cut[7] - 1);
        EXPECT_FALSE(decode(cut.data(), cut.size(), m));
    }
}

// From the marked cookie on, only messages with this attempt's nonce or this
// member's token count.
void TestTaggedJoin() {
    Code code{};
    EXPECT_TRUE(parse_room_code("KART-42QX", code));
    ListSink sink;
    Client c(kServer, lan_request(), test_nonce());
    c.join(code, 1000, sink);
    EXPECT_EQ(sink.sent.back().d.size, 50u);  // the first request is one any server reads
    feed(c, bytes_of(vec::kChallenge3), kServer, 1010, sink);
    EXPECT_TRUE(same(sink.sent.back().d, bytes_of(vec::kJoin3)));
    // A cookie without the mark changes nothing any more.
    const std::size_t sent = sink.sent.size();
    feed(c, bytes_of(vec::kChallenge), kServer, 1020, sink);
    EXPECT_EQ(sink.sent.size(), sent);

    Bytes other = bytes_of(vec::kError3);
    other.back() ^= 1;
    feed(c, bytes_of(vec::kError), kServer, 1030, sink);
    feed(c, other, kServer, 1030, sink);
    feed(c, bytes_of(vec::kJoined), kServer, 1030, sink);
    other = bytes_of(vec::kJoined3);
    other.back() ^= 1;
    feed(c, other, kServer, 1030, sink);
    EXPECT_TRUE(c.state() == Client::State::asking);
    feed(c, bytes_of(vec::kJoined3), kServer, 1040, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);
    EXPECT_EQ(c.member_count(), 1u);

    // Peer, Room and Closed: without a token, with another, with its own.
    feed(c, bytes_of(vec::kPeerJoin), kServer, 1050, sink);
    other = bytes_of(vec::kPeer3);
    other.back() ^= 1;
    feed(c, other, kServer, 1050, sink);
    EXPECT_EQ(c.member_count(), 1u);
    feed(c, bytes_of(vec::kPeer3), kServer, 1060, sink);
    EXPECT_EQ(c.member_count(), 2u);
    feed(c, bytes_of(vec::kRoom), kServer, 1070, sink);
    EXPECT_EQ(c.member_count(), 2u);
    feed(c, bytes_of(vec::kRoom3), kServer, 1080, sink);
    EXPECT_EQ(c.member_count(), 1u);

    c.tick(1040 + 10000, sink);
    EXPECT_EQ(sink.count_to(kServer, kKeepalive), 1u);
    for (const Sent& s : sink.sent) {
        if (s.d.bytes[5] == kKeepalive) EXPECT_TRUE(same(s.d, bytes_of(vec::kKeepalive3)));
    }

    feed(c, bytes_of(vec::kClosed), kServer, 11100, sink);
    other = bytes_of(vec::kClosed3);
    other.back() ^= 1;
    feed(c, other, kServer, 11100, sink);
    c.tick(11100 + kCloseConfirmMs, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);
    // Its own is final at once.
    feed(c, bytes_of(vec::kClosed3), kServer, 13000, sink);
    EXPECT_TRUE(c.state() == Client::State::closed);
    EXPECT_EQ(c.closed_reason(), 1);
}

void TestTaggedCreateAndRefusal() {
    RoomRequest request = lan_request();
    request.is_public = true;
    ListSink sink;
    Client c(kServer, request, test_nonce());
    c.create(1000, sink);
    EXPECT_EQ(sink.sent.back().d.bytes[43], kCreatePublic);
    feed(c, bytes_of(vec::kChallenge3), kServer, 1010, sink);
    EXPECT_TRUE(same(sink.sent.back().d, bytes_of(vec::kCreate3)));
    // The answer to a version 2 request is not this one's.
    feed(c, bytes_of(vec::kCreatedPublic), kServer, 1020, sink);
    EXPECT_TRUE(c.state() == Client::State::asking);
    feed(c, bytes_of(vec::kCreated3), kServer, 1030, sink);
    EXPECT_TRUE(c.state() == Client::State::in_room);

    Code code{};
    EXPECT_TRUE(parse_room_code("KART-42QX", code));
    Client j(kServer, lan_request(), test_nonce());
    j.join(code, 1000, sink);
    feed(j, bytes_of(vec::kChallenge3), kServer, 1010, sink);
    feed(j, bytes_of(vec::kError3), kServer, 1020, sink);
    EXPECT_TRUE(j.state() == Client::State::failed);
    EXPECT_EQ(j.error_reason(), kErrRoomFull);
}

int main() {
    TestCodes();
    TestDecodeReference();
    TestDecodeRefuses();
    TestEncodeReference();
    TestJoinFlow();
    TestRefusedAndSilent();
    TestHostRoster();
    TestRosterTurnsOver();
    TestPathsWithoutTable();
    TestPunchThenClosed();
    TestReplyAfterClosed();
    TestClosedIsConfirmed();
    TestMembersStayAsGiven();
    TestHostileLocal();
    TestHostilePublic();
    TestCreatedForThisAttempt();
    TestTaggedReference();
    TestTaggedJoin();
    TestTaggedCreateAndRefusal();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "meet tests passed" << std::endl;
    return 0;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <bearssl.h>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>
#include "gc_netplay.h"
#include "riftwii/netkeys.hpp"
#include "riftwii/netlobby.hpp"
#include "rtwnet.h"
#include "session.hpp"

extern "C" {
void net_stream(const uint8_t*, const uint8_t*, uint32_t, uint8_t*, uint32_t);
void net_mac(const uint8_t*, const uint8_t*, uint32_t, uint8_t*);
void net_tag(const uint8_t*, const uint8_t*, const uint8_t*, uint32_t, const uint8_t*, uint32_t, uint8_t*);
}

using namespace riftwii;
using Bytes = std::vector<uint8_t>;

// Exercise the plugin's actual wire path, including IOS omitting the
// sender port, a lost Welcome and a corrupted Start.
static rwp_host services{};
const rwp_host& riftwii::plugin::host() { return services; }
static std::deque<Bytes> inbox[lobby::max_room_links + 1];
static void quiet_log(const char*, ...) {}

static void prepare_room(lobby::Session* consoles, unsigned count) {
    using namespace riftwii::lobby;
    for (auto& queue : inbox) queue.clear();
    services.log = quiet_log;
    services.translate = [](const char* text) { return text; };
    services.background_running = []() -> uint32_t { return 0; };
    services.udp_close = [](int32_t) {};
    services.milliseconds = []() -> uint32_t { return 1000; };
    services.udp_send = [](int32_t, uint32_t, uint16_t port, const void* data, uint32_t size) -> int32_t {
        assert(port >= 53790 && port <= 53790 + max_room_links);
        const auto* bytes = static_cast<const uint8_t*>(data);
        inbox[port - 53790].emplace_back(bytes, bytes + size);
        return size;
    };
    services.udp_receive = [](int32_t socket, uint32_t* ip, uint16_t* port, void* data, uint32_t capacity) -> int32_t {
        if (inbox[socket].empty()) return 0;
        const auto& bytes = inbox[socket].front();
        const auto size = bytes.size();
        assert(size <= capacity);
        // All guests share one address, as in a local Dolphin run.
        *ip = socket ? 0x0a000001 : 0x0a000002;
        *port = 0;
        std::memcpy(data, bytes.data(), size);
        inbox[socket].pop_front();
        return size;
    };
    services.udp_broadcast = [](int32_t, uint16_t, const void*, uint32_t) -> int32_t { return 0; };
    services.stream_open = [](const char*, const char*) -> void* { return &services; };
    services.stream_close = [](void*) -> int32_t { return 0; };
    services.stream_write = [](void*, const void*, uint32_t size) { return size; };
    for (unsigned index = 0; index < count; ++index) {
        auto* console = &consoles[index];
        console->crypto = {[](uint8_t* secret, uint8_t* public_key) {
            static uint8_t seed = 1;
            std::memset(secret, seed++, 32);
            NetPublic(secret, public_key);
        }, NetDerive, net_seal, net_open, nullptr};
        console->socket = index;
        console->port = 53790 + console->socket;
        auto& identity = console->identity;
        std::strcpy(identity.game, "ABCD01");
        std::strcpy(identity.build, "test");
        std::strcpy(identity.title, "Example");
        auto& self = identity.members[0];
        std::strcpy(self.name, "Player");
        self.ip.set(index ? 0x0a000002 : 0x0a000001);
        self.port.set(console->port);
        self.token.set(42 + console->socket);
    }
    auto& server = consoles[0];
    server.hosting = true;
    server.page = Page::Room;
    server.room.roster = server.identity;
    server.room.roster.session.set(42);
    server.room.roster.type = Type::Roster;
}

static void paired_room() {
    using namespace riftwii::lobby;
    Session consoles[2];
    prepare_room(consoles, 2);
    auto& server = consoles[0];
    auto& client = consoles[1];
    client.connect({0x0a000001, server.port});
    client.pump(1000);
    server.pump(1000);
    assert(inbox[1].size() == 3);
    inbox[1].clear();
    client.pump(1400);
    server.pump(1400);
    client.pump(1400);
    assert(client.page == Page::Room);
    assert(!std::memcmp(server.channels[0].link.key, client.channels[0].link.key, 32));
    server.start(1500);
    server.pump(1500);
    assert(inbox[1].front().size() == sizeof(Packet) + NET_OVERHEAD);
    inbox[1].front()[8] ^= 1;
    client.pump(1500);
    assert(client.page == Page::Room && client.channels[0].link.rejected == 1);
    server.pump(1620);
    client.pump(1620);
    server.pump(1620);
    assert(server.page == Page::Ready);
    server.pump(1621);
    client.pump(1621);
    assert(client.page == Page::Ready);
}

static void full_wii_room() {
    using namespace riftwii::lobby;
    Session consoles[6];
    prepare_room(consoles, 6);
    auto& server = consoles[0];
    for (unsigned index = 1; index < 6; ++index) {
        auto& client = consoles[index];
        client.identity.members[0].seats = index == 2 || index == 4 ? 0 : 1;
        client.connect({0x0a000001, server.port});
        client.pump(1000);
    }
    server.pump(1000);
    assert(server.room.roster.count == 6);
    for (unsigned index = 1; index < 6; ++index) {
        consoles[index].pump(1000);
        assert(consoles[index].page == Page::Room);
    }
    server.pump(1100);
    server.start(1500);
    server.pump(1500);
    for (unsigned index = 1; index < 5; ++index) consoles[index].pump(1500);
    server.pump(1510);
    assert(server.page == Page::Starting);
    consoles[5].pump(1520);
    server.pump(1530);
    assert(server.page == Page::Ready);
    server.pump(1540);
    for (unsigned index = 1; index < 6; ++index) {
        consoles[index].pump(1540);
        assert(consoles[index].page == Page::Ready);
    }
    static unsigned installed;
    server.crypto.install = [](unsigned slot, uint32_t ip, uint16_t port, const net_link* link) {
        assert(slot < 5 && ip == 0x0a000002 && port == 53791 + slot && link->received);
        installed |= 1u << slot;
    };
    server.leave(true);
    assert(installed == 0x1f);
}

static Bytes hex(const char* text) {
    Bytes result;
    while (*text) {
        unsigned byte;
        assert(std::sscanf(text, "%2x", &byte) == 1);
        result.push_back(byte);
        text += 2;
    }
    return result;
}

static void vectors() {
    // RFC 8439 sections 2.3.2, 2.5.2 and 2.8.2.
    auto key = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    auto nonce = hex("000000090000004a00000000");
    Bytes block(64), tag(16);
    net_stream(key.data(), nonce.data(), 1, block.data(), block.size());
    assert(block == hex("10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e"
                        "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e"));
    key = hex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b");
    const uint8_t message[] = "Cryptographic Forum Research Group";
    net_mac(key.data(), message, sizeof(message) - 1, tag.data());
    assert(tag == hex("a8061dc1305136c6c22b8baf0c0127a9"));
    key = hex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
    nonce = hex("070000004041424344454647");
    const auto aad = hex("50515253c0c1c2c3c4c5c6c7");
    const uint8_t plain[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    Bytes data(plain, plain + sizeof(plain) - 1);
    net_stream(key.data(), nonce.data(), 1, data.data(), data.size());
    assert(data == hex("d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
                       "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
                       "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
                       "3ff4def08e4b7a9de576d26586cec64b6116"));
    net_tag(key.data(), nonce.data(), aad.data(), aad.size(), data.data(), data.size(), tag.data());
    assert(tag == hex("1ae10b594f09e26a7e902ecbd0600691"));
}

static void agreement() {
    // RFC 7748 section 6.1, Alice and Bob.
    auto alice = hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    auto bob = hex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    lobby::Packet hello, welcome;
    welcome.type = lobby::Type::Welcome;
    NetPublic(alice.data(), hello.public_key);
    NetPublic(bob.data(), welcome.public_key);
    assert(!std::memcmp(hello.public_key, hex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a").data(), 32));
    assert(!std::memcmp(welcome.public_key, hex("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f").data(), 32));
    Bytes shared(welcome.public_key, welcome.public_key + 32);
    assert(br_ec_c25519_m31.mul(shared.data(), 32, alice.data(), 32, BR_EC_curve25519));
    assert(shared == hex("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742"));
    net_link host{}, guest{}, other{};
    assert(NetDerive(&host, bob.data(), &hello, &welcome, true));
    assert(NetDerive(&guest, alice.data(), &hello, &welcome, false));
    assert(!std::memcmp(host.key, guest.key, 32));
    welcome.echo.set(1);
    assert(NetDerive(&other, bob.data(), &hello, &welcome, true));
    assert(std::memcmp(host.key, other.key, 32));
    welcome.echo.set(0);
    bob[3] ^= 1;
    NetPublic(bob.data(), welcome.public_key);
    assert(NetDerive(&other, bob.data(), &hello, &welcome, true));
    assert(std::memcmp(host.key, other.key, 32));
    std::memset(hello.public_key, 0, 32);
    assert(!NetDerive(&other, bob.data(), &hello, &welcome, true));
}

static void setup_packets() {
    // Compare every possible setup length (including partial blocks) to
    // the vendored implementation, independent of our round-trip tests.
    net_link sender{}, receiver{};
    sender.direction = NET_SETUP;
    receiver.direction = NET_SETUP + 1;
    for (unsigned index = 0; index < 32; ++index) sender.key[index] = receiver.key[index] = index;
    for (unsigned size = 1; size <= 1400; ++size) {
        Bytes wire(size + NET_OVERHEAD);
        for (unsigned index = 0; index < size; ++index) wire[index] = index + size;
        const auto plain = wire;
        assert(!net_seal(&sender, wire.data(), size, wire.size() - 1));
        assert(net_seal(&sender, wire.data(), size, wire.size()) == wire.size());
        uint8_t nonce[12] = {NET_SETUP};
        std::memcpy(nonce + 8, wire.data() + size, 4);
        Bytes expected = plain;
        br_poly1305_ctmul32_run(sender.key, nonce, expected.data(), size, nullptr, 0,
                                expected.data() + size + 4, br_chacha20_ct_run, 1);
        assert(!std::memcmp(expected.data(), wire.data(), size));
        assert(!std::memcmp(expected.data() + size + 4, wire.data() + size + 4, 16));
        assert(net_open(&receiver, wire.data(), wire.size()) == size);
        assert(!std::memcmp(plain.data(), wire.data(), size));
    }
}

static void round_trip(const uint8_t* packet, unsigned size) {
    assert(size);
    net_link sender{}, receiver{};
    sender.direction = NET_GAME;
    receiver.direction = NET_GAME + 1;
    Bytes wire(packet, packet + size);
    const uint32_t magic = gc_net_word(packet);
    wire.resize(size + NET_GAME_OVERHEAD);
    assert(net_seal(&sender, wire.data(), size, wire.size()) == wire.size());
    for (unsigned offset : {0u, 4u, size / 2, size, size + 15}) {
        auto damaged = wire;
        damaged[offset] ^= 1;
        const auto before = damaged;
        assert(!net_game_open(&receiver, damaged.data(), damaged.size(), magic));
        assert(before == damaged && !receiver.received);
    }
    assert(receiver.rejected == 5);
    auto other = receiver;
    other.key[2] = 1;
    assert(!net_game_open(&other, wire.data(), wire.size(), magic));
    assert(!net_game_open(&sender, wire.data(), wire.size(), magic));
    auto replay = wire;
    assert(net_game_open(&receiver, wire.data(), wire.size(), magic) == size);
    assert(!std::memcmp(wire.data(), packet, size));
    assert(!net_game_open(&receiver, replay.data(), replay.size(), magic));
    assert(net_seal(&sender, wire.data(), size, wire.size()) == wire.size());
    assert(wire != replay);
    sender.sent = UINT32_MAX;
    assert(!net_seal(&sender, wire.data(), size, wire.size()));
}

// Both consoles send before receiving, so each carries one frame of
// unacknowledged history. Change one button every frame and lose nothing.
static void traffic(bool cube) {
    auto consoles = std::make_unique<gc_netplay[]>(2);
    wnet_sync remotes[2]{};
    net_link links[2]{};
    unsigned totals[2]{};
    for (unsigned side = 0; side < 2; ++side) {
        links[side].direction = NET_GAME + side;
        auto& console = consoles[side];
        console.role = side ? GC_NET_GUEST : GC_NET_HOST;
        console.delay = 4;
        console.links = 1;
        console.seats = 1;
        console.total = 2;
        console.first = side;
        console.peers[0].first = 1 - side;
        console.peers[0].seats = 1;
        console.peers[0].session = 42;
        wnet_seat_map mapping{};
        assert(wnet_seat_map_init(&mapping, side ? WNET_ROLE_GUEST : WNET_ROLE_HOST, 2, 1, side));
        wnet_sync_init(&remotes[side], &mapping, 4, 1, 0);
    }
    for (unsigned frame = 1; frame <= 60; ++frame) {
        uint8_t wire[2][GC_NET_BYTES + NET_GAME_OVERHEAD]{};
        unsigned sizes[2];
        for (unsigned side = 0; side < 2; ++side) {
            unsigned size;
            if (cube) {
                uint8_t pads[48]{};
                pads[0] = frame & 1;
                gc_net_capture(&consoles[side], pads);
                assert(gc_net_sample_input(&consoles[side]));
                size = gc_net_encode_for(&consoles[side], 0, wire[side]);
            } else {
                wnet_seat_input input[WNET_MAX_SEATS]{};
                input[0].dev_type = WNET_DEV_CORE;
                input[0].hold = frame & 1;
                assert(wnet_sync_record_local(&remotes[side], frame + 3, input, 0));
                size = wnet_encode_packet(&remotes[side], wire[side], WNET_MAX_PACKET_BYTES, nullptr, 0);
            }
            totals[side] += size;
            sizes[side] = net_seal(&links[side], wire[side], size, sizeof(wire[side]));
            assert(sizes[side] == size + NET_GAME_OVERHEAD);
        }
        for (unsigned side = 0; side < 2; ++side) {
            const auto peer = 1 - side;
            const auto magic = cube ? GC_NET_MAGIC : WNET_MAGIC_INPUT;
            const auto size = net_game_open(&links[side], wire[peer], sizes[peer], magic);
            assert(size);
            if (cube) {
                assert(gc_net_receive_from(&consoles[side], 0, wire[peer], size));
                consoles[side].frame = frame;
            } else {
                wnet_rx_info info{};
                assert(wnet_decode_packet(&remotes[side], wire[peer], size, &info));
            }
        }
    }
    for (unsigned side = 0; side < 2; ++side) {
        std::printf("%s %s, 60 sends: %u -> %u bytes\n", cube ? "GameCube" : "Wii", side ? "guest" : "host",
                    totals[side], totals[side] + 60 * NET_GAME_OVERHEAD);
    }
}

static void packets() {
    uint8_t packet[GC_NET_BYTES]{};
    wnet_sync host{}, guest{}, watch{};
    wnet_seat_map mapping{};
    assert(wnet_seat_map_init(&mapping, WNET_ROLE_HOST, 2, 1, 0));
    wnet_sync_init(&host, &mapping, 8, 1, 0);
    assert(wnet_seat_map_init(&mapping, WNET_ROLE_GUEST, 2, 1, 1));
    wnet_sync_init(&guest, &mapping, 8, 1, 0);
    assert(wnet_seat_map_init(&mapping, WNET_ROLE_WATCH, 2, 0, 0));
    wnet_sync_init(&watch, &mapping, 8, 1, 0);
    wnet_seat_input input[WNET_MAX_SEATS]{};
    input[0].dev_type = WNET_DEV_CORE;
    input[0].hold = 8;
    wnet_rx_info info{};
    for (auto* player : {&host, &guest}) {
        assert(wnet_sync_record_local(player, 8, input, 0));
        auto size = wnet_encode_packet(player, packet, WNET_MAX_PACKET_BYTES, nullptr, 0);
        std::printf("Wii %s: %u bytes\n", player == &host ? "host" : "guest", unsigned(size));
        round_trip(packet, size);
        assert(wnet_decode_packet(player == &host ? &guest : &host, packet, size, &info));
    }
    wnet_watch_peer observer{};
    wnet_watch_peer_init(&observer, 1, 53802, 8);
    auto size = wnet_encode_watch_packet(&host, &observer, 8, packet, WNET_MAX_PACKET_BYTES, nullptr, 0);
    round_trip(packet, size);
    assert(wnet_decode_watch_packet(&watch, packet, size, &info));
    round_trip(packet, wnet_encode_watch_ack(&watch, 53802, packet, sizeof(packet)));
    round_trip(packet, wnet_encode_packet(&host, packet, WNET_MAX_PACKET_BYTES, nullptr, 1));
    for (unsigned role : {GC_NET_HOST, GC_NET_GUEST}) {
        auto play = std::make_unique<gc_netplay>();
        play->role = role;
        play->links = play->seats = play->peers[0].seats = 1;
        play->total = 2;
        play->first = role == GC_NET_GUEST;
        play->peers[0].first = 1 - play->first;
        play->delay = 4;
        uint8_t pads[48] = {1};
        gc_net_capture(play.get(), pads);
        assert(gc_net_sample_input(play.get()));
        size = gc_net_encode_for(play.get(), 0, packet);
        std::printf("GameCube %s: %u bytes\n", role == GC_NET_HOST ? "host" : "guest", unsigned(size));
        round_trip(packet, size);
    }
}

int main() {
    vectors();
    agreement();
    setup_packets();
    paired_room();
    full_wii_room();
    packets();
    traffic(false);
    traffic(true);
}

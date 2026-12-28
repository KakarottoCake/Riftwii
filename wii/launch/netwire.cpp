// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netwire.hpp"

#include <cstring>
#include "entropy.hpp"
#include "gc_netplay.h"
#include "log.hpp"
#include "riftwii/meet.hpp"
#include "riftwii/netkeys.hpp"
#include "riftwii/netlobby.hpp"
#include "riftwii/netplaypacks.hpp"

namespace riftwii::wii {
namespace {

// Only the room that just closed can supply launch keys. Never put them
// in the settings file, which survives a reboot and can be copied.
struct Peer {
    uint32_t ip;
    uint16_t port;
    net_link setup, game;
};
Peer peers[lobby::max_room_links];

// The setup's traffic since the room closed (LogRoomTraffic).
struct Traffic {
    uint32_t sent, refused;
    s32 send_error;           // the last refusal's, 0 for none
    uint32_t good;            // from a room console, and passed its check
    uint32_t unverified;      // from a room console's address and port, but failed its check
    uint32_t other_port;      // from a room console's address, another port
    uint16_t other_port_seen;
    uint32_t stranger;        // from any other address
    uint32_t too_long;
};
Traffic traffic;

void generate(uint8_t* secret, uint8_t* public_key) {
    EntropyTake(secret, 32);
    NetPublic(secret, public_key);
}

void install(unsigned slot, uint32_t ip, uint16_t port, const net_link* link) {
    if (slot >= lobby::max_room_links || !ip || !link->direction) return;
    Peer& peer = peers[slot];
    peer.ip = ip;
    peer.port = port;
    std::memcpy(peer.setup.key, link->key, 32);
    peer.setup.direction = NET_SETUP + (link->direction & 1);
    peer.game = peer.setup;
    peer.game.direction = NET_GAME + (link->direction & 1);
}

Peer* find(uint32_t ip, uint16_t port) {
    for (auto& peer : peers) {
        if (peer.ip && peer.ip == ip && peer.port == port) return &peer;
    }
    return nullptr;
}
}  // namespace

rwp_net_crypto RoomCrypto() {
    for (auto& peer : peers) peer = {};
    traffic = {};
    return {generate, NetDerive, net_seal, net_open, install};
}

#ifdef RIFTWII_TEST_BUILD
// On Wii the final handoff happens after the SD log has closed.
void LogRoomSetup() {
    for (const auto& peer : peers) {
        if (!peer.setup.received) continue;
        logf("Netplay: verified setup through packet %u and rejected %u late or invalid packets.\n",
             static_cast<unsigned>(peer.setup.received), static_cast<unsigned>(peer.setup.rejected));
    }
}
#endif

bool TakeGameLink(uint32_t ip, uint16_t port, net_link& result) {
    auto* peer = find(ip, port);
    if (!peer || !peer->game.direction) return false;
    result = peer->game;
    logf("Netplay: verified setup through packet %u and rejected %u late or invalid packets.\n",
         static_cast<unsigned>(peer->setup.received), static_cast<unsigned>(peer->setup.rejected));
    peer->game = {};
    return true;
}

void RoomOpenWays(s32 socket) {
    // The meeting protocol's Punch, which both setup and game ignore.
    meet::Datagram punch;
    meet::encode_punch(meet::Code{}, 0, true, meet::Secret{}, {}, punch);
    for (const auto& peer : peers) {
        if (!peer.ip) continue;
        sockaddr_in target{};
        target.sin_family = AF_INET;
        target.sin_port = htons(peer.port);
        target.sin_addr.s_addr = htonl(peer.ip);
        constexpr socklen_t ios_address_bytes = 8;  // IOS refuses 16 (wiinethook.cpp)
        net_sendto(socket, punch.bytes.data(), punch.size, 0, reinterpret_cast<sockaddr*>(&target), ios_address_bytes);
    }
}

void LogRoomTraffic() {
    const uint32_t arrived =
        traffic.good + traffic.unverified + traffic.other_port + traffic.stranger + traffic.too_long;
    if (!traffic.sent && !arrived) return;  // it failed before the consoles' setup, or without netplay
    logf("Netplay: since the room closed this console sent %u packets (%u refused, last error %d) and %u arrived.\n",
         static_cast<unsigned>(traffic.sent), static_cast<unsigned>(traffic.refused),
         static_cast<int>(traffic.send_error), static_cast<unsigned>(arrived));
    if (!arrived) {
        logf("Netplay: nothing came from any console. The other console stopped before its setup, or a router let "
             "nothing through; the other console's report tells which.\n");
        return;
    }
    logf("Netplay: %u of them were good, %u failed their check, %u came from a player's address but another port "
         "(last %u), %u from elsewhere, %u were too long.\n",
         static_cast<unsigned>(traffic.good), static_cast<unsigned>(traffic.unverified),
         static_cast<unsigned>(traffic.other_port), static_cast<unsigned>(traffic.other_port_seen),
         static_cast<unsigned>(traffic.stranger), static_cast<unsigned>(traffic.too_long));
}

s32 RoomSend(s32 socket, const void* data, s32 size, u32 flags, sockaddr* address, socklen_t length) {
    const auto& target = *reinterpret_cast<sockaddr_in*>(address);
    auto* peer = find(ntohl(target.sin_addr.s_addr), ntohs(target.sin_port));
    if (!peer || size <= 0 || size > static_cast<s32>(kNetPackBytes)) return -1;
    alignas(32) uint8_t wire[kNetPackBytes + NET_OVERHEAD];
    std::memcpy(wire, data, size);
    const auto bytes = net_seal(&peer->setup, wire, size, sizeof(wire));
    if (!bytes) return -1;
    const s32 result = net_sendto(socket, wire, bytes, flags, address, length);
    ++traffic.sent;
    if (result < 0) {
        ++traffic.refused;
        traffic.send_error = result;
    }
    return result;
}

s32 RoomReceive(s32 socket, void* data, s32 capacity, u32 flags, sockaddr* address, socklen_t* length,
                bool cube_input) {
    alignas(32) uint8_t wire[kNetPackBytes + NET_OVERHEAD + 1];
    const s32 got = net_recvfrom(socket, wire, sizeof(wire), flags, address, length);
    if (got <= 0) return got;
    if (got > capacity + NET_OVERHEAD || got >= static_cast<s32>(sizeof(wire))) {
        ++traffic.too_long;
        return 0;
    }
    auto& from = *reinterpret_cast<sockaddr_in*>(address);
    bool known_address = false, known_port = false;
    for (auto& peer : peers) {
        if (!peer.ip || peer.ip != ntohl(from.sin_addr.s_addr)) continue;
        known_address = true;
        if (from.sin_port && ntohs(from.sin_port) != peer.port) continue;
        known_port = true;
        auto bytes = net_open(&peer.setup, wire, got);
        // GameCube may already be sending input when its last setup reply
        // was lost. Preserve that receive counter for the in-game blob.
        if (!bytes && cube_input && got <= capacity + NET_GAME_OVERHEAD)
            bytes = net_game_open(&peer.game, wire, got, GC_NET_MAGIC);
        if (!bytes) continue;
        from.sin_port = htons(peer.port);
        std::memcpy(data, wire, bytes);
        ++traffic.good;
        return bytes;
    }
    if (known_port) {
        ++traffic.unverified;
    } else if (known_address) {
        ++traffic.other_port;
        traffic.other_port_seen = ntohs(from.sin_port);
    } else {
        ++traffic.stranger;
    }
    return 0;
}

}  // namespace riftwii::wii

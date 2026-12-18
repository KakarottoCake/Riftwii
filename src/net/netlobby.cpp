// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netlobby.hpp"

#include <cstring>

namespace riftwii::lobby {

uint32_t Word::get() const {
    uint32_t value = 0;
    for (uint8_t byte : bytes) value = (value << 8) | byte;
    return value;
}

void Word::set(uint32_t value) {
    for (int index = 3; index >= 0; --index) {
        bytes[index] = static_cast<uint8_t>(value);
        value >>= 8;
    }
}

template <unsigned Size>
static bool printable(const char (&text)[Size]) {
    for (unsigned index = 0; index < Size; ++index) {
        const unsigned char byte = text[index];
        if (!byte) return index != 0;
        if (byte < 32 || byte > 126) return false;
    }
    return false;
}

unsigned players(const Packet& packet) {
    unsigned total = 0;
    for (unsigned index = 0; index < packet.count; ++index) total += packet.members[index].seats;
    return total;
}

unsigned watching(const Packet& packet) {
    unsigned total = 0;
    for (unsigned index = 0; index < packet.count; ++index) {
        if (!packet.members[index].seats) ++total;
    }
    return total;
}

bool valid(const Packet& packet, unsigned bytes) {
    static_assert(sizeof(Packet) < 1000 && alignof(Packet) == 1);
    if (bytes != sizeof(Packet) || std::memcmp(packet.magic, "RWL\1", 4) || packet.type > Type::Go ||
        packet.reason > Reason::WatchersOff || packet.count < 1 || packet.count > max_members ||
        packet.recipient >= packet.count || packet.cube > 1 || packet.watchers > 1 || packet.fresh > (packet.cube ? 0 : 1) ||
        packet.free > 4 ||
        (packet.slack != 2 && packet.slack != 4 && packet.slack != 8) || !printable(packet.game) ||
        std::strlen(packet.game) != 6 || !printable(packet.title) || !printable(packet.build)) return false;
    if (packet.type == Type::Hello && packet.count != 1) return false;
    for (unsigned index = 0; index < packet.count; ++index) {
        const Member& member = packet.members[index];
        if (!printable(member.name) || member.seats > 4 || !member.ip.get() || !member.port.get() ||
            member.port.get() > 65535 || !member.token.get()) return false;
    }
    return players(packet) <= 4 && watching(packet) <= 8;
}

bool playable(const Packet& packet) {
    // GameCube has three links including spectators. Wii needs one playing
    // peer and takes its two spectators separately, by address only.
    if (!packet.members[0].seats || packet.count < 2) return false;
    if (packet.cube) return packet.count <= 4;
    return packet.count - watching(packet) == 2 && watching(packet) <= 2;
}

int Room::find(uint32_t ip, unsigned port) const {
    for (unsigned index = 1; index < roster.count; ++index) {
        const Member& member = roster.members[index];
        if (member.ip.get() == ip && member.port.get() == port) return index;
    }
    return -1;
}

Reason Room::join(const Packet& hello, uint32_t ip, unsigned port, uint32_t now) {
    if (!valid(hello, sizeof(hello)) || hello.type != Type::Hello || !ip || !port || port > 65535)
        return Reason::Game;
    if (std::strcmp(hello.build, roster.build)) return Reason::Build;
    if (std::strcmp(hello.game, roster.game) || hello.revision != roster.revision || hello.cube != roster.cube)
        return Reason::Game;
    if (hello.mods.get() != roster.mods.get()) return Reason::Mods;
    const Member& guest = hello.members[0];
    const int previous = find(ip, port);
    if (previous >= 0) {
        if (guest.token.get() == roster.members[previous].token.get()) {
            seen[previous] = now;
            return Reason::Ok;
        }
        // The same console came back (it left and joined again before
        // its old entry timed out): the new one takes its place.
        remove(previous);
    }
    if (!guest.seats && !roster.watchers) return Reason::WatchersOff;
    const unsigned observers = watching(roster);
    // The same limits playable() starts with: GameCube links four consoles
    // at most, watchers included; Wii takes one other player and two
    // watchers.
    const bool cube_full = roster.cube && roster.count >= 4;
    const bool wii_full = !roster.cube && (guest.seats ? roster.count - observers >= 2 : observers >= 2);
    if (roster.count >= max_members || players(roster) + guest.seats > 4 || cube_full || wii_full)
        return Reason::Full;
    Member& member = roster.members[roster.count];
    member = guest;
    member.ip.set(ip);
    member.port.set(port);
    member.ping.set(0);
    seen[roster.count++] = now;
    return Reason::Ok;
}

void Room::remove(unsigned index) {
    if (!index || index >= roster.count) return;
    --roster.count;
    for (; index < roster.count; ++index) {
        roster.members[index] = roster.members[index + 1];
        seen[index] = seen[index + 1];
        acknowledged[index] = acknowledged[index + 1];
    }
    roster.members[index] = Member{};
    acknowledged[index] = false;
}

void Room::expire(uint32_t now) {
    for (unsigned index = roster.count - 1; index; --index) {
        if (now - seen[index] >= timeout_ms) remove(index);
    }
}

bool Room::ready() const {
    for (unsigned index = 1; index < roster.count; ++index) {
        if (!acknowledged[index]) return false;
    }
    return playable(roster);
}

std::string address(uint32_t ip, unsigned port) {
    std::string result;
    for (int shift = 24; shift >= 0; shift -= 8) {
        if (shift != 24) result += '.';
        result += std::to_string((ip >> shift) & 255);
    }
    if (port) result += ":" + std::to_string(port);
    return result;
}

NetplayConfig config(const Packet& packet, uint16_t local_port, uint32_t host_ip, uint16_t host_port) {
    NetplayConfig result;
    if (!valid(packet, sizeof(packet)) || !playable(packet)) return result;
    result.port = local_port;
    // The room's Controls (Quick, Normal, Smooth) are slack 2, 4 or 8.
    // GameCube netplay adds slack to the measured travel time, so that
    // goes through as it is. Wii netplay already waits at least 9 frames,
    // tuned for low traffic (WNET_DEFAULT_DELAY), and adds slack on top:
    // Normal keeps that tuned delay and only Smooth adds frames.
    if (packet.cube) result.slack = packet.slack;
    else result.slack = packet.slack >= 8 ? 4 : 0;
    result.seats = packet.members[packet.recipient].seats;
    // Every console gets the line, so a guest's log says what it starts from.
    if (!packet.cube && packet.fresh) result.other_lines.push_back("save fresh");
    if (packet.recipient) {
        result.role = NetplayConfig::Role::Guest;
        result.peers.push_back(address(host_ip, host_port));
    } else {
        result.role = NetplayConfig::Role::Host;
        for (unsigned index = 1; index < packet.count; ++index) {
            const Member& member = packet.members[index];
            if (!packet.cube && !member.seats) result.other_lines.push_back("watcher " + address(member.ip.get()));
            else result.peers.push_back(address(member.ip.get(), member.port.get()));
        }
    }
    return result;
}

}  // namespace riftwii::lobby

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

// The countdown and the settings file must agree, even when a watcher
// joined between two players or an earlier player took a second seat.
unsigned first_seat(const Packet& packet) {
    unsigned first = 0;
    for (unsigned index = 0; index < packet.recipient; ++index) first += packet.members[index].seats;
    return first;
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
    if (bytes != sizeof(Packet) || std::memcmp(packet.magic, "RWL\1", 4) || packet.type > Type::Seats ||
        packet.reason > Reason::Removed || packet.count < 1 || packet.count > max_members ||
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

unsigned seat_limit(const Packet& packet, unsigned index) {
    if (index >= packet.count || !packet.members[index].seats) return 0;
    return 4 - players(packet) + packet.members[index].seats;
}

bool playable(const Packet& packet) {
    // GameCube has three links including spectators. Wii takes one to four
    // playing consoles over the host's star links, with its two spectators
    // separate, by address only. A host may play alone for a watcher.
    if (!packet.members[0].seats || packet.count < 2) return false;
    if (packet.cube) return packet.count <= 4;
    const unsigned playing = packet.count - watching(packet);
    return playing <= max_players_wii && watching(packet) <= max_watchers_wii;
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
    for (const uint32_t address : removed) {
        if (address == ip) return Reason::Removed;
    }
    if (!guest.seats && !roster.watchers) return Reason::WatchersOff;
    const unsigned observers = watching(roster);
    // The same limits playable() starts with: GameCube links four consoles
    // at most, watchers included; Wii takes up to four playing consoles
    // and two watchers.
    const bool cube_full = roster.cube && roster.count >= 4;
    const bool wii_full = !roster.cube &&
                          (guest.seats ? roster.count - observers >= max_players_wii
                                       : observers >= max_watchers_wii);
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

void Room::remove_for_good(unsigned index) {
    if (!index || index >= roster.count) return;
    removed[removals++ % max_removed] = roster.members[index].ip.get();
    remove(index);
}

bool Room::reseat(unsigned index, unsigned seats) {
    if (!index || !seats || seats > seat_limit(roster, index)) return false;
    roster.members[index].seats = static_cast<uint8_t>(seats);
    return true;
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

bool public_ipv4(const char* text, unsigned length, uint32_t& ip) {
    if (text == nullptr || length == 0 || length > 64) return false;
    const auto space = [](char byte) { return byte == ' ' || byte == '\t' || byte == '\r' || byte == '\n'; };
    unsigned at = 0;
    while (at < length && space(text[at])) ++at;
    uint32_t value = 0;
    for (int part = 0; part < 4; ++part) {
        if (part != 0) {
            if (at >= length || text[at] != '.') return false;
            ++at;
        }
        unsigned number = 0, digits = 0;
        while (at < length && text[at] >= '0' && text[at] <= '9' && digits < 4) {
            number = number * 10 + static_cast<unsigned>(text[at] - '0');
            ++digits;
            ++at;
        }
        if (digits == 0 || digits > 3 || number > 255) return false;
        value = (value << 8) | number;
    }
    while (at < length && space(text[at])) ++at;
    if (at != length) return false;
    const unsigned first = value >> 24, second = (value >> 16) & 255;
    const bool unreachable = first == 0 || first == 10 || first == 127 || first >= 224 ||
                             (first == 100 && second >= 64 && second < 128) ||
                             (first == 169 && second == 254) || (first == 172 && second >= 16 && second < 32) ||
                             (first == 192 && second == 168);
    if (unreachable) return false;
    ip = value;
    return true;
}

NetplayConfig config(const Packet& packet, uint16_t local_port, uint32_t host_ip, uint16_t host_port) {
    NetplayConfig result;
    if (!valid(packet, sizeof(packet)) || !playable(packet)) return result;
    result.port = local_port;
    // The room's Button delay (Short, Normal, Long) are slack 2, 4 or 8, added
    // to the measured travel time by GameCube and Wii netplay alike.
    result.slack = packet.slack;
    result.seats = packet.members[packet.recipient].seats;
    // Every console gets the line, so a guest's log says what it starts from.
    if (!packet.cube && packet.fresh) result.other_lines.push_back("save fresh");
    // A Wii guest's seat range starts after the host and the guests that
    // joined before it, matching the order the host lists its peer lines.
    if (!packet.cube && packet.recipient && result.seats) {
        result.other_lines.push_back("start " + std::to_string(first_seat(packet)));
    }
    if (packet.recipient) {
        result.role = NetplayConfig::Role::Guest;
        result.peers.push_back(address(host_ip, host_port));
    } else {
        result.role = NetplayConfig::Role::Host;
        unsigned seats[max_members]{};
        for (unsigned index = 1; index < packet.count; ++index) {
            const Member& member = packet.members[index];
            if (!packet.cube && !member.seats) {
                result.other_lines.push_back("watcher " + address(member.ip.get()));
                continue;
            }
            seats[result.peers.size()] = member.seats;
            result.peers.push_back(address(member.ip.get(), member.port.get()));
        }
        if (packet.cube) result.other_lines.push_back(FormatPeerSeats(seats, result.peers.size()));
    }
    return result;
}

}  // namespace riftwii::lobby

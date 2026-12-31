// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

#include "riftwii/netplayconfig.hpp"

namespace riftwii::lobby {

constexpr unsigned max_members = 12;
constexpr unsigned timeout_ms = 5000;
// A Wii room has at most four playing consoles (four seats between them)
// and two watchers; GameCube keeps its four links including spectators.
constexpr unsigned max_players_wii = 4;
constexpr unsigned max_watchers_wii = 2;
constexpr unsigned max_room_links = max_players_wii - 1 + max_watchers_wii;
// Start asks every console to save its settings and answer Ack; Go, sent
// only once all have, starts the countdown everywhere. Seats is a guest
// asking the host for another number of controllers; the answer is the next
// Roster.
enum class Type : uint8_t { Announce, Hello, Welcome, Refuse, Roster, Ping, Pong, Leave, Start, Ack, Go, Seats };
enum class Reason : uint8_t { Ok, Build, Game, Mods, Full, WatchersOff, Removed };

// Byte-only wire fields keep the layout identical on PowerPC and the host.
struct Word {
    uint8_t bytes[4]{};
    uint32_t get() const;
    void set(uint32_t value);
};

struct Member {
    Word ip, port, token, ping;
    char name[21]{};
    uint8_t seats = 1;
};

struct Packet {
    char magic[4] = {'R', 'W', 'L', 1};
    Type type = Type::Hello;
    Reason reason = Reason::Ok;
    char game[7]{}, title[65]{}, build[65]{};
    Word mods, session, echo;
    uint8_t revision = 0, cube = 0, slack = 4, watchers = 1;
    // Wii rooms: 1 when everyone, the host too, starts from a fresh save
    // instead of the host's (docs/WIINETPLAY.md, section 6).
    uint8_t fresh = 0;
    uint8_t count = 1, recipient = 0, reserved = 0;  // Older announcements used this byte for free seats.
    Member members[max_members]{};
    uint8_t public_key[32]{};  // Hello and Welcome only
};

bool valid(const Packet& packet, unsigned bytes);
unsigned players(const Packet& packet);
unsigned first_seat(const Packet& packet);
unsigned watching(const Packet& packet);
bool playable(const Packet& packet);
// The most controllers this member can have beside everyone else's; 0 for a
// watcher, who joined without a seat and keeps none.
unsigned seat_limit(const Packet& packet, unsigned index);
std::string address(uint32_t ip, unsigned port = 0);
// The public IPv4 address in an address-lookup site's answer: a dotted
// address, perhaps with spaces or a line break around it, at most 64 bytes.
// False for anything else, and for an address friends on the internet
// couldn't reach (private, shared, loopback, link-local, multicast).
bool public_ipv4(const char* text, unsigned length, uint32_t& ip);
NetplayConfig config(const Packet& packet, uint16_t local_port, uint32_t host_ip, uint16_t host_port);

struct Room {
    Packet roster;
    uint32_t seen[max_members]{};
    bool acknowledged[max_members]{};
    // The addresses of players the host took out. They stay out until the
    // room closes, whatever port they come back on. After the last place is
    // used the oldest makes room.
    static constexpr unsigned max_removed = 8;
    uint32_t removed[max_removed]{};
    unsigned removals = 0;
    int find(uint32_t ip, unsigned port) const;
    Reason join(const Packet& hello, uint32_t ip, unsigned port, uint32_t now);
    void remove(unsigned index);
    // The host takes a player out for good: remove(), and join() refuses
    // that address from then on. Others already in the room stay, also from
    // the same address (two Wiis behind one router).
    void remove_for_good(unsigned index);
    // A guest's request for `seats` controllers. False, and no change, when
    // they don't fit or the guest is a watcher.
    bool reseat(unsigned index, unsigned seats);
    void expire(uint32_t now);
    bool ready() const;
};

}  // namespace riftwii::lobby

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netlobby.hpp"

#include <cassert>
#include <cstring>

using namespace riftwii::lobby;

int main() {
    Room room;
    Packet& host = room.roster;
    std::strcpy(host.game, "ABCD01");
    std::strcpy(host.build, "test");
    std::strcpy(host.title, "Example");
    std::strcpy(host.members[0].name, "Player");
    host.members[0].ip.set(0x0a000001);
    host.members[0].port.set(53830);
    host.members[0].token.set(9);
    host.cube = 1;
    Packet hello = host;
    hello.members[0].token.set(10);
    assert(valid(hello, sizeof(hello)));
    assert(!valid(hello, sizeof(hello) - 1));
    for (unsigned value = 0; value < 256; ++value) {
        Packet bad = hello;
        bad.count = value;
        assert(valid(bad, sizeof(bad)) == (value == 1));
        bad = hello;
        bad.members[0].seats = value;
        assert(valid(bad, sizeof(bad)) == (value <= 4));
    }
    Packet bad = hello;
    std::memset(bad.members[0].name, 'a', sizeof(bad.members[0].name));
    assert(!valid(bad, sizeof(bad)));
    bad.members[0].name[0] = '\n';
    bad.members[0].name[1] = 0;
    assert(!valid(bad, sizeof(bad)));
    const uint32_t remote = 0xc0a80102;
    auto join = [&](const Packet& guest) { return room.join(guest, remote, 53831, 100); };
    bad = hello;
    bad.mods.set(1);
    assert(join(bad) == Reason::Mods);
    bad.revision++;
    assert(join(bad) == Reason::Game);
    bad.build[0] = 'x';
    assert(join(bad) == Reason::Build);
    hello.members[0].seats = 3;
    assert(join(hello) == Reason::Ok && join(hello) == Reason::Ok);
    assert(players(host) == 4 && host.count == 2 && !room.ready());
    assert(room.join(hello, remote, 53832, 101) == Reason::Full);
    room.acknowledged[1] = true;
    assert(room.ready());
    host.type = Type::Start;
    assert(config(host, 53830, 0, 0).peers[0] == "192.168.1.2:53831");
    host.recipient = 1;
    assert(config(host, 53831, remote, 53830).seats == 3);
    host.recipient = 0;
    hello.members[0].seats = 0;
    host.watchers = 0;
    assert(room.join(hello, remote, 53832, 101) == Reason::WatchersOff);
    host.watchers = 1;
    for (unsigned index = 0; index < 2; ++index)
        assert(room.join(hello, remote, 53832 + index, 101) == Reason::Ok);
    // GameCube links four consoles at most, watchers included.
    assert(room.join(hello, remote, 53834, 101) == Reason::Full);
    assert(playable(host));
    // A console that comes back with a new token replaces its old entry.
    Packet again = hello;
    again.members[0].token.set(77);
    assert(room.join(again, remote, 53833, 102) == Reason::Ok);
    assert(host.count == 4 && host.members[3].token.get() == 77);
    room.expire(5100);
    assert(host.count == 3 && host.members[1].port.get() == 53832);
    room.expire(5102);
    assert(host.count == 1 && !room.ready());
    host.cube = hello.cube = 0;
    assert(join(hello) == Reason::Ok && !playable(host));
    hello.members[0].seats = 1;
    assert(room.join(hello, remote + 1, 53833, 200) == Reason::Ok);
    assert(room.join(hello, remote + 2, 53834, 200) == Reason::Full);
    assert(config(host, 53830, 0, 0).other_lines[0] == "watcher 192.168.1.2");
    // Wii takes two watchers at most.
    hello.members[0].seats = 0;
    assert(room.join(hello, remote + 3, 53835, 200) == Reason::Ok);
    assert(room.join(hello, remote + 4, 53836, 200) == Reason::Full);
    assert(playable(host));
    // Wii: the room's Controls go through as they are (Normal 4, Smooth 8).
    host.slack = 4;
    assert(config(host, 53830, 0, 0).slack == 4);
    host.slack = 8;
    assert(config(host, 53830, 0, 0).slack == 8);
    // A Wii room's "Save: Fresh" reaches netplay.txt; GameCube rooms
    // can't have it (they always start from the host's memory card).
    const auto lines = [](const riftwii::NetplayConfig& settings) {
        unsigned count = 0;
        for (const std::string& line : settings.other_lines) count += line == "save fresh";
        return count;
    };
    assert(lines(config(host, 53830, 0, 0)) == 0);
    host.fresh = 1;
    assert(valid(host, sizeof(host)));
    assert(lines(config(host, 53830, 0, 0)) == 1);
    host.recipient = 1;
    assert(lines(config(host, 53830, 0x0a000001, 53830)) == 1);  // the guest's log says it too
    host.recipient = 0;
    host.fresh = 2;
    assert(!valid(host, sizeof(host)));
    host.fresh = 0;
    // GameCube takes the room's slack as it is.
    host.cube = 1;
    host.slack = 2;
    assert(config(host, 53830, 0, 0).slack == 2);
    host.fresh = 1;
    assert(!valid(host, sizeof(host)));
    host.fresh = 0;
}

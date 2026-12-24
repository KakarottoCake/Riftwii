// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netlobby.hpp"

#include <cassert>
#include <cstring>

using namespace riftwii::lobby;

static void test_public_ipv4() {
    uint32_t ip = 0;
    assert(public_ipv4("203.0.113.7\n", 12, ip) && ip == 0xCB007107u);
    assert(public_ipv4("  8.8.4.4 ", 10, ip) && ip == 0x08080404u);
    // Addresses friends on the internet can't reach are refused.
    for (const char* text : {"10.1.2.3", "192.168.1.20", "172.16.0.1", "172.31.255.255", "100.64.0.1",
                             "127.0.0.1", "169.254.3.4", "0.1.2.3", "224.0.0.1", "255.255.255.255"}) {
        assert(!public_ipv4(text, static_cast<unsigned>(std::strlen(text)), ip));
    }
    assert(public_ipv4("172.32.0.1", 10, ip) && public_ipv4("100.128.0.1", 11, ip));
    // Anything that isn't one dotted address is refused.
    for (const char* text : {"", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.4x", "0001.2.3.4", "a.b.c.d",
                             "2601:58b::1", "<html>1.2.3.4</html>"}) {
        assert(!public_ipv4(text, static_cast<unsigned>(std::strlen(text)), ip));
    }
    const std::string long_answer(70, ' ');
    assert(!public_ipv4((long_answer + "8.8.8.8").c_str(), 77, ip));
    assert(!public_ipv4(nullptr, 4, ip));
}

int main() {
    test_public_ipv4();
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
    // A guest in the room may change its number of controllers, up to the
    // seats the others leave free; a watcher and the host's own row can't.
    assert(seat_limit(host, 0) == 1 && seat_limit(host, 1) == 3 && seat_limit(host, 2) == 0);
    assert(!room.reseat(1, 4) && !room.reseat(1, 0) && !room.reseat(0, 1) && !room.reseat(2, 1));
    assert(players(host) == 4);
    assert(room.reseat(1, 1) && players(host) == 2 && seat_limit(host, 0) == 3);
    assert(room.reseat(1, 3) && players(host) == 4);
    Packet request = host;
    request.type = Type::Seats;
    request.recipient = 1;
    assert(valid(request, sizeof(request)));
    assert(room.join(hello, remote, 53832, 101) == Reason::Full);
    room.acknowledged[1] = true;
    assert(room.ready());
    host.type = Type::Start;
    assert(config(host, 53830, 0, 0).peers[0] == "192.168.1.2:53831");
    assert(config(host, 53830, 0, 0).other_lines == std::vector<std::string>{"peer_seats 3"});
    host.recipient = 1;
    assert(config(host, 53831, remote, 53830).seats == 3);
    assert(config(host, 53831, remote, 53830).other_lines.empty());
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
    // A player the host took out stays out, from any port; the others in the
    // room stay, and so does anyone at another address.
    Room taken = room;
    hello.members[0].seats = 1;
    for (unsigned index = 0; index < 2; ++index)
        assert(taken.join(hello, remote, 53840 + index, 101) == Reason::Ok);
    taken.remove_for_good(0);  // never the host itself
    taken.remove_for_good(5);
    assert(taken.roster.count == 3 && !taken.removals);
    taken.remove_for_good(1);
    assert(taken.roster.count == 2 && taken.roster.members[1].port.get() == 53841);
    assert(taken.join(hello, remote, 53841, 101) == Reason::Ok);
    assert(taken.join(hello, remote, 53840, 101) == Reason::Removed);
    assert(taken.join(hello, remote, 6000, 101) == Reason::Removed);
    assert(taken.join(hello, remote + 1, 53840, 101) == Reason::Ok);
    // What it runs differently is still said first.
    Packet other = hello;
    other.mods.set(1);
    assert(taken.join(other, remote, 53840, 101) == Reason::Mods);
    // The list holds the last eight, and a new room starts with none.
    for (unsigned index = 0; index < Room::max_removed; ++index) {
        while (taken.roster.count > 1) taken.remove(1);
        assert(taken.join(hello, remote + 1 + index, 53840, 101) == Reason::Ok);
        taken.remove_for_good(1);
    }
    assert(taken.join(hello, remote + 1, 53840, 101) == Reason::Removed);
    assert(taken.join(hello, remote, 53840, 101) == Reason::Ok);
    assert(!Room{}.removals && !Room{}.removed[0]);
    // Both messages that carry the reason are valid packets.
    Packet farewell = hello;
    farewell.type = Type::Refuse;
    farewell.reason = Reason::Removed;
    assert(valid(farewell, sizeof(farewell)));
    farewell.reason = static_cast<Reason>(static_cast<unsigned>(Reason::Removed) + 1);
    assert(!valid(farewell, sizeof(farewell)));
    host.cube = hello.cube = 0;
    hello.members[0].seats = 0;
    // One player and a watcher is a room (a tester's host could never start).
    assert(!playable(host));
    assert(join(hello) == Reason::Ok && playable(host));
    assert(!room.reseat(1, 1) && !seat_limit(host, 1));
    const auto alone = config(host, 53830, 0, 0);
    assert(alone.peers.empty() && alone.seats == 1 && alone.other_lines[0] == "watcher 192.168.1.2");
    hello.members[0].seats = 1;
    assert(room.join(hello, remote + 1, 53833, 200) == Reason::Ok);
    assert(room.join(hello, remote + 2, 53834, 200) == Reason::Ok);
    assert(playable(host));
    assert(config(host, 53830, 0, 0).other_lines[0] == "watcher 192.168.1.2");
    // A third and a fourth playing console fill the four seats.
    assert(room.join(hello, remote + 3, 53835, 200) == Reason::Ok);
    assert(room.join(hello, remote + 4, 53836, 200) == Reason::Full);
    assert(playable(host));
    // A guest's settings say which seat range it owns (host seat 0, then
    // the guests in arrival order).
    host.recipient = 3;
    assert(config(host, 53830, remote + 2, 53834).seats == 1);
    bool says_start = false;
    for (const std::string& line : config(host, 53830, remote + 2, 53834).other_lines)
        says_start = says_start || line == "start 2";
    assert(says_start);
    host.recipient = 0;
    // Wii takes two watchers at most, alongside four playing consoles.
    hello.members[0].seats = 0;
    assert(room.join(hello, remote + 5, 53837, 200) == Reason::Ok);
    assert(room.join(hello, remote + 6, 53838, 200) == Reason::Full);
    assert(playable(host));
    assert(host.count == max_room_links + 1);
    const auto full_room = FormatNetplayConfig(config(host, 53830, 0, 0));
    assert(full_room.find("peer 192.168.1.3:53833\npeer 192.168.1.4:53834\npeer 192.168.1.5:53835\n") !=
           std::string::npos);
    assert(full_room.find("watcher 192.168.1.2\nwatcher 192.168.1.7\n") != std::string::npos);
    for (unsigned member = 1; member < host.count; ++member) {
        host.recipient = member;
        const auto guest = FormatNetplayConfig(config(host, 53830, 0x0a000001, 53830));
        if (host.members[member].seats) {
            assert(first_seat(host) == member - 1);
            assert(guest.find("start " + std::to_string(member - 1) + "\n") != std::string::npos);
        } else {
            assert(guest.find("start ") == std::string::npos);
        }
    }
    host.recipient = 0;
    // Back to a two-console Wii room for the settings checks below.
    host.count = 2;
    host.members[1] = hello.members[0];
    host.members[1].seats = 1;
    host.members[1].ip.set(remote + 1);
    host.members[1].port.set(53833);
    assert(valid(host, sizeof(host)) && playable(host));
    // Wii: the room's Button delay goes through as it is (Normal 4, Long 8).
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

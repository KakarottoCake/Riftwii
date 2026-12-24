// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netplayconfig.hpp"
#include "riftwii/wiinetconfig.hpp"
#include "rtwnet.h"

#include <iostream>
#include <string>

using namespace riftwii;

namespace {

int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

void round_trip() {
    NetplayConfig host;
    host.role = NetplayConfig::Role::Host;
    host.port = 53791;
    host.peers = {"192.168.1.21:53790", "192.168.1.22:53800"};
    host.seats = 2;
    host.slack = 6;
    host.other_lines = {"# test notes", "loss 2", "delay 10"};
    const std::string text = FormatNetplayConfig(host);
    EXPECT(text == "role host\nport 53791\npeer 192.168.1.21:53790\n"
                   "peer 192.168.1.22:53800\nseats 2\nslack 6\n"
                   "# test notes\nloss 2\ndelay 10\n");
    const NetplayConfig again = ParseNetplayConfig(text);
    EXPECT(again.role == NetplayConfig::Role::Host);
    EXPECT(again.port == 53791);
    EXPECT(again.peers == host.peers);
    EXPECT(again.seats == 2);
    EXPECT(again.slack == 6);
    EXPECT(again.other_lines == host.other_lines);
    EXPECT(FormatNetplayConfig(again) == text);

    NetplayConfig guest;
    guest.role = NetplayConfig::Role::Guest;
    guest.port = 53792;
    guest.peers = {"192.168.1.20:53791"};
    guest.seats = 0;
    guest.slack = 7;
    const std::string guest_text = FormatNetplayConfig(guest);
    EXPECT(guest_text == "role guest\nrole watch\nport 53792\npeer 192.168.1.20:53791\nseats 0\n");
    EXPECT(guest_text.find("slack") == std::string::npos);
    const NetplayConfig guest_again = ParseNetplayConfig(guest_text);
    EXPECT(guest_again.role == NetplayConfig::Role::Guest);
    EXPECT(guest_again.port == 53792);
    EXPECT(guest_again.peers == guest.peers);
    EXPECT(guest_again.seats == 0);
    EXPECT(guest_again.slack == 4);

    NetplayConfig off;
    EXPECT(FormatNetplayConfig(off).empty());
}

void parsing_limits() {
    NetplayConfig config = ParseNetplayConfig(
        "role host\n"
        "port 0\n"
        "peer 192.168.1.21:53791\n"
        "peer 192.168.1.22:53792\n"
        "peer 192.168.1.23:53793\n"
        "peer 192.168.1.24:53794\n"
        "seats 9\n"
        "slack 0\n"
        "debug\n");
    EXPECT(config.role == NetplayConfig::Role::Host);
    EXPECT(config.port == 53790);
    EXPECT(config.peers.size() == kNetplayMaxPeers);
    EXPECT(config.peers[0] == "192.168.1.21:53791");
    EXPECT(config.peers[2] == "192.168.1.23:53793");
    EXPECT(config.seats == 4);
    EXPECT(config.slack == 1);
    EXPECT(config.other_lines.size() == 1 && config.other_lines[0] == "debug");

    config = ParseNetplayConfig("role guest\nport 65536\nseats -1\nslack 12\npeer 192.168.1.20:53790\n");
    EXPECT(config.role == NetplayConfig::Role::Guest);
    EXPECT(config.port == 53790);
    EXPECT(config.seats == 1);
    EXPECT(config.slack == 9);

    config = ParseNetplayConfig("\r\n  \r\n# comment\r\nrole host\r\nport 53800\r\n");
    EXPECT(config.role == NetplayConfig::Role::Host);
    EXPECT(config.port == 53800);
    EXPECT(config.other_lines.size() == 1 && config.other_lines[0] == "# comment");

    NetplayConfig too_many;
    too_many.role = NetplayConfig::Role::Host;
    too_many.peers = {"a:1", "b:2", "c:3", "d:4"};
    const std::string limited = FormatNetplayConfig(too_many);
    EXPECT(limited.find("peer a:1") != std::string::npos);
    EXPECT(limited.find("peer c:3") != std::string::npos);
    EXPECT(limited.find("peer d:4") == std::string::npos);

    NetplayConfig clamped;
    clamped.role = NetplayConfig::Role::Host;
    clamped.seats = 12;
    clamped.slack = 0;
    const NetplayConfig clamped_back = ParseNetplayConfig(FormatNetplayConfig(clamped));
    EXPECT(clamped_back.seats == 4);
    EXPECT(clamped_back.slack == 1);
}

void peers() {
    std::string out;
    std::string error;
    EXPECT(NormalizePeer("192.168.1.21", 53790, out, error));
    EXPECT(out == "192.168.1.21:53790");
    EXPECT(NormalizePeer("  192.168.1.21:53800  ", 53790, out, error));
    EXPECT(out == "192.168.1.21:53800");
    EXPECT(NormalizePeer("255.255.255.255:65535", 53790, out, error));
    EXPECT(out == "255.255.255.255:65535");
    EXPECT(NormalizePeer("10.0.0.1", 53801, out, error));
    EXPECT(out == "10.0.0.1:53801");

    for (const char* bad : {"", "   ", "192.168.1.21:0", "192.168.1.21:65536",
             "192.168.1.21:12a", "192.168.1.21:", ":53790", "192.168.1.21:1:2",
             "192.168.1.21 :53790", "192.168.1..21", ".192.168.1.21", "192.168.1.21.",
             "192.168.1", "192.168.1.256", "1.2.3.4.5", "999.1.1.1",
             "wii-bedroom.local", "wii-bedroom.local:53790", "Wii2:65535",
             "bad host", "host name:53790", "-bad", "bad-", "a..b", "a.-b", "a-.b",
             "host/name", "host:53790x", "host:-1"}) {
        out = "unchanged";
        error.clear();
        EXPECT(!NormalizePeer(bad, 53790, out, error));
        EXPECT(out.empty());
        EXPECT(!error.empty());
    }
}

void shared_file_readers() {
    WiinetConfig wii;
    std::string error;

    NetplayConfig host_one;
    host_one.role = NetplayConfig::Role::Host;
    host_one.peers = {"192.168.1.21:53790"};
    host_one.seats = 1;
    std::string text = FormatNetplayConfig(host_one);
    EXPECT(parse_wiinet_config(text, wii, error));
    EXPECT(wii.enabled && wii.role == WNET_ROLE_HOST);
    EXPECT(wii.local_port == 53790);
    EXPECT(wii.peer_ip == ((192u << 24) | (168u << 16) | (1u << 8) | 21u));
    EXPECT(wii.peer_port == 53790);
    EXPECT(wii.local_count == 1);

    NetplayConfig host_three;
    host_three.role = NetplayConfig::Role::Host;
    host_three.port = 53800;
    host_three.peers = {"192.168.1.21:53801", "192.168.1.22:53801", "192.168.1.23:53801"};
    host_three.seats = 2;
    host_three.slack = 6;
    text = FormatNetplayConfig(host_three);
    EXPECT(text.find("peer 192.168.1.21:53801\n") != std::string::npos);
    EXPECT(text.find("peer 192.168.1.22:53801\n") != std::string::npos);
    EXPECT(text.find("peer 192.168.1.23:53801\n") != std::string::npos);
    EXPECT(parse_wiinet_config(text, wii, error));
    EXPECT(wii.enabled && wii.role == WNET_ROLE_HOST);
    EXPECT(wii.local_port == 53800);
    EXPECT(wii.peer_ip == ((192u << 24) | (168u << 16) | (1u << 8) | 23u));
    EXPECT(wii.peer_port == 53801);
    EXPECT(wii.local_count == 2);

    NetplayConfig guest;
    guest.role = NetplayConfig::Role::Guest;
    guest.peers = {"192.168.1.20:53790"};
    guest.seats = 1;
    text = FormatNetplayConfig(guest);
    EXPECT(parse_wiinet_config(text, wii, error));
    EXPECT(wii.enabled && wii.role == WNET_ROLE_GUEST);
    EXPECT(wii.local_port == 53790);
    EXPECT(wii.peer_ip == ((192u << 24) | (168u << 16) | (1u << 8) | 20u));
    EXPECT(wii.peer_port == 53790);
    EXPECT(wii.local_count == 1);

    NetplayConfig guest_two;
    guest_two.role = NetplayConfig::Role::Guest;
    guest_two.port = 53791;
    guest_two.peers = {"192.168.1.20:53790"};
    guest_two.seats = 2;
    text = FormatNetplayConfig(guest_two);
    EXPECT(parse_wiinet_config(text, wii, error));
    EXPECT(wii.enabled && wii.role == WNET_ROLE_GUEST);
    EXPECT(wii.local_port == 53791);
    EXPECT(wii.peer_ip == ((192u << 24) | (168u << 16) | (1u << 8) | 20u));
    EXPECT(wii.peer_port == 53790);
    EXPECT(wii.local_count == 2);

    // GameCube netplay wants role guest/host with seats 0; Wii netplay
    // only accepts seats 0 as role watch. The writer gives both.
    NetplayConfig watch;
    watch.role = NetplayConfig::Role::Guest;
    watch.peers = {"192.168.1.20:53790"};
    watch.seats = 0;
    text = FormatNetplayConfig(watch);
    EXPECT(text == "role guest\nrole watch\nport 53790\npeer 192.168.1.20:53790\nseats 0\n");
    EXPECT(parse_wiinet_config(text, wii, error));
    EXPECT(wii.enabled && wii.role == WNET_ROLE_WATCH);
    EXPECT(wii.local_port == 53790);
    EXPECT(wii.peer_ip == ((192u << 24) | (168u << 16) | (1u << 8) | 20u));
    EXPECT(wii.peer_port == 53790);
    EXPECT(wii.local_count == 0);
    EXPECT(wii.total_players == 0);
    const NetplayConfig watch_back = ParseNetplayConfig(text);
    EXPECT(watch_back.role == NetplayConfig::Role::Guest);
    EXPECT(watch_back.seats == 0);
    EXPECT(watch_back.peers == watch.peers);
    EXPECT(FormatNetplayConfig(watch_back) == text);

    NetplayConfig host_watch = watch;
    host_watch.role = NetplayConfig::Role::Host;
    host_watch.peers = {"192.168.1.21:53790"};
    text = FormatNetplayConfig(host_watch);
    EXPECT(text == "role host\nrole watch\nport 53790\npeer 192.168.1.21:53790\nseats 0\nslack 4\n");
    EXPECT(parse_wiinet_config(text, wii, error));
    EXPECT(wii.enabled && wii.role == WNET_ROLE_WATCH && wii.local_count == 0);
}

// A GameCube host holds each guest to the controllers it had in the room.
void peer_seats() {
    const unsigned given[] = {1, 0, 2};
    PeerSeats read;
    EXPECT(FormatPeerSeats(given, 3) == "peer_seats 1 0 2");
    EXPECT(ParsePeerSeats("peer_seats 1 0 2\n", read));
    for (std::size_t peer = 0; peer < 3; ++peer) {
        for (unsigned asked = 0; asked < 256; ++asked) EXPECT(read.allows(peer, asked) == (asked == given[peer]));
    }
    EXPECT(!read.allows(3, 0));
    for (const char* line : {"", "peer 1", "peer_seats", "peer_seats \n", "peer_seats 5", "peer_seats 11",
                             "peer_seats 1 1 1 1", "peer_seats 1 x", "peer_seats 2 ", "seats 2"}) {
        EXPECT(!ParsePeerSeats(line, read));
        EXPECT(read.allows(0, 1) && !read.allows(0, 2));
    }
    // One guest, and a file without the line.
    EXPECT(ParsePeerSeats("peer_seats 3\r\n", read));
    EXPECT(read.allows(0, 3) && !read.allows(0, 2) && read.allows(1, 2));
    EXPECT(PeerSeats{}.allows(0, 4));
    // The room's file keeps the line, and reads back the same.
    NetplayConfig host;
    host.role = NetplayConfig::Role::Host;
    host.peers = {"192.168.1.21:53791"};
    host.other_lines = {FormatPeerSeats(given, 1)};
    const std::string text = FormatNetplayConfig(host);
    EXPECT(text.find("\npeer_seats 1\n") != std::string::npos);
    EXPECT(FormatNetplayConfig(ParseNetplayConfig(text)) == text);
}

}  // namespace

int main() {
    peer_seats();
    round_trip();
    parsing_limits();
    peers();
    shared_file_readers();
    if (failures) std::cerr << failures << " netplayconfig checks failed\n";
    return failures ? 1 : 0;
}

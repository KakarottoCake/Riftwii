// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace riftwii {

constexpr std::size_t kNetplayMaxPeers = 3;

struct NetplayConfig {
    enum class Role { Off, Host, Guest };
    Role role = Role::Off;
    std::uint16_t port = 53790;
    std::vector<std::string> peers;  // "addr:port", up to kNetplayMaxPeers
    unsigned seats = 1;
    unsigned slack = 4;
    // Lines the screen does not know (comments, test switches), kept as written.
    std::vector<std::string> other_lines;
};

// Reads netplay.txt. Unknown non-blank lines survive in other_lines. Out of
// range seats and slack are clamped, and bad numbers keep their default.
NetplayConfig ParseNetplayConfig(const std::string& text);

// Writes netplay.txt's text in the order role, port, peer..., seats, slack
// (host only; 0 to 9, where 0 is only written for Wii netplay, which adds
// it to its own minimum delay), then other_lines. Watch only (seats 0) also writes "role
// watch" for Wii netplay after the host/guest role GameCube reads. Off
// writes nothing (the caller removes it).
std::string FormatNetplayConfig(const NetplayConfig& config);

// How many controllers the room gave each guest of a GameCube host, in the
// order of its peer lines: "peer_seats 1 0 2". The setup holds every guest
// to its number.
struct PeerSeats {
    int seats[kNetplayMaxPeers] = {-1, -1, -1};  // -1: the file doesn't say
    // Whether a guest that asks for `asked` controllers gets them.
    bool allows(std::size_t peer, unsigned asked) const;
};
std::string FormatPeerSeats(const unsigned* seats, std::size_t count);
// False, and no change, when `line` isn't such a line or isn't whole.
bool ParsePeerSeats(const char* line, PeerSeats& out);

// Reads a typed dotted IPv4 address with an optional ":port". Missing ports
// use default_port. The output is always "address:port".
bool NormalizePeer(const std::string& typed, std::uint16_t default_port, std::string& out, std::string& error);

}  // namespace riftwii

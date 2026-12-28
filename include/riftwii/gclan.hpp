// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace riftwii {

inline constexpr std::uint16_t kGcLanDefaultPort = 53780;
inline constexpr std::size_t kGcLanMaxHost = 253;
inline constexpr std::size_t kGcLanMaxAddress = kGcLanMaxHost + 6;  // ":65535"

// Check the host only. GameCube LAN also excludes zero and broadcast addresses.
bool validate_host(const std::string& host, bool& is_ipv4, std::uint32_t& ipv4);

struct GcLanTarget {
    std::string host;
    std::uint16_t port = kGcLanDefaultPort;
    bool has_port = false;
    bool is_ipv4 = false;
    std::uint32_t ipv4 = 0;  // host byte order when is_ipv4 is true
    // A meeting-server room code (riftwii/meet.hpp) rather than an
    // address: `host` holds it as shown, "KART-42QX".
    bool is_room_code = false;
};

// Parses and validates a GameCube LAN host address ("ip_or_name" or
// "ip_or_name:port"), or a room code. Text with no dot and no colon that
// is eight code symbols (with or without the dash or spaces, either case)
// is a room code; a home-network name that happens to look like one can
// be written with its port or its .local/.lan ending. There is no try as a
// name after "no such room": the code form (upper case, dash moved) is all
// that is saved, a one-word name is only known to the home router (where
// "This network" play is the way), and a second lookup would add seconds
// to every mistyped code. Host labels allow only ASCII letters, digits, dots
// and hyphens; port must be 1..65535. Fixed plain-English error on failure.
bool parse_gc_lan_host(const std::string& text, GcLanTarget& out, std::string& error);

// Canonical string form of a parsed target (omits ":port" unless has_port).
std::string format_gc_lan_host(const GcLanTarget& target);

// The saved Join target as a log may show it: never a room code. "a room
// code" for one; for text that isn't a valid target and has no dot or
// colon (a mistyped code, most likely), "an entry that isn't a room code
// or an address"; otherwise the address as typed.
std::string gc_lan_target_for_log(const std::string& text);

}  // namespace riftwii

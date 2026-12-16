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

struct GcLanTarget {
    std::string host;
    std::uint16_t port = kGcLanDefaultPort;
    bool has_port = false;
    bool is_ipv4 = false;
    std::uint32_t ipv4 = 0;  // host byte order when is_ipv4 is true
};

// Parses and validates a GameCube LAN host address ("ip_or_name" or
// "ip_or_name:port"). Host labels allow only ASCII letters, digits, dots
// and hyphens; port must be 1..65535. Fixed plain-English error on failure.
bool parse_gc_lan_host(const std::string& text, GcLanTarget& out, std::string& error);

// Canonical string form of a parsed target (omits ":port" unless has_port).
std::string format_gc_lan_host(const GcLanTarget& target);

}  // namespace riftwii

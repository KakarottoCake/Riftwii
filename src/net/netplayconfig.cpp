// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netplayconfig.hpp"

#include <algorithm>

#include "riftwii/gcrouter.hpp"

namespace riftwii {
namespace {

std::string Trim(const std::string& text) {
    std::size_t first = 0;
    while (first < text.size() && (text[first] == ' ' || text[first] == '\t' ||
           text[first] == '\r' || text[first] == '\n')) {
        ++first;
    }
    std::size_t last = text.size();
    while (last > first && (text[last - 1] == ' ' || text[last - 1] == '\t' ||
           text[last - 1] == '\r' || text[last - 1] == '\n')) {
        --last;
    }
    return text.substr(first, last - first);
}

bool ParseNumber(const std::string& text, unsigned& value) {
    if (text.empty()) return false;
    unsigned result = 0;
    for (char c : text) {
        if (c < '0' || c > '9') return false;
        if (result > 1000000u) return false;
        result = result * 10 + static_cast<unsigned>(c - '0');
    }
    value = result;
    return true;
}

}  // namespace

std::string FormatNetplayConfig(const NetplayConfig& config) {
    if (config.role == NetplayConfig::Role::Off) return std::string();
    std::string out;
    out += "role ";
    out += config.role == NetplayConfig::Role::Host ? "host" : "guest";
    out += "\n";
    // Wii netplay refuses seats 0 except as a watcher, while GameCube netplay
    // watches with role host or guest and seats 0, so give each reader the
    // line it understands (Wii reads the last role line).
    if (std::min(config.seats, 4u) == 0) out += "role watch\n";
    out += "port ";
    out += std::to_string(static_cast<unsigned>(config.port));
    out += "\n";
    const std::size_t peer_count = std::min(config.peers.size(), kNetplayMaxPeers);
    for (std::size_t i = 0; i < peer_count; ++i) {
        if (config.peers[i].empty()) continue;
        out += "peer ";
        out += config.peers[i];
        out += "\n";
    }
    out += "seats ";
    out += std::to_string(std::min(config.seats, 4u));
    out += "\n";
    if (config.role == NetplayConfig::Role::Host) {
        out += "slack ";
        out += std::to_string(std::min(config.slack, 9u));
        out += "\n";
    }
    for (const std::string& line : config.other_lines) {
        out += line;
        out += "\n";
    }
    return out;
}

bool PeerSeats::allows(std::size_t peer, unsigned asked) const {
    return peer < kNetplayMaxPeers && (seats[peer] < 0 || static_cast<unsigned>(seats[peer]) == asked);
}

std::string FormatPeerSeats(const unsigned* seats, std::size_t count) {
    std::string line = "peer_seats";
    for (std::size_t i = 0; i < std::min(count, kNetplayMaxPeers); ++i) line += " " + std::to_string(seats[i]);
    return line;
}

bool ParsePeerSeats(const char* line, PeerSeats& out) {
    constexpr char key[] = "peer_seats";
    for (std::size_t i = 0; key[i]; ++i) {
        if (*line++ != key[i]) return false;
    }
    PeerSeats read;
    std::size_t count = 0;
    while (*line == ' ' && line[1] >= '0' && line[1] <= '4') {
        if (count == kNetplayMaxPeers) return false;
        read.seats[count++] = line[1] - '0';
        line += 2;
    }
    if (count == 0 || (*line != 0 && *line != '\r' && *line != '\n')) return false;
    out = read;
    return true;
}

bool NormalizePeer(const std::string& typed, std::uint16_t default_port, std::string& out, std::string& error) {
    out.clear();
    error.clear();
    const std::string text = Trim(typed);
    const char* const bad = "Enter an IP address, then a port from 1 to 65535.";
    if (text.empty()) {
        error = bad;
        return false;
    }
    const std::size_t colon = text.find(':');
    std::string host = text;
    std::string port_text;
    if (colon != std::string::npos) {
        if (text.find(':', colon + 1) != std::string::npos) {
            error = bad;
            return false;
        }
        host = text.substr(0, colon);
        port_text = text.substr(colon + 1);
    }
    unsigned port = default_port;
    if (colon != std::string::npos) {
        if (!ParseNumber(port_text, port) || port < 1 || port > 65535) {
            error = bad;
            return false;
        }
    } else if (default_port == 0) {
        error = bad;
        return false;
    }
    // Both readers take dotted IPv4 addresses only (the GameCube side reads
    // peers with sscanf and Wii netplay's parse_ipv4 does too).
    std::uint32_t ip = 0;
    if (!gcrouter::parse_dotted_ipv4(host, ip)) {
        error = bad;
        return false;
    }
    out = host + ":" + std::to_string(port);
    return true;
}

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gclan.hpp"

#include "riftwii/meet.hpp"

namespace riftwii {
namespace {

bool is_host_char(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '.';
}

bool parse_port(const std::string& text, std::uint16_t& port) {
    if (text.empty() || text.size() > 5) return false;
    std::uint32_t value = 0;
    for (unsigned char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10u + static_cast<std::uint32_t>(c - '0');
    }
    if (value == 0 || value > 65535u) return false;
    port = static_cast<std::uint16_t>(value);
    return true;
}

bool validate_host(const std::string& host, bool& is_ipv4, std::uint32_t& ipv4) {
    is_ipv4 = false;
    ipv4 = 0;
    if (host.empty() || host.size() > kGcLanMaxHost) return false;
    bool numeric = true;
    std::size_t label_len = 0;
    unsigned char prev = 0;
    for (unsigned char c : host) {
        if (!is_host_char(c)) return false;
        if (c == '.') {
            if (label_len == 0 || label_len > 63 || prev == '-') return false;
            label_len = 0;
            prev = c;
            continue;
        }
        if (label_len == 0 && c == '-') return false;
        numeric = numeric && c >= '0' && c <= '9';
        prev = c;
        ++label_len;
    }
    if (label_len == 0 || label_len > 63 || prev == '-') return false;
    if (!numeric) return true;

    unsigned parts = 0;
    std::uint32_t addr = 0;
    std::size_t start = 0;
    while (start < host.size()) {
        const std::size_t dot = host.find('.', start);
        const std::size_t len = (dot == std::string::npos ? host.size() : dot) - start;
        if (len == 0 || len > 3) return false;
        unsigned octet = 0;
        for (std::size_t i = 0; i < len; ++i) {
            octet = octet * 10u + static_cast<unsigned>(host[start + i] - '0');
        }
        if (octet > 255u) return false;
        addr = (addr << 8) | octet;
        ++parts;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    if (parts != 4 || addr == 0u || addr == 0xFFFFFFFFu) return false;
    is_ipv4 = true;
    ipv4 = addr;
    return true;
}

}  // namespace

bool parse_gc_lan_host(const std::string& text, GcLanTarget& out, std::string& error) {
    out = {};
    if (text.empty()) {
        error = "Enter the host's IP address or name.";
        return false;
    }
    if (text.size() > kGcLanMaxAddress) {
        error = "The host address is too long.";
        return false;
    }
    meet::Code code{};
    if (text.find_first_of(".:") == std::string::npos && meet::parse_room_code(text, code)) {
        out.host = meet::format_room_code(code);
        out.is_room_code = true;
        error.clear();
        return true;
    }
    const std::size_t colon = text.find(':');
    std::string host = text;
    if (colon != std::string::npos) {
        if (text.find(':', colon + 1) != std::string::npos) {
            error = "Invalid host address. Use an IP address or name, with an optional :port.";
            return false;
        }
        std::uint16_t port = 0;
        if (!parse_port(text.substr(colon + 1), port)) {
            error = "The port number must be between 1 and 65535.";
            return false;
        }
        out.port = port;
        out.has_port = true;
        host = text.substr(0, colon);
    }
    if (!validate_host(host, out.is_ipv4, out.ipv4)) {
        error = "Invalid host address. Use an IP address or name, with an optional :port.";
        return false;
    }
    out.host = host;
    error.clear();
    return true;
}

std::string format_gc_lan_host(const GcLanTarget& target) {
    if (!target.has_port) return target.host;
    return target.host + ":" + std::to_string(target.port);
}

std::string gc_lan_target_for_log(const std::string& text) {
    GcLanTarget target;
    std::string error;
    if (!parse_gc_lan_host(text, target, error)) return "an entry that isn't a room code or an address";
    if (target.is_room_code) return "a room code";
    if (!target.is_ipv4) return "a host name";
    const std::string port = target.has_port ? ":" + std::to_string(target.port) : std::string();
    return meet::log_ip(target.ipv4) + port;
}

std::array<std::uint8_t, 6> gc_lan_adapter_address(const std::array<std::uint8_t, 3>& random) {
    using Tail = std::array<std::uint8_t, 3>;
    Tail tail = random;
    for (const Tail& reserved : {Tail{0x00, 0x00, 0x00}, Tail{0xFF, 0xFF, 0xFF}, Tail{0x52, 0x57, 0x01}}) {
        if (random == reserved) tail[2] ^= 0x5Au;
    }
    return {0x00, 0x09, 0xBF, tail[0], tail[1], tail[2]};
}

}  // namespace riftwii

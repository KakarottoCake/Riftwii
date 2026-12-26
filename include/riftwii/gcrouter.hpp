// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace riftwii::gcrouter {

struct Endpoint {
    std::uint16_t port = 80;
    std::string path;
    std::string service;
};

enum class Action { Add, Address, Lookup, Remove };

enum class AddOutcome {
    Added,
    RetryPermanent,  // 725 OnlyPermanentLeasesSupported
    CheckExisting,   // 718 ConflictInMappingEntry
    Refused,         // 606, 724, 727
    Failed,
};

enum class MappingOwnership {
    None,
    Created,
    Reused,
};

enum class AddressClass {
    Public,
    Zero,
    Private,
    CarrierShared,
    OtherReserved,
};

struct SoapReply {
    bool fault = false;
    unsigned error_code = 0;
};

struct MappingEntry {
    std::uint32_t internal_client = 0;
    std::uint16_t internal_port = 0;
    bool enabled = true;
    std::string description;
    unsigned seconds_left = 0;  // 0: no end, or the router didn't say
};

// How long a router is asked to keep the port open: 8 hours. The loader
// can't ask again once the game runs, so the lease has to outlast a session.
// It still ends by itself, as nothing closes the port
// after a game that never returns.
constexpr unsigned lease = 28800;
static_assert(lease <= 0xffff, "mapping() writes the time in 16 bits");
constexpr auto discover = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
                          "MAN: \"ssdp:discover\"\r\nMX: 1\r\n"
                          "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
inline std::string address(std::uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 255) + "." +
           std::to_string((ip >> 8) & 255) + "." + std::to_string(ip & 255);
}

// Most callers allow three digits. Keep the wider zero padding accepted by
// router replies, Wii peer settings and the local redirect check.
inline bool parse_dotted_ipv4(std::string_view text, std::uint32_t& ip, std::size_t max_digits = 3) {
    std::uint32_t value = 0;
    for (unsigned index = 0; index < 4; ++index) {
        const auto dot = text.find('.');
        if ((index == 3) != (dot == std::string_view::npos)) return false;
        const auto part = text.substr(0, dot);
        if (part.empty() || part.size() > max_digits) return false;
        unsigned octet = 0;
        for (char digit : part) {
            if (digit < '0' || digit > '9') return false;
            octet = octet * 10 + static_cast<unsigned>(digit - '0');
            if (octet > 255) return false;
        }
        value = (value << 8) | octet;
        if (index != 3) text.remove_prefix(dot + 1);
    }
    ip = value;
    return true;
}

inline bool parse_ipv4(std::string_view text, std::uint32_t& ip) {
    return parse_dotted_ipv4(text, ip, 5);
}

inline AddressClass classify_address(std::uint32_t ip) {
    if (ip == 0) return AddressClass::Zero;
    const std::uint32_t a = ip >> 24;
    const std::uint32_t b = (ip >> 16) & 0xFFu;
    if (a == 10u || (a == 172u && b >= 16u && b <= 31u) || (a == 192u && b == 168u)) {
        return AddressClass::Private;
    }
    if (a == 100u && b >= 64u && b <= 127u) {
        return AddressClass::CarrierShared;
    }
    if (a == 0u || a == 127u || (a == 169u && b == 254u) || a >= 224u) {
        return AddressClass::OtherReserved;
    }
    return AddressClass::Public;
}

bool is_behind_another_router(AddressClass cls);
bool location(std::string_view reply, std::uint32_t gateway, Endpoint& endpoint);
bool control(std::string_view xml, std::uint32_t gateway, Endpoint& endpoint);
bool external_ip(std::string_view xml, std::uint32_t& ip);
std::string request(const Endpoint& endpoint, Action action, std::uint32_t local, std::uint16_t port,
                    unsigned lease_seconds = lease);
SoapReply parse_soap_reply(int http_status, std::string_view xml);
AddOutcome classify_add_reply(int http_status, std::string_view xml, unsigned& error_code);
bool parse_mapping_entry(std::string_view xml, MappingEntry& entry);
MappingOwnership ownership_after_lookup(int http_status, std::string_view xml, std::uint32_t local,
                                        std::uint16_t port);
/* After a 718 conflict the lookup says whether the existing rule is our own
 * enabled mapping (Reused), which close never deletes. Before deleting a
 * rule we Created, this also checks its description is RiftWii's and the
 * rule still points at this console and port. */
bool mapping_still_ours(int http_status, std::string_view xml, std::uint32_t local, std::uint16_t port);
// Whether a rule that is already there is RiftWii's own for this console and
// port and ends too soon for a game started now (under half of `lease` left),
// so it is worth opening again. Never for the player's own rule, nor for one
// without an end.
bool worth_renewing(int http_status, std::string_view xml, std::uint32_t local, std::uint16_t port);
bool should_delete_on_close(MappingOwnership ownership);
std::array<std::uint8_t, 12> mapping(std::uint16_t port, bool remove);
// The outside port a NAT-PMP mapping answer grants for inside `port`, or 0
// when it isn't a successful answer for that port.
std::uint16_t granted(const std::uint8_t* data, unsigned size, std::uint16_t port);
// The seconds that answer grants, which can be fewer than were asked for;
// 0 when granted() is 0.
unsigned granted_seconds(const std::uint8_t* data, unsigned size, std::uint16_t port);
bool public_ipv4(const std::uint8_t* data, unsigned size, std::uint32_t& ip);

// The ports RiftWii had a router open and hasn't closed: a game that starts
// never comes back to close its own, so the next start of RiftWii does
// (sd:/riftwii/open-ports.txt, a line each: "upnp 53780 1790000000", or
// "pmp", with the Wii's clock in seconds when it was opened).
struct OpenPort {
    bool upnp = false;
    std::uint16_t port = 0;
    std::uint32_t opened = 0;
};
constexpr std::size_t max_open_ports = 8;
// The whole lines of `text`, at most max_open_ports of them. One older than
// `lease`, or from later than `now`, is left out: the router has closed it,
// or the clock was changed and nobody knows.
std::vector<OpenPort> parse_open_ports(std::string_view text, std::uint32_t now);
std::string format_open_ports(const std::vector<OpenPort>& ports);
// Adds `port`, or renews the time of the one there. The oldest makes room.
void add_open_port(std::vector<OpenPort>& ports, const OpenPort& port);
void drop_open_port(std::vector<OpenPort>& ports, bool upnp, std::uint16_t port);

}  // namespace riftwii::gcrouter

namespace riftwii {

// The plugin host's UDP sockets and its one router-forwarding claim
// (wii/core/plugins.cpp): a mapping may open only for a port one of these
// open plugin sockets is bound to, it returns a ticket, and only that ticket
// can close or detach the claim. Another plugin sharing the host table
// cannot touch the room's mapping without it.
class PluginPortClaims {
public:
    static constexpr unsigned kMaxSockets = 8;
    bool socket_opened(int socket, std::uint16_t port);
    void socket_closed(int socket);
    bool port_bound(std::uint16_t port) const;
    std::uint32_t mapping_opened(std::uint16_t port);
    bool mapping_closed(std::uint32_t ticket);

private:
    struct Socket {
        int fd = -1;
        std::uint16_t port = 0;
    };
    Socket sockets_[kMaxSockets];
    std::uint32_t next_ticket_ = 1;
    std::uint32_t ticket_ = 0;
};

}  // namespace riftwii

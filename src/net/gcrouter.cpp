// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gcrouter.hpp"

#include <charconv>

namespace riftwii::gcrouter {
namespace {

using View = std::string_view;

constexpr char kMappingDescription[] = "RiftWii";

View field(View xml, View begin, View end) {
    const auto position = xml.find(begin);
    if (position == View::npos) return {};
    xml.remove_prefix(position + begin.size());
    const auto finish = xml.find(end);
    if (finish == View::npos) return {};
    xml = xml.substr(0, finish);
    while (!xml.empty() && xml.front() <= ' ') xml.remove_prefix(1);
    while (!xml.empty() && xml.back() <= ' ') xml.remove_suffix(1);
    return xml;
}

bool number(View text, unsigned maximum, unsigned& value) {
    if (text.empty() || text.size() > 5) return false;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end && value <= maximum;
}

bool equals_ignore_case(View left, View right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        auto lower = [](unsigned char c) -> unsigned char {
            return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c - 'A' + 'a') : c;
        };
        if (lower(static_cast<unsigned char>(left[i])) != lower(static_cast<unsigned char>(right[i]))) {
            return false;
        }
    }
    return true;
}

void next_line(View& text, View& line) {
    const auto nl = text.find('\n');
    if (nl == View::npos) {
        line = text;
        text = {};
    } else {
        line = text.substr(0, nl);
        text.remove_prefix(nl + 1);
    }
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
}

View trim_spaces(View text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

// Never follow a discovery reply to another machine or let a device
// description inject a second HTTP header or an unbounded request path.
bool url(View text, std::uint32_t gateway, Endpoint& endpoint, bool absolute) {
    if (text.empty() || text.size() > 512) return false;
    for (unsigned char character : text)
        if (character <= 32 || character >= 127 || character == '#') return false;
    if (text.substr(0, 7) == "http://") {
        text.remove_prefix(7);
        const auto slash = text.find('/');
        if (slash == View::npos) return false;
        const auto host = text.substr(0, slash);
        const auto colon = host.find(':');
        if (host.substr(0, colon) != address(gateway)) return false;
        unsigned port = 80;
        if (colon != View::npos && !number(host.substr(colon + 1), 65535, port)) return false;
        if (!port) return false;
        endpoint.port = port;
        text.remove_prefix(slash);
    } else if (absolute || text.find(':') != View::npos) return false;
    if (text.substr(0, 2) == "//" || text.find("..") != View::npos) return false;
    if (text.front() == '/') endpoint.path = text;
    else {
        // Relative to the description's folder, found without its query:
        // "/root/device.xml?next=/dir" is in "/root/" (CodeRabbit on #798).
        const auto base = endpoint.path.substr(0, endpoint.path.find('?'));
        endpoint.path = base.substr(0, base.rfind('/') + 1) + std::string(text);
    }
    return true;
}

unsigned half(const std::uint8_t* data) {
    return data[0] * 256u + data[1];
}

}  // namespace

std::string address(std::uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 255) + "." +
           std::to_string((ip >> 8) & 255) + "." + std::to_string(ip & 255);
}

bool parse_ipv4(View text, std::uint32_t& ip) {
    std::uint32_t value = 0;
    for (unsigned index = 0; index < 4; ++index) {
        const auto dot = text.find('.');
        unsigned part = 0;
        if ((index == 3) != (dot == View::npos) || !number(text.substr(0, dot), 255, part)) return false;
        value = value * 256 + part;
        if (index != 3) text.remove_prefix(dot + 1);
    }
    ip = value;
    return true;
}

AddressClass classify_address(std::uint32_t ip) {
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

bool is_behind_another_router(AddressClass cls) {
    return cls == AddressClass::Private || cls == AddressClass::CarrierShared;
}

std::string masked_address(std::uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 255) + ".x.x";
}

bool location(View reply, std::uint32_t gateway, Endpoint& endpoint) {
    if (reply.size() > 2048 || reply.empty()) return false;
    View status;
    next_line(reply, status);
    const bool ok_prefix =
        status.size() >= 12 &&
        (status.substr(0, 12) == "HTTP/1.1 200" || status.substr(0, 12) == "HTTP/1.0 200") &&
        (status.size() == 12 || status[12] == ' ' || status[12] == '\t');
    if (!ok_prefix) return false;
    for (unsigned line = 0; line < 40 && !reply.empty(); ++line) {
        View header;
        next_line(reply, header);
        if (header.empty()) break;
        const auto colon = header.find(':');
        if (colon == View::npos) continue;
        if (!equals_ignore_case(header.substr(0, colon), "location")) continue;
        const View value = trim_spaces(header.substr(colon + 1));
        return url(value, gateway, endpoint, true);
    }
    return false;
}

bool pick_ssdp_reply(const SsdpReply* replies, std::size_t count, std::uint32_t gateway, Endpoint& endpoint) {
    if (!replies) return false;
    for (std::size_t i = 0; i < count; ++i) {
        if (replies[i].sender != gateway) continue;
        Endpoint candidate;
        if (location(replies[i].data, gateway, candidate)) {
            endpoint = candidate;
            return true;
        }
    }
    return false;
}

bool control(View xml, std::uint32_t gateway, Endpoint& endpoint) {
    if (xml.size() > 32768) return false;
    for (unsigned index = 0; index < 64; ++index) {
        const auto end = xml.find("</service>");
        if (end == View::npos) break;
        auto service = field(xml.substr(0, end + 10), "<service>", "</service>");
        xml.remove_prefix(end + 10);
        const auto type = field(service, "<serviceType>", "</serviceType>");
        if (type != "urn:schemas-upnp-org:service:WANIPConnection:1" &&
            type != "urn:schemas-upnp-org:service:WANIPConnection:2" &&
            type != "urn:schemas-upnp-org:service:WANPPPConnection:1") continue;
        if (!url(field(service, "<controlURL>", "</controlURL>"), gateway, endpoint, false)) return false;
        endpoint.service = type;
        return true;
    }
    return false;
}

bool external_ip(View xml, std::uint32_t& ip) {
    if (xml.size() > 32768) return false;
    const auto text = field(xml, "<NewExternalIPAddress>", "</NewExternalIPAddress>");
    return parse_ipv4(text, ip);
}

bool external(View xml, std::string& ip) {
    std::uint32_t value = 0;
    if (!external_ip(xml, value) || !value) return false;
    ip = address(value);
    return true;
}

std::string request(const Endpoint& endpoint, Action action, std::uint32_t local, std::uint16_t port,
                    unsigned lease_seconds) {
    const std::string method = action == Action::Add     ? "AddPortMapping" :
                               action == Action::Lookup  ? "GetSpecificPortMappingEntry" :
                               action == Action::Remove  ? "DeletePortMapping" :
                                                           "GetExternalIPAddress";
    const auto number = std::to_string(port);
    std::string body = "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                       "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + method +
                       " xmlns:u=\"" + endpoint.service + "\">";
    if (action != Action::Address)
        body += "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + number +
                "</NewExternalPort><NewProtocol>UDP</NewProtocol>";
    if (action == Action::Add)
        body += "<NewInternalPort>" + number + "</NewInternalPort><NewInternalClient>" + address(local) +
                "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>" + kMappingDescription +
                "</NewPortMappingDescription><NewLeaseDuration>" + std::to_string(lease_seconds) +
                "</NewLeaseDuration>";
    body += "</u:" + method + "></s:Body></s:Envelope>";
    return "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + endpoint.service + "#" + method +
           "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}

SoapReply parse_soap_reply(int http_status, View xml) {
    SoapReply reply;
    if (xml.size() > 32768) {
        reply.fault = true;
        return reply;
    }
    const auto code_text = field(xml, "<errorCode>", "</errorCode>");
    unsigned code = 0;
    if (!code_text.empty() && number(code_text, 65535, code) && code > 0) reply.error_code = code;
    reply.fault = (http_status != 200) || (reply.error_code != 0) || (xml.find(":Fault") != View::npos) ||
                  (xml.find("<Fault") != View::npos);
    return reply;
}

AddOutcome classify_add_reply(int http_status, View xml, unsigned& error_code) {
    const SoapReply reply = parse_soap_reply(http_status, xml);
    error_code = reply.error_code;
    if (!reply.fault) return AddOutcome::Added;
    switch (reply.error_code) {
    case 725:
        return AddOutcome::RetryPermanent;
    case 718:
        return AddOutcome::CheckExisting;
    case 606:
    case 724:
    case 727:
        return AddOutcome::Refused;
    default:
        return AddOutcome::Failed;
    }
}

bool parse_mapping_entry(View xml, MappingEntry& entry) {
    if (xml.size() > 32768) return false;
    std::uint32_t client_ip = 0;
    if (!parse_ipv4(field(xml, "<NewInternalClient>", "</NewInternalClient>"), client_ip) || !client_ip) return false;
    unsigned port = 0;
    if (!number(field(xml, "<NewInternalPort>", "</NewInternalPort>"), 65535, port) || !port) return false;
    bool enabled = true;
    const auto enabled_text = field(xml, "<NewEnabled>", "</NewEnabled>");
    if (!enabled_text.empty()) {
        if (enabled_text == "0" || equals_ignore_case(enabled_text, "false")) enabled = false;
        else if (enabled_text == "1" || equals_ignore_case(enabled_text, "true")) enabled = true;
        else return false;
    }
    entry.internal_client = client_ip;
    entry.internal_port = static_cast<std::uint16_t>(port);
    entry.enabled = enabled;
    entry.description = std::string(field(xml, "<NewPortMappingDescription>", "</NewPortMappingDescription>"));
    // The time left on the rule. A missing or odd one doesn't spoil the entry,
    // and one of six digits or more is longer than RiftWii asks for anyway.
    unsigned seconds = 0;
    entry.seconds_left = number(field(xml, "<NewLeaseDuration>", "</NewLeaseDuration>"), 99999, seconds) ? seconds : 0;
    return true;
}

MappingOwnership ownership_after_lookup(int http_status, View xml, std::uint32_t local, std::uint16_t port) {
    if (parse_soap_reply(http_status, xml).fault) return MappingOwnership::None;
    MappingEntry entry;
    if (!parse_mapping_entry(xml, entry)) return MappingOwnership::None;
    if (!entry.enabled || entry.internal_client != local || entry.internal_port != port) return MappingOwnership::None;
    return MappingOwnership::Reused;
}

bool mapping_still_ours(int http_status, View xml, std::uint32_t local, std::uint16_t port) {
    if (parse_soap_reply(http_status, xml).fault) return false;
    MappingEntry entry;
    if (!parse_mapping_entry(xml, entry)) return false;
    return entry.enabled && entry.internal_client == local && entry.internal_port == port &&
           entry.description == kMappingDescription;
}

bool worth_renewing(int http_status, View xml, std::uint32_t local, std::uint16_t port) {
    MappingEntry entry;
    return mapping_still_ours(http_status, xml, local, port) && parse_mapping_entry(xml, entry) &&
           entry.seconds_left != 0 && entry.seconds_left < lease / 2;
}

bool should_delete_on_close(MappingOwnership ownership) {
    return ownership == MappingOwnership::Created;
}

std::array<std::uint8_t, 12> mapping(std::uint16_t port, bool remove) {
    const auto high = static_cast<std::uint8_t>(port >> 8);
    const auto low = static_cast<std::uint8_t>(port);
    const unsigned duration = remove ? 0 : lease;
    // A deletion zeroes the suggested outside port as well as the lease
    // (RFC 6886 section 3.4; CodeRabbit on #798).
    const std::uint8_t outside_high = remove ? 0 : high;
    const std::uint8_t outside_low = remove ? 0 : low;
    return {0, 1, 0, 0, high, low, outside_high, outside_low, 0, 0, static_cast<std::uint8_t>(duration >> 8),
            static_cast<std::uint8_t>(duration)};
}

std::uint16_t granted(const std::uint8_t* data, unsigned size, std::uint16_t port) {
    const bool answer = size == 16 && half(data) == 129 && !half(data + 2) && half(data + 8) == port;
    const bool leased = answer && (half(data + 12) || half(data + 14));
    return leased ? static_cast<std::uint16_t>(half(data + 10)) : 0;
}

unsigned granted_seconds(const std::uint8_t* data, unsigned size, std::uint16_t port) {
    if (!granted(data, size, port)) return 0;
    return (static_cast<unsigned>(half(data + 12)) << 16) | static_cast<unsigned>(half(data + 14));
}

bool mapped(const std::uint8_t* data, unsigned size, std::uint16_t port) {
    return port && granted(data, size, port) == port;
}

bool public_ipv4(const std::uint8_t* data, unsigned size, std::uint32_t& ip) {
    if (size != 12 || half(data) != 128 || half(data + 2)) return false;
    ip = (half(data + 8) << 16) | half(data + 10);
    return true;
}

bool public_ip(const std::uint8_t* data, unsigned size, std::string& ip) {
    std::uint32_t value = 0;
    if (!public_ipv4(data, size, value) || !value) return false;
    ip = address(value);
    return true;
}

std::vector<OpenPort> parse_open_ports(std::string_view text, std::uint32_t now) {
    std::vector<OpenPort> ports;
    while (!text.empty() && ports.size() < max_open_ports) {
        const auto newline = text.find('\n');
        if (newline == View::npos) break;  // cut short
        View line = text.substr(0, newline);
        text.remove_prefix(newline + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        OpenPort entry;
        entry.upnp = line.substr(0, 5) == "upnp ";
        if (!entry.upnp && line.substr(0, 4) != "pmp ") continue;
        line.remove_prefix(entry.upnp ? 5 : 4);
        const auto space = line.find(' ');
        if (space == View::npos) continue;
        unsigned port = 0;
        if (!number(line.substr(0, space), 65535, port) || port == 0) continue;
        line.remove_prefix(space + 1);
        const auto end = line.data() + line.size();
        const auto time = std::from_chars(line.data(), end, entry.opened);
        if (time.ec != std::errc{} || time.ptr != end) continue;
        if (entry.opened > now || now - entry.opened >= lease) continue;
        entry.port = static_cast<std::uint16_t>(port);
        ports.push_back(entry);
    }
    return ports;
}

std::string format_open_ports(const std::vector<OpenPort>& ports) {
    std::string text;
    for (const OpenPort& entry : ports) {
        text += entry.upnp ? "upnp " : "pmp ";
        text += std::to_string(entry.port) + " " + std::to_string(entry.opened) + "\n";
    }
    return text;
}

void add_open_port(std::vector<OpenPort>& ports, const OpenPort& port) {
    drop_open_port(ports, port.upnp, port.port);
    if (ports.size() >= max_open_ports) ports.erase(ports.begin());
    ports.push_back(port);
}

void drop_open_port(std::vector<OpenPort>& ports, bool upnp, std::uint16_t port) {
    for (std::size_t i = ports.size(); i-- > 0;) {
        if (ports[i].upnp == upnp && ports[i].port == port) ports.erase(ports.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

}  // namespace riftwii::gcrouter

namespace riftwii {

bool PluginPortClaims::socket_opened(int socket, std::uint16_t port) {
    if (socket < 0 || port == 0) return false;
    for (Socket& entry : sockets_) {
        if (entry.fd >= 0) continue;
        entry.fd = socket;
        entry.port = port;
        return true;
    }
    return false;
}

void PluginPortClaims::socket_closed(int socket) {
    for (Socket& entry : sockets_) {
        if (entry.fd != socket) continue;
        entry.fd = -1;
        entry.port = 0;
        return;
    }
}

bool PluginPortClaims::port_bound(std::uint16_t port) const {
    if (port == 0) return false;
    for (const Socket& entry : sockets_) {
        if (entry.fd >= 0 && entry.port == port) return true;
    }
    return false;
}

std::uint32_t PluginPortClaims::mapping_opened(std::uint16_t port) {
    if (ticket_ != 0 || !port_bound(port)) return 0;
    ticket_ = next_ticket_++;
    if (next_ticket_ == 0) next_ticket_ = 1;
    return ticket_;
}

bool PluginPortClaims::mapping_closed(std::uint32_t ticket) {
    if (ticket == 0 || ticket != ticket_) return false;
    ticket_ = 0;
    return true;
}

}  // namespace riftwii

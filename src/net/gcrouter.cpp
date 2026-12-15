// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gcrouter.hpp"

#include <charconv>

namespace riftwii::gcrouter {
namespace {

using View = std::string_view;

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

bool location(View reply, std::uint32_t gateway, Endpoint& endpoint) {
    if (reply.size() > 2048 || reply.substr(0, 13) != "HTTP/1.1 200 ") return false;
    for (unsigned line = 0; line < 40; ++line) {
        const auto end = reply.find("\r\n");
        if (!end || end == View::npos) break;
        auto header = reply.substr(0, end);
        reply.remove_prefix(end + 2);
        if (header.size() < 10) continue;
        const auto name = header.substr(0, 9);
        if (name != "LOCATION:" && name != "Location:" && name != "location:") continue;
        header.remove_prefix(9);
        while (!header.empty() && header.front() == ' ') header.remove_prefix(1);
        return url(header, gateway, endpoint, true);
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

bool external(View xml, std::string& ip) {
    if (xml.size() > 32768) return false;
    auto text = field(xml, "<NewExternalIPAddress>", "</NewExternalIPAddress>");
    std::uint32_t value = 0;
    for (unsigned index = 0; index < 4; ++index) {
        auto dot = text.find('.');
        unsigned part = 0;
        if ((index == 3) != (dot == View::npos) || !number(text.substr(0, dot), 255, part)) return false;
        value = value * 256 + part;
        if (index != 3) text.remove_prefix(dot + 1);
    }
    if (!value) return false;
    ip = address(value);
    return true;
}

std::string request(const Endpoint& endpoint, Action action, std::uint32_t local, std::uint16_t port) {
    const std::string method = action == Action::Add ? "AddPortMapping" :
                               action == Action::Remove ? "DeletePortMapping" : "GetExternalIPAddress";
    const auto number = std::to_string(port);
    std::string body = "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                       "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" + method +
                       " xmlns:u=\"" + endpoint.service + "\">";
    if (action != Action::Address)
        body += "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + number +
                "</NewExternalPort><NewProtocol>UDP</NewProtocol>";
    if (action == Action::Add)
        body += "<NewInternalPort>" + number + "</NewInternalPort><NewInternalClient>" + address(local) +
                "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>RiftWii</NewPortMappingDescription>"
                "<NewLeaseDuration>" + std::to_string(lease) + "</NewLeaseDuration>";
    body += "</u:" + method + "></s:Body></s:Envelope>";
    return "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + endpoint.service + "#" + method +
           "\"\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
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

bool mapped(const std::uint8_t* data, unsigned size, std::uint16_t port) {
    return port && granted(data, size, port) == port;
}

bool public_ip(const std::uint8_t* data, unsigned size, std::string& ip) {
    if (size != 12 || half(data) != 128 || half(data + 2)) return false;
    const auto value = (half(data + 8) << 16) | half(data + 10);
    if (!value) return false;
    ip = address(value);
    return true;
}

}  // namespace riftwii::gcrouter

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace riftwii::gcrouter {

struct Endpoint {
    std::uint16_t port = 80;
    std::string path;
    std::string service;
};

enum class Action { Add, Address, Remove };
constexpr unsigned lease = 7200;
constexpr auto discover = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
                          "MAN: \"ssdp:discover\"\r\nMX: 1\r\n"
                          "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
std::string address(std::uint32_t ip);
bool location(std::string_view reply, std::uint32_t gateway, Endpoint& endpoint);
bool control(std::string_view xml, std::uint32_t gateway, Endpoint& endpoint);
bool external(std::string_view xml, std::string& ip);
std::string request(const Endpoint& endpoint, Action action, std::uint32_t local, std::uint16_t port);
std::array<std::uint8_t, 12> mapping(std::uint16_t port, bool remove);
// The outside port a NAT-PMP mapping answer grants for inside `port`, or 0
// when it isn't a successful answer for that port.
std::uint16_t granted(const std::uint8_t* data, unsigned size, std::uint16_t port);
bool mapped(const std::uint8_t* data, unsigned size, std::uint16_t port);
bool public_ip(const std::uint8_t* data, unsigned size, std::string& ip);

}  // namespace riftwii::gcrouter

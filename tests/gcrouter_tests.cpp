// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gcrouter.hpp"

#include <cstdio>

#define CHECK(condition) do { if (!(condition)) return std::printf("Failed at %d\n", __LINE__); } while (0)

int main() {
    using namespace riftwii::gcrouter;
    constexpr auto gateway = 0xc0a80101u;
    Endpoint endpoint;
    const std::string header = "HTTP/1.1 200 OK\r\nLOCATION: http://";
    CHECK(!location(header + "192.168.1.2/a\r\n", gateway, endpoint));
    CHECK(!location(header + "192.168.1.1:65536/a\r\n", gateway, endpoint));
    CHECK(location(header + "192.168.1.1:5000/root/device.xml\r\n", gateway, endpoint));
    CHECK(endpoint.port == 5000 && endpoint.path == "/root/device.xml");
    const std::string service = "<service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1"
                                "</serviceType><controlURL>";
    CHECK(!control(service + "//other/path</controlURL></service>", gateway, endpoint));
    CHECK(!control(service + "/bad\r\nHeader:x</controlURL></service>", gateway, endpoint));
    CHECK(!control(std::string(32769, 'a'), gateway, endpoint));
    CHECK(control(service + "ctl</controlURL></service>", gateway, endpoint));
    CHECK(endpoint.path == "/root/ctl");
    Endpoint queried = endpoint;
    queried.path = "/root/device.xml?next=/dir";
    CHECK(control(service + "ctl</controlURL></service>", gateway, queried));
    CHECK(queried.path == "/root/ctl");
    const auto add = request(endpoint, Action::Add, gateway + 1, 53790);
    CHECK(add.find("#AddPortMapping") != std::string::npos);
    CHECK(add.find("<NewInternalClient>192.168.1.2</NewInternalClient>") != std::string::npos);
    CHECK(add.find("<NewProtocol>UDP</NewProtocol>") != std::string::npos);
    CHECK(request(endpoint, Action::Remove, gateway, 53790).find("#DeletePortMapping") != std::string::npos);
    std::string ip;
    CHECK(!external("<NewExternalIPAddress>256.0.0.1</NewExternalIPAddress>", ip));
    CHECK(external("<NewExternalIPAddress>203.0.113.5</NewExternalIPAddress>", ip));
    CHECK(ip == "203.0.113.5");
    const auto packet = mapping(53790, false);
    CHECK(packet[1] == 1 && packet[4] == 210 && packet[5] == 30 && packet[10] == 28 && packet[11] == 32);
    CHECK(mapping(53790, true)[11] == 0);
    CHECK(mapping(53790, true)[4] == 210 && mapping(53790, true)[5] == 30);
    CHECK(mapping(53790, true)[6] == 0 && mapping(53790, true)[7] == 0);
    std::uint8_t response[] = {0, 129, 0, 0, 0, 0, 0, 1, 210, 30, 210, 30, 0, 0, 28, 32};
    CHECK(mapped(response, 16, 53790));
    for (unsigned size = 0; size < 16; ++size) CHECK(!mapped(response, size, 53790));
    CHECK(!mapped(response, 16, 53791));
    CHECK(granted(response, 16, 53790) == 53790);
    // A grant on another outside port is told apart, so it can be given
    // back, and isn't taken as the port asked for.
    std::uint8_t elsewhere[] = {0, 129, 0, 0, 0, 0, 0, 1, 210, 30, 210, 40, 0, 0, 28, 32};
    CHECK(granted(elsewhere, 16, 53790) == 53800);
    CHECK(!mapped(elsewhere, 16, 53790));
    CHECK(granted(elsewhere, 16, 53791) == 0);
    elsewhere[14] = elsewhere[15] = 0;  // no lease: not a grant
    CHECK(granted(elsewhere, 16, 53790) == 0);
    response[3] = 1;
    CHECK(!mapped(response, 16, 53790));
    CHECK(granted(response, 16, 53790) == 0);
    const std::uint8_t address_reply[] = {0, 128, 0, 0, 0, 0, 0, 1, 203, 0, 113, 5};
    CHECK(public_ip(address_reply, 12, ip) && ip == "203.0.113.5");
    return 0;
}

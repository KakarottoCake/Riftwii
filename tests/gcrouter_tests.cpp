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
    CHECK(packet[1] == 1 && packet[4] == 210 && packet[5] == 30 && packet[10] == 112 && packet[11] == 128);
    CHECK(add.find("<NewLeaseDuration>28800</NewLeaseDuration>") != std::string::npos);
    CHECK(mapping(53790, true)[11] == 0);
    CHECK(mapping(53790, true)[4] == 210 && mapping(53790, true)[5] == 30);
    CHECK(mapping(53790, true)[6] == 0 && mapping(53790, true)[7] == 0);
    std::uint8_t response[] = {0, 129, 0, 0, 0, 0, 0, 1, 210, 30, 210, 30, 0, 0, 28, 32};
    CHECK(mapped(response, 16, 53790));
    for (unsigned size = 0; size < 16; ++size) CHECK(!mapped(response, size, 53790));
    CHECK(!mapped(response, 16, 53791));
    CHECK(granted(response, 16, 53790) == 53790);
    // A router may grant less than was asked for (here 7200 seconds), or more
    // than 16 bits hold.
    CHECK(granted_seconds(response, 16, 53790) == 7200);
    CHECK(granted_seconds(response, 16, 53791) == 0 && granted_seconds(response, 15, 53790) == 0);
    response[13] = 1;
    CHECK(granted_seconds(response, 16, 53790) == 65536 + 7200);
    response[13] = 0;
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
    const std::uint8_t zero_address_reply[] = {0, 128, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0};
    std::uint32_t parsed_ip = 1;
    CHECK(public_ipv4(zero_address_reply, 12, parsed_ip) && parsed_ip == 0);
    CHECK(!public_ip(zero_address_reply, 12, ip));

    // Item 1 & 7: 0.0.0.0 parsing, address classification, and first-two-octet masking.
    CHECK(external_ip("<NewExternalIPAddress>0.0.0.0</NewExternalIPAddress>", parsed_ip) && parsed_ip == 0);
    CHECK(!external("<NewExternalIPAddress>0.0.0.0</NewExternalIPAddress>", ip));
    CHECK(classify_address(0u) == AddressClass::Zero);
    CHECK(!is_behind_another_router(AddressClass::Zero));

    auto ipv4 = [](unsigned a, unsigned b, unsigned c, unsigned d) -> std::uint32_t {
        return (a << 24) | (b << 16) | (c << 8) | d;
    };
    CHECK(classify_address(ipv4(10, 0, 0, 1)) == AddressClass::Private);
    CHECK(classify_address(ipv4(10, 255, 255, 254)) == AddressClass::Private);
    CHECK(classify_address(ipv4(172, 16, 0, 1)) == AddressClass::Private);
    CHECK(classify_address(ipv4(172, 31, 255, 254)) == AddressClass::Private);
    CHECK(classify_address(ipv4(172, 15, 255, 255)) == AddressClass::Public);
    CHECK(classify_address(ipv4(172, 32, 0, 1)) == AddressClass::Public);
    CHECK(classify_address(ipv4(192, 168, 0, 1)) == AddressClass::Private);
    CHECK(classify_address(ipv4(192, 168, 255, 254)) == AddressClass::Private);
    CHECK(classify_address(ipv4(192, 169, 0, 1)) == AddressClass::Public);
    CHECK(classify_address(ipv4(100, 64, 0, 1)) == AddressClass::CarrierShared);
    CHECK(classify_address(ipv4(100, 127, 255, 254)) == AddressClass::CarrierShared);
    CHECK(classify_address(ipv4(100, 63, 255, 255)) == AddressClass::Public);
    CHECK(classify_address(ipv4(100, 128, 0, 1)) == AddressClass::Public);
    CHECK(classify_address(ipv4(127, 0, 0, 1)) == AddressClass::OtherReserved);
    CHECK(classify_address(ipv4(169, 254, 1, 2)) == AddressClass::OtherReserved);
    CHECK(classify_address(ipv4(224, 0, 0, 1)) == AddressClass::OtherReserved);
    CHECK(classify_address(ipv4(203, 0, 113, 5)) == AddressClass::Public);

    CHECK(is_behind_another_router(AddressClass::Private));
    CHECK(is_behind_another_router(AddressClass::CarrierShared));
    CHECK(!is_behind_another_router(AddressClass::Public));
    CHECK(!is_behind_another_router(AddressClass::OtherReserved));
    CHECK(masked_address(ipv4(10, 20, 30, 40)) == "10.20.x.x");
    CHECK(masked_address(ipv4(100, 64, 12, 34)) == "100.64.x.x");
    CHECK(masked_address(ipv4(192, 168, 1, 99)) == "192.168.x.x");

    // Item 2: SOAP fault code parsing, lease-0 retry request, and 718/606/724/727 classification.
    unsigned error_code = 999;
    CHECK(classify_add_reply(200, "<u:AddPortMappingResponse/>", error_code) == AddOutcome::Added &&
          error_code == 0);
    CHECK(classify_add_reply(500, "<s:Fault><detail><UPnPError><errorCode>725</errorCode></UPnPError></detail></s:Fault>",
                             error_code) == AddOutcome::RetryPermanent &&
          error_code == 725);
    const auto perm_add = request(endpoint, Action::Add, gateway + 1, 53790, 0);
    CHECK(perm_add.find("<NewLeaseDuration>0</NewLeaseDuration>") != std::string::npos);

    CHECK(classify_add_reply(200, "<s:Fault><detail><UPnPError><errorCode> 718 </errorCode></UPnPError></detail></s:Fault>",
                             error_code) == AddOutcome::CheckExisting &&
          error_code == 718);
    CHECK(classify_add_reply(500, "<errorCode>606</errorCode>", error_code) == AddOutcome::Refused &&
          error_code == 606);
    CHECK(classify_add_reply(500, "<errorCode>724</errorCode>", error_code) == AddOutcome::Refused &&
          error_code == 724);
    CHECK(classify_add_reply(500, "<errorCode>727</errorCode>", error_code) == AddOutcome::Refused &&
          error_code == 727);
    CHECK(classify_add_reply(500, "<errorCode>501</errorCode>", error_code) == AddOutcome::Failed &&
          error_code == 501);
    CHECK(classify_add_reply(500, "Server error", error_code) == AddOutcome::Failed && error_code == 0);
    CHECK(classify_add_reply(200, "<s:Fault/>", error_code) == AddOutcome::Failed && error_code == 0);

    // Item 2 & 3: GetSpecificPortMappingEntry lookup and close-deletion ownership.
    const auto lookup_req = request(endpoint, Action::Lookup, gateway + 1, 53790);
    CHECK(lookup_req.find("#GetSpecificPortMappingEntry") != std::string::npos);
    CHECK(lookup_req.find("<NewExternalPort>53790</NewExternalPort>") != std::string::npos);

    const std::string our_entry =
        "<u:GetSpecificPortMappingEntryResponse>"
        "<NewInternalPort>53790</NewInternalPort>"
        "<NewInternalClient>192.168.1.2</NewInternalClient>"
        "<NewEnabled>1</NewEnabled>"
        "<NewPortMappingDescription>RiftWii</NewPortMappingDescription>"
        "</u:GetSpecificPortMappingEntryResponse>";
    CHECK(ownership_after_lookup(200, our_entry, gateway + 1, 53790) == MappingOwnership::Reused);
    // The time left on a rule that is already there, when the router says.
    MappingEntry timed;
    CHECK(parse_mapping_entry(our_entry, timed) && timed.seconds_left == 0);
    CHECK(parse_mapping_entry(our_entry + "<NewLeaseDuration>600</NewLeaseDuration>", timed) &&
          timed.seconds_left == 600);
    CHECK(parse_mapping_entry(our_entry + "<NewLeaseDuration>soon</NewLeaseDuration>", timed) &&
          timed.seconds_left == 0);
    // Only RiftWii's own rule for this console is opened again, and only when
    // it ends within half the time a new one gets.
    const std::string own_end = "</u:GetSpecificPortMappingEntryResponse>";
    const auto left = [&](const char* seconds) {
        std::string entry = our_entry;
        entry.insert(entry.find(own_end), std::string("<NewLeaseDuration>") + seconds + "</NewLeaseDuration>");
        return entry;
    };
    CHECK(worth_renewing(200, left("600"), gateway + 1, 53790));
    CHECK(worth_renewing(200, left("14399"), gateway + 1, 53790));
    CHECK(!worth_renewing(200, left("14400"), gateway + 1, 53790));
    CHECK(!worth_renewing(200, left("0"), gateway + 1, 53790));  // no end
    CHECK(!worth_renewing(200, our_entry, gateway + 1, 53790));  // the router didn't say
    CHECK(!worth_renewing(200, left("600"), gateway + 2, 53790) && !worth_renewing(200, left("600"), gateway + 1, 53791));
    CHECK(!worth_renewing(500, left("600"), gateway + 1, 53790));
    std::string players = left("600");
    players.replace(players.find("RiftWii"), 7, "Console");
    CHECK(!worth_renewing(200, players, gateway + 1, 53790));
    CHECK(should_delete_on_close(MappingOwnership::Created));
    CHECK(!should_delete_on_close(MappingOwnership::Reused));  // a reused rule is never ours to delete
    CHECK(!should_delete_on_close(MappingOwnership::None));
    // Before removing a Created rule, only the same console, port, enabled
    // flag and RiftWii description still let close delete it.
    CHECK(mapping_still_ours(200, our_entry, gateway + 1, 53790));
    const std::string replaced_entry =
        "<u:GetSpecificPortMappingEntryResponse>"
        "<NewInternalPort>53790</NewInternalPort>"
        "<NewInternalClient>192.168.1.50</NewInternalClient>"
        "<NewEnabled>1</NewEnabled>"
        "<NewPortMappingDescription>RiftWii</NewPortMappingDescription>"
        "</u:GetSpecificPortMappingEntryResponse>";
    CHECK(!mapping_still_ours(200, replaced_entry, gateway + 1, 53790));
    const std::string other_description_entry =
        "<u:GetSpecificPortMappingEntryResponse>"
        "<NewInternalPort>53790</NewInternalPort>"
        "<NewInternalClient>192.168.1.2</NewInternalClient>"
        "<NewEnabled>1</NewEnabled>"
        "<NewPortMappingDescription>Other device</NewPortMappingDescription>"
        "</u:GetSpecificPortMappingEntryResponse>";
    CHECK(!mapping_still_ours(200, other_description_entry, gateway + 1, 53790));
    const std::string no_description_entry =
        "<u:GetSpecificPortMappingEntryResponse>"
        "<NewInternalPort>53790</NewInternalPort>"
        "<NewInternalClient>192.168.1.2</NewInternalClient>"
        "<NewEnabled>1</NewEnabled>"
        "</u:GetSpecificPortMappingEntryResponse>";
    CHECK(!mapping_still_ours(200, no_description_entry, gateway + 1, 53790));
    CHECK(!mapping_still_ours(200, our_entry, gateway + 2, 53790));
    CHECK(!mapping_still_ours(200, our_entry, gateway + 1, 53791));
    const std::string disabled_ours =
        "<u:GetSpecificPortMappingEntryResponse>"
        "<NewInternalPort>53790</NewInternalPort>"
        "<NewInternalClient>192.168.1.2</NewInternalClient>"
        "<NewEnabled>0</NewEnabled>"
        "<NewPortMappingDescription>RiftWii</NewPortMappingDescription>"
        "</u:GetSpecificPortMappingEntryResponse>";
    CHECK(!mapping_still_ours(200, disabled_ours, gateway + 1, 53790));
    CHECK(!mapping_still_ours(500, "<errorCode>714</errorCode>", gateway + 1, 53790));
    CHECK(!mapping_still_ours(500, our_entry, gateway + 1, 53790));

    const std::string other_host_entry =
        "<NewInternalPort>53790</NewInternalPort>"
        "<NewInternalClient>192.168.1.50</NewInternalClient>"
        "<NewEnabled>1</NewEnabled>";
    CHECK(ownership_after_lookup(200, other_host_entry, gateway + 1, 53790) == MappingOwnership::None);

    const std::string other_port_entry =
        "<NewInternalPort>53791</NewInternalPort>"
        "<NewInternalClient>192.168.1.2</NewInternalClient>"
        "<NewEnabled>1</NewEnabled>";
    CHECK(ownership_after_lookup(200, other_port_entry, gateway + 1, 53790) == MappingOwnership::None);

    const std::string disabled_entry =
        "<NewInternalPort>53790</NewInternalPort>"
        "<NewInternalClient>192.168.1.2</NewInternalClient>"
        "<NewEnabled>0</NewEnabled>";
    CHECK(ownership_after_lookup(200, disabled_entry, gateway + 1, 53790) == MappingOwnership::None);
    CHECK(ownership_after_lookup(500, "<errorCode>714</errorCode>", gateway + 1, 53790) == MappingOwnership::None);

    // Item 5: loose SSDP parsing (HTTP/1.0, any header case, LF-only lines) and gateway selection.
    Endpoint ssdp_ep;
    CHECK(location("HTTP/1.0 200 OK\nLoCaTiOn:http://192.168.1.1:49000/igd.xml\n\n", gateway, ssdp_ep));
    CHECK(ssdp_ep.port == 49000 && ssdp_ep.path == "/igd.xml");
    CHECK(location("HTTP/1.1 200\nCACHE-CONTROL: max-age=60\nlOcAtIoN:   http://192.168.1.1:1901/desc.xml  \n",
                   gateway, ssdp_ep));
    CHECK(ssdp_ep.port == 1901 && ssdp_ep.path == "/desc.xml");
    CHECK(!location("HTTP/1.1 2000 OK\r\nLOCATION: http://192.168.1.1:5000/a.xml\r\n", gateway, ssdp_ep));
    CHECK(!location("HTTP/1.1 404 Not Found\r\nLOCATION: http://192.168.1.1:5000/a.xml\r\n", gateway, ssdp_ep));
    CHECK(!location("HTTP/1.1 200 OK\n\nLOCATION: http://192.168.1.1:5000/a.xml\n", gateway, ssdp_ep));

    const SsdpReply replies[] = {
        {gateway + 1, "HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.2:5000/other.xml\r\n\r\n"},
        {gateway, "HTTP/1.1 200 OK\r\nST: upnp:rootdevice\r\n\r\n"},
        {gateway, "HTTP/1.0 200 OK\nlocation: http://192.168.1.1:5001/first.xml\n\n"},
        {gateway, "HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.1:5002/second.xml\r\n\r\n"},
    };
    // The note of ports a game left open, for the next start to close.
    constexpr std::uint32_t now = 1790000000u;
    std::vector<OpenPort> open;
    add_open_port(open, {true, 53780, now - 60});
    add_open_port(open, {false, 53790, now});
    add_open_port(open, {true, 53780, now});  // opened again: one line, the new time
    CHECK(format_open_ports(open) == "pmp 53790 1790000000\nupnp 53780 1790000000\n");
    auto read = parse_open_ports(format_open_ports(open), now + lease - 1);
    CHECK(read.size() == 2 && !read[0].upnp && read[0].port == 53790 && read[1].upnp && read[1].port == 53780 &&
          read[1].opened == now);
    drop_open_port(read, true, 53790);  // the other kind's
    CHECK(read.size() == 2);
    drop_open_port(read, true, 53780);
    CHECK(read.size() == 1 && read[0].port == 53790);
    // Both kinds noted for one port: each closed one goes, and nothing is left.
    std::vector<OpenPort> both;
    add_open_port(both, {true, 53780, now});
    add_open_port(both, {false, 53780, now});
    CHECK(both.size() == 2);
    drop_open_port(both, true, 53780);
    CHECK(both.size() == 1 && !both[0].upnp);
    drop_open_port(both, false, 53780);
    CHECK(both.empty() && format_open_ports(both).empty());
    // The router has closed it by itself, or the clock went back.
    CHECK(parse_open_ports(format_open_ports(open), now + lease).empty());
    CHECK(parse_open_ports(format_open_ports(open), now - 1).empty());
    // Lines that aren't whole or aren't ones are passed over.
    read = parse_open_ports("\nupnp\nupnp 0 1790000000\nupnp 65536 1790000000\nupnp 53780\nupnp 53780 x\n"
                            "tcp 53780 1790000000\nupnp 53780 99999999999\nupnp 53781 1790000000\r\n"
                            "upnp 53782 1790000000",
                            now);
    CHECK(read.size() == 1 && read[0].port == 53781);
    for (unsigned port = 1; port <= 20; ++port) add_open_port(open, {true, static_cast<std::uint16_t>(port), now});
    CHECK(open.size() == max_open_ports && open.front().port == 13 && open.back().port == 20);
    std::string long_note;
    for (unsigned line = 0; line < 100; ++line) long_note += "upnp 53780 1790000000\n";
    CHECK(parse_open_ports(long_note, now).size() == max_open_ports);

    CHECK(pick_ssdp_reply(replies, 4, gateway, ssdp_ep));
    CHECK(ssdp_ep.port == 5001 && ssdp_ep.path == "/first.xml");
    return 0;
}

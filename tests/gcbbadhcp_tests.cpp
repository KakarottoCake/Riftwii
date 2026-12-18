// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "gc_bbadhcp.h"

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++g_failures;
}

std::uint16_t be16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}

std::vector<std::uint8_t> make_dhcp_request(const std::uint8_t mac[6], std::uint8_t msg_type,
                                            std::uint16_t sport = 68, std::uint16_t dport = 67) {
    std::vector<std::uint8_t> frame(342, 0);
    for (int i = 0; i < 6; ++i) {
        frame[i] = 0xFF;
        frame[6 + i] = mac[i];
    }
    frame[12] = 0x08;
    frame[13] = 0x00;

    // IPv4 header
    frame[14] = 0x45;
    const std::uint16_t ip_len = 328;
    frame[16] = static_cast<std::uint8_t>(ip_len >> 8);
    frame[17] = static_cast<std::uint8_t>(ip_len & 0xFF);
    frame[22] = 64;
    frame[23] = 17;
    frame[30] = 255;
    frame[31] = 255;
    frame[32] = 255;
    frame[33] = 255;

    // UDP header
    frame[34] = static_cast<std::uint8_t>(sport >> 8);
    frame[35] = static_cast<std::uint8_t>(sport & 0xFF);
    frame[36] = static_cast<std::uint8_t>(dport >> 8);
    frame[37] = static_cast<std::uint8_t>(dport & 0xFF);
    const std::uint16_t udp_len = 308;
    frame[38] = static_cast<std::uint8_t>(udp_len >> 8);
    frame[39] = static_cast<std::uint8_t>(udp_len & 0xFF);

    // BOOTP
    std::uint8_t* b = frame.data() + 42;
    b[0] = 1;  // BOOTREQUEST
    b[1] = 1;  // Ethernet
    b[2] = 6;
    b[4] = 0x12;
    b[5] = 0x34;
    b[6] = 0x56;
    b[7] = 0x78;
    b[10] = 0x80;
    std::memcpy(b + 28, mac, 6);
    b[236] = 0x63;
    b[237] = 0x82;
    b[238] = 0x53;
    b[239] = 0x63;
    // Pad before option 53 to test option scanning.
    b[240] = 0;
    b[241] = 53;
    b[242] = 1;
    b[243] = msg_type;
    b[244] = 255;
    return frame;
}

bool ip_header_checksum_valid(const std::uint8_t* ip) {
    std::uint32_t sum = 0;
    for (int i = 0; i < 20; i += 2) sum += be16(ip + i);
    while ((sum >> 16) != 0) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (sum & 0xFFFFu) == 0xFFFFu;
}

void test_ip_derivation() {
    const std::uint8_t m1[6] = {0x00, 0x09, 0xBF, 0x11, 0x22, 0x33};
    const std::uint8_t m2[6] = {0x00, 0x09, 0xBF, 0x00, 0x00, 0xBF};
    const std::uint8_t m3[6] = {0x00, 0x09, 0xBF, 0x11, 0x22, 0x34};
    std::uint8_t ip1[4]{}, ip2[4]{}, ip3[4]{};
    gc_bbadhcp_ip_from_mac(m1, ip1);
    gc_bbadhcp_ip_from_mac(m2, ip2);
    gc_bbadhcp_ip_from_mac(m3, ip3);
    check(ip1[0] == 169 && ip1[1] == 254 && ip1[2] != 0 && ip1[2] != 255 && ip1[3] != 0 && ip1[3] != 255,
          "m1 in valid 169.254 range");
    check(ip2[0] == 169 && ip2[1] == 254 && ip2[2] != 0 && ip2[2] != 255 && ip2[3] != 0 && ip2[3] != 255,
          "all-zero XOR host bits avoided .0/.255");
    check(std::memcmp(ip1, ip3, 4) != 0, "different MAC gives distinct IP");
}

void test_discover_and_request() {
    const std::uint8_t mac[6] = {0x00, 0x09, 0xBF, 0x12, 0x34, 0x56};
    std::uint8_t reply[GC_BBA_DHCP_REPLY_BYTES]{};
    std::uint32_t reply_len = 0;

    const auto discover = make_dhcp_request(mac, 1);
    check(gc_bbadhcp_handle(discover.data(), static_cast<std::uint32_t>(discover.size()), mac, reply, sizeof(reply),
                            &reply_len) == 1,
          "DHCP DISCOVER handled");
    check(reply_len == GC_BBA_DHCP_REPLY_BYTES, "reply matches expected frame size");
    check(std::memcmp(reply, mac, 6) == 0, "reply targets client MAC");
    check(std::memcmp(reply + 6, mac, 6) != 0, "reply uses virtual server source MAC");
    check(ip_header_checksum_valid(reply + 14), "IPv4 header checksum valid");
    check(be16(reply + 34) == 67 && be16(reply + 36) == 68, "UDP ports 67 -> 68");
    const std::uint8_t* b = reply + 42;
    check(b[0] == 2 && b[4] == 0x12 && b[7] == 0x78 && b[10] == 0x80, "BOOTREPLY preserves xid/flags");
    std::uint8_t expected_ip[4]{};
    gc_bbadhcp_ip_from_mac(mac, expected_ip);
    check(std::memcmp(b + 16, expected_ip, 4) == 0, "yiaddr matches MAC-derived IP");
    check(b[240] == 53 && b[241] == 1 && b[242] == 2, "DHCPOFFER option present");

    // Verify no router option (option 3) and netmask 255.255.0.0 present.
    bool saw_mask = false, saw_router = false;
    std::uint32_t p = 240;
    while (p < 300 && b[p] != 255) {
        const std::uint8_t code = b[p++];
        const std::uint8_t len = b[p++];
        if (code == 1 && len == 4) {
            saw_mask = b[p] == 255 && b[p + 1] == 255 && b[p + 2] == 0 && b[p + 3] == 0;
        }
        if (code == 3) saw_router = true;
        p += len;
    }
    check(saw_mask && !saw_router, "netmask 255.255.0.0 set with no router option");

    const auto request = make_dhcp_request(mac, 3);
    check(gc_bbadhcp_handle(request.data(), static_cast<std::uint32_t>(request.size()), mac, reply, sizeof(reply),
                            &reply_len) == 1,
          "DHCP REQUEST handled");
    check(reply[42 + 242] == 5, "DHCPACK option present");
}

void test_ignores_other_traffic() {
    const std::uint8_t mac[6] = {0x00, 0x09, 0xBF, 0x12, 0x34, 0x56};
    std::uint8_t reply[GC_BBA_DHCP_REPLY_BYTES]{};
    std::uint32_t reply_len = 99;

    auto non_dhcp = make_dhcp_request(mac, 1, 5000, 67);
    check(gc_bbadhcp_handle(non_dhcp.data(), static_cast<std::uint32_t>(non_dhcp.size()), mac, reply, sizeof(reply),
                            &reply_len) == 0 &&
              reply_len == 0,
          "ignores wrong UDP source port");

    auto release = make_dhcp_request(mac, 7);
    check(gc_bbadhcp_handle(release.data(), static_cast<std::uint32_t>(release.size()), mac, reply, sizeof(reply),
                            &reply_len) == 0,
          "ignores DHCPRELEASE");

    auto truncated = make_dhcp_request(mac, 1);
    truncated.resize(100);
    check(gc_bbadhcp_handle(truncated.data(), static_cast<std::uint32_t>(truncated.size()), mac, reply, sizeof(reply),
                            &reply_len) == 0,
          "ignores truncated frame");

    auto arp = make_dhcp_request(mac, 1);
    arp[13] = 0x06;  // 0x0806 ARP
    check(gc_bbadhcp_handle(arp.data(), static_cast<std::uint32_t>(arp.size()), mac, reply, sizeof(reply),
                            &reply_len) == 0,
          "ignores non-IPv4 EtherType");

    auto small_buf = make_dhcp_request(mac, 1);
    check(gc_bbadhcp_handle(small_buf.data(), static_cast<std::uint32_t>(small_buf.size()), mac, reply, 100,
                            &reply_len) == 0,
          "rejects short reply buffer");
}

}  // namespace

int main() {
    test_ip_derivation();
    test_discover_and_request();
    test_ignores_other_traffic();
    if (g_failures != 0) return 1;
    std::printf("gcbbadhcp_tests: ok\n");
    return 0;
}

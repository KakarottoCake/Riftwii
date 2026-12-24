// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gclan.hpp"

#include <iostream>
#include <string>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { const auto a_ = (a); const auto b_ = (b); if (a_ != b_) { std::cerr << "FAILED: " #a " == " #b " (" << a_ << " != " << b_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

void TestValidAddresses() {
    riftwii::GcLanTarget t;
    std::string err;

    EXPECT_TRUE(riftwii::parse_gc_lan_host("192.168.1.42", t, err));
    EXPECT_EQ(t.host, std::string("192.168.1.42"));
    EXPECT_EQ(t.port, riftwii::kGcLanDefaultPort);
    EXPECT_FALSE(t.has_port);
    EXPECT_TRUE(t.is_ipv4);
    EXPECT_EQ(t.ipv4, 0xC0A8012Au);
    EXPECT_EQ(riftwii::format_gc_lan_host(t), std::string("192.168.1.42"));
    EXPECT_TRUE(err.empty());

    EXPECT_TRUE(riftwii::parse_gc_lan_host("127.0.0.1:53781", t, err));
    EXPECT_EQ(t.host, std::string("127.0.0.1"));
    EXPECT_EQ(t.port, 53781u);
    EXPECT_TRUE(t.has_port);
    EXPECT_TRUE(t.is_ipv4);
    EXPECT_EQ(t.ipv4, 0x7F000001u);
    EXPECT_EQ(riftwii::format_gc_lan_host(t), std::string("127.0.0.1:53781"));

    EXPECT_TRUE(riftwii::parse_gc_lan_host("play-mkdd.example.org", t, err));
    EXPECT_EQ(t.host, std::string("play-mkdd.example.org"));
    EXPECT_EQ(t.port, riftwii::kGcLanDefaultPort);
    EXPECT_FALSE(t.has_port);
    EXPECT_FALSE(t.is_ipv4);
    EXPECT_EQ(riftwii::format_gc_lan_host(t), std::string("play-mkdd.example.org"));

    EXPECT_TRUE(riftwii::parse_gc_lan_host("host1.local:65535", t, err));
    EXPECT_EQ(t.host, std::string("host1.local"));
    EXPECT_EQ(t.port, 65535u);
    EXPECT_TRUE(t.has_port);
    EXPECT_FALSE(t.is_ipv4);
    EXPECT_EQ(riftwii::format_gc_lan_host(t), std::string("host1.local:65535"));

    EXPECT_TRUE(riftwii::parse_gc_lan_host("a:1", t, err));
    EXPECT_EQ(t.host, std::string("a"));
    EXPECT_EQ(t.port, 1u);
}

void TestRefusedAddresses() {
    riftwii::GcLanTarget t;
    std::string err;

    for (const std::string& bad : {
             std::string(""),
             std::string(" "),
             std::string("192.168.1.1 "),
             std::string("192.168.1.1\t"),
             std::string("192.168.1.1\n"),
             std::string("http://192.168.1.1"),
             std::string("192.168.1.1/path"),
             std::string("user@192.168.1.1"),
             std::string("192.168.1.256"),
             std::string("192.168.1"),
             std::string("192.168.1.1.1"),
             std::string("0.0.0.0"),
             std::string("255.255.255.255"),
             std::string(".example.com"),
             std::string("example.com."),
             std::string("example..com"),
             std::string("-bad.example.com"),
             std::string("bad-.example.com"),
             std::string("bad.-example.com"),
             std::string("example.com:"),
             std::string("example.com:0"),
             std::string("example.com:65536"),
             std::string("example.com:abc"),
             std::string("example.com:123456"),
             std::string("example.com:53780:1"),
             std::string("bad_underscore.com"),
             std::string(64, 'a') + ".com",
             std::string(254, 'a'),
             std::string(300, 'a'),
         }) {
        EXPECT_FALSE(riftwii::parse_gc_lan_host(bad, t, err));
        EXPECT_FALSE(err.empty());
    }
}

}  // namespace

// Room codes from the meeting server share the Join box with addresses.
void TestRoomCodes() {
    riftwii::GcLanTarget t;
    std::string err;
    EXPECT_TRUE(riftwii::parse_gc_lan_host("kart-42qx", t, err));
    EXPECT_TRUE(t.is_room_code);
    EXPECT_FALSE(t.is_ipv4);
    EXPECT_EQ(riftwii::format_gc_lan_host(t), std::string("KART-42QX"));
    EXPECT_TRUE(riftwii::parse_gc_lan_host("KART42QX", t, err));
    EXPECT_TRUE(t.is_room_code);
    EXPECT_TRUE(riftwii::parse_gc_lan_host("KART 42QX", t, err));
    EXPECT_EQ(t.host, std::string("KART-42QX"));
    // What a player types around a code: stray spaces and tabs, any case,
    // the dash or not. The saved text is the clean form.
    for (const char* typed : {" kart-42qx", "KART 42QX  ", "\t k a r t 4 2 q x \t", "Kart42Qx"}) {
        EXPECT_TRUE(riftwii::parse_gc_lan_host(typed, t, err));
        EXPECT_TRUE(t.is_room_code);
        EXPECT_EQ(riftwii::format_gc_lan_host(t), std::string("KART-42QX"));
    }
    // An address keeps its strictness: padding around it is still refused
    // (the cases above), only a code ignores spaces, tabs and dashes.
    EXPECT_FALSE(riftwii::parse_gc_lan_host(" 192.168.1.42", t, err));
    EXPECT_FALSE(riftwii::parse_gc_lan_host("192.168.1.42 ", t, err));
    EXPECT_FALSE(riftwii::parse_gc_lan_host("\tplay.example.org\t", t, err));
    EXPECT_FALSE(riftwii::parse_gc_lan_host("   ", t, err));
    // Not codes: an ordinary name, a code-like name with a port or a dot,
    // and symbols outside the alphabet.
    EXPECT_TRUE(riftwii::parse_gc_lan_host("kart42qx:53780", t, err));
    EXPECT_FALSE(t.is_room_code);
    EXPECT_TRUE(riftwii::parse_gc_lan_host("kart42qx.lan", t, err));
    EXPECT_FALSE(t.is_room_code);
    EXPECT_TRUE(riftwii::parse_gc_lan_host("desktop1", t, err));
    EXPECT_FALSE(t.is_room_code);
    EXPECT_TRUE(riftwii::parse_gc_lan_host("192.168.1.42", t, err));
    EXPECT_FALSE(t.is_room_code);

    // Logs never show a code, nor a mistyped one.
    EXPECT_EQ(riftwii::gc_lan_target_for_log("kart-42qx"), std::string("a room code"));
    EXPECT_EQ(riftwii::gc_lan_target_for_log("KART-42Q!"), std::string("an entry that isn't a room code or an address"));
    // Nor enough of an address to reach the host.
    EXPECT_EQ(riftwii::gc_lan_target_for_log("192.168.1.42:53780"), std::string("192.168.x.x:53780"));
    EXPECT_EQ(riftwii::gc_lan_target_for_log("203.0.113.7"), std::string("203.0.x.x"));
    EXPECT_EQ(riftwii::gc_lan_target_for_log("friend.example.net:5000"), std::string("a host name"));
    EXPECT_EQ(riftwii::gc_lan_target_for_log("203.0.113.777"), std::string("an entry that isn't a room code or an address"));
}

int main() {
    TestValidAddresses();
    TestRoomCodes();
    TestRefusedAddresses();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "gclan tests passed" << std::endl;
    return 0;
}

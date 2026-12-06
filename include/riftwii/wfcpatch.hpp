// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: ToadKing (wiilauncher-nossl)
// SPDX-FileCopyrightText: Leseratte (Wiimmfi)
// SPDX-FileCopyrightText: USB Loader GX contributors <https://github.com/wiidev/usbloadergx>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Online play after Nintendo Wi-Fi Connection: a game can be pointed at a
// replacement server. The patches that work on any game's loaded code are
// here; the Wii side (wii/launch/wfc.cpp) adds Mario Kart Wii's Wiimmfi patch and
// WiiLink WFC's hook.
namespace riftwii {

// RiftWii is our own server at wfc.riftwii.com: Mario Kart Wii keeps HTTPS
// there and trusts our root CA (include/riftwii/ca_riftwii_wfc.hpp); other
// games get the Custom treatment with that domain.
enum class WfcServer { Off, Wiimmfi, WiiLink, AltWfc, Custom, RiftWii };

// "off", "wiimmfi", "wiilink", "altwfc", "custom", "riftwii".
const char* to_string(WfcServer s);
bool parse_wfc_server(const std::string& s, WfcServer& out);
// The domain that replaces "nintendowifi.net" (empty for Off and WiiLink,
// which needs no domain patch); `custom` for Custom.
std::string wfc_domain(WfcServer s, const std::string& custom);
// A custom domain must fit where "nintendowifi.net" was: 4 to 16 letters,
// digits, dots and hyphens.
bool valid_wfc_domain(const std::string& domain);

// Every "https://..." string becomes "http://..." (the text moves one
// byte left inside its own terminator). Returns how many.
unsigned patch_https_to_http(std::uint8_t* bytes, std::size_t size);
// Every "nintendowifi.net" in a string becomes `domain`, the rest of the
// string following it and the end padded with zeros. Returns how many.
unsigned patch_wfc_domain(std::uint8_t* bytes, std::size_t size, const std::string& domain);

// Wiimmfi's patch for games other than Mario Kart Wii: its User-Agent
// mark, and for games with the GT2 receive bug the fix in its P2P and
// MASTER code. 0 when done, 1 when the game has that bug more than once
// (nothing patched), 2 when the bug's code was not found.
int patch_wiimmfi_generic(std::uint8_t* bytes, std::size_t size);

// The Wii SDK's IOS SSL calls that pick the root CA a connection trusts, as
// loaded in memory. SSLSetBuiltinRootCA(id, which) asks IOS for one of its
// built-in roots (Nintendo's, which only Nintendo's servers chain to);
// SSLSetRootCA(id, der, length) hands IOS a root of the game's own. Both
// open "/dev/net/ssl" and make one ioctlv with one input and two output
// buffers: 13 for the built-in root, 10 for a given one.
struct SslRootCaCalls {
    std::uint32_t set_root_ca = 0;          // SSLSetRootCA's first instruction
    std::uint32_t set_builtin_root_ca = 0;  // SSLSetBuiltinRootCA's first instruction
    unsigned root_ca_matches = 0;           // how many functions looked like each;
    unsigned builtin_matches = 0;           // anything but 1 means don't patch
};
// Where "/dev/net/ssl" is in `bytes` (loaded at `base`), or 0. With more
// than one copy, the first.
std::uint32_t find_ssl_device_name(const std::uint8_t* bytes, std::size_t size, std::uint32_t base);
// Looks through the code in `bytes` (loaded at `base`) for the two
// functions above, by what they do rather than by address, so every region
// and revision of a game built with the same SDK is covered. A function is
// the words between two blr; it counts when it puts `device_name` in r3
// (lis, then addi) and loads 10 or 13 into r4, 1 into r5 and 2 into r6.
// Adds what it finds to `found`, so it can be called once per loaded region.
void find_ssl_root_ca_calls(const std::uint8_t* bytes, std::size_t size, std::uint32_t base,
                            std::uint32_t device_name, SslRootCaCalls& found);
// The four instructions that go over SSLSetBuiltinRootCA's start so it
// becomes SSLSetRootCA(id, ca, ca_length): r3 (the connection) is kept,
// r4 and r5 are loaded, and a plain branch (not a call) keeps the return
// address, so SSLSetRootCA's result goes back to the game's caller.
// ca_length must be below 0x8000.
void ssl_builtin_root_ca_redirect(std::uint32_t at, std::uint32_t set_root_ca, std::uint32_t ca,
                                  std::uint32_t ca_length, std::uint32_t out[4]);

}  // namespace riftwii

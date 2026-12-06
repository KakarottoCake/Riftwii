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
// buffers: 13 for the built-in root, 10 for a given one. The numbers are
// those of Dolphin's IOS SSL device (IOCTLV_NET_SSL_SETBUILTINROOTCA and
// IOCTLV_NET_SSL_SETROOTCA in Core/IOS/Network/SSL.h), and a Dolphin run of
// Mario Kart Wii PAL with the patch logged one SETROOTCA of 856 bytes and
// no SETBUILTINROOTCA.
struct SslRootCaCalls {
    std::uint32_t set_root_ca = 0;          // SSLSetRootCA's first instruction
    std::uint32_t set_builtin_root_ca = 0;  // SSLSetBuiltinRootCA's first instruction
    unsigned root_ca_matches = 0;           // how many functions looked like each;
    unsigned builtin_matches = 0;           // anything but 1 means don't patch
    // Code that does what one of them does but whose start could not be
    // told for sure (no stack frame set up at its first word, or a second
    // one inside it): the entry might be wrong, so nothing is patched.
    unsigned unclear_matches = 0;
};
// Every copy of "/dev/net/ssl" found so far, as loaded addresses. A fixed
// array so the search allocates nothing; copies past the last slot are
// counted in `overflow`, and any overflow means don't patch.
struct SslDeviceNames {
    std::uint32_t at[8] = {};
    unsigned count = 0;
    unsigned overflow = 0;
};
// Adds where "/dev/net/ssl" is in `bytes` (loaded at `base`) to `found`,
// so it can be called once per loaded region.
void find_ssl_device_names(const std::uint8_t* bytes, std::size_t size, std::uint32_t base, SslDeviceNames& found);
// Looks through the code in `bytes` (loaded at `base`) for the two
// functions above, by what they do rather than by address, so every region
// and revision of a game built with the same SDK is covered. A function is
// the words between two blr, and must set up its stack frame at its first
// word (stwu r1,-N(r1), or the SDK's aligned-frame form clrlwi r11,r1 ...
// stwux r1,r1,r11) and nowhere else. It counts when it puts one of
// `names` in r3 (lis, then addi, with nothing else written to that
// register between them) and loads 10 or 13 into r4, 1 into r5 and 2 into
// r6. Adds what it finds to `found`, so it can be called once per region.
void find_ssl_root_ca_calls(const std::uint8_t* bytes, std::size_t size, std::uint32_t base,
                            const SslDeviceNames& names, SslRootCaCalls& found);
// The four instructions that go over SSLSetBuiltinRootCA's start so it
// becomes SSLSetRootCA(id, ca, ca_length): r3 (the connection) is kept,
// r4 and r5 are loaded, and a plain branch (not a call) keeps the return
// address, so SSLSetRootCA's result goes back to the game's caller.
// ca_length must be below 0x8000 and the branch within 32 MB
// (plan_ssl_root_ca checks both).
void ssl_builtin_root_ca_redirect(std::uint32_t at, std::uint32_t set_root_ca, std::uint32_t ca,
                                  std::uint32_t ca_length, std::uint32_t out[4]);

// Where the root goes and what is written, once every check passed.
struct SslRootCaPlan {
    std::uint32_t ca = 0;          // the root's address, 32-byte aligned; also the new MEM2 arena end
    std::uint32_t builtin_at = 0;    // SSLSetBuiltinRootCA's first word
    std::uint32_t redirect[4] = {};  // what goes over its first four words
};
// Checks that the root can go in: each call found exactly once, no unclear
// match, one device name, the MEM2 arena (`arena_lo` from 0x80003124,
// `arena_hi` from 0x80003128) in MEM2 with room for `ca_length` bytes plus
// alignment above its start, and the branch in range. Returns nullptr and
// fills `out` when it can; otherwise a sentence for boot.log saying why not.
const char* plan_ssl_root_ca(const SslRootCaCalls& calls, const SslDeviceNames& names, std::uint32_t arena_lo,
                             std::uint32_t arena_hi, std::uint32_t ca_length, SslRootCaPlan& out);

// What Mario Kart Wii gets on RiftWii's server.
enum class MkwRiftWiiPath {
    RootCa,     // https kept, the game trusts RiftWii's root
    PlainHttp,  // the root can't go in: https->http, as for other games
    NoNames,    // no Nintendo server name was changed (the image was already
                // patched for some server): leave it as it is, no root
};
MkwRiftWiiPath mkw_riftwii_path(unsigned names_changed, bool root_ca_planned);

}  // namespace riftwii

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
// NoSsl only makes https http and leaves the server names alone, as USB
// Loader GX's "NoSSL" does (for a game already pointed at a server, or a DNS redirect).
enum class WfcServer { Off, Wiimmfi, WiiLink, AltWfc, Custom, RiftWii, NoSsl };

// "off", "wiimmfi", "wiilink", "altwfc", "custom", "riftwii", "nossl".
const char* to_string(WfcServer s);
bool parse_wfc_server(const std::string& s, WfcServer& out);
// The domain that replaces "nintendowifi.net" (empty for Off, NoSsl and
// WiiLink, which needs no domain patch); `custom` for Custom.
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

// A license that has been online on another server keeps the profile id that
// server gave it, and the game's DWC login code compares it with the one our
// server's GPCM login (lc 2) brings. On a mismatch Mario Kart Wii stops with
// error 60000, every time, since the game never tells the server its stored
// id. On RiftWii's server the mismatch is sent into the game's own
// registration of a new license instead (CTGP-R's behaviour, nothing copied):
// login state 3 with a temporary login id made of the console's NAS userid
// and the license's pseudo login id; the game then asks for its own profile,
// sets its lastname, logs in again and stores the new profile id, so the
// license's friend code on our server is not the one it had elsewhere.
//
// Three pieces of the DWC library are found by what they do; each must be
// found exactly once, with the same r13 offset for the login control:
//   - the check: the login control from r13, its state compared with 2, then
//     the user data's profile id compared with lc 2's and a bne to the error
//     block (error -60000), which ends with a b just before the state-3
//     check (cmpwi r0,3; bne) and the state-3 block that asks for the
//     profile (a call with lc 2's profile id in r4);
//   - the NAS userid: the registration's call that returns it in r3:r4 and
//     hands it to the temporary login id (bl; lwz rX,control(r13); mr r5,r3;
//     mr r6,r4; addi r3,rX,temp; bl);
//   - the registration's copy of the user data's pseudo login id into the
//     temporary one (three words, lwz/stw in the game's order).
// The new words call the getter and change r0 and r3-r12, so the state-3
// block must not read any of those before it sets them (the info pointer it
// reads lc 2's profile id from must be in r14-r31), and the getter must not
// read r3-r10 before setting them, as it gets no arguments. The login
// control's register at the check may be a volatile one: the new words load
// the control again from r13. The error block must not be reached by falling
// into it (the word before it is a b or blr) or by any branch but the
// check's bne, in any loaded region (count_dwc_block_entries).
struct DwcReregisterSites {
    std::uint32_t error_at = 0;         // first word of the error block
    std::uint32_t error_words = 0;      // its words, the closing b included
    std::uint32_t mismatch_at = 0;      // the check's bne into the error block
    std::uint32_t closing_at = 0;       // the error block's closing b
    std::uint32_t state3_at = 0;        // the state-3 block
    std::int32_t control = 0;           // r13 offset of the login control pointer
    std::uint32_t state_field = 0;      // the control's login state
    std::uint32_t user_data_field = 0;  // the control's user data pointer
    unsigned check_matches = 0;
    // A check whose error block or state-3 block was not what it should be,
    // or whose state-3 block reads a register the new words change.
    unsigned unclear_checks = 0;
    // Branches into the error block other than the check's bne, from all
    // regions (count_dwc_block_entries).
    unsigned block_entries = 0;

    std::uint32_t userid_getter = 0;  // returns the NAS userid in r3:r4
    std::int32_t getter_control = 0;
    std::uint32_t getter_temp_field = 0;
    unsigned getter_matches = 0;
    // Getters whose code reads r3-r10 before setting them (an argument), or
    // that could not be read to the end (a branch, or outside the region).
    unsigned getter_unclear = 0;

    std::int32_t copy_control = 0;
    std::uint32_t copy_user_data_field = 0;
    std::uint32_t copy_temp_field = 0;
    std::uint32_t pseudo_field = 0;  // the pseudo login id in the user data
    unsigned copy_matches = 0;
};
// Adds what is in `bytes` (loaded at `base`) to `found`; once per region.
void find_dwc_reregister_sites(const std::uint8_t* bytes, std::size_t size, std::uint32_t base,
                               DwcReregisterSites& found);
// After find_dwc_reregister_sites has seen every region: adds to
// `found.block_entries` the branches in `bytes` (b, bl, bc, relative or
// absolute) that land inside the error block, other than the check's bne.
// Once per region.
void count_dwc_block_entries(const std::uint8_t* bytes, std::size_t size, std::uint32_t base,
                             DwcReregisterSites& found);

constexpr unsigned kDwcReregisterWords = 12;
struct DwcReregisterPlan {
    std::uint32_t at = 0;  // the error block's first word
    std::uint32_t words[kDwcReregisterWords] = {};
};
// Checks the sites and builds what goes over the start of the error block:
//   bl   userid_getter            r3:r4 = the NAS userid
//   lwz  r5, control(r13)         the login control
//   lwz  r6, user_data(r5)        its user data
//   rlwinm r7, r3, 0, 21, 31      the low 11 bits of the userid's high word
//   ori  r7, r7, 0x800            login id type 1: the registration checks
//   stw  r7, temp(r5)               the temporary id's type is 1 (in PAL, its
//                                   call at 0x800D06F0 to 0x800EBF54)
//   stw  r4, temp+4(r5)           the userid's low word
//   lwz  r0, pseudo+8(r6)         the pseudo login id's player id
//   stw  r0, temp+8(r5)
//   li   r0, 3
//   stw  r0, state(r5)            login state 3: registration
//   b    state3_at                ask for the own profile, as state 3 does
// which is what the game's own registration puts in the temporary login id
// (the NAS userid and the license's player id). Nothing new is added to
// memory: the words go over the error block, which nothing else reaches
// (block_entries must be 0, so count_dwc_block_entries must have run).
// Returns nullptr and fills `out`, or a sentence for boot.log saying why not.
const char* plan_dwc_reregister(const DwcReregisterSites& sites, DwcReregisterPlan& out);

}  // namespace riftwii

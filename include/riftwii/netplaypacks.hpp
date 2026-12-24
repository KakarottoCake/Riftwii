// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "riftwii/launch.hpp"

// The mod pack check before netplay starts (docs/NETPLAY.md design rule
// 7). Every console runs the same game from the same inputs, so a pack,
// option or code that is on for one console and not another splits the
// session. Before the setup finishes, each console sends the others a
// short list of what it is about to apply: its Riivolution packs and the
// choice picked for every option, its code builds, a fingerprint of its
// Gecko codes, and one of the patched files' layout. A console that gets
// a list different from its own refuses to start and says what differs.
//
// Packs are compared by their XML (its bytes' fingerprint) and choices,
// and the patched files by path and size, not by every byte: reading a
// whole pack (a Project+ or Newer folder is hundreds of MB) at every
// launch would take minutes. Two copies of a pack whose XML and file
// sizes match but whose file contents differ are not caught.
//
// Everything here runs in the launcher before the game starts; nothing
// stays in the game's memory. The menu's program has little room left
// under the 16 MiB line (wii/core/mem1tail.ld), so a list is kept as one
// string in the datagram's own layout rather than in nested containers.
namespace riftwii {

enum class NetPackKind : std::uint8_t {
    Pack = 1,       // a Riivolution XML pack: name = its file's name, print = its XML's bytes
    CodeBuild = 2,  // a code build (a Project+ build, say): name = its name
    Codes = 3,      // the launch's Gecko codes (code builds' and cheats'): print = the code list's bytes
    Files = 4,      // the packs' patched files: print = paths, sizes, memory patches, main.dol
    Game = 5,       // the booted disc: name = its six-character disc ID, print = its revision
};

// One console's list: its entries one after another. An entry is its
// kind (a byte), its name (a text), its fingerprint (4 bytes, most
// significant first), how many choices follow (a byte), then each choice
// as two texts, the option ("Section/Option", riftwii::option_key) and
// the choice picked. A text is its length (a byte) and its bytes, at most
// kNetPackNameBytes, never cut inside a UTF-8 character, so both consoles
// compare the same text that travels.
// The host's game settings that every console takes (docs/WIINETPLAY.md,
// section 7): the language the host's game sees (the console's language
// code, 0 Japanese ... 9 Korean, as riftwii/gamelang.hpp) and its TV shape
// (0 4:3, 1 16:9). They travel in the host's pack list but aren't part of
// the comparison: a guest's own settings are replaced, not refused.
constexpr std::uint8_t kNetSettingUnset = 0xFF;
struct NetGameSettings {
    std::uint8_t language = kNetSettingUnset;
    std::uint8_t aspect = kNetSettingUnset;
    bool any() const { return language != kNetSettingUnset || aspect != kNetSettingUnset; }
};

struct NetPackList {
    std::string entries;
    // Set by decode_net_packs when the sender's list did not fit one
    // datagram: an entry missing from `entries` may still be on.
    bool cut = false;
    // Sent by the host only; outside the list's fingerprint.
    NetGameSettings settings;
};

constexpr std::size_t kNetPackNameBytes = 48;

// FNV-1a, 32 bits, the same as the netplay card check's.
std::uint32_t net_pack_hash(const void* bytes, std::size_t size, std::uint32_t hash = 2166136261u);
inline std::uint32_t net_pack_hash(const std::string& text, std::uint32_t hash = 2166136261u) {
    return net_pack_hash(text.data(), text.size(), hash);
}
// A word, most significant byte first.
std::uint32_t net_pack_hash_word(std::uint32_t word, std::uint32_t hash);

// "sd:/riivolution/NewerSMBW.xml" -> "NewerSMBW".
std::string_view net_pack_name(std::string_view xml_path);

// Adds an entry without choices.
void net_pack_add(NetPackList& list, NetPackKind kind, std::string_view name, std::uint32_t print);
// Adds a Riivolution pack's entry: its name from its XML's path,
// `xml_print` the fingerprint of its XML's bytes, and the options that are
// on (at most 255; nobody turns on more in one pack).
void net_pack_add(NetPackList& list, const PackageChoices& package, std::uint32_t xml_print);

// One entry, read back from a list.
struct NetPackEntry {
    NetPackKind kind = NetPackKind::Pack;
    std::string_view name;
    std::uint32_t print = 0;
    std::uint8_t choices = 0;
    const std::uint8_t* first_choice = nullptr;  // `choices` pairs of texts
};
// Reads the entry at `at` and moves `at` past it. False at `end`, or for
// an entry that is damaged or runs past `end`.
bool net_pack_read(const std::uint8_t*& at, const std::uint8_t* end, NetPackEntry& entry);
// The choice picked for `option` ("Section/Option"), empty when it is off.
std::string_view net_pack_choice(const NetPackEntry& entry, std::string_view option);

// The fingerprint of the whole list, every name and choice included.
std::uint32_t net_pack_list_print(const NetPackList& list);

// The datagram: "RWPK", version, entry count, flags, the sender's UDP
// port (some IOS versions leave a datagram's source port out, as the
// GameCube setup notes), then the whole list's fingerprint, the host's
// language and TV shape (NetGameSettings, kNetSettingUnset when not sent)
// and the entries. Kept under kNetPackBytes so it is never cut into IP fragments:
// entries that do not fit are left out (flag 1), and the fingerprint still
// covers all of them.
constexpr std::uint32_t kNetPackMagic = 0x5257504Bu;  // "RWPK"
constexpr std::uint8_t kNetPackVersion = 2;
constexpr std::size_t kNetPackBytes = 1400;
std::string encode_net_packs(const NetPackList& list, std::uint16_t port = 0);
// False for anything that is not a whole, well-formed list.
bool decode_net_packs(const void* bytes, std::size_t size, NetPackList& out, std::uint32_t& print);
inline bool is_net_packs(const void* data, std::size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    return size >= 16 && ((std::uint32_t(bytes[0]) << 24) | (std::uint32_t(bytes[1]) << 16) |
                          (std::uint32_t(bytes[2]) << 8) | bytes[3]) == kNetPackMagic;
}
// The port the sender put in, 0 for none.
inline std::uint16_t net_packs_port(const void* data, std::size_t size) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    return is_net_packs(bytes, size) ? static_cast<std::uint16_t>((bytes[8] << 8) | bytes[9]) : 0;
}

// What differs, in plain words, from this console's point of view: `who`
// names the other console at the start of a sentence ("The host", "The
// guest at 192.168.1.21"). Empty when the lists match, else one sentence
// per difference, separated by spaces, each starting with `who`. At most
// `most` differences are named, then how many more there are; with a
// fingerprint that differs but nothing named (a list cut short), one
// general sentence.
std::string net_pack_differences(const NetPackList& mine, std::uint32_t mine_print, const NetPackList& theirs,
                                 std::uint32_t their_print, const char* who, unsigned most = 3);

// One console's side of the check, for a setup loop: send `datagram` to
// the other consoles every so often, and pass every datagram received to
// check().
struct NetPackCheck {
    NetPackList mine;
    std::uint32_t print = 0;
    std::string datagram;
    // `port`: this console's own UDP port, sent along (net_packs_port).
    explicit NetPackCheck(NetPackList list, std::uint16_t port = 0);

    enum class Result {
        Other,    // not a pack list (another setup packet), or a damaged one
        Match,    // the sender applies what this console does
        Differs,  // `refusal` says what differs and what to do
    };
    // `refusal` is emptied on a match and left alone for anything else.
    // `sent`, when given, gets the sender's settings from any well-formed
    // list (Match or Differs).
    Result check(const void* bytes, std::size_t size, const char* who, std::string& refusal,
                 const char* cut_notice = "The other console's pack list was cut short.",
                 NetGameSettings* sent = nullptr) const;
};

}  // namespace riftwii

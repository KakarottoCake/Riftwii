// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netplaypacks.hpp"
#include "riftwii/logtext.hpp"

#include <cstdarg>
#include <cstdio>
#include <utility>

// Kept small: the menu's program sits under the 16 MiB line with little
// room to spare (wii/core/mem1tail.ld). Lists are walked in place, and
// every message is one format string.
namespace riftwii {

namespace {

constexpr std::uint8_t kCut = 1;  // flags: entries were left out
constexpr std::size_t kHeaderBytes = 16;

// A string_view's length and bytes, for a "%.*s" in a format.
#define VIEW(text) static_cast<int>((text).size()), (text).data()

void put_word(std::string& out, std::uint32_t word) {
    for (int shift = 24; shift >= 0; shift -= 8) out += static_cast<char>(word >> shift);
}

std::uint32_t get_word(const std::uint8_t* at) {
    return (std::uint32_t(at[0]) << 24) | (std::uint32_t(at[1]) << 16) | (std::uint32_t(at[2]) << 8) | at[3];
}

// At most kNetPackNameBytes, never ending inside a UTF-8 character. A pack's
// option names may hold control bytes, which get_text refuses: they are sent
// as printable text.
void put_text(std::string& out, std::string_view text) {
    std::size_t size = text.size();
    if (size > kNetPackNameBytes) {
        size = kNetPackNameBytes;
        while (size > 0 && (static_cast<std::uint8_t>(text[size]) & 0xC0) == 0x80) --size;
    }
    out += static_cast<char>(size);
    for (std::size_t index = 0; index < size; ++index) out += one_line_byte(text[index]);
}

// False for a text cut short, too long or not printable: it is shown to the
// player and logged.
bool get_text(const std::uint8_t*& at, const std::uint8_t* end, std::string_view& text) {
    if (at == end) return false;
    const std::size_t size = *at++;
    if (size > kNetPackNameBytes || static_cast<std::size_t>(end - at) < size) return false;
    text = std::string_view(reinterpret_cast<const char*>(at), size);
    if (has_control_bytes(text)) return false;
    at += size;
    return true;
}

const std::uint8_t* begin_of(const NetPackList& list) {
    return reinterpret_cast<const std::uint8_t*>(list.entries.data());
}

const std::uint8_t* end_of(const NetPackList& list) {
    return begin_of(list) + list.entries.size();
}

bool find(const NetPackList& list, NetPackKind kind, std::string_view name, NetPackEntry& found) {
    for (const std::uint8_t* at = begin_of(list); net_pack_read(at, end_of(list), found);) {
        if (found.kind == kind && found.name == name) return true;
    }
    return false;
}

std::string_view shown(std::string_view choice) {
    return choice.empty() ? std::string_view("Off") : choice;
}

// "Section/Option" (riftwii::option_key) as the Mods screen names it.
std::string_view option_name(std::string_view key) {
    std::size_t slash = 0;
    while (slash < key.size() && key[slash] != '/') ++slash;
    if (slash < key.size()) key.remove_prefix(slash + 1);
    return key;
}

// The differences found so far: the first `most` as sentences, then only
// counted.
struct Found {
    std::string text;
    unsigned count = 0;
    unsigned most = 0;
};

__attribute__((format(printf, 2, 3))) void say(Found& found, const char* format, ...) {
    if (found.count++ >= found.most) return;
    // The longest: a 30-byte name for the other console and four texts of
    // at most kNetPackNameBytes.
    char text[320];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof text, format, args);
    va_end(args);
    if (!found.text.empty()) found.text += ' ';
    found.text += text;
}

}  // namespace

std::uint32_t net_pack_hash(const void* bytes, std::size_t size, std::uint32_t hash) {
    const auto* at = static_cast<const std::uint8_t*>(bytes);
    for (std::size_t index = 0; index < size; ++index) hash = (hash ^ at[index]) * 16777619u;
    return hash;
}

std::uint32_t net_pack_hash_word(std::uint32_t word, std::uint32_t hash) {
    const std::uint8_t bytes[4] = {static_cast<std::uint8_t>(word >> 24), static_cast<std::uint8_t>(word >> 16),
                                   static_cast<std::uint8_t>(word >> 8), static_cast<std::uint8_t>(word)};
    return net_pack_hash(bytes, sizeof bytes, hash);
}

std::string_view net_pack_name(std::string_view xml_path) {
    // npos + 1 is 0: no folder, the whole path.
    std::string_view name = xml_path.substr(xml_path.find_last_of("/\\") + 1);
    const std::size_t size = name.size();
    // ".xml" in any case; | 0x20 lowers an ASCII letter.
    if (size > 4 && name[size - 4] == '.' && (name[size - 3] | 0x20) == 'x' && (name[size - 2] | 0x20) == 'm' &&
        (name[size - 1] | 0x20) == 'l')
        name.remove_suffix(4);
    return name;
}

void net_pack_add(NetPackList& list, NetPackKind kind, std::string_view name, std::uint32_t print) {
    list.entries += static_cast<char>(kind);
    put_text(list.entries, name);
    put_word(list.entries, print);
    list.entries += '\0';  // no choices
}

void net_pack_add(NetPackList& list, const PackageChoices& package, std::uint32_t xml_print) {
    net_pack_add(list, NetPackKind::Pack, net_pack_name(package.xml_sd_path), xml_print);
    // The choice count is the entry's last byte; options that are off
    // stay out.
    const std::size_t count_at = list.entries.size() - 1;
    std::uint8_t count = 0;
    for (const auto& choice : package.choices) {
        if (choice.second.empty() || count == 255) continue;
        put_text(list.entries, choice.first);
        put_text(list.entries, choice.second);
        ++count;
    }
    list.entries[count_at] = static_cast<char>(count);
}

bool net_pack_read(const std::uint8_t*& at, const std::uint8_t* end, NetPackEntry& entry) {
    const std::uint8_t* next = at;
    if (next == end || *next < static_cast<std::uint8_t>(NetPackKind::Pack) ||
        *next > static_cast<std::uint8_t>(NetPackKind::Game))
        return false;
    entry.kind = static_cast<NetPackKind>(*next++);
    if (!get_text(next, end, entry.name) || end - next < 5) return false;
    entry.print = get_word(next);
    next += 4;
    entry.choices = *next++;
    entry.first_choice = next;
    for (unsigned text = 0; text < 2u * entry.choices; ++text) {
        std::string_view skipped;
        if (!get_text(next, end, skipped)) return false;
    }
    at = next;
    return true;
}

std::string_view net_pack_choice(const NetPackEntry& entry, std::string_view option) {
    // The entry was read whole, so its texts are known to be there.
    const std::uint8_t* at = entry.first_choice;
    for (unsigned index = 0; index < entry.choices; ++index) {
        std::string_view key, value;
        get_text(at, at + 1 + *at, key);
        get_text(at, at + 1 + *at, value);
        if (key == option) return value;
    }
    return {};
}

std::uint32_t net_pack_list_print(const NetPackList& list) {
    // Every text carries its length, so the bytes alone tell lists apart.
    return net_pack_hash(list.entries);
}

std::string encode_net_packs(const NetPackList& list, std::uint16_t port) {
    std::string out;
    put_word(out, kNetPackMagic);
    put_word(out, std::uint32_t(kNetPackVersion) << 24);  // entries and flags set below
    out += static_cast<char>(port >> 8);
    out += static_cast<char>(port);
    put_word(out, net_pack_list_print(list));
    out += static_cast<char>(list.settings.language);
    out += static_cast<char>(list.settings.aspect);
    unsigned count = 0;
    NetPackEntry entry;
    for (const std::uint8_t *start = begin_of(list), *at = start; net_pack_read(at, end_of(list), entry); start = at) {
        const std::size_t bytes = static_cast<std::size_t>(at - start);
        if (count == 255 || out.size() + bytes > kNetPackBytes) {
            out[6] = static_cast<char>(kCut);
            break;
        }
        out.append(reinterpret_cast<const char*>(start), bytes);
        ++count;
    }
    out[5] = static_cast<char>(count);
    return out;
}

bool decode_net_packs(const void* data, std::size_t size, NetPackList& out, std::uint32_t& print) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    out = NetPackList{};
    if (size > kNetPackBytes || !is_net_packs(bytes, size) || bytes[4] != kNetPackVersion || bytes[6] > kCut ||
        bytes[7] || (bytes[14] > 9 && bytes[14] != kNetSettingUnset) || (bytes[15] > 1 && bytes[15] != kNetSettingUnset))
        return false;
    const std::uint8_t* at = bytes + kHeaderBytes;
    NetPackEntry entry;
    for (unsigned index = 0; index < bytes[5]; ++index) {
        if (!net_pack_read(at, bytes + size, entry)) return false;
    }
    if (at != bytes + size) return false;
    print = get_word(bytes + 10);
    out.entries.assign(reinterpret_cast<const char*>(bytes + kHeaderBytes), size - kHeaderBytes);
    out.cut = bytes[6] == kCut;
    out.settings.language = bytes[14];
    out.settings.aspect = bytes[15];
    return true;
}

std::string net_pack_differences(const NetPackList& mine, std::uint32_t mine_print, const NetPackList& theirs,
                                 std::uint32_t their_print, const char* who, unsigned most) {
    Found found;
    found.most = most;
    if (mine_print == their_print) return found.text;
    NetPackEntry pack, other;
    {
        NetPackEntry my_game, their_game;
        bool has_mine = false, has_theirs = false;
        for (const std::uint8_t* at = begin_of(mine); net_pack_read(at, end_of(mine), my_game);) {
            if (my_game.kind == NetPackKind::Game) {
                has_mine = true;
                break;
            }
        }
        for (const std::uint8_t* at = begin_of(theirs); net_pack_read(at, end_of(theirs), their_game);) {
            if (their_game.kind == NetPackKind::Game) {
                has_theirs = true;
                break;
            }
        }
        const bool missing = has_mine ? !has_theirs && !theirs.cut : has_theirs && !mine.cut;
        if (missing || (has_mine && has_theirs &&
                        (my_game.name != their_game.name || my_game.print != their_game.print))) {
            say(found, "%s has a different game or disc revision.", who);
        }
    }
    // Packs and code builds, by name: on one side only, a different
    // version, or a different choice.
    for (const NetPackKind kind : {NetPackKind::Pack, NetPackKind::CodeBuild}) {
        const char* what = kind == NetPackKind::Pack ? "pack" : "code build";
        for (const std::uint8_t* at = begin_of(theirs); net_pack_read(at, end_of(theirs), pack);) {
            if (pack.kind == kind && !find(mine, kind, pack.name, other))
                say(found, "%s has the %.*s %s on; you don't.", who, VIEW(pack.name), what);
        }
        for (const std::uint8_t* at = begin_of(mine); net_pack_read(at, end_of(mine), pack);) {
            if (pack.kind != kind) continue;
            if (!find(theirs, kind, pack.name, other)) {
                // Past the end of a list cut short: not known to be off.
                if (!theirs.cut) say(found, "%s doesn't have the %.*s %s on; you do.", who, VIEW(pack.name), what);
                continue;
            }
            if (other.print != pack.print) {
                say(found, "%s has a different version of the %.*s %s.", who, VIEW(pack.name), what);
                continue;
            }
            // Every option that is on for either side, each once: this
            // side's first, then the other's that are off here.
            for (int side = 0; side < 2; ++side) {
                const NetPackEntry& from = side == 0 ? pack : other;
                const std::uint8_t* choice = from.first_choice;
                for (unsigned index = 0; index < from.choices; ++index) {
                    std::string_view key, value;
                    get_text(choice, choice + 1 + *choice, key);
                    get_text(choice, choice + 1 + *choice, value);
                    const std::string_view a = net_pack_choice(pack, key), b = net_pack_choice(other, key);
                    if (a == b || (side == 1 && !a.empty())) continue;
                    say(found, "%s has \"%.*s\" set to \"%.*s\" in the %.*s pack; you have \"%.*s\".", who,
                        VIEW(option_name(key)), VIEW(shown(b)), VIEW(pack.name), VIEW(shown(a)));
                }
            }
        }
    }
    // Gecko codes: one fingerprint for them all.
    const bool my_codes = find(mine, NetPackKind::Codes, "", pack);
    const bool their_codes = find(theirs, NetPackKind::Codes, "", other);
    // On one side only, or different. Past the end of a list cut short,
    // the other side's codes are not known to be off.
    const bool one_side = my_codes != their_codes;
    const bool cut_off = my_codes && !their_codes && theirs.cut;
    const bool different = my_codes && their_codes && pack.print != other.print;
    if ((one_side && !cut_off) || different) say(found, "%s has different cheats or codes on.", who);
    if (!found.count) {
        // Nothing named: the packs' files (NetPackKind::Files), their order,
        // or a part left off a list cut short differs.
        say(found, "%s has different pack files.", who);
    }
    if (found.count > most) {
        const unsigned more = found.count - most;
        found.most = found.count + 1;
        say(found, "And %u more difference%s.", more, more == 1 ? "" : "s");
    }
    return found.text;
}

NetPackCheck::NetPackCheck(NetPackList list, std::uint16_t port)
    : mine(std::move(list)), print(net_pack_list_print(mine)), datagram(encode_net_packs(mine, port)) {}

NetPackCheck::Result NetPackCheck::check(const void* bytes, std::size_t size, const char* who,
                                         std::string& refusal, const char* cut_notice,
                                         NetGameSettings* sent) const {
    NetPackList theirs;
    std::uint32_t their_print = 0;
    if (!decode_net_packs(bytes, size, theirs, their_print)) return Result::Other;
    if (sent) *sent = theirs.settings;
    refusal = net_pack_differences(mine, print, theirs, their_print, who);
    if (refusal.empty()) return Result::Match;
    if (theirs.cut) {
        refusal += ' ';
        refusal += cut_notice;
    }
    refusal += " Every console needs the same game, packs, options and codes.";
    return Result::Differs;
}

}  // namespace riftwii

#undef VIEW

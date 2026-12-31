// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/reportprivacy.hpp"

#include "riftwii/gclan.hpp"
#include "riftwii/meet.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

namespace riftwii {
namespace {

// The most names looked for: a report has one LAN play host and a few PCs.
constexpr std::size_t kMaxNames = 64;
constexpr std::size_t kConsoleIdDigits = 8;

// Plain ASCII tests: the text may hold any bytes.
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool is_word(char c) { return is_digit(c) || is_letter(c); }
bool is_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool is_name_char(char c) { return is_word(c) || c == '-' || c == '_'; }
char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

std::string lowered(std::string text) {
    for (char& c : text) c = lower(c);
    return text;
}

bool contains(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

// Where the LAN play host is written, and what ends it there. Logs kept from
// older versions have it in full.
struct HostPlace {
    const char* before;
    const char* after;
};
constexpr HostPlace kHostPlaces[] = {
    {"\tgclanhost\t", "\r\n"},                      // a choices file
    {"to join over the internet (host ", ")\r\n"},  // the launch log's lines
    {"LAN play join target (", ")\r\n"},
    {"LAN play could not find host \"", "\"\r\n"},
};

// What gc_lan_target_for_log gave, which must not be described again.
bool already_described(const std::string& host) {
    return host.compare(0, 2, "a ") == 0 || host.compare(0, 3, "an ") == 0 || contains(host, ".x.x") ||
           (!host.empty() && host.front() == '(');
}

// A name to look for elsewhere: a host name's characters with a letter
// among them (addresses are found by their shape).
void add_name(std::string name, std::vector<std::string>& names) {
    name = lowered(name.substr(0, name.find(':')));
    while (!name.empty() && name.back() == '.') name.pop_back();
    bool letter = false;
    for (char c : name) {
        if (!is_name_char(c) && c != '.') return;
        letter = letter || is_letter(c);
    }
    if (!letter || names.size() >= kMaxNames) return;
    if (std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
}

// A link's parts, from its "://".
struct Link {
    bool share = false;       // smb, cifs or nfs: its host is somebody's PC
    std::size_t user = 0;     // where the user (and password) starts
    std::size_t host = 0;     // past the '@', or the same as `user` without one
    std::size_t host_end = 0; // before the port or the path
};

Link link_at(const std::string& text, std::size_t colon) {
    Link link;
    std::size_t scheme = colon;
    while (scheme > 0 && is_letter(text[scheme - 1])) --scheme;
    const std::string name = lowered(text.substr(scheme, colon - scheme));
    link.share = name == "smb" || name == "cifs" || name == "nfs";
    link.user = link.host = colon + 3;
    for (std::size_t i = link.user; i < text.size(); ++i) {
        const char c = text[i];
        if (static_cast<unsigned char>(c) <= ' ' || std::strchr("/\\\"'<>?#", c) != nullptr) break;
        if (c == '@') link.host = i + 1;
    }
    link.host_end = link.host;
    while (link.host_end < text.size() && (is_name_char(text[link.host_end]) || text[link.host_end] == '.')) ++link.host_end;
    return link;
}

std::string hide_lan_hosts(std::string out) {
    for (const HostPlace& place : kHostPlaces) {
        std::size_t at = 0;
        while ((at = out.find(place.before, at)) != std::string::npos) {
            at += std::strlen(place.before);
            const std::size_t end = std::min(out.find_first_of(place.after, at), out.size());
            const std::string host = out.substr(at, end - at);
            if (host.empty() || already_described(host)) continue;
            const std::string shown = gc_lan_target_for_log(host);
            out.replace(at, end - at, shown);
            at += shown.size();
        }
    }
    return out;
}

std::string hide_links(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 64);
    std::size_t at = 0;
    for (std::size_t colon = text.find("://"); colon != std::string::npos; colon = text.find("://", colon + 3)) {
        const Link link = link_at(text, colon);
        out.append(text, at, link.user - at);
        at = link.user;
        if (link.host != link.user) {
            out += "(user)@";
            at = link.host;
        }
        if (!link.share || link.host_end == link.host) continue;
        // An address keeps its shape for the step that shortens those.
        const std::string host = text.substr(link.host, link.host_end - link.host);
        if (std::none_of(host.begin(), host.end(), is_letter) || contains(host, ".x.x")) continue;
        out += "(host)";
        at = link.host_end;
    }
    out.append(text, at, std::string::npos);
    return out;
}

bool about_network(const std::string& line) {
    for (const char* word : {"DNS:", "LAN play", "Network share", "://"}) {
        if (contains(line, word)) return true;
    }
    return false;
}

bool name_at(const std::string& text, std::size_t at, const std::string& name) {
    if (at + name.size() > text.size()) return false;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (lower(text[at + i]) != name[i]) return false;
    }
    return at + name.size() == text.size() || !is_name_char(text[at + name.size()]);
}

std::string hide_names(const std::string& text, const std::vector<std::string>& names) {
    std::string out;
    out.reserve(text.size() + 64);
    bool network_line = false;
    std::size_t at = 0;
    while (at < text.size()) {
        if (at == 0 || text[at - 1] == '\n') {
            network_line = about_network(text.substr(at, std::min(text.find('\n', at), text.size()) - at));
        }
        std::size_t length = 0;
        if (is_name_char(text[at]) && (at == 0 || !is_name_char(text[at - 1]))) {
            for (const std::string& name : names) {
                if (!network_line && name.find('.') == std::string::npos) continue;
                if (name.size() > length && name_at(text, at, name)) length = name.size();
            }
        }
        if (length != 0) {
            out += "(host)";
            at += length;
        } else {
            out += text[at++];
        }
    }
    return out;
}

// A room code as RiftWii writes it (meet::format_room_code). The same shape
// can be two ordinary words in capitals ("GAME-CUBE"), so it must mix
// letters and digits, unless its line speaks of a code.
bool room_code_at(const std::string& text, std::size_t at) {
    constexpr std::size_t kHalf = meet::kCodeLen / 2;
    constexpr std::size_t kLength = meet::kCodeLen + 1;
    if (at + kLength > text.size() || text[at + kHalf] != '-') return false;
    if (at > 0 && is_name_char(text[at - 1])) return false;
    if (at + kLength < text.size() && is_name_char(text[at + kLength])) return false;
    bool letter = false, digit = false;
    for (std::size_t i = 0; i < kLength; ++i) {
        const char c = text[at + i];
        if (i == kHalf) continue;
        if (c == '\0' || std::strchr(meet::kCodeAlphabet, c) == nullptr) return false;
        letter = letter || is_letter(c);
        digit = digit || is_digit(c);
    }
    if (letter && digit) return true;
    const std::size_t line = at == 0 ? 0 : text.rfind('\n', at - 1) + 1;  // npos + 1 is 0
    return contains(lowered(text.substr(line, at - line)), "code");
}

// The length of the IPv4 address at `at`, 0 for none; `kept` is how much of
// it stays ("192.168."). A number over 255 counts too: it is a mistyped
// address, which an error message may quote.
std::size_t ipv4_at(const std::string& text, std::size_t at, std::size_t& kept) {
    if (!is_digit(text[at])) return 0;
    if (at > 0 && is_digit(text[at - 1])) return 0;
    // "v1.2.3.4" is a version.
    if (at > 0 && lower(text[at - 1]) == 'v' && (at == 1 || !is_word(text[at - 2]))) return 0;
    std::size_t i = at;
    for (unsigned part = 0; part < 4; ++part) {
        if (part != 0) {
            if (i >= text.size() || text[i] != '.') return 0;
            ++i;
        }
        if (part == 2) kept = i - at;
        const std::size_t start = i;
        while (i < text.size() && is_digit(text[i])) ++i;
        if (i == start || i - start > 3) return 0;
    }
    // Netmasks, "any address" and this console itself name nobody.
    const std::string first = text.substr(at, text.find('.', at) - at);
    if (first == "0" || first == "127" || first == "255") return 0;
    return i - at;
}

bool hex_pair(const std::string& text, std::size_t at) {
    return at + 1 < text.size() && is_hex(text[at]) && is_hex(text[at + 1]);
}

// Six pairs of hex digits joined by ':' or '-', and not part of a longer
// run (a fingerprint).
bool mac_at(const std::string& text, std::size_t at) {
    constexpr std::size_t kLength = 17;
    if (at + kLength > text.size()) return false;
    const char joint = text[at + 2];
    if (joint != ':' && joint != '-') return false;
    if (at > 0 && is_word(text[at - 1])) return false;
    if (at >= 3 && text[at - 1] == joint && hex_pair(text, at - 3) && (at == 3 || !is_word(text[at - 4]))) return false;
    for (std::size_t pair = 0; pair < 6; ++pair) {
        if (!hex_pair(text, at + pair * 3)) return false;
        if (pair < 5 && text[at + pair * 3 + 2] != joint) return false;
    }
    const std::size_t end = at + kLength;
    if (end < text.size() && is_word(text[end])) return false;
    const bool goes_on = end < text.size() && text[end] == joint && hex_pair(text, end + 1) &&
                         (end + 3 == text.size() || !is_word(text[end + 3]));
    return !goes_on;
}

std::string hide_numbers(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 64);
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t kept = 0;
        if (!is_word(text[at])) {
            out += text[at++];
        } else if (room_code_at(text, at)) {
            out += "(room code)";
            at += meet::kCodeLen + 1;
        } else if (mac_at(text, at)) {
            const char joint = text[at + 2];
            for (unsigned pair = 0; pair < 5; ++pair) (out += "xx") += joint;
            out.append(text, at + 15, 2);
            at += 17;
        } else if (const std::size_t length = ipv4_at(text, at, kept)) {
            out.append(text, at, kept);
            out += "x.x";
            at += length;
        } else {
            out += text[at++];
        }
    }
    return out;
}

bool console_id_at(const std::string& text, std::size_t at) {
    if (at > 0 && is_word(text[at - 1])) return false;
    if (at + kConsoleIdDigits > text.size()) return false;
    if (!std::all_of(text.begin() + static_cast<std::ptrdiff_t>(at),
                     text.begin() + static_cast<std::ptrdiff_t>(at + kConsoleIdDigits), is_hex)) return false;
    return at + kConsoleIdDigits == text.size() || !is_word(text[at + kConsoleIdDigits]);
}

std::string hide_console_ids(std::string out, std::uint32_t console_id) {
    static const std::string kHidden = "(console ID)";
    for (const char* before : {"another Wii (console ", "the Wii that moved it ("}) {
        std::size_t at = 0;
        while ((at = out.find(before, at)) != std::string::npos) {
            at += std::strlen(before);
            if (console_id_at(out, at)) out.replace(at, kConsoleIdDigits, kHidden);
        }
    }
    if (console_id == 0) return out;
    char lower_case[16], upper_case[16];
    std::snprintf(lower_case, sizeof(lower_case), "%08x", static_cast<unsigned>(console_id));
    std::snprintf(upper_case, sizeof(upper_case), "%08X", static_cast<unsigned>(console_id));
    for (const char* digits : {lower_case, upper_case}) {
        std::size_t at = 0;
        while ((at = out.find(digits, at)) != std::string::npos) {
            if (console_id_at(out, at)) {
                out.replace(at, kConsoleIdDigits, kHidden);
                at += kHidden.size();
            } else {
                ++at;
            }
        }
    }
    return out;
}

}  // namespace

void collect_private_hosts(const std::string& text, std::vector<std::string>& names) {
    for (const HostPlace& place : kHostPlaces) {
        std::size_t at = 0;
        while ((at = text.find(place.before, at)) != std::string::npos) {
            at += std::strlen(place.before);
            const std::size_t end = std::min(text.find_first_of(place.after, at), text.size());
            const std::string host = text.substr(at, end - at);
            GcLanTarget target;
            std::string error;
            // A room code is found by its shape; without its dash it could
            // be a word, and it is written that way nowhere.
            if (already_described(host) || (parse_gc_lan_host(host, target, error) && target.is_room_code)) continue;
            add_name(host, names);
        }
    }
    for (std::size_t colon = text.find("://"); colon != std::string::npos; colon = text.find("://", colon + 3)) {
        const Link link = link_at(text, colon);
        if (link.share && !contains(text.substr(link.host, link.host_end - link.host), ".x.x"))
            add_name(text.substr(link.host, link.host_end - link.host), names);
    }
}

std::string hide_private_text(std::string text, const std::vector<std::string>& names, std::uint32_t console_id) {
    // Each result replaces the text before it, so two copies are the most
    // held: a report's logs are large for the Wii.
    text = hide_lan_hosts(std::move(text));
    text = hide_links(text);
    if (!names.empty()) text = hide_names(text, names);
    text = hide_numbers(text);
    return hide_console_ids(std::move(text), console_id);
}

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/problemreport.hpp"

#include "riftwii/cheats.hpp"
#include "riftwii/reportprivacy.hpp"
#include "riftwii/textlines.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <utility>

namespace riftwii {
namespace {

// Room for a part's header line and the note where its middle was cut.
constexpr std::size_t kPartOverhead = 160;

// A remote server's words for the screen: printable ASCII only.
std::string printable(std::string text) {
    text.erase(std::remove_if(text.begin(), text.end(), [](char c) { return c < 0x20 || c > 0x7E; }), text.end());
    return text;
}

bool json_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Where the value of `name` (written with its quotes, "id" or 'error')
// starts: after the name, any spaces, the colon and any spaces. npos when
// the name isn't there or no colon follows it.
std::size_t json_value_at(const std::string& text, const std::string& name) {
    std::size_t at = text.find(name);
    if (at == std::string::npos) return at;
    at += name.size();
    while (at < text.size() && json_space(text[at])) ++at;
    if (at >= text.size() || text[at] != ':') return std::string::npos;
    ++at;
    while (at < text.size() && json_space(text[at])) ++at;
    return at;
}

// The quoted value of `name` in a server's answer, quoted with " or ' and
// perhaps escaped once (\"), at most 80 characters, printable ASCII only;
// empty when there is none. `escaped` says whether the value held an
// escape or a character that isn't printable ASCII (dropped from what is
// returned), so the value isn't exactly what the server wrote. Not a JSON parser: it only has to find a reason to show or a
// paste's id, and never reads past the answer.
std::string json_string_after(const std::string& text, const std::string& name, bool* escaped = nullptr) {
    if (escaped) *escaped = false;
    std::size_t at = json_value_at(text, name);
    if (at == std::string::npos) return std::string();
    // A value inside a string that was itself quoted opens with \" (dpaste.com's
    // 413: "{'request': ..., 'error': \"Can't post ...\"}"); only then does \"
    // close it.
    const bool opened_escaped = at + 1 < text.size() && text[at] == '\\';
    if (opened_escaped) ++at;
    if (at >= text.size() || (text[at] != '"' && text[at] != '\'')) return std::string();
    const char quote = text[at++];
    std::string value;
    while (at < text.size() && value.size() < 80) {
        const char c = text[at];
        if (c == quote && !opened_escaped) break;
        // An escape keeps the character after it, unless it is the escaped
        // quote that closes an escaped value.
        if (c == '\\' && at + 1 < text.size()) {
            if (opened_escaped && text[at + 1] == quote) break;
            if (escaped) *escaped = true;
            value += text[at + 1];
            at += 2;
            continue;
        }
        value += c;
        ++at;
    }
    std::string shown = printable(value);
    if (escaped && shown.size() != value.size()) *escaped = true;
    return shown;
}

// Why a server refused, from a JSON answer: its "error" or "message" text.
std::string json_reason(const std::string& text) {
    for (const char* key : {"'error'", "\"error\"", "\"message\""}) {
        const std::string reason = json_string_after(text, key);
        if (!reason.empty()) return reason;
    }
    return std::string();
}

std::string header(const ReportPart& part, std::size_t cut) {
    std::string line = "\n===== " + part.name;
    if (!part.found) return line + " (not there) =====\n";
    line += " (" + std::to_string(part.text.size()) + " bytes";
    if (cut != 0) line += ", " + std::to_string(cut) + " cut from the middle";
    return line + ") =====\n";
}

// The part in at most `keep` bytes: a third from the start, the rest from
// the end, each on whole lines where there are any.
std::string shorten(const std::string& text, std::size_t keep, std::size_t& cut) {
    cut = 0;
    if (text.size() <= keep) return text;
    std::size_t head = keep / 3;
    std::size_t tail = text.size() - (keep - head);
    const std::size_t head_line = text.rfind('\n', head);
    if (head_line != std::string::npos && head_line > head / 2) head = head_line + 1;
    const std::size_t tail_line = text.find('\n', tail);
    if (tail_line != std::string::npos && tail_line < tail + (keep - head) / 2) tail = tail_line + 1;
    cut = tail - head;
    return text.substr(0, head) + "\n[... " + std::to_string(cut) + " bytes cut ...]\n" + text.substr(tail);
}

std::string trim(const std::string& s) { return trim_text(s, " \t\r\n"); }

}  // namespace

std::string ctgp_update_header_report(const std::uint8_t* data, std::size_t size,
                                      std::uint64_t file_size) {
    std::string out = "File size: " + std::to_string(file_size) + " bytes\n";
    if (data == nullptr || size < 32) return out + "Update header: fewer than 32 bytes could be read\n";
    if (std::memcmp(data, "DIA0", 4) != 0) return out + "Update header: not DIA0\n";
    const auto word = [data](std::size_t at) {
        return (std::uint32_t(data[at]) << 24) | (std::uint32_t(data[at + 1]) << 16) |
               (std::uint32_t(data[at + 2]) << 8) | std::uint32_t(data[at + 3]);
    };
    const std::uint32_t declared_size = word(4);
    out += "Declared size: " + std::to_string(declared_size) + " bytes";
    out += declared_size == file_size ? " (matches file)\n" : " (DOES NOT match file)\n";
    // Hex keeps arbitrary on-card identifiers out of the report's text and
    // distinguishes the full eight-byte package ID, including region suffixes.
    char identity[96];
    std::snprintf(identity, sizeof(identity), "Package ID: %08lx%08lx; version: %08lx\n",
                  static_cast<unsigned long>(word(16)), static_cast<unsigned long>(word(20)),
                  static_cast<unsigned long>(word(24)));
    out += identity;
    out += "Header metadata only; payload and signature were not checked.\n";
    return out;
}

std::string printable_utf8(const std::string& text) {
    std::string out = text;
    const std::size_t n = text.size();
    std::size_t i = 0;
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80) {
            if ((c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7F) out[i] = '?';
            ++i;
            continue;
        }
        // The sequence's length and the range its second byte must be in
        // (which rules out overlong forms, surrogates and > U+10FFFF).
        std::size_t len = 0;
        unsigned char lo = 0x80, hi = 0xBF;
        if (c >= 0xC2 && c <= 0xDF) len = 2;
        else if (c == 0xE0) len = 3, lo = 0xA0;
        else if (c >= 0xE1 && c <= 0xEC) len = 3;
        else if (c == 0xED) len = 3, hi = 0x9F;
        else if (c >= 0xEE && c <= 0xEF) len = 3;
        else if (c == 0xF0) len = 4, lo = 0x90;
        else if (c >= 0xF1 && c <= 0xF3) len = 4;
        else if (c == 0xF4) len = 4, hi = 0x8F;
        bool ok = len != 0 && i + len <= n;
        for (std::size_t k = 1; ok && k < len; ++k) {
            const unsigned char b = static_cast<unsigned char>(text[i + k]);
            ok = k == 1 ? (b >= lo && b <= hi) : (b >= 0x80 && b <= 0xBF);
        }
        if (!ok) {
            out[i] = '?';
            ++i;
            continue;
        }
        i += len;
    }
    return out;
}

std::string hide_url_keys(const std::string& text) {
    std::string out;
    std::size_t at = 0;
    for (std::size_t i = 0; i + 5 <= text.size(); ++i) {
        if (text[i] != '?' && text[i] != '&') continue;
        const char k = text[i + 1], e = text[i + 2], y = text[i + 3];
        if ((k != 'k' && k != 'K') || (e != 'e' && e != 'E') || (y != 'y' && y != 'Y') || text[i + 4] != '=') continue;
        std::size_t end = i + 5;
        while (end < text.size() && text[end] != '&' && text[end] != '#' && text[end] != '"' && text[end] != '\'' &&
               text[end] != '<' && text[end] != '>' && static_cast<unsigned char>(text[end]) > ' ')
            ++end;
        out.append(text, at, i + 5 - at);
        out += "(hidden)";
        at = end;
        i = end - 1;
    }
    out.append(text, at, std::string::npos);
    return out;
}

namespace {

// One text as a report may show it. Each step's result replaces the last,
// so no more than two copies are held (reportsend.cpp asks for that much).
std::string public_text(std::string text, const std::vector<std::string>& hosts, std::uint32_t console_id) {
    text = printable_utf8(text);
    text = hide_settings_secrets(text);
    text = hide_url_keys(text);
    return hide_private_text(std::move(text), hosts, console_id);
}

}  // namespace

std::string assemble_report(const std::string& raw_summary, const std::vector<ReportPart>& raw_parts,
                            std::size_t limit, std::uint32_t console_id) {
    // A host's name in one part (the choices file) is looked for in all.
    std::vector<std::string> hosts;
    collect_private_hosts(raw_summary, hosts);
    for (const ReportPart& p : raw_parts) collect_private_hosts(p.text, hosts);
    const std::string summary = public_text(raw_summary, hosts, console_id);
    std::vector<ReportPart> parts = raw_parts;
    for (ReportPart& p : parts) {
        p.name = public_text(std::move(p.name), hosts, console_id);
        p.text = public_text(std::move(p.text), hosts, console_id);
    }
    std::size_t fixed = summary.size() + 64;
    std::size_t largest = 0;
    for (const ReportPart& p : parts) {
        fixed += kPartOverhead + p.name.size() * 2;
        largest = std::max(largest, p.text.size());
    }
    const std::size_t budget = limit > fixed ? limit - fixed : 0;
    // The largest share every part may keep: parts under it stay whole.
    const auto total_at = [&](std::size_t cap) {
        std::size_t total = 0;
        for (const ReportPart& p : parts) total += std::min(p.text.size(), cap);
        return total;
    };
    std::size_t cap = largest;
    if (total_at(cap) > budget) {
        std::size_t low = 0, high = largest;
        while (low < high) {
            const std::size_t mid = low + (high - low + 1) / 2;
            if (total_at(mid) <= budget) low = mid;
            else high = mid - 1;
        }
        cap = low;
    }

    std::string out = summary;
    if (!out.empty() && out.back() != '\n') out += '\n';
    out += "\nIn this report:\n";
    for (const ReportPart& p : parts) {
        out += "  " + p.name + (p.found ? " (" + std::to_string(p.text.size()) + " bytes)" : " (not there)") + "\n";
    }
    for (const ReportPart& p : parts) {
        std::size_t cut = 0;
        const std::string body = p.found ? shorten(p.text, cap, cut) : std::string();
        out += header(p, cut);
        out += body;
        if (!body.empty() && body.back() != '\n') out += '\n';
    }
    out += "\n===== end of report =====\n";
    return out;
}

namespace {

// The game ID that starts `text` (up to the next space), or "".
std::string game_id_at(const std::string& text) {
    const std::string id = text.substr(0, text.find(' '));
    if (id.size() != 4 && id.size() != 6) return "";
    for (char c : id) {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return "";
    }
    return id;
}

// Whether text[at, eq) is a secret setting's key. Only its letters and
// digits count, in any case, so a byte order mark before it or another
// separator in it makes no difference. False for text that is no plain key
// (a log line, XML), which an '=' may follow just as well.
bool secret_key(const std::string& text, std::size_t at, std::size_t eq) {
    constexpr std::size_t kLongestKey = 64;
    if (eq - at > kLongestKey) return false;
    std::string key;
    for (std::size_t i = at; i < eq; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x80 && std::isalnum(c) != 0) key += static_cast<char>(std::tolower(c));
        // The mark's bytes, or the '?' printable_utf8 put for another kind.
        else if (c < 0x80 && std::strchr("_- \t?", c) == nullptr) return false;
    }
    if (key == "pin") return true;
    for (const char* secret : {"riitag", "tagkey", "tagid", "parentalpin", "password", "apikey"}) {
        if (key.find(secret) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

std::string hide_settings_secrets(const std::string& settings) {
    std::string out;
    out.reserve(settings.size() + 64);
    std::size_t at = 0;
    while (at < settings.size()) {
        const std::size_t end = std::min(settings.find_first_of("\r\n", at), settings.size());
        const std::size_t eq = settings.find_first_of("=\r\n", at);
        if (eq < end && secret_key(settings, at, eq)) {
            out.append(settings, at, eq + 1 - at);
            out += " (hidden)";
        } else {
            out.append(settings, at, end - at);
        }
        if (end < settings.size()) out += settings[end];
        at = end + 1;
    }
    return out;
}

std::string launched_game_id(const std::string& boot_log) {
    const std::string first = boot_log.substr(0, boot_log.find('\n'));
    const std::size_t at = first.find(": launch ");
    if (at != std::string::npos) return game_id_at(first.substr(at + 9));
    // A boot without packs: the disc line, the first one only.
    LineReader lines(boot_log);
    std::string line;
    while (lines.next(line)) {
        const std::size_t disc = line.find("] Disc: ");
        if (disc != std::string::npos) return game_id_at(line.substr(disc + 8));
        if (line.compare(0, 6, "Disc: ") == 0) return game_id_at(line.substr(6));
    }
    return "";
}

std::vector<std::string> enabled_pack_files(const std::string& choices) {
    std::vector<std::string> out;
    LineReader lines(choices);
    std::string line;
    while (lines.next(line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t t1 = line.find('\t');
        if (t1 == std::string::npos || line.find('\t', t1 + 1) != std::string::npos) continue;
        const std::string file = line.substr(0, t1);
        if (file == "*riftwii*" || line.substr(t1 + 1) != "on") continue;
        if (std::find(out.begin(), out.end(), file) == out.end()) out.push_back(file);
    }
    return out;
}

bool pack_xml_name(const std::string& file) {
    static const std::string kEnding = ".xml";
    if (file.size() <= kEnding.size()) return false;
    const std::size_t start = file.size() - kEnding.size();
    for (std::size_t i = 0; i < kEnding.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(file[start + i])) != kEnding[i]) return false;
    }
    return true;
}

bool pack_xml_text(const std::string& text) {
    // NUL bytes are passed over, for a file saved as UTF-16.
    static const char kElement[] = "<wiidisc";
    std::size_t matched = 0;
    for (char c : text) {
        if (c == '\0') continue;
        if (c == kElement[matched]) ++matched;
        else matched = c == kElement[0] ? 1 : 0;
        if (kElement[matched] == '\0') return true;
    }
    return false;
}

std::string picked_cheats_report(const std::string& choices, const std::string& cheat_text) {
    std::vector<std::string> picked;
    bool on = false;
    {
        LineReader lines(choices);
        std::string line;
        while (lines.next(line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line == "*riftwii*\tcheats\ton") on = true;
            const std::string prefix = "*riftwii*\tcheat\t";
            if (line.compare(0, prefix.size(), prefix) == 0) picked.push_back(line.substr(prefix.size()));
        }
    }
    if (picked.empty()) return on ? "Cheats on, none picked.\n" : "Cheats off, none picked.\n";
    std::string out = on ? "Cheats on, " : "Cheats off (these picked for when they are on), ";
    out += std::to_string(picked.size()) + " picked.\n";

    // The file's blocks: a cheat is its name line and the lines under it,
    // up to a blank line.
    std::vector<std::vector<std::string>> blocks(1);
    {
        LineReader lines(cheat_text);
        std::string line;
        while (lines.next(line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (trim(line).empty()) {
                if (!blocks.back().empty()) blocks.emplace_back();
                continue;
            }
            blocks.back().push_back(line);
        }
    }
    CheatFile parsed;
    std::string error;
    const bool read = parse_cheat_text(cheat_text, parsed, error);
    for (const std::string& name : picked) {
        out += "\n";
        const std::vector<std::string>* block = nullptr;
        for (const auto& b : blocks)
            if (!b.empty() && trim(b.front()) == trim(name)) block = &b;
        if (block == nullptr) {
            out += name + "\n  (the cheat file has no cheat of this name: it is not sent to the game)\n";
            continue;
        }
        for (const std::string& line : *block) out += line + "\n";
        const Cheat* cheat = nullptr;
        if (read)
            for (const Cheat& c : parsed.cheats)
                if (trim(c.name) == trim(name)) cheat = &c;
        if (cheat == nullptr) {
            out += "  (RiftWii read no code lines in it)\n";
        } else if (cheat->needs_values) {
            out += "  (RiftWii read " + std::to_string(cheat->words.size() / 2) +
                   " code line(s); placeholders are left to fill in, so it is not sent to the game)\n";
        } else {
            out += "  (RiftWii read " + std::to_string(cheat->words.size() / 2) + " code line(s))\n";
        }
    }
    return out;
}

bool paste_link(int status, const std::string& answer, std::string& link, bool& partial, std::string& error,
                const std::string& site) {
    partial = status == 206;
    const std::string text = trim(answer);
    // dpaste.com answers 201, paste.c-net.org 200; both with the link alone.
    // The link must be a page on the site that was sent the report
    // (https://<site>/<name>, the name letters, digits, - or _): the answer
    // goes on screen and into the QR code a phone opens, and a TLS
    // connection only proves who answered, not where its link leads.
    const bool stored = status == 200 || status == 201 || status == 206;
    const std::string origin = "https://" + site + "/";
    if (stored && text.size() > origin.size() && text.size() <= origin.size() + 64 &&
        text.compare(0, origin.size(), origin) == 0 &&
        std::all_of(text.begin() + static_cast<std::ptrdiff_t>(origin.size()), text.end(), [](char c) {
            return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' || c == '_';
        })) {
        link = text;
        return true;
    }
    if (status == 429) {
        error = site + " is busy (too many uploads); try again in a few minutes";
    } else {
        error = site + " answered " + std::to_string(status);
        if (text.empty()) return false;
        // An HTML error page: only its title (paste.rs's 400 page, #677),
        // never the markup itself, even after a byte order mark.
        std::size_t first = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
        while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
        if (text.size() > first && text[first] == '<') {
            std::string lower = text.substr(0, 4096);
            for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const std::size_t open = lower.find("<title>");
            const std::size_t close = open == std::string::npos ? open : lower.find("</title>", open);
            if (close != std::string::npos) {
                std::string title = trim(text.substr(open + 7, close - open - 7));
                // A title of the status alone ("400 Bad Request") adds only its words.
                const std::string code = std::to_string(status);
                if (title.compare(0, code.size(), code) == 0) title = trim(title.substr(code.size()));
                title = printable(title);
                if (!title.empty() && title.size() <= 80) error += " (" + title + ")";
            }
            return false;
        }
        // A JSON answer gives only its reason, never the whole object: dpaste.com
        // refused a tester's report with a 413 whose body was a Python dump of
        // its request ({"errors": "{'request': <WSGIRequest ...>, 'error': ...}"}).
        if (text.size() > first && text[first] == '{') {
            const std::string reason = json_reason(text);
            if (!reason.empty()) error += ": " + reason;
            return false;
        }
        error += ": " + printable(text.substr(0, 120));
    }
    return false;
}

bool mclogs_link(int status, const std::string& answer, std::string& link, std::string& error) {
    const std::string text = trim(answer);
    // {"success":true,"id":"Bg55HEY",...,"url":"https://mclo.gs/Bg55HEY",...}.
    // The link is built from the id, checked to be letters and digits, rather
    // than taken from the answer, so nothing else can end up on screen or in
    // the QR code.
    const std::size_t success = json_value_at(text, "\"success\"");
    const bool succeeded = success != std::string::npos && text.compare(success, 4, "true") == 0 &&
                           (success + 4 == text.size() || std::isalnum(static_cast<unsigned char>(text[success + 4])) == 0);
    if (status == 200 && succeeded) {
        bool escaped = false;
        const std::string id = json_string_after(text, "\"id\"", &escaped);
        // An id written with escapes (\u0048) or holding a character that
        // isn't plain ASCII is refused rather than turned into another
        // paste's link.
        const bool plain = !escaped && !id.empty() && id.size() <= 32 &&
                           std::all_of(id.begin(), id.end(), [](char c) {
                               return std::isalnum(static_cast<unsigned char>(c)) != 0;
                           });
        if (plain) {
            link = "https://mclo.gs/" + id;
            return true;
        }
    }
    error = status == 429 ? "mclo.gs is busy (too many uploads); try again in a few minutes"
                          : "mclo.gs answered " + std::to_string(status);
    const std::string reason = json_reason(text);
    if (status != 429 && !reason.empty()) error += ": " + reason;
    return false;
}

}  // namespace riftwii

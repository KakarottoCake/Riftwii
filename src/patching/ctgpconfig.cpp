// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/ctgpconfig.hpp"

#include <vector>

#include "riftwii/textlines.hpp"

namespace riftwii {
namespace {

constexpr std::string_view kIniSpace = " \t\r\n";

// INI section and key names do not depend on case.
bool same_name(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) return false;
    }
    return true;
}

}  // namespace

bool ini_add_default(std::string& text, const std::string& section, const std::string& key,
                     const std::string& value) {
    const std::string newline = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    // Lines as [begin, end) offsets, the end before the line break.
    std::vector<std::pair<std::size_t, std::size_t>> lines;
    for (std::size_t at = 0; at < text.size();) {
        std::size_t end = text.find('\n', at);
        const std::size_t next = end == std::string::npos ? text.size() : end + 1;
        if (end == std::string::npos) end = text.size();
        lines.emplace_back(at, end);
        at = next;
    }
    bool inside = false;
    std::size_t last_in_section = std::string::npos;  // offset after the section's last non-empty line
    for (const auto& line : lines) {
        const std::string t = trim_text(text.substr(line.first, line.second - line.first), kIniSpace);
        if (!t.empty() && t[0] == '[') {
            const auto close = t.find(']');
            inside = close != std::string::npos && same_name(trim_text(t.substr(1, close - 1), kIniSpace), section);
            if (inside) last_in_section = line.second;
            continue;
        }
        if (!inside || t.empty() || t[0] == '#' || t[0] == ';') {
            if (inside && !t.empty()) last_in_section = line.second;
            continue;
        }
        last_in_section = line.second;
        const auto eq = t.find('=');
        if (same_name(trim_text(t.substr(0, eq), kIniSpace), key)) return false;
    }
    const std::string entry = key + " = " + value;
    if (last_in_section != std::string::npos) {
        // After the section's last line, keeping its own line break.
        std::size_t at = last_in_section;
        if (at > 0 && text[at - 1] == '\r') --at;
        text.insert(at, newline + entry);
        return true;
    }
    if (!text.empty() && text.back() != '\n') text += newline;
    if (!text.empty()) text += newline;
    text += "[" + section + "]" + newline + entry + newline;
    return true;
}

bool ctgp_config_defaults(std::string& text) {
    return ini_add_default(text, "exploit", "disable_ios_exploit", "yes");
}

bool ini_set(std::string& text, const std::string& section, const std::string& key, const std::string& value,
             std::string* old_value) {
    if (old_value) old_value->clear();
    bool inside = false;
    for (std::size_t at = 0; at < text.size();) {
        std::size_t end = text.find('\n', at);
        const std::size_t next = end == std::string::npos ? text.size() : end + 1;
        if (end == std::string::npos) end = text.size();
        if (end > at && text[end - 1] == '\r') --end;
        const std::string line = text.substr(at, end - at);
        const std::string t = trim_text(line, kIniSpace);
        if (!t.empty() && t[0] == '[') {
            const auto close = t.find(']');
            inside = close != std::string::npos && same_name(trim_text(t.substr(1, close - 1), kIniSpace), section);
        } else if (inside && !t.empty() && t[0] != '#' && t[0] != ';') {
            const auto eq = line.find('=');
            if (same_name(trim_text(line.substr(0, eq), kIniSpace), key)) {
                const std::string old =
                    eq == std::string::npos ? std::string() : trim_text(line.substr(eq + 1), kIniSpace);
                if (old_value) *old_value = old;
                if (old == value) return false;
                // The key's own indentation stays; the rest of the line
                // becomes " = value".
                const std::size_t key_end = at + line.find_first_not_of(" \t") + key.size();
                text.replace(key_end, end - key_end, " = " + value);
                return true;
            }
        }
        at = next;
    }
    return ini_add_default(text, section, key, value);
}

}  // namespace riftwii

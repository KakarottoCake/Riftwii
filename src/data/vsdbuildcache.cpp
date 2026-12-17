// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/vsdbuildcache.hpp"

#include "riftwii/checkedalloc.hpp"
#include "riftwii/vsdparts.hpp"

#include <cctype>
#include <cstdint>
#include <cstring>

namespace riftwii {
namespace {

constexpr const char* kFirstLine = "vsdbuilds 1";
constexpr const char* kLastLineStart = "end ";
constexpr const char* kFolder = "sd:/riftwii/";
constexpr std::size_t kMaxImageName = 64;  // as the menu lists them (wii/hooks/vsdimage.cpp)
// A top folder's long name (255 characters, up to three bytes each in
// UTF-8), "codes" and the code file's own name.
constexpr std::size_t kMaxGctPath = 1024;
// "<20 digits>:<20 digits>" for each part, and the commas between them.
constexpr std::size_t kMaxStamp = kMaxVsdParts * 42;
constexpr std::size_t kMaxLine =
    std::char_traits<char>::length(kFolder) + kMaxImageName + 1 + kMaxStamp + kVsdBuildCacheMaxBuilds * (1 + kMaxGctPath);

bool has_control_character(const std::string& text) {
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7F) return true;
    }
    return false;
}

bool ends_with_no_case(const std::string& text, const char* end) {
    const std::size_t length = std::strlen(end);
    if (text.size() < length) return false;
    for (std::size_t i = 0; i < length; ++i) {
        const unsigned char a = static_cast<unsigned char>(text[text.size() - length + i]);
        if (std::tolower(a) != std::tolower(static_cast<unsigned char>(end[i]))) return false;
    }
    return true;
}

bool same_no_case(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

// "sd:/riftwii/pm.raw": an image in the SD card's riftwii folder, as
// ListVsdImages names one.
bool valid_location(const std::string& location) {
    const std::size_t folder = std::strlen(kFolder);
    if (location.compare(0, folder, kFolder) != 0) return false;
    const std::string name = location.substr(folder);
    return name.size() > 4 && name.size() <= kMaxImageName && name[0] != '.' &&
           name.find_first_of("/\\:") == std::string::npos && !has_control_character(name) &&
           ends_with_no_case(name, ".raw");
}

// The decimal number `text` is (no leading zeros, as the file never writes
// them, and no more than 64 bits).
bool valid_number(const std::string& text) {
    if (text.empty() || text.size() > 20 || (text.size() > 1 && text[0] == '0')) return false;
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    return true;
}

// "<size>:<time>" pairs joined by ",", one for each of the image's files.
bool valid_stamp(const std::string& stamp) {
    if (stamp.empty() || stamp.size() > kMaxStamp) return false;
    std::size_t files = 0;
    std::size_t start = 0;
    for (;;) {
        const std::size_t comma = stamp.find(',', start);
        const std::string file = stamp.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        const std::size_t colon = file.find(':');
        if (colon == std::string::npos || !valid_number(file.substr(0, colon)) || !valid_number(file.substr(colon + 1)))
            return false;
        if (++files > kMaxVsdParts) return false;
        if (comma == std::string::npos) return true;
        start = comma + 1;
    }
}

// "Project+/codes/RSBE01.gct": a path on the image's card, no folder named
// "." or "..", ending in a code file named after a game (six letters or
// digits, then .gct), as codebuilds.cpp finds them.
bool valid_gct(const std::string& path) {
    if (path.empty() || path.size() > kMaxGctPath || has_control_character(path)) return false;
    if (path.find_first_of("\\:") != std::string::npos) return false;
    std::size_t start = 0;
    for (;;) {
        const std::size_t slash = path.find('/', start);
        const std::size_t end = slash == std::string::npos ? path.size() : slash;
        const std::string part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == std::string::npos) {
            if (part.size() != 10 || !ends_with_no_case(part, ".gct")) return false;
            for (std::size_t i = 0; i < 6; ++i) {
                if (!std::isalnum(static_cast<unsigned char>(part[i]))) return false;
            }
            return true;
        }
        start = slash + 1;
    }
}

bool valid_entry(const VsdBuildCacheEntry& entry) {
    if (!valid_location(entry.location) || !valid_stamp(entry.stamp)) return false;
    if (entry.gcts.size() > kVsdBuildCacheMaxBuilds) return false;
    for (const std::string& gct : entry.gcts) {
        if (!valid_gct(gct)) return false;
    }
    return true;
}

bool parse_entry_line(const std::string& line, VsdBuildCacheEntry& entry) {
    entry = VsdBuildCacheEntry{};
    std::size_t field = 0;
    std::size_t start = 0;
    for (;;) {
        const std::size_t tab = line.find('\t', start);
        std::string value = line.substr(start, tab == std::string::npos ? std::string::npos : tab - start);
        if (field == 0) {
            entry.location = std::move(value);
        } else if (field == 1) {
            entry.stamp = std::move(value);
        } else {
            if (entry.gcts.size() == kVsdBuildCacheMaxBuilds) return false;
            if (!try_push_back(entry.gcts, std::move(value))) return false;
        }
        ++field;
        if (tab == std::string::npos) break;
        start = tab + 1;
    }
    return field >= 2 && valid_entry(entry);
}

}  // namespace

std::string vsd_build_cache_file_stamp(unsigned long long size, unsigned long long modified) {
    return std::to_string(size) + ":" + std::to_string(modified);
}

const VsdBuildCacheEntry* find_vsd_build_cache(const std::vector<VsdBuildCacheEntry>& entries,
                                               const std::string& location, const std::string& stamp) {
    for (const VsdBuildCacheEntry& entry : entries) {
        if (same_no_case(entry.location, location) && entry.stamp == stamp) return &entry;
    }
    return nullptr;
}

std::string serialize_vsd_build_cache(const std::vector<VsdBuildCacheEntry>& entries) {
    std::size_t kept = 0;
    std::size_t bytes = std::strlen(kFirstLine) + 1 + std::strlen(kLastLineStart) + 3;
    for (const VsdBuildCacheEntry& entry : entries) {
        if (kept == kVsdBuildCacheMaxImages) break;
        if (!valid_entry(entry)) continue;
        std::size_t line = entry.location.size() + 1 + entry.stamp.size() + 1;
        for (const std::string& gct : entry.gcts) line += 1 + gct.size();
        if (bytes + line > kVsdBuildCacheMaxBytes) break;
        bytes += line;
        ++kept;
    }
    std::string text;
    if (!try_reserve(text, bytes)) return std::string();
    text += kFirstLine;
    text += '\n';
    std::size_t written = 0;
    for (const VsdBuildCacheEntry& entry : entries) {
        if (written == kept) break;
        if (!valid_entry(entry)) continue;
        ++written;
        text += entry.location;
        text += '\t';
        text += entry.stamp;
        for (const std::string& gct : entry.gcts) {
            text += '\t';
            text += gct;
        }
        text += '\n';
    }
    text += kLastLineStart + std::to_string(written) + "\n";
    return text;
}

bool parse_vsd_build_cache(const std::string& text, std::vector<VsdBuildCacheEntry>& out) {
    out.clear();
    if (text.size() > kVsdBuildCacheMaxBytes) return false;
    std::vector<VsdBuildCacheEntry> entries;
    std::size_t start = 0;
    bool first = true;
    bool ended = false;
    while (start < text.size()) {
        const std::size_t newline = text.find('\n', start);
        if (newline == std::string::npos) return false;  // cut short mid-line
        if (newline - start > kMaxLine) return false;    // longer than any valid line
        const std::string line = text.substr(start, newline - start);
        start = newline + 1;
        if (ended) return false;  // nothing follows the last line
        if (first) {
            if (line != kFirstLine) return false;
            first = false;
            continue;
        }
        if (line.compare(0, std::strlen(kLastLineStart), kLastLineStart) == 0) {
            const std::string count = line.substr(std::strlen(kLastLineStart));
            if (!valid_number(count) || count != std::to_string(entries.size())) return false;
            ended = true;
            continue;
        }
        if (entries.size() == kVsdBuildCacheMaxImages) return false;
        VsdBuildCacheEntry entry;
        if (!parse_entry_line(line, entry)) return false;
        if (!try_push_back(entries, std::move(entry))) return false;
    }
    if (!ended) return false;
    out = std::move(entries);
    return true;
}

}  // namespace riftwii

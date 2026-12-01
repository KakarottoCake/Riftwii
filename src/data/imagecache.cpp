// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/imagecache.hpp"

#include "riftwii/checkedalloc.hpp"

namespace riftwii {
namespace {

constexpr const char* kFirstLine = "imagecache 1";
constexpr const char* kLastLineStart = "end ";
constexpr std::size_t kFieldsInLine = 7;
constexpr std::size_t kMaxPath = 1024;

bool has_control_character(const std::string& text) {
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7F) return true;
    }
    return false;
}

bool valid_id(const std::string& id) {
    if (id.empty() || id.size() > 6) return false;
    for (const char c : id) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte <= 0x20 || byte >= 0x7F || c == '/' || c == '\\') return false;
    }
    return true;
}

bool valid_entry(const CachedImage& entry) {
    return valid_id(entry.id) && !entry.path.empty() && entry.path.size() <= kMaxPath &&
           !has_control_character(entry.path) && entry.title.size() <= 64 && !has_control_character(entry.title);
}

// The decimal number `text` is, when it is one of at most `max` (no
// leading zeros, as the file never writes them).
bool parse_number(const std::string& text, std::uint64_t max, std::uint64_t& out) {
    if (text.empty() || text.size() > 20) return false;
    if (text.size() > 1 && text[0] == '0') return false;
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (value > (max - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

bool parse_entry_line(const std::string& line, CachedImage& entry) {
    std::string fields[kFieldsInLine];
    std::size_t field = 0;
    std::size_t start = 0;
    for (;;) {
        if (field == kFieldsInLine) return false;  // more fields than an entry has
        const std::size_t tab = line.find('\t', start);
        fields[field++] = line.substr(start, tab == std::string::npos ? std::string::npos : tab - start);
        if (tab == std::string::npos) break;
        start = tab + 1;
    }
    if (field != kFieldsInLine) return false;

    entry = CachedImage{};
    std::uint64_t revision = 0;
    std::uint64_t disc_number = 0;
    if (!parse_number(fields[0], UINT64_MAX, entry.size)) return false;
    entry.id = fields[1];
    if (!parse_number(fields[2], 255, revision)) return false;
    if (!parse_number(fields[3], 255, disc_number)) return false;
    entry.revision = static_cast<std::uint8_t>(revision);
    entry.disc_number = static_cast<std::uint8_t>(disc_number);
    if (fields[4] == "g") entry.gamecube = true;
    else if (fields[4] != "-") return false;
    entry.title = fields[5];
    entry.path = fields[6];
    return valid_entry(entry);
}

}  // namespace

std::string serialize_image_cache(const std::vector<CachedImage>& entries) {
    std::vector<const CachedImage*> kept;
    for (const CachedImage& entry : entries) {
        if (valid_entry(entry)) kept.push_back(&entry);
    }
    // The newest entries are at the end: they are the ones kept.
    const std::size_t skip = kept.size() > kImageCacheMaxEntries ? kept.size() - kImageCacheMaxEntries : 0;
    std::string text = std::string(kFirstLine) + "\n";
    for (std::size_t i = skip; i < kept.size(); ++i) {
        const CachedImage& entry = *kept[i];
        text += std::to_string(entry.size) + "\t" + entry.id + "\t" + std::to_string(entry.revision) + "\t" +
                std::to_string(entry.disc_number) + "\t" + (entry.gamecube ? "g" : "-") + "\t" + entry.title + "\t" +
                entry.path + "\n";
    }
    text += kLastLineStart + std::to_string(kept.size() - skip) + "\n";
    return text;
}

bool parse_image_cache(const std::string& text, std::vector<CachedImage>& out) {
    out.clear();
    if (text.size() > kImageCacheMaxBytes) return false;
    std::vector<CachedImage> entries;
    std::size_t start = 0;
    bool first = true;
    bool ended = false;
    while (start < text.size()) {
        const std::size_t newline = text.find('\n', start);
        if (newline == std::string::npos) return false;  // cut short mid-line
        const std::string line = text.substr(start, newline - start);
        start = newline + 1;
        if (ended) return false;  // nothing follows the last line
        if (first) {
            if (line != kFirstLine) return false;
            first = false;
            continue;
        }
        if (line.compare(0, 4, kLastLineStart) == 0) {
            std::uint64_t count = 0;
            if (!parse_number(line.substr(4), kImageCacheMaxEntries, count) || count != entries.size()) return false;
            ended = true;
            continue;
        }
        if (entries.size() == kImageCacheMaxEntries) return false;
        CachedImage entry;
        if (!parse_entry_line(line, entry)) return false;
        if (!try_push_back(entries, std::move(entry))) return false;
    }
    if (!ended) return false;
    out = std::move(entries);
    return true;
}

}  // namespace riftwii

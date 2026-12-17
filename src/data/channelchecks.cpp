// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/channelchecks.hpp"

#include "riftwii/checkedalloc.hpp"

#include <cstdio>
#include <cstring>
#include <string_view>

namespace riftwii {
namespace {

constexpr const char* kFirstLine = "channelchecks 1";
constexpr const char* kLastLineStart = "end ";
constexpr std::size_t kMaxReason = kChannelCheckMaxReason;
// Title ID, stamp, rule and reason, with the tabs between them.
constexpr std::size_t kMaxLine = 16 + 1 + 40 + 1 + 1 + 1 + kMaxReason;
constexpr char kHex[] = "0123456789abcdef";

void put_be(Sha1& hash, std::uint64_t value, int bytes) {
    std::uint8_t out[8];
    for (int i = 0; i < bytes; ++i) out[i] = static_cast<std::uint8_t>(value >> (8 * (bytes - 1 - i)));
    hash.update(out, static_cast<std::size_t>(bytes));
}

// Into text whose room is already reserved, so nothing is allocated.
void append_hex(std::string& text, std::uint64_t value, int digits) {
    for (int i = digits - 1; i >= 0; --i) text += kHex[(value >> (4 * i)) & 0xF];
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;  // the file is written in lower case only
}

bool parse_hex(std::string_view text, std::uint8_t* out, std::size_t bytes) {
    if (text.size() != bytes * 2) return false;
    for (std::size_t i = 0; i < bytes; ++i) {
        const int high = hex_digit(text[2 * i]);
        const int low = hex_digit(text[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        out[i] = static_cast<std::uint8_t>(high << 4 | low);
    }
    return true;
}

bool valid_reason(std::string_view reason) {
    if (reason.size() > kMaxReason) return false;
    for (const char c : reason) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7F) return false;
    }
    return true;
}

bool valid_entry(const ChannelCheckEntry& entry) {
    const ChannelVerdict& v = entry.verdict;
    if (v.rule < 0 || v.rule > 4 || v.left_out != (v.rule != 0) || v.unread_content_id != 0) return false;
    if (v.left_out == v.reason.empty()) return false;
    return valid_reason(v.reason);
}

std::size_t line_bytes(const ChannelCheckEntry& entry) {
    return 16 + 1 + 40 + 1 + 1 + (entry.verdict.left_out ? 1 + entry.verdict.reason.size() : 0) + 1;
}

// The text is read through slices of it; only the reason is copied, after
// its room is checked.
bool parse_entry_line(std::string_view line, ChannelCheckEntry& entry) {
    entry = ChannelCheckEntry{};
    // <16 hex>\t<40 hex>\t<rule>[\t<reason>]
    if (line.size() < 16 + 1 + 40 + 1 + 1 || line[16] != '\t' || line[57] != '\t') return false;
    std::uint8_t id[8];
    if (!parse_hex(line.substr(0, 16), id, sizeof id)) return false;
    for (const std::uint8_t byte : id) entry.title_id = entry.title_id << 8 | byte;
    if (!parse_hex(line.substr(17, 40), entry.stamp.data(), entry.stamp.size())) return false;
    const char rule = line[58];
    if (rule < '0' || rule > '4') return false;
    entry.verdict.rule = rule - '0';
    entry.verdict.left_out = entry.verdict.rule != 0;
    if (line.size() > 59) {
        if (line[59] != '\t') return false;
        const std::string_view reason = line.substr(60);
        if (reason.find('\t') != std::string_view::npos || !valid_reason(reason)) return false;
        if (!try_reserve(entry.verdict.reason, reason.size())) return false;
        entry.verdict.reason.assign(reason.data(), reason.size());
    }
    return valid_entry(entry);
}

bool valid_count(std::string_view text, std::size_t count) {
    // At most kChannelChecksMaxEntries (four digits), written without
    // leading zeros, so a longer number never adds up past std::size_t.
    if (text.empty() || text.size() > 5 || (text.size() > 1 && text[0] == '0')) return false;
    std::size_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        value = value * 10 + static_cast<std::size_t>(c - '0');
    }
    return value == count;
}

}  // namespace

Sha1Digest channel_check_stamp(const TmdContents& tmd) {
    Sha1 hash;
    put_be(hash, tmd.title_id, 8);
    put_be(hash, tmd.title_type, 4);
    put_be(hash, tmd.required_ios, 4);
    put_be(hash, tmd.maker.size(), 1);
    hash.update(reinterpret_cast<const std::uint8_t*>(tmd.maker.data()), tmd.maker.size());
    put_be(hash, tmd.boot_index, 2);
    put_be(hash, tmd.contents.size(), 4);
    for (const TmdContent& content : tmd.contents) {
        put_be(hash, content.id, 4);
        put_be(hash, content.index, 2);
        put_be(hash, content.type, 2);
        put_be(hash, content.size, 8);
        hash.update(content.sha1.data(), content.sha1.size());
    }
    return hash.finish();
}

const ChannelCheckEntry* find_channel_check(const std::vector<ChannelCheckEntry>& entries, std::uint64_t title_id,
                                            const Sha1Digest& stamp) {
    for (const ChannelCheckEntry& entry : entries) {
        if (entry.title_id == title_id && entry.stamp == stamp) return &entry;
    }
    return nullptr;
}

std::string serialize_channel_checks(const std::vector<ChannelCheckEntry>& entries) {
    std::size_t kept = 0;
    std::size_t bytes = std::strlen(kFirstLine) + 1 + std::strlen(kLastLineStart) + 5;
    for (const ChannelCheckEntry& entry : entries) {
        if (kept == kChannelChecksMaxEntries) break;
        if (!valid_entry(entry)) continue;
        if (bytes + line_bytes(entry) > kChannelChecksMaxBytes) break;
        bytes += line_bytes(entry);
        ++kept;
    }
    std::string text;
    if (!try_reserve(text, bytes)) return std::string();
    text += kFirstLine;
    text += '\n';
    std::size_t written = 0;
    for (const ChannelCheckEntry& entry : entries) {
        if (written == kept) break;
        if (!valid_entry(entry)) continue;
        ++written;
        append_hex(text, entry.title_id, 16);
        text += '\t';
        for (const std::uint8_t byte : entry.stamp) append_hex(text, byte, 2);
        text += '\t';
        text += static_cast<char>('0' + entry.verdict.rule);
        if (entry.verdict.left_out) {
            text += '\t';
            text += entry.verdict.reason;
        }
        text += '\n';
    }
    text += kLastLineStart;
    char count[24];
    std::snprintf(count, sizeof count, "%zu\n", written);
    text += count;
    return text;
}

bool parse_channel_checks(const std::string& text, std::vector<ChannelCheckEntry>& out) {
    out.clear();
    if (text.size() > kChannelChecksMaxBytes) return false;
    std::vector<ChannelCheckEntry> entries;
    std::size_t start = 0;
    bool first = true;
    bool ended = false;
    while (start < text.size()) {
        const std::size_t newline = text.find('\n', start);
        if (newline == std::string::npos) return false;  // cut short mid-line
        if (newline - start > kMaxLine) return false;    // longer than any valid line
        const std::string_view line = std::string_view(text).substr(start, newline - start);
        start = newline + 1;
        if (ended) return false;  // nothing follows the last line
        if (first) {
            if (line != kFirstLine) return false;
            first = false;
            continue;
        }
        if (line.substr(0, std::strlen(kLastLineStart)) == kLastLineStart) {
            if (!valid_count(line.substr(std::strlen(kLastLineStart)), entries.size())) return false;
            ended = true;
            continue;
        }
        if (entries.size() == kChannelChecksMaxEntries) return false;
        ChannelCheckEntry entry;
        if (!parse_entry_line(line, entry)) return false;
        if (!try_push_back(entries, std::move(entry))) return false;
    }
    if (!ended) return false;
    out = std::move(entries);
    return true;
}

}  // namespace riftwii

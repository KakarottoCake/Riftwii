// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2020 DarkMatterCore (content.bin layout, as wad2bin and YABDM read and write it)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/contentbin.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/wiicrypt.hpp"

#include <algorithm>
#include <cstdio>

namespace riftwii {
namespace {

constexpr std::uint64_t kAlign = 0x40;
// The "Bk" header's own size field, its type and version: 00000070 'B' 'k' 0001.
constexpr std::uint8_t kBkMagic[8] = {0x00, 0x00, 0x00, 0x70, 'B', 'k', 0x00, 0x01};
// Part F: an ECDSA signature (0x40) and two ECC certificates (0x180 each).
constexpr std::uint64_t kCertAreaBytes = 0x340;
// A TMD with a few hundred content records is under 16 KB.
constexpr std::uint64_t kMaxTmdBytes = 0x10000;
// keys.bin: the text header, then the OTP, whose console ID is at 0x24
// and PRNG key at 0x68.
constexpr std::size_t kKeysOtpOffset = 0x100;
constexpr std::size_t kOtpConsoleId = 0x24;
constexpr std::size_t kOtpPrngKey = 0x68;
constexpr std::size_t kOtpBytes = 0x80;

std::uint64_t aligned(std::uint64_t value) { return (value + kAlign - 1) & ~(kAlign - 1); }

bool matches_magic(const std::uint8_t* p) {
    for (std::size_t i = 0; i < sizeof kBkMagic; ++i)
        if (p[i] != kBkMagic[i]) return false;
    return true;
}

// The layout the "Bk" header at `at` in the file gives, checked against
// the file's size.
bool layout_from_bk(const std::uint8_t* bk, std::uint64_t at, std::uint64_t file_size, ContentBinLayout& out,
                    std::string& error) {
    ContentBinLayout layout;
    layout.bk_offset = at;
    layout.console_id = be32(bk + 0x08);
    layout.tmd_size = be32(bk + 0x14);
    layout.data_size = be32(bk + 0x18);
    for (std::size_t i = 0; i < layout.included.size(); ++i) layout.included[i] = bk[0x20 + i];
    layout.tmd_offset = at + kContentBinBkBytes;
    layout.data_offset = aligned(layout.tmd_offset + layout.tmd_size);
    if (layout.tmd_size < 0x1E4 || layout.tmd_size > kMaxTmdBytes) {
        error = "its TMD has a size no TMD has";
        return false;
    }
    if (layout.data_offset > file_size || layout.data_size > file_size - layout.data_offset ||
        file_size - layout.data_offset - layout.data_size < kCertAreaBytes) {
        error = "the file is shorter than its header says (cut off while copying?)";
        return false;
    }
    out = layout;
    error.clear();
    return true;
}

}  // namespace

std::string content_bin_path(const std::string& code) { return "/private/wii/title/" + code + "/content.bin"; }

bool find_content_bin_layout(const std::uint8_t* start, std::size_t size, std::uint64_t file_size,
                             ContentBinLayout& out, std::string& error) {
    std::uint64_t next_offset = 0;
    return search_content_bin_piece(start, size, 0, file_size, out, next_offset, error) == ContentBinPiece::kFound;
}

ContentBinPiece search_content_bin_piece(const std::uint8_t* piece, std::size_t size, std::uint64_t offset,
                                         std::uint64_t file_size, ContentBinLayout& out,
                                         std::uint64_t& next_offset, std::string& error) {
    if (piece == nullptr || file_size < kContentBinPartABytes + kContentBinBkBytes) {
        error = "it is too small to be a channel moved to the SD card";
        return ContentBinPiece::kNotOne;
    }
    // Headers start on the file's own 0x40-byte boundaries, past part A,
    // whatever offset the piece starts at.
    const std::uint64_t piece_end = offset + size;
    std::uint64_t at = std::max(kContentBinPartABytes, aligned(offset));
    for (; at + kContentBinBkBytes <= piece_end; at += kAlign) {
        const std::uint8_t* bk = piece + (at - offset);
        if (!matches_magic(bk)) continue;
        // The header's magic alone could turn up inside the encrypted icon;
        // its backup size, which runs to the file's end, makes it sure.
        const std::uint64_t backup_size = be32(bk + 0x1C);
        if (backup_size != file_size - at) continue;
        return layout_from_bk(bk, at, file_size, out, error) ? ContentBinPiece::kFound : ContentBinPiece::kNotOne;
    }
    // `at` is now the first boundary whose header runs past the piece.
    next_offset = at;
    error = "its \"Bk\" header was not found (not a channel the Wii Menu moved to the SD card)";
    return ContentBinPiece::kKeepLooking;
}

bool content_bin_includes(const ContentBinLayout& layout, std::size_t position) {
    if (position / 8 >= layout.included.size()) return false;
    return (layout.included[position / 8] >> (position % 8)) & 1;
}

bool content_bin_places(const ContentBinLayout& layout, const TmdContents& tmd, std::vector<WadContentPlace>& out,
                        std::string& error) {
    std::vector<WadContentPlace> places;
    std::uint64_t at = layout.data_offset;
    const std::uint64_t end = layout.data_offset + layout.data_size;
    for (std::size_t position = 0; position < tmd.contents.size(); ++position) {
        if (!content_bin_includes(layout, position)) continue;
        const TmdContent& c = tmd.contents[position];
        WadContentPlace place;
        place.content = c;
        place.offset = at;
        place.stored = (c.size + 15) & ~std::uint64_t(15);
        // Compared without adding to `at`, so a size near 2^64 cannot wrap.
        if (c.size == 0 || place.stored < c.size || at > end || place.stored > end - at) {
            char text[80];
            std::snprintf(text, sizeof text, "content %08x runs past the file's content data",
                          static_cast<unsigned>(c.id));
            error = text;
            return false;
        }
        places.push_back(place);
        at = aligned(at + place.stored);
    }
    out.swap(places);
    error.clear();
    return true;
}

bool content_bin_matches_tmd(const TmdContents& moved, const TmdContents& installed, std::string& error) {
    if (moved.title_id != installed.title_id || moved.contents.size() != installed.contents.size()) {
        error = "its TMD is not the one the Wii has for this channel (an older or other copy of it)";
        return false;
    }
    for (std::size_t i = 0; i < moved.contents.size(); ++i) {
        const TmdContent& a = moved.contents[i];
        const TmdContent& b = installed.contents[i];
        if (a.id != b.id || a.index != b.index || a.type != b.type || a.size != b.size || a.sha1 != b.sha1) {
            char text[120];
            std::snprintf(text, sizeof text,
                          "its content %08x is not the one the Wii's TMD has (an older or other copy of the channel)",
                          static_cast<unsigned>(a.id));
            error = text;
            return false;
        }
    }
    error.clear();
    return true;
}

bool parse_staged_content_path(const std::string& path, std::uint64_t& title_id, std::uint32_t& content_id) {
    // Only the exact lowercase path RiftWii writes. Reading its three
    // fixed-width fields here avoids linking libc's full scanf engine.
    constexpr char pattern[] = "/title/00000000/00000000/content/00000000.app";
    if (path.size() != sizeof pattern - 1) return false;
    constexpr std::size_t field_offsets[] = {7, 16, 33};
    std::uint32_t fields[3] = {};
    std::size_t at = 0;
    for (std::size_t field = 0; field < 3; ++field) {
        while (at < field_offsets[field]) {
            if (path[at] != pattern[at]) return false;
            ++at;
        }
        for (std::size_t digit = 0; digit < 8; ++digit) {
            const char ch = path[at++];
            unsigned value = 0;
            if (ch >= '0' && ch <= '9') value = ch - '0';
            else if (ch >= 'a' && ch <= 'f') value = ch - 'a' + 10;
            else return false;
            fields[field] = (fields[field] << 4) | value;
        }
    }
    while (at < path.size()) {
        if (path[at] != pattern[at]) return false;
        ++at;
    }
    bool channel_type = false;
    for (const std::uint32_t type : kChannelTitleTypes) channel_type = channel_type || type == fields[0];
    if (!channel_type) return false;
    title_id = (std::uint64_t(fields[0]) << 32) | fields[1];
    content_id = fields[2];
    return true;
}

namespace {

void append_hex(std::string& out, std::uint64_t value, int digits) {
    static const char kDigits[] = "0123456789abcdef";
    for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) out += kDigits[(value >> shift) & 0xF];
}

// `digits` lowercase hex digits at `at`, as append_hex writes them.
bool read_hex(const std::string& text, std::size_t at, int digits, std::uint64_t& out) {
    if (at + static_cast<std::size_t>(digits) > text.size()) return false;
    std::uint64_t value = 0;
    for (int i = 0; i < digits; ++i) {
        const char ch = text[at + static_cast<std::size_t>(i)];
        unsigned digit = 0;
        if (ch >= '0' && ch <= '9') digit = ch - '0';
        else if (ch >= 'a' && ch <= 'f') digit = ch - 'a' + 10;
        else return false;
        value = (value << 4) | digit;
    }
    out = value;
    return true;
}

// The note's fields after the path, each after one space: console, key
// check, index, offset, stored size and CRC-32 in eight hex digits, then
// the hash's 40.
constexpr int kWordDigits = 8;
constexpr std::size_t kNoteWords = 6;
constexpr std::size_t kNoteTailBytes = kNoteWords * (1 + kWordDigits) + 1 + 2 * sizeof(Sha1Digest);
static_assert(45 + kNoteTailBytes == kStagedCardCheckBytes, "a note's line is its path and these fields");

}  // namespace

std::uint32_t content_key_check(const std::uint8_t key[16]) {
    const std::uint8_t zeros[16] = {};
    std::uint8_t block[16];
    Aes128(key).encrypt_block(zeros, block);
    return be32(block);
}

std::string format_staged_card_check(const StagedCardCheck& check) {
    std::uint64_t title_id = 0;
    std::uint32_t content_id = 0;
    if (!parse_staged_content_path(check.path, title_id, content_id)) return "";
    if (check.offset > 0xFFFFFFFFu || check.stored > 0xFFFFFFFFu) return "";
    std::string line = check.path;
    for (const std::uint64_t word : {std::uint64_t(check.console_id), std::uint64_t(check.key_check),
                                     std::uint64_t(check.index), check.offset, check.stored,
                                     std::uint64_t(check.crc32)}) {
        line += ' ';
        append_hex(line, word, kWordDigits);
    }
    line += ' ';
    for (const std::uint8_t byte : check.sha1) append_hex(line, byte, 2);
    return line;
}

bool parse_staged_card_check(const std::string& line, StagedCardCheck& out) {
    if (line.size() <= kNoteTailBytes) return false;
    const std::size_t path_bytes = line.size() - kNoteTailBytes;
    StagedCardCheck check;
    check.path = line.substr(0, path_bytes);
    std::uint64_t title_id = 0;
    std::uint32_t content_id = 0;
    if (!parse_staged_content_path(check.path, title_id, content_id)) return false;
    std::uint64_t words[kNoteWords] = {};
    std::size_t at = path_bytes;
    for (std::uint64_t& word : words) {
        if (line[at] != ' ' || !read_hex(line, at + 1, kWordDigits, word)) return false;
        at += 1 + kWordDigits;
    }
    if (line[at] != ' ') return false;
    ++at;
    for (std::uint8_t& byte : check.sha1) {
        std::uint64_t value = 0;
        if (!read_hex(line, at, 2, value)) return false;
        byte = static_cast<std::uint8_t>(value);
        at += 2;
    }
    if (words[2] > 0xFFFF) return false;
    check.console_id = static_cast<std::uint32_t>(words[0]);
    check.key_check = static_cast<std::uint32_t>(words[1]);
    check.index = static_cast<std::uint16_t>(words[2]);
    check.offset = words[3];
    check.stored = words[4];
    check.crc32 = static_cast<std::uint32_t>(words[5]);
    out = check;
    return true;
}

bool parse_bootmii_keys(const std::uint8_t* data, std::size_t size, BackupKey& out) {
    if (data == nullptr || size < kKeysOtpOffset + kOtpBytes) return false;
    const std::uint8_t* otp = data + kKeysOtpOffset;
    BackupKey key;
    key.console_id = be32(otp + kOtpConsoleId);
    for (std::size_t i = 0; i < sizeof key.prng; ++i) {
        key.prng[i] = otp[kOtpPrngKey + i];
    }
    // A zeroed OTP is a dump that went wrong, not a key; its console ID is 0
    // too. A zero PRNG key alone is real: Dolphin's default console has one.
    // A wrong key still fails at the content hash check.
    if (key.console_id == 0) return false;
    out = key;
    return true;
}

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

// Line and word splitting for RiftWii's text files, in place of
// std::istringstream with std::getline and operator>>. The streams bring
// libstdc++'s locale and iostream code into the Wii DOL (close to 500 KiB of
// it), and the DOL has to fit under the start-up stash. These readers keep
// the streams' rules exactly, so the parsers behave as they did.
namespace riftwii {

// File names and settings compare without regard to ASCII case, as FAT, NTFS
// and WFS do, also after a zero byte in a name a pack gives.
inline char ascii_lower(char letter) {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
}

inline std::string path_fold_case(std::string text) {
    for (char& letter : text) letter = ascii_lower(letter);
    return text;
}

inline bool same_no_case(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t index = 0; index < left.size(); ++index)
        if (ascii_lower(left[index]) != ascii_lower(right[index])) return false;
    return true;
}

inline bool ends_with_no_case(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && same_no_case(text.substr(text.size() - suffix.size()), suffix);
}

// A partial read must not turn a cut-off name into a different game.
inline std::string whole_lines(const std::string& head, bool cut) {
    if (!cut) return head;
    const std::size_t lastNewline = head.rfind('\n');
    return lastNewline == std::string::npos ? std::string() : head.substr(0, lastNewline + 1);
}

inline void append_hex(std::string& out, std::uint64_t value, int digits) {
    static const char kDigits[] = "0123456789abcdef";
    for (int shift = (digits - 1) * 4; shift >= 0; shift -= 4) out += kDigits[(value >> shift) & 0xF];
}

inline bool has_control_character(std::string_view text) {
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (byte < 0x20 || byte == 0x7F) return true;
    }
    return false;
}

template <std::size_t Count>
bool split_tab_fields(const std::string& line, std::string (&fields)[Count]) {
    std::size_t field = 0;
    std::size_t start = 0;
    for (;;) {
        const std::size_t tab = line.find('\t', start);
        if (field == Count) return false;
        fields[field++] = line.substr(start, tab == std::string::npos ? std::string::npos : tab - start);
        if (tab == std::string::npos) break;
        start = tab + 1;
    }
    return field == Count;
}

// Only decimal digits. The file format decides the length and whether leading zeros are allowed.
inline bool decimal_value(std::string_view text, std::uint64_t max, std::uint64_t& out) {
    if (text.empty()) return false;
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (digit > max || value > (max - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

// The decimal number `text` is, when it is one of at most `max` (no
// leading zeros, as the cache files never write them).
inline bool parse_cache_number(std::string_view text, std::uint64_t max, std::uint64_t& out,
                               std::size_t max_digits = 20) {
    if (text.size() > max_digits || (text.size() > 1 && text[0] == '0')) return false;
    return decimal_value(text, max, out);
}

// std::getline over a string: each call gives the text up to the next
// delimiter (the delimiter itself is dropped). The last piece is given
// even without a delimiter after it, and false comes only when nothing is
// left: "a\nb" is two lines, "a\n" is one, "" is none, "\n" is one empty
// line. A '\r' before the '\n' is kept, as getline keeps it.
class LineReader {
public:
    explicit LineReader(std::string_view text, char delimiter = '\n')
        : text_(text), delimiter_(delimiter) {}
    // The reader only looks at the text, so the text must outlive it.
    explicit LineReader(std::string&&, char = '\n') = delete;

    bool next(std::string& line) { return next(line, delimiter_); }
    // One piece up to `delimiter` instead of the reader's own (a field
    // and then the rest of a line, say).
    bool next(std::string& line, char delimiter);

private:
    std::string_view text_;
    std::size_t at_ = 0;
    char delimiter_;
};

// operator>> over a string: words separated by spaces, tabs and line
// breaks (the "C" locale's white space), leading white space skipped.
// As with a stream, the first failed read fails every later one, and a
// failed read leaves its target as it was, except that a word that is
// not a number sets a number to 0.
class WordReader {
public:
    explicit WordReader(std::string text) : text_(std::move(text)) {}

    // The next word. False at the end of the text.
    bool next(std::string& word);
    // A decimal integer, as `>> int` reads it: an optional sign and the
    // digits, ending at the first other character, which the next read
    // starts at ("10px" gives 10, then "px"). No digits: 0 and a failure;
    // too large: the nearest limit and a failure.
    bool next(int& value);
    // A decimal number, as `>> float` reads it: sign, digits, a point,
    // digits, an exponent. Anything strtof cannot take whole: 0 and a
    // failure; too large: the largest float and a failure.
    bool next(float& value);

    // What is left of the line after the words read so far, its white
    // space kept, as std::getline on the stream gives it. False (and
    // `rest` as it was) after a failed read or with nothing left; getline
    // would clear `rest` when nothing is left on a stream not yet at its
    // end, which no caller relies on (autorun's `set` reads one line after
    // its command, where the end has already been reached).
    bool rest(std::string& rest);

    // False once a read has failed.
    explicit operator bool() const { return !failed_; }

private:
    // Skips white space; false (and failed) when only white space is left.
    bool skip_space();

    std::string text_;
    std::size_t at_ = 0;
    bool failed_ = false;
};

inline std::string hex_bytes(const std::uint8_t* data, std::size_t size) {
    static const char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(size * 2);
    for (std::size_t i = 0; i < size; ++i) {
        out += kDigits[data[i] >> 4];
        out += kDigits[data[i] & 15];
    }
    return out;
}

inline int lower_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

inline int hex_digit(char digit) {
    if (digit >= 'A' && digit <= 'F') return digit - 'A' + 10;
    return lower_hex_digit(digit);
}

// White space in the C locale.
inline constexpr std::string_view kTextSpace = " \t\n\v\f\r";

// `text` without any of `chars` at either end. Each file format says which
// characters it trims (some keep line breaks, some only spaces and tabs), so
// they pass their own set; the default is all white space. Inline, so the
// GameCube plugin's files can use it without linking textlines.cpp.
inline std::string trim_text(std::string_view text, std::string_view chars = kTextSpace) {
    const std::size_t first = text.find_first_not_of(chars);
    if (first == std::string_view::npos) return std::string();
    const std::size_t last = text.find_last_not_of(chars);
    return std::string(text.substr(first, last - first + 1));
}

// The caller checks for surrogate halves and values above U+10FFFF.
inline void append_utf8(std::string& out, std::uint32_t code) {
    if (code < 0x80) {
        out += static_cast<char>(code);
    } else if (code < 0x800) {
        out += static_cast<char>(0xC0 | (code >> 6));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        out += static_cast<char>(0xE0 | (code >> 12));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (code >> 18));
        out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (code & 0x3F));
    }
}

// The length of `text` cut to at most `limit` bytes without splitting a
// UTF-8 character (a continuation byte is never the first one kept out).
inline std::size_t utf8_cut(std::string_view text, std::size_t limit) {
    if (text.size() <= limit) return text.size();
    std::size_t at = limit;
    while (at > 0 && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) --at;
    return at;
}

// Tabs and line breaks divide fields in the title indexes, so keep them as spaces.
inline std::string single_line_title(std::string text, std::size_t limit) {
    for (char& byte : text) {
        if (static_cast<unsigned char>(byte) < 32) byte = ' ';
    }
    text = trim_text(text, " ");
    text.resize(utf8_cut(text, limit));
    return text;
}

}  // namespace riftwii

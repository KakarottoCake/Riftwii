// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdarg>
#include <cstddef>
#include <string>
#include <string_view>

// Printable text for the log and for messages. Names and values from a pack,
// a server or another console are quoted in both, and libogc's text console
// acts on control bytes instead of drawing them. UTF-8 passes unchanged.
namespace riftwii {

inline bool is_control_byte(char c) {
    const auto byte = static_cast<unsigned char>(c);
    return byte < 0x20 || byte == 0x7F;
}

inline bool has_control_bytes(std::string_view text) {
    for (const char c : text) {
        if (is_control_byte(c)) return true;
    }
    return false;
}

// What stands in for a control byte inside one line: a space for a line
// break or a tab, '?' for any other. Every other byte stays as it is.
inline char one_line_byte(char c) {
    if (!is_control_byte(c)) return c;
    return c == '\n' || c == '\r' || c == '\t' ? ' ' : '?';
}

inline void make_one_line(std::string& text) {
    for (char& c : text) c = one_line_byte(c);
}

// Formats one log message into `out` (`room` bytes, at least 2, its NUL
// included) and returns its length. Only printable bytes, tabs and line
// breaks come out. A message is one line, whatever its arguments hold: a
// line break before the end becomes a space, unless the format itself has
// one there (a message written on several lines). A message too long for
// `out` is cut and still ends its line when the format does.
std::size_t format_log_text(char* out, std::size_t room, const char* format, va_list args);

// The same for text that is already put together. Returns its new length:
// several line breaks at the end become one. `several_lines` keeps every
// line break.
std::size_t clean_log_text(char* text, std::size_t length, bool several_lines);

}  // namespace riftwii

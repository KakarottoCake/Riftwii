// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/logtext.hpp"

#include <cstdio>
#include <cstring>

namespace riftwii {

std::size_t clean_log_text(char* text, std::size_t length, bool several_lines) {
    std::size_t end = length;
    bool ends_line = false;
    if (!several_lines) {
        while (end > 0 && (text[end - 1] == '\n' || text[end - 1] == '\r')) {
            ends_line = ends_line || text[end - 1] == '\n';
            --end;
        }
        // Carriage returns alone end no line: they are cleaned below.
        if (!ends_line) end = length;
    }
    for (std::size_t i = 0; i < end; ++i) {
        const char c = text[i];
        if (c == '\t' || !is_control_byte(c)) continue;
        if (c == '\n') {
            if (!several_lines) text[i] = ' ';
        } else {
            text[i] = '?';
        }
    }
    if (ends_line) text[end++] = '\n';
    return end;
}

std::size_t format_log_text(char* out, std::size_t room, const char* format, va_list args) {
    const int written = std::vsnprintf(out, room, format, args);
    if (written <= 0) {
        out[0] = '\0';
        return 0;
    }
    const char* const first_break = std::strchr(format, '\n');
    const bool several_lines = first_break != nullptr && first_break[1] != '\0';
    // vsnprintf counts what it would have written.
    std::size_t length = static_cast<std::size_t>(written);
    if (length >= room) {
        length = room - 1;
        if (first_break != nullptr && format[std::strlen(format) - 1] == '\n') out[length - 1] = '\n';
    }
    length = clean_log_text(out, length, several_lines);
    out[length] = '\0';
    return length;
}

}  // namespace riftwii

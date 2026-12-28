// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

inline void capture_log(std::string& text, const char* line) {
    text += line;
}

inline void capture_log(std::vector<std::string>& lines, const char* line) {
    lines.emplace_back(line);
}

// Each executable supplies one external logf for the Wii code linked into it.
#define DEFINE_TEST_LOGF(destination, capacity)                    \
    void logf(const char* format, ...) {                           \
        char line[capacity];                                      \
        va_list arguments;                                        \
        va_start(arguments, format);                              \
        std::vsnprintf(line, sizeof(line), format, arguments);     \
        va_end(arguments);                                        \
        capture_log(destination, line);                           \
    }

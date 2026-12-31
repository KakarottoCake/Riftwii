// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/timetext.hpp"

namespace riftwii {
namespace {

// Appends `value` with at least `digits` digits (zeros in front); false
// when it doesn't fit before the terminating zero.
bool append_number(char* out, std::size_t size, std::size_t& at, long long value, int digits) {
    // A field out of its range (a negative year) is written as 0, as no
    // clock RiftWii reads gives one.
    unsigned long long remaining = value < 0 ? 0u : static_cast<unsigned long long>(value);
    char reversed[24];
    int count = 0;
    do {
        reversed[count++] = static_cast<char>('0' + remaining % 10);
        remaining /= 10;
    } while (remaining != 0);
    while (count < digits) reversed[count++] = '0';
    if (static_cast<std::size_t>(count) >= size - at) return false;
    while (count > 0) out[at++] = reversed[--count];
    return true;
}

}  // namespace

std::size_t format_time(char* out, std::size_t size, const char* format, const std::tm& time) {
    if (out == nullptr || size == 0 || format == nullptr) return 0;
    std::size_t at = 0;
    for (const char* c = format; *c != '\0'; ++c) {
        if (*c != '%') {
            if (at + 1 >= size) return 0;
            out[at++] = *c;
            continue;
        }
        ++c;
        bool fits = true;
        switch (*c) {
            // Widened first: tm_year near INT_MAX would overflow an int.
            case 'Y': fits = append_number(out, size, at, static_cast<long long>(time.tm_year) + 1900, 4); break;
            case 'm': fits = append_number(out, size, at, time.tm_mon + 1, 2); break;
            case 'd': fits = append_number(out, size, at, time.tm_mday, 2); break;
            case 'H': fits = append_number(out, size, at, time.tm_hour, 2); break;
            case 'M': fits = append_number(out, size, at, time.tm_min, 2); break;
            case 'S': fits = append_number(out, size, at, time.tm_sec, 2); break;
            case '%':
                fits = at + 1 < size;
                if (fits) out[at++] = '%';
                break;
            default:
                // Another field (or a lone % at the end): not supported.
                return 0;
        }
        if (!fits) return 0;
    }
    out[at] = '\0';
    return at;
}

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <ctime>

namespace riftwii {

// Days from 1970-01-01 to `day` of `month` of `year`, in the Gregorian
// calendar (the year counted from March, so leap days come last).
inline long long days_since_1970(int year, int month, int day) {
    const int y = month <= 2 ? year - 1 : year;
    const int era = y / 400;
    const int year_of_era = y - era * 400;
    const int month_from_march = month > 2 ? month - 3 : month + 9;
    const int day_of_year = (153 * month_from_march + 2) / 5 + day - 1;
    const int day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return static_cast<long long>(era) * 146097 + day_of_era - 719468;
}

// A date and time as text, like strftime but for the number fields
// RiftWii prints: %Y (the year, four digits at least), %m, %d, %H, %M and
// %S (two digits each) and %% (a percent sign); any other character is
// copied. strftime itself is not used on the Wii: newlib's brings a second
// printf engine of 13 KiB with it, for formats RiftWii never asks for.
//
// Returns the text's length without its terminating zero, or 0 when it
// doesn't fit in `size` bytes with that zero, or the format asks for a
// field not listed above (as strftime returns 0 when the text doesn't fit).
std::size_t format_time(char* out, std::size_t size, const char* format, const std::tm& time);

}  // namespace riftwii

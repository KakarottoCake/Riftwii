// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/timetext.hpp"

#include <cstring>
#include <ctime>
#include <iostream>
#include <string>

namespace {

int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

std::tm make_time(int year, int month, int day, int hour, int minute, int second) {
    std::tm t{};
    t.tm_year = year - 1900;
    t.tm_mon = month - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min = minute;
    t.tm_sec = second;
    return t;
}

// Every format RiftWii prints a date with comes out as strftime's.
void test_matches_strftime() {
    const char* const formats[] = {"%Y-%m-%d", "%Y-%m-%d %H:%M:%S", "%Y%m%d-%H%M%S", "%Y-%m-%d %H:%M",
                                   "%H:%M:%S  ", "100%% at %H:%M"};
    const std::tm times[] = {make_time(2026, 12, 10, 9, 5, 3), make_time(2000, 1, 1, 0, 0, 0),
                             make_time(2099, 12, 31, 23, 59, 59), make_time(2038, 1, 19, 3, 14, 7)};
    for (const char* format : formats) {
        for (const std::tm& t : times) {
            char expected[64];
            char got[64];
            const std::size_t expected_size = std::strftime(expected, sizeof(expected), format, &t);
            const std::size_t got_size = riftwii::format_time(got, sizeof(got), format, t);
            CHECK(got_size == expected_size);
            CHECK(std::string(got) == std::string(expected));
        }
    }
}

// Too small a buffer gives 0, as strftime does; exactly enough fits.
void test_room() {
    const std::tm t = make_time(2026, 12, 10, 9, 5, 3);
    char out[11];
    CHECK(riftwii::format_time(out, sizeof(out), "%Y-%m-%d", t) == 10);
    CHECK(std::string(out) == "2026-12-10");
    CHECK(riftwii::format_time(out, 10, "%Y-%m-%d", t) == 0);
    CHECK(riftwii::format_time(out, 3, "%Y", t) == 0);
    CHECK(riftwii::format_time(out, 1, "", t) == 0);
    CHECK(out[0] == '\0');
    CHECK(riftwii::format_time(out, 0, "%Y", t) == 0);
    CHECK(riftwii::format_time(nullptr, 8, "%Y", t) == 0);
}

// A field it doesn't write is refused instead of printed wrongly.
void test_unsupported() {
    const std::tm t = make_time(2026, 12, 10, 9, 5, 3);
    char out[32];
    CHECK(riftwii::format_time(out, sizeof(out), "%A", t) == 0);
    CHECK(riftwii::format_time(out, sizeof(out), "%Y %b", t) == 0);
    CHECK(riftwii::format_time(out, sizeof(out), "100%", t) == 0);
    // A year past four digits keeps all of them.
    CHECK(riftwii::format_time(out, sizeof(out), "%Y", make_time(12345, 1, 1, 0, 0, 0)) == 5);
    CHECK(std::string(out) == "12345");
    // The largest tm_year doesn't overflow when 1900 is added.
    std::tm last{};
    last.tm_year = 2147483647;
    CHECK(riftwii::format_time(out, sizeof(out), "%Y", last) == 10);
    CHECK(std::string(out) == "2147485547");
}

}  // namespace

int main() {
    test_matches_strftime();
    test_room();
    test_unsupported();
    if (failures == 0) std::cout << "timetext: all passed\n";
    return failures ? 1 : 0;
}

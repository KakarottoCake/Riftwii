// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/ratingmark.hpp"

#include <cctype>
#include <cstring>

#include "riftwii/parental.hpp"

namespace riftwii {
namespace {

// Upper case, without the spaces GameTDB sometimes leaves around a value.
std::string Normalise(const std::string& text) {
    std::string out;
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isspace(c)) continue;
        out += static_cast<char>(std::toupper(c));
    }
    return out;
}

struct Mark {
    const char* system;  // as GameTDB writes it, upper case
    const char* value;
    const char* name;    // wii/assets/rating_<name>.png
    int age;             // -1 when no age is known
};

// Every value seen in GameTDB's Wii database, plus the boards' other
// current ratings. Korea's and Taiwan's boards are listed under both their
// old names (GameTDB's) and their new ones.
// ESRB Everyone is placed at 6, beside PEGI 7 and USK 6 in the boards' comparisons.
constexpr Mark kMarks[] = {
    {"ESRB", "EC", "esrb_ec", 3},
    {"ESRB", "E", "esrb_e", 6},
    {"ESRB", "E10+", "esrb_e10", 10},
    {"ESRB", "T", "esrb_t", 13},
    {"ESRB", "M", "esrb_m", 17},
    {"ESRB", "AO", "esrb_ao", 18},
    {"ESRB", "RP", "esrb_rp", -1},
    {"PEGI", "3", "pegi_3", 3},
    {"PEGI", "6", "pegi_6", 6},  // Portugal's own age, with PEGI's mark
    {"PEGI", "7", "pegi_7", 7},
    {"PEGI", "12", "pegi_12", 12},
    {"PEGI", "16", "pegi_16", 16},
    {"PEGI", "18", "pegi_18", 18},
    {"CERO", "A", "cero_a", 0},
    {"CERO", "B", "cero_b", 12},
    {"CERO", "C", "cero_c", 15},
    {"CERO", "D", "cero_d", 17},
    {"CERO", "Z", "cero_z", 18},
    {"GRB", "ALL", "grac_all", 0},
    {"GRB", "12", "grac_12", 12},
    {"GRB", "15", "grac_15", 15},
    {"GRB", "18", "grac_19", 18},  // the adults-only rating, now marked 19
    {"GRB", "19", "grac_19", 18},
    {"GRAC", "ALL", "grac_all", 0},
    {"GRAC", "12", "grac_12", 12},
    {"GRAC", "15", "grac_15", 15},
    {"GRAC", "18", "grac_19", 18},
    {"GRAC", "19", "grac_19", 18},
    {"CSRR", "ALL", "gsrr_g", 0},  // the general audience rating
    {"CSRR", "G", "gsrr_g", 0},
    {"CSRR", "P", "gsrr_p", 6},
    {"CSRR", "PG12", "gsrr_pg12", 12},
    {"CSRR", "PG15", "gsrr_pg15", 15},
    {"CSRR", "R", "gsrr_r", 18},
    {"GSRR", "ALL", "gsrr_g", 0},
    {"GSRR", "G", "gsrr_g", 0},
    {"GSRR", "P", "gsrr_p", 6},
    {"GSRR", "PG12", "gsrr_pg12", 12},
    {"GSRR", "PG15", "gsrr_pg15", 15},
    {"GSRR", "R", "gsrr_r", 18},
};

// A rating that is an age on its own (PEGI's, the USK's, Australia's
// numbers): 0 to 21, at most two digits.
int PlainAge(const std::string& value) {
    if (value.empty() || value.size() > 2) return -1;
    int age = 0;
    for (char c : value) {
        if (c < '0' || c > '9') return -1;
        age = age * 10 + (c - '0');
    }
    return age <= 21 ? age : -1;
}

const Mark* FindMark(const std::string& board, const std::string& rating) {
    for (const Mark& mark : kMarks) {
        if (board == mark.system && rating == mark.value) return &mark;
    }
    return nullptr;
}

}  // namespace

std::string rating_mark_name(const std::string& system, const std::string& value) {
    const Mark* mark = FindMark(Normalise(system), Normalise(value));
    return mark ? mark->name : "";
}

int rating_minimum_age(const std::string& system, const std::string& value) {
    const std::string rating = Normalise(value);
    const Mark* mark = FindMark(Normalise(system), rating);
    return mark ? mark->age : PlainAge(rating);
}

}  // namespace riftwii

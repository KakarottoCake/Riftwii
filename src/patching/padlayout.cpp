// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/padlayout.hpp"

#include <cctype>

namespace riftwii {
namespace {

struct Name {
    const char* name;
    std::uint32_t value;
};

// The GameCube buttons, by their bit in a PADStatus button word.
constexpr Name kGcButtons[] = {{"left", 0},  {"right", 1}, {"down", 2}, {"up", 3},     {"z", 4},
                               {"r", 5},     {"l", 6},     {"a", 8},    {"b", 9},      {"x", 10},
                               {"y", 11},    {"start", 12}};

// KPAD's Classic Controller buttons (runtime/rthome.h's RTHOME_CL_*).
constexpr Name kClassic[] = {{"a", 0x0010},    {"b", 0x0040},     {"x", 0x0008},    {"y", 0x0020},
                             {"l", 0x2000},    {"r", 0x0200},     {"zl", 0x0080},   {"zr", 0x0004},
                             {"plus", 0x0400}, {"minus", 0x1000}, {"home", 0x0800}, {"up", 0x0001},
                             {"down", 0x4000}, {"left", 0x0002},  {"right", 0x8000}};

// The Wii Remote's buttons held upright (runtime/rtshape.c's RTSHAPE_WR_*).
constexpr Name kRemote[] = {{"a", 0x0800},    {"b", 0x0400},     {"1", 0x0200},    {"2", 0x0100},
                            {"plus", 0x0010}, {"minus", 0x1000}, {"home", 0x8000}, {"up", 0x0008},
                            {"down", 0x0004}, {"left", 0x0001},  {"right", 0x0002}};

// The Nunchuk's (RTSHAPE_NC_*).
constexpr Name kNunchuk[] = {{"c", 0x4000}, {"z", 0x2000}};

template <std::size_t N>
bool look_up(const Name (&names)[N], const std::string& word, std::uint32_t& out) {
    for (const Name& n : names) {
        if (word == n.name) {
            out = n.value;
            return true;
        }
    }
    return false;
}

std::string trimmed_lower(const std::string& s) {
    std::size_t start = 0, end = s.size();
    while (start < end && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    std::string out;
    for (std::size_t i = start; i < end; ++i) out += static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
    return out;
}

// One Wii button (or `shake`, `none`) as `shape` has it.
bool wii_button(const std::string& word, GcShape shape, std::uint32_t& out) {
    if (word == "none") {
        out = 0;
        return true;
    }
    if (shape == GcShape::Classic) return look_up(kClassic, word, out);
    if (word == "shake") {
        out = kGcLayoutShake;
        return true;
    }
    if (shape == GcShape::Nunchuk && look_up(kNunchuk, word, out)) return true;
    return look_up(kRemote, word, out);
}

const char* section_name(GcShape shape) {
    switch (shape) {
    case GcShape::Classic: return "classic";
    case GcShape::Nunchuk: return "nunchuk";
    case GcShape::Sideways: return "sideways";
    case GcShape::Pointing: return "pointing";
    }
    return "";
}

// The form's two stick jobs: the control stick's as built, then the C-stick's.
void stick_jobs(GcShape shape, const char*& first, const char*& second) {
    switch (shape) {
    case GcShape::Classic: first = "left", second = "right"; return;
    case GcShape::Nunchuk: first = "nunchuk", second = "pointer"; return;
    case GcShape::Sideways: first = "dpad", second = "tilt"; return;
    case GcShape::Pointing: first = "pointer", second = "tilt"; return;
    }
    first = second = "";
}

// The version a file's first line that isn't blank or a comment gives, or
// -1 when that line isn't `riftwii-layout <number>`.
int file_version(const std::string& text) {
    std::size_t line_start = 0;
    while (line_start <= text.size()) {
        std::size_t line_end = text.find('\n', line_start);
        if (line_end == std::string::npos) line_end = text.size();
        std::string line = text.substr(line_start, line_end - line_start);
        line_start = line_end + 1;
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        line = trimmed_lower(line);
        if (line.empty()) continue;
        const std::string tag = "riftwii-layout";
        if (line.compare(0, tag.size(), tag) != 0) return -1;
        const std::string number = trimmed_lower(line.substr(tag.size()));
        if (number.empty() || number.size() > 4 || !std::isspace(static_cast<unsigned char>(line[tag.size()])))
            return -1;
        int v = 0;
        for (char c : number) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return -1;
            v = v * 10 + (c - '0');
        }
        return v;
    }
    return -1;
}

}  // namespace

GcLayout default_gc_layout(GcShape shape) {
    GcLayout layout;
    std::uint32_t* b = layout.buttons;
    switch (shape) {
    case GcShape::Classic:
        b[8] = 0x0010;   // a: a
        b[9] = 0x0040;   // b: b
        b[10] = 0x0008;  // x: x
        b[11] = 0x0020;  // y: y
        b[12] = 0x0400;  // start: plus
        b[4] = 0x0004;   // z: zr
        b[6] = 0x2000;   // l: l
        b[5] = 0x0200;   // r: r
        b[3] = 0x0001;   // up
        b[2] = 0x4000;   // down
        b[0] = 0x0002;   // left
        b[1] = 0x8000;   // right
        break;
    case GcShape::Nunchuk:
        b[8] = 0x0800;   // a: A
        b[9] = 0x0400;   // b: B
        b[10] = kGcLayoutShake;  // x: shake
        b[11] = 0x0100;  // y: 2
        b[4] = 0x1000;   // z: minus
        b[12] = 0x0010;  // start: plus
        b[6] = 0x2000;   // l: the Nunchuk's Z
        b[5] = 0x4000;   // r: the Nunchuk's C
        b[0] = 0x0001;   // the D-pad as itself
        b[1] = 0x0002;
        b[3] = 0x0008;
        b[2] = 0x0004;
        break;
    case GcShape::Sideways:
        b[8] = 0x0100;   // a: 2
        b[9] = 0x0200;   // b: 1
        b[10] = 0x0800;  // x: A
        b[11] = 0x0400;  // y: B
        b[4] = 0x1000;   // z: minus
        b[12] = 0x0010;  // start: plus
        b[5] = kGcLayoutShake;  // r: shake
        b[0] = 0x0008;   // the D-pad turned: left is the Wii Remote's up
        b[1] = 0x0004;   // right: down
        b[3] = 0x0002;   // up: right
        b[2] = 0x0001;   // down: left
        break;
    case GcShape::Pointing:
        b[8] = 0x0800;   // a: A
        b[9] = 0x0400;   // b: B
        b[10] = 0x0200;  // x: 1
        b[11] = 0x0100;  // y: 2
        b[4] = 0x1000;   // z: minus
        b[12] = 0x0010;  // start: plus
        b[5] = kGcLayoutShake;  // r: shake
        b[0] = 0x0001;   // the D-pad as itself (held upright)
        b[1] = 0x0002;
        b[3] = 0x0008;
        b[2] = 0x0004;
        break;
    }
    return layout;
}

GcLayout parse_gc_layout_over(const std::string& text, GcShape shape, const GcLayout& base,
                              std::vector<std::string>& notes) {
    GcLayout layout = base;
    const int version = file_version(text);
    if (version < 0) {
        notes.push_back("no `riftwii-layout <version>` first line: the whole file skipped");
        return layout;
    }
    if (version != kGcLayoutVersion) {
        notes.push_back("format version " + std::to_string(version) + ", this RiftWii reads " +
                        std::to_string(kGcLayoutVersion) + ": the whole file skipped");
        return layout;
    }
    const char* first_job = "";
    const char* second_job = "";
    stick_jobs(shape, first_job, second_job);
    std::string section;
    bool seen_version = false;
    std::size_t line_start = 0;
    unsigned number = 0;
    while (line_start <= text.size()) {
        std::size_t line_end = text.find('\n', line_start);
        if (line_end == std::string::npos) line_end = text.size();
        std::string line = text.substr(line_start, line_end - line_start);
        line_start = line_end + 1;
        ++number;
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        line = trimmed_lower(line);
        if (line.empty()) continue;
        if (!seen_version) {
            seen_version = true;  // the version line, checked above
            continue;
        }
        const std::string where = "line " + std::to_string(number) + ": ";
        if (line.front() == '[') {
            section = line.back() == ']' ? trimmed_lower(line.substr(1, line.size() - 2)) : "";
            if (section != "classic" && section != "nunchuk" && section != "sideways" && section != "pointing")
                notes.push_back(where + "not a form this file can set (classic, nunchuk, sideways or pointing)");
            if (section == section_name(shape)) layout.present = true;
            continue;
        }
        if (section.empty()) {
            notes.push_back(where + "a line outside a [form] section");
            continue;
        }
        if (section != section_name(shape)) continue;  // another form's: not this launch's
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos) {
            notes.push_back(where + "not `<GameCube button> = <Wii buttons>` or `<stick> = <job>`");
            continue;
        }
        const std::string left = trimmed_lower(line.substr(0, equals));
        const std::string rest = trimmed_lower(line.substr(equals + 1));
        if (left == "stick" || left == "cstick") {
            const int which = left == "stick" ? 0 : 1;
            if (rest == first_job) {
                layout.stick[which] = GcStickJob::ControlSticks;
            } else if (rest == second_job) {
                layout.stick[which] = GcStickJob::CSticks;
            } else {
                notes.push_back(where + "\"" + rest + "\" isn't a stick job of the " + section_name(shape) + " form (" +
                                first_job + " or " + second_job + ")");
            }
            continue;
        }
        std::uint32_t bit = 0;
        if (!look_up(kGcButtons, left, bit)) {
            notes.push_back(where + "not `<GameCube button> = <Wii buttons>` or `<stick> = <job>`");
            continue;
        }
        std::uint32_t pressed = 0;
        bool usable = true;
        std::size_t at = 0;
        while (usable && at <= rest.size()) {
            std::size_t comma = rest.find(',', at);
            if (comma == std::string::npos) comma = rest.size();
            const std::string word = trimmed_lower(rest.substr(at, comma - at));
            std::uint32_t value = 0;
            if (!wii_button(word, shape, value)) {
                notes.push_back(where + "\"" + word + "\" isn't a button of the " + section_name(shape) + " form");
                usable = false;
            }
            pressed |= value;
            at = comma + 1;
        }
        if (usable) layout.buttons[bit] = pressed;
    }
    return layout;
}

GcLayout parse_gc_layout(const std::string& text, GcShape shape, std::vector<std::string>& notes) {
    return parse_gc_layout_over(text, shape, default_gc_layout(shape), notes);
}

bool gc_layout_sticks_swapped(const GcLayout& layout, std::vector<std::string>& notes) {
    GcStickJob control = layout.stick[0], c = layout.stick[1];
    if (control == GcStickJob::Unnamed && c == GcStickJob::Unnamed) return false;
    // One named: the other stick takes the other job (each form has two).
    if (control == GcStickJob::Unnamed)
        control = c == GcStickJob::ControlSticks ? GcStickJob::CSticks : GcStickJob::ControlSticks;
    if (c == GcStickJob::Unnamed)
        c = control == GcStickJob::ControlSticks ? GcStickJob::CSticks : GcStickJob::ControlSticks;
    if (control == c) {
        notes.push_back("both sticks given the same job: the sticks keep their built-in jobs");
        return false;
    }
    return control == GcStickJob::CSticks;
}

}  // namespace riftwii

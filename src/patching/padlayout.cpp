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

// `shake` with its options (`burst 11 speed 8 strength 3.0`) into `layout`;
// false with `why` for options it can't use. `word` starts with "shake ".
bool shake_options(const std::string& word, GcLayout& layout, std::string& why) {
    std::vector<std::string> parts;
    std::size_t at = 5;
    while (at < word.size()) {
        while (at < word.size() && std::isspace(static_cast<unsigned char>(word[at]))) ++at;
        std::size_t end = at;
        while (end < word.size() && !std::isspace(static_cast<unsigned char>(word[end]))) ++end;
        if (end > at) parts.push_back(word.substr(at, end - at));
        at = end;
    }
    if (parts.size() % 2 != 0) {
        why = "the shake's options come in pairs (`burst 11`, `speed 8`, `strength 3.0`)";
        return false;
    }
    std::uint8_t burst = layout.shake_burst, hz = layout.shake_hz, tenths = layout.shake_tenths;
    for (std::size_t k = 0; k < parts.size(); k += 2) {
        const std::string& key = parts[k];
        const std::string& value = parts[k + 1];
        unsigned whole = 0, fraction = 0, digits = 0, fraction_digits = 0;
        bool point = false, ok = !value.empty();
        for (char c : value) {
            if (c == '.' && !point) {
                point = true;
            } else if (std::isdigit(static_cast<unsigned char>(c))) {
                if (point) {
                    fraction = fraction * 10 + static_cast<unsigned>(c - '0');
                    ++fraction_digits;
                } else {
                    whole = whole * 10 + static_cast<unsigned>(c - '0');
                    ++digits;
                }
                if (whole > 1000 || fraction_digits > 1) ok = false;
            } else {
                ok = false;
            }
        }
        if (digits == 0) ok = false;
        if (key == "burst" && ok && !point && whole >= 1 && whole <= 120) {
            burst = static_cast<std::uint8_t>(whole);
        } else if (key == "speed" && ok && !point && whole >= 2 && whole <= 30) {
            hz = static_cast<std::uint8_t>(whole);
        } else if (key == "strength" && ok && whole * 10 + fraction >= 10 && whole * 10 + fraction <= 50) {
            tenths = static_cast<std::uint8_t>(whole * 10 + fraction);
        } else {
            why = "\"" + key + " " + value + "\" isn't a shake option it can use (burst 1-120 frames, speed 2-30 Hz, "
                  "strength 1.0-5.0 g)";
            return false;
        }
    }
    layout.shake_burst = burst;
    layout.shake_hz = hz;
    layout.shake_tenths = tenths;
    return true;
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

// The version a file's first line that isn't blank or a comment gives:
// -1 when that line isn't `riftwii-layout ...`, -2 when it is but what
// follows isn't a whole number (`riftwii-layout 1.0`).
constexpr int kNoVersionLine = -1;
constexpr int kBadVersion = -2;

int file_version(const std::string& text, const std::string& tag = "riftwii-layout") {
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
        if (line.compare(0, tag.size(), tag) != 0) return kNoVersionLine;
        if (line.size() > tag.size() && !std::isspace(static_cast<unsigned char>(line[tag.size()])))
            return kNoVersionLine;  // riftwii-layouts, riftwii-layout1: not the tag
        const std::string number = trimmed_lower(line.substr(tag.size()));
        if (number.empty() || number.size() > 4) return kBadVersion;
        int v = 0;
        for (char c : number) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return kBadVersion;
            v = v * 10 + (c - '0');
        }
        return v;
    }
    return kNoVersionLine;
}

// The file without a leading UTF-8 byte-order mark, which Windows editors
// may add ("UTF-8 with BOM"); RiftWii's other text files drop it too.
std::string without_bom(const std::string& text) {
    return text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? text.substr(3) : text;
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

namespace {

struct Line {
    unsigned number;
    std::string text;  // comment removed, trimmed, lower case
};

// The file's lines that say something, after the version line.
std::vector<Line> meaningful_lines(const std::string& text) {
    std::vector<Line> lines;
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
            seen_version = true;  // the version line, checked by the caller
            continue;
        }
        lines.push_back({number, line});
    }
    return lines;
}

// A number as a file writes it: 0x and hex digits, or decimal digits; at most 32 bits.
bool parse_number(const std::string& word, std::uint32_t& out) {
    std::uint64_t v = 0;
    std::size_t i = 0;
    unsigned base = 10;
    if (word.size() > 2 && word[0] == '0' && word[1] == 'x') {
        base = 16;
        i = 2;
    }
    if (i >= word.size()) return false;
    for (; i < word.size(); ++i) {
        const char c = word[i];
        unsigned d;
        if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
        else if (base == 16 && c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
        else return false;
        v = v * base + d;
        if (v > 0xFFFFFFFFull) return false;
    }
    out = static_cast<std::uint32_t>(v);
    return true;
}

// Whether `bytes` bytes at `address` lie inside MEM1 or MEM2 (as the game
// sees them, cached).
bool in_memory(std::uint32_t address, std::uint32_t bytes) {
    const std::uint64_t end = static_cast<std::uint64_t>(address) + bytes;
    return (address >= 0x80000000u && end <= 0x81800000u) || (address >= 0x90000000u && end <= 0x94000000u);
}

bool context_name_ok(const std::string& name) {
    if (name.empty() || name.size() > 24) return false;
    for (char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    return true;
}

// `held <button>` or a memory value (padlayout.hpp), into `c`; false with
// `why` for one it can't use.
bool parse_condition(const std::string& text, GcContext& c, std::string& why) {
    if (text.compare(0, 5, "held ") == 0) {
        // One button or several by comma: any one of them held matches.
        const std::string rest = text.substr(5);
        std::uint32_t mask = 0;
        std::size_t at = 0;
        while (at <= rest.size()) {
            std::size_t comma = rest.find(',', at);
            if (comma == std::string::npos) comma = rest.size();
            const std::string button = trimmed_lower(rest.substr(at, comma - at));
            at = comma + 1;
            std::uint32_t bit = 0;
            if (button.empty()) continue;  // a stray comma
            if (button == "stick-left") mask |= kGcHeldStickLeft;
            else if (button == "stick-right") mask |= kGcHeldStickRight;
            else if (button == "stick-up") mask |= kGcHeldStickUp;
            else if (button == "stick-down") mask |= kGcHeldStickDown;
            else if (look_up(kGcButtons, button, bit)) mask |= 1u << bit;
            else {
                why = "\"" + button + "\" isn't a GameCube button or stick-left/right/up/down";
                return false;
            }
        }
        if (mask == 0) {
            why = "`held` names no button";
            return false;
        }
        c.held = mask;
        c.when = GcWhen::Held;
        return true;
    }
    std::uint8_t bytes = 0;
    std::size_t at = 0;
    if (text.compare(0, 3, "u8 ") == 0) bytes = 1, at = 3;
    else if (text.compare(0, 4, "u16 ") == 0) bytes = 2, at = 4;
    else if (text.compare(0, 4, "u32 ") == 0) bytes = 4, at = 4;
    else {
        why = "not `held <button>` or `u8|u16|u32 <address> ==|!=|& <value>`";
        return false;
    }
    // The comparison: the first ==, != or & after the address.
    std::size_t op = std::string::npos;
    std::size_t op_len = 0;
    GcWhen when = GcWhen::None;
    for (std::size_t i = at; i < text.size(); ++i) {
        if (text.compare(i, 2, "==") == 0) op = i, op_len = 2, when = GcWhen::Equal;
        else if (text.compare(i, 2, "!=") == 0) op = i, op_len = 2, when = GcWhen::NotEqual;
        else if (text[i] == '&') op = i, op_len = 1, when = GcWhen::AnyBits;
        if (op != std::string::npos) break;
    }
    if (op == std::string::npos) {
        why = "no ==, != or & in the memory condition";
        return false;
    }
    const std::string where = trimmed_lower(text.substr(at, op - at));
    const std::string value_text = trimmed_lower(text.substr(op + op_len));
    std::uint32_t value = 0;
    if (!parse_number(value_text, value) || (bytes < 4 && value >> (8 * bytes) != 0)) {
        why = "\"" + value_text + "\" isn't a number that fits u" + std::to_string(8 * bytes);
        return false;
    }
    if (when == GcWhen::AnyBits && value == 0) {
        why = "`& 0` never matches: `&` needs at least one bit (use `== 0` for a value of 0)";
        return false;
    }
    bool pointer = false;
    std::uint32_t address = 0, offset = 0;
    if (!where.empty() && where.front() == '[') {
        const std::size_t close = where.find(']');
        std::string after = close == std::string::npos ? "" : trimmed_lower(where.substr(close + 1));
        if (close == std::string::npos || !parse_number(trimmed_lower(where.substr(1, close - 1)), address)) {
            why = "\"" + where + "\" isn't `[address]` or `[address] + offset`";
            return false;
        }
        if (!after.empty()) {
            if (after[0] != '+' || !parse_number(trimmed_lower(after.substr(1)), offset)) {
                why = "\"" + where + "\" isn't `[address]` or `[address] + offset`";
                return false;
            }
        }
        pointer = true;
        if (!in_memory(address, 4) || address % 4 != 0) {
            why = "the pointer's address isn't a word in MEM1 or MEM2";
            return false;
        }
    } else {
        if (!parse_number(where, address)) {
            why = "\"" + where + "\" isn't an address";
            return false;
        }
        if (!in_memory(address, bytes) || address % bytes != 0) {
            why = "the address isn't inside MEM1 or MEM2, aligned to its size";
            return false;
        }
    }
    c.when = when;
    c.bytes = bytes;
    c.pointer = pointer;
    c.address = address;
    c.offset = offset;
    c.value = value;
    return true;
}

// The distinct gestures the tables that play name (the plain one and the
// contexts a launch keeps, counted as gc_layout_keep_gestures counts them, so
// a context past the limit holds no gesture's place; CodeRabbit CLI), leaving
// out button `skip_bit` of the table a line is writing (`skip_context`,
// nullptr: the plain one): what a new gesture on that button counts against.
// `used_out`, if given, gets which numbers they name.
unsigned gestures_in_use(const GcLayout& layout, const GcContext* skip_context, std::uint32_t skip_bit,
                         std::vector<bool>* used_out = nullptr) {
    std::vector<bool> used(layout.gestures.size() + 1, false);
    unsigned count = 0;
    const auto mark = [&](const std::uint32_t* buttons, const bool* named, bool skipping) {
        for (unsigned k = 0; k < kGcLayoutButtons; ++k) {
            if ((named != nullptr && !named[k]) || (skipping && k == skip_bit)) continue;
            const std::uint32_t n = (buttons[k] & kGcLayoutGestureMask) >> kGcLayoutGestureShift;
            if (n != 0 && n < used.size() && !used[n]) {
                used[n] = true;
                ++count;
            }
        }
    };
    mark(layout.buttons, nullptr, skip_context == nullptr);
    std::vector<const GcContext*> kept;
    std::vector<std::string> context_notes;  // gc_layout_launch_contexts notes the contexts it skips
    (void)gc_layout_context_tables(layout, kept, context_notes);
    for (const GcContext* c : kept) mark(c->buttons, c->named, c == skip_context);
    if (used_out != nullptr) *used_out = used;
    return count;
}

// The gesture names renumbered to only those some table names, in order:
// room again for new names once lines have replaced old ones.
void renumber_gestures(GcLayout& layout) {
    std::vector<std::uint32_t> to(layout.gestures.size() + 1, 0);
    std::vector<std::string> names;
    const auto find_used = [&](const std::uint32_t* buttons, const bool* named) {
        for (unsigned k = 0; k < kGcLayoutButtons; ++k) {
            if (named != nullptr && !named[k]) continue;
            const std::uint32_t n = (buttons[k] & kGcLayoutGestureMask) >> kGcLayoutGestureShift;
            if (n != 0 && n < to.size()) to[n] = 1;
        }
    };
    find_used(layout.buttons, nullptr);
    for (const GcContext& c : layout.contexts) find_used(c.buttons, c.named);
    for (std::size_t n = 1; n < to.size(); ++n) {
        if (to[n] == 0) continue;
        names.push_back(layout.gestures[n - 1]);
        to[n] = static_cast<std::uint32_t>(names.size());
    }
    const auto apply = [&](std::uint32_t* buttons) {
        for (unsigned k = 0; k < kGcLayoutButtons; ++k) {
            const std::uint32_t n = (buttons[k] & kGcLayoutGestureMask) >> kGcLayoutGestureShift;
            buttons[k] = (buttons[k] & ~kGcLayoutGestureMask) | ((n < to.size() ? to[n] : 0u) << kGcLayoutGestureShift);
        }
    };
    apply(layout.buttons);
    for (GcContext& c : layout.contexts) apply(c.buttons);
    layout.gestures = names;
}

GcContext* find_context(GcLayout& layout, const std::string& name) {
    for (GcContext& c : layout.contexts)
        if (c.name == name) return &c;
    return nullptr;
}

}  // namespace

GcLayout parse_gc_layout_over(const std::string& file_text, GcShape shape, const GcLayout& base,
                              std::vector<std::string>& notes) {
    GcLayout layout = base;
    // Notepad's "Unicode" (UTF-16) choice: say so rather than "no version line".
    if (file_text.compare(0, 2, "\xFF\xFE") == 0 || file_text.compare(0, 2, "\xFE\xFF") == 0) {
        notes.push_back("the file is saved as UTF-16 (\"Unicode\"): save it as UTF-8; the whole file skipped");
        return layout;
    }
    const std::string text = without_bom(file_text);
    const int version = file_version(text);
    if (version == kNoVersionLine) {
        notes.push_back("no `riftwii-layout <version>` first line: the whole file skipped");
        return layout;
    }
    if (version == kBadVersion) {
        notes.push_back("the `riftwii-layout` line's version isn't a whole number (`riftwii-layout 1`): the whole "
                        "file skipped");
        return layout;
    }
    if (version != kGcLayoutVersion) {
        notes.push_back("format version " + std::to_string(version) + ", this RiftWii reads " +
                        std::to_string(kGcLayoutVersion) + ": the whole file skipped");
        return layout;
    }
    const std::vector<Line> lines = meaningful_lines(text);
    // First the contexts, so a section may come before its context's line.
    std::vector<std::string> defined_here;  // names this file defines (a second one is noted)
    for (const Line& l : lines) {
        if (l.text.compare(0, 8, "context ") != 0) continue;
        const std::string where = "line " + std::to_string(l.number) + ": ";
        const std::size_t equals = l.text.find('=');
        const std::string name = trimmed_lower(l.text.substr(8, equals == std::string::npos ? std::string::npos : equals - 8));
        if (equals == std::string::npos || !context_name_ok(name)) {
            notes.push_back(where + "not `context <name> = <condition>` (a name of letters, digits, - and _)");
            continue;
        }
        GcContext parsed;
        std::string why;
        if (!parse_condition(trimmed_lower(l.text.substr(equals + 1)), parsed, why)) {
            notes.push_back(where + why);
            continue;
        }
        bool twice = false;
        for (const std::string& d : defined_here) twice = twice || d == name;
        if (twice)
            notes.push_back(where + "context \"" + name + "\" is defined twice in this file: this later line is used");
        else
            defined_here.push_back(name);
        GcContext* existing = find_context(layout, name);
        if (existing == nullptr) {
            parsed.name = name;
            layout.contexts.push_back(parsed);
        } else {
            // The player's file redefines a pack's context: the condition
            // changes, its lines stay (a later section can change them).
            existing->when = parsed.when;
            existing->held = parsed.held;
            existing->bytes = parsed.bytes;
            existing->pointer = parsed.pointer;
            existing->address = parsed.address;
            existing->offset = parsed.offset;
            existing->value = parsed.value;
        }
    }

    const char* first_job = "";
    const char* second_job = "";
    stick_jobs(shape, first_job, second_job);
    std::string section;            // the section's form
    GcContext* context = nullptr;   // the section's context, nullptr for the plain section
    bool skipping = true;           // lines of a section that isn't this launch's (or can't be used)
    for (const Line& l : lines) {
        const std::string& line = l.text;
        if (line.compare(0, 8, "context ") == 0) continue;  // read above
        const std::string where = "line " + std::to_string(l.number) + ": ";
        if (line.front() == '[') {
            const std::string inside = line.back() == ']' ? trimmed_lower(line.substr(1, line.size() - 2)) : "";
            const std::size_t when = inside.find(" when ");
            section = when == std::string::npos ? inside : trimmed_lower(inside.substr(0, when));
            const std::string name = when == std::string::npos ? "" : trimmed_lower(inside.substr(when + 6));
            context = nullptr;
            skipping = true;
            if (section != "classic" && section != "nunchuk" && section != "sideways" && section != "pointing") {
                notes.push_back(where + "not a form this file can set (classic, nunchuk, sideways or pointing)");
                section.clear();
                continue;
            }
            if (section != section_name(shape)) continue;  // another form's: not this launch's
            if (!name.empty()) {
                context = find_context(layout, name);
                if (context == nullptr) {
                    notes.push_back(where + "no context named \"" + name + "\" (a `context " + name +
                                    " = ...` line): its section skipped");
                    continue;
                }
                context->present = true;
            }
            // A context's section alone also turns the game's layout on (its
            // plain part is then the built-in one).
            layout.present = true;
            skipping = false;
            continue;
        }
        if (section.empty()) {
            notes.push_back(where + "a line outside a [form] section");
            continue;
        }
        if (skipping) continue;
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos) {
            notes.push_back(where + "not `<GameCube button> = <Wii buttons>` or `<stick> = <job>`");
            continue;
        }
        const std::string left = trimmed_lower(line.substr(0, equals));
        const std::string rest = trimmed_lower(line.substr(equals + 1));
        if (left == "stick" || left == "cstick") {
            const int which = left == "stick" ? 0 : 1;
            GcStickJob job = GcStickJob::Unnamed;
            if (rest == first_job) job = GcStickJob::ControlSticks;
            else if (rest == second_job) job = GcStickJob::CSticks;
            else {
                notes.push_back(where + "\"" + rest + "\" isn't a stick job of the " + section_name(shape) + " form (" +
                                first_job + " or " + second_job + ")");
                continue;
            }
            if (context != nullptr) context->stick[which] = job;
            else layout.stick[which] = job;
            continue;
        }
        std::uint32_t bit = 0;
        if (!look_up(kGcButtons, left, bit)) {
            notes.push_back(where + "not `<GameCube button> = <Wii buttons>` or `<stick> = <job>`");
            continue;
        }
        std::uint32_t pressed = 0;
        bool usable = true;
        bool named_any = false;
        // A line it skips leaves the shake's options and the gestures named as they were.
        const std::uint8_t kept_burst = layout.shake_burst, kept_hz = layout.shake_hz, kept_tenths = layout.shake_tenths;
        std::size_t kept_gestures = layout.gestures.size();
        std::size_t at = 0;
        while (usable && at <= rest.size()) {
            std::size_t comma = rest.find(',', at);
            if (comma == std::string::npos) comma = rest.size();
            const std::string word = trimmed_lower(rest.substr(at, comma - at));
            at = comma + 1;
            if (word.empty()) continue;  // a stray comma (`y = 1,`)
            named_any = true;
            std::uint32_t value = 0;
            if (shape != GcShape::Classic && word.compare(0, 6, "shake ") == 0 && context != nullptr) {
                // Options for the whole layout from a context's section would
                // hold even where the context isn't kept (past the first four;
                // GitHub CodeRabbit): the shake plays, its options don't.
                notes.push_back(where + "the shake's options go on the plain section's line; here it shakes as the "
                                        "layout's shake does");
                value = kGcLayoutShake;
            } else if (shape != GcShape::Classic && word.compare(0, 6, "shake ") == 0) {
                // The shake with its options (part 3), for the whole layout.
                std::string why;
                if (!shake_options(word, layout, why)) {
                    notes.push_back(where + why);
                    usable = false;
                }
                value = kGcLayoutShake;
            } else if (shape != GcShape::Classic && word.compare(0, 8, "gesture ") == 0) {
                // A recorded motion (part 4): its number in the layout's list, plus 1.
                const std::string name = trimmed_lower(word.substr(8));
                std::size_t n = 0;
                while (n < layout.gestures.size() && layout.gestures[n] != name) ++n;
                // Whether another table that plays already names it: only
                // then does the line add no gesture. A name kept from a line
                // since replaced counts as new (CodeRabbit CLI).
                std::vector<bool> in_use;
                const unsigned in_use_count = gestures_in_use(layout, context, bit, &in_use);
                const bool named_elsewhere = n + 1 < in_use.size() && in_use[n + 1];
                if (!gc_gesture_name_ok(name)) {
                    notes.push_back(where + "\"" + name + "\" can't name a gesture (letters, digits, - and _)");
                    usable = false;
                } else if ((pressed & kGcLayoutGestureMask) != 0) {
                    notes.push_back(where + "one gesture per button");
                    usable = false;
                } else if (!named_elsewhere && in_use_count >= kGcLayoutGestures) {
                    // A gesture past the limit, counting what the tables still
                    // name besides this button (which the line replaces): the
                    // line is skipped and the button keeps what it had.
                    notes.push_back(where + "more than " + std::to_string(kGcLayoutGestures) + " gestures in the layout");
                    usable = false;
                } else {
                    if (n == layout.gestures.size()) {
                        if (n == kGcLayoutGestureNames) {
                            // The bits are full of names lines have since replaced: drop those first.
                            renumber_gestures(layout);
                            kept_gestures = layout.gestures.size();
                            n = layout.gestures.size();
                        }
                        layout.gestures.push_back(name);
                    }
                    value = static_cast<std::uint32_t>(n + 1) << kGcLayoutGestureShift;
                }
            } else if (!wii_button(word, shape, value)) {
                notes.push_back(where + "\"" + word + "\" isn't a button of the " + section_name(shape) + " form");
                usable = false;
            }
            pressed |= value;
        }
        if (usable && !named_any) {
            notes.push_back(where + "no Wii button after `=` (write `none` for nothing)");
            usable = false;
        }
        if (!usable) {
            layout.shake_burst = kept_burst;
            layout.shake_hz = kept_hz;
            layout.shake_tenths = kept_tenths;
            layout.gestures.resize(kept_gestures);
            continue;
        }
        if (context != nullptr) {
            context->buttons[bit] = pressed;
            context->named[bit] = true;
        } else {
            layout.buttons[bit] = pressed;
        }
    }
    return layout;
}

GcLayout parse_gc_layout(const std::string& text, GcShape shape, std::vector<std::string>& notes) {
    GcLayout layout = parse_gc_layout_over(text, shape, default_gc_layout(shape), notes);
    gc_layout_keep_gestures(layout, notes);
    return layout;
}

void gc_layout_keep_gestures(GcLayout& layout, std::vector<std::string>& notes) {
    if (layout.gestures.empty()) return;
    // Which numbers a table that plays still names.
    std::vector<bool> used(layout.gestures.size() + 1, false);
    const auto mark = [&](const std::uint32_t* buttons, const bool* named) {
        for (unsigned k = 0; k < kGcLayoutButtons; ++k) {
            if (named != nullptr && !named[k]) continue;
            const std::uint32_t n = (buttons[k] & kGcLayoutGestureMask) >> kGcLayoutGestureShift;
            if (n != 0 && n < used.size()) used[n] = true;
        }
    };
    mark(layout.buttons, nullptr);
    std::vector<const GcContext*> kept;
    std::vector<std::string> context_notes;  // gc_layout_launch_contexts notes the contexts it skips
    (void)gc_layout_context_tables(layout, kept, context_notes);
    for (const GcContext* c : kept) mark(c->buttons, c->named);
    // The names still used, in the order first named, at most kGcLayoutGestures.
    std::vector<std::uint32_t> renumber(layout.gestures.size() + 1, 0);
    std::vector<std::string> names;
    for (std::size_t n = 1; n <= layout.gestures.size(); ++n) {
        if (!used[n]) continue;
        if (names.size() == kGcLayoutGestures) {
            notes.push_back("gesture \"" + layout.gestures[n - 1] + "\": more than " + std::to_string(kGcLayoutGestures) +
                            " gestures in the layout, its buttons play none");
            continue;
        }
        names.push_back(layout.gestures[n - 1]);
        renumber[n] = static_cast<std::uint32_t>(names.size());
    }
    const auto apply = [&](std::uint32_t* buttons) {
        for (unsigned k = 0; k < kGcLayoutButtons; ++k) {
            const std::uint32_t n = (buttons[k] & kGcLayoutGestureMask) >> kGcLayoutGestureShift;
            const std::uint32_t to = n < renumber.size() ? renumber[n] : 0u;
            buttons[k] = (buttons[k] & ~kGcLayoutGestureMask) | (to << kGcLayoutGestureShift);
        }
    };
    apply(layout.buttons);
    for (GcContext& c : layout.contexts) apply(c.buttons);
    layout.gestures = names;
}

GcLayout gc_layout_from_files(GcShape shape, const std::string* pack_text, const std::string* player_text,
                              GcLayoutFileResult& pack, GcLayoutFileResult& player) {
    GcLayout layout = default_gc_layout(shape);
    const auto read_over = [&](const std::string& text, GcLayoutFileResult& result) {
        const bool had = layout.present;
        layout.present = false;
        layout = parse_gc_layout_over(text, shape, layout, result.notes);
        result.had_section = layout.present;
        layout.present = layout.present || had;
    };
    if (pack_text != nullptr) read_over(*pack_text, pack);
    if (player_text != nullptr) read_over(*player_text, player);
    // The gestures still used once both are read (a player's line may have
    // replaced a pack's gesture; GitHub CodeRabbit), noted with the last file read.
    gc_layout_keep_gestures(layout, player_text != nullptr ? player.notes : pack.notes);
    return layout;
}

bool gc_gesture_name_ok(const std::string& name) { return context_name_ok(name); }

bool parse_gc_gesture(const std::string& file_text, GcGesture& out, std::string& why) {
    out = GcGesture();
    if (file_text.compare(0, 2, "\xFF\xFE") == 0 || file_text.compare(0, 2, "\xFE\xFF") == 0) {
        why = "the file is saved as UTF-16 (\"Unicode\"): save it as UTF-8";
        return false;
    }
    const std::string text = without_bom(file_text);
    const int version = file_version(text, "riftwii-gesture");
    if (version == kNoVersionLine || version == kBadVersion) {
        why = "no `riftwii-gesture <version>` first line";
        return false;
    }
    if (version != kGcGestureVersion) {
        why = "format version " + std::to_string(version) + ", this RiftWii reads " + std::to_string(kGcGestureVersion);
        return false;
    }
    for (const Line& l : meaningful_lines(text)) {
        const std::string where = "line " + std::to_string(l.number) + ": ";
        const bool started = !out.samples.empty();
        if (l.text == "loop") {
            if (started) {
                why = where + "`loop` comes before the first moment";
                return false;
            }
            out.loop = true;
            continue;
        }
        if (l.text.compare(0, 7, "device ") == 0) {
            const std::string d = trimmed_lower(l.text.substr(7));
            if (started || out.device != 0 ||
                (d != "remote" && d != "nunchuk" && d != "both")) {
                why = where + "`device remote`, `device nunchuk` or `device both`, once, before the first moment";
                return false;
            }
            out.device = d == "remote" ? kGcGestureRemote : d == "nunchuk" ? kGcGestureNunchuk
                                                                            : static_cast<std::uint8_t>(kGcGestureRemote | kGcGestureNunchuk);
            continue;
        }
        if (l.text.compare(0, 5, "rate ") == 0) {
            std::uint32_t rate = 0;
            if (started || out.rate != 0 || !parse_number(trimmed_lower(l.text.substr(5)), rate) ||
                rate < kGcGestureRateMin || rate > kGcGestureRateMax) {
                why = where + "`rate <moments a second>` (" + std::to_string(kGcGestureRateMin) + "-" +
                      std::to_string(kGcGestureRateMax) + "), once, before the first moment";
                return false;
            }
            out.rate = rate;
            continue;
        }
        // A moment: three numbers (six with `both`).
        if (out.device == 0 || out.rate == 0) {
            why = where + "`device` and `rate` come before the first moment";
            return false;
        }
        std::vector<std::int16_t> values;
        std::size_t at = 0;
        while (at < l.text.size()) {
            while (at < l.text.size() && std::isspace(static_cast<unsigned char>(l.text[at]))) ++at;
            std::size_t end = at;
            while (end < l.text.size() && !std::isspace(static_cast<unsigned char>(l.text[end]))) ++end;
            if (end == at) break;
            const std::string word = l.text.substr(at, end - at);
            at = end;
            const bool negative = word[0] == '-';
            std::uint32_t v = 0;
            if ((negative && word.size() == 1) || word.compare(negative ? 1 : 0, 2, "0x") == 0 ||
                !parse_number(word.substr(negative ? 1 : 0), v) || v > static_cast<std::uint32_t>(kGcGestureMilliG)) {
                why = where + "\"" + word + "\" isn't a value in g x 1000 (-" + std::to_string(kGcGestureMilliG) + " to " +
                      std::to_string(kGcGestureMilliG) + ")";
                return false;
            }
            values.push_back(static_cast<std::int16_t>(negative ? -static_cast<int>(v) : static_cast<int>(v)));
        }
        if (values.size() != out.per_moment()) {
            why = where + "a moment is " + std::to_string(out.per_moment()) + " values (x y z" +
                  (out.per_moment() == 6 ? ", the Wii Remote's then the Nunchuk's)" : ")");
            return false;
        }
        if (out.moments() == kGcGestureMoments) {
            why = where + "more than " + std::to_string(kGcGestureMoments) + " moments";
            return false;
        }
        out.samples.insert(out.samples.end(), values.begin(), values.end());
    }
    if (out.moments() < 2) {
        why = "fewer than two moments";
        return false;
    }
    if (static_cast<unsigned long>(out.moments()) * 1000ul > static_cast<unsigned long>(kGcGestureMilliseconds) * out.rate) {
        why = std::to_string(out.moments()) + " moments at " + std::to_string(out.rate) + " a second is longer than " +
              std::to_string(kGcGestureMilliseconds / 1000) + " seconds";
        return false;
    }
    return true;
}

std::vector<std::int16_t> gc_gesture_counts(const GcGesture& gesture) {
    std::vector<std::int16_t> out;
    out.reserve(gesture.samples.size());
    for (const std::int16_t v : gesture.samples) {
        // 256 a g, rounded half away from 0.
        const int scaled = v * 256;
        out.push_back(static_cast<std::int16_t>(scaled >= 0 ? (scaled + 500) / 1000 : -((-scaled + 500) / 1000)));
    }
    return out;
}

bool gc_sticks_swapped(GcStickJob control, GcStickJob c, std::vector<std::string>& notes) {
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

bool gc_layout_sticks_swapped(const GcLayout& layout, std::vector<std::string>& notes) {
    return gc_sticks_swapped(layout.stick[0], layout.stick[1], notes);
}

std::vector<GcContextTable> gc_layout_context_tables(const GcLayout& layout, std::vector<const GcContext*>& kept,
                                                     std::vector<std::string>& notes) {
    std::vector<GcContextTable> tables;
    kept.clear();
    for (const GcContext& c : layout.contexts) {
        if (!c.present || c.when == GcWhen::None) continue;
        if (kept.size() == kGcLayoutContexts) {
            notes.push_back("context \"" + c.name + "\": more than " + std::to_string(kGcLayoutContexts) +
                            " contexts for this form, skipped");
            continue;
        }
        GcContextTable t;
        for (unsigned k = 0; k < kGcLayoutButtons; ++k) t.buttons[k] = c.named[k] ? c.buttons[k] : layout.buttons[k];
        const GcStickJob control = c.stick[0] != GcStickJob::Unnamed ? c.stick[0] : layout.stick[0];
        const GcStickJob cjob = c.stick[1] != GcStickJob::Unnamed ? c.stick[1] : layout.stick[1];
        std::vector<std::string> stick_notes;
        t.sticks_swapped = gc_sticks_swapped(control, cjob, stick_notes);
        for (const std::string& n : stick_notes) notes.push_back("context \"" + c.name + "\": " + n);
        tables.push_back(t);
        kept.push_back(&c);
    }
    return tables;
}

std::vector<GcLaunchContext> gc_layout_launch_contexts(const GcLayout& layout, std::vector<std::string>& notes) {
    std::vector<const GcContext*> kept;
    const std::vector<GcContextTable> tables = gc_layout_context_tables(layout, kept, notes);
    std::vector<GcLaunchContext> out;
    for (std::size_t i = 0; i < kept.size(); ++i) {
        GcLaunchContext c;
        c.name = kept[i]->name;
        c.when = kept[i]->when;
        c.pointer = kept[i]->pointer;
        c.bytes = kept[i]->bytes;
        c.address = kept[i]->address;
        c.offset = kept[i]->offset;
        c.value = kept[i]->when == GcWhen::Held ? kept[i]->held : kept[i]->value;
        c.table = tables[i];
        out.push_back(c);
    }
    return out;
}

}  // namespace riftwii

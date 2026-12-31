// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The USB controller layouts RiftWii carries (riftwii/builtinpads.hpp):
// each one read the way an SD card file is, so a layout the reader would
// refuse never ships.
#include "riftwii/builtinpads.hpp"
#include "riftwii/hidconfig.hpp"
#include "rthid.h"
#include "rtgcad.h"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

unsigned failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

// Every layout reads, names the IDs it is filed under, and fits the
// reader's size limit; the table is sorted with no ID twice.
void test_every_layout_reads() {
    CHECK(riftwii::kBuiltinPadCount > 0);
    std::uint32_t expected_offset = 0;
    for (std::size_t i = 0; i < riftwii::kBuiltinPadCount; ++i) {
        const riftwii::BuiltinPad& pad = riftwii::kBuiltinPads[i];
        std::string text;
        CHECK(riftwii::builtin_pad_text(pad, text));
        CHECK(text.size() == pad.text_bytes);
        // Each file starts at its own [section] line, right after the last.
        CHECK(pad.text_offset == expected_offset);
        expected_offset += pad.text_bytes;
        rthid_mapping mapping{};
        std::string error;
        const bool valid = riftwii::parse_hid_config(text, mapping, error);
        if (!valid) std::cerr << pad.file << ": " << error << '\n';
        CHECK(valid);
        CHECK(rthid_valid(&mapping));
        CHECK(((static_cast<std::uint32_t>(mapping.vid) << 16) | mapping.pid) == pad.vid_pid);
        CHECK(text.size() <= riftwii::kHidConfigMaxBytes);
        CHECK(pad.name != nullptr && pad.name[0] != 0);
        if (i > 0) CHECK(riftwii::kBuiltinPads[i - 1].vid_pid < pad.vid_pid);
        // The Wii U GameCube adapter is RiftWii's own driver's.
        CHECK(pad.vid_pid != 0x057E0337u);
    }
    // The text ends with the last file, and a layout that points past it
    // is refused instead of read.
    CHECK(expected_offset == riftwii::kBuiltinPadTextBytes);
    riftwii::BuiltinPad past = riftwii::kBuiltinPads[0];
    past.text_offset = static_cast<std::uint32_t>(riftwii::kBuiltinPadTextBytes);
    past.text_bytes = 1;
    std::string text;
    CHECK(!riftwii::builtin_pad_text(past, text));
    past.text_offset = 0xFFFFFFF0u;
    past.text_bytes = 0x20;
    // A bad range is not a lack of memory: trying again wouldn't help.
    bool no_memory = true;
    CHECK(!riftwii::builtin_pad_text(past, text, &no_memory));
    CHECK(!no_memory);
}

// The pads players ask about are there, and an unknown one is not.
void test_lookup() {
    const riftwii::BuiltinPad* ds3 = riftwii::find_builtin_pad(0x054C0268u);
    CHECK(ds3 != nullptr);
    if (ds3) CHECK(std::string(ds3->name) == "DualShock 3");
    CHECK(riftwii::find_builtin_pad(0x054C05C4u) != nullptr);  // DualShock 4, first model
    CHECK(riftwii::find_builtin_pad(0x054C09CCu) != nullptr);  // DualShock 4, second model
    CHECK(riftwii::find_builtin_pad(0x054C0CE6u) != nullptr);  // DualSense
    // The 8BitDo SNES30 Pro shares the first DualShock 4's IDs; the
    // DualShock 4's layout is the one kept.
    const riftwii::BuiltinPad* ds4 = riftwii::find_builtin_pad(0x054C05C4u);
    if (ds4) CHECK(std::string(ds4->file) == "controller_ps4.ini");
    CHECK(riftwii::find_builtin_pad(0x12345678u) == nullptr);
    CHECK(riftwii::find_builtin_pad(0x057E0337u) == nullptr);
}


// The packed layouts decode every report exactly as the full mappings did:
// each built-in layout, in each L/R mode, with and without a first-byte
// filter and with rumble, against thousands of random reports.
void test_packed_decodes_the_same() {
    std::uint32_t seed = 0x2611u;
    auto next = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<std::uint8_t>(seed >> 24);
    };
    std::vector<rthid_mapping> layouts;
    for (std::size_t i = 0; i < riftwii::kBuiltinPadCount; ++i) {
        rthid_mapping base{};
        std::string error;
        std::string text;
        if (!riftwii::builtin_pad_text(riftwii::kBuiltinPads[i], text)) continue;
        if (!riftwii::parse_hid_config(text, base, error)) continue;
        for (std::uint16_t lr = 0; lr <= 2; ++lr) {
            rthid_mapping m = base;
            m.digital_lr = lr;
            layouts.push_back(m);
        }
        rthid_mapping filtered = base;
        filtered.multi_in = 1;
        filtered.multi_value = 0x01;
        layouts.push_back(filtered);
        rthid_mapping rumble = base;
        rumble.rumble_type = 1;
        rumble.rumble_bytes = 6;
        rumble.rumble_transfer = 6;
        rumble.rumble_count = 1;
        for (unsigned j = 0; j < 6; ++j) {
            rumble.rumble_on[j] = next();
            rumble.rumble_off[j] = next();
        }
        layouts.push_back(rumble);
    }
    CHECK(layouts.size() >= 5 * riftwii::kBuiltinPadCount);
    std::uint64_t checksum = 14695981039346656037ULL;
    unsigned compared = 0;
    // Fold named fields, not host byte order or padding, as in the full decoder run.
    for (const rthid_mapping& m : layouts) {
        alignas(4) std::uint8_t packed_bytes[RTHID_LAYOUT_MAX] = {};
        auto* packed = reinterpret_cast<rthid_layout*>(packed_bytes);
        CHECK(rthid_pack(&m, packed, sizeof(packed_bytes)) == RTHID_LAYOUT_BYTES(m.rumble_bytes));
        CHECK(packed->size <= RTHID_LAYOUT_MAX);
        CHECK(std::memcmp(RTHID_RUMBLE_ON(packed), m.rumble_on, m.rumble_bytes) == 0);
        CHECK(std::memcmp(RTHID_RUMBLE_OFF(packed), m.rumble_off, m.rumble_bytes) == 0);
        for (unsigned n = 0; n < 2000; ++n) {
            std::uint8_t report[RTHID_REPORT_MAX] = {};
            const std::uint32_t bytes = m.report_bytes + n % 3 <= RTHID_REPORT_MAX ? m.report_bytes + n % 3 : m.report_bytes;
            for (std::uint32_t k = 0; k < bytes; ++k) report[k] = next();
            if (n % 4 == 0) report[0] = static_cast<std::uint8_t>(m.multi_value);
            if (n % 50 == 1) std::memset(report, 0, sizeof(report));
            if (n % 50 == 2) std::memset(report, 0xFF, sizeof(report));
            gcad_pad after{};
            const int decoded = rthid_decode(packed, report, bytes, &after);
            const int fields[] = {decoded, after.buttons, after.stick_x, after.stick_y,
                                  after.substick_x, after.substick_y, after.trigger_l,
                                  after.trigger_r, after.wireless, after.extra};
            for (int field : fields) {
                checksum ^= static_cast<std::uint32_t>(field);
                checksum *= 1099511628211ULL;
            }
            ++compared;
        }
    }
    CHECK(checksum == 988643085086472615ULL);
    CHECK(compared > 10000);
}

// The PlayStation pads' buttons beyond a GameCube controller's, by name and
// position (RiftWii's own keys after Nintendont's): L1/R1 as L and R, L2/R2
// as ZL and ZR, Select/Share/Create as -, PS as HOME. A pad without the
// keys knows no shoulders, and its Power button is -.
void test_playstation_extras() {
    struct Case {
        std::uint32_t id;
        unsigned l, r, zl, zr, minus, home;  // (byte << 8) | mask
    };
    const Case cases[] = {
        {0x054C0268u, 0x0304, 0x0308, 0x0301, 0x0302, 0x0201, 0x0401},  // DualShock 3
        {0x054C05C4u, 0x0601, 0x0602, 0x0604, 0x0608, 0x0610, 0x0701},  // DualShock 4
        {0x054C09CCu, 0x0601, 0x0602, 0x0604, 0x0608, 0x0610, 0x0701},  // DualShock 4, second model
        {0x054C0CE6u, 0x0901, 0x0902, 0x0904, 0x0908, 0x0910, 0x0A01},  // DualSense
    };
    for (const Case& c : cases) {
        const riftwii::BuiltinPad* pad = riftwii::find_builtin_pad(c.id);
        CHECK(pad != nullptr);
        if (!pad) continue;
        std::string text;
        CHECK(riftwii::builtin_pad_text(*pad, text));
        rthid_mapping m{};
        std::string error;
        CHECK(riftwii::parse_hid_config(text, m, error));
        alignas(4) std::uint8_t packed_bytes[RTHID_LAYOUT_MAX] = {};
        auto* packed = reinterpret_cast<rthid_layout*>(packed_bytes);
        CHECK(rthid_pack(&m, packed, sizeof(packed_bytes)) != 0);
        const unsigned buttons[] = {c.l, c.r, c.zl, c.zr, c.minus, c.home};
        const std::uint8_t bits[] = {GCAD_EXTRA_L, GCAD_EXTRA_R, GCAD_EXTRA_ZL, GCAD_EXTRA_ZR, GCAD_EXTRA_MINUS,
                                     GCAD_EXTRA_HOME};
        for (unsigned k = 0; k < 6; ++k) {
            std::uint8_t report[RTHID_REPORT_MAX] = {};
            report[buttons[k] >> 8] = static_cast<std::uint8_t>(buttons[k]);
            gcad_pad out{};
            CHECK(rthid_decode(packed, report, m.report_bytes, &out) == 1);
            if ((out.extra & ~(GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME)) != bits[k])
                std::cerr << pad->file << ": button " << k << " gave extra " << unsigned(out.extra) << '\n';
            // Each has a Home key, so each says it has a HOME, pressed or not.
            CHECK(out.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | bits[k]));
        }
    }
    // Another pad from the table (no RiftWii keys): no shoulders known, and
    // its Power button as - when it is one button; a combination (Gravis
    // Eliminator AfterShock 7,03 and others) or a hat's bits press nothing,
    // one of its bits alone or all of them.
    unsigned single = 0, combined = 0;
    for (std::size_t i = 0; i < riftwii::kBuiltinPadCount; ++i) {
        const riftwii::BuiltinPad& pad = riftwii::kBuiltinPads[i];
        if ((pad.vid_pid >> 16) == 0x054Cu) continue;
        std::string text;
        if (!riftwii::builtin_pad_text(pad, text)) continue;
        rthid_mapping m{};
        std::string error;
        if (!riftwii::parse_hid_config(text, m, error)) continue;
        if (m.buttons[RTHID_POWER].offset == RTHID_ABSENT || m.buttons[RTHID_POWER].mask == 0) continue;
        alignas(4) std::uint8_t packed_bytes[RTHID_LAYOUT_MAX] = {};
        auto* packed = reinterpret_cast<rthid_layout*>(packed_bytes);
        CHECK(rthid_pack(&m, packed, sizeof(packed_bytes)) != 0);
        std::uint8_t report[RTHID_REPORT_MAX] = {};
        if (m.multi_in) report[0] = static_cast<std::uint8_t>(m.multi_value);
        gcad_pad out{};
        if (!rthid_decode(packed, report, m.report_bytes, &out)) continue;
        CHECK((out.extra & GCAD_EXTRA_SHOULDERS) == 0);
        const unsigned power = m.buttons[RTHID_POWER].mask;
        const bool one = (power & (power - 1u)) == 0;
        const unsigned low = power & (0u - power);
        report[m.buttons[RTHID_POWER].offset] |= static_cast<std::uint8_t>(low);
        CHECK(rthid_decode(packed, report, m.report_bytes, &out) == 1);
        CHECK(((out.extra & GCAD_EXTRA_MINUS) != 0) == one);
        report[m.buttons[RTHID_POWER].offset] |= static_cast<std::uint8_t>(power);
        CHECK(rthid_decode(packed, report, m.report_bytes, &out) == 1);
        CHECK(((out.extra & GCAD_EXTRA_MINUS) != 0) == one);
        if (one) ++single;
        else ++combined;
    }
    // Both kinds are in the table, so both checks above ran.
    CHECK(single > 0 && combined > 0);
}

}  // namespace

int main() {
    test_every_layout_reads();
    test_lookup();
    test_packed_decodes_the_same();
    test_playstation_extras();
    if (failures != 0) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "builtinpads tests passed\n";
    return 0;
}

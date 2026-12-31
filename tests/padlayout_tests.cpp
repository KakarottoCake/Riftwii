// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A game's GameCube controller layout file (riftwii/padlayout.hpp, #658
// step 5): the built-in layouts match what the stand-in maps without a
// file, a section changes only what it names, the version line gates the
// whole file, the stick lines pick the sticks' jobs, the player's file goes
// over the pack's line by line, and lines it can't use are reported and
// skipped.
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "riftwii/padlayout.hpp"

extern "C" {
#include "rtgcwii.h"
#include "rthome.h"
}

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

// What a layout presses for a PADStatus button word (shakes left out).
std::uint32_t pressed(const riftwii::GcLayout& layout, std::uint32_t gc) {
    std::uint32_t out = 0;
    for (unsigned bit = 0; bit < riftwii::kGcLayoutButtons; ++bit)
        if ((gc >> bit) & 1u) out |= layout.buttons[bit] & ~riftwii::kGcLayoutShake;
    return out;
}

// Every GameCube button combination: the built-in layouts press what the
// stand-in's own mappings press.
void TestDefaultsMatchTheStandIn() {
    const riftwii::GcLayout classic = riftwii::default_gc_layout(riftwii::GcShape::Classic);
    const riftwii::GcLayout nunchuk = riftwii::default_gc_layout(riftwii::GcShape::Nunchuk);
    const riftwii::GcLayout sideways = riftwii::default_gc_layout(riftwii::GcShape::Sideways);
    const riftwii::GcLayout pointing = riftwii::default_gc_layout(riftwii::GcShape::Pointing);
    unsigned differ = 0;
    for (std::uint32_t gc = 0; gc < (1u << riftwii::kGcLayoutButtons); ++gc) {
        if (gc & 0x80u) continue;  // bit 7 is no button
        std::uint8_t pad[12] = {};
        pad[0] = static_cast<std::uint8_t>(gc >> 8);
        pad[1] = static_cast<std::uint8_t>(gc);
        if (pressed(classic, gc) != rthome_map_classic(gc, RTHOME_CL_PLUS)) ++differ;
        rtsrc_sample sample;
        rtsrc_decode(pad, &sample);
        if (pressed(nunchuk, gc) != rtshape_nunchuk_buttons(&sample)) ++differ;
        if (pressed(sideways, gc) != rtshape_sideways_buttons(&sample)) ++differ;
        if (pressed(pointing, gc) != rtshape_pointing_buttons(&sample)) ++differ;
    }
    EXPECT_EQ(differ, 0u);
    // The shakes: X with a Nunchuk, R held sideways.
    EXPECT_EQ(nunchuk.buttons[10], riftwii::kGcLayoutShake);
    EXPECT_EQ(sideways.buttons[5], riftwii::kGcLayoutShake);
    EXPECT_EQ(pointing.buttons[5], riftwii::kGcLayoutShake);
}

void TestSectionOverDefaults() {
    std::vector<std::string> notes;
    const std::string text =
        "# Kamen Rider: Dragon Knight\n"
        "riftwii-layout 1\n"
        "[Classic]\n"
        "Z = ZL\n"
        "l = zr, L   # two at once\n"
        "\n"
        "[nunchuk]\n"
        "x = 1\n"
        "R = shake\n";
    const riftwii::GcLayout classic = riftwii::parse_gc_layout(text, riftwii::GcShape::Classic, notes);
    EXPECT_TRUE(classic.present);
    EXPECT_EQ(classic.buttons[4], static_cast<std::uint32_t>(RTHOME_CL_ZL));
    EXPECT_EQ(classic.buttons[6], static_cast<std::uint32_t>(RTHOME_CL_ZR | RTHOME_CL_L));
    EXPECT_EQ(classic.buttons[8], static_cast<std::uint32_t>(RTHOME_CL_A));  // not named: the default
    const riftwii::GcLayout nunchuk = riftwii::parse_gc_layout(text, riftwii::GcShape::Nunchuk, notes);
    EXPECT_TRUE(nunchuk.present);
    EXPECT_EQ(nunchuk.buttons[10], 0x0200u);  // x: 1, no longer the shake
    EXPECT_EQ(nunchuk.buttons[5], riftwii::kGcLayoutShake);
    // No section for it: the built-in layout, and nothing to say.
    const riftwii::GcLayout sideways = riftwii::parse_gc_layout(text, riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!sideways.present);
    EXPECT_EQ(notes.size(), 0u);
}

void TestLinesItCantUse() {
    std::vector<std::string> notes;
    const std::string text =
        "Riftwii-Layout 1  # the version, any case\n"
        "a = 2\n"           // outside a section
        "[nunchuk]\n"
        "q = a\n"           // no such GameCube button
        "a = zl\n"          // a Classic button in the Nunchuk shape
        "b = none\n"
        "[bongos]\n";       // not a form a file can set
    const riftwii::GcLayout nunchuk = riftwii::parse_gc_layout(text, riftwii::GcShape::Nunchuk, notes);
    EXPECT_EQ(notes.size(), 4u);
    EXPECT_EQ(nunchuk.buttons[8], 0x0800u);  // a keeps its default (the bad line skipped)
    EXPECT_EQ(nunchuk.buttons[9], 0u);       // b presses nothing
    // `shake` is a Wii Remote's: not in the Classic shape.
    notes.clear();
    (void)riftwii::parse_gc_layout("riftwii-layout 1\n[classic]\nx = shake\n", riftwii::GcShape::Classic, notes);
    EXPECT_EQ(notes.size(), 1u);
}

// The version line: missing or one this RiftWii doesn't read skips the
// whole file (one note), and the built-in layout plays.
void TestVersionLine() {
    std::vector<std::string> notes;
    const riftwii::GcLayout none = riftwii::parse_gc_layout("[sideways]\ny = 1\n", riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!none.present);
    EXPECT_EQ(none.buttons[11], 0x0400u);  // y keeps B
    EXPECT_EQ(notes.size(), 1u);
    notes.clear();
    const riftwii::GcLayout later =
        riftwii::parse_gc_layout("riftwii-layout 2\n[sideways]\ny = 1\n", riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!later.present);
    EXPECT_EQ(notes.size(), 1u);
    notes.clear();
    for (const char* bad : {"riftwii-layout\n", "riftwii-layout one\n", "riftwii-layout1\n", "riftwii-layouts 1\n"}) {
        (void)riftwii::parse_gc_layout(std::string(bad) + "[sideways]\n", riftwii::GcShape::Sideways, notes);
        EXPECT_EQ(notes.size(), 1u);
        notes.clear();
    }
    // Blank lines and comments may come first.
    const riftwii::GcLayout ok = riftwii::parse_gc_layout(
        "\n# New Super Mario Bros. Wii\n\nriftwii-layout 1\n[sideways]\ny = 1\na = 2\n", riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(ok.present);
    EXPECT_EQ(ok.buttons[11], 0x0200u);  // y: 1, runs
    EXPECT_EQ(ok.buttons[8], 0x0100u);   // a: 2, jumps
    EXPECT_EQ(notes.size(), 0u);
}

void TestPointingSection() {
    std::vector<std::string> notes;
    const riftwii::GcLayout pointing = riftwii::parse_gc_layout(
        "riftwii-layout 1\n[pointing]\nr = a\nx = shake\n", riftwii::GcShape::Pointing, notes);
    EXPECT_TRUE(pointing.present);
    EXPECT_EQ(pointing.buttons[5], 0x0800u);
    EXPECT_EQ(pointing.buttons[10], riftwii::kGcLayoutShake);
    EXPECT_EQ(notes.size(), 0u);
}

// Stick lines: each form's two jobs; one named gives the other stick the
// other job; both on one job keeps the built-in jobs; an unknown job is a note.
void TestStickLines() {
    std::vector<std::string> notes;
    // Excite Truck: steer with the main stick.
    riftwii::GcLayout l = riftwii::parse_gc_layout("riftwii-layout 1\n[sideways]\nstick = tilt\ncstick = dpad\n",
                                                   riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(l.present);
    EXPECT_TRUE(riftwii::gc_layout_sticks_swapped(l, notes));
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[sideways]\nstick = tilt\n", riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(riftwii::gc_layout_sticks_swapped(l, notes));  // the C-stick takes the D-pad
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[sideways]\ncstick = tilt\n", riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!riftwii::gc_layout_sticks_swapped(l, notes));  // as built
    EXPECT_EQ(notes.size(), 0u);
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[sideways]\nstick = tilt\ncstick = tilt\n",
                                 riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!riftwii::gc_layout_sticks_swapped(l, notes));
    EXPECT_EQ(notes.size(), 1u);
    notes.clear();
    // Each form's own job names.
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[classic]\nstick = right\n", riftwii::GcShape::Classic, notes);
    EXPECT_TRUE(riftwii::gc_layout_sticks_swapped(l, notes));
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[nunchuk]\ncstick = nunchuk\n", riftwii::GcShape::Nunchuk, notes);
    EXPECT_TRUE(riftwii::gc_layout_sticks_swapped(l, notes));
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[pointing]\nstick = tilt\n", riftwii::GcShape::Pointing, notes);
    EXPECT_TRUE(riftwii::gc_layout_sticks_swapped(l, notes));
    EXPECT_EQ(notes.size(), 0u);
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[nunchuk]\nstick = tilt\n", riftwii::GcShape::Nunchuk, notes);
    EXPECT_TRUE(!riftwii::gc_layout_sticks_swapped(l, notes));  // no tilt with a Nunchuk: skipped
    EXPECT_EQ(notes.size(), 1u);
    // No stick line: nothing swaps, nothing to say.
    notes.clear();
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[sideways]\ny = 1\n", riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!riftwii::gc_layout_sticks_swapped(l, notes));
    EXPECT_EQ(notes.size(), 0u);
}

// The player's file over a pack's: its lines replace the pack's same
// lines, the rest of the pack's stays; either one's section makes it present.
void TestPlayerOverPack() {
    std::vector<std::string> notes;
    const riftwii::GcLayout pack = riftwii::parse_gc_layout(
        "riftwii-layout 1\n[sideways]\ny = 1\na = 2\nstick = tilt\n", riftwii::GcShape::Sideways, notes);
    riftwii::GcLayout both = riftwii::parse_gc_layout_over("riftwii-layout 1\n[sideways]\ny = a\n",
                                                           riftwii::GcShape::Sideways, pack, notes);
    EXPECT_TRUE(both.present);
    EXPECT_EQ(both.buttons[11], 0x0800u);  // the player's y
    EXPECT_EQ(both.buttons[8], 0x0100u);   // the pack's a
    EXPECT_TRUE(riftwii::gc_layout_sticks_swapped(both, notes));  // the pack's stick line
    // A player's file in an unknown version changes nothing of the pack's.
    both = riftwii::parse_gc_layout_over("riftwii-layout 9\n[sideways]\ny = a\n", riftwii::GcShape::Sideways, pack, notes);
    EXPECT_EQ(both.buttons[11], 0x0200u);
    EXPECT_EQ(notes.size(), 1u);
    // A pack without a section for the form, the player's with one: present.
    notes.clear();
    const riftwii::GcLayout other = riftwii::parse_gc_layout("riftwii-layout 1\n[classic]\nz = zl\n",
                                                             riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!other.present);
    both = riftwii::parse_gc_layout_over("riftwii-layout 1\n[sideways]\nz = none\n", riftwii::GcShape::Sideways, other,
                                         notes);
    EXPECT_TRUE(both.present);
    EXPECT_EQ(both.buttons[4], 0u);
}

// Contexts: `held` and memory conditions, `[form when name]` sections over
// the plain one, a section before its context's line, the limit, and the
// tables the loader gets.
void TestContexts() {
    std::vector<std::string> notes;
    const std::string text =
        "riftwii-layout 1\n"
        "# Wario Land: Shake It!\n"
        "[sideways when throw]\n"            // before its context's line: still read
        "stick = tilt\n"
        "context throw = held b\n"
        "context map   = u8 0x80400000 == 2\n"
        "context boss  = u16 [0x80401000] + 0x24 & 0x10\n"
        "context dash  = held stick-right\n"
        "context never = u32 0x80000000 != 0x10\n"
        "[sideways]\n"
        "y = 1\n"
        "[sideways when map]\n"
        "stick = dpad\n"
        "a = a\n"
        "[sideways when boss]\n"
        "x = shake\n"
        "[sideways when dash]\n"
        "z = none\n"
        "[sideways when never]\n"
        "z = 2\n"
        "[nunchuk when throw]\n"             // another form's: not this launch's
        "x = c\n";
    const riftwii::GcLayout l = riftwii::parse_gc_layout(text, riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(notes.size(), 0u);
    EXPECT_TRUE(l.present);
    EXPECT_EQ(l.contexts.size(), 5u);
    if (l.contexts.size() != 5u) return;  // no reading past what's there (CodeRabbit on fork #30)
    EXPECT_TRUE(l.contexts[0].when == riftwii::GcWhen::Held);
    EXPECT_EQ(l.contexts[0].held, 1u << 9);  // B
    EXPECT_TRUE(l.contexts[1].when == riftwii::GcWhen::Equal);
    EXPECT_EQ(static_cast<unsigned>(l.contexts[1].bytes), 1u);
    EXPECT_EQ(l.contexts[1].address, 0x80400000u);
    EXPECT_EQ(l.contexts[1].value, 2u);
    EXPECT_TRUE(l.contexts[2].when == riftwii::GcWhen::AnyBits);
    EXPECT_TRUE(l.contexts[2].pointer);
    EXPECT_EQ(l.contexts[2].address, 0x80401000u);
    EXPECT_EQ(l.contexts[2].offset, 0x24u);
    EXPECT_EQ(l.contexts[2].value, 0x10u);
    EXPECT_EQ(l.contexts[3].held, riftwii::kGcHeldStickRight);
    // The first four with a sideways section play; the fifth is noted.
    std::vector<const riftwii::GcContext*> kept;
    const std::vector<riftwii::GcContextTable> tables = riftwii::gc_layout_context_tables(l, kept, notes);
    EXPECT_EQ(tables.size(), 4u);
    EXPECT_EQ(notes.size(), 1u);
    notes.clear();
    if (tables.size() != 4u) return;
    // throw: the plain section's Y = 1, its own stick line (the sticks swap).
    EXPECT_EQ(tables[0].buttons[11], 0x0200u);
    EXPECT_TRUE(tables[0].sticks_swapped);
    // map: A is the Wii Remote's A there; the sticks stay (dpad named for the control stick).
    EXPECT_EQ(tables[1].buttons[8], 0x0800u);
    EXPECT_EQ(tables[1].buttons[11], 0x0200u);
    EXPECT_TRUE(!tables[1].sticks_swapped);
    // boss: X shakes there, R still shakes (the plain section's built-in).
    EXPECT_EQ(tables[2].buttons[10], riftwii::kGcLayoutShake);
    EXPECT_EQ(tables[2].buttons[5], riftwii::kGcLayoutShake);
    // dash: Z presses nothing there.
    EXPECT_EQ(tables[3].buttons[4], 0u);
    // The plain table is untouched by the contexts.
    EXPECT_EQ(l.buttons[8], 0x0100u);
    EXPECT_EQ(l.buttons[4], 0x1000u);
    // A Nunchuk launch keeps only the throw context (the one with a [nunchuk ...] section).
    const riftwii::GcLayout n = riftwii::parse_gc_layout(text, riftwii::GcShape::Nunchuk, notes);
    const std::vector<riftwii::GcLaunchContext> nl = riftwii::gc_layout_launch_contexts(n, notes);
    EXPECT_EQ(nl.size(), 1u);
    if (nl.size() != 1u) return;
    EXPECT_EQ(nl[0].name, std::string("throw"));
    EXPECT_EQ(nl[0].value, 1u << 9);  // Held: the buttons
    EXPECT_EQ(nl[0].table.buttons[10], 0x4000u);  // x: the Nunchuk's C there
}

// Context lines and sections it can't use are noted and skipped.
void TestContextMistakes() {
    std::vector<std::string> notes;
    const std::string text =
        "riftwii-layout 1\n"
        "context = held b\n"                         // no name
        "context two words = held b\n"               // a name with a space
        "context a = held q\n"                       // no such button
        "context b = u8 0x80400000 = 2\n"            // no ==, != or &
        "context c = u16 0x80400001 == 2\n"          // not aligned
        "context d = u8 0x70000000 == 2\n"           // outside memory
        "context e = u8 0x80400000 == 256\n"         // too big for u8
        "context f = u8 [0x80400002] == 2\n"         // a pointer not on a word
        "context g = u8 [0x80400000] - 4 == 2\n"     // not + offset
        "context h = s8 0x80400000 == 2\n"           // no such size
        "context i = u8 0x80400000 & 0\n"            // & with no bit: never matches
        "[sideways when nothing]\n"                  // no such context
        "y = 1\n"
        "[sideways]\n"
        "a = 1\n";
    const riftwii::GcLayout l = riftwii::parse_gc_layout(text, riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(notes.size(), 12u);
    EXPECT_EQ(l.contexts.size(), 0u);
    EXPECT_EQ(l.buttons[11], 0x0400u);  // the skipped section's y = 1 didn't land in the plain table
    EXPECT_EQ(l.buttons[8], 0x0200u);
    // A context section alone turns the layout on.
    notes.clear();
    const riftwii::GcLayout only = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext t = held b\n[sideways when t]\nstick = tilt\n", riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(only.present);
    EXPECT_EQ(notes.size(), 0u);
}

// The player's file over a pack's: its context lines redefine the pack's
// by name (or add new ones), and its sections' lines go over the pack's.
void TestContextsPlayerOverPack() {
    std::vector<std::string> notes;
    const riftwii::GcLayout pack = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext throw = held b\n[sideways when throw]\nstick = tilt\ny = a\n",
        riftwii::GcShape::Sideways, notes);
    const riftwii::GcLayout both = riftwii::parse_gc_layout_over(
        "riftwii-layout 1\ncontext throw = held l\ncontext map = u8 0x80400000 == 1\n[sideways when throw]\ny = b\n"
        "[sideways when map]\na = a\n",
        riftwii::GcShape::Sideways, pack, notes);
    EXPECT_EQ(notes.size(), 0u);
    EXPECT_EQ(both.contexts.size(), 2u);
    if (both.contexts.size() != 2u) return;
    EXPECT_EQ(both.contexts[0].held, 1u << 6);  // the player's condition: L
    std::vector<const riftwii::GcContext*> kept;
    const std::vector<riftwii::GcContextTable> tables = riftwii::gc_layout_context_tables(both, kept, notes);
    EXPECT_EQ(tables.size(), 2u);
    if (tables.size() != 2u) return;
    EXPECT_EQ(tables[0].buttons[11], 0x0400u);  // the player's y = b
    EXPECT_TRUE(tables[0].sticks_swapped);      // the pack's stick line stays
    EXPECT_EQ(tables[1].buttons[8], 0x0800u);
}


// Files players write by hand: a byte-order mark, a version that isn't a
// whole number, stray commas, `held` with several buttons, a context
// defined twice (code review, 2 Dec).
void TestPlayerWrittenFiles() {
    std::vector<std::string> notes;
    // Notepad's "UTF-8 with BOM", with Windows line ends.
    const riftwii::GcLayout bom = riftwii::parse_gc_layout("\xEF\xBB\xBFriftwii-layout 1\r\n[sideways]\r\ny = 1\r\n",
                                                           riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(bom.present);
    EXPECT_EQ(bom.buttons[11], 0x0200u);
    EXPECT_EQ(notes.size(), 0u);
    // A version line that is there but not a whole number says so.
    const riftwii::GcLayout v = riftwii::parse_gc_layout("riftwii-layout 1.0\n[sideways]\ny = 1\n",
                                                         riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!v.present);
    EXPECT_EQ(notes.size(), 1u);
    if (notes.size() == 1u) EXPECT_TRUE(notes[0].find("whole number") != std::string::npos);
    notes.clear();
    // Stray commas name no button; a line that names none is noted.
    const riftwii::GcLayout commas = riftwii::parse_gc_layout("riftwii-layout 1\n[sideways]\ny = 1,\nx = , 2\na =\n",
                                                              riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(commas.buttons[11], 0x0200u);
    EXPECT_EQ(commas.buttons[10], 0x0100u);
    EXPECT_EQ(commas.buttons[8], 0x0100u);  // `a =` skipped: the built-in 2 stays
    EXPECT_EQ(notes.size(), 1u);
    notes.clear();
    // `held` with several buttons: any one of them held matches.
    const riftwii::GcLayout held = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext aim = held b, l, stick-up\ncontext none = held ,\n[sideways when aim]\nstick = tilt\n",
        riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(held.contexts.size(), 1u);
    if (held.contexts.size() == 1u) EXPECT_EQ(held.contexts[0].held, (1u << 9) | (1u << 6) | riftwii::kGcHeldStickUp);
    EXPECT_EQ(notes.size(), 1u);  // `held ,` names no button
    notes.clear();
    // A context defined twice in one file: noted, the later line used.
    const riftwii::GcLayout twice = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext menu = u8 0x80400000 == 1\ncontext menu = held b\n[sideways when menu]\na = a\n",
        riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(twice.contexts.size(), 1u);
    if (twice.contexts.size() == 1u) EXPECT_TRUE(twice.contexts[0].when == riftwii::GcWhen::Held);
    EXPECT_EQ(notes.size(), 1u);
}


// Both files together (gc_layout_from_files, as the menu reads them): the
// pack's first, the player's over it, each file's notes and section apart;
// and a UTF-16 file says so (code review, 2 Dec).
void TestFromFiles() {
    const std::string pack = "riftwii-layout 1\ncontext throw = held b\n[sideways when throw]\nstick = tilt\n[sideways]\ny = 1\n";
    const std::string player = "riftwii-layout 1\n[sideways]\ny = a\nq = 1\n";
    riftwii::GcLayoutFileResult pr, pl;
    riftwii::GcLayout l = riftwii::gc_layout_from_files(riftwii::GcShape::Sideways, &pack, &player, pr, pl);
    EXPECT_TRUE(l.present);
    EXPECT_TRUE(pr.had_section);
    EXPECT_TRUE(pl.had_section);
    EXPECT_EQ(pr.notes.size(), 0u);
    EXPECT_EQ(pl.notes.size(), 1u);  // q = 1
    EXPECT_EQ(l.buttons[11], 0x0800u);  // the player's y
    EXPECT_EQ(l.contexts.size(), 1u);   // the pack's context stays
    // The player's file alone, then neither.
    riftwii::GcLayoutFileResult a, b;
    l = riftwii::gc_layout_from_files(riftwii::GcShape::Sideways, nullptr, &player, a, b);
    EXPECT_TRUE(l.present && !a.had_section && b.had_section);
    riftwii::GcLayoutFileResult c, d;
    l = riftwii::gc_layout_from_files(riftwii::GcShape::Sideways, nullptr, nullptr, c, d);
    EXPECT_TRUE(!l.present);
    EXPECT_EQ(l.buttons[11], 0x0400u);
    // A pack without a section for the form, the player's with one: present, and each says which.
    const std::string classic_only = "riftwii-layout 1\n[classic]\nz = zl\n";
    riftwii::GcLayoutFileResult e, f;
    l = riftwii::gc_layout_from_files(riftwii::GcShape::Sideways, &classic_only, &player, e, f);
    EXPECT_TRUE(l.present && !e.had_section && f.had_section);
    // UTF-16 (Notepad's "Unicode"): skipped with a note that names the encoding.
    std::vector<std::string> notes;
    const std::string utf16("\xFF\xFEr\0i\0", 6);
    const riftwii::GcLayout u = riftwii::parse_gc_layout(utf16, riftwii::GcShape::Sideways, notes);
    EXPECT_TRUE(!u.present);
    EXPECT_EQ(notes.size(), 1u);
    if (notes.size() == 1u) EXPECT_TRUE(notes[0].find("UTF-16") != std::string::npos);
}


// The shake's options (part 3): burst, speed, strength, for the whole
// layout; mistakes noted with the line skipped and the options untouched.
void TestShakeOptions() {
    std::vector<std::string> notes;
    riftwii::GcLayout l = riftwii::parse_gc_layout(
        "riftwii-layout 1\n[sideways]\nr = shake burst 11 strength 3.0\nx = shake speed 8\n", riftwii::GcShape::Sideways,
        notes);
    EXPECT_EQ(notes.size(), 0u);
    EXPECT_EQ(static_cast<unsigned>(l.shake_burst), 11u);
    EXPECT_EQ(static_cast<unsigned>(l.shake_hz), 8u);
    EXPECT_EQ(static_cast<unsigned>(l.shake_tenths), 30u);
    EXPECT_EQ(l.buttons[5], riftwii::kGcLayoutShake);
    EXPECT_EQ(l.buttons[10], riftwii::kGcLayoutShake);
    // `shake` alone: no options.
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[sideways]\nr = shake\n", riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(static_cast<unsigned>(l.shake_burst + l.shake_hz + l.shake_tenths), 0u);
    // Mistakes: out of range, a lone key, a key it doesn't know, two decimals, a
    // whole line skipped with a bad button after a good shake; the Classic form has no shake.
    l = riftwii::parse_gc_layout(
        "riftwii-layout 1\n[sideways]\nr = shake burst 200\nr = shake burst\nr = shake wobble 3\n"
        "r = shake strength 2.55\nr = shake burst 9, zz\n",
        riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(notes.size(), 5u);
    EXPECT_EQ(static_cast<unsigned>(l.shake_burst), 0u);  // nothing from the skipped lines
    notes.clear();
    (void)riftwii::parse_gc_layout("riftwii-layout 1\n[classic]\nr = shake burst 9\n", riftwii::GcShape::Classic, notes);
    EXPECT_EQ(notes.size(), 1u);
}


// `shake remote` and `shake nunchuk` shake one hand; plain `shake` both. The
// options may follow, and belong to the whole layout as ever.
void TestShakeHands() {
    std::vector<std::string> notes;
    riftwii::GcLayout l = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext c = held b\n[nunchuk]\nx = Shake Remote\nr = shake  nunchuk\nl = shake\n"
        "z = shake nunchuk burst 11 speed 8, c\ny = shake remote, shake nunchuk\n[nunchuk when c]\na = shake nunchuk\n",
        riftwii::GcShape::Nunchuk, notes);
    EXPECT_EQ(notes.size(), 0u);
    EXPECT_EQ(l.buttons[10], riftwii::kGcLayoutShakeRemote);
    EXPECT_EQ(l.buttons[5], riftwii::kGcLayoutShakeNunchuk);
    EXPECT_EQ(l.buttons[6], riftwii::kGcLayoutShake);
    EXPECT_EQ(l.buttons[4], riftwii::kGcLayoutShakeNunchuk | 0x4000u);  // with the Nunchuk's C
    EXPECT_EQ(l.buttons[11], riftwii::kGcLayoutShake);                  // both named: both
    EXPECT_EQ(static_cast<unsigned>(l.shake_burst), 11u);
    EXPECT_EQ(static_cast<unsigned>(l.shake_hz), 8u);
    EXPECT_EQ(l.contexts.size(), 1u);
    if (l.contexts.size() == 1) EXPECT_EQ(l.contexts[0].buttons[8], riftwii::kGcLayoutShakeNunchuk);
    // In a context's section the hand counts, the options don't (noted).
    l = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext c = held b\n[nunchuk when c]\na = shake nunchuk burst 9\n",
        riftwii::GcShape::Nunchuk, notes);
    EXPECT_EQ(notes.size(), 1u);
    EXPECT_EQ(static_cast<unsigned>(l.shake_burst), 0u);
    EXPECT_EQ(l.contexts.size(), 1u);
    if (l.contexts.size() == 1) EXPECT_EQ(l.contexts[0].buttons[8], riftwii::kGcLayoutShakeNunchuk);
    // The forms without a Nunchuk: `shake remote` shakes, `shake nunchuk` is
    // a mistake and the button keeps what it had. A hand after the options too.
    notes.clear();
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[sideways]\nx = shake remote\nr = shake nunchuk\n",
                                 riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(notes.size(), 1u);
    EXPECT_EQ(l.buttons[10], riftwii::kGcLayoutShakeRemote);
    EXPECT_EQ(l.buttons[5], riftwii::kGcLayoutShake);
    notes.clear();
    l = riftwii::parse_gc_layout("riftwii-layout 1\n[nunchuk]\nr = shake burst 11 nunchuk\n", riftwii::GcShape::Nunchuk,
                                 notes);
    EXPECT_EQ(notes.size(), 1u);
    EXPECT_EQ(l.buttons[5], 0x4000u);  // r keeps the Nunchuk's C
    EXPECT_EQ(static_cast<unsigned>(l.shake_burst), 0u);
}

// Gestures in a layout (part 4): `gesture <name>` gives the button the name's
// number plus 1, the same name the same number, in any section; mistakes noted
// with the line skipped and no name kept from it.
void TestGestureWords() {
    std::vector<std::string> notes;
    riftwii::GcLayout l = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext back = held stick-left\n[pointing]\na = gesture forehand\n"
        "r = gesture Serve, b\n[pointing when back]\na = gesture backhand\n[sideways]\nx = gesture nope\n",
        riftwii::GcShape::Pointing, notes);
    EXPECT_EQ(notes.size(), 0u);
    EXPECT_EQ(l.gestures.size(), 3u);  // the sideways section's isn't the launch's form
    if (l.gestures.size() != 3) return;  // nothing more to check (GitHub CodeRabbit)
    EXPECT_EQ(l.gestures[0], std::string("forehand"));
    EXPECT_EQ(l.gestures[1], std::string("serve"));
    EXPECT_EQ(l.gestures[2], std::string("backhand"));
    EXPECT_EQ(l.buttons[8], 1u << riftwii::kGcLayoutGestureShift);
    EXPECT_EQ(l.buttons[5], (2u << riftwii::kGcLayoutGestureShift) | 0x0400u);  // with B
    std::vector<riftwii::GcLaunchContext> ctx = riftwii::gc_layout_launch_contexts(l, notes);
    EXPECT_EQ(ctx.size(), 1u);
    if (ctx.size() == 1) EXPECT_EQ(ctx[0].table.buttons[8], 3u << riftwii::kGcLayoutGestureShift);
    // Mistakes: a bad name, two on a button, a ninth name; the Classic form has none.
    notes.clear();
    l = riftwii::parse_gc_layout(
        "riftwii-layout 1\n[pointing]\na = gesture fore hand\nb = gesture a1, gesture a2\n"
        "up = gesture g1\ndown = gesture g2\nleft = gesture g3\nright = gesture g4\nx = gesture g5\ny = gesture g6\n"
        "z = gesture g7\nstart = gesture g8\nr = gesture g9\nl = gesture g1\n",
        riftwii::GcShape::Pointing, notes);
    EXPECT_EQ(notes.size(), 3u);
    EXPECT_EQ(l.gestures.size(), 8u);  // nothing kept from the skipped lines (a1 neither)
    if (l.gestures.size() == 8) EXPECT_EQ(l.gestures[0], std::string("g1"));
    EXPECT_EQ(l.buttons[6], 1u << riftwii::kGcLayoutGestureShift);  // g1 again: its number
    EXPECT_EQ(l.buttons[5], riftwii::kGcLayoutShake);  // r = gesture g9 skipped: R keeps its shake (CodeRabbit CLI)
    notes.clear();
    (void)riftwii::parse_gc_layout("riftwii-layout 1\n[classic]\na = gesture x\n", riftwii::GcShape::Classic, notes);
    EXPECT_EQ(notes.size(), 1u);
    // A pack's eight gestures, the player's line replacing one with a ninth name:
    // eight still used, the replaced one gone, the new one kept (GitHub CodeRabbit).
    const std::string pack =
        "riftwii-layout 1\n[pointing]\nup = gesture g1\ndown = gesture g2\nleft = gesture g3\nright = gesture g4\n"
        "x = gesture g5\ny = gesture g6\nz = gesture g7\nstart = gesture g8\n";
    const std::string player = "riftwii-layout 1\n[pointing]\nx = gesture g9\n";
    riftwii::GcLayoutFileResult pr, pl;
    l = riftwii::gc_layout_from_files(riftwii::GcShape::Pointing, &pack, &player, pr, pl);
    EXPECT_EQ(pr.notes.size() + pl.notes.size(), 0u);
    EXPECT_EQ(l.gestures.size(), 8u);
    if (l.gestures.size() == 8) EXPECT_EQ(l.gestures[7], std::string("g9"));
    EXPECT_EQ(l.buttons[10], 8u << riftwii::kGcLayoutGestureShift);  // x: g9, renumbered
    EXPECT_EQ(l.buttons[12], 7u << riftwii::kGcLayoutGestureShift);  // start: g8, one down
    // The player replacing all eight with eight new ones: all eight new kept (CodeRabbit CLI).
    const std::string all_new =
        "riftwii-layout 1\n[pointing]\nup = gesture h1\ndown = gesture h2\nleft = gesture h3\nright = gesture h4\n"
        "x = gesture h5\ny = gesture h6\nz = gesture h7\nstart = gesture h8\n";
    riftwii::GcLayoutFileResult pr2, pl2;
    l = riftwii::gc_layout_from_files(riftwii::GcShape::Pointing, &pack, &all_new, pr2, pl2);
    EXPECT_EQ(pr2.notes.size() + pl2.notes.size(), 0u);
    EXPECT_EQ(l.gestures.size(), 8u);
    if (l.gestures.size() == 8) {
        EXPECT_EQ(l.gestures[0], std::string("h1"));
        EXPECT_EQ(l.gestures[7], std::string("h8"));
    }
    EXPECT_EQ(l.buttons[12], 8u << riftwii::kGcLayoutGestureShift);  // start: h8
    // A fifth context (past the four a launch keeps) holds no name's place when
    // the names run out and are renumbered: seven names in it and eight in use
    // fill the fifteen, and a line replacing one of the eight still gets its
    // gesture (GitHub CodeRabbit on #837).
    notes.clear();
    l = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext k1 = held a\ncontext k2 = held b\ncontext k3 = held x\ncontext k4 = held y\n"
        "context k5 = held z\n[pointing when k1]\na = 1\n[pointing when k2]\na = 2\n[pointing when k3]\na = 1\n"
        "[pointing when k4]\na = 2\n[pointing when k5]\nup = gesture d1\ndown = gesture d2\nleft = gesture d3\n"
        "right = gesture d4\nx = gesture d5\ny = gesture d6\nz = gesture d7\n"
        "[pointing]\nup = gesture g1\ndown = gesture g2\nleft = gesture g3\nright = gesture g4\nx = gesture g5\n"
        "y = gesture g6\nz = gesture g7\nstart = gesture g8\nup = gesture g9\n",
        riftwii::GcShape::Pointing, notes);
    EXPECT_EQ(l.gestures.size(), 8u);
    if (l.gestures.size() == 8) EXPECT_EQ(l.gestures[7], std::string("g9"));
    EXPECT_EQ(l.buttons[3], 8u << riftwii::kGcLayoutGestureShift);  // up: g9
    EXPECT_EQ(l.buttons[2], 1u << riftwii::kGcLayoutGestureShift);  // down: g2, the first kept
    // A name a line has since replaced counts as new again: brought back as a
    // ninth gesture it's skipped, and the eight in use stay (CodeRabbit CLI).
    const auto count_limit_notes = [](const std::vector<std::string>& ns) {
        unsigned count = 0;
        for (const std::string& n : ns)
            if (n.find("more than 8 gestures") != std::string::npos) ++count;
        return count;
    };
    notes.clear();
    l = riftwii::parse_gc_layout(
        "riftwii-layout 1\n[pointing]\na = gesture old\na = none\nup = gesture g1\ndown = gesture g2\n"
        "left = gesture g3\nright = gesture g4\nx = gesture g5\ny = gesture g6\nz = gesture g7\nstart = gesture g8\n"
        "b = gesture old\n",
        riftwii::GcShape::Pointing, notes);
    EXPECT_EQ(count_limit_notes(notes), 1u);
    EXPECT_EQ(l.gestures.size(), 8u);
    if (l.gestures.size() == 8) {
        EXPECT_EQ(l.gestures[0], std::string("g1"));
        EXPECT_EQ(l.gestures[7], std::string("g8"));
    }
    EXPECT_EQ(l.buttons[9] & riftwii::kGcLayoutGestureMask, 0u);  // b = gesture old skipped
    // A fifth context, which a launch never plays, holds no gesture's place:
    // the plain table's eighth still fits (CodeRabbit CLI).
    notes.clear();
    l = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext c1 = held b\ncontext c2 = held x\ncontext c3 = held y\ncontext c4 = held z\n"
        "context c5 = held l\n[pointing when c1]\na = 1\n[pointing when c2]\na = 1\n[pointing when c3]\na = 1\n"
        "[pointing when c4]\na = 1\n[pointing when c5]\na = gesture skipped\n"
        "[pointing]\nup = gesture g1\ndown = gesture g2\nleft = gesture g3\nright = gesture g4\nx = gesture g5\n"
        "y = gesture g6\nz = gesture g7\nstart = gesture g8\n",
        riftwii::GcShape::Pointing, notes);
    EXPECT_EQ(count_limit_notes(notes), 0u);
    EXPECT_EQ(l.gestures.size(), 8u);
    if (l.gestures.size() == 8) EXPECT_EQ(l.gestures[7], std::string("g8"));
    EXPECT_EQ(l.buttons[12], 8u << riftwii::kGcLayoutGestureShift);  // start: g8
    // A context section's shake takes no options (they'd hold even for a context not kept).
    notes.clear();
    l = riftwii::parse_gc_layout(
        "riftwii-layout 1\ncontext c = held b\n[sideways]\nr = shake\n[sideways when c]\nx = shake burst 9\n",
        riftwii::GcShape::Sideways, notes);
    EXPECT_EQ(notes.size(), 1u);
    EXPECT_EQ(static_cast<unsigned>(l.shake_burst), 0u);
}

// The gesture file (part 4): its lines, its values in g x 1000 turned into the
// stand-in's units, and every mistake skipping the whole file.
#define ZERO10 "0 0 0\n0 0 0\n0 0 0\n0 0 0\n0 0 0\n0 0 0\n0 0 0\n0 0 0\n0 0 0\n0 0 0\n"
void TestGestureFile() {
    riftwii::GcGesture g;
    std::string why;
    EXPECT_TRUE(riftwii::parse_gc_gesture(
        "\xEF\xBB\xBFriftwii-gesture 1\r\n# a swing\r\ndevice remote\r\nrate 200\r\nloop\r\n  12 -998 40\r\n1000 -1000 0\r\n",
        g, why));
    EXPECT_EQ(static_cast<unsigned>(g.device), static_cast<unsigned>(riftwii::kGcGestureRemote));
    EXPECT_EQ(g.rate, 200u);
    EXPECT_TRUE(g.loop);
    EXPECT_EQ(g.moments(), 2u);
    std::vector<std::int16_t> c;
    // A gesture with no file (an empty one, which load_gestures keeps in its
    // place) converts to nothing, not a failure that would drop the others
    // (CodeRabbit CLI).
    EXPECT_TRUE(riftwii::gc_gesture_counts(riftwii::GcGesture(), c));
    EXPECT_TRUE(c.empty());
    EXPECT_TRUE(riftwii::gc_gesture_counts(g, c));
    EXPECT_EQ(c.size(), 6u);
    if (c.size() == 6) {
        EXPECT_EQ(c[0], 3);     // 12 mg: 3.07
        EXPECT_EQ(c[1], -255);  // -998 mg: -255.49
        EXPECT_EQ(c[3], 256);
        EXPECT_EQ(c[4], -256);
    }
    EXPECT_TRUE(riftwii::parse_gc_gesture("riftwii-gesture 1\ndevice both\nrate 100\n1 2 3 4 5 6\n6 5 4 3 2 1\n", g, why));
    EXPECT_EQ(g.per_moment(), 6u);
    EXPECT_EQ(g.moments(), 2u);
    const char* bad[] = {
        "device remote\nrate 200\n1 2 3\n4 5 6\n",                            // no version line
        "riftwii-gesture 2\ndevice remote\nrate 200\n1 2 3\n4 5 6\n",          // a version it doesn't know
        "riftwii-gesture 1\nrate 200\n1 2 3\n4 5 6\n",                         // no device
        "riftwii-gesture 1\ndevice remote\n1 2 3\n4 5 6\n",                    // no rate
        "riftwii-gesture 1\ndevice wiimote\nrate 200\n1 2 3\n4 5 6\n",         // a device it doesn't know
        "riftwii-gesture 1\ndevice remote\nrate 5\n1 2 3\n4 5 6\n",            // too slow
        "riftwii-gesture 1\ndevice remote\nrate 200\n1 2\n4 5 6\n",            // a short moment
        "riftwii-gesture 1\ndevice remote\nrate 200\n1 2 3\n4 5 9000\n",       // past 5 g
        "riftwii-gesture 1\ndevice remote\nrate 200\n1 2 3\n4 x 6\n",          // not a number
        "riftwii-gesture 1\ndevice remote\nrate 200\n1 2 3\nloop\n4 5 6\n",    // loop after a moment
        "riftwii-gesture 1\ndevice remote\nrate 200\n1 2 3\n",                 // one moment
        "riftwii-gesture 1\ndevice remote\nrate 20\n" ZERO10 ZERO10 ZERO10 ZERO10 ZERO10 ZERO10 ZERO10 ZERO10 ZERO10,  // 90 at 20 a second: 4.5 s
        "\xFF\xFEr\0i\0",                                                       // UTF-16
    };
    for (const char* text : bad) {
        why.clear();
        EXPECT_TRUE(!riftwii::parse_gc_gesture(text, g, why));
        EXPECT_TRUE(!why.empty());
    }
    std::string many = "riftwii-gesture 1\ndevice remote\nrate 200\n";
    for (unsigned k = 0; k <= riftwii::kGcGestureMoments; ++k) many += "0 -1000 0\n";
    EXPECT_TRUE(!riftwii::parse_gc_gesture(many, g, why));  // one moment too many
}

}  // namespace

int main() {
    TestDefaultsMatchTheStandIn();
    TestSectionOverDefaults();
    TestLinesItCantUse();
    TestVersionLine();
    TestPointingSection();
    TestStickLines();
    TestPlayerOverPack();
    TestContexts();
    TestContextMistakes();
    TestContextsPlayerOverPack();
    TestPlayerWrittenFiles();
    TestFromFiles();
    TestShakeOptions();
    TestShakeHands();
    TestGestureWords();
    TestGestureFile();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "padlayout tests passed" << std::endl;
    return 0;
}

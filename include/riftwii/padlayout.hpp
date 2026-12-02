// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A game's GameCube controller layout (#658 step 5, the controls-pack
// format): which Wii button each GameCube button presses, and which job
// each stick does, when GameCube controllers stand in for Wii controllers.
// It can come from two files in the same format: a stand-in pack's own (the
// pack's XML names it with `riftwii-gc-layout`) and the player's own,
// sd:/riftwii/layouts/<game ID>.txt (or <its first four characters>.txt,
// for every maker code of that game and region, and for mods that change the
// last two; the fourth character is the region). The player's
// file is read over the pack's, line by line: a line it has replaces the
// pack's same line, the rest of the pack's stays. A file changes only what
// it names; the rest keeps the form's built-in layout.
//
//     riftwii-layout 1
//     # Excite Truck
//     [sideways]
//     stick = tilt       # steer with the main stick
//     y = 1, 2           # two buttons at once
//
// The first line that isn't blank or a comment is `riftwii-layout
// <version>`; this is version 1. A file without it, or with a version this
// RiftWii doesn't know, is skipped whole. One section per form: [classic],
// [nunchuk], [sideways], [pointing].
//
// Buttons: left of `=` a GameCube button (a, b, x, y, z, start, l, r, up,
// down, left, right); right, the Wii buttons it presses, by comma: for
// [classic] a, b, x, y, l, r, zl, zr, plus, minus, home, up, down, left,
// right; for the Wii Remote forms the Wii Remote's own a, b, 1, 2, plus,
// minus, home, up, down, left, right (as the Wii Remote is held upright, so
// in [sideways] the screen's left is the Wii Remote's up), [nunchuk] also c
// and z (the Nunchuk's); `shake` (the Wii Remote forms); `none`.
//
// Sticks: `stick = <job>` (the control stick) and `cstick = <job>`. Each
// form has two stick jobs, one per stick as built: [classic] left, right;
// [nunchuk] nunchuk (its stick), pointer; [sideways] dpad, tilt (the
// pointer while the game has the camera on); [pointing] pointer, tilt.
// Naming one stick's job gives the other stick the other job; both on one
// job is skipped. Names aren't case-sensitive; `#` starts a comment.

#include <cstdint>
#include <string>
#include <vector>

namespace riftwii {

enum class GcShape { Classic, Nunchuk, Sideways, Pointing };

// The format version this RiftWii reads.
constexpr int kGcLayoutVersion = 1;

// One word per GameCube button, at the button's bit in a PADStatus button
// word (left 0, right 1, down 2, up 3, z 4, r 5, l 6, a 8, b 9, x 10, y 11,
// start 12): the Wii buttons it presses (KPAD's Classic Controller bits, or
// the Wii Remote's and Nunchuk's), with kGcLayoutShake for a shake.
constexpr unsigned kGcLayoutButtons = 13;
constexpr std::uint32_t kGcLayoutShake = 0x80000000u;

// A stick's job: the one the control stick has as built, or the C-stick's.
enum class GcStickJob : std::int8_t { Unnamed = -1, ControlSticks = 0, CSticks = 1 };

struct GcLayout {
    bool present = false;  // a section for the form was read: the table replaces the built-in mapping
    std::uint32_t buttons[kGcLayoutButtons] = {};
    // Each stick's job as the files named it: [0] the control stick, [1] the C-stick.
    GcStickJob stick[2] = {GcStickJob::Unnamed, GcStickJob::Unnamed};
};

// The form's built-in layout, as the stand-in maps it without a file
// (runtime/rtshape.c).
GcLayout default_gc_layout(GcShape shape);

// The form's section of a layout file read over `base` (the built-in
// layout, or the pack's file read over it). `present` turns true when the
// file has a section for the form. A file without a usable version line is
// skipped whole (one note); each line it can't use (an unknown button, a
// Wii button the form doesn't have, a line outside a section) goes into
// `notes` and is skipped.
GcLayout parse_gc_layout_over(const std::string& text, GcShape shape, const GcLayout& base,
                              std::vector<std::string>& notes);
GcLayout parse_gc_layout(const std::string& text, GcShape shape, std::vector<std::string>& notes);

// Whether the sticks swap jobs (the control stick doing the C-stick's built-in
// job and the other way round), from the jobs named: one named gives the
// other stick the other job; both named the same job is a mistake (`notes`)
// and the sticks keep their built-in jobs.
bool gc_layout_sticks_swapped(const GcLayout& layout, std::vector<std::string>& notes);

}  // namespace riftwii

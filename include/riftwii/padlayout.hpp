// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A game's GameCube controller layout (#658 step 5, the controls-pack
// format): which Wii button each GameCube button presses, and which job
// each stick does, when GameCube controllers stand in for Wii controllers.
// It can come from two files in the same format: a stand-in pack's own (the
// pack's XML names it with `riftwii-layout`) and the player's own,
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
// and z (the Nunchuk's); `shake` (the Wii Remote forms); `none`. With a
// Nunchuk, `shake` shakes both hands, `shake remote` the Wii Remote alone
// and `shake nunchuk` the Nunchuk alone (the hand goes before any options):
//
//     x = shake remote              # Twilight Princess: the sword
//     r = shake nunchuk burst 20    # and the spin attack
//
// Sticks: `stick = <job>` (the control stick) and `cstick = <job>`. Each
// form has two stick jobs, one per stick as built: [classic] left, right;
// [nunchuk] nunchuk (its stick), pointer; [sideways] dpad, tilt (the
// pointer while the game has the camera on); [pointing] pointer, tilt.
// Naming one stick's job gives the other stick the other job; both on one
// job is skipped. Names aren't case-sensitive; `#` starts a comment.
//
// The shake's options (part 3), on any `shake`: `shake burst <frames>`
// plays that much swing per press (1-120 frames; held, it comes again
// after a short rest, each burst starting the other way round), `speed
// <Hz>` sets its rhythm (2-30), `strength <g>` its peak (1.0-5.0, one
// decimal). They belong to the whole layout, so they go on a plain
// section's line (a context section's `shake` takes none, noted): the last
// `shake` that gives one wins, and a `shake` without options keeps them (a
// player's `r = shake` over a pack's `x = shake burst 11` still bursts).
// Without any, the shake is the held wave, as without a layout:
//
//     r = shake burst 11 strength 3.0     # Fluidity: one jump per press
//
// Gestures (part 4), in the Wii Remote forms: `gesture <name>` plays a
// recorded motion once per press, from start to end (holding repeats it
// only where the gesture file says `loop`), with any Wii buttons beside it
// (`r = gesture forehand, a`); one gesture per button. Its file is the
// pack's own, gestures/<name>.txt beside the pack's layout file, else
// RiftWii's shared one, sd:/riftwii/gestures/<name>.txt. A launch keeps at
// most kGcLayoutGestures names (letters, digits, - and _), in any section:
//
//     [pointing]
//     a = gesture forehand
//     [pointing when back]
//     a = gesture backhand
//
// Contexts (layouts by situation) and chords (a layout while a button is
// held), one rule for both:
//
//     context throw = held b                 # Wario Land: Shake It!'s aimed throw
//     context map   = u8 0x80400000 == 2     # a game-mode byte (made-up address)
//     context boss  = u16 [0x80401000] + 0x24 & 0x10   # through one pointer, any bit of a mask
//     [sideways when throw]
//     stick = tilt
//
// `context <name> = <condition>`, anywhere in the file (before or after
// the sections that use it; it belongs to the whole file, not to the
// section it sits in). A condition is
// `held <button>[, <button>...]` (GameCube buttons, or the control stick
// pushed past half way: stick-left, stick-right, stick-up, stick-down; any
// one of them held matches) or a memory value:
// u8, u16 or u32 at an address in MEM1 or MEM2 (aligned to its size),
// optionally `[address] + offset` (the address holds a pointer; 0 or a
// pointer outside memory means no match), then `== value`, `!= value` or
// `& mask` (any of its bits set). A `[<form> when <name>]` section changes
// only the lines it names, over the plain `[<form>]` section. At most
// kGcLayoutContexts contexts with a section for the launch's form are kept;
// the first whose condition holds plays, else the plain section.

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
// the Wii Remote's and Nunchuk's), with kGcLayoutShake for a shake (both
// hands) or one of its two bits for one hand's.
constexpr unsigned kGcLayoutButtons = 13;
constexpr std::uint32_t kGcLayoutShakeRemote = 0x80000000u;
constexpr std::uint32_t kGcLayoutShakeNunchuk = 0x40000000u;
constexpr std::uint32_t kGcLayoutShake = kGcLayoutShakeRemote | kGcLayoutShakeNunchuk;
// A gesture: its number in GcLayout::gestures plus 1, in these bits
// (runtime/rtshape.h's RTSHAPE_LAYOUT_GESTURE); 0 for none.
constexpr std::uint32_t kGcLayoutGestureMask = 0x0F000000u;
constexpr unsigned kGcLayoutGestureShift = 24;
constexpr unsigned kGcLayoutGestures = 8;
// While files are read the names may run past kGcLayoutGestures (a player's
// line replacing a pack's gesture with another), up to what the bits hold;
// gc_layout_keep_gestures then keeps the ones still used.
constexpr unsigned kGcLayoutGestureNames = 15;

// A stick's job: the one the control stick has as built, or the C-stick's.
enum class GcStickJob : std::int8_t { Unnamed = -1, ControlSticks = 0, CSticks = 1 };

// The most contexts a launch keeps for its form.
constexpr unsigned kGcLayoutContexts = 4;

// A context's condition, as the stand-in tests it (runtime/rtshape.h's
// RTSHAPE_WHEN_*: the same numbers).
enum class GcWhen : std::uint8_t { None = 0, Held = 1, Equal = 2, NotEqual = 3, AnyBits = 4 };

// The held condition's extra bits beside a PADStatus button word's: the
// control stick past half way (runtime/rtshape.h's RTSHAPE_HELD_STICK_*).
constexpr std::uint32_t kGcHeldStickLeft = 1u << 16, kGcHeldStickRight = 1u << 17;
constexpr std::uint32_t kGcHeldStickUp = 1u << 18, kGcHeldStickDown = 1u << 19;

struct GcContext {
    std::string name;
    GcWhen when = GcWhen::None;
    std::uint32_t held = 0;     // Held: the buttons (any one held matches), by bit
    std::uint8_t bytes = 0;     // a memory value's size: 1, 2 or 4
    bool pointer = false;       // `address` holds a pointer; the value is at it + `offset`
    std::uint32_t address = 0;
    std::uint32_t offset = 0;
    std::uint32_t value = 0;    // Equal, NotEqual: the value; AnyBits: the mask
    bool present = false;       // a [<form> when <name>] section for the launch's form was read
    // What its section names, over the plain section: each button's Wii
    // buttons where `named`, and each stick's job where not Unnamed.
    std::uint32_t buttons[kGcLayoutButtons] = {};
    bool named[kGcLayoutButtons] = {};
    GcStickJob stick[2] = {GcStickJob::Unnamed, GcStickJob::Unnamed};
};

struct GcLayout {
    bool present = false;  // a section for the form was read: the table replaces the built-in mapping
    std::uint32_t buttons[kGcLayoutButtons] = {};
    // Each stick's job as the files named it: [0] the control stick, [1] the C-stick.
    GcStickJob stick[2] = {GcStickJob::Unnamed, GcStickJob::Unnamed};
    // The contexts defined, in file order (the player's file adds to or
    // redefines the pack's by name). Only those `present` play.
    std::vector<GcContext> contexts;
    // The shake's options for the whole layout (0: as without one): frames
    // of swing per press, its rhythm in Hz, its peak in tenths of a g.
    std::uint8_t shake_burst = 0;
    std::uint8_t shake_hz = 0;
    std::uint8_t shake_tenths = 0;
    // The gestures the layout names (part 4), in the order first named: a
    // button's gesture bits hold its number here plus 1.
    std::vector<std::string> gestures;
};

// A context's whole table for the launch: the plain section's buttons with
// the context's own lines over them, and whether its sticks swap.
struct GcContextTable {
    std::uint32_t buttons[kGcLayoutButtons] = {};
    bool sticks_swapped = false;
};

// A context as the loader copies it into the stand-in (runtime/rtshape.h's
// struct rtshape_context): its condition and its whole table.
struct GcLaunchContext {
    std::string name;  // for the log
    GcWhen when = GcWhen::None;
    bool pointer = false;
    std::uint8_t bytes = 0;
    std::uint32_t address = 0, offset = 0;
    std::uint32_t value = 0;  // the value, the mask, or (Held) the buttons
    GcContextTable table;
};

// The contexts that play for the launch's form (present, in file order, at
// most kGcLayoutContexts; the rest go to `notes`), each as its whole table.
std::vector<GcContextTable> gc_layout_context_tables(const GcLayout& layout, std::vector<const GcContext*>& kept,
                                                     std::vector<std::string>& notes);
// The same, ready for the loader.
std::vector<GcLaunchContext> gc_layout_launch_contexts(const GcLayout& layout, std::vector<std::string>& notes);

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

// The gestures the layout still uses (its plain buttons' and its kept
// contexts' tables), in the order first named, at most kGcLayoutGestures
// (the rest noted and taken off their buttons), renumbered to match.
void gc_layout_keep_gestures(GcLayout& layout, std::vector<std::string>& notes);

// The game's layout from both files (padlayoutstore reads them): the pack's
// text first (nullptr: none), then the player's over it (nullptr: none),
// over the form's built-in layout. Each file's notes and whether it had a
// section for the form are kept apart, for the log.
struct GcLayoutFileResult {
    std::vector<std::string> notes;
    bool had_section = false;
};
GcLayout gc_layout_from_files(GcShape shape, const std::string* pack_text, const std::string* player_text,
                              GcLayoutFileResult& pack, GcLayoutFileResult& player);

// A gesture (part 4): a recorded motion, the accelerometer's three axes moment
// by moment, for the Wii Remote, the Nunchuk or both. Its file:
//
//     riftwii-gesture 1
//     # Wii Sports Tennis forehand, recorded from a real Wii Remote
//     device remote      # remote, nunchuk or both
//     rate 200           # moments a second
//     loop               # optional: held, it plays again from the start
//     #   x     y     z  (g x 1000, as KPAD reports them: lying flat, buttons up, 0 -1000 0;
//     #                   with `both`, the Wii Remote's three then the Nunchuk's)
//        12  -998    40
//        80  -970    95
//
// The first line that isn't blank or a comment is `riftwii-gesture
// <version>` (version 1); `device` and `rate` come before the first moment.
// Recorded on the console and written by tools/gesture_trim.py, so any
// mistake skips the whole file. Stored in g, so it doesn't depend on one
// Wii Remote's calibration: the stand-in turns it into raw counts with the
// calibration it reports.
constexpr int kGcGestureVersion = 1;
constexpr std::uint8_t kGcGestureRemote = 1, kGcGestureNunchuk = 2;
constexpr unsigned kGcGestureMoments = 400;     // at most (2 s at 200 a second)
constexpr unsigned kGcGestureMilliseconds = 4000;  // and at most 4 s long (a loop's rounds stay in the stand-in's 32-bit time)
constexpr int kGcGestureMilliG = 5000;          // each value within +-5 g
constexpr unsigned kGcGestureRateMin = 20, kGcGestureRateMax = 1000;
struct GcGesture {
    std::uint8_t device = 0;  // kGcGestureRemote, kGcGestureNunchuk or both
    bool loop = false;
    unsigned rate = 0;  // moments a second
    std::vector<std::int16_t> samples;  // g x 1000, three a moment (six with both)
    unsigned per_moment() const { return device == (kGcGestureRemote | kGcGestureNunchuk) ? 6u : 3u; }
    unsigned moments() const { return static_cast<unsigned>(samples.size() / per_moment()); }
};

// A gesture file into `out`; false with `why` (the whole file skipped).
bool parse_gc_gesture(const std::string& text, GcGesture& out, std::string& why);
// Whether `name` can name a gesture (and its file): letters, digits, - and _.
bool gc_gesture_name_ok(const std::string& name);
// Its samples in the stand-in's units (runtime/rtshape.h: 256 a g), rounded,
// into `out`; false where there's no memory for them (checkedalloc.hpp).
bool gc_gesture_counts(const GcGesture& gesture, std::vector<std::int16_t>& out);

// Whether the sticks swap jobs (the control stick doing the C-stick's built-in
// job and the other way round), from the jobs named: one named gives the
// other stick the other job; both named the same job is a mistake (`notes`)
// and the sticks keep their built-in jobs.
bool gc_layout_sticks_swapped(const GcLayout& layout, std::vector<std::string>& notes);
// The same for a pair of stick jobs.
bool gc_sticks_swapped(GcStickJob control, GcStickJob c, std::vector<std::string>& notes);

}  // namespace riftwii

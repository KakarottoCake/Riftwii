// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The pad builds' droppable segments (runtime/pad/pad.ld): code a game may
// never run, which a launch leaves out of the copy it places so the game
// keeps that memory. Each stand-in build ends with five, in this order:
// WPADGetInfoAsync's hook (the 2006 KPAD games' info answer), WPADRead's
// hook (a game that reads WPAD itself), KPADGetUnifiedWpadStatus's hook (a
// later KPAD's, found in few games), the Wii's own ports' code (a Wii
// with no PADRead of the game's) and the gesture player (a layout that
// names a gesture; empty but in the Wii Remote forms' builds). tools/pad_segments.py finds, at build
// time, every word a segment's absence changes and appends a table of them
// after the build's bytes; the close-up here reads it at the launch.
//
// The table (big-endian words, after the header's size word ends the
// build): 'PSEG', version 1, segment count, entry count; each segment's
// start and end (offsets, 32-byte aligned, in order); each entry
// segment << 28 | zero << 27 | down << 26 | offset. An entry names a word
// outside its segment: with zero it becomes 0 when the segment is left out
// (a header hook word, its replay and its way back, or the ports'
// native_from), otherwise it is corrected by the segment's size (minus,
// plus with down).

#include <cstdint>

namespace riftwii {

enum PadSegment : unsigned {
    kPadSegmentInfo = 0,     // WPADGetInfoAsync's hook
    kPadSegmentWread = 1,    // WPADRead's hook
    kPadSegmentUnified = 2,  // KPADGetUnifiedWpadStatus's hook
    kPadSegmentNative = 3,   // the Wii's own ports' code
    kPadSegmentGesture = 4,  // the gesture player (runtime/rtshape.c)
    kPadSegments = 5,
};

constexpr std::uint32_t pad_segment_bit(PadSegment segment) { return 1u << segment; }

// The bytes the game gets of a build (its header's size word), the file
// being `file_bytes` long with the table after them; 0 when the header's
// size word isn't inside the file.
std::uint32_t pad_build_game_bytes(const std::uint8_t* build, std::uint32_t file_bytes);

// Leaves the segments in `drop` (pad_segment_bit's) out of the build in
// place: corrects the words that refer across them, then moves the rest
// down over them. Returns the build's new size (its header's size word,
// corrected with the rest), or 0 when the table is missing or damaged, or
// the corrected size word isn't the size left. The build is only written
// once the whole table has been checked; a 0 after that (the size word) is
// a damaged build to throw away. Dropping nothing returns the size as it is.
std::uint32_t pad_close_up(std::uint8_t* build, std::uint32_t file_bytes, std::uint32_t drop);

}  // namespace riftwii

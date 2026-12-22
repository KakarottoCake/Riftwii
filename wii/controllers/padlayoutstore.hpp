// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "riftwii/padlayout.hpp"

namespace riftwii::wii {

// The game's layout for the stand-in's `shape` (#658 step 5,
// riftwii/padlayout.hpp): a stand-in pack's layout file (`pack_file`, a full
// path, empty for none), then the player's own over it,
// sd:/riftwii/layouts/<game ID>.txt, else <its first four characters>.txt.
// Read while the card is RiftWii's; each file used, each line skipped and
// why go to the log. `present` stays false when neither file has a section
// for the form. `sticks_swapped`: the layout's sticks trade jobs.
// `contexts`: its contexts for the form (layouts by situation, chords),
// ready for the stand-in. `gestures`: the gestures it names (part 4), by
// number - 1, each read from the pack's gestures/<name>.txt beside its
// layout file, else sd:/riftwii/gestures/<name>.txt; one that can't be used
// (no file, a mistake, a Nunchuk's motion for a form without one, past
// the gestures' memory) is left with no moments, its buttons playing none.
GcLayout LoadPadLayout(const std::string& game_id, GcShape shape, const std::string& pack_file, bool& sticks_swapped,
                       std::vector<GcLaunchContext>& contexts, std::vector<GcGesture>& gestures);
// The most a layout file and a gesture file may hold: LoadPadLayout reads
// no more, and a network pack's copy takes no bigger one from the PC.
constexpr std::size_t kPadLayoutCap = 16 * 1024;     // a few dozen lines: far more than any layout needs
constexpr std::size_t kGestureFileCap = 32 * 1024;   // 400 moments of six values
// The gestures LoadPadLayout would look for with a pack layout of
// `pack_text` (the player's own over it), by name, read quietly: what a
// network pack's copy brings from its gestures folder.
std::vector<std::string> PadLayoutGestureNames(const std::string& game_id, GcShape shape,
                                               const std::string& pack_text);

}  // namespace riftwii::wii

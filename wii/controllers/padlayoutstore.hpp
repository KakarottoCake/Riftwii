// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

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
// ready for the stand-in.
GcLayout LoadPadLayout(const std::string& game_id, GcShape shape, const std::string& pack_file, bool& sticks_swapped,
                       std::vector<GcLaunchContext>& contexts);

}  // namespace riftwii::wii

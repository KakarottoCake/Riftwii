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
// ready for the stand-in. `gestures`: the gestures it names (part 4), by
// number - 1, each read from the pack's gestures/<name>.txt beside its
// layout file, else sd:/riftwii/gestures/<name>.txt; one that can't be used
// (no file, a mistake, a Nunchuk's motion for a form without one, past
// the gestures' memory) is left with no moments, its buttons playing none.
GcLayout LoadPadLayout(const std::string& game_id, GcShape shape, const std::string& pack_file, bool& sticks_swapped,
                       std::vector<GcLaunchContext>& contexts, std::vector<GcGesture>& gestures);
// Pack files a network pack's PC no longer has (full card paths): their
// copies on the card stay (a path could be another pack's save) but aren't
// used, so a withdrawn gesture gives way to the shared one. Set by each
// launch's network copy (SyncNetworkPackages).
void SetWithdrawnPackFiles(std::vector<std::string> paths);
const std::vector<std::string>& WithdrawnPackFiles();
// The gestures LoadPadLayout would look for with the same files, by name,
// read quietly: what a network pack's copy brings from its gestures folder.
std::vector<std::string> PadLayoutGestureNames(const std::string& game_id, GcShape shape,
                                               const std::string& pack_file);

}  // namespace riftwii::wii

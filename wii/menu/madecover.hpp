// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gccore.h>

#include <string>

// Covers made up for games GameTDB has none for (or none yet): the theme's
// blank cover (skin::blankCover) with the game's name printed on it, as an
// RGB5A3 texture of kCoverWidth x kCoverHeight (riftwii/coverart.hpp), so
// every view that shows a stored cover can show one of these instead of a
// bare case. They are drawn into the frame buffer before a frame's windows
// and copied out, so the name is set in the menu's own font.
namespace riftwii::wii {

// The made-up cover for `key` (the tile's CoverName), with `title` and
// `id` printed on it, or nullptr until it is made (MakeUpCovers, at the
// start of a coming frame). An empty `id` prints none (an emulator game's
// ID is only its cover key). `textBottom` is the lower text limit in stored
// cover pixels; a view with labels over the cover reserves their row here,
// and each room for text has its own cover. GUI thread only.
const u8* MadeUpCover(const std::string& key, const std::string& title, const std::string& id,
                     int textBottom = 95);

// The made-up cover already made for `key`, whatever name and room for
// text it has, or nullptr: for a box in flight, which knows only its game.
const u8* MadeUpCoverMade(const std::string& key);

// Whether `cover` is one of the made-up covers (only the name on the
// theme's blank cover), not a picture of the game: a box's made-up back
// sets crops of real box art as screenshots, but crops of a name would
// show cut-off words.
bool IsMadeUpCover(const u8* cover);
// Draws a made-up cover as skin::DrawRgb5a3 draws a stored one, its
// corners rounded off as a stored cover's are.
void DrawMadeUpCover(const u8* cover, float x, float y, int alpha = 255, float scale = 1.0f);

// Called once a frame, before the windows draw: makes the covers asked
// for since the last frame, a few at a time.
void MakeUpCovers();

// The spine that goes with a made-up cover is this strip of the blank
// cover's columns (of its 160), stretched down the spine (gui_shelf.cpp).
constexpr int kMadeUpSpineLeft = 3;
constexpr int kMadeUpSpineRight = 15;

// The colour to write a name down that spine in: dark on a light strip,
// light on a dark one, judged from the strip itself (a theme's blank
// cover can have a dark edge round a light middle).
GXColor MadeUpSpineInk();

}  // namespace riftwii::wii

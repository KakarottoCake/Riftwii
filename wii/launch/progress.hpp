// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The progress line of the launch screen: what the launch is doing and a
// bar with its percentage, drawn straight into the framebuffer under the
// log (the GUI is stopped by then). While the game's box stands in for
// the log (Settings > Launch screen), a button on any pad shows the log:
// the stage and bar calls look at the pads now and then. Every call is a
// no-op until
// ProgressAttach, so autorun launches and tests just skip it.
namespace riftwii::wii {

// `xfb` is the YUYV frame on screen, `fb_width` x `fb_height`; the line
// takes x..x+width, y..y+32 (the label row, then the bar).
void ProgressAttach(void* xfb, int fb_width, int fb_height, int x, int y, int width);
// A launch screen without the menu, for a start that carries on a game
// the player already saw start from the menu (a GameCube game switching
// to another program on its disc, a Wii game's own Reset): the theme's
// band with `doing` and the game's `title`, a card with the progress
// line on it, and `hint` under it, all in the theme's colours on the
// whole framebuffer. The log is held behind the card until a button or a
// failure shows it (console.hpp), as with the game's box on the menu's
// launch screen; `show_log` (Settings > Launch screen showing the log)
// prints it on the card from the start, and leaves the hint out. Each text is UTF-8 in the player's language, with its
// English drawn instead when the console font lacks its letters (the
// game's ID for its name).
// The log is on screen (a failure): ProgressLaunchScreen's hint goes.
void ProgressLogShown();
void ProgressLaunchScreen(void* xfb, int fb_width, int fb_height, const char* doing, const char* doing_english,
                          const char* title, const char* title_fallback, const char* hint, const char* hint_english,
                          bool show_log);

// A new stage at `percent` (0-100). The bar never goes back.
void ProgressStage(const char* stage, int percent);
// The same with `stage` in the player's language (tr), drawn when the
// console font has its letters, else `english` (as ProgressNote does).
void ProgressStage(const char* stage, const char* english, int percent);
// Progress within the current stage: `done` of `total` maps onto
// from..to percent.
void ProgressWithin(unsigned long long done, unsigned long long total, int from, int to);

// One line for the player just above the progress line, while the game's
// box stands in for the log: something the launch decided that the menu
// couldn't show (a pack taking over the controls). `note` is the player's
// language (tr), drawn when the console font has its letters (Latin ones,
// accents included: the font is the PC's code page 437); otherwise, as for
// Japanese or Korean, `english`. Cut to the line's width. Nothing while
// the log is on screen: the log's own line says it there.
void ProgressNote(const char* note, const char* english);

}  // namespace riftwii::wii

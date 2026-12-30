// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace riftwii::wii {

// Switches the display to libogc's text console (a fresh framebuffer)
// and mirrors it to a USB Gecko in slot B when one answers (with
// Settings > USB Gecko log on, the log's own copy of stdout stays).
// Safe to call after the libwiigui renderer has been stopped.
void ConsoleStart(bool video_initialised);
#ifdef RIFTWII_TEST_BUILD
// The next ConsoleStart draws there and allocates nothing: a framebuffer's size, 32-byte aligned.
void ConsoleUsePicture(void* picture);
// Before that memory goes: the screen black, and text written nowhere until a console starts,
// as before the first one. Does nothing when no picture was given.
void ConsoleLeavePicture();
#endif
// The framebuffer ConsoleStart put on screen and its size; false before
// it ran.
bool ConsoleFramebuffer(void*& xfb, int& fb_width, int& fb_height);

// Starts the console in a window of the picture already on screen (the
// menu's launch frame): `xfb` is that YUYV framebuffer, `fb_width` x
// `fb_height`; the text goes into x, y, width, height, in the active
// theme's ink and card colours. The rounded panel around it stays intact.
void ConsoleStartInFrame(void* xfb, int fb_width, int fb_height, int x, int y, int width, int height);

// The launch screen with the game's box on its card instead of the log
// (Settings > Launch screen): remembers where the log would go, without
// touching the screen; its lines are kept meanwhile (LogKeepScreen).
void ConsoleDeferInFrame(void* xfb, int fb_width, int fb_height, int x, int y, int width, int height);
// Shows a deferred log now, over the box: on a button, or before the
// player is asked anything (WaitForChoice and WaitForExit call it).
// Does nothing when the log is on screen already.
void ConsoleRevealDeferred();
// The crash screen's way: the deferred window as a console, with no
// allocation and no log lock (the crash may be inside malloc, or the
// log's saver stuck on a hung card holding it). The held lines stay
// held; the crash report is printed next. Does nothing when the log is
// on screen already.
void ConsoleRevealForCrash();
// Whether the log is held back behind the box now.
bool ConsoleDeferred();
// Called when a deferred log comes out, by either reveal above, so a
// screen can take away a line that talked about the hidden log. It must
// not allocate (the crash screen's reveal calls it). nullptr for none.
void ConsoleOnReveal(void (*on_reveal)());

// Blocks until RESET, or HOME/Start on any pad, then returns. The
// GameCube adapter's ports count as pads (GcAdapterScreenStart).
void WaitForExit();

// After a failed launch or a crash: A (any pad) or RESET means start
// RiftWii again, HOME (Start on a GameCube pad) means leave it. Gives up
// after `timeout_seconds` (0: never) with Restart. `adapter`: the
// GameCube adapter's ports count as pads too (not after a crash, which
// may have left the heap or the driver damaged).
enum class ExitChoice { Restart, Leave };
ExitChoice WaitForChoice(int timeout_seconds, bool adapter = true);

}  // namespace riftwii::wii

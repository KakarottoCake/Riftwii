// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once


#include "riftwii/launch.hpp"

// The shape a Wii U shows the picture of its Wii side in: 4:3 with bars at
// the sides, or stretched across a 16:9 TV. An original Wii has no such
// switch (the TV decides there), so everything here leaves it alone.
namespace riftwii::wii {

// Whether this console has the switch: a Wii U.
bool TvShapeSwitchable();

// For RiftWii's menu, at its start and when its settings change: 4:3 or 16:9
// as Settings' Widescreen menu says, whose Automatic is the console's own
// TV setting (Wii Settings > Screen). It also undoes the last game's shape.
void TvShapeForMenu();

// The shape for what starts next; TvShape::Console is the console's own
// setting. Call it before the launch's first IOS reload. The TV keeps the
// menu's shape until TvShapeSwitchNow, so the launch screen never changes
// shape, and a launch that fails or is called off has nothing to undo.
void SetTvShape(TvShape shape);

// The last step before anything but RiftWii runs: another program, a title
// the system starts, the Wii Menu. The TV gets the shape set above, and IOS is
// put back as it was. Every such way out calls it. The others: a game RiftWii
// starts itself (TvShapeGameStarts), std::exit, which does its part on its own,
// and a restart of RiftWii (TvShapePutIosBack).
void TvShapeLeave();

// Switches the TV to that shape, if it has another. Only TvShapeLeave and
// TvShapeGameStarts do it at the right moment; reload_ios does it before a
// reload that can't keep the hardware access this needs.
void TvShapeSwitchNow();
bool TvShapeSwitchWaits();

// SetTvShape for a GameCube game (riftwii::gc_tv_shape).
void SetTvShapeForGcGame(TvShape shape);

// SetTvShape for a Wii game or channel, from the launch's Aspect ratio
// (boot.hpp's LaunchExtras, set by PrepareLaunchExtras). `told`: false for
// a channel the system starts itself, which never hears of the choice and
// so keeps the console's own shape.
void SetTvShapeForWiiGame(bool told = true);

// For an IOS reload (reload_ios): whether the next IOS is to keep the
// hardware access, so that RiftWii can still set the picture under it. Yes
// for the menu's own reloads (a menu on a cIOS sends the game's shape from
// there). For a launch's, only with a shape still to switch to, or a menu in
// another shape than the console's to come back to, and not for a GameCube
// game.
bool TvShapeWantsAccess();

// It was kept only for that: TvShapeGameStarts ends it.
void TvShapeAccessKept();

// After every reload that worked (reload_ios): what a launch changed in the
// old IOS's ES to keep the access is gone with it, and the new one's is
// changed the same way. TvShapePutIosBack undoes it: a title that IOS starts
// next is not to have the access. TvShapeGameStarts does that too.
void TvShapeIosReloaded();
void TvShapePutIosBack();
#ifdef RIFTWII_TEST_BUILD
// What std::exit does for the shape and the ES, for a way out without it (crash.cpp).
void TvShapeRestoreForCrash();
#endif

// The game starts now, and nothing can fail any more: the TV gets its shape,
// and the hardware access kept for that ends, so the game runs without it, as
// it does otherwise.
void TvShapeGameStarts();

// Writes what TvShapeGameStarts will do to the log, which ends before it.
void TvShapeLogNext();

// Whether the TV shows the picture at 16:9: the shape it was last given, else
// the console's setting. TvWillShowWide: once what starts next runs.
bool TvShowsWide();
bool TvWillShowWide();

// Whether `shape` is 16:9 on this console.
bool TvShapeIsWide(TvShape shape);

// Whether the shape can be changed now.
bool TvShapeCanChange();

}  // namespace riftwii::wii

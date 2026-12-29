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

// For the game started next. Call it before the launch's first IOS reload,
// which can end the hardware access this needs. TvShape::Console gives the
// console's own setting.
void SetTvShape(TvShape shape);

// SetTvShape for a GameCube game (riftwii::gc_tv_shape).
void SetTvShapeForGcGame(TvShape shape);

// SetTvShape for a Wii game or channel, from the launch's Aspect ratio
// (boot.hpp's LaunchExtras, set by PrepareLaunchExtras). `told`: false for
// a channel the system starts itself, which never hears of the choice and
// so keeps the console's own shape.
void SetTvShapeForWiiGame(bool told = true);
// The shape it sets.
TvShape TvShapeOfWiiGame(bool told = true);

// For an IOS reload (reload_ios): whether the next IOS is to keep the
// hardware access, so that RiftWii can still set the picture under it. Yes
// for the menu's own reloads (a menu on a cIOS sends the game's shape from
// there). For a launch's, only with the picture in another shape than the
// console's, to put it back when the launch is cancelled or fails, and not
// for a GameCube game.
bool TvShapeWantsAccess();

// It was kept only for that: TvShapeEndAccess ends it.
void TvShapeAccessKept();

// After a reload that kept it (reload_ios), under the new IOS: during a
// launch its ES would end the access as it identifies the game's disc, and
// a game that fails or is called off after that left the menu in the game's
// shape. ES is told not to, until TvShapePutIosBack: a title it starts next
// is not to have the access. TvShapeEndAccess does that too.
void TvShapeKeepAccessForLaunch();
void TvShapePutIosBack();

// The game starts now: ends the hardware access kept for the picture, so
// the game runs without it, as it does otherwise.
void TvShapeEndAccess();

// Whether the TV shows the picture at 16:9: the shape set above, else the
// console's setting.
bool TvShowsWide();
// The same once `shape` is set, and whether it can be set now.
bool TvShapeIsWide(TvShape shape);
bool TvShapeCanChange();

}  // namespace riftwii::wii

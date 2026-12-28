// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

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

// Before an IOS reload (reload_ios): with the picture in another shape than
// the console's, the next IOS keeps the hardware access, so that RiftWii can
// put it back later (a launch cancelled or failed, a menu in 4:3 on a cIOS).
// Not for a GameCube game. Called once the reload is sure to be tried: it
// changes the running IOS.
void TvShapeKeepAccess();

// The running IOS refused that reload and stays: what TvShapeKeepAccess
// changed in it is put back, so a title it starts next doesn't get the
// hardware access.
void TvShapeReloadRefused();

// What became of that over the reload, as a clause for its log line ("");
// empty when nothing was kept.
std::string TvShapeAccessNote();

// The game starts now: ends the hardware access TvShapeKeepAccess kept, so
// the game runs without it, as it does otherwise.
void TvShapeEndAccess();

// Whether the TV shows the picture at 16:9: the shape set above, else the
// console's setting.
bool TvShowsWide();

}  // namespace riftwii::wii

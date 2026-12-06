// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "riftwii/netshare.hpp"

// Starting a game streamed from a network share (issue #699,
// docs/NETSHARES.md). The menu lists the games wii/online/netshares.hpp
// finds and calls these; the launch itself (the connection the in-game
// runtime reads through) is here.
namespace riftwii::wii {

// Whether `game` can be started from its share, and if not, why in the
// menu's plain words (RVZ games only for now: ISO and WBFS need the
// runtime to decrypt the disc, which it does not yet).
bool NetShareGameLaunchable(const netshare::Game& game, std::string& why);

// Starts `game`. Returns only on failure, with the reason in `error`.
bool LaunchNetShareGame(const netshare::Game& game, std::string& error);

}  // namespace riftwii::wii

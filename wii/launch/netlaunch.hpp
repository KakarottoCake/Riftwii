// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "frontend.hpp"
#include "riftwii/netshare.hpp"

// Starting a game streamed from a network share (issue #699,
// docs/NETSHARES.md). The menu lists the games wii/online/netshares.hpp
// finds and calls these; the launch itself (the connection the in-game
// runtime reads through) is here.
namespace riftwii::wii {

// Opens `game` over the network (its headers and what check_rvz says) and
// makes it the menu's selected game, with no packs: the menu then leaves
// with MENU_LAUNCH and wii/main.cpp starts it as any other game
// (SelectedSource). False, with the reason in `error`, leaves the selection
// as it was.
bool SelectNetShareGame(FrontendState& state, const netshare::Game& game, std::string& error);

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netlaunch.hpp"

namespace riftwii::wii {

bool NetShareGameLaunchable(const netshare::Game& game, std::string& why) {
    if (game.format != netshare::Format::Rvz) {
        why = "Only RVZ games can be played from a network share for now.";
        return false;
    }
    why.clear();
    return true;
}

bool LaunchNetShareGame(const netshare::Game& game, std::string& error) {
    if (!NetShareGameLaunchable(game, error)) return false;
    error = "Starting games from a network share is not finished yet.";
    return false;
}

}  // namespace riftwii::wii

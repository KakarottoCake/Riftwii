// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netlaunch.hpp"

#include "launchrun.hpp"
#include "log.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {

bool NetShareGameLaunchable(const netshare::Game& game, std::string& why) {
    if (game.format != netshare::Format::Rvz) {
        why = "Only RVZ games can be played from a network share for now.";
        return false;
    }
    why.clear();
    return true;
}

// The game goes the way of an RVZ on the SD card (its stub and group table
// are made there), with its image read over the network: by the loader
// through its own connection, by the runtime in the game through a second
// one the loader opens and hands over.
bool LaunchNetShareGame(const netshare::Game& game, std::string& error) {
    if (!NetShareGameLaunchable(game, error)) return false;
    logf("Network share: starting %s from %s\n", game.path.c_str(), game.share.label().c_str());
    LaunchSource source;
    source.kind = LaunchSource::Kind::Sd;
    if (!open_share_game(game, source.game, error)) {
        logf("Network share: %s cannot be started (%s)\n", game.path.c_str(), error.c_str());
        return false;
    }
    logf("Network share: %s \"%s\"\n", source.game.id.c_str(), source.game.title.c_str());
    return RunLaunch({}, error, source, "nand", source.game.id);
}

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netlaunch.hpp"

#include "log.hpp"
#include "textfile.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {

// Every format a share lists: RVZ, and an ISO or WBFS, which the runtime
// decrypts as it reads (docs/NETSHARES.md). GameCube games are refused by
// the game page (netshare::Game::gamecube).
bool NetShareGameLaunchable(const netshare::Game& game, std::string& why) {
    (void)game;
    why.clear();
    return true;
}

// The game goes the way of an RVZ on the SD card (its stub and group table
// are made there), with its image read over the network: by the loader
// through its own connection, by the runtime in the game through a second
// one the loader opens and hands over. An ISO or WBFS is read the same way,
// one encrypted cluster at a time.
bool SelectNetShareGame(FrontendState& state, const netshare::Game& game, std::string& error) {
    if (!NetShareGameLaunchable(game, error)) return false;
    logf("Network share: opening %s on %s\n", game.path.c_str(), game.share.label().c_str());
    ImageGame opened;
    if (!open_share_game(game, opened, error)) {
        // The reason (the share's address, the server's error) stays in the
        // log; the player gets a sentence the menu has translations for.
        logf("Network share: %s cannot be started (%s)\n", game.path.c_str(), error.c_str());
        error = "The game could not be read from the network share. Check that the computer sharing it is on, then try again. See session.log for details.";
        return false;
    }
    // Home showed the game (and checked its parental rating and RVZ warning)
    // by what the scan read. A file replaced since then is another game, or
    // the same one with other warnings: started as it is, it would skip
    // both. The test command's game has no scan behind it (no ID).
    const bool same_game = opened.id == game.id;
    const bool same_warnings = opened.rvz_support == game.rvz_support && opened.rvz_reasons == game.rvz_reasons;
    if (!game.id.empty() && (!same_game || !same_warnings)) {
        logf("Network share: %s changed since Home listed it (%s, now %s%s); not started\n", game.path.c_str(),
             game.id.c_str(), opened.id.c_str(), same_game ? ", with other RVZ warnings" : "");
        error = "The game's file on the network share has changed since Home listed it. Restart RiftWii so Home finds it again.";
        return false;
    }
    // No packs, profile or compiled mods from a game picked before: a
    // network game starts as it is (packs for it are later work).
    state.profile_key.clear();
    state.profile_name.clear();
    state.has_compiled = false;
    state.compiled = CompiledMod{};
    state.model = LaunchModel{};
    state.launch_warning.clear();
    state.warning_shown = false;
    state.rvz_note_hideable = false;
    state.use_usb = false;
    state.use_sd = false;
    state.use_channel = false;
    state.use_share = true;
    state.share_game = std::move(opened);
    const ImageGame& picked = state.share_game;
    state.game_id = picked.id;
    state.disc_title = picked.title;
    state.disc_status = "Network share: " + (picked.display.empty() ? picked.title : picked.display) + "  (" +
                        picked.id + ")";
    state.game_revision = picked.revision;
    state.game_disc_number = picked.disc_number;
    state.choices_path = std::string(kChoicesDir) + "/" + picked.id + ".txt";
    // The game's saved settings (video mode, language, aspect, ...), as its
    // page on the SD card or a USB drive restores them. Packs are not
    // offered for a network game yet, so the model holds none to tick.
    std::string choices;
    if (ReadReplacedFile(state.choices_path, choices)) {
        state.model.restore(choices);
        logf("Network share: %s's saved settings restored from %s\n", picked.id.c_str(),
             state.choices_path.c_str());
    }
    logf("Network share: %s \"%s\" selected\n", picked.id.c_str(), picked.title.c_str());
    error.clear();
    return true;
}

}  // namespace riftwii::wii

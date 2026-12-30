// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

// For the request that a game's own Reset leaves (wii/menu/gameextras.cpp, RestartArguments).
namespace riftwii {

// A pack by the name a launch file gives it: the file's name when it is in
// sd:/riivolution (shorter, and the launch has to fit in one sector), else
// its whole path. A bare name always means sd:/riivolution, as it did
// before a pack folder could be chosen (headless.cpp looks there first), so
// a pack of the same name in the chosen folder is named by its path.
inline std::string pack_name_for_request(const std::string& path) {
    constexpr const char* kFolder = "sd:/riivolution/";
    const std::size_t folder = std::char_traits<char>::length(kFolder);
    if (path.compare(0, folder, kFolder) == 0 && path.find('/', folder) == std::string::npos) {
        return path.substr(folder);
    }
    return path;
}

// For a start without the menu, which has no list of games: the one that was picked is the
// only one on its drive's list, or the request would name a disc. What only reads
// need stays out, as the list lives as long as the launch.
template <typename State, typename Image>
void pick_only_image(State& state, const Image& game, bool usb) {
    state.use_usb = usb;
    state.use_sd = !usb;
    Image listed;
    listed.device = game.device;
    listed.path = game.path;
    listed.id = game.id;
    listed.title = game.title;
    listed.format = game.format;
    auto& games = usb ? state.usb_catalog.games : state.sd_catalog.games;
    games.clear();
    games.push_back(listed);
    (usb ? state.usb_index : state.sd_index) = 0;
}

// All that autorun's `launch` sets for a game that is not on a disc. One on a network share
// has no path that a request could name.
template <typename State, typename Image>
void set_up_image_launch(State& state, const Image& game, bool usb, const std::string& choices_dir) {
    state.use_usb = usb;
    state.use_sd = !usb;
    if (!game.share) pick_only_image(state, game, usb);
    state.game_id = game.id;
    state.disc_title = game.title;
    state.game_revision = game.revision;
    state.game_disc_number = game.disc_number;
    state.disc_status = std::string(usb ? "USB: " : "SD: ") + game.id + "  " + game.title;
    state.choices_path = choices_dir + "/" + game.id + ".txt";
}

}  // namespace riftwii

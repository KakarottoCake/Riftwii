// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Lines of RestartArguments (gameextras.cpp): `h`, the launch with the same choices as `state`,
// for a game from the disc or a drive. A file of their own as the host tests run them too, with
// a state that needs no Wii (tests/iospiece_tests.cpp).
    HeadlessLaunch h;
    h.game = state.game_id;
    h.reset = true;
    // Code builds started with RiftWii's extras (the menu's answer, #386)
    // come back with them, whatever settings.txt says.
    h.code_build_extras = !extras.code_builds.empty();
    h.code_build_crash_logs = !extras.code_builds.empty() && extras.code_build_crash_logs;
    const ImageGame* image = nullptr;
    if (state.use_usb && state.usb_index < state.usb_catalog.games.size()) {
        h.from = "usb";
        image = &state.usb_catalog.games[state.usb_index];
    } else if (state.use_sd && state.sd_index < state.sd_catalog.games.size()) {
        h.from = "sd";
        image = &state.sd_catalog.games[state.sd_index];
    } else {
        h.from = "disc";
    }
    if (image != nullptr && (image->path.compare(0, 4, "sd:/") == 0 || riftwii::is_usb_path(image->path))) {
        h.path = image->path;
    }
    const std::string folder = std::string(kChoicesDir) + "/";
    if (state.choices_path.compare(0, folder.size(), folder) == 0) h.choices = state.choices_path.substr(folder.size());
    h.packs_given = true;
    for (const LaunchPackage& p : state.model.packages) {
        if (!p.enabled) continue;
        if (p.code_build()) h.code_builds.push_back(p.path);
        else h.xmls.push_back(pack_name_for_request(p.path));
    }
    // Only the settings a launch file has keys for; the rest come back from
    // the choices file (the model restores the game's own settings from it).
    const GameSettings& game = state.model.game;
    h.settings.video_mode = game.video_mode;
    h.settings.video_width = game.video_width;
    h.settings.deflicker = game.deflicker;
    h.settings.borders = game.borders;
    h.settings.language = game.language;
    h.settings.cios = game.cios;
    h.settings.server = game.server;

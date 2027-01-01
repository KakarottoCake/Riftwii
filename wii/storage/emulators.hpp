// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "homebrew.hpp"
#include "riftwii/emulatorfile.hpp"
#include "riftwii/sha256.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii::wii {

inline std::string digest_key(const std::string& text) {
    const auto digest = sha256(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return hex_bytes(digest.data(), digest.size());
}

struct EmulatorAddon {
    EmulatorFile file;
    std::string folder;
    // Empty for app manifests, which keep their existing folder-based keys.
    std::string plugin_identity;
    // The text it was read from and that file's folder, kept for the saved
    // list (riftwii/homelist.hpp): restore_emulator reads it again from there.
    std::string description, description_folder;
};

struct EmulatorGame {
    std::size_t emulator = 0;
    std::string path, name, key;
};

struct EmulatorCatalog {
    std::vector<EmulatorAddon> addons;
    std::vector<EmulatorGame> games;
    // A folder that is there could not be read, so games may be missing.
    bool unread = false;
};

// Called by the drive scan once both volumes have been mounted. The menu
// receives a finished snapshot, never a list being changed on that thread.
void ScanEmulators(EmulatorCatalog& out, bool (*stop)() = nullptr);
// An emulator of the saved list, without reading a drive. `program`: the
// DOL its plugin file was found to start, which must be one of those that
// file names. False when it can't be used.
bool restore_emulator(EmulatorCatalog& out, bool wiiflow, const std::string& description, const std::string& folder,
                      const std::string& program);
// One of the games of `out.addons[emulator]`. False without the memory.
bool add_emulator_game(EmulatorCatalog& out, std::size_t emulator, const std::string& path);
// Whether a game Home lists is still where it was: the list may be the one
// saved at an earlier start.
bool emulator_game_present(const EmulatorGame& game);
EmulatorValues LoadEmulatorValues(const EmulatorAddon& addon, const std::string& game = "");
bool SaveEmulatorValues(const EmulatorAddon& addon, const std::string& game, const EmulatorValues& values);
bool PrepareEmulatorApp(const EmulatorAddon& addon, const EmulatorGame& game,
                        const EmulatorValues& values, HomebrewApp& app, std::string& error);

}  // namespace riftwii::wii

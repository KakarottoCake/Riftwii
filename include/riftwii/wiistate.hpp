// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/gxpatches.hpp"
#include "riftwii/offlinegames.hpp"

namespace riftwii {

// Include the length so moving a boundary between two inputs changes the result.
struct WiiStateFingerprint {
    std::uint32_t sum = 2166136261u;

    void bytes(const void* data, std::size_t length) {
        const auto* p = static_cast<const std::uint8_t*>(data);
        sum = (sum ^ static_cast<std::uint32_t>(length)) * 16777619u;
        for (std::size_t i = 0; i < length; ++i) sum = (sum ^ p[i]) * 16777619u;
    }

    template<class T> void field(const T& value) { bytes(&value, sizeof(value)); }
    template<class T> void list(const T& values) {
        bytes(values.data(), values.size() * sizeof(typename T::value_type));
    }
};

struct WiiStateOptions {
    bool enabled = false;
    bool riftplay = false;
    bool lan = false;
    bool code_build = false;
    bool cheats = false;
    bool channel = false;
    bool virtual_sd = false;
    bool card_busy = false;
    bool game_card = false;
};

// A null reason permits looking for the hooks. The installer must still
// check the actual arena, available jumps and all the game's entry points.
inline const char* wii_state_refusal(const std::string& id, const WiiStateOptions& options) {
    if (!options.enabled) return "Wii save states are off.";
    if (options.riftplay || options.lan) return "Wii save states are unavailable during network play.";
    if (options.cheats) return "Wii save states do not work together with cheats.";
    if (options.channel) return "Wii save states are unavailable for channels.";
    if (options.code_build) return "Wii save states are unavailable for code builds.";
    if (options.virtual_sd) return "Wii save states need the physical SD card to themselves.";
    if (options.card_busy) return "Another part of the game needs the SD card.";
    if (options.game_card) return "The game uses the SD card itself.";
    if (!game_has_no_online(id)) return "The game may support online play.";
    if (game_keeps_mem2_bottom(id) || game_runs_no_mem2_code(id))
        return "The game cannot keep the save state code at the bottom of MEM2.";
    if (game_clears_mem1_top(id)) return "The game clears the space for the save state jumps.";
    return nullptr;
}

}  // namespace riftwii

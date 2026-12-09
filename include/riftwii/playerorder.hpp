// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2008 Hector Martin (libogc conf_pads interface)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>

namespace riftwii {

using PlayerAddress = std::array<std::uint8_t, 6>;
using PlayerOrder = std::array<PlayerAddress, 4>;

struct PlayerDevice {
    PlayerAddress address{};
    std::array<char, 64> name{};
};

// BT.DINF's public conf_pads layout. Byte-only fields keep this usable on
// the host without libogc headers; the Wii adapter checks its size too.
struct PlayerDevices {
    std::uint8_t registered_count = 0;
    std::array<PlayerDevice, 10> registered{};
    std::array<PlayerDevice, 4> active{};
    PlayerDevice balance_board{};
    PlayerDevice unknown{};
};
static_assert(sizeof(PlayerDevices) == 1121, "Unexpected controller-list layout");

enum class PlayerOrderResult { Invalid, Unchanged, Changed };

bool player_address_empty(const PlayerAddress& address);
bool player_order_contains(const PlayerOrder& order, const PlayerAddress& address);
void assign_player(PlayerOrder& order, unsigned player, const PlayerAddress& address);
// Empties every player whose controller is not in the Wii's paired list
// (unpaired since it was chosen, or connected for this session only).
void drop_unpaired_players(const PlayerDevices& devices, PlayerOrder& order);

// Invalid input leaves output identical to input. Only active[] can change.
// A player slot naming a controller that is no longer paired is stale, not
// invalid: its slot follows the order (emptied, or given to a paired one).
// Names travel with their existing entry, including bytes after its terminator.
PlayerOrderResult reorder_players(const PlayerDevices& input, const PlayerOrder& order,
                                 PlayerDevices& output);

}  // namespace riftwii

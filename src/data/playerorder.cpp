// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/playerorder.hpp"

#include <cstring>

namespace riftwii {

bool player_address_empty(const PlayerAddress& address) {
    return address == PlayerAddress{};
}

bool player_order_contains(const PlayerOrder& order, const PlayerAddress& address) {
    if (player_address_empty(address)) return false;
    for (const auto& assigned : order) {
        if (assigned == address) return true;
    }
    return false;
}

void assign_player(PlayerOrder& order, unsigned player, const PlayerAddress& address) {
    if (player >= order.size() || player_address_empty(address)) return;
    for (auto& assigned : order) {
        if (assigned == address) assigned = {};
    }
    order[player] = address;
}

void drop_unpaired_players(const PlayerDevices& devices, PlayerOrder& order) {
    const unsigned count = devices.registered_count < devices.registered.size()
                               ? devices.registered_count
                               : static_cast<unsigned>(devices.registered.size());
    for (auto& assigned : order) {
        if (player_address_empty(assigned)) continue;
        bool paired = false;
        for (unsigned i = 0; i < count; ++i) {
            if (devices.registered[i].address == assigned) paired = true;
        }
        if (!paired) assigned = {};
    }
}

PlayerOrderResult reorder_players(const PlayerDevices& input, const PlayerOrder& order,
                                 PlayerDevices& output) {
    output = input;
    if (input.registered_count > input.registered.size()) return PlayerOrderResult::Invalid;

    // Refuse ambiguous or damaged pairing lists before constructing any change.
    for (unsigned i = 0; i < input.registered_count; ++i) {
        const auto& device = input.registered[i];
        if (player_address_empty(device.address)) return PlayerOrderResult::Invalid;
        for (unsigned earlier = 0; earlier < i; ++earlier) {
            if (input.registered[earlier].address == device.address) return PlayerOrderResult::Invalid;
        }
    }

    for (unsigned i = 0; i < input.active.size(); ++i) {
        const auto& address = input.active[i].address;
        if (player_address_empty(address)) continue;
        // A player slot can still name a controller that is no longer
        // paired (the list went from 8 pairings to 7 on a tester's Wii U,
        // and every later open said to pair with SYNC first). It is
        // stale, not damage: the new order can't name it (it must be
        // registered, below), so the slot it held is emptied or given to
        // a paired controller.
        for (unsigned earlier = 0; earlier < i; ++earlier) {
            if (input.active[earlier].address == address) return PlayerOrderResult::Invalid;
        }
    }

    std::array<PlayerDevice, 4> active{};
    for (unsigned player = 0; player < order.size(); ++player) {
        const auto& address = order[player];
        if (player_address_empty(address)) {
            if (player_address_empty(input.active[player].address)) active[player] = input.active[player];
            continue;
        }
        for (unsigned earlier = 0; earlier < player; ++earlier) {
            if (order[earlier] == address) return PlayerOrderResult::Invalid;
        }
        const PlayerDevice* registered = nullptr;
        for (unsigned i = 0; i < input.registered_count; ++i) {
            if (input.registered[i].address == address) registered = &input.registered[i];
        }
        if (registered == nullptr) return PlayerOrderResult::Invalid;

        active[player] = *registered;
        // Keep the original active record when present. libogc may have
        // changed only its address, leaving name bytes from an older entry.
        bool found = false;
        for (const auto& previous : input.active) {
            if (previous.address != address) continue;
            if (found) return PlayerOrderResult::Invalid;
            active[player] = previous;
            found = true;
        }
    }

    if (std::memcmp(active.data(), input.active.data(), sizeof(active)) == 0)
        return PlayerOrderResult::Unchanged;
    output.active = active;
    return PlayerOrderResult::Changed;
}

}  // namespace riftwii

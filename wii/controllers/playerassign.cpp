// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "playerassign.hpp"

#include <ogc/conf.h>
#include <ogc/irq.h>

#include <cstring>
#include <cstddef>
#include <type_traits>

#include "d2xnandemu.hpp"
#include "ios_reload.hpp"
#include "log.hpp"
#include "wpadqueue.hpp"

namespace riftwii::wii {
namespace {

PlayerOrder g_order{};
bool g_chosen = false;

static_assert(sizeof(PlayerDevices) == sizeof(conf_pads), "BT.DINF layout changed");
static_assert(std::is_trivially_copyable<PlayerDevices>::value, "Controller records must be byte-copyable");
static_assert(offsetof(PlayerDevices, active) == offsetof(conf_pads, active), "BT.DINF offset changed");

}  // namespace

bool ReadPlayerDevices(PlayerDevices& devices) {
    conf_pads pads{};
    // While the screen is open, pairing callbacks can update the CONF
    // cache. Take one coherent snapshot; shutdown has stopped them at launch.
    const u32 level = IRQ_Disable();
    const bool expected = CONF_GetType("BT.DINF") == CONF_BIGARRAY &&
                          CONF_GetLength("BT.DINF") == static_cast<s32>(sizeof(pads));
    const s32 read = expected ? CONF_GetPadDevices(&pads) : CONF_EBADVALUE;
    IRQ_Restore(level);
    if (read < 0) return false;
    std::memcpy(static_cast<void*>(&devices), &pads, sizeof(devices));
    return devices.registered_count <= devices.registered.size();
}

PlayerOrder CurrentPlayerOrder() {
    PlayerOrder order{};
    if (g_chosen) {
        order = g_order;
    } else {
        for (unsigned channel = 0; channel < order.size(); ++channel)
            WpadReadAddress(channel, order[channel]);
    }
    // A controller unpaired since it was chosen, or one connected for this
    // session only, can't be given a number: leave its player empty rather
    // than refuse the whole screen. The stored order forgets it too, so the
    // save at launch doesn't refuse it either.
    PlayerDevices devices{};
    if (ReadPlayerDevices(devices)) {
        drop_unpaired_players(devices, order);
        if (g_chosen) g_order = order;
    }
    return order;
}

void ChoosePlayerOrder(const PlayerOrder& order) {
    g_order = order;
    g_chosen = true;
}

void SavePlayerOrderAfterShutdown() {
    if (!g_chosen) return;
    if (!wii_remotes_released()) {
        logf("Player numbers were not saved because the menu's Bluetooth controllers are still running.\n");
        return;
    }
    if (running_in_dolphin()) {
        logf("Player numbers were not saved because Dolphin replaces the Bluetooth controller list.\n");
        return;
    }
    // libogc's settings cache was read from the Wii's own NAND when RiftWii
    // started, and saving writes all of it back. With the whole NAND
    // emulated, that would land on the emulated NAND and replace its own
    // settings with the Wii's. A game's own paths only (its saves) leave
    // /shared2 on the real NAND, where the save belongs.
    if (d2x_whole_nand_emulated()) {
        logf("Player numbers were not saved because this game runs on an emulated NAND, which has its own "
             "controller list.\n");
        return;
    }
    PlayerDevices before{}, after{};
    if (!ReadPlayerDevices(before)) {
        logf("Player numbers were not saved because the paired controller list could not be read.\n");
        return;
    }
    drop_unpaired_players(before, g_order);
    const auto result = reorder_players(before, g_order, after);
    if (result == PlayerOrderResult::Invalid) {
        logf("Player numbers were not saved because the controller list is unexpected or a chosen controller is not registered.\n");
        return;
    }
    if (result == PlayerOrderResult::Unchanged) return;
    conf_pads pads{};
    std::memcpy(&pads, &after, sizeof(pads));
    const s32 set = CONF_SetPadDevices(&pads);
    const s32 saved = set < 0 ? set : CONF_SaveChanges();
    if (saved < 0) {
        // A failed save must not leave our change in libogc's cache for a
        // later unrelated settings save to publish without another attempt.
        std::memcpy(&pads, &before, sizeof(pads));
        CONF_SetPadDevices(&pads);
        logf("Player numbers could not be saved to the Wii's settings (error %d).\n", saved);
        return;
    }
    for (unsigned player = 0; player < g_order.size(); ++player) {
        const auto& address = g_order[player];
        if (player_address_empty(address)) {
            logf("Player %u was left empty in the Wii's saved controller order.\n", player + 1);
        } else {
            logf("Player %u was saved for controller %02x:%02x:%02x:%02x:%02x:%02x.\n", player + 1,
                 address[5], address[4], address[3], address[2], address[1], address[0]);
        }
    }
}

}  // namespace riftwii::wii

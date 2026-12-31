// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/playerorder.hpp"

namespace riftwii::wii {

bool ReadPlayerDevices(PlayerDevices& devices);
PlayerOrder CurrentPlayerOrder();
void ChoosePlayerOrder(const PlayerOrder& order);
// Called only after WPAD_Shutdown has joined libogc's background saver.
void SavePlayerOrderAfterShutdown();

}  // namespace riftwii::wii

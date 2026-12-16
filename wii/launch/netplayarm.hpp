// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Whether sd:/riftwii/netplay.txt may steer the next launch. The Netplay
// room (plugins/netplay) writes the file and arms it just before the game
// starts; a file left on the card by an earlier session is ignored, so a
// later plain launch never turns into netplay by surprise. The test build's
// autorun arms it too, because the Dolphin harness places the file itself.
namespace riftwii::wii {

void ArmNetplay();
bool NetplayArmed();
// One log line when a launch finds the file but nothing armed it.
bool NetplayFileUsable(const char* path);

}  // namespace riftwii::wii

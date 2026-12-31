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
void DisarmNetplay();
bool NetplayArmed();
// Whether this launch plays netplay: the file is there and armed. The arm
// is used up here, so only the launch right after the room can use it.
// One log line when a launch finds the file but nothing armed it.
enum class NetplayFileStatus {
    Off,          // not armed (a stale file is ignored)
    Usable,       // armed and the file is there: read its settings
    Unavailable,  // armed but the file cannot be read: refuse this launch
};
NetplayFileStatus NetplayFileUsable(const char* path);

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netplayarm.hpp"

#include <sys/stat.h>

#include "log.hpp"

namespace riftwii::wii {

static bool netplay_armed = false;

void ArmNetplay() { netplay_armed = true; }

void DisarmNetplay() { netplay_armed = false; }

bool NetplayArmed() { return netplay_armed; }

bool NetplayFileUsable(const char* path) {
    struct stat info;
    if (stat(path, &info) != 0) return false;
    if (netplay_armed) {
        netplay_armed = false;
        return true;
    }
    logf("Netplay: %s is on the card but this launch did not come from the Netplay room, so the game starts "
         "without netplay.\n", path);
    return false;
}

}  // namespace riftwii::wii

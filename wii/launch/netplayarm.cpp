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

NetplayFileStatus NetplayFileUsable(const char* path) {
    const bool armed = netplay_armed;
    netplay_armed = false;
    struct stat info;
    if (stat(path, &info) != 0) {
        if (armed) {
            logf("Netplay: this launch was armed for netplay, but %s could not be read.\n", path);
            return NetplayFileStatus::Unavailable;
        }
        return NetplayFileStatus::Off;
    }
    if (armed) return NetplayFileStatus::Usable;
    logf("Netplay: %s is on the card but this launch did not come from the Netplay room, so the game starts "
         "without netplay.\n", path);
    return NetplayFileStatus::Off;
}

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "cardindoubt.hpp"

#include <fat.h>
#include <gccore.h>
#include <unistd.h>

#include <cstdio>

#include "console.hpp"
#include "d2xsd.hpp"
#include "ios_reload.hpp"
#include "tvshape.hpp"

namespace riftwii::wii {

void SayCardInDoubt() {
    static constexpr char kText[] =
        "THE SD CARD MAY BE DAMAGED: RiftWii was writing to it, and not all of that surely went well. "
        "Check the card for errors on a computer before you use it again.";
    std::printf("\n%s\n", kText);
    SYS_Report("%s\n", kText);
}

void LeaveWithCardInDoubt() {
    ConsoleRevealForCrash();
    // First: the unmount waits for a thread that is in the middle of a write.
    SayCardInDoubt();
    // libfat keeps changes back until it is unmounted. As long as no write went wrong the card
    // is better off with them; after one that did, nothing more goes to it. libfat's own
    // locks are only held around its own work, which never asks for memory with operator new,
    // so this thread has none of them.
    if (!sd_kept_unwritten()) fatUnmount("sd:");
    keep_sd_unwritten();
    if (running_in_dolphin()) SYS_ResetSystem(SYS_POWEROFF_STANDBY, 0, 0);
    std::printf("RiftWii writes nothing more to the card, and leaves in 20 seconds.\n");
    for (int i = 0; i < 20; ++i) usleep(1000000);
    TvShapeRestoreForCrash();
    // Not std::exit, which would close files that are gone with the card's mount.
    _exit(0);
}

}  // namespace riftwii::wii

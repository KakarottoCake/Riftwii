// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Keeping the Homebrew Channel's hardware access (AHBPROT off) over an IOS
// reload. RiftWii uses it before its own reloads, and the channel installer
// before the two it makes (into the cIOS and back into IOS 58), so RiftWii
// comes back from the installer able to read the NAND.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// What keepaccess_for_next_ios did.
enum {
    KEEPACCESS_PROTECTION_ON = -2,  // MEM2 protection did not turn off: IOS was left alone
    KEEPACCESS_NO_ACCESS = -1,  // AHBPROT is on: the running IOS can't be patched
    KEEPACCESS_NOT_FOUND = 0,   // ES's check was not found in the running IOS
    // > 0: the number of places patched
};

// The words of ES one patch changed, as they were before it.
#define KEEPACCESS_PLACES 4
struct keepaccess_change {
    uint32_t at[KEEPACCESS_PLACES], word[KEEPACCESS_PLACES];
    int count;
};

// Patches the running IOS's ES so the next IOS it starts leaves hardware
// access on for this program. Call it right before IOS_ReloadIOS. `change`
// (or NULL) gets what this call changed, for keepaccess_undo.
int keepaccess_for_next_ios(struct keepaccess_change* change);

// Puts `change` back, for a reload the patched IOS refused: only while that
// IOS still runs. 0 when it could not, and the patch stays.
int keepaccess_undo(const struct keepaccess_change* change);

#ifdef __cplusplus
}
#endif

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gccore.h>

#include "riftwii/d2xversion.hpp"

namespace installer {

// IOS58 refuses other titles' files. Follow RiftWii's own cIOS search:
// open its NAND permission check only after -102, with AHBPROT access.
// The access is shared by the whole search. The caller restores it once
// after the search, before any IOS reload.
class NandReadAccess {
public:
    bool Open();
    bool Restore();
    // True once the NAND check or protection may be left changed.
    bool Unsafe() const { return !word_restored_ || !protection_restored_; }
    ~NandReadAccess();

private:
    void RestoreProtection();
    bool WordRestored(u32& now, bool& read) const;

    u32 word_ = 0;
    u32 before_ = 0;
    u32 after_ = 0;
    unsigned shift_ = 0;
    u16 protection_ = 0;
    bool protection_saved_ = false;
    bool word_restored_ = true;
    bool protection_restored_ = true;
    bool finished_ = false;
    bool attempted_ = false;
    bool opened_ = false;
};

// Read the same first-content information as RiftWii's cIOS search.
// `read` says whether the slot's first content was read at all, so a
// slot that is not d2x can be told from one that could not be checked.
// `access` is shared by the whole search and restored once by the caller.
// Restore's false forbids any IOS reload, even the ticket fallback or the
// return to RiftWii.
riftwii::D2xInfo ReadCios(int slot, NandReadAccess& access, bool& read);

// Reads every slot's d2x information through one opening of IOS's NAND
// check, stopping at once when it may be left changed. False means the
// check or the protection register was not put back: nothing may reload IOS.
bool SearchCios(const int* slots, unsigned count, riftwii::D2xInfo* infos, bool& any_read);

// The order to try the slots in: writes indexes into `infos` to `order`
// and returns how many. Only identified d2x slots are in it. d2x v11
// and newer come before older ones: ES on a d2x v6 refused the channel's
// key (-1017) with a v11 in the next slot. Within each, base 58 comes
// first, for the SD card, then the slots' own order.
unsigned OrderCios(const riftwii::D2xInfo* infos, unsigned count, unsigned* order);

}  // namespace installer

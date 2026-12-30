// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

// The SD card's presence as the menu watches it (wii/menu/rift_menu.cpp):
// a small debounce so one missed poll does not unmount the card, and one
// lucky poll does not remount it. Pure data so the host tests cover it;
// the Wii side owns the mounting itself.
namespace riftwii {

enum class SdHotplugEvent {
    None,
    Removed,
    Inserted,
};

class SdHotplug {
public:
    explicit SdHotplug(bool mounted = true);

    bool mounted() const { return mounted_; }

    // One poll's answer from the card slot (`__io_wiisd.isInserted()` on
    // the Wii). Two in a row the other way confirm the change; a single
    // miss or hit leaves the state alone.
    SdHotplugEvent update(bool inserted);

private:
    bool mounted_ = true;
    int away_ = 0;
    int back_ = 0;
};

// Test builds only: a card that was put in and that RiftWii must leave alone, as only its next start
// may ask about what is on it (wii/launch/pieceagain.hpp). Not looked at again and not written to
// until it is taken out.
class SdLeftAlone {
public:
    bool on() const { return on_; }
    // What the look at it gave, and its first sector's checksum. One whose first sector can't be
    // read is no card that could be known again: it is tried again, as any that can't be mounted.
    void looked(bool leave_alone, bool read, std::uint32_t first_sector) {
        on_ = leave_alone && read;
        first_sector_ = first_sector;
    }
    // One poll, for SdHotplug::update. The slot only says that some card is in it, and nobody asks
    // it while a window is open over Home. A card swapped there can't be read before the driver
    // starts anew, or has another first sector: then this one is gone.
    bool still_in(bool inserted, bool read, std::uint32_t first_sector) const {
        return inserted && (!on_ || (read && first_sector == first_sector_));
    }
    // True when that ended it.
    bool update(SdHotplugEvent event) {
        if (!on_ || event != SdHotplugEvent::Removed) return false;
        on_ = false;
        return true;
    }
    bool may_look(const SdHotplug& watch) const { return watch.mounted() && !on_; }

private:
    bool on_ = false;
    std::uint32_t first_sector_ = 0;
};

}  // namespace riftwii

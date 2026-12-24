// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "nandchannels.hpp"
#include "riftwii/homelist.hpp"
#include "riftwii/launch.hpp"
#include "usbcatalog.hpp"

// Home's games from the last look at the drives, on the card as
// sd:/riftwii/homelist.txt (riftwii/homelist.hpp): shown at once at the
// next start, while the drives are read again behind them, or until the
// player looks again (Settings: Look for games at start off).
namespace riftwii::wii {

struct ShownList {
    bool whole = false;  // a whole list was read, with games or not
    bool games = false;  // and it had some, which Home shows now
    // A full look was asked for and did not end (MarkLookDue), so the list
    // is older than what the player changed.
    bool look_due = false;
    // What the last look found of the USB drive (Unread without a list).
    RememberedUsb usb = RememberedUsb::Unread;
};

// The remembered games into `sd` and `usb`, and the ones that had mods
// into `packs` (for the Mods view and the tiles' badges). For the first
// look of a run only, before either drive was read; the scan's parts
// replace all three as they come in. Nothing is changed when there is no
// list, it holds no game, or it is not whole.
ShownList ShowRememberedGames(ImageCatalog& sd, ImageCatalog& usb, PackIndex& packs,
                              std::vector<NandChannel>& channels);

// What the look that just ended says of the USB drive, for the list below
// (remembered_usb_after_look, against the list still on the card). `extras`:
// it has WADs or emulator games.
RememberedUsb UsbAfterLook(bool read, bool extras);

// A full look at the drives is due (Look for games again, another game
// folder, a drive turned on): noted on the card until RememberGames has its
// result. With Look for games at start off, leaving RiftWii or starting a
// game before it ends would otherwise bring the old list back at every
// start. Menu thread.
void MarkLookDue();

// The games Home lists now, written to the card when they differ from the
// list it holds. Ends what MarkLookDue noted. Menu thread, once the scan has
// let go of the drives.
void RememberGames(const ImageCatalog& sd, const ImageCatalog& usb, const PackIndex& packs,
                   const std::vector<NandChannel>& channels, RememberedUsb usb_drive);

}  // namespace riftwii::wii

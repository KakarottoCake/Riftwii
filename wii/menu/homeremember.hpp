// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "emulators.hpp"
#include "nandchannels.hpp"
#include "riftwii/homelist.hpp"
#include "riftwii/launch.hpp"
#include "usbcatalog.hpp"

// Home's library from the last look at the drives, on the card as
// sd:/riftwii/homelist.txt (riftwii/homelist.hpp): shown at once at the
// next start, while the drives are read again behind them, or until the
// player looks again (Settings: Look for games at start off).
namespace riftwii::wii {

struct ShownList {
    // Everything Home lists was in it, games or not. False without a list,
    // and for one an older RiftWii wrote, which had no installed channels.
    bool whole = false;
    bool games = false;  // it had some, which Home shows now
    // A full look was asked for and did not end (MarkLookDue), so the list
    // is older than what the player changed.
    bool look_due = false;
    // What the last look found of the USB drive (Unread without a list).
    RememberedUsb usb = RememberedUsb::Unread;
    std::string language;  // the channels' names are in it (MenuLanguage)
};

// The remembered library into Home's own lists, and the games that had mods
// into `packs` (for the Mods view and the tiles' badges). For the first
// look of a run only, before either drive was read; the scan's parts
// replace them as they come in. Nothing is changed when there is no
// list, it holds nothing, or its file is not whole.
ShownList ShowRememberedGames(ImageCatalog& sd, ImageCatalog& usb, PackIndex& packs,
                              std::vector<NandChannel>& channels, std::vector<NandChannel>& hidden_channels,
                              EmulatorCatalog& emulators);

// What the look that just ended says of the USB drive, for the list below
// (remembered_usb_after_look, against the list still on the card).
RememberedUsb UsbAfterLook(bool read);

// A full look at the drives is due (Look for games again, another game
// folder, a drive turned on): noted on the card until RememberGames has its
// result. With Look for games at start off, leaving RiftWii or starting a
// game before it ends would otherwise bring the old list back at every
// start. Menu thread.
void MarkLookDue();

// What Home lists now, written to the card when it differs from the list
// there. `whole`: false when a place could not be read, so that the next
// start looks at everything again. `hidden_channels`: list_wad_channels' ones. `language`: the one the channels were named in. Ends what
// MarkLookDue noted. Menu thread, once the scan has let go of the drives.
void RememberGames(const ImageCatalog& sd, const ImageCatalog& usb, const PackIndex& packs,
                   const std::vector<NandChannel>& channels, const std::vector<NandChannel>& hidden_channels,
                   const EmulatorCatalog& emulators,
                   const std::string& language, RememberedUsb usb_drive, bool whole);

}  // namespace riftwii::wii

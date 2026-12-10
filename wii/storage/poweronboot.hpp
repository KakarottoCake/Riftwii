// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Settings > Start at power-on: Priiloader starts RiftWii when the Wii is
// turned on (include/riftwii/priiloaderboot.hpp). Priiloader's installed
// file becomes the RiftWii channel's forwarder, taken from the channel
// installer on the SD card, which loads the RiftWii on the card or the USB
// drive at every start. Whatever Priiloader started before is kept on the
// card (sd:/riftwii/priiloader/) and put back when it is turned off.
namespace riftwii::wii {

enum class PowerOnStart {
    NoPriiloader,     // not installed (or not known): the setting is not shown
    Off,
    On,
    OtherProgram,     // Priiloader starts another installed program
    UnknownSettings,  // a Priiloader whose settings file RiftWii doesn't know
    Unfinished,       // an earlier change was cut short: Off puts back what was there before
};

// What Priiloader starts now. Read from the Wii's memory (and logged) the
// first time and after each SetPowerOnStart.
PowerOnStart ReadPowerOnStart();

enum class PowerOnError {
    None,
    NoInstaller,       // sd:/apps/riftwii_channel/boot.dol is not there
    BadInstaller,      // it holds no forwarder RiftWii can use
    NoSettings,        // Priiloader has not saved its settings yet
    UnknownSettings,   // a Priiloader RiftWii doesn't know
    Refused,           // the Wii's memory refused RiftWii (no hardware access)
    BackupFailed,      // the program Priiloader started could not be kept on the card
    BackupUnreadable,  // Off: the copy on the card is there but could not be read
    CardWriteFailed,   // the unfinished mark could not be written: nothing was changed
    ReadFailed,        // Priiloader's files could not be read: nothing was changed
    WriteFailed,       // writing Priiloader's files failed
    OutOfMemory,
};

// Turns it on or off. On an error Priiloader still starts what it did, or
// the Wii Menu (never a program half written); an error once the files
// have begun to change leaves the state Unfinished, and Off then finishes
// putting back what was there before. Off with nothing of RiftWii's there
// is no error.
PowerOnError SetPowerOnStart(bool on);

}  // namespace riftwii::wii

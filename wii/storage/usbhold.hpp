// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

// Test builds only: the USB drive while RiftWii's own piece in a copy of an IOS
// reads it (wii/launch/iosmemory.cpp).
namespace riftwii::wii {

// While held, libogc's USB driver does not start (USB_Initialize fails), and
// without it nothing of libogc's reaches /dev/usb/ven or /dev/usb/hid. It is held
// only after USB_Deinitialize. An IOS reload that took place ends it.
void hold_usb_for_ios_piece(bool held);
bool usb_held_by_ios_piece();

// What names one drive among those plugged in.
struct UsbDriveSeen {
    std::uint16_t vid = 0, pid = 0;
    std::uint8_t lun = 0;
    std::uint32_t last_sector = 0;
};

// Finds the drive whose sector 0 is `sector0` (512 bytes): libogc does not say
// which one its storage driver took. For after release_usb_driver, with libogc's
// USB still started. False, with the reason, when it is not exactly one, or when
// another of the same kind could not be looked at: not opened, or a logical drive of
// it not mounted or read. `work` is 512 bytes, 32-byte
// aligned.
bool find_usb_drive(const std::uint8_t* sector0, std::uint8_t* work, UsbDriveSeen& out, std::string& error);

}  // namespace riftwii::wii

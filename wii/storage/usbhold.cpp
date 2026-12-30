// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "usbhold.hpp"

#include <gccore.h>
#include <ogc/usbstorage.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#include "log.hpp"
#include "usbscanlimit.hpp"

namespace riftwii::wii {
namespace {
std::atomic<bool> g_held{false};
constexpr u8 kUsbClassMassStorage = 0x08;
constexpr u8 kMostDevices = 8;
constexpr u32 kFindMs = 10000;
}  // namespace

void hold_usb_for_ios_piece(bool held) { g_held = held; }
bool usb_held_by_ios_piece() { return g_held; }

bool find_usb_drive(const std::uint8_t* sector0, std::uint8_t* work, UsbDriveSeen& out, std::string& error) {
    // Requests go through RiftWii's own buffers in here, so IOS never writes to
    // `work`, and one that it does not answer is known afterwards.
    UsbScanLimit limit(kFindMs);
    if (UsbScanAllocationFailed() || USB_Initialize() < 0 || USBStorage_Initialize() < 0) {
        error = "the USB drives could not be looked at again";
        return false;
    }
    static usb_device_entry devices[kMostDevices] ATTRIBUTE_ALIGN(32);
    u8 listed = 0;
    if (USB_GetDeviceList(devices, kMostDevices, kUsbClassMassStorage, &listed) < 0) {
        error = "the USB device list could not be read";
        return false;
    }
    int found = 0;
    u8 which = 0;
    bool unknown[kMostDevices] = {};  // something of it could not be looked at
    for (u8 i = 0; i < listed && i < kMostDevices; ++i) {
        const usb_device_entry& device = devices[i];
        usbstorage_handle handle{};
        const s32 opened = USBStorage_Open(&handle, device.device_id, device.vid, device.pid);
        if (opened < 0) {
            unknown[i] = opened != USBSTORAGE_ENOINTERFACE;
            continue;
        }
        const s32 luns = std::max<s32>(1, USBStorage_GetMaxLUN(&handle));
        for (s32 lun = 0; lun < luns && lun < 8; ++lun) {
            u32 bytes = 0, last_sector = 0;
            const u8 unit = static_cast<u8>(lun);
            if (USBStorage_MountLUN(&handle, unit) < 0 ||
                USBStorage_ReadCapacity(&handle, unit, &bytes, &last_sector) < 0 ||
                (bytes == 512 && USBStorage_Read(&handle, unit, 0, 1, work) < 0)) {
                unknown[i] = true;
                continue;
            }
            if (bytes != 512 || std::memcmp(sector0, work, 512) != 0) continue;
            ++found;
            which = i;
            out = {device.vid, device.pid, unit, last_sector};
            logf("USB: the drive with the file is %04x:%04x, logical drive %u, last sector %u\n", device.vid, device.pid,
                 static_cast<unsigned>(unit), static_cast<unsigned>(last_sector));
        }
        USBStorage_Close(&handle);
    }
    if (limit.expired()) {
        error = "the USB drives did not all answer in time";
        return false;
    }
    if (found != 1) {
        error = found == 0 ? "the USB drive was not found again" : "more than one USB drive has the same start";
        return false;
    }
    // An empty slot of the drive itself is no other drive: the piece goes by its number.
    for (u8 i = 0; i < listed && i < kMostDevices; ++i) {
        if (i == which || !unknown[i] || devices[i].vid != out.vid || devices[i].pid != out.pid) continue;
        error = "another USB drive of the same kind could not be read";
        return false;
    }
    return true;
}

}  // namespace riftwii::wii

extern "C" s32 __real_USB_Initialize(void);
extern "C" s32 __wrap_USB_Initialize(void) {
    if (riftwii::wii::usb_held_by_ios_piece()) return IPC_ENOENT;
    return __real_USB_Initialize();
}

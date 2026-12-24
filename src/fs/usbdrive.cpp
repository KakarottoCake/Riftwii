// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/usbdrive.hpp"

#include <cstring>

namespace riftwii {

std::uint64_t usb_sector0_hash(const std::uint8_t* sector, std::size_t bytes) {
    std::uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (std::size_t i = 0; i < bytes && i < 512; ++i) h = (h ^ sector[i]) * 1099511628211ull;
    return h;
}

void MountedUsbDrive::forget() {
    sector_bytes_ = 0;
    sector0_hash_ = 0;
    known_ = false;
    unchecked_ = false;
    refused_ = false;
}

bool MountedUsbDrive::remember(UsbDriveIo& io) {
    forget();
    // Nothing has been taken from the drive yet, so one that went away in
    // between (a USB network adapter starting) may simply be opened again.
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (attempt > 0 && !io.reopen()) return false;
        const std::uint32_t bytes = io.sector_bytes();
        if (!buffer_ || bytes == 0 || bytes > kCheckBytes) return false;
        if (!io.read(0, 1, buffer_)) continue;
        sector_bytes_ = bytes;
        sector0_hash_ = usb_sector0_hash(buffer_, bytes);
        known_ = true;
        return true;
    }
    return false;
}

MountedUsbDrive::Reopened MountedUsbDrive::compare(UsbDriveIo& io) {
    unchecked_ = true;
    if (!known_) return Reopened::Unchecked;
    // The size first: it decides how much a read of sector 0 brings.
    if (io.sector_bytes() != sector_bytes_) {
        refused_ = true;
        return Reopened::Different;
    }
    if (!io.read(0, 1, buffer_)) return Reopened::Unchecked;
    if (usb_sector0_hash(buffer_, sector_bytes_) != sector0_hash_) {
        refused_ = true;
        return Reopened::Different;
    }
    unchecked_ = false;
    return Reopened::Same;
}

bool MountedUsbDrive::read(UsbDriveIo& io, std::uint32_t sector, std::uint32_t count, void* out,
                           Reopened& reopened) {
    reopened = Reopened::No;
    if (refused_) return false;
    if (!unchecked_ && io.read(sector, count, out)) return true;
    if (!io.reopen()) {
        reopened = Reopened::Gone;
        return false;
    }
    reopened = compare(io);
    return reopened == Reopened::Same && io.read(sector, count, out);
}

bool MountedUsbDrive::write(UsbDriveIo& io, std::uint32_t sector, std::uint32_t count, const void* in) {
    if (refused_ || (unchecked_ && compare(io) != Reopened::Same)) return false;
    if (!io.write(sector, count, in)) return false;
    // Our own write to sector 0 does not make it another drive.
    if (known_ && sector == 0 && count > 0) {
        sector0_hash_ = usb_sector0_hash(static_cast<const std::uint8_t*>(in), sector_bytes_);
    }
    return true;
}

bool MountedUsbDrive::same_drive_inserted(UsbDriveIo& io) {
    if (refused_ || !io.reopen()) return false;
    // While the drive is first being mounted there is nothing to compare.
    return !known_ || compare(io) == Reopened::Same;
}

bool usb_transfer_size_changed(const std::uint8_t* command, std::size_t length, std::uint32_t sector_bytes) {
    constexpr std::size_t kCommandBlockBytes = 31;
    constexpr std::uint8_t kRead10 = 0x28, kWrite10 = 0x2A;
    if (sector_bytes == 0 || !command || length != kCommandBlockBytes) return false;
    if (std::memcmp(command, "USBC", 4) != 0) return false;
    const std::uint8_t* const scsi = command + 15;
    if (scsi[0] != kRead10 && scsi[0] != kWrite10) return false;
    const std::uint32_t data_bytes = command[8] | (static_cast<std::uint32_t>(command[9]) << 8) |
                                     (static_cast<std::uint32_t>(command[10]) << 16) |
                                     (static_cast<std::uint32_t>(command[11]) << 24);
    const std::uint32_t sectors = (static_cast<std::uint32_t>(scsi[7]) << 8) | scsi[8];
    return data_bytes != static_cast<std::uint64_t>(sectors) * sector_bytes;
}

}  // namespace riftwii

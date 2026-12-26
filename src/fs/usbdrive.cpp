// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/usbdrive.hpp"

#include <cstring>

namespace riftwii {
namespace {
bool is_same(MountedUsbDrive::Reopened reopened) {
    return reopened == MountedUsbDrive::Reopened::Same || reopened == MountedUsbDrive::Reopened::SameAfterClose;
}
}  // namespace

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
    gone_ = false;
    refused_ = false;
    read_only_ = false;
}

bool MountedUsbDrive::remember(UsbDriveIo& io) {
    forget();
    // Nothing has been taken from the drive yet, so one that went away in
    // between (a USB network adapter starting) may simply be closed and
    // opened again, and still be written to.
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (attempt > 0 && !io.close_and_reopen()) return false;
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

MountedUsbDrive::Reopened MountedUsbDrive::open_again(UsbDriveIo& io) {
    // Without a remembered sector 0, opening it afresh proves nothing.
    if (!gone_ || !known_) {
        if (!io.reopen()) {
            gone_ = true;
            unchecked_ = true;
            return Reopened::Gone;
        }
        const Reopened found = compare(io);
        if (found != Reopened::Unchecked || !known_) return found;
    }
    // libogc finds a drive that was unplugged and plugged back in by its
    // ids alone, and goes on using the connection from before the unplug,
    // on which every read fails. Only closing it first opens the drive afresh.
    gone_ = !io.close_and_reopen();
    if (gone_) return Reopened::Gone;
    read_only_ = true;
    const Reopened found = compare(io);
    return found == Reopened::Same ? Reopened::SameAfterClose : found;
}

bool MountedUsbDrive::read(UsbDriveIo& io, std::uint32_t sector, std::uint32_t count, void* out,
                           Reopened& reopened) {
    reopened = Reopened::No;
    if (refused_) return false;
    if (!unchecked_ && io.read(sector, count, out)) return true;
    reopened = open_again(io);
    return is_same(reopened) && io.read(sector, count, out);
}

bool MountedUsbDrive::write(UsbDriveIo& io, std::uint32_t sector, std::uint32_t count, const void* in) {
    // With no drive open there is nothing to compare: a read looks for it.
    if (refused_ || gone_ || read_only_) return false;
    if (unchecked_ && compare(io) != Reopened::Same) return false;
    if (!io.write(sector, count, in)) return false;
    // Our own write to sector 0 does not make it another drive.
    if (known_ && sector == 0 && count > 0) {
        sector0_hash_ = usb_sector0_hash(static_cast<const std::uint8_t*>(in), sector_bytes_);
    }
    return true;
}

bool MountedUsbDrive::same_drive_inserted(UsbDriveIo& io, Reopened& reopened) {
    reopened = Reopened::No;
    if (refused_) return false;
    // While the drive is first being mounted there is nothing to compare.
    if (!known_) return io.reopen();
    reopened = open_again(io);
    return is_same(reopened);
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

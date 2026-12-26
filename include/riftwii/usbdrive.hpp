// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace riftwii {

// FNV-1a over the start of sector 0 (512 bytes at most), to tell one drive
// from another.
std::uint64_t usb_sector0_hash(const std::uint8_t* sector, std::size_t bytes);

// The driver's side of a USB drive, as MountedUsbDrive uses it.
class UsbDriveIo {
public:
    virtual ~UsbDriveIo() = default;
    virtual std::uint32_t sector_bytes() = 0;
    virtual bool read(std::uint32_t sector, std::uint32_t count, void* out) = 0;
    virtual bool write(std::uint32_t sector, std::uint32_t count, const void* in) = 0;
    // Looks for the drive again after a failure. True when one is open,
    // which need not be the one that was open before, and which may still be
    // read through the connection from before the failure.
    virtual bool reopen() = 0;
    // Closes the driver's connection to the drive completely, then opens
    // whichever drive is plugged in, once. True when one is open.
    virtual bool close_and_reopen() = 0;
};

// The drive the menu mounted. Everything the menu keeps about it (where the
// partitions start, folder listings, buffers sized for its sectors) holds for
// that drive only, so a drive opened later is used only when it has the same
// sector size and the same sector 0. A different one is refused, for reads
// and writes, until the next scan mounts it afresh.
//
// A drive that had to be closed and opened again was most likely unplugged,
// and its files may have been changed on a computer in between. The menu
// still has the old list of where files are, so a write could land in
// someone else's file: only reads go on, until the next scan.
class MountedUsbDrive {
public:
    // Sector 0 of any drive RiftWii looks at fits in this.
    static constexpr std::size_t kCheckBytes = 4096;

    enum class Reopened {
        No,         // the drive answered at once, or is already refused
        Same,       // found again, and the same drive
        SameAfterClose,  // the same drive, but only once it was closed and opened again: read only from here on
        Gone,       // no drive answered
        Unchecked,  // one answered, but it could not be compared
        Different,  // another drive: refused from here on
    };

    // `sector0` has room for kCheckBytes and stays valid; it is this
    // object's to write to.
    void use_buffer(std::uint8_t* sector0) { buffer_ = sector0; }
    // Before a scan opens a drive: nothing is known about it yet.
    void forget();
    // Reads sector 0 of the drive just opened and keeps what identifies it.
    // Its bytes are then in the buffer.
    bool remember(UsbDriveIo& io);

    // A failed read looks for the drive once, closes it and opens it again
    // at most once if it still can't be read, and is tried again if it is
    // the one remembered.
    bool read(UsbDriveIo& io, std::uint32_t sector, std::uint32_t count, void* out, Reopened& reopened);
    // Never retried, and never sent to a drive that was not compared or
    // that was closed and opened again.
    bool write(UsbDriveIo& io, std::uint32_t sector, std::uint32_t count, const void* in);
    // For a driver call that may have opened a drive by itself. Recovers a
    // drive that was unplugged as a failed read does.
    bool same_drive_inserted(UsbDriveIo& io, Reopened& reopened);
    bool read_only() const { return read_only_; }

private:
    Reopened compare(UsbDriveIo& io);
    Reopened open_again(UsbDriveIo& io);

    std::uint8_t* buffer_ = nullptr;
    std::uint32_t sector_bytes_ = 0;
    std::uint64_t sector0_hash_ = 0;
    bool known_ = false;
    bool unchecked_ = false;  // opened again since it was last compared
    bool gone_ = false;       // no drive was open after the last look for it
    bool refused_ = false;
    bool read_only_ = false;  // closed and opened again since the scan
};

// A USB mass-storage command block (31 bytes) that reads or writes sectors,
// and whose data is not `sector_bytes` for each one. libogc asks a drive for
// its sector size again after a minute's rest and uses the new answer, while
// the buffers are still sized by the first. False for any other request.
bool usb_transfer_size_changed(const std::uint8_t* command, std::size_t length, std::uint32_t sector_bytes);

}  // namespace riftwii

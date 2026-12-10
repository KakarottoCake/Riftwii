// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace riftwii::wii {

bool UsbScanExpired();
bool UsbScanPending();
// The request adapter and catalog share the same recursive storage lock.
void LockUsbScan();
void UnlockUsbScan();
// Hold the storage lock while discovering, readying and mounting the drive.
// Nested limits can shorten, never restart, a scan.
class UsbScanLimit {
public:
    explicit UsbScanLimit(std::uint32_t milliseconds);
    ~UsbScanLimit();
    UsbScanLimit(const UsbScanLimit&) = delete;
    UsbScanLimit& operator=(const UsbScanLimit&) = delete;
    bool expired() const;

private:
    std::uint64_t previous_deadline_;
    std::uint32_t previous_owner_;
};

}  // namespace riftwii::wii

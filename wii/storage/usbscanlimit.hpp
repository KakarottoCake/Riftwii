// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace riftwii::wii {

bool UsbScanExpired();
bool UsbScanExhausted();
bool UsbScanAllocationFailed();
// Only the current readiness scope, not abandoned requests on closed handles.
bool UsbScanPending();
bool UsbScanPending(std::int32_t device);
// The mounted drive's sector size. A read or write command whose data does
// not come to that many bytes a sector is then not sent, because its buffer
// was sized by it. 0: any size (no drive is mounted yet).
void UsbExpectSectorBytes(std::uint32_t bytes);
// The request adapter and catalog share the same recursive storage lock.
void LockUsbScan();
void UnlockUsbScan();
// Hold the storage lock while discovering and readying the drive.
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

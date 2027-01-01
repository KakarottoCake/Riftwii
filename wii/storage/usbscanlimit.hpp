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
#ifdef RIFTWII_TEST_BUILD
// Any scan's request that IOS never answered, those abandoned long ago too.
bool UsbRequestsUnanswered();
#endif
// The request adapter and catalog share the same recursive storage lock.
void LockUsbScan();
void UnlockUsbScan();
// Hold the storage lock while discovering and readying the drive.
class UsbScanLimit {
public:
    explicit UsbScanLimit(std::uint32_t milliseconds);
    ~UsbScanLimit();
    UsbScanLimit(const UsbScanLimit&) = delete;
    UsbScanLimit& operator=(const UsbScanLimit&) = delete;
    bool expired() const;
};

}  // namespace riftwii::wii

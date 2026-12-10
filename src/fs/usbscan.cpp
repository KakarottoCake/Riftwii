// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/usbscan.hpp"

#include <algorithm>
#include <cstring>

namespace riftwii {

void UsbScanDiagnosis::listed_device(bool no_interface) {
    listed_ = true;
    all_no_interface_ = all_no_interface_ && no_interface;
}

UsbReadFailure UsbScanDiagnosis::failure() const {
    if (!listed_ || readable_) return UsbReadFailure::Unspecified;
    if (unsupported_sectors_) return UsbReadFailure::SectorSize;
    if (all_no_interface_) return UsbReadFailure::Interface;
    return UsbReadFailure::NotReady;
}

UsbReadFailure usb_read_problem(UsbReadFailure failure, bool has_devices, bool wiiu_drive) {
    if (!has_devices || wiiu_drive) return UsbReadFailure::Unspecified;
    return failure;
}

UsbScanPool::UsbScanPool(void* buffer, std::size_t slot_capacity) {
    auto* bytes = static_cast<unsigned char*>(buffer);
    for (std::size_t i = 0; i < kSlots; ++i) {
        slots_[i].buffer_ = bytes ? bytes + i * slot_capacity : nullptr;
        slots_[i].capacity_ = slot_capacity;
    }
}

int UsbScanPool::run(UsbScanIo& io, const UsbScanRequest& request, void* data,
                     std::uint64_t deadline) {
    if (io.now_us() >= deadline) return UsbScanTransfer::kTimeout;
    if (active_ != kSlots && slots_[active_].pending()) {
        // Do not spend a new slot on every command retry within one scan.
        if (io.now_us() < active_deadline_) return UsbScanTransfer::kTimeout;
        io.abandoned(active_device_);
        active_ = kSlots;
    }
    if (active_ == kSlots) {
        for (std::size_t i = 0; i < kSlots; ++i) {
            if (!slots_[i].pending()) {
                active_ = i;
                break;
            }
        }
    }
    if (active_ == kSlots) {
        if (!exhausted_) io.exhausted();
        exhausted_ = true;
        return kExhausted;
    }
    exhausted_ = false;
    active_deadline_ = deadline;
    active_device_ = request.device;
    return slots_[active_].run(io, request, data, deadline);
}

void UsbScanTransfer::complete(int result) {
    result_ = result;
    pending_.store(false, std::memory_order_release);
}

int UsbScanTransfer::run(UsbScanIo& io, const UsbScanRequest& request, void* data,
                         std::uint64_t deadline) {
    if (pending() || io.now_us() >= deadline) return kTimeout;
    if (!buffer_ || request.length > capacity_ || (request.length != 0 && !data)) return kInvalid;

    const bool input = request.control ? (request.request_type & 0x80) != 0 : (request.endpoint & 0x80) != 0;
    if (request.length != 0) {
        if (input) std::memset(buffer_, 0, request.length);
        else std::memcpy(buffer_, data, request.length);
    }
    // A silent device gets at most two seconds for one transfer, and all
    // transfers, retries and sleeps share the enclosing scan's deadline.
    const std::uint64_t transfer_end = std::min(deadline, io.now_us() + 2000000);
    pending_.store(true, std::memory_order_release);
    const int queued = io.submit(request, buffer_, *this);
    if (queued < 0) {
        pending_.store(false, std::memory_order_release);
        return queued;
    }
    while (pending()) {
        const std::uint64_t now = io.now_us();
        if (now >= transfer_end) return kTimeout;
        io.sleep_us(static_cast<std::uint32_t>(std::min<std::uint64_t>(1000, transfer_end - now)));
    }
    // Do not accept an answer at or beyond the caller's deadline.
    if (io.now_us() >= deadline) return kTimeout;
    if (result_ > request.length) return kInvalid;
    if (input && result_ > 0) std::memcpy(data, buffer_, static_cast<std::size_t>(result_));
    return result_;
}

}  // namespace riftwii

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
    if (failure == UsbReadFailure::RequestSlots || failure == UsbReadFailure::Memory) return failure;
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

void UsbScanPool::begin_scan() {
    exhausted_ = false;
    for (auto& state : state_) state.current_scan = false;
}

bool UsbScanPool::pending() const {
    for (std::size_t i = 0; i < kSlots; ++i) {
        if (state_[i].current_scan && slots_[i].pending()) return true;
    }
    return false;
}

bool UsbScanPool::pending(std::int32_t device) const {
    for (std::size_t i = 0; i < kSlots; ++i) {
        if (state_[i].current_scan && state_[i].device == device && slots_[i].pending()) return true;
    }
    return false;
}

int UsbScanPool::run(UsbScanIo& io, const UsbScanRequest& request, void* data,
                     std::uint64_t deadline, bool* replied) {
    if (replied) *replied = false;
    const std::uint64_t now = io.now_us();
    if (now >= deadline) return UsbScanTransfer::kTimeout;
    std::size_t available = kSlots;
    for (std::size_t i = 0; i < kSlots; ++i) {
        if (!slots_[i].pending()) {
            if (available == kSlots) available = i;
            continue;
        }
        auto& state = state_[i];
        // Retrying this device cannot spend another slot within its budget,
        // but an unanswered drive must not prevent probing a different one.
        if (state.device == request.device && now < state.deadline) {
            state.current_scan = true;
            return UsbScanTransfer::kTimeout;
        }
        if (now >= state.deadline && !state.abandoned) {
            io.abandoned(state.device);
            state.abandoned = true;
        }
    }
    if (available == kSlots) {
        if (!exhaustion_logged_) io.exhausted();
        exhaustion_logged_ = true;
        exhausted_ = true;
        return kExhausted;
    }
    exhaustion_logged_ = false;
    state_[available] = {request.device, deadline, true, false};
    return slots_[available].run(io, request, data, deadline, replied);
}

void UsbScanTransfer::complete(int result) {
    result_ = result;
    pending_.store(false, std::memory_order_release);
}

int UsbScanTransfer::run(UsbScanIo& io, const UsbScanRequest& request, void* data,
                         std::uint64_t deadline, bool* replied) {
    if (replied) *replied = false;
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
    // IOS control results include the eight-byte setup packet. Keep the
    // library's result, but only copy the payload from our private buffer.
    const int payload_bytes = request.control && result_ >= 0 ? result_ - 8 : result_;
    if (result_ >= 0 && (payload_bytes < 0 || payload_bytes > request.length)) return kInvalid;
    if (input && payload_bytes > 0) std::memcpy(data, buffer_, static_cast<std::size_t>(payload_bytes));
    if (replied) *replied = true;
    return result_;
}

}  // namespace riftwii

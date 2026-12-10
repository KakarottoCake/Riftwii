// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/usbscan.hpp"

#include <algorithm>
#include <cstring>

namespace riftwii {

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

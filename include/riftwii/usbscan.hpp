// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace riftwii {

struct UsbScanRequest {
    std::int32_t device = -1;
    bool control = false;
    std::uint8_t endpoint = 0;
    std::uint8_t request_type = 0;
    std::uint8_t request = 0;
    std::uint16_t value = 0;
    std::uint16_t index = 0;
    std::uint16_t length = 0;
};

class UsbScanTransfer;
class UsbScanIo {
public:
    virtual ~UsbScanIo() = default;
    virtual std::uint64_t now_us() const = 0;
    virtual void sleep_us(std::uint32_t duration) = 0;
    virtual int submit(const UsbScanRequest& request, void* buffer, UsbScanTransfer& completion) = 0;
};

// IOS may answer after the deadline. Both this object and its private buffer
// must outlive that answer. A timed-out request keeps the buffer until then;
// it never retains the caller's buffer, callback or storage handle.
class UsbScanTransfer {
public:
    static constexpr int kTimeout = -10008;  // libogc's storage timeout
    static constexpr int kInvalid = -4;

    UsbScanTransfer(void* buffer, std::size_t capacity) : buffer_(buffer), capacity_(capacity) {}
    int run(UsbScanIo& io, const UsbScanRequest& request, void* data, std::uint64_t deadline);
    void complete(int result);
    bool pending() const { return pending_.load(std::memory_order_acquire); }

private:
    void* buffer_;
    std::size_t capacity_;
    std::atomic<bool> pending_{false};
    int result_ = 0;
};

}  // namespace riftwii

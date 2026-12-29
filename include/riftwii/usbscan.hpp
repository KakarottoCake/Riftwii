// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <array>
#include <cstddef>
#include <cstdint>

namespace riftwii {

enum class UsbReadFailure { Unspecified, NotReady, Interface, SectorSize, RequestSlots, Memory };

// Unknown descriptors do not prove an unsupported interface. A readable
// medium keeps its formatting error instead of being blamed on the enclosure.
class UsbScanDiagnosis {
public:
    void listed_device(bool no_interface);
    void unsupported_sector_size() { unsupported_sectors_ = true; }
    void readable_media() { readable_ = true; }
    UsbReadFailure failure() const;

private:
    bool listed_ = false;
    bool all_no_interface_ = true;
    bool unsupported_sectors_ = false;
    bool readable_ = false;
};

UsbReadFailure usb_read_problem(UsbReadFailure failure, bool has_devices, bool wiiu_drive);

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
    virtual void abandoned(std::int32_t device) { (void)device; }
    virtual void exhausted() {}
};

// IOS may answer after the deadline. Both this object and its private buffer
// must outlive that answer. A timed-out request keeps the buffer until then;
// it never retains the caller's buffer, callback or storage handle.
class UsbScanTransfer {
public:
    static constexpr int kTimeout = -10008;  // libogc's storage timeout
    static constexpr int kInvalid = -4;

    UsbScanTransfer(void* buffer = nullptr, std::size_t capacity = 0) : buffer_(buffer), capacity_(capacity) {}
    // Only a validated IOS reply before the deadline may be delivered inline
    // to libogc. This includes completed errors, but excludes queue rejection.
    int run(UsbScanIo& io, const UsbScanRequest& request, void* data, std::uint64_t deadline,
            bool* replied = nullptr);
    void complete(int result);
    bool pending() const { return pending_.load(std::memory_order_acquire); }

private:
    friend class UsbScanPool;
    void* buffer_;
    std::size_t capacity_;
    std::atomic<bool> pending_{false};
    int result_ = 0;
};

// The pool and its backing memory must live until every IOS reply arrives.
// A silent request reserves one slot. Other devices may use the remaining slots.
class UsbScanPool {
public:
    static constexpr std::size_t kSlots = 4;
    static constexpr int kExhausted = -10020;

    UsbScanPool(void* buffer, std::size_t slot_capacity);
    // Forget diagnoses from the old scope without touching its live requests.
    void begin_scan();
    int run(UsbScanIo& io, const UsbScanRequest& request, void* data, std::uint64_t deadline,
            bool* replied = nullptr);
    bool exhausted() const { return exhausted_; }
    bool pending() const;
    bool pending(std::int32_t device) const;
    // Any request of any scan: IOS may still write to its buffer.
    bool unanswered() const {
        for (const UsbScanTransfer& slot : slots_) {
            if (slot.pending()) return true;
        }
        return false;
    }

private:
    std::array<UsbScanTransfer, kSlots> slots_;
    struct SlotState {
        std::int32_t device = -1;
        std::uint64_t deadline = 0;
        bool current_scan = false;
        bool abandoned = false;
    };
    std::array<SlotState, kSlots> state_{};
    bool exhausted_ = false;
    bool exhaustion_logged_ = false;
};

}  // namespace riftwii

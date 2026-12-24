// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2008 Sven Peter
// SPDX-FileCopyrightText: 2009-2010 tueidj, rodries, Tantric
// SPDX-License-Identifier: GPL-3.0-or-later
#include "usbscanlimit.hpp"

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/usbstorage.h>
#include <unistd.h>

#include <algorithm>
#include <optional>

#include "log.hpp"
#include "skin.hpp"
#include "riftwii/usbdrive.hpp"
#include "riftwii/usbscan.hpp"

extern "C" {
s32 __real_USB_WriteBlkMsgAsync(s32, u8, u16, void*, usbcallback, void*);
s32 __real_USB_WriteCtrlMsgAsync(s32, u8, u8, u16, u16, u16, void*, usbcallback, void*);
s32 __real_USB_ClearHalt(s32, u8);
s32 __real_USB_GetConfiguration(s32, u8*);
s32 __real_USB_SetConfiguration(s32, u8);
s32 __real_USB_SetAlternativeInterface(s32, u8, u8);
s32 __real_SYS_SetAlarm(syswd_t, const timespec*, alarmcallback, void*);
int __real_usleep(useconds_t);
}

namespace riftwii::wii {
namespace {
std::uint64_t g_deadline = 0;
std::atomic<lwp_t> g_owner{LWP_THREAD_NULL};
bool g_inline_answer = false;
bool g_allocation_failed = false;
std::optional<UsbScanPool> g_pool;
s32 g_command_device = -1;
bool g_command_known = false;
u8 g_command = 0xff;
u8 g_lun = 0;
std::atomic<std::uint32_t> g_expected_sector_bytes{0};
std::atomic<bool> g_size_change_logged{false};

std::uint64_t clock_now_us() { return ticks_to_microsecs(gettime()); }
bool limited() { return g_owner.load(std::memory_order_acquire) == LWP_GetSelf(); }

s32 answered(s32 result, void* context) {
    static_cast<UsbScanTransfer*>(context)->complete(result);
    return 0;
}

class ScanIo final : public UsbScanIo {
public:
    std::uint64_t now_us() const override { return clock_now_us(); }
    void sleep_us(std::uint32_t duration) override { __real_usleep(duration); }
    void abandoned(std::int32_t device) override {
        logf("USB: device %08x still has an unanswered request after its scan ended; keeping its buffer reserved and using another slot.\n",
             static_cast<unsigned>(device));
    }
    void exhausted() override {
        logf("USB: all %u scan request slots still have unanswered IOS requests; this scan cannot submit another request.\n",
             static_cast<unsigned>(UsbScanPool::kSlots));
    }
    int submit(const UsbScanRequest& request, void* buffer, UsbScanTransfer& completion) override {
        // libogc rejects a non-null payload for a zero-length request.
        void* const payload = request.length == 0 ? nullptr : buffer;
        if (request.control) {
            return __real_USB_WriteCtrlMsgAsync(request.device, request.request_type, request.request,
                request.value, request.index, request.length, payload, answered, &completion);
        }
        return __real_USB_WriteBlkMsgAsync(request.device, request.endpoint, request.length,
                                           payload, answered, &completion);
    }
};

void prepare_scan_pool() {
    // Fixed at 64 KiB of MEM2. Each silent request keeps its own buffer and
    // completion object, even when its storage handle has since been closed.
    constexpr std::size_t capacity = 16 * 1024;
    if (g_pool) return;
    void* const buffers = skin::Mem2Alloc(UsbScanPool::kSlots * capacity, skin::Mem2Part::UsbDrives);
    if (buffers) {
        g_pool.emplace(buffers, capacity);
    } else {
        g_allocation_failed = true;
        logf("USB: there is not enough MEM2 for the scan request buffers; a later scan can try allocating them again.\n");
    }
}

int transfer(const UsbScanRequest& request, void* data, bool* replied = nullptr) {
    if (replied) *replied = false;
    if (g_command_device != request.device) {
        g_command_device = request.device;
        g_command_known = false;
    }
    if (!g_pool) return -22;  // IOS out-of-memory result; no request was queued.
    ScanIo io;
    return g_pool->run(io, request, data, g_deadline, replied);
}

int control(s32 fd, u8 type, u8 request, u16 value, u16 index, u16 length, void* data,
            bool* replied = nullptr) {
    UsbScanRequest message;
    message.device = fd;
    message.control = true;
    message.request_type = type;
    message.request = request;
    message.value = value;
    message.index = index;
    message.length = length;
    return transfer(message, data, replied);
}

void log_storage_reply(s32 fd, u8 endpoint, u16 length, const void* data, int result) {
    const auto* bytes = static_cast<const u8*>(data);
    if ((endpoint & 0x80) == 0 && length == 31 && bytes &&
        bytes[0] == 0x55 && bytes[1] == 0x53 && bytes[2] == 0x42 && bytes[3] == 0x43) {
        g_lun = bytes[13];
        g_command = bytes[15];
        g_command_known = true;
    }
    // Readiness and sense replies used to disappear inside MountLUN. These
    // distinguish a spinning-up disk from a failed USB transport next time.
    if (result < 0) {
        if (g_command_known) {
            logf("USB: device %08x logical drive %u command %02x transfer failed (%d).\n",
                 static_cast<unsigned>(fd), g_lun, g_command, result);
        } else {
            logf("USB: device %08x transfer failed (%d); the logical drive and command are unknown.\n",
                 static_cast<unsigned>(fd), result);
        }
    } else if (g_command_known && (endpoint & 0x80) != 0 && g_command == 0x03 && length == 18 && result == 18) {
        const bool descriptor_sense = (bytes[0] & 0x7e) == 0x72;
        const u8 key = descriptor_sense ? bytes[1] & 0x0f : bytes[2] & 0x0f;
        const u8 asc = descriptor_sense ? bytes[2] : bytes[12];
        const u8 ascq = descriptor_sense ? bytes[3] : bytes[13];
        logf("USB: device %08x logical drive %u sense key %02x, additional sense %02x/%02x.\n",
             static_cast<unsigned>(fd), g_lun, key, asc, ascq);
    } else if (g_command_known && (endpoint & 0x80) != 0 && length == 13 && result == 13 && bytes[12] != 0) {
        logf("USB: device %08x logical drive %u command %02x returned storage status %u.\n",
             static_cast<unsigned>(fd), g_lun, g_command, bytes[12]);
    }
}
}  // namespace

UsbScanLimit::UsbScanLimit(std::uint32_t milliseconds)
    : previous_deadline_(0), previous_owner_(LWP_THREAD_NULL) {
    LockUsbScan();
    previous_deadline_ = g_deadline;
    previous_owner_ = g_owner.load(std::memory_order_acquire);
    const std::uint64_t end = clock_now_us() + static_cast<std::uint64_t>(milliseconds) * 1000;
    const bool nested = limited();
    if (!nested) {
        g_allocation_failed = false;
        g_command_known = false;
        prepare_scan_pool();
        if (g_pool) g_pool->begin_scan();
    }
    g_deadline = nested ? std::min(g_deadline, end) : end;
    g_owner = LWP_GetSelf();
}

UsbScanLimit::~UsbScanLimit() {
    g_deadline = previous_deadline_;
    g_owner = previous_owner_;
    // A skip the library never used must not eat an unrelated alarm in a
    // later scan: it belongs to the request that set it, in this scope.
    if (!limited()) g_inline_answer = false;
    UnlockUsbScan();
}

void UsbExpectSectorBytes(std::uint32_t bytes) {
    g_expected_sector_bytes = bytes;
    g_size_change_logged = false;
}

bool UsbScanLimit::expired() const { return clock_now_us() >= g_deadline; }
bool UsbScanExpired() { return limited() && clock_now_us() >= g_deadline; }
bool UsbScanExhausted() { return limited() && g_pool && g_pool->exhausted(); }
bool UsbScanAllocationFailed() { return limited() && g_allocation_failed; }
bool UsbScanPending() {
    // A new scope may not have submitted anything yet. Its drive must not
    // inherit the pending state of a previous scan's already closed handle.
    return limited() && g_pool && g_pool->pending();
}
bool UsbScanPending(std::int32_t device) {
    return limited() && g_pool && g_pool->pending(device);
}
}  // namespace riftwii::wii

// libogc's storage calls use asynchronous USB requests followed by their own
// alarm and wait queue. During a scan we finish the request here, using our
// private buffer and shared deadline. Report it inline so libogc never keeps
// a callback to a handle it may close after a timeout. Completed errors go
// through that callback too, so the library still clears the failed endpoint.
// Other threads and reads
// outside a scan keep the library's usual behavior. See docs/USB_SCAN.md.
extern "C" s32 __wrap_USB_WriteBlkMsgAsync(s32 fd, u8 endpoint, u16 length, void* data,
                                          usbcallback callback, void* context) {
    using namespace riftwii::wii;
    const bool to_device = (endpoint & 0x80) == 0;
    if (to_device && riftwii::usb_transfer_size_changed(static_cast<const u8*>(data), length, g_expected_sector_bytes)) {
        if (!g_size_change_logged.exchange(true)) {
            logf("USB: device %08x now gives another sector size than when it was mounted; it is not used until the next scan.\n",
                 static_cast<unsigned>(fd));
        }
        return riftwii::UsbScanTransfer::kInvalid;
    }
    if (!limited()) return __real_USB_WriteBlkMsgAsync(fd, endpoint, length, data, callback, context);
    riftwii::UsbScanRequest request;
    request.device = fd;
    request.endpoint = endpoint;
    request.length = length;
    bool replied = false;
    const int result = transfer(request, data, &replied);
    log_storage_reply(fd, endpoint, length, data, result);
    if (!replied) return result;
    if (callback) callback(result, context);
    g_inline_answer = true;
    return 0;
}

extern "C" s32 __wrap_USB_WriteCtrlMsgAsync(s32 fd, u8 type, u8 request, u16 value, u16 index,
                                           u16 length, void* data, usbcallback callback, void* context) {
    using namespace riftwii::wii;
    if (!limited()) return __real_USB_WriteCtrlMsgAsync(fd, type, request, value, index, length, data, callback, context);
    bool replied = false;
    const int result = control(fd, type, request, value, index, length, data, &replied);
    if (!replied) return result;
    if (callback) callback(result, context);
    g_inline_answer = true;
    return 0;
}

extern "C" s32 __wrap_SYS_SetAlarm(syswd_t alarm, const timespec* duration, alarmcallback callback, void* context) {
    using namespace riftwii::wii;
    if (limited() && g_inline_answer) {
        // The library installs this alarm after our inline answer. Letting
        // it fire would overwrite that answer or touch an already closed handle.
        g_inline_answer = false;
        return 0;
    }
    return __real_SYS_SetAlarm(alarm, duration, callback, context);
}

extern "C" s32 __wrap_USB_ClearHalt(s32 fd, u8 endpoint) {
    if (!riftwii::wii::limited()) return __real_USB_ClearHalt(fd, endpoint);
    if (riftwii::wii::UsbScanExpired()) return riftwii::UsbScanTransfer::kTimeout;
    // V5 recovery cancels three endpoint queues inside libogc. It cannot be
    // replaced by V0's CLEAR_FEATURE request. These synchronous IOS calls
    // must return before the surrounding deadline can be checked again.
    if (fd >= 0x20 || fd < -1) {
        const s32 result = __real_USB_ClearHalt(fd, endpoint);
        return riftwii::wii::UsbScanExpired() ? riftwii::UsbScanTransfer::kTimeout : result;
    }
    return riftwii::wii::control(fd, 0x02, USB_REQ_CLEARFEATURE, 0, endpoint, 0, nullptr);
}

extern "C" s32 __wrap_USB_GetConfiguration(s32 fd, u8* configuration) {
    if (!riftwii::wii::limited()) return __real_USB_GetConfiguration(fd, configuration);
    return riftwii::wii::control(fd, 0x80, USB_REQ_GETCONFIG, 0, 0, 1, configuration);
}

extern "C" s32 __wrap_USB_SetConfiguration(s32 fd, u8 configuration) {
    if (!riftwii::wii::limited()) return __real_USB_SetConfiguration(fd, configuration);
    return riftwii::wii::control(fd, 0, USB_REQ_SETCONFIG, configuration, 0, 0, nullptr);
}

extern "C" s32 __wrap_USB_SetAlternativeInterface(s32 fd, u8 interface, u8 alternate) {
    if (!riftwii::wii::limited()) return __real_USB_SetAlternativeInterface(fd, interface, alternate);
    return riftwii::wii::control(fd, 0x01, USB_REQ_SETINTERFACE, alternate, interface, 0, nullptr);
}

extern "C" int __wrap_usleep(useconds_t duration) {
    using namespace riftwii::wii;
    if (!limited()) return __real_usleep(duration);
    const std::uint64_t now = clock_now_us();
    if (now >= g_deadline) return 0;
    return __real_usleep(static_cast<useconds_t>(std::min<std::uint64_t>(duration, g_deadline - now)));
}

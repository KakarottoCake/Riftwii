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

#include "log.hpp"
#include "skin.hpp"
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
u8 g_command = 0xff;
u8 g_lun = 0;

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

UsbScanTransfer& scan_transfer() {
    // One private MEM2 buffer, shared only by the thread holding the USB lock.
    // It stays allocated even after a timeout: IOS may still write to it.
    static UsbScanTransfer transfer(skin::Mem2Alloc(16 * 1024), 16 * 1024);
    return transfer;
}

int transfer(const UsbScanRequest& request, void* data) {
    ScanIo io;
    return scan_transfer().run(io, request, data, g_deadline);
}

int control(s32 fd, u8 type, u8 request, u16 value, u16 index, u16 length, void* data) {
    UsbScanRequest message;
    message.device = fd;
    message.control = true;
    message.request_type = type;
    message.request = request;
    message.value = value;
    message.index = index;
    message.length = length;
    return transfer(message, data);
}

void log_storage_reply(s32 fd, u8 endpoint, u16 length, const void* data, int result) {
    const auto* bytes = static_cast<const u8*>(data);
    if ((endpoint & 0x80) == 0 && length == 31 && result == 31 &&
        bytes[0] == 0x55 && bytes[1] == 0x53 && bytes[2] == 0x42 && bytes[3] == 0x43) {
        g_lun = bytes[13];
        g_command = bytes[15];
    }
    // Readiness and sense replies used to disappear inside MountLUN. These
    // distinguish a spinning-up disk from a failed USB transport next time.
    if (result < 0 && !UsbScanExpired()) {
        logf("USB: device %08x logical drive %u command %02x transfer failed (%d).\n",
             static_cast<unsigned>(fd), g_lun, g_command, result);
    } else if ((endpoint & 0x80) != 0 && g_command == 0x03 && length == 18 && result == 18) {
        const bool descriptor_sense = (bytes[0] & 0x7e) == 0x72;
        const u8 key = descriptor_sense ? bytes[1] & 0x0f : bytes[2] & 0x0f;
        const u8 asc = descriptor_sense ? bytes[2] : bytes[12];
        const u8 ascq = descriptor_sense ? bytes[3] : bytes[13];
        logf("USB: device %08x logical drive %u sense key %02x, additional sense %02x/%02x.\n",
             static_cast<unsigned>(fd), g_lun, key, asc, ascq);
    } else if ((endpoint & 0x80) != 0 && length == 13 && result == 13 && bytes[12] != 0) {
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
    g_deadline = limited() ? std::min(g_deadline, end) : end;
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

bool UsbScanLimit::expired() const { return clock_now_us() >= g_deadline; }
bool UsbScanExpired() { return limited() && clock_now_us() >= g_deadline; }
bool UsbScanPending() { return scan_transfer().pending(); }
}  // namespace riftwii::wii

// libogc's storage calls use asynchronous USB requests followed by their own
// alarm and wait queue. During a scan we finish the request here, using our
// private buffer and shared deadline. Report it inline so libogc never keeps
// a callback to a handle it may close after a timeout. Other threads and reads
// outside a scan keep the library's usual behavior. See docs/USB_SCAN.md.
extern "C" s32 __wrap_USB_WriteBlkMsgAsync(s32 fd, u8 endpoint, u16 length, void* data,
                                          usbcallback callback, void* context) {
    using namespace riftwii::wii;
    if (!limited()) return __real_USB_WriteBlkMsgAsync(fd, endpoint, length, data, callback, context);
    riftwii::UsbScanRequest request;
    request.device = fd;
    request.endpoint = endpoint;
    request.length = length;
    const int result = transfer(request, data);
    log_storage_reply(fd, endpoint, length, data, result);
    if (result < 0) return result;
    if (callback) callback(result, context);
    g_inline_answer = true;
    return 0;
}

extern "C" s32 __wrap_USB_WriteCtrlMsgAsync(s32 fd, u8 type, u8 request, u16 value, u16 index,
                                           u16 length, void* data, usbcallback callback, void* context) {
    using namespace riftwii::wii;
    if (!limited()) return __real_USB_WriteCtrlMsgAsync(fd, type, request, value, index, length, data, callback, context);
    const int result = control(fd, type, request, value, index, length, data);
    if (result < 0) return result;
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

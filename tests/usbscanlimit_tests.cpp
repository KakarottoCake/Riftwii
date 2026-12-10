// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "usbscanlimit.hpp"
#include "riftwii/usbscan.hpp"
#include <gccore.h>

#include <array>
#include <cstring>
#include <iostream>
#include <unistd.h>

extern "C" {
s32 __wrap_USB_WriteBlkMsgAsync(s32, u8, u16, void*, usbcallback, void*);
s32 __wrap_USB_WriteCtrlMsgAsync(s32, u8, u8, u16, u16, u16, void*, usbcallback, void*);
s32 __wrap_USB_ClearHalt(s32, u8);
s32 __wrap_USB_GetConfiguration(s32, u8*);
s32 __wrap_USB_SetConfiguration(s32, u8);
s32 __wrap_USB_SetAlternativeInterface(s32, u8, u8);
s32 __wrap_SYS_SetAlarm(syswd_t, const timespec*, alarmcallback, void*);
int __wrap_usleep(useconds_t);
}

namespace {
int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { \
    std::cerr << "Failed at line " << __LINE__ << ": " #condition "\n"; \
    ++failures; } } while (0)
std::uint64_t clock_us = 0;
std::uint64_t latency_us = 1000;
std::uint64_t answer_at = 0;
lwp_t thread = 1;
usbcallback pending_callback = nullptr;
void* pending_context = nullptr;
void* pending_buffer = nullptr;
u16 pending_length = 0;
int submitted = 0;
int alarms = 0;
int unbounded_controls = 0;
int storage_lock_depth = 0;
int abandoned_logs = 0;
int exhausted_logs = 0;
int allocations = 0;

struct SavedRequest {
    usbcallback callback = nullptr;
    void* context = nullptr;
    void* buffer = nullptr;
    u16 length = 0;

    void finish() {
        if (length != 0) std::memset(buffer, 0x19, length);
        if (callback) callback(length, context);
        callback = nullptr;
    }
};

SavedRequest detach_request() {
    const SavedRequest saved{pending_callback, pending_context, pending_buffer, pending_length};
    pending_callback = nullptr;
    return saved;
}

void finish() {
    if (pending_length != 0) std::memset(pending_buffer, 0x42, pending_length);
    const auto callback = pending_callback;
    pending_callback = nullptr;
    if (callback) callback(pending_length, pending_context);
}

s32 record(s32 result, void* context) {
    *static_cast<s32*>(context) = result;
    return 0;
}

s32 storage_read(void* buffer, u16 length) {
    s32 answer = -10010;
    const s32 queued = __wrap_USB_WriteBlkMsgAsync(123, 0x81, length, buffer, record, &answer);
    if (queued < 0) return queued;
    const timespec duration{2, 0};
    // The real storage library installs its timer after submitting. The
    // inline answer must suppress exactly this timer, not unrelated timers.
    __wrap_SYS_SetAlarm(1, &duration, nullptr, nullptr);
    return answer;
}
}

extern "C" lwp_t LWP_GetSelf() { return thread; }
extern "C" std::uint64_t gettime() { return clock_us; }
extern "C" int __real_usleep(useconds_t duration) {
    clock_us += duration;
    if (pending_callback && clock_us >= answer_at) finish();
    return 0;
}
extern "C" s32 __real_USB_WriteBlkMsgAsync(s32, u8, u16 length, void* buffer, usbcallback callback, void* context) {
    EXPECT(pending_callback == nullptr);
    EXPECT((length == 0) == (buffer == nullptr));
    ++submitted;
    pending_callback = callback;
    pending_context = context;
    pending_buffer = buffer;
    pending_length = length;
    answer_at = clock_us + latency_us;
    return 0;
}
extern "C" s32 __real_USB_WriteCtrlMsgAsync(s32 fd, u8, u8, u16, u16, u16 length,
                                           void* buffer, usbcallback callback, void* context) {
    return __real_USB_WriteBlkMsgAsync(fd, 0x80, length, buffer, callback, context);
}
extern "C" s32 __real_SYS_SetAlarm(syswd_t, const timespec*, alarmcallback, void*) {
    ++alarms;
    return 0;
}
extern "C" s32 __real_USB_ClearHalt(s32, u8) {
    ++unbounded_controls;
    return 0;
}
extern "C" s32 __real_USB_GetConfiguration(s32, u8*) {
    ++unbounded_controls;
    return 0;
}
extern "C" s32 __real_USB_SetConfiguration(s32, u8) {
    ++unbounded_controls;
    return 0;
}
extern "C" s32 __real_USB_SetAlternativeInterface(s32, u8, u8) {
    ++unbounded_controls;
    return 0;
}

namespace riftwii::wii {
void LockUsbScan() { ++storage_lock_depth; }
void UnlockUsbScan() { --storage_lock_depth; }
void logf(const char* format, ...) {
    if (std::strstr(format, "keeping its buffer reserved")) ++abandoned_logs;
    if (std::strstr(format, "this scan cannot submit another request")) ++exhausted_logs;
}
namespace skin {
unsigned char* Mem2Alloc(std::size_t size) {
    static std::array<unsigned char, riftwii::UsbScanPool::kSlots * 16 * 1024> buffer;
    ++allocations;
    EXPECT(size <= buffer.size());
    return buffer.data();
}
}
}

int main() {
    using namespace riftwii::wii;
    std::array<unsigned char, 32> caller{};
    {
        UsbScanLimit scan(10000);
        EXPECT(storage_lock_depth == 1);
        EXPECT(storage_read(caller.data(), caller.size()) == 32);
        EXPECT(caller[0] == 0x42);
        EXPECT(alarms == 0);
        u8 configuration = 0;
        EXPECT(__wrap_USB_GetConfiguration(123, &configuration) == 1);
        EXPECT(configuration == 0x42);
        EXPECT(__wrap_USB_SetConfiguration(123, 1) == 0);
        EXPECT(__wrap_USB_SetAlternativeInterface(123, 0, 0) == 0);
        EXPECT(__wrap_USB_ClearHalt(123, 0x81) == 0);
        EXPECT(unbounded_controls == 0);
        // The other threads keep ordinary asynchronous USB and alarms.
        thread = 2;
        EXPECT(__wrap_USB_ClearHalt(123, 0x81) == 0);
        EXPECT(unbounded_controls == 1);
        const timespec duration{1, 0};
        __wrap_SYS_SetAlarm(2, &duration, nullptr, nullptr);
        EXPECT(alarms == 1);
        thread = 1;
        latency_us = 70000000;
        EXPECT(storage_read(caller.data(), caller.size()) == -10008);
        EXPECT(UsbScanPending());
        caller.fill(0xa5);
        const int before = submitted;
        EXPECT(storage_read(caller.data(), caller.size()) == -10008);
        EXPECT(submitted == before);
        __wrap_usleep(20000000);
        EXPECT(clock_us == 10000000);
        EXPECT(scan.expired());
        __wrap_usleep(1000000);
        EXPECT(clock_us == 10000000);
    }
    // Keep the old request unanswered, as if its drive had been unplugged
    // and its handle closed. Ordinary reads must pass through immediately.
    SavedRequest old_request = detach_request();
    EXPECT(!UsbScanPending());
    EXPECT(caller[0] == 0xa5);
    latency_us = 1000;
    {
        UsbScanLimit no_requests(10000);
        EXPECT(!UsbScanPending());
    }
    s32 replacement_answer = -1;
    EXPECT(__wrap_USB_WriteBlkMsgAsync(456, 0x81, caller.size(), caller.data(),
                                      record, &replacement_answer) == 0);
    EXPECT(pending_buffer == caller.data());
    finish();
    EXPECT(replacement_answer == 32);
    {
        UsbScanLimit outer(10000);
        EXPECT(storage_lock_depth == 1);
        {
            UsbScanLimit inner(5000);
            EXPECT(storage_lock_depth == 2);
            EXPECT(!UsbScanPending());
            __wrap_usleep(6000000);
            EXPECT(clock_us == 15000000);
            EXPECT(UsbScanExpired());
        }
        EXPECT(!UsbScanExpired());
        EXPECT(storage_lock_depth == 1);
        EXPECT(storage_read(caller.data(), caller.size()) == 32);
        EXPECT(pending_buffer != old_request.buffer);
        EXPECT(pending_context != old_request.context);
        EXPECT(abandoned_logs == 1);
        EXPECT(alarms == 1);
    }
    // The replacement scan succeeded without the old reply. That reply can
    // still arrive safely after both callers' stack frames have gone away.
    caller.fill(0xa5);
    old_request.finish();
    EXPECT(caller[0] == 0xa5);
    EXPECT(!UsbScanExpired());
    EXPECT(storage_lock_depth == 0);
    __wrap_USB_ClearHalt(123, 0x81);
    EXPECT(unbounded_controls == 2);
    // Listing after mounting has no scan deadline, even on the same thread.
    // USB requests, retry sleeps and alarms must all return to libogc.
    const std::uint64_t listing_started = clock_us;
    __wrap_usleep(45000000);
    EXPECT(clock_us == listing_started + 45000000);
    EXPECT(!UsbScanExpired());
    s32 ordinary_answer = -1;
    const int before_listing = submitted;
    EXPECT(__wrap_USB_WriteBlkMsgAsync(123, 0x81, caller.size(), caller.data(),
                                      record, &ordinary_answer) == 0);
    EXPECT(submitted == before_listing + 1);
    EXPECT(ordinary_answer == -1);
    const timespec duration{2, 0};
    __wrap_SYS_SetAlarm(3, &duration, nullptr, nullptr);
    EXPECT(alarms == 2);
    finish();
    EXPECT(ordinary_answer == 32);

    // Preserve the reviewer's fix: an unused inline-answer marker must not
    // suppress an unrelated alarm after the outermost readiness scope ends.
    {
        UsbScanLimit readiness(10000);
        s32 inline_answer = -1;
        EXPECT(__wrap_USB_WriteBlkMsgAsync(123, 0x81, caller.size(), caller.data(),
                                          record, &inline_answer) == 0);
        EXPECT(inline_answer == 32);
    }
    {
        UsbScanLimit next_readiness(10000);
        __wrap_SYS_SetAlarm(4, &duration, nullptr, nullptr);
        EXPECT(alarms == 3);
    }

    std::array<SavedRequest, riftwii::UsbScanPool::kSlots> stuck;
    const int abandoned_before = abandoned_logs;
    for (std::size_t i = 0; i < stuck.size(); ++i) {
        {
            UsbScanLimit readiness(10000);
            latency_us = 70000000;
            EXPECT(storage_read(caller.data(), caller.size()) == -10008);
            EXPECT(UsbScanPending());
            __wrap_usleep(10000000);
        }
        stuck[i] = detach_request();
        EXPECT(!UsbScanPending());
        for (std::size_t j = 0; j < i; ++j) {
            EXPECT(stuck[i].buffer != stuck[j].buffer);
            EXPECT(stuck[i].context != stuck[j].context);
        }
    }
    {
        UsbScanLimit readiness(10000);
        const int before = submitted;
        EXPECT(storage_read(caller.data(), caller.size()) == riftwii::UsbScanPool::kExhausted);
        EXPECT(storage_read(caller.data(), caller.size()) == riftwii::UsbScanPool::kExhausted);
        EXPECT(UsbScanExhausted());
        EXPECT(submitted == before);
        EXPECT(exhausted_logs == 1);
        EXPECT(abandoned_logs == abandoned_before + 4);
    }
    caller.fill(0xa5);
    stuck[1].finish();
    EXPECT(caller[0] == 0xa5);
    {
        UsbScanLimit readiness(10000);
        latency_us = 1000;
        EXPECT(storage_read(caller.data(), caller.size()) == 32);
        EXPECT(!UsbScanExhausted());
        EXPECT(pending_buffer == stuck[1].buffer);
    }
    caller.fill(0xa5);
    for (auto& request : stuck) {
        // Completed slots may already have been reused by a newer request.
        if (request.callback) request.finish();
    }
    EXPECT(caller[0] == 0xa5);
    EXPECT(allocations == 1);
    return failures == 0 ? 0 : 1;
}

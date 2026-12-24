// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "usbscanlimit.hpp"
#include "riftwii/mem2ledger.hpp"
#include "riftwii/usbscan.hpp"
#include <gccore.h>

#include <array>
#include <cstring>
#include <cstdarg>
#include <cstdio>
#include <iostream>
#include <string>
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
bool fail_allocation = true;
bool pending_control = false;
int queue_result = 0;
int reply_result = 0;
std::uint64_t recovery_delay_us = 0;
std::string last_log;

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
    const int result = reply_result < 0 ? reply_result : pending_length + (pending_control ? 8 : 0);
    if (callback) callback(result, pending_context);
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
    if (answer < 0) __wrap_USB_ClearHalt(123, 0x81);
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
    if (queue_result < 0) return queue_result;
    pending_control = false;
    pending_callback = callback;
    pending_context = context;
    pending_buffer = buffer;
    pending_length = length;
    answer_at = clock_us + latency_us;
    return 0;
}
extern "C" s32 __real_USB_WriteCtrlMsgAsync(s32 fd, u8, u8, u16, u16, u16 length,
                                           void* buffer, usbcallback callback, void* context) {
    const s32 result = __real_USB_WriteBlkMsgAsync(fd, 0x80, length, buffer, callback, context);
    pending_control = true;
    return result;
}
extern "C" s32 __real_SYS_SetAlarm(syswd_t, const timespec*, alarmcallback, void*) {
    ++alarms;
    return 0;
}
extern "C" s32 __real_USB_ClearHalt(s32, u8) {
    ++unbounded_controls;
    clock_us += recovery_delay_us;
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
    char message[512];
    va_list arguments;
    va_start(arguments, format);
    std::vsnprintf(message, sizeof(message), format, arguments);
    va_end(arguments);
    last_log = message;
}
namespace skin {
unsigned char* Mem2Alloc(std::size_t size, riftwii::Mem2Part) {
    static std::array<unsigned char, riftwii::UsbScanPool::kSlots * 16 * 1024> buffer;
    ++allocations;
    EXPECT(size <= buffer.size());
    if (fail_allocation) return nullptr;
    return buffer.data();
}
}
}

int main() {
    using namespace riftwii::wii;
    std::array<unsigned char, 32> caller{};
    {
        UsbScanLimit failed_allocation(10000);
        EXPECT(UsbScanAllocationFailed());
        EXPECT(!UsbScanExhausted());
        const int before = submitted;
        EXPECT(storage_read(caller.data(), caller.size()) == -22);
        EXPECT(submitted == before);
    }
    fail_allocation = false;
    {
        UsbScanLimit scan(10000);
        EXPECT(!UsbScanAllocationFailed());
        EXPECT(storage_lock_depth == 1);
        EXPECT(storage_read(caller.data(), caller.size()) == 32);
        EXPECT(caller[0] == 0x42);
        EXPECT(alarms == 0);
        u8 configuration = 0;
        EXPECT(__wrap_USB_GetConfiguration(123, &configuration) == 9);
        EXPECT(configuration == 0x42);
        EXPECT(__wrap_USB_SetConfiguration(123, 1) == 8);
        EXPECT(__wrap_USB_SetAlternativeInterface(123, 0, 0) == 8);
        EXPECT(__wrap_USB_ClearHalt(1, 0x81) == 8);  // V0 uses CLEAR_FEATURE.
        EXPECT(__wrap_USB_ClearHalt(123, 0x81) == 0);
        EXPECT(unbounded_controls == 1);  // V5 keeps libogc's cancellation.
        // The other threads keep ordinary asynchronous USB and alarms.
        thread = 2;
        EXPECT(__wrap_USB_ClearHalt(123, 0x81) == 0);
        EXPECT(unbounded_controls == 2);
        const timespec duration{1, 0};
        __wrap_SYS_SetAlarm(2, &duration, nullptr, nullptr);
        EXPECT(alarms == 1);
        thread = 1;
        latency_us = 70000000;
        EXPECT(storage_read(caller.data(), caller.size()) == -10008);
        EXPECT(UsbScanPending());
        EXPECT(UsbScanPending(123));
        EXPECT(!UsbScanPending(456));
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
    EXPECT(unbounded_controls == 3);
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
        EXPECT(!UsbScanExhausted());  // The previous scan's shortage is not inherited.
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
    EXPECT(allocations == 2);

    // A completed IOS error reaches libogc's callback and endpoint cleanup.
    // Queue rejection and an unanswered request cannot safely do that.
    {
        UsbScanLimit readiness(10000);
        reply_result = -9;
        const int recovery_before = unbounded_controls;
        const int alarms_before = alarms;
        EXPECT(storage_read(caller.data(), caller.size()) == -9);
        EXPECT(unbounded_controls == recovery_before + 1);
        EXPECT(alarms == alarms_before);
        queue_result = -7;
        EXPECT(storage_read(caller.data(), caller.size()) == -7);
        EXPECT(unbounded_controls == recovery_before + 1);
        queue_result = 0;
        reply_result = 0;
    }

    {
        UsbScanLimit readiness(10000);
        std::array<unsigned char, 31> command{};
        std::memcpy(command.data(), "USBC", 4);
        command[13] = 2;
        command[15] = 0x03;
        s32 answer = -1;
        EXPECT(__wrap_USB_WriteBlkMsgAsync(123, 0x02, command.size(), command.data(), record, &answer) == 0);
        __wrap_SYS_SetAlarm(5, &duration, nullptr, nullptr);
        reply_result = -9;
        EXPECT(__wrap_USB_WriteBlkMsgAsync(123, 0x81, caller.size(), caller.data(), record, &answer) == 0);
        EXPECT(last_log.find("logical drive 2 command 03") != std::string::npos);
        __wrap_SYS_SetAlarm(6, &duration, nullptr, nullptr);
        EXPECT(__wrap_USB_WriteBlkMsgAsync(456, 0x81, caller.size(), caller.data(), record, &answer) == 0);
        EXPECT(answer == -9);
        EXPECT(last_log.find("logical drive and command are unknown") != std::string::npos);
        __wrap_SYS_SetAlarm(7, &duration, nullptr, nullptr);
        reply_result = 0;
    }
    {
        UsbScanLimit readiness(1);
        latency_us = 70000000;
        EXPECT(storage_read(caller.data(), caller.size()) == -10008);
        EXPECT(UsbScanExpired());
        EXPECT(last_log.find("transfer failed") != std::string::npos);
        EXPECT(last_log.find("unknown") != std::string::npos);
    }
    SavedRequest final_request = detach_request();
    final_request.finish();
    {
        UsbScanLimit readiness(1);
        recovery_delay_us = 2000;
        EXPECT(__wrap_USB_ClearHalt(123, 0x81) == -10008);
        const int before = unbounded_controls;
        EXPECT(__wrap_USB_ClearHalt(123, 0x81) == -10008);
        EXPECT(unbounded_controls == before);
        recovery_delay_us = 0;
    }
    {
        UsbScanLimit readiness(10000);
        latency_us = 70000000;
        EXPECT(storage_read(caller.data(), caller.size()) == -10008);
        SavedRequest stalled = detach_request();
        latency_us = 1000;
        s32 answer = -1;
        EXPECT(__wrap_USB_WriteBlkMsgAsync(456, 0x81, caller.size(), caller.data(), record, &answer) == 0);
        EXPECT(answer == 32);
        EXPECT(UsbScanPending(123));
        EXPECT(!UsbScanPending(456));
        EXPECT(pending_buffer != stalled.buffer);
        __wrap_SYS_SetAlarm(8, &duration, nullptr, nullptr);
        const int before = submitted;
        EXPECT(storage_read(caller.data(), caller.size()) == -10008);
        EXPECT(submitted == before);
        caller.fill(0xa5);
        stalled.finish();
        EXPECT(caller[0] == 0xa5);
        EXPECT(!UsbScanPending(123));
    }
    {
        // A sector read outside a scan: 8 sectors, first of 512 bytes each,
        // then of the 4096 the drive began to give while it was plugged in.
        latency_us = 1000;
        std::array<unsigned char, 31> command{};
        std::memcpy(command.data(), "USBC", 4);
        command[9] = 0x10;  // 4096 bytes, lowest byte first
        command[15] = 0x28;
        command[23] = 8;
        s32 answer = -1;
        const auto send = [&](u8 endpoint) {
            return __wrap_USB_WriteBlkMsgAsync(123, endpoint, command.size(), command.data(), record, &answer);
        };
        UsbExpectSectorBytes(512);
        int before = submitted;
        EXPECT(send(0x02) == 0);
        EXPECT(submitted == before + 1);
        finish();
        std::memcpy(command.data(), "USBC", 4);
        std::memset(command.data() + 4, 0, command.size() - 4);
        command[9] = 0x80;  // 32768 bytes
        command[15] = 0x28;
        command[23] = 8;
        before = submitted;
        EXPECT(send(0x02) < 0);
        EXPECT(submitted == before);
        EXPECT(last_log.find("another sector size") != std::string::npos);
        // Nothing to compare with before a drive is mounted.
        UsbExpectSectorBytes(0);
        EXPECT(send(0x02) == 0);
        EXPECT(submitted == before + 1);
        finish();
    }
    return failures == 0 ? 0 : 1;
}

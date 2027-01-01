// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "d2xsd.hpp"
#include "mem1tail.h"
#ifdef RIFTWII_TEST_BUILD
#include "../../runtime/ios/iosrt.h"
#endif

#include <gccore.h>
#include <ogc/cache.h>
#include <ogc/ipc.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>
#include <sdcard/wiisd_io.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace riftwii::wii {
namespace {

// d2x cIOS sdhc-module: IOCTLV commands; each returns 0 on success.
constexpr u32 kInit = 0x01;
constexpr u32 kRead = 0x02;
constexpr u32 kWrite = 0x03;
constexpr u32 kIsInserted = 0x04;
constexpr u32 kSectorBytes = 512;
// IOS_Open's answer while no module has registered the device yet.
constexpr s32 kNoSuchDevice = -6;
constexpr u32 kBounceSectors = 64;

char g_path[] ATTRIBUTE_ALIGN(32) = "/dev/sdio/sdhc";
// The handle and the driver choice belong to the IOS that was running
// when they were made, and d2x_sd_forget drops both before every IOS
// reload (reload_ios). A handle kept across a reload is a dead
// descriptor: the next open would have returned it without opening or
// starting the new IOS's device, and every read through it failed.
s32 g_fd = -1;
bool g_active = false;
// hold_sd_for_d2x_fat: read by the menu's other threads (covers, screenshots)
// through sd_interface while the launch thread sets it.
std::atomic<bool> g_held_by_fat{false};
#ifdef RIFTWII_TEST_BUILD
std::atomic<bool> g_held_by_piece{false};
std::atomic<bool> g_shared_by_piece{false};
std::atomic<bool> g_piece_writes{false};
std::atomic<bool> g_piece_writes_over{false};
std::atomic<bool> g_writes_in_doubt{false};
std::atomic<bool> g_kept_unwritten{false};
std::atomic<bool> g_left_alone{false};
[[gnu::always_inline]] inline bool unwritten() { return g_kept_unwritten || g_left_alone; }
std::atomic<u32> g_failed_writes{0};
std::atomic<bool> g_failed_card_writes{false};
std::atomic<bool> g_first_failure_ends_writes{false};
std::atomic<bool> g_fail_next_write{false};
s32 g_last_answer = 0;  // IOS's own, to the last read or write
// From the first write that did not surely go well, nobody knows what else the card would
// make of another one: all writes end there, for every driver and whoever asks.
bool write_failed() {
    keep_sd_unwritten();
    ++g_failed_writes;
    return false;
}
[[gnu::always_inline]] inline bool piece_writes() { return g_piece_writes && !g_piece_writes_over; }
[[gnu::always_inline]] inline bool shared() { return g_held_by_piece && g_shared_by_piece; }
[[gnu::always_inline]] inline bool held() { return g_held_by_fat || (g_held_by_piece && !g_shared_by_piece); }
// For what drives the slot itself.
[[gnu::always_inline]] inline bool slot_held() { return g_held_by_fat || g_held_by_piece; }
#else
[[gnu::always_inline]] inline bool slot_held() { return g_held_by_fat; }
[[gnu::always_inline]] inline bool held() { return g_held_by_fat; }
#endif
// Why the last d2x_sd_open failed, for the launch's error message: libfat
// mounts through io_startup, which has nowhere to put it.
std::string g_last_error;
u32 g_args[8] ATTRIBUTE_ALIGN(32);
ioctlv g_vec[3] ATTRIBUTE_ALIGN(32);
// After the libraries, so that the scan stack gets the room mem1tail.h
// describes; nothing is written to it before main.
auto& g_bounce = riftwii_d2xsd_bounce;
static_assert(sizeof(g_bounce) == kBounceSectors * kSectorBytes, "mem1tail.h's buffer must hold the bounce");

bool transfer(u32 command, u32 sector, u32 count, void* buffer) {
    if (g_fd < 0 || count == 0) return false;
    g_args[0] = sector;
    g_args[1] = count;
    g_vec[0].data = &g_args[0];
    g_vec[0].len = 4;
    g_vec[1].data = &g_args[1];
    g_vec[1].len = 4;
    g_vec[2].data = buffer;
    g_vec[2].len = count * kSectorBytes;
    const bool write = command == kWrite;
    const s32 answer = IOS_Ioctlv(g_fd, command, write ? 3 : 2, write ? 0 : 1, g_vec);
#ifdef RIFTWII_TEST_BUILD
    g_last_answer = answer;
#endif
    return answer == 0;
}

// Through the aligned bounce buffer unless the caller's already is.
bool chunked(u32 command, u32 sector, u32 count, u8* data) {
    if ((reinterpret_cast<std::uintptr_t>(data) & 31) == 0) {
        if (command == kWrite) DCFlushRange(data, count * kSectorBytes);
        const bool ok = transfer(command, sector, count, data);
        if (command == kRead) DCInvalidateRange(data, count * kSectorBytes);
        return ok;
    }
    while (count) {
        const u32 n = std::min(count, kBounceSectors);
        if (command == kWrite) {
            std::memcpy(g_bounce, data, n * kSectorBytes);
            DCFlushRange(g_bounce, n * kSectorBytes);
        }
        if (!transfer(command, sector, n, g_bounce)) return false;
        if (command == kRead) {
            DCInvalidateRange(g_bounce, n * kSectorBytes);
            std::memcpy(data, g_bounce, n * kSectorBytes);
        }
        sector += n;
        count -= n;
        data += n * kSectorBytes;
    }
    return true;
}

#ifdef RIFTWII_TEST_BUILD
// libfat's writes to the piece. Its cache writes a stretch from the first to the last sector
// that changed, with what lies between as it was read: other files' sectors, or some the
// piece refuses, which would end a change half way. So only what is different on the card
// is written.
bool write_changed(u32 sector, u32 count, const u8* data) {
    while (count != 0) {
        const u32 n = std::min(count, kBounceSectors);
        if (!transfer(kRead, sector, n, g_bounce)) return false;
        DCInvalidateRange(g_bounce, n * kSectorBytes);
        bool changed[kBounceSectors];
        for (u32 i = 0; i < n; ++i)
            changed[i] = std::memcmp(g_bounce + i * kSectorBytes, data + i * kSectorBytes, kSectorBytes) != 0;
        for (u32 at = 0; at < n;) {
            u32 end = at;
            while (end < n && changed[end]) ++end;
            if (end == at) {
                ++at;
                continue;
            }
            const u32 bytes = (end - at) * kSectorBytes;
            std::memcpy(g_bounce, data + at * kSectorBytes, bytes);
            DCFlushRange(g_bounce, bytes);
            if (!transfer(kWrite, sector + at, end - at, g_bounce)) return false;
            at = end;
        }
        sector += n;
        count -= n;
        data += n * kSectorBytes;
    }
    return true;
}
#endif

// libfat's view of the device. shutdown keeps the handle: closing it
// would shut the card down under d2x (the module's close handler does).
bool io_startup() {
    std::string ignored;
    return d2x_sd_open(ignored);
}
bool io_inserted() {
    return g_fd >= 0 && IOS_Ioctlv(g_fd, kIsInserted, 0, 0, nullptr) == 0;
}
bool io_read(sec_t sector, sec_t count, void* buffer) {
    return d2x_sd_read(static_cast<u32>(sector), static_cast<u32>(count), buffer);
}
bool io_write(sec_t sector, sec_t count, const void* buffer) {
#ifdef RIFTWII_TEST_BUILD
    if (shared()) {
        if (unwritten() || !g_writes_in_doubt) return false;
        return (piece_writes() && !held() &&
                write_changed(static_cast<u32>(sector), static_cast<u32>(count), static_cast<const u8*>(buffer))) ||
               write_failed();
    }
#endif
    return d2x_sd_write(static_cast<u32>(sector), static_cast<u32>(count), buffer);
}
bool io_clear() { return true; }
bool io_shutdown() { return true; }

const DISC_INTERFACE g_io = {
    DEVICE_TYPE_WII_SD,
    FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE | FEATURE_WII_SD,
    io_startup,
    io_inserted,
    io_read,
    io_write,
    io_clear,
    io_shutdown,
};

// Every use of the card, libfat's and the raw readers' (the image scan,
// sd: files), one at a time: libogc's SD driver keeps its request in
// static memory. The menu's screenshot thread wrote a PNG while the menu
// thread scanned the card for images: a read failed until its retry and
// the PNG came out broken (a tester's Mario Kart Wii shots).
mutex_t g_lock = LWP_MUTEX_NULL;
struct Locked {
    Locked() {
        if (g_lock == LWP_MUTEX_NULL) LWP_MutexInit(&g_lock, true);
        LWP_MutexLock(g_lock);
    }
    ~Locked() { LWP_MutexUnlock(g_lock); }
};
template <const DISC_INTERFACE* D>
struct Serial {
    static bool startup() { Locked l; return D->startup(); }
    static bool inserted() { Locked l; return D->isInserted(); }
    static bool read(sec_t sector, sec_t count, void* buffer) { Locked l; return D->readSectors(sector, count, buffer); }
    static bool write(sec_t sector, sec_t count, const void* buffer) {
        Locked l;
#ifdef RIFTWII_TEST_BUILD
        if (unwritten()) return false;  // also for a card that is mounted already
        if (!g_fail_next_write.exchange(false) && D->writeSectors(sector, count, buffer)) return true;
        if (g_first_failure_ends_writes) keep_sd_unwritten();  // still under the lock
        g_failed_card_writes = true;
        return false;
#else
        return D->writeSectors(sector, count, buffer);
#endif
    }
    static bool clear() { Locked l; return D->clearStatus(); }
    static bool shutdown() { Locked l; return D->shutdown(); }
    static const DISC_INTERFACE io;
};
template <const DISC_INTERFACE* D>
const DISC_INTERFACE Serial<D>::io = {
    DEVICE_TYPE_WII_SD,         FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE | FEATURE_WII_SD,
    Serial<D>::startup,         Serial<D>::inserted,
    Serial<D>::read,            Serial<D>::write,
    Serial<D>::clear,           Serial<D>::shutdown,
};

// What RiftWii's code gets while d2x's FAT module holds the card: nothing.
bool refused_startup() { return false; }
bool refused_inserted() { return false; }
bool refused_read(sec_t, sec_t, void*) { return false; }
bool refused_write(sec_t, sec_t, const void*) { return false; }
bool refused_clear() { return true; }
bool refused_shutdown() { return true; }
const DISC_INTERFACE g_refused = {
    DEVICE_TYPE_WII_SD, FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE | FEATURE_WII_SD,
    refused_startup,    refused_inserted,
    refused_read,       refused_write,
    refused_clear,      refused_shutdown,
};

#ifdef RIFTWII_TEST_BUILD
// The card as RiftWii's piece in IOS shares it: no writes, but for the write test.
const DISC_INTERFACE g_shared = {
    DEVICE_TYPE_WII_SD,      FEATURE_MEDIUM_CANREAD | FEATURE_WII_SD,
    Serial<&g_io>::startup,  Serial<&g_io>::inserted,
    Serial<&g_io>::read,     refused_write,
    Serial<&g_io>::clear,    Serial<&g_io>::shutdown,
};
// The same with libogc's driver, after keep_sd_unwritten and for sd_interface_only_read.
const DISC_INTERFACE g_only_read = {
    DEVICE_TYPE_WII_SD,           FEATURE_MEDIUM_CANREAD | FEATURE_WII_SD,
    Serial<&__io_wiisd>::startup, Serial<&__io_wiisd>::inserted,
    Serial<&__io_wiisd>::read,    refused_write,
    Serial<&__io_wiisd>::clear,   Serial<&__io_wiisd>::shutdown,
};
#endif

// One try: opened is IOS_Open's answer (the handle, or a negative error).
bool open_device(std::string& error, s32& opened) {
    if (g_fd >= 0) return true;
    const s32 fd = IOS_Open(g_path, 1);
    opened = fd;
    if (fd < 0) {
        error = "cannot open d2x's SD device " + std::string(g_path) + " (" + std::to_string(fd) + ")";
        g_last_error = error;
        return false;
    }
    const s32 ret = IOS_Ioctlv(fd, kInit, 0, 0, nullptr);
    if (ret != 0) {
        IOS_Close(fd);
        error = "d2x's SD device could not start the card (" + std::to_string(ret) + ")";
        g_last_error = error;
        return false;
    }
    g_fd = fd;
    g_last_error.clear();
    return true;
}

}  // namespace

bool d2x_sd_open(std::string& error) {
    s32 opened = 0;
    return open_device(error, opened);
}

bool d2x_sd_open_waiting(std::string& error, int timeout_ms, int& waited_ms) {
    // d2x registers its SD device a little after the new IOS starts
    // answering requests. Where IOS acknowledges RiftWii's first request
    // early (about 150 ms after the reload in the Gecko emulator; a vWii
    // never raises that bit, so RiftWii waits its full 400 ms there), the
    // open came too soon: -6, the card was not remounted, d2x turned down
    // the disc map (-4) or the launch failed a step later, and none of it
    // reached the log, which is on that card. Seen on every SD launch in
    // Gecko: IOS249 lost, the game started on IOS250.
    constexpr int kStepMs = 10;
    // Real time, not the sleeps added up: each try's open and the lock
    // take time of their own.
    const u64 started = gettime();
    for (bool first_try = true;; first_try = false) {
        s32 opened = 0;
        bool open = false;
        {
            // Each try under the card's lock, as libfat's start-up is
            // (Serial::startup): use_d2x_sd is already on, so another
            // thread could be starting the same device.
            Locked lock;
            // No new open once the limit passed while another thread held
            // the card; the first try always runs, and one already under
            // way may end a little after the limit. A device that thread
            // opened meanwhile is used all the same: that needs no open.
            if (!first_try) {
                waited_ms = static_cast<int>(ticks_to_millisecs(gettime() - started));
                if (waited_ms >= timeout_ms && g_fd < 0) return false;
            }
            open = open_device(error, opened);
        }
        waited_ms = static_cast<int>(ticks_to_millisecs(gettime() - started));
        if (open) return true;
        const bool not_there_yet = opened == kNoSuchDevice;
        if (!not_there_yet || waited_ms >= timeout_ms) return false;
        usleep(kStepMs * 1000);
        // The limit passed during the pause: no waiting for the lock for a
        // try that could not start anyway.
        waited_ms = static_cast<int>(ticks_to_millisecs(gettime() - started));
        if (waited_ms >= timeout_ms) return false;
    }
}

void d2x_sd_forget() {
    // Under the card's lock, so a transfer from another thread (the
    // screenshot writer) is never halfway through the handle as it goes.
    Locked lock;
    // reload_ios calls this while the old IOS still runs, so the handle is
    // still its own and is closed properly rather than leaked: if the
    // reload then stops before the new IOS starts, the next open in the
    // same IOS gets a fresh handle and starts the card again.
    if (g_fd >= 0) IOS_Close(g_fd);
    g_fd = -1;
    // The next IOS may have no d2x at all (IOS 58 for the menu): libogc's
    // driver again until a launch picks d2x's for that IOS.
    g_active = false;
    // The hold stays: only a reload that took place ends d2x's FAT module
    // and its emulation (reload_ios ends the hold then).
}

const std::string& d2x_sd_last_error() { return g_last_error; }

std::int32_t d2x_sd_fd() { return g_fd; }

bool d2x_sd_read(std::uint32_t sector, std::uint32_t count, void* buffer) {
    if (held()) return false;
    return chunked(kRead, sector, count, static_cast<u8*>(buffer));
}

bool d2x_sd_write(std::uint32_t sector, std::uint32_t count, const void* buffer) {
#ifdef RIFTWII_TEST_BUILD
    if (unwritten()) return false;
    // Since the piece was told to take writes. One that comes too late, or after its device is
    // gone, is lost as well.
    if (g_writes_in_doubt)
        return (!held() && (!shared() || piece_writes()) &&
                chunked(kWrite, sector, count, static_cast<u8*>(const_cast<void*>(buffer)))) ||
               write_failed();
    if (shared()) return false;
#endif
    if (held()) return false;
    return chunked(kWrite, sector, count, static_cast<u8*>(const_cast<void*>(buffer)));
}

#ifdef RIFTWII_TEST_BUILD
bool ios_piece_refuses_write(std::uint32_t sector, std::uint32_t count, const void* buffer) {
    if (unwritten()) return false;
    if (shared() && piece_writes() && !held() && g_fd >= 0 && count != 0 && count <= kBounceSectors) {
        std::memcpy(g_bounce, buffer, count * kSectorBytes);
        DCFlushRange(g_bounce, count * kSectorBytes);
        g_last_answer = 0;
        if (!transfer(kWrite, sector, count, g_bounce) && g_last_answer == IOSRT_READ_ONLY) return true;
    }
    return write_failed();
}
#endif

void use_d2x_sd(bool on) { g_active = on; }
bool using_d2x_sd() { return g_active; }
const DISC_INTERFACE* sd_interface() {
    if (held()) return &g_refused;
#ifdef RIFTWII_TEST_BUILD
    if (shared()) return piece_writes() && !unwritten() ? &Serial<&g_io>::io : &g_shared;
    if (unwritten()) return g_active ? &g_shared : &g_only_read;
#endif
    return g_active ? &Serial<&g_io>::io : &Serial<&__io_wiisd>::io;
}

void hold_sd_for_d2x_fat(bool held) { g_held_by_fat = held; }
bool sd_held_by_d2x_fat() { return g_held_by_fat; }
#ifdef RIFTWII_TEST_BUILD
void hold_sd_for_ios_piece(bool held) {
    g_shared_by_piece = false;
    g_piece_writes = false;
    g_held_by_piece = held;
}
bool sd_held_by_ios_piece() { return g_held_by_piece; }
void share_sd_with_ios_piece(bool shared, bool writes) {
    if (shared && writes) g_writes_in_doubt = true;
    g_piece_writes = shared && writes;
    g_shared_by_piece = shared;
}
bool sd_shared_by_ios_piece() { return shared(); }
void stop_ios_piece_writes() { g_piece_writes_over = true; }
bool ios_piece_writes_in_doubt() { return g_writes_in_doubt || g_kept_unwritten; }
void ios_piece_writes_went_well() { g_writes_in_doubt = false; }
std::uint32_t failed_ios_piece_writes() { return g_failed_writes; }
void keep_sd_unwritten() {
    g_piece_writes_over = true;
    g_kept_unwritten = true;
}
bool sd_kept_unwritten() { return g_kept_unwritten; }
void leave_sd_alone(bool on) { g_left_alone = on; }
bool sd_write_failed() { return g_failed_card_writes; }
void first_failed_sd_write_ends_all(bool on) { g_first_failure_ends_writes = on; }
void fail_next_sd_write() { g_fail_next_write = true; }
const DISC_INTERFACE* sd_interface_only_read() { return &g_only_read; }
#endif

bool libogc_sd_start() {
    if (slot_held()) return false;
    return __io_wiisd.startup() && __io_wiisd.isInserted();
}

void libogc_sd_stop() {
    // While held, libogc's driver was shut down before d2x's mount and
    // stays down: nothing to stop.
    if (slot_held()) return;
    __io_wiisd.shutdown();
}

bool libogc_sd_inserted() {
    if (slot_held()) return false;
    return __io_wiisd.isInserted();
}

}  // namespace riftwii::wii

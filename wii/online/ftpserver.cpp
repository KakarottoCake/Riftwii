// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ftpserver.hpp"

#include <malloc.h>
#include <network.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <poll.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <utility>

#include "../../plugins/ftp/ftpio.hpp"
#include "../../plugins/ftp/ftprecovery.hpp"
#include "riftwii/parental.hpp"
#include "riftwii/timetext.hpp"
#include "log.hpp"
#include "nanduse.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "plugins.hpp"

namespace riftwii::wii {
namespace {

// Dolphin used 20,320 bytes including the 16 KiB transfer buffer during
// SD transfers, logging and launch. Leave room for Wii USB and ISFS calls.
constexpr unsigned kWorkerStack = 40 * 1024;

struct Shared {
    FtpStatus status;
    ftp::HomeRefresh refresh;
};
Shared shared;

// A status snapshot only. No I/O or allocation with
// interrupts off. The GUI never waits on a socket or the SD card.
struct Critical {
    u32 level;
    Critical() { _CPU_ISR_Disable(level); }
    ~Critical() { _CPU_ISR_Restore(level); }
};

// Allocated only for a live or starting service. The plugin is owned
// by the menu, never by a network job or a callback in the plugin itself.
struct Service {
    ftp::Options config;
    std::string app;
    std::string plugins;
    const rwp_plugin* engine = nullptr;
    u32 address = 0;
    u32 mask = 0;
    // Only this worker can append to the protected FTP log. Check the
    // existing length once per start, then count successful writes.
    int log_bytes = -1;
};
std::unique_ptr<Service> service;
std::string plugin_error;
lwp_t worker = LWP_THREAD_NULL;
#ifdef RIFTWII_TEST_BUILD
// Measure unused space after joining, when neither the plugin nor the
// network stack can still be using the worker's stack.
u8* measured_stack = nullptr;
#endif

// The menu and exit thread can both request a stop. Only one may join
// the worker and return its memory. A second caller must wait for that
// join before it can reload IOS. Neither network job takes this guard.
std::atomic_flag changing = ATOMIC_FLAG_INIT;
struct ServiceChange {
    ServiceChange() {
        while (changing.test_and_set(std::memory_order_acquire)) usleep(1000);
    }
    ~ServiceChange() { changing.clear(std::memory_order_release); }
    ServiceChange(const ServiceChange&) = delete;
};

std::atomic<bool> uses_network{false};
std::atomic<bool> stopping{false};
std::atomic<bool> draining{false};
std::atomic<bool> usb_mounted{false};
std::atomic<unsigned> usb_users{0};
std::atomic<unsigned> usb_pauses{0};
std::atomic<unsigned> usb_generation{0};

// Check the gate and take a hold in the same critical section. Each
// open file keeps its own hold across turns on the FTP worker.
unsigned claim_usb() {
    const Critical lock;
    if (usb_pauses || !usb_mounted) return 0;
    ++usb_users;
    return usb_generation;
}

u32 now() {
    return static_cast<u32>(ticks_to_millisecs(gettime()));
}

void state(FtpState value, FtpFailure failure = FtpFailure::None) {
    const Critical lock;
    shared.status.state = value;
    shared.status.failure = failure;
}

void changed(bool usb) {
    const Critical lock;
    shared.refresh.mark(usb, now());
}

bool append_log(const char* label, u32 peer, const char* detail) {
    constexpr const char* path = "sd:/riftwii/logs/ftp.log";
    constexpr const char* backup = "sd:/riftwii/logs/ftp.old";
    constexpr int limit = 128 * 1024;
    int& bytes = service->log_bytes;
    if (bytes < 0) {
        mkdir("sd:/riftwii/logs", 0777);
        struct stat info = {};
        bytes = 0;
        if (stat(path, &info) == 0)
            bytes = info.st_size >= limit ? limit : static_cast<int>(info.st_size);
    }
    if (bytes >= limit) {
        unlink(backup);
        if (rename(path, backup) != 0) return false;
        bytes = 0;
    }
    const auto stamp = std::time(nullptr);
    std::tm time = {};
    localtime_r(&stamp, &time);
    char prefix[30] = {};
    format_time(prefix, sizeof(prefix), "%H:%M:%S  ", time);
    if (peer) {
        std::snprintf(prefix + 10, sizeof(prefix) - 10, "%u.%u.%u.%u  ",
                      peer >> 24, (peer >> 16) & 255, (peer >> 8) & 255, peer & 255);
    }
    // Keep a complete UTF-8 character at the end of a shortened path.
    int length = strnlen(detail, 87);
    while (length && (detail[length] & 0xc0) == 0x80) --length;
    auto* file = std::fopen(path, "ab");
    if (!file) return false;
    const int written = std::fprintf(file, "%s%.39s%s%.*s\n", prefix, label, length ? " " : "", length, detail);
    if (std::fclose(file) != 0 || written <= 0) return false;
    bytes += written;
    return true;
}

// Only fixed events and validated paths. Never record FTP command lines.
void activity(const char* label, u32 peer = 0, const char* detail = "") {
    if (!append_log(label, peer, detail)) {
        const Critical lock;
        shared.status.log_failed = true;
    }
}

const FtpIo& operations() {
    static const FtpIo functions = [] {
        FtpIo ops;
        ops.last_error = [] { return errno; };
        ops.reset_error = [] { errno = 0; };
        ops.send_once = NetSendOnce;
        ops.nand_open = NandOpen;
        ops.nand_close = NandClose;
        ops.millis = now;
        ops.claim_usb = claim_usb;
        ops.usb_generation = [] { return usb_generation.load(); };
        ops.release_usb = [] {
            const Critical lock;
            if (--usb_users == 0) shared.refresh.usb_closed(now());
        };
        ops.stopping = [] { return stopping.load(); };
        ops.draining = [] { return draining.load(); };
        ops.activity = activity;
        ops.state = state;
        ops.changed = changed;
        ops.valid = [] { return service->config.ready(); };
        ops.matches = [](const char* password) {
            return password_matches(service->config.record, password);
        };
        ops.build = RIFTWII_BUILD_STAMP;
        ops.listening = [](unsigned port) { logf("FTP started on port %u.\n", port); };
        return ops;
    }();
    return functions;
}

void* serve(void*) {
    const auto& config = service->config;
    FtpJob job{&operations(), &shared.status, service->address, service->mask, config.port,
               config.sd, config.usb, config.nand, config.protect, config.remove, config.replace,
               config.log, config.share_logs, config.user.c_str(), service->app.c_str(), service->plugins.c_str()};
    if (service->engine->launch(&job, sizeof(job)) != RWP_LAUNCH_DONE)
        state(FtpState::Failed, FtpFailure::Worker);
    return nullptr;
}

// Only startup uses the shared network job. The long-lived listener runs
// on a separate stack so a cover download can proceed beside it.
void start_job() {
    std::string error;
    in_addr ip = {}, netmask = {};
    if (!NetStart(error, true) || if_configex(&ip, &netmask, nullptr, true, 1) < 0 ||
        !ip.s_addr || !netmask.s_addr) {
        if (service->config.log) activity("Network unavailable");
        state(FtpState::Failed, FtpFailure::Network);
        return;
    }
    service->address = ntohl(ip.s_addr);
    service->mask = ntohl(netmask.s_addr);
    {
        const Critical lock;
        shared.status.address = service->address;
    }
    if (stopping) return;
    void* stack = nullptr;
#ifdef RIFTWII_TEST_BUILD
    measured_stack = static_cast<u8*>(memalign(32, kWorkerStack));
    if (measured_stack) std::memset(measured_stack, 0xa5, kWorkerStack);
    stack = measured_stack;
#endif
    if (LWP_CreateThread(&worker, serve, nullptr, stack, kWorkerStack, 39) < 0) {
        worker = LWP_THREAD_NULL;
        state(FtpState::Failed, FtpFailure::Worker);
    }
}

void stop_service() {
    if (!service) {
        state(FtpState::Off);
        return;
    }
    if (FtpSnapshot().state == FtpState::Starting) {
        stopping = true;
        NetCancelBackground();
        NetWaitForBackground();
    }
    stopping = true;
    if (worker != LWP_THREAD_NULL) {
        LWP_JoinThread(worker, nullptr);
        worker = LWP_THREAD_NULL;
    }
#ifdef RIFTWII_TEST_BUILD
    if (measured_stack) {
        unsigned unused = 0;
        while (unused < kWorkerStack && measured_stack[unused] == 0xa5) ++unused;
        logf("FTP used %u of %u worker stack bytes.\n", kWorkerStack - unused, kWorkerStack);
        std::free(measured_stack);
        measured_stack = nullptr;
    }
#endif
    uses_network = false;
    service.reset();
    plugin::UnloadService("ftp");
    {
        const Critical lock;
        shared.status.address = 0;
        shared.status.nand = false;
        shared.refresh.recent_usb = false;
        shared.status.log_failed = false;
    }
    state(FtpState::Off);
}

}  // namespace

FtpStatus FtpSnapshot() {
    const Critical lock;
    return shared.status;
}

bool FtpStart(const ftp::Options& options) {
    const ServiceChange change;
    if (!options.ready() || !options.warned || NetBackgroundBusy()) return false;
    stop_service();
    if (!options.sd && !options.usb && !options.nand) {
        state(FtpState::Failed, FtpFailure::Storage);
        return false;
    }
    plugin_error.clear();
    const rwp_plugin* engine = plugin::Use("ftp", &plugin_error);
    if (!engine || !engine->launch) {
        plugin::UnloadService("ftp");
        state(FtpState::Failed, FtpFailure::Plugin);
        return false;
    }
    service.reset(new (std::nothrow) Service);
    if (!service) {
        plugin::UnloadService("ftp");
        state(FtpState::Failed, FtpFailure::Worker);
        return false;
    }
    service->engine = engine;
    service->config = options;
    // A direct DOL boot may have no argv. Keep the standard app and
    // plugin folders protected even when there is no custom path.
    if (const char* path = ReadArgv0()) service->app = path;
    service->plugins = plugin::Directory();
    uses_network = true;
    stopping = false;
    draining = false;
    {
        const Critical lock;
        shared.status.log_failed = false;
        shared.status.address = 0;
        shared.status.port = options.port;
        shared.status.nand = options.nand;
    }
    state(FtpState::Starting);
    if (NetRunInBackground(start_job, true, false)) return true;
    state(FtpState::Failed, FtpFailure::Worker);
    return false;
}

const std::string& FtpPluginError() { return plugin_error; }

FtpStatus FtpMenuStatus() {
    // Keep the reason on screen until the next attempt, even once the
    // failed worker and its plugin have been released.
    const auto current = FtpSnapshot();
    if (current.state == FtpState::Failed && !NetBackgroundBusy()) {
        const ServiceChange change;
        const auto status = FtpSnapshot();
        if (service && status.state == FtpState::Failed && !NetBackgroundBusy()) {
            stop_service();
            state(FtpState::Failed, status.failure);
        }
        return status;
    }
    return current;
}

void FtpDrain() {
    draining = true;
}

bool FtpUsesNetwork() { return uses_network.load(); }

void FtpStop() {
    const ServiceChange change;
    stop_service();
}

bool FtpDeferRescan() {
    {
        const Critical lock;
        if (!shared.refresh.defer(ftp::Refresh::Rescan, now(), usb_users != 0, shared.status.data_ports != 0)) {
            // This button press will already refresh both lists.
            shared.refresh.pending = ftp::Refresh::None;
            return false;
        }
    }
    logf("Home: USB rescan requested during FTP. Waiting for USB transfers to finish.\n");
    return true;
}

ftp::Refresh FtpRefreshDue() {
    const Critical lock;
    if (shared.refresh.pending == ftp::Refresh::None) return ftp::Refresh::None;
    const bool busy = shared.status.clients || shared.status.state == FtpState::Transferring;
    return shared.refresh.take(now(), busy, usb_users != 0, shared.status.data_ports != 0);
}

void FtpUsbChanged() {
    if (++usb_generation == 0) ++usb_generation;
}

void FtpUsbMounted(bool mounted) {
    if (mounted) FtpUsbChanged();
    usb_mounted = mounted;
}

PauseFtpUsb::PauseFtpUsb(ftp::Refresh scan) {
    {
        // Make the final check and the gate atomic with respect to claim_usb.
        const Critical lock;
        if (scan != ftp::Refresh::None &&
            shared.refresh.defer(scan, now(), usb_users != 0, shared.status.data_ports != 0)) return;
        ++usb_pauses;
        paused = true;
    }
    while (usb_users) usleep(1000);
}

PauseFtpUsb::PauseFtpUsb(bool writing_usb) {
    if (!writing_usb) return;
    const Critical lock;
    busy = usb_users != 0;
    if (busy) return;
    ++usb_pauses;
    paused = true;
}

PauseFtpUsb::~PauseFtpUsb() {
    if (paused) --usb_pauses;
}

}  // namespace riftwii::wii

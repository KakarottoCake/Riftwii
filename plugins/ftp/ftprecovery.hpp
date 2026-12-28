// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cerrno>
#include <cstdio>
#include <cstdint>

#include "riftwii/ftp.hpp"

namespace riftwii::ftp {

constexpr unsigned kDataTimeout = 15000;

// Treat a record left on removable media just like a request from a
// client. It must point back to the same drive and a public, writable file.
inline bool recovery_target(const Options& options, bool usb, const std::string& path) {
    return options.protect && path.size() <= 480 && path.rfind(usb ? "/usb/" : "/sd/", 0) == 0 &&
           writable(path) && resolve(options, "/", path) == path;
}

// Reserve a new private directory before moving anything. This keeps the
// original leaf name and never overwrites another interrupted transaction.
template <class Files>
bool keep_aside(Files& files, const std::string& source, const std::string& target) {
    const auto slash = target.rfind('/');
    if (slash == std::string::npos) return false;
    const auto prefix = target.substr(0, slash + 1) + ".rwftp.saved";
    for (unsigned slot = 0; slot < 16; ++slot) {
        const auto folder = prefix + std::to_string(slot);
        if (files.mkdir(folder.c_str(), 0777) != 0) {
            if (files.last_error() == EEXIST) continue;
            return false;
        }
        const auto name = folder + target.substr(slash);
        if (files.rename(source.c_str(), name.c_str()) == 0) return true;
        files.rmdir(folder.c_str());
        return false;
    }
    return false;
}

// Before the command a client may still be trying to connect. Once the
// command arrives the peer may already have completed TCP setup, even
// though IOS has not yet handed us its socket. Rebinding would reset it.
inline bool retry_passive(bool connected, bool commanded, bool retried, std::uint32_t elapsed) {
    return !connected && !commanded && !retried && elapsed >= 2000 && elapsed < kDataTimeout;
}

inline bool temporary(int result) {
    return result == -EAGAIN || result == -EWOULDBLOCK || result == -EINTR;
}

// USB can report a short or zero-byte write without an error. Retry only
// the unwritten suffix of this private staging file. A sector failure,
// drive reopen or unexpected file length makes replay unsafe. Keep the
// worker bounded even if the file system never makes progress.
template <class Io>
int write_usb_block(const Io& io, int fd, unsigned generation, const unsigned char* block,
                    unsigned size, std::uint64_t offset, unsigned& retries) {
    unsigned done = 0;
    for (unsigned attempt = 0; ; ++attempt) {
        if (io.usb_generation() != generation) return ENODEV;
        const unsigned remaining = size - done;
        io.reset_error();
        const int written = io.write(fd, block + done, remaining);
        if (written == static_cast<int>(remaining)) return io.usb_generation() == generation ? 0 : ENODEV;
        const int error = io.last_error();
        if (error && !temporary(-error)) return error;
        if (attempt == 2 || (written < 0 && !error) || written > static_cast<int>(remaining)) return EIO;
        if (written > 0) done += written;
        if (io.usb_generation() != generation) return ENODEV;
        const auto end = io.lseek(fd, 0, SEEK_END);
        if (end < 0 || static_cast<std::uint64_t>(end) != offset + done) return EIO;
        ++retries;
    }
}

// Some clients close their data socket only after the completion reply.
// Give slow acknowledgments time to arrive without holding other clients.
constexpr unsigned kCloseGrace = 8000;

enum class CloseStep { Wait, Done, Failed, Deadline };

inline CloseStep close_step(int result, std::uint32_t elapsed) {
    if (result == 0) return CloseStep::Done;
    if (!temporary(result)) return CloseStep::Failed;
    return elapsed < kCloseGrace ? CloseStep::Wait : CloseStep::Deadline;
}

// IOS can miss a readiness notification. Probe a recently active upload
// promptly, then return to the normal menu cadence when it goes quiet.
constexpr unsigned kPollIntervalMs = 50;

inline unsigned receive_interval(std::uint32_t elapsed) {
    return elapsed < 100 ? 5 : kPollIntervalMs;
}

// Group changes from one batch. A manual scan may run with an idle
// client connected, but never between consecutive USB files.
struct HomeRefresh {
    static constexpr std::uint32_t quiet_ms = 3000;
    Refresh pending = Refresh::None;
    bool recent_usb = false;
    std::uint32_t last_active = 0;
    std::uint32_t last_usb = 0;

    void mark(bool usb, std::uint32_t time) {
        if (pending == Refresh::None || (usb && pending == Refresh::Card))
            pending = usb ? Refresh::Mounted : Refresh::Card;
        last_active = time;
    }

    void usb_closed(std::uint32_t time) {
        last_usb = time;
        recent_usb = true;
    }

    bool usb_busy(Refresh request, std::uint32_t time, bool open, bool data_pending) {
        if (recent_usb && time - last_usb >= quiet_ms) recent_usb = false;
        // A readback can spend the whole quiet period connecting. Keep
        // the queued scan until that port becomes a file or expires.
        // An idle control connection alone must not hold a manual scan.
        return open || recent_usb || (request == Refresh::Rescan && data_pending);
    }

    // Check both when the button is pressed and when the scan thread
    // reaches USB. A new transfer can start while Home reads the SD card.
    bool defer(Refresh request, std::uint32_t time, bool open, bool data_pending = false) {
        if (!usb_busy(request, time, open, data_pending)) return false;
        if (request == Refresh::Rescan) pending = Refresh::Rescan;
        else mark(true, time);
        return true;
    }

    Refresh take(std::uint32_t time, bool clients, bool usb_open, bool data_pending = false) {
        if (pending == Refresh::None) return Refresh::None;
        if (pending != Refresh::Rescan) {
            if (clients) last_active = time;
            if (time - last_active < quiet_ms) return Refresh::None;
        }
        if (pending != Refresh::Card && usb_busy(pending, time, usb_open, data_pending))
            return Refresh::None;
        const auto result = pending;
        pending = Refresh::None;
        return result;
    }
};

// Each data connection gets its own deadline. Checking a socket or
// transferring on a different client must never extend that deadline.
struct TransferTimer {
    std::uint32_t last_progress = 0;

    int check(int result, std::uint32_t time) {
        if (result > 0) last_progress = time;
        if (temporary(result) && time - last_progress >= kDataTimeout) return -ETIMEDOUT;
        return result;
    }
};

}  // namespace riftwii::ftp

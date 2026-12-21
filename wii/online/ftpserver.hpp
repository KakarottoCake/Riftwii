// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/ftp.hpp"

namespace riftwii::wii {

enum class FtpState { Off, Starting, Listening, Transferring, Failed };
enum class FtpFailure { None, Network, Port, Worker, Connection, Storage };

// A client doesn't send its queue or the final length of an upload.
// Keep the current file separate from successfully completed files.
struct FtpFileProgress {
    enum class State { None, Uploading, Downloading, Complete, Failed };
    State state = State::None;
    std::uint64_t bytes = 0;
    std::uint64_t size = 0;
    std::uint64_t completed_bytes = 0;
    unsigned completed_files = 0;
};

struct FtpStatus {
    FtpState state = FtpState::Off;
    FtpFailure failure = FtpFailure::None;
    unsigned clients = 0;
    unsigned address = 0;
    std::uint16_t port = 0;
    unsigned revision = 0;
    unsigned kib = 0;
    unsigned total_kib = 0;
    bool log_failed = false;
    FtpFileProgress files;

    bool enabled() const {
        return state == FtpState::Starting || state == FtpState::Listening || state == FtpState::Transferring;
    }
};

FtpStatus FtpSnapshot();
// Keep the message separate for translation. Only the worker supplies
// labels, which are string literals, never filenames or login details.
struct FtpEvent {
    char prefix[30] = {};
    const char* label = nullptr;
    char detail[88] = {};
};
FtpEvent FtpActivity(unsigned newest_first);
void FtpClearActivity();
bool FtpStart(const ftp::Options& options);
// Stop accepting commands but let an active transfer finish.
void FtpDrain();
void FtpStop();
bool FtpRefreshDue();

// A USB remount may happen on the drive scan thread. Let the current
// operation finish first, then refuse USB requests until the next mount.
void FtpUsbMounted(bool mounted);

}  // namespace riftwii::wii

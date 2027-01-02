// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/ftp.hpp"

namespace riftwii::wii {

enum class FtpState : std::uint8_t { Off, Starting, Listening, Transferring, Failed };
enum class FtpFailure : std::uint8_t { None, Network, Port, Worker, Connection, Storage, Plugin };

struct FtpStatus {
    FtpState state = FtpState::Off;
    FtpFailure failure = FtpFailure::None;
    bool nand = false;
    bool log_failed = false;
    std::uint8_t clients = 0;
    std::uint8_t data_ports = 0;  // at most one reservation per login
    std::uint16_t port = 0;
    unsigned address = 0;

    bool enabled() const {
        return state == FtpState::Starting || state == FtpState::Listening || state == FtpState::Transferring;
    }
};

FtpStatus FtpSnapshot();
const std::string& FtpPluginError();
FtpStatus FtpMenuStatus();
bool FtpStart(const ftp::Options& options);
// Stop accepting commands but let an active transfer finish.
void FtpDrain();
void FtpStop();
// Remains true until the last worker socket has closed.
bool FtpUsesNetwork();
bool FtpDeferRescan();
ftp::Refresh FtpRefreshDue();

// A USB remount may happen on the drive scan thread. Let the current
// operation finish first, then refuse USB requests until the next mount.
void FtpUsbMounted(bool mounted);
// A failed raw write or a driver reopen makes a staged write unsafe to retry.
void FtpUsbChanged();

// Construct before taking the drive lock. A transfer finishing on another
// thread still needs that lock for its final reads and writes.
struct PauseFtpUsb {
    // Home can keep its old USB list and come back later. A mandatory
    // unmount (launch or shutdown) must still wait for every handle.
    explicit PauseFtpUsb(ftp::Refresh scan = ftp::Refresh::None);
    // Optional writes must never wait on a network peer while Home and
    // Power are held. Non-USB operations leave the gate alone.
    explicit PauseFtpUsb(bool writing_usb);
    bool busy = false;
    bool paused = false;
    ~PauseFtpUsb();
    PauseFtpUsb(const PauseFtpUsb&) = delete;
};

}  // namespace riftwii::wii

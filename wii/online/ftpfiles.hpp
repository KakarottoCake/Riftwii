// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/ftp.hpp"

namespace riftwii::wii {

using FtpBuffer = unsigned char[16384];

// File operations see only paths accepted by the FTP session.
struct FtpStream {
    // Listing diagnostics only. Never cache the names of files on a drive.
    unsigned entries = 0;
    std::string roots;

    virtual bool send(const void* data, unsigned size) = 0;
    virtual int receive(void* data, unsigned size) = 0;
    virtual void progress(unsigned long long bytes, unsigned long long total) = 0;
};

bool FtpDirectory(const std::string& path);
std::string FtpMachineInfo(const std::string& path);
bool FtpSize(const std::string& path, unsigned long long& size);
bool FtpModify(const ftp::Request& request);
bool FtpTransfer(const ftp::Options& options, const ftp::Request& request, FtpStream& stream);

}  // namespace riftwii::wii

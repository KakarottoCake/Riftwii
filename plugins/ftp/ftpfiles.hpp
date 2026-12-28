// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ftpintegrity.hpp"
#include "riftwii/ftp.hpp"

#include <dirent.h>
#include <memory>
#include <vector>

namespace riftwii::wii {

using FtpBuffer = unsigned char[16384];

// File operations see only paths accepted by the FTP session.
struct FtpStream {
    // Listing diagnostics only. Never cache the names of files on a drive.
    unsigned entries = 0;
    bool recovery_failed = false;
    std::string roots;

    const char* storage_stage = nullptr;
    int storage_error = 0;
    unsigned write_retries = 0;
    bool mismatch = false;

    bool verification_failure(const char* stage) {
        mismatch = true;
        return storage_failure(stage, 0);
    }

    bool storage_failure(const char* operation, int result) {
        storage_stage = operation;
        storage_error = result;
        return false;
    }

    unsigned long long transferred = 0;
};

// Only active uploads need a private, aligned disk block. Network reads,
// directory listings and downloads can still reuse the worker's scratch space.
struct alignas(32) FtpUpload {
    FtpBuffer block;
    ftp::UploadIntegrity hash;
    unsigned used = 0;
    unsigned usb_generation = 0;
    unsigned long long verified = 0;
    bool checking = false;
    bool eof = false;

    struct Release {
        void operator()(FtpUpload* upload) const;
    };
};

bool FtpRecover(const ftp::Options& options, bool usb);

struct FtpFile {
    std::unique_ptr<FtpUpload, FtpUpload::Release> upload;
    int fd = -1;
    bool nand = false;
    bool replace = false;
    std::string scratch;
    unsigned long long length = 0;
    unsigned owner = 0;
    unsigned short group = 0;
    unsigned char flags = 0, user = 3, team = 3, other = 0;

    bool begin(const ftp::Options& options, const ftp::Request& request, FtpStream& stream);
    bool close_handle(FtpStream& stream);
    bool write(FtpStream& stream, const FtpBuffer& buffer, unsigned bytes, const std::string& expected);
    int verify_block(FtpStream& stream);
    int read(FtpStream& stream, FtpBuffer& buffer);
    bool finish(const ftp::Request& request, FtpStream& stream, bool ok);
};

bool FtpDirectory(const std::string& path);
std::string FtpMachineInfo(const std::string& path);
bool FtpSize(const std::string& path, unsigned long long& size);
bool FtpModify(const ftp::Request& request);
// Keep a cursor, not a second transfer buffer. ISFS returns a bounded
// list of names in one call. FAT stays open only until completion or abort.
struct FtpListing {
    DIR* directory = nullptr;
    std::vector<std::string> names;
    unsigned cursor = 0;
    bool done = false;
    bool begin(const ftp::Options& options, const ftp::Request& request, FtpStream& stream);
    int read(const ftp::Options& options, const ftp::Request& request, FtpStream& stream, FtpBuffer& buffer);
    ~FtpListing();
};

}  // namespace riftwii::wii

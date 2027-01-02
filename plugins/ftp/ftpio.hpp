// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <dirent.h>
#include <fcntl.h>
#include <gccore.h>
#include <malloc.h>
#include <network.h>
#include <poll.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include "ftpserver.hpp"

// Private, build-stamped interface. Only plain data and native function
// pointers cross the boundary. The launcher owns all handles and strings
// referenced by this request until it joins the server thread.
namespace riftwii::wii {

struct FtpIo {
    decltype(&::net_close) net_close = &::net_close;
    decltype(&::net_fcntl) net_fcntl = &::net_fcntl;
    decltype(&::net_getsockopt) net_getsockopt = &::net_getsockopt;
    decltype(&::net_setsockopt) net_setsockopt = &::net_setsockopt;
    decltype(&::net_bind) net_bind = &::net_bind;
    decltype(&::net_listen) net_listen = &::net_listen;
    decltype(&::net_socket) net_socket = &::net_socket;
    decltype(&::net_connect) net_connect = &::net_connect;
    decltype(&::net_accept) net_accept = &::net_accept;
    decltype(&::net_poll) net_poll = &::net_poll;
    decltype(&::net_shutdown) net_shutdown = &::net_shutdown;
    decltype(&::net_recv) net_recv = &::net_recv;
    decltype(&::usleep) usleep = &::usleep;
    decltype(&::strcasecmp) strcasecmp = &::strcasecmp;
    decltype(&::opendir) opendir = &::opendir;
    decltype(&::closedir) closedir = &::closedir;
    decltype(&::readdir) readdir = &::readdir;
    decltype(&::stat) stat = &::stat;
    decltype(&::statvfs) statvfs = &::statvfs;
    decltype(&::open) open = &::open;
    decltype(&::lseek) lseek = &::lseek;
    decltype(&::read) read = &::read;
    decltype(&::write) write = &::write;
    decltype(&::close) close = &::close;
    decltype(&::rename) rename = &::rename;
    decltype(&::mkdir) mkdir = &::mkdir;
    decltype(&::rmdir) rmdir = &::rmdir;
    decltype(&::unlink) unlink = &::unlink;
    decltype(&::memalign) memalign = &::memalign;
    decltype(&::ISFS_ReadDir) ISFS_ReadDir = &::ISFS_ReadDir;
    decltype(&::ISFS_Open) ISFS_Open = &::ISFS_Open;
    decltype(&::ISFS_GetFileStats) ISFS_GetFileStats = &::ISFS_GetFileStats;
    decltype(&::ISFS_Close) ISFS_Close = &::ISFS_Close;
    decltype(&::ISFS_Read) ISFS_Read = &::ISFS_Read;
    decltype(&::ISFS_Write) ISFS_Write = &::ISFS_Write;
    decltype(&::ISFS_GetAttr) ISFS_GetAttr = &::ISFS_GetAttr;
    decltype(&::ISFS_CreateFile) ISFS_CreateFile = &::ISFS_CreateFile;
    decltype(&::ISFS_Delete) ISFS_Delete = &::ISFS_Delete;
    decltype(&::ISFS_SetAttr) ISFS_SetAttr = &::ISFS_SetAttr;
    decltype(&::ISFS_Rename) ISFS_Rename = &::ISFS_Rename;
    decltype(&::ISFS_CreateDir) ISFS_CreateDir = &::ISFS_CreateDir;
    int (*last_error)();
    void (*reset_error)();
    int (*send_once)(int, const void*, std::size_t);
    int (*nand_open)();
    void (*nand_close)();
    unsigned (*millis)();
    unsigned (*claim_usb)();
    unsigned (*usb_generation)();
    void (*release_usb)();
    bool (*stopping)();
    bool (*draining)();
    void (*activity)(const char*, unsigned, const char*);
    void (*state)(FtpState, FtpFailure);
    void (*changed)(bool usb);
    bool (*valid)();
    bool (*matches)(const char*);
    void (*listening)(unsigned);
    const char* build;
};

struct FtpJob {
    const FtpIo* io;
    FtpStatus* status;
    unsigned address;
    unsigned mask;
    unsigned short port;
    bool sd, usb, nand, protect, remove, replace, log, share_logs;
    const char* user;
    const char* app;
    const char* plugins;
};

namespace ftp_engine {
extern const FtpIo* io;
}

}  // namespace riftwii::wii

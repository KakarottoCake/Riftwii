// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <map>
#include <string>

namespace riftwii::ftp {

using Fields = std::map<std::string, std::string>;

struct Options {
    bool automatic = false;
    bool sd = true;
    bool usb = true;
    bool protect = false;
    bool remove = true;
    bool replace = true;
    bool log = false;
    bool share_logs = false;
    bool warned = false;
    bool nand = false;  // Never saved. Only this session, after confirmation.
    std::uint16_t port = 21;
    std::string user = "riftwii";
    std::string record;

    bool ready() const;
    void save(Fields& fields) const;
};

Options load(const Fields& fields);
bool valid_user(const std::string& name);
bool parse_port(const std::string& text, std::uint16_t& port);
bool local_peer(std::uint32_t host, std::uint32_t mask, std::uint32_t peer);

// Empty means refused. Every path is absolute inside the virtual FTP root.
std::string resolve(const Options& options, const std::string& cwd, const std::string& name);
bool is_log_path(const std::string& path);
bool writable(const std::string& path);

enum class Op { Reply, Quit, Passive, ExtendedPassive, Active, Change, Size, List, Names, MachineList,
                MachineInfo, Upload, Download, Make, Delete, RemoveDir };

struct Request {
    Op op;
    std::string text;  // reply, or the resolved path
    std::uint16_t port = 0;  // active data port on the control connection's peer
};

struct Session {
    std::string cwd = "/";
    bool user_sent = false;
    bool matched = false;
    bool logged_in = false;
    bool waiting_for_data = false;
    unsigned failures = 0;
    std::uint32_t last_command = 0;
    std::uint32_t passive_since = 0;

    bool expired(std::uint32_t now) const;
    bool passive_expired(std::uint32_t now) const;
    Request command(const Options& options, const std::string& line, std::uint32_t peer = 0);
};

// An authenticated but abandoned control connection must not stop a client
// opening a fresh one for a transfer. Never evict a transfer in progress.
constexpr unsigned kSlots = 3;
int idle_slot(const Session (&sessions)[kSlots], std::uint32_t now, int transferring);

}  // namespace riftwii::ftp

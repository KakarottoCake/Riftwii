// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netsavekeep.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace riftwii {
namespace {

bool game_id_ok(const std::string& id) {
    if (id.size() != 6) return false;
    for (const char c : id)
        if (!std::isalnum(static_cast<unsigned char>(c))) return false;
    return true;
}

constexpr char kBackupPrefix[] = "data.before-";
constexpr std::size_t kBackupPrefixSize = sizeof(kBackupPrefix) - 1;

}  // namespace

bool save_timestamp_ok(const std::string& stamp) {
    if (stamp.size() != 15 || stamp[8] != '-') return false;
    for (std::size_t i = 0; i < stamp.size(); ++i)
        if (i != 8 && (stamp[i] < '0' || stamp[i] > '9')) return false;
    return true;
}

std::string netplay_ask_path(const std::string& game_id) {
    if (!game_id_ok(game_id)) return std::string();
    return "sd:/riftwii/netplay/save/" + game_id + ".ask";
}

std::string netplay_ask_game(const std::string& file_name) {
    if (file_name.size() != 10 || file_name.compare(6, 4, ".ask") != 0) return std::string();
    const std::string id = file_name.substr(0, 6);
    return game_id_ok(id) ? id : std::string();
}

std::string netplay_ask_text(std::uint64_t title_id) {
    char text[40];
    std::snprintf(text, sizeof(text), "title %08x%08x\n", static_cast<unsigned>(title_id >> 32),
                  static_cast<unsigned>(title_id & 0xFFFFFFFFu));
    return text;
}

bool netplay_ask_read(const std::string& text, std::uint64_t& title_id) {
    title_id = 0;
    if (text.compare(0, 6, "title ") != 0 || text.size() < 22) return false;
    std::uint64_t value = 0;
    for (std::size_t i = 6; i < 22; ++i) {
        const char c = text[i];
        if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
        value = value << 4 | static_cast<std::uint64_t>(std::isdigit(static_cast<unsigned char>(c))
                                                            ? c - '0'
                                                            : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10);
    }
    if (text.size() > 22 && text[22] != '\n' && text[22] != '\r') return false;
    if (value == 0) return false;
    title_id = value;
    return true;
}

std::string save_title_dir(std::uint64_t title_id) {
    char path[40];
    std::snprintf(path, sizeof(path), "/title/%08x/%08x", static_cast<unsigned>(title_id >> 32),
                  static_cast<unsigned>(title_id & 0xFFFFFFFFu));
    return path;
}

std::vector<SaveBackup> save_backups(const std::vector<std::string>& names) {
    std::vector<SaveBackup> found;
    for (const std::string& name : names) {
        // data.before-YYYYMMDD-HHMMSS-N, N from 1 to 999.
        if (name.compare(0, kBackupPrefixSize, kBackupPrefix) != 0) continue;
        const std::string rest = name.substr(kBackupPrefixSize);
        if (rest.size() < 17 || rest.size() > 19 || rest[15] != '-') continue;
        const std::string stamp = rest.substr(0, 15);
        const std::string serial = rest.substr(16);
        if (!save_timestamp_ok(stamp) || serial.empty() || serial[0] == '0') continue;
        bool digits = true;
        for (const char c : serial) digits = digits && std::isdigit(static_cast<unsigned char>(c));
        if (!digits) continue;
        found.push_back(SaveBackup{name, stamp, static_cast<unsigned>(std::strtoul(serial.c_str(), nullptr, 10))});
    }
    std::sort(found.begin(), found.end(), [](const SaveBackup& a, const SaveBackup& b) {
        if (a.stamp != b.stamp) return a.stamp > b.stamp;
        return a.serial > b.serial;
    });
    return found;
}

std::string save_backup_date(const std::string& stamp) {
    if (!save_timestamp_ok(stamp)) return stamp;
    return stamp.substr(0, 4) + "-" + stamp.substr(4, 2) + "-" + stamp.substr(6, 2) + " " + stamp.substr(9, 2) + ":" +
           stamp.substr(11, 2);
}

std::string save_backup_path(const std::string& title_dir, const std::string& timestamp,
                             const std::function<bool(const std::string&)>& exists) {
    if (!save_timestamp_ok(timestamp) || !exists) return std::string();
    for (unsigned serial = 1; serial <= 999; ++serial) {
        const std::string path = title_dir + "/" + kBackupPrefix + timestamp + "-" + std::to_string(serial);
        if (!exists(path)) return path;
    }
    return std::string();
}

}  // namespace riftwii

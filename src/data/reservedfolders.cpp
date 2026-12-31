// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/reservedfolders.hpp"

#include <vector>

namespace riftwii {
namespace {

// Keep in step with tools/app_list.py's RESERVED (the test compares them).
constexpr const char* kReservedFolders[] = {
    // RiftWii's and the Homebrew Channel's.
    "riftwii", "apps",
    // The Wii's own, and an emulated NAND's tree at the card's root.
    "private", "title", "ticket", "shared1", "shared2", "sys", "import", "meta", "tmp", "wfs", "nands",
    // Game images, channels, packs and cheats.
    "wbfs", "games", "wad", "wads", "wiiware", "riivolution", "codes", "txtcodes", "gct", "roms",
    // Other loaders' and tools'; RiftWii reads controller layouts, game
    // names and saves from some of them.
    "saves", "bootmii", "wiiflow", "usbloader_gx", "usb-loader", "config", "nintendont", "controllers",
    // CTGP-R's packs, its settings and its updates.
    "ctgpr",
    // The menu's songs.
    "music",
};

// set_running_folders' two paths. Pointers, so the DOL keeps no copy.
const char* g_running[2] = {nullptr, nullptr};

// The folders `path` goes through on the SD card, as card_name_key writes
// them; what follows the last '/' is a file and left out. Empty for a path
// on another drive.
std::vector<std::string> card_folders(const char* path) {
    std::vector<std::string> folders;
    if (path == nullptr) return folders;
    std::string rest = path;
    if (rest.compare(0, 4, "sd:/") == 0) rest = rest.substr(3);
    if (rest.empty() || rest[0] != '/') return folders;
    std::size_t at = 1;
    for (std::size_t slash = rest.find('/', at); slash != std::string::npos; slash = rest.find('/', at)) {
        const std::string part = rest.substr(at, slash - at);
        at = slash + 1;
        if (part == "..") {
            if (!folders.empty()) folders.pop_back();
        } else if (!part.empty() && part != ".") {
            folders.push_back(card_name_key(part));
        }
    }
    return folders;
}

bool is_hex_digit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

// Whether `key` could be the short name of `folder`: at most eight
// characters, '~' and a number at the end. The number is the card
// library's or Windows' choice and Windows may keep only the first two
// letters, so two that agree are enough.
bool may_be_short_name(const std::string& key, const std::string& folder) {
    const std::size_t tilde = key.rfind('~');
    if (key.size() > 8 || tilde == std::string::npos || tilde == 0 || tilde + 1 == key.size()) return false;
    for (std::size_t i = tilde + 1; i < key.size(); ++i) {
        if (!is_hex_digit(key[i])) return false;
    }
    const std::size_t letters = tilde < 2 ? tilde : 2;
    return key.compare(0, letters, folder, 0, letters) == 0;
}

bool same_folder(const std::string& key, const std::string& folder) {
    return key == folder || may_be_short_name(key, folder);
}

}  // namespace

const char* const* reserved_root_folders(std::size_t& count) {
    count = sizeof(kReservedFolders) / sizeof(kReservedFolders[0]);
    return kReservedFolders;
}

void set_running_folders(const char* dol_path, const char* plugins_folder) {
    g_running[0] = dol_path;
    g_running[1] = plugins_folder;
}

std::string card_name_key(const std::string& name) {
    std::string key = name;
    while (!key.empty() && (key.back() == '.' || key.back() == ' ')) key.pop_back();
    for (char& c : key) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return key;
}

bool reserved_root_folder(const std::string& name) {
    const std::string key = card_name_key(name);
    if (key.empty()) return false;
    for (const char* folder : kReservedFolders) {
        if (same_folder(key, folder)) return true;
    }
    for (const char* path : g_running) {
        const std::vector<std::string> folders = card_folders(path);
        if (!folders.empty() && same_folder(key, folders[0])) return true;
    }
    return false;
}

bool running_app_folder(const std::string& id) {
    const std::string key = card_name_key(id);
    if (key.empty()) return false;
    for (const char* path : g_running) {
        const std::vector<std::string> folders = card_folders(path);
        if (folders.size() > 1 && folders[0] == "apps" && same_folder(key, folders[1])) return true;
    }
    return false;
}

}  // namespace riftwii

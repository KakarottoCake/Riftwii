// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sharednandfind.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>

#include "loadersettings.hpp"
#include "log.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/sharednand.hpp"

namespace riftwii::wii {
namespace {

// The settings folder on the card the other loader started from: the SD
// card first, as it looks there first.
const char* const kSettingsFolders[] = {"sd:/apps/usbloader_gx/", "usb:/apps/usbloader_gx/"};

// Lines longer than this are read in pieces; a piece that does not start a
// line is skipped. The other loader's own per-game lines stay below 20 KiB.
constexpr std::size_t kLineBytes = 20 * 1024;
// A settings file bigger than this is not read past it.
constexpr long kMaxFileBytes = 4L * 1024 * 1024;

}  // namespace

SettingsRead read_settings_lines(const std::string& path, const std::function<bool(const std::string&)>& take,
                                 std::string& error) {
    errno = 0;
    FILE* file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        // No file or a parent that is not a folder: there is no file to read.
        if (errno == ENOENT || errno == ENOTDIR) return SettingsRead::Missing;
        // No such drive (a usb: path with no drive mounted). devkitPPC's file
        // layer reports a drive name it doesn't know as ENOSYS, not ENODEV:
        // Home reads these settings before it looks at the USB drive, so
        // without ENOSYS players with WADs on the SD card and no settings file
        // there saw them left out (tester, 2612-970).
        if (errno == ENODEV || errno == ENOSYS) return SettingsRead::NoDrive;
        error = "the other loader's settings file could not be opened";
        return SettingsRead::Unreadable;
    }
    // This import is occasional. Keeping its 20 KiB buffer permanently in
    // the DOL leaves too little room below the pinned stacks in test builds.
    // Allocate only after opening a file, and release it before returning.
    std::unique_ptr<char[]> line;
    if (can_allocate(kLineBytes)) line.reset(new (std::nothrow) char[kLineBytes]);
    if (!line) {
        error = "the other loader's settings could not be read because there is not enough memory";
        std::fclose(file);
        return SettingsRead::Unreadable;
    }
    bool at_line_start = true;
    long read = 0;
    bool matched = false;
    while (read < kMaxFileBytes && std::fgets(line.get(), static_cast<int>(kLineBytes), file) != nullptr) {
        const std::size_t length = std::strlen(line.get());
        read += static_cast<long>(length);
        const bool whole_line_start = at_line_start;
        at_line_start = length > 0 && line[length - 1] == '\n';
        // The file's last line may end without a newline.
        bool whole_line_end = at_line_start || std::feof(file) != 0;
        if (!whole_line_end) {
            const int next = std::fgetc(file);
            whole_line_end = next == EOF && std::ferror(file) == 0;
            if (next != EOF) std::ungetc(next, file);
        }
        if (whole_line_start && whole_line_end && take(std::string(line.get(), length))) {
            matched = true;
            break;
        }
    }
    const bool read_failed = std::ferror(file) != 0;
    const bool too_large = !matched && (read > kMaxFileBytes ||
        (read == kMaxFileBytes && std::fgetc(file) != EOF));
    const bool check_failed = std::ferror(file) != 0;
    const bool close_failed = std::fclose(file) != 0;
    if (read_failed || check_failed || close_failed) {
        error = "the other loader's settings file could not be read";
        return SettingsRead::Unreadable;
    }
    if (too_large) {
        error = "the other loader's settings file exceeds the 4 MiB read limit";
        return SettingsRead::Unreadable;
    }
    return SettingsRead::Read;
}

namespace {

SharedNandLookup unreadable_settings(const std::string& path, const std::string& error) {
    SharedNandLookup found;
    found.from = path;
    found.error = error;
    found.unread = true;
    return found;
}

SharedNandLookup lookup_settings(const std::string* game_id) {
    std::string configured = kDefaultSharedNand;
    std::string from = "the default folder";
    bool drive_unchecked = false;
    for (const char* settings : kSettingsFolders) {
        const std::string global = std::string(settings) + "GXGlobal.cfg";
        std::string global_path;
        std::string error;
        const SettingsRead result = read_settings_lines(global, [&](const std::string& line) {
            if (!game_id) return shared_nand_channels_line(line, global_path);
            return shared_nand_global_line(line, global_path);
        }, error);
        if (result == SettingsRead::NoDrive) drive_unchecked = true;
        if (result == SettingsRead::Missing || result == SettingsRead::NoDrive) continue;
        if (result == SettingsRead::Unreadable) return unreadable_settings(global, error);
        if (!global_path.empty()) {
            configured = global_path;
            from = global;
        }
        drive_unchecked = false;
        if (!game_id) break;
        // A game's own folder wins over the global one.
        const std::string games = std::string(settings) + "GXGameSettings.cfg";
        std::string game_path;
        const SettingsRead game_result = read_settings_lines(games, [&](const std::string& line) {
            return shared_nand_game_line(line, *game_id, game_path);
        }, error);
        if (game_result == SettingsRead::Unreadable) return unreadable_settings(games, error);
        if (!game_path.empty()) {
            configured = game_path;
            from = games + " (this game's own)";
        }
        break;
    }
    SharedNandLookup found;
    found.configured = configured;
    found.from = from;
    found.drive_unchecked = drive_unchecked;
    found.usable = shared_nand_folder(configured, found.folder, found.error);
    return found;
}

}  // namespace

SharedNandLookup look_up_shared_nand(const std::string& game_id) {
    // A folder Settings names wins over the other loader's (#487: one
    // drive two Wiis share, whatever each loader's settings say).
    const std::string& chosen = Settings().emunand_folder;
    if (chosen == "sd" || chosen == "usb") {
        SharedNandLookup found;
        found.configured = chosen == "sd" ? kSdSharedNand : kUsbSharedNand;
        found.from = "Settings > Games > Emulated NAND";
        found.usable = shared_nand_folder(found.configured, found.folder, found.error);
        return found;
    }
    return lookup_settings(&game_id);
}

SharedNandLookup look_up_channel_nand() {
    return lookup_settings(nullptr);
}

bool find_shared_nand(const std::string& game_id, std::string& folder, std::string& error) {
    const SharedNandLookup found = look_up_shared_nand(game_id);
    if (!found.usable) {
        error = found.error;
        logf("Saves: emulated NAND folder from %s: %s\n", found.from.c_str(), error.c_str());
        return false;
    }
    folder = found.folder;
    logf("Saves: emulated NAND folder %s, from %s\n", folder.c_str(), found.from.c_str());
    return true;
}

}  // namespace riftwii::wii

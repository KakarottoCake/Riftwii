// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sharednandfind.hpp"
#include "loadersettings.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <string>

namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::wii;

namespace {

constexpr std::size_t kBufferBytes = 20 * 1024;
const std::string kSdSettings = "sd:/apps/usbloader_gx/";
const std::string kUsbSettings = "usb:/apps/usbloader_gx/";
LoaderSettings settings;
unsigned buffer_allocations = 0;
unsigned refuse_buffer = 0;
int failures = 0;

void check(bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    ++failures;
}

void reset() {
    // CTest supplies a dedicated fixture directory. Never remove a path
    // unless it is a direct child of that directory.
    for (const char* name : {"sd:", "usb:"}) {
        const fs::path path = fs::absolute(name).lexically_normal();
        if (path.parent_path() != fs::current_path()) std::abort();
        fs::remove_all(path);
    }
    fs::create_directories(kSdSettings);
    fs::create_directories(kUsbSettings);
    settings.emunand_folder = "auto";
    buffer_allocations = 0;
    refuse_buffer = 0;
}

void write_settings(const std::string& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary);
    file << text;
    check(file.good(), "The fixture settings must be written");
}

void check_unusable(const SharedNandLookup& result, const std::string& path) {
    check(!result.usable, "Unreadable settings must stop the lookup");
    check(result.from == path, "The lookup must identify the unreadable file");
    check(!result.error.empty(), "The lookup must explain the read failure");
    check(result.folder.empty(), "A failed lookup must not supply a fallback folder");
}

void missing_and_readable_settings() {
    reset();
    auto result = look_up_shared_nand("RMCE01");
    check(result.usable && result.folder == "sd:/nands/01", "Missing files retain the default folder");
    write_settings(kUsbSettings + "GXGlobal.cfg", "NandEmuPath = usb:/custom/\n");
    result = look_up_shared_nand("RMCE01");
    check(result.usable && result.folder == "usb:/custom", "A missing SD file permits the USB settings");
    write_settings(kSdSettings + "GXGlobal.cfg", "NandEmuPath = sd:/global/\nNandEmuChanPath = sd:/channels/\n");
    result = look_up_shared_nand("RMCE01");
    check(result.usable && result.folder == "sd:/global", "A missing game settings file retains the global folder");
    write_settings(kSdSettings + "GXGameSettings.cfg", "game:RMCE01 = NandEmuPath:sd:/per-game/;\n");
    result = look_up_shared_nand("RMCE01");
    check(result.usable && result.folder == "sd:/per-game", "The game's configured folder wins");
    result = look_up_channel_nand();
    check(result.usable && result.folder == "sd:/channels", "Channels use their own configured folder");
}

void allocation_failures() {
    reset();
    const std::string global = kSdSettings + "GXGlobal.cfg";
    const std::string games = kSdSettings + "GXGameSettings.cfg";
    write_settings(global, "NandEmuPath = sd:/global/\nNandEmuChanPath = sd:/channels/\n");
    write_settings(games, "game:RMCE01 = NandEmuPath:sd:/per-game/;\n");
    write_settings(kUsbSettings + "GXGlobal.cfg", "NandEmuPath = usb:/wrong/\n");
    for (unsigned refused : {1u, 2u}) {
        buffer_allocations = 0;
        refuse_buffer = refused;
        const auto result = look_up_shared_nand("RMCE01");
        check_unusable(result, refused == 1 ? global : games);
        check(result.error.find("memory") != std::string::npos, "An allocation failure must explain the memory shortage");
    }
    buffer_allocations = 0;
    refuse_buffer = 1;
    check_unusable(look_up_channel_nand(), global);
    buffer_allocations = 0;
    std::string folder = "unchanged", error;
    check(!find_shared_nand("RMCE01", folder, error), "A launch must stop when settings cannot be read");
    check(folder == "unchanged" && !error.empty(), "A stopped launch must not replace the save folder");
    refuse_buffer = 0;
}

// A line longer than the reader's buffer is left out whole: what fits could
// name a shorter folder.
void cut_line() {
    reset();
    const std::string head = "game:RMCE01 = Pad:";
    const std::string fits = ";NandEmuPath:sd:/per";
    const std::string line = head + std::string(kBufferBytes - 1 - head.size() - fits.size(), 'a') + fits + "-game/;\n";
    write_settings(kSdSettings + "GXGlobal.cfg", "NandEmuPath = sd:/global/\n");
    write_settings(kSdSettings + "GXGameSettings.cfg", line);
    const auto result = look_up_shared_nand("RMCE01");
    check(result.usable && result.folder == "sd:/global", "A line cut by the buffer must not name a folder");
}

void file_read_failures() {
    reset();
    const std::string global = kSdSettings + "GXGlobal.cfg";
    const std::string games = kSdSettings + "GXGameSettings.cfg";
    // A directory in place of a file fails either fopen or fgets, depending
    // on the host. Neither failure may be mistaken for a missing file.
    fs::create_directory(global);
    check_unusable(look_up_shared_nand("RMCE01"), global);
    check_unusable(look_up_channel_nand(), global);
    fs::remove(global);
    write_settings(global, "NandEmuPath = sd:/global/\n");
    fs::create_directory(games);
    check_unusable(look_up_shared_nand("RMCE01"), games);
    settings.emunand_folder = "usb";
    const auto chosen = look_up_shared_nand("RMCE01");
    check(chosen.usable && chosen.folder == "usb:/nands/01", "An explicit Settings choice takes precedence");

    settings.emunand_folder = "auto";
    fs::remove(games);
    write_settings(games, std::string(4 * 1024 * 1024 + 1, '#'));
    check_unusable(look_up_shared_nand("RMCE01"), games);
}

}  // namespace

// Refuse the actual temporary line buffer after its checked allocation
// succeeded. This exercises the production reader without a test-only API.
void* operator new[](std::size_t bytes, const std::nothrow_t&) noexcept {
    if (bytes == kBufferBytes && ++buffer_allocations == refuse_buffer) return nullptr;
    return ::operator new[](bytes);
}

namespace riftwii::wii {
LoaderSettings& Settings() { return settings; }
void logf(const char*, ...) {}
}  // namespace riftwii::wii

int main() {
    missing_and_readable_settings();
    allocation_failures();
    cut_line();
    file_read_failures();
    reset();
    if (failures != 0) return 1;
    std::cout << "Shared save lookup preserves the folder when settings cannot be read\n";
    return 0;
}

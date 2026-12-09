// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "poweronboot.hpp"

#include <gccore.h>
#include <malloc.h>
#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "log.hpp"
#include "nandchannels.hpp"
#include "nandpermissions.hpp"
#include "nanduse.hpp"
#include "riftwii/priiloaderboot.hpp"

namespace riftwii::wii {
namespace {

// The channel installer, as wii/launch/channel.cpp starts it.
constexpr const char* kInstallerPath = "sd:/apps/riftwii_channel/boot.dol";
// What Priiloader started before RiftWii, kept for Off.
constexpr const char* kBackupFolder = "sd:/riftwii/priiloader";
constexpr const char* kBackupProgram = "sd:/riftwii/priiloader/main.bin";
constexpr const char* kBackupInfo = "sd:/riftwii/priiloader/main.nfo";
constexpr const char* kBackupChoice = "sd:/riftwii/priiloader/autoboot.txt";
// Priiloader's installed programs are homebrew DOLs and ELFs of a few MiB,
// and the installer is about 2.5 MiB: anything past this is not one.
constexpr std::size_t kMaxFileBytes = 16u << 20;
// ISFS errors this file tells apart.
constexpr s32 kNandNoSuchFile = -106;
constexpr s32 kNandRefused = -102;
// Not ISFS's: a buffer RiftWii could not get, a file past kMaxFileBytes.
constexpr s32 kNoMemory = -1000;
constexpr s32 kTooBig = -1001;

// ISFS reads into and writes from 32-byte aligned buffers.
struct FreeBytes {
    void operator()(u8* bytes) const { std::free(bytes); }
};
struct Bytes {
    std::unique_ptr<u8, FreeBytes> data;
    std::size_t size = 0;
};

bool make_bytes(Bytes& out, std::size_t size) {
    const std::size_t rounded = (size + 31) & ~std::size_t(31);
    out.data.reset(static_cast<u8*>(memalign(32, rounded == 0 ? 32 : rounded)));
    out.size = out.data ? size : 0;
    return out.data != nullptr;
}

// Each ISFS call takes its path from an aligned buffer of its own.
const char* nand_path(const char* path) {
    alignas(32) static char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%s", path);
    return buffer;
}

s32 read_nand(const char* path, Bytes& out) {
    const s32 fd = ISFS_Open(nand_path(path), ISFS_OPEN_READ);
    if (fd < 0) return fd;
    alignas(32) static fstats stats;
    s32 result = ISFS_GetFileStats(fd, &stats);
    if (result >= 0 && stats.file_length > kMaxFileBytes) result = kTooBig;
    if (result >= 0 && !make_bytes(out, stats.file_length)) result = kNoMemory;
    if (result >= 0 && out.size > 0) {
        const s32 read = ISFS_Read(fd, out.data.get(), out.size);
        result = read == static_cast<s32>(out.size) ? 0 : (read < 0 ? read : -1);
    }
    ISFS_Close(fd);
    return result;
}

// A new file in Priiloader's folder, made as Priiloader makes its own
// (readable and writable by every title).
s32 write_nand(const char* path, const u8* data, std::size_t size) {
    Bytes buffer;
    if (!make_bytes(buffer, size)) return kNoMemory;
    if (size > 0) std::memcpy(buffer.data.get(), data, size);
    s32 result = ISFS_Delete(nand_path(path));
    if (result < 0 && result != kNandNoSuchFile) return result;
    result = ISFS_CreateFile(nand_path(path), 0, 3, 3, 3);
    if (result < 0) return result;
    const s32 fd = ISFS_Open(nand_path(path), ISFS_OPEN_WRITE);
    if (fd < 0) return fd;
    const s32 written = size == 0 ? 0 : ISFS_Write(fd, buffer.data.get(), size);
    ISFS_Close(fd);
    if (written != static_cast<s32>(size)) return written < 0 ? written : -1;
    return 0;
}

// loader.ini is written over in place, as Priiloader saves it, so the
// file Priiloader made stays its own.
s32 write_settings(const Bytes& settings) {
    const s32 fd = ISFS_Open(nand_path(kPriiloaderSettingsPath), ISFS_OPEN_RW);
    if (fd < 0) return fd;
    s32 result = ISFS_Seek(fd, 0, SEEK_SET);
    if (result >= 0) {
        const s32 written = ISFS_Write(fd, settings.data.get(), settings.size);
        result = written == static_cast<s32>(settings.size) ? 0 : (written < 0 ? written : -1);
    }
    ISFS_Close(fd);
    return result;
}

s32 delete_nand(const char* path) {
    const s32 result = ISFS_Delete(nand_path(path));
    return result == kNandNoSuchFile ? 0 : result;
}

bool read_card(const char* path, Bytes& out) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < 0 || static_cast<std::size_t>(st.st_size) > kMaxFileBytes) return false;
    if (!make_bytes(out, static_cast<std::size_t>(st.st_size))) return false;
    FILE* file = std::fopen(path, "rb");
    if (file == nullptr) return false;
    const std::size_t read = out.size == 0 ? 0 : std::fread(out.data.get(), 1, out.size, file);
    std::fclose(file);
    return read == out.size;
}

bool write_card(const char* path, const u8* data, std::size_t size) {
    FILE* file = std::fopen(path, "wb");
    if (file == nullptr) return false;
    const bool wrote = size == 0 || std::fwrite(data, 1, size, file) == size;
    const bool closed = std::fclose(file) == 0;
    return wrote && closed;
}

// The choice Priiloader had before RiftWii (a number), or -1.
int read_saved_choice() {
    FILE* file = std::fopen(kBackupChoice, "r");
    if (file == nullptr) return -1;
    // fgets and strtol, not fscanf: RiftWii calls no scanf, which costs
    // MEM1 (docs/MEMORY.md, "Linked out").
    char text[16];
    int value = -1;
    if (std::fgets(text, sizeof text, file) != nullptr) {
        char* end = nullptr;
        const long number = std::strtol(text, &end, 10);
        if (end != text) value = static_cast<int>(number);
    }
    std::fclose(file);
    return value;
}

void remove_backup() {
    std::remove(kBackupProgram);
    std::remove(kBackupInfo);
    std::remove(kBackupChoice);
    std::remove(kBackupFolder);
}

// Keeps what Priiloader starts now on the card: its choice, and its
// program and that program's info when it has one.
bool save_backup(int choice, const Bytes& program, bool has_program) {
    mkdir("sd:/riftwii", 0777);
    mkdir(kBackupFolder, 0777);
    char line[16];
    const int length = std::snprintf(line, sizeof line, "%d\n", choice);
    if (!write_card(kBackupChoice, reinterpret_cast<const u8*>(line), static_cast<std::size_t>(length))) return false;
    if (!has_program) {
        std::remove(kBackupProgram);
        std::remove(kBackupInfo);
        return true;
    }
    if (!write_card(kBackupProgram, program.data.get(), program.size)) return false;
    Bytes info;
    const s32 info_read = read_nand(kPriiloaderProgramInfoPath, info);
    if (info_read == kNandNoSuchFile) {
        std::remove(kBackupInfo);
        return true;
    }
    return info_read >= 0 && write_card(kBackupInfo, info.data.get(), info.size);
}

PowerOnError nand_error(s32 result) {
    if (result == kNandRefused) return PowerOnError::Refused;
    if (result == kNoMemory) return PowerOnError::OutOfMemory;
    return PowerOnError::WriteFailed;
}

// The NAND, opened for this file's whole job and closed after it.
struct NandUse {
    s32 opened = NandOpen();
    ~NandUse() {
        if (opened >= 0) NandClose();
    }
};

// What Priiloader starts now, read with the NAND open.
struct PriiloaderNow {
    s32 settings_read = 0;
    Bytes settings;
    int choice = -1;
    s32 program_read = 0;
    Bytes program;
    bool ours = false;
};

// `need_program`: the program is read even when Priiloader doesn't start
// it (Off and On change it; only showing the setting doesn't need it then).
void read_priiloader(PriiloaderNow& now, bool need_program) {
    now.settings_read = read_nand(kPriiloaderSettingsPath, now.settings);
    if (now.settings_read < 0) return;
    if (now.settings.size == kPriiloaderSettingsBytes) {
        const std::vector<std::uint8_t> bytes(now.settings.data.get(), now.settings.data.get() + now.settings.size);
        now.choice = priiloader_autoboot(bytes);
    }
    const bool starts_program = now.choice == static_cast<int>(PriiloaderAutoboot::InstalledFile);
    if (!need_program && !starts_program) return;
    now.program_read = read_nand(kPriiloaderProgramPath, now.program);
    now.ours = now.program_read >= 0 && is_riftwii_forwarder(now.program.data.get(), now.program.size);
}

bool set_choice(Bytes& settings, PriiloaderAutoboot choice) {
    std::vector<std::uint8_t> bytes(settings.data.get(), settings.data.get() + settings.size);
    if (!set_priiloader_autoboot(bytes, choice)) return false;
    std::memcpy(settings.data.get(), bytes.data(), bytes.size());
    return write_settings(settings) >= 0;
}

PowerOnError turn_on(PriiloaderNow& now) {
    Bytes installer;
    if (!read_card(kInstallerPath, installer)) {
        struct stat st;
        logf("Start at power-on: %s could not be read.\n", kInstallerPath);
        return stat(kInstallerPath, &st) == 0 ? PowerOnError::BadInstaller : PowerOnError::NoInstaller;
    }
    std::size_t offset = 0;
    std::size_t length = 0;
    std::string why;
    if (!find_channel_forwarder(installer.data.get(), installer.size, offset, length, why)) {
        logf("Start at power-on: no forwarder to give Priiloader: %s.\n", why.c_str());
        return PowerOnError::BadInstaller;
    }
    if (now.program_read < 0 && now.program_read != kNandNoSuchFile) {
        // A program that is there but can't be read could not be kept.
        logf("Start at power-on: Priiloader's program could not be read (%d), so it is left as it is.\n",
             static_cast<int>(now.program_read));
        return now.program_read == kNandRefused ? PowerOnError::Refused : PowerOnError::BackupFailed;
    }
    if (!now.ours) {
        const bool has_program = now.program_read >= 0;
        if (!save_backup(now.choice, now.program, has_program)) {
            logf("Start at power-on: what Priiloader starts now could not be kept in %s; nothing was changed.\n",
                 kBackupFolder);
            return PowerOnError::BackupFailed;
        }
        logf("Start at power-on: Priiloader's choice %d%s kept in %s.\n", now.choice,
             has_program ? " and its program" : "", kBackupFolder);
    }
    // Priiloader never starts a program half written: while the files
    // change, it starts the Wii Menu.
    const bool was_installed_file = now.choice == static_cast<int>(PriiloaderAutoboot::InstalledFile);
    if (was_installed_file && !set_choice(now.settings, PriiloaderAutoboot::WiiMenu)) {
        logf("Start at power-on: Priiloader's settings could not be written; nothing was changed.\n");
        return PowerOnError::WriteFailed;
    }
    s32 result = write_nand(kPriiloaderProgramPath, installer.data.get() + offset, length);
    if (result >= 0) {
        const std::vector<std::uint8_t> info = priiloader_program_info(true);
        result = write_nand(kPriiloaderProgramInfoPath, info.data(), info.size());
    }
    if (result < 0) {
        logf("Start at power-on: Priiloader's program could not be written (%d); it starts %s now.\n",
             static_cast<int>(result), was_installed_file ? "the Wii Menu" : "what it started before");
        return nand_error(result);
    }
    if (!set_choice(now.settings, PriiloaderAutoboot::InstalledFile)) {
        logf("Start at power-on: the forwarder is in place, but Priiloader's settings could not be written.\n");
        return PowerOnError::WriteFailed;
    }
    logf("Start at power-on: on. Priiloader starts the RiftWii forwarder (%u bytes) when the Wii is turned on.\n",
         static_cast<unsigned>(length));
    return PowerOnError::None;
}

// What Priiloader starts with that choice, for the log.
const char* choice_name(PriiloaderAutoboot choice) {
    switch (choice) {
    case PriiloaderAutoboot::Off: return "its own menu";
    case PriiloaderAutoboot::HomebrewChannel: return "the Homebrew Channel";
    case PriiloaderAutoboot::BootMii: return "BootMii";
    case PriiloaderAutoboot::WiiMenu: return "the Wii Menu";
    case PriiloaderAutoboot::InstalledFile: return "its earlier program";
    }
    return "the Wii Menu";
}

PowerOnError turn_off(PriiloaderNow& now) {
    if (!now.ours) {
        logf("Start at power-on: already off (Priiloader's program is not RiftWii's).\n");
        return PowerOnError::None;
    }
    Bytes saved_program;
    const bool has_saved_program = read_card(kBackupProgram, saved_program) && saved_program.size > 0;
    PriiloaderAutoboot back = priiloader_autoboot_or_wii_menu(read_saved_choice());
    if (back == PriiloaderAutoboot::InstalledFile && !has_saved_program) back = PriiloaderAutoboot::WiiMenu;
    const bool starts_ours = now.choice == static_cast<int>(PriiloaderAutoboot::InstalledFile);
    // While the program changes back, Priiloader starts the Wii Menu (or
    // what it started before RiftWii, when that was not a program).
    if (starts_ours) {
        const PriiloaderAutoboot meanwhile =
            back == PriiloaderAutoboot::InstalledFile ? PriiloaderAutoboot::WiiMenu : back;
        if (!set_choice(now.settings, meanwhile)) {
            logf("Start at power-on: Priiloader's settings could not be written; it is still on.\n");
            return PowerOnError::WriteFailed;
        }
    }
    s32 result = 0;
    if (has_saved_program) {
        result = write_nand(kPriiloaderProgramPath, saved_program.data.get(), saved_program.size);
        Bytes saved_info;
        if (result >= 0) {
            result = read_card(kBackupInfo, saved_info)
                         ? write_nand(kPriiloaderProgramInfoPath, saved_info.data.get(), saved_info.size)
                         : delete_nand(kPriiloaderProgramInfoPath);
        }
    } else {
        result = delete_nand(kPriiloaderProgramPath);
        if (result >= 0) result = delete_nand(kPriiloaderProgramInfoPath);
    }
    if (result < 0) {
        logf("Start at power-on: Priiloader's program could not be %s (%d).\n",
             has_saved_program ? "put back" : "removed", static_cast<int>(result));
        return nand_error(result);
    }
    if (starts_ours && back == PriiloaderAutoboot::InstalledFile &&
        !set_choice(now.settings, PriiloaderAutoboot::InstalledFile)) {
        logf("Start at power-on: the earlier program is back, but Priiloader's settings could not be written.\n");
        return PowerOnError::WriteFailed;
    }
    remove_backup();
    if (starts_ours) {
        logf("Start at power-on: off. Priiloader starts %s again.\n", choice_name(back));
    } else {
        logf("Start at power-on: off. RiftWii's program is out of Priiloader, which had already been set to "
             "start something else (choice %d).\n",
             now.choice);
    }
    return PowerOnError::None;
}

// What ReadPowerOnStart found last: nothing but this file changes
// Priiloader's files while RiftWii runs.
bool g_known = false;
PowerOnStart g_known_state = PowerOnStart::NoPriiloader;

PowerOnStart read_power_on_start() {
    if (PriiloaderInstalled() != PriiloaderFound::Yes) return PowerOnStart::NoPriiloader;
    NandUse nand;
    if (nand.opened < 0) {
        logf("Start at power-on: the Wii's memory could not be opened (%d).\n", static_cast<int>(nand.opened));
        return PowerOnStart::Off;
    }
    // Priiloader's files can be read by every title; the permission check
    // is opened only if this console refuses anyway.
    NandPermissionSession permissions("Start at power-on", false);
    PriiloaderNow now;
    read_priiloader(now, false);
    if (now.settings_read == kNandRefused && permissions.Open()) read_priiloader(now, false);
    if (now.settings_read == kNandNoSuchFile) {
        logf("Start at power-on: Priiloader has saved no settings yet.\n");
        return PowerOnStart::Off;
    }
    if (now.settings_read < 0) {
        logf("Start at power-on: Priiloader's settings could not be read (%d).\n", static_cast<int>(now.settings_read));
        return PowerOnStart::Off;
    }
    if (now.choice < 0) {
        logf("Start at power-on: Priiloader's settings are %u bytes, from a Priiloader RiftWii doesn't know.\n",
             static_cast<unsigned>(now.settings.size));
        return PowerOnStart::UnknownSettings;
    }
    if (now.choice != static_cast<int>(PriiloaderAutoboot::InstalledFile)) return PowerOnStart::Off;
    return now.ours ? PowerOnStart::On : PowerOnStart::OtherProgram;
}

}  // namespace

PowerOnStart ReadPowerOnStart() {
    if (!g_known) {
        g_known_state = read_power_on_start();
        g_known = true;
    }
    return g_known_state;
}

PowerOnError SetPowerOnStart(bool on) {
    g_known = false;  // read again after any change, or none
    NandUse nand;
    if (nand.opened < 0) {
        logf("Start at power-on: the Wii's memory could not be opened (%d).\n", static_cast<int>(nand.opened));
        return PowerOnError::Refused;
    }
    NandPermissionSession permissions("Start at power-on");
    PriiloaderNow now;
    read_priiloader(now, true);
    if (now.settings_read == kNandNoSuchFile) return PowerOnError::NoSettings;
    if (now.settings_read < 0) {
        logf("Start at power-on: Priiloader's settings could not be read (%d).\n", static_cast<int>(now.settings_read));
        return nand_error(now.settings_read);
    }
    if (now.choice < 0) return PowerOnError::UnknownSettings;
    return on ? turn_on(now) : turn_off(now);
}

}  // namespace riftwii::wii

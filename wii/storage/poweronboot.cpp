// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "poweronboot.hpp"

#include <gccore.h>
#include <malloc.h>
#include <sys/stat.h>

#include <cerrno>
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
#include "online.hpp"
#include "riftwii/priiloaderboot.hpp"

namespace riftwii::wii {
namespace {

// The channel installer, as wii/launch/channel.cpp starts it.
constexpr const char* kInstallerPath = "sd:/apps/riftwii_channel/boot.dol";
// What Priiloader started before RiftWii, kept for Off. autoboot.txt is
// written last, so a folder without it holds no finished copy.
constexpr const char* kBackupFolder = "sd:/riftwii/priiloader";
constexpr const char* kBackupProgram = "sd:/riftwii/priiloader/main.bin";
constexpr const char* kBackupInfo = "sd:/riftwii/priiloader/main.nfo";
constexpr const char* kBackupChoice = "sd:/riftwii/priiloader/autoboot.txt";
// A replacement choice is written here whole before it takes autoboot.txt's
// place, so a failed write never leaves the copy without a choice. Found
// alone, the swap was cut short between its two steps: it is the choice.
constexpr const char* kBackupChoiceNew = "sd:/riftwii/priiloader/autoboot.new";
// Written before RiftWii changes Priiloader's files and removed once the
// change has gone through. While it is there, a change was cut short: the
// copy above is still the one from before RiftWii, never what the cut-short
// change left, and Off puts it back.
constexpr const char* kUnfinishedMark = "sd:/riftwii/priiloader/unfinished.txt";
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

// An ISFS path in an aligned buffer of the caller's own, so no other
// thread's NAND call can change it between the copy and the call.
struct NandPath {
    alignas(32) char text[64];
    explicit NandPath(const char* path) { std::snprintf(text, sizeof text, "%s", path); }
};

s32 read_nand(const char* path, Bytes& out) {
    const NandPath name(path);
    const s32 fd = ISFS_Open(name.text, ISFS_OPEN_READ);
    if (fd < 0) return fd;
    alignas(32) fstats stats;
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

// Closes a file that was written. `result` is the write's own; a close
// that fails means it is not all there.
s32 close_written(s32 fd, s32 result) {
    const s32 closed = ISFS_Close(fd);
    return result < 0 || closed >= 0 ? result : closed;
}

// A new file in Priiloader's folder, made as Priiloader makes its own
// (readable and writable by every title), and read back: only a file that
// is on the Wii byte for byte counts as written.
s32 write_nand(const char* path, const u8* data, std::size_t size) {
    Bytes buffer;
    if (!make_bytes(buffer, size)) return kNoMemory;
    if (size > 0) std::memcpy(buffer.data.get(), data, size);
    const NandPath name(path);
    s32 result = ISFS_Delete(name.text);
    if (result < 0 && result != kNandNoSuchFile) return result;
    result = ISFS_CreateFile(name.text, 0, 3, 3, 3);
    if (result < 0) return result;
    const s32 fd = ISFS_Open(name.text, ISFS_OPEN_WRITE);
    if (fd < 0) return fd;
    const s32 written = size == 0 ? 0 : ISFS_Write(fd, buffer.data.get(), size);
    result = close_written(fd, written == static_cast<s32>(size) || written < 0 ? written : -1);
    if (result < 0) return result;
    const s32 back = ISFS_Open(name.text, ISFS_OPEN_READ);
    if (back < 0) return back;
    alignas(32) fstats stats;
    result = ISFS_GetFileStats(back, &stats);
    if (result >= 0 && stats.file_length != size) result = -1;
    if (result >= 0 && size > 0) {
        std::memset(buffer.data.get(), 0, size);
        const s32 read = ISFS_Read(back, buffer.data.get(), size);
        const bool same = read == static_cast<s32>(size) && std::memcmp(buffer.data.get(), data, size) == 0;
        result = same ? 0 : read < 0 ? read : -1;
    }
    ISFS_Close(back);
    if (result < 0) logf("Start at power-on: %s does not read back as it was written (%d).\n", path, static_cast<int>(result));
    return result < 0 ? result : 0;
}

// loader.ini is written over in place, as Priiloader saves it, so the
// file Priiloader made stays its own.
s32 write_settings(const Bytes& settings) {
    const NandPath name(kPriiloaderSettingsPath);
    const s32 fd = ISFS_Open(name.text, ISFS_OPEN_RW);
    if (fd < 0) return fd;
    s32 result = ISFS_Seek(fd, 0, SEEK_SET);
    if (result >= 0) {
        const s32 written = ISFS_Write(fd, settings.data.get(), settings.size);
        result = written == static_cast<s32>(settings.size) ? 0 : (written < 0 ? written : -1);
    }
    return close_written(fd, result);
}

s32 delete_nand(const char* path) {
    const NandPath name(path);
    const s32 result = ISFS_Delete(name.text);
    return result == kNandNoSuchFile ? 0 : result;
}

// A file on the card: there and read whole, not there, or there but not
// readable (which must never pass for "not there": Off would then delete
// the program it was meant to put back).
enum class CardRead { Read, Missing, Failed };

CardRead read_card(const char* path, Bytes& out) {
    struct stat st;
    if (stat(path, &st) != 0) return errno == ENOENT ? CardRead::Missing : CardRead::Failed;
    if (st.st_size < 0 || static_cast<std::size_t>(st.st_size) > kMaxFileBytes) return CardRead::Failed;
    if (!make_bytes(out, static_cast<std::size_t>(st.st_size))) return CardRead::Failed;
    FILE* file = std::fopen(path, "rb");
    if (file == nullptr) return CardRead::Failed;
    const std::size_t read = out.size == 0 ? 0 : std::fread(out.data.get(), 1, out.size, file);
    std::fclose(file);
    return read == out.size ? CardRead::Read : CardRead::Failed;
}

bool write_card(const char* path, const u8* data, std::size_t size) {
    FILE* file = std::fopen(path, "wb");
    if (file == nullptr) return false;
    const bool wrote = size == 0 || std::fwrite(data, 1, size, file) == size;
    const bool closed = std::fclose(file) == 0;
    return wrote && closed;
}

bool card_file_exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

// Whether the unfinished mark is on the card. Absent only when the card
// says there is no such file: any other answer could hide a mark, and a
// hidden mark would let a copy still needed be saved over or deleted.
enum class Mark { There, Absent, Unknown };

Mark unfinished_mark() {
    struct stat st;
    if (stat(kUnfinishedMark, &st) == 0) return Mark::There;
    return errno == ENOENT ? Mark::Absent : Mark::Unknown;
}

// Removes the mark; true once the card says it is gone.
bool remove_mark() {
    std::remove(kUnfinishedMark);
    if (unfinished_mark() == Mark::Absent) return true;
    logf("Start at power-on: %s could not be removed.\n", kUnfinishedMark);
    return false;
}

// The choice Priiloader had before RiftWii, as autoboot.txt holds it.
// `choice` is -1 when there is no file; false when it can't be read.
bool read_saved_choice(int& choice) {
    choice = -1;
    Bytes text;
    CardRead read = read_card(kBackupChoice, text);
    if (read == CardRead::Missing) read = read_card(kBackupChoiceNew, text);
    if (read == CardRead::Missing) return true;
    if (read == CardRead::Failed || text.size == 0 || text.size > 15) return false;
    // strtol, not sscanf: RiftWii calls no scanf, which costs MEM1
    // (docs/MEMORY.md, "Linked out").
    char line[16];
    std::memcpy(line, text.data.get(), text.size);
    line[text.size] = '\0';
    char* end = nullptr;
    const long number = std::strtol(line, &end, 10);
    if (end == line) return false;
    choice = static_cast<int>(number);
    return true;
}

// The mark goes first: cut short after it, the leftover copy is only
// stale (the next On saves over it), while a mark left without its copy
// would make the next Off take "no copy" and delete the program just put
// back. False, with the copy kept, when the mark is not surely gone.
bool remove_backup() {
    if (!remove_mark()) return false;
    std::remove(kBackupProgram);
    std::remove(kBackupInfo);
    std::remove(kBackupChoice);
    std::remove(kBackupChoiceNew);
    std::remove(kBackupFolder);
    return true;
}

bool mark_unfinished() {
    static const char kLine[] = "A change to Priiloader's files is under way.\n";
    return write_card(kUnfinishedMark, reinterpret_cast<const u8*>(kLine), sizeof kLine - 1);
}

// Keeps what Priiloader starts now on the card: its program and that
// program's info when it has one, then its choice, last.
bool save_backup(int choice, const Bytes& program, bool has_program) {
    mkdir("sd:/riftwii", 0777);
    mkdir(kBackupFolder, 0777);
    std::remove(kBackupChoice);
    std::remove(kBackupChoiceNew);
    if (!has_program) {
        std::remove(kBackupProgram);
        std::remove(kBackupInfo);
    } else {
        if (!write_card(kBackupProgram, program.data.get(), program.size)) return false;
        Bytes info;
        const s32 info_read = read_nand(kPriiloaderProgramInfoPath, info);
        if (info_read == kNandNoSuchFile) {
            std::remove(kBackupInfo);
        } else if (info_read < 0 || !write_card(kBackupInfo, info.data.get(), info.size)) {
            return false;
        }
    }
    char line[16];
    const int length = std::snprintf(line, sizeof line, "%d\n", choice);
    return write_card(kBackupChoice, reinterpret_cast<const u8*>(line), static_cast<std::size_t>(length));
}

// Priiloader still holds RiftWii's program but was set to start something
// else in its own menu: that choice is what Off should go back to, so it
// replaces the copy's choice. The copy's program (what Priiloader held
// before RiftWii's) stays: the program there now is RiftWii's own. The old
// choice stays until the new one is on the card whole (kBackupChoiceNew).
bool save_backup_choice(int choice) {
    mkdir("sd:/riftwii", 0777);
    mkdir(kBackupFolder, 0777);
    // An earlier swap cut short before its rename left autoboot.new as the
    // only choice: it takes autoboot.txt's name first, so a failed write
    // below can't lose it.
    if (!card_file_exists(kBackupChoice) && card_file_exists(kBackupChoiceNew) &&
        std::rename(kBackupChoiceNew, kBackupChoice) != 0) {
        return false;
    }
    char line[16];
    const int length = std::snprintf(line, sizeof line, "%d\n", choice);
    if (!write_card(kBackupChoiceNew, reinterpret_cast<const u8*>(line), static_cast<std::size_t>(length))) {
        std::remove(kBackupChoiceNew);
        return false;
    }
    // libfat won't rename onto an existing file: the old one goes first.
    // Cut short between the two, read_saved_choice takes the new file.
    if (card_file_exists(kBackupChoice) && std::remove(kBackupChoice) != 0) {
        std::remove(kBackupChoiceNew);
        return false;
    }
    return std::rename(kBackupChoiceNew, kBackupChoice) == 0;
}

PowerOnError nand_error(s32 result) {
    if (result == kNandRefused) return PowerOnError::Refused;
    if (result == kNoMemory) return PowerOnError::OutOfMemory;
    return PowerOnError::WriteFailed;
}

// A read before any change: nothing was written, so not WriteFailed.
PowerOnError read_error(s32 result) {
    if (result == kNandRefused) return PowerOnError::Refused;
    if (result == kNoMemory) return PowerOnError::OutOfMemory;
    return PowerOnError::ReadFailed;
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
    if (read_card(kInstallerPath, installer) != CardRead::Read) {
        logf("Start at power-on: %s could not be read.\n", kInstallerPath);
        return card_file_exists(kInstallerPath) ? PowerOnError::BadInstaller : PowerOnError::NoInstaller;
    }
    std::size_t offset = 0;
    std::size_t length = 0;
    std::string why;
    if (!find_channel_forwarder(installer.data.get(), installer.size, offset, length, why)) {
        logf("Start at power-on: no forwarder to give Priiloader: %s.\n", why.c_str());
        return PowerOnError::BadInstaller;
    }
    // After a change that was cut short, Priiloader's files are part
    // RiftWii's: the copy from before stays as it is.
    const Mark mark = unfinished_mark();
    if (mark == Mark::Unknown) {
        logf("Start at power-on: the card could not say whether %s is there; Priiloader is left as it is.\n",
             kUnfinishedMark);
        return PowerOnError::BackupUnreadable;
    }
    const bool unfinished = mark == Mark::There;
    if (!unfinished && now.program_read < 0 && now.program_read != kNandNoSuchFile) {
        // A program that is there but can't be read could not be kept.
        logf("Start at power-on: Priiloader's program could not be read (%d), so it is left as it is.\n",
             static_cast<int>(now.program_read));
        return read_error(now.program_read);
    }
    if (!now.ours && !unfinished) {
        // An empty main.bin starts nothing: kept as no program, so Off never meets an empty copy.
        const bool has_program = now.program_read >= 0 && now.program.size > 0;
        if (!save_backup(now.choice, now.program, has_program)) {
            logf("Start at power-on: what Priiloader starts now could not be kept in %s; nothing was changed.\n",
                 kBackupFolder);
            return PowerOnError::BackupFailed;
        }
        logf("Start at power-on: Priiloader's choice %d%s kept in %s.\n", now.choice,
             has_program ? " and its program" : "", kBackupFolder);
    } else if (now.ours && !unfinished && now.choice != static_cast<int>(PriiloaderAutoboot::InstalledFile)) {
        if (!save_backup_choice(now.choice)) {
            logf("Start at power-on: Priiloader's choice %d could not be kept in %s; nothing was changed.\n",
                 now.choice, kBackupFolder);
            return PowerOnError::BackupFailed;
        }
        logf("Start at power-on: Priiloader holds RiftWii's program but was set to choice %d; that choice is "
             "kept in %s.\n",
             now.choice, kBackupFolder);
    }
    mkdir("sd:/riftwii", 0777);
    mkdir(kBackupFolder, 0777);
    if (!mark_unfinished()) {
        logf("Start at power-on: %s could not be written; nothing was changed.\n", kUnfinishedMark);
        return PowerOnError::CardWriteFailed;
    }
    // Priiloader never starts a program half written: while the files
    // change, it starts the Wii Menu.
    const bool was_installed_file = now.choice == static_cast<int>(PriiloaderAutoboot::InstalledFile);
    if (was_installed_file && !set_choice(now.settings, PriiloaderAutoboot::WiiMenu)) {
        logf("Start at power-on: Priiloader's settings could not be written; its files are unchanged.\n");
        return PowerOnError::WriteFailed;
    }
    s32 result = write_nand(kPriiloaderProgramPath, installer.data.get() + offset, length);
    if (result >= 0) {
        const std::vector<std::uint8_t> info = priiloader_program_info(true);
        result = write_nand(kPriiloaderProgramInfoPath, info.data(), info.size());
    }
    if (result < 0) {
        logf("Start at power-on: Priiloader's program could not be written (%d); it starts %s now, and Off puts "
             "back what it started before.\n",
             static_cast<int>(result), was_installed_file ? "the Wii Menu" : "what it started before");
        return nand_error(result);
    }
    if (!set_choice(now.settings, PriiloaderAutoboot::InstalledFile)) {
        logf("Start at power-on: the forwarder is in place, but Priiloader's settings could not be written.\n");
        return PowerOnError::WriteFailed;
    }
    if (!remove_mark()) {
        // Priiloader starts RiftWii, but the card still says the change
        // didn't finish: the row shows that, and Off puts things back.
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
    const Mark mark = unfinished_mark();
    if (mark == Mark::Unknown) {
        logf("Start at power-on: the card could not say whether %s is there; Priiloader is left as it is.\n",
             kUnfinishedMark);
        return PowerOnError::BackupUnreadable;
    }
    const bool unfinished = mark == Mark::There;
    if (!now.ours && !unfinished) {
        logf("Start at power-on: already off (Priiloader's program is not RiftWii's).\n");
        return PowerOnError::None;
    }
    // Everything to put back is read before anything changes: a copy that
    // is there but can't be read stops here, rather than pass for none.
    int saved_choice = -1;
    Bytes saved_program;
    Bytes saved_info;
    const CardRead program_read = read_card(kBackupProgram, saved_program);
    const CardRead info_read = read_card(kBackupInfo, saved_info);
    // An empty main.bin is no program RiftWii saved (save_backup writes a
    // program whole, and Priiloader's are never empty): a damaged copy.
    const bool empty_program = program_read == CardRead::Read && saved_program.size == 0;
    if (!read_saved_choice(saved_choice) || program_read == CardRead::Failed || info_read == CardRead::Failed ||
        empty_program) {
        logf("Start at power-on: the copy in %s could not be read; Priiloader is left as it is.\n", kBackupFolder);
        return PowerOnError::BackupUnreadable;
    }
    const bool has_saved_program = program_read == CardRead::Read;
    PriiloaderAutoboot back = priiloader_autoboot_or_wii_menu(saved_choice);
    if (back == PriiloaderAutoboot::InstalledFile && !has_saved_program) back = PriiloaderAutoboot::WiiMenu;
    // Priiloader's choice is RiftWii's to change while it starts RiftWii's
    // program, or after a cut-short change (which may have left the Wii
    // Menu in its place); a choice the player made since is theirs.
    const bool starts_ours = now.choice == static_cast<int>(PriiloaderAutoboot::InstalledFile) && now.ours;
    const bool restore_choice = starts_ours || unfinished;
    // The folder may be gone (another card, or sd:/riftwii deleted) while
    // Priiloader still starts RiftWii: Off must still be able to run.
    mkdir("sd:/riftwii", 0777);
    mkdir(kBackupFolder, 0777);
    if (!mark_unfinished()) {
        logf("Start at power-on: %s could not be written; Priiloader is left as it is.\n", kUnfinishedMark);
        return PowerOnError::CardWriteFailed;
    }
    // While the program changes back, Priiloader starts the Wii Menu (or
    // what it started before RiftWii, when that was not a program).
    if (restore_choice) {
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
        if (result >= 0) {
            result = info_read == CardRead::Read
                         ? write_nand(kPriiloaderProgramInfoPath, saved_info.data.get(), saved_info.size)
                         : delete_nand(kPriiloaderProgramInfoPath);
        }
    } else {
        result = delete_nand(kPriiloaderProgramPath);
        if (result >= 0) result = delete_nand(kPriiloaderProgramInfoPath);
    }
    if (result < 0) {
        logf("Start at power-on: Priiloader's program could not be %s (%d); Off can be tried again.\n",
             has_saved_program ? "put back" : "removed", static_cast<int>(result));
        return nand_error(result);
    }
    if (restore_choice && back == PriiloaderAutoboot::InstalledFile &&
        !set_choice(now.settings, PriiloaderAutoboot::InstalledFile)) {
        logf("Start at power-on: the earlier program is back, but Priiloader's settings could not be written; "
             "Off can be tried again.\n");
        return PowerOnError::WriteFailed;
    }
    if (!remove_backup()) {
        // Priiloader is as it was, but the mark is still on the card: Off
        // again is harmless (it puts back the same files) and tidies up.
        return PowerOnError::WriteFailed;
    }
    if (restore_choice) {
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
    // A mark the card can't rule out counts as there: Off then says why
    // it can't go on, rather than On saving over a copy still needed.
    if (unfinished_mark() != Mark::Absent) {
        logf("Start at power-on: an earlier change to Priiloader did not finish (%s is there or could not be "
             "checked).\n",
             kUnfinishedMark);
        return PowerOnStart::Unfinished;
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
    // The power button, RESET and HOME wait until Priiloader's files and
    // the copy on the card agree again.
    const CardWriteHold hold;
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
        return read_error(now.settings_read);
    }
    if (now.choice < 0) return PowerOnError::UnknownSettings;
    return on ? turn_on(now) : turn_off(now);
}

}  // namespace riftwii::wii

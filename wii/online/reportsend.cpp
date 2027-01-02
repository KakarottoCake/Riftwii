// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "reportsend.hpp"
#include "rtwnet.h"
#include "riftwii/wiinethistory.hpp"

#include <dirent.h>
#include <malloc.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cstring>
#include <ctime>
#include <new>
#include <string>
#include <vector>

#include <gccore.h>
#include <ogc/conf.h>
#include <wiiuse/wpad.h>

#include "boot.hpp"
#include "gcadapter.hpp"
#include "textfile.hpp"
#include "usbinput.hpp"
#include "ios_reload.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "menuios.hpp"
#include "online.hpp"
#include "plugins.hpp"
#include "restart.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/gamefault.hpp"
#include "rtfault.h"
#include "riftwii/gccrash.hpp"
#include "riftwii/http.hpp"
#include "riftwii/problemreport.hpp"
#include "riftwii/profiles.hpp"
#include "riftwii/sha256.hpp"
#include "riftwii/textlines.hpp"
#include "riftwii/wpadlog.hpp"
#include "riftwii/timetext.hpp"
#include "rtwlog.h"
#include "wiidrc.h"
#include "wpadhook.hpp"
#include "nanduse.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kSessionLog = "sd:/riftwii/session.log";
constexpr const char* kPreviousLog = "sd:/riftwii/session-previous.log";
constexpr const char* kCrashFile = "sd:/riftwii/crash.txt";
constexpr const char* kStateFile = "sd:/riftwii/report-state.txt";
constexpr const char* kGameCrashFile = "sd:/riftwii/gamecrash.txt";
constexpr const char* kGameCrashRecord = "/shared2/riftwii/crash.bin";  // runtime/rtfault.h
constexpr const char* kWpadLogFile = "sd:/riftwii/wpadlog.txt";
constexpr const char* kWpadLogRecord = "/shared2/riftwii/wpadlog.bin";  // runtime/rtwlog.h
// Three paste sites from three different hosts, tried in this order, so one
// that is down, blocked on a network or refuses a report doesn't stop it.
// dpaste.com: a form post with the text as "content". It refused a tester's
// report with a 413 on 2026-12-18 while taking test text of any size.
constexpr const char* kDpasteUrl = "https://dpaste.com/api/v2/";
// mclo.gs: a log site (kept 90 days), the same form without dpaste.com's
// other fields; it answers with JSON.
constexpr const char* kMclogsUrl = "https://api.mclo.gs/1/log";
// paste.c-net.org: the text itself as the body; it answers with the link.
// It replaced paste.rs, which refused every upload from 2026-12-02 (#677).
constexpr const char* kCnetUrl = "https://paste.c-net.org/";
// More than this of one file is never read (the report keeps far less).
constexpr std::size_t kReadCap = 2u << 20;

bool g_game_crashed = false;  // ImportGameCrash found one this start

// One site's failure for the error list: a server's answer already names
// the site ("dpaste.com answered 413: ..."); a network failure doesn't.
std::string site_failure(const char* site, const std::string& why) {
    if (why.compare(0, std::strlen(site), site) == 0) return why;
    return std::string(site) + ": " + why;
}

void add_failure(std::string& errors, const std::string& failure) {
    if (!errors.empty()) errors += "; ";
    errors += failure;
}

bool read_text(const std::string& path, std::string& out) {
    out.clear();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buffer[4096];
    std::size_t got;
    // Checked as it grows: gather's caller says when there is no room.
    while (out.size() < kReadCap && (got = std::fread(buffer, 1, sizeof(buffer), f)) > 0) {
        if (!try_append(out, buffer, got)) {
            std::fclose(f);
            out.clear();
            return false;
        }
    }
    std::fclose(f);
    return true;
}

// FAT also gives every long name a short 8.3 alias ("SHARES~1.BAK" for
// shares.txt.bak, "SHARES~1.PAR" for shares.txt.part), and opening the alias
// opens the same file. The alias's exact spelling depends on what else was in
// the folder when the file was made (Windows switches to a hashed form such
// as "SH3F2A~1.BAK" after a few clashes), so any 8.3 name with a "~" and the
// extension TXT, BAK or PAR is treated as one. A pack that names its own
// files by their short aliases is unheard of, so this costs nothing real.
bool short_name_of_share_settings(const std::string& lowercase_name) {
    const std::size_t dot = lowercase_name.rfind('.');
    if (dot == std::string::npos || dot == 0 || dot > 8) return false;
    const std::string base = lowercase_name.substr(0, dot);
    const std::string extension = lowercase_name.substr(dot + 1);
    if (base.find('~') == std::string::npos) return false;
    return extension == "txt" || extension == "bak" || extension == "par";
}

// True for a file named shares.txt, shares.txt.bak or shares.txt.part (the
// copies a save leaves), in any folder and any letter case. FAT ignores case
// and the C library accepts "//" and "..", so comparing the whole path would
// let "RiftWii//Shares.txt" from a pack's list read the very same file. FAT
// also drops trailing dots and spaces from a name, so those are dropped here
// before comparing. A path with a NUL byte counts too: the file opened would
// be the one named before the NUL, which this check never saw.
bool names_share_settings(const std::string& path) {
    if (path.find('\0') != std::string::npos) return true;
    // The SD card library may open "riftwii/shares.txt/" as the file itself,
    // so trailing slashes (and FAT's ignored trailing dots and spaces) are
    // dropped before the last name is taken.
    std::string trimmed = path;
    while (!trimmed.empty() && (trimmed.back() == '/' || trimmed.back() == '.' || trimmed.back() == ' ')) {
        trimmed.pop_back();
    }
    const std::size_t slash = trimmed.find_last_of("/:");
    std::string name = trimmed.substr(slash == std::string::npos ? 0 : slash + 1);
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (name == "shares.txt" || name == "shares.txt.bak" || name == "shares.txt.part") return true;
    return short_name_of_share_settings(name);
}

ReportPart file_part(const std::string& path) {
    ReportPart part;
    part.name = path;
    // Login details never belong in a public report, even if a pack's
    // choices accidentally name the settings file as one of its files.
    if (names_share_settings(path)) {
        part.found = false;
        return part;
    }
    part.found = read_text(path, part.text);
    // The player's RiiTag key never goes into a report: it is posted publicly.
    if (part.found && path == "sd:/riftwii/settings.txt") part.text = hide_settings_secrets(part.text);
    return part;
}

// crash.txt's time and size, "" when there is none.
std::string crash_stamp() {
    struct stat st;
    if (stat(kCrashFile, &st) != 0) return "";
    return std::to_string(static_cast<long long>(st.st_mtime)) + " " + std::to_string(static_cast<long long>(st.st_size));
}

std::string asked_stamp() {
    std::string text;
    if (!read_text(kStateFile, text)) return "";
    const std::size_t at = text.find("crash ");
    if (at == std::string::npos) return "";
    return text.substr(at + 6, text.find('\n', at) - at - 6);
}

void save_asked(const std::string& stamp) {
    if (FILE* f = std::fopen(kStateFile, "wb")) {
        std::fprintf(f, "crash %s\n", stamp.c_str());
        std::fclose(f);
    }
}

// A title's version and content count from its TMD view; false when the
// title is not installed.
bool title_version(u64 title, unsigned& version, unsigned& contents) {
    // Borrowed from the heap for the one title rather than kept in .bss
    // (the test build's .bss reached the pinned buffers at 0x80FFC000 with
    // the pad code's MEM2 move on top of main). With no memory the title
    // is left out of the report, as an unreadable one is.
    constexpr u32 kViewBytes = 0x1000;
    u32 size = 0;
    if (ES_GetTMDViewSize(title, &size) < 0 || size < sizeof(tmd_view) || size > kViewBytes) return false;
    u8* const view = static_cast<u8*>(memalign(32, kViewBytes));
    if (view == nullptr) return false;
    const bool read = ES_GetTMDView(title, reinterpret_cast<tmd_view*>(view), size) >= 0;
    if (read) {
        const tmd_view* v = reinterpret_cast<const tmd_view*>(view);
        version = v->title_version;
        contents = v->num_contents;
    }
    free(view);
    return read;
}

const char* region_name() {
    CONF_Init();
    switch (CONF_GetRegion()) {
        case CONF_REGION_JP: return "Japan";
        case CONF_REGION_US: return "USA";
        case CONF_REGION_EU: return "Europe";
        case CONF_REGION_KR: return "Korea";
        case CONF_REGION_CN: return "China";
        default: return "unknown";
    }
}

// Every IOS on the console with its version, a cIOS slot's content count
// as well (a stub has few; d2x has many).
std::string describe_ios() {
    std::string out;
    for (unsigned slot = 3; slot < 256; ++slot) {
        unsigned version = 0, contents = 0;
        if (!title_version(0x100000000ull | slot, version, contents)) continue;
        if (!out.empty()) out += ", ";
        out += std::to_string(slot) + " v" + std::to_string(version);
        if (slot >= 200) out += " (" + std::to_string(contents) + " contents)";
    }
    return out.empty() ? "(none readable)" : out;
}

std::string describe_system(const std::string& reason) {
    char when[64] = "unknown time";
    const std::time_t now = std::time(nullptr);
    if (const std::tm* t = std::localtime(&now)) format_time(when, sizeof(when), "%Y-%m-%d %H:%M:%S", *t);
    unsigned menu_version = 0, menu_contents = 0;
    const bool menu = title_version(0x100000002ull, menu_version, menu_contents);
    std::string s = "RiftWii problem report\n";
    s += "Why: " + reason + "\n";
    s += std::string("RiftWii: ") + RIFTWII_VERSION + "\n";
    // Plugins run code the DOL does not carry: named with their stamps, so
    // a crash in one can be looked up in that plugin's ELF.
    s += "Plugins: " + plugin::Summary() + "\n";
    s += std::string("Made: ") + when + " (the console's clock)\n";
    s += std::string("Console: ") + (running_in_dolphin() ? "Dolphin" : is_wii_u() ? "Wii U (vWii)" : "Wii") +
         ", region " + region_name() + ", System Menu " +
         (menu ? "v" + std::to_string(menu_version) : std::string("unreadable")) + "\n";
    s += "Running: IOS" + std::to_string(IOS_GetVersion()) + " rev " + std::to_string(IOS_GetRevision());
    const int cios = MenuCiosSlot();
    s += cios != 0 ? ", the menu on cIOS " + std::to_string(cios) : std::string(", the menu on the Homebrew Channel's IOS");
    s += "\nMenu IOS setting: " + std::string(LoadMenuIos() == 0 ? "the Homebrew Channel's" : "IOS" + std::to_string(LoadMenuIos())) + "\n";
    s += "IOS installed: " + describe_ios() + "\n";
    s += "Controllers now: " + DescribeControllers() + "\n";
    const RestartNote& note = CurrentRestartNote();
    if (note.kind != RestartKind::None) s += "This run started after: " + note.message + "\n";
    // Test switches turn parts of RiftWii off: named up front, so a report
    // does not read like a bug when one was left in settings.txt.
    const auto tests = Settings().other.find("debug_off");
    if (tests != Settings().other.end() && !tests->second.empty())
        s += "Test switches ON in settings.txt: debug_off = " + tests->second + "\n";
    return s;
}

// The top of a pack folder: names and sizes, so a missing or misnamed
// file shows.
ReportPart listing(const std::string& dir) {
    ReportPart part;
    part.name = dir + " (folder listing)";
    DIR* d = opendir(dir.c_str());
    if (!d) {
        part.found = false;
        return part;
    }
    unsigned shown = 0;
    while (dirent* e = readdir(d)) {
        if (std::strcmp(e->d_name, ".") == 0 || std::strcmp(e->d_name, "..") == 0) continue;
        if (++shown > 400) {
            part.text += "(more not listed)\n";
            break;
        }
        const std::string path = dir + "/" + e->d_name;
        struct stat st;
        const bool ok = stat(path.c_str(), &st) == 0;
        if (ok && S_ISDIR(st.st_mode)) part.text += std::string(e->d_name) + "/\n";
        else part.text += std::string(e->d_name) + "  " + (ok ? std::to_string(static_cast<long long>(st.st_size)) : "?") + "\n";
    }
    closedir(d);
    return part;
}

// RiftWii's launch log ends at the channel handoff. Keep the pending
// update's identity and storage state early in the next report so a brief
// "Install Error" can be investigated without uploading the CTGP pack.
ReportPart ctgp_update_state() {
    ReportPart part{"CTGP-R update on the SD card", "", true};
    struct statvfs volume;
    if (statvfs("sd:/", &volume) == 0) {
        const std::uint64_t free_bytes = std::uint64_t(volume.f_bavail) * volume.f_frsize;
        part.text += "SD free space: " + std::to_string(free_bytes) + " bytes\n";
    } else {
        part.text += "SD free space: could not be read\n";
    }
    for (const char* path : {"sd:/apps/ctgpr/boot.dol", "sd:/ctgpr/blob.bin",
                             "sd:/ctgpr/jelly.bin", "sd:/ctgpr/update.dif"}) {
        struct stat info;
        const bool found = stat(path, &info) == 0 && S_ISREG(info.st_mode) && info.st_size >= 0;
        part.text += std::string(path) + ": ";
        if (!found) {
            part.text += "missing or unreadable\n";
            continue;
        }
        part.text += std::to_string(static_cast<long long>(info.st_size)) + " bytes\n";
        if (std::strcmp(path, "sd:/ctgpr/update.dif") != 0) continue;
        FILE* file = std::fopen(path, "rb");
        if (!file) {
            part.text += "Update header: could not be opened\n";
            continue;
        }
        std::uint8_t header[32];
        const std::size_t got = std::fread(header, 1, sizeof(header), file);
        std::fclose(file);
        part.text += ctgp_update_header_report(header, got, static_cast<std::uint64_t>(info.st_size));
    }
    return part;
}

// The XMLs of the packs the last launched game had on.
void add_packs(const std::string& choices, std::vector<ReportPart>& parts) {
    for (const std::string& file : enabled_pack_files(choices)) {
        if (file.find(" @ ") != std::string::npos) {
            parts.push_back({file + " (from a RiiFS server, not on the card)", "", false});
            continue;
        }
        if (file.find("..") != std::string::npos) continue;
        bool found = false;
        for (const char* dir : {"sd:/riivolution/", "sd:/apps/riivolution/", "usb:/riivolution/",
                                "usb:/apps/riivolution/", "sd:/"}) {
            ReportPart part = file_part(dir + file);
            if (!part.found) continue;
            parts.push_back(part);
            found = true;
            break;
        }
        if (!found) parts.push_back({file, "", false});
    }
}

void add_gc_remotes(std::vector<ReportPart>& parts) {
    for (const char* path : {"sd:/riftwii/gc/trace.bin", "sd:/riftwii/gc/trace-crash.bin"}) {
        std::string raw;
        if (!read_text(path, raw)) continue;  // at most kReadCap; a trace is 128 KB
        const std::vector<std::uint8_t> trace(raw.begin(), raw.end());
        std::string text;
        if (riftwii::describe_gc_usb_pads(trace, text)) {
            parts.push_back({std::string("USB controllers in the GameCube game (") + path + ")", text, true});
        }
        if (riftwii::describe_gc_lan(trace, text)) {
            parts.push_back({std::string("GameCube LAN play (") + path + ")", text, true});
        }
        if (!riftwii::describe_gc_remotes(trace, text)) continue;
        parts.push_back({std::string("Wii Remotes in the GameCube game (") + path + ")", text, true});
        return;
    }
}

// The report in `report`, or false when there is no room to make it: the
// files are read through checked buffers, and the copies assemble_report
// makes of them are asked for before it runs.
bool gather(const std::string& reason, std::size_t limit, std::string& report) {
    OutOfMemoryScope out_of_memory;
    std::vector<ReportPart> parts;
    parts.push_back(file_part(kCrashFile));
    parts.push_back(file_part(kGameCrashFile));
    parts.push_back(file_part(kWpadLogFile));
    // ProMote and PadMote (Wii U plugins that turn the GamePad and the Wii U
    // Pro Controller into Wii Remotes) write these, mostly when a part of
    // them could not be set up.
    for (const char* path : {"sd:/wiiu/promote.log", "sd:/wiiu/padmote.log"}) {
        const ReportPart plugin_log = file_part(path);
        if (plugin_log.found) parts.push_back(plugin_log);
    }
    const ReportPart boot = file_part("sd:/riftwii/boot.log");
    parts.push_back(boot);
    if (boot.text.find("CTGP-R channel: starting ") != std::string::npos)
        parts.push_back(ctgp_update_state());
    // Check each cIOS's results, early: a long report is cut at its end.
    parts.push_back(file_part("sd:/riftwii/usbcheck.txt"));
    ReportPart previous = file_part(kPreviousLog);
    if (!previous.found) previous = file_part(std::string(kPreviousLog) + ".backup");
    parts.push_back(previous);
    // The open session log is closed while it is read.
    LogClose();
    parts.push_back(file_part(kSessionLog));
    LogReopen();
    parts.push_back(file_part("sd:/riftwii/cardlog.txt"));
    parts.push_back(file_part("sd:/riftwii/settings.txt"));
    parts.push_back(file_part("sd:/riftwii/menu_ios.txt"));
    parts.push_back(file_part("sd:/riftwii/update.txt"));
    parts.push_back(file_part("sd:/riftwii/channel.log"));
    // The game and packs of the last launch.
    const std::string id = launched_game_id(boot.text);
    if (!id.empty()) {
        // A launch from one of the game's profile tiles ran that tile's
        // choices (riftwii/profiles.hpp), its mods and cheats among them.
        const ReportPart lastTile = file_part(riftwii::kLastTilePath);
        const std::string tile = riftwii::launched_choices_key(id, lastTile.found ? lastTile.text : "");
        ReportPart choices = file_part("sd:/riftwii/choices/" + tile + ".txt");
        parts.push_back(choices);
        // The border note is the game's, whichever tile ran it.
        parts.push_back(file_part("sd:/riftwii/choices/" + id + ".video"));
        // The cheats picked, as the cheat file has them (a tester's own
        // code that did nothing could not be seen before).
        const ReportPart cheats = file_part(CheatPath(id));
        if (choices.found) parts.push_back({"cheats picked for " + tile, picked_cheats_report(choices.text, cheats.text), true});
        add_packs(choices.text, parts);
    }
    // The Wii Remotes of the last GameCube game: how far its Bluetooth got,
    // from the loader's trace (kept as trace-crash.bin after a crash), so a
    // report says why a remote did nothing even when the game did not crash.
    if (boot.text.find("GameCube (native): ") != std::string::npos) add_gc_remotes(parts);
    parts.push_back(listing("sd:/riivolution"));
    parts.push_back(listing("sd:/riftwii"));
    std::size_t held = 0;
    for (const ReportPart& part : parts) held += part.text.size();
    if (out_of_memory.failed() || !have_room(2 * held + limit)) return false;
    report = assemble_report(describe_system(reason), parts, limit);
    return true;
}

}  // namespace

namespace {

constexpr const char* kLogDir = "sd:/riftwii/logs";
constexpr unsigned kKeptLogFolders = 10;

std::string LogStamp(std::time_t when) {
    struct tm local;
    if (when <= 0 || localtime_r(&when, &local) == nullptr) return std::string();
    if (local.tm_year + 1900 < 2020) return std::string();
    char text[32];
    std::snprintf(text, sizeof text, "%04d%02d%02d-%02d%02d%02d", local.tm_year + 1900, local.tm_mon + 1,
                  local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    return text;
}

bool CopyFile(const std::string& from, const std::string& to) {
    FILE* in = std::fopen(from.c_str(), "rb");
    if (!in) return false;
    FILE* out = std::fopen(to.c_str(), "wb");
    bool ok = out != nullptr;
    char buffer[4096];
    std::size_t got = 0;
    while (ok && (got = std::fread(buffer, 1, sizeof buffer, in)) > 0)
        ok = std::fwrite(buffer, 1, got, out) == got;
    if (std::ferror(in)) ok = false;
    std::fclose(in);
    if (out) {
        if (std::fflush(out) != 0 || fsync(fileno(out)) != 0) ok = false;
        if (std::fclose(out) != 0) ok = false;
    }
    if (!ok) std::remove(to.c_str());
    return ok;
}

bool MoveFile(const std::string& from, const std::string& to) {
    if (std::rename(from.c_str(), to.c_str()) == 0) return true;
    if (!CopyFile(from, to)) return false;
    return std::remove(from.c_str()) == 0;
}

bool PublishFile(const std::string& temp, const std::string& destination) {
    if (std::rename(temp.c_str(), destination.c_str()) == 0) return true;
    // Some FAT implementations cannot rename over an existing file. Keep
    // that file as a recoverable backup until the staged copy is published.
    const std::string backup = destination + ".backup";
    struct stat info;
    if (stat(destination.c_str(), &info) != 0) return false;
    if (stat(backup.c_str(), &info) == 0 && std::remove(backup.c_str()) != 0) return false;
    if (std::rename(destination.c_str(), backup.c_str()) != 0) return false;
    if (std::rename(temp.c_str(), destination.c_str()) != 0) {
        std::rename(backup.c_str(), destination.c_str());
        return false;
    }
    std::remove(backup.c_str());
    return true;
}

void DeleteFolder(const std::string& path) {
    if (DIR* dir = opendir(path.c_str())) {
        while (const dirent* entry = readdir(dir)) {
            const std::string name = entry->d_name;
            if (name == "." || name == "..") continue;
            std::remove((path + "/" + name).c_str());
        }
        closedir(dir);
    }
    std::remove(path.c_str());
}

bool LogFolderName(const std::string& name) {
    if (name.rfind("undated", 0) == 0) return true;
    if (name.size() < 15 || name[8] != '-') return false;
    for (std::size_t index = 0; index < 15; ++index) {
        if (index != 8 && (name[index] < '0' || name[index] > '9')) return false;
    }
    if (name.size() == 15) return true;
    return name.size() > 16 && name[15] == '-' && name.find_first_not_of("0123456789", 16) == std::string::npos;
}

struct LogFolder {
    std::string name;
    std::time_t when = 0;
};

void PruneLogFolders(const std::string& current) {
    std::vector<LogFolder> folders;
    if (DIR* dir = opendir(kLogDir)) {
        while (const dirent* entry = readdir(dir)) {
            const std::string name = entry->d_name;
            if (!LogFolderName(name)) continue;
            const std::string path = std::string(kLogDir) + "/" + name;
            struct stat st;
            folders.push_back({name, stat(path.c_str(), &st) == 0 ? st.st_mtime : 0});
        }
        closedir(dir);
    }
    std::sort(folders.begin(), folders.end(), [](const LogFolder& a, const LogFolder& b) {
        return a.when != b.when ? a.when < b.when : a.name < b.name;
    });
    for (std::size_t i = 0; i < folders.size() && folders.size() > kKeptLogFolders;) {
        const std::string path = std::string(kLogDir) + "/" + folders[i].name;
        if (path == current) {
            ++i;
            continue;
        }
        DeleteFolder(path);
        folders.erase(folders.begin() + static_cast<std::vector<LogFolder>::difference_type>(i));
    }
}

// mkdir reserves the name rather than reusing a folder after a stat check.
std::string NewLogFolder(const std::string& stamp) {
    const std::string base = std::string(kLogDir) + "/" + (stamp.empty() ? "undated" : stamp);
    const unsigned first = stamp.empty() ? 1 : 0;
    for (unsigned n = first; n < 1000; ++n) {
        const std::string path = base + (n == 0 ? "" : "-" + std::to_string(n));
        if (mkdir(path.c_str(), 0777) == 0) return path;
        if (errno != EEXIST) return "";
    }
    return "";
}

// Crash records survive reporting. Remember the last archived contents and
// timestamp so an unchanged old record is not attached to every new session.
void CopyNewDiagnostic(const char* source, const std::string& folder, const char* name) {
    struct stat info;
    if (stat(source, &info) != 0 || info.st_size < 0 || static_cast<std::size_t>(info.st_size) > kReadCap) return;
    std::string contents;
    if (!read_text(source, contents) || contents.size() != static_cast<std::size_t>(info.st_size)) return;
    const Sha256Digest digest = sha256(reinterpret_cast<const std::uint8_t*>(contents.data()), contents.size());
    std::string fingerprint = std::to_string(static_cast<long long>(info.st_mtime)) + " ";
    fingerprint += hex_bytes(digest.data(), digest.size());
    const std::string marker = std::string(kLogDir) + "/" + name + ".last";
    std::string previous;
    if (read_text(marker, previous) && previous == fingerprint) return;
    if (!CopyFile(source, folder + "/" + name)) return;
    ReplaceWholeFile(marker, fingerprint.data(), fingerprint.size());
}

}  // namespace

bool RotateSessionLog() {
    // A power loss between the two FAT renames still leaves report input.
    const std::string backup = std::string(kPreviousLog) + ".backup";
    struct stat previous;
    if (stat(kPreviousLog, &previous) != 0 && errno == ENOENT)
        std::rename(backup.c_str(), kPreviousLog);
    struct stat st;
    if (stat(kSessionLog, &st) != 0) return errno == ENOENT;
    mkdir("sd:/riftwii", 0777);
    if (mkdir(kLogDir, 0777) != 0 && errno != EEXIST) return false;
    const std::string folder = NewLogFolder(LogStamp(st.st_mtime));
    if (folder.empty()) return false;
    const std::string archived = folder + "/session.log";
    if (!MoveFile(kSessionLog, archived)) {
        logf("The session log could not be archived; startup will append to it.\n");
        return false;
    }
    CopyFile("sd:/riftwii/boot.log", folder + "/boot.log");
    CopyNewDiagnostic(kCrashFile, folder, "crash.txt");
    CopyNewDiagnostic(kGameCrashFile, folder, "gamecrash.txt");
    CopyNewDiagnostic(kWpadLogFile, folder, "wpadlog.txt");
    // Publish only a complete, synced copy. A failed copy or rename leaves
    // the existing report input intact; the new log is safe in its archive.
    const std::string temp = std::string(kPreviousLog) + ".part";
    if (!CopyFile(archived, temp) || !PublishFile(temp, kPreviousLog)) {
        std::remove(temp.c_str());
        logf("The previous-session log could not be refreshed; its old copy and the new archive are kept.\n");
        return true;
    }
    PruneLogFolders(folder);
    return true;
}

std::string DescribeControllers() {
    static const char* const kExpansion[] = {"", " + Nunchuk", " + Classic Controller", " + guitar", " (Balance Board)"};
    std::string out;
    const auto add = [&out](const std::string& s) { out += (out.empty() ? "" : ", ") + s; };
    for (int i = 0; i < 4; ++i) {
        u32 type = 0;
        if (WPAD_Probe(i, &type) != WPAD_ERR_NONE) continue;
        std::string s = "Wii Remote " + std::to_string(i + 1);
        if (const WPADData* d = WPAD_Data(i)) {
            const unsigned exp = d->exp.type;
            if (exp == WPAD_EXP_CLASSIC && d->exp.classic.type == CLASSIC_TYPE_WIIU) {
                // libogc reads it as a Classic Controller; games do not
                // (the next launch keeps the Wii Remote log for that).
                s = "Wii U Pro Controller " + std::to_string(i + 1);
                note_wiiu_pro_seen();
            } else if (exp < sizeof(kExpansion) / sizeof(kExpansion[0])) s += kExpansion[exp];
            else if (exp != WPAD_EXP_NONE) s += " + expansion " + std::to_string(exp);
        }
        add(s);
    }
    const u32 ports = PAD_ScanPads();
    for (int i = 0; i < 4; ++i) {
        if (ports & (1u << i)) add("GameCube port " + std::to_string(i + 1));
    }
    GcAdapterView view;
    if (GcAdapterMenuLastView(view) && view.open && view.adapter_present) {
        std::string s = "GameCube adapter (ports";
        bool any = false;
        for (unsigned i = 0; i < GCAD_PORTS; ++i) {
            if (!view.adapter_ports[i]) continue;
            s += " " + std::to_string(i + 1);
            any = true;
        }
        add(s + (any ? ")" : " empty)"));
    }
    if (view.open) {
        for (unsigned i = 0; i < GCAD_HID_PADS; ++i) {
            if (!view.hid_ids[i]) continue;
            char pad[96];
            std::snprintf(pad, sizeof(pad), "USB controller %04x:%04x (%s)",
                          static_cast<unsigned>(view.hid_ids[i] >> 16),
                          static_cast<unsigned>(view.hid_ids[i] & 65535u),
                          view.hid_input[i] ? "input arrived" : "no input yet");
            add(pad);
        }
    }
    if (WiiDRC_Inited() && WiiDRC_Connected()) add("Wii U GamePad");
    const std::string usb = UsbInputDescribe();
    if (!usb.empty()) add(usb);
    if (out.empty()) out = "none found";
    const PadPairings pairings = ReadPadPairings();
    return out + "; " + DescribePadPairings(pairings);
}

// Whether the text is on the card now; it is in the log either way.
static bool save_game_crash(const std::string& text, const char* source) {
    bool saved = false;
    if (FILE* f = std::fopen(kGameCrashFile, "wb")) {
        const bool written = std::fputs(text.c_str(), f) >= 0;
        saved = std::fclose(f) == 0 && written;
    }
    g_game_crashed = true;
    const std::string first = text.substr(0, text.find('\n'));
    const std::string from = source ? std::string("from ") + source + ", " : std::string();
    logf("Game crash: %s (%s%s %s)\n", first.c_str(), from.c_str(), saved ? "saved as" : "couldn't be saved as",
         kGameCrashFile);
    // The whole record in the log too, so an older report still has it.
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = text.find('\n', at);
        logf("  %s\n", text.substr(at, end - at).c_str());
        if (end == std::string::npos) break;
        at = end + 1;
    }
    return saved;
}

// A GameCube game's crash: its loader's trace (riftwii/gccrash.hpp), kept
// as trace-crash.bin once read so it is asked about once; the next launch
// makes a new trace.bin. The game's ID from the launch's log.
static bool import_gc_crash() {
    static const char kTrace[] = "sd:/riftwii/gc/trace.bin";
    static const char kKept[] = "sd:/riftwii/gc/trace-crash.bin";
    std::string raw;
    if (!read_text(kTrace, raw)) return false;
    const std::vector<std::uint8_t> trace(raw.begin(), raw.end());
    std::string id, text;
    std::string boot;
    if (read_text("sd:/riftwii/boot.log", boot)) {
        // The loader's own line: "GameCube (native): GMSE04 (sd:/...)".
        static const char kLine[] = "GameCube (native): ";
        const std::size_t at = boot.find(kLine);
        if (at != std::string::npos && at + sizeof(kLine) - 1 + 6 <= boot.size()) id = boot.substr(at + sizeof(kLine) - 1, 6);
    }
    if (!describe_gc_crash(trace, id, text)) return false;
    std::remove(kKept);
    std::rename(kTrace, kKept);
    save_game_crash(text, kTrace);
    return true;
}

void ImportNetplayWaits() {
    if (NandOpen() < 0) return;
    // Keep the ring off the menu thread's stack. IOS needs whole cache lines.
    static_assert(sizeof(wnet_stats) <= 16384, "Waits must fit in one NAND cluster");
    auto* record = static_cast<wnet_stats*>(memalign(32, (sizeof(wnet_stats) + 31u) & ~31u));
    if (!record) {
        NandClose();
        return;
    }
    auto& stats = *record;
    const s32 fd = ISFS_Open(WNET_STATS_PATH, ISFS_OPEN_READ);
    if (fd >= 0) {
        const s32 got = ISFS_Read(fd, &stats, sizeof(stats));
        ISFS_Close(fd);
        ISFS_Delete(WNET_STATS_PATH);
        if (got >= static_cast<s32>(offsetof(wnet_stats, history)) && stats.magic == WNET_STATS_MAGIC) {
            logf("Wii netplay: last game waited on %u of %u frames (delay %u). Over a quarter frame: %u; "
                 "over a full frame: %u. Longest wait: %u us. Late or lost packets: %u.\n",
                 stats.waited, stats.frames, stats.delay, stats.quarter, stats.whole,
                 static_cast<unsigned>(stats.longest_ticks * 1000000ull / 60750000u), stats.skipped_packets);
            if (stats.frames)
                logf("Wii netplay: its own work took %u us a frame on average.\n",
                     static_cast<unsigned>(stats.own_time * 16ull * 1000000ull / 60750000u / stats.frames));
            if (stats.reason == WNET_END_OUT_OF_STEP) {
                LogBatch batch;
                if (!print_wiinet_history(stats, got, [](const char* text) { logf("%s", text); }))
                    logf("Wii netplay: the saved update history is missing, incomplete or damaged.\n");
            }
            stats.motion_plus[sizeof(stats.motion_plus) - 1] = '\0';
            if (stats.motion_plus[0])
                logf("Wii netplay: Wii Motion Plus in that game: %s.\n", stats.motion_plus);
            // In an older build's record a long text above can reach into the
            // count. The Wii keeps a number's highest byte first, so a letter
            // there makes it far bigger than any game's.
            if (stats.moves && stats.moves < 0x01000000u)
                logf("Wii netplay: another console's internet address or port changed %u time(s) during that game, as on "
                     "a phone hotspot. This console followed it there.\n", static_cast<unsigned>(stats.moves));
            if (stats.changed_socket)
                logf("Wii netplay: the Wii's system stopped handing over what the other consoles sent, at update %u. "
                     "RiftPlay gave up that connection %s (%d).\n",
                     static_cast<unsigned>(stats.changed_socket - 1u),
                     stats.changed_result < 0 ? "but could not open its spare one" : "and went on with its spare one",
                     static_cast<int>(stats.changed_result));
            if (stats.settled)
                logf("Wii netplay: %u of those frames also waited for the game's own background work: %u ms in all, "
                     "%u TV refreshes given up, longest %u ms.\n",
                     static_cast<unsigned>(stats.settled),
                     static_cast<unsigned>(stats.settle_time * 64ull / 60750u),
                     static_cast<unsigned>(stats.settle_refreshes), static_cast<unsigned>(stats.settle_longest / 60750u));
            if (stats.gave_up)
                logf("Wii netplay: %u time(s) a thread of the game was still busy after 5 seconds, and the game went on "
                     "without waiting for it. The last one had priority %u and was at 0x%08x, called from 0x%08x.\n",
                     static_cast<unsigned>(stats.gave_up), static_cast<unsigned>(stats.gave_up_priority),
                     static_cast<unsigned>(stats.gave_up_pc), static_cast<unsigned>(stats.gave_up_lr));
            if (stats.extra_reads) {
                logf("Wii netplay: %u read(s) ended on this console only. The game got each one after 10 seconds and "
                     "went on shared.\n", static_cast<unsigned>(stats.extra_reads));
                // Finished loads and calls to the Wii's own memory are held like
                // disc reads, but have no size, and their place is an older read's.
                if (stats.extra_bytes)
                    logf("Wii netplay: the first, at update %u, was a disc read: %u bytes from word 0x%08x of the disc.\n",
                         static_cast<unsigned>(stats.extra_frame), static_cast<unsigned>(stats.extra_bytes),
                         static_cast<unsigned>(stats.extra_word));
                else
                    logf("Wii netplay: the first, at update %u, was not a disc read, but the end of a load or a call to "
                         "the Wii's own memory.\n", static_cast<unsigned>(stats.extra_frame));
            }
            if (stats.failed_reads)
                logf("Wii netplay: %u of that game's disc reads failed on this console.\n",
                     static_cast<unsigned>(stats.failed_reads));
            // An older build's record has nothing here. The game's own count of
            // started reads takes in the ones that ended on this console only;
            // the shared counts leave those out (wnet_note_extra_read).
            if (stats.reason == WNET_END_DISC && stats.other_words[0]) {
                if (stats.own_words[0])
                    logf("Wii netplay: this console waited until %u of the disc reads every console shares had ended.\n",
                         static_cast<unsigned>(stats.own_words[0]));
                else
                    logf("Wii netplay: this console waited for the disc reads it had begun itself.\n");
                logf("Wii netplay: of the reads every console shares, %u had ended here and %u were given to the game. "
                     "The game had begun %u in all.\n", static_cast<unsigned>(stats.own_words[1]),
                     static_cast<unsigned>(stats.own_words[3]), static_cast<unsigned>(stats.own_words[2]));
            }
            if (stats.reason == WNET_END_OUT_OF_STEP)
                logf("Wii netplay: last game stopped sharing because the consoles were out of step at the check of "
                     "frame %u. Compared here: %08x %08x %08x %08x; on the other console: %08x %08x %08x %08x.\n",
                     stats.reason_frame, stats.own_words[0], stats.own_words[1], stats.own_words[2], stats.own_words[3],
                     stats.other_words[0], stats.other_words[1], stats.other_words[2], stats.other_words[3]);
            else if (stats.reason != WNET_END_LEFT || stats.stage > WNET_STAGE_PLAYING)
                logf("Wii netplay: last game stopped sharing because %s.\n",
                     stats.reason == WNET_END_PEER_LEFT ? "another console stopped"
                     : stats.reason == WNET_END_NO_ANSWER ? "another console didn't answer for 15 seconds"
                     : stats.reason == WNET_END_DISC      ? "this console waited over 5 seconds for loading to catch up"
                                                          : "this console left the game");
            // An older build's record has nothing here.
            if (stats.reason == WNET_END_NO_ANSWER && stats.own_words[0])
                logf("Wii netplay: by then this console had sent %u packets to the other one (the first other one, "
                     "with more than two) and had its number %u; %u were refused as damaged, old or a stranger's. IOS's last "
                     "answers: %d to a send (-1: none), %d to a receive (-6: nothing there). In the other console's "
                     "report, the same numbers tell whose packets got lost.\n",
                     static_cast<unsigned>(stats.own_words[0]), static_cast<unsigned>(stats.other_words[0]),
                     static_cast<unsigned>(stats.other_words[2]),
                     static_cast<int>(stats.own_words[1]), static_cast<int>(stats.other_words[1]));
            static const char* const kStages[] = {
                "it was still playing",
                "it started to leave for the menu, but didn't get as far as telling the other consoles",
                "it told the other consoles that it was leaving, but didn't get as far as closing its connection",
                "it closed its connection, but didn't get as far as shutting the network down",
                "it shut the network down; anything after that is the game's own way back to the menu"};
            // A frozen record deliberately stops following the exit stages.
            if (stats.reason != WNET_END_OUT_OF_STEP && stats.stage >= WNET_STAGE_PLAYING &&
                stats.stage <= WNET_STAGE_NETWORK_OFF)
                logf("Wii netplay: the last thing that game saved: %s.\n", kStages[stats.stage - WNET_STAGE_PLAYING]);
        } else {
            logf("Wii netplay: the last game left no complete record in the Wii's memory (read %d).\n", static_cast<int>(got));
        }
    }
    free(record);
    NandClose();
}

static void delete_record(const char* path) {
    if (NandOpen() < 0) return;
    ISFS_Delete(path);
    NandClose();
}

// The freeze watch's report as text, which then stays in the Wii's memory
// until it is saved. Empty without a report; such a file is deleted here.
static std::string read_freeze_watch() {
    if (NandOpen() < 0) return {};
    const s32 fd = ISFS_Open(RTFAULT_WATCH_PATH, ISFS_OPEN_READ);
    if (fd < 0) {
        NandClose();
        return {};
    }
    alignas(32) static rtfault_snapshot snapshot;
    const s32 got = ISFS_Read(fd, &snapshot, sizeof(snapshot));
    ISFS_Close(fd);
    NandClose();
    std::string text, error;
    if (got == 0) {
        logf("RiftPlay: the last game left no confirmation that the freeze watch was installed.\n");
    } else if (got == 32 && snapshot.record.magic == RTFAULT_WATCH_MARK) {
        const auto status = snapshot.record.version;
        logf("RiftPlay: %s\n", freeze_watch_status(status));
    } else if (got == static_cast<s32>(sizeof(snapshot)) && snapshot.record.exception == RTFAULT_FREEZE &&
               describe_game_fault(reinterpret_cast<const u8*>(&snapshot), sizeof(snapshot), text, error)) {
        logf("RiftPlay: the last game's freeze watch was installed and saved a snapshot.\n");
        return text;
    } else {
        // Left there, it would also keep the next freeze from being recorded.
        logf("RiftPlay: the freeze watch left an unreadable record (read %d); deleted.\n", static_cast<int>(got));
    }
    delete_record(RTFAULT_WATCH_PATH);
    return {};
}

// The same for the record of a game's crash.
static std::string read_crash_record() {
    if (NandOpen() < 0) return {};
    static u8 record[512] ATTRIBUTE_ALIGN(32);
    const s32 fd = ISFS_Open(kGameCrashRecord, ISFS_OPEN_READ);
    if (fd < 0) {
        NandClose();
        return {};
    }
    const s32 got = ISFS_Read(fd, record, sizeof(record));
    ISFS_Close(fd);
    // /dev/fs is not kept open: an IOS reload with it open damages the heap.
    NandClose();
    std::string text, error;
    if (got >= 0 && describe_game_fault(record, static_cast<std::size_t>(got), text, error)) return text;
    logf("Game crash: %s: %s; deleted\n", kGameCrashRecord, got < 0 ? "unreadable" : error.c_str());
    delete_record(kGameCrashRecord);
    return {};
}

void ImportGameCrash() {
    // A report that waits here comes with the next start.
    if (import_gc_crash()) return;
    const std::string frozen = read_freeze_watch();
    const std::string crashed = read_crash_record();
    if (frozen.empty() && crashed.empty()) return;
    // A game can stand still and then crash. Both go into the one file
    // together, and leave the Wii's memory only once they are in it.
    std::string text = frozen;
    if (!frozen.empty() && !crashed.empty()) text += "\nAfter that the game crashed:\n\n";
    text += crashed;
    if (!save_game_crash(text, crashed.empty() ? "the freeze watch" : nullptr)) {
        // The only copy: a tester's freeze may take a long evening to get.
        logf("Game crash: the record stays in the Wii's memory for the next start\n");
        return;
    }
    if (!frozen.empty()) delete_record(RTFAULT_WATCH_PATH);
    if (!crashed.empty()) delete_record(kGameCrashRecord);
}

void ImportWpadLog() {
    if (NandOpen() < 0) return;
    const s32 fd = ISFS_Open(kWpadLogRecord, ISFS_OPEN_READ);
    if (fd < 0) {
        NandClose();
        return;
    }
    // On the heap for the moment it is read: 82 KB kept for good would
    // only take room from the menu. Whole cache lines: the read invalidates
    // the line holding the record's last bytes (82536 is not a multiple of
    // 32), and with the heap's next header in it that header went back to
    // what the game left in memory; the next allocation failed and RiftWii
    // stopped at every return from a game that wrote this log.
    const std::size_t room = (sizeof(rtwlog_file) + 31) & ~std::size_t(31);
    u8* record = static_cast<u8*>(memalign(32, room));
    const s32 got = record != nullptr ? ISFS_Read(fd, record, sizeof(rtwlog_file)) : -1;
    ISFS_Close(fd);
    ISFS_Delete(kWpadLogRecord);
    // /dev/fs is not kept open: an IOS reload with it open damages the heap.
    NandClose();
    std::string text, error;
    const bool described = got >= 0 && describe_wpad_log(record, static_cast<std::size_t>(got), text, error);
    std::free(record);
    if (!described) {
        logf("Wii Remote log: %s: %s; deleted\n", kWpadLogRecord, got < 0 ? "unreadable" : error.c_str());
        return;
    }
    if (FILE* f = std::fopen(kWpadLogFile, "wb")) {
        std::fputs(text.c_str(), f);
        std::fclose(f);
    }
    const std::string first = text.substr(0, text.find('\n'));
    logf("%s (saved as %s for the next problem report)\n", first.c_str(), kWpadLogFile);
}

bool UnreportedCrash(std::string& what) {
    if (g_game_crashed) {
        what = "game";
        return true;
    }
    const RestartNote& note = CurrentRestartNote();
    const std::string asked = asked_stamp();
    const std::string stamp = crash_stamp();
    if (note.kind == RestartKind::Crashed) {
        what = "crash";
        return stamp.empty() || stamp != asked;
    }
    if (note.kind == RestartKind::LaunchFailed) {
        what = "launch";
        return true;
    }
    if (note.kind == RestartKind::OutOfMemory) {
        what = "memory";
        return true;
    }
    if (stamp.empty() || stamp == asked) return false;
    what = "crash";
    return true;
}

void NoteCrashAsked() {
    const std::string stamp = crash_stamp();
    if (!stamp.empty()) save_asked(stamp);
}

ReportOutcome SendProblemReport(const std::string& reason) {
    ReportOutcome out;
    std::string report;
    if (!gather(reason, kReportLimit, report)) {
        out.error = "not enough memory to gather the report";
        logf("Problem report: not sent: %s\n", out.error.c_str());
        return out;
    }
    out.bytes = report.size();
    if (FILE* f = std::fopen(kReportPath, "wb")) {
        out.saved = std::fwrite(report.data(), 1, report.size(), f) == report.size();
        out.saved = std::fclose(f) == 0 && out.saved;
    }
    int status = 0;
    std::string answer;
    // What was sent is compared with this, the report saved on the card.
    const std::size_t saved_size = report.size();
    // dpaste.com, then mclo.gs: form posts, so the text can grow three times:
    // half the report at most, and no room for it is a failure, not a crash.
    // Both take the same encoded text, so it is encoded once.
    {
        std::string why;
        std::string small;
        // A report that fits goes as it is (a usual one is about 60 KB); only a
        // larger one is gathered again at half the size, as the form can grow it.
        bool have_small = true;
        if (report.size() <= kReportLimit / 2) {
            small.swap(report);
        } else {
            std::string().swap(report);
            have_small = gather(reason, kReportLimit / 2, small);
        }
        // mclo.gs keeps 25,000 lines and cuts the rest without saying so
        // (its API documentation); a longer report goes to the next site.
        const bool mclogs_fits = std::count(small.begin(), small.end(), '\n') <= 25000;
        static const char kDpasteForm[] = "syntax=text&expiry_days=90&content=";
        static const char kMclogsForm[] = "content=";
        std::string body;
        if (!have_small || !try_reserve(body, sizeof(kDpasteForm) - 1 + url_encoded_size(small))) {
            why = "not enough memory to send it";
            add_failure(out.error, "dpaste.com and mclo.gs: " + why);
        } else {
            body = kDpasteForm;
            url_encode_append(small, body);
            out.bytes = small.size();
            std::string().swap(small);
            if (HttpPost(kDpasteUrl, "application/x-www-form-urlencoded", body, status, answer, why)) {
                out.sent = paste_link(status, answer, out.link, why, "dpaste.com");
            }
            if (!out.sent) {
                add_failure(out.error, site_failure("dpaste.com", why));
                logf("Problem report: %s; trying mclo.gs\n", out.error.c_str());
                // The same text with mclo.gs's one field in front: shorter,
                // so it is replaced in place.
                body.replace(0, sizeof(kDpasteForm) - 1, kMclogsForm);
                why.clear();
                status = 0;
                answer.clear();
                if (!mclogs_fits) {
                    why = "more than 25,000 lines, which it would cut; not sent there";
                } else if (HttpPost(kMclogsUrl, "application/x-www-form-urlencoded", body, status, answer, why)) {
                    out.sent = mclogs_link(status, answer, out.link, why);
                }
                if (!out.sent) {
                    add_failure(out.error, site_failure("mclo.gs", why));
                    logf("Problem report: %s; trying paste.c-net.org\n", site_failure("mclo.gs", why).c_str());
                }
            }
        }
    }
    // paste.c-net.org, when both fail: the whole report as it is, and once
    // more at half the size after a server error.
    for (int attempt = 0; !out.sent && attempt < 2; ++attempt) {
        const std::size_t limit = attempt == 0 ? kReportLimit : kReportLimit / 2;
        if (attempt == 1) {
            if (status < 500) break;
            logf("Problem report: paste.c-net.org answered %d to %u bytes; sending a shorter one\n", status,
                 static_cast<unsigned>(out.bytes));
        }
        std::string why;
        status = 0;
        answer.clear();
        if (!gather(reason, limit, report)) {
            why = "not enough memory to gather the report";
        } else {
            out.bytes = report.size();
            if (HttpPost(kCnetUrl, "text/plain; charset=utf-8", report, status, answer, why))
                out.sent = paste_link(status, answer, out.link, why, "paste.c-net.org");
        }
        std::string().swap(report);
        // Every failure is kept, the first 5xx too, so a later out-of-memory
        // doesn't hide what the server said.
        if (!out.sent) add_failure(out.error, site_failure("paste.c-net.org", why));
    }
    // Shorter than the report on the card, whichever site took it (the form
    // posts' half-size copy, paste.c-net.org's retry after a 5xx), or cut
    // short by the site (206).
    if (out.sent && out.bytes < saved_size) out.partial = true;
    if (out.sent) {
        logf("Problem report: sent, %s (%u bytes%s)\n", out.link.c_str(), static_cast<unsigned>(out.bytes),
             out.partial ? ", shorter than the report on the card" : "");
    } else {
        logf("Problem report: not sent: %s (%u bytes, %s)\n", out.error.c_str(), static_cast<unsigned>(out.bytes),
             out.saved ? "saved to sd:/riftwii/report.txt" : "not saved either");
    }
    return out;
}

#ifdef RIFTWII_TEST_BUILD
bool TestPasteSites() {
    bool all_took_it = true;
    static const char kText[] = "RiftWii paste site test: made-up text, not a report.\n";
    std::string encoded;
    url_encode_append(kText, encoded);
    struct Site {
        const char* name;
        const char* url;
        const char* type;
        std::string body;
    };
    const Site sites[] = {
        {"dpaste.com", kDpasteUrl, "application/x-www-form-urlencoded",
         "syntax=text&expiry_days=1&content=" + encoded},
        {"mclo.gs", kMclogsUrl, "application/x-www-form-urlencoded", "content=" + encoded},
        {"paste.c-net.org", kCnetUrl, "text/plain; charset=utf-8", kText},
    };
    for (const Site& site : sites) {
        int status = 0;
        std::string answer;
        std::string why;
        std::string link;
        bool sent = false;
        if (HttpPost(site.url, site.type, site.body, status, answer, why)) {
            if (std::strcmp(site.name, "mclo.gs") == 0) {
                sent = mclogs_link(status, answer, link, why);
            } else {
                sent = paste_link(status, answer, link, why, site.name);
            }
        }
        if (sent) {
            logf("Paste test: %s took the test text: %s\n", site.name, link.c_str());
        } else {
            logf("Paste test: %s failed: %s\n", site.name, why.c_str());
            all_took_it = false;
        }
    }
    return all_took_it;
}
#endif

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "emulators.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <set>

#include "log.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/usbgame.hpp"
#include "riftwii/wiiflowplugin.hpp"
#include "riftwii/imagevolume.hpp"
#include "plugins.hpp"
#include "sdfile.hpp"
#include "textfile.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {
namespace {

// WiiFlow plugin packs hold dozens of files; only installed emulators count.
constexpr std::size_t kMaxEmulators = 48;
constexpr std::size_t kMaxGames = 2048;
constexpr std::size_t kMaxEntries = 16384;
constexpr std::size_t kMaxFolders = 512;
constexpr unsigned kMaxDepth = 4;

std::string values_path(const EmulatorAddon& addon, const std::string& game) {
    const std::string& identity = addon.plugin_identity.empty() ? addon.folder : addon.plugin_identity;
    return "sd:/riftwii/emulators/" + digest_key(identity + "\n" + game) + ".txt";
}

bool read_manifest(const std::string& path, std::string& text) {
    return riftwii::is_usb_path(path) ? read_usb_text(path, text, kEmulatorFileMax)
                                      : ReadTextFile(path, text, kEmulatorFileMax);
}

// stdio on SD, RiftWii's FAT/NTFS reader on USB. Symlinks are never
// followed on host test cards; a folder cannot escape its declared root.
// `unread` is set for a folder that is there and can't be read.
bool list_folder(const std::string& path, std::vector<VolumeEntry>& entries, bool& unread) {
    entries.clear();
    if (riftwii::is_usb_path(path)) {
        std::string error;
        if (list_usb_folder(path, entries, &error)) return true;
        if (!volume_folder_missing(error)) unread = true;
        return false;
    }
    // The card's folder read once. A stat for each name, as below, walks the
    // whole folder again every time, which a folder of a thousand games
    // turned into many seconds. libfat lists a card this reader can't (FAT16).
    std::vector<Fat32Entry> found_on_card;
    bool missing = false;
    std::string why;
    if (list_sd_directory(path, found_on_card, missing, why)) {
        for (const Fat32Entry& entry : found_on_card) {
            VolumeEntry found = volume_entry_from_fat(entry);
            if (found.name.empty() || found.name[0] == '.' || found.name.size() > 255) continue;
            if (!emulator_path_valid(path + "/" + found.name)) continue;
            if (!try_push_back(entries, std::move(found))) break;
        }
        std::sort(entries.begin(), entries.end(), [](const VolumeEntry& a, const VolumeEntry& b) { return a.name < b.name; });
        return true;
    }
    if (missing) return false;
    errno = 0;
    DIR* dir = opendir(path.c_str());
    if (!dir) {
        if (errno != ENOENT && errno != ENOTDIR) unread = true;
        return false;
    }
    std::size_t examined = 0;
    while (dirent* entry = readdir(dir)) {
        if (++examined > kMaxEntries) {
            logf("Emulators: %s has more than 16384 directory entries; the rest were left out.\n", path.c_str());
            break;
        }
        const std::string name = entry->d_name;
        if (name.empty() || name[0] == '.' || name.size() > 255) continue;
        const std::string child = path + "/" + name;
        if (!emulator_path_valid(child)) continue;
        struct stat info {};
        if (lstat(child.c_str(), &info) != 0 || S_ISLNK(info.st_mode)) continue;
        if (!S_ISDIR(info.st_mode) && !S_ISREG(info.st_mode)) continue;
        const VolumeEntry found{name, S_ISDIR(info.st_mode), static_cast<std::uint64_t>(info.st_size)};
        if (!try_push_back(entries, found)) break;
    }
    closedir(dir);
    std::sort(entries.begin(), entries.end(), [](const VolumeEntry& a, const VolumeEntry& b) { return a.name < b.name; });
    return true;
}

void discover(EmulatorCatalog& out, const std::string& root, bool (*stop)()) {
    if (stop && stop()) return;
    std::vector<VolumeEntry> entries;
    if (!list_folder(root, entries, out.unread)) return;
    std::size_t count = 0;
    for (const auto& entry : entries) {
        if (stop && stop()) return;
        if (++count > 1024 || out.addons.size() >= kMaxEmulators) {
            logf("Emulators: the scan reached its limit of 1024 app folders or 48 emulators.\n");
            break;
        }
        if (!entry.is_directory || entry.name.empty() || entry.name[0] == '.' || entry.name.size() > 255) continue;
        const std::string folder = root + "/" + entry.name;
        if (!emulator_path_valid(folder)) continue;
        std::string text;
        if (!read_manifest(folder + "/riftwii-emulator.ini", text)) continue;
        EmulatorAddon addon;
        std::string error;
        std::vector<std::string> warnings;
        if (!parse_emulator_file(text, folder, addon.file, error, warnings)) {
            logf("Emulators: %s was refused. %s\n", folder.c_str(), error.c_str());
            continue;
        }
        for (const auto& warning : warnings) logf("Emulators: %s: %s\n", folder.c_str(), warning.c_str());
        addon.folder = folder;
        addon.description = std::move(text);
        addon.description_folder = folder;
        out.addons.push_back(std::move(addon));
    }
}

bool file_present(const std::string& path) {
    if (riftwii::is_usb_path(path)) {
        std::uint64_t bytes = 0;
        return read_usb_range(path, 0, nullptr, 0, bytes) && bytes > 0;
    }
    struct stat info {};
    return stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0;
}

// The DOL an emulator started from a WiiFlow plugin may be told to go back
// to ({loader}): this RiftWii's own boot.dol.
std::string riftwii_dol() {
    const char* self = ReadArgv0();
    if (self && emulator_path_valid(self)) return self;
    return "sd:/apps/riftwii/boot.dol";
}

void add_wiiflow_plugin(EmulatorCatalog& out, const std::string& ini, const std::string& folder,
                        const std::string& loader) {
    std::string text;
    if (!read_manifest(ini, text)) return;
    WiiflowPlugin plugin;
    std::string why;
    const auto result = parse_wiiflow_plugin(text, folder, loader, plugin, why);
    if (result == WiiflowPluginResult::NotAnEmulator) return;
    if (result == WiiflowPluginResult::Refused) {
        logf("Emulators: the WiiFlow plugin %s was left out: %s.\n", ini.c_str(), why.c_str());
        return;
    }
    for (const auto& candidate : plugin.dol_candidates) {
        if (!file_present(candidate)) continue;
        plugin.file.dol = candidate;
        break;
    }
    // A relative dolFile may also be on another USB partition: those roots
    // come last, after every place WiiFlow itself looks. The legacy USB
    // candidate, the last one, gives the path below the root.
    const std::string& last = plugin.dol_candidates.back();
    if (plugin.file.dol.empty() && plugin.dol_candidates.size() > 1 && last.rfind("usb:/", 0) == 0) {
        const std::string relative = last.substr(5);
        for (const auto& root : usb_volume_roots()) {
            const std::string candidate = root + relative;
            if (!emulator_path_valid(candidate) || !file_present(candidate)) continue;
            plugin.file.dol = candidate;
            break;
        }
    }
    // Plugin packs list emulators the player may not have: those stay quiet.
    if (plugin.file.dol.empty()) return;
    const std::string identity = wiiflow_plugin_identity(plugin.file);
    const std::string folded_dol = path_fold_case(plugin.file.dol);
    for (const auto& addon : out.addons) {
        if (path_fold_case(addon.file.dol) != folded_dol) continue;
        if (addon.plugin_identity.empty()) {
            logf("Emulators: the WiiFlow plugin %s was left out: %s has its own riftwii-emulator.ini.\n",
                 ini.c_str(), plugin.file.dol.c_str());
            return;
        }
        if (addon.plugin_identity == identity) {
            logf("Emulators: the WiiFlow plugin %s was left out because another plugin has the same program, game folders, extensions and arguments.\n",
                 ini.c_str());
            return;
        }
    }
    if (out.addons.size() >= kMaxEmulators) return;
    EmulatorAddon addon;
    addon.file = std::move(plugin.file);
    addon.plugin_identity = identity;
    // Keep the program's folder for its icon. Settings and game keys use
    // the configuration, since several plugins may share this program.
    addon.folder = addon.file.dol.substr(0, addon.file.dol.find_last_of('/'));
    addon.description = std::move(text);
    addon.description_folder = folder;
    logf("Emulators: %s from the WiiFlow plugin %s (%s).\n", addon.file.name.c_str(), ini.c_str(),
         addon.file.dol.c_str());
    out.addons.push_back(std::move(addon));
}

// WiiFlow Lite's plugin files (dev:/wiiflow/plugins/*.ini, and one folder
// below, as plugin packs lay them out): read, never written or copied.
void discover_wiiflow(EmulatorCatalog& out, const std::string& root, bool (*stop)()) {
    if (stop && stop()) return;
    const std::string loader = riftwii_dol();
    std::vector<VolumeEntry> entries;
    if (!list_folder(root, entries, out.unread)) return;
    std::size_t files = 0;
    bool limited = false;
    // Past 512 entries or 48 emulators the rest is left out, and said so.
    const auto full = [&]() {
        limited = ++files > 512 || out.addons.size() >= kMaxEmulators;
        return limited;
    };
    for (const auto& entry : entries) {
        if ((stop && stop()) || full()) break;
        const std::string path = root + "/" + entry.name;
        if (!emulator_path_valid(path)) continue;
        if (!entry.is_directory) {
            if (has_extension(entry.name, ".ini")) add_wiiflow_plugin(out, path, root, loader);
            continue;
        }
        std::vector<VolumeEntry> inner;
        if (!list_folder(path, inner, out.unread)) continue;
        for (const auto& file : inner) {
            if (stop && stop()) return;
            if (full()) break;
            if (file.is_directory || !has_extension(file.name, ".ini")) continue;
            const std::string inner_path = path + "/" + file.name;
            if (emulator_path_valid(inner_path)) add_wiiflow_plugin(out, inner_path, path, loader);
        }
        if (limited) break;
    }
    if (limited) {
        logf("Emulators: the WiiFlow plugin scan of %s stopped at its limit of 512 entries or 48 emulators; the rest were left out.\n",
             root.c_str());
    }
}

struct WalkBudget {
    std::size_t entries = 0;
    std::size_t folders = 0;
    std::set<std::string> games;
    bool limited = false;
};

void scan_games(EmulatorCatalog& out, std::size_t index, const std::string& folder,
                unsigned depth, WalkBudget& budget, bool (*stop)()) {
    if (stop && stop()) return;
    if (budget.entries >= kMaxEntries || budget.folders >= kMaxFolders || out.games.size() >= kMaxGames) {
        budget.limited = true;
        return;
    }
    ++budget.folders;
    std::vector<VolumeEntry> entries;
    if (!list_folder(folder, entries, out.unread)) return;
    for (const auto& entry : entries) {
        if (stop && stop()) return;
        if (++budget.entries > kMaxEntries || out.games.size() >= kMaxGames) {
            budget.limited = true;
            break;
        }
        if (entry.name.empty() || entry.name[0] == '.' || entry.name.size() > 255) continue;
        const std::string path = folder + "/" + entry.name;
        if (!emulator_path_valid(path)) continue;
        if (entry.is_directory) {
            if (depth < kMaxDepth) scan_games(out, index, path, depth + 1, budget, stop);
            else budget.limited = true;
            continue;
        }
        if (!emulator_game_matches(out.addons[index].file, path) || !budget.games.insert(path).second) continue;
        if (!add_emulator_game(out, index, path)) {
            budget.limited = true;
            break;
        }
    }
}

}  // namespace

bool emulator_game_present(const EmulatorGame& game) { return file_present(game.path); }

bool add_emulator_game(EmulatorCatalog& out, std::size_t emulator, const std::string& path) {
    EmulatorGame game;
    game.emulator = emulator;
    game.path = path;
    game.name = emulator_game_name(path);
    const auto& addon = out.addons[emulator];
    const std::string& identity = addon.plugin_identity.empty() ? addon.folder : addon.plugin_identity;
    game.key = "emu-" + digest_key(identity + "\n" + path);
    return try_push_back(out.games, std::move(game));
}

bool restore_emulator(EmulatorCatalog& out, bool wiiflow, const std::string& description, const std::string& folder,
                      const std::string& program) {
    EmulatorAddon addon;
    std::string error;
    if (wiiflow) {
        WiiflowPlugin plugin;
        if (parse_wiiflow_plugin(description, folder, riftwii_dol(), plugin, error) != WiiflowPluginResult::Emulator)
            return false;
        // Where it was found then: at one of the places the file names, the
        // last of them on any USB partition (add_wiiflow_plugin).
        const auto& places = plugin.dol_candidates;
        const bool named = std::find(places.begin(), places.end(), program) != places.end() ||
                           (!places.empty() && places.back().rfind("usb:/", 0) == 0 && is_usb_path(program) &&
                            image_volume_path(program) == image_volume_path(places.back()));
        if (!named) return false;
        addon.file = std::move(plugin.file);
        // The identity below is made with it.
        addon.file.dol = program;
        addon.plugin_identity = wiiflow_plugin_identity(addon.file);
        addon.folder = program.substr(0, program.find_last_of('/'));
    } else {
        std::vector<std::string> warnings;
        if (!parse_emulator_file(description, folder, addon.file, error, warnings)) return false;
        addon.folder = folder;
    }
    addon.description = description;
    addon.description_folder = folder;
    return try_push_back(out.addons, std::move(addon));
}

void ScanEmulators(EmulatorCatalog& out, bool (*stop)()) {
    out = {};
    // A folder listing kept from before may lack what libfat wrote since.
    forget_sd_layout();
    discover(out, "sd:/apps", stop);
    for (const auto& root : usb_volume_roots()) discover(out, root + "apps", stop);
    // After the apps: an emulator's own riftwii-emulator.ini wins over a
    // WiiFlow plugin file for the same DOL.
    discover_wiiflow(out, "sd:/wiiflow/plugins", stop);
    for (const auto& root : usb_volume_roots()) discover_wiiflow(out, root + "wiiflow/plugins", stop);
    WalkBudget budget;
    for (std::size_t index = 0; index < out.addons.size(); ++index) {
        if (stop && stop()) return;
        budget.games.clear();
        for (const auto& folder : out.addons[index].file.folders) {
            if (folder.rfind("usb:/", 0) != 0) {
                scan_games(out, index, folder, 0, budget, stop);
                continue;
            }
            for (const auto& root : usb_volume_roots()) {
                const std::string partition_folder = usb_path_device(root) + image_volume_path(folder);
                scan_games(out, index, partition_folder, 0, budget, stop);
            }
        }
    }
    if (budget.limited) logf("Emulators: the scan stopped at its entry, folder, depth or game limit.\n");
    logf("Emulators: found %u emulator(s) and %u game(s).\n",
         static_cast<unsigned>(out.addons.size()), static_cast<unsigned>(out.games.size()));
}

// A save interrupted before the new file takes its place leaves the old
// settings in the backup. The temporary file is never a committed save.
static bool read_values_file(const std::string& path, std::string& text) {
    struct stat info {};
    if (stat(path.c_str(), &info) == 0 || errno != ENOENT) {
        return ReadTextFile(path, text, kEmulatorFileMax);
    }
    return ReadTextFile(path + ".bak", text, kEmulatorFileMax);
}

EmulatorValues LoadEmulatorValues(const EmulatorAddon& addon, const std::string& game) {
    EmulatorValues values = emulator_defaults(addon.file);
    std::string text;
    if (read_values_file(values_path(addon, ""), text)) read_emulator_values(addon.file, text, values);
    if (!game.empty() && read_values_file(values_path(addon, game), text))
        read_emulator_values(addon.file, text, values);
    return values;
}

bool SaveEmulatorValues(const EmulatorAddon& addon, const std::string& game, const EmulatorValues& values) {
    mkdir("sd:/riftwii", 0777);
    mkdir("sd:/riftwii/emulators", 0777);
    const std::string path = values_path(addon, game);
    const auto defaults = game.empty() ? emulator_defaults(addon.file) : LoadEmulatorValues(addon);
    EmulatorValues overrides;
    for (const auto& value : values) {
        const auto found = defaults.find(value.first);
        if (found != defaults.end() && value.second != found->second) overrides.insert(value);
    }
    const std::string text = write_emulator_values(addon.file, overrides);
    // libfat's rename refuses an existing target. Keep the old settings as
    // a backup until the new file is in place, including after a power loss.
    const std::string temporary = path + ".tmp";
    const std::string backup = path + ".bak";
    if (!WriteWholeFile(temporary, text.data(), text.size())) {
        std::remove(temporary.c_str());
        logf("Emulators: the settings could not be saved to %s.\n", path.c_str());
        return false;
    }
    // A backup beside a present file is left from an older interrupted save
    // and would block the rename below; with the file missing it is the only
    // copy of the settings, and stays until the new file is in place.
    struct stat present {};
    if (stat(path.c_str(), &present) == 0) std::remove(backup.c_str());
    if (std::rename(path.c_str(), backup.c_str()) != 0 && errno != ENOENT) {
        std::remove(temporary.c_str());
        logf("Emulators: the previous settings could not be backed up at %s.\n", path.c_str());
        return false;
    }
    if (std::rename(temporary.c_str(), path.c_str()) != 0) {
        std::rename(backup.c_str(), path.c_str());
        std::remove(temporary.c_str());
        logf("Emulators: the settings could not be saved to %s.\n", path.c_str());
        return false;
    }
    std::remove(backup.c_str());
    return true;
}

bool PrepareEmulatorApp(const EmulatorAddon& addon, const EmulatorGame& game,
                        const EmulatorValues& values, HomebrewApp& app, std::string& error) {
    app = {};
    std::vector<std::string> argv;
    std::string line;
    if (!build_emulator_arguments(addon.file, game.path, values, argv, line, error)) return false;
    app.name = game.name;
    app.folder = addon.folder;
    app.program = addon.file.dol;
    app.path = addon.file.dol;
    app.arguments.assign(argv.begin() + 1, argv.end());
    app.emulator_name = addon.file.name;
    app.emulator_game = game.path;
    app.emulator_command_line = std::move(line);
    return true;
}

}  // namespace riftwii::wii

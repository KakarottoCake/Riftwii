// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/settingsfile.hpp"
#include "riftwii/appmeta.hpp"
#include "riftwii/profiles.hpp"
#include "riftwii/riitag.hpp"

#include <algorithm>
#include <initializer_list>

#include "riftwii/gamelang.hpp"
#include "riftwii/musiclist.hpp"
#include "riftwii/textlines.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/usbgame.hpp"

namespace riftwii {
namespace {

std::string trim(const std::string& s) {
    std::size_t a = 0;
    std::size_t b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

// Whether a line of settings.txt gives `value` back as it was written. A
// line break in it would end the line early, the rest being read as a
// settings line of its own, and spaces, tabs or a '\r' at its ends are
// trimmed off. The values this matters for are names from the drive (a
// game folder, the menu's music, a theme's folder): NTFS allows a line
// break in a name (Linux writes one), and a FAT long name can hold one
// too, though the usual systems refuse to write it.
bool line_keeps(const std::string& value) {
    return value.find('\n') == std::string::npos && trim(value) == value;
}

// Keep the file's spelling separate from the member name. An unknown value for
// a known setting leaves it alone; only unknown keys belong in `other`.
struct WordSetting {
    const char* key;
    std::string LoaderSettings::*member;
    std::initializer_list<const char*> choices;
};

constexpr WordSetting kWordSettings[] = {
    {"language", &LoaderSettings::language, {"auto", "en", "es", "ja", "pt", "it", "fr", "ko", "ru"}},
    {"borders", &LoaderSettings::borders, {"keep", "remove", "remove_all"}},
    {"aspect", &LoaderSettings::aspect, {"game", "4:3", "16:9"}},
    {"home_tiles", &LoaderSettings::home_tiles, {"covers", "names", "shelf", "carousel", "covers3d", "channels"}},
    {"channel_corners", &LoaderSettings::channel_corners, {"theme", "square", "slight", "round", "rounder"}},
    {"channel_background", &LoaderSettings::channel_background, {"none", "card"}},
    {"grid_spacing", &LoaderSettings::grid_spacing, {"normal", "roomy"}},
    {"page_peek", &LoaderSettings::page_peek, {"on", "off"}},
    {"menu_widescreen", &LoaderSettings::menu_widescreen, {"auto", "on", "off"}},
    {"return_to", &LoaderSettings::return_to, {"riftwii", "menu"}},
    {"menu_music", &LoaderSettings::menu_music, {"on", "off"}},
    // Saved under a new name since the music stops on the launch
    // screen by default: every settings file had launch_music = on
    // written in it, the old default, which isn't a choice the
    // player made. That old key is now ignored.
    {"launch_music_keep", &LoaderSettings::launch_music, {"on", "off"}},
    {"launch_log", &LoaderSettings::launch_log, {"on", "off"}},
    {"page_banner_sound", &LoaderSettings::page_banner_sound, {"on", "off"}},
    {"disc_art", &LoaderSettings::disc_art, {"on", "off"}},
    {"play_history", &LoaderSettings::play_history, {"on", "off"}},
    {"home_start", &LoaderSettings::home_start, {"last", "first"}},
    {"home_source", &LoaderSettings::home_source, {"all", "sd", "usb", "gamecube", "wii"}},
    {"home_sort", &LoaderSettings::home_sort, {"az", "recent", "most", "custom"}},
    {"home_disc", &LoaderSettings::home_disc, {"on", "off"}},
    {"clock", &LoaderSettings::clock, {"auto", "12", "24"}},
    {"menu_font", &LoaderSettings::menu_font, {"riftwii", "wii"}},
    {"screenshots", &LoaderSettings::screenshots, {"on", "off"}},
    {"menu_sounds", &LoaderSettings::menu_sounds, {"normal", "quiet", "off"}},
    {"gc_rumble", &LoaderSettings::gc_rumble, {"on", "off"}},
    {"wiimote_rumble", &LoaderSettings::wiimote_rumble, {"on", "off"}},
    {"usb_input", &LoaderSettings::usb_input, {"on", "off"}},
    {"gc_adapter", &LoaderSettings::gc_adapter, {"auto", "off", "on", "demo"}},
    {"sd_games", &LoaderSettings::sd_games, {"on", "off"}},
    {"usb_games", &LoaderSettings::usb_games, {"on", "off"}},
    {"start_scan", &LoaderSettings::start_scan, {"on", "off"}},
    {"saves_every_game", &LoaderSettings::saves_every_game, {"nand", "emunand"}},
    {"emunand_folder", &LoaderSettings::emunand_folder, {"gx", "sd", "usb"}},
    {"emunand_keeps", &LoaderSettings::emunand_keeps, {"saves", "all"}},
    {"gc_card", &LoaderSettings::gc_card, {"own", "shared", "real", "real_b"}},
    {"gc_backups", &LoaderSettings::gc_backups, {"on", "off"}},
    {"leave_buttons", &LoaderSettings::leave_buttons, {"on", "off"}},
    {"nintendont_saves", &LoaderSettings::nintendont_saves, {"ask", "asked"}},
    {"usb_gecko_log", &LoaderSettings::usb_gecko_log, {"on", "off"}},
    {"wiird_debugger", &LoaderSettings::wiird_debugger, {"off", "on", "pause"}},
    {"parental_mode", &LoaderSettings::parental_mode, {"lock", "hide"}},
    {"parental_unrated", &LoaderSettings::parental_unrated, {"allow", "restrict"}},
    {"parental_exits", &LoaderSettings::parental_exits, {"show", "pin", "hide"}},
    {"parental_settings", &LoaderSettings::parental_settings, {"open", "pin"}},
};

struct SwitchSetting {
    const char* key;
    bool LoaderSettings::*member;
};

constexpr SwitchSetting kSwitchSettings[] = {
    {"disc_light", &LoaderSettings::disc_light},
    {"start_last_game", &LoaderSettings::start_last_game},
    {"nand_non_games", &LoaderSettings::nand_non_games},
    {"wii_menu_sounds", &LoaderSettings::wii_menu_sounds},
    {"wii_menu_music", &LoaderSettings::wii_menu_music},
    {"emulator_covers", &LoaderSettings::emulator_covers},
    {"steamgrid_covers", &LoaderSettings::steamgrid_covers},
    // Phone tethering's probe (docs/PHONE_TETHER.md), turned on by hand and
    // written only while on.
    {"phone_probe", &LoaderSettings::phone_probe},
};

bool read_choice(LoaderSettings& settings, const std::string& key, const std::string& value) {
    for (const WordSetting& setting : kWordSettings) {
        if (key != setting.key) continue;
        for (const char* choice : setting.choices)
            if (value == choice) settings.*setting.member = value;
        return true;
    }
    for (const SwitchSetting& setting : kSwitchSettings) {
        if (key != setting.key) continue;
        if (value == "on" || value == "off") settings.*setting.member = value == "on";
        return true;
    }
    return false;
}

}  // namespace

void LoaderSettings::parse_saved(const std::string& text) {
    menu_widescreen = "off";
    parse(text);
}

void LoaderSettings::parse(const std::string& text) {
    LineReader in(text);
    std::string line;
    while (in.next(line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(line.substr(0, eq));
        const std::string value = trim(line.substr(eq + 1));
        VideoWidth w;
        Deflicker d;
        if (key == "pack_folder") {
            set_pack_folder(*this, value);
        } else if (key == "video_width") {
            if (parse_video_width(value, w)) video_width = value;
        } else if (key == "deflicker") {
            if (parse_deflicker(value, d)) deflicker = value;
        } else if (key == "video_mode") {
            VideoMode m;
            if (parse_video_mode(value, m)) video_mode = value;
        } else if (key == "game_language") {
            int code;
            if (parse_game_language(value, code)) game_language = value;
        } else if (key == "wfc_server") {
            WfcServer server;
            if (parse_wfc_server(value, server)) wfc_server = value;
        } else if (key == "riitag_key") {
            if (value.empty() || valid_riitag_key(value)) riitag_key = value;
        } else if (key == "riitag_id") {
            if (value.empty() || valid_riitag_id(value)) riitag_id = value;
        } else if (key == "wfc_domain") {
            if (value.empty() || valid_wfc_domain(value)) wfc_domain = value;
        } else if (key == "game_cios") {
            int slot;
            if (parse_cios_choice(value, slot)) game_cios = value;
        } else if (key == "screen_size") {
            std::uint64_t size;
            if (value.size() <= 3 && decimal_value(value, 100, size) && size >= 80)
                screen_size = static_cast<int>(size);
        } else if (key == "music_file") {
            if (music_choice_valid(value)) music_file = value;
        } else if (key == "theme") {
            // A folder in sd:/riftwii/themes: one name, no path.
            if (!value.empty() && value.size() <= 64 && value.find_first_of("/\\:") == std::string::npos &&
                value != "." && value != "..")
                theme = value;
        } else if (key == "online") {
            online = value != "off";
        } else if (key == "favorites") {
            favorites.clear();
            std::size_t at = 0;
            while (at <= value.size()) {
                const std::size_t comma = std::min(value.find(',', at), value.size());
                const std::string id = trim(value.substr(at, comma - at));
                if (valid_tile_key(id) || valid_app_tile_key(id)) favorites.insert(id);
                at = comma + 1;
            }
        } else if (key == "game_folders") {
            game_folders.clear();
            std::size_t at = 0;
            while (at <= value.size() && game_folders.size() < kMaxGameFolders) {
                const std::size_t semi = std::min(value.find(';', at), value.size());
                std::string folder = trim(value.substr(at, semi - at));
                std::replace(folder.begin(), folder.end(), '\\', '/');
                // A path, not a way out of the drive; short enough to log.
                if (!folder.empty() && folder.size() <= 200 && folder.find("..") == std::string::npos) {
                    game_folders.push_back(folder);
                }
                at = semi + 1;
            }
        } else if (key == "parental_pin") {
            // A line that is not a record RiftWii wrote is no PIN, so no
            // controls: the same as deleting it, never a lock nobody can open.
            if (parental_record_valid(value)) parental_pin = value;
        } else if (key == "parental_age") {
            std::uint64_t age;
            if (value.size() <= 2 && decimal_value(value, 99, age) && parental_age_valid(static_cast<int>(age)))
                parental_age = static_cast<int>(age);
        } else if (!read_choice(*this, key, value)) {
            other[key] = value;
        }
    }
    // Games from can't name a drive that isn't looked at (a file edited by
    // hand, in either key order): Home would list nothing from anywhere.
    // Settings resets it the same way when a drive row is turned off.
    if (usb_games == "off" && home_source == "usb") home_source = "all";
}

std::string LoaderSettings::serialize() const {
    std::string s = "# RiftWii settings\n";
    s += "language = " + language + "\n";
    s += "video_width = " + video_width + "\n";
    s += "deflicker = " + deflicker + "\n";
    s += "borders = " + borders + "\n";
    s += "video_mode = " + video_mode + "\n";
    s += "aspect = " + aspect + "\n";
    s += "game_language = " + game_language + "\n";
    s += "game_cios = " + game_cios + "\n";
    s += "wfc_server = " + wfc_server + "\n";
    s += "wfc_domain = " + wfc_domain + "\n";
    s += "home_tiles = " + home_tiles + "\n";
    s += "channel_corners = " + channel_corners + "\n";
    s += "channel_background = " + channel_background + "\n";
    s += "grid_spacing = " + grid_spacing + "\n";
    s += "page_peek = " + page_peek + "\n";
    s += "menu_widescreen = " + menu_widescreen + "\n";
    s += "screen_size = " + std::to_string(screen_size) + "\n";
    s += std::string("wii_menu_sounds = ") + (wii_menu_sounds ? "on\n" : "off\n");
    s += std::string("wii_menu_music = ") + (wii_menu_music ? "on\n" : "off\n");
    s += "menu_sounds = " + menu_sounds + "\n";
    s += "menu_music = " + menu_music + "\n";
    s += std::string("disc_light = ") + (disc_light ? "on" : "off") + "\n";
    s += "launch_music_keep = " + launch_music + "\n";
    s += "launch_log = " + launch_log + "\n";
    s += "page_banner_sound = " + page_banner_sound + "\n";
    s += "disc_art = " + disc_art + "\n";
    // The song, playlist or folder as the drive names it, and below the
    // theme's folder: a name the line would not keep (line_keeps) is not
    // written, or the rest of a name with a line break in it would come
    // back as a setting. RiftWii's own music and theme are saved instead.
    s += "music_file = " + (line_keeps(music_file) ? music_file : std::string()) + "\n";
    s += "play_history = " + play_history + "\n";
    s += "home_source = " + home_source + "\n";
    s += "home_sort = " + home_sort + "\n";
    s += "home_start = " + home_start + "\n";
    s += std::string("start_last_game = ") + (start_last_game ? "on" : "off") + "\n";
    s += "home_disc = " + home_disc + "\n";
    s += std::string("nand_non_games = ") + (nand_non_games ? "on" : "off") + "\n";
    s += "theme = " + (line_keeps(theme) ? theme : std::string("default")) + "\n";
    s += "clock = " + clock + "\n";
    s += "menu_font = " + menu_font + "\n";
    s += "return_to = " + return_to + "\n";
    s += "screenshots = " + screenshots + "\n";
    s += std::string("online = ") + (online ? "on" : "off") + "\n";
    s += std::string("emulator_covers = ") + (emulator_covers ? "on" : "off") + "\n";
    s += std::string("steamgrid_covers = ") + (steamgrid_covers ? "on" : "off") + "\n";
    if (!riitag_key.empty()) s += "riitag_key = " + riitag_key + "\n";
    if (!riitag_id.empty()) s += "riitag_id = " + riitag_id + "\n";
    s += "gc_rumble = " + gc_rumble + "\n";
    s += "wiimote_rumble = " + wiimote_rumble + "\n";
    s += "usb_input = " + usb_input + "\n";
    s += "gc_adapter = " + gc_adapter + "\n";
    s += "sd_games = " + sd_games + "\n";
    s += "usb_games = " + usb_games + "\n";
    if (phone_probe) s += "phone_probe = on\n";
    s += "start_scan = " + start_scan + "\n";
    s += "saves_every_game = " + saves_every_game + "\n";
    s += "emunand_folder = " + emunand_folder + "\n";
    s += "emunand_keeps = " + emunand_keeps + "\n";
    s += "gc_card = " + gc_card + "\n";
    s += "gc_backups = " + gc_backups + "\n";
    s += "leave_buttons = " + leave_buttons + "\n";
    s += "nintendont_saves = " + nintendont_saves + "\n";
    s += "usb_gecko_log = " + usb_gecko_log + "\n";
    s += "wiird_debugger = " + wiird_debugger + "\n";
    if (!parental_pin.empty()) s += "parental_pin = " + parental_pin + "\n";
    s += "parental_mode = " + parental_mode + "\n";
    s += "parental_age = " + std::to_string(parental_age) + "\n";
    s += "parental_unrated = " + parental_unrated + "\n";
    s += "parental_exits = " + parental_exits + "\n";
    s += "parental_settings = " + parental_settings + "\n";
    if (!favorites.empty()) {
        std::string list;
        for (const std::string& id : favorites) {
            if (valid_tile_key(id) || valid_app_tile_key(id)) list += (list.empty() ? "" : ",") + id;
        }
        s += "favorites = " + list + "\n";
    }
    if (!game_folders.empty()) {
        // A folder holding ';' is left out: the file joins folders with
        // ';', so it could not come back whole. So is one the line would
        // not keep (line_keeps): the rest of a name with a line break in
        // it would be read as a settings line of its own.
        std::string list;
        for (const std::string& f : game_folders) {
            if (f.find(';') == std::string::npos && line_keeps(f)) list += (list.empty() ? "" : "; ") + f;
        }
        if (!list.empty()) s += "game_folders = " + list + "\n";
    }
    LoaderSettings checked_pack;
    set_pack_folder(checked_pack, pack_folder);
    s += "pack_folder = " + checked_pack.pack_folder + "\n";
    for (const auto& kv : other) s += kv.first + " = " + kv.second + "\n";
    return s;
}

bool set_pack_folder(LoaderSettings& settings, const std::string& picked) {
    if (picked.empty()) {
        settings.pack_folder.clear();
        return true;
    }
    if (picked.size() > 200 || !line_keeps(picked)) return false;
    for (unsigned char c : picked) {
        if (c < 32 || c == 127) return false;
    }
    std::string path = picked;
    std::replace(path.begin(), path.end(), '\\', '/');
    const std::size_t colon = path.find(":/");
    if (colon == std::string::npos || path.find(':', colon + 1) != std::string::npos) return false;
    const std::string drive = path_fold_case(path.substr(0, colon));
    if (drive != "sd" && !is_usb_path(drive + ":/")) return false;
    if (path.find("..") != std::string::npos || path.find(';') != std::string::npos) return false;
    const GameFolderPlace place = game_folder_place(path);
    if (place.path == "/" || place.path.find("//") != std::string::npos ||
        place.path.find("/./") != std::string::npos || place.path == "/." ||
        (place.path.size() >= 2 && place.path.compare(place.path.size() - 2, 2, "/.") == 0)) return false;
    if (!line_keeps(place.path)) return false;
    settings.pack_folder = drive + ":" + place.path;
    return true;
}

std::vector<std::string> pack_folders(const LoaderSettings& settings, const std::vector<std::string>& usb_roots) {
    std::vector<std::string> folders;
    const auto add = [&](const std::string& folder) {
        const std::string folded = path_fold_case(folder);
        for (const std::string& listed : folders) {
            if (path_fold_case(listed) == folded) return;
        }
        folders.push_back(folder);
    };
    add("sd:/riivolution");
    add("sd:/apps/riivolution");
    // Games on a USB drive set to Don't look: nothing on a drive is used,
    // even one still mounted from before the change (packs, network packs'
    // server files, a chosen folder on it).
    const bool usb_off = settings.usb_games == "off";
    if (!usb_off) {
        for (const std::string& root : usb_roots) {
            const std::string device = usb_path_device(root);
            if (!is_usb_path(device + "/")) continue;
            add(device + "/riivolution");
            add(device + "/apps/riivolution");
        }
    }
    // The chosen folder comes after the usual ones: a pack named by its file
    // name alone (a launch file, another loader's xml=) still finds the one
    // in sd:/riivolution, and a big folder that fills the list of packs
    // leaves out its own last packs rather than the usual folders'.
    LoaderSettings checked;
    const bool chosen = set_pack_folder(checked, settings.pack_folder) && !checked.pack_folder.empty();
    if (chosen && !(usb_off && is_usb_path(checked.pack_folder))) add(checked.pack_folder);
    return folders;
}

GameFolderPlace game_folder_place(const std::string& entry) {
    GameFolderPlace place;
    std::string path = entry;
    std::replace(path.begin(), path.end(), '\\', '/');
    const std::size_t colon = path.find(':');
    if (colon != std::string::npos) {
        place.drive = path_fold_case(path.substr(0, colon));
        path.erase(0, colon + 1);
    }
    while (!path.empty() && path.back() == '/') path.pop_back();
    if (path.empty() || path[0] != '/') path.insert(path.begin(), '/');
    place.path = path;
    return place;
}

GameFolderAdd add_game_folder(LoaderSettings& settings, const std::string& picked) {
    const GameFolderPlace place = game_folder_place(picked);
    // The pick always names its drive; a drive's top would make every
    // folder on it a game folder, and the file can't hold ';' or "..".
    // sd, usb, or a USB partition a scan can reach: usb2, usb3...
    const bool named_drive = place.drive == "sd" || is_usb_path(place.drive + ":/");
    // The whole entry ("sd:/...") must fit the 200 that parse() keeps, or
    // it would be saved and then dropped at the next start.
    const std::size_t entry_size = place.drive.size() + 1 + place.path.size();
    if (!named_drive || place.path == "/" || entry_size > 200 || place.path.find(';') != std::string::npos ||
        place.path.find("..") != std::string::npos) {
        return GameFolderAdd::NotAFolder;
    }
    // A name the file would not give back as it is: a line break ends the
    // game_folders line early, the rest of the name becoming a settings
    // line of its own, and a space at the very end is trimmed off when the
    // file is read, which names another folder.
    if (!line_keeps(place.path)) return GameFolderAdd::NotAFolder;
    // FAT and NTFS names ignore case, so "/WBFS" is the wbfs folder.
    const std::string wanted = path_fold_case(place.path);
    if (wanted == "/wbfs" || wanted == "/games") return GameFolderAdd::AlwaysSearched;
    // A folder inside or around a listed one is fine: a scan reads only one
    // level of folders, and a game found twice is dropped by its path.
    for (const std::string& entry : settings.game_folders) {
        const GameFolderPlace listed = game_folder_place(entry);
        const bool same_drive = listed.drive.empty() || listed.drive == place.drive;
        if (same_drive && path_fold_case(listed.path) == wanted) return GameFolderAdd::AlreadyListed;
    }
    if (settings.game_folders.size() >= kMaxGameFolders) return GameFolderAdd::Full;
    settings.game_folders.push_back(place.drive + ":" + place.path);
    return GameFolderAdd::Added;
}

// One drive's game_folders, as "/path". `skip_disc_folders` leaves out wbfs
// and games, which the disc-image scan reads anyway; the WAD scan does not.
static std::vector<std::string> folders_on(const LoaderSettings& settings, const std::string& device,
                                           bool skip_disc_folders) {
    std::vector<std::string> out;
    for (const std::string& entry : settings.game_folders) {
        const GameFolderPlace place = game_folder_place(entry);
        if (entry.find(':') != std::string::npos && place.drive != device) continue;
        if (place.path == "/") continue;
        const std::string& folder = place.path;
        const std::string lower = path_fold_case(folder);
        if (skip_disc_folders && (lower == "/wbfs" || lower == "/games")) continue;
        // FAT and NTFS ignore case: "/wii games" is "/Wii Games".
        bool seen = false;
        for (const std::string& o : out) seen = seen || path_fold_case(o) == lower;
        if (!seen) out.push_back(folder);
    }
    return out;
}

std::vector<std::string> game_folders_on(const LoaderSettings& settings, const std::string& device) {
    return folders_on(settings, device, true);
}

std::vector<std::string> wad_folders_on(const LoaderSettings& settings, const std::string& device) {
    const std::string wiiware = "/wiiware";
    std::vector<std::string> out{wiiware};
    for (const std::string& folder : folders_on(settings, device, false)) {
        if (path_fold_case(folder) != wiiware) out.push_back(folder);
    }
    return out;
}

namespace {

// The drive of a game's path ("usb2" of "usb2:/x.iso"), in lower case.
std::string path_drive(const std::string& path) {
    const std::size_t colon = path.find(':');
    return colon == std::string::npos ? std::string() : path_fold_case(path.substr(0, colon));
}

}  // namespace

bool game_folder_finds(const std::string& entry, const std::string& path) {
    const GameFolderPlace place = game_folder_place(entry);
    if (place.path == "/") return false;
    const std::string drive = path_drive(path);
    if (drive.empty() || (!place.drive.empty() && place.drive != drive)) return false;
    return scan_reaches_path(drive + ":" + place.path, path, true);
}

bool game_still_found(const std::vector<std::string>& listed, const std::string& path, bool gamecube) {
    const std::string drive = path_drive(path);
    if (drive.empty()) return false;
    if (scan_reaches_path(drive + ":/wbfs", path, true)) return true;
    if (scan_reaches_path(drive + ":/games", path, gamecube)) return true;
    // The GameCube scan also looks in any top folder whose subfolders hold
    // game.iso images (gclaunch.cpp's gc_top_folders_with_games): a game at
    // <top>/<game>/<file> may still be found that way.
    if (gamecube) {
        const std::size_t top = drive.size() + 2;  // after "sd:/"
        const std::string rest = path.size() > top ? path.substr(top) : std::string();
        if (std::count(rest.begin(), rest.end(), '/') == 2) return true;
    }
    for (const std::string& entry : listed)
        if (game_folder_finds(entry, path)) return true;
    return false;
}

VideoSettings effective_video(const GameSettings& game, const LoaderSettings& global) {
    VideoSettings v;
    const std::string& width = game.video_width == "global" ? global.video_width : game.video_width;
    const std::string& filter = game.deflicker == "global" ? global.deflicker : game.deflicker;
    const std::string& borders = game.borders == "global" ? global.borders : game.borders;
    if (!parse_video_width(width, v.width)) v.width = VideoWidth::Game;
    if (!parse_deflicker(filter, v.deflicker)) v.deflicker = Deflicker::Game;
    v.remove_borders = borders == "remove" || borders == "remove_all";
    v.remove_top_bottom = borders == "remove_all";
    const std::string& mode = game.video_mode == "global" ? global.video_mode : game.video_mode;
    if (!parse_video_mode(mode, v.mode)) v.mode = VideoMode::Game;
    return v;
}

int effective_game_language(const GameSettings& game, const LoaderSettings& global) {
    int code = -1;
    if (game.language == "global" || !parse_game_language(game.language, code)) {
        if (!parse_game_language(global.game_language, code)) code = -1;
    }
    return code;
}

int effective_game_cios(const GameSettings& game, const LoaderSettings& global) {
    int slot = 0;
    if (game.cios == "global" || !parse_cios_choice(game.cios, slot)) {
        if (!parse_cios_choice(global.game_cios, slot)) slot = 0;
    }
    return slot;
}

bool automatic_cios_overrides(const GameSettings& game, const LoaderSettings& global) {
    int settings_slot = 0;
    return game.cios == "auto" && parse_cios_choice(global.game_cios, settings_slot) && settings_slot != 0;
}

std::string cios_choice_note(const std::string& game_id, const GameSettings& game, const LoaderSettings& global,
                             int menu_slot) {
    int own_slot = 0;
    const bool has_own_choice = game.cios != "global" && parse_cios_choice(game.cios, own_slot);
    const int slot = effective_game_cios(game, global);
    if (has_own_choice && slot != 0) {
        return "IOS" + std::to_string(slot) + " is " + game_id + "'s own choice (cIOS in the game's Options)";
    }
    if (slot != 0) return "IOS" + std::to_string(slot) + " is the choice in Settings (Game cIOS)";

    std::string note;
    if (automatic_cios_overrides(game, global)) {
        note = game_id + "'s own cIOS option is Automatic, so the IOS" + global.game_cios +
               " chosen in Settings (Game cIOS) is not used for it";
    }
    if (menu_slot != 0) {
        if (!note.empty()) note += "; ";
        note += "IOS" + std::to_string(menu_slot) + " is the cIOS the menu runs under";
    }
    return note;
}

WfcServer effective_wfc_server(const GameSettings& game, const LoaderSettings& global) {
    WfcServer server = WfcServer::Off;
    if (game.server == "global" || !parse_wfc_server(game.server, server)) {
        if (!parse_wfc_server(global.wfc_server, server)) server = WfcServer::Off;
    }
    if (server == WfcServer::Custom && !valid_wfc_domain(global.wfc_domain)) server = WfcServer::Off;
    return server;
}

float channel_corner_scale(const std::string& choice, float theme_corners) {
    // Round is RiftWii's own theme's (the Wii Menu's small corners), and
    // Rounder the most a theme may ask for.
    if (choice == "square") return 0.0f;
    if (choice == "slight") return 0.5f;
    if (choice == "round") return 1.0f;
    if (choice == "rounder") return 2.0f;
    return theme_corners;
}

bool parse_cios_choice(const std::string& s, int& slot) {
    if (s == "auto") {
        slot = 0;
        return true;
    }
    if (s.size() != 3) return false;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
    }
    const int n = (s[0] - '0') * 100 + (s[1] - '0') * 10 + (s[2] - '0');
    if (n < kFirstGameCios || n > kLastGameCios) return false;
    slot = n;
    return true;
}

int home_start_focus(const HomeStartPart& part, bool& decided) {
    const int count = static_cast<int>(part.identities.size());
    int last_index = -1;
    if (!part.last_game_key.empty()) {
        for (int i = 0; i < static_cast<int>(part.keys.size()) && last_index < 0; ++i)
            if (part.keys[static_cast<std::size_t>(i)] == part.last_game_key) last_index = i;
    }
    const bool moved = part.player_moved || part.already_decided;
    int focus = 0;
    if (moved) {
        int at = -1;
        for (int i = 0; i < count && at < 0 && !part.focused_identity.empty(); ++i)
            if (part.identities[static_cast<std::size_t>(i)] == part.focused_identity) at = i;
        focus = at >= 0 ? at : std::min(part.index_before, std::max(0, count - 1));
    } else if (part.start_on == "last" && last_index >= 0) {
        focus = last_index;
    }
    decided = moved || part.last_part;  // always assigned: a stale value cannot leak through
    return focus;
}

LoaderSettings settings_after_reset(const LoaderSettings& before) {
    LoaderSettings after;
    after.favorites = before.favorites;
    after.game_folders = before.game_folders;
    after.pack_folder = before.pack_folder;
    after.parental_pin = before.parental_pin;
    after.parental_mode = before.parental_mode;
    after.parental_age = before.parental_age;
    after.parental_unrated = before.parental_unrated;
    after.parental_exits = before.parental_exits;
    after.parental_settings = before.parental_settings;
    // These describe the player's games, like favourites, rather than
    // the menu's appearance. Resetting settings keeps their names/hides.
    for (const auto& entry : before.other) {
        if (entry.first.compare(0, 10, "game_name_") == 0 || entry.first.compare(0, 12, "game_hidden_") == 0)
            after.other.insert(entry);
    }
    return after;
}

ParentalRules parental_rules(const LoaderSettings& settings) {
    ParentalRules rules;
    rules.active = !settings.parental_pin.empty();
    rules.hide = settings.parental_mode == "hide";
    rules.highest_age = settings.parental_age;
    rules.restrict_unrated = settings.parental_unrated == "restrict";
    // The ways out and Settings follow the PIN like the games do: without
    // one, nothing is locked whatever these lines say.
    if (rules.active) {
        if (settings.parental_exits == "pin") rules.exits = ParentalExits::Pin;
        else if (settings.parental_exits == "hide") rules.exits = ParentalExits::Hidden;
        rules.lock_settings = settings.parental_settings == "pin";
    }
    return rules;
}

}  // namespace riftwii

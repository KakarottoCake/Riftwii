// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/settingsfile.hpp"
#include "riftwii/appmeta.hpp"
#include "riftwii/profiles.hpp"
#include "riftwii/riitag.hpp"

#include <algorithm>
#include <cctype>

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
        } else if (key == "language") {
            if (value == "auto" || value == "en" || value == "es" || value == "ja" || value == "pt" || value == "it" || value == "fr" ||
                value == "ko") {
                language = value;
            }
        } else if (key == "video_width") {
            if (parse_video_width(value, w)) video_width = value;
        } else if (key == "deflicker") {
            if (parse_deflicker(value, d)) deflicker = value;
        } else if (key == "borders") {
            if (value == "keep" || value == "remove" || value == "remove_all") borders = value;
        } else if (key == "aspect") {
            if (value == "game" || value == "4:3" || value == "16:9") aspect = value;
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
        } else if (key == "home_tiles") {
            if (value == "covers" || value == "names" || value == "shelf" || value == "carousel" || value == "covers3d" ||
                value == "channels")
                home_tiles = value;
        } else if (key == "channel_corners") {
            if (value == "theme" || value == "square" || value == "slight" || value == "round" || value == "rounder")
                channel_corners = value;
        } else if (key == "channel_background") {
            if (value == "none" || value == "card") channel_background = value;
        } else if (key == "grid_spacing") {
            if (value == "normal" || value == "roomy") grid_spacing = value;
        } else if (key == "page_peek") {
            if (value == "on" || value == "off") page_peek = value;
        } else if (key == "menu_widescreen") {
            if (value == "auto" || value == "on" || value == "off") menu_widescreen = value;
        } else if (key == "screen_size") {
            // Only a number short enough to be one is added up: a long row
            // of digits would overflow the int, which is undefined.
            int n = 0;
            bool digits = !value.empty() && value.size() <= 3;
            for (char c : value) {
                if (c < '0' || c > '9') digits = false;
                else if (digits) n = n * 10 + (c - '0');
            }
            if (digits && n >= 80 && n <= 100) screen_size = n;
        } else if (key == "return_to") {
            if (value == "riftwii" || value == "menu") return_to = value;
        } else if (key == "menu_music") {
            if (value == "on" || value == "off") menu_music = value;
        } else if (key == "disc_light") {
            if (value == "on" || value == "off") disc_light = value == "on";
        } else if (key == "launch_music_keep") {
            // Saved under a new name since the music stops on the launch
            // screen by default: every settings file had launch_music = on
            // written in it, the old default, which isn't a choice the
            // player made. That old key is now ignored.
            if (value == "on" || value == "off") launch_music = value;
        } else if (key == "launch_log") {
            if (value == "on" || value == "off") launch_log = value;
        } else if (key == "page_banner_sound") {
            if (value == "on" || value == "off") page_banner_sound = value;
        } else if (key == "disc_art") {
            if (value == "on" || value == "off") disc_art = value;
        } else if (key == "music_file") {
            if (music_choice_valid(value)) music_file = value;
        } else if (key == "play_history") {
            if (value == "on" || value == "off") play_history = value;
        } else if (key == "start_last_game") {
            if (value == "on" || value == "off") start_last_game = value == "on";
        } else if (key == "home_start") {
            if (value == "last" || value == "first") home_start = value;
        } else if (key == "home_source") {
            if (value == "all" || value == "sd" || value == "usb" || value == "gamecube" || value == "wii") home_source = value;
        } else if (key == "home_sort") {
            if (value == "az" || value == "recent" || value == "most" || value == "custom") home_sort = value;
        } else if (key == "home_disc") {
            if (value == "on" || value == "off") home_disc = value;
        } else if (key == "nand_non_games") {
            if (value == "on" || value == "off") nand_non_games = value == "on";
        } else if (key == "theme") {
            // A folder in sd:/riftwii/themes: one name, no path.
            if (!value.empty() && value.size() <= 64 && value.find_first_of("/\\:") == std::string::npos &&
                value != "." && value != "..")
                theme = value;
        } else if (key == "clock") {
            if (value == "auto" || value == "12" || value == "24") clock = value;
        } else if (key == "menu_font") {
            if (value == "riftwii" || value == "wii") menu_font = value;
        } else if (key == "screenshots") {
            if (value == "on" || value == "off" || value == "demo") screenshots = value;
        } else if (key == "wii_menu_sounds") {
            if (value == "on" || value == "off") wii_menu_sounds = value == "on";
        } else if (key == "wii_menu_music") {
            if (value == "on" || value == "off") wii_menu_music = value == "on";
        } else if (key == "menu_sounds") {
            if (value == "normal" || value == "quiet" || value == "off") menu_sounds = value;
        } else if (key == "online") {
            online = value != "off";
        } else if (key == "emulator_covers") {
            if (value == "on" || value == "off") emulator_covers = value == "on";
        } else if (key == "steamgrid_covers") {
            if (value == "on" || value == "off") steamgrid_covers = value == "on";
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
        } else if (key == "update_channel") {
            // Stable and Beta are gone: every build follows the latest
            // release. The old line is dropped at the next save.
        } else if (key == "gc_rumble") {
            if (value == "on" || value == "off") gc_rumble = value;
        } else if (key == "wiimote_rumble") {
            if (value == "on" || value == "off") wiimote_rumble = value;
        } else if (key == "usb_input") {
            if (value == "on" || value == "off") usb_input = value;
        } else if (key == "gc_adapter") {
            if (value == "auto" || value == "off" || value == "on" || value == "demo") gc_adapter = value;
        } else if (key == "sd_games") {
            if (value == "on" || value == "off") sd_games = value;
        } else if (key == "phone_probe") {
            phone_probe = value == "on";
        } else if (key == "usb_games") {
            if (value == "on" || value == "off") usb_games = value;
        } else if (key == "start_scan") {
            if (value == "on" || value == "off") start_scan = value;
        } else if (key == "saves_every_game") {
            if (value == "nand" || value == "emunand") saves_every_game = value;
        } else if (key == "emunand_folder") {
            if (value == "gx" || value == "sd" || value == "usb") emunand_folder = value;
        } else if (key == "emunand_keeps") {
            if (value == "saves" || value == "all") emunand_keeps = value;
        } else if (key == "gc_card") {
            if (value == "own" || value == "shared" || value == "real" || value == "real_b") gc_card = value;
        } else if (key == "gc_backups") {
            if (value == "on" || value == "off") gc_backups = value;
        } else if (key == "leave_buttons") {
            if (value == "on" || value == "off") leave_buttons = value;
        } else if (key == "nintendont_saves") {
            if (value == "ask" || value == "asked") nintendont_saves = value;
        } else if (key == "usb_gecko_log") {
            if (value == "on" || value == "off") usb_gecko_log = value;
        } else if (key == "wiird_debugger") {
            if (value == "off" || value == "on" || value == "pause") wiird_debugger = value;
        } else if (key == "parental_pin") {
            // A line that is not a record RiftWii wrote is no PIN, so no
            // controls: the same as deleting it, never a lock nobody can open.
            if (parental_record_valid(value)) parental_pin = value;
        } else if (key == "parental_mode") {
            if (value == "lock" || value == "hide") parental_mode = value;
        } else if (key == "parental_age") {
            // As for screen_size: a long row of digits is not added up.
            int age = 0;
            bool digits = !value.empty() && value.size() <= 2;
            for (char c : value) {
                if (c < '0' || c > '9') digits = false;
                else if (digits) age = age * 10 + (c - '0');
            }
            if (digits && parental_age_valid(age)) parental_age = age;
        } else if (key == "parental_unrated") {
            if (value == "allow" || value == "restrict") parental_unrated = value;
        } else if (key == "parental_exits") {
            if (value == "show" || value == "pin" || value == "hide") parental_exits = value;
        } else if (key == "parental_settings") {
            if (value == "open" || value == "pin") parental_settings = value;
        } else {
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
        place.drive = path.substr(0, colon);
        for (char& c : place.drive) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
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
    for (std::string f : settings.game_folders) {
        const std::size_t colon = f.find(':');
        if (colon != std::string::npos) {
            std::string d = f.substr(0, colon);
            for (char& c : d) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (d != device) continue;
            f.erase(0, colon + 1);
        }
        while (!f.empty() && f.back() == '/') f.pop_back();
        if (f.empty()) continue;
        if (f[0] != '/') f.insert(f.begin(), '/');
        const std::string lower = path_fold_case(f);
        if (skip_disc_folders && (lower == "/wbfs" || lower == "/games")) continue;
        // FAT and NTFS ignore case: "/wii games" is "/Wii Games".
        bool seen = false;
        for (const std::string& o : out) seen = seen || path_fold_case(o) == lower;
        if (!seen) out.push_back(f);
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

HomeStartAction home_start_action(const std::string& start_on, bool player_moved, bool last_game_listed) {
    if (player_moved) return HomeStartAction::KeepTile;
    // Focused again after each part, as the games that join in may put it on
    // another page; the player has not moved, so nothing is taken from them.
    if (start_on == "last" && last_game_listed) return HomeStartAction::LastGame;
    // First page, or the last game is in no part (removed): the first tile.
    return HomeStartAction::FirstTile;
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
    switch (home_start_action(part.start_on, moved, last_index >= 0)) {
    case HomeStartAction::KeepTile: {
        int at = -1;
        for (int i = 0; i < count && at < 0 && !part.focused_identity.empty(); ++i)
            if (part.identities[static_cast<std::size_t>(i)] == part.focused_identity) at = i;
        focus = at >= 0 ? at : std::min(part.index_before, std::max(0, count - 1));
        break;
    }
    case HomeStartAction::LastGame: focus = last_index; break;
    case HomeStartAction::FirstTile: focus = 0; break;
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

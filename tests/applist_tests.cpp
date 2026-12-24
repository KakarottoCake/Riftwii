// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "riftwii/applist.hpp"
#include "riftwii/reservedfolders.hpp"
#include "riftwii/themelist.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

const char* const kSha = "8cf92160ae5267827e7e2f4b9a9730f001e9f6d9ce5647d202e5fa8589ca5617";

// One app as the list writes it; `replace` swaps one "key":value text for
// another, to break one rule at a time.
std::string app_json(const std::string& id = "snes9xgx", const std::string& replace_from = "",
                     const std::string& replace_to = "") {
    std::string text =
        "{\"id\":\"" + id + "\",\"name\":\"Snes9x GX\",\"author\":\"Tantric\",\"version\":\"5.0.6\","
        "\"released\":\"2026-11-18\",\"category\":\"emulators\",\"description\":\"Super Nintendo Emulator\","
        "\"license\":\"GPL-2.0\",\"page\":\"https://github.com/dborth/snes9xgx\","
        "\"icon\":\"https://riftwii.github.io/apps/icons/" + id + ".png\",\"platforms\":[\"wii\",\"vwii\"],"
        "\"controllers\":[\"wiimote\",\"classic\",\"gamecube\",\"zapper\"],"
        "\"data_folders\":[\"snes9xgx\"],"
        "\"download\":{\"url\":\"https://github.com/dborth/snes9xgx/releases/download/5.0.6/Snes9xGX-5.0.6.zip\","
        "\"format\":\"zip\",\"size\":2500000,\"sha256\":\"" + std::string(kSha) + "\",\"files\":40,"
        "\"unpacked_size\":6000000},"
        "\"install\":[{\"from\":\"apps/snes9xgx/\",\"to\":\"apps/" + id + "/\"},"
        "{\"from\":\"snes9xgx/\",\"to\":\"snes9xgx/\"}]}";
    if (!replace_from.empty()) {
        const std::size_t at = text.find(replace_from);
        if (at == std::string::npos) {
            std::cerr << "test bug: no " << replace_from << std::endl;
            g_failures++;
        } else {
            text.replace(at, replace_from.size(), replace_to);
        }
    }
    return text;
}

std::string list_json(const std::string& apps, const std::string& schema = "1") {
    return "{\"schema\":" + schema + ",\"generated\":\"2026-11-23\",\"apps\":[" + apps + "]}";
}

struct Parsed {
    std::vector<AppListing> apps;
    std::size_t count = 0, skipped = 0;
    std::string error;
    bool ok = false;
};

Parsed parse(const std::string& text, std::size_t max = 16) {
    Parsed p;
    p.apps.resize(max);
    p.ok = parse_app_list(text, p.apps.data(), max, p.count, p.skipped, p.error);
    return p;
}

// Whether one app, changed by `from` -> `to`, is left out.
bool left_out(const std::string& from, const std::string& to) {
    const Parsed p = parse(list_json(app_json("snes9xgx", from, to)));
    return p.ok && p.count == 0 && p.skipped == 1;
}

void test_reads_an_app() {
    const Parsed p = parse(list_json(app_json()));
    EXPECT_TRUE(p.ok);
    EXPECT_EQ(p.count, 1u);
    EXPECT_EQ(p.skipped, 0u);
    const AppListing& a = p.apps[0];
    EXPECT_EQ(std::string(a.id), "snes9xgx");
    EXPECT_EQ(std::string(a.name), "Snes9x GX");
    EXPECT_EQ(std::string(a.version), "5.0.6");
    EXPECT_EQ(std::string(a.released), "2026-11-18");
    EXPECT_EQ(std::string(a.category), "emulators");
    EXPECT_EQ(std::string(a.sha256), kSha);
    EXPECT_EQ(a.size, 2500000u);
    EXPECT_EQ(a.files, 40u);
    EXPECT_EQ(a.unpacked_size, 6000000u);
    EXPECT_TRUE(a.format == AppFormat::Zip);
    EXPECT_EQ(a.platforms, kAppOnWii | kAppOnVWii);
    // A controller this RiftWii does not know ("zapper") is passed over.
    EXPECT_EQ(a.controllers, kAppWiiRemote | kAppClassic | kAppGameCube);
    EXPECT_TRUE(app_needs_no_wii_remote(a.controllers));
    EXPECT_TRUE(!app_needs_no_wii_remote(kAppWiiRemote | kAppNunchuk | kAppKeyboard));
    EXPECT_TRUE(!app_needs_no_wii_remote(0));
    EXPECT_EQ(a.install_count, 2);
    EXPECT_EQ(a.data_folder_count, 1);
    EXPECT_EQ(std::string(a.data_folders[0]), "snes9xgx");
}

void test_list_level_errors() {
    Parsed p = parse(list_json(app_json(), "2"));
    EXPECT_TRUE(!p.ok);
    EXPECT_TRUE(p.error.find("newer RiftWii") != std::string::npos);
    p = parse("{\"apps\":[]}");
    EXPECT_TRUE(!p.ok);
    p = parse(list_json(app_json()).substr(0, 200));  // cut short in the middle of an app
    EXPECT_TRUE(!p.ok);
    p = parse(list_json(app_json()) + "x");
    EXPECT_TRUE(!p.ok);
    p = parse("[]");
    EXPECT_TRUE(!p.ok);
    const std::string huge(kAppListMaxBytes + 1, ' ');
    p = parse(huge);
    EXPECT_TRUE(!p.ok);
    EXPECT_TRUE(p.error.find("2 MB") != std::string::npos);
    // An empty list is a list.
    p = parse(list_json(""));
    EXPECT_TRUE(p.ok);
    EXPECT_EQ(p.count, 0u);
}

void test_unknown_fields_are_skipped() {
    const Parsed p = parse("{\"schema\":1,\"future\":{\"a\":[1,2,{\"b\":null}]},\"apps\":[" +
                           app_json("snes9xgx", "\"author\":", "\"later\":[true,false],\"author\":") + "]}");
    EXPECT_TRUE(p.ok);
    EXPECT_EQ(p.count, 1u);
}

void test_app_rules() {
    // The id is the app's folder.
    EXPECT_TRUE(left_out("\"id\":\"snes9xgx\"", "\"id\":\"../snes9xgx\""));
    EXPECT_TRUE(left_out("\"id\":\"snes9xgx\"", "\"id\":\"..\""));
    EXPECT_TRUE(left_out("\"id\":\"snes9xgx\"", "\"id\":\"a/b\""));
    EXPECT_TRUE(left_out("\"id\":\"snes9xgx\"", "\"id\":\".hidden\""));
    EXPECT_TRUE(left_out("\"id\":\"snes9xgx\"", "\"id\":\"\""));
    // Texts.
    EXPECT_TRUE(left_out("\"name\":\"Snes9x GX\"", "\"name\":\"   \""));
    EXPECT_TRUE(left_out("\"name\":\"Snes9x GX\"", "\"name\":5"));
    EXPECT_TRUE(left_out("\"version\":\"5.0.6\"", "\"version\":\"" + std::string(40, 'v') + "\""));
    EXPECT_TRUE(left_out("\"category\":\"emulators\"", "\"category\":\"Emulators\""));
    EXPECT_TRUE(left_out("\"released\":\"2026-11-18\"", "\"released\":\"18/11/2026\""));
    // Addresses.
    // Plain http is fine for a download (the SHA-256 pins it), never for a page.
    EXPECT_TRUE(!left_out("\"url\":\"https://github.com", "\"url\":\"http://github.com"));
    EXPECT_TRUE(left_out("\"url\":\"https://github.com", "\"url\":\"ftp://github.com"));
    EXPECT_TRUE(left_out("\"page\":\"https://", "\"page\":\"http://"));
    EXPECT_TRUE(left_out("\"url\":\"https://github.com", "\"url\":\"https://user@github.com"));
    EXPECT_TRUE(left_out("\"url\":\"https://github.com", "\"url\":\"https://github.com:8080"));
    EXPECT_TRUE(left_out("\"url\":\"https://github.com/dborth", "\"url\":\"https://192.168.1.2/dborth"));
    EXPECT_TRUE(left_out("releases/download/5.0.6/", "releases/download/5.0.6/../../"));
    EXPECT_TRUE(left_out("\"page\":\"https://github.com/dborth/snes9xgx\"", "\"page\":\"javascript:alert(1)\""));
    EXPECT_TRUE(left_out("\"icon\":\"https://riftwii.github.io/", "\"icon\":\"https://example.com/"));
    // The download.
    EXPECT_TRUE(left_out(kSha, "8CF92160AE5267827E7E2F4B9A9730F001E9F6D9CE5647D202E5FA8589CA5617"));
    EXPECT_TRUE(left_out("\"size\":2500000", "\"size\":0"));
    EXPECT_TRUE(left_out("\"size\":2500000", "\"size\":999999999"));
    EXPECT_TRUE(left_out("\"size\":2500000", "\"size\":-5"));
    EXPECT_TRUE(left_out("\"files\":40", "\"files\":99999"));
    EXPECT_TRUE(left_out("\"unpacked_size\":6000000", "\"unpacked_size\":999999999"));
    EXPECT_TRUE(left_out("\"format\":\"zip\"", "\"format\":\"exe\""));
    // Platforms: at least one the list knows.
    EXPECT_TRUE(left_out("\"platforms\":[\"wii\",\"vwii\"]", "\"platforms\":[]"));
    EXPECT_TRUE(left_out("\"platforms\":[\"wii\",\"vwii\"]", "\"platforms\":[\"switch\"]"));
    // Controllers: no field is "not known"; a broken list (more than five
    // names, not strings) only loses the pictures, not the app.
    EXPECT_TRUE(!left_out("\"controllers\":[\"wiimote\",", "\"controllers2\":[\"wiimote\","));
    for (const char* broken_list : {"\"controllers\":[\"a\",\"b\",\"c\",\"wiimote\",", "\"controllers\":[7,\"wiimote\","}) {
        const Parsed broken = parse(list_json(app_json("snes9xgx", "\"controllers\":[\"wiimote\",", broken_list)));
        EXPECT_TRUE(broken.ok);
        EXPECT_EQ(broken.count, 1u);
        EXPECT_EQ(broken.skipped, 0u);
        if (broken.count == 1) EXPECT_EQ(broken.apps[0].controllers, 0u);
    }
    // An app named as its own better replacement.
    EXPECT_TRUE(left_out("\"platforms\"", "\"newer\":\"snes9xgx\",\"platforms\""));
    EXPECT_TRUE(!left_out("\"platforms\"", "\"newer\":\"snes9xgx-ultimate\",\"platforms\""));
}

void test_data_folders_and_install_rules() {
    // Folders the Wii, RiftWii or other loaders own are never an app's data.
    EXPECT_TRUE(left_out("\"data_folders\":[\"snes9xgx\"]", "\"data_folders\":[\"riftwii\"]"));
    EXPECT_TRUE(left_out("\"data_folders\":[\"snes9xgx\"]", "\"data_folders\":[\"Private\"]"));
    EXPECT_TRUE(left_out("\"data_folders\":[\"snes9xgx\"]", "\"data_folders\":[\"title\"]"));
    EXPECT_TRUE(left_out("\"data_folders\":[\"snes9xgx\"]", "\"data_folders\":[\"apps\"]"));
    EXPECT_TRUE(left_out("\"data_folders\":[\"snes9xgx\"]", "\"data_folders\":[\"a\",\"b\",\"c\",\"d\",\"e\"]"));
    // A rule writes only into the app's own folder or its data folders.
    EXPECT_TRUE(left_out("\"to\":\"apps/snes9xgx/\"", "\"to\":\"apps/fceugx/\""));
    EXPECT_TRUE(left_out("\"to\":\"snes9xgx/\"", "\"to\":\"riftwii/\""));
    EXPECT_TRUE(left_out("\"to\":\"snes9xgx/\"", "\"to\":\"snes9xgx/../riftwii/\""));
    EXPECT_TRUE(left_out("\"to\":\"snes9xgx/\"", "\"to\":\"/snes9xgx/\""));
    EXPECT_TRUE(left_out("\"from\":\"snes9xgx/\"", "\"from\":\"../snes9xgx/\""));
    // A folder goes to a folder.
    EXPECT_TRUE(left_out("\"to\":\"snes9xgx/\"", "\"to\":\"snes9xgx/file\""));
    // A zip needs its rules; a DOL takes none.
    EXPECT_TRUE(left_out("\"install\":[", "\"ignored\":["));
    EXPECT_TRUE(left_out("\"format\":\"zip\"", "\"format\":\"dol\""));
    // Too many rules.
    std::string many;
    for (int i = 0; i < 7; ++i) many += std::string(i ? "," : "") + "{\"from\":\"x/\",\"to\":\"apps/snes9xgx/\"}";
    EXPECT_TRUE(left_out("\"install\":[", "\"install\":[" + many + "],\"old\":["));
    // A rule that is not an object leaves out its app, and only its app.
    const Parsed p = parse(list_json(app_json("bad", "\"install\":[", "\"install\":[null,7,\"x\",") + "," +
                                     app_json("good")));
    EXPECT_TRUE(p.ok);
    EXPECT_EQ(p.count, 1u);
    EXPECT_EQ(p.skipped, 1u);
    EXPECT_EQ(std::string(p.apps[0].id), "good");
}

void test_other_formats_are_listed() {
    // A 7z or a DOL: shown, with nothing to unpack.
    const std::string seven = app_json("nulldc4wii", "\"format\":\"zip\"", "\"format\":\"7z\"");
    std::string no_rules = seven;
    const std::size_t at = no_rules.find(",\"install\":");
    no_rules = no_rules.substr(0, at) + "}";
    Parsed p = parse(list_json(no_rules));
    EXPECT_TRUE(p.ok);
    EXPECT_EQ(p.count, 1u);
    EXPECT_TRUE(p.apps[0].format == AppFormat::SevenZip);
    std::string path;
    EXPECT_TRUE(!app_install_path(p.apps[0], "apps/nulldc4wii/boot.dol", path));
}

void test_duplicates_and_room() {
    Parsed p = parse(list_json(app_json("snes9xgx") + "," + app_json("SNES9XGX") + "," + app_json("fceugx",
        "\"from\":\"apps/snes9xgx/\"", "\"from\":\"apps/fceugx/\"")));
    EXPECT_TRUE(p.ok);
    EXPECT_EQ(p.count, 2u);
    EXPECT_EQ(p.skipped, 1u);
    EXPECT_EQ(std::string(p.apps[1].id), "fceugx");
    // More apps than room: the rest are counted as left out.
    p = parse(list_json(app_json("a1") + "," + app_json("a2") + "," + app_json("a3")), 2);
    EXPECT_TRUE(p.ok);
    EXPECT_EQ(p.count, 2u);
    EXPECT_EQ(p.skipped, 1u);
}

void test_install_paths() {
    const Parsed p = parse(list_json(app_json()));
    EXPECT_EQ(p.count, 1u);
    const AppListing& a = p.apps[0];
    std::string path;
    EXPECT_TRUE(app_install_path(a, "apps/snes9xgx/boot.dol", path));
    EXPECT_EQ(path, "apps/snes9xgx/boot.dol");
    EXPECT_TRUE(app_install_path(a, "snes9xgx/roms/readme.txt", path));
    EXPECT_EQ(path, "snes9xgx/roms/readme.txt");
    // Entries no rule covers are not installed.
    EXPECT_TRUE(!app_install_path(a, "readme.txt", path));
    EXPECT_TRUE(!app_install_path(a, "apps/other/boot.dol", path));
    // Folder entries, and anything that climbs or hides a separator.
    EXPECT_TRUE(!app_install_path(a, "apps/snes9xgx/", path));
    EXPECT_TRUE(!app_install_path(a, "apps/snes9xgx/sub/", path));
    EXPECT_TRUE(!app_install_path(a, "apps/snes9xgx/../../riftwii/boot.dol", path));
    EXPECT_TRUE(!app_install_path(a, "apps/snes9xgx/a\\..\\b", path));
    EXPECT_TRUE(!app_install_path(a, "apps/snes9xgx//boot.dol", path));
    EXPECT_TRUE(!app_install_path(a, "apps/snes9xgx/c:boot.dol", path));
    // A rule for the download's top level, and one for a single file.
    const Parsed top = parse(list_json(app_json("wiidonut", "\"from\":\"apps/snes9xgx/\"", "\"from\":\"\"")));
    EXPECT_EQ(top.count, 1u);
    EXPECT_TRUE(app_install_path(top.apps[0], "boot.dol", path));
    EXPECT_EQ(path, "apps/wiidonut/boot.dol");
    const Parsed one = parse(list_json(app_json("solo", "{\"from\":\"apps/snes9xgx/\",\"to\":\"apps/solo/\"}",
                                                "{\"from\":\"Solo.dol\",\"to\":\"apps/solo/boot.dol\"}")));
    EXPECT_EQ(one.count, 1u);
    EXPECT_TRUE(app_install_path(one.apps[0], "Solo.dol", path));
    EXPECT_EQ(path, "apps/solo/boot.dol");
    EXPECT_TRUE(!app_install_path(one.apps[0], "Solo.dol.bak", path));
    // A "*" part takes any one folder: a release's versioned top folder.
    const Parsed star = parse(list_json(app_json("gcmm", "\"from\":\"apps/snes9xgx/\"", "\"from\":\"*/wii/gcmm/\"")));
    EXPECT_EQ(star.count, 1u);
    EXPECT_TRUE(app_install_path(star.apps[0], "gcmm_1.5.2/wii/gcmm/boot.dol", path));
    EXPECT_EQ(path, "apps/gcmm/boot.dol");
    EXPECT_TRUE(app_install_path(star.apps[0], "gcmm_1.6/wii/gcmm/meta.xml", path));
    EXPECT_TRUE(!app_install_path(star.apps[0], "wii/gcmm/boot.dol", path));
    EXPECT_TRUE(!app_install_path(star.apps[0], "a/b/wii/gcmm/boot.dol", path));
    // What `*` takes is checked as a written part is.
    EXPECT_TRUE(!app_install_path(star.apps[0], "../wii/gcmm/boot.dol", path));
    EXPECT_TRUE(!app_install_path(star.apps[0], "..\\wii\\gcmm\\boot.dol", path));
    EXPECT_TRUE(!app_install_path(star.apps[0], "./wii/gcmm/boot.dol", path));
    // Only whole parts, and only in `from`.
    EXPECT_TRUE(left_out("\"from\":\"apps/snes9xgx/\"", "\"from\":\"apps/snes9x*/\""));
    EXPECT_TRUE(left_out("\"to\":\"snes9xgx/\"", "\"to\":\"snes9xgx/*/\""));
    EXPECT_TRUE(left_out("{\"from\":\"apps/snes9xgx/\",\"to\":\"apps/snes9xgx/\"}",
                         "{\"from\":\"*\",\"to\":\"apps/snes9xgx/boot.dol\"}"));
}

void test_hostile_lists() {
    // RiftWii's own folders are no app's.
    EXPECT_TRUE(!app_id_ok("riftwii"));
    EXPECT_TRUE(!app_id_ok("RiftWii"));
    EXPECT_TRUE(!app_id_ok("riftwii_channel"));
    EXPECT_TRUE(left_out("\"id\":\"snes9xgx\"", "\"id\":\"RIFTWII\""));
    EXPECT_TRUE(left_out("\"id\":\"snes9xgx\"", "\"id\":\"riftwii_channel\""));
    // RiftWii's own entry, spelled exactly, is read and marked: the store
    // shows it and never installs or removes it.
    {
        const Parsed self = parse(list_json(app_json(kRiftWiiAppId)));
        EXPECT_TRUE(self.ok);
        EXPECT_EQ(self.count, 1u);
        EXPECT_TRUE(self.count == 1 && self.apps[0].riftwii);
        const Parsed other = parse(list_json(app_json()));
        EXPECT_TRUE(other.count == 1 && !other.apps[0].riftwii);
    }
    // FAT drops a trailing dot or space: "boot.dol." would land on boot.dol.
    const Parsed p = parse(list_json(app_json()));
    std::string path;
    EXPECT_TRUE(!app_install_path(p.apps[0], "apps/snes9xgx/boot.dol.", path));
    EXPECT_TRUE(!app_install_path(p.apps[0], "apps/snes9xgx/boot.dol ", path));
    EXPECT_TRUE(!app_install_path(p.apps[0], "apps/snes9xgx/.../boot.dol", path));
    // Broken UTF-8 in a path or a name.
    EXPECT_TRUE(!app_install_path(p.apps[0], "apps/snes9xgx/\xC0\xAF" "boot.dol", path));
    EXPECT_TRUE(!app_install_path(p.apps[0], "apps/snes9xgx/\x80.dol", path));
    // Backslashes from Windows zip tools separate folders too.
    EXPECT_TRUE(app_install_path(p.apps[0], "apps\\snes9xgx\\boot.dol", path));
    EXPECT_EQ(path, "apps/snes9xgx/boot.dol");
    EXPECT_TRUE(app_install_path(p.apps[0], "apps/snes9xgx/r\xC3\xA9sum\xC3\xA9.txt", path));
    EXPECT_TRUE(left_out("\"name\":\"Snes9x GX\"", "\"name\":\"Snes9x \xED\xA0\x80\""));
    // One string too long to keep leaves out its app, and only its app,
    // even in a field nobody reads.
    const std::string huge(5000, 'x');
    Parsed two = parse(list_json(app_json("long", "\"author\":", "\"later\":\"" + huge + "\",\"author\":") + "," +
                                 app_json("short", "\"name\":\"Snes9x GX\"", "\"name\":\"" + huge + "\"") + "," +
                                 app_json("fine")));
    EXPECT_TRUE(two.ok);
    EXPECT_EQ(two.count, 2u);
    EXPECT_EQ(two.skipped, 1u);
    // Hosts that are addresses in disguise.
    EXPECT_TRUE(!app_download_url_ok("https://0x7f.0x0.0x0.1/a.zip"));
    EXPECT_TRUE(!app_download_url_ok("https://2130706433/a.zip"));
    EXPECT_TRUE(!app_download_url_ok("https://a..b.com/a.zip"));
    EXPECT_TRUE(!app_download_url_ok("https://-a.com/a.zip"));
    EXPECT_TRUE(!app_download_url_ok("https://a.com1/a.zip"));
    EXPECT_TRUE(app_download_url_ok("https://objects.github-cdn.example.com/a.zip"));
}

std::string upper(std::string text) {
    for (char& c : text) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return text;
}

// No app and no mod may keep its data in a folder on the shared list
// (reservedfolders.hpp), however the name is written, nor install into one.
void test_reserved_folders() {
    std::size_t count = 0;
    const char* const* folders = reserved_root_folders(count);
    EXPECT_TRUE(count > 30);
    for (std::size_t i = 0; i < count; ++i) {
        const std::string folder = folders[i];
        for (const std::string& name : {folder, upper(folder), folder + ".", folder + " ", upper(folder) + ". ",
                                        "x/../" + folder, folder.substr(0, 2) + "~1"}) {
            const bool refused = !app_data_folder_ok(name) &&
                                 left_out("\"data_folders\":[\"snes9xgx\"]", "\"data_folders\":[\"" + name + "\"]") &&
                                 left_out("\"to\":\"snes9xgx/\"", "\"to\":\"" + name + "/\"") &&
                                 left_out("\"to\":\"snes9xgx/\"", "\"to\":\"snes9xgx/../" + name + "/\"");
            if (!refused) std::cerr << "accepted: '" << name << "'" << std::endl;
            EXPECT_TRUE(refused);
        }
    }
    for (const char* added : {"ctgpr", "controllers", "config", "usb-loader", "music"}) EXPECT_TRUE(!app_data_folder_ok(added));
    // Names that only begin alike are the apps' own.
    for (const char* fine : {"snes9xgx", "musicplayer", "ctgp", "configs", "BetaPlanets", "wii64", "Project+"})
        EXPECT_TRUE(app_data_folder_ok(fine));
}

// The folder RiftWii was started from is its own, whatever its name.
void test_running_folder() {
    EXPECT_TRUE(app_id_ok("riftwii-old"));
    EXPECT_TRUE(!left_out("\"platforms\"", "\"ignored\":1,\"platforms\""));
    for (const char* dol : {"sd:/apps/riftwii-old/boot.dol", "/apps/riftwii-old/boot.dol", "sd:/apps/./x/../RiftWii-Old/boot.dol",
                            "sd://Apps/riftwii-old./sub/boot.dol"}) {
        set_running_folders(dol, "");
        EXPECT_TRUE(running_app_folder("riftwii-old"));
        EXPECT_TRUE(!app_id_ok("riftwii-old") && !app_id_ok("RIFTWII-OLD"));
        EXPECT_TRUE(app_id_ok("snes9xgx") && app_id_ok("riftwii-older"));
        // Its folder is in apps/: one of that name at the card's root is not it.
        EXPECT_TRUE(!reserved_root_folder("riftwii-old"));
    }
    // The whole entry is left out while RiftWii runs from its folder.
    set_running_folders("sd:/apps/snes9xgx/boot.dol", nullptr);
    EXPECT_TRUE(left_out("\"platforms\"", "\"ignored\":1,\"platforms\""));
    // Its plugins kept somewhere else (the `plugins` setting).
    set_running_folders("sd:/apps/riftwii/boot.dol", "sd:/apps/parts/");
    EXPECT_TRUE(!app_id_ok("parts") && app_id_ok("snes9xgx"));
    // Started from a folder at the card's root.
    set_running_folders("sd:/MyWii/boot.dol", nullptr);
    EXPECT_TRUE(!app_data_folder_ok("mywii") && app_data_folder_ok("mywii2"));
    // The card's root and a USB drive are no folder of the card's.
    for (const char* elsewhere : {"sd:/boot.dol", "usb:/snes9xgx/boot.dol", "usb:/apps/snes9xgx/boot.dol", "", "boot.dol"}) {
        set_running_folders(elsewhere, nullptr);
        EXPECT_TRUE(app_id_ok("snes9xgx") && app_data_folder_ok("snes9xgx"));
    }
    set_running_folders(nullptr, nullptr);
    EXPECT_TRUE(app_id_ok("riftwii-old") && app_data_folder_ok("mywii"));
}

void test_checks_on_their_own() {
    EXPECT_TRUE(app_id_ok("Wii64 (glN64)"));
    EXPECT_TRUE(!app_id_ok("a:b"));
    EXPECT_TRUE(!app_id_ok("name."));
    EXPECT_TRUE(app_category_ok("games"));
    EXPECT_TRUE(!app_category_ok("game tools"));
    // The part of the rule that needs no list.
    for (const char* path : {"apps/demo/boot.dol", "apps/demo/data/b..c.bin", "fceugx/a.txt", "riivolution/Mod.xml"})
        EXPECT_TRUE(app_card_path_ok("demo", path));
    for (const char* path : {"", "boot.dol", "apps/demo", "apps/demo/", "apps/demo/..", "apps/demo/../x", "apps//x", "/apps/demo/x",
                             "apps/other/boot.dol", "apps/riftwii/boot.dol", "riftwii/settings.txt", "RiftWii/settings.txt",
                             "riivolution/save/a.bin", "Riivolution/a.xml", "wbfs/a.wbfs", "apps/demo/a\\..\\b"})
        EXPECT_TRUE(!app_card_path_ok("demo", path));
    EXPECT_TRUE(!app_card_path_ok("riftwii", "apps/riftwii/boot.dol") && !app_card_path_ok("..", "apps/../x"));
    EXPECT_TRUE(app_data_folder_ok("fceugx"));
    EXPECT_TRUE(!app_data_folder_ok("NANDS"));
    EXPECT_TRUE(app_download_url_ok("https://static.wiidatabase.de/InspectMii.zip"));
    // An archive.org copy spells the archived address's colon as %3A.
    EXPECT_TRUE(app_download_url_ok(
        "https://web.archive.org/web/20160810115829id_/http%3A//www.nongnu.org/tong/tong-wii.zip"));
    EXPECT_TRUE(app_download_url_ok("http://www.toxicbreakfast.com/cgi-bin/download?file=yahtzwii.zip"));
    EXPECT_TRUE(!app_page_url_ok("http://www.toxicbreakfast.com/"));
    EXPECT_TRUE(!app_download_url_ok("https://static.wiidatabase.de"));
    EXPECT_TRUE(!app_download_url_ok("https://.org/a"));
    EXPECT_TRUE(!app_download_url_ok("https://[::1]/a"));
    EXPECT_TRUE(app_icon_url_ok("https://riftwii.github.io/apps/icons/a.png"));
    EXPECT_TRUE(!app_icon_url_ok("https://riftwii.github.io.evil.com/a.png"));
}

// The theme list reads through the same JSON reader: still the same.
void test_theme_list_still_reads() {
    const std::string themes =
        "{\"schema\":1,\"themes\":[{\"folder\":\"Indigo\",\"name\":\"Indigo\",\"author\":\"RiftWii\","
        "\"license\":\"CC0-1.0\",\"size\":100,\"sha256\":\"" + std::string(kSha) + "\",\"files\":2,"
        "\"unpacked_size\":200,\"has_music\":false,\"zip\":\"https://riftwii.github.io/themes/i.zip\","
        "\"preview\":\"https://riftwii.github.io/themes/i.png\"}]}";
    std::vector<ThemeListing> out(4);
    std::size_t count = 0, skipped = 0;
    std::string error;
    EXPECT_TRUE(parse_theme_list(themes, out.data(), out.size(), count, skipped, error));
    EXPECT_EQ(count, 1u);
}

}  // namespace

// A Riivolution mod as tools/mod_list.py writes it.
std::string mod_json(const std::string& replace_from = "", const std::string& replace_to = "") {
    std::string text =
        "{\"id\":\"gb678330\",\"kind\":\"mod\",\"name\":\"Beta Planets\",\"author\":\"someone\","
        "\"version\":\"1.0\",\"released\":\"2026-05-18\",\"category\":\"mods\",\"game\":\"Super Mario Galaxy\","
        "\"games\":[\"RMG\"],\"description\":\"Good Egg Galaxy with the demo's planets.\","
        "\"page\":\"https://gamebanana.com/mods/678330\",\"platforms\":[\"wii\",\"vwii\"],"
        "\"download\":{\"url\":\"https://gamebanana.com/dl/1705368\",\"format\":\"zip\",\"size\":1838758,"
        "\"sha256\":\"" + std::string(kSha) + "\",\"files\":12,\"unpacked_size\":4000000},"
        "\"program\":\"riivolution/BetaPlanets.xml\",\"root\":\"Beta Planets v1/\",\"data_folders\":[\"BetaPlanets\"],"
        "\"install\":[{\"from\":\"riivolution/\",\"to\":\"riivolution/\"},"
        "{\"from\":\"BetaPlanets/\",\"to\":\"BetaPlanets/\"}]}";
    if (!replace_from.empty()) {
        const std::size_t at = text.find(replace_from);
        if (at == std::string::npos) {
            std::cerr << "test bug: no " << replace_from << std::endl;
            g_failures++;
        } else {
            text.replace(at, replace_from.size(), replace_to);
        }
    }
    return text;
}

bool mod_left_out(const std::string& from, const std::string& to) {
    const Parsed p = parse(list_json(mod_json(from, to)));
    return p.ok && p.count == 0 && p.skipped == 1;
}

void test_mods() {
    const Parsed p = parse(list_json(mod_json()));
    EXPECT_TRUE(p.ok);
    EXPECT_EQ(p.count, 1u);
    if (p.count != 1) return;
    const AppListing& m = p.apps[0];
    EXPECT_TRUE(m.mod);
    EXPECT_EQ(std::string(m.root), "Beta Planets v1/");
    EXPECT_EQ(std::string(m.game), "Super Mario Galaxy");
    EXPECT_EQ(std::string(m.program), "riivolution/BetaPlanets.xml");
    EXPECT_EQ(m.game_count, 1);
    EXPECT_TRUE(app_mod_for_game(m, "RMGE01"));
    EXPECT_TRUE(app_mod_for_game(m, "RMGP01"));
    EXPECT_TRUE(!app_mod_for_game(m, "SB4E01"));
    // Its files come from under its root, into riivolution/ and its folder.
    std::string path;
    EXPECT_TRUE(app_install_path(m, "Beta Planets v1/riivolution/BetaPlanets.xml", path));
    EXPECT_EQ(path, "riivolution/BetaPlanets.xml");
    EXPECT_TRUE(app_install_path(m, "Beta Planets v1/BetaPlanets/ObjectData/Planet.arc", path));
    EXPECT_EQ(path, "BetaPlanets/ObjectData/Planet.arc");
    EXPECT_TRUE(!app_install_path(m, "riivolution/BetaPlanets.xml", path));  // outside the root
    EXPECT_TRUE(!app_install_path(m, "Beta Planets v1/readme.txt", path));
    // Riivolution's redirected saves are never written.
    EXPECT_TRUE(!app_install_path(m, "Beta Planets v1/riivolution/save/RMGE/GameData.bin", path));
    EXPECT_TRUE(!app_install_path(m, "Beta Planets v1/riivolution/Save/x.bin", path));
    // ... nor by a single-file rule, nor named as the mod's XML.
    AppListing single = m;
    std::snprintf(single.install[single.install_count].from, sizeof(single.install[0].from), "payload.xml");
    std::snprintf(single.install[single.install_count].to, sizeof(single.install[0].to), "riivolution/save/profile.xml");
    ++single.install_count;
    EXPECT_TRUE(!app_install_path(single, "Beta Planets v1/payload.xml", path));
    const Parsed saved = parse(list_json(mod_json("riivolution/BetaPlanets.xml", "riivolution/save/BetaPlanets.xml")));
    EXPECT_TRUE(saved.ok && saved.count == 0 && saved.skipped == 1);
    // An app is never a mod: apps may not write riivolution/ or use "mods".
    EXPECT_TRUE(left_out("\"to\":\"snes9xgx/\"", "\"to\":\"riivolution/\""));
    EXPECT_TRUE(left_out("\"category\":\"emulators\"", "\"category\":\"mods\""));
    EXPECT_TRUE(!parse(list_json(app_json())).apps[0].mod);
    // A mod's own rules.
    EXPECT_TRUE(mod_left_out("\"category\":\"mods\"", "\"category\":\"games\""));
    EXPECT_TRUE(mod_left_out("\"kind\":\"mod\"", "\"kind\":\"theme\""));
    EXPECT_TRUE(mod_left_out("\"program\":\"riivolution/BetaPlanets.xml\"", "\"program\":\"BetaPlanets/x.xml\""));
    EXPECT_TRUE(mod_left_out("\"program\":\"riivolution/BetaPlanets.xml\"", "\"program\":\"riivolution/../boot.dol\""));
    EXPECT_TRUE(mod_left_out("\"program\":\"riivolution/BetaPlanets.xml\"", "\"program\":\"riivolution/a.txt\""));
    EXPECT_TRUE(mod_left_out("\"root\":\"Beta Planets v1/\"", "\"root\":\"../\""));
    EXPECT_TRUE(mod_left_out("\"root\":\"Beta Planets v1/\"", "\"root\":\"Beta Planets v1\""));
    EXPECT_TRUE(mod_left_out("\"games\":[\"RMG\"]", "\"games\":[\"rmg\"]"));
    EXPECT_TRUE(mod_left_out("\"game\":\"Super Mario Galaxy\"", "\"game\":\"\""));
    EXPECT_TRUE(mod_left_out("\"to\":\"BetaPlanets/\"", "\"to\":\"apps/\""));
    EXPECT_TRUE(mod_left_out("\"data_folders\":[\"BetaPlanets\"]", "\"data_folders\":[\"private\"]"));
    // A mod without game IDs is read, and matches no game.
    const Parsed none = parse(list_json(mod_json("\"games\":[\"RMG\"]", "\"games\":[]")));
    EXPECT_TRUE(none.count == 1 && !app_mod_for_game(none.apps[0], "RMGE01"));
    // An unknown kind is left out (a later list's).
    EXPECT_TRUE(left_out("\"id\":\"snes9xgx\"", "\"id\":\"snes9xgx\",\"kind\":\"theme\""));
}

int main() {
    test_reads_an_app();
    test_list_level_errors();
    test_unknown_fields_are_skipped();
    test_app_rules();
    test_data_folders_and_install_rules();
    test_reserved_folders();
    test_running_folder();
    test_other_formats_are_listed();
    test_duplicates_and_room();
    test_install_paths();
    test_hostile_lists();
    test_mods();
    test_checks_on_their_own();
    test_theme_list_still_reads();
    if (g_failures) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "applist tests passed" << std::endl;
    return 0;
}

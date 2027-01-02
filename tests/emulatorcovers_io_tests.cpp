// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "emulatorcovers.hpp"
#include "emupicture.hpp"

#include <ogc/mutex.h>
#include <sys/stat.h>

#include <algorithm>
#include "logcapture.hpp"
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <zlib.h>

#include "loadersettings.hpp"
#include "httpmem.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "textfile.hpp"
#include "riftwii/emulatorart.hpp"
#include "riftwii/emulatorbanner.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/picturepick.hpp"
#include "riftwii/pngencode.hpp"
#include "riftwii/pngdecode.hpp"

namespace {
namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::wii;

int failures = 0;
unsigned api_calls = 0;
unsigned image_calls = 0;
unsigned stream_calls = 0;
unsigned mirror_list_checks = 0;
unsigned recovery_list_checks = 0;
unsigned retry_match_calls = 0;
bool libretro_recovered = false;
std::string logs;
bool background_busy = false;
void (*background_job)() = nullptr;
std::vector<std::uint8_t> picture;
const std::string key = "Example_0123456789-CaseSensitive";
const std::string found = "emu-" + std::string(64, 'a');
const std::string missing = "emu-" + std::string(64, 'b');
const std::string libretro_missing = "emu-" + std::string(64, 'c');
const std::string transient = "emu-" + std::string(64, 'd');
const std::string mirror_first = "emu-" + std::string(64, '1');
const std::string mirror_second = "emu-" + std::string(64, '2');
const std::string mirror_retry = "emu-" + std::string(64, '3');
const std::string recovery_first = "emu-" + std::string(64, '4');
const std::string recovered = "emu-" + std::string(64, '5');
const std::string recovered_again = "emu-" + std::string(64, '6');

#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

bool inflate_png(const std::uint8_t* data, std::size_t size, std::uint8_t* out, std::size_t out_size) {
    uLongf written = out_size;
    return uncompress(out, &written, data, size) == Z_OK && written == out_size;
}

void configure() {
    Settings().online = true;
    Settings().emulator_covers = true;
    Settings().steamgrid_covers = true;
    EmulatorCatalog catalog;
    EmulatorAddon addon;
    addon.file.system = "Example";
    catalog.addons.push_back(addon);
    addon.file.covers = "Example";
    catalog.addons.push_back(addon);
    addon.file.system = addon.file.covers = "Mirror";
    catalog.addons.push_back(addon);
    addon.file.system = addon.file.covers = "Recovery";
    catalog.addons.push_back(addon);
    catalog.games = {{0, "sd:/roms/Found.rom", "Found", found},
                     {0, "sd:/roms/Missing.rom", "Missing", missing},
                     {1, "sd:/roms/Other.rom", "Other", libretro_missing},
                     {0, "sd:/roms/Transient.rom", "Transient", transient},
                     {2, "sd:/roms/Streamed.rom", "Streamed", mirror_first},
                     {2, "sd:/roms/Saved List.rom", "Saved List", mirror_second},
                     {2, "sd:/roms/Retry.rom", "Retry", mirror_retry},
                     {3, "sd:/roms/Streamed.rom", "Streamed", recovery_first},
                     {3, "sd:/roms/Recovered.rom", "Recovered", recovered},
                     {3, "sd:/roms/Recovered Again.rom", "Recovered Again", recovered_again}};
    ConfigureEmulatorCovers(catalog);
}

void fetch(const std::string& id, CoverFetch expected) {
    std::string error;
    const CoverFetch result = FetchEmulatorCover(id, error);
    if (result != expected) {
        std::cerr << "Picture " << id << ": expected " << static_cast<int>(expected)
                  << ", got " << static_cast<int>(result) << ": " << error << "\n";
        ++failures;
    }
}

void prepare() {
    // CTest gives this fixture its own directory. Only its card is removed.
    fs::remove_all("sd:");
    fs::create_directories("sd:/riftwii");
    EXPECT(ClearSteamGridKey());
    EXPECT(!SaveSteamGridKey("short"));
    EXPECT(!SteamGridKeyFound());
    EXPECT(SaveSteamGridKey(key));
    EXPECT(SteamGridKeySuffix() == "tive");
    EXPECT(!SaveSteamGridKey(key + "\nInjected"));
    EXPECT(SteamGridKeyFound());

    // A failed write must keep the previous key. No temporary secret may
    // remain after a successful replacement or an explicit clear.
    fs::create_directory("sd:/riftwii/steamgriddb.txt.part");
    EXPECT(!SaveSteamGridKey(std::string(32, 'z')));
    EXPECT(SteamGridKeySuffix() == "tive");
    fs::remove("sd:/riftwii/steamgriddb.txt.part");
    EXPECT(SaveSteamGridKey(std::string(32, 'z')));
    EXPECT(SteamGridKeySuffix() == "zzzz");
    EXPECT(!fs::exists("sd:/riftwii/steamgriddb.txt.part"));
    EXPECT(!fs::exists("sd:/riftwii/steamgriddb.txt.old"));
    EXPECT(WriteWholeFile("sd:/riftwii/steamgriddb.txt.part", key.data(), key.size()));
    EXPECT(WriteWholeFile("sd:/riftwii/steamgriddb.txt.old", key.data(), key.size()));
    EXPECT(ClearSteamGridKey());
    EXPECT(!SteamGridKeyFound());
    EXPECT(SteamGridKeySuffix().empty());
    EXPECT(!fs::exists("sd:/riftwii/steamgriddb.txt.part"));
    EXPECT(!fs::exists("sd:/riftwii/steamgriddb.txt.old"));

    // The original file-based setup still accepts CRLF from Windows.
    const std::string external = key + "\r\n";
    EXPECT(WriteWholeFile("sd:/riftwii/steamgriddb.txt", external.data(), external.size()));
    EXPECT(SteamGridKeyFound());
    fetch(found, CoverFetch::Stored);
    fetch(emulator_banner_key(found), CoverFetch::Stored);
    fetch(emulator_banner_key(found, true), CoverFetch::Stored);
    EXPECT(image_calls == 3 && api_calls == 6);
    fetch(missing, CoverFetch::NotFound);
    fetch(emulator_banner_key(missing), CoverFetch::NotFound);
    fetch(libretro_missing, CoverFetch::NotFound);
    EXPECT(api_calls == 9);
    const unsigned handled_calls = api_calls;
    fetch(missing, CoverFetch::NotFound);
    fetch(emulator_banner_key(missing, true), CoverFetch::NotFound);
    EXPECT(api_calls == handled_calls);

    // Service failures must remain retryable, rather than become a week
    // without pictures. A confirmed miss that cannot be saved is an error.
    fetch(transient, CoverFetch::NoAnswer);
    EXPECT(!fs::exists(emulator_art_miss_path(transient, "steamgrid")));
    const std::string miss_path = emulator_art_miss_path(missing, "steamgrid");
    fs::remove(miss_path);
    fs::create_directory(miss_path);
    fetch(missing, CoverFetch::Failed);
    fs::remove(miss_path);
    fetch(missing, CoverFetch::NotFound);
    EXPECT(logs.find(key) == std::string::npos);
}

// What Home asks for every game at once: answered without opening a note,
// which the check on the network's thread then reads (issue #970).
void ask_all_at_once() {
    EXPECT(AskEmulatorCover(found, true) == EmulatorCoverAsk::No);
    EXPECT(AskEmulatorCover("emu-" + std::string(64, 'f'), true) == EmulatorCoverAsk::No);  // not in the catalog
    EXPECT(AskEmulatorCover(transient, true) == EmulatorCoverAsk::Wanted);
    EXPECT(AskEmulatorCover(transient, false) == EmulatorCoverAsk::No);  // it has no other source
    EXPECT(AskEmulatorCover(missing, true) == EmulatorCoverAsk::CheckNotes);
    EXPECT(AskEmulatorCover(emulator_banner_key(missing, true), true) == EmulatorCoverAsk::CheckNotes);
    // A source switched on since has no note yet.
    EXPECT(AskEmulatorCover(libretro_missing, false) == EmulatorCoverAsk::CheckNotes);
    EXPECT(AskEmulatorCover(mirror_retry, false) == EmulatorCoverAsk::Wanted);
    Settings().emulator_covers = false;
    EXPECT(AskEmulatorCover(transient, true) == EmulatorCoverAsk::No);
    Settings().emulator_covers = true;

    std::vector<std::string> due;
    EXPECT(!TakeEmulatorNoteCheck(due));
    EXPECT(!StartEmulatorNoteCheck({}));
    background_busy = true;
    EXPECT(!StartEmulatorNoteCheck({missing}));
    background_busy = false;
    EXPECT(StartEmulatorNoteCheck({missing, libretro_missing, mirror_first}));
    EXPECT(!StartEmulatorNoteCheck({missing}));  // one at a time
    background_busy = true;
    EXPECT(!TakeEmulatorNoteCheck(due));
    background_busy = false;
    background_job();
    EXPECT(TakeEmulatorNoteCheck(due));
    // Both notes are fresh. The one about a source in the old form is not.
    EXPECT(due == std::vector<std::string>{mirror_first});
    EXPECT(!TakeEmulatorNoteCheck(due));
}

// "Download missing covers" forgets the notes, and nothing else.
void forget_notes() {
    const std::string note = emulator_art_miss_path(missing, "steamgrid");
    EXPECT(fs::exists(note));
    ForgetEmulatorCoverMiss(missing);
    EXPECT(!fs::exists(note));
    ForgetEmulatorCoverMiss(missing);
    EXPECT(fs::exists(emulator_art_cache_path(found)));
    EXPECT(AskEmulatorCover(missing, true) == EmulatorCoverAsk::Wanted);
    fetch(missing, CoverFetch::NotFound);
    EXPECT(fs::exists(note));
}

void restart() {
    EXPECT(SteamGridKeyFound());
    for (const auto& id : {found, emulator_banner_key(found), emulator_banner_key(found, true)}) {
        EXPECT(!EmulatorCoverWanted(id));
        // Exercise the worker even if a caller skipped its queue check.
        fetch(id, CoverFetch::Stored);
    }
    for (const auto& id : {missing, emulator_banner_key(missing), emulator_banner_key(missing, true), libretro_missing}) {
        EXPECT(!EmulatorCoverWanted(id));
        fetch(id, CoverFetch::NotFound);
    }
    EXPECT(api_calls == 0 && image_calls == 0);
    std::cout << "Restart: saved pictures and recent misses made zero network requests.\n";

    const std::string miss_path = emulator_art_miss_path(missing, "steamgrid");
    std::string record;
    EXPECT(ReadTextFile(miss_path, record, 256));
    const auto source_start = record.find('\n') + 1;
    const auto source_end = record.find('\n', source_start);
    const std::string identity = record.substr(source_start, source_end - source_start);
    const std::string expired = emulator_art_miss(identity,
                                                  std::time(nullptr) - kEmulatorArtWeek);
    EXPECT(WriteWholeFile(miss_path, expired.data(), expired.size()));
    EXPECT(EmulatorCoverWanted(missing));
    fetch(missing, CoverFetch::NotFound);
    EXPECT(api_calls == 1 && image_calls == 0);
    fetch(transient, CoverFetch::NoAnswer);
    EXPECT(api_calls == 2 && image_calls == 0);

    // Downloads off, or clearing a key, must not discard saved pictures.
    Settings().online = false;
    EXPECT(ClearSteamGridKey());
    fetch(found, CoverFetch::Stored);
    EXPECT(fs::exists(emulator_art_cache_path(found)));
    EXPECT(api_calls == 2 && image_calls == 0);
    EXPECT(logs.find(key) == std::string::npos);
}

void prepare_mirror() {
    // An old miss has to let the worker try GitHub even with SteamGridDB off.
    const std::string legacy = "RIFTWII-ART-MISS-1\nMirror\n" + std::to_string(std::time(nullptr)) + "\n";
    const std::string miss_path = emulator_art_miss_path(mirror_first, "libretro");
    EXPECT(WriteWholeFile(miss_path, legacy.data(), legacy.size()));
    Settings().steamgrid_covers = false;
    EXPECT(EmulatorCoverWanted(mirror_first));
    fetch(mirror_first, CoverFetch::Stored);
    EXPECT(fs::exists(emulator_art_cache_path(mirror_first)));
    EXPECT(mirror_list_checks == 1 && stream_calls == 1);

    // A second saved list lets the next process test a recovering server.
    fetch(recovery_first, CoverFetch::Stored);
    EXPECT(recovery_list_checks == 1 && stream_calls == 2);
}

void restart_mirror() {
    Settings().online = true;
    EXPECT(!fs::exists(emulator_art_cache_path(mirror_second)));
    fetch(mirror_second, CoverFetch::Stored);
    EXPECT(fs::exists(emulator_art_cache_path(mirror_second)));
    EXPECT(mirror_list_checks == 1 && stream_calls == 0);

    libretro_recovered = true;
    fetch(recovered, CoverFetch::Stored);
    EXPECT(recovery_list_checks == 1 && stream_calls == 0);

    // Switching away and back must keep the record of the failed list check.
    // The exact requests both failed, so a missing alternate cannot end the search.
    fetch(mirror_retry, CoverFetch::NoAnswer);
    EXPECT(retry_match_calls == 1 && mirror_list_checks == 1 && stream_calls == 0);
    EXPECT(!fs::exists(emulator_art_miss_path(mirror_retry, "libretro")));
    EXPECT(EmulatorCoverWanted(mirror_retry));

    // The recovered list was saved and is still preferred after the switch.
    fetch(recovered_again, CoverFetch::Stored);
    EXPECT(recovery_list_checks == 1 && stream_calls == 0);
}
}  // namespace

s32 LWP_MutexInit(mutex_t* mutex, bool) {
    *mutex = 1;
    return 0;
}
s32 LWP_MutexLock(mutex_t) { return 0; }
s32 LWP_MutexUnlock(mutex_t) { return 0; }

namespace riftwii::wii {
LoaderSettings& Settings() {
    static LoaderSettings settings;
    return settings;
}
bool NetBackgroundBusy() { return background_busy; }
void NetWaitForBackground() {}
bool NetRunInBackground(void (*job)(), bool, bool run_here) {
    EXPECT(!run_here);  // never on the menu's thread
    background_job = job;
    return true;
}
bool DriveScanDone() { return true; }
// artfolder.cpp's listing cache (Wii threads only): outside a look it asks
// the card, as here.
bool ArtFileThere(const std::string& path) {
    struct stat info {};
    return stat(path.c_str(), &info) == 0;
}
bool ArtFileStat(const std::string& path, struct stat& info) { return stat(path.c_str(), &info) == 0; }
bool NetCancelRequested() { return false; }
CardWriteHold::CardWriteHold() = default;
CardWriteHold::~CardWriteHold() = default;
std::uint64_t usb_mount_generation() { return 1; }
std::vector<std::string> usb_volume_roots() { return {}; }
bool list_usb_folder(const std::string&, std::vector<VolumeEntry>&, std::string*) { return false; }
bool read_usb_range(const std::string&, std::uint64_t, std::uint8_t*, std::size_t, std::uint64_t&) { return false; }

bool DecodePngRgba(const std::vector<std::uint8_t>& png, std::vector<std::uint8_t>& rgba,
                   int& width, int& height, std::string& error) {
    std::uint32_t decoded_width = 0;
    std::uint32_t decoded_height = 0;
    const bool decoded = decode_png(png.data(), png.size(), inflate_png, 1024, rgba,
                                    decoded_width, decoded_height, error);
    width = static_cast<int>(decoded_width);
    height = static_cast<int>(decoded_height);
    return decoded;
}

DEFINE_TEST_LOGF(logs, 1024)

bool HttpGet(const std::string& url, std::vector<std::uint8_t>& body, std::string& error,
             std::size_t, int, const HttpProgress&, HttpRedirects) {
    ++image_calls;
    if (url == "https://cdn2.steamgriddb.com/grid/example.png") {
        body = picture;
        return true;
    }
    if (url == libretro_cover_url("Mirror")) {
        ++mirror_list_checks;
        error = "thumbnails.libretro.com answered 503 Service Unavailable";
        return false;
    }
    if (url == libretro_cover_url("Recovery")) {
        ++recovery_list_checks;
        if (libretro_recovered) {
            const std::string index = "<a href=\"Recovered%20(USA).png\">Recovered</a>"
                                      "<a href=\"Recovered%20Again%20(USA).png\">Recovered Again</a>";
            body.assign(index.begin(), index.end());
            return true;
        }
        error = "thumbnails.libretro.com answered 503 Service Unavailable";
        return false;
    }
    if (url == libretro_cover_url("Recovery", "Recovered (USA).png") ||
        url == libretro_cover_url("Recovery", "Recovered Again (USA).png") ||
        url == libretro_mirror_url("Mirror", "Streamed (USA).png") ||
        url == libretro_mirror_url("Mirror", "Saved List (USA).png") ||
        url == libretro_mirror_url("Recovery", "Streamed (USA).png")) {
        body = picture;
        return true;
    }
    if (url == libretro_mirror_url("Mirror", "Retry (USA).png")) ++retry_match_calls;
    for (const char* exact : {"Streamed.png", "Saved List.png", "Retry.png"}) {
        if (url == libretro_cover_url("Mirror", exact) || url == libretro_mirror_url("Mirror", exact)) {
            error = "The image server answered 503 Service Unavailable";
            return false;
        }
    }
    if (url == libretro_cover_url("Example") || url == picture_libretro_url(PictureSource::Title, "Example")) {
        const std::string index = "<a href=\"Unrelated.png\">Unrelated</a>";
        body.assign(index.begin(), index.end());
        return true;
    }
    error = "thumbnails.libretro.com answered 404 Not Found";
    return false;
}

bool HttpGetStream(const std::string& url, StreamGet& get, std::string& error, int,
                   const HttpProgress&, HttpRedirects) {
    ++stream_calls;
    if (url != libretro_mirror_list_url("Mirror") && url != libretro_mirror_list_url("Recovery")) {
        error = "api.github.com answered 404 Not Found";
        return false;
    }
    const std::string listing =
        "{\"tree\":[{\"path\":\"Streamed (USA).png\",\"type\":\"blob\"},"
        "{\"path\":\"Saved List (USA).png\",\"type\":\"blob\"},"
        "{\"path\":\"Retry (USA).png\",\"type\":\"blob\"}],\"truncated\":false}";
    constexpr std::size_t chunk_size = 7;
    for (std::size_t at = 0; at < listing.size(); at += chunk_size) {
        const std::size_t size = std::min(chunk_size, listing.size() - at);
        const auto* data = reinterpret_cast<const std::uint8_t*>(listing.data() + at);
        if (!get.sink(data, size)) return false;
        get.body_length += size;
    }
    return true;
}

bool HttpSteamGridGet(const std::string& path, const std::string& request_key,
                      std::vector<std::uint8_t>& body, std::string&) {
    ++api_calls;
    EXPECT(request_key == key);
    if (path.find("Transient") != std::string::npos) return false;
    std::string json;
    if (path.find("/search/") != std::string::npos) {
        json = path.find("Found") != std::string::npos ?
            "{\"success\":true,\"data\":[{\"id\":42,\"name\":\"Found\"}]}" : "{\"success\":true,\"data\":[]}";
    } else {
        const bool wide = path.find("460x215") != std::string::npos;
        json = std::string("{\"success\":true,\"data\":[{\"url\":\"https://cdn2.steamgriddb.com/grid/example.png\",") +
               (wide ? "\"width\":460,\"height\":215," : "\"width\":600,\"height\":900,") + "\"mime\":\"image/png\"}]}";
    }
    body.assign(json.begin(), json.end());
    return true;
}
}  // namespace riftwii::wii

// The picker's save moves the picture before it aside as .bak. Cut off right
// then, the player's own picture is only there, and must neither count as
// missing nor be deleted by the next save without a question.
void cut_off_picture() {
    const std::string path = "sd:/riftwii/covers/Cut Off.png";
    const std::string backup = path + ".bak";
    const std::string hand = "a picture the player made", older = "an older copy";
    const auto text_of = [](const std::string& file) {
        std::string text;
        return ReadTextFile(file, text) ? text : "(none)";
    };
    fs::create_directories("sd:/riftwii/covers");
    EXPECT(OwnPictureState(path) == OwnPicture::Missing);
    EXPECT(WriteWholeFile(backup, hand.data(), hand.size()));
    EXPECT(OwnPictureState(path) == OwnPicture::Hand);
    EXPECT(text_of(path) == hand && !fs::exists(backup));

    // A picture in its place is the one that counts.
    EXPECT(WriteWholeFile(backup, older.data(), older.size()));
    EXPECT(OwnPictureState(path) == OwnPicture::Hand);
    EXPECT(text_of(path) == hand && text_of(backup) == older);

    // The picker's own picture is still known as such after a cut-off save.
    EXPECT(SavePickedPicture(path, picture));
    EXPECT(OwnPictureState(path) == OwnPicture::Picker && !fs::exists(backup));
    fs::rename(path, backup);
    EXPECT(OwnPictureState(path) == OwnPicture::Picker && !fs::exists(backup));
    EXPECT(RemovePickedPicture(path));
    EXPECT(OwnPictureState(path) == OwnPicture::Missing);
}

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    configure();
    // Use the smallest valid cover so each download exercises PNG decoding.
    const std::vector<std::uint8_t> rgba(8 * 8 * 4, 255);
    EXPECT(encode_png_rgba(rgba.data(), 8, 8, picture));
    if (std::string(argv[1]) == "prepare") {
        prepare();
        prepare_mirror();
        ask_all_at_once();
        forget_notes();
        cut_off_picture();
    } else if (std::string(argv[1]) == "restart") {
        restart();
        restart_mirror();
    } else {
        return 1;
    }
    return failures ? 1 : 0;
}

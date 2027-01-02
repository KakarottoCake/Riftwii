// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "emulatorcovers.hpp"

#include <ogc/mutex.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <utility>

#include "artfolder.hpp"
#include "homescan.hpp"
#include "httpmem.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/coverart.hpp"
#include "riftwii/loaderfiles.hpp"
#include "riftwii/emulatorart.hpp"
#include "riftwii/emulatorbanner.hpp"
#include "riftwii/homebrewmatch.hpp"
#include "riftwii/picturepick.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/pngdecode.hpp"
#include "textfile.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {
bool ReadSteamGridKey(std::string& key) {
    key.clear();
    // This reader reports sizes/paths only. Neither the key nor its hash is
    // sent to a log, included in an error or passed to an image server.
    if (!ReadTextFile("sd:/riftwii/steamgriddb.txt", key, 132)) return false;
    if (!key.empty() && key.back() == '\n') key.pop_back();
    if (!key.empty() && key.back() == '\r') key.pop_back();
    if (steamgrid_key_valid(key)) return true;
    key.clear();
    return false;
}

bool SteamGridJson(const std::string& path, const std::string& key, std::string& json, std::string& error) {
    std::vector<std::uint8_t> body;
    if (!HttpSteamGridGet(path, key, body, error) || !try_reserve(json, body.size())) return false;
    json.assign(body.begin(), body.end());
    return true;
}

std::string SteamGridSearchTitle(const std::string& title) {
    // Strip region/revision tags for the search, but retain the original
    // title for matching. The match helper also ignores those tags.
    std::string search = title.substr(0, title.find_first_of("(["));
    while (!search.empty() && search.back() == ' ') search.pop_back();
    return search;
}

namespace {

struct CoverGame {
    std::string id, name, system, covers;
    std::string file, wiiflow_covers;  // the game's file name; a WiiFlow plugin's covers folder
    bool downloads = false;
    bool steamgrid = false;
    bool banner = false;
    bool wide = false;
};
std::vector<CoverGame> g_games;
mutex_t g_gamesLock = LWP_MUTEX_NULL;
std::atomic<bool> g_showDownloaded{true};

// Only the network worker uses this list. Switching systems releases the
// old one; lists on the card are shared by every game and last a week.
std::string g_indexSystem;
std::vector<std::string> g_indexNames;
std::time_t g_indexTime = 0;
bool g_indexFromMirror = false;  // the list came from libretro's copy on GitHub
// Keep these checks when the worker switches systems. Box art and title
// screens have separate lists, and either folder can recover on its own.
std::vector<std::string> g_checkedOwnIndexes;

bool FindGame(const std::string& id, CoverGame& game) {
    if (g_gamesLock == LWP_MUTEX_NULL) return false;
    const bool banner = emulator_banner_id(id);
    const std::string game_id = banner ? emulator_banner_game_id(id) : id;
    LWP_MutexLock(g_gamesLock);
    const auto found = std::find_if(g_games.begin(), g_games.end(), [&](const CoverGame& entry) { return entry.id == game_id; });
    const bool have = found != g_games.end();
    if (have) {
        game = *found;
        game.id = id;
        game.banner = banner;
        game.wide = emulator_banner_wide(id);
    }
    LWP_MutexUnlock(g_gamesLock);
    return have;
}

std::string CoverPath(const std::string& id) {
    return emulator_art_cache_path(id);
}
std::string MissPath(const std::string& id, EmulatorArtMissSource source) {
    return emulator_art_miss_path(id, source == EmulatorArtMissSource::Libretro ? "libretro" : "steamgrid");
}

bool SavedCoverThere(const std::string& id) {
    struct stat info {};
    const std::size_t size = emulator_banner_id(id) ? kEmulatorBannerFileSize : kCoverFileSize;
    return stat(CoverPath(id).c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
           info.st_size == static_cast<off_t>(size);
}

bool MissFresh(const std::string& id, EmulatorArtMissSource source, const std::string& identity) {
    std::string text;
    return ReadTextFile(MissPath(id, source), text, 256) &&
           emulator_art_miss_fresh(text, identity, std::time(nullptr));
}

// Whether a source of this game's pictures has no note, or one too old.
bool SourceDue(const CoverGame& game, bool steamgrid) {
    if (!game.covers.empty() && !MissFresh(game.id, EmulatorArtMissSource::Libretro, game.covers)) return true;
    std::string key;
    return steamgrid && ReadSteamGridKey(key) &&
           !MissFresh(game.id, EmulatorArtMissSource::SteamGrid, digest_key(key));
}

// The notes being read on the network's thread (StartEmulatorNoteCheck).
// The menu's thread touches these only while no job runs.
struct NoteCheck {
    bool pending = false;
    std::vector<std::string> ids, due;
};
NoteCheck g_noteCheck;

void RunNoteCheck() {
    for (const std::string& id : g_noteCheck.ids) {
        CoverGame game;
        if (FindGame(id, game) && SourceDue(game, game.steamgrid)) g_noteCheck.due.push_back(id);
    }
}

bool RememberMiss(const std::string& id, EmulatorArtMissSource source, const std::string& identity,
                  std::string& error) {
    const std::string text = emulator_art_miss(identity, std::time(nullptr));
    if (!text.empty() && ReplacePictureFile(MissPath(id, source), text.data(), text.size())) return true;
    error = "The missing picture could not be remembered on the SD card.";
    return false;
}

bool ReadPng(const std::string& path, std::vector<std::uint8_t>& png) {
    std::uint64_t bytes = 0;
    if (riftwii::is_usb_path(path)) {
        if (!read_usb_range(path, 0, nullptr, 0, bytes) || !bytes || bytes > kEmulatorCoverMax ||
            !try_resize(png, static_cast<std::size_t>(bytes))) return false;
        return read_usb_range(path, 0, png.data(), png.size(), bytes);
    }
    struct stat info {};
    if (lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_size <= 0 ||
        static_cast<std::uint64_t>(info.st_size) > kEmulatorCoverMax) return false;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    const bool ok = try_resize(png, static_cast<std::size_t>(info.st_size)) &&
                    std::fread(png.data(), 1, png.size(), f) == png.size();
    std::fclose(f);
    return ok;
}

bool MakeCover(const std::vector<std::uint8_t>& png, std::vector<std::uint8_t>& file, bool banner = false,
               bool wide = false, bool front_only = false) {
    if (png.empty() || png.size() > kEmulatorCoverMax) return false;
    std::vector<std::uint8_t> rgba;
    int width = 0, height = 0;
    std::string error;
    // DecodePngRgba checks IHDR's sides (at most 1024) before allocating
    // pixels or inflating. Every decoder allocation is checked.
    if (!DecodePngRgba(png, rgba, width, height, error)) return false;
    if (front_only && width > height) {
        // A full box is back, spine, front. Keep the right-hand front at
        // the usual Wii cover proportions instead of squeezing the box.
        const int front_width = height * 5 / 7;
        std::vector<std::uint8_t> front;
        if (!try_resize(front, static_cast<std::size_t>(front_width) * height * 4)) return false;
        for (int y = 0; y < height; ++y) {
            const auto* row = rgba.data() + (static_cast<std::size_t>(y) * width + width - front_width) * 4;
            std::copy_n(row, front_width * 4, front.data() + static_cast<std::size_t>(y) * front_width * 4);
        }
        rgba.swap(front);
        width = front_width;
    }
    file = banner ? make_emulator_banner(rgba.data(), width, height, wide) : make_cover_file(rgba.data(), width, height);
    return file.size() == (banner ? kEmulatorBannerFileSize : kCoverFileSize);
}

bool LocalCover(const CoverGame& game, std::vector<std::uint8_t>& file, bool banner_from_cover = false) {
    if (game.banner && !banner_from_cover) {
        const std::string path = emulator_banner_local_path(game.system, game.name);
        std::vector<std::uint8_t> png;
        return !path.empty() && ReadPng(path, png) && MakeCover(png, file, true, game.wide);
    }
    if (emulator_art_component(game.system) && emulator_art_component(game.name + ".png")) {
        const std::string relative = "/riftwii/covers/emulators/" + game.system + "/" + game.name + ".png";
        for (const char* device : {"sd:", "usb:"}) {
            std::vector<std::uint8_t> png;
            if (ReadPng(device + relative, png) && MakeCover(png, file, banner_from_cover, game.wide)) return true;
        }
    }
    // A player who set the emulator up for WiiFlow Lite may have its covers
    // already: WiiFlow keeps a plugin game's front at
    // wiiflow/covers/<the plugin's coverFolder>/<file name with extension>.png.
    if (game.wiiflow_covers.empty() || !emulator_art_component(game.wiiflow_covers) ||
        !emulator_art_component(game.file + ".png")) return false;
    const std::string wiiflow = "/wiiflow/covers/" + game.wiiflow_covers + "/" + game.file + ".png";
    for (const char* device : {"sd:", "usb:"}) {
        std::vector<std::uint8_t> png;
        if (ReadPng(device + wiiflow, png) && MakeCover(png, file, banner_from_cover, game.wide)) return true;
    }
    return false;
}

using Download = ArtAnswer;

Download DownloadPng(const std::string& url, std::vector<std::uint8_t>& file, std::string& error, bool banner, bool wide) {
    std::vector<std::uint8_t> png;
    if (!HttpGet(url, png, error, kEmulatorCoverMax, 10000, nullptr, HttpRedirects::Never)) {
        const int status = http_answered_status(error);
        return status == 404 || status == 410 ? Download::Missing : Download::Unanswered;
    }
    if (!MakeCover(png, file, banner, wide)) {
        error = "The cover is not a readable PNG of at most 1024 pixels per side.";
        // Invalid replies and low memory are not evidence of a missing game.
        return Download::Unanswered;
    }
    return Download::Found;
}

// One picture from libretro's copy on GitHub. A picture that is a link to
// another arrives as that other's file name; it is asked for once.
Download MirrorPng(const CoverGame& game, const std::string& name, std::vector<std::uint8_t>& file,
                   std::string& error) {
    std::string wanted = name;
    for (int hop = 0; hop < 2; ++hop) {
        const std::string url = libretro_mirror_url(game.covers, wanted, game.banner);
        if (url.empty()) return Download::Unanswered;
        std::vector<std::uint8_t> png;
        if (!HttpGet(url, png, error, kEmulatorCoverMax, 10000, nullptr, HttpRedirects::Never)) {
            const int status = http_answered_status(error);
            return status == 404 || status == 410 ? Download::Missing : Download::Unanswered;
        }
        std::string target;
        if (libretro_mirror_link(png, target)) {
            if (target == wanted) {
                error = "libretro's GitHub copy has " + wanted + " as a link to itself.";
                return Download::Unanswered;
            }
            wanted = target;
            continue;
        }
        if (!MakeCover(png, file, game.banner, game.wide)) {
            error = "The cover is not a readable PNG of at most 1024 pixels per side.";
            return Download::Unanswered;
        }
        return Download::Found;
    }
    error = "libretro's GitHub copy linked " + name + " to another link; it was not followed further.";
    return Download::Unanswered;
}

// What libretro's server and its copy on GitHub said about one picture.
struct Asked {
    Download own = Download::Unanswered;
    Download mirror = Download::Unanswered;  // also when it could not be asked
    bool found() const { return own == Download::Found || mirror == Download::Found; }
};

// One picture by its file name: from thumbnails.libretro.com, else from
// libretro's copy on GitHub. Which answer counts when neither has it is
// libretro_answer's choice, once the cover list says which source works.
Asked NamedCover(const CoverGame& game, const std::string& name, std::vector<std::uint8_t>& file,
                 std::string& error, const char*& source) {
    Asked asked;
    source = "libretro";
    const auto kind = game.banner ? PictureSource::Title : PictureSource::Boxart;
    asked.own = DownloadPng(picture_libretro_url(kind, game.covers, name), file, error, game.banner, game.wide);
    if (asked.own == Download::Found || libretro_mirror_repo(game.covers).empty()) return asked;
    const std::string own_error = error;
    error.clear();
    asked.mirror = MirrorPng(game, name, file, error);
    if (asked.mirror == Download::Found) source = "libretro's copy on GitHub";
    else error = own_error + "; libretro's GitHub copy: " + error;
    return asked;
}

// GitHub's listing is read as it arrives and only its PNG names kept
// (JackW on #659): PlayStation's is 3.1 MB, and the menu's heap and MEM2
// only grow, so a whole copy (twice that while it grew) would stay taken.
constexpr std::size_t kMirrorListWindow = (64u << 10) + (8u << 10);

bool LoadMirrorIndex(const std::string& system, std::string& error, bool banner) {
    const std::string url = libretro_mirror_list_url(system, banner);
    if (url.empty()) return false;
    std::vector<std::uint8_t> window;
    if (!try_resize(window, kMirrorListWindow)) {
        error = "There was not enough memory to read libretro's GitHub file list.";
        return false;
    }
    LibretroMirrorListReader reader;
    StreamGet get;
    get.buffer = window.data();
    get.capacity = window.size();
    get.max_body = kEmulatorMirrorListMax;
    get.sink = [&](const std::uint8_t* data, std::size_t size) {
        if (reader.feed(reinterpret_cast<const char*>(data), size)) return true;
        error = "libretro's GitHub file list was invalid or exceeded its limits.";
        return false;
    };
    if (!HttpGetStream(url, get, error, 20000, nullptr, HttpRedirects::Never)) return false;
    if (!reader.finish(g_indexNames)) {
        error = "libretro's GitHub file list was incomplete, cut short by GitHub or named no pictures.";
        return false;
    }
    return true;
}

bool ReadCachedIndex(const std::string& path, std::time_t now, std::time_t& modified) {
    struct stat info {};
    std::string text;
    if (stat(path.c_str(), &info) != 0 || now < info.st_mtime || now - info.st_mtime >= kEmulatorArtWeek ||
        !ReadTextFile(path, text, kEmulatorIndexCacheMax) || !parse_emulator_index(text, g_indexNames)) return false;
    modified = info.st_mtime;
    return true;
}

bool LoadOwnIndex(const std::string& system, bool banner, std::vector<std::string>& names, std::string& error) {
    std::vector<std::uint8_t> body;
    const std::string url = picture_libretro_url(banner ? PictureSource::Title : PictureSource::Boxart, system);
    if (!HttpGet(url, body, error, kEmulatorIndexMax, 10000, nullptr, HttpRedirects::Never)) return false;
    std::string text;
    if (!try_reserve(text, body.size())) {
        error = "There was not enough memory for libretro's cover list.";
        return false;
    }
    text.assign(body.begin(), body.end());
    std::vector<std::uint8_t>().swap(body);
    if (parse_libretro_index(text, names)) return true;
    error = "Libretro's cover list was invalid or exceeded its limits.";
    return false;
}

// The system's cover list, a week old at most: libretro's own (on the card,
// else from its server), else its GitHub copy's. `from_mirror` says which,
// as that source then decides a picture neither has (libretro_answer); the
// two are kept on the card as separate files for the same reason.
bool LoadIndex(const std::string& system, std::string& error, bool banner, bool& from_mirror) {
    const std::string identity = system + (banner ? "/titles" : "/boxarts");
    const std::time_t now = std::time(nullptr);
    if (g_indexSystem == identity && !g_indexNames.empty() && now >= g_indexTime && now - g_indexTime < kEmulatorArtWeek) {
        from_mirror = g_indexFromMirror;
        return true;
    }
    g_indexNames.clear();
    g_indexSystem.clear();
    const std::string stem = std::string(banner ? "sd:/riftwii/banners/emulators/index-" :
                                               "sd:/riftwii/covers/emulators/index-") + digest_key(system);
    const std::string own_path = stem + ".txt", mirror_path = stem + ".github.txt";
    const char* source = nullptr;
    std::time_t index_time = now;
    from_mirror = false;
    if (!ReadCachedIndex(own_path, now, index_time)) {
        const bool checked_own = std::find(g_checkedOwnIndexes.begin(), g_checkedOwnIndexes.end(), identity) !=
                                 g_checkedOwnIndexes.end();
        if (checked_own && ReadCachedIndex(mirror_path, now, index_time)) {
            from_mirror = true;
        } else {
            // A saved GitHub list can outlast the outage. Ask libretro's
            // server first this session, before loading the saved names.
            std::string own_error;
            if (LoadOwnIndex(system, banner, g_indexNames, own_error)) {
                source = "libretro";
            } else if (!checked_own && ReadCachedIndex(mirror_path, now, index_time)) {
                from_mirror = true;
            } else {
                logf("Emulator %s: libretro's server gave no list for %s (%s); reading the list of libretro's copy on GitHub.\n",
                     banner ? "banners" : "covers", system.c_str(), own_error.c_str());
                error.clear();
                if (!LoadMirrorIndex(system, error, banner)) {
                    error = own_error + "; libretro's GitHub copy: " + (error.empty() ? "no copy for this system" : error);
                    return false;
                }
                from_mirror = true;
                source = "libretro's copy on GitHub";
            }
            if (!checked_own) try_push_back(g_checkedOwnIndexes, identity);
        }
    }
    g_indexSystem = identity;
    g_indexTime = source ? now : index_time;
    g_indexFromMirror = from_mirror;
    if (source) {
        std::string text;
        if (serialize_emulator_index(g_indexNames, text))
            ReplacePictureFile(from_mirror ? mirror_path : own_path, text.data(), text.size());
        logf("Emulator %s: read %u %s names for %s from %s.\n", banner ? "banners" : "covers",
             static_cast<unsigned>(g_indexNames.size()), banner ? "title-screen" : "cover", system.c_str(), source);
    }
    return true;
}

Download LibretroCover(const CoverGame& game, std::vector<std::uint8_t>& file, std::string& error,
                       const char*& source) {
    source = "libretro";
    const std::string exact = libretro_cover_name(game.name);
    Asked exact_asked;
    if (!exact.empty()) {
        exact_asked = NamedCover(game, exact, file, error, source);
        if (exact_asked.found()) return Download::Found;
    }
    bool from_mirror = false;
    if (!LoadIndex(game.covers, error, game.banner, from_mirror)) return Download::Unanswered;
    const auto exact_answer = exact.empty() ? Download::Missing :
        libretro_answer(exact_asked.own, exact_asked.mirror, from_mirror);
    const std::string match = match_emulator_cover(game.name, g_indexNames);
    if (match.empty() || match == exact) return exact_answer;

    // A listed name can still give us a picture when the exact request
    // failed. If the match is missing, the exact request still needs a retry.
    const std::string exact_error = exact_answer == Download::Unanswered ? error : "";
    const auto asked = NamedCover(game, match, file, error, source);
    const auto match_answer = libretro_answer(asked.own, asked.mirror, from_mirror);
    if (exact_answer == Download::Unanswered && match_answer == Download::Missing) {
        error = exact_error;
        return Download::Unanswered;
    }
    return match_answer;
}

Download SteamGridCover(const CoverGame& game, const std::string& key,
                        std::vector<std::uint8_t>& file, std::string& error) {
    std::string json;
    std::vector<SteamGridGame> games;
    const std::string search = SteamGridSearchTitle(game.name);
    if (search.empty()) return Download::Missing;
    if (!SteamGridJson("/api/v2/search/autocomplete/" + url_encode(search), key, json, error))
        return Download::Unanswered;
    if (!parse_steamgrid_search(json, games)) {
        error = "SteamGridDB's search answer was invalid or exceeded its limits.";
        return Download::Unanswered;
    }
    const auto id = match_steamgrid_game(game.name, games);
    if (!id) return Download::Missing;
    json.clear();
    const std::string path = game.banner ? steamgrid_banner_path(id)
        : "/api/v2/grids/game/" + std::to_string(id) + "?dimensions=600x900&mimes=image/png";
    if (!SteamGridJson(path, key, json, error)) return Download::Unanswered;
    std::vector<std::string> urls;
    if (!parse_steamgrid_grids(json, urls, game.banner)) {
        error = "SteamGridDB's cover answer was invalid or exceeded its limits.";
        return Download::Unanswered;
    }
    // A broken first upload need not hide every other grid. Keep the work
    // per game small; the API may return hundreds of alternatives.
    bool unanswered = false;
    for (std::size_t i = 0; i < urls.size() && i < 3; ++i) {
        const auto got = DownloadPng(urls[i], file, error, game.banner, game.wide);  // no key on image requests
        if (got == Download::Found) return got;
        unanswered = unanswered || got == Download::Unanswered;
    }
    return unanswered ? Download::Unanswered : Download::Missing;
}

CoverFetch StoreCover(const CoverGame& game, const std::vector<std::uint8_t>& file,
                      const char* source, std::string& error) {
    if (!ReplacePictureFile(CoverPath(game.id), file.data(), file.size())) {
        error = "The emulator cover could not be saved to the SD card.";
        return CoverFetch::Failed;
    }
    logf("Emulator %s: saved %s from %s as a %d by %d picture.\n", game.banner ? "banners" : "covers",
         game.name.c_str(), source, game.banner ? kEmulatorBannerWidth : kCoverWidth,
         game.banner ? kEmulatorBannerHeight : kCoverHeight);
    return CoverFetch::Stored;
}

}  // namespace

void ConfigureEmulatorCovers(const EmulatorCatalog& catalog) {
    if (g_gamesLock == LWP_MUTEX_NULL) LWP_MutexInit(&g_gamesLock, false);
    std::vector<CoverGame> ready;
    if (catalog.games.size() > 2048 || !try_reserve(ready, catalog.games.size())) return;
    for (const auto& game : catalog.games) {
        if (game.emulator >= catalog.addons.size() || !emulator_cover_id(game.key)) continue;
        const auto& file = catalog.addons[game.emulator].file;
        ready.push_back({game.key, game.name, file.system, file.covers,
                         game.path.substr(game.path.find_last_of('/') + 1), file.wiiflow_covers,
                         Settings().online && Settings().emulator_covers, Settings().steamgrid_covers});
    }
    LWP_MutexLock(g_gamesLock);
    g_games.swap(ready);
    LWP_MutexUnlock(g_gamesLock);
    g_showDownloaded.store(Settings().emulator_covers);
}

bool EmulatorDownloadedCoversAllowed() { return g_showDownloaded.load(); }

bool SteamGridKeyFound() {
    std::string key;
    return ReadSteamGridKey(key);
}

std::string SteamGridKeySuffix() {
    std::string key;
    return ReadSteamGridKey(key) ? key.substr(key.size() - 4) : "";
}

bool SaveSteamGridKey(const std::string& key) {
    if (!steamgrid_key_valid(key)) return false;
    CardWriteHold hold;
    mkdir("sd:/riftwii", 0777);
    const std::string text = key + "\n";
    return ReplacePictureFile("sd:/riftwii/steamgriddb.txt", text.data(), text.size());
}

bool ClearSteamGridKey() {
    CardWriteHold hold;
    bool ok = true;
    for (const char* path : {"sd:/riftwii/steamgriddb.txt", "sd:/riftwii/steamgriddb.txt.part",
                             "sd:/riftwii/steamgriddb.txt.bak", "sd:/riftwii/steamgriddb.txt.old"}) {
        if (std::remove(path) != 0 && errno != ENOENT) ok = false;
    }
    return ok;
}

bool EmulatorCoverWanted(const std::string& id) {
    CoverGame game;
    if (!FindGame(id, game) || !Settings().online || !Settings().emulator_covers) return false;
    if (ArtFileThere(CoverPath(id))) return false;
    return SourceDue(game, Settings().steamgrid_covers);
}

EmulatorCoverAsk AskEmulatorCover(const std::string& id, bool steamgrid_key) {
    CoverGame game;
    if (!FindGame(id, game) || !Settings().online || !Settings().emulator_covers) return EmulatorCoverAsk::No;
    if (ArtFileThere(CoverPath(id))) return EmulatorCoverAsk::No;
    bool noted = false;
    if (!game.covers.empty()) {
        if (!ArtFileThere(MissPath(id, EmulatorArtMissSource::Libretro))) return EmulatorCoverAsk::Wanted;
        noted = true;
    }
    if (steamgrid_key) {
        if (!ArtFileThere(MissPath(id, EmulatorArtMissSource::SteamGrid))) return EmulatorCoverAsk::Wanted;
        noted = true;
    }
    return noted ? EmulatorCoverAsk::CheckNotes : EmulatorCoverAsk::No;
}

bool StartEmulatorNoteCheck(const std::vector<std::string>& ids) {
    if (ids.empty() || g_noteCheck.pending || NetBackgroundBusy()) return false;
    g_noteCheck.ids = ids;
    g_noteCheck.due.clear();
    g_noteCheck.due.reserve(ids.size());
    g_noteCheck.pending = NetRunInBackground(RunNoteCheck, false, false);
    return g_noteCheck.pending;
}

bool TakeEmulatorNoteCheck(std::vector<std::string>& due) {
    if (!g_noteCheck.pending || NetBackgroundBusy()) return false;
    NetWaitForBackground();
    due = std::move(g_noteCheck.due);
    g_noteCheck = NoteCheck{};
    return true;
}

void ForgetEmulatorCoverMiss(const std::string& id) {
    if (!emulator_cover_id(id) && !emulator_banner_id(id)) return;
    // "Download missing covers" comes here for every game listed, most of
    // them without a note: inside its ArtFolderLook those cost nothing.
    for (const auto source : {EmulatorArtMissSource::Libretro, EmulatorArtMissSource::SteamGrid}) {
        const std::string path = MissPath(id, source);
        if (ArtFileThere(path)) std::remove(path.c_str());
    }
}

bool ReadEmulatorLocalCover(const std::string& id, std::vector<std::uint8_t>& file) {
    // The scan owns both drives' volume state until its last part is ready.
    if (!DriveScanDone()) return false;
    CoverGame game;
    return FindGame(id, game) && LocalCover(game, file);
}

namespace {
// Whether usb:/riftwii/covers is there, per mount of the drive: without it,
// no PNG is looked up there game by game (each lookup holds the USB lock).
// (mount generation << 2) | 1 absent, 2 there; 0 not known yet. Two threads
// working it out at once reach the same answer.
std::atomic<std::uint32_t> g_usbCoversFolder{0};
// The largest side the cover reader takes (DecodePngRgba, covers.cpp).
constexpr std::uint32_t kOwnCoverMaxSide = 1024;

bool UsbCoversFolderThere() {
    if (!DriveScanDone()) return false;  // the scan owns the drive until its last part
    const std::uint32_t generation = static_cast<std::uint32_t>(usb_mount_generation()) & 0x3FFFFFFFu;
    const std::uint32_t known = g_usbCoversFolder.load();
    if (known != 0 && (known >> 2) == generation) return (known & 3u) == 2u;
    std::vector<VolumeEntry> entries;
    const bool there = list_usb_folder("usb:/riftwii/covers", entries, nullptr);
    g_usbCoversFolder.store((generation << 2) | (there ? 2u : 1u));
    return there;
}
}  // namespace

void ForgetUsbCoversFolder() { g_usbCoversFolder.store(0); }

bool ReadLoaderCover(const std::string& name, std::vector<std::uint8_t>& file) {
    for (const std::string& relative : loader_cover_paths(name)) {
        std::vector<std::string> roots{"sd:/"};
        if (DriveScanDone()) {
            const auto usb = usb_volume_roots();
            roots.insert(roots.end(), usb.begin(), usb.end());
        }
        for (const std::string& root : roots) {
            std::vector<std::uint8_t> png;
            const bool full_box = relative.find("/full/") != std::string::npos ||
                                  relative.find("/boxcovers/") != std::string::npos;
            if (ReadPng(root + relative.substr(1), png) && MakeCover(png, file, false, false, full_box)) return true;
        }
    }
    return false;
}

bool OwnCoverLooksReadable(const std::string& name) {
    if (!emulator_art_component(name + ".png")) return false;
    const std::string relative = "/riftwii/covers/" + name + ".png";
    std::uint8_t head[kPngHeaderBytes];
    // As ReadOwnCover: the card first, then the USB drive.
    struct stat info {};
    const std::string sd = "sd:" + relative;
    if (lstat(sd.c_str(), &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0 &&
        static_cast<std::uint64_t>(info.st_size) <= kEmulatorCoverMax) {
        FILE* f = std::fopen(sd.c_str(), "rb");
        const bool read = f && std::fread(head, 1, sizeof(head), f) == sizeof(head);
        if (f) std::fclose(f);
        if (read && png_header_plausible(head, sizeof(head), kOwnCoverMaxSide)) return true;
    }
    std::uint64_t bytes = 0;
    return UsbCoversFolderThere() && read_usb_range("usb:" + relative, 0, nullptr, 0, bytes) && bytes > 0 &&
           bytes <= kEmulatorCoverMax && read_usb_range("usb:" + relative, 0, head, sizeof(head), bytes) &&
           png_header_plausible(head, sizeof(head), kOwnCoverMaxSide);
}

bool ReadOwnCover(const std::string& name, std::vector<std::uint8_t>& file) {
    if (!emulator_art_component(name + ".png")) return false;
    const std::string relative = "/riftwii/covers/" + name + ".png";
    for (const char* device : {"sd:", "usb:"}) {
        // The scan owns the USB drive's volume state until its last part.
        if (device[0] == 'u' && !UsbCoversFolderThere()) continue;
        std::vector<std::uint8_t> png;
        if (ReadPng(device + relative, png) && MakeCover(png, file)) return true;
    }
    return false;
}

bool OwnCoverThere(const std::string& name) {
    if (!emulator_art_component(name + ".png")) return false;
    const std::string relative = "/riftwii/covers/" + name + ".png";
    // Most games have no cover of the player's own: inside Home's
    // ArtFolderLook the folder's listing says so without a walk of it.
    struct stat info {};
    if (ArtFileStat("sd:" + relative, info) && S_ISREG(info.st_mode) && info.st_size > 0) return true;
    std::uint64_t bytes = 0;
    return UsbCoversFolderThere() && read_usb_range("usb:" + relative, 0, nullptr, 0, bytes) && bytes > 0;
}

bool ReadEmulatorBanner(const std::string& key, std::vector<std::uint8_t>& file) {
    if (!emulator_banner_id(key) || !DriveScanDone()) return false;
    CoverGame game;
    if (!FindGame(key, game)) return false;
    if (LocalCover(game, file)) return true;
    const auto read_cache = [&](const std::string& path, std::size_t size, bool banner) {
        FILE* input = std::fopen(path.c_str(), "rb");
        if (!input) return false;
        bool ok = try_resize(file, size) && std::fread(file.data(), 1, size, input) == size;
        ok = ok && (banner ? emulator_banner_header_valid(file.data()) : cover_header_valid(file.data()));
        std::fclose(input);
        return ok;
    };
    if (EmulatorDownloadedCoversAllowed() && read_cache(CoverPath(key), kEmulatorBannerFileSize, true)) return true;
    game.banner = false;
    game.id = emulator_banner_game_id(key);
    // Crop a local cover straight from its original pixels, avoiding an
    // unnecessary shrink to 80 pixels and enlargement back to 128.
    if (LocalCover(game, file, true)) return true;
    if (!EmulatorDownloadedCoversAllowed() || !read_cache(CoverPath(game.id), kCoverFileSize, false)) return false;
    file = emulator_banner_from_cover(file.data() + kCoverHeaderSize, game.wide);
    return file.size() == kEmulatorBannerFileSize;
}

CoverFetch FetchEmulatorCover(const std::string& id, std::string& error) {
    CoverGame game;
    if (!FindGame(id, game)) return CoverFetch::NotFound;
    // Requests can outlive the menu's queue check. The worker must check
    // the persistent cache too, before any index, API or image request.
    if (SavedCoverThere(id)) return CoverFetch::Stored;
    mkdir("sd:/riftwii", 0777);
    mkdir("sd:/riftwii/covers", 0777);
    mkdir("sd:/riftwii/covers/emulators", 0777);
    mkdir("sd:/riftwii/banners", 0777);
    mkdir("sd:/riftwii/banners/emulators", 0777);
    std::vector<std::uint8_t> file;
    if (LocalCover(game, file)) {
        // The player's own banner PNG is read straight from its folder
        // (ReadEmulatorBanner) and must not enter the automatic cache, or
        // Back to automatic would keep showing it after the PNG is removed.
        if (game.banner) {
            logf("Emulator banners: %s uses the player's own picture.\n", game.name.c_str());
            return CoverFetch::Stored;
        }
        return StoreCover(game, file, "the card", error);
    }
    if (game.banner) logf("Emulator banners: no readable local picture was found for %s.\n", game.name.c_str());
    if (!game.downloads) return CoverFetch::NotFound;
    if (!game.covers.empty() && !MissFresh(id, EmulatorArtMissSource::Libretro, game.covers)) {
        if (game.banner) logf("Emulator banners: looking for %s's title picture on libretro.\n", game.name.c_str());
        const char* source = "libretro";
        const auto got = LibretroCover(game, file, error, source);
        if (got == Download::Found) return StoreCover(game, file, source, error);
        // A service failure is not a miss and does not authorize a fallback
        // request. Try it again after the usual download retry.
        if (got == Download::Unanswered) return CoverFetch::NoAnswer;
        if (game.banner) logf("Emulator banners: libretro has no title picture for %s; trying the next source.\n", game.name.c_str());
        if (!RememberMiss(id, EmulatorArtMissSource::Libretro, game.covers, error)) return CoverFetch::Failed;
    }
    std::string key;
    if (game.steamgrid && ReadSteamGridKey(key) && !MissFresh(id, EmulatorArtMissSource::SteamGrid, digest_key(key))) {
        if (game.banner) logf("Emulator banners: looking for %s's wide picture on SteamGridDB.\n", game.name.c_str());
        const auto got = SteamGridCover(game, key, file, error);
        if (got == Download::Found) return StoreCover(game, file, "SteamGridDB", error);
        if (got == Download::Unanswered) return CoverFetch::NoAnswer;
        if (game.banner) logf("Emulator banners: SteamGridDB has no wide picture for %s; keeping its cover if available.\n", game.name.c_str());
        if (!RememberMiss(id, EmulatorArtMissSource::SteamGrid, digest_key(key), error)) return CoverFetch::Failed;
    }
    logf("Emulator %s: no matching picture was found for %s; checked sources will be tried again in a week.\n",
         game.banner ? "banners" : "covers", game.name.c_str());
    return CoverFetch::NotFound;
}

}  // namespace riftwii::wii

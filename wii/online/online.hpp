// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "riftwii/cheats.hpp"
#include "riftwii/http.hpp"

// What RiftWii fetches from the internet when the Wii is online and the
// "Download names and cheats" setting is on, over plain HTTP
// (riftwii/http.hpp):
//   - game names from GameTDB, in the menu's language, to
//     sd:/riftwii/titles-<lang>.txt (checked at most once a week);
//   - a game's cheats from the GeckoCodes archive (RiiConnect24), to
//     sd:/riftwii/cheats/<ID>.txt, a text file anyone can edit.
namespace riftwii::wii {

constexpr const char* kCheatDir = "sd:/riftwii/cheats";

// Bytes received so far (headers included), called as they come in.
using HttpProgress = std::function<void(std::size_t received)>;

// Whether `url` is there, asked with HEAD: true for a 200, no body read and
// no redirect followed. `error` says what else came back.
bool HttpExists(const std::string& url, std::string& error, int timeout_ms = 10000);

// One GET (http:// or https://), following up to three redirects that
// `redirects` allows (riftwii/http.hpp's HttpRedirects). A redirect it does
// not allow fails as an answer does ("<host> answered 301 ..."). `body`
// holds at most `max_bytes`.
bool HttpGet(const std::string& url, std::vector<std::uint8_t>& body, std::string& error,
             std::size_t max_bytes = 8u << 20, int timeout_ms = 15000, const HttpProgress& progress = nullptr,
             HttpRedirects redirects = HttpRedirects::Follow);

// Authenticated requests are pinned to SteamGridDB's HTTPS API. No redirect
// is followed, and the key is never part of a URL or an error message.
bool HttpSteamGridGet(const std::string& path, const std::string& key,
                      std::vector<std::uint8_t>& body, std::string& error);

// One POST of `body`, no redirects. True when the server answered at
// all: `status` and `answer` (its body, at most 64 KiB) are what it said.
bool HttpPost(const std::string& url, const std::string& content_type, const std::string& body, int& status,
              std::string& answer, std::string& error, int timeout_ms = 30000);

// sd:/riftwii/titles-<lang>.txt, where the game names are kept.
std::string TitlesPath(const std::string& lang);
// Fetches the names when the file is missing or older than a week
// (`force`: always). False with `error` when it could not.
bool UpdateTitles(const std::string& lang, bool force, std::string& error);

// The newest RiftWii release on GitHub (a tag such as "v2.0.1-beta"),
// asked every time. sd:/riftwii/update.txt keeps the last answer, which
// stands in when GitHub cannot be reached (not with `force`). `newer`
// says whether it is newer than this build.
bool CheckForUpdate(bool force, std::string& latest, bool& newer, std::string& error);
// Called once after the SD card/settings are ready, before fonts and art.
// Holds the installed release's pending pack in freeable MEM2. A failed
// reservation skips the background pack for this start.
void ReserveUpdatePacks();
// After the network job has ended, when leaving the menu or skipping packs.
// A running pack job owns the block until it ends and is left alone here.
void ReleaseUpdatePacks();
// The check at start, on a thread of its own (NetRunInBackground) so the
// menu answers while the network comes up. TakeUpdateCheck is true once,
// when it has finished, with what CheckForUpdate said.
void StartUpdateCheck();
bool TakeUpdateCheck(bool& ok, std::string& latest, bool& newer, std::string& error);
// The download of the update pack (themes, channel installer) that
// follows the first start after an in-app update: running (a launch then
// stops it, NetCancelBackground), and, on Home's thread, the player's theme
// moved off one the pack retired.
bool UpdatePacksBusy();
void TakeUpdatePacks();

// After an in-app update, until this version's riftwii-apps.pack has
// been written (the channel installer in sd:/apps/riftwii_channel): the
// installer there is still the old version's.
bool AppsPackPending();
constexpr const char* kReleasesPage = "github.com/KakarottoCake/Riftwii/releases";

// Whether `latest` was already installed by InstallUpdate (it runs once
// RiftWii is started again).
bool UpdateInstalled(const std::string& latest);
// Downloads the riftwii.dol the last CheckForUpdate found for `latest`,
// checks it (size, GitHub's SHA-256, a valid DOL header) and puts it in
// place of the running boot.dol, keeping the old one as boot.dol.old;
// meta.xml's version follows. A release without a SHA-256 is refused.
// `where` is the file replaced. `progress` is called as each step starts
// and as download bytes arrive.
enum class UpdateStep {
    DownloadingDol,
    CheckingDol,
    DownloadingPlugins,
    CheckingPlugins,
    WritingPlugins,
    WritingDol,
};
struct UpdateProgress {
    UpdateStep step = UpdateStep::DownloadingDol;
    // The whole update, 0 to 1 (downloads by bytes, then a step each).
    double share = 0;
    // Bytes of this step's file so far and in all (0 when not known).
    std::uint64_t received = 0;
    std::uint64_t total = 0;
};
bool InstallUpdate(const std::string& latest, std::string& where, std::string& error,
                   const std::function<void(const UpdateProgress&)>& progress = nullptr);

// Card writes RiftWii must not be stopped in the middle of (the update's
// swap): while one runs, the GUI thread holds back the power button and
// any exit until it has finished. Taken on the menu thread.
class CardWriteHold {
public:
    CardWriteHold();
    ~CardWriteHold();
    CardWriteHold(const CardWriteHold&) = delete;
    CardWriteHold& operator=(const CardWriteHold&) = delete;
};
bool CardWritesBusy();
// The way out, for the power button and the menu's watchdog: false while a
// hold is out, else true, and from then on CardWritesClosed. Work that can
// wait for the next start takes its hold first and then asks
// CardWritesClosed: either it sees the exit, or the exit waits for it. (A
// CardWritesBusy check alone let it start during the exit's fade.)
bool CloseCardWrites();
bool CardWritesClosed();
// The player turned down `latest` at start (Not now, twice). Logged to the
// session now, and to boot.log by LogDeclinedUpdate at a launch, so a bug
// report shows the version that might already fix it was declined.
void NoteUpdateDeclined(const std::string& latest);
void LogDeclinedUpdate();

struct NetworkTest {
    bool online = false;
    unsigned ms = 0;
    std::string error;
};
// Shares the download worker so the menu keeps responding during DNS and IOS startup.
bool StartNetworkTest();
bool TakeNetworkTest(NetworkTest& result);

// sd:/riftwii/cheats/<ID>.txt.
std::string CheatPath(const std::string& game_id);
// Bounded, sorted text sources on SD and mounted USB, main file first.
std::vector<std::string> GameCheatSources(const std::string& game_id);
// The file a launch uses for `saved` (resolve_cheat_source); `log` says
// when the chosen file is gone, off for a page that only counts picks.
std::string GameCheatPath(const std::string& game_id, const std::string& saved = {}, bool log = true);
bool ReadGameCheatText(const std::string& path, std::string& text);
// `written` (when given) is set when the text reached the drive even
// though the call failed: on USB, only reading the drive again did.
bool SaveGameCheatText(const std::string& path, const std::string& text, std::string& error,
                       bool* written = nullptr);
// The note beside the cheat file that says its codes came from GameHacking.org
// (riftwii/ghcheats.hpp), and whether it is there and valid.
std::string CheatSourcePath(const std::string& game_id);
bool CheatsFromGameHacking(const std::string& game_id, const std::string& path);

// Adds <ahb_access/> to the meta.xml next to this boot.dol when it lacks
// it (an update through the menu replaces only boot.dol): the Homebrew
// Channel starts RiftWii with hardware access from the next start on, for
// a pack's Homebrew Channel app to inherit. Best effort, logged.
void EnsureMetaAhbAccess();

// The boot.dol this run came from, as an sd:/ path (the Homebrew Channel's
// argv[0], else sd:/apps/riftwii/boot.dol when it exists); empty when it is
// not a file on the SD card. The CTGP-R launch points CTGP's way back to
// its channel at it.
std::string SelfDolPath();
// Fetches the game's cheats into the file, keeping the player's own (cheats
// added by hand, values filled in). The archive answers with an empty
// page for a game it has no cheats for: `error` says so. When it has none,
// or does not answer, GameHacking.org's archive stands in (ghfallback.hpp).
// `enabled`: the cheats the player has turned on for it, whose code a
// download does not change (riftwii/cheats.hpp, merge_cheat_text).
// `source`, when given, is where the file came from.
enum class CheatSource { Archive, GameHacking };
bool DownloadCheats(const std::string& game_id, std::string& error, const std::set<std::string>& enabled = {},
                    CheatSource* source = nullptr);
// A GameCube game's animated banner, made by the community and hosted by
// RiiConnect24 (also a custom Wii game's own banner, asked for by its full
// ID only), asked for by its full ID and then, for a regional copy of
// a game (`regional_fallback`, riftwii/gcbanner.hpp's
// gc_banner_regional_copy), by its first three letters. No redirect is
// followed: one counts as the server having none. Found: `bytes` holds a
// banner that passed check_gc_banner_download. None: the server has none,
// or sent something that is not a whole banner (`error` says which).
// Failed: the server could not be reached or did not answer in time.
enum class BannerDownload { Found, None, Failed };
BannerDownload DownloadGameCubeBanner(const std::string& game_id, bool regional_fallback,
                                      std::vector<std::uint8_t>& bytes, std::string& error);
// The placeholders (X, Y...) of cheat `name` in the game's cheat file,
// with their values when they are filled in. Empty when none. `revision`
// is the disc's, for a file with a section per release.
std::vector<CheatField> CheatFields(const std::string& path, const std::string& name, int revision);
// Fills them in, in the file (riftwii/cheats.hpp fill_cheat_values).
bool FillCheatValues(const std::string& path, const std::string& name, const std::vector<CheatField>& fields,
                     int revision, std::string& error);

}  // namespace riftwii::wii

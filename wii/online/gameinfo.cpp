// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gameinfo.hpp"

#include <sys/stat.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <vector>

#include "httpmem.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/saveinflate.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii::wii {
namespace {

// FALLBACK: English where a text has no translation. WIIWARE: WiiWare,
// Virtual Console and the homebrew apps (<type>Homebrew</type>, the
// Homebrew view's covers); without it GameTDB sends the discs only, and no
// app ever matched. GAMECUBE: the GameCube games, which RiftWii starts too.
// Over https: a forged database would mark games custom (Home's Mods view).
// GameTDB's chain ends at ISRG Root X1, in tlsroots.c; its http address only
// redirects here.
constexpr const char* kWiitdbUrl = "https://www.gametdb.com/wiitdb.zip?FALLBACK=TRUE&WIIWARE=1&GAMECUBE=1&LANG=";
// In one language the database is about 3.3 MB packed and 18 MB of XML
// (2026); room to grow, and a stop for anything that unpacks without end.
constexpr std::size_t kMaxZip = 24u << 20;
constexpr std::uint64_t kMaxXml = 160ull << 20;
constexpr std::size_t kProgressBytes = 64u << 10;

// Other loaders keep the same database here; read when RiftWii has none.
const char* const kOtherDatabases[] = {
    "sd:/apps/usbloader_gx/wiitdb.xml", "sd:/wiitdb.xml", "sd:/config/wiitdb.xml", "sd:/usb-loader/wiitdb.xml",
};

// Not per language: the file keeps every language's title of each app.
constexpr const char* kHomebrewTitlesPath = "sd:/riftwii/homebrew-titles.txt";
// GameTDB's mods of the player's games (riftwii/modcover.hpp), for the mod
// tiles' own covers; English titles, so not per language either.
constexpr const char* kModTitlesPath = "sd:/riftwii/mod-titles.txt";
unsigned g_mod_titles_written = 0;
// The database read for this card's list this session, written or not
// (cleared by ForgetGameInfo, a card swap): the list's state is then no
// reason to read the database again. A card that can't be written (full,
// locked) would otherwise have every Home visit read it again.
bool g_mod_titles_read_here = false;
// This card's list found readable this session (once, not on every visit).
bool g_mod_titles_checked_here = false;
// The games' prefixes the list on the card was read for ("# for:"), once
// known this session: a wanted game outside them reads the database again.
std::set<std::string> g_mod_titles_for;
bool g_mod_titles_for_known = false;
// The whole database's download, in place of an older RiftWii's discs-only
// one, failed this session (GameTDB or the network down): not tried again
// on every visit to Home, which keeps reading the old one meanwhile. A new
// session or another card tries again; so does the About page's Download.
bool g_full_download_failed = false;
// Read from the database this session already (and the file written), for
// the same reason as Cache::read_now; or stopped by the player.
bool g_homebrew_read_now = false;
// Reads that failed this session (a scan or the file's write): tried again
// when the view is opened, but not every time on a card that keeps failing.
unsigned g_homebrew_failed = 0;
constexpr unsigned kMaxHomebrewTries = 3;
unsigned g_homebrew_written = 0;
// The list file last found usable, by its size and time, so it is read
// to check once and not on every visit to the Homebrew view.
off_t g_homebrew_checked_size = -1;
std::time_t g_homebrew_checked_time = 0;

std::string CachePath(const std::string& lang) { return "sd:/riftwii/gameinfo-" + lang + ".txt"; }
// Named apart from the discs-only database older RiftWiis downloaded
// (wiitdb-EN.zip), so a card with only that one gets the whole database:
// the old file is read until the new one is downloaded, then removed.
std::string ZipPath(const std::string& lang) { return "sd:/riftwii/wiitdb-all-" + lang + ".zip"; }
std::string DiscsOnlyZipPath(const std::string& lang) { return "sd:/riftwii/wiitdb-" + lang + ".zip"; }
std::string MenuLocale() { return gametdb_locale(MenuLanguage()); }

bool Stat(const char* path, struct stat& st) { return stat(path, &st) == 0 && st.st_size > 0; }

// The cache as read into memory once a session (per menu language).
struct Cache {
    bool loaded = false;
    std::string lang;
    std::map<std::string, GameInfo> games;
    std::set<std::string> not_listed;  // looked for, and not in the database
    std::time_t written = 0;           // the cache file's time
    // Read from the database this session: not again because the
    // database's time is ahead of the cache's (a clock set wrong).
    bool read_now = false;
};
Cache g_cache;

constexpr const char* kNotListedLine = "# not listed: ";

void LoadCache(const std::string& lang) {
    if (g_cache.loaded && g_cache.lang == lang) return;
    g_cache = Cache();
    g_cache.loaded = true;
    g_cache.lang = lang;
    const std::string path = CachePath(lang);
    struct stat st;
    if (!Stat(path.c_str(), st) || st.st_size > (4 << 20)) return;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return;
    std::string text;
    if (!try_resize(text, static_cast<std::size_t>(st.st_size))) {
        std::fclose(f);
        logf("Game details: no room to read the saved details; they are left on the card.\n");
        g_cache.loaded = false;  // a later call reads them again
        return;
    }
    const std::size_t got = std::fread(&text[0], 1, text.size(), f);
    std::fclose(f);
    text.resize(got);
    parse_game_infos(text, g_cache.games);
    // Likewise one from before the games' case colours were kept: Home's
    // boxes would all stand in the console's plain case.
    const bool has_case_colours = game_infos_have_case_colours(text);
    // The games looked for and not found, on one line of their own.
    const std::size_t at = text.find(kNotListedLine);
    if (at != std::string::npos) {
        const std::size_t start = at + std::char_traits<char>::length(kNotListedLine);
        const std::size_t end = text.find('\n', start);
        WordReader ids(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        std::string id;
        while (ids.next(id) && g_cache.not_listed.size() < 4096) g_cache.not_listed.insert(id);
    }
    g_cache.written = has_case_colours ? st.st_mtime : 0;
}

bool SaveCache() {
    std::string text = serialize_game_infos(g_cache.games);
    if (!g_cache.not_listed.empty()) {
        text += kNotListedLine;
        for (const std::string& id : g_cache.not_listed) text += id + " ";
        text += "\n";
    }
    const std::string path = CachePath(g_cache.lang);
    const std::string temp = path + ".part";
    FILE* f = std::fopen(temp.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    std::fclose(f);
    std::remove(path.c_str());
    if (!ok || std::rename(temp.c_str(), path.c_str()) != 0) {
        std::remove(temp.c_str());
        return false;
    }
    g_cache.written = std::time(nullptr);
    return true;
}

// `path` made `text`, through a ".part" file: the old file stays until the
// new one is whole.
bool ReplaceListFile(const char* path, const std::string& text) {
    const std::string temp = std::string(path) + ".part";
    FILE* f = std::fopen(temp.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = std::fclose(f) == 0 && ok;
    if (!ok) {
        std::remove(temp.c_str());
        return false;
    }
    // FAT can't rename over a file: the old list is moved aside first and
    // put back if the new one can't take its place, so a failed save never
    // leaves the view with no list at all.
    const std::string backup = std::string(path) + ".backup";
    struct stat st;
    const bool had_old = stat(path, &st) == 0;
    std::remove(backup.c_str());
    if (had_old && std::rename(path, backup.c_str()) != 0) {
        std::remove(temp.c_str());
        return false;
    }
    if (std::rename(temp.c_str(), path) != 0) {
        if (had_old) std::rename(backup.c_str(), path);
        std::remove(temp.c_str());
        return false;
    }
    if (had_old) std::remove(backup.c_str());
    return true;
}

// Written even with no mods found, as the homebrew list is: the file says
// the database was read for them.
bool SaveModTitles(const std::vector<CustomGame>& games, const std::set<std::string>& made_for) {
    g_mod_titles_read_here = true;
    // Known even when the write fails, so a card that can't take it isn't
    // read again and again for the same games.
    g_mod_titles_for = made_for;
    g_mod_titles_for_known = true;
    std::size_t written = 0;
    std::string text = serialize_custom_games(games, &written, made_for);
    // A list cut short (the scan's bound, or the file's) could make a tile's
    // name look like it matches one entry when a dropped one matches too:
    // then no list at all, so no tile gets a mod's cover by a guess.
    const bool cut = games.size() >= kMaxCustomGames || written != games.size();
    if (cut) {
        logf("Mod covers: GameTDB lists more mods of your games than RiftWii keeps (%u); mod tiles keep their games' covers\n",
             static_cast<unsigned>(games.size()));
        text = serialize_custom_games({}, nullptr, made_for);
    }
    if (!ReplaceListFile(kModTitlesPath, text)) {
        // The older list stays, still usable; older than the database, it
        // is made again by the next StartGameInfoRead.
        logf("Mod covers: %s could not be written\n", kModTitlesPath);
        return false;
    }
    ++g_mod_titles_written;
    g_mod_titles_checked_here = true;
    if (!cut)
        logf("Mod covers: %u of GameTDB's mods of your games kept in %s\n", static_cast<unsigned>(games.size()),
             kModTitlesPath);
    return true;
}

// Written even with no apps (a database without homebrew): the file's
// time says the database was read, so it is not read again next session.
// The old file stays until the new one is whole.
bool SaveHomebrewTitles(const std::vector<HomebrewTitle>& titles) {
    std::string text;
    if (!serialize_homebrew_titles(titles, text)) {
        logf("Homebrew: no room in memory for the list of GameTDB's apps\n");
        return false;
    }
    if (!ReplaceListFile(kHomebrewTitlesPath, text)) return false;
    g_homebrew_read_now = true;
    ++g_homebrew_written;
    logf("Homebrew: %u of GameTDB's apps kept in %s, for their covers\n", static_cast<unsigned>(titles.size()),
         kHomebrewTitlesPath);
    return true;
}

using Progress = std::function<bool(double)>;

// The games whose mods go in the mod list: the drives' games (`wanted`)
// and the one looked up, never every game the cache keeps. The cache also
// holds entries a player typed for a tile (any game's, retail or mod),
// and their first four characters would bring another game's mods into
// the list (#618). A tile's chosen entry is read on its own
// (LookUpTypedGameInfo), so it is never `id` here.
std::set<std::string> ModListGames(const std::string& id, const std::set<std::string>& wanted) {
    std::set<std::string> out = wanted;
    out.insert(id);
    return out;
}

bool ScanComplete(const std::string& path, const WiitdbScanner& scanner, std::string& error) {
    if (scanner.complete()) return true;
    error = path + " ends early, before the database's closing tag";
    return false;
}

// Feeds a plain wiitdb.xml to the scanner a piece at a time.
bool ScanXml(const std::string& path, WiitdbScanner& scanner, std::string& error, const Progress& progress) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        error = "cannot open " + path;
        return false;
    }
    struct stat st;
    const double total = Stat(path.c_str(), st) ? static_cast<double>(st.st_size) : 1.0;
    std::vector<char> piece(kProgressBytes);
    std::uint64_t done = 0;
    std::size_t got;
    bool ok = true;
    while ((got = std::fread(piece.data(), 1, piece.size(), f)) > 0) {
        scanner.feed(piece.data(), got);
        done += got;
        // Cut short, the scan has not seen every game: said as a failure,
        // or each game after the cut would be cached as not listed (BUG-10).
        if (done > kMaxXml) {
            error = path + " is larger than a database would be";
            ok = false;
            break;
        }
        if (progress && !progress(static_cast<double>(done) / total)) {
            error = "stopped";
            ok = false;
            break;
        }
    }
    // A read error ends the loop as the file's end does: without this
    // check a part of the database would pass for all of it.
    if (ok && std::ferror(f)) {
        error = "could not read all of " + path;
        ok = false;
    }
    std::fclose(f);
    return ok && ScanComplete(path, scanner, error);
}

// The database is the zip's first entry. Keep scanner results private until
// the complete entry passes its length and CRC checks; FindGameInfo only
// updates the cache after success.
bool ScanZip(const std::string& path, WiitdbScanner& scanner, std::string& error, const Progress& progress) {
    struct stat st;
    FILE* file = Stat(path.c_str(), st) ? std::fopen(path.c_str(), "rb") : nullptr;
    if (!file) {
        error = "cannot open " + path;
        return false;
    }
    const ZipReadAt read = [file](std::uint64_t offset, std::uint8_t* out, std::size_t bytes) {
        return std::fseek(file, static_cast<long>(offset), SEEK_SET) == 0 && std::fread(out, 1, bytes, file) == bytes;
    };
    std::vector<ZipEntry> entries;
    bool ok = false;
    bool stopped = false;
    if (static_cast<std::uint64_t>(st.st_size) > kMaxZip) {
        error = path + " is larger than a database would be";
    } else if (zip_read_directory_at(read, static_cast<std::uint64_t>(st.st_size), entries, error)) {
        const std::uint64_t total = entries.empty() ? 0 : entries[0].unpacked_size;
        std::uint64_t done = 0, reported = 0;
        const auto stop = [&] {
            reported = done;
            stopped = progress && !progress(static_cast<double>(done) / static_cast<double>(total));
            return stopped;
        };
        // The menu draws a frame for each report, so not every piece makes one.
        const ZipSink feed = [&](const std::uint8_t* bytes, std::size_t count) {
            scanner.feed(reinterpret_cast<const char*>(bytes), count);
            done += count;
            return (done - reported < kProgressBytes && done != total) || !stop();
        };
        SaveZipInflater inflater;
        if (total == 0 || total > kMaxXml) error = path + " does not start with a database";
        else ok = !stop() && zip_extract_at(read, entries[0], &inflater, feed, error);
    }
    std::fclose(file);
    if (stopped) error = "stopped";
    return ok && ScanComplete(path, scanner, error);
}

}  // namespace

bool GameInfoSource(std::string& path, std::time_t& written) {
    struct stat st;
    const std::string own = ZipPath(MenuLocale());
    if (Stat(own.c_str(), st)) {
        path = own;
        written = st.st_mtime;
        return true;
    }
    for (const char* other : kOtherDatabases) {
        if (!Stat(other, st)) continue;
        path = other;
        written = st.st_mtime;
        return true;
    }
    const std::string discs_only = DiscsOnlyZipPath(MenuLocale());
    if (Stat(discs_only.c_str(), st)) {
        path = discs_only;
        written = st.st_mtime;
        return true;
    }
    return false;
}

GameInfoResult FindGameInfo(const std::string& id, const std::set<std::string>& wanted, GameInfo& out,
                            std::string& error, const std::function<bool(double done)>& progress) {
    const std::string lang = MenuLocale();
    LoadCache(lang);
    std::string source;
    std::time_t source_time = 0;
    const bool have_source = GameInfoSource(source, source_time);
    const bool stale = have_source && !g_cache.read_now && source_time > g_cache.written;
    if (!stale) {
        const auto found = g_cache.games.find(id);
        if (found != g_cache.games.end()) {
            out = found->second;
            return GameInfoResult::Found;
        }
        if (g_cache.not_listed.count(id)) return GameInfoResult::NotListed;
    }
    if (!have_source) return GameInfoResult::NoDatabase;

    // Read for this game, the others on the drives and those already kept.
    std::set<std::string> ids = wanted;
    ids.insert(id);
    for (const auto& kept : g_cache.games) ids.insert(kept.first);
    ids.insert(g_cache.not_listed.begin(), g_cache.not_listed.end());
    WiitdbScanner scanner(ids, lang, ModListGames(id, wanted));
    const bool zip = source.size() > 4 && source.compare(source.size() - 4, 4, ".zip") == 0;
    logf("Game details: reading %s for %u game(s)\n", source.c_str(), static_cast<unsigned>(ids.size()));
    const bool read = zip ? ScanZip(source, scanner, error, progress) : ScanXml(source, scanner, error, progress);
    if (!read) {
        logf("Game details: %s not read: %s\n", source.c_str(), error.c_str());
        return GameInfoResult::Failed;
    }
    g_cache.games = scanner.games();
    g_cache.read_now = true;
    // The same pass found the homebrew apps: kept for the Homebrew view.
    if (!SaveHomebrewTitles(scanner.homebrew())) logf("Homebrew: %s could not be written\n", kHomebrewTitlesPath);
    // Without the drives' games (a headless start's parental check) the
    // mods found are one game's: the list made for all of them stays.
    if (!wanted.empty()) SaveModTitles(scanner.customs(), custom_prefixes(ModListGames(id, wanted)));
    g_cache.not_listed.clear();
    for (const std::string& wanted_id : ids)
        if (!g_cache.games.count(wanted_id)) g_cache.not_listed.insert(wanted_id);
    logf("Game details: %u game(s) in the database, %u found, %u not listed (%u skipped)\n",
         static_cast<unsigned>(scanner.blocks()), static_cast<unsigned>(g_cache.games.size()),
         static_cast<unsigned>(g_cache.not_listed.size()), static_cast<unsigned>(scanner.skipped()));
    if (!SaveCache()) logf("Game details: %s could not be written\n", CachePath(lang).c_str());
    const auto found = g_cache.games.find(id);
    if (found == g_cache.games.end()) return GameInfoResult::NotListed;
    out = found->second;
    return GameInfoResult::Found;
}

GameInfoResult LookUpTypedGameInfo(const std::string& id, GameInfo& out, std::string& error,
                                   const Progress& progress) {
    const std::string lang = MenuLocale();
    LoadCache(lang);
    std::string source;
    std::time_t source_time = 0;
    const bool have_source = GameInfoSource(source, source_time);
    const bool stale = have_source && !g_cache.read_now && source_time > g_cache.written;
    const auto cached = g_cache.games.find(id);
    // Older caches did not keep titles, and the picker names the tile from
    // it: such an entry is read again when the database is on the card.
    if (!stale && cached != g_cache.games.end() && (!cached->second.title.empty() || !have_source)) {
        out = cached->second;
        return GameInfoResult::Found;
    }
    if (!have_source) return GameInfoResult::NoDatabase;

    // Only this ID, and no game's mods: what the drives' games make (the
    // mod list, the homebrew list, the games not listed) is left alone, so
    // an ID that GameTDB doesn't have can't change it (#618).
    WiitdbScanner scanner({id}, lang, {});
    const bool zip = source.size() > 4 && source.compare(source.size() - 4, 4, ".zip") == 0;
    logf("Game details: reading %s for the typed ID %s\n", source.c_str(), id.c_str());
    const bool read = zip ? ScanZip(source, scanner, error, progress) : ScanXml(source, scanner, error, progress);
    if (!read) {
        logf("Game details: %s not read: %s\n", source.c_str(), error.c_str());
        return GameInfoResult::Failed;
    }
    const auto found = scanner.games().find(id);
    if (found == scanner.games().end()) {
        logf("Game details: GameTDB does not list the typed ID %s\n", id.c_str());
        return GameInfoResult::NotListed;
    }
    // Kept with the other games' details, so the tile's page opens at once.
    // A cache older than the database is only added to in memory: written,
    // it would pass for one made from this database. The next full read
    // writes it, this entry included.
    g_cache.games[id] = found->second;
    if (!stale && !SaveCache()) logf("Game details: %s could not be written\n", CachePath(lang).c_str());
    out = found->second;
    return GameInfoResult::Found;
}

bool PeekGameInfo(const std::string& id, GameInfo& out) {
    LoadCache(MenuLocale());
    const auto found = g_cache.games.find(id);
    if (found == g_cache.games.end()) return false;
    out = found->second;
    return true;
}

bool PeekGameGenres(const std::string& id, std::vector<std::string>& out) {
    LoadCache(MenuLocale());
    const auto found = g_cache.games.find(id);
    if (found == g_cache.games.end()) return false;
    out = found->second.genres;
    return true;
}

bool PeekGameRating(const std::string& id, std::string& system, std::string& rating) {
    LoadCache(MenuLocale());
    const auto found = g_cache.games.find(id);
    if (found == g_cache.games.end()) return false;
    system = found->second.rating_system;
    rating = found->second.rating;
    return true;
}

// Reading the list file: no room for it is the menu's, not the file's
// fault, so it is not a reason to make the list again; a file that can't
// be opened or comes back short (a card error, or the file changed under
// it) is.
enum class ListRead { Ok, NoRoom, Failed };

static ListRead ReadHomebrewTitlesFile(const struct stat& st, std::string& text) {
    if (static_cast<std::uint64_t>(st.st_size) > kMaxHomebrewTitlesBytes) return ListRead::Failed;
    // Its size comes from the card: a checked allocation.
    if (!try_resize(text, static_cast<std::size_t>(st.st_size))) return ListRead::NoRoom;
    FILE* f = std::fopen(kHomebrewTitlesPath, "rb");
    if (!f) return ListRead::Failed;
    const std::size_t got = std::fread(&text[0], 1, text.size(), f);
    std::fclose(f);
    return got == text.size() ? ListRead::Ok : ListRead::Failed;
}

bool LoadHomebrewTitles(std::vector<HomebrewTitle>& out) {
    out.clear();
    struct stat st;
    std::string text;
    if (!Stat(kHomebrewTitlesPath, st) || ReadHomebrewTitlesFile(st, text) != ListRead::Ok) return false;
    // The same test as HomebrewTitlesNeedReading's, so a list it would
    // make again (a bad line among good ones) is not used meanwhile.
    if (!homebrew_titles_usable(text)) return false;
    // A database without homebrew writes the empty list: read, with no apps in it.
    parse_homebrew_titles(text, out);
    return true;
}

unsigned HomebrewTitlesWritten() { return g_homebrew_written; }

bool LoadModTitles(std::vector<CustomGame>& out) {
    out.clear();
    struct stat st;
    if (stat(kModTitlesPath, &st) != 0 || static_cast<std::uint64_t>(st.st_size) > kMaxCustomGamesBytes) return false;
    std::string text;
    // Its size comes from the card: a checked allocation.
    if (!try_resize(text, static_cast<std::size_t>(st.st_size))) return false;
    FILE* f = std::fopen(kModTitlesPath, "rb");
    if (!f) return false;
    const std::size_t got = text.empty() ? 0 : std::fread(&text[0], 1, text.size(), f);
    std::fclose(f);
    if (got != text.size()) return false;
    // A damaged line: the list is made again from the database rather than
    // matched with a mod missing (#394).
    bool damaged = false;
    out = parse_custom_games(text, &damaged);
    if (damaged) out.clear();
    return !damaged;
}

unsigned ModTitlesWritten() { return g_mod_titles_written; }

bool HomebrewTitlesNeedReading() {
    if (g_homebrew_read_now || g_homebrew_failed >= kMaxHomebrewTries) return false;
    std::string source;
    std::time_t source_time = 0;
    if (!GameInfoSource(source, source_time)) return false;
    struct stat st;
    if (!Stat(kHomebrewTitlesPath, st)) return true;
    // A list too big to load (an older RiftWii's, or a damaged one) is
    // made again, however new it is.
    if (static_cast<std::uint64_t>(st.st_size) > kMaxHomebrewTitlesBytes) return true;
    if (source_time > st.st_mtime) return true;
    // So is one that is new enough but damaged: it would never load, and
    // its time would keep it from being made again.
    if (st.st_size == g_homebrew_checked_size && st.st_mtime == g_homebrew_checked_time) return false;
    std::string text;
    const ListRead read = ReadHomebrewTitlesFile(st, text);
    if (read == ListRead::NoRoom) return false;  // no room to check now: as before
    if (read == ListRead::Failed) {
        logf("Homebrew: %s could not be read in full; it is made again from the game database\n",
             kHomebrewTitlesPath);
        return true;
    }
    if (!homebrew_titles_usable(text)) {
        logf("Homebrew: %s is damaged; it is made again from the game database\n", kHomebrewTitlesPath);
        return true;
    }
    g_homebrew_checked_size = st.st_size;
    g_homebrew_checked_time = st.st_mtime;
    return false;
}

void ForgetHomebrewTitlesRead() {
    g_homebrew_read_now = false;
    g_homebrew_failed = 0;
    g_homebrew_checked_size = -1;
    g_homebrew_checked_time = 0;
}

bool ReadHomebrewTitles(std::string& error, const std::function<bool(double done)>& progress) {
    std::string source;
    std::time_t source_time = 0;
    if (!GameInfoSource(source, source_time)) {
        error = "there is no game database on the SD card";
        return false;
    }
    // No game wanted: only the homebrew apps the scanner keeps anyway.
    WiitdbScanner scanner({}, MenuLocale());
    const bool zip = source.size() > 4 && source.compare(source.size() - 4, 4, ".zip") == 0;
    logf("Homebrew: reading %s for GameTDB's homebrew apps\n", source.c_str());
    const bool read = zip ? ScanZip(source, scanner, error, progress) : ScanXml(source, scanner, error, progress);
    if (!read) {
        logf("Homebrew: %s not read: %s\n", source.c_str(), error.c_str());
        // Stopped by the player: asked again next session, not every time
        // the view is opened. Any other failure is tried again.
        if (error == "stopped")
            g_homebrew_read_now = true;
        else
            ++g_homebrew_failed;
        return false;
    }
    if (!SaveHomebrewTitles(scanner.homebrew())) {
        ++g_homebrew_failed;
        error = std::string("could not write ") + kHomebrewTitlesPath + " (card full?)";
        logf("Homebrew: %s\n", error.c_str());
        return false;
    }
    return true;
}

namespace {

// Downloads the database in `lang` to the card; the cache is left alone,
// so this may run on the network's background thread. The download is read
// in full (lengths, CRC, the closing tag) before it takes the place of the
// database on the card, so a damaged one never does, nor removes the older
// discs-only one. `scanner`, when given, is that read's: the caller then
// has the database's games without reading it again.
bool DownloadDatabase(const std::string& lang, std::string& error,
                      const std::function<void(std::size_t received)>& received,
                      WiitdbScanner* scanner = nullptr, const Progress& checking = nullptr) {
    const std::string path = ZipPath(lang);
    const std::string temp = path + ".part";
    // Straight to the card as it arrives: a few MB held whole in memory
    // ran a menu with hundreds of games out of it (2611-198, 351 games).
    mkdir("sd:/riftwii", 0777);
    FileDownload got;
    if (!HttpDownloadToFile(kWiitdbUrl + lang, temp, kMaxZip, got, error, 30000, received)) {
        logf("Game details: download failed: %s\n", error.c_str());
        return false;
    }
    if (got.length < (256u << 10)) {
        std::remove(temp.c_str());
        error = "GameTDB sent something that is not its database";
        logf("Game details: %s (%u bytes)\n", error.c_str(), static_cast<unsigned>(got.length));
        return false;
    }
    WiitdbScanner own({}, lang);
    if (!ScanZip(temp, scanner ? *scanner : own, error, checking)) {
        std::remove(temp.c_str());
        if (error != "stopped") {
            logf("Game details: the downloaded database is damaged (%s); it is not kept\n", error.c_str());
            error = "GameTDB's database arrived damaged: " + error;
        }
        return false;
    }
    std::remove(path.c_str());
    if (std::rename(temp.c_str(), path.c_str()) != 0) {
        std::remove(temp.c_str());
        error = "could not write " + path + " (card full?)";
        logf("Game details: %s\n", error.c_str());
        return false;
    }
    logf("Game details: %u bytes of GameTDB's database saved to %s\n", static_cast<unsigned>(got.length), path.c_str());
    // An older RiftWii's database, without the homebrew apps: not needed now.
    if (std::remove(DiscsOnlyZipPath(lang).c_str()) == 0)
        logf("Game details: removed the older discs-only database %s\n", DiscsOnlyZipPath(lang).c_str());
    return true;
}

// The read on the network's background thread (StartGameInfoRead): set up
// on the menu's thread, written by the job only while it runs, and taken
// on the menu's thread once it has ended. g_read_done says so on its own,
// so the answer is taken even when another job holds the thread by then
// (a cover download started the same turn).
std::atomic<bool> g_read_done{false};
struct BackgroundRead {
    bool started = false;
    std::string lang;
    std::string source;  // empty: download the database first
    // Read when that download fails: an older RiftWii's discs-only database.
    std::string fallback;
    bool download_failed = false;  // and so it was
    std::set<std::string> ids;
    std::set<std::string> mod_games;  // the drives' games: whose mods the list keeps
    bool ok = false;
    std::string error;
    std::map<std::string, GameInfo> games;
    std::vector<HomebrewTitle> homebrew;
    std::vector<CustomGame> customs;
};
BackgroundRead g_read;

void ReadInBackground() {
    // The SD card taken out, or RiftWii left: the read stops (as "stopped")
    // instead of holding the card for the seconds the rest would take.
    const Progress go_on = [](double) { return !NetCancelRequested(); };
    std::optional<WiitdbScanner> scanner;
    scanner.emplace(g_read.ids, g_read.lang, g_read.mod_games);
    bool read = false;
    if (g_read.source.empty()) {
        // A cancelled job's download fails within a tenth of a second.
        // Checking the download is also the read of it.
        if (DownloadDatabase(g_read.lang, g_read.error, nullptr, &*scanner, go_on)) {
            g_read.source = ZipPath(g_read.lang);
            read = true;
        } else if (!g_read.fallback.empty() && !NetCancelRequested()) {
            // Not tried again this session (StartGameInfoRead).
            g_read.download_failed = true;
            logf("Game details: reading %s meanwhile\n", g_read.fallback.c_str());
            g_read.source = g_read.fallback;
            g_read.error.clear();
            scanner.emplace(g_read.ids, g_read.lang, g_read.mod_games);  // the failed check's games left out
        } else {
            return;
        }
    }
    if (!read) {
        const bool zip = g_read.source.size() > 4 && g_read.source.compare(g_read.source.size() - 4, 4, ".zip") == 0;
        read = zip ? ScanZip(g_read.source, *scanner, g_read.error, go_on)
                   : ScanXml(g_read.source, *scanner, g_read.error, go_on);
    }
    if (!read) return;
    g_read.games = scanner->games();
    if (!try_assign_range(g_read.homebrew, scanner->homebrew().begin(), scanner->homebrew().end())) {
        g_read.error = "no room in memory for the list of GameTDB's apps";
        return;
    }
    if (!try_assign_range(g_read.customs, scanner->customs().begin(), scanner->customs().end())) {
        g_read.error = "no room in memory for the list of GameTDB's mods";
        return;
    }
    g_read.ok = true;
}

void RunBackgroundRead() {
    ReadInBackground();
    g_read_done.store(true, std::memory_order_release);
}

}  // namespace

bool DownloadGameInfo(std::string& error, const std::function<void(std::size_t received)>& received) {
    if (!DownloadDatabase(MenuLocale(), error, received)) return false;
    // The next FindGameInfo reads the new database, and the homebrew
    // apps are read from it again.
    g_cache = Cache();
    g_homebrew_read_now = false;
    g_homebrew_failed = 0;
    return true;
}

bool PeekCaseColour(const std::string& id, std::string& rrggbb) {
    LoadCache(MenuLocale());
    const auto found = g_cache.games.find(id);
    if (found == g_cache.games.end()) return false;
    rrggbb = found->second.case_colour;
    return true;
}

std::map<std::string, std::string> CachedHomeDetails() {
    LoadCache(MenuLocale());
    std::map<std::string, std::string> details;
    for (const auto& kept : g_cache.games) {
        if (kept.second.case_colour.empty() && !kept.second.custom) continue;
        details[kept.first] = kept.second.case_colour + (kept.second.custom ? " custom" : "");
    }
    return details;
}

bool IsCustomGame(const std::string& id) {
    LoadCache(MenuLocale());
    const auto found = g_cache.games.find(id);
    return found != g_cache.games.end() && found->second.custom;
}

void ForgetGameInfo() {
    // The caller has stopped the card's jobs. Join before discarding an
    // untaken answer, so it cannot be saved onto the replacement card.
    NetWaitForBackground();
    g_read = BackgroundRead();
    g_read_done.store(false, std::memory_order_relaxed);
    g_cache = Cache();
    ForgetHomebrewTitlesRead();
    g_mod_titles_read_here = false;
    g_mod_titles_checked_here = false;
    g_mod_titles_for.clear();
    g_mod_titles_for_known = false;
    g_full_download_failed = false;
}

GameInfoReadStart StartGameInfoRead(const std::set<std::string>& wanted, bool download) {
    if (g_read.started || NetBackgroundBusy()) return GameInfoReadStart::Busy;
    const std::string lang = MenuLocale();
    LoadCache(lang);
    std::string source;
    std::time_t source_time = 0;
    const bool have_source = GameInfoSource(source, source_time);
    if (!have_source && !download) return GameInfoReadStart::NothingToRead;
    // Only an older RiftWii's discs-only database on the card: the whole
    // one is downloaded in its place (the old one read if that fails).
    const bool discs_only =
        have_source && download && !g_full_download_failed && source == DiscsOnlyZipPath(lang);
    const bool stale = have_source && !g_cache.read_now && source_time > g_cache.written;
    // Every game on the drives already looked for: nothing to read.
    bool missing = !have_source || discs_only;
    for (const std::string& id : wanted)
        if (!g_cache.games.count(id) && !g_cache.not_listed.count(id)) missing = true;
    // The mods' list (#385) missing (read by a RiftWii from before it), too
    // big to load, or older than the database (its last write failed):
    // read once more for it, once a session per card (a console clock
    // behind the database's date would make every list look older; a card
    // that can't be written would never have one).
    struct stat mods;
    if (have_source && !g_mod_titles_read_here) {
        bool again = stat(kModTitlesPath, &mods) != 0 ||
                     static_cast<std::uint64_t>(mods.st_size) > kMaxCustomGamesBytes || mods.st_mtime < source_time;
        // One that can't be read (a card error) too; looked at once a card.
        if (!again && !g_mod_titles_checked_here) {
            std::vector<CustomGame> list;
            again = !LoadModTitles(list);
            g_mod_titles_checked_here = !again;
        }
        if (again) missing = true;
    }
    // A game the list wasn't read for (on a drive that mounted late, or
    // copied since): its mods are read too. Asked of the card once a session.
    if (have_source && !missing) {
        if (!g_mod_titles_for_known) {
            std::string text;
            if (stat(kModTitlesPath, &mods) == 0 && static_cast<std::uint64_t>(mods.st_size) <= kMaxCustomGamesBytes &&
                try_resize(text, static_cast<std::size_t>(mods.st_size))) {
                FILE* f = std::fopen(kModTitlesPath, "rb");
                const bool whole = f && (text.empty() || std::fread(&text[0], 1, text.size(), f) == text.size());
                if (f) std::fclose(f);
                if (whole) custom_games_made_for(text, g_mod_titles_for);
            }
            g_mod_titles_for_known = true;
        }
        for (const std::string& prefix : custom_prefixes(wanted))
            if (!g_mod_titles_for.count(prefix)) missing = true;
        if (missing) logf("Mod covers: a game's mods aren't in %s yet: reading the database for them\n", kModTitlesPath);
    }
    if (!stale && !missing) return GameInfoReadStart::NothingToRead;
    BackgroundRead read;
    read.lang = lang;
    read.source = have_source && !discs_only ? source : "";
    if (discs_only) read.fallback = source;
    read.ids = wanted;
    for (const auto& kept : g_cache.games) read.ids.insert(kept.first);
    read.ids.insert(g_cache.not_listed.begin(), g_cache.not_listed.end());
    read.mod_games = wanted;
    read.started = true;
    logf("Game details: reading %s for %u game(s) in the background\n",
         !read.source.empty() ? read.source.c_str() : "GameTDB's database (downloading it first)",
         static_cast<unsigned>(read.ids.size()));
    g_read = std::move(read);
    g_read_done.store(false, std::memory_order_relaxed);
    if (NetRunInBackground(RunBackgroundRead, true, false)) return GameInfoReadStart::Started;
    g_read = BackgroundRead();
    return GameInfoReadStart::Busy;
}

bool GameInfoReadPending() { return g_read.started; }

bool TakeGameInfoRead(bool& changed) {
    changed = false;
    if (!g_read.started || !g_read_done.load(std::memory_order_acquire)) return false;
    BackgroundRead read = std::move(g_read);
    g_read = BackgroundRead();
    if (read.download_failed) g_full_download_failed = true;
    if (!read.ok) {
        logf("Game details: the background read failed: %s\n", read.error.c_str());
        return true;
    }
    // The menu's language changed meanwhile: the cache is another's now.
    if (read.lang != MenuLocale()) return true;
    LoadCache(read.lang);
    std::set<std::string> custom_before, custom_after;
    std::map<std::string, std::string> cases_before, cases_after;
    for (const auto& kept : g_cache.games) {
        if (kept.second.custom) custom_before.insert(kept.first);
        if (!kept.second.case_colour.empty()) cases_before[kept.first] = kept.second.case_colour;
    }
    g_cache.games = std::move(read.games);
    g_cache.read_now = true;
    // As with the About page's read, the same pass found the Homebrew
    // view's apps. Write on the menu's thread, after the complete scan.
    if (!SaveHomebrewTitles(read.homebrew)) logf("Homebrew: %s could not be written\n", kHomebrewTitlesPath);
    SaveModTitles(read.customs, custom_prefixes(read.mod_games));
    g_cache.not_listed.clear();
    for (const std::string& id : read.ids)
        if (!g_cache.games.count(id)) g_cache.not_listed.insert(id);
    for (const auto& kept : g_cache.games) {
        if (kept.second.custom) custom_after.insert(kept.first);
        if (!kept.second.case_colour.empty()) cases_after[kept.first] = kept.second.case_colour;
    }
    logf("Game details: %u game(s) found, %u not listed, %u custom, %u in a colored case\n",
         static_cast<unsigned>(g_cache.games.size()), static_cast<unsigned>(g_cache.not_listed.size()),
         static_cast<unsigned>(custom_after.size()), static_cast<unsigned>(cases_after.size()));
    if (!SaveCache()) logf("Game details: %s could not be written\n", CachePath(read.lang).c_str());
    // Home is listed again when a game turns out custom (the Mods view) or
    // its case colour arrives (the shelf's and carousel's boxes).
    changed = custom_before != custom_after || cases_before != cases_after;
    return true;
}

}  // namespace riftwii::wii

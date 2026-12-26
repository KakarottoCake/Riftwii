// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gameinfo.hpp"
#include "httpmem.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "zipbuild.hpp"
#include <zlib.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

static int failures;
#define CHECK(condition) do { if (!(condition)) { std::cerr << "Line " << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

namespace riftwii::wii {
std::string MenuLanguage() { return "en"; }
void logf(const char*, ...) {}

// A local database scan must not need a download; a test that expects one
// says so here, with what GameTDB sends (empty: the download fails).
bool g_http_expected = false;
std::vector<std::uint8_t> g_http_body;
std::string g_http_url;

// A failed download leaves no file on the card.
bool HttpDownloadToFile(const std::string& url, const std::string& path, std::uint64_t max_bytes, FileDownload& got,
                        std::string& error, int, const HttpProgress& progress, HttpRedirects) {
    CHECK(g_http_expected);
    g_http_url = url;
    got = FileDownload{};
    if (g_http_body.empty()) {
        error = "no network";
        return false;
    }
    if (g_http_body.size() > max_bytes) {
        error = "too big";
        return false;
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(g_http_body.data()), static_cast<std::streamsize>(g_http_body.size()));
    file.close();
    if (!file.good()) {
        std::remove(path.c_str());
        error = "cannot write " + path;
        return false;
    }
    if (progress) progress(g_http_body.size());
    got.length = g_http_body.size();
    got.digest = sha256(g_http_body.data(), g_http_body.size());
    return true;
}

bool g_background_busy = false;
bool g_defer_job = false;
bool g_start_allowed = true;
void (*g_pending_job)() = nullptr;

void FinishBackgroundJob() {
    CHECK(g_pending_job != nullptr);
    if (!g_pending_job) return;
    const auto job = g_pending_job;
    g_pending_job = nullptr;
    job();
    g_background_busy = false;
}

// Runs immediately unless a test needs a read to remain in flight.
bool NetRunInBackground(void (*job)(), bool cancellable, bool run_here) {
    CHECK(cancellable);
    CHECK(!run_here);  // A failed thread start must leave Home answering.
    if (!g_start_allowed) return false;
    if (g_defer_job) {
        CHECK(g_pending_job == nullptr);
        g_pending_job = job;
        g_background_busy = true;
    } else {
        job();
    }
    return true;
}
bool NetBackgroundBusy() { return g_background_busy; }
void NetWaitForBackground() {
    if (g_pending_job) FinishBackgroundJob();
}
bool g_cancel = false;
bool NetCancelRequested() { return g_cancel; }
}  // namespace riftwii::wii

namespace {
namespace fs = std::filesystem;
using namespace riftwii;
using namespace riftwii::wii;

constexpr const char* kCachePath = "sd:/riftwii/gameinfo-EN.txt";
constexpr const char* kZipPath = "sd:/riftwii/wiitdb-all-EN.zip";
constexpr const char* kDiscsOnlyZipPath = "sd:/riftwii/wiitdb-EN.zip";
constexpr const char* kHomebrewPath = "sd:/riftwii/homebrew-titles.txt";
constexpr const char* kModTitlesPath = "sd:/riftwii/mod-titles.txt";

void Write(const char* path, const char* data, std::size_t size) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(data, static_cast<std::streamsize>(size));
    file.close();
    CHECK(file.good());
}

std::string ReadCache() {
    std::ifstream file(kCachePath, std::ios::binary);
    CHECK(file.good());
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void ExpectFailedScanPreservesCache(const std::vector<std::uint8_t>& bytes, const GameInfo& later,
                                   const std::string& original_cache, bool expect_progress) {
    Write(kZipPath, reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::string source;
    std::time_t source_time = 0;
    CHECK(GameInfoSource(source, source_time));
    CHECK(source == kZipPath);

    GameInfo out;
    std::string error;
    bool made_progress = false;
    const auto progress = [&](double done) {
        if (done > 0) made_progress = true;
        return true;
    };
    CHECK(FindGameInfo("RMCE01", {"RMCE01", later.id}, out, error, progress) == GameInfoResult::Failed);
    CHECK(!error.empty());
    CHECK(made_progress == expect_progress);
    GameInfo cached;
    CHECK(PeekGameInfo(later.id, cached));
    CHECK(serialize_game_infos({{cached.id, cached}}) == original_cache);
    CHECK(!PeekGameInfo("RMCE01", out));
    CHECK(ReadCache() == original_cache);
    CHECK(!fs::exists(std::string(kCachePath) + ".part"));
}

void TestStoredTruncationPreservesCache() {
    fs::create_directories("sd:/riftwii");
    GameInfo later;
    later.id = "RSBE01";
    later.developer = "Cached developer";
    later.synopsis = "Keep these details after an incomplete scan.";
    const std::string original_cache = serialize_game_infos({{later.id, later}});
    Write(kCachePath, original_cache.data(), original_cache.size());
    // Force a refresh without a sleep or dependence on timestamp resolution.
    fs::last_write_time(kCachePath, fs::file_time_type::clock::now() - std::chrono::hours(24));
    GameInfo cached;
    CHECK(PeekGameInfo(later.id, cached));
    CHECK(serialize_game_infos({{cached.id, cached}}) == original_cache);

    // "<game " with its attributes, as GameTDB writes it: the scanner looks
    // for that, so the early game is really found before the failure.
    const std::string early_game =
        "<game name=\"partial\"><id>RMCE01</id><developer>Partial result</developer></game>";
    const std::string partial_xml = early_game + std::string(300u << 10, ' ');
    auto bytes = ziptest::make_zip({{"wiitdb.xml", partial_xml, 0}});
    bytes.resize(30 + std::string("wiitdb.xml").size() + partial_xml.size());
    // Both declared lengths exceed the bytes on disk. There is a usable
    // early game, but the cached later game is beyond the truncated response.
    for (const std::size_t offset : {18u, 22u}) {
        for (unsigned i = 0; i < 4; ++i) {
            bytes[offset + i] = static_cast<std::uint8_t>((1u << 20) >> (8 * i));
        }
    }
    ExpectFailedScanPreservesCache(bytes, later, original_cache, false);

    // Truncation is rejected before feeding XML today. Also fail after
    // delivery, so publishing partial scanner results cannot pass unnoticed.
    const auto bad_crc = ziptest::make_zip({{"wiitdb.xml", partial_xml, 0, true}});
    ExpectFailedScanPreservesCache(bad_crc, later, original_cache, true);

    // Control: the same database intact finds the early game, so the
    // failed scans above did see it and still published nothing.
    const auto intact = ziptest::make_zip({{"wiitdb.xml", "<datafile>" + partial_xml + "</datafile>", 0}});
    Write(kZipPath, reinterpret_cast<const char*>(intact.data()), intact.size());
    GameInfo found;
    std::string error;
    CHECK(FindGameInfo("RMCE01", {"RMCE01"}, found, error, [](double) { return true; }) ==
          GameInfoResult::Found);
    CHECK(found.developer == "Partial result");
    // The read also kept GameTDB's homebrew apps for the Homebrew view:
    // none in this database, and the file is written all the same, so
    // the database is not read again for them next session.
    CHECK(fs::exists(kHomebrewPath));
    std::vector<riftwii::HomebrewTitle> titles;
    // The empty list loads: read, with no apps, so the match is done.
    CHECK(LoadHomebrewTitles(titles) && titles.empty());
    // And the mods of the player's games (#385): none here, written all the same.
    std::vector<riftwii::CustomGame> mods;
    CHECK(fs::exists(kModTitlesPath) && LoadModTitles(mods) && mods.empty());
    // Kept, it is not read again; a list too big to load is, however new.
    ForgetHomebrewTitlesRead();
    CHECK(!HomebrewTitlesNeedReading());
    const std::string oversized(riftwii::kMaxHomebrewTitlesBytes + 1, 'x');
    Write(kHomebrewPath, oversized.data(), oversized.size());
    CHECK(HomebrewTitlesNeedReading());
    // So is one within the budget and new enough, but damaged.
    const std::string damaged = "# RiftWii's homebrew list\nnot an app line\n";
    Write(kHomebrewPath, damaged.data(), damaged.size());
    CHECK(HomebrewTitlesNeedReading());
    // A bad line after a good one: made again, and not loaded meanwhile.
    const std::string partly_damaged = "# RiftWii's homebrew list\n9XGX\tSNES9xGX\nnot an app line\n";
    Write(kHomebrewPath, partly_damaged.data(), partly_damaged.size());
    CHECK(HomebrewTitlesNeedReading());
    CHECK(!LoadHomebrewTitles(titles) && titles.empty());
    // An intact one is not, checked once and then remembered.
    const std::string intact_list = "# RiftWii's homebrew list\n9XGX\tSNES9xGX\n";
    Write(kHomebrewPath, intact_list.data(), intact_list.size());
    CHECK(!HomebrewTitlesNeedReading());
    CHECK(!HomebrewTitlesNeedReading());

    fs::remove_all("sd:");
}

void TestIncompleteXmlPreservesLists(bool zipped) {
    ForgetGameInfo();
    fs::create_directories("sd:/riftwii");
    GameInfo cached;
    cached.id = "RSBE01";
    cached.developer = "Keep these details";
    const std::string original_cache = serialize_game_infos({{cached.id, cached}});
    Write(kCachePath, original_cache.data(), original_cache.size());
    const std::string original_homebrew = "# RiftWii's homebrew list\n9XGX\tSNES9xGX\n";
    Write(kHomebrewPath, original_homebrew.data(), original_homebrew.size());
    fs::last_write_time(kHomebrewPath, fs::file_time_type::clock::now() - std::chrono::hours(24));
    const unsigned written_before = HomebrewTitlesWritten();

    const char* path = zipped ? kZipPath : "sd:/wiitdb.xml";
    const std::string partial_xml =
        "<datafile><game name=\"Partial mod\"><id>SMNE02</id><type>CUSTOM</type></game>";
    const auto write_database = [&](const std::string& xml) {
        if (zipped) {
            const auto bytes = ziptest::make_zip({{"wiitdb.xml", xml, 0}});
            Write(path, reinterpret_cast<const char*>(bytes.data()), bytes.size());
        } else {
            Write(path, xml.data(), xml.size());
        }
    };
    write_database(partial_xml);

    GameInfo found;
    std::string error;
    CHECK(FindGameInfo("SMNE02", {"SMNE02", "RSBE01"}, found, error, {}) == GameInfoResult::Failed);
    CHECK(error.find("ends early") != std::string::npos);
    CHECK(ReadCache() == original_cache);
    CHECK(!IsCustomGame("SMNE02"));
    CHECK(PeekGameInfo("RSBE01", found) && found.developer == cached.developer);

    CHECK(StartGameInfoRead({"SMNE02"}, false) == GameInfoReadStart::Started);
    bool changed = false;
    CHECK(TakeGameInfoRead(changed) && !changed);
    CHECK(!IsCustomGame("SMNE02"));
    CHECK(ReadCache() == original_cache);
    CHECK(!ReadHomebrewTitles(error, {}));
    CHECK(error.find("ends early") != std::string::npos);
    CHECK(HomebrewTitlesNeedReading());
    CHECK(HomebrewTitlesWritten() == written_before);
    std::vector<HomebrewTitle> titles;
    CHECK(LoadHomebrewTitles(titles) && titles.size() == 1);
    if (!titles.empty()) CHECK(titles[0].id == "9XGX");

    // Repairing the file allows a retry; the failed scan marked no game absent.
    write_database(partial_xml + "</datafile>\r\n\t ");
    CHECK(FindGameInfo("SMNE02", {"SMNE02"}, found, error, {}) == GameInfoResult::Found);
    CHECK(found.custom);

    fs::remove_all("sd:");
}

// Home's read of the database for the drives' games: the custom ones
// (<type>CUSTOM</type>) are known from then on, and kept in the cache.
void TestBackgroundReadFindsCustomGames() {
    ForgetGameInfo();
    fs::create_directories("sd:/riftwii");
    const std::string xml =
        "<datafile>\n"
        "<game name=\"New Super Mario Remake\"><id>SMNE02</id><type>CUSTOM</type></game>\n"
        "<game name=\"Super Smash Bros. Brawl\"><id>RSBE01</id><type/></game>\n"
        "</datafile>\n";
    const auto zip = ziptest::make_zip({{"wiitdb.xml", xml + std::string(300u << 10, ' '), 0}});
    Write(kZipPath, reinterpret_cast<const char*>(zip.data()), zip.size());
    CHECK(!IsCustomGame("SMNE02"));
    // Cancelled (the SD card taken out): stopped, nothing cached, and the
    // games are asked for again by the next read.
    g_cancel = true;
    CHECK(StartGameInfoRead({"SMNE02", "RSBE01"}, false) == GameInfoReadStart::Started);
    CHECK(GameInfoReadPending());
    // Not taken yet: a rescan's read waits.
    CHECK(StartGameInfoRead({"SMNE02", "RSBE01"}, false) == GameInfoReadStart::Busy);
    bool changed = false;
    CHECK(TakeGameInfoRead(changed));
    CHECK(!changed);
    CHECK(!GameInfoReadPending());
    CHECK(!IsCustomGame("SMNE02"));
    g_cancel = false;

    CHECK(StartGameInfoRead({"SMNE02", "RSBE01"}, false) == GameInfoReadStart::Started);
    CHECK(TakeGameInfoRead(changed));
    CHECK(changed);
    CHECK(IsCustomGame("SMNE02"));
    CHECK(!IsCustomGame("RSBE01"));
    CHECK(ReadCache().find("type=custom") != std::string::npos);
    // Taken once; every game looked for, so nothing to read again.
    CHECK(!TakeGameInfoRead(changed));
    CHECK(StartGameInfoRead({"SMNE02", "RSBE01"}, false) == GameInfoReadStart::NothingToRead);

    fs::remove_all("sd:");
}

// A packed database of many pieces: read whole, stopped partway, and cut
// short, each with nothing cached from the reads that failed.
void TestPackedDatabase() {
    ForgetGameInfo();
    fs::create_directories("sd:/riftwii");
    std::string xml = "<datafile><game name=\"First\"><id>RMCE01</id><developer>Packed</developer></game>";
    std::uint32_t random = 12345;
    while (xml.size() < (300u << 10)) {
        random = random * 1664525u + 1013904223u;
        xml += "<!-- " + std::to_string(random) + " -->";
    }
    xml += "</datafile>";
    const auto deflate_bytes = [](const std::string& text) {
        std::string packed(compressBound(static_cast<uLong>(text.size())), '\0');
        z_stream stream = {};
        CHECK(deflateInit2(&stream, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK);
        stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(text.data()));
        stream.avail_in = static_cast<uInt>(text.size());
        stream.next_out = reinterpret_cast<Bytef*>(&packed[0]);
        stream.avail_out = static_cast<uInt>(packed.size());
        CHECK(deflate(&stream, Z_FINISH) == Z_STREAM_END);
        packed.resize(stream.total_out);
        deflateEnd(&stream);
        return packed;
    };
    const auto zip = ziptest::make_zip({{"wiitdb.xml", xml, 8}}, deflate_bytes);
    GameInfo out;
    std::string error;
    const auto find = [&](const std::vector<std::uint8_t>& bytes, const std::function<bool(double)>& progress) {
        Write(kZipPath, reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return FindGameInfo("RMCE01", {"RMCE01"}, out, error, progress);
    };
    unsigned calls = 0;
    CHECK(find(zip, [&](double) { return ++calls < 3; }) == GameInfoResult::Failed);
    CHECK(error == "stopped" && calls == 3 && !PeekGameInfo("RMCE01", out));
    // One bit of the packed data changed, and a database cut short.
    auto damaged = zip;
    damaged[zip.size() / 2] ^= 1;
    CHECK(find(damaged, {}) == GameInfoResult::Failed && error != "stopped");
    CHECK(find(std::vector<std::uint8_t>(zip.begin(), zip.begin() + zip.size() / 2), {}) == GameInfoResult::Failed);
    CHECK(find({}, {}) != GameInfoResult::Found);
    CHECK(!PeekGameInfo("RMCE01", out));
    double last = -1;
    calls = 0;
    CHECK(find(zip, [&](double done) {
        CHECK(done >= last && done <= 1.0);
        last = done;
        ++calls;
        return true;
    }) == GameInfoResult::Found);
    CHECK(out.developer == "Packed" && last == 1.0 && calls > 3 && calls < 10);
    fs::remove_all("sd:");
}

void TestBackgroundHandoffAndRescan() {
    ForgetGameInfo();
    fs::create_directories("sd:/riftwii");
    const std::string xml =
        "<datafile>"
        "<game name=\"First mod\"><id>SMNE02</id><type>CUSTOM</type></game>"
        "<game name=\"Rescanned mod\"><id>SMNE03</id><type>CUSTOM</type></game>"
        "<game name=\"SNES9xGX\"><id>9XGX</id><type>Homebrew</type>"
        "<locale lang=\"EN\"><title>SNES9xGX</title></locale></game>"
        "</datafile>";
    const auto zip = ziptest::make_zip({{"wiitdb.xml", xml, 0}});
    Write(kZipPath, reinterpret_cast<const char*>(zip.data()), zip.size());

    // A thread that cannot start is Busy, with no pending answer to block a retry.
    g_start_allowed = false;
    CHECK(StartGameInfoRead({"SMNE02"}, false) == GameInfoReadStart::Busy);
    CHECK(!GameInfoReadPending());
    g_start_allowed = true;

    g_defer_job = true;
    CHECK(StartGameInfoRead({"SMNE02"}, false) == GameInfoReadStart::Started);
    bool changed = false;
    CHECK(!TakeGameInfoRead(changed));
    CHECK(!fs::exists(kHomebrewPath));
    // The rescan adds another ID while the previous read is still running.
    CHECK(StartGameInfoRead({"SMNE02", "SMNE03"}, false) == GameInfoReadStart::Busy);
    FinishBackgroundJob();
    // The completed read is still pending until taken, even with a free thread.
    CHECK(StartGameInfoRead({"SMNE02", "SMNE03"}, false) == GameInfoReadStart::Busy);

    // A cover fetch has taken the worker meanwhile. It must not delay handoff.
    g_background_busy = true;
    const unsigned written_before = HomebrewTitlesWritten();
    CHECK(TakeGameInfoRead(changed) && changed);
    CHECK(IsCustomGame("SMNE02"));
    CHECK(!IsCustomGame("SMNE03"));
    CHECK(HomebrewTitlesWritten() == written_before + 1);
    std::vector<HomebrewTitle> titles;
    CHECK(LoadHomebrewTitles(titles) && titles.size() == 1);
    if (!titles.empty()) CHECK(titles[0].id == "9XGX");
    CHECK(!HomebrewTitlesNeedReading());
    CHECK(StartGameInfoRead({"SMNE02", "SMNE03"}, false) == GameInfoReadStart::Busy);

    // Once the cover finishes, retry the rescan's IDs and keep the first result.
    g_background_busy = false;
    CHECK(StartGameInfoRead({"SMNE02", "SMNE03"}, false) == GameInfoReadStart::Started);
    FinishBackgroundJob();
    CHECK(TakeGameInfoRead(changed) && changed);
    CHECK(IsCustomGame("SMNE02"));
    CHECK(IsCustomGame("SMNE03"));
    CHECK(StartGameInfoRead({"SMNE02", "SMNE03"}, false) == GameInfoReadStart::NothingToRead);
    g_defer_job = false;

    fs::remove_all("sd:");
}

void TestCardReplacementDiscardsGameInfo() {
    ForgetGameInfo();
    fs::create_directories("sd:/riftwii");
    const std::string xml =
        "<datafile><game name=\"Old card's mod\"><id>SMNE02</id><type>CUSTOM</type></game></datafile>";
    const auto zip = ziptest::make_zip({{"wiitdb.xml", xml, 0}});
    Write(kZipPath, reinterpret_cast<const char*>(zip.data()), zip.size());
    CHECK(StartGameInfoRead({"SMNE02", "SMNE03"}, false) == GameInfoReadStart::Started);
    bool changed = false;
    CHECK(TakeGameInfoRead(changed) && changed);
    CHECK(IsCustomGame("SMNE02"));
    // Leave a completed answer untaken when the card is removed.
    CHECK(StartGameInfoRead({"SMNE04"}, false) == GameInfoReadStart::Started);
    fs::remove(kZipPath);
    fs::remove(kCachePath);
    fs::remove(kHomebrewPath);
    fs::remove(kModTitlesPath);
    ForgetGameInfo();
    CHECK(!GameInfoReadPending());
    CHECK(!TakeGameInfoRead(changed));
    CHECK(!IsCustomGame("SMNE02"));
    CHECK(StartGameInfoRead({"SMNE02"}, false) == GameInfoReadStart::NothingToRead);
    CHECK(!fs::exists(kCachePath));
    CHECK(!fs::exists(kHomebrewPath));

    // The replacement's cache is read in the same language. An ID absent
    // from the old database must be looked for in the new database too.
    GameInfo replacement;
    replacement.id = "SMNE02";
    replacement.developer = "New card";
    const std::string cache = serialize_game_infos({{replacement.id, replacement}});
    Write(kCachePath, cache.data(), cache.size());
    const std::string new_xml =
        "<datafile><game name=\"New card's mod\"><id>SMNE03</id><type>CUSTOM</type></game></datafile>";
    const auto new_zip = ziptest::make_zip({{"wiitdb.xml", new_xml, 0}});
    Write(kZipPath, reinterpret_cast<const char*>(new_zip.data()), new_zip.size());
    fs::last_write_time(kZipPath, fs::last_write_time(kCachePath));
    ForgetGameInfo();
    GameInfo found;
    CHECK(PeekGameInfo("SMNE02", found) && found.developer == "New card");
    CHECK(!IsCustomGame("SMNE02"));
    CHECK(StartGameInfoRead({"SMNE03"}, false) == GameInfoReadStart::Started);
    CHECK(TakeGameInfoRead(changed) && changed);
    CHECK(IsCustomGame("SMNE03"));

    fs::remove_all("sd:");
}
}  // namespace

// A card with only the discs-only database an older RiftWii downloaded
// (no homebrew apps in it, so no Homebrew cover ever matched): it is read
// while nothing better can be had, and replaced by the whole database,
// homebrew included, once a download works.
void TestDiscsOnlyDatabaseIsReplaced() {
    ForgetGameInfo();
    fs::create_directories("sd:/riftwii");
    const std::string old_xml =
        "<datafile>\n<game name=\"Super Smash Bros. Brawl\"><id>RSBE01</id><type/></game>\n</datafile>\n";
    const auto old_zip = ziptest::make_zip({{"wiitdb.xml", old_xml + std::string(300u << 10, ' '), 0}});
    Write(kDiscsOnlyZipPath, reinterpret_cast<const char*>(old_zip.data()), old_zip.size());
    std::string source;
    std::time_t source_time = 0;
    CHECK(GameInfoSource(source, source_time));
    CHECK(source == kDiscsOnlyZipPath);

    // Offline: the old database is read as before, without a download.
    bool changed = false;
    CHECK(StartGameInfoRead({"RSBE01"}, false) == GameInfoReadStart::Started);
    CHECK(TakeGameInfoRead(changed));
    GameInfo info;
    CHECK(PeekGameInfo("RSBE01", info));

    // Online but the download fails: the old one is read meanwhile, and
    // the download is not tried again on every visit to Home this session.
    ForgetGameInfo();
    g_http_expected = true;
    g_http_body.clear();
    CHECK(StartGameInfoRead({"RSBE01"}, true) == GameInfoReadStart::Started);
    CHECK(g_http_url.find("WIIWARE=1") != std::string::npos);
    CHECK(TakeGameInfoRead(changed));
    CHECK(PeekGameInfo("RSBE01", info));
    CHECK(fs::exists(kDiscsOnlyZipPath));
    g_http_expected = false;
    CHECK(StartGameInfoRead({"RSBE01"}, true) == GameInfoReadStart::NothingToRead);

    const std::string xml =
        "<datafile>\n<game name=\"Super Smash Bros. Brawl\"><id>RSBE01</id><type/></game>\n"
        "<game name=\"SNES9xGX\"><id>9XGX</id><type>Homebrew</type>"
        "<locale lang=\"EN\"><title>SNES9xGX</title></locale></game>\n</datafile>\n";
    const auto full_zip = ziptest::make_zip({{"wiitdb.xml", xml + std::string(300u << 10, ' '), 0}});

    // A download whose CRC is wrong: not kept, and the old one neither
    // removed nor left unread.
    ForgetGameInfo();
    g_http_expected = true;
    g_http_body = full_zip;
    g_http_body[g_http_body.size() / 2] ^= 0x20;  // in the stored padding
    CHECK(StartGameInfoRead({"RSBE01"}, true) == GameInfoReadStart::Started);
    CHECK(TakeGameInfoRead(changed));
    CHECK(PeekGameInfo("RSBE01", info));
    CHECK(!fs::exists(kZipPath));
    CHECK(!fs::exists(std::string(kZipPath) + ".part"));
    CHECK(fs::exists(kDiscsOnlyZipPath));

    // Online: the whole database takes its place, and its homebrew apps
    // are kept for the Homebrew view.
    ForgetGameInfo();
    g_http_body = full_zip;
    CHECK(StartGameInfoRead({"RSBE01"}, true) == GameInfoReadStart::Started);
    CHECK(TakeGameInfoRead(changed));
    g_http_expected = false;
    g_http_body.clear();
    CHECK(fs::exists(kZipPath));
    CHECK(!fs::exists(kDiscsOnlyZipPath));
    CHECK(GameInfoSource(source, source_time));
    CHECK(source == kZipPath);
    std::vector<HomebrewTitle> titles;
    CHECK(LoadHomebrewTitles(titles));
    CHECK(titles.size() == 1 && titles[0].id == "9XGX");
    // The whole database on the card: nothing to download again.
    CHECK(StartGameInfoRead({"RSBE01"}, true) == GameInfoReadStart::NothingToRead);

    fs::remove_all("sd:");
}

std::string ReadModTitles() {
    std::ifstream file(kModTitlesPath, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

// A typed ID is looked up on its own (#618): found or not, the mod list
// the drives' games made stays byte for byte, a rejected ID is not
// remembered, and a typed mod's first four characters don't bring another
// game's mods into the list at the next full read.
void TestTileIdOutsideTheModList() {
    fs::create_directories("sd:/riftwii");
    ForgetGameInfo();
    const std::string xml =
        "<datafile>\n<game name=\"Base\"><id>SMNE01</id></game>\n"
        "<game name=\"Newer\"><id>SMNP03</id><type>CUSTOM</type><genre>platformer</genre>"
        "<input players=\"4\"><control type=\"wiimote\" required=\"true\"/></input>"
        "<locale lang=\"EN\"><title>Newer Super Mario Bros. Wii</title><synopsis>The mod's story.</synopsis></locale>"
        "</game>\n"
        "<game name=\"Base mod\"><id>SMNE05</id><type>CUSTOM</type></game>\n"
        "<game name=\"European box\"><id>SMNP01</id><locale lang=\"EN\"><title>NSMBW PAL</title></locale></game>\n"
        "<game name=\"Other region mod\"><id>SMNP04</id><type>CUSTOM</type></game>\n"
        "<game name=\"Unrelated mod\"><id>ZZZP02</id><type>CUSTOM</type></game>\n"
        "<game name=\"Kart\"><id>RMCE01</id></game>\n"
        "<game name=\"Kart mod\"><id>RMCETO</id><type>CUSTOM</type></game>\n"
        "</datafile>\n";
    const auto zip = ziptest::make_zip({{"wiitdb.xml", xml, 0}});
    Write(kZipPath, reinterpret_cast<const char*>(zip.data()), zip.size());
    GameInfo old;
    old.id = "SMNP03";
    const std::string cache = serialize_game_infos({{old.id, old}});
    Write(kCachePath, cache.data(), cache.size());
    const std::string mods = serialize_custom_games({{"SMNE05", "Base mod"}});
    Write(kModTitlesPath, mods.data(), mods.size());
    fs::last_write_time(kZipPath, fs::file_time_type::clock::now() - std::chrono::hours(24));

    GameInfo info;
    std::string error;
    // An old cached entry without a title is read again for one.
    CHECK(LookUpTypedGameInfo("SMNP03", info, error) == GameInfoResult::Found);
    CHECK(info.title == "Newer Super Mario Bros. Wii");
    CHECK(info.synopsis == "The mod's story.");
    CHECK(info.players == 4);
    CHECK(info.genres == std::vector<std::string>{"platformer"});
    CHECK(info.controls.size() == 1 && info.controls[0].required);
    CHECK(ReadModTitles() == mods);
    CHECK(LookUpTypedGameInfo("ZZZP01", info, error) == GameInfoResult::NotListed);
    CHECK(ReadModTitles() == mods);
    CHECK(ReadCache().find("ZZZP01") == std::string::npos);
    // A retail ID typed for a tile (another region's box) is kept as such,
    // not as a mod: still its game's mods must stay out of the list.
    CHECK(LookUpTypedGameInfo("SMNP01", info, error) == GameInfoResult::Found);
    CHECK(info.title == "NSMBW PAL");

    ForgetGameInfo();
    CHECK(PeekGameInfo("SMNP03", info) && info.title == "Newer Super Mario Bros. Wii");
    // A full read for the drives' game: its own mods, not the typed mod's
    // region's, and the typed entry's details kept.
    CHECK(FindGameInfo("SMNE01", {"SMNE01"}, info, error) == GameInfoResult::Found);
    std::vector<CustomGame> list;
    CHECK(LoadModTitles(list));
    CHECK(list.size() == 1 && list[0].id == "SMNE05");
    CHECK(PeekGameInfo("SMNP03", info) && info.title == "Newer Super Mario Bros. Wii");
    // A read without the drives' games (a headless start) leaves the list.
    CHECK(FindGameInfo("RMCE01", {}, info, error) == GameInfoResult::Found);
    CHECK(LoadModTitles(list));
    CHECK(list.size() == 1 && list[0].id == "SMNE05");
    // A drive that mounts late: its game's details are kept already, but
    // the list wasn't read for it, so it is read again, this time with
    // that game's mods (#618).
    ForgetGameInfo();
    CHECK(StartGameInfoRead({"SMNE01"}, false) == GameInfoReadStart::NothingToRead);
    CHECK(StartGameInfoRead({"SMNE01", "RMCE01"}, false) == GameInfoReadStart::Started);
    bool changed = true;
    // The mock runs the job before StartGameInfoRead returns. Only the
    // mod list grew; no cached game's custom status or case colour changed.
    CHECK(TakeGameInfoRead(changed));
    CHECK(!changed);
    CHECK(LoadModTitles(list));
    CHECK(list.size() == 2);
    CHECK(StartGameInfoRead({"SMNE01", "RMCE01"}, false) == GameInfoReadStart::NothingToRead);
    ForgetGameInfo();
    CHECK(StartGameInfoRead({"SMNE01", "RMCE01"}, false) == GameInfoReadStart::NothingToRead);
    fs::remove_all("sd:");
}

int main() {
    TestStoredTruncationPreservesCache();
    TestIncompleteXmlPreservesLists(false);
    TestIncompleteXmlPreservesLists(true);
    TestBackgroundReadFindsCustomGames();
    TestPackedDatabase();
    TestBackgroundHandoffAndRescan();
    TestCardReplacementDiscardsGameInfo();
    TestDiscsOnlyDatabaseIsReplaced();
    TestTileIdOutsideTheModList();
    return failures ? 1 : 0;
}

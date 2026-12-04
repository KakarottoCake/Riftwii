// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/emulatorart.hpp"
#include "riftwii/coverart.hpp"
#include "riftwii/emulatorfile.hpp"
#include "riftwii/emulatorbanner.hpp"
#include "riftwii/settingsfile.hpp"

#include <iostream>
#include <string>
#include <vector>

namespace {
int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

void names_and_urls() {
    using namespace riftwii;
    EXPECT(libretro_cover_name("A&B*/:`<>?\\|\"") == "A_B__________.png");
    EXPECT(libretro_cover_name("Power Stone (USA)") == "Power Stone (USA).png");
    EXPECT(libretro_cover_name("").empty());
    EXPECT(libretro_cover_name(std::string(252, 'a')).empty());
    EXPECT(libretro_cover_url("Sega - Dreamcast", "Power Stone (USA).png") ==
           "https://thumbnails.libretro.com/Sega%20-%20Dreamcast/Named_Boxarts/Power%20Stone%20%28USA%29.png");
    EXPECT(libretro_cover_url("../private").empty());
    EXPECT(libretro_cover_url("Dreamcast", "../x.png").empty());
    EXPECT(emulator_cover_id("emu-" + std::string(64, 'a')));
    EXPECT(!emulator_cover_id("emu-" + std::string(64, 'z')));
    for (const auto* name : {"..", ".", "../x", "x/y", "x\\y", "x:", "x\n", "x?", ".hidden", "x.", "x "}) {
        EXPECT(!emulator_art_component(name));
    }
}

void index_parsing() {
    using namespace riftwii;
    std::vector<std::string> names;
    const std::string html =
        "<html><a href=\"../\">parent</a>"
        "<a href=\"Power%20Stone%20%28USA%29.png\">Power Stone</a>"
        "<a href='A%26B.png'>A&amp;B</a><a href=\"Power%20Stone%20%28USA%29.png\">duplicate</a>"
        "<a href=\"%2e%2e%2fsecret.png\">bad</a><a href=\"https://evil/x.png\">bad</a>"
        "<a href=\"%00.png\">bad</a><a href=\"x%0a.png\">bad</a><a href=\"x.png?key=x\">bad</a>"
        "<a href=\"%5cprivate.png\">bad</a><a href=\"%GG.png\">bad</a></html>";
    EXPECT(parse_libretro_index(html, names));
    EXPECT(names.size() == 2);
    EXPECT(names[0] == "A&B.png");
    EXPECT(names[1] == "Power Stone (USA).png");
    std::string cache;
    EXPECT(serialize_emulator_index(names, cache));
    std::vector<std::string> restored;
    EXPECT(parse_emulator_index(cache, restored));
    EXPECT(restored == names);
    EXPECT(!parse_emulator_index(cache + "../evil.png\n", restored));
    EXPECT(restored.empty());
    EXPECT(!parse_emulator_index(cache.substr(0, cache.size() - 1), restored));
    EXPECT(!parse_libretro_index(std::string(kEmulatorIndexMax + 1, 'x'), names));
    EXPECT(names.empty());
    EXPECT(!parse_libretro_index("<html>error</html>", names));
    EXPECT(!parse_libretro_index("<a href=\"x.png", names));
    EXPECT(!parse_libretro_index("<a href=\"" + std::string(252, 'x') + ".png\">bad</a>", names));
    std::string crowded;
    for (std::size_t i = 0; i <= kEmulatorIndexNamesMax; ++i) crowded += "<a href=\"x.png\">x</a>";
    EXPECT(!parse_libretro_index(crowded, names));
    EXPECT(names.empty());
    EXPECT(!serialize_emulator_index({"../escape.png"}, cache));
}

// libretro's copy on GitHub (used when thumbnails.libretro.com fails).
void mirror() {
    using namespace riftwii;
    EXPECT(libretro_mirror_repo("Nintendo - Nintendo 64") == "Nintendo_-_Nintendo_64");
    EXPECT(libretro_mirror_repo("Sega - Mega Drive - Genesis") == "Sega_-_Mega_Drive_-_Genesis");
    for (const auto* system : {"", "../x", "x/y", "Atari - 7800 (ProSystem)", "A&B", "Wii+"}) {
        EXPECT(libretro_mirror_repo(system).empty());
    }
    EXPECT(libretro_mirror_url("Nintendo - Nintendo 64", "GoldenEye 007 (USA).png") ==
           "https://raw.githubusercontent.com/libretro-thumbnails/Nintendo_-_Nintendo_64/master/Named_Boxarts/"
           "GoldenEye%20007%20%28USA%29.png");
    EXPECT(libretro_mirror_url("Nintendo - Nintendo 64", "Title.png", true).find("/master/Named_Titles/Title.png") !=
           std::string::npos);
    EXPECT(libretro_mirror_url("Nintendo - Nintendo 64", "../x.png").empty());
    EXPECT(libretro_mirror_url("Nintendo - Nintendo 64", "x.jpg").empty());
    EXPECT(libretro_mirror_url("x/y", "x.png").empty());
    EXPECT(libretro_mirror_list_url("Nintendo - Nintendo 64") ==
           "https://api.github.com/repos/libretro-thumbnails/Nintendo_-_Nintendo_64/git/trees/master:Named_Boxarts");
    EXPECT(libretro_mirror_list_url("Nintendo - Nintendo 64", true).find(":Named_Titles") != std::string::npos);

    // A git tree as GitHub's API gives it: files, a link, a folder, junk.
    const std::string tree =
        "{\"sha\":\"abc\",\"url\":\"https://api.github.com/x\",\"tree\":["
        "{\"path\":\"GoldenEye 007 (USA).png\",\"mode\":\"100644\",\"type\":\"blob\",\"sha\":\"1\",\"size\":255512,\"url\":\"u\"},"
        "{\"path\":\"007 - The World Is Not Enough (USA) (v2) (Beta).png\",\"mode\":\"120000\",\"type\":\"blob\",\"sha\":\"2\",\"size\":39,\"url\":\"u\"},"
        "{\"path\":\"A\\u0026B.png\",\"mode\":\"100644\",\"type\":\"blob\",\"sha\":\"3\",\"size\":1,\"url\":\"u\"},"
        "{\"path\":\"folder.png\",\"mode\":\"040000\",\"type\":\"tree\",\"sha\":\"4\",\"url\":\"u\"},"
        "{\"path\":\"notes.txt\",\"mode\":\"100644\",\"type\":\"blob\",\"sha\":\"5\",\"size\":1,\"url\":\"u\"},"
        "{\"path\":\"../escape.png\",\"mode\":\"100644\",\"type\":\"blob\",\"sha\":\"6\",\"size\":1,\"url\":\"u\"},"
        "{\"path\":\"GoldenEye 007 (USA).png\",\"mode\":\"100644\",\"type\":\"blob\",\"sha\":\"1\",\"size\":255512,\"url\":\"u\"}"
        "],\"truncated\":false}";
    std::vector<std::string> names;
    EXPECT(parse_libretro_mirror_list(tree, names));
    EXPECT(names.size() == 3);
    EXPECT(names.size() == 3 && names[0] == "007 - The World Is Not Enough (USA) (v2) (Beta).png" &&
           names[1] == "A&B.png" && names[2] == "GoldenEye 007 (USA).png");
    std::string cut = tree;
    cut.replace(cut.find("\"truncated\":false"), 17, "\"truncated\":true");
    EXPECT(!parse_libretro_mirror_list(cut, names));
    EXPECT(names.empty());
    // Two file lists in one listing: refused, never merged.
    EXPECT(!parse_libretro_mirror_list(
        "{\"tree\":[{\"path\":\"a.png\",\"type\":\"blob\"}],\"tree\":[{\"path\":\"b.png\",\"type\":\"blob\"}],"
        "\"truncated\":false}", names));
    EXPECT(names.empty());
    EXPECT(!parse_libretro_mirror_list("{\"message\":\"API rate limit exceeded\"}", names));
    EXPECT(!parse_libretro_mirror_list("{\"tree\":[],\"truncated\":false}", names));
    EXPECT(!parse_libretro_mirror_list(tree.substr(0, tree.size() - 1), names));
    EXPECT(!parse_libretro_mirror_list(std::string(kEmulatorMirrorListMax + 1, ' '), names));
    // A listing as large as PlayStation's (9,500 files) is read whole.
    std::string large = "{\"tree\":[";
    for (int i = 0; i < 9500; ++i) {
        if (i) large += ",";
        large += "{\"path\":\"Game " + std::to_string(i) + " (USA).png\",\"mode\":\"100644\",\"type\":\"blob\","
                 "\"sha\":\"0123456789abcdef0123456789abcdef01234567\",\"size\":123456,"
                 "\"url\":\"https://api.github.com/repos/libretro-thumbnails/Sony_-_PlayStation/git/blobs/"
                 "0123456789abcdef0123456789abcdef01234567\"}";
    }
    large += "],\"truncated\":false}";
    EXPECT(large.size() > (2u << 20) && large.size() < kEmulatorMirrorListMax);
    EXPECT(parse_libretro_mirror_list(large, names));
    EXPECT(names.size() == 9500);

    // Read as it arrives: any split of the text gives the same names.
    for (const std::size_t piece : {std::size_t(1), std::size_t(7), std::size_t(4096)}) {
        LibretroMirrorListReader reader;
        bool fed = true;
        for (std::size_t at = 0; at < tree.size() && fed; at += piece)
            fed = reader.feed(tree.data() + at, std::min(piece, tree.size() - at));
        std::vector<std::string> pieces;
        EXPECT(fed && reader.finish(pieces));
        EXPECT(pieces.size() == 3 && pieces[1] == "A&B.png");
    }
    // Escapes: a surrogate pair is one character; half of one is refused.
    EXPECT(parse_libretro_mirror_list(
        "{\"tree\":[{\"path\":\"Smile \\ud83d\\ude00.png\",\"type\":\"blob\"}],\"truncated\":false}", names));
    EXPECT(names.size() == 1 && names[0] == "Smile \xF0\x9F\x98\x80.png");
    EXPECT(!parse_libretro_mirror_list(
        "{\"tree\":[{\"path\":\"Half \\ud83d.png\",\"type\":\"blob\"}],\"truncated\":false}", names));

    const std::string utf8_path = "Caf\xC3\xA9 \xE6\x97\xA5 \xF0\x9F\x98\x80.png";
    const auto tree_with_path = [](const std::string& path) {
        return "{\"tree\":[{\"path\":\"" + path + "\",\"type\":\"blob\"}],\"truncated\":false}";
    };
    LibretroMirrorListReader utf8_reader;
    for (const char& byte : tree_with_path(utf8_path)) EXPECT(utf8_reader.feed(&byte, 1));
    EXPECT(utf8_reader.finish(names));
    EXPECT(names.size() == 1 && names[0] == utf8_path);
    for (const char* bytes : {"\x80", "\xC0\xAF", "\xE0\x80\xAF", "\xF0\x80\x80\xAF",
                              "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xC3", "\xC3x"}) {
        EXPECT(!parse_libretro_mirror_list(tree_with_path(std::string(bytes) + ".png"), names));
        EXPECT(names.empty());
    }

    const auto tree_with_extra = [&](const std::string& value) {
        return tree.substr(0, tree.size() - 1) + ",\"extra\":" + value + "}";
    };
    for (const char* number : {"0", "-1", "1.5", "1e2", "1E-3", "-0.25e+3"}) {
        EXPECT(parse_libretro_mirror_list(tree_with_extra(number), names));
    }
    for (const char* number : {"1e", "1.", "-", "01", "1e+", "+1", "1e--2", "1.2.3"}) {
        EXPECT(!parse_libretro_mirror_list(tree_with_extra(number), names));
        EXPECT(names.empty());
    }

    EXPECT(!parse_libretro_mirror_list("{\"tree\":[{\"path\":\"a.png\",\"type\":\"blob\"}]}", names));
    EXPECT(!parse_libretro_mirror_list(tree + "x", names));
    EXPECT(!parse_libretro_mirror_list(tree.substr(0, tree.size() - 1) + ",\"truncated\":false}", names));
    EXPECT(!parse_libretro_mirror_list(cut.substr(0, cut.size() - 1) + ",\"truncated\":false}", names));
    // The top-level object counts as one open container.
    EXPECT(parse_libretro_mirror_list(tree_with_extra(std::string(15, '[') + "0" + std::string(15, ']')), names));
    EXPECT(!parse_libretro_mirror_list(tree_with_extra(std::string(16, '[') + "0" + std::string(16, ']')), names));
    EXPECT(names.empty());

    // The card's copy holds a list as large as GitHub's can be (CodeRabbit:
    // 12,000 names of 180 bytes are over libretro's 2 MB).
    std::vector<std::string> long_names;
    for (int i = 0; i < 12000; ++i) {
        std::string name = std::to_string(100000 + i) + std::string(170, 'x') + ".png";
        long_names.push_back(name);
    }
    std::string saved;
    EXPECT(serialize_emulator_index(long_names, saved));
    EXPECT(saved.size() > kEmulatorIndexMax && saved.size() <= kEmulatorIndexCacheMax);
    std::vector<std::string> read_back;
    EXPECT(parse_emulator_index(saved, read_back));
    EXPECT(read_back == long_names);

    // Found anywhere wins; otherwise the source whose list was read decides.
    using A = ArtAnswer;
    EXPECT(libretro_answer(A::Missing, A::Found, false) == A::Found);
    EXPECT(libretro_answer(A::Found, A::Unanswered, true) == A::Found);
    // libretro's server works (its list was read): its answer stands as
    // before, whatever the copy said.
    EXPECT(libretro_answer(A::Missing, A::Unanswered, false) == A::Missing);
    EXPECT(libretro_answer(A::Unanswered, A::Missing, false) == A::Unanswered);
    EXPECT(libretro_answer(A::Missing, A::Missing, false) == A::Missing);
    // Only the copy's list could be read (libretro served 404 for all):
    // its answer decides, so a copy that could not be reached is retried.
    EXPECT(libretro_answer(A::Missing, A::Unanswered, true) == A::Unanswered);
    EXPECT(libretro_answer(A::Missing, A::Missing, true) == A::Missing);
    EXPECT(libretro_answer(A::Unanswered, A::Unanswered, true) == A::Unanswered);

    // A git link arrives as its target's name.
    std::string target;
    const std::string link = "007 - The World Is Not Enough (USA).png";
    EXPECT(libretro_mirror_link(std::vector<std::uint8_t>(link.begin(), link.end()), target));
    EXPECT(target == link);
    const std::string with_newline = link + "\n";
    EXPECT(libretro_mirror_link(std::vector<std::uint8_t>(with_newline.begin(), with_newline.end()), target));
    EXPECT(target == link);
    for (const std::string bad : {"../secret.png", "Named_Titles/x.png", "x.jpg", "two\nlines.png", ""}) {
        EXPECT(!libretro_mirror_link(std::vector<std::uint8_t>(bad.begin(), bad.end()), target));
        EXPECT(target.empty());
    }
    const std::vector<std::uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', '.', 'p', 'n', 'g'};
    EXPECT(!libretro_mirror_link(png, target));
    EXPECT(!libretro_mirror_link(std::vector<std::uint8_t>(kEmulatorArtNameMax + 2, 'a'), target));
}

void matching() {
    using namespace riftwii;
    const std::vector<std::string> names = {
        "Power Stone (Japan).png", "Power Stone (Europe).png", "Power Stone (USA).png", "Power Stone 2 (USA).png"};
    EXPECT(match_emulator_cover("power_stone", names) == "Power Stone (USA).png");
    EXPECT(match_emulator_cover("Power Stone (Europe) [rip]", names) == "Power Stone (Europe).png");
    EXPECT(match_emulator_cover("Power Stone (Japan)", names) == "Power Stone (Japan).png");
    EXPECT(match_emulator_cover("Power Stone (USA, Japan)", names) == "Power Stone (USA).png");
    EXPECT(match_emulator_cover("Power Stone 2", names) == "Power Stone 2 (USA).png");
    EXPECT(match_emulator_cover("Power Stone 3", names).empty());
    EXPECT(match_emulator_cover("Power Stone", {"Power Stone 2 (USA).png"}).empty());
    EXPECT(match_emulator_cover("Super Street Fighter II", {"Super Street Fighter III (USA).png"}).empty());
    EXPECT(match_emulator_cover("Game \xE3\x81\x82", {"Game \xE3\x81\x84 (Japan).png"}).empty());
    EXPECT(match_emulator_cover("Game \xE3\x81\x82", {"Game \xE3\x81\x82 (Japan).png"}) == "Game \xE3\x81\x82 (Japan).png");
    EXPECT(match_emulator_cover("Pix", {"Pax (USA).png"}).empty());
    EXPECT(match_emulator_cover("Sonic Adventure Delux", {"Sonic Adventure Deluxe (USA).png"}) == "Sonic Adventure Deluxe (USA).png");
    EXPECT(match_emulator_cover("Crazy Taxi", {"Crazy Taxi (Japan).png", "Crazy Taxi (Europe).png"}) == "Crazy Taxi (Europe).png");
    EXPECT(match_emulator_cover("abcdefghijklmno", {"abcdefghijklmnp.png", "abcdefghijklmnn.png"}).empty());
    EXPECT(match_emulator_cover("", names).empty());
}

void misses() {
    using namespace riftwii;
    constexpr auto libretro = EmulatorArtMissSource::Libretro;
    constexpr auto steamgrid = EmulatorArtMissSource::SteamGrid;
    const std::int64_t now = 1800000000;
    const std::string system = "Sega - Dreamcast";
    const auto miss = emulator_art_miss(libretro, system, now);
    EXPECT(emulator_art_miss_fresh(miss, libretro, system, now));
    EXPECT(emulator_art_miss_fresh(miss, libretro, system, now + kEmulatorArtWeek - 1));
    EXPECT(!emulator_art_miss_fresh(miss, libretro, system, now + kEmulatorArtWeek));
    EXPECT(!emulator_art_miss_fresh(miss, libretro, "Other system", now));
    EXPECT(!emulator_art_miss_fresh(miss, libretro, system, now - 1));
    EXPECT(!emulator_art_miss_fresh(miss + "junk", libretro, system, now));
    EXPECT(!emulator_art_miss_fresh("", libretro, system, now));
    EXPECT(emulator_art_miss(libretro, "x\ny", now).empty());
    EXPECT(emulator_art_miss(libretro, "x", 0).empty());
    const std::string legacy = "RIFTWII-ART-MISS-1\nSega - Dreamcast\n1800000000\n";
    EXPECT(!emulator_art_miss_fresh(legacy, libretro, system, now));
    // Each source retains its own answer across restarts. A changed API
    // key or libretro system gets a fresh search; neither expires a picture.
    const std::string key_hash(64, 'a');
    const auto fallback = emulator_art_miss(steamgrid, key_hash, now);
    EXPECT(fallback == "RIFTWII-ART-MISS-1\n" + key_hash + "\n1800000000\n");
    EXPECT(emulator_art_miss_fresh(fallback, steamgrid, key_hash, now + 60));
    EXPECT(!emulator_art_miss_fresh(fallback, steamgrid, std::string(64, 'b'), now + 60));
    for (const auto* stamp : {"0", "-1", "1800000000junk", "99999999999999999999", "1800000000\nextra"}) {
        const std::string invalid = std::string("RIFTWII-ART-MISS-1\nx\n") + stamp + "\n";
        EXPECT(!emulator_art_miss_fresh(invalid, steamgrid, "x", now));
    }
}

void cache_paths() {
    using namespace riftwii;
    const std::string game = "emu-" + std::string(64, 'a');
    const std::string banner = emulator_banner_key(game);
    const std::string wide = emulator_banner_key(game, true);
    EXPECT(emulator_art_cache_path(game) == "sd:/riftwii/covers/" + game + ".rwc");
    EXPECT(emulator_art_cache_path(banner) == "sd:/riftwii/banners/" + game + ".rwe");
    EXPECT(emulator_art_cache_path(wide) == "sd:/riftwii/banners/" + game + ".wide.rwe");
    EXPECT(emulator_art_miss_path(game, "libretro") == "sd:/riftwii/covers/" + game + ".libretro.none");
    EXPECT(emulator_art_miss_path(banner, "steamgrid") == "sd:/riftwii/banners/" + game + ".steamgrid.none");
    EXPECT(emulator_art_miss_path(banner, "steamgrid") == emulator_art_miss_path(wide, "steamgrid"));
    EXPECT(emulator_art_miss_path(game, "steamgrid") != emulator_art_miss_path(banner, "steamgrid"));
    for (const auto* bad : {"", "../secret", "emu-../secret", "channel-../secret"}) {
        EXPECT(emulator_art_cache_path(bad).empty());
        EXPECT(emulator_art_miss_path(bad, "steamgrid").empty());
    }
    EXPECT(emulator_art_miss_path(game, "../secret").empty());
}

void steamgrid() {
    using namespace riftwii;
    EXPECT(steamgrid_key_valid(std::string(32, 'a')));
    EXPECT(!steamgrid_key_valid("secret\r\nHost: evil"));
    EXPECT(!steamgrid_key_valid(std::string(129, 'a')));
    EXPECT(steamgrid_image_url("https://cdn2.steamgriddb.com/grid/abc.png"));
    for (const auto* url : {"http://cdn2.steamgriddb.com/grid/a.png", "https://evil/grid/a.png",
                           "https://cdn2.steamgriddb.com.evil/grid/a.png", "https://steamgriddb.com@evil/grid/a.png",
                           "https://cdn2.steamgriddb.com:444/grid/a.png", "https://cdn2.steamgriddb.com/grid/a.png?key=x"}) {
        EXPECT(!steamgrid_image_url(url));
    }
    std::vector<SteamGridGame> games;
    EXPECT(parse_steamgrid_search(" {\"success\":true,\"data\":[{\"id\":42,\"name\":\"Power Stone\",\"unknown\":{\"x\":[true,null,1.5]}}]} ", games));
    EXPECT(games.size() == 1 && games[0].id == 42);
    EXPECT(match_steamgrid_game("Power Stone (USA)", games) == 42);
    games.push_back({43, "Power Stone 2"});
    EXPECT(match_steamgrid_game("Power Stone", games) == 42);
    games.push_back({44, "Power Stone"});
    EXPECT(match_steamgrid_game("Power Stone", games) == 0);
    EXPECT(parse_steamgrid_search("{\"success\":true,\"data\":[{\"id\":1,\"name\":\"Caf\\u00e9 \\ud83c\\udfae\"}]}", games));
    EXPECT(games[0].name == "Caf\xC3\xA9 \xF0\x9F\x8E\xAE");
    for (const auto* json : {
        "{\"success\":false,\"data\":[]}", "{\"success\":true,\"success\":false,\"data\":[]}",
        "{\"success\":true,\"data\":[{\"id\":1,\"id\":2,\"name\":\"x\"}]}",
        "{\"success\":true,\"data\":[{\"id\":-1,\"name\":\"x\"}]}",
        "{\"success\":true,\"data\":[{\"id\":01,\"name\":\"x\"}]}",
        "{\"success\":true,\"data\":[{\"id\":1.0,\"name\":\"x\"}]}",
        "{\"success\":true,\"data\":[{\"id\":4294967296,\"name\":\"x\"}]}",
        "{\"success\":true,\"data\":[{\"id\":1,\"name\":\"x\\u0000\"}]}",
        "{\"success\":true,\"data\":[{\"id\":1,\"name\":\"\\ud800\"}]}",
        "{\"success\":true,\"data\":[]} trailing", "{\"success\":true,\"data\":[,]}",
        "{\"success\":true,\"data\":[],}", "[]", "null", "{bad}"}) {
        EXPECT(!parse_steamgrid_search(json, games));
        EXPECT(games.empty());
    }
    EXPECT(!parse_steamgrid_search(std::string(kSteamGridJsonMax + 1, ' '), games));
    EXPECT(!parse_steamgrid_search("{\"success\":true,\"data\":[],\"x\":" + std::string(18, '[') + "0" + std::string(18, ']') + "}", games));
    std::string crowded = "{\"success\":true,\"data\":[";
    for (int i = 0; i < 257; ++i) {
        if (i) crowded += ',';
        crowded += "{\"id\":1,\"name\":\"x\"}";
    }
    crowded += "]}";
    EXPECT(!parse_steamgrid_search(crowded, games));
    std::vector<std::string> urls;
    EXPECT(parse_steamgrid_grids("{\"success\":true,\"data\":[{\"url\":\"https:\\/\\/cdn2.steamgriddb.com/grid/a.png\",\"width\":600,\"height\":900,\"mime\":\"image/png\"}]}", urls));
    EXPECT(urls.size() == 1);
    EXPECT(parse_steamgrid_grids("{\"success\":true,\"data\":[{\"url\":\"https://evil/grid/a.png\",\"width\":600,\"height\":900,\"mime\":\"image/png\"}]}", urls));
    EXPECT(urls.empty());
    EXPECT(!parse_steamgrid_grids("{\"success\":true,\"data\":[{\"url\":\"x\"}]}", urls));
    EXPECT(parse_steamgrid_grids("{\"success\":true,\"data\":[]}", urls));
}

void settings_and_manifest() {
    using namespace riftwii;
    LoaderSettings settings;
    EXPECT(settings.emulator_covers && !settings.steamgrid_covers);
    settings.parse("emulator_covers = off\nsteamgrid_covers = on\n");
    EXPECT(!settings.emulator_covers && settings.steamgrid_covers);
    LoaderSettings restored;
    restored.parse(settings.serialize());
    EXPECT(!restored.emulator_covers && restored.steamgrid_covers);
    CoverDownloads downloads("Emulator covers", "cover", "the emulator cover search");
    EXPECT(!downloads.count(CoverOutcome::NotFound));
    EXPECT(downloads.take_summary().find("the emulator cover search has no cover") != std::string::npos);
    downloads.reset();
    EXPECT(!downloads.count(CoverOutcome::NotFound));
    EXPECT(downloads.take_summary().find("GameTDB") == std::string::npos);
    restored.parse("emulator_covers = bogus\nsteamgrid_covers = bogus\n");
    EXPECT(!restored.emulator_covers && restored.steamgrid_covers);
    const std::string manifest = "format = 1\nname = Example\nsystem = Dreamcast\ndol = boot.dol\ngames = sd:/roms/dc\nextensions = chd\nargs = {game}\n";
    EmulatorFile file;
    std::string error;
    std::vector<std::string> warnings;
    EXPECT(parse_emulator_file(manifest + "covers = Sega - Dreamcast\n", "sd:/apps/test", file, error, warnings));
    EXPECT(file.covers == "Sega - Dreamcast" && warnings.empty());
    EXPECT(parse_emulator_file(manifest, "sd:/apps/test", file, error, warnings));
    EXPECT(file.covers.empty());
    for (const auto& name : std::vector<std::string>{"../private", "x/y", "x\\y", "", std::string(65, 'a')}) {
        EXPECT(!parse_emulator_file(manifest + "covers = " + name + "\n", "sd:/apps/test", file, error, warnings));
    }
}
}  // namespace

int main() {
    names_and_urls();
    index_parsing();
    mirror();
    matching();
    misses();
    cache_paths();
    steamgrid();
    settings_and_manifest();
    if (failures) std::cerr << failures << " emulator cover check(s) failed.\n";
    return failures ? 1 : 0;
}

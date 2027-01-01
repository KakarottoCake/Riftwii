// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The player's own menu music (riftwii/musiclist.hpp): which files are
// songs, what settings.txt accepts, playlists as PC players write them,
// a folder's songs and the shuffle.
#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "riftwii/musiclist.hpp"
#include "riftwii/settingsfile.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) EXPECT_TRUE((a) == (b))

using Songs = std::vector<std::string>;
using riftwii::MusicFormat;

static void TestFormats() {
    EXPECT_TRUE(riftwii::music_format("song.ogg") == MusicFormat::Ogg);
    EXPECT_TRUE(riftwii::music_format("SONG.OGG") == MusicFormat::Ogg);
    EXPECT_TRUE(riftwii::music_format("usb:/a/b.Mp3") == MusicFormat::Mp3);
    EXPECT_TRUE(riftwii::music_format("song.wav") == MusicFormat::None);
    EXPECT_TRUE(riftwii::music_format("ogg") == MusicFormat::None);
    EXPECT_TRUE(riftwii::music_format("") == MusicFormat::None);
    EXPECT_TRUE(riftwii::music_is_playlist("car.m3u"));
    EXPECT_TRUE(riftwii::music_is_playlist("car.M3U8"));
    EXPECT_TRUE(!riftwii::music_is_playlist("car.mp3"));
}

static void TestChoices() {
    EXPECT_TRUE(riftwii::music_choice_valid(""));
    EXPECT_TRUE(riftwii::music_choice_valid("sd:/music/song.ogg"));
    EXPECT_TRUE(riftwii::music_choice_valid("usb:/song.mp3"));
    EXPECT_TRUE(riftwii::music_choice_valid("usb2:/song.mp3"));
    EXPECT_TRUE(!riftwii::music_choice_valid("usb02:/song.mp3"));
    EXPECT_TRUE(riftwii::music_choice_valid("usb:/lists/car.m3u"));
    EXPECT_TRUE(riftwii::music_choice_valid("sd:/music/"));
    EXPECT_TRUE(riftwii::music_choice_valid("usb:/"));
    EXPECT_TRUE(!riftwii::music_choice_valid("sd:/music"));          // a folder ends in '/'
    EXPECT_TRUE(!riftwii::music_choice_valid("sd:/notes.txt"));
    EXPECT_TRUE(!riftwii::music_choice_valid("nand:/song.ogg"));
    EXPECT_TRUE(!riftwii::music_choice_valid("song.ogg"));
    EXPECT_TRUE(!riftwii::music_choice_valid("sd:/music/../x.ogg"));
    EXPECT_TRUE(riftwii::music_choice_valid("sd:/music/..x.ogg"));   // a name, not a climb
    EXPECT_TRUE(riftwii::music_choice_is_folder("sd:/music/"));
    EXPECT_TRUE(!riftwii::music_choice_is_folder("sd:/music/a.ogg"));
    EXPECT_EQ(riftwii::music_choice_name("sd:/music/a.ogg"), "a.ogg");
    EXPECT_EQ(riftwii::music_choice_name("sd:/music/"), "music");
    EXPECT_EQ(riftwii::music_choice_name("usb:/"), "usb:");
}

static void TestPlaylists() {
    // A Windows player's list: CRLF, a header, a drive letter, back slashes.
    const std::string windows =
        "#EXTM3U\r\n#EXTINF:123,Artist - One\r\nE:\\Music\\One.mp3\r\n\r\n  Two.ogg  \r\nsub\\Three.MP3\r\n"
        "cover.jpg\r\n\\Top.ogg\r\n";
    EXPECT_EQ(riftwii::music_playlist_songs(windows, "usb:/lists/car.m3u"),
              (Songs{"usb:/Music/One.mp3", "usb:/lists/Two.ogg", "usb:/lists/sub/Three.MP3", "usb:/Top.ogg"}));
    // Unix ends, a byte order mark, a lone '\r', a climb that is dropped.
    const std::string unix_text = "\xEF\xBB\xBF/music/a.ogg\nb.mp3\rc/../../d.mp3\n";
    EXPECT_EQ(riftwii::music_playlist_songs(unix_text, "sd:/l.m3u8"), (Songs{"sd:/music/a.ogg", "sd:/b.mp3"}));
    // At most so many.
    EXPECT_EQ(riftwii::music_playlist_songs("a.ogg\nb.ogg\nc.ogg\n", "sd:/l.m3u", 2), (Songs{"sd:/a.ogg", "sd:/b.ogg"}));
    EXPECT_TRUE(riftwii::music_playlist_songs("", "sd:/l.m3u").empty());
    EXPECT_EQ(riftwii::music_playlist_songs("/Music/song.mp3\n", "sd:/lists/car.m3u"),
              (Songs{"sd:/Music/song.mp3"}));
    EXPECT_EQ(riftwii::music_playlist_songs("/Music/song.mp3\n", "usb:/lists/car.m3u8"),
              (Songs{"usb:/Music/song.mp3"}));
}

static void TestPlaylistSizeLimit() {
    const std::size_t limit = riftwii::kMaxMusicPlaylistBytes;
    for (std::size_t size : {std::size_t(0), limit - 1, limit, limit + 1, limit + 4096}) {
        std::FILE* file = std::tmpfile();
        EXPECT_TRUE(file != nullptr);
        if (!file) continue;
        const std::string contents(size, '#');
        EXPECT_EQ(std::fwrite(contents.data(), 1, contents.size(), file), contents.size());
        std::rewind(file);
        std::string text = "old contents";
        EXPECT_EQ(riftwii::music_read_playlist(file, text), size <= limit);
        EXPECT_EQ(text, size <= limit ? contents : std::string());
        std::fclose(file);
    }
}

// A pretend music player: which songs were read, and what each one does.
struct PretendPlayer {
    bool mp3_addon = true;
    std::set<std::string> damaged;
    Songs read;

    riftwii::MusicTry play(const std::string& song) {
        read.push_back(song);
        const bool is_mp3 = riftwii::music_format(song) == MusicFormat::Mp3;
        if (is_mp3 && !mp3_addon) return riftwii::MusicTry::Mp3Unavailable;
        if (damaged.count(song) != 0) return riftwii::MusicTry::SongFailed;
        return riftwii::MusicTry::Playing;
    }
};

static bool TryBatch(riftwii::MusicScan& scan, const Songs& songs, std::size_t& song_at, PretendPlayer& player) {
    return riftwii::music_try_song_batch(scan, songs, song_at,
                                         [&](const std::string& song) { return player.play(song); });
}

static Songs NumberedSongs(std::size_t count, const std::string& extension) {
    Songs songs;
    for (std::size_t i = 1; i <= count; ++i) songs.push_back(std::to_string(i) + extension);
    return songs;
}

static void TestSongBatches() {
    // Eight damaged songs must not hide the playable ninth one.
    Songs songs = NumberedSongs(10, ".ogg");
    PretendPlayer player;
    player.damaged.insert(songs.begin(), songs.begin() + 8);
    riftwii::MusicScan scan;
    riftwii::music_begin_scan(scan, songs.size());
    std::size_t song_at = 0;
    EXPECT_TRUE(!TryBatch(scan, songs, song_at, player));
    EXPECT_EQ(player.read.size(), 8u);
    EXPECT_EQ(scan.remaining, 2u);
    EXPECT_TRUE(TryBatch(scan, songs, song_at, player));
    EXPECT_EQ(player.read.size(), 9u);
    EXPECT_EQ(song_at, 8u);
    EXPECT_EQ(scan.remaining, 0u);

    // Every song is tried once, from the middle round to the start,
    // including the final short batch.
    songs = NumberedSongs(19, ".ogg");
    player = PretendPlayer();
    player.damaged.insert(songs.begin(), songs.end());
    riftwii::music_begin_scan(scan, songs.size());
    song_at = 5;
    EXPECT_TRUE(!TryBatch(scan, songs, song_at, player));
    EXPECT_EQ(scan.remaining, 11u);
    EXPECT_TRUE(!TryBatch(scan, songs, song_at, player));
    EXPECT_EQ(scan.remaining, 3u);
    EXPECT_TRUE(!TryBatch(scan, songs, song_at, player));
    EXPECT_EQ(scan.remaining, 0u);
    EXPECT_EQ(player.read.size(), 19u);
    EXPECT_EQ(player.read.front(), "6.ogg");
    EXPECT_EQ(std::set<std::string>(player.read.begin(), player.read.end()).size(), 19u);
    // A scan that is over tries nothing more.
    EXPECT_TRUE(!TryBatch(scan, songs, song_at, player));
    EXPECT_EQ(player.read.size(), 19u);

    // No songs at all.
    riftwii::music_begin_scan(scan, 1);
    EXPECT_TRUE(!TryBatch(scan, Songs{}, song_at, player));
    EXPECT_EQ(scan.remaining, 0u);
}

static void TestMp3AddonMissing() {
    // Only MP3s: the first one shows the add-on is missing, and the other 26
    // are not read. One call is enough to give up on the list.
    const Songs only_mp3 = NumberedSongs(27, ".mp3");
    PretendPlayer player;
    player.mp3_addon = false;
    riftwii::MusicScan scan;
    riftwii::music_begin_scan(scan, only_mp3.size());
    std::size_t song_at = 0;
    EXPECT_TRUE(!TryBatch(scan, only_mp3, song_at, player));
    EXPECT_EQ(player.read, (Songs{"1.mp3"}));
    EXPECT_EQ(scan.remaining, 0u);

    // MP3 and Ogg mixed: the Ogg behind 20 MP3s plays in the first call, as
    // skipped songs are not among the eight tried. The extension's case
    // doesn't matter.
    Songs mixed = NumberedSongs(20, ".MP3");
    mixed.push_back("last.ogg");
    player.read.clear();
    riftwii::music_begin_scan(scan, mixed.size());
    song_at = 0;
    EXPECT_TRUE(TryBatch(scan, mixed, song_at, player));
    EXPECT_EQ(player.read, (Songs{"1.MP3", "last.ogg"}));
    EXPECT_EQ(song_at, 20u);

    // The rest of the scan remembers it, in a later batch too: eight tries
    // go on the MP3 and seven damaged Oggs, then the MP3s are skipped.
    Songs long_list = {"first.mp3"};
    for (const std::string& song : NumberedSongs(7, ".ogg")) long_list.push_back(song);
    for (const std::string& song : NumberedSongs(10, ".mp3")) long_list.push_back(song);
    long_list.push_back("last.ogg");
    player.read.clear();
    player.damaged.insert(long_list.begin() + 1, long_list.begin() + 8);
    riftwii::music_begin_scan(scan, long_list.size());
    song_at = 0;
    EXPECT_TRUE(!TryBatch(scan, long_list, song_at, player));
    EXPECT_EQ(player.read.size(), 8u);
    EXPECT_TRUE(TryBatch(scan, long_list, song_at, player));
    EXPECT_EQ(player.read.size(), 9u);
    EXPECT_EQ(player.read.back(), "last.ogg");

    // With only skipped songs left after eight tries, the scan ends in the
    // same call.
    long_list.pop_back();
    player.read.clear();
    riftwii::music_begin_scan(scan, long_list.size());
    song_at = 0;
    EXPECT_TRUE(!TryBatch(scan, long_list, song_at, player));
    EXPECT_EQ(player.read.size(), 8u);
    EXPECT_EQ(scan.remaining, 0u);

    // From the middle of a list round to its start: the MP3s on both sides
    // are skipped.
    const Songs around = {"a.mp3", "b.ogg", "c.mp3", "d.mp3"};
    player.read.clear();
    riftwii::music_begin_scan(scan, around.size());
    song_at = 2;
    EXPECT_TRUE(TryBatch(scan, around, song_at, player));
    EXPECT_EQ(player.read, (Songs{"c.mp3", "b.ogg"}));
    EXPECT_EQ(song_at, 1u);

    // The limit of eight still holds with skipped MP3s between damaged Oggs:
    // the MP3 and seven Oggs, then the other three.
    Songs alternating;
    for (const std::string& song : NumberedSongs(10, ".ogg")) {
        alternating.push_back(song + ".mp3");
        alternating.push_back(song);
        player.damaged.insert(song);
    }
    player.read.clear();
    riftwii::music_begin_scan(scan, alternating.size());
    song_at = 0;
    EXPECT_TRUE(!TryBatch(scan, alternating, song_at, player));
    EXPECT_EQ(player.read.size(), 8u);
    EXPECT_TRUE(scan.remaining > 0);
    EXPECT_TRUE(!TryBatch(scan, alternating, song_at, player));
    EXPECT_EQ(player.read.size(), 11u);
    EXPECT_EQ(scan.remaining, 0u);
}

static void TestDamagedMp3() {
    // With the add-on there, one damaged MP3 is skipped on its own.
    const Songs songs = {"damaged.mp3", "good.mp3", "other.ogg"};
    PretendPlayer player;
    player.damaged.insert("damaged.mp3");
    riftwii::MusicScan scan;
    riftwii::music_begin_scan(scan, songs.size());
    std::size_t song_at = 0;
    EXPECT_TRUE(TryBatch(scan, songs, song_at, player));
    EXPECT_EQ(player.read, (Songs{"damaged.mp3", "good.mp3"}));
    EXPECT_EQ(song_at, 1u);
    EXPECT_TRUE(!scan.mp3_unavailable);
}

static void TestMp3AddonComesBack() {
    // Missing in one scan, there in the next: MP3s are tried again.
    const Songs songs = NumberedSongs(3, ".mp3");
    PretendPlayer player;
    player.mp3_addon = false;
    riftwii::MusicScan scan;
    riftwii::music_begin_scan(scan, songs.size());
    std::size_t song_at = 0;
    EXPECT_TRUE(!TryBatch(scan, songs, song_at, player));
    EXPECT_TRUE(scan.mp3_unavailable);

    player.mp3_addon = true;
    player.read.clear();
    riftwii::music_begin_scan(scan, songs.size());
    EXPECT_TRUE(TryBatch(scan, songs, song_at, player));
    EXPECT_EQ(player.read, (Songs{"1.mp3"}));
    EXPECT_EQ(song_at, 0u);

    // The same in a mixed list, once the Ogg song has ended.
    const Songs mixed = {"a.mp3", "b.ogg", "c.mp3"};
    player.mp3_addon = false;
    riftwii::music_begin_scan(scan, mixed.size());
    song_at = 0;
    EXPECT_TRUE(TryBatch(scan, mixed, song_at, player));
    EXPECT_EQ(song_at, 1u);
    player.mp3_addon = true;
    riftwii::music_begin_scan(scan, mixed.size());
    song_at = 2;
    EXPECT_TRUE(TryBatch(scan, mixed, song_at, player));
    EXPECT_EQ(player.read.back(), "c.mp3");
}

static void TestFolders() {
    // A pretend card: folder -> its entries.
    std::map<std::string, std::vector<riftwii::MusicFolderEntry>> card;
    card["sd:/music"] = {{"b.ogg", false}, {"a.mp3", false}, {"._a.mp3", false}, {"notes.txt", false},
                         {"Album", true}, {".hidden", true}};
    card["sd:/music/Album"] = {{"x.OGG", false}, {"Deeper", true}};
    card["sd:/music/Album/Deeper"] = {{"y.mp3", false}};
    card["sd:/music/.hidden"] = {{"z.mp3", false}};
    const riftwii::MusicFolderLister lister = [&](const std::string& folder, std::vector<riftwii::MusicFolderEntry>& out) {
        auto it = card.find(folder);
        if (it == card.end()) return false;
        out = it->second;
        return true;
    };
    EXPECT_EQ(riftwii::music_folder_songs("sd:/music/", lister),
              (Songs{"sd:/music/Album/Deeper/y.mp3", "sd:/music/Album/x.OGG", "sd:/music/a.mp3", "sd:/music/b.ogg"}));
    // One folder down only.
    EXPECT_EQ(riftwii::music_folder_songs("sd:/music/", lister, 1),
              (Songs{"sd:/music/Album/x.OGG", "sd:/music/a.mp3", "sd:/music/b.ogg"}));
    // That folder alone.
    EXPECT_EQ(riftwii::music_folder_songs("sd:/music/", lister, 0), (Songs{"sd:/music/a.mp3", "sd:/music/b.ogg"}));
    EXPECT_EQ(riftwii::music_folder_songs("sd:/music/", lister, 3, 1).size(), 1u);
    EXPECT_TRUE(riftwii::music_folder_songs("sd:/none/", lister).empty());
}

static void TestShuffle() {
    const Songs songs = {"a", "b", "c", "d", "e", "f", "g", "h"};
    Songs once = songs;
    riftwii::music_shuffle(once, 1234);
    Songs again = songs;
    riftwii::music_shuffle(again, 1234);
    EXPECT_EQ(once, again);  // a seed gives one order
    Songs sorted = once;
    std::sort(sorted.begin(), sorted.end());
    EXPECT_EQ(sorted, songs);  // nothing lost or doubled
    // Different seeds give different orders, now and then at least.
    std::set<Songs> orders;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        Songs s = songs;
        riftwii::music_shuffle(s, seed);
        orders.insert(s);
    }
    EXPECT_TRUE(orders.size() > 10);
    // A new round never starts on the song the last one ended on.
    for (std::uint32_t seed = 1; seed <= 200; ++seed) {
        Songs s = songs;
        riftwii::music_shuffle(s, seed, "c");
        EXPECT_TRUE(s.front() != "c");
    }
    Songs one = {"only"};
    riftwii::music_shuffle(one, 5, "only");
    EXPECT_EQ(one, Songs{"only"});
    Songs none;
    riftwii::music_shuffle(none, 5, "x");
    EXPECT_TRUE(none.empty());
}

static void TestSettingsFile() {
    riftwii::LoaderSettings s;
    EXPECT_EQ(s.music_file, "");
    s.parse("music_file = usb:/Music/\n");
    EXPECT_EQ(s.music_file, "usb:/Music/");
    EXPECT_TRUE(s.serialize().find("music_file = usb:/Music/\n") != std::string::npos);
    // Something it cannot play is left out, and the old pick kept.
    s.parse("music_file = sd:/notes.txt\n");
    EXPECT_EQ(s.music_file, "usb:/Music/");
    s.parse("music_file = \n");
    EXPECT_EQ(s.music_file, "");
    riftwii::LoaderSettings spaced;
    spaced.parse("music_file = sd:/My Music/Best Of.mp3\n");
    EXPECT_EQ(spaced.music_file, "sd:/My Music/Best Of.mp3");
}

int main() {
    TestFormats();
    TestChoices();
    TestPlaylists();
    TestPlaylistSizeLimit();
    TestSongBatches();
    TestMp3AddonMissing();
    TestDamagedMp3();
    TestMp3AddonComesBack();
    TestFolders();
    TestShuffle();
    TestSettingsFile();
    if (g_failures) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "musiclist: all passed" << std::endl;
    return 0;
}

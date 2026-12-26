// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The games Home remembers from its last look at the drives
// (riftwii/homelist.hpp): the file written and read back, and every way a
// file that is not whole, or not RiftWii's, gives no games.
#include <iostream>
#include <string>
#include <vector>

#include "riftwii/homelist.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) EXPECT_TRUE((a) == (b))

using riftwii::RememberedGame;
using riftwii::RememberedUsb;
using riftwii::RememberedHome;
using riftwii::ChannelPlace;
using riftwii::RememberedChannel;
using Games = std::vector<RememberedGame>;

static RememberedGame Game(bool usb, const std::string& id, const std::string& name, const std::string& path) {
    RememberedGame game;
    game.usb = usb;
    game.id = id;
    game.name = name;
    game.path = path;
    return game;
}

static bool Same(const RememberedGame& a, const RememberedGame& b) {
    return a.usb == b.usb && a.id == b.id && a.disc_number == b.disc_number && a.gamecube == b.gamecube &&
           a.has_mods == b.has_mods && a.name == b.name && a.path == b.path && a.patch_source == b.patch_source &&
           a.revision == b.revision && a.title == b.title;
}

// A few games of every kind Home lists from a drive.
static Games Library() {
    Games games;
    games.push_back(Game(true, "RMCE01", "Mario Kart Wii", "usb:/wbfs/Mario Kart Wii [RMCE01]/RMCE01.wbfs"));
    games.back().has_mods = true;
    games.back().title = "MarioKart Wii";
    games.push_back(Game(false, "GALE01", "Super Smash Bros. Melee", "sd:/games/Melee/game.iso"));
    games.back().gamecube = true;
    games.back().revision = 2;
    games.push_back(Game(true, "GM4E01", "Mario Kart: Double Dash!!", "usb2:/games/Double Dash/disc2.iso"));
    games.back().gamecube = true;
    games.back().has_mods = true;
    games.back().disc_number = 1;
    // A drive formatted as WBFS: the game is a slot, not a file.
    games.push_back(Game(true, "SMNE01", "New Super Mario Bros. Wii", "usb:/wbfs slot 12"));
    // A patch-only GameCube mod, listed as the game it makes.
    games.push_back(Game(false, "GZLE99", "Wind Waker: a mod", "sd:/games/mods/mod.xdelta"));
    games.back().gamecube = true;
    games.back().patch_source = "usb:/games/Wind Waker/game.iso";
    // A name in another script, and one with spaces at its ends.
    games.push_back(Game(false, "RSBJ01", "大乱闘スマッシュブラザーズX", "sd:/wbfs/RSBJ01.wbfs"));
    games.push_back(Game(false, "R8PE01", " Super Paper Mario ", "sd:/wbfs/Super Paper Mario [R8PE01]/R8PE01.wbfs"));
    // A WiiWare-style four-character ID in an image's name.
    games.push_back(Game(true, "WBME", "A four-letter game", "usb:/wbfs/WBME.wbfs"));
    return games;
}

static RememberedHome Home(const Games& games) {
    RememberedHome home;
    home.games = games;
    home.usb = RememberedUsb::Games;
    home.complete = true;
    return home;
}

static void TestRoundTrip() {
    const Games games = Library();
    const std::string text = riftwii::serialize_home_list(Home(games));
    RememberedHome home;
    const Games& read = home.games;
    EXPECT_TRUE(riftwii::parse_home_list(text, home));
    EXPECT_EQ(read.size(), games.size());
    for (std::size_t i = 0; i < games.size() && i < read.size(); ++i) EXPECT_TRUE(Same(games[i], read[i]));
    // Written again, the same file: Home writes the card only when the
    // games changed.
    EXPECT_EQ(riftwii::serialize_home_list(home), text);

    // No games: still a whole file, and it reads as none.
    const std::string empty = riftwii::serialize_home_list({});
    EXPECT_TRUE(riftwii::parse_home_list(empty, home));
    EXPECT_TRUE(read.empty());

    // Windows line ends (the file opened and saved on a computer).
    std::string crlf;
    for (const char c : text) {
        if (c == '\n') crlf += '\r';
        crlf += c;
    }
    EXPECT_TRUE(riftwii::parse_home_list(crlf, home));
    EXPECT_EQ(read.size(), games.size());
}

// A game that cannot be written as one line, or whose path is not on the
// drive it says, is left out; the rest are kept.
static void TestGamesLeftOut() {
    Games games = Library();
    const std::size_t good = games.size();
    games.push_back(Game(true, "RMCE01", "Tab\tin its name", "usb:/wbfs/RMCE01.wbfs"));
    games.push_back(Game(true, "RMCE01", "Line\nbreak", "usb:/wbfs/RMCE01.wbfs"));
    games.push_back(Game(true, "RMCE01", "", "usb:/wbfs/RMCE01.wbfs"));
    games.push_back(Game(true, "", "No ID", "usb:/wbfs/x.wbfs"));
    games.push_back(Game(true, "RMCE012", "ID too long", "usb:/wbfs/x.wbfs"));
    games.push_back(Game(true, "RM/E01", "A slash in its ID", "usb:/wbfs/x.wbfs"));
    games.push_back(Game(true, "RM E01", "A space in its ID", "usb:/wbfs/x.wbfs"));
    games.push_back(Game(true, "RMCE01", "Says USB, is on the card", "sd:/wbfs/RMCE01.wbfs"));
    games.push_back(Game(false, "RMCE01", "Says the card, is on USB", "usb:/wbfs/RMCE01.wbfs"));
    games.push_back(Game(false, "RMCE01", "No drive at all", "/wbfs/RMCE01.wbfs"));
    games.push_back(Game(true, "RMCE01", "No such partition name", "usb0:/wbfs/RMCE01.wbfs"));
    games.push_back(Game(false, "RMCE01", "A tab in its path", "sd:/wbfs/a\tb.wbfs"));
    games.push_back(Game(false, "RMCE01", "Path too long", "sd:/" + std::string(riftwii::kHomeListMaxPath, 'a')));
    games.push_back(Game(false, "RMCE01", std::string(riftwii::kHomeListMaxName + 1, 'n'), "sd:/wbfs/RMCE01.wbfs"));
    games.push_back(Game(false, "GZLE99", "Its original is nowhere", "sd:/games/mod.xdelta"));
    games.back().patch_source = "games/original.iso";
    for (std::size_t i = good; i < games.size(); ++i) EXPECT_FALSE(riftwii::remembered_game_valid(games[i]));
    for (std::size_t i = 0; i < good; ++i) EXPECT_TRUE(riftwii::remembered_game_valid(games[i]));

    RememberedHome read;
    EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(Home(games)), read));
    EXPECT_EQ(read.games.size(), good);
}

static std::string Lines(const std::vector<std::string>& lines) {
    std::string text;
    for (const std::string& line : lines) text += line + "\n";
    return text;
}

static const char* const kGameLine = "usb\tRMCE01\t0\tm\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t";
static const char* const kWholeGameLine = "usb\tRMCE01\t0\tm\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t\t1\tMarioKart Wii";

// A file that is not whole, or not as RiftWii writes it, gives no games.
static void TestRefusedFiles() {
    RememberedHome home;
    const Games& read = home.games;
    EXPECT_TRUE(riftwii::parse_home_list(Lines({"homelist 1", kGameLine, "end 1"}), home));
    EXPECT_EQ(read.size(), std::size_t(1));
    EXPECT_TRUE(home.channels.empty() && !home.complete);
    // An older list says nothing of the USB drive: the drives are read.
    EXPECT_TRUE(home.usb == RememberedUsb::Unread);
    EXPECT_TRUE(read.size() == 1 && read[0].usb && read[0].has_mods && !read[0].gamecube && read[0].id == "RMCE01");

    const std::vector<std::vector<std::string>> refused = {
        {},                                                     // an empty file
        {"homelist 1", kGameLine},                              // cut short: no count
        {"homelist 1", kGameLine, "end 2"},                     // a game lost
        {"homelist 1", kGameLine, kGameLine, "end 1"},          // one more than counted
        {"homelist 1", kGameLine, "end"},                       // no count on the last line
        {"homelist 1", kGameLine, "end 01"},
        {"homelist 1", kGameLine, "end 1", kGameLine},          // games after the count
        {"homelist 1", kGameLine, "end 1", "end 1"},
        {"homelist 5", kGameLine, "end 1"},                     // another version's file
        {"homelist 4", "library\twhole", "usb-drive\tgames", kWholeGameLine, "end 1"},  // no names line
        {"homelist 4", "library\twhole", "usb-drive\tgames", "end 0"},
        {"homelist 4", "library\twhole", "usb-drive\tgames", "names\t../x", "end 0"},
        {"homelist 4", "library\twhole", "names\ten", "usb-drive\tgames", "end 0"},
        {"homelist 4", "usb-drive\tgames", "names\ten", "end 0"},                      // no library line
        {"homelist 4", "library\tmost", "usb-drive\tgames", "names\ten", "end 0"},
        {"homelist 3", kWholeGameLine, "end 1"},                // no USB drive line
        {"homelist 3", "end 0"},
        {"homelist 3", "usb-drive\tmaybe", kWholeGameLine, "end 1"},
        {"homelist 3", kWholeGameLine, "usb-drive\tgames", "end 1"},
        {"homelist 3", "usb-drive\tgames", "usb-drive\tgames", "end 0"},
        {"homelist 2", "usb-drive\tgames", "end 0"},            // not in version 2
        {"homelist 3", "usb-drive\tgames", kGameLine, "end 1"}, // an older game line
        {"homelist 2", kWholeGameLine, "end 1"},                // a newer one
        {"homelist 3", "usb-drive\tgames", std::string(kGameLine) + "\t256\t", "end 1"},  // no such revision
        {"homelist 3", "usb-drive\tgames", std::string(kGameLine) + "\t\t", "end 1"},
        {kGameLine, "end 1"},                                   // no first line
        {"homelist 1", "usb\tRMCE01\t0\tm\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs", "end 1"},        // six fields
        {"homelist 1", std::string(kGameLine) + "\textra", "end 1"},                                 // eight
        {"homelist 1", "disc\tRMCE01\t0\t-\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},     // no such drive
        {"homelist 1", "usb\tRMCE01\t256\t-\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},    // no such disc
        {"homelist 1", "usb\tRMCE01\t-1\t-\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},
        {"homelist 1", "usb\tRMCE01\t\t-\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},
        {"homelist 1", "usb\tRMCE01\t0\tx\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},      // an unknown mark
        {"homelist 1", "usb\tRMCE01\t0\tmm\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},     // a mark twice
        {"homelist 1", "usb\tRMCE01\t0\t\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},       // no marks field
        {"homelist 1", "usb\tRMCE01\t0\t-\tMario Kart Wii\tsd:/wbfs/RMCE01.wbfs\t", "end 1"},       // the wrong drive
        {"homelist 1", "usb\tRMCE01\t0\t-\t\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},                    // no name
        {"homelist 1", "usb\t../../x\t0\t-\tMario Kart Wii\tusb:/wbfs/RMCE01.wbfs\t", "end 1"},     // an ID that climbs
        {"homelist 1", "some other text", "end 0"},
    };
    for (std::size_t i = 0; i < refused.size(); ++i) {
        home.games = Library();
        const bool parsed = riftwii::parse_home_list(Lines(refused[i]), home);
        if (parsed || !read.empty()) {
            std::cerr << "FAILED: refused file " << i << " was read" << std::endl;
            g_failures++;
        }
    }

    // Comments and blank lines are passed over, wherever they are.
    EXPECT_TRUE(riftwii::parse_home_list(Lines({"# a comment", "", "homelist 1", "# another", kGameLine, "", "end 1", ""}),
                                         home));
    EXPECT_EQ(read.size(), std::size_t(1));
}

// The limits: a file past them is not RiftWii's.
static void TestLimits() {
    Games games;
    for (std::size_t i = 0; i < riftwii::kHomeListMaxGames + 5; ++i) {
        games.push_back(Game(i % 2 == 0, "RMCE01", "Game " + std::to_string(i),
                             (i % 2 == 0 ? "usb:/wbfs/" : "sd:/wbfs/") + std::to_string(i) + ".wbfs"));
    }
    const std::string text = riftwii::serialize_home_list(Home(games));
    RememberedHome home;
    const Games& read = home.games;
    EXPECT_TRUE(riftwii::parse_home_list(text, home));
    EXPECT_EQ(read.size(), riftwii::kHomeListMaxGames);
    EXPECT_TRUE(text.size() <= riftwii::kHomeListMaxBytes);

    // One game more than the most, counted honestly: refused.
    std::string over = "homelist 1\n";
    for (std::size_t i = 0; i <= riftwii::kHomeListMaxGames; ++i) over += std::string(kGameLine) + "\n";
    over += "end " + std::to_string(riftwii::kHomeListMaxGames + 1) + "\n";
    EXPECT_FALSE(riftwii::parse_home_list(over, home));
    EXPECT_TRUE(read.empty());

    // A file larger than the most bytes is not looked at.
    std::string huge = "homelist 1\n";
    huge += "# " + std::string(riftwii::kHomeListMaxBytes, 'x') + "\n";
    huge += "end 0\n";
    EXPECT_FALSE(riftwii::parse_home_list(huge, home));
}

// Long names and paths: the file stops short of the byte limit rather than
// writing one that is refused when read back.
static void TestByteLimit() {
    Games games;
    for (std::size_t i = 0; i < 4000; ++i) {
        games.push_back(Game(false, "RMCE01", std::string(riftwii::kHomeListMaxName, 'n'),
                             "sd:/wbfs/" + std::string(900, 'p') + std::to_string(i) + ".wbfs"));
    }
    const std::string text = riftwii::serialize_home_list(Home(games));
    EXPECT_TRUE(text.size() <= riftwii::kHomeListMaxBytes);
    RememberedHome home;
    const Games& read = home.games;
    EXPECT_TRUE(riftwii::parse_home_list(text, home));
    EXPECT_TRUE(!read.empty() && read.size() < games.size());
    for (std::size_t i = 0; i < read.size(); ++i) EXPECT_TRUE(Same(read[i], games[i]));
}

// What the last look found of the USB drive, which a start that keeps the
// list goes by.
static void TestUsbDrive() {
    RememberedHome home = Home(Library());
    RememberedHome read;
    for (const RememberedUsb usb : {RememberedUsb::Unread, RememberedUsb::None, RememberedUsb::Games}) {
        home.usb = usb;
        EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(home), read));
        EXPECT_TRUE(read.usb == usb);
        EXPECT_EQ(read.games.size(), home.games.size());
    }
    EXPECT_TRUE(riftwii::parse_home_list(Lines({"homelist 3", "usb-drive\tgames", kWholeGameLine, "end 1"}), read));
    EXPECT_TRUE(read.usb == RememberedUsb::Games && read.games.size() == 1);
    // Before version 4 the list lacks the channels and emulator games.
    EXPECT_FALSE(read.complete);
    EXPECT_TRUE(riftwii::parse_home_list(Lines({"homelist 3", "usb-drive\textras", kWholeGameLine, "end 1"}), read));
    EXPECT_TRUE(read.usb == RememberedUsb::Games && !read.complete);
    EXPECT_TRUE(read.games.size() == 1 && read.games[0].revision == 1 && read.games[0].title == "MarioKart Wii");

    // A title that can't be in a line is left out, not its game.
    home.usb = RememberedUsb::Games;
    home.games.front().title = "Tab\tin it";
    EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(home), read));
    EXPECT_TRUE(read.usb == RememberedUsb::Games);
    EXPECT_TRUE(read.games.size() == home.games.size() && read.games.front().title.empty());

    // A list that lost a game is not the whole library. What it says of the
    // USB drive stands: with games on USB turned off, that line is not looked
    // at, and the loss must still be seen.
    home.games.push_back(Game(true, "RMCE01", "Tab\tin its name", "usb:/wbfs/RMCE01.wbfs"));
    EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(home), read));
    EXPECT_TRUE(!read.complete && read.usb == RememberedUsb::Games);
    home.games.assign(riftwii::kHomeListMaxGames + 1, Library().front());
    EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(home), read));
    EXPECT_TRUE(!read.complete && read.usb == RememberedUsb::Games);
    // One that was not whole to begin with (a place could not be read).
    home = Home(Library());
    home.complete = false;
    EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(home), read));
    EXPECT_TRUE(!read.complete && read.games.size() == home.games.size());

    const auto after = riftwii::remembered_usb_after_look;
    const RememberedHome nothing;
    EXPECT_TRUE(after(true, true, false, nullptr) == RememberedUsb::None);
    EXPECT_TRUE(after(false, true, false, nullptr) == RememberedUsb::Games);
    EXPECT_TRUE(after(false, true, true, nullptr) == RememberedUsb::Unread);
    // Never a drive: none, so no start waits for one.
    EXPECT_TRUE(after(false, false, false, nullptr) == RememberedUsb::None);
    EXPECT_TRUE(after(false, false, false, &nothing) == RememberedUsb::None);
    // A drive that did not answer this once is looked for at the next
    // start, and given up when it is still not there then.
    RememberedHome before = Home(Library());
    before.usb = RememberedUsb::Unread;
    EXPECT_TRUE(after(false, false, false, &before) == RememberedUsb::Unread);
    before.games.clear();
    EXPECT_TRUE(after(false, false, false, &before) == RememberedUsb::None);
    before.usb = RememberedUsb::Games;
    EXPECT_TRUE(after(false, false, false, &before) == RememberedUsb::Unread);
}

static bool SameChannel(const RememberedChannel& a, const RememberedChannel& b) {
    return a.title_id == b.title_id && a.game_id == b.game_id && a.playable == b.playable && a.non_game == b.non_game &&
           a.wfs == b.wfs && a.hidden == b.hidden && a.place == b.place && a.name == b.name && a.path == b.path && a.banner == b.banner && a.folder == b.folder &&
           a.size == b.size && a.modified == b.modified;
}

static RememberedChannel Channel(ChannelPlace place, const std::string& path) {
    RememberedChannel channel;
    channel.title_id = 0x0001000157424d45ULL;
    channel.game_id = "WBME01";
    channel.name = "A WiiWare game";
    channel.place = place;
    channel.path = path;
    return channel;
}

static std::vector<RememberedChannel> Channels() {
    std::vector<RememberedChannel> channels;
    channels.push_back(Channel(ChannelPlace::Wii, ""));
    channels.back().banner = "/title/00010001/57424d45/content/00000000.app";
    channels.push_back(Channel(ChannelPlace::Wad, "sd:/wiiware/game.wad"));
    channels.back().size = UINT64_MAX;
    channels.back().modified = 0x59991234;
    channels.back().folder = "sd:/nands/gx";
    channels.push_back(Channel(ChannelPlace::Wad, "usb2:/wiiware/other.wad"));
    channels.back().hidden = true;
    channels.push_back(Channel(ChannelPlace::EmuNand, "sd:/nands/01"));
    channels.push_back(Channel(ChannelPlace::MovedToCard, "sd:/private/wii/title/WBME/content.bin"));
    channels.back().playable = false;
    // A Nintendo channel, which is no game.
    channels.push_back(Channel(ChannelPlace::Wii, ""));
    channels.back().title_id = 0x0001000148414141ULL;
    channels.back().game_id = "HAAA01";
    channels.back().non_game = true;
    return channels;
}

static void TestChannels() {
    RememberedHome mixed = Home(Library());
    mixed.language = "en";
    mixed.channels = Channels();
    const std::string text = riftwii::serialize_home_list(mixed);
    RememberedHome read;
    EXPECT_TRUE(riftwii::parse_home_list(text, read));
    EXPECT_TRUE(read.complete && read.usb == RememberedUsb::Games && read.language == "en");
    EXPECT_EQ(read.games.size(), mixed.games.size());
    EXPECT_EQ(read.channels.size(), mixed.channels.size());
    for (std::size_t i = 0; i < read.channels.size() && i < mixed.channels.size(); ++i)
        EXPECT_TRUE(SameChannel(read.channels[i], mixed.channels[i]));
    EXPECT_EQ(riftwii::serialize_home_list(read), text);

    // One that can't be written: the list says it is not the whole library.
    std::vector<RememberedChannel> bad(11, Channel(ChannelPlace::Wad, "sd:/wiiware/game.wad"));
    bad[0].path.clear();
    bad[1].path = "/wiiware/game.wad";
    bad[2].path = "sd:/wiiware/a\tb.wad";
    bad[3].name = "Tab\tin a name";
    bad[4].game_id = "WBMP01";
    bad[5].title_id = 0x0001000257424d45ULL;
    bad[6] = Channel(ChannelPlace::Wii, "sd:/nands/01");
    bad[7] = Channel(ChannelPlace::EmuNand, "usb:/nands/01");
    bad[8].banner = "title/00010001";
    bad[9].folder = "usb:/nands/01";
    bad[10] = Channel(ChannelPlace::EmuNand, "sd:/nands/01");
    bad[10].folder = "sd:/nands/01";
    for (const RememberedChannel& channel : bad) {
        EXPECT_FALSE(riftwii::remembered_channel_valid(channel));
        RememberedHome lost = mixed;
        lost.channels.push_back(channel);
        EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(lost), read));
        EXPECT_TRUE(!read.complete && read.channels.size() == mixed.channels.size());
    }

    const std::string head = "channel\t0001000157424d45\tWBME01\t";
    const std::vector<std::string> refused = {
        head + "p\twad\tName\tsd:/a.wad\t\t\t1",             // ten fields
        head + "p\twad\tName\tsd:/a.wad\t\t\t1\t2\t3",       // twelve
        head + "\twad\tName\tsd:/a.wad\t\t\t1\t2",            // no marks
        head + "pp\twad\tName\tsd:/a.wad\t\t\t1\t2",          // a mark twice
        head + "x\twad\tName\tsd:/a.wad\t\t\t1\t2",           // an unknown one
        head + "p\tdisc\tName\tsd:/a.wad\t\t\t1\t2",          // no such place
        head + "p\twad\tName\tsd:/a.wad\t\t\t-1\t2",
        head + "p\twad\tName\tsd:/a.wad\t\t\t1\t",
        "wad\t0001000157424d45\tWBME01\tAn older line",
    };
    for (const std::string& line : refused) {
        read = mixed;
        EXPECT_FALSE(riftwii::parse_home_list(Lines({"homelist 4", "library\twhole", "usb-drive\tgames", "names\ten", line, "end 1"}), read));
        EXPECT_TRUE(read.games.empty() && read.channels.empty() && !read.complete);
    }
    // The line those are made from is a good one.
    EXPECT_TRUE(riftwii::parse_home_list(Lines({"homelist 4", "library\twhole", "usb-drive\tgames", "names\ten",
                                                head + "p\twad\tName\tsd:/a.wad\t\t\t1\t2", "end 1"}), read));
    mixed.channels.assign(riftwii::kHomeListMaxChannels + 1, Channels()[1]);
    EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(mixed), read));
    EXPECT_TRUE(read.channels.size() == riftwii::kHomeListMaxChannels && !read.complete);
}

static void TestEmulators() {
    RememberedHome home = Home({});
    std::string every_byte;
    for (int byte = 1; byte < 256; ++byte) every_byte += static_cast<char>(byte);
    home.emulators = {{false, "sd:/apps/rift64", "sd:/apps/rift64/boot.dol", "name = Rift64\r\nroms = sd:/rift64\\x\n"},
                      {true, "usb:/wiiflow/plugins", "", "no program: left out"},
                      {true, "usb:/wiiflow/plugins", "usb:/emu/x.dol", every_byte}};
    home.roms = {{0, "sd:/rift64/roms/A.z64"}, {2, "usb:/roms/B.sfc"}, {1, "usb:/roms/C.sfc"}, {7, "sd:/roms/D.sfc"}};
    RememberedHome read;
    EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(home), read));
    EXPECT_TRUE(!read.complete);
    EXPECT_TRUE(read.emulators.size() == 2 && read.roms.size() == 2);
    if (read.emulators.size() == 2 && read.roms.size() == 2) {
        EXPECT_TRUE(!read.emulators[0].wiiflow && read.emulators[1].wiiflow);
        EXPECT_EQ(read.emulators[0].description, home.emulators[0].description);
        EXPECT_EQ(read.emulators[1].description, every_byte);
        EXPECT_EQ(read.emulators[1].program, home.emulators[2].program);
        // It names its emulator by the place that one has in the file.
        EXPECT_TRUE(read.roms[1].emulator == 1 && read.roms[1].path == "usb:/roms/B.sfc");
    }
    const std::string text = riftwii::serialize_home_list(read);
    EXPECT_TRUE(riftwii::parse_home_list(text, read));
    EXPECT_EQ(riftwii::serialize_home_list(read), text);

    // The longest description, every byte of it written as four.
    home.emulators = {{false, "sd:/apps/x", "sd:/apps/x/boot.dol", std::string(riftwii::kHomeListMaxDescription, '\1')}};
    home.roms.clear();
    EXPECT_TRUE(riftwii::parse_home_list(riftwii::serialize_home_list(home), read));
    EXPECT_TRUE(read.complete && read.emulators.size() == 1);

    const std::string emulator = "emulator\tapp\tsd:/apps/x\tsd:/apps/x/boot.dol\t";
    const std::vector<std::vector<std::string>> refused = {
        {emulator, "end 1"},                             // no description
        {emulator + "a\\", "end 1"},                     // cut in an escape
        {emulator + "a\\q", "end 1"},
        {emulator + "a\\x0", "end 1"},
        {emulator + "a", "rom\t1\tsd:/a.z64", "end 2"},   // no such emulator
        {"rom\t0\tsd:/a.z64", "end 1"},
        {emulator + "a", "rom\t0\t/a.z64", "end 2"},
        {"emulator\tother\tsd:/apps/x\tsd:/apps/x/boot.dol\ta", "end 1"},
    };
    for (std::vector<std::string> lines : refused) {
        lines.insert(lines.begin(), {"homelist 4", "library\twhole", "usb-drive\tgames", "names\t"});
        EXPECT_FALSE(riftwii::parse_home_list(Lines(lines), read));
    }
}

// Versions 2 and 3 named the SD card's WADs without saying where they are.
static void TestOlderWads() {
    const std::string line = "wad\t0001000157424d45\tWBME01\tA WiiWare game";
    RememberedHome read;
    EXPECT_TRUE(riftwii::parse_home_list(Lines({"homelist 2", line, "end 1"}), read));
    EXPECT_TRUE(read.games.empty() && read.channels.size() == 1 && !read.complete);
    if (!read.channels.empty()) {
        EXPECT_TRUE(read.channels[0].place == ChannelPlace::Wad && read.channels[0].path.empty());
        EXPECT_EQ(read.channels[0].title_id, 0x0001000157424d45ULL);
        EXPECT_EQ(read.channels[0].name, std::string("A WiiWare game"));
    }
    EXPECT_FALSE(riftwii::parse_home_list(Lines({"homelist 1", line, "end 1"}), read));
    EXPECT_FALSE(riftwii::parse_home_list(Lines({"homelist 2", kGameLine, line, "end 1"}), read));
    const std::vector<std::string> invalid = {
        "wad\t0001000157424d4g\tWBME01\tBad hex",
        "wad\t1000157424d45\tWBME01\tShort title ID",
        "wad\t0001000257424d45\tWBME01\tNot a game channel",
        "wad\t0001000157424d45\tWBMP01\tWrong game code",
        "wad\t0001000157424d45\tWBME/1\tUnsafe identifier",
        "wad\t0001000157424d45\tWBME01\t",
        "wad\t0001000157424d45\tWBME01\tExtra\tfield",
        "wad\t0001000157424d45\tWBME01\tControl\x01",
        "wad\t0001000157424d45\tWBME01\t" + std::string(riftwii::kHomeListMaxName + 1, 'x'),
    };
    for (const std::string& bad : invalid) {
        EXPECT_FALSE(riftwii::parse_home_list(Lines({"homelist 2", kGameLine, bad, "end 2"}), read));
        EXPECT_TRUE(read.games.empty() && read.channels.empty());
    }
}

int main() {
    TestByteLimit();
    TestRoundTrip();
    TestGamesLeftOut();
    TestRefusedFiles();
    TestLimits();
    TestUsbDrive();
    TestChannels();
    TestEmulators();
    TestOlderWads();
    if (g_failures == 0) {
        std::cout << "ALL HOME LIST TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}

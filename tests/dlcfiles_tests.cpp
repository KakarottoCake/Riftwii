// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/dlcfiles.hpp"

#include <cstdint>
#include <iostream>
#include <utility>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; ++g_failures; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) EXPECT_TRUE((a) == (b))

static riftwii::Fat32Entry File(const std::string& name, bool directory = false) {
    riftwii::Fat32Entry file;
    file.name = name;
    file.is_directory = directory;
    return file;
}

static void TestContentNames() {
    const std::vector<riftwii::DlcContentRecord> records = {{0xABu, 0}, {0xE8u, 223}, {0xFFFFFFFFu, 65535}};
    riftwii::DlcContentName parsed;
    for (const char* name : {"000000e8.app", "000000E8.APP", "000000e8.ApP", "223.bin", "223.BIN"}) {
        EXPECT_TRUE(riftwii::parse_dlc_content_name(name, parsed));
        EXPECT_EQ(riftwii::dlc_content_record(parsed, records), 1u);
    }
    EXPECT_TRUE(riftwii::parse_dlc_content_name("000.bin", parsed));
    EXPECT_EQ(riftwii::dlc_content_record(parsed, records), 0u);
    EXPECT_TRUE(riftwii::parse_dlc_content_name("000000AB.app", parsed));
    EXPECT_EQ(riftwii::dlc_content_record(parsed, records), 0u);
    EXPECT_TRUE(riftwii::parse_dlc_content_name("FFFFFFFF.aPp", parsed));
    EXPECT_EQ(riftwii::dlc_content_record(parsed, records), 2u);
    // An ID must never accidentally match an index, or the reverse.
    for (const char* name : {"000000df.app", "232.bin", "999.bin"}) {
        EXPECT_TRUE(riftwii::parse_dlc_content_name(name, parsed));
        EXPECT_EQ(riftwii::dlc_content_record(parsed, records), riftwii::kDlcNoRecord);
    }
    for (const char* name : {"", "23.bin", "0223.bin", "e8.app", "0000000g.app", "000000e8.bin",
                             "000000e8.app.bak", "-23.bin", "2a3.bin", "000000e8/app", "../223.bin"}) {
        EXPECT_FALSE(riftwii::parse_dlc_content_name(name, parsed));
    }
}

static void TestContentChoice() {
    const riftwii::DlcContentRecord record{0xE8u, 223};
    std::vector<riftwii::Fat32Entry> files = {File("000000E8.ApP"), File("223.BIN", true)};
    auto choice = riftwii::choose_dlc_content(files, record);
    EXPECT_EQ(choice.file, &files[0]);
    EXPECT_EQ(choice.alternate, nullptr);
    files[1].is_directory = false;
    choice = riftwii::choose_dlc_content(files, record);
    EXPECT_EQ(choice.file, &files[1]);
    EXPECT_EQ(choice.alternate, &files[0]);
    std::swap(files[0], files[1]);
    choice = riftwii::choose_dlc_content(files, record);
    EXPECT_EQ(choice.file, &files[0]);
    EXPECT_EQ(choice.alternate, &files[1]);
    files.pop_back();
    choice = riftwii::choose_dlc_content(files, record);
    EXPECT_EQ(choice.file, &files[0]);
    EXPECT_EQ(choice.alternate, nullptr);
    EXPECT_EQ(riftwii::choose_dlc_content(files, {0x223u, 232}).file, nullptr);
}

static void TestTmdChoice() {
    std::vector<riftwii::Fat32Entry> files = {File("unpacked.TmD"), File("ignored.tmd", true), File("223.bin")};
    const riftwii::Fat32Entry* chosen = nullptr;
    std::string error;
    EXPECT_TRUE(riftwii::choose_dlc_tmd(files, chosen, error));
    EXPECT_EQ(chosen, &files[0]);
    files.push_back(File("another.TMD"));
    EXPECT_FALSE(riftwii::choose_dlc_tmd(files, chosen, error));
    EXPECT_EQ(chosen, nullptr);
    EXPECT_TRUE(error.find("unpacked.TmD") != std::string::npos);
    EXPECT_TRUE(error.find("another.TMD") != std::string::npos);
    EXPECT_TRUE(error.find("title.tmd") != std::string::npos);
    files.push_back(File("TiTlE.TmD"));
    EXPECT_TRUE(riftwii::choose_dlc_tmd(files, chosen, error));
    EXPECT_EQ(chosen, &files.back());
    EXPECT_TRUE(error.empty());
    std::swap(files.front(), files.back());
    EXPECT_TRUE(riftwii::choose_dlc_tmd(files, chosen, error));
    EXPECT_EQ(chosen, &files.front());
    files = {File("title.tmd", true), File("metadata.tmd.bak")};
    EXPECT_FALSE(riftwii::choose_dlc_tmd(files, chosen, error));
    EXPECT_EQ(chosen, nullptr);
    EXPECT_FALSE(error.empty());
}

static void TestInstalledNames() {
    EXPECT_EQ(riftwii::dlc_content_file_name(0, 0x100), std::string("000.bin"));
    EXPECT_EQ(riftwii::dlc_content_file_name(223, 0xE8), std::string("223.bin"));
    EXPECT_EQ(riftwii::dlc_content_file_name(999, 1), std::string("999.bin"));
    EXPECT_EQ(riftwii::dlc_content_file_name(1000, 0xABC), std::string("00000abc.app"));
    // The names the launch reads back, matched to the same record.
    riftwii::DlcContentName parsed;
    EXPECT_TRUE(riftwii::parse_dlc_content_name(riftwii::dlc_content_file_name(7, 0x55), parsed));
    EXPECT_TRUE(!parsed.by_id && parsed.number == 7u);
    EXPECT_TRUE(riftwii::parse_dlc_content_name(riftwii::dlc_content_file_name(1200, 0x55), parsed));
    EXPECT_TRUE(parsed.by_id && parsed.number == 0x55u);
}

// Made-up codes: "ABCE" stands for a game, "aB?E" for its titles.
static void TestInstalledForGame() {
    using riftwii::dlc_title_for_game;
    EXPECT_TRUE(dlc_title_for_game("ABCE01", "aBCE"));
    EXPECT_TRUE(dlc_title_for_game("ABCE", "ABCE"));
    EXPECT_TRUE(dlc_title_for_game("ABCE01", "aBJE"));  // a further title of the same game
    EXPECT_FALSE(dlc_title_for_game("ABCE01", "aBCP"));  // another region's
    EXPECT_FALSE(dlc_title_for_game("ABCE01", "aXCE"));
    EXPECT_FALSE(dlc_title_for_game("ABCE01", "bBCE"));
    EXPECT_FALSE(dlc_title_for_game("ABC", "aBCE"));
    EXPECT_FALSE(dlc_title_for_game("ABCE01", "aBCE.riftwii-stage"));
    // Rock Band 3 (disc SZBE) asks for sZAE to sZZE.
    for (const char* code : {"sZAE", "sZBE", "sZJE", "sZZE", "SZBE"}) EXPECT_TRUE(dlc_title_for_game("SZBE69", code));
    for (const char* code : {"sYBE", "sZBP", "rZBE", "sZB"}) EXPECT_FALSE(dlc_title_for_game("SZBE69", code));

    std::vector<riftwii::InstalledDlcFolder> folders;
    const auto add = [&](const char* name, bool dir, bool marker, bool tmd) {
        riftwii::InstalledDlcFolder folder;
        folder.name = name;
        folder.is_directory = dir;
        folder.has_marker = marker;
        folder.has_tmd = tmd;
        folders.push_back(folder);
    };
    add("aBJE", true, true, true);
    add("aBCE", true, true, true);
    add("aBDE", true, false, true);   // the game's own backups or a pack's: not ours
    add("aBFE", true, true, false);   // no title.tmd: not whole
    add("aBGE", false, true, true);   // a file, not a folder
    add("xYZE", true, true, true);    // another game's
    const std::vector<std::string> served = riftwii::installed_dlc_for_game("ABCE01", folders);
    EXPECT_EQ(served.size(), 2u);
    if (served.size() == 2) {
        EXPECT_EQ(served[0], std::string("aBCE"));
        EXPECT_EQ(served[1], std::string("aBJE"));
    }
    EXPECT_TRUE(riftwii::installed_dlc_for_game("QQQE01", folders).empty());

    using riftwii::InstalledDlcUse;
    using riftwii::choose_installed_dlc_use;
    EXPECT_TRUE(choose_installed_dlc_use(false, "", false) == InstalledDlcUse::None);
    EXPECT_TRUE(choose_installed_dlc_use(false, "sd:/pack", false) == InstalledDlcUse::None);
    EXPECT_TRUE(choose_installed_dlc_use(true, "", false) == InstalledDlcUse::Served);
    EXPECT_TRUE(choose_installed_dlc_use(true, "sd:/pack", false) == InstalledDlcUse::PackWins);
    EXPECT_TRUE(choose_installed_dlc_use(true, "sd:/pack", true) == InstalledDlcUse::PackWins);
    EXPECT_TRUE(choose_installed_dlc_use(true, "", true) == InstalledDlcUse::CardTaken);
}

static std::vector<std::uint8_t> MadeUpTmd(std::uint64_t title, unsigned version, std::vector<unsigned> indexes,
                                           std::uint8_t mark) {
    std::vector<std::uint8_t> tmd(0x1E4 + indexes.size() * 36, 0);
    tmd[1] = 1;  // RSA-2048 signature type 0x00010001
    tmd[3] = 1;
    for (int b = 0; b < 8; ++b) tmd[0x18C + b] = static_cast<std::uint8_t>(title >> (56 - 8 * b));
    tmd[0x1DD] = static_cast<std::uint8_t>(version);
    tmd[0x1DF] = static_cast<std::uint8_t>(indexes.size());
    for (std::size_t i = 0; i < indexes.size(); ++i) {
        const std::size_t at = 0x1E4 + i * 36;
        tmd[at + 3] = static_cast<std::uint8_t>(indexes[i]);
        tmd[at + 5] = static_cast<std::uint8_t>(indexes[i]);
        tmd[at + 16] = mark;
    }
    return tmd;
}

static void TestTmdMerge() {
    const std::uint64_t title = 0x0001000561424A45ull;
    std::vector<std::uint8_t> out;
    std::string error;
    // Both sets, in index order, the leader's header.
    const auto a = MadeUpTmd(title, 0, {0, 1, 2}, 1);
    const auto b = MadeUpTmd(title, 0, {5, 6}, 2);
    EXPECT_TRUE(riftwii::merge_dlc_tmds(a, b, out, error));
    EXPECT_TRUE(out.size() == 0x1E4 + 5 * 36 && out[0x1DF] == 5);
    for (unsigned i = 0; i < 5; ++i) EXPECT_TRUE(out[0x1E4 + i * 36 + 5] == (i < 3 ? i : i + 2));
    // Nothing new: the leader byte for byte (the newer one, or the one
    // listing more).
    EXPECT_TRUE(riftwii::merge_dlc_tmds(out, b, out, error));
    EXPECT_TRUE(out.size() == 0x1E4 + 5 * 36);
    const auto newer = MadeUpTmd(title, 1, {0}, 3);
    std::vector<std::uint8_t> merged;
    EXPECT_TRUE(riftwii::merge_dlc_tmds(a, newer, merged, error));
    EXPECT_TRUE(merged[0x1DD] == 1 && merged[0x1DF] == 3 && merged[0x1E4 + 16] == 3 && merged[0x1E4 + 36 + 16] == 1);
    const auto same = MadeUpTmd(title, 0, {0, 1, 2}, 9);
    EXPECT_TRUE(riftwii::merge_dlc_tmds(a, same, merged, error) && merged == same);  // a tie: the incoming one
    // Another title (aBJE and ABJE share a folder on the card): refused.
    EXPECT_FALSE(riftwii::merge_dlc_tmds(a, MadeUpTmd(0x0001000541424A45ull, 0, {7}, 1), merged, error));
    EXPECT_TRUE(error.find("another title") != std::string::npos);
    EXPECT_FALSE(riftwii::merge_dlc_tmds(std::vector<std::uint8_t>(0x10), b, merged, error));
}

int main() {
    TestContentNames();
    TestContentChoice();
    TestTmdChoice();
    TestInstalledNames();
    TestInstalledForGame();
    TestTmdMerge();
    if (g_failures != 0) {
        std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
        return 1;
    }
    std::cout << "ALL DLC FILES TESTS PASSED" << std::endl;
    return 0;
}

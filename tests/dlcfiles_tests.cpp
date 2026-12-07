// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/dlcfiles.hpp"

#include <iostream>
#include <utility>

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

int main() {
    TestContentNames();
    TestContentChoice();
    TestTmdChoice();
    if (g_failures != 0) {
        std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
        return 1;
    }
    std::cout << "ALL DLC FILES TESTS PASSED" << std::endl;
    return 0;
}

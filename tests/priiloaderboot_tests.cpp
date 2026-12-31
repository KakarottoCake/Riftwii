// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Settings > Start at power-on: Priiloader's settings byte and program
// info, and the forwarder found inside the channel installer.
#include "riftwii/priiloaderboot.hpp"

#include "channelbuild.hpp"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;
using namespace channeltest;

namespace {

void settings_byte() {
    std::vector<std::uint8_t> settings(kPriiloaderSettingsBytes, 0);
    settings[0] = 3;
    settings[4] = 0x0A;
    EXPECT_EQ(priiloader_autoboot(settings), 3);
    EXPECT_TRUE(set_priiloader_autoboot(settings, PriiloaderAutoboot::InstalledFile));
    EXPECT_EQ(priiloader_autoboot(settings), 4);
    EXPECT_EQ(int(settings[4]), 0x0A);  // the rest stays as Priiloader wrote it

    // A loader.ini of another size is from a Priiloader RiftWii doesn't know.
    std::vector<std::uint8_t> other(28, 3);
    EXPECT_EQ(priiloader_autoboot(other), -1);
    EXPECT_TRUE(!set_priiloader_autoboot(other, PriiloaderAutoboot::InstalledFile));
    EXPECT_EQ(int(other[0]), 3);
    EXPECT_EQ(priiloader_autoboot({}), -1);
}

void saved_choice() {
    EXPECT_EQ(int(priiloader_autoboot_or_wii_menu(1)), int(PriiloaderAutoboot::HomebrewChannel));
    EXPECT_EQ(int(priiloader_autoboot_or_wii_menu(0)), int(PriiloaderAutoboot::Off));
    EXPECT_EQ(int(priiloader_autoboot_or_wii_menu(4)), int(PriiloaderAutoboot::InstalledFile));
    EXPECT_EQ(int(priiloader_autoboot_or_wii_menu(5)), int(PriiloaderAutoboot::WiiMenu));
    EXPECT_EQ(int(priiloader_autoboot_or_wii_menu(-1)), int(PriiloaderAutoboot::WiiMenu));
}

void program_info() {
    // As Priiloader itself writes it for a program with no arguments.
    const std::vector<std::uint8_t> expected = {1, 0, 0, 0, 0, 1, 0};
    EXPECT_TRUE(priiloader_program_info(true) == expected);
    EXPECT_EQ(int(priiloader_program_info(false)[0]), 0);
}

void forwarder_found() {
    const std::vector<std::uint8_t> dol = small_dol(true);
    const std::vector<std::uint8_t> file = installer(dol);
    std::size_t offset = 0, length = 0;
    std::string error;
    EXPECT_TRUE(find_channel_forwarder(file.data(), file.size(), offset, length, error));
    EXPECT_EQ(length, dol.size());
    EXPECT_TRUE(offset + length <= file.size());
    EXPECT_TRUE(std::memcmp(file.data() + offset, dol.data(), dol.size()) == 0);
    EXPECT_TRUE(is_riftwii_forwarder(file.data() + offset, length));
    // The installer holds the forwarder's line too, inside the package it
    // carries: installed in Priiloader by hand it is not the forwarder.
    EXPECT_TRUE(!is_riftwii_forwarder(file.data(), file.size()));
}

void forwarder_refused() {
    std::size_t offset = 0, length = 0;
    std::string error;
    // Not RiftWii's forwarder: a DOL without its line.
    const std::vector<std::uint8_t> other = installer(small_dol(false));
    EXPECT_TRUE(!find_channel_forwarder(other.data(), other.size(), offset, length, error));
    EXPECT_TRUE(error.find("not RiftWii's forwarder") != std::string::npos);

    // A cut-off program: the package's last part runs past the file.
    std::vector<std::uint8_t> cut = installer(small_dol(true));
    cut.resize(0x300 + 0x100);
    EXPECT_TRUE(!find_channel_forwarder(cut.data(), cut.size(), offset, length, error));

    // One byte changed, in a program that is otherwise whole.
    std::vector<std::uint8_t> changed = installer(small_dol(true));
    EXPECT_TRUE(find_channel_forwarder(changed.data(), changed.size(), offset, length, error));
    changed[offset + length - 1] ^= 1;
    EXPECT_TRUE(!find_channel_forwarder(changed.data(), changed.size(), offset, length, error));
    EXPECT_TRUE(error.find("does not match its hash") != std::string::npos);
    EXPECT_EQ(length, std::size_t(0));

    // A part that is not a DOL.
    const std::vector<std::uint8_t> junk = installer(std::vector<std::uint8_t>(0x200, 0xFF));
    EXPECT_TRUE(!find_channel_forwarder(junk.data(), junk.size(), offset, length, error));

    // Only a Wii package (4 parts): nothing to take.
    const std::vector<std::uint8_t> wii_only = package(4, small_dol(true));
    EXPECT_TRUE(!find_channel_forwarder(wii_only.data(), wii_only.size(), offset, length, error));

    EXPECT_TRUE(!find_channel_forwarder(nullptr, 0, offset, length, error));
    EXPECT_TRUE(!is_riftwii_forwarder(nullptr, 10));
}

}  // namespace

int main() {
    settings_byte();
    saved_choice();
    program_info();
    forwarder_found();
    forwarder_refused();
    if (g_failures == 0) std::cout << "priiloaderboot: all passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}

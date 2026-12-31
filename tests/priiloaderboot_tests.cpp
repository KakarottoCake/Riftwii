// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Settings > Start at power-on: Priiloader's settings byte and program
// info, and the forwarder found inside the channel installer.
#include "riftwii/priiloaderboot.hpp"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

constexpr char kForwarderLine[] = "apps/riftwii/boot.dol is not on the SD card or the USB drive.";

void put32(std::vector<std::uint8_t>& v, std::size_t at, std::uint32_t value) {
    v[at] = std::uint8_t(value >> 24);
    v[at + 1] = std::uint8_t(value >> 16);
    v[at + 2] = std::uint8_t(value >> 8);
    v[at + 3] = std::uint8_t(value);
}

// A DOL with one text section at 0x80100000 holding the forwarder's line
// (or not).
std::vector<std::uint8_t> small_dol(bool with_line) {
    std::vector<std::uint8_t> dol(0x100 + 0x80, 0);
    put32(dol, 0x00, 0x100);       // text 0: file offset
    put32(dol, 0x48, 0x80100000);  // text 0: address
    put32(dol, 0x90, 0x80);        // text 0: size
    put32(dol, 0xD8, 0x80200000);  // BSS address
    put32(dol, 0xDC, 0x20);        // BSS size
    put32(dol, 0xE0, 0x80100000);  // entry
    if (with_line) std::memcpy(dol.data() + 0x110, kForwarderLine, sizeof kForwarderLine - 1);
    return dol;
}

// A channel package as tools/make_channel.py writes one, its parts filled
// with their index except the last, which is `last`.
std::vector<std::uint8_t> package(std::uint32_t parts, const std::vector<std::uint8_t>& last) {
    std::vector<std::uint8_t> out(0x20 + 8 * parts, 0);
    out.resize((out.size() + 31) & ~std::size_t(31));
    std::memcpy(out.data(), "RWCH", 4);
    put32(out, 4, 1);
    put32(out, 0x10, 12);
    put32(out, 0x14, parts);
    for (std::uint32_t i = 0; i < parts; ++i) {
        const std::vector<std::uint8_t> part = i + 1 == parts ? last : std::vector<std::uint8_t>(0x40, std::uint8_t(i));
        put32(out, 0x18 + 8 * i, static_cast<std::uint32_t>(out.size()));
        put32(out, 0x1C + 8 * i, static_cast<std::uint32_t>(part.size()));
        out.insert(out.end(), part.begin(), part.end());
        out.resize((out.size() + 31) & ~std::size_t(31));
    }
    return out;
}

// An installer: some program, a stray "RWCH", the vWii package, the Wii one.
std::vector<std::uint8_t> installer(const std::vector<std::uint8_t>& forwarder) {
    std::vector<std::uint8_t> file(0x300, 0x60);
    const char stray[] = "RWCH....";
    std::memcpy(file.data() + 0x40, stray, sizeof stray - 1);
    const std::vector<std::uint8_t> vwii = package(5, forwarder);
    const std::vector<std::uint8_t> wii = package(4, forwarder);
    file.insert(file.end(), vwii.begin(), vwii.end());
    file.insert(file.end(), wii.begin(), wii.end());
    return file;
}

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

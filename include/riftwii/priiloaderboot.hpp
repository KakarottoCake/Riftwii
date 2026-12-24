// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Settings > Start at power-on: Priiloader starts RiftWii when the Wii is
// turned on. Priiloader can start one program of its own by itself (its
// "installed file"), which it keeps in the Wii Menu's data folder. RiftWii
// puts the RiftWii channel's forwarder there (channel/forwarder), not
// RiftWii: the forwarder loads apps/riftwii/boot.dol from the SD card or
// the USB drive at every start, so RiftWii's own updates are what runs and
// the copy on the Wii never goes out of date.
//
// Priiloader's files, as DacoTaco's Priiloader reads them from 0.8.2 to
// 0.10.0 (NOTICE.md): loader.ini, its settings, 32 bytes whose first is
// what it starts at power-on; main.bin, the program; main.nfo, whether
// the program keeps hardware access and its arguments.
namespace riftwii {

constexpr const char* kPriiloaderSettingsPath = "/title/00000001/00000002/data/loader.ini";
constexpr const char* kPriiloaderProgramPath = "/title/00000001/00000002/data/main.bin";
constexpr const char* kPriiloaderProgramInfoPath = "/title/00000001/00000002/data/main.nfo";

// loader.ini's size in every Priiloader release that keeps the layout
// below: a file of any other size is from a Priiloader RiftWii doesn't
// know, and is left alone.
constexpr std::size_t kPriiloaderSettingsBytes = 32;

// What Priiloader starts at power-on (loader.ini's first byte).
enum class PriiloaderAutoboot : std::uint8_t {
    Off = 0,            // its own menu
    HomebrewChannel = 1,
    BootMii = 2,
    WiiMenu = 3,        // what a new Priiloader is set to
    InstalledFile = 4,  // main.bin
};

// The byte, or -1 when `settings` is not a loader.ini RiftWii knows.
int priiloader_autoboot(const std::vector<std::uint8_t>& settings);
// Sets it; false (and `settings` unchanged) when it is not one.
bool set_priiloader_autoboot(std::vector<std::uint8_t>& settings, PriiloaderAutoboot value);
// A saved earlier choice put back by Off: only one Priiloader has a name
// for. Anything else (a damaged note) goes back to the Wii Menu.
PriiloaderAutoboot priiloader_autoboot_or_wii_menu(int value);

// main.nfo for a program with no arguments, as Priiloader writes one:
// the hardware access byte, the argument count, a 4-byte big-endian
// length of the argument line and the line (one 0 byte for none).
std::vector<std::uint8_t> priiloader_program_info(bool keep_hardware_access);

// Whether `program` (main.bin) is the RiftWii channel's forwarder, by a
// line of its own error screen that no other RiftWii program has (RiftWii
// keeps it scrambled; the channel installer carries the forwarder inside
// a package, and a file with a whole package is not the forwarder).
bool is_riftwii_forwarder(const std::uint8_t* program, std::size_t size);

// The forwarder inside the RiftWii channel installer
// (apps/riftwii_channel/boot.dol), which carries the channel's two
// packages uncompressed (tools/make_channel.py). The vWii package's last
// content is the forwarder as a plain DOL, which runs on a Wii too. False
// with `error` when the file holds no package RiftWii can read, or the
// forwarder in it is not a whole DOL with the hash its package gives.
bool find_channel_forwarder(const std::uint8_t* installer, std::size_t size, std::size_t& offset,
                            std::size_t& length, std::string& error);

}  // namespace riftwii

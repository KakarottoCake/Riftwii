// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2008-2011 Waninkoko, WiiGator, Hermes, davebaol (d2x cIOS)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Reads the file an IOS keeps its disc drive program in (one of the modules it
// loads once it runs) and says whether it has the two places where RiftWii
// could look at what a game asks of the drive (docs/OWN_IOS.md). This file only
// reads.
//
// The addresses and the word that tells one build from another are d2x's
// (dip-plugin/patches.c and mload-module/detect.c). What d2x puts there is not
// used, and none of Nintendo's code is here: what a console has at those places
// is only looked at while RiftWii runs.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/iosimage.hpp"

namespace riftwii {

namespace ios_disc {
// Every IOS's disc program is linked here.
constexpr std::uint32_t kAddress = 0x20200000;
// A word that differs between its builds, and what it is in the one RiftWii
// knows. Seen in IOS58 of one Wii. By d2x's table that build is also in IOS56, 57,
// 61, 70 and 80 of a Wii; RiftWii has not looked at those, and checks each
// before use.
constexpr std::uint32_t kMarkAt = 0x20200040;
constexpr std::uint32_t kMark = 0x20207EA8;
// In that build: what answers an ioctl on /dev/di, and what gives one command to
// the drive.
constexpr std::uint32_t kIoctlAt = 0x20200400;
constexpr std::uint32_t kCommandAt = 0x20200EF8;
// What it does once the drive has given a Wii disc's ID: a routine, and two
// bytes of its memory (dip-plugin/patches.c's readHash and readCtrl).
constexpr std::uint32_t kReadHashAt = 0x20202944;
constexpr std::uint32_t kReadControlAt = 0x2022CD60;
// A way out of such a routine takes the room of its first six instructions
// (they are Thumb ones, of two bytes). They would run elsewhere instead.
constexpr std::uint32_t kMovedWords = 3;
constexpr std::uint32_t kMovedBytes = kMovedWords * 4;
}  // namespace ios_disc

// One of those two places, in one console's file.
struct IosDiscPlace {
    std::uint32_t address = 0;
    std::uint32_t words[ios_disc::kMovedWords] = {};  // only ever kept in memory
    // What else of the program refers to it: calls, and words with its address.
    std::uint32_t calls = 0, pointers = 0;
    std::string problem;  // why it can't be used, or empty
};

struct IosDiscModule {
    std::uint32_t entry = 0;
    std::uint32_t mark = 0;
    // The process it runs as, from its notes; `processes` is how many they name.
    std::uint32_t processes = 0, process = 0, priority = 0, stack_bytes = 0;
    std::vector<IosSegment> segments;
    IosDiscPlace ioctl, command;
    // Its memory, from the first loaded piece to the end of the last.
    std::uint32_t memory_from = 0, memory_to = 0;
    // Why a game's image can't be put in the drive's place, although its
    // requests can be looked at. Empty when it can.
    std::string image_problem = "its file was not read";
};

// Whether a file is a module that puts something where the disc program goes.
bool is_ios_disc_module(const std::uint8_t* data, std::size_t size);

// False, with the reason, for a damaged file.
bool read_ios_disc_module(const std::uint8_t* data, std::size_t size, IosDiscModule& out, std::string& error);

// Why RiftWii must leave this one as it is, or empty.
std::string ios_disc_problem(const IosDiscModule& module);

// Why the six Thumb instructions in `words` can't run at another address, or
// empty. The first must save the way back, as a routine that calls others does.
std::string moved_thumb_problem(const std::uint32_t (&words)[ios_disc::kMovedWords]);

}  // namespace riftwii

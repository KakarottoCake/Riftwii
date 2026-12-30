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
// A word that differs between its builds.
constexpr std::uint32_t kMarkAt = 0x20200040;
// In every build RiftWii knows: what answers an ioctl on /dev/di, and what gives
// one command to the drive.
constexpr std::uint32_t kIoctlAt = 0x20200400;
constexpr std::uint32_t kCommandAt = 0x20200EF8;
// A way out of such a routine takes the room of its first six instructions
// (they are Thumb ones, of two bytes). They would run elsewhere instead.
constexpr std::uint32_t kMovedWords = 3;
constexpr std::uint32_t kMovedBytes = kMovedWords * 4;

struct Build {
    const char* name;    // whose, for the log
    std::uint32_t mark;  // the word at kMarkAt
    // What it does once the drive has given a Wii disc's ID: a routine, and two
    // bytes of its memory (dip-plugin/patches.c's readHash and readCtrl).
    std::uint32_t read_hash_at, read_control_at;
};
inline constexpr Build kBuilds[] = {
    // Seen in IOS58 of one Wii. By d2x's table also in IOS56, 57, 61, 70 and 80
    // of a Wii, which RiftWii has not looked at.
    {"a Wii's build", 0x20207EA8, 0x20202944, 0x2022CD60},
    // By d2x's table in IOS56, 57 and 58 of a Wii U's Wii mode, and the owner of
    // one Wii U gave the same values. Not run on one yet.
    {"a Wii U's build", 0x20207EC4, 0x20202958, 0x2022DD60},
};

// The build with that word, or null.
const Build* find_build(std::uint32_t mark);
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
    // The known build its word names, or null. That the rest fits is for
    // ios_disc_problem to say.
    const ios_disc::Build* build = nullptr;
    // The process it runs as, from its notes; `processes` is how many they name.
    std::uint32_t processes = 0, process = 0, priority = 0, stack_bytes = 0;
    std::vector<IosSegment> segments;
    IosDiscPlace ioctl, command;
    // Where its build has readHash. Its instructions are not kept.
    IosDiscPlace read_hash;
    // Its memory, from the first loaded piece to the end of the last.
    std::uint32_t memory_from = 0, memory_to = 0;
    // Why its build's other two places can't be what the table says, so that no
    // game's image can take the drive's place. Empty when they can.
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

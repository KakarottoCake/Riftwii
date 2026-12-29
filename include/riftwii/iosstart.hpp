// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Starting an IOS from a copy in memory (docs/OWN_IOS.md). The Wii loads the
// installed IOS as always; right before that one starts, the running IOS's
// kernel calls code of RiftWii's, which puts the copy in its place. This is
// the platform-free part: the block of memory that code and its numbers live
// in, and what its answers mean. wii/launch/iosmemory.cpp gets it called.
//
// The code runs on the Wii's second processor (the ARM one IOS runs on), so
// it is here as words. tests/iosstart_tests.cpp runs those very words.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "riftwii/iosimage.hpp"

namespace riftwii {

// The block, big-endian words, 32-byte aligned (a cache line): what one
// processor writes never shares a line with what the other does.
namespace ios_start {
// Read by change_word, the code that changes one word of the kernel.
constexpr std::uint32_t kChangeAt = 0x00;    // the word's address
constexpr std::uint32_t kChangeFrom = 0x04;  // what it must hold before
constexpr std::uint32_t kChangeTo = 0x08;
constexpr std::uint32_t kCheckAt = 0x0C;     // a second word that must be as known
constexpr std::uint32_t kCheckIs = 0x10;
// Read by next_ios, the code the kernel calls.
constexpr std::uint32_t kArmed = 0x14;       // 0: turn the MMU off and return, nothing else
constexpr std::uint32_t kPutBytes = 0x18;    // the image that goes in: the copy
constexpr std::uint32_t kPutAddress = 0x1C;  // itself, or a changed one behind it
constexpr std::uint32_t kImageBytes = 0x20;
constexpr std::uint32_t kCopyAddress = 0x24;
constexpr std::uint32_t kBlockFrom = 0x28;   // this block with its images, which
constexpr std::uint32_t kBlockTo = 0x2C;     // the loaded image must not touch
constexpr std::uint32_t kPutLimit = 0x30;    // nothing is written from here on
// Written by change_word.
constexpr std::uint32_t kChangeAnswer = 0x40;
// Written by next_ios.
constexpr std::uint32_t kStartAnswer = 0x60;
constexpr std::uint32_t kLoadedAt = 0x64;     // where the Wii had loaded the IOS
constexpr std::uint32_t kDifferentAt = 0x68;  // where the first word starts that was not the copy's
// Its own scratch: 0x80 to 0xDF (next_ios saves r4-r11 at 0x80 and its
// CPSR at 0xB0). Then the code.
constexpr std::uint32_t kChangeWordCode = 0xE0;
constexpr std::uint32_t kNextIosCode = 0x17C;
constexpr std::uint32_t kCodeEnd = 0x2F8;
constexpr std::uint32_t kCopyAt = 0x300;  // the image's copy starts here
}  // namespace ios_start

// kChangeAnswer.
enum class IosChangeAnswer : std::uint32_t {
    None = 0,
    Changed = 1,
    NotAsKnown = 3,  // one of the two words was another: nothing was changed
    DidNotStick = 4,
};

// kStartAnswer. Only Swapped means that the copy was put in place. After
// NotCalled and 3 to 7 the image the Wii had loaded was not written to.
// Interrupted and Matched mean the code never finished; after Matched the
// image may be wiped or half copied. The word moves from Interrupted to
// Matched to Swapped as the stub gets further.
enum class IosStartAnswer : std::uint32_t {
    NotCalled = 0,
    Interrupted = 1,  // reached: called, and never finished
    Swapped = 2,
    CacheStillOn = 3,
    NotArmed = 4,
    BadAddress = 5,
    Overlaps = 6,
    Different = 7,
    Matched = 8,  // every word was the copy's; the wipe and copy had not finished
};

// How much of the boot content is the image: its header, the loader and the
// kernel's file.
std::uint32_t ios_image_bytes(const IosImage& image);

// The bytes a block needs for an image of that size.
std::uint32_t ios_start_block_bytes(std::uint32_t image_bytes);

// Fills `block` (ios_start_block_bytes long, at `address` as the ARM sees
// it) for the running IOS's kernel, to put the copy in place. The copy itself
// is the caller's to put at kCopyAt. False, with the reason, when it can't be
// done safely: the running kernel must be a known one with the words the block
// checks.
bool make_ios_start_block(const IosImage& running, std::uint32_t image_bytes, std::uint32_t address,
                          std::uint8_t* block, std::string& error);

// For a block that puts a changed image in place instead of the copy. What the
// Wii loaded is still compared with the unchanged copy first. The changed image
// is the caller's to put at ios_changed_image_at; it may be bigger than the
// copy, and `limit` (as the ARM sees it) ends the memory it may be written to.
// use_changed_image is for a block that make_ios_start_block filled, before
// anything runs it, in ios_start_block_bytes(image_bytes, changed_bytes) bytes.
std::uint32_t ios_changed_image_at(std::uint32_t image_bytes);
std::uint32_t ios_start_block_bytes(std::uint32_t image_bytes, std::uint32_t changed_bytes);
bool use_changed_image(std::uint8_t* block, std::uint32_t changed_bytes, std::uint32_t limit, std::string& error);

// Turns a block whose change was made into one that takes it back.
void undo_ios_start_block(std::uint8_t* block);

// The eight words at the start of MEM1 that lead to change_word, from
// either of the ARM's two instruction sets.
std::array<std::uint32_t, 8> ios_landing_words(std::uint32_t block_address);

// What an answer means, for the log, as the end of a sentence. `changed_bytes`
// is the size of a changed image, 0 when the copy itself goes in.
std::string describe_ios_change(std::uint32_t answer);
std::string describe_ios_start(std::uint32_t answer, std::uint32_t loaded_at, std::uint32_t different_at,
                               std::uint32_t image_bytes, std::uint32_t changed_bytes = 0);

}  // namespace riftwii

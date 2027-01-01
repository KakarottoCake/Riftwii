// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Reads the file an IOS starts from (its title's boot content) and says
// which kernel it holds. RiftWii without an installed cIOS (docs/OWN_IOS.md)
// would have to change that kernel, and every IOS version's is a little
// different: it may only be done to one that is known word for word. This
// file only reads. It changes nothing and starts nothing.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace riftwii {

// One entry of the image's program header table: a piece of the IOS and the
// memory it is put in.
struct IosSegment {
    std::uint32_t type = 0;  // 1 loaded, 4 notes, 6 the table itself
    std::uint32_t file_offset = 0;
    std::uint32_t virtual_address = 0;
    std::uint32_t physical_address = 0;
    std::uint32_t file_size = 0;
    std::uint32_t memory_size = 0;
    // Bits 0 to 2: run, write, read. Bits 20 to 27: which processes may use
    // it (its protection domain); 0 for a piece IOS gives no memory page.
    std::uint32_t flags = 0;
};
constexpr std::uint32_t kIosSegmentLoaded = 1;

// The kernels whose words are known, by the IOS numbers they were seen in. A
// Wii U's Wii side has its own, a little different from a Wii's.
enum class IosKernel {
    Unknown,
    WiiIos28To35And38,
    WiiIos36,
    WiiIos37And41To55,
    WiiIos56To80,
    WiiUIos28To38,
    WiiUIos37And41To55,
    WiiUIos56To80,
};

struct IosImage {
    std::uint32_t loader_size = 0;  // the small loader in front of the kernel's file
    std::uint32_t elf_size = 0;
    std::uint32_t entry = 0;
    std::vector<IosSegment> segments;
    IosKernel kernel = IosKernel::Unknown;
    // Where a known kernel ends the part of MEM2 a game may use; 0 for an
    // unknown one. IOS28 gives games more than the others.
    std::uint32_t game_mem2_end = 0;
    // The two words of a known kernel that name routines it calls, and those
    // routines (src/patching/iosimage.cpp says which); 0 for an unknown one.
    std::uint32_t module_call_at = 0, module_call = 0;
    std::uint32_t next_ios_call_at = 0, next_ios_call = 0;
};

// False, with the reason, for anything that is not an IOS image or whose
// parts don't fit in it. An image with an unknown kernel is read all right.
bool parse_ios_image(const std::uint8_t* data, std::size_t size, IosImage& out, std::string& error);

// The same list for another of an IOS's files, a module it loads once it runs.
// The pieces are added to `out`. False, with the reason, for a damaged one.
bool parse_ios_module(const std::uint8_t* data, std::size_t size, std::vector<IosSegment>& out, std::string& error);

// Whether a file is of the kind modules are.
bool is_ios_module(const std::uint8_t* data, std::size_t size);

// Whether nothing of the IOS is put in the `size` bytes at `address`
// (physical): room for code of RiftWii's own.
bool ios_memory_is_free(const IosImage& image, std::uint32_t address, std::uint32_t size);

// "a Wii's kernel of IOS56 to 80".
const char* ios_kernel_name(IosKernel kernel);

// Why RiftWii must leave this IOS as it is, or empty for one whose kernel it
// knows. That only means the places to change are known, not that changing
// them was tried.
std::string ios_image_problem(const IosImage& image);

}  // namespace riftwii

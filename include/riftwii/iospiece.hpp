// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Adding a piece of RiftWii's own to a copy of an IOS's boot content
// (docs/OWN_IOS.md). The piece only answers that it is there: it registers a
// device, and what the PowerPC asks of it comes back as fixed numbers.
//
// IOS starts its own pieces from two lists at the start of the image: the
// table of pieces says what goes where in memory and who may use it, and the
// notes behind it name each process to start (its number, entry, priority and
// stack). A piece needs an entry in both. Nothing else of the image changes,
// except that what follows the two lists moves back to make room for them.
//
// The piece runs on the ARM, so its code is here as words, as in
// iosstart.hpp. tests/iospiece_tests.cpp runs those very words.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/iosimage.hpp"

namespace riftwii {

namespace ios_piece {
// One page of IOS's MEM2, at the same address for the ARM's programs and the
// hardware. d2x's own memory for plugins is here on the ten base IOS versions
// it supports, so nothing of those uses it; ios_piece_problem checks the rest.
constexpr std::uint32_t kAddress = 0x13700000;
constexpr std::uint32_t kMemoryBytes = 0x1000;
// Where a controller driver like Pro2vWii's goes; always left free.
constexpr std::uint32_t kDriverFrom = 0x136C0000, kDriverTo = 0x136DA000;
constexpr std::uint32_t kDriverHookFrom = 0x13A7C000, kDriverHookTo = 0x13A7D000;
static_assert(kAddress + kMemoryBytes <= kDriverFrom || kAddress >= kDriverTo, "the driver's memory stays free");
static_assert(kAddress + kMemoryBytes <= kDriverHookFrom || kAddress >= kDriverHookTo,
              "the driver's hook's memory stays free");

// Inside the page: the code and its numbers, then what only it writes.
constexpr std::uint32_t kMagicAt = 0xC0;
constexpr std::uint32_t kVersionAt = 0xC4;
constexpr std::uint32_t kStartNumberAt = 0xC8;
constexpr std::uint32_t kDeviceNameAt = 0xD0;
constexpr std::uint32_t kFileBytes = 0xE0;   // what the image holds of it
constexpr std::uint32_t kMessageAt = 0xE0;   // IOS clears it from here on
constexpr std::uint32_t kQueueAt = 0xF0;
constexpr std::uint32_t kStackBytes = 0x800;  // the end of the page, downward

// IOS has numbers for 20 processes, one for each of its own. The piece shares
// the one of the USB driver OH0, as all of d2x's modules do.
constexpr std::uint32_t kProcess = 4;
constexpr std::uint32_t kPriority = 0x48;  // d2x's modules' too

constexpr char kDeviceName[] = "/dev/riftwii";
// The ioctls it answers, and the answers. Any other gets kUnknownRequest.
constexpr std::uint32_t kAskMagic = 1;
constexpr std::uint32_t kAskVersion = 2;
constexpr std::uint32_t kAskStartNumber = 3;  // the number put_ios_piece was given
constexpr std::uint32_t kMagic = 0x52494654;  // "RIFT"
constexpr std::uint32_t kVersion = 1;
constexpr std::int32_t kUnknownRequest = -101;
}  // namespace ios_piece

// A part of the memory the kernel itself sets up, whoever uses it then.
struct IosMemoryRegion {
    std::uint32_t physical_address = 0;
    std::uint32_t virtual_address = 0;
    std::uint32_t size = 0;
    std::uint32_t domain = 0;
};

// The kernel's own list of those, read from the image. False when it is not
// where every known kernel has it or lacks what it must hold.
bool ios_kernel_memory(const std::uint8_t* data, const IosImage& image, std::vector<IosMemoryRegion>& out,
                       std::string& error);

// Why the piece can't be added to this IOS, or empty. `image` is the parsed
// `data`; `modules` holds the pieces of all the other files of that IOS, which
// it loads once it runs.
std::string ios_piece_problem(const std::uint8_t* data, std::size_t size, const IosImage& image,
                              const std::vector<IosSegment>& modules);

// The part of that which is about the piece's memory alone, for the log of an
// IOS that is refused for something else already.
std::string ios_piece_memory_problem(const std::uint8_t* data, std::size_t size, const IosImage& image,
                                     const std::vector<IosSegment>& modules);

// How many processes the image's own list has the kernel start.
std::uint32_t ios_process_count(const IosImage& image);

// The size of the image with the piece in it.
std::uint32_t ios_piece_image_bytes(const IosImage& image);

// Writes that image to `out`, which holds `out_size` bytes, exactly
// ios_piece_image_bytes. `start_number` is what the piece answers to
// kAskStartNumber, so an answer can only come from this very copy. False, with
// the reason, when ios_piece_problem has one or the size is wrong; `out` is
// then not to be used.
bool put_ios_piece(const std::uint8_t* data, std::size_t size, const IosImage& image,
                   const std::vector<IosSegment>& modules, std::uint32_t start_number, std::uint8_t* out,
                   std::size_t out_size, std::string& error);

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/iosimage.hpp"

#include <cstdio>

#include "riftwii/byteorder.hpp"

namespace riftwii {
namespace {

// The boot content: a header of four words (its own size, the loader's, the
// ELF's, an argument), the loader, then the ELF with the kernel in it.
constexpr std::uint32_t kImageHeaderSize = 0x10;
constexpr std::uint32_t kMaxLoaderSize = 0x10000;
constexpr std::uint32_t kMaxElfSize = 0x400000;

constexpr std::uint32_t kElfMagic = 0x7F454C46;
constexpr std::uint32_t kElfHeaderSize = 0x34;
constexpr std::uint32_t kProgramHeaderSize = 0x20;
constexpr std::uint32_t kMaxSegments = 64;

constexpr std::uint32_t kKernelAddress = 0xFFFF0000;
constexpr std::uint32_t kGameMem2End = 0x935E0000;
// What the image of every IOS that can run a game had, on a Wii and a Wii U.
// The versions Nintendo emptied keep a known kernel but have 12.
constexpr std::size_t kWholeImageSegments = 15;

// Two words of a kernel's code, each the address of a routine it calls: the
// one after it has loaded a module, and the one that switches address
// translation off right before the next IOS starts. And where it keeps the
// end of the game's MEM2.
//
// The Wii U's are Pro2vWii's (driver/source/reload.c, commit 90e82b90ae06).
// A Wii's were found from those: the same routines' code sits 32 bytes
// earlier there, and one word in the same place holds its address. IOS36's
// kernel is older than its neighbours' on a Wii.
struct KnownKernel {
    IosKernel kernel;
    const char* name;
    std::uint32_t module_call_at, module_call;
    std::uint32_t next_ios_call_at, next_ios_call;
    std::uint32_t game_mem2_end_at;
};
constexpr KnownKernel kKnownKernels[] = {
    {IosKernel::WiiIos56To80, "a Wii's kernel of IOS56 to 80",
     0xFFFF17D4, 0xFFFF2488, 0xFFFF131C, 0xFFFF2564, 0xFFFF01AC},
    {IosKernel::WiiIos37And41To55, "a Wii's kernel of IOS37 and 41 to 55",
     0xFFFF1788, 0xFFFF22C8, 0xFFFF12E8, 0xFFFF23A4, 0xFFFF01AC},
    {IosKernel::WiiIos28To35And38, "a Wii's kernel of IOS28 to 35 and 38",
     0xFFFF1778, 0xFFFF2278, 0xFFFF12E4, 0xFFFF2348, 0xFFFF01AC},
    {IosKernel::WiiIos36, "a Wii's kernel of IOS36",
     0xFFFF175C, 0xFFFF2208, 0xFFFF12DC, 0xFFFF22D8, 0xFFFF01AC},
    {IosKernel::WiiUIos56To80, "a Wii U's kernel of IOS56 to 80",
     0xFFFF17D4, 0xFFFF24A8, 0xFFFF131C, 0xFFFF2584, 0xFFFF01B8},
    {IosKernel::WiiUIos37And41To55, "a Wii U's kernel of IOS37 and 41 to 55",
     0xFFFF1788, 0xFFFF22E8, 0xFFFF12E8, 0xFFFF23C4, 0xFFFF01B8},
    {IosKernel::WiiUIos28To38, "a Wii U's kernel of IOS28 to 36 and 38",
     0xFFFF1778, 0xFFFF2298, 0xFFFF12E4, 0xFFFF2368, 0xFFFF01B8},
};

std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08x", static_cast<unsigned>(value));
    return text;
}

// The word the IOS has at a virtual address once it is loaded. False when no
// piece of the file is put there.
bool word_at(const IosImage& image, const std::uint8_t* elf, std::uint32_t address, std::uint32_t& out) {
    for (const IosSegment& segment : image.segments) {
        if (segment.type != kIosSegmentLoaded || address < segment.virtual_address) continue;
        const std::uint32_t inside = address - segment.virtual_address;
        if (segment.file_size < 4 || inside > segment.file_size - 4) continue;
        out = be32(elf + segment.file_offset + inside);
        return true;
    }
    return false;
}

const KnownKernel* recognize_kernel(const IosImage& image, const std::uint8_t* elf) {
    for (const KnownKernel& known : kKnownKernels) {
        std::uint32_t module_call = 0, next_ios_call = 0;
        if (word_at(image, elf, known.module_call_at, module_call) && module_call == known.module_call &&
            word_at(image, elf, known.next_ios_call_at, next_ios_call) && next_ios_call == known.next_ios_call)
            return &known;
    }
    return nullptr;
}

// The list of pieces in an ELF. `whose` it is, for the reason it can't be read.
bool read_segments(const std::uint8_t* elf, std::uint32_t elf_size, const std::string& whose,
                   std::vector<IosSegment>& out, std::string& error) {
    if (elf_size < kElfHeaderSize) {
        error = whose + " is too small";
        return false;
    }
    const std::uint32_t table_at = be32(elf + 28);
    const std::uint32_t entry_size = be16(elf + 42);
    const std::uint32_t segment_count = be16(elf + 44);
    if (be32(elf) != kElfMagic || entry_size != kProgramHeaderSize || segment_count == 0 ||
        segment_count > kMaxSegments) {
        error = whose + " is not in a file of the kind IOS uses";
        return false;
    }
    if (table_at > elf_size || elf_size - table_at < segment_count * kProgramHeaderSize) {
        error = whose + "'s list of pieces does not fit in it";
        return false;
    }
    for (std::uint32_t i = 0; i < segment_count; ++i) {
        const std::uint8_t* const entry = elf + table_at + i * kProgramHeaderSize;
        IosSegment segment;
        segment.type = be32(entry);
        segment.file_offset = be32(entry + 4);
        segment.virtual_address = be32(entry + 8);
        segment.physical_address = be32(entry + 12);
        segment.file_size = be32(entry + 16);
        segment.memory_size = be32(entry + 20);
        segment.flags = be32(entry + 24);
        if (segment.file_offset > elf_size || segment.file_size > elf_size - segment.file_offset) {
            error = "piece " + std::to_string(i) + " of " + whose + " lies outside the file";
            return false;
        }
        out.push_back(segment);
    }
    return true;
}

}  // namespace

bool is_ios_module(const std::uint8_t* data, std::size_t size) {
    return data != nullptr && size >= kElfHeaderSize && be32(data) == kElfMagic;
}

bool parse_ios_module(const std::uint8_t* data, std::size_t size, std::vector<IosSegment>& out, std::string& error) {
    if (data == nullptr || size > kMaxElfSize) {
        error = "the module has no usable size";
        return false;
    }
    if (!read_segments(data, static_cast<std::uint32_t>(size), "the module", out, error)) return false;
    error.clear();
    return true;
}

bool parse_ios_image(const std::uint8_t* data, std::size_t size, IosImage& out, std::string& error) {
    out = IosImage{};
    if (data == nullptr || size < kImageHeaderSize) {
        error = "the file is too small";
        return false;
    }
    const std::uint32_t header_size = be32(data);
    const std::uint32_t loader_size = be32(data + 4);
    const std::uint32_t elf_size = be32(data + 8);
    if (header_size != kImageHeaderSize || loader_size > kMaxLoaderSize || elf_size > kMaxElfSize ||
        ((loader_size | elf_size) & 3) != 0) {
        error = "no IOS header at the start (" + hex(header_size) + ", " + hex(loader_size) + ", " + hex(elf_size) + ")";
        return false;
    }
    const std::size_t elf_at = kImageHeaderSize + loader_size;
    if (elf_size < kElfHeaderSize || size < elf_at || size - elf_at < elf_size) {
        error = "the file ends before its kernel does";
        return false;
    }
    const std::uint8_t* const elf = data + elf_at;
    if (!read_segments(elf, elf_size, "the kernel", out.segments, error)) return false;
    out.loader_size = loader_size;
    out.elf_size = elf_size;
    out.entry = be32(elf + 24);
    if (const KnownKernel* const known = recognize_kernel(out, elf)) {
        out.kernel = known->kernel;
        out.module_call_at = known->module_call_at;
        out.module_call = known->module_call;
        out.next_ios_call_at = known->next_ios_call_at;
        out.next_ios_call = known->next_ios_call;
        word_at(out, elf, known->game_mem2_end_at, out.game_mem2_end);
    }
    error.clear();
    return true;
}

bool ios_memory_is_free(const IosImage& image, std::uint32_t address, std::uint32_t size) {
    const std::uint64_t end = static_cast<std::uint64_t>(address) + size;
    for (const IosSegment& segment : image.segments) {
        if (segment.type != kIosSegmentLoaded) continue;
        const std::uint64_t segment_end = static_cast<std::uint64_t>(segment.physical_address) + segment.memory_size;
        if (segment.physical_address < end && address < segment_end) return false;
    }
    return true;
}

const char* ios_kernel_name(IosKernel kernel) {
    for (const KnownKernel& known : kKnownKernels) {
        if (known.kernel == kernel) return known.name;
    }
    return "an unknown kernel";
}

std::string ios_image_problem(const IosImage& image) {
    if (image.entry != kKernelAddress) return "its kernel starts at " + hex(image.entry);
    if (image.kernel == IosKernel::Unknown) return "its kernel is not one RiftWii knows";
    if (image.segments.size() != kWholeImageSegments)
        return "it has " + std::to_string(image.segments.size()) + " pieces, not the 15 of an IOS that runs games";
    if (image.game_mem2_end != kGameMem2End) return "it lets games use MEM2 up to " + hex(image.game_mem2_end);
    return "";
}

}  // namespace riftwii

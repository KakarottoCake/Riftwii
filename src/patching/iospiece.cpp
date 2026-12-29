// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/iospiece.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "riftwii/byteorder.hpp"

namespace riftwii {
namespace {

using namespace ios_piece;

constexpr std::uint32_t kImageHeaderBytes = 0x10;
constexpr std::uint32_t kElfHeaderBytes = 0x34;
constexpr std::uint32_t kEntryBytes = 0x20;  // one piece in the table
constexpr std::uint32_t kTypeTable = 6, kTypeNotes = 4;
// The notes: three words, the second the size of what follows, then ten words
// for each process to start. Every second one says what the next one is.
constexpr std::uint32_t kNotesHeaderBytes = 0x0C;
constexpr std::uint32_t kProcessBytes = 0x28;
constexpr std::uint32_t kNoteProcess = 0x0B, kNoteEntry = 0x09, kNotePriority = 0x7D, kNoteStackBytes = 0x7E,
                        kNoteStackTop = 0x7F;
// How much longer the two lists get: one entry in each.
constexpr std::uint32_t kGrowth = kEntryBytes + kProcessBytes;
// How far everything behind them moves in the file: that, rounded up to a cache
// line so that every piece keeps its alignment.
constexpr std::uint32_t kShift = (kGrowth + 31) & ~31u;

constexpr std::uint32_t kPage = 0x1000;
constexpr std::uint32_t kPageTableSpan = 0x100000;
// The protection domain IOS gives its own shared memory. Every process may use
// it but the one that stands for the PowerPC.
constexpr std::uint32_t kSharedDomain = 15;
// Read and write. IOS maps what may run as read-only, and the ARM926 runs
// anything it can read, so one page can hold the code and its stack.
constexpr std::uint32_t kFlags = kSharedDomain << 20 | 6;

constexpr std::uint32_t kKernelAddress = 0xFFFF0000;
constexpr std::uint32_t kGameMem2 = 0x10000000;

// The piece, from the start of its page. Words with their assembly beside
// them, as in iosstart.cpp (GNU as for armv5te gives the same). IOS's own
// calls are the 0xE60000x0 words: an instruction the ARM does not have, with
// the call's number in it. It finds everything from where it runs.
constexpr std::uint32_t kCode[] = {
    // r7: the page. r4: the queue of what is asked of the piece.
    0xE1A0800E,  // 000: mov r8, lr
    0xE24F700C,  // 004: sub r7, pc, #12
    0xE28700F0,  // 008: add r0, r7, #240
    0xE3A01004,  // 00c: mov r1, #4
    0xEB000022,  // 010: bl a0 <create_queue>
    0xE3100102,  // 014: tst r0, #-2147483648
    0x1A00001F,  // 018: bne 9c <stop>
    0xE1A04000,  // 01c: mov r4, r0
    0xE28700D0,  // 020: add r0, r7, #208
    0xE1A01004,  // 024: mov r1, r4
    0xEB00001E,  // 028: bl a8 <register_device>
    0xE3100102,  // 02c: tst r0, #-2147483648
    0x1A000019,  // 030: bne 9c <stop>
    // wait: sleeps until something is asked. r5: the request.
    0xE1A00004,  // 034: mov r0, r4
    0xE28710E0,  // 038: add r1, r7, #224
    0xE3A02000,  // 03c: mov r2, #0
    0xEB00001A,  // 040: bl b0 <receive>
    0xE3100102,  // 044: tst r0, #-2147483648
    0x1A000013,  // 048: bne 9c <stop>
    0xE59750E0,  // 04c: ldr r5, [r7, #224]
    0xE5951000,  // 050: ldr r1, [r5]
    // r6: the answer. Opening (1) and closing (2) always work; of the rest
    // only the three ioctls (6) are known.
    0xE3E06064,  // 054: mvn r6, #100
    0xE3510001,  // 058: cmp r1, #1
    0x13510002,  // 05c: cmpne r1, #2
    0x03A06000,  // 060: moveq r6, #0
    0x0A000008,  // 064: beq 8c <reply>
    0xE3510006,  // 068: cmp r1, #6
    0x1A000006,  // 06c: bne 8c <reply>
    0xE595100C,  // 070: ldr r1, [r5, #12]
    0xE3510001,  // 074: cmp r1, #1
    0x059760C0,  // 078: ldreq r6, [r7, #192]
    0xE3510002,  // 07c: cmp r1, #2
    0x059760C4,  // 080: ldreq r6, [r7, #196]
    0xE3510003,  // 084: cmp r1, #3
    0x059760C8,  // 088: ldreq r6, [r7, #200]
    // reply:
    0xE1A00005,  // 08c: mov r0, r5
    0xE1A01006,  // 090: mov r1, r6
    0xEB000007,  // 094: bl b8 <send_reply>
    0xEAFFFFE5,  // 098: b 34 <wait>
    // stop: IOS refused a call. Back to where IOS ends a process, so that a
    // piece that can't work does not keep the processor busy.
    0xE12FFF18,  // 09c: bx r8
    // create_queue (0x0a), register_device (0x1b), receive (0x0e) and
    // send_reply (0x2a).
    0xE6000150,  // 0a0: .word 0xe6000150
    0xE12FFF1E,  // 0a4: bx lr
    0xE6000370,  // 0a8: .word 0xe6000370
    0xE12FFF1E,  // 0ac: bx lr
    0xE60001D0,  // 0b0: .word 0xe60001d0
    0xE12FFF1E,  // 0b4: bx lr
    0xE6000550,  // 0b8: .word 0xe6000550
    0xE12FFF1E,  // 0bc: bx lr
};
static_assert(sizeof(kCode) == kMagicAt, "the numbers follow the code");
static_assert(kDeviceNameAt + sizeof(kDeviceName) <= kFileBytes, "the name fits");
static_assert(kQueueAt + 4 * 4 <= kMemoryBytes - kStackBytes, "the stack is clear of the queue");
static_assert(kAddress % kPage == 0 && kMemoryBytes == kPage, "IOS gives memory by the page");

std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08x", static_cast<unsigned>(value));
    return text;
}

// Whether the page IOS gives something ends up over the piece's own.
bool touches_piece(std::uint32_t address, std::uint32_t size) {
    if (size == 0) return false;
    const std::uint64_t end = (static_cast<std::uint64_t>(address) + size + kPage - 1) & ~std::uint64_t{kPage - 1};
    return address < kAddress + kMemoryBytes && end > kAddress;
}

// Whether it shares the piece's page table, which has one domain for all.
bool shares_page_table(std::uint32_t address, std::uint32_t size) {
    constexpr std::uint32_t from = kAddress & ~(kPageTableSpan - 1);
    return size != 0 && address < from + kPageTableSpan && static_cast<std::uint64_t>(address) + size > from;
}

// What a piece can fill: a damaged one may have more in the file than in memory.
std::uint32_t size_of(const IosSegment& segment) { return std::max(segment.file_size, segment.memory_size); }

std::uint32_t segment_domain(const IosSegment& segment) { return (segment.flags >> 20) & 0xFF; }

const std::uint8_t* elf_of(const std::uint8_t* data, const IosImage& image) {
    return data + kImageHeaderBytes + image.loader_size;
}

// The kernel looks for the lists at one address, so they grow where they are.
// The loaded piece that holds them has far more memory than they fill: once
// every process is started, the kernel makes its own heap there, over them. So
// only what the file fills of it grows. Says what is in the way.
std::string room_problem(const IosImage& image) {
    const IosSegment& loaded = image.segments[2];
    const std::uint32_t from = loaded.physical_address + loaded.file_size;
    if (loaded.memory_size - loaded.file_size < kGrowth) {
        return "its two lists have no room to grow: at " + hex(loaded.physical_address) + " they fill " +
               hex(loaded.file_size) + " of " + hex(loaded.memory_size) + " bytes, and " + std::to_string(kGrowth) +
               " more are needed";
    }
    for (std::size_t i = 3; i < image.segments.size(); ++i) {
        const IosSegment& segment = image.segments[i];
        if (segment.physical_address < from + kGrowth &&
            std::uint64_t{segment.physical_address} + segment.memory_size > loaded.physical_address) {
            return "its two lists have no room to grow: they end at " + hex(from) + ", and piece " +
                   std::to_string(i) + " is in the way at " + hex(segment.physical_address) + " (" +
                   hex(segment.memory_size) + " bytes)";
        }
    }
    return "";
}

// The two lists must be laid out as in every known image: the table right
// behind the ELF header, the notes right behind the table, and one loaded
// piece that puts both in memory for the kernel.
std::string lists_problem(const std::uint8_t* elf, const IosImage& image) {
    const std::uint32_t table_bytes = static_cast<std::uint32_t>(image.segments.size()) * kEntryBytes;
    const IosSegment& table = image.segments[0];
    const IosSegment& notes = image.segments[1];
    const IosSegment& loaded = image.segments[2];
    if (be32(elf + 28) != kElfHeaderBytes || table.type != kTypeTable || table.file_offset != kElfHeaderBytes ||
        table.file_size != table_bytes || table.memory_size != table_bytes) {
        return "its table of pieces is not where IOS has it";
    }
    if (notes.type != kTypeNotes || notes.file_offset != kElfHeaderBytes + table_bytes ||
        notes.virtual_address != table.virtual_address + table_bytes ||
        notes.physical_address != table.physical_address + table_bytes || notes.file_size != notes.memory_size ||
        notes.file_size < kNotesHeaderBytes + kProcessBytes ||
        (notes.file_size - kNotesHeaderBytes) % kProcessBytes != 0) {
        return "its list of processes is not where IOS has it";
    }
    const std::uint32_t lists_bytes = table_bytes + notes.file_size;
    if (loaded.type != kIosSegmentLoaded || loaded.file_offset != kElfHeaderBytes ||
        loaded.virtual_address != table.virtual_address || loaded.physical_address != table.physical_address ||
        loaded.file_size != lists_bytes || loaded.memory_size < loaded.file_size) {
        return "its two lists are not loaded as IOS has it";
    }
    const std::uint8_t* const list = elf + notes.file_offset;
    if (be32(list) != 0 || be32(list + 4) != notes.file_size - kNotesHeaderBytes)
        return "its list of processes has an unknown start";
    for (std::uint32_t at = kNotesHeaderBytes; at < notes.file_size; at += kProcessBytes) {
        const std::uint8_t* const process = list + at;
        if (be32(process) != kNoteProcess || be32(process + 8) != kNoteEntry || be32(process + 16) != kNotePriority ||
            be32(process + 24) != kNoteStackBytes || be32(process + 32) != kNoteStackTop) {
            return "its list of processes has an unknown entry";
        }
    }
    for (std::size_t i = 3; i < image.segments.size(); ++i) {
        const IosSegment& segment = image.segments[i];
        if (segment.type != kIosSegmentLoaded) return "piece " + std::to_string(i) + " is of an unknown kind";
        if (segment.file_size != 0 && segment.file_offset < kElfHeaderBytes + loaded.file_size)
            return "piece " + std::to_string(i) + " lies in its two lists";
    }
    return room_problem(image);
}

std::string memory_problem(const std::uint8_t* data, const IosImage& image, const std::vector<IosSegment>& modules) {
    const std::string at = "RiftWii's piece needs the memory at " + hex(kAddress) + ", and ";
    if (!ios_memory_is_free(image, kAddress, kMemoryBytes)) return at + "a piece of this IOS is there";
    for (const IosSegment& segment : image.segments) {
        if (segment.type != kIosSegmentLoaded) continue;
        if (touches_piece(segment.physical_address, size_of(segment)) ||
            touches_piece(segment.virtual_address, size_of(segment))) {
            return at + "a piece of this IOS is there";
        }
        if (segment_domain(segment) != 0 && segment_domain(segment) != kSharedDomain &&
            shares_page_table(segment.virtual_address, size_of(segment))) {
            return at + "a piece of this IOS closes it to others";
        }
    }
    if (modules.empty()) return "none of its other files were read, so the memory at " + hex(kAddress) + " is not known";
    for (const IosSegment& segment : modules) {
        if (segment.type != kIosSegmentLoaded) continue;
        if (touches_piece(segment.physical_address, size_of(segment)) ||
            touches_piece(segment.virtual_address, size_of(segment))) {
            return at + "a module of this IOS is there";
        }
        if (segment_domain(segment) != kSharedDomain &&
            shares_page_table(segment.virtual_address, size_of(segment))) {
            return at + "a module of this IOS closes it to others";
        }
    }
    std::vector<IosMemoryRegion> regions;
    std::string error;
    if (!ios_kernel_memory(data, image, regions, error)) return error;
    for (const IosMemoryRegion& region : regions) {
        if (touches_piece(region.physical_address, region.size) || touches_piece(region.virtual_address, region.size))
            return at + "the kernel uses it (" + hex(region.virtual_address) + ", " + hex(region.size) + " bytes)";
        if (region.domain != kSharedDomain && shares_page_table(region.virtual_address, region.size))
            return at + "the kernel closes it to others";
    }
    return "";
}

// The loaded pieces are in the order of the addresses programs see in every
// known image, and Pro2vWii found that the kernel wants that.
std::string order_problem(const IosImage& image) {
    for (std::size_t i = 3; i < image.segments.size(); ++i) {
        if (image.segments[i].virtual_address <= image.segments[i - 1].virtual_address)
            return "piece " + std::to_string(i) + " is not in the order of the addresses";
    }
    return "";
}

void put_entry(std::uint8_t* entry, const IosSegment& segment, std::uint32_t alignment) {
    const std::uint32_t words[] = {segment.type,
                                   segment.file_offset,
                                   segment.virtual_address,
                                   segment.physical_address,
                                   segment.file_size,
                                   segment.memory_size,
                                   segment.flags,
                                   alignment};
    for (std::size_t i = 0; i < 8; ++i) put_be32(entry + i * 4, words[i]);
}

}  // namespace

bool ios_kernel_memory(const std::uint8_t* data, const IosImage& image, std::vector<IosMemoryRegion>& out,
                       std::string& error) {
    // Six words for each region: where it is, where programs see it, its size,
    // its domain, who may read and write it, and whether it is cached. The
    // first is the kernel's own megabyte, on every IOS this was described for.
    constexpr std::uint32_t kRegionBytes = 24;
    constexpr std::uint32_t kFirst[] = {0xFFF00000, 0xFFF00000, 0x00100000, kSharedDomain, 1, 1};
    out.clear();
    const std::uint8_t* const elf = elf_of(data, image);
    const std::uint8_t* found = nullptr;
    const std::uint8_t* found_end = nullptr;
    unsigned times = 0;
    for (const IosSegment& segment : image.segments) {
        if (segment.type != kIosSegmentLoaded || segment.virtual_address < kKernelAddress) continue;
        for (std::uint32_t at = 0; at + kRegionBytes <= segment.file_size; at += 4) {
            const std::uint8_t* const words = elf + segment.file_offset + at;
            bool same = true;
            for (std::uint32_t i = 0; same && i < 6; ++i) same = be32(words + i * 4) == kFirst[i];
            if (!same) continue;
            ++times;
            found = words;
            found_end = elf + segment.file_offset + segment.file_size;
        }
    }
    if (times != 1) {
        error = "its kernel's list of memory was found " + std::to_string(times) + " times, not once";
        return false;
    }
    for (; found_end - found >= static_cast<std::ptrdiff_t>(kRegionBytes); found += kRegionBytes) {
        IosMemoryRegion region;
        region.physical_address = be32(found);
        region.virtual_address = be32(found + 4);
        region.size = be32(found + 8);
        region.domain = be32(found + 12);
        const std::uint32_t misaligned = (region.physical_address | region.virtual_address | region.size) & (kPage - 1);
        if (region.size == 0 || misaligned != 0 || region.domain > 15 || be32(found + 16) > 3 || be32(found + 20) > 1)
            break;
        out.push_back(region);
    }
    // A list that was read whole has the game's MEM2 and the place where the
    // kernel finds the table of pieces.
    const auto holds = [&out](std::uint32_t address) {
        return std::any_of(out.begin(), out.end(), [address](const IosMemoryRegion& region) {
            return address >= region.virtual_address && address - region.virtual_address < region.size;
        });
    };
    if (!holds(kGameMem2) || !holds(image.segments[0].virtual_address)) {
        error = "its kernel's list of memory is not as RiftWii knows it (" + std::to_string(out.size()) + " parts)";
        return false;
    }
    error.clear();
    return true;
}

std::string ios_piece_problem(const std::uint8_t* data, std::size_t size, const IosImage& image,
                              const std::vector<IosSegment>& modules) {
    std::string problem = ios_image_problem(image);
    if (!problem.empty()) return problem;
    if (data == nullptr || size != kImageHeaderBytes + image.loader_size + image.elf_size)
        return "its file has another size than its header says";
    problem = lists_problem(elf_of(data, image), image);
    if (!problem.empty()) return problem;
    problem = memory_problem(data, image, modules);
    if (!problem.empty()) return problem;
    return order_problem(image);
}

std::string ios_piece_memory_problem(const std::uint8_t* data, std::size_t size, const IosImage& image,
                                     const std::vector<IosSegment>& modules) {
    const std::string problem = ios_image_problem(image);
    if (!problem.empty()) return problem;
    if (data == nullptr || size != kImageHeaderBytes + image.loader_size + image.elf_size)
        return "its file has another size than its header says";
    return memory_problem(data, image, modules);
}

std::uint32_t ios_process_count(const IosImage& image) {
    for (const IosSegment& segment : image.segments) {
        if (segment.type == kTypeNotes && segment.file_size >= kNotesHeaderBytes)
            return (segment.file_size - kNotesHeaderBytes) / kProcessBytes;
    }
    return 0;
}

std::uint32_t ios_piece_image_bytes(const IosImage& image) {
    return kImageHeaderBytes + image.loader_size + image.elf_size + kShift + kFileBytes;
}

bool put_ios_piece(const std::uint8_t* data, std::size_t size, const IosImage& image,
                   const std::vector<IosSegment>& modules, std::uint32_t start_number, std::uint8_t* out,
                   std::size_t out_size, std::string& error) {
    error = ios_piece_problem(data, size, image, modules);
    if (!error.empty()) return false;
    if (out == nullptr || out_size != ios_piece_image_bytes(image)) {
        error = "the room for the changed image has the wrong size";
        return false;
    }
    std::memset(out, 0, out_size);
    const std::uint8_t* const old_elf = elf_of(data, image);
    const std::uint32_t count = static_cast<std::uint32_t>(image.segments.size());
    const std::uint32_t notes_bytes = image.segments[1].file_size;
    const std::uint32_t old_lists_end = kElfHeaderBytes + image.segments[2].file_size;
    const std::uint32_t new_elf_size = image.elf_size + kShift + kFileBytes;

    // Up to the ELF header as it was, with the new size and count.
    const std::uint32_t elf_at = kImageHeaderBytes + image.loader_size;
    std::memcpy(out, data, elf_at + kElfHeaderBytes);
    put_be32(out + 8, new_elf_size);
    std::uint8_t* const elf = out + elf_at;
    put_be16(elf + 44, static_cast<std::uint16_t>(count + 1));

    IosSegment piece;
    piece.type = kIosSegmentLoaded;
    piece.file_offset = image.elf_size + kShift;
    piece.virtual_address = piece.physical_address = kAddress;
    piece.file_size = kFileBytes;
    piece.memory_size = kMemoryBytes;  // IOS clears what the file does not fill
    piece.flags = kFlags;

    // Kept in the order of the addresses (order_problem). The lists are at a
    // higher one, so the piece comes before them, as Pro2vWii's do.
    std::uint32_t place = count;
    while (place > 2 && image.segments[place - 1].virtual_address > kAddress) --place;
    for (std::uint32_t i = 0; i < count; ++i) {
        IosSegment segment = image.segments[i];
        if (i == 0) {
            segment.file_size += kEntryBytes;
            segment.memory_size += kEntryBytes;
        } else if (i == 1) {
            segment.file_offset += kEntryBytes;
            segment.virtual_address += kEntryBytes;
            segment.physical_address += kEntryBytes;
            segment.file_size += kProcessBytes;
            segment.memory_size += kProcessBytes;
        } else if (i == 2) {
            segment.file_size += kGrowth;  // inside the memory it has
        } else if (segment.file_offset >= old_lists_end) {
            segment.file_offset += kShift;
        }
        const std::uint32_t alignment = be32(old_elf + kElfHeaderBytes + i * kEntryBytes + 28);
        put_entry(elf + kElfHeaderBytes + (i < place ? i : i + 1) * kEntryBytes, segment, alignment);
    }
    put_entry(elf + kElfHeaderBytes + place * kEntryBytes, piece, 4);

    // The processes as they were, then the piece's.
    std::uint8_t* const notes = elf + kElfHeaderBytes + (count + 1) * kEntryBytes;
    std::memcpy(notes, old_elf + image.segments[1].file_offset, notes_bytes);
    put_be32(notes + 4, notes_bytes - kNotesHeaderBytes + kProcessBytes);
    const std::uint32_t process[] = {kNoteProcess,    kProcess,    kNoteEntry,    kAddress,
                                     kNotePriority,   kPriority,   kNoteStackBytes, kStackBytes,
                                     kNoteStackTop,   kAddress + kMemoryBytes};
    for (std::size_t i = 0; i < 10; ++i) put_be32(notes + notes_bytes + i * 4, process[i]);
    // Everything behind the two lists, as it was.
    const std::uint32_t rest_at = image.segments[1].file_offset + notes_bytes;
    std::memcpy(elf + rest_at + kShift, old_elf + rest_at, image.elf_size - rest_at);

    std::uint8_t* const code = elf + piece.file_offset;
    for (std::size_t i = 0; i < sizeof(kCode) / 4; ++i) put_be32(code + i * 4, kCode[i]);
    put_be32(code + kMagicAt, kMagic);
    put_be32(code + kVersionAt, kVersion);
    put_be32(code + kStartNumberAt, start_number);
    std::memcpy(code + kDeviceNameAt, kDeviceName, sizeof(kDeviceName));
    return true;
}

}  // namespace riftwii

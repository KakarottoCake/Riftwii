// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/iospiece.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "riftwii/byteorder.hpp"
#include "riftwii/disc.hpp"
#include "riftwii/launchargs.hpp"
#include "riftwii/osrestart.hpp"
#include "riftwii/rvz.hpp"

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
// anything it can read, so one piece can hold the code and its stack.
constexpr std::uint32_t kFlags = kSharedDomain << 20 | 6;

constexpr std::uint32_t kKernelAddress = 0xFFFF0000;
constexpr std::uint32_t kGameMem2 = 0x10000000;

constexpr std::uint32_t kWords[] = {
#include "iosrt_words.inc"
};
constexpr std::uint32_t kFileBytes = sizeof(kWords);
// The numbers of struct iosrt_header, made by the program's link.
constexpr std::uint32_t kFirstHeaderWord = IOSRT_HEADER_AT / 4;
constexpr std::uint32_t kModuleHook = kWords[kFirstHeaderWord + 1];
static_assert(kWords[kFirstHeaderWord] == kFileBytes, "the words are the whole program");
static_assert(kWords[kFirstHeaderWord + 4] == kAddress + kMemoryBytes, "its stack is at the end of its memory");
static_assert(kFileBytes < kMemoryBytes - IOSRT_STACK_BYTES, "it fits");
static_assert(kAddress % kPage == 0 && kMemoryBytes % kPage == 0, "IOS gives memory by the page");
static_assert(sizeof(iosrt_header) + IOSRT_HEADER_AT <= IOSRT_CONFIG_AT, "the loader's part follows the header");

std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08x", static_cast<unsigned>(value));
    return text;
}

// Whether the pages IOS gives something end up over the piece's own.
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

// Thumb code that does the moved instructions and goes on behind them, without
// changing a register:
//     push {r0, r1}; ldr r0, [pc, #4]; str r0, [sp, #4]; pop {r0, pc}
// and the address, with the bit that says Thumb.
void put_onward(std::uint8_t* out, const IosDiscPlace& place) {
    for (std::uint32_t i = 0; i < ios_disc::kMovedWords; ++i) put_be32(out + i * 4, place.words[i]);
    put_be32(out + 12, 0xB4034801);
    put_be32(out + 16, 0x9001BD01);
    put_be32(out + 20, (place.address + ios_disc::kMovedBytes) | 1);
}

// What the loader fills in of the program: struct iosrt_config.
void put_config(std::uint8_t* config, const IosImage& image, const IosPieceOptions& options) {
    static_assert(ios_disc::kMovedWords == IOSRT_MOVED_WORDS, "both agree on what a detour takes");
    put_be32(config + offsetof(iosrt_config, start_number), options.start_number);
    if (options.disc == nullptr) return;
    put_be32(config + offsetof(iosrt_config, module_call), image.module_call);
    put_be32(config + offsetof(iosrt_config, disc_entry), options.disc->entry);
    put_be32(config + offsetof(iosrt_config, put_detours), options.put_detours ? 1 : 0);
    put_be32(config + offsetof(iosrt_config, disc_mark_at), ios_disc::kMarkAt);
    put_be32(config + offsetof(iosrt_config, disc_mark), options.disc->mark);
    // put_ios_piece has refused a program of no known build. Without these the piece
    // itself refuses an image.
    put_be32(config + offsetof(iosrt_config, read_hash), options.disc->build->read_hash_at);
    put_be32(config + offsetof(iosrt_config, read_control), options.disc->build->read_control_at);
    put_be32(config + offsetof(iosrt_config, disc_from), options.disc->memory_from);
    put_be32(config + offsetof(iosrt_config, disc_to), options.disc->memory_to);
    const IosDiscPlace* const places[IOSRT_PLACES] = {&options.disc->ioctl, &options.disc->command};
    for (std::uint32_t i = 0; i < IOSRT_PLACES; ++i) {
        std::uint8_t* const place = config + offsetof(iosrt_config, places) + i * 16;
        put_be32(place, places[i]->address);
        for (std::uint32_t j = 0; j < IOSRT_MOVED_WORDS; ++j) put_be32(place + 4 + j * 4, places[i]->words[j]);
        put_onward(config + offsetof(iosrt_config, onward) + i * 24, *places[i]);
    }
}

// The kernel's word for what it calls after a module, which recognize_kernel
// found in the file. False when it is not there.
bool put_module_hook(std::uint8_t* elf, const IosImage& image, std::uint32_t moved_by) {
    for (const IosSegment& segment : image.segments) {
        if (segment.type != kIosSegmentLoaded || image.module_call_at < segment.virtual_address) continue;
        const std::uint32_t inside = image.module_call_at - segment.virtual_address;
        if (segment.file_size < 4 || inside > segment.file_size - 4) continue;
        std::uint8_t* const word = elf + segment.file_offset + moved_by + inside;
        if (be32(word) != image.module_call) return false;
        put_be32(word, kModuleHook);
        return true;
    }
    return false;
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

// Where they are in IOS56, 57, 58, 61, 70 and 80 of a Wii and IOS56, 57 and 58 of a
// Wii U, by d2x's table (source/mload-module/patches.c), and what is there:
// "movs r0, #7", and 7 stands for a wrong signature.
constexpr std::uint32_t kSignatureChecks[kIosSignatureChecks] = {0x13A7547A, 0x13A75626};
constexpr std::uint16_t kAnswerWrong = 0x2007, kAnswerRight = 0x2000;

bool find_ios_signature_checks(const std::uint8_t* data, std::size_t size, const IosImage& image,
                               std::uint32_t (&file_at)[kIosSignatureChecks], std::string& error) {
    error = ios_image_problem(image);
    if (!error.empty()) return false;
    if (data == nullptr || size != kImageHeaderBytes + image.loader_size + image.elf_size) {
        error = "its file has another size than its header says";
        return false;
    }
    const std::uint32_t elf_at = kImageHeaderBytes + image.loader_size;
    for (std::size_t i = 0; i < kIosSignatureChecks; ++i) {
        const std::uint32_t address = kSignatureChecks[i];
        const IosSegment* holder = nullptr;
        // Not the lists, the first three: they do not move with the rest.
        for (std::size_t j = 3; j < image.segments.size(); ++j) {
            const IosSegment& segment = image.segments[j];
            if (segment.type == kIosSegmentLoaded && address >= segment.virtual_address && segment.file_size >= 2 &&
                address - segment.virtual_address <= segment.file_size - 2)
                holder = &segment;
        }
        if (holder == nullptr) {
            error = "nothing is loaded at " + hex(address);
            return false;
        }
        file_at[i] = elf_at + holder->file_offset + (address - holder->virtual_address);
        const std::uint16_t there = be16(data + file_at[i]);
        if (there != kAnswerWrong) {
            error = "it has " + hex(there) + " at " + hex(address) + ", not " + hex(kAnswerWrong);
            return false;
        }
    }
    return true;
}

bool put_ios_piece(const std::uint8_t* data, std::size_t size, const IosImage& image,
                   const std::vector<IosSegment>& modules, const IosPieceOptions& options, std::uint8_t* out,
                   std::size_t out_size, std::string& error) {
    error = ios_piece_problem(data, size, image, modules);
    if (error.empty() && options.disc != nullptr) error = ios_disc_problem(*options.disc);
    if (!error.empty()) return false;
    std::uint32_t signature_checks[kIosSignatureChecks] = {};
    if (options.take_any_signature && !find_ios_signature_checks(data, size, image, signature_checks, error)) return false;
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
                                     kNotePriority,   kPriority,   kNoteStackBytes, IOSRT_STACK_BYTES,
                                     kNoteStackTop,   kAddress + kMemoryBytes};
    for (std::size_t i = 0; i < 10; ++i) put_be32(notes + notes_bytes + i * 4, process[i]);
    // Everything behind the two lists, as it was.
    const std::uint32_t rest_at = image.segments[1].file_offset + notes_bytes;
    std::memcpy(elf + rest_at + kShift, old_elf + rest_at, image.elf_size - rest_at);

    std::uint8_t* const code = elf + piece.file_offset;
    for (std::size_t i = 0; i < kFileBytes / 4; ++i) put_be32(code + i * 4, kWords[i]);
    put_config(code + IOSRT_CONFIG_AT, image, options);
    if (options.disc != nullptr && !put_module_hook(elf, image, kShift)) {
        error = "the kernel's word for its module call is not where it was found";
        return false;
    }
    if (options.take_any_signature) {
        for (const std::uint32_t at : signature_checks) put_be16(out + at + kShift, kAnswerRight);
    }
    return true;
}

bool put_ios_disc_list(const D2xFragmentList& map, std::uint32_t device, std::uint8_t* out, std::size_t room, std::size_t& bytes,
                       std::string& error) {
    bytes = 0;
    if (map.size == 0 || map.size > IOSRT_DISC_MOST_SECTORS) {
        error = "the image is of a disc of " + std::to_string(map.size) + " sectors, which no Wii disc has";
        return false;
    }
    std::uint32_t at = 0, pieces = 0;
    const auto add = [&](std::uint32_t card_sector, std::uint32_t sectors) {
        const std::size_t place = sizeof(iosrt_disc_list) + pieces * sizeof(iosrt_disc_piece);
        if (pieces++ < IOSRT_DISC_PIECES && out != nullptr && place + sizeof(iosrt_disc_piece) <= room) {
            put_be32(out + place + offsetof(iosrt_disc_piece, at), at);
            put_be32(out + place + offsetof(iosrt_disc_piece, card_sector), card_sector);
            put_be32(out + place + offsetof(iosrt_disc_piece, sectors), sectors);
        }
        at += sectors;
    };
    for (const D2xFragment& entry : map.entries) {
        if (entry.count == 0 || entry.offset < at || entry.offset >= map.size || entry.count > map.size - entry.offset ||
            entry.sector == IOSRT_DISC_HOLE || std::uint64_t{entry.sector} + entry.count > 0x100000000ull) {
            error = "the image's list of pieces is damaged at sector " + std::to_string(entry.offset);
            return false;
        }
        if (entry.offset > at) add(IOSRT_DISC_HOLE, entry.offset - at);
        add(entry.sector, entry.count);
    }
    if (pieces == 0) {
        error = "the image has nothing in it";
        return false;
    }
    if (at < map.size) add(IOSRT_DISC_HOLE, map.size - at);
    const std::size_t wanted = sizeof(iosrt_disc_list) + std::size_t{pieces} * sizeof(iosrt_disc_piece);
    if (pieces > IOSRT_DISC_PIECES || out == nullptr || wanted > room) {
        error = "the image is in too many pieces: " + std::to_string(pieces) + ", at most " +
                std::to_string(IOSRT_DISC_PIECES) + " fit";
        return false;
    }
    put_be32(out + offsetof(iosrt_disc_list, sectors), map.size);
    put_be32(out + offsetof(iosrt_disc_list, pieces), pieces);
    put_be32(out + offsetof(iosrt_disc_list, device), device);
    bytes = wanted;
    error.clear();
    return true;
}

namespace {

// Sorted, and joined where they touch or overlap.
void put_in_order(std::vector<Fragment>& places) {
    std::sort(places.begin(), places.end(), [](const Fragment& a, const Fragment& b) { return a.sector < b.sector; });
    std::size_t kept = 0;
    for (const Fragment& place : places) {
        if (place.sector_count == 0) continue;
        if (kept != 0 && place.sector <= places[kept - 1].sector + places[kept - 1].sector_count) {
            Fragment& last = places[kept - 1];
            last.sector_count = std::max(last.sector_count, place.sector + place.sector_count - last.sector);
        } else {
            places[kept++] = place;
        }
    }
    places.resize(kept);
}

}  // namespace

std::vector<Fragment> card_places(const std::vector<rt_entry>& entries) {
    std::vector<Fragment> out;
    for (const rt_entry& entry : entries) {
        if (entry.kind != RT_KIND_SD || entry.length == 0) continue;
        out.push_back({entry.source, (std::uint64_t{entry.skip} + entry.length + RT_SECTOR_BYTES - 1) / RT_SECTOR_BYTES});
    }
    put_in_order(out);
    return out;
}

namespace {
constexpr char kPieceRequest[] = "piece=";

bool is_piece_request(const std::string& arg) { return arg.compare(0, sizeof(kPieceRequest) - 1, kPieceRequest) == 0; }

std::string piece_request_line(const std::string& game, std::uint32_t card) {
    char serial[9];
    std::snprintf(serial, sizeof(serial), "%08X", static_cast<unsigned>(card));
    return std::string(kPieceRequest) + "saves:" + game + ":" + serial;
}

// The game that a request names, or nothing when it names none, two, or not a whole ID.
std::string requested_game(const std::vector<std::string>& args) {
    std::string game;
    for (const std::string& arg : args) {
        if (arg.compare(0, 5, "game=") != 0) continue;
        if (!game.empty()) return std::string();
        game = arg.substr(5);
        const auto of_an_id = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
        if (game.size() != 6 || !std::all_of(game.begin(), game.end(), of_an_id)) return std::string();
    }
    return game;
}

// A Reset's own request that says where on the card the game is.
bool for_a_game_on_the_card(const std::vector<std::string>& args) {
    bool reset = false, card = false, path = false;
    for (const std::string& arg : args) {
        reset = reset || arg == "reset=1";
        card = card || arg == "from=sd";
        path = path || (arg.compare(0, 9, "path=sd:/") == 0 && arg.size() > 9);
    }
    return reset && card && path;
}
}  // namespace

bool add_piece_request(std::vector<std::string>& args, std::uint32_t card) {
    const std::string game = requested_game(args);
    if (game.empty() || card == 0 || !for_a_game_on_the_card(args)) return false;
    args.erase(std::remove_if(args.begin(), args.end(), is_piece_request), args.end());
    args.push_back(piece_request_line(game, card));
    return true;
}

bool has_piece_request(const std::vector<std::string>& args) {
    return std::any_of(args.begin(), args.end(), is_piece_request);
}

bool take_piece_request(std::vector<std::string>& args, std::uint32_t card, PieceRequest& out, std::string& error) {
    out = {};
    const std::string game = requested_game(args);
    const auto at = std::find_if(args.begin(), args.end(), is_piece_request);
    if (at == args.end() || std::count_if(args.begin(), args.end(), is_piece_request) != 1 || game.empty()) {
        error = "the request does not name one game";
        return false;
    }
    constexpr std::size_t kSerialDigits = 8;
    const std::string wanted = piece_request_line(game, card);
    const std::size_t before_serial = wanted.size() - kSerialDigits;
    if (at->size() != wanted.size() || at->compare(0, before_serial, wanted, 0, before_serial) != 0) {
        error = "the request is for another game than the one it starts, or from an older RiftWii";
        return false;
    }
    if (card == 0 || *at != wanted) {
        error = "the request was made on another SD card";
        return false;
    }
    if (!for_a_game_on_the_card(args)) {
        error = "the request is not of a game on the SD card that reset itself";
        return false;
    }
    args.erase(at);
    out.game = game;
    out.card = card;
    return true;
}

std::uint32_t fat32_serial(const std::uint8_t* boot_sector) {
    // The byte before the number says whether it is there.
    if (boot_sector[66] != 0x28 && boot_sector[66] != 0x29) return 0;
    return static_cast<std::uint32_t>(boot_sector[67]) | static_cast<std::uint32_t>(boot_sector[68]) << 8 |
           static_cast<std::uint32_t>(boot_sector[69]) << 16 | static_cast<std::uint32_t>(boot_sector[70]) << 24;
}

bool read_fat32_serial(const BlockReader& card, const Fat32Volume& volume, std::uint32_t& serial) {
    alignas(32) std::uint8_t first[kFatBlockBytes];
    if (!card(volume.geometry().volume_lba, 1, first)) return false;
    serial = fat32_serial(first);
    return true;
}

std::uint32_t ios_write_places(std::uint32_t disc_pieces) {
    if (disc_pieces >= IOSRT_DISC_PIECES) return 0;
    return static_cast<std::uint32_t>((IOSRT_DISC_PIECES - disc_pieces) * sizeof(iosrt_disc_piece) /
                                      sizeof(iosrt_card_range));
}

std::size_t ios_write_list_bytes(std::size_t places) {
    return sizeof(iosrt_writes) + places * sizeof(iosrt_card_range);
}

bool put_ios_write_list(std::uint32_t first, std::uint32_t count, std::vector<Fragment>& keep_out, std::uint8_t* out,
                        std::size_t room, std::size_t& bytes, std::string& error) {
    bytes = 0;
    for (const Fragment& place : keep_out) {
        if (place.sector >= 0x100000000ull || place.sector_count > 0x100000000ull - place.sector) {
            error = "one of the files to keep clear of is where no card has a sector";
            return false;
        }
    }
    put_in_order(keep_out);
    if (keep_out.empty() || count == 0) {
        error = "there is nothing on the card to keep clear of";
        return false;
    }
    if (keep_out.size() > ios_write_places(0) || ios_write_list_bytes(keep_out.size()) > room) {
        error = "the files to keep clear of are in too many pieces: " + std::to_string(keep_out.size());
        return false;
    }
    put_be32(out + offsetof(iosrt_writes, first), first);
    put_be32(out + offsetof(iosrt_writes, count), count);
    put_be32(out + offsetof(iosrt_writes, places), static_cast<std::uint32_t>(keep_out.size()));
    std::uint8_t* at = out + sizeof(iosrt_writes);
    for (const Fragment& place : keep_out) {
        // One place can't be all 2^32 sectors: the card's first one is never a file's.
        put_be32(at, static_cast<std::uint32_t>(place.sector));
        put_be32(at + 4, static_cast<std::uint32_t>(place.sector_count));
        at += sizeof(iosrt_card_range);
    }
    bytes = ios_write_list_bytes(keep_out.size());
    error.clear();
    return true;
}

bool piece_game_paths(const std::string& path, UsbImageFormat format, const std::string& game_id,
                      const std::string& made_dir, const std::vector<std::string>& siblings,
                      std::vector<std::string>& out, std::string& error) {
    if (format == UsbImageFormat::Rvz) {
        const std::string made = made_dir + "/" + game_id;
        out = {path, made + ".stub", made + ".groups"};
        return true;
    }
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string::npos) {
        error = "the game is in no folder";
        return false;
    }
    return collect_split_pieces(path.substr(0, slash), path.substr(slash + 1), siblings, format, out, error);
}

bool piece_write_places(const Fat32Geometry& volume, const std::vector<Fragment>& game,
                        const std::vector<Fragment>& packs, PieceWritePlaces& out, std::string& error) {
    out = {};
    const std::uint64_t start = volume.volume_lba, blocks = volume.blocks_per_sector();
    // Behind the last cluster there may be sectors of the volume that no file ever has.
    const std::uint64_t end = volume.cluster_lba(volume.cluster_count + 1) + volume.sectors_per_cluster * blocks;
    if (blocks == 0 || volume.cluster_count == 0 || end <= start + 1 || end > 0x100000000ull ||
        end > start + volume.total_sectors * blocks || volume.reserved_sectors < 2) {
        error = "the card's volume has no place that could be written";
        return false;
    }
    const auto real = [](const Fragment& place) { return place.sector_count != 0; };
    if (std::none_of(game.begin(), game.end(), real)) {
        error = "the game has no place on the card that could be guarded";
        return false;
    }
    out.first = static_cast<std::uint32_t>(start + 1);
    out.count = static_cast<std::uint32_t>(end - out.first);
    out.behind = static_cast<std::uint32_t>(start + volume.total_sectors * blocks - end);
    out.keep_out = game;
    out.keep_out.insert(out.keep_out.end(), packs.begin(), packs.end());
    // FSInfo is the volume's second sector: libfat writes it there and nowhere else, and only
    // if the volume says that it is there.
    if (blocks > 1) out.keep_out.push_back({start + 1, blocks - 1});
    out.keep_out.push_back({start + 2 * blocks, (volume.reserved_sectors - 2) * blocks});
    out.allowed = true;
    return true;
}

const char* piece_reset_problem(const PieceWritePlaces& places) {
    if (!places.allowed)
        return "RiftWii's piece in IOS has the card and only reads it, so the request for the restart can't be written";
    if (places.card == 0)
        return "the card has no serial number, so the request for the restart could not say which card it is for";
    return nullptr;
}

bool piece_keeps_saves(bool piece_has_card, const PieceWritePlaces& places) { return piece_has_card && places.allowed; }

bool piece_takes_reset(const PieceWritePlaces& places, std::vector<std::string>& args, std::string& why) {
    if (const char* const problem = piece_reset_problem(places)) {
        why = problem;
        return false;
    }
    if (add_piece_request(args, places.card)) return true;
    why = "the request could not name the game and where it is on the card";
    return false;
}

const char* piece_pad_reset_blocked(const PadResetLaunch& launch, const char* why) {
    PadResetLaunch free = launch;
    free.sd_card_free = true;
    const char* other = nullptr;
    return why != nullptr && pad_hook_takes_reset(free, other)
               ? "RiftWii's piece in IOS has the SD card the request is written to"
               : why;
}

PieceRequestFound find_piece_request(const std::string& text, std::vector<std::string>& args, std::string& why) {
    if (launch_lines_from_text(text, args)) return has_piece_request(args) ? PieceRequestFound::Whole : PieceRequestFound::None;
    if (text.empty() || text.compare(0, 8, "--idle--") == 0) return PieceRequestFound::None;
    why = "restart.txt is on the card but can't be understood";
    return PieceRequestFound::Unclear;
}

namespace {
bool is_small_fat_boot_sector(const std::uint8_t* b) {
    const std::uint32_t sector = le16(b + 0x0B), cluster = b[0x0D], reserved = le16(b + 0x0E), fats = b[0x10];
    const std::uint32_t root_entries = le16(b + 0x11), fat = le16(b + 0x16);
    const std::uint32_t total = le16(b + 0x13) != 0 ? le16(b + 0x13) : le32(b + 0x20);
    if ((b[0] != 0xEB && b[0] != 0xE9 && b[0] != 0xE8) || b[0x1FE] != 0x55 || b[0x1FF] != 0xAA) return false;
    if (sector != 512 && sector != 1024 && sector != 2048 && sector != 4096) return false;
    if (cluster == 0 || (cluster & (cluster - 1)) != 0 || reserved == 0 || fats < 1 || fats > 2) return false;
    if (root_entries == 0 || fat == 0) return false;  // FAT32 has neither
    const std::uint32_t data = reserved + fats * fat + (root_entries * 32 + sector - 1) / sector;
    if (total <= data) return false;
    const std::uint32_t clusters = (total - data) / cluster;
    if (clusters == 0 || clusters > 65524) return false;
    return std::uint64_t(fat) * sector * 8 >= std::uint64_t(clusters + 2) * (clusters < 4085 ? 12 : 16);
}
}  // namespace

bool is_small_fat_card(const BlockReader& card) {
    Fat32Volume volume;
    std::string error;
    std::uint8_t first[kFatBlockBytes], boot[kFatBlockBytes];
    if (Fat32Volume::mount(card, volume, error) || !card(0, 1, first)) return false;
    if (is_small_fat_boot_sector(first)) return true;
    if (first[0x1FE] != 0x55 || first[0x1FF] != 0xAA) return false;
    bool found = false;
    for (const std::uint8_t* part = first + 0x1BE; part != first + 0x1FE; part += 16) {
        const std::uint32_t at = le32(part + 8);
        if (part[4] == 0 || at == 0) continue;
        if (!card(at, 1, boot)) return false;  // it could be FAT32
        found = found || is_small_fat_boot_sector(boot);
    }
    return found;
}

bool piece_request_gone(const BlockReader& card, const std::function<bool()>& libfat_misses_it) {
    return is_small_fat_card(card) ? libfat_misses_it() : piece_request_on(card) == PieceFileSeen::Absent;
}

PieceFileSeen piece_request_on(const BlockReader& card) {
    Fat32Volume volume;
    Fat32File found;
    std::string error;
    bool missing = false;
    if (!Fat32Volume::mount(card, volume, error)) return PieceFileSeen::Unknown;
    if (volume.lookup(kPieceRequestOnCard, found, missing, error)) return PieceFileSeen::Present;
    return missing ? PieceFileSeen::Absent : PieceFileSeen::Unknown;
}

PieceRequestFound unread_piece_request(PieceFileSeen libfat, const BlockReader& card, std::string& why) {
    using Seen = PieceFileSeen;
    const Seen own = piece_request_on(card);
    if (libfat == Seen::Absent && (own == Seen::Absent || is_small_fat_card(card))) return PieceRequestFound::None;
    if (libfat == Seen::Absent && own == Seen::Present)
        why = "RiftWii's two ways to read the card disagree on whether there is a restart.txt";
    else if (libfat == Seen::Present || own == Seen::Present)
        why = "restart.txt is on the card but can't be read";
    else
        why = "RiftWii can't tell whether there is a restart.txt on the card";
    return PieceRequestFound::Unclear;
}

std::string piece_image_problem(const ByteSource& image, const std::string& name, const std::string& game) {
    std::string why;
    DiscHeader disc;
    std::uint8_t bytes[1024] = {};  // a WBFS file's header, and the start of its disc's from 512 on
    const std::uint8_t* header = bytes;
    std::size_t need = kDiscHeaderBytes;
    RvzHead rvz;
    UsbImageFormat format = UsbImageFormat::Iso;
    bool good = catalog_image_format(name, UsbImageFormat::Rvz, format);
    if (!good) {
        why = "it is no ISO, WBFS or RVZ";
    } else if (format == UsbImageFormat::Rvz) {
        good = read_rvz_head(image, rvz, why);
        header = rvz.disc_header.data();
        need = rvz.disc_header.size();
    } else {
        const bool wbfs = format == UsbImageFormat::Wbfs;
        if (wbfs) header += kUsbSectorBytes;
        const std::size_t take = wbfs ? kUsbSectorBytes + need : need;
        good = image.size() >= take && image.read(0, bytes, take);
        if (!good) {
            why = "it can't be read";
        } else if (wbfs && (std::memcmp(bytes, "WBFS", 4) != 0 || bytes[8] != 9 || bytes[12] == 0)) {
            good = false;
            why = "it is no WBFS file with a game";
        }
    }
    if (good && !(parse_disc_header(header, need, disc, why) && disc.wii_magic)) {
        good = false;
        why = "it has no Wii disc's header";
    }
    if (!good) return "the game's file " + name + " can't be used: " + why;
    if (disc.game_id == game) return std::string();
    return "the file " + name + " holds another game now, " + disc.game_id;
}

std::string piece_question_text(PieceRequestFound found, const std::string& game, const std::string& why) {
    const bool may_start = found == PieceRequestFound::Whole;
    const bool unclear = found == PieceRequestFound::Unclear;
    std::string text;
    if (may_start) {
        text = "Piece request: ASKING: start " + game +
               " again, with writes to the SD card allowed?\n\n"
               "It played through RiftWii's own program in IOS, which may write to this card. This is a test: the "
               "card may be lost.\n";
    } else {
        text = "Piece request: NOT TAKEN: " + why + ". Nothing was written to the card.\n\n";
        text += unclear ? "There may be a request on it to start a game again with RiftWii's own program in IOS and writes to "
                          "the card allowed.\n"
                        : "On this card is a request to start a game again with RiftWii's own program in IOS and "
                          "writes to the card allowed.\n";
    }
    text += unclear ? "THE CARD MAY BE DAMAGED: press HOME, and check it for errors on a computer first.\n\n"
                    : "If the game did not reset itself just now (the power went, or it froze), THE CARD MAY BE "
                      "DAMAGED: press HOME, and check it for errors on a computer first.\n\n";
    if (may_start) text += "A     Start the game again, with writes to the card allowed.\n";
    text += unclear ? "B     Delete restart.txt" : "B     Forget the request";
    text += " and open RiftWii, which writes to the card in its menu as always (settings, logs).\n"
            "HOME  Leave RiftWii. Nothing is written, and the next start asks again.\n\n"
            "These answer: a Wii Remote, or a GameCube controller in the Wii's own ports (Start is its HOME). No other "
            "controller does.\n";
    return text;
}

PieceAnswer piece_buttons_answer(bool a, bool b, bool home, bool may_start) {
    if (a + b + home != 1) return PieceAnswer::None;
    if (a) return may_start ? PieceAnswer::Start : PieceAnswer::None;
    return b ? PieceAnswer::Menu : PieceAnswer::Leave;
}

PieceAnswer piece_file_answer(const std::string& text, bool in_dolphin, bool may_start) {
    if (!in_dolphin) return PieceAnswer::None;
    if (text == "yes" || text == "fail") return may_start ? PieceAnswer::Start : PieceAnswer::None;
    if (text == "menu") return PieceAnswer::Menu;
    return text == "leave" ? PieceAnswer::Leave : PieceAnswer::None;
}

PieceAgain piece_again(PieceAgainCard& card, std::string& why) {
    if (!card.mount_to_read()) return PieceAgain::NoCard;
    const PieceRequestFound found = card.look(why);
    if (found == PieceRequestFound::None) return card.mount_to_write() ? PieceAgain::NoRequest : PieceAgain::NoCard;
    const PieceAnswer answer = card.ask(found, why);
    const bool start = answer == PieceAnswer::Start && found == PieceRequestFound::Whole;
    if (!start && answer != PieceAnswer::Menu) return PieceAgain::Leave;

    const auto failed = [&](const char* reason) {
        card.write_nothing_more();
        why = reason;
        return PieceAgain::Failed;
    };
    card.first_failure_ends_writes(true);
    if (!card.mount_to_write()) return failed("the card could not be mounted again");
    if (card.write_failed()) return failed("a write to the card failed");
    if (!card.remove_request()) return failed("restart.txt could not be deleted from the card");
    if (card.write_failed()) return failed("a write to the card failed");
    card.unmount();
    if (card.write_failed()) return failed("a write to the card failed");
    if (!card.request_is_gone()) return failed("the card, read back, does not say that restart.txt is gone");
    if (!card.mount_to_write()) return failed("the card could not be mounted again");
    if (card.write_failed()) return failed("a write to the card failed");
    card.first_failure_ends_writes(false);
    return start ? PieceAgain::Start : PieceAgain::Menu;
}

PieceLateCard piece_mount_without_asking(PieceAgainCard& card) {
    if (!card.mount_to_read()) return PieceLateCard::NotMounted;
    std::string why;
    if (card.look(why) == PieceRequestFound::None)
        return card.mount_to_write() ? PieceLateCard::Mounted : PieceLateCard::NotMounted;
    card.unmount();
    return PieceLateCard::LeftAlone;
}

std::string console_text(const std::string& text, std::size_t columns, std::size_t margin) {
    std::string out;
    for (std::size_t start = 0; start <= text.size();) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        std::string line = text.substr(start, end - start);
        start = end + 1;
        std::size_t hanging = line.find("  ");
        hanging = hanging == std::string::npos ? 0 : line.find_first_not_of(' ', hanging);
        if (hanging == std::string::npos || hanging >= columns / 2) hanging = 0;
        while (line.size() > columns) {
            std::size_t cut = line.rfind(' ', columns);
            const bool at_space = cut != std::string::npos && cut > hanging;
            if (!at_space) cut = columns;
            out += std::string(margin, ' ') + line.substr(0, cut) + "\n";
            line = std::string(hanging, ' ') + line.substr(at_space ? cut + 1 : cut);
        }
        if (!line.empty()) out += std::string(margin, ' ') + line;
        out += "\n";
    }
    return out;
}

std::vector<Fragment> outside_of_disc(std::vector<Fragment> files, const D2xFragmentList& map) {
    std::vector<Fragment> disc;
    for (const D2xFragment& entry : map.entries) disc.push_back({entry.sector, entry.count});
    put_in_order(disc);
    put_in_order(files);
    std::vector<Fragment> out;
    std::size_t next = 0;
    for (const Fragment& file : files) {
        std::uint64_t at = file.sector;
        const std::uint64_t end = file.sector + file.sector_count;
        while (next < disc.size() && disc[next].sector + disc[next].sector_count <= at) ++next;
        for (std::size_t i = next; i < disc.size() && disc[i].sector < end; ++i) {
            if (disc[i].sector > at) out.push_back({at, disc[i].sector - at});
            at = disc[i].sector + disc[i].sector_count;
        }
        if (at < end) out.push_back({at, end - at});
    }
    return out;
}

// Three letters stand for every region. The two games are those d2x has a rule for
// about the IOS they load (es-plugin); there may be more.
std::string ios_piece_game_problem(const std::string& game_id) {
    static constexpr struct {
        const char* id;
        const char* name;
    } kLoadAnotherIos[] = {{"RFP", "Wii Fit Plus"}, {"RCD", "Call of Duty 3"}};
    for (const auto& game : kLoadAnotherIos) {
        if (game_id.compare(0, 3, game.id) == 0)
            return std::string(game.name) + " loads another IOS while it runs, which has no piece of RiftWii's";
    }
    return "";
}

std::string ios_piece_held_problem(bool card, bool drive) {
    if (!card && !drive) return "";
    return std::string("RiftWii's piece may still have the ") + (card && drive ? "card and the USB drive" : card ? "card" : "USB drive") +
           " from before: restart the console before starting a game";
}

std::string piece_saves_problem(const PieceSaves& asked) {
    if (asked.game_on_usb) {
        const std::string yet = ", which RiftWii's piece can't do yet with a game on a USB drive";
        if (asked.allowed)
            return "the words that let RiftWii's piece write to the card are for a game on the SD card only: beside a "
                   "game on a USB drive nothing is written yet";
        if (asked.folder)
            return "saves can't be kept on the card or the drive yet with a game RiftWii's piece reads from a USB "
                   "drive: pick the Wii's own memory";
        if (asked.savegame) return "a pack keeps the game's save on the card" + yet;
        if (asked.dlc) return "a pack has downloadable content on the card" + yet;
        return "";
    }
    if (!asked.allowed) {
        const std::string yet = ", which RiftWii's piece can't do yet: it only reads the card";
        if (asked.folder) return "RiftWii's piece only reads the card, so saves can't be kept there";
        if (asked.savegame) return "a pack keeps the game's save on the card" + yet;
        if (asked.dlc) return "a pack has downloadable content on the card" + yet;
    }
    if (asked.folder && asked.folder_on_usb) return "RiftWii's piece can't keep saves on the USB drive";
    if (asked.folder && asked.whole_nand)
        return "the whole emulated NAND needs d2x's NAND emulation: with RiftWii's piece only the game's saves can be "
               "kept there";
    return "";
}

bool names_sd_slot(const std::uint8_t* bytes, std::size_t size) {
    static constexpr char kSlot[] = "/dev/sdio/slot0";
    constexpr std::size_t kLength = sizeof(kSlot) - 1;
    return size >= kLength && std::search(bytes, bytes + size, kSlot, kSlot + kLength) != bytes + size;
}

bool names_sd_slot(const DolHeader& dol, const std::function<const std::uint8_t*(const DolSection&)>& bytes_of) {
    return std::any_of(std::begin(dol.sections), std::end(dol.sections), [&](const DolSection& section) {
        return section.used() && names_sd_slot(bytes_of(section), section.size);
    });
}

}  // namespace riftwii

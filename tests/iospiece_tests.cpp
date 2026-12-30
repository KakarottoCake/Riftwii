// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// RiftWii's own piece in a copy of an IOS (riftwii/iospiece.hpp): the image it
// is put into, and its ARM words on the stand-in of arm926.hpp. The images here
// are made up: Nintendo's are not in the repository.
#include "riftwii/iospiece.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "arm926.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/iosstart.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;
using arm926::u32;
using u8 = std::uint8_t;
using Bytes = std::vector<u8>;

namespace {

constexpr u32 kLoaderSize = 0x40;
constexpr u32 kElfAt = 0x10 + kLoaderSize;
constexpr u32 kTableAt = kElfAt + 0x34;
constexpr u32 kPieces = 15;
constexpr u32 kNotesAt = kTableAt + kPieces * 0x20;
constexpr u32 kNotesBytes = 0x5C;  // two processes
constexpr u32 kListsBytes = kPieces * 0x20 + kNotesBytes;
constexpr u32 kKernelOffset = 0x280;  // in the ELF
constexpr u32 kKernelBytes = 0x3000;
constexpr u32 kModulesOffset = kKernelOffset + kKernelBytes;
constexpr u32 kModuleBytes = 0x40;
constexpr u32 kKernelPiece = 11;
constexpr u32 kHeapBytes = 0xC0000;  // the lists' piece in memory
constexpr u32 kGrowth = 0x48;
constexpr u32 kElfBytes = kModulesOffset + 11 * kModuleBytes;
constexpr u32 kRegionsOffset = kKernelOffset + 0x2800;
constexpr u32 kStartNumber = 0x12345678;
constexpr u32 kShared = 0x00F00006;

void put32(Bytes& bytes, u32 at, u32 value) { put_be32(&bytes[at], value); }
u32 get32(const Bytes& bytes, u32 at) { return be32(&bytes[at]); }

void put_piece(Bytes& bytes, u32 index, const std::vector<u32>& words) {
    for (u32 i = 0; i < 8; ++i) put32(bytes, kTableAt + index * 0x20 + i * 4, words[i]);
}

// In the order real images have: MEM2, what programs see elsewhere, the kernel.
u32 module_address(u32 index) {
    if (index == 3) return 0x13A80000;
    return index < kKernelPiece ? 0x20000000 + (index - 4) * 0x10000 : 0xFFFF4000 + (index - 12) * 0x2000;
}
u32 module_physical(u32 index) {
    return index > 3 && index < kKernelPiece ? 0x13A90000 + (index - 4) * 0x10000 : module_address(index);
}

Bytes make_image() {
    Bytes bytes(kElfAt + kElfBytes);
    // No byte is 0 or by chance the same as its neighbour's.
    for (u32 i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<u8>(1 + i * 7 % 251);
    put32(bytes, 0, 0x10);
    put32(bytes, 4, kLoaderSize);
    put32(bytes, 8, kElfBytes);
    put32(bytes, kElfAt, 0x7F454C46);
    put32(bytes, kElfAt + 24, 0xFFFF0000);
    put32(bytes, kElfAt + 28, 0x34);
    put_be16(&bytes[kElfAt + 42], 0x20);
    put_be16(&bytes[kElfAt + 44], kPieces);
    put_piece(bytes, 0, {6, 0x34, 0x138F0000, 0x138F0000, kPieces * 0x20, kPieces * 0x20, 0x00F00004, 4});
    put_piece(bytes, 1, {4, 0x34 + kPieces * 0x20, 0x138F0000 + kPieces * 0x20, 0x138F0000 + kPieces * 0x20,
                         kNotesBytes, kNotesBytes, 0x00F00004, 4});
    put_piece(bytes, 2, {1, 0x34, 0x138F0000, 0x138F0000, kListsBytes, kHeapBytes, 0x00F00004, 0x1000});
    put_piece(bytes, kKernelPiece, {1, kKernelOffset, 0xFFFF0000, 0x0D410000, kKernelBytes, kKernelBytes, 5, 0x8000});
    for (u32 i = 3, at = kModulesOffset; i < kPieces; ++i) {
        if (i == kKernelPiece) continue;
        put_piece(bytes, i, {1, at, module_address(i), module_physical(i),
                             kModuleBytes, 0x2000, i << 20 | 5, 0x8000});
        at += kModuleBytes;
    }
    const std::vector<u32> notes = {0,    kNotesBytes - 12, 6,
                                    0x0B, 0, 9, 0x20000001, 0x7D, 0x50, 0x7E, 0x4000, 0x7F, 0x20104000,
                                    0x0B, 1, 9, 0x20100001, 0x7D, 0x50, 0x7E, 0x4000, 0x7F, 0x20204000};
    for (u32 i = 0; i < notes.size(); ++i) put32(bytes, kNotesAt + i * 4, notes[i]);
    const u32 kernel = kElfAt + kKernelOffset;
    put32(bytes, kernel + 0x17D4, 0xFFFF2488);
    put32(bytes, kernel + 0x131C, 0xFFFF2564);
    put32(bytes, kernel + 0x1AC, 0x935E0000);
    const u32 regions[][6] = {{0xFFF00000, 0xFFF00000, 0x00100000, 15, 1, 1},
                              {0x0D800000, 0x0D800000, 0x000D0000, 15, 2, 0},
                              {0x138F0000, 0x138F0000, 0x000C0000, 15, 2, 1},
                              {0x10000000, 0x10000000, 0x03600000, 8, 3, 1},
                              {0, 0, 0, 0, 0, 0}};
    for (u32 i = 0; i < 5; ++i)
        for (u32 j = 0; j < 6; ++j) put32(bytes, kElfAt + kRegionsOffset + i * 24 + j * 4, regions[i][j]);
    return bytes;
}

IosSegment module_at(u32 address, u32 size = 0x1000, u32 flags = kShared) {
    IosSegment segment;
    segment.type = kIosSegmentLoaded;
    segment.virtual_address = segment.physical_address = address;
    segment.memory_size = size;
    segment.flags = flags;
    return segment;
}
const std::vector<IosSegment> kModules = {module_at(0x13B00000)};

// The piece's own words, as the loader has them.
constexpr u32 kPieceWords[] = {
#include "../src/patching/iosrt_words.inc"
};
constexpr u32 kPieceFileBytes = sizeof(kPieceWords);
constexpr u32 kModuleHook = kPieceWords[IOSRT_HEADER_AT / 4 + 1];
constexpr u32 kPieceEnd = ios_piece::kAddress + ios_piece::kMemoryBytes;

IosPieceOptions with_number(u32 start_number) {
    IosPieceOptions options;
    options.start_number = start_number;
    return options;
}

IosImage parsed(const Bytes& bytes) {
    IosImage image;
    std::string error;
    EXPECT_TRUE(parse_ios_image(bytes.data(), bytes.size(), image, error));
    EXPECT_EQ(error, "");
    return image;
}

std::string problem(const Bytes& bytes, const std::vector<IosSegment>& modules = kModules) {
    const IosImage image = parsed(bytes);
    const std::string why = ios_piece_problem(bytes.data(), bytes.size(), image, modules);
    // What is refused is never built either.
    Bytes out(ios_piece_image_bytes(image));
    std::string error;
    EXPECT_EQ(put_ios_piece(bytes.data(), bytes.size(), image, modules, with_number(1), out.data(), out.size(), error), why.empty());
    EXPECT_EQ(error, why);
    return why;
}

Bytes changed(const IosPieceOptions& options = with_number(kStartNumber)) {
    const Bytes bytes = make_image();
    const IosImage image = parsed(bytes);
    Bytes out(ios_piece_image_bytes(image), 0xEE);
    std::string error;
    EXPECT_TRUE(put_ios_piece(bytes.data(), bytes.size(), image, kModules, options, out.data(), out.size(), error));
    EXPECT_EQ(error, "");
    return out;
}

bool same(const Bytes& a, u32 at_a, const Bytes& b, u32 at_b, u32 size) {
    return at_a + size <= a.size() && at_b + size <= b.size() && std::memcmp(&a[at_a], &b[at_b], size) == 0;
}

void test_changed_image() {
    const Bytes before = make_image();
    const Bytes after = changed();
    const IosImage old_image = parsed(before);
    const IosImage image = parsed(after);
    constexpr u32 kShift = 0x60;
    EXPECT_EQ(after.size(), before.size() + kShift + kPieceFileBytes);
    EXPECT_EQ(ios_image_bytes(image), after.size());
    EXPECT_TRUE(image.kernel == old_image.kernel);
    EXPECT_EQ(image.segments.size(), std::size_t{kPieces + 1});

    // The header, loader and ELF header: only the size and the count changed.
    Bytes head(before.begin(), before.begin() + kTableAt);
    put32(head, 8, kElfBytes + kShift + kPieceFileBytes);
    put_be16(&head[kElfAt + 44], kPieces + 1);
    EXPECT_TRUE(same(head, 0, after, 0, kTableAt));

    // The piece is in front of the first one at a higher address: the lists.
    const IosSegment& piece = image.segments[2];
    EXPECT_EQ(piece.virtual_address, ios_piece::kAddress);
    EXPECT_EQ(piece.physical_address, ios_piece::kAddress);
    EXPECT_EQ(piece.file_size, kPieceFileBytes);
    EXPECT_EQ(piece.memory_size, ios_piece::kMemoryBytes);
    EXPECT_EQ(piece.flags, kShared);
    EXPECT_EQ(piece.file_offset + piece.file_size, image.elf_size);
    EXPECT_TRUE(std::is_sorted(image.segments.begin() + 2, image.segments.end(),
                               [](const IosSegment& a, const IosSegment& b) { return a.virtual_address < b.virtual_address; }));

    // The lists' own entries grew, by one entry each, inside the memory they had.
    EXPECT_EQ(image.segments[0].file_size, (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[0].memory_size, (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].file_offset, 0x34 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].virtual_address, 0x138F0000 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].physical_address, 0x138F0000 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].file_size, kNotesBytes + 0x28);
    EXPECT_EQ(image.segments[1].memory_size, kNotesBytes + 0x28);
    EXPECT_EQ(image.segments[3].file_offset, 0x34u);
    EXPECT_EQ(image.segments[3].file_size, kListsBytes + kGrowth);
    EXPECT_EQ(image.segments[3].memory_size, kHeapBytes);
    EXPECT_EQ(image.segments[3].file_offset + image.segments[3].file_size,
              image.segments[1].file_offset + image.segments[1].file_size);
    EXPECT_EQ(image.segments[3].virtual_address, 0x138F0000u);

    // Every other piece: the same entry but for its place in the file, and
    // word for word the same content.
    for (u32 i = 3; i < kPieces; ++i) {
        const u32 old_entry = kTableAt + i * 0x20, entry = old_entry + 0x20;
        EXPECT_EQ(get32(after, entry), get32(before, old_entry));
        EXPECT_EQ(get32(after, entry + 4), get32(before, old_entry + 4) + kShift);
        EXPECT_TRUE(same(before, old_entry + 8, after, entry + 8, 0x18));
        const IosSegment& old_segment = old_image.segments[i];
        EXPECT_TRUE(same(before, kElfAt + old_segment.file_offset, after, kElfAt + image.segments[i + 1].file_offset,
                         old_segment.file_size));
    }
    // And everything behind the old lists, padding too.
    const u32 rest = kNotesAt + kNotesBytes;
    EXPECT_TRUE(same(before, rest, after, rest + kShift, static_cast<u32>(before.size()) - rest));

    // The processes: the old ones, and then the piece's.
    const u32 notes = kElfAt + image.segments[1].file_offset;
    EXPECT_EQ(get32(after, notes), 0u);
    EXPECT_EQ(get32(after, notes + 4), kNotesBytes - 12 + 0x28);
    EXPECT_TRUE(same(before, kNotesAt + 8, after, notes + 8, kNotesBytes - 8));
    const u32 process[] = {0x0B, 4, 9, 0x13700000, 0x7D, 0x48, 0x7E, IOSRT_STACK_BYTES, 0x7F, kPieceEnd};
    for (u32 i = 0; i < 10; ++i) EXPECT_EQ(get32(after, notes + kNotesBytes + i * 4), process[i]);

    // The room for the image must be exactly right.
    Bytes out(after.size() + 4);
    std::string error;
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, with_number(1), out.data(), out.size(), error));
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, with_number(1), out.data(), after.size() - 4, error));
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, with_number(1), nullptr, after.size(), error));
    EXPECT_FALSE(error.empty());
    // A changed image does not take a second one.
    EXPECT_FALSE(ios_piece_problem(after.data(), after.size(), image, kModules).empty());
}

// Two instructions change for it and nothing else, or the image is not built.
void test_any_signature() {
    constexpr u32 kMoved = 0x60;  // what the two longer lists take, in whole cache lines
    // Two modules at the parts of IOS58's that hold the checks.
    const auto image_with = [](u32 first, u32 second) {
        Bytes bytes = make_image();
        const u32 address[] = {first & ~0x1Fu, second & ~0x1Fu};
        for (u32 i = 0; i < 2; ++i) {
            const u32 entry = kTableAt + (3 + i) * 0x20;
            put32(bytes, entry + 8, address[i]);
            put32(bytes, entry + 12, address[i]);
            put32(bytes, entry + 20, kModuleBytes);
        }
        put_be16(&bytes[kElfAt + kModulesOffset + (first & 0x1F)], 0x2007);
        put_be16(&bytes[kElfAt + kModulesOffset + kModuleBytes + (second & 0x1F)], 0x2007);
        return bytes;
    };
    const auto put = [](const Bytes& bytes, bool any, std::string& error) {
        const IosImage image = parsed(bytes);
        IosPieceOptions options = with_number(kStartNumber);
        options.take_any_signature = any;
        Bytes out(ios_piece_image_bytes(image));
        const bool done = put_ios_piece(bytes.data(), bytes.size(), image, kModules, options, out.data(), out.size(), error);
        EXPECT_EQ(done, error.empty());
        u32 at[kIosSignatureChecks];
        std::string why;
        const bool found = find_ios_signature_checks(bytes.data(), bytes.size(), image, at, why);
        if (any) EXPECT_EQ(found, done);
        if (any) EXPECT_EQ(why, error);
        return out;
    };
    constexpr u32 kFirst = 0x13A7547A, kSecond = 0x13A75626;
    const u32 file_at[] = {kElfAt + kModulesOffset + (kFirst & 0x1F),
                           kElfAt + kModulesOffset + kModuleBytes + (kSecond & 0x1F)};
    std::string error;
    const Bytes good = image_with(kFirst, kSecond);
    const Bytes checked = put(good, false, error);
    Bytes any = put(good, true, error);
    EXPECT_EQ(error, "");
    for (const u32 at : file_at) {
        EXPECT_EQ(be16(&checked[at + kMoved]), 0x2007);
        EXPECT_EQ(be16(&any[at + kMoved]), 0x2000);
        put_be16(&any[at + kMoved], 0x2007);
    }
    EXPECT_TRUE(any == checked);

    // Another instruction at either place, or nothing at all there.
    for (const u32 at : file_at) {
        Bytes other = good;
        other[at + 1] = 0x06;
        put(other, true, error);
        EXPECT_TRUE(error.find("0x00002006") != std::string::npos);
    }
    put(make_image(), true, error);
    EXPECT_TRUE(error.find("nothing is loaded at 0x13a7547a") != std::string::npos);
    // A module that ends in the middle of the second one.
    Bytes shorter = good;
    put32(shorter, kTableAt + 4 * 0x20 + 16, (kSecond & 0x1F) + 1);
    put(shorter, true, error);
    EXPECT_TRUE(error.find("nothing is loaded at 0x13a75626") != std::string::npos);
    // A file of another size is not looked at.
    u32 at[kIosSignatureChecks];
    EXPECT_FALSE(find_ios_signature_checks(good.data(), good.size() - 4, parsed(good), at, error));
    EXPECT_FALSE(find_ios_signature_checks(nullptr, good.size(), parsed(good), at, error));
}

void test_refused_images() {
    EXPECT_EQ(problem(make_image()), "");
    Bytes bytes = make_image();
    put32(bytes, kElfAt + kKernelOffset + 0x17D4, 0xFFFF2484);
    EXPECT_FALSE(problem(bytes).empty());  // an unknown kernel
    bytes = make_image();
    bytes.resize(bytes.size() + 4);
    EXPECT_TRUE(problem(bytes).find("another size") != std::string::npos);
    const struct {
        u32 at, value;
        const char* reason;
    } damage[] = {
        {kTableAt, 1, "table of pieces"},
        {kTableAt + 4, 0x38, "table of pieces"},
        {kTableAt + 16, kPieces * 0x20 - 0x20, "table of pieces"},
        {kTableAt + 0x20, 1, "list of processes"},
        {kTableAt + 0x24, 0x34 + kPieces * 0x20 + 4, "list of processes"},
        {kTableAt + 0x30, kNotesBytes - 4, "list of processes"},
        {kTableAt + 0x28, 0x138F0000, "list of processes"},
        {kTableAt + 0x40, 0, "not loaded as"},
        {kTableAt + 0x48, 0x138E0000, "not loaded as"},
        {kTableAt + 0x50, kListsBytes - 4, "not loaded as"},
        {kTableAt + 0x50, kListsBytes + 4, "not loaded as"},  // something else behind the lists
        {kTableAt + 0x54, kListsBytes + kGrowth - 4,
         "no room to grow: at 0x138f0000 they fill 0x0000023c of 0x00000280 bytes, and 72 more are needed"},
        {kTableAt + 4 * 0x20 + 12, 0x138F0280,
         "they end at 0x138f023c, and piece 4 is in the way at 0x138f0280 (0x00002000 bytes)"},
        {kTableAt + 4 * 0x20 + 8, 0x20010000, "piece 5 is not in the order"},
        {kTableAt + 3 * 0x20 + 8, 0x13600000, "piece 3 is not in the order"},
        {kTableAt + 5 * 0x20, 4, "unknown kind"},
        {kTableAt + 5 * 0x20 + 4, 0x100, "lies in its two lists"},
        {kNotesAt, 4, "unknown start"},
        {kNotesAt + 4, kNotesBytes, "unknown start"},
        {kNotesAt + 12, 0x0C, "unknown entry"},
        {kNotesAt + 12 + 0x28 + 32, 0x80, "unknown entry"},
    };
    for (const auto& d : damage) {
        bytes = make_image();
        put32(bytes, d.at, d.value);
        const std::string why = problem(bytes);
        if (why.find(d.reason) == std::string::npos)
            std::cerr << "at 0x" << std::hex << d.at << std::dec << ": " << why << std::endl;
        EXPECT_TRUE(why.find(d.reason) != std::string::npos);
    }
}

// The smallest room, and what is said without judging the lists.
void test_room() {
    Bytes bytes = make_image();
    put32(bytes, kTableAt + 0x54, kListsBytes + kGrowth);
    EXPECT_EQ(problem(bytes), "");
    bytes = make_image();
    put32(bytes, kTableAt + 4 * 0x20 + 12, 0x138F0284);
    EXPECT_EQ(problem(bytes), "");
    put32(bytes, kTableAt + 0x54, kListsBytes);
    EXPECT_FALSE(problem(bytes).empty());
    // The piece's own memory is judged apart from that.
    const IosImage image = parsed(bytes);
    EXPECT_EQ(ios_piece_memory_problem(bytes.data(), bytes.size(), image, kModules), "");
    EXPECT_FALSE(ios_piece_memory_problem(bytes.data(), bytes.size(), image, {module_at(0x13700000)}).empty());
    EXPECT_FALSE(ios_piece_memory_problem(bytes.data(), bytes.size() - 4, image, kModules).empty());
    EXPECT_FALSE(ios_piece_memory_problem(nullptr, 0, image, kModules).empty());
    EXPECT_EQ(ios_process_count(image), 2u);
    EXPECT_EQ(ios_process_count(parsed(changed())), 3u);
    EXPECT_EQ(ios_process_count(IosImage{}), 0u);
}

void test_refused_memory() {
    // A piece of the IOS there, by its real address or the one programs see,
    // and by the page IOS rounds it up to.
    for (const u32 word : {8u, 12u}) {
        for (const u32 address : {0x13700000u, 0x136FE000u + 0x1000, 0x136FF000u}) {
            Bytes bytes = make_image();
            put32(bytes, kTableAt + 5 * 0x20 + word, address);
            EXPECT_FALSE(problem(bytes).empty());
        }
    }
    Bytes bytes = make_image();
    put32(bytes, kTableAt + 5 * 0x20 + 8, 0x13780000);  // in the same page table, with its own domain
    EXPECT_TRUE(problem(bytes).find("closes it to others") != std::string::npos);

    // Another file of the IOS.
    EXPECT_FALSE(problem(make_image(), {}).empty());
    EXPECT_TRUE(problem(make_image(), {module_at(0x13B00000), module_at(0x13700000)}).find("module") != std::string::npos);
    EXPECT_FALSE(problem(make_image(), {module_at(0x136FF000, 0x1001)}).empty());
    EXPECT_FALSE(problem(make_image(), {module_at(kPieceEnd - 4, 4)}).empty());
    EXPECT_FALSE(problem(make_image(), {module_at(0x13780000, 0x1000, 0x00300006)}).empty());
    EXPECT_EQ(problem(make_image(), {module_at(0x136FF000)}), "");
    // More in the file than in memory: the larger size counts.
    IosSegment damaged = module_at(0x136FF000);
    damaged.file_size = 0x1100;
    EXPECT_TRUE(problem(make_image(), {damaged}).find("module") != std::string::npos);
    EXPECT_EQ(problem(make_image(), {module_at(kPieceEnd)}), "");
    IosSegment moved = module_at(0x13700000);
    moved.physical_address = 0x13B00000;
    EXPECT_FALSE(problem(make_image(), {moved}).empty());
    moved = module_at(0x13B00000);
    moved.physical_address = 0x13700000;
    EXPECT_FALSE(problem(make_image(), {moved}).empty());

    // The kernel's own list.
    const u32 regions = kElfAt + kRegionsOffset;
    bytes = make_image();
    put32(bytes, regions, 0xFFF00001);
    EXPECT_TRUE(problem(bytes).find("found 0 times") != std::string::npos);
    bytes = make_image();
    for (u32 i = 0; i < 24; i += 4) put32(bytes, regions + 0x200 + i, get32(bytes, regions + i));
    EXPECT_TRUE(problem(bytes).find("found 2 times") != std::string::npos);
    bytes = make_image();
    put32(bytes, regions + 24 + 8, 0);  // ends too early
    EXPECT_TRUE(problem(bytes).find("not as RiftWii knows it (1 parts)") != std::string::npos);
    bytes = make_image();
    put32(bytes, regions + 24, 0x13700000);
    put32(bytes, regions + 24 + 4, 0x13700000);
    EXPECT_TRUE(problem(bytes).find("the kernel uses it") != std::string::npos);
    bytes = make_image();
    put32(bytes, regions + 24, 0x13760000);
    put32(bytes, regions + 24 + 4, 0x13760000);
    put32(bytes, regions + 24 + 8, 0x10000);
    put32(bytes, regions + 24 + 12, 3);
    EXPECT_TRUE(problem(bytes).find("closes it to others") != std::string::npos);
}

// A made-up disc drive's program. Its two routines start as a real one may, and
// answer with their second argument and 7 or 5 more.
constexpr u32 kDiscEntry = 0x20200000;
constexpr u32 kHeader = 0x13900040;  // of the module the kernel has just loaded
// push {r4-r7, lr}; mov r4, r0; mov r5, r1; mov r6, #1; mov r7, #2; add r6, r4, #1
constexpr u32 kRoutineStart[3] = {0xB5F01C04, 0x1C0D2601, 0x27021C66};
constexpr u32 kIoctlRest = 0x1DE8BDF0;    // add r0, r5, #7; pop {r4-r7, pc}
constexpr u32 kCommandRest = 0x1D68BDF0;  // add r0, r5, #5; the same
constexpr u32 kHashAnswer = 0x5A;
constexpr u32 kDiscMemoryEnd = 0x2022E000;

IosDiscModule made_up_disc() {
    IosDiscModule disc;
    disc.entry = kDiscEntry;
    disc.mark = ios_disc::kMark;
    disc.ioctl.address = ios_disc::kIoctlAt;
    disc.command.address = ios_disc::kCommandAt;
    for (u32 i = 0; i < 3; ++i) disc.ioctl.words[i] = disc.command.words[i] = kRoutineStart[i];
    disc.memory_from = kDiscEntry;
    disc.memory_to = kDiscMemoryEnd;
    disc.image_problem.clear();
    return disc;
}

// The card slot's device in IOS, with a card in it. It sees memory as the
// hardware does, without the ARM's cache, and knows writing only where a test
// says so.
struct Slot {
    arm926::Arm& arm;
    bool card = true, ready = true, high_capacity = true;
    u32 refused_reads = 0;  // so many are answered with an error first
    u32 fails_command = 0xFFFF;
    int polls_left = 2;  // until the card says that it is up
    bool never_up = false;
    int opens = 0, closes = 0, reads = 0;
    int refused_closes = 0;  // so many first
    int fails_open = 0;      // this one, counted from 1, and only that
    int tried_opens = 0;
    bool selected = false;
    u32 shared_to = 0, shared_bytes = 0;
    bool takes_writes = false;
    std::map<u32, u32> written{};  // (sector * 128 + word) of a card's first 16 GB -> what is there now
    std::vector<std::pair<u32, u32>> writes{};  // all that came: the first sector, how many
    int refused_writes = 0;                   // so many are answered with an error first
    u32 status_errors = 0;                    // in the next status only, as a card forgets them once told
    int busy = 0;                             // so many times it is still at the last write
    int stays_busy = 0;                       // after each write
    int waits_for_more = 0;                   // so many writes, answered or not, leave it waiting for blocks
    bool receiving = false;                   // so it takes nothing but a status and a stop
    int stops = 0;
    u32 stop_answer = 0xC00;                  // to the next stop alone
    u32 write_answer = 0x900;                 // what the next write alone is answered with
    int statuses = 0;
    u32 wii_sector = 0x80000000;  // has the word of a Wii disc's start

    static u32 word_on_card(u32 sector, u32 word) { return (sector * 128 + word) * 2654435761u ^ sector; }
    // IOS's driver runs on the same ARM, so its answer can be in the data cache alone,
    // and is lost when that is dropped. False: written to memory behind the cache.
    static inline bool usual_answers_in_cache = true;
    bool answers_in_cache = usual_answers_in_cache;
    u32 answer(u32 at, std::initializer_list<u32> words) {
        for (const u32 word : words) {
            if (answers_in_cache) arm.leave_in_cache(at, word);
            else arm.memory[at] = word;
            at += 4;
        }
        return 0;
    }
    u32 ioctl(u32 command, u32 in, u32 in_bytes, u32 out, u32 out_bytes) {
        EXPECT_TRUE(opens == closes + 1);
        switch (command) {
        case 1:  // a register: nothing to play
            EXPECT_TRUE(in_bytes == 24 && out == 0);
            return 0;
        case 2:
            EXPECT_TRUE(in_bytes == 24 && out_bytes == 4);
            return answer(out, {arm.memory[in] == 0x2C ? 2u : 0u});
        case 4: return answer(out, {ready ? 0x12340000u : 0u});
        case 6: EXPECT_EQ(arm.memory[in], 1u); return 0;
        case 7: return send(in, in_bytes, out, 0, 0);
        case 0x0B:
            return answer(out, {(card ? 1u : 0u) | (card && ready ? 0x10000u : 0u) |
                                (ready && high_capacity ? 0x100000u : 0u)});
        default: EXPECT_EQ(command, 0u); return static_cast<u32>(-4);
        }
    }
    u32 ioctlv(u32 command, u32 ins, u32 outs, u32 vectors) {
        EXPECT_TRUE(command == 7 && ins == 2 && outs == 1 && arm.memory[vectors + 20] == 16);
        return send(arm.memory[vectors], arm.memory[vectors + 4], arm.memory[vectors + 16], arm.memory[vectors + 8],
                    arm.memory[vectors + 12]);
    }
    u32 send(u32 at, u32 bytes, u32 reply, u32 data, u32 data_bytes) {
        EXPECT_EQ(bytes, 36u);
        const u32 command = arm.memory[at], argument = arm.memory[at + 12], blocks = arm.memory[at + 16];
        if (command == fails_command) return static_cast<u32>(-5);
        EXPECT_TRUE(!receiving || command == 0x0D || command == 0x0C);
        switch (command) {
        case 0:
        case 0x10:
        case 0x37:
        case 6: return answer(reply, {0});
        case 8: return answer(reply, {0x1AA});
        case 0x29:
            return answer(reply, {never_up || polls_left-- > 0 ? 0u
                                                               : 0x80000000u | (high_capacity ? 0x40000000u : 0u)});
        case 2: return answer(reply, {1, 2, 3, 4});
        case 3: return answer(reply, {0x12340500});
        case 7:
            EXPECT_TRUE(argument == 0x12340000 || argument == 0);
            selected = argument != 0;
            return answer(reply, {0});
        case 0x12: {
            ++reads;
            EXPECT_TRUE(selected && arm.memory[at + 20] == 512 && arm.memory[at + 28] == 1);
            EXPECT_TRUE(arm.memory[at + 24] == data && data_bytes == blocks * 512 && blocks != 0);
            // The piece's own room, or all of the room a request for the shared card names.
            EXPECT_TRUE((data & 31) == 0);
            EXPECT_TRUE((data == shared_to && data_bytes == shared_bytes) ||
                        (blocks <= 64 && data >= ios_piece::kAddress + kPieceFileBytes &&
                         data + data_bytes <= kPieceEnd - IOSRT_STACK_BYTES));
            if (refused_reads != 0) {
                --refused_reads;
                return static_cast<u32>(-5);
            }
            const u32 sector = high_capacity ? argument : argument / 512;
            for (u32 i = 0; i < blocks * 128; ++i) {
                const auto now = written.empty() ? written.end() : written.find(sector * 128 + i);
                arm.memory[data + i * 4] = now != written.end() ? now->second : word_on_card(sector + i / 128, i % 128);
            }
            if (sector == wii_sector) arm.memory[data + 24] = 0x5D1C9EA3;
            return answer(reply, {0x900});
        }
        case 0x0D: {
            ++statuses;
            EXPECT_TRUE(takes_writes && selected && argument == 0x12340000 && blocks == 0);
            const u32 errors = status_errors;
            status_errors = 0;
            if (receiving) return answer(reply, {errors | 0xD00u});
            return answer(reply, {errors | (busy > 0 ? (--busy, 0xE00u) : 0x900u)});  // programming, or done
        }
        case 0x0C:
            EXPECT_TRUE(takes_writes && receiving && blocks == 0);  // an error to a card that does not
            ++stops;
            receiving = false;
            return answer(reply, {std::exchange(stop_answer, 0xC00)});
        case 0x19: {
            if (!takes_writes) break;
            const u32 sector = high_capacity ? argument : argument / 512;
            EXPECT_EQ(busy, 0);  // never while it is at the last one
            EXPECT_TRUE(selected && arm.memory[at + 20] == 512 && arm.memory[at + 28] == 1);
            EXPECT_TRUE(arm.memory[at + 24] == data && data_bytes == blocks * 512 && blocks != 0);
            EXPECT_TRUE(data == shared_to && data_bytes == shared_bytes);
            writes.emplace_back(sector, blocks);
            busy = stays_busy;
            if (waits_for_more != 0) {
                --waits_for_more;
                receiving = true;
            }
            if (refused_writes != 0) {
                --refused_writes;
                return static_cast<u32>(-5);
            }
            const u32 said = write_answer;
            write_answer = 0x900;
            if (said != 0x900) return answer(reply, {said});  // and nothing is written
            for (u32 i = 0; i < blocks * 128; ++i) written[sector * 128 + i] = arm.memory[data + i * 4];
            return answer(reply, {0x900});
        }
        // No other command, and above all none that writes.
        default: break;
        }
        EXPECT_EQ(command, 0xFFFFu);
        return static_cast<u32>(-4);
    }
};

// The piece as the kernel starts it, with IOS's calls played by the test. Both
// of the ARM's caches are on.
struct Piece {
    arm926::Arm arm;
    Slot slot{arm};
    int queues = 0, timers = 0;
    bool timer_runs = false;
    std::vector<u32> requests;  // addresses, in order
    std::vector<std::pair<u32, u32>> replies;
    std::string devices;
    bool no_shared_device = false;
    u32 calls = 0;
    u32 refused_call = 0;  // answered with an error

    explicit Piece(const Bytes& image_bytes, u32 at = ios_piece::kAddress) {
        const IosImage image = parsed(image_bytes);
        const IosSegment& piece = image.segments[2];
        for (u32 i = 0; i < piece.memory_size; i += 4)
            arm.memory[at + i] = i < piece.file_size ? get32(image_bytes, kElfAt + piece.file_offset + i) : 0;
        // A line that is in the data cache keeps what is written to it. All of
        // them are, so that no missing step goes unseen.
        for (u32 i = 0; i < piece.memory_size; i += 32) arm.seen(at + i);
        arm.calls_allowed = true;
        arm.ios_call = [this](u32 number) { return ios_call(number); };
    }
    // As IOS's scheduler has the process, until it sleeps or ends. A sleeping one
    // goes on where it waits for a message.
    bool asleep = false;
    std::array<u32, 16> sleeping{};
    u32 run() {
        arm.cpsr = arm926::kUserMode;
        if (asleep) {
            asleep = false;
            arm.r = sleeping;
            return arm.run(arm.r[15], 0xFFFF0100);
        }
        arm.r[13] = kPieceEnd;
        arm.r[14] = 0xFFFF0100;  // where a process ends
        return arm.run(ios_piece::kAddress, 0xFFFF0100);
    }
    std::string text_at(u32 address) {
        std::string text;
        for (u32 i = address; text.size() < 32; ++i) {
            const char c = static_cast<char>(arm.seen(i & ~3u) >> (24 - (i & 3) * 8));
            if (c == 0) break;
            text += c;
        }
        return text;
    }
    // The disc drive's thread has gone into its own program's routine, and has
    // called IOS from there: it may only ask RiftWii's device, and waits until
    // that process has answered.
    bool in_disc = false, no_device = false, shared_between = false;
    int device_opens = 0;
    bool disc_call(u32 number) {
        const std::array<u32, 16> before = arm.r;
        const u32 cpsr = arm.cpsr;
        u32 answer = 0;
        switch (number) {
        case 0x1C:
            EXPECT_EQ(text_at(before[0]), "/dev/riftwii");
            ++device_opens;
            answer = no_device ? static_cast<u32>(-6) : 44;
            break;
        case 0x21:
            EXPECT_EQ(before[0], 44u);
            EXPECT_EQ(before[1], static_cast<u32>(IOSRT_DISC_READ));
            EXPECT_TRUE(before[3] == 8 && arm.seen(before[13]) == 0 && arm.seen(before[13] + 4) == 0);
            ask(6, before[1]);
            arm.memory[requests.back() + 16] = before[2];
            arm.memory[requests.back() + 20] = before[3];
            in_disc = false;
            run();
            EXPECT_EQ(replies.size(), requests.size());
            answer = replies.back().second;
            // Another program's request, before this thread copies what it asked for.
            if (shared_between) EXPECT_EQ(shared_read(3000, 64, 0x00F00000, 64 * 512), 0u);
            in_disc = true;
            break;
        case 0x40: arm.write_back(before[0], before[1]); break;
        default: EXPECT_EQ(number, 0u); return false;
        }
        arm.r = before;
        arm.cpsr = cpsr;
        arm.r[0] = answer;
        arm.r[1] = arm.r[2] = arm.r[3] = arm.r[12] = 0xDEADBEEF;
        return true;
    }
    bool ios_call(u32 number) {
        if (in_disc) return disc_call(number);
        ++calls;
        const std::array<u32, 16> before = arm.r;
        const u32 r0 = arm.r[0], r1 = arm.r[1], r2 = arm.r[2], r3 = arm.r[3];
        // A call may lose these.
        arm.r[1] = arm.r[2] = arm.r[3] = arm.r[12] = 0xDEADBEEF;
        arm.r[0] = 0;
        if (number == refused_call) {
            arm.r[0] = static_cast<u32>(-4);
            return true;
        }
        switch (number) {
        case 0x0A:
            EXPECT_TRUE(r0 >= ios_piece::kAddress + kPieceFileBytes && r0 + r1 * 4 <= kPieceEnd - IOSRT_STACK_BYTES);
            arm.r[0] = 9 + queues++;
            return true;
        case 0x1B:
            devices += text_at(r0) + "\n";
            EXPECT_EQ(r1, 9u);
            if (no_shared_device && devices != "/dev/riftwii\n") arm.r[0] = static_cast<u32>(-4);
            return true;
        case 0x0E:
            EXPECT_EQ(r2, 0u);
            if (r0 == 10) {
                EXPECT_TRUE(timer_runs);
                timer_runs = false;
                arm.put(r1, 1);
                return true;
            }
            EXPECT_EQ(r0, 9u);
            if (replies.size() == requests.size()) {
                asleep = true;
                sleeping = before;
                sleeping[15] -= 4;  // the call again
                return false;
            }
            arm.put(r1, requests[replies.size()]);
            return true;
        case 0x2A:
            replies.emplace_back(r0, r1);
            return true;
        case 0x40:
            arm.write_back(r0, r1);
            return true;
        case 0x3F:
            EXPECT_TRUE((r0 & 31) == 0 && (r1 & 31) == 0);  // it would drop its neighbours too
            arm.drop(r0, r1);
            return true;
        case 0x11:
            EXPECT_TRUE(r0 != 0 && r1 == 0 && r2 == 10 && r3 == 1 && !timer_runs);
            ++timers;
            timer_runs = true;
            arm.r[0] = 5;
            return true;
        case 0x14: EXPECT_EQ(r0, 5u); return true;
        // Only ever the card's device. The disc drive's program will wait for
        // this one, so asking that would stop both for good.
        case 0x1C:
            EXPECT_EQ(text_at(r0), "/dev/sdio/slot0");
            if (++slot.tried_opens == slot.fails_open) {
                arm.r[0] = static_cast<u32>(-6);
                return true;
            }
            EXPECT_EQ(slot.opens, slot.closes);  // never a second one beside it
            ++slot.opens;
            arm.r[0] = 33;
            return true;
        case 0x1D:
            EXPECT_EQ(r0, 33u);
            if (slot.refused_closes != 0) {
                --slot.refused_closes;
                arm.r[0] = static_cast<u32>(-4);
                return true;
            }
            ++slot.closes;
            return true;
        case 0x21:
            EXPECT_EQ(r0, 33u);
            arm.r[0] = slot.ioctl(r1, r2, r3, arm.seen(arm.r[13]), arm.seen(arm.r[13] + 4));
            return true;
        case 0x22:
            EXPECT_EQ(r0, 33u);
            arm.r[0] = slot.ioctlv(r1, r2, r3, arm.seen(arm.r[13]));
            return true;
        default:
            EXPECT_EQ(number, 0u);
            return false;
        }
    }
    void ask(u32 command, u32 argument, u32 out = 0, u32 out_bytes = 0) {
        const u32 at = 0x13400000 + static_cast<u32>(requests.size()) * 0x40;
        arm.memory[at] = command;
        arm.memory[at + 12] = argument;
        arm.memory[at + 24] = out;
        arm.memory[at + 28] = out_bytes;
        requests.push_back(at);
    }

    // An ioctl, answered. `in` is its two words.
    u32 now(u32 argument, u32 in0 = 0, u32 in1 = 0, u32 in_bytes = 8, u32 out = 0x13600000, u32 out_bytes = 32) {
        ask(6, argument, out, out_bytes);
        const u32 words = 0x13500000 + static_cast<u32>(requests.size()) * 0x40;
        arm.memory[words] = in0;
        arm.memory[words + 4] = in1;
        arm.memory[requests.back() + 16] = words;
        arm.memory[requests.back() + 20] = in_bytes;
        run();
        EXPECT_FALSE(arm.failed);
        EXPECT_EQ(replies.size(), requests.size());
        return replies.back().second;
    }

    // A request for the shared card's device, answered: each vector is where, how long.
    using Vectors = std::vector<std::pair<u32, u32>>;
    static constexpr u32 kVectorsAt = 0x13580000, kWordsAt = 0x13580040;
    u32 shared(u32 command, u32 ins, u32 outs, u32 vectors_at, u32 handle = 1, u32 kind = 7) {
        ask(kind, command, vectors_at);
        arm.memory[requests.back() + 8] = handle;
        arm.memory[requests.back() + 16] = ins;
        arm.memory[requests.back() + 20] = outs;
        run();
        EXPECT_FALSE(arm.failed);
        EXPECT_EQ(replies.size(), requests.size());
        return replies.back().second;
    }
    u32 shared_vectors(const Vectors& vectors, u32 ins = 2, u32 outs = 1, u32 command = IOSRT_SHARED_READ) {
        for (u32 i = 0; i < vectors.size(); ++i) {
            arm.memory[kVectorsAt + i * 8] = vectors[i].first;
            arm.memory[kVectorsAt + i * 8 + 4] = vectors[i].second;
        }
        return shared(command, ins, outs, kVectorsAt);
    }
    u32 shared_read(u32 sector, u32 count, u32 to, u32 bytes) {
        arm.memory[kWordsAt] = sector;
        arm.memory[kWordsAt + 4] = count;
        slot.shared_to = to;
        slot.shared_bytes = count * 512;
        return shared_vectors({{kWordsAt, 4}, {kWordsAt + 4, 4}, {to, bytes}});
    }
    u32 shared_write(u32 sector, u32 count, u32 from) {
        arm.memory[kWordsAt] = sector;
        arm.memory[kWordsAt + 4] = count;
        slot.shared_to = from;
        slot.shared_bytes = count * 512;
        return shared_vectors({{kWordsAt, 4}, {kWordsAt + 4, 4}, {from, count * 512}}, 3, 0, IOSRT_SHARED_WRITE);
    }

    // The disc drive's program in memory, and the kernel's call after loading
    // the module whose header is at `header`.
    void load_disc_program() {
        arm.memory[ios_disc::kReadHashAt] = 0xB500205A;  // push {lr}; mov r0, #0x5A
        arm.memory[ios_disc::kReadHashAt + 4] = 0xBD000000;  // pop {pc}
        for (const u32 at : {ios_disc::kIoctlAt, ios_disc::kCommandAt}) {
            for (u32 i = 0; i < 3; ++i) arm.memory[at + i * 4] = kRoutineStart[i];
            arm.memory[at + 12] = at == ios_disc::kIoctlAt ? kIoctlRest : kCommandRest;
        }
        arm.memory[ios_disc::kMarkAt] = ios_disc::kMark;
        arm.memory[kHeader] = 0x7F454C46;
        arm.memory[kHeader + 24] = kDiscEntry;
    }
    void module_loaded(u32 header = kHeader) {
        arm.protected_word = ios_disc::kIoctlAt;
        arm.cpsr = arm926::kSupervisorMode;
        for (u32 i = 0; i < 13; ++i) arm.r[i] = 0xA0000000 + i;
        arm.r[7] = header;
        arm.r[13] = 0x138E0000;
        arm.r[14] = 0xFFFF17A1;  // back into the kernel, Thumb there
        EXPECT_EQ(arm.run(kModuleHook, 0xFFFF2488), 0xFFFF2488u);
        EXPECT_FALSE(arm.failed);
        for (u32 i = 0; i < 12; ++i) EXPECT_EQ(arm.r[i], i == 7 ? header : 0xA0000000 + i);
        EXPECT_EQ(arm.r[13], 0x138E0000u);
        EXPECT_EQ(arm.r[14], 0xFFFF17A1u);
        EXPECT_EQ(arm.domains, arm926::kSomeDomains);
        EXPECT_EQ(arm.cpsr & 0xFF, arm926::kSupervisorMode);
    }
    // The disc drive's program calls one of its routines. The answer.
    u32 call_routine(u32 address, u32 r0, u32 r1, u32 r2) {
        arm.cpsr = arm926::kUserMode | arm926::kThumb;
        for (u32 i = 0; i < 13; ++i) arm.r[i] = 0xB0000000 + i;
        arm.r[0] = r0;
        arm.r[1] = r1;
        arm.r[2] = r2;
        arm.r[13] = 0x2022E000;
        arm.r[14] = 0x20200101;
        in_disc = true;
        EXPECT_EQ(arm.run(address, 0x20200100), 0x20200100u);
        in_disc = false;
        EXPECT_FALSE(arm.failed);
        for (u32 i = 4; i < 12; ++i) EXPECT_EQ(arm.r[i], 0xB0000000 + i);
        EXPECT_EQ(arm.r[13], 0x2022E000u);
        EXPECT_TRUE((arm.cpsr & arm926::kThumb) != 0);
        return arm.r[0];
    }
    void check_routines() {
        arm.memory[0x13500000] = 0x79;        // an ioctl's number
        arm.memory[0x13500040] = 0x70000000;  // a drive command's
        EXPECT_EQ(call_routine(ios_disc::kIoctlAt, 0x13500000, 30, 0), 37u);
        EXPECT_EQ(call_routine(ios_disc::kCommandAt, 0x13500040, 60, 32), 65u);
    }
    iosrt_state state() {
        iosrt_state out{};
        ask(6, IOSRT_ASK_STATE, 0x13600000, sizeof(out));
        run();
        EXPECT_FALSE(arm.failed);
        EXPECT_EQ(replies.back().second, 0u);
        u32 words[sizeof(out) / 4];
        for (u32 i = 0; i < std::size(words); ++i) words[i] = arm.memory[0x13600000 + i * 4];
        std::memcpy(&out, words, sizeof(out));
        return out;
    }
};

void test_piece_answers() {
    Piece p(changed());
    p.ask(1, 0x13400800);  // open: the argument is where the name is
    p.ask(6, IOSRT_ASK_MAGIC);
    p.ask(6, IOSRT_ASK_VERSION);
    p.ask(6, IOSRT_ASK_START_NUMBER);
    p.ask(6, 0);
    p.ask(6, 99);
    p.ask(7, IOSRT_ASK_MAGIC);  // an ioctlv
    p.ask(3, 1);                // a read
    // A state asked for with no, too little or a crooked room.
    p.ask(6, IOSRT_ASK_STATE, 0, sizeof(iosrt_state));
    p.ask(6, IOSRT_ASK_STATE, 0x13600000, sizeof(iosrt_state) - 4);
    p.ask(6, IOSRT_ASK_STATE, 0x13600004, sizeof(iosrt_state));
    p.ask(2, 0);  // close
    const u32 unknown = static_cast<u32>(IOSRT_UNKNOWN_REQUEST), bad = static_cast<u32>(IOSRT_BAD_REQUEST);
    const u32 expected[] = {0,       0x52494654, IOSRT_VERSION,       kStartNumber, unknown, unknown,
                            unknown, unknown,    bad,     bad,          bad,     0};
    p.run();
    EXPECT_FALSE(p.arm.failed);
    EXPECT_EQ(p.devices, "/dev/riftwii\n/dev/sdio/sdhc\n");
    EXPECT_EQ(p.replies.size(), std::size(expected));
    for (std::size_t i = 0; i < p.replies.size() && i < std::size(expected); ++i) {
        EXPECT_EQ(p.replies[i].first, p.requests[i]);
        EXPECT_EQ(p.replies[i].second, expected[i]);
    }
}

// A call IOS refuses ends the process instead of keeping the processor busy.
void test_piece_stops() {
    const std::pair<u32, u32> cases[] = {{0x0A, 1}, {0x1B, 2}, {0x0E, 4}};
    for (const auto& [call, calls] : cases) {
        Piece p(changed());
        p.refused_call = call;
        EXPECT_EQ(p.run(), 0xFFFF0100u);
        EXPECT_FALSE(p.arm.failed);
        EXPECT_EQ(p.arm.r[13], kPieceEnd);
        EXPECT_EQ(p.calls, calls);
        EXPECT_TRUE(p.replies.empty());
    }
}

IosPieceOptions disc_options(const IosDiscModule& disc, bool put_detours) {
    IosPieceOptions options = with_number(kStartNumber);
    options.disc = &disc;
    options.put_detours = put_detours;
    return options;
}

// Where the kernel's word is in the image with the piece.
u32 module_call_word(const Bytes& bytes) {
    return get32(bytes, kElfAt + kKernelOffset + 0x60 + 0x17D4);
}

void test_kernel_word() {
    const IosDiscModule disc = made_up_disc();
    EXPECT_EQ(module_call_word(changed()), 0xFFFF2488u);
    const Bytes plain = changed();
    const Bytes hooked = changed(disc_options(disc, true));
    EXPECT_EQ(module_call_word(hooked), kModuleHook);
    // Nothing else of the IOS differs.
    Bytes same_word = hooked;
    put32(same_word, kElfAt + kKernelOffset + 0x60 + 0x17D4, 0xFFFF2488);
    EXPECT_TRUE(same(plain, 0, same_word, 0, static_cast<u32>(plain.size()) - kPieceFileBytes));

    // A disc program RiftWii does not know is never used.
    IosDiscModule other = disc;
    other.mark ^= 4;
    const Bytes bytes = make_image();
    const IosImage image = parsed(bytes);
    Bytes out(ios_piece_image_bytes(image));
    std::string error;
    EXPECT_FALSE(put_ios_piece(bytes.data(), bytes.size(), image, kModules, disc_options(other, true), out.data(),
                               out.size(), error));
    EXPECT_TRUE(error.find("another build") != std::string::npos);
}

void test_detours() {
    const IosDiscModule disc = made_up_disc();
    Piece p(changed(disc_options(disc, true)));
    p.load_disc_program();
    // Another module first; and the routines run as they are, so the ARM's
    // instruction cache has their old instructions.
    arm926::Arm& arm = p.arm;
    arm.memory[kHeader + 24] = 0x20100000;
    p.module_loaded();
    arm.drop(kHeader, 32);
    arm.memory[kHeader + 24] = kDiscEntry;
    p.check_routines();
    p.module_loaded();
    EXPECT_EQ(arm.memory[ios_disc::kIoctlAt], 0x4B004718u);
    EXPECT_EQ(arm.memory[ios_disc::kIoctlAt + 4], kPieceWords[IOSRT_HEADER_AT / 4 + 2]);
    EXPECT_EQ(arm.memory[ios_disc::kIoctlAt + 8], kRoutineStart[2]);
    EXPECT_EQ(arm.memory[ios_disc::kCommandAt + 4], kPieceWords[IOSRT_HEADER_AT / 4 + 3]);
    p.check_routines();
    p.check_routines();

    const iosrt_state state = p.state();
    EXPECT_EQ(state.module_calls, 2u);
    EXPECT_EQ(state.odd_calls, 0u);
    EXPECT_EQ(state.last_header, kHeader);
    EXPECT_EQ(state.entries[0], 0x20100000u);
    EXPECT_EQ(state.entries[1], kDiscEntry);
    EXPECT_EQ(state.detour, static_cast<u32>(IOSRT_INSTALLED));
    for (u32 i = 0; i < 256; ++i) {
        EXPECT_EQ(state.ioctls[i], i == 0x79 ? 2u : 0u);
        EXPECT_EQ(state.commands[i], i == 0x70 ? 2u : 0u);
    }
}

constexpr u32 kCardError = static_cast<u32>(IOSRT_CARD_ERROR), kBadRequest = static_cast<u32>(IOSRT_BAD_REQUEST);

void check_sum(Piece& p, u32 sector, u32 count) {
    iosrt_sum sum{0, 0};
    for (u32 i = 0; i < count * 128; ++i) iosrt_sum_word(&sum, Slot::word_on_card(sector + i / 128, i % 128));
    EXPECT_EQ(p.now(IOSRT_CARD_SUM, sector, count), 0u);
    EXPECT_EQ(p.arm.memory[0x13600000], sum.words);
    EXPECT_EQ(p.arm.memory[0x13600004], sum.order);
}

void test_card() {
    const struct {
        bool ready, high_capacity, answers_in_cache;
    } cards[] = {{true, true, true},  {true, false, true},  {false, true, true},  {false, false, true},
                 {true, true, false}, {true, false, false}, {false, true, false}, {false, false, false}};
    for (const auto& card : cards) {
        Piece p(changed());
        p.slot.answers_in_cache = card.answers_in_cache;
        p.slot.ready = card.ready;
        p.slot.high_capacity = card.high_capacity;
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        EXPECT_TRUE(p.slot.selected);
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);  // twice is once
        EXPECT_EQ(p.slot.opens, card.ready ? 1 : 2);
        EXPECT_EQ(p.timers, card.ready ? 0 : 2);  // while the card came up
        check_sum(p, 5, 1);
        check_sum(p, 0, 64);
        check_sum(p, 1000, 65);
        check_sum(p, 0x7FFF00, 200);
        // A read that fails is tried again, three times in all.
        p.slot.refused_reads = 2;
        check_sum(p, 77, 3);
        p.slot.refused_reads = 3;
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 77, 3), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_EQ(state.high_capacity, card.high_capacity ? 1u : 0u);
        EXPECT_EQ(state.error, static_cast<u32>(IOSRT_CARD_READ));
        EXPECT_EQ(state.answer, -5);
        EXPECT_EQ(state.detail, 77u);
        EXPECT_EQ(state.sectors, 1u + 64 + 65 + 200 + 3);
        EXPECT_EQ(state.read_errors, 5u);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        EXPECT_FALSE(p.slot.selected);
        EXPECT_EQ(p.slot.opens, p.slot.closes);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1), kCardError);
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_sum(p, 5, 1);
    }
}

// What must never reach the card.
void test_card_ranges() {
    for (const bool high_capacity : {true, false}) {
        Piece p(changed());
        p.slot.high_capacity = high_capacity;
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 0), kCardError);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 0xFFFFFFFF, 2), kCardError);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 2, 0xFFFFFFFF), kCardError);
        if (!high_capacity) {
            EXPECT_EQ(p.now(IOSRT_CARD_SUM, 0x7FFFFF, 2), kCardError);
        }
        EXPECT_EQ(p.state().card.error, static_cast<u32>(IOSRT_CARD_RANGE));
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1, 4), kBadRequest);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1, 8, 0), kBadRequest);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1, 8, 0x13600010), kBadRequest);
        EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1, 8, 0x13600000, 4), kBadRequest);
        EXPECT_EQ(p.slot.reads, 0);
        // Another range than the one before in the same place: not that one, from the
        // ARM's cache. The old one has a length that would keep the piece busy.
        const u32 next = 0x13500000 + (static_cast<u32>(p.requests.size()) + 1) * 0x40;
        p.arm.memory[next] = 9;
        p.arm.memory[next + 4] = 0x00400000;
        EXPECT_TRUE(p.arm.seen(next) == 9 && p.arm.seen(next + 4) == 0x00400000);
        check_sum(p, 77, 3);
        p.ask(6, IOSRT_CARD_SUM, 0x13600000, 32);  // not in a line of its own
        p.arm.memory[p.requests.back() + 16] = next + 16;
        p.arm.memory[p.requests.back() + 20] = 8;
        p.arm.memory[next + 16] = 5;
        p.arm.memory[next + 20] = 1;
        p.run();
        EXPECT_FALSE(p.arm.failed);
        EXPECT_EQ(p.replies.back().second, kBadRequest);
        check_sum(p, high_capacity ? 0xFFFFFFFF : 0x7FFFFF, 1);
    }
}

// A card that is missing or does not answer gives an error, the slot is let go
// of, and the piece goes on answering.
void test_card_failures() {
    const struct {
        bool card, ready, never_up;
        u32 fails_command, error;
    } cases[] = {
        {false, true, false, 0xFFFF, IOSRT_CARD_MISSING}, {true, false, true, 0xFFFF, IOSRT_CARD_IDENTIFY},
        {true, false, false, 2, IOSRT_CARD_IDENTIFY},     {true, true, false, 7, IOSRT_CARD_SELECT},
        {true, true, false, 0x10, IOSRT_CARD_SETTINGS},   {true, true, false, 6, IOSRT_CARD_SETTINGS},
    };
    for (const auto& c : cases) {
        Piece p(changed());
        p.slot.card = c.card;
        p.slot.ready = c.ready;
        p.slot.never_up = c.never_up;
        p.slot.fails_command = c.fails_command;
        EXPECT_EQ(p.now(IOSRT_CARD_START), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_EQ(state.error, c.error);
        EXPECT_EQ(state.started, 0u);
        EXPECT_EQ(p.slot.opens, p.slot.closes);
        EXPECT_TRUE(p.timers <= 100);
        EXPECT_EQ(p.now(IOSRT_ASK_MAGIC), IOSRT_MAGIC);
        // The card is there after all.
        p.slot.card = p.slot.ready = true;
        p.slot.fails_command = 0xFFFF;
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_sum(p, 9, 2);
    }
}

// A slot that does not close is still the piece's: no stop says 0 before it has.
void test_card_close_fails() {
    Piece p(changed());
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
    p.slot.refused_closes = 2;
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_TRUE(state.started == 0 && state.error == IOSRT_CARD_OPEN && state.answer == -4);
        EXPECT_EQ(p.slot.closes, 0);
    }
    EXPECT_EQ(p.now(IOSRT_CARD_SUM, 5, 1), kCardError);  // let go of in between
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(p.slot.closes, 1);
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(p.slot.closes, 1);
    // The same after a start that failed: its own reason, and the slot still open.
    p.slot.card = false;
    p.slot.refused_closes = 2;
    EXPECT_EQ(p.now(IOSRT_CARD_START), kCardError);
    EXPECT_EQ(p.state().card.error, static_cast<u32>(IOSRT_CARD_MISSING));
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), kCardError);
    p.slot.card = true;
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);  // closes it first
    EXPECT_TRUE(p.slot.opens == 3 && p.slot.closes == 2);
    check_sum(p, 9, 2);
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(p.slot.opens, p.slot.closes);
}

// The same rule where the piece brings the card up itself, which opens the slot anew.
void test_card_reopen_fails() {
    {
        Piece p(changed());
        p.slot.ready = false;
        p.slot.fails_open = 2;
        EXPECT_EQ(p.now(IOSRT_CARD_START), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_TRUE(state.error == IOSRT_CARD_OPEN && state.answer == -6 && state.detail == 1);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);  // nothing is open
        EXPECT_EQ(p.slot.opens, p.slot.closes);
        EXPECT_EQ(p.state().card.answer, -6);
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_sum(p, 9, 2);
    }
    // The close before that refused, once and more often.
    for (const int refused : {1, 2, 3}) {
        Piece p(changed());
        p.slot.ready = false;
        p.slot.refused_closes = refused;
        EXPECT_EQ(p.now(IOSRT_CARD_START), kCardError);
        const iosrt_card_state state = p.state().card;
        EXPECT_TRUE(state.error == IOSRT_CARD_OPEN && state.answer == -4 && state.detail == 2);
        EXPECT_EQ(p.slot.opens, 1);
        // The start itself tries a second time to let go.
        if (refused == 3) EXPECT_EQ(p.now(IOSRT_CARD_STOP), kCardError);
        EXPECT_EQ(p.slot.closes, refused == 1 ? 1 : 0);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        EXPECT_EQ(p.slot.closes, 1);
    }
}

void check_shared(Piece& p, u32 sector, u32 count, u32 to) {
    const u32 past = to + count * 512;
    p.arm.memory[past] = 0x600D600D;
    EXPECT_EQ(p.shared_read(sector, count, to, count * 512), 0u);
    bool right = true;
    for (u32 i = 0; i < count * 128; ++i)
        right = right && p.arm.memory[to + i * 4] == Slot::word_on_card(sector + i / 128, i % 128);
    EXPECT_TRUE(right);
    EXPECT_EQ(p.arm.memory[past], 0x600D600Du);
}

// The card for others, as d2x's clients ask for it.
void test_shared_card() {
    Piece p(changed());
    // The name an open came with decides what its later requests are for.
    p.arm.memory[0x13400800] = 0x2F646576;  // "/dev/sdio/sdhc"
    p.arm.memory[0x13400804] = 0x2F736469;
    p.arm.memory[0x13400808] = 0x6F2F7364;
    p.arm.memory[0x1340080C] = 0x68630000;
    p.ask(1, 0x13400800);
    p.run();
    EXPECT_EQ(p.replies.back().second, 1u);
    p.arm.memory[0x13400840] = 0x2F646576;  // "/dev/sdio/sdh": another device
    p.arm.memory[0x13400844] = 0x2F736469;
    p.arm.memory[0x13400848] = 0x6F2F7364;
    p.arm.memory[0x1340084C] = 0x68000000;
    p.ask(1, 0x13400840);
    p.run();
    EXPECT_EQ(p.replies.back().second, 0u);

    // It never starts the card itself.
    EXPECT_EQ(p.shared(IOSRT_SHARED_INIT, 0, 0, 0), kCardError);
    EXPECT_EQ(p.shared(IOSRT_SHARED_INSERTED, 0, 0, 0), kCardError);
    EXPECT_EQ(p.shared_read(5, 1, 0x00700000, 512), kCardError);
    EXPECT_TRUE(p.slot.opens == 0 && p.slot.reads == 0);
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(p.shared(IOSRT_SHARED_INIT, 0, 0, 0), 0u);
    EXPECT_EQ(p.shared(IOSRT_SHARED_INSERTED, 0, 0, 0), 0u);
    check_shared(p, 5, 1, 0x00700000);
    check_shared(p, 1000, 200, 0x10000000);
    check_shared(p, 0xFFFFFFFF, 1, 0x01800000 - 1024);
    p.slot.refused_reads = 2;
    check_shared(p, 77, 3, 0x13600000 - 1536);
    p.slot.refused_reads = 3;
    EXPECT_EQ(p.shared_read(77, 3, 0x00700000, 1536), kCardError);

    // A write never reaches the card, and nor does a request for the wrong device.
    EXPECT_EQ(p.shared_vectors({{Piece::kWordsAt, 4}, {Piece::kWordsAt + 4, 4}, {0x00700000, 512}}, 3, 0,
                               IOSRT_SHARED_WRITE),
              static_cast<u32>(IOSRT_READ_ONLY));
    const int reads = p.slot.reads;
    const u32 unknown = static_cast<u32>(IOSRT_UNKNOWN_REQUEST);
    EXPECT_EQ(p.shared(0, 0, 0, 0), unknown);
    EXPECT_EQ(p.shared(9, 0, 0, 0), unknown);
    EXPECT_EQ(p.shared(IOSRT_SHARED_READ, 2, 1, Piece::kVectorsAt, 0), unknown);
    EXPECT_EQ(p.shared(IOSRT_CARD_STOP, 0, 0, 0, 1, 6), unknown);
    EXPECT_EQ(p.shared(IOSRT_SHARED_READ, 2, 1, Piece::kVectorsAt, 1, 4), unknown);  // IOS's own write
    EXPECT_EQ(p.slot.reads, reads);

    // A close leaves the card as it is.
    EXPECT_EQ(p.shared(0, 0, 0, 0, 1, 2), 0u);
    EXPECT_EQ(p.slot.closes, 0);
    check_shared(p, 9, 2, 0x00700000);

    const iosrt_state state = p.state();
    EXPECT_TRUE(state.shared.registered == 1 && state.shared.opens == 1);
    EXPECT_EQ(state.shared.reads, 7u);
    EXPECT_EQ(state.shared.sectors, 1u + 200 + 1 + 3 + 2);
    EXPECT_EQ(state.shared.failed, 2u);
    EXPECT_EQ(state.shared.writes, 1u);
    EXPECT_EQ(state.shared.bad_requests, 2u);
    EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(p.shared(IOSRT_SHARED_INSERTED, 0, 0, 0), kCardError);
}

// Lists and rooms that are not what they must be reach neither the card nor memory.
void test_shared_card_bad_requests() {
    Piece p(changed());
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
    const u32 words = Piece::kWordsAt, to = 0x00700000;
    p.arm.memory[words] = 5;
    p.arm.memory[words + 4] = 1;
    p.arm.memory[words + 8] = 0;           // no sectors
    p.arm.memory[words + 12] = 0x10000;    // one more than there may be
    p.arm.memory[words + 16] = 0x800000;   // * 512 is 0 again
    p.arm.memory[words + 20] = 2;
    const std::pair<u32, u32> sector{words, 4}, count{words + 4, 4}, good{to, 512};
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 1, 1), kBadRequest);
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 2, 0), kBadRequest);
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 3, 1), kBadRequest);
    const Piece::Vectors bad[] = {
        {{words, 8}, count, good},
        {{0, 4}, count, good},
        {{words + 2, 4}, count, good},
        {{0x13700000, 4}, count, good},  // the piece's own
        {{0xFFFFFFFC, 4}, count, good},
        {sector, {words + 4, 0}, good},
        {sector, {0x138F0000, 4}, good},
        {sector, {words + 8, 4}, good},
        {sector, {words + 12, 4}, {0x10000000, 0x2000000}},
        {sector, {words + 16, 4}, good},
        {sector, count, {to, 511}},
        {sector, {words + 20, 4}, {to, 512}},
        {sector, count, {0, 512}},
        {sector, count, {to + 16, 512}},
        {sector, count, {0x01800000, 512}},
        {sector, {words + 20, 4}, {0x01800000 - 512, 1024}},
        {sector, {words + 20, 4}, {0x13600000 - 512, 1024}},
        {sector, count, {0x13600000, 512}},
        {sector, count, {0x13700000, 512}},
        {sector, count, {0x20200000, 512}},
        {sector, {words + 20, 4}, {0xFFFFFE00, 1024}},
    };
    for (const Piece::Vectors& vectors : bad) EXPECT_EQ(p.shared_vectors(vectors), kBadRequest);
    for (const u32 at : {0u, Piece::kVectorsAt + 2, 0x13700000u, 0xFFFFFFF0u, 0x13600000u - 16, 0x13600000u})
        EXPECT_EQ(p.shared(IOSRT_SHARED_READ, 2, 1, at), kBadRequest);
    EXPECT_EQ(p.slot.reads, 0);
    EXPECT_EQ(p.state().shared.bad_requests, 3u + std::size(bad) + 6);
    // Sectors the card can't have.
    EXPECT_EQ(p.shared_read(0xFFFFFFFF, 2, to, 1024), kCardError);
    EXPECT_EQ(p.slot.reads, 0);
    check_shared(p, 5, 1, to);
}

// Without the second device the piece still does its other work, and says so.
void test_no_shared_device() {
    Piece p(changed());
    p.no_shared_device = true;
    EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
    check_sum(p, 5, 1);
    EXPECT_EQ(p.state().shared.registered, 0u);
}

// Everything that leaves the disc drive's program word for word as it was.
void test_left_alone() {
    const IosDiscModule disc = made_up_disc();
    const struct {
        bool put_detours;
        u32 at, value;  // changed in memory first
        u32 header;
        u32 detour, odd;
    } cases[] = {
        {false, 0x13000000, 0, kHeader, IOSRT_ONLY_LOOKED, 0},
        {true, ios_disc::kMarkAt, 0x20207DB8, kHeader, IOSRT_OTHER_BUILD, 0},
        {true, ios_disc::kIoctlAt, 0xB5F01C05, kHeader, IOSRT_OTHER_WORDS, 0},
        {true, ios_disc::kCommandAt + 8, 0x27021C67, kHeader, IOSRT_OTHER_WORDS, 0},
        {true, kHeader + 24, 0x20200004, kHeader, IOSRT_NOT_SEEN, 0},
        {true, kHeader, 0x7F454C47, kHeader, IOSRT_NOT_SEEN, 1},
        {true, 0x13000000, 0, kHeader + 2, IOSRT_NOT_SEEN, 1},
        {true, 0x13000000, 0, 0, IOSRT_NOT_SEEN, 1},
        {true, 0x13000000, 0, 0x12FFFFFC, IOSRT_NOT_SEEN, 1},
        {true, 0x13000000, 0, 0x14000000, IOSRT_NOT_SEEN, 1},
    };
    for (const auto& c : cases) {
        Piece p(changed(disc_options(disc, c.put_detours)));
        p.load_disc_program();
        p.arm.memory[c.at] = c.value;
        const auto before = p.arm.memory;
        p.module_loaded(c.header);
        for (const u32 at : {ios_disc::kIoctlAt, ios_disc::kCommandAt})
            for (u32 i = 0; i < 16; i += 4) EXPECT_EQ(p.arm.seen(at + i), before.at(at + i));
        const iosrt_state state = p.state();
        EXPECT_EQ(state.detour, c.detour);
        EXPECT_EQ(state.odd_calls, c.odd);
        EXPECT_EQ(state.last_header, c.header);
    }
}

// A game's image: made-up pieces of the card, two of them next to each other in
// the disc but not on the card, with gaps between others.
constexpr u32 kDiscSectors = 0x8C1200;  // a disc of one layer
const std::vector<D2xFragment> kPiecesOnCard = {
    {0, 5000, 100}, {100, 9000, 3}, {103, 7000, 497}, {1000, 100000, 8}, {kDiscSectors - 2, 60, 2}};

u32 word_on_disc(u32 word) {
    for (const D2xFragment& piece : kPiecesOnCard)
        if (word / 128 >= piece.offset && word / 128 - piece.offset < piece.count)
            return Slot::word_on_card(piece.sector + word / 128 - piece.offset, word % 128);
    return 0;
}

Bytes disc_list(const D2xFragmentList& map) {
    Bytes out(ios_piece::kDiscListBytes);
    std::size_t bytes = 0;
    std::string error;
    EXPECT_TRUE(put_ios_disc_list(map, out.data(), out.size(), bytes, error));
    EXPECT_EQ(error, "");
    out.resize(bytes);
    return out;
}
const D2xFragmentList kMap = {kDiscSectors, kPiecesOnCard};

constexpr u32 kListAt = 0x13480000;
u32 set_disc(Piece& p, const Bytes& list, u32 at = kListAt, u32 bytes = 0) {
    for (u32 i = 0; i < list.size(); i += 4) p.arm.memory[at + i] = get32(list, i);
    p.ask(6, IOSRT_DISC_SET);
    p.arm.memory[p.requests.back() + 16] = at;
    p.arm.memory[p.requests.back() + 20] = bytes != 0 ? bytes : static_cast<u32>(list.size());
    p.run();
    EXPECT_FALSE(p.arm.failed);
    return p.replies.back().second;
}

struct Game : Piece {
    explicit Game(const IosDiscModule& disc = made_up_disc()) : Piece(changed(disc_options(disc, true))) {
        load_disc_program();
        module_loaded();
    }
    void start() {
        EXPECT_EQ(now(IOSRT_CARD_START), 0u);
        EXPECT_EQ(set_disc(*this, disc_list(kMap)), 0u);
    }
    u32 commands = 0;
    // One command to the drive, as its program gives it.
    u32 command(u32 number, u32 one = 0, u32 two = 0, u32 out = 0x90000000 - 0x80000000, u32 out_bytes = 0) {
        const u32 at = 0x13540000 + commands++ * 0x20;
        arm.memory[at] = number << 24;
        arm.memory[at + 4] = one;
        arm.memory[at + 8] = two;
        return call_routine(ios_disc::kCommandAt, at, out, out_bytes);
    }
    u32 ioctl(u32 number, u32 out) {
        const u32 at = 0x13540000 + commands++ * 0x20;
        arm.memory[at] = number;
        arm.memory[at + 12] = out;
        return call_routine(ios_disc::kIoctlAt, at, 30, 0);
    }
    // Both what the program's own cache has and what is in memory.
    void check_read(u32 out, u32 bytes, u32 word) {
        arm.memory[out - 4] = arm.memory[out + bytes] = 0x77777777;
        EXPECT_EQ(command(0xA8, bytes, word, out, bytes), 0u);
        u32 wrong = 0;
        for (u32 i = 0; i < bytes; i += 4)
            if (arm.memory[out + i] != word_on_disc(word + i / 4) || arm.seen(out + i) != arm.memory[out + i]) ++wrong;
        EXPECT_EQ(wrong, 0u);
        EXPECT_TRUE(arm.memory[out - 4] == 0x77777777 && arm.memory[out + bytes] == 0x77777777);
    }
};
constexpr u32 kDriveError = 0xA000;

// The files of kMap's game: its pieces, but for the headers' two at 60, and what the disc
// has nothing of around and behind them.
const std::vector<Fragment> kFiles = {{4990, 130}, {7000, 600}, {9000, 3}, {99000, 1008}, {150000, 64}, {60, 2}};
constexpr u32 kWritesAt = 0x13460000;
u32 allow(Piece& p, const Bytes& list, u32 at = kWritesAt, u32 bytes = 0) {
    for (u32 i = 0; i < list.size(); i += 4) {
        p.arm.seen(at + i);  // the ARM's cache keeps what was there before
        p.arm.memory[at + i] = get32(list, i);
    }
    p.ask(6, IOSRT_WRITES_ALLOW);
    p.arm.memory[p.requests.back() + 16] = at;
    p.arm.memory[p.requests.back() + 20] = bytes != 0 ? bytes : static_cast<u32>(list.size());
    p.run();
    EXPECT_FALSE(p.arm.failed);
    return p.replies.back().second;
}
Bytes write_list(u32 first, u32 count, const std::vector<Fragment>& files = kFiles) {
    std::string error;
    const Bytes out = ios_write_list(first, count, files, error);
    EXPECT_EQ(error, "");
    return out;
}

// A card that a test may write: everything but its first sector.
struct WritableGame : Game {
    static constexpr u32 kFrom = 0x00700000;
    u32 stamp = 0x11110000;
    WritableGame() {
        slot.takes_writes = true;
        start();
        EXPECT_EQ(allow(*this, write_list(1, 200000)), 0u);
    }
    // New data in memory, and old data of the same place in the ARM's cache.
    void fill(u32 count) {
        for (u32 i = 0; i < count * 128; i += 8) arm.seen(kFrom + i * 4);
        ++stamp;
        for (u32 i = 0; i < count * 128; ++i) arm.memory[kFrom + i * 4] = stamp + i * 0x10001;
    }
    bool is_there(u32 sector, u32 count) {
        for (u32 i = 0; i < count * 128; ++i) {
            const auto now = slot.written.find(sector * 128 + i);
            if (now == slot.written.end() || now->second != stamp + i * 0x10001) return false;
        }
        return true;
    }
};
constexpr u32 kReadOnly = static_cast<u32>(IOSRT_READ_ONLY);

// kMap has the game at 9000 (3), 5000 (100), 7000 (497) and 100000 (8) of the card.
void test_writes() {
    WritableGame p;
    p.slot.stays_busy = 5;
    p.fill(1);
    EXPECT_EQ(p.shared_write(1, 1, p.kFrom), 0u);
    EXPECT_TRUE(p.is_there(1, 1));
    EXPECT_EQ(p.slot.statuses, 6);
    p.fill(300);
    EXPECT_EQ(p.shared_write(8000, 300, p.kFrom), 0u);
    EXPECT_TRUE(p.is_there(8000, 300));
    p.fill(2);
    EXPECT_EQ(p.shared_write(199999, 2, p.kFrom), 0u);  // up to the last sector
    // What a reader gets then, and the game's own reads in between.
    p.check_read(0x01000000, 64, 0);
    const u32 stamp = p.stamp;
    EXPECT_EQ(p.shared_read(199999, 2, 0x00900000, 1024), 0u);
    EXPECT_TRUE(p.arm.memory[0x00900000] == stamp && p.arm.memory[0x00900000 + 255 * 4] == stamp + 255 * 0x10001);
    const iosrt_state state = p.state();
    EXPECT_TRUE(state.shared.written == 3 && state.shared.written_sectors == 303 && state.shared.writes == 0);
    EXPECT_TRUE(state.shared.failed_writes == 0 && state.card.write_errors == 0 && state.card.writes_stopped == 0);
    EXPECT_EQ(p.slot.writes.size(), 3u);

    // A card without high capacity is told the byte, for each try too.
    WritableGame small;
    EXPECT_EQ(small.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(small.now(IOSRT_CARD_STOP), 0u);
    small.slot.high_capacity = false;
    small.start();
    EXPECT_EQ(allow(small, write_list(1, 200000)), 0u);
    small.slot.refused_writes = 2;
    small.fill(4);
    EXPECT_EQ(small.shared_write(8000, 4, small.kFrom), 0u);
    EXPECT_TRUE(small.is_there(8000, 4));
    const std::vector<std::pair<u32, u32>> thrice(3, {8000, 4});
    EXPECT_TRUE(small.slot.writes == thrice);
}

// Nothing goes to the card without the request that allows it, or where it may not.
void test_refused_writes() {
    Game never;
    never.start();
    EXPECT_EQ(never.shared_write(8000, 1, 0x00700000), kReadOnly);
    EXPECT_EQ(never.state().shared.writes, 1u);

    Game early;  // before there is an image to keep clear of
    EXPECT_EQ(allow(early, write_list(1, 200000)), kBadRequest);
    EXPECT_EQ(early.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(allow(early, write_list(1, 200000)), kBadRequest);
    early.start();
    const Bytes good_list = write_list(1, 200000);
    const auto with = [&good_list](u32 at, u32 value) {
        Bytes out = good_list;
        put32(out, at, value);
        return out;
    };
    const u32 last = static_cast<u32>(good_list.size()) - 8;
    // Each after a good one, which it ends.
    const std::pair<Bytes, u32> bad_lists[] = {
        {with(0, 0), 0}, {with(0, 0xFFFFFFF0), 0},         // the card's first sector; past every card's end
        {with(8, 0), 0}, {with(8, 0x20000001), 0},         // another number of places than there are
        {with(8, get32(good_list, 8) + 1), 0}, {good_list, last}, {good_list, last + 4}, {good_list, 12},
        {good_list, 8}, {Bytes(good_list.begin(), good_list.begin() + 12), 0},
        {with(last + 4, 0), 0}, {with(last, 0xFFFFFFF0), 0},  // a place that is none
        {good_list, 0x7FFFFFFC},
    };
    for (const auto& [list, bytes] : bad_lists) {
        EXPECT_EQ(allow(early, good_list), 0u);
        EXPECT_EQ(allow(early, list, kWritesAt, bytes), kBadRequest);
        EXPECT_EQ(early.shared_write(8000, 1, 0x00700000), kReadOnly);
    }
    EXPECT_EQ(allow(early, good_list), 0u);
    EXPECT_EQ(allow(early, good_list, kWritesAt + 16), kBadRequest);
    EXPECT_EQ(early.shared_write(8000, 1, 0x00700000), kReadOnly);
    EXPECT_EQ(allow(early, good_list), 0u);
    EXPECT_EQ(allow(early, Bytes(12)), 0u);  // no sectors: the end of it
    EXPECT_EQ(early.shared_write(8000, 1, 0x00700000), kReadOnly);

    WritableGame p;
    p.fill(700);
    const std::pair<u32, u32> not_there[] = {
        {0, 1}, {0, 2}, {200001, 1}, {200000, 2}, {199990, 700}, {0xFFFFFFFF, 1}, {0xFFFFFFFF, 2},
        {9000, 1}, {9002, 1}, {8999, 2}, {9002, 5}, {8990, 100},
        {5000, 1}, {5099, 1}, {4999, 700}, {4400, 601}, {7000, 1}, {7496, 1}, {7496, 700}, {100000, 8}, {100007, 1},
        // The game's files where the disc has nothing: around it, and one it does not use at all.
        {4990, 1}, {4989, 2}, {5100, 1}, {5119, 2}, {7497, 1}, {7599, 1}, {99000, 1}, {99999, 1}, {150000, 1},
        {150063, 1}, {140000, 10064}, {60, 1}, {61, 1}, {59, 2},
    };
    for (const auto& [sector, count] : not_there) {
        EXPECT_EQ(p.shared_write(sector, count, p.kFrom), kReadOnly);
        EXPECT_EQ(p.state().shared.refused_at, sector);
    }
    // The same lists as for a read, and a read's list is none for a write.
    const u32 words = Piece::kWordsAt;
    p.arm.memory[words] = 8000;
    p.arm.memory[words + 4] = 1;
    p.arm.memory[words + 8] = 0;
    p.arm.memory[words + 12] = 0x10000;
    const std::pair<u32, u32> sector{words, 4}, count{words + 4, 4}, good{p.kFrom, 512};
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 2, 1, IOSRT_SHARED_WRITE), kBadRequest);
    EXPECT_EQ(p.shared_vectors({sector, count, good}, 3, 0, IOSRT_SHARED_READ), kBadRequest);
    for (const Piece::Vectors& vectors : {Piece::Vectors{sector, {words + 8, 4}, good},
                                          {sector, {words + 12, 4}, {0x10000000, 0x2000000}},
                                          {sector, count, {p.kFrom, 511}},
                                          {sector, count, {p.kFrom + 16, 512}},
                                          {sector, count, {0x13700000, 512}},
                                          {sector, count, {0x20200000, 512}}})
        EXPECT_EQ(p.shared_vectors(vectors, 3, 0, IOSRT_SHARED_WRITE), kBadRequest);
    EXPECT_TRUE(p.slot.writes.empty());
    EXPECT_EQ(p.state().shared.writes, static_cast<u32>(std::size(not_there)));
    // Right beside the game is fine.
    EXPECT_EQ(p.shared_write(8999, 1, p.kFrom), 0u);
    EXPECT_EQ(p.shared_write(9003, 1, p.kFrom), 0u);
    EXPECT_EQ(p.slot.writes.size(), 2u);
    // Another range, in the same place as the last: not the old one from the ARM's cache.
    EXPECT_EQ(allow(p, write_list(300, 100, {{350, 1}})), 0u);
    EXPECT_EQ(p.shared_write(8999, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.shared_write(350, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.shared_write(5000, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.slot.writes.size(), 2u);
    EXPECT_EQ(allow(p, write_list(1, 200000, {{350, 1}})), 0u);  // the disc's own pieces are safe without a file
    EXPECT_EQ(p.shared_write(5000, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.shared_write(7497, 1, p.kFrom), 0u);
    EXPECT_EQ(p.slot.writes.size(), 3u);
    // The image's end is the writes' end, also for the next image.
    EXPECT_EQ(p.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(p.shared_write(8000, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(set_disc(p, disc_list(kMap)), 0u);
    EXPECT_EQ(p.shared_write(8000, 1, p.kFrom), kReadOnly);
    EXPECT_EQ(p.slot.writes.size(), 3u);
}

void test_write_list() {
    // In order, and joined.
    const Bytes list = write_list(5, 6, {{50, 3}, {10, 4}, {14, 6}, {15, 1}, {53, 0}, {52, 4}, {0xFFFFFFFF, 1}});
    const u32 expected[] = {5, 6, 3, 10, 10, 50, 6, 0xFFFFFFFF, 1};
    EXPECT_EQ(list.size(), sizeof(expected));
    for (u32 i = 0; i < std::size(expected) && i * 4 < list.size(); ++i) EXPECT_EQ(get32(list, i * 4), expected[i]);
    std::string error;
    EXPECT_TRUE(ios_write_list(5, 6, {}, error).empty() && error.find("nothing") != std::string::npos);
    EXPECT_TRUE(ios_write_list(5, 0, {{1, 1}}, error).empty());
    EXPECT_TRUE(ios_write_list(5, 6, {{0xFFFFFFFF, 2}}, error).empty() && error.find("no card") != std::string::npos);

    // As many as there is room for beside the disc's list, and one more.
    std::vector<Fragment> many;
    const u32 room = (IOSRT_DISC_PIECES - 7) * 3 / 2;
    EXPECT_EQ(ios_write_places(7), room);
    EXPECT_TRUE(ios_write_places(0) == IOSRT_DISC_PIECES * 3 / 2 && ios_write_places(IOSRT_DISC_PIECES - 1) == 1 &&
                ios_write_places(IOSRT_DISC_PIECES) == 0 && ios_write_places(0xFFFFFFFF) == 0);
    for (u32 i = 0; i < room; ++i) many.push_back({200000 + i * 2, 1});
    WritableGame p;
    p.fill(1);
    EXPECT_EQ(allow(p, write_list(1, 400000, many)), 0u);
    for (const u32 place : {0u, room / 2, room - 1}) {
        EXPECT_EQ(p.shared_write(200000 + place * 2, 1, p.kFrom), kReadOnly);
        EXPECT_EQ(p.shared_write(200001 + place * 2, 1, p.kFrom), 0u);
    }
    p.check_read(0x01000000, 64, 0);  // the disc's own list is whole
    p.check_read(0x01000000, 64, (kDiscSectors - 1) * 128);
    many.push_back({100, 1});
    EXPECT_EQ(allow(p, write_list(1, 400000, many)), kBadRequest);
    while (many.size() <= IOSRT_DISC_PIECES * 3 / 2) many.push_back({200000 + many.size() * 2, 1});
    EXPECT_TRUE(ios_write_list(1, 400000, many, error).empty() && error.find("too many") != std::string::npos);

    // What of the files the disc has nothing of.
    const std::vector<Fragment> rest = outside_of_disc(kFiles, kMap);
    const std::pair<u32, u32> wanted[] = {{4990, 10}, {5100, 20}, {7497, 103}, {99000, 1000}, {150000, 64}};
    EXPECT_EQ(rest.size(), std::size(wanted));
    for (std::size_t i = 0; i < rest.size() && i < std::size(wanted); ++i)
        EXPECT_TRUE(rest[i].sector == wanted[i].first && rest[i].sector_count == wanted[i].second);
    EXPECT_TRUE(outside_of_disc({{5000, 100}}, kMap).empty());
}

// Once it is not sure what a write left on the card, no other is tried. Reads go on.
void test_failed_writes() {
    for (int way = 0; way < 5; ++way) {
        WritableGame p;
        std::size_t tries = 3;
        p.fill(2);
        switch (way) {
        case 0: p.slot.refused_writes = 3; break;
        case 1: p.slot.stays_busy = 5000; tries = 1; break;            // it never says that it is done
        case 2: p.slot.fails_command = 0x0D; tries = 1; break;         // it does not say anything
        case 3: p.refused_call = 0x11; p.slot.stays_busy = 1; tries = 1; break;  // IOS gives no timer
        default: p.slot.fails_command = 0x19; tries = 0; break;
        }
        EXPECT_EQ(p.shared_write(8000, 2, p.kFrom), kCardError);
        EXPECT_EQ(p.slot.writes.size(), tries);
        const int statuses = p.slot.statuses;
        EXPECT_TRUE(statuses <= 1000);
        p.slot.refused_writes = p.slot.stays_busy = p.slot.busy = 0;
        p.slot.fails_command = 0xFFFF;
        p.refused_call = 0;
        EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), kCardError);
        EXPECT_EQ(allow(p, write_list(1, 200000)), 0u);  // that does not help
        EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), kCardError);
        EXPECT_TRUE(p.slot.writes.size() == tries && p.slot.statuses == statuses);
        const iosrt_state state = p.state();
        EXPECT_TRUE(state.card.writes_stopped == 1 && state.shared.failed_writes == 3 && state.shared.written == 0);
        EXPECT_EQ(state.card.error, static_cast<u32>(IOSRT_CARD_WRITE));
        p.check_read(0x01000000, 64, 0);
        check_shared(p, 300, 3, 0x00900000);
        // A card that is started anew may be written again, once that is allowed.
        EXPECT_EQ(p.now(IOSRT_DISC_CLEAR), 0u);
        EXPECT_EQ(p.now(IOSRT_CARD_STOP), 0u);
        p.start();
        EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), kReadOnly);
        EXPECT_EQ(allow(p, write_list(1, 200000)), 0u);
        EXPECT_EQ(p.shared_write(8010, 1, p.kFrom), 0u);
    }
    // The card took it, and then says that something was wrong: again, and right.
    WritableGame p;
    p.fill(2);
    p.slot.status_errors = 0x00080000;
    EXPECT_EQ(p.shared_write(8000, 2, p.kFrom), 0u);
    EXPECT_TRUE(p.slot.writes.size() == 2 && p.is_there(8000, 2));
    EXPECT_EQ(p.state().card.write_errors, 1u);

    // Each thing a card may hold against a write, in the answer to it and in the status after it.
    for (const u32 bit : {31u, 30u, 29u, 26u, 25u, 23u, 22u, 21u, 20u, 19u}) {
        for (const bool in_status : {false, true}) {
            WritableGame one;
            one.fill(2);
            (in_status ? one.slot.status_errors : one.slot.write_answer) = 1u << bit | (in_status ? 0 : 0x900);
            EXPECT_EQ(one.shared_write(8000, 2, one.kFrom), 0u);
            EXPECT_TRUE(one.slot.writes.size() == 2 && one.is_there(8000, 2));
            EXPECT_EQ(one.state().card.write_errors, 1u);
        }
    }
}

// A card that still waits for blocks is told to stop, and only then.
void test_stopped_writes() {
    for (const int stays_busy : {0, 4}) {
        WritableGame p;  // IOS gives an error in the middle of a write
        p.fill(3);
        p.slot.stays_busy = stays_busy;
        p.slot.refused_writes = p.slot.waits_for_more = 1;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), 0u);
        EXPECT_TRUE(p.slot.stops == 1 && p.slot.writes.size() == 2 && p.is_there(8000, 3));
        EXPECT_TRUE(p.state().card.write_errors == 1 && p.state().card.good_stops == 0);
        p.check_read(0x01000000, 64, 0);
    }
    {
        WritableGame p;  // each time: no more writes, but the card can be read
        p.fill(3);
        p.slot.refused_writes = p.slot.waits_for_more = 3;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), kCardError);
        EXPECT_TRUE(p.slot.stops == 3 && !p.slot.receiving && p.state().card.writes_stopped == 1);
        p.check_read(0x01000000, 64, 0);
    }
    {
        WritableGame p;  // it went well, but nobody told the card that it is over
        p.fill(3);
        p.slot.waits_for_more = 1;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), 0u);
        EXPECT_TRUE(p.slot.stops == 1 && p.slot.writes.size() == 1 && p.slot.statuses > 20 && p.is_there(8000, 3));
        EXPECT_TRUE(p.state().card.write_errors == 0 && p.state().card.good_stops == 1);
    }
    for (const u32 bit : {26u, 19u}) {
        WritableGame p;  // the same, and only the answer to the stop says that it did not go well
        p.fill(3);
        p.slot.waits_for_more = 1;
        p.slot.stop_answer = 1u << bit | 0xC00;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), 0u);
        EXPECT_TRUE(p.slot.stops == 1 && p.slot.writes.size() == 2 && p.is_there(8000, 3));
        EXPECT_TRUE(p.state().card.write_errors == 1 && p.state().card.good_stops == 1);
    }
    {
        WritableGame p;  // no stop helps
        p.fill(3);
        p.slot.refused_writes = p.slot.waits_for_more = 1;
        p.slot.fails_command = 0x0C;
        EXPECT_EQ(p.shared_write(8000, 3, p.kFrom), kCardError);
        EXPECT_TRUE(p.slot.stops == 0 && p.slot.writes.size() == 1 && p.state().card.writes_stopped == 1);
    }
}

void test_disc_list() {
    const Bytes list = disc_list(kMap);
    const u32 expected[] = {kDiscSectors, 7,
                            0, 5000, 100, 100, 9000, 3, 103, 7000, 497, 600, 0xFFFFFFFF, 400, 1000, 100000, 8,
                            1008, 0xFFFFFFFF, kDiscSectors - 2 - 1008, kDiscSectors - 2, 60, 2};
    EXPECT_EQ(list.size(), sizeof(expected));
    for (u32 i = 0; i < std::size(expected) && i * 4 < list.size(); ++i) EXPECT_EQ(get32(list, i * 4), expected[i]);
    // One that ends before the disc does.
    EXPECT_EQ(get32(disc_list({100, {{0, 7, 60}}}), 4), 2u);

    Bytes out(ios_piece::kDiscListBytes);
    std::size_t bytes = 0;
    std::string error;
    const auto refused = [&](const D2xFragmentList& map, const char* reason, std::size_t room) {
        EXPECT_FALSE(put_ios_disc_list(map, out.data(), room, bytes, error));
        EXPECT_TRUE(error.find(reason) != std::string::npos);
        EXPECT_EQ(bytes, std::size_t{0});
    };
    refused({0, {{0, 7, 1}}}, "no Wii disc", out.size());
    refused({IOSRT_DISC_MOST_SECTORS + 1, {{0, 7, 1}}}, "no Wii disc", out.size());
    refused({100, {}}, "nothing on the card", out.size());
    refused({100, {{0, 7, 0}}}, "damaged", out.size());
    refused({100, {{0, 7, 10}, {9, 50, 1}}}, "damaged", out.size());
    refused({100, {{10, 7, 10}, {0, 50, 1}}}, "damaged", out.size());
    refused({100, {{0, 7, 101}}}, "damaged", out.size());
    refused({100, {{100, 7, 1}}}, "damaged", out.size());
    refused({100, {{0, 0xFFFFFFFE, 3}}}, "damaged", out.size());
    refused({100, {{0, 0xFFFFFFFF, 1}}}, "damaged", out.size());  // the number that stands for a gap
    // The last sectors there can be.
    EXPECT_EQ(get32(disc_list({100, {{0, 0xFFFFFFFE, 2}}}), 12), 0xFFFFFFFEu);
    refused(kMap, "too many pieces: 7", 8 + 6 * 12);
    D2xFragmentList most{IOSRT_DISC_PIECES + 1, {}};
    for (u32 i = 0; i < IOSRT_DISC_PIECES; ++i) most.entries.push_back({i, 10 + i * 2, 1});
    refused(most, "too many pieces: 20001, at most 20000", out.size());
    most.size = IOSRT_DISC_PIECES;
    EXPECT_TRUE(put_ios_disc_list(most, out.data(), out.size(), bytes, error));
    EXPECT_EQ(bytes, out.size());
    // The piece takes that one, and finds both ends of it.
    Game g;
    EXPECT_EQ(g.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(set_disc(g, out), 0u);
    for (const u32 sector : {0u, IOSRT_DISC_PIECES - 1}) {
        EXPECT_EQ(g.command(0xA8, 4, sector * 128 + 5, 0x1000, 4), 0u);
        EXPECT_EQ(g.arm.memory[0x1000], Slot::word_on_card(10 + sector * 2, 5));
    }
}

// Who has the card after each way a hand-over can go.
void test_card_turn() {
    IosCardTurn turn;
    EXPECT_TRUE(turn.is_over());
    // The piece's device does not open: it was never told to take the card.
    turn.begin();
    EXPECT_TRUE(turn.is_over());
    // All goes well, or the piece refuses something in between.
    for (const std::int32_t set : {0, IOSRT_BAD_REQUEST, IOSRT_CARD_ERROR}) {
        turn.asked(IOSRT_CARD_START);
        EXPECT_FALSE(turn.is_over());
        turn.answered(0);
        EXPECT_FALSE(turn.is_over());
        turn.asked(IOSRT_DISC_SET);
        turn.answered(set);
        turn.asked(IOSRT_DISC_CLEAR);
        turn.answered(0);
        EXPECT_FALSE(turn.is_over());
        turn.asked(IOSRT_CARD_STOP);
        EXPECT_FALSE(turn.is_over());
        turn.answered(0);
        EXPECT_TRUE(turn.is_over());
        turn.begin();
    }
    // A start that failed may have got as far as the card: a stop settles it.
    turn.asked(IOSRT_CARD_START);
    turn.answered(IOSRT_CARD_ERROR);
    EXPECT_FALSE(turn.is_over());
    turn.asked(IOSRT_CARD_STOP);
    turn.answered(0);
    EXPECT_TRUE(turn.is_over());
    // A stop that failed, and the next one.
    turn.begin();
    turn.asked(IOSRT_CARD_START);
    turn.answered(0);
    turn.asked(IOSRT_CARD_STOP);
    turn.answered(IOSRT_CARD_ERROR);
    EXPECT_FALSE(turn.is_over());
    turn.asked(IOSRT_CARD_STOP);
    turn.answered(0);
    EXPECT_TRUE(turn.is_over());
    turn.begin();
    turn.asked(IOSRT_CARD_START);
    turn.answered(0);
    turn.no_device();  // another IOS runs
    EXPECT_TRUE(turn.is_over());
    // No answer in time, to whatever it was: the piece may still be at it.
    for (const u32 silent : {IOSRT_CARD_START, IOSRT_DISC_SET, IOSRT_CARD_SUM, IOSRT_ASK_STATE, IOSRT_DISC_CLEAR,
                             IOSRT_CARD_STOP}) {
        turn.begin();
        if (silent != IOSRT_CARD_START) {
            turn.asked(IOSRT_CARD_START);
            turn.answered(0);
        }
        turn.asked(silent);
        EXPECT_FALSE(turn.is_over());
    }
}

// Lists and requests the loader would never send.
void test_bad_lists() {
    const Bytes good = disc_list(kMap);
    const auto with = [&good](u32 word, u32 value) {
        Bytes list = good;
        put32(list, word * 4, value);
        return list;
    };
    Game g;
    EXPECT_EQ(set_disc(g, good), kBadRequest);  // the card first
    EXPECT_EQ(g.now(IOSRT_CARD_START), 0u);
    const Bytes bad[] = {with(0, 0),          with(0, IOSRT_DISC_MOST_SECTORS + 1), with(0, kDiscSectors - 1),
                         with(0, kDiscSectors + 1), with(1, 0),                     with(1, 6),
                         with(1, 8),          with(1, 0xFFFFFFFF),                  with(1, 0x15555556 + 7),
                         with(2, 1),          with(4, 0),                           with(4, 99),
                         with(4, 101),        with(4, 0xFFFFFFFF),                  with(5, 99),
                         with(6, 0xFFFFFFFE), with(22, 3)};
    for (const Bytes& list : bad) {
        EXPECT_EQ(set_disc(g, list), kBadRequest);
        EXPECT_EQ(g.state().disc.set, 0u);
    }
    EXPECT_EQ(set_disc(g, good, kListAt + 4), kBadRequest);
    EXPECT_EQ(set_disc(g, good, kListAt, 4), kBadRequest);
    EXPECT_EQ(set_disc(g, good, kListAt, 0xFFFFFFF0), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0, 1), kBadRequest);  // no disc yet
    EXPECT_EQ(set_disc(g, good), 0u);
    EXPECT_EQ(set_disc(g, good), kBadRequest);  // one at a time
    // Requests that only the detours send, made by someone else.
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0, 0), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0, 65), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, kDiscSectors, 1), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, kDiscSectors - 1, 2), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0xFFFFFFFF, 2), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, 0, 1, 4), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_READ, kDiscSectors - 1, 1), 0u);
    // The card is the game's meanwhile.
    EXPECT_EQ(g.now(IOSRT_CARD_SUM, 5, 1), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_CARD_STOP), kBadRequest);
    EXPECT_EQ(g.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(g.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(g.slot.opens, g.slot.closes);

    // Without its detours, or with a disc program that can't take an image.
    const IosDiscModule disc = made_up_disc();
    Piece plain(changed(disc_options(disc, false)));
    plain.load_disc_program();
    plain.module_loaded();
    EXPECT_EQ(plain.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(set_disc(plain, good), kBadRequest);
    IosDiscModule other = made_up_disc();
    other.image_problem = "something";
    Game no_hash(other);
    EXPECT_EQ(no_hash.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(set_disc(no_hash, good), kBadRequest);
}

void test_game_reads() {
    for (const bool high_capacity : {true, false}) {
        Game g;
        g.slot.high_capacity = high_capacity;
        g.start();
        g.shared_between = true;
        g.check_read(0x00400000, 32, 0);
        g.check_read(0x00400020, 0x8000, 0);           // over pieces of the card
        g.check_read(0x10000040, 0x18000, 90 * 128);   // more than the room holds, into the first gap
        g.check_read(0x00500020, 0x1000, 598 * 128 + 8);
        g.check_read(0x20210000, 0x40, 1000 * 128 + 3);  // into the drive program's own memory
        g.check_read(0x01000000, 0x2000, 990 * 128 + 127);
        g.check_read(0x00400020, 0x400, (kDiscSectors - 2) * 128);  // the disc's end
        // Not whole words.
        g.arm.memory[0x00600000] = 0x11223344;
        EXPECT_EQ(g.command(0xA8, 3, 0, 0x00600000, 3), 0u);
        EXPECT_EQ(g.arm.memory[0x00600000], (word_on_disc(0) & 0xFFFFFF00) | 0x44);
        EXPECT_EQ(g.command(0xD0, 1, 25, 0x00600020, 2048), 0u);  // in sectors of 2 KB
        EXPECT_EQ(g.arm.memory[0x00600020 + 2044], word_on_disc(25 * 512 + 511));
        EXPECT_EQ(g.command(0x8D, 64, 77, 0x00601000, 64), 0u);
        EXPECT_EQ(g.arm.memory[0x00601000], word_on_disc(77));
        EXPECT_EQ(g.command(0xA8, 0x40, 0, 0x135FFFC0, 0x40), 0u);  // up to the end of the game's memory
        EXPECT_EQ(g.arm.memory[0x135FFFFC], word_on_disc(15));
        const iosrt_disc_state disc = g.state().disc;
        EXPECT_EQ(disc.reads, 11u);
        EXPECT_EQ(disc.refused + disc.failed + disc.bad_places + disc.short_rooms, 0u);
        EXPECT_EQ(g.device_opens, 1);
        EXPECT_EQ(g.slot.opens, 1);
    }
}

// A read that can't be answered: an error for the drive's program, at once, and
// what the card has elsewhere is never given instead.
void test_game_errors() {
    Game g;
    g.start();
    const auto last_error = [&g] {
        EXPECT_EQ(g.command(0xE0, 0, 0, 0x00700000, 4), 0u);
        return g.arm.memory[0x00700000];
    };
    const u32 end = kDiscSectors * 128;
    const int reads = g.slot.reads;
    for (const auto& [bytes, word] : {std::pair<u32, u32>{4, end}, {8, end - 1}, {5, end - 1}, {0x400, 0xFFFFFFFF},
                                      {0xFFFFFFFF, end - 0x3FFFFFFF}, {0xFFFFFFFC, end - 4}}) {
        EXPECT_EQ(g.command(0xA8, bytes, word, 0x00400000, bytes), kDriveError);
        EXPECT_EQ(last_error(), 0x052100u);
    }
    EXPECT_EQ(g.command(0xD0, 1u << 21, 0, 0x00400000, 32), kDriveError);
    EXPECT_EQ(g.command(0xD0, 1, 1u << 23, 0x00400000, 32), kDriveError);
    EXPECT_EQ(g.state().disc.refused, 8u);
    // An offset that takes the read round the end of all numbers.
    EXPECT_EQ(g.command(0xD9, 0, 0x10000), 0u);
    EXPECT_EQ(g.command(0xA8, 4, 0xFFFF0008, 0x00400000, 4), kDriveError);
    EXPECT_EQ(g.command(0xD9, 0, 0), 0u);
    EXPECT_EQ(g.state().disc.refused, 9u);
    // Not the game's memory, nor the drive program's.
    for (const u32 out : {0x017FFFE0u, 0x01800000u, 0x0FFFFFE0u, 0x135FFFE0u, 0x13600000u, 0x13700000u,
                          0x20100000u, 0x2022DFE0u, 0xFFFFFFE0u, 0xFFFF0000u}) {
        const u32 before = g.arm.memory[out];
        EXPECT_EQ(g.command(0xA8, 0x40, 0, out, 0x40), kDriveError);
        EXPECT_EQ(g.arm.memory[out], before);
    }
    EXPECT_EQ(g.command(0xA8, 0xFFFFFFFF, 0, 0x00400000, 32), kDriveError);  // round the end of all addresses
    EXPECT_EQ(g.state().disc.bad_places, 11u);
    EXPECT_EQ(g.slot.reads, reads);
    // The card fails, for good and then for a while.
    g.slot.refused_reads = 3;
    EXPECT_EQ(g.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(last_error(), 0x031100u);
    iosrt_state state = g.state();
    EXPECT_EQ(state.disc.failed, 1u);
    EXPECT_EQ(state.disc.last_answer, IOSRT_CARD_ERROR);
    EXPECT_EQ(state.card.error, static_cast<u32>(IOSRT_CARD_READ));
    g.slot.refused_reads = 2;
    g.check_read(0x00400020, 0x200, 0);
    EXPECT_EQ(last_error(), 0u);
    // Longer than the room it names: nothing of it is written.
    for (const auto& [bytes, room] : {std::pair<u32, u32>{0x40, 0x20}, {0x21, 0x20}, {4, 0}}) {
        g.arm.memory[0x00400800] = 0x77777777;
        const int before = g.slot.reads;
        EXPECT_EQ(g.command(0xA8, bytes, 0, 0x00400800, room), kDriveError);
        EXPECT_EQ(last_error(), 0x052400u);
        EXPECT_EQ(g.arm.seen(0x00400800), 0x77777777u);
        EXPECT_EQ(g.slot.reads, before);
    }
    EXPECT_EQ(g.command(0xD0, 1, 0, 0x00400800, 2047), kDriveError);
    EXPECT_EQ(g.state().disc.short_rooms, 4u);

    // The drive's program asks before RiftWii's device is there: an error too.
    Game early;
    early.no_device = true;
    early.start();
    EXPECT_EQ(early.command(0xA8, 0x20, 0, 0x00400000, 0x20), kDriveError);
    EXPECT_EQ(early.state().disc.last_answer, -6);
    early.no_device = false;
    early.check_read(0x00400020, 0x20, 0);
}

// Two images in one start: the second begins as the first did, whatever that left.
void test_second_image() {
    Game g;
    g.start();
    g.check_read(0x00400020, 0x200, 0);
    EXPECT_EQ(g.command(0xA8, 4, kDiscSectors * 128, 0x00400000, 4), kDriveError);
    EXPECT_EQ(g.command(0xA8, 0x40, 0, 0x13700000, 0x40), kDriveError);
    g.slot.refused_reads = 3;
    EXPECT_EQ(g.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(g.command(0xD9, 0, 0x8000), 0u);
    EXPECT_EQ(g.command(0xA4), kDriveError);
    const iosrt_disc_state first = g.state().disc;
    EXPECT_TRUE(first.reads == 4 && first.refused == 1 && first.bad_places == 1 && first.failed == 1);
    EXPECT_EQ(g.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(g.state().disc.reads, 4u);  // still there to be looked at
    EXPECT_EQ(g.now(IOSRT_CARD_STOP), 0u);
    g.start();
    const iosrt_disc_state second = g.state().disc;
    EXPECT_TRUE(second.set == 1 && second.sectors == kDiscSectors && second.pieces == 7);
    EXPECT_EQ(second.reads + second.read_sectors + second.refused + second.failed + second.bad_places +
                  second.short_rooms + second.last_at + second.last_bytes + second.last_to, 0u);
    EXPECT_EQ(second.last_answer, 0);
    EXPECT_EQ(g.command(0xE0, 0, 0, 0x00700000, 4), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], 0u);
    g.check_read(0x00400020, 0x200, 0);  // without the first one's offset
    EXPECT_EQ(g.state().disc.reads, 1u);
}

// The rest of what the drive is asked, with the image and without.
void test_game_commands() {
    Game g;
    g.check_routines();  // no image yet: all goes to the drive's program
    EXPECT_EQ(g.command(0xA8, 32, 0, 0x00400000, 32), 0x00400005u);
    EXPECT_EQ(g.device_opens, 0);
    g.start();
    EXPECT_EQ(g.ioctl(0x79, 0), 1u);
    EXPECT_EQ(g.ioctl(0x86, 0), 1u);
    for (const u32 at : {0x00700000u, 0x00700020u, 0x00700040u}) {
        g.arm.memory[at] = 0x99;
        EXPECT_EQ(g.arm.seen(at), 0x99u);  // from now on in the cache, where a write stays
    }
    EXPECT_EQ(g.ioctl(0x7A, 0x00700000), 1u);
    EXPECT_EQ(g.arm.memory[0x00700000], 0u);
    EXPECT_EQ(g.ioctl(0x88, 0x00700020), 1u);
    EXPECT_EQ(g.arm.memory[0x00700020], 2u);
    EXPECT_EQ(g.ioctl(0x95, 0x00700040), 1u);
    EXPECT_EQ(g.arm.memory[0x00700040], 0x0Au);
    EXPECT_EQ(g.ioctl(0x88, 0x13700000), 0u);
    EXPECT_EQ(g.ioctl(0x71, 0x00700000), 37u);  // the rest passes, a game's reads among it
    for (const u32 number : {0x8Au, 0xABu, 0xE4u}) EXPECT_EQ(g.command(number), 0u);
    for (const u32 number : {0x12u, 0x8Bu, 0x8Cu}) EXPECT_EQ(g.command(number, 0, 0, 60), 65u);
    EXPECT_EQ(g.command(0xA4), kDriveError);
    EXPECT_EQ(g.command(0xE0, 0, 0, 0x00700000, 4), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], 0x053100u);
    EXPECT_EQ(g.command(0xDA, 0, 0, 0x00700000, 64), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], word_on_disc(0x40));
    // Every read is counted from here on.
    EXPECT_EQ(g.command(0xD9, 0, 0x8000), 0u);
    EXPECT_EQ(g.command(0xA8, 4, 1, 0x00700000, 4), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], word_on_disc(0x8001));
    EXPECT_EQ(g.command(0xD9, 0, 0), 0u);

    // A disc's ID: with the word of a Wii's, its hash is read, once.
    EXPECT_EQ(g.command(0x70, 0, 0, 0x00700000, 32), 0u);
    EXPECT_EQ(g.arm.memory[0x00700000], word_on_disc(0));
    EXPECT_EQ(g.arm.seen(ios_disc::kReadControlAt & ~3u), 0u);
    g.slot.wii_sector = 5000;
    EXPECT_EQ(g.command(0x70, 0, 0, 0x00700000, 32), kHashAnswer);
    EXPECT_EQ(g.arm.seen(ios_disc::kReadControlAt & ~3u) >> 24, 1u);
    g.arm.put(ios_disc::kReadControlAt & ~3u, 0x01010000);
    EXPECT_EQ(g.command(0x70, 0, 0, 0x00700000, 32), 0u);

    // The image is taken away: the drive's program is asked again.
    EXPECT_EQ(g.now(IOSRT_DISC_CLEAR), 0u);
    g.check_routines();
    EXPECT_EQ(g.now(IOSRT_CARD_STOP), 0u);
    EXPECT_EQ(g.slot.opens, g.slot.closes);
}

void test_other_files() {
    const Bytes image = make_image();
    const Bytes elf(image.begin() + kElfAt, image.end());
    std::vector<IosSegment> segments;
    std::string error;
    EXPECT_TRUE(is_ios_module(elf.data(), elf.size()));
    EXPECT_FALSE(is_ios_module(image.data(), image.size()));
    EXPECT_FALSE(is_ios_module(elf.data(), 0x33));
    EXPECT_FALSE(is_ios_module(nullptr, 0));
    EXPECT_TRUE(parse_ios_module(elf.data(), elf.size(), segments, error));
    EXPECT_TRUE(parse_ios_module(elf.data(), elf.size(), segments, error));  // the next one is added
    EXPECT_EQ(segments.size(), std::size_t{2 * kPieces});
    EXPECT_EQ(segments[kPieces + 5].virtual_address, module_address(5));
    EXPECT_EQ(segments[5].flags, 0x00500005u);
    EXPECT_FALSE(parse_ios_module(elf.data(), 0x100, segments, error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(parse_ios_module(nullptr, 0, segments, error));
}

}  // namespace

void test_refused_games() {
    for (const char* id : {"RFPE01", "RFPP01", "RCDE52", "RCDX52"}) EXPECT_FALSE(ios_piece_game_problem(id).empty());
    for (const char* id : {"RMGP01", "RFNE01", "RCCE01", "", "RF"}) EXPECT_TRUE(ios_piece_game_problem(id).empty());

    Bytes program(64, 0x2F);
    EXPECT_FALSE(names_sd_slot(program.data(), program.size()));
    const std::string name = "/dev/sdio/slot0";
    for (const std::size_t at : {std::size_t(0), std::size_t(17), program.size() - name.size()}) {
        Bytes with = program;
        std::memcpy(with.data() + at, name.data(), name.size());
        EXPECT_TRUE(names_sd_slot(with.data(), with.size()));
        with[at + name.size() - 1] = '1';
        EXPECT_FALSE(names_sd_slot(with.data(), with.size()));
    }
    EXPECT_FALSE(names_sd_slot(reinterpret_cast<const std::uint8_t*>(name.data()), name.size() - 1));
    EXPECT_FALSE(names_sd_slot(nullptr, 0));

    // A program whose second part waits elsewhere, because this loader is in its place.
    Bytes waiting(64, 0x22);
    DolHeader dol;
    dol.sections[0] = {0x100, 0x80004000, 64, true};
    dol.sections[9] = {0x140, 0x81000000, 64, false};
    const auto find = [&] {
        return names_sd_slot(dol, [&](const DolSection& section) {
            EXPECT_TRUE(section.used());
            return section.address == 0x81000000 ? waiting.data() : program.data();
        });
    };
    EXPECT_FALSE(find());
    std::memcpy(waiting.data() + 8, name.data(), name.size());
    EXPECT_TRUE(find());
}

int main() {
    test_refused_games();
    test_changed_image();
    test_any_signature();
    test_refused_images();
    test_room();
    test_refused_memory();
    test_piece_answers();
    test_piece_stops();
    test_kernel_word();
    test_detours();
    test_left_alone();
    test_card();
    test_card_ranges();
    test_card_failures();
    test_card_close_fails();
    test_card_reopen_fails();
    test_shared_card();
    test_shared_card_bad_requests();
    test_no_shared_device();
    for (const bool in_cache : {true, false}) {
        Slot::usual_answers_in_cache = in_cache;
        test_writes();
        test_refused_writes();
        test_failed_writes();
        test_stopped_writes();
        test_write_list();
    }
    Slot::usual_answers_in_cache = true;
    test_disc_list();
    test_bad_lists();
    test_game_reads();
    test_game_errors();
    test_second_image();
    test_card_turn();
    test_game_commands();
    test_other_files();
    if (g_failures == 0) std::cout << "All iospiece tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

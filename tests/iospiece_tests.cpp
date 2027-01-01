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
#include <string>
#include <vector>

#include "../runtime/ios/iosrt_usb.h"
#include "arm926.hpp"
#include "fake_usb_drives.hpp"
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

constexpr const ios_disc::Build& kWiiBuild = ios_disc::kBuilds[0];
constexpr const ios_disc::Build& kWiiUBuild = ios_disc::kBuilds[1];

IosDiscModule made_up_disc(const ios_disc::Build& build = kWiiBuild) {
    IosDiscModule disc;
    disc.build = &build;
    disc.entry = kDiscEntry;
    disc.mark = build.mark;
    disc.ioctl.address = ios_disc::kIoctlAt;
    disc.command.address = ios_disc::kCommandAt;
    for (u32 i = 0; i < 3; ++i) disc.ioctl.words[i] = disc.command.words[i] = kRoutineStart[i];
    disc.segments.resize(1);  // only that there are some
    disc.memory_from = kDiscEntry;
    disc.memory_to = kDiscMemoryEnd;
    disc.image_problem.clear();
    return disc;
}

// The card slot's device in IOS, with a card in it. It sees memory as the
// hardware does, without the ARM's cache, and only knows reading.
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
    u32 wii_sector = 0x80000000;  // has the word of a Wii disc's start

    static u32 word_on_card(u32 sector, u32 word) { return (sector * 128 + word) * 2654435761u ^ sector; }
    // IOS's driver runs on the same ARM, so its answer can be in the data cache alone,
    // and is lost when that is dropped. False: written to memory behind the cache.
    bool answers_in_cache = true;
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
            for (u32 i = 0; i < blocks * 128; ++i) arm.memory[data + i * 4] = word_on_card(sector + i / 128, i % 128);
            if (sector == wii_sector) arm.memory[data + 24] = 0x5D1C9EA3;
            return answer(reply, {0x900});
        }
        // No other command, and above all none that writes.
        default: EXPECT_EQ(command, 0xFFFFu); return static_cast<u32>(-4);
        }
    }
};

// The piece as the kernel starts it, with IOS's calls played by the test. Both
// of the ARM's caches are on.
struct Piece {
    arm926::Arm arm;
    Slot slot{arm};
    FakeUsb usb{arm};
    int queues = 0, timers = 0;
    // One at a time. Waiting on a queue without one fails the test: it could be
    // for good.
    bool timer_runs = false;
    u32 timer_queue = 0, timer_message = 0, timer_us = 0;
    std::uint64_t waited_us = 0;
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
        usb.room_from = at + kPieceFileBytes;
        usb.room_to = kPieceEnd - IOSRT_STACK_BYTES;
        usb.wrong = [](const std::string& what) {
            std::cerr << "FAILED: the USB driver got what it must not get: " << what << std::endl;
            ++g_failures;
        };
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
    std::function<void()> between;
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
            if (between) between();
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
        const bool about_usb = number == 0x23 || number == 0x24 || number == 0x28 || number == 0x29;
        if (about_usb) {
            // The answer's queue is one the program has, and not its device's.
            const std::string name = number == 0x23 ? text_at(r0) : std::string();
            u32 result = 0;
            usb.call(number, before, name, result);
            arm.r[0] = result;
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
            if (r0 != 9) {
                EXPECT_TRUE(r0 > 9 && r0 < 9 + static_cast<u32>(queues));
                std::vector<u32>& mail = usb.mail[r0];
                if (!mail.empty()) {
                    arm.put(r1, mail.front());
                    mail.erase(mail.begin());
                    return true;
                }
                if (r2 == 1) {  // not to wait
                    arm.r[0] = static_cast<u32>(-8);
                    return true;
                }
                EXPECT_TRUE(r2 == 0 && timer_runs && timer_queue == r0);
                if (!timer_runs) return false;
                timer_runs = false;
                waited_us += timer_us;
                arm.put(r1, timer_message);
                return true;
            }
            EXPECT_EQ(r2, 0u);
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
            EXPECT_TRUE(r0 != 0 && r1 == 0 && r2 > 9 && r2 < 9 + static_cast<u32>(queues) && !timer_runs);
            ++timers;
            timer_runs = true;
            timer_us = r0;
            timer_queue = r2;
            timer_message = r3;
            arm.r[0] = 5;
            return true;
        case 0x14:
            EXPECT_EQ(r0, 5u);
            timer_runs = false;
            return true;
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

    // The disc drive's program in memory, and the kernel's call after loading
    // the module whose header is at `header`.
    void load_disc_program(const ios_disc::Build& build = kWiiBuild) {
        arm.memory[build.read_hash_at] = 0xB500205A;  // push {lr}; mov r0, #0x5A
        arm.memory[build.read_hash_at + 4] = 0xBD000000;  // pop {pc}
        for (const u32 at : {ios_disc::kIoctlAt, ios_disc::kCommandAt}) {
            for (u32 i = 0; i < 3; ++i) arm.memory[at + i * 4] = kRoutineStart[i];
            arm.memory[at + 12] = at == ios_disc::kIoctlAt ? kIoctlRest : kCommandRest;
        }
        arm.memory[ios_disc::kMarkAt] = build.mark;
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
    const u32 expected[] = {0,       0x52494654, 12,      kStartNumber, unknown, unknown,
                            unknown, unknown,    bad,     bad,          bad,     0};
    p.run();
    EXPECT_FALSE(p.arm.failed);
    EXPECT_EQ(p.devices, "/dev/riftwii\n/dev/sdio/sdhc\n/dev/usb2\n");
    EXPECT_EQ(p.replies.size(), std::size(expected));
    for (std::size_t i = 0; i < p.replies.size() && i < std::size(expected); ++i) {
        EXPECT_EQ(p.replies[i].first, p.requests[i]);
        EXPECT_EQ(p.replies[i].second, expected[i]);
    }
}

// A call IOS refuses ends the process instead of keeping the processor busy.
void test_piece_stops() {
    const std::pair<u32, u32> cases[] = {{0x0A, 1}, {0x1B, 2}, {0x0E, 5}};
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
    other = made_up_disc(kWiiUBuild);
    other.image_problem = "something";
    EXPECT_FALSE(put_ios_piece(bytes.data(), bytes.size(), image, kModules, disc_options(other, true), out.data(),
                               out.size(), error));
    EXPECT_EQ(error, "it has the word of a Wii U's build, but something");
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

constexpr u32 kUsbError = static_cast<u32>(IOSRT_DRIVE_ERROR);

iosrt_drive as_seen(const FakeDrive& drive) {
    iosrt_drive out{drive.vendor_product, drive.lun, drive.last_sector, {0, 0}};
    for (u32 i = 0; i < 128; ++i) iosrt_sum_word(&out.first_sector, drive.word(0, i));
    return out;
}
u32 start_drive(Piece& p, const iosrt_drive& wanted, u32 bytes = sizeof(iosrt_drive)) {
    constexpr u32 kAt = 0x13490000;
    const u32 words[] = {wanted.vendor_product, wanted.lun, wanted.last_sector, wanted.first_sector.words,
                         wanted.first_sector.order};
    for (u32 i = 0; i < 5; ++i) p.arm.memory[kAt + i * 4] = words[i];
    p.ask(6, IOSRT_DRIVE_START);
    p.arm.memory[p.requests.back() + 16] = kAt;
    p.arm.memory[p.requests.back() + 20] = bytes;
    p.run();
    EXPECT_FALSE(p.arm.failed);
    EXPECT_EQ(p.replies.size(), p.requests.size());
    return p.replies.back().second;
}
u32 start_first(Piece& p) { return start_drive(p, as_seen(p.usb.drives[0])); }
void check_usb_sum(Piece& p, const FakeDrive& drive, u32 sector, u32 count, int line) {
    iosrt_sum sum{0, 0};
    for (u32 i = 0; i < count * 128; ++i) iosrt_sum_word(&sum, drive.word(sector + i / 128, i % 128));
    const u32 answer = p.now(IOSRT_DRIVE_SUM, sector, count);
    if (answer != 0 || p.arm.memory[0x13600000] != sum.words || p.arm.memory[0x13600004] != sum.order) {
        std::cerr << "FAILED: the drive's sectors, asked for at line " << line << std::endl;
        ++g_failures;
    }
}
#define CHECK_USB(p, sector, count) check_usb_sum(p, p.usb.drives[0], sector, count, __LINE__)
void expect_drive_error(Piece& p, u32 error, std::int32_t answer, int line) {
    const iosrt_drive_state state = p.state().drive;
    if (state.error == error && state.answer == answer) return;
    std::cerr << "FAILED: at line " << line << " the drive's error is " << state.error << " (" << state.answer << ", "
              << state.detail << "), not " << error << " (" << answer << ")" << std::endl;
    ++g_failures;
}
#define EXPECT_USB_ERROR(p, error, answer) expect_drive_error(p, error, answer, __LINE__)
constexpr std::int32_t kUsbStall = static_cast<std::int32_t>(FakeUsb::kStall), kUsbGone = static_cast<std::int32_t>(FakeUsb::kGone);

void test_usb_drive() {
    for (const bool by_processor : {false, true}) {
        Piece p(changed());
        FakeUsb& usb = p.usb;
        usb.by_processor = by_processor;
        FakeDrive drive;
        drive.last_sector = 0xE8E088AF;  // two terabytes, all but a few
        drive.not_ready = 2;
        usb.drives = {drive};
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5, 1), kUsbError);
        EXPECT_USB_ERROR(p, IOSRT_DRIVE_NOT_STARTED, 0);
        EXPECT_EQ(usb.opens, 0);
        EXPECT_EQ(start_first(p), 0u);
        EXPECT_EQ(start_first(p), kBadRequest);  // which drive is not changed under way
        EXPECT_EQ(usb.resets, 0);
        CHECK_USB(p, 5, 1);
        CHECK_USB(p, 0, 64);
        CHECK_USB(p, 0x12345, 33);
        CHECK_USB(p, 1000, 200);
        CHECK_USB(p, drive.last_sector - 64, 65);
        // Another range than the one before in the same place, as with the card.
        const u32 next = 0x13500000 + (static_cast<u32>(p.requests.size()) + 1) * 0x40;
        p.arm.memory[next] = 9;
        p.arm.memory[next + 4] = 2;
        EXPECT_TRUE(p.arm.seen(next) == 9 && p.arm.seen(next + 4) == 2);
        CHECK_USB(p, 5, 1);
        const int before = usb.sector_reads;
        for (const auto& [sector, count] : std::vector<std::pair<u32, u32>>{
                 {5, 0}, {drive.last_sector, 2}, {drive.last_sector + 1, 1}, {0xFFFFFFFF, 1}, {2, 0xFFFFFFFF}})
            EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, sector, count), kUsbError);
        EXPECT_EQ(usb.sector_reads, before);
        EXPECT_USB_ERROR(p, IOSRT_DRIVE_RANGE, 0);
        const iosrt_drive_state state = p.state().drive;
        EXPECT_EQ(state.sectors, 1u + 1 + 64 + 33 + 200 + 65 + 1);
        EXPECT_TRUE(state.started == 1 && state.stuck == 0 && state.timeouts == 0 && state.read_errors == 0);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_TRUE(usb.opens == 1 && usb.closes == 1 && !usb.handle_open);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5, 1), kUsbError);
        EXPECT_EQ(start_first(p), 0u);
        CHECK_USB(p, 5, 1);
        // Never anything but reading.
        for (const auto& [command, times] : usb.commands)
            EXPECT_TRUE(times != 0 && (command == 0 || command == 3 || command == 0x25 || command == 0x28));
        // The card still works beside it, in the same room.
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_sum(p, 5, 3);
        CHECK_USB(p, 5, 3);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        check_sum(p, 6, 3);
        EXPECT_EQ(p.now(IOSRT_ASK_MAGIC), IOSRT_MAGIC);
    }
}

// The drive must be the one RiftWii saw, and the only one like it.
void test_usb_which_drive() {
    FakeDrive wanted;
    const auto other = [&](u32 id) {
        FakeDrive drive = wanted;
        drive.id = id;
        return drive;
    };
    const auto start = [&](const std::vector<FakeDrive>& drives, u32 error, std::int32_t answer, u32 detail) {
        Piece p(changed());
        p.usb.drives = drives;
        const u32 result = start_drive(p, as_seen(wanted));
        EXPECT_EQ(result, error == 0 ? 0u : kUsbError);
        const iosrt_drive_state state = p.state().drive;
        EXPECT_EQ(state.error, error);
        EXPECT_EQ(state.answer, answer);
        EXPECT_EQ(state.detail, detail);
        EXPECT_EQ(p.usb.handle_open, error == 0);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_EQ(p.usb.opens, p.usb.closes);
        return p.waited_us;
    };
    FakeDrive small = other(0xE7010001);
    small.last_sector -= 1;
    FakeDrive changed_one = other(0xE7010001);
    changed_one.seed = 8;
    FakeDrive big_sectors = other(0xE7010001);
    big_sectors.sector_bytes = 4096;
    FakeDrive no_drive = other(0xE7010001);
    no_drive.is_storage = false;
    FakeDrive stranger = other(0xE7010001);
    stranger.vendor_product ^= 1;
    FakeDrive empty = other(0xE7010001);
    empty.not_ready = 99;
    empty.sense = 0x023A00;
    start({small}, IOSRT_DRIVE_OTHER, 1, small.last_sector);
    start({changed_one}, IOSRT_DRIVE_OTHER, 2, as_seen(changed_one).first_sector.words);
    start({big_sectors}, IOSRT_DRIVE_SECTOR_BYTES, 0, 4096);
    start({no_drive}, IOSRT_DRIVE_NO_STORAGE, 0, no_drive.id);
    EXPECT_TRUE(start({stranger}, IOSRT_DRIVE_MISSING, 0, 1) <= 5000000);
    EXPECT_TRUE(start({}, IOSRT_DRIVE_MISSING, 0, 0) <= 5000000);
    // A slot for cards with none in it answers at once.
    EXPECT_TRUE(start({empty}, IOSRT_DRIVE_NOT_READY, IOSRT_DRIVE_REFUSED, 0x023A00) == 0);
    // Whichever comes first, the right one is taken, and its sectors are read.
    for (const FakeDrive& wrong : {small, changed_one, big_sectors, no_drive, stranger})
        for (const bool first : {true, false}) {
            Piece p(changed());
            p.usb.drives = first ? std::vector<FakeDrive>{wanted, wrong} : std::vector<FakeDrive>{wrong, wanted};
            EXPECT_EQ(start_drive(p, as_seen(wanted)), 0u);
            check_usb_sum(p, wanted, 4000, 70, __LINE__);
        }
    // Two that are the same in all of it.
    start({wanted, other(0xE7010001)}, IOSRT_DRIVE_SEVERAL, 0, 2);
    // One that can't be looked at might be the same.
    FakeDrive silent = other(0xE7010001);
    silent.deaf = true;
    start({wanted, silent}, IOSRT_DRIVE_DESCRIPTORS, IOSRT_DRIVE_TIMED_OUT, 0x100);
    empty.sense = 0x023A00;
    start({wanted, empty}, IOSRT_DRIVE_NOT_READY, IOSRT_DRIVE_REFUSED, 0x023A00);

    // Another logical unit, configuration, alternate setting and endpoints.
    FakeDrive odd = wanted;
    odd.lun = 3;
    odd.configuration = 2;
    odd.chosen = 1;
    odd.alternates = 2;
    odd.storage_alternate = 1;
    odd.in = 0x8A;
    odd.out = 0x0B;
    Piece p(changed());
    p.usb.drives = {odd};
    EXPECT_EQ(start_first(p), 0u);
    CHECK_USB(p, 77, 40);
    // Its alternate settings are not numbered from 0: the one that is set is the one
    // whose endpoints are used.
    for (u32 storage = 0; storage < 2; ++storage) {
        FakeDrive renumbered = odd;
        renumbered.first_alternate = 1;
        renumbered.storage_alternate = storage;
        Piece q(changed());
        q.usb.drives = {renumbered};
        EXPECT_EQ(start_first(q), 0u);
        CHECK_USB(q, 77, 40);
    }

    // What is no request.
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    EXPECT_EQ(start_drive(p, as_seen(odd), 16), kBadRequest);
    iosrt_drive bad = as_seen(odd);
    bad.lun = 8;
    EXPECT_EQ(start_drive(p, bad), kBadRequest);
    bad = as_seen(odd);
    bad.last_sector = 0;
    EXPECT_EQ(start_drive(p, bad), kBadRequest);
    EXPECT_EQ(p.now(IOSRT_DRIVE_START), kBadRequest);
}

// IOS's side of it: slow to find the drive, of another version, or silent.
void test_usb_device() {
    Piece p(changed());
    FakeUsb& usb = p.usb;
    usb.drives = {FakeDrive()};
    usb.empty_lists = 3;
    EXPECT_EQ(start_first(p), 0u);
    EXPECT_TRUE(usb.opens == 4 && usb.closes == 3 && usb.shutdowns == 0);
    EXPECT_EQ(p.waited_us, std::uint64_t{1500000});
    CHECK_USB(p, 9, 2);
    // A close that fails is tried again, and no stop says 0 before it went well.
    usb.refused_closes = 2;
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), kUsbError);
        EXPECT_USB_ERROR(p, IOSRT_DRIVE_CLOSE, -4);
    }
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    usb.version = 0x00040001;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_VERSION, 0);
    EXPECT_FALSE(usb.handle_open);
    usb.version = 0x00050001;
    usb.open_answer = static_cast<u32>(-6);
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_OPEN, -6);
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    // An open that is answered when nobody waits any more: the handle is closed.
    usb.open_answer = FakeUsb::kHandle;
    usb.open_is_silent = true;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_OPEN, IOSRT_DRIVE_STUCK);
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), kUsbError);
    EXPECT_EQ(p.now(IOSRT_CARD_START), kBadRequest);
    usb.open_is_silent = false;
    usb.handle_open = true;
    usb.answer_owed(FakeUsb::kHandle);
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    EXPECT_FALSE(usb.handle_open);
    EXPECT_EQ(start_first(p), 0u);
    CHECK_USB(p, 9, 2);
    EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
    // A list that never comes: called off with IOS's own request for that.
    usb.list_is_silent = true;
    const std::uint64_t before = p.waited_us;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_LIST, IOSRT_DRIVE_TIMED_OUT);
    EXPECT_EQ(usb.shutdowns, 10);
    EXPECT_TRUE(p.waited_us - before <= 30000000);
    EXPECT_FALSE(usb.handle_open);
    // No timer, or no queue for it, means no limit, so nothing is asked at all.
    for (const u32 call : {0x11u, 0x0Au}) {
        Piece q(changed());
        q.usb.drives = {FakeDrive()};
        EXPECT_EQ(q.now(IOSRT_ASK_MAGIC), IOSRT_MAGIC);  // it has its own queue by then
        q.refused_call = call;
        EXPECT_EQ(start_first(q), kUsbError);
        q.refused_call = 0;
        EXPECT_USB_ERROR(q, IOSRT_DRIVE_OPEN, IOSRT_DRIVE_NO_TIMER);
        EXPECT_EQ(q.usb.opens, 0);
        EXPECT_EQ(start_first(q), 0u);
    }
}

// Each thing that can go wrong, at each of the four transfers of a read of 64
// sectors: once, which nobody notices, and again and again.
void test_usb_faults() {
    const FakeUsb::Fault faults[] = {FakeUsb::Stall, FakeUsb::Short, FakeUsb::Silent, FakeUsb::Tag, FakeUsb::Mark,
                                     FakeUsb::Residue, FakeUsb::Phase, FakeUsb::Extra};
    for (const FakeUsb::Fault fault : faults)
        for (int at = 0; at < 4; ++at)
            for (const bool again : {false, true}) {
                const bool of_status = fault == FakeUsb::Tag || fault == FakeUsb::Mark || fault == FakeUsb::Residue ||
                                       fault == FakeUsb::Phase;
                if ((of_status && at != 3) || (fault == FakeUsb::Extra && at == 0)) continue;
                Piece p(changed());
                FakeUsb& usb = p.usb;
                usb.drives = {FakeDrive()};
                EXPECT_EQ(start_first(p), 0u);
                usb.fault = fault;
                usb.fault_at = at;
                const std::uint64_t before = p.waited_us;
                if (!again) {
                    CHECK_USB(p, 5000, 64);
                    EXPECT_EQ(usb.resets, 1);
                    EXPECT_EQ(p.state().drive.read_errors, 0u);
                } else {
                    usb.fault_times = -1;
                    usb.fault_from = at;
                    EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
                    const iosrt_drive_state state = p.state().drive;
                    EXPECT_EQ(state.error, static_cast<u32>(IOSRT_DRIVE_READ));
                    EXPECT_EQ(state.detail, 5000u);
                    EXPECT_EQ(state.answer, fault == FakeUsb::Stall ? kUsbStall
                                            : fault == FakeUsb::Silent ? static_cast<std::int32_t>(IOSRT_DRIVE_TIMED_OUT)
                                            : fault == FakeUsb::Short || fault == FakeUsb::Residue
                                                ? static_cast<std::int32_t>(IOSRT_DRIVE_SHORT)
                                                : static_cast<std::int32_t>(IOSRT_DRIVE_BAD_ANSWER));
                    // An error of IOS's is tried three times, and none of that waits.
                    if (fault == FakeUsb::Stall) EXPECT_TRUE(usb.resets <= 7 && p.waited_us - before <= 1000000);
                    else EXPECT_EQ(usb.resets, 1);
                    usb.fault = FakeUsb::None;
                }
                EXPECT_TRUE(p.waited_us - before <= 21000000);
                EXPECT_TRUE(usb.owed.empty());
                // The next one starts with a reset if it has to, and is right.
                CHECK_USB(p, 6000, 64);
                EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
            }

    // Less than asked for, from a drive that says it sent all.
    {
        Piece p(changed());
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        p.usb.drives[0].says_all_sent = true;
        p.usb.fault = FakeUsb::Short;
        p.usb.fault_at = p.usb.fault_from = 1;
        p.usb.fault_times = -1;
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
        EXPECT_EQ(p.state().drive.answer, static_cast<std::int32_t>(IOSRT_DRIVE_SHORT));
    }

    // The drive says why it did not read: some of that passes.
    const struct {
        u32 sense;
        bool passes;
    } reasons[] = {{0x062900, true}, {0x020401, true}, {0x0B0000, true}, {0x031100, false}, {0x052100, false}, {0x044400, false}};
    for (const auto& reason : reasons) {
        Piece p(changed());
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        p.usb.fault = FakeUsb::Refuse;
        p.usb.refuse_sense = reason.sense;
        if (reason.passes) CHECK_USB(p, 5000, 64);
        else {
            const int before = p.usb.bulks;
            EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
            // The read's three transfers, with the refused data cleared, and three for the reason.
            EXPECT_EQ(p.usb.bulks - before, 6);
        }
        const iosrt_drive_state state = p.state().drive;
        EXPECT_EQ(state.sense, reason.sense);
        EXPECT_EQ(state.answer, IOSRT_DRIVE_REFUSED);
        EXPECT_EQ(p.usb.resets, 0);
        CHECK_USB(p, 5000, 64);
    }
    // One that has to wake up, whichever way it says so.
    for (const auto refuses : {FakeDrive::Cancelled, FakeDrive::NeedsReset, FakeDrive::Empty}) {
        Piece p(changed());
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        p.usb.drives[0].refuses = refuses;
        p.usb.drives[0].sense = 0x020401;
        p.usb.drives[0].not_ready = 9;
        CHECK_USB(p, 5000, 64);
        EXPECT_EQ(p.usb.resets, refuses == FakeDrive::NeedsReset ? 2 : 0);
        EXPECT_EQ(p.state().drive.timeouts, 0u);
        p.usb.drives[0].not_ready = 99;
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
        EXPECT_TRUE(p.waited_us <= 25000000);
    }
}

// A drive that waits for START STOP UNIT gets that one command, once in a read, and
// then as long as any other to get ready.
void test_usb_wakes() {
    constexpr u32 kWake[3] = IOSRT_WAKE_DRIVE;
    EXPECT_TRUE(kWake[0] == 0x1B010000 && kWake[1] == 0x01000000 && kWake[2] == 0);
    const auto started = [](Piece& p) {
        p.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
    };
    for (const int turns : {0, 9}) {
        Piece p(changed());
        started(p);
        for (u32 times = 1; times <= 2; ++times) {  // it may go to sleep again
            p.usb.drives[0].stopped = true;
            p.usb.drives[0].turns_after = turns;
            CHECK_USB(p, 5000, 64);
            EXPECT_EQ(p.usb.commands[0x1B], times);
            EXPECT_EQ(p.state().drive.wakes, times);
        }
        EXPECT_EQ(p.usb.resets, 0);
        CHECK_USB(p, 6000, 64);
        EXPECT_EQ(p.usb.commands[0x1B], 2u);
    }
    // It takes too long, rejects the command, never answers it, or refuses to read
    // whatever it was told.
    for (const int way : {0, 1, 2, 3}) {
        Piece p(changed());
        started(p);
        FakeDrive& drive = p.usb.drives[0];
        drive.stopped = true;
        drive.turns_after = way == 3 ? 0 : 99;
        drive.rejects_start = way == 1;
        drive.start_is_silent = way == 2;
        drive.only_reads_wait = way == 3;
        const std::uint64_t before = p.waited_us;
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
        EXPECT_EQ(p.usb.commands[0x1B], 1u);
        // Silence is waited for once.
        EXPECT_TRUE(p.waited_us - before <= (way == 2 ? 11000000 : 11500000));
        drive = FakeDrive();
        CHECK_USB(p, 5000, 64);
    }
    // Any other reason: never.
    for (const u32 sense : {0x020400u, 0x020401u, 0x020403u, 0x023A00u, 0x062900u, 0x062A02u, 0x010402u, 0x052402u}) {
        Piece p(changed());
        started(p);
        p.usb.drives[0].sense = sense;
        p.usb.drives[0].not_ready = 30;
        p.now(IOSRT_DRIVE_SUM, 5000, 64);
        EXPECT_EQ(p.usb.commands[0x1B], 0u);
        EXPECT_EQ(p.state().drive.wakes, 0u);
    }
    // Nor for a short answer, whose missing end is still that of an older one.
    for (const u32 bytes : {8u, 12u, 13u}) {
        Piece p(changed());
        p.usb.drives = {FakeDrive()};
        FakeDrive& drive = p.usb.drives[0];
        drive.sense = IOSRT_WAITS_TO_START;
        drive.not_ready = 2;
        EXPECT_EQ(start_first(p), 0u);
        drive.sense = 0x020401;
        drive.sense_bytes = bytes;
        drive.not_ready = 2;
        CHECK_USB(p, 5000, 64);
        EXPECT_EQ(p.usb.commands[0x1B], 0u);
        EXPECT_EQ(p.state().drive.sense, 0x020000u);
    }
    // Nor at the start, when RiftWii has only just read the drive.
    Piece p(changed());
    p.usb.drives = {FakeDrive()};
    p.usb.drives[0].stopped = true;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_NOT_READY, IOSRT_DRIVE_REFUSED);
    EXPECT_EQ(p.usb.commands[0x1B], 0u);
    // Nor for the sector that shows which drive it is: it may be another one.
    p.usb.drives[0].only_reads_wait = true;
    EXPECT_EQ(start_first(p), kUsbError);
    EXPECT_USB_ERROR(p, IOSRT_DRIVE_READ, IOSRT_DRIVE_REFUSED);
    EXPECT_TRUE(p.usb.commands[0x28] != 0 && p.usb.commands[0x1B] == 0 && p.state().drive.wakes == 0);
}

// A stalled status is cleared and asked for once more, without a reset.
void test_usb_stalled_status() {
    Piece p(changed());
    p.usb.drives = {FakeDrive()};
    EXPECT_EQ(start_first(p), 0u);
    p.usb.fault = FakeUsb::StatusOnce;
    p.usb.fault_at = 3;
    CHECK_USB(p, 5000, 64);
    EXPECT_EQ(p.usb.resets, 0);
    EXPECT_EQ(p.state().drive.read_errors, 0u);
}

// Unplugged at any moment: an error soon, no waiting, and the handle can go.
void test_usb_unplugged() {
    for (int at = 0; at < 15; ++at) {
        Piece p(changed());
        FakeUsb& usb = p.usb;
        usb.drives = {FakeDrive()};
        usb.fault = FakeUsb::Unplug;
        usb.fault_at = at;
        const bool started = start_first(p) == 0;
        EXPECT_EQ(started, at >= 8);  // two for TEST UNIT READY, three and three for the others
        if (started) EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 200), kUsbError);
        const iosrt_drive_state state = p.state().drive;
        EXPECT_TRUE(state.answer == kUsbGone && state.stuck == 0);
        EXPECT_TRUE(p.waited_us <= 200000);
        for (int i = 0; started && i < 3; ++i) EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 1, 1), kUsbError);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_FALSE(usb.handle_open);
        // Back again, it is found again.
        usb.fault = FakeUsb::None;
        usb.drives[0] = FakeDrive();
        EXPECT_EQ(start_first(p), 0u);
        CHECK_USB(p, 3, 3);
    }
}

// A request IOS neither answers nor calls off: it may still write to the room, so
// nothing else does, and nobody is told that the drive is free.
void test_usb_lost_request() {
    for (const int at : {0, 1, 3}) {
        Piece p(changed());
        FakeUsb& usb = p.usb;
        usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(p), 0u);
        usb.fault = FakeUsb::Lost;
        usb.fault_at = at;
        EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
        EXPECT_USB_ERROR(p, IOSRT_DRIVE_READ, IOSRT_DRIVE_STUCK);
        EXPECT_EQ(p.state().drive.stuck, 1u);
        EXPECT_EQ(usb.owed.size(), std::size_t{1});
        const int bulks = usb.bulks;
        for (int i = 0; i < 2; ++i) {
            EXPECT_EQ(p.now(IOSRT_DRIVE_SUM, 5000, 64), kUsbError);
            EXPECT_EQ(p.now(IOSRT_CARD_START), kBadRequest);
            EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), kUsbError);
            EXPECT_USB_ERROR(p, IOSRT_DRIVE_CLOSE, IOSRT_DRIVE_STUCK);
            EXPECT_EQ(start_first(p), kUsbError);
        }
        EXPECT_TRUE(usb.bulks == bulks && usb.handle_open);
        // It is answered after all.
        usb.answer_owed();
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_FALSE(usb.handle_open);
        usb.fault = FakeUsb::None;
        usb.drives[0] = FakeDrive();
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        EXPECT_EQ(start_first(p), 0u);
        CHECK_USB(p, 3, 3);
    }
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
    EXPECT_TRUE(p.state().shared.registered == 0 && p.state().shared_drive.registered == 0);
}

// Everything that leaves the disc drive's program word for word as it was.
void test_left_alone(const ios_disc::Build& build, const ios_disc::Build& other) {
    const IosDiscModule disc = made_up_disc(build);
    const struct {
        bool put_detours;
        u32 at, value;  // changed in memory first
        u32 header;
        u32 detour, odd;
    } cases[] = {
        {false, 0x13000000, 0, kHeader, IOSRT_ONLY_LOOKED, 0},
        {true, ios_disc::kMarkAt, 0x20207DB8, kHeader, IOSRT_OTHER_BUILD, 0},
        {true, ios_disc::kMarkAt, other.mark, kHeader, IOSRT_OTHER_BUILD, 0},
        {false, ios_disc::kMarkAt, other.mark, kHeader, IOSRT_OTHER_BUILD, 0},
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
        p.load_disc_program(build);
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

Bytes disc_list(const D2xFragmentList& map, u32 device = IOSRT_ON_CARD) {
    Bytes out(ios_piece::kDiscListBytes);
    std::size_t bytes = 0;
    std::string error;
    EXPECT_TRUE(put_ios_disc_list(map, device, out.data(), out.size(), bytes, error));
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
    explicit Game(const IosDiscModule& disc = made_up_disc(), const ios_disc::Build& build = kWiiBuild)
        : Piece(changed(disc_options(disc, true))) {
        load_disc_program(build);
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
    // The game's image on the first USB drive in place of the card.
    void start_on_drive() {
        usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(*this), 0u);
        EXPECT_EQ(set_disc(*this, disc_list(kMap, IOSRT_ON_DRIVE)), 0u);
        on_drive = true;
    }
    bool on_drive = false;
    u32 image_word(u32 word) const {
        if (!on_drive) return word_on_disc(word);
        for (const D2xFragment& piece : kPiecesOnCard)
            if (word / 128 >= piece.offset && word / 128 - piece.offset < piece.count)
                return usb.drives[0].word(piece.sector + word / 128 - piece.offset, word % 128);
        return 0;
    }
    // Both what the program's own cache has and what is in memory.
    void check_read(u32 out, u32 bytes, u32 word) {
        arm.memory[out - 4] = arm.memory[out + bytes] = 0x77777777;
        EXPECT_EQ(command(0xA8, bytes, word, out, bytes), 0u);
        u32 wrong = 0;
        for (u32 i = 0; i < bytes; i += 4)
            if (arm.memory[out + i] != image_word(word + i / 4) || arm.seen(out + i) != arm.memory[out + i]) ++wrong;
        EXPECT_EQ(wrong, 0u);
        EXPECT_TRUE(arm.memory[out - 4] == 0x77777777 && arm.memory[out + bytes] == 0x77777777);
    }
};
constexpr u32 kDriveError = 0xA000;

// The USB drive for others, as d2x's clients ask for it.
struct SharedDrive : Game {
    static constexpr u32 kTo = 0x10400000, kUnknown = static_cast<u32>(IOSRT_UNKNOWN_REQUEST);
    static constexpr u32 request(u32 number) { return IOSRT_SHARED_DRIVE_REQUEST + number; }
    u32 open_drive() {
        arm.memory[0x134F0000] = 0x2F646576;  // "/dev/usb2"
        arm.memory[0x134F0004] = 0x2F757362;
        arm.memory[0x134F0008] = 0x32000000;
        ask(1, 0x134F0000);
        run();
        EXPECT_FALSE(arm.failed);
        return replies.back().second;
    }
    u32 drive_vectors(const Vectors& vectors, u32 ins = 2, u32 outs = 1, u32 number = IOSRT_SHARED_DRIVE_READ) {
        for (u32 i = 0; i < vectors.size(); ++i) {
            arm.memory[kVectorsAt + i * 8] = vectors[i].first;
            arm.memory[kVectorsAt + i * 8 + 4] = vectors[i].second;
        }
        return shared(request(number), ins, outs, kVectorsAt, 2);
    }
    u32 drive_read(u32 sector, u32 count, u32 to = kTo) {
        arm.memory[kWordsAt] = sector;
        arm.memory[kWordsAt + 4] = count;
        return drive_vectors({{kWordsAt, 4}, {kWordsAt + 4, 4}, {to, count * 512}});
    }
    // In memory, where the other processor looks, and nothing beside it.
    void check_drive(u32 sector, u32 count, u32 to, int line) {
        const u32 past = to + count * 512;
        arm.memory[to - 4] = arm.memory[past] = 0x600D600D;
        for (u32 i = 0; i < count * 128; ++i) arm.memory[to + i * 4] = 0xBADBAD00;
        for (u32 i = 0; i < count * 128; i += 8) arm.seen(to + i * 4);  // the cache may have it from before
        const u32 answer = drive_read(sector, count, to);
        bool right = answer == 0 && arm.memory[to - 4] == 0x600D600D && arm.memory[past] == 0x600D600D;
        for (u32 i = 0; i < count * 128; ++i)
            right = right && arm.memory[to + i * 4] == usb.drives[0].word(sector + i / 128, i % 128);
        if (right) return;
        std::cerr << "FAILED: the shared drive's sectors, asked for at line " << line << std::endl;
        ++g_failures;
    }
    // Not one command that is not for reading, whatever was asked of it.
    // IOS's answers through the processor's cache or around it, and no data cache at all.
    enum Way { Around, Through, NoCache };
    static constexpr Way kWays[] = {Around, Through, NoCache};
    void set_way(Way way) {
        usb.by_processor = way == Through;
        if (way != NoCache) return;
        arm.no_data_cache();
        slot.answers_in_cache = false;
    }
    void only_read() {
        for (const auto& [command, times] : usb.commands)
            EXPECT_TRUE(times != 0 && (command == 0 || command == 3 || command == 0x25 || command == 0x28));
    }
};
#define CHECK_SHARED_DRIVE(p, sector, count, to) (p).check_drive(sector, count, to, __LINE__)

void test_shared_drive() {
    for (const SharedDrive::Way way : SharedDrive::kWays) {
        SharedDrive p;
        p.set_way(way);
        FakeDrive drive;
        drive.last_sector = 0xE8E088AF;
        p.usb.drives = {drive};
        const u32 to = SharedDrive::kTo;
        // Not there without a drive, and it never starts one.
        EXPECT_EQ(p.open_drive(), kUsbError);
        const auto capacity = [&] {
            p.arm.seen(Piece::kWordsAt);
            p.arm.memory[Piece::kWordsAt] = 0;
            p.arm.memory[Piece::kWordsAt + 4] = 77;  // of the same cache line
            return p.drive_vectors({{Piece::kWordsAt, 4}}, 0, 1, IOSRT_SHARED_DRIVE_CAPACITY);
        };
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_INIT), 0, 0, 0, 2), kUsbError);
        EXPECT_EQ(capacity(), kUsbError);
        EXPECT_EQ(p.drive_read(5, 1), kUsbError);
        EXPECT_EQ(p.usb.opens, 0);
        EXPECT_EQ(start_first(p), 0u);
        EXPECT_EQ(p.open_drive(), 2u);
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_INIT), 0, 0, 0, 2), 0u);
        EXPECT_EQ(capacity(), drive.last_sector + 1);
        EXPECT_EQ(p.arm.memory[Piece::kWordsAt], 512u);
        EXPECT_EQ(p.arm.memory[Piece::kWordsAt + 4], 77u);
        CHECK_SHARED_DRIVE(p, 0, 1, to);
        CHECK_SHARED_DRIVE(p, 5, 64, to);
        CHECK_SHARED_DRIVE(p, 0x12345, 33, 0x00700000);
        CHECK_SHARED_DRIVE(p, drive.last_sector - 15, 16, 0x01800000 - 17 * 512);
        CHECK_SHARED_DRIVE(p, drive.last_sector, 1, 0x13600000 - 1024);
        CHECK_SHARED_DRIVE(p, 9, 2, to);  // over what was there before
        // Sectors that it does not have: nothing of them is read.
        const int before = p.usb.sector_reads;
        EXPECT_EQ(p.drive_read(drive.last_sector, 2), kUsbError);
        EXPECT_EQ(p.drive_read(0xFFFFFFFF, 1), kUsbError);
        EXPECT_EQ(p.drive_read(drive.last_sector - 39, 41), kUsbError);  // most of them it has
        // A write never gets to the drive, nor does d2x's choosing of a port, or a request
        // that is another device's.
        p.arm.memory[Piece::kWordsAt] = 5;
        p.arm.memory[Piece::kWordsAt + 4] = 1;
        const Piece::Vectors one = {{Piece::kWordsAt, 4}, {Piece::kWordsAt + 4, 4}, {to, 512}};
        const int bulks = p.usb.bulks;
        EXPECT_EQ(p.drive_vectors(one, 3, 0, IOSRT_SHARED_DRIVE_WRITE), static_cast<u32>(IOSRT_READ_ONLY));
        EXPECT_EQ(p.drive_vectors(one, 2, 1, IOSRT_SHARED_DRIVE_WRITE), static_cast<u32>(IOSRT_READ_ONLY));
        const u32 unknown = SharedDrive::kUnknown;
        for (const u32 number : {0u, 5u, 6u, 0x10u, 0x80u, 0x83u}) EXPECT_EQ(p.drive_vectors(one, 1, 0, number), unknown);
        EXPECT_EQ(p.shared(IOSRT_SHARED_READ, 2, 1, Piece::kVectorsAt, 2), unknown);
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_READ), 2, 1, Piece::kVectorsAt, 1), unknown);
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_READ), 2, 1, Piece::kVectorsAt, 0), unknown);
        EXPECT_EQ(p.shared(IOSRT_DRIVE_STOP, 0, 0, 0, 2, 6), unknown);
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_READ), 2, 1, Piece::kVectorsAt, 2, 4), unknown);
        EXPECT_TRUE(p.usb.sector_reads == before && p.usb.bulks == bulks);
        // A close leaves the drive as it is.
        EXPECT_EQ(p.shared(0, 0, 0, 0, 2, 2), 0u);
        EXPECT_TRUE(p.usb.handle_open);
        CHECK_SHARED_DRIVE(p, 70, 3, to);
        const iosrt_shared_state state = p.state().shared_drive;
        EXPECT_TRUE(state.registered == 1 && state.opens == 1);
        EXPECT_EQ(state.reads, 1u + 7 + 3);
        EXPECT_EQ(state.sectors, 1u + 64 + 33 + 16 + 1 + 2 + 3);
        EXPECT_TRUE(state.failed == 4 && state.writes == 2 && state.bad_requests == 7);
        // The card stays another thing, and neither is in the other's way.
        EXPECT_EQ(p.now(IOSRT_CARD_START), 0u);
        check_shared(p, 5, 9, 0x00700000);
        CHECK_SHARED_DRIVE(p, 5, 9, to);
        check_sum(p, 5, 3);
        EXPECT_EQ(p.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_EQ(p.drive_read(5, 1), kUsbError);
        EXPECT_EQ(p.open_drive(), kUsbError);
        check_shared(p, 6, 1, 0x00700000);
        p.only_read();
    }
}

void test_shared_drive_bad_requests() {
    SharedDrive p;
    p.usb.drives = {FakeDrive()};
    EXPECT_EQ(start_first(p), 0u);
    const u32 words = Piece::kWordsAt, to = SharedDrive::kTo;
    p.arm.memory[words] = 5;
    p.arm.memory[words + 4] = 1;
    p.arm.memory[words + 8] = 0;
    p.arm.memory[words + 12] = 65;        // one more than there may be
    p.arm.memory[words + 16] = 0x800000;  // * 512 is 0 again
    p.arm.memory[words + 20] = 2;
    const std::pair<u32, u32> sector{words, 4}, count{words + 4, 4}, good{to, 512};
    const int bulks = p.usb.bulks;
    const Piece::Vectors bad[] = {
        {{words, 8}, count, good},
        {{0, 4}, count, good},
        {{words + 2, 4}, count, good},
        {{0x13700000, 4}, count, good},
        {sector, {0x138F0000, 4}, good},
        {sector, {words + 8, 4}, good},
        {sector, {words + 12, 4}, {to, 65 * 512}},
        {sector, {words + 16, 4}, good},
        {sector, count, {to, 511}},
        {sector, {words + 20, 4}, {to, 512}},
        {sector, count, {0, 512}},
        {sector, count, {to + 16, 512}},
        {sector, count, {0x01800000, 512}},
        {sector, {words + 20, 4}, {0x13600000 - 512, 1024}},
        {sector, count, {0x13700000, 512}},
        {sector, count, {0x20200000, 512}},
        {sector, {words + 20, 4}, {0xFFFFFE00, 1024}},
    };
    for (const Piece::Vectors& vectors : bad) EXPECT_EQ(p.drive_vectors(vectors), kBadRequest);
    EXPECT_EQ(p.drive_vectors({sector, count, good}, 1, 1), kBadRequest);
    EXPECT_EQ(p.drive_vectors({sector, count, good}, 3, 0), kBadRequest);
    for (const u32 at : {0u, Piece::kVectorsAt + 2, 0x13700000u, 0x13600000u - 16})
        EXPECT_EQ(p.shared(p.request(IOSRT_SHARED_DRIVE_READ), 2, 1, at, 2), kBadRequest);
    const Piece::Vectors no_word[] = {{{0, 4}}, {{words, 8}}, {{words + 2, 4}}, {{0x13700000, 4}}, {{0x01800000, 4}}};
    for (const Piece::Vectors& vectors : no_word)
        EXPECT_EQ(p.drive_vectors(vectors, 0, 1, IOSRT_SHARED_DRIVE_CAPACITY), kBadRequest);
    EXPECT_EQ(p.drive_vectors({{words, 4}}, 1, 0, IOSRT_SHARED_DRIVE_CAPACITY), kBadRequest);
    EXPECT_EQ(p.usb.bulks, bulks);
    EXPECT_EQ(p.state().shared_drive.bad_requests, std::size(bad) + 2 + 4 + std::size(no_word) + 1);
    CHECK_SHARED_DRIVE(p, 5, 1, to);
    p.only_read();
}

// Packs beside a game on the same drive, and an RVZ on the drive beside its headers on
// the card.
void test_shared_drive_beside_game() {
    for (const SharedDrive::Way way : SharedDrive::kWays) {
        SharedDrive p;
        p.set_way(way);
        p.start_on_drive();
        for (u32 i = 0; i < 6; ++i) {
            p.check_read(0x00400000 + i * 0x20000, 0x8000, 90 * 128 + i);
            CHECK_SHARED_DRIVE(p, 3000 + i * 64, 1 + i * 12, SharedDrive::kTo);
        }
        // Between the answer to a read of the game's and the copy its thread makes of it.
        p.between = [&p] { EXPECT_EQ(p.drive_read(3000, 64, 0x00F00000), 0u); };
        p.check_read(0x00400000, 0x8000, 90 * 128);
        p.between = nullptr;
        EXPECT_EQ(p.state().disc.failed, 0u);
        p.only_read();

        SharedDrive rvz;
        rvz.set_way(way);
        rvz.usb.drives = {FakeDrive()};
        EXPECT_EQ(start_first(rvz), 0u);
        rvz.start();
        for (u32 i = 0; i < 4; ++i) {
            rvz.check_read(0x00400000 + i * 0x20000, 0x4000, 90 * 128 + i);
            CHECK_SHARED_DRIVE(rvz, 7000 + i, 64, SharedDrive::kTo);
            check_shared(rvz, 40 + i, 3, 0x00700000);
        }
        rvz.between = [&rvz] { EXPECT_EQ(rvz.drive_read(3000, 64, 0x00F00000), 0u); };
        rvz.check_read(0x00400000, 0x8000, 90 * 128);
        rvz.between = nullptr;
        EXPECT_EQ(rvz.now(IOSRT_DISC_CLEAR), 0u);
        EXPECT_EQ(rvz.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_EQ(rvz.now(IOSRT_CARD_STOP), 0u);
        EXPECT_TRUE(!rvz.usb.handle_open && rvz.slot.opens == rvz.slot.closes);
        rvz.only_read();
    }
}

// What the drive does wrong is an error for who asked, and never reaches their memory.
void test_shared_drive_faults() {
    const u32 to = SharedDrive::kTo;
    SharedDrive p;
    p.start_on_drive();
    // One that a second try makes good.
    p.usb.fault = FakeUsb::Stall;
    p.usb.fault_at = 1;
    CHECK_SHARED_DRIVE(p, 100, 40, to);
    EXPECT_EQ(p.state().drive.resets, 1u);
    // Unplugged.
    p.usb.fault = FakeUsb::Unplug;
    p.usb.fault_at = 0;
    p.usb.fault_times = 1;
    p.arm.memory[to] = 0x11111111;
    EXPECT_EQ(p.drive_read(100, 1), kUsbError);
    EXPECT_EQ(p.arm.memory[to], 0x11111111u);
    EXPECT_EQ(p.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(p.state().shared_drive.failed, 1u);

    // IOS keeps a request for good, and answers it with what the drive had long after:
    // that may only ever land in the piece's own memory (FakeUsb::check_room), and until
    // then nobody gets anything more from the drive.
    SharedDrive lost;
    lost.start_on_drive();
    lost.usb.fault = FakeUsb::Lost;
    lost.usb.fault_at = 1;
    lost.arm.memory[to] = 0x11111111;
    EXPECT_EQ(lost.drive_read(100, 1), kUsbError);
    EXPECT_EQ(lost.state().drive.stuck, 1u);
    EXPECT_TRUE(lost.usb.owed.size() == 1 && lost.usb.owed[0].data >= ios_piece::kAddress + kPieceFileBytes);
    EXPECT_EQ(lost.drive_read(200, 1), kUsbError);
    EXPECT_EQ(lost.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(lost.arm.memory[to], 0x11111111u);
    lost.usb.answer_owed();
    CHECK_SHARED_DRIVE(lost, 200, 20, to);
    lost.check_read(0x00400000, 0x200, 0);
    lost.only_read();
}

void test_disc_list() {
    const Bytes list = disc_list(kMap);
    const u32 expected[] = {kDiscSectors, 7, IOSRT_ON_CARD,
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
        EXPECT_FALSE(put_ios_disc_list(map, IOSRT_ON_CARD, out.data(), room, bytes, error));
        EXPECT_TRUE(error.find(reason) != std::string::npos);
        EXPECT_EQ(bytes, std::size_t{0});
    };
    refused({0, {{0, 7, 1}}}, "no Wii disc", out.size());
    refused({IOSRT_DISC_MOST_SECTORS + 1, {{0, 7, 1}}}, "no Wii disc", out.size());
    refused({100, {}}, "nothing in it", out.size());
    refused({100, {{0, 7, 0}}}, "damaged", out.size());
    refused({100, {{0, 7, 10}, {9, 50, 1}}}, "damaged", out.size());
    refused({100, {{10, 7, 10}, {0, 50, 1}}}, "damaged", out.size());
    refused({100, {{0, 7, 101}}}, "damaged", out.size());
    refused({100, {{100, 7, 1}}}, "damaged", out.size());
    refused({100, {{0, 0xFFFFFFFE, 3}}}, "damaged", out.size());
    refused({100, {{0, 0xFFFFFFFF, 1}}}, "damaged", out.size());  // the number that stands for a gap
    // The last sectors there can be.
    EXPECT_EQ(get32(disc_list({100, {{0, 0xFFFFFFFE, 2}}}), 16), 0xFFFFFFFEu);
    EXPECT_EQ(get32(disc_list(kMap, IOSRT_ON_DRIVE), 8), static_cast<u32>(IOSRT_ON_DRIVE));
    refused(kMap, "too many pieces: 7", 12 + 6 * 12);
    D2xFragmentList most{IOSRT_DISC_PIECES + 1, {}};
    for (u32 i = 0; i < IOSRT_DISC_PIECES; ++i) most.entries.push_back({i, 10 + i * 2, 1});
    refused(most, "too many pieces: 19001, at most 19000", out.size());
    most.size = IOSRT_DISC_PIECES;
    EXPECT_TRUE(put_ios_disc_list(most, IOSRT_ON_CARD, out.data(), out.size(), bytes, error));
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

// Who has the card or the drive after each way a hand-over can go.
template <class Turn>
void test_turn(u32 start, u32 stop, std::int32_t failed) {
    Turn turn;
    EXPECT_TRUE(turn.is_over());
    // The piece's device does not open: it was never told to take the card.
    turn.begin();
    EXPECT_TRUE(turn.is_over());
    // All goes well, or the piece refuses something in between.
    for (const std::int32_t set : {0, IOSRT_BAD_REQUEST, failed}) {
        turn.asked(start);
        EXPECT_FALSE(turn.is_over());
        turn.answered(0);
        EXPECT_FALSE(turn.is_over());
        turn.asked(IOSRT_DISC_SET);
        turn.answered(set);
        turn.asked(IOSRT_DISC_CLEAR);
        turn.answered(0);
        EXPECT_FALSE(turn.is_over());
        turn.asked(stop);
        EXPECT_FALSE(turn.is_over());
        turn.answered(0);
        EXPECT_TRUE(turn.is_over());
        turn.begin();
    }
    // A start that failed may have got as far as the card: a stop settles it.
    turn.asked(start);
    turn.answered(failed);
    EXPECT_FALSE(turn.is_over());
    turn.asked(stop);
    turn.answered(0);
    EXPECT_TRUE(turn.is_over());
    // A stop that failed, and the next one.
    turn.begin();
    turn.asked(start);
    turn.answered(0);
    turn.asked(stop);
    turn.answered(failed);
    EXPECT_FALSE(turn.is_over());
    turn.asked(stop);
    turn.answered(0);
    EXPECT_TRUE(turn.is_over());
    turn.begin();
    turn.asked(start);
    turn.answered(0);
    turn.no_device();  // another IOS runs
    EXPECT_TRUE(turn.is_over());
    // No answer in time, to whatever it was: the piece may still be at it.
    for (const u32 silent : {start, static_cast<u32>(IOSRT_DISC_SET), static_cast<u32>(IOSRT_ASK_STATE),
                             static_cast<u32>(IOSRT_DISC_CLEAR), stop}) {
        turn.begin();
        if (silent != start) {
            turn.asked(start);
            turn.answered(0);
        }
        turn.asked(silent);
        EXPECT_FALSE(turn.is_over());
    }
}
void test_turns() {
    test_turn<IosCardTurn>(IOSRT_CARD_START, IOSRT_CARD_STOP, IOSRT_CARD_ERROR);
    test_turn<IosDriveTurn>(IOSRT_DRIVE_START, IOSRT_DRIVE_STOP, IOSRT_DRIVE_ERROR);
    // Neither ends with the other's stop.
    IosDriveTurn drive;
    drive.asked(IOSRT_DRIVE_START);
    drive.answered(0);
    drive.asked(IOSRT_CARD_STOP);
    drive.answered(0);
    EXPECT_FALSE(drive.is_over());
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
                         with(3, 1),          with(5, 0),                           with(5, 99),
                         with(5, 101),        with(5, 0xFFFFFFFF),                  with(6, 99),
                         with(7, 0xFFFFFFFE), with(23, 3),
                         with(2, 0),          with(2, 3),                           with(2, IOSRT_ON_DRIVE)};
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

    // Without its detours.
    const IosDiscModule disc = made_up_disc();
    Piece plain(changed(disc_options(disc, false)));
    plain.load_disc_program();
    plain.module_loaded();
    EXPECT_EQ(plain.now(IOSRT_CARD_START), 0u);
    EXPECT_EQ(set_disc(plain, good), kBadRequest);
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

// The same game from a USB drive, with the card left alone.
void test_game_on_drive() {
    for (const bool by_processor : {false, true}) {
        Game g;
        g.usb.by_processor = by_processor;
        g.start_on_drive();
        g.check_read(0x00400000, 32, 0);
        g.check_read(0x10000040, 0x18000, 90 * 128);
        g.check_read(0x01000000, 0x2000, 990 * 128 + 127);
        g.check_read(0x00400020, 0x400, (kDiscSectors - 2) * 128);
        EXPECT_EQ(g.state().disc.failed, 0u);
        // The game's MEM2 ends where it does for a game on the card, whichever command
        // reads, and the drive is not asked for what can't go anywhere.
        g.check_read(0x135FFFC0, 0x40, 0);
        const int bulks = g.usb.bulks;
        u32 bad = g.state().disc.bad_places;
        for (const u32 out : {0x135FFFE0u, 0x13600000u, 0x13617FC0u, 0x13700000u})
            for (const u32 number : {0xA8u, 0x8Du, 0xD0u, 0xDAu, 0x70u}) {
                const u32 last = g.arm.memory[0x13600000], there = g.arm.memory[out];
                const bool by_sector = number == 0xD0;
                EXPECT_EQ(g.command(number, by_sector ? 1 : 0x40, 0, out, by_sector ? 0x800 : 0x40), kDriveError);
                EXPECT_TRUE(g.arm.memory[0x13600000] == last && g.arm.memory[out] == there);
                EXPECT_EQ(g.state().disc.bad_places, ++bad);
            }
        EXPECT_EQ(g.usb.bulks, bulks);
        // The drive is the game's meanwhile, and nobody starts it a second time.
        EXPECT_EQ(g.now(IOSRT_DRIVE_SUM, 5, 1), kBadRequest);
        EXPECT_EQ(g.now(IOSRT_DRIVE_STOP), kBadRequest);
        EXPECT_EQ(start_first(g), kBadRequest);
        EXPECT_EQ(g.slot.opens, 0);
        EXPECT_EQ(g.slot.reads, 0);
        EXPECT_EQ(g.now(IOSRT_DISC_CLEAR), 0u);
        EXPECT_EQ(g.now(IOSRT_DRIVE_STOP), 0u);
        EXPECT_FALSE(g.usb.handle_open);
    }
    // A list that goes past the drive's end, and one for the device not started.
    Game g;
    g.usb.drives = {FakeDrive()};
    g.usb.drives[0].last_sector = 100006;  // the piece with the highest sector ends at 100007
    EXPECT_EQ(start_first(g), 0u);
    EXPECT_EQ(set_disc(g, disc_list(kMap, IOSRT_ON_DRIVE)), kBadRequest);
    EXPECT_EQ(set_disc(g, disc_list(kMap, IOSRT_ON_CARD)), kBadRequest);
    EXPECT_EQ(g.state().disc.set, 0u);
    // With both started, a device that is neither.
    EXPECT_EQ(g.now(IOSRT_CARD_START), 0u);
    for (const u32 neither : {0u, 3u, 0xFFFFFFFFu}) EXPECT_EQ(set_disc(g, disc_list(kMap, neither)), kBadRequest);
    EXPECT_EQ(g.state().disc.set, 0u);
    // Asleep in the middle of the game, and it says so until it runs again: the same
    // read waits for it. One that takes too long is an error, and later reads work.
    Game asleep;
    asleep.start_on_drive();
    asleep.check_read(0x00400020, 0x200, 0);
    std::uint64_t before = asleep.waited_us;
    asleep.usb.drives[0].sense = 0x020401;  // becoming ready
    asleep.usb.drives[0].not_ready = 13;  // the read, and then one every half second
    asleep.check_read(0x00400020, 0x200, 0);
    EXPECT_TRUE(asleep.waited_us - before >= 5000000 && asleep.waited_us - before <= 7000000);
    EXPECT_EQ(asleep.state().disc.failed, 0u);
    EXPECT_EQ(asleep.state().drive.resets, 0u);
    before = asleep.waited_us;
    asleep.usb.drives[0].not_ready = 1000;
    EXPECT_EQ(asleep.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_TRUE(asleep.waited_us - before <= 11000000);
    asleep.usb.drives[0].not_ready = 0;
    asleep.check_read(0x00400020, 0x200, 0);
    // Unplugged: every read is an error.
    Game gone;
    gone.start_on_drive();
    gone.check_read(0x00400020, 0x200, 0);
    gone.usb.fault = FakeUsb::Unplug;
    gone.usb.fault_at = 0;
    for (int i = 0; i < 3; ++i) EXPECT_EQ(gone.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(gone.state().disc.last_answer, IOSRT_DRIVE_ERROR);
    // IOS keeps a request for good: it may write to the room at any time, so not
    // even the zeroes of a gap are given any more.
    Game lost;
    lost.start_on_drive();
    lost.usb.fault = FakeUsb::Lost;
    lost.usb.fault_at = 1;
    EXPECT_EQ(lost.command(0xA8, 0x200, 0, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(lost.state().drive.stuck, 1u);
    EXPECT_EQ(lost.command(0xA8, 0x200, 700 * 128, 0x00400000, 0x200), kDriveError);
    EXPECT_EQ(lost.now(IOSRT_DISC_CLEAR), 0u);
    EXPECT_EQ(set_disc(lost, disc_list(kMap, IOSRT_ON_DRIVE)), kBadRequest);
    EXPECT_EQ(lost.now(IOSRT_DRIVE_STOP), kUsbError);
    lost.usb.answer_owed();
    EXPECT_EQ(lost.now(IOSRT_DRIVE_STOP), 0u);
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
void test_game_commands(const ios_disc::Build& build, const ios_disc::Build& other) {
    Game g(made_up_disc(build), build);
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
    EXPECT_EQ(g.arm.seen(build.read_control_at & ~3u), 0u);
    g.slot.wii_sector = 5000;
    EXPECT_EQ(g.command(0x70, 0, 0, 0x00700000, 32), kHashAnswer);
    EXPECT_EQ(g.arm.seen(build.read_control_at & ~3u) >> 24, 1u);
    EXPECT_EQ(g.arm.seen(other.read_control_at & ~3u), 0u);
    g.arm.put(build.read_control_at & ~3u, 0x01010000);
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

    // A hold left over from a stop that failed refuses the next launch, whichever device that needs.
    EXPECT_TRUE(ios_piece_held_problem(false, false).empty());
    const std::string card = ios_piece_held_problem(true, false), drive = ios_piece_held_problem(false, true),
                      both = ios_piece_held_problem(true, true);
    EXPECT_TRUE(card.find("the card from before") != std::string::npos);
    EXPECT_TRUE(drive.find("the USB drive from before") != std::string::npos);
    EXPECT_TRUE(both.find("the card and the USB drive from before") != std::string::npos);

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
    test_left_alone(kWiiBuild, kWiiUBuild);
    test_left_alone(kWiiUBuild, kWiiBuild);
    test_card();
    test_card_ranges();
    test_card_failures();
    test_card_close_fails();
    test_usb_drive();
    test_usb_which_drive();
    test_usb_device();
    test_usb_faults();
    test_usb_wakes();
    test_usb_stalled_status();
    test_usb_unplugged();
    test_usb_lost_request();
    test_card_reopen_fails();
    test_shared_card();
    test_shared_card_bad_requests();
    test_no_shared_device();
    test_shared_drive();
    test_shared_drive_bad_requests();
    test_shared_drive_beside_game();
    test_shared_drive_faults();
    test_disc_list();
    test_bad_lists();
    test_game_reads();
    test_game_on_drive();
    test_game_errors();
    test_second_image();
    test_turns();
    test_game_commands(kWiiBuild, kWiiUBuild);
    test_game_commands(kWiiUBuild, kWiiBuild);
    test_other_files();
    if (g_failures == 0) std::cout << "All iospiece tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

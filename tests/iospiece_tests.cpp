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
    put32(bytes, regions + 24, 0x13720000);
    put32(bytes, regions + 24 + 4, 0x13720000);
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

IosDiscModule made_up_disc() {
    IosDiscModule disc;
    disc.entry = kDiscEntry;
    disc.mark = ios_disc::kMark;
    disc.ioctl.address = ios_disc::kIoctlAt;
    disc.command.address = ios_disc::kCommandAt;
    for (u32 i = 0; i < 3; ++i) disc.ioctl.words[i] = disc.command.words[i] = kRoutineStart[i];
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
    bool selected = false;

    static u32 word_on_card(u32 sector, u32 word) { return (sector * 128 + word) * 2654435761u ^ sector; }
    u32 answer(u32 at, std::initializer_list<u32> words) {
        for (const u32 word : words) {
            arm.memory[at] = word;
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
            EXPECT_TRUE(arm.memory[at + 24] == data && data_bytes == blocks * 512 && blocks != 0 && blocks <= 64);
            EXPECT_TRUE((data & 31) == 0 && data >= ios_piece::kAddress + kPieceFileBytes &&
                        data + data_bytes <= kPieceEnd - IOSRT_STACK_BYTES);
            if (refused_reads != 0) {
                --refused_reads;
                return static_cast<u32>(-5);
            }
            const u32 sector = high_capacity ? argument : argument / 512;
            for (u32 i = 0; i < blocks * 128; ++i) arm.memory[data + i * 4] = word_on_card(sector + i / 128, i % 128);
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
    int queues = 0, timers = 0;
    bool timer_runs = false;
    std::vector<u32> requests;  // addresses, in order
    std::vector<std::pair<u32, u32>> replies;
    std::string device;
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
    bool ios_call(u32 number) {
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
            device = text_at(r0);
            EXPECT_EQ(r1, 9u);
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
            ++slot.opens;
            arm.r[0] = 33;
            return true;
        case 0x1D:
            EXPECT_EQ(r0, 33u);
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

    // The disc drive's program in memory, and the kernel's call after loading
    // the module whose header is at `header`.
    void load_disc_program() {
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
        EXPECT_EQ(arm.run(address, 0x20200100), 0x20200100u);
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
    const u32 expected[] = {0,       0x52494654, 3,       kStartNumber, unknown, unknown,
                            unknown, unknown,    bad,     bad,          bad,     0};
    p.run();
    EXPECT_FALSE(p.arm.failed);
    EXPECT_EQ(p.device, "/dev/riftwii");
    EXPECT_EQ(p.replies.size(), std::size(expected));
    for (std::size_t i = 0; i < p.replies.size() && i < std::size(expected); ++i) {
        EXPECT_EQ(p.replies[i].first, p.requests[i]);
        EXPECT_EQ(p.replies[i].second, expected[i]);
    }
}

// A call IOS refuses ends the process instead of keeping the processor busy.
void test_piece_stops() {
    const std::pair<u32, u32> cases[] = {{0x0A, 1}, {0x1B, 2}, {0x0E, 3}};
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
        bool ready, high_capacity;
    } cards[] = {{true, true}, {true, false}, {false, true}, {false, false}};
    for (const auto& card : cards) {
        Piece p(changed());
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

int main() {
    test_changed_image();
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
    test_other_files();
    if (g_failures == 0) std::cout << "All iospiece tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

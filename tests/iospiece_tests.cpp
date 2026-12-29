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
constexpr u32 kElfBytes = kModulesOffset + 11 * kModuleBytes;
constexpr u32 kRegionsOffset = kKernelOffset + 0x2800;
constexpr u32 kStartNumber = 0x12345678;
constexpr u32 kShared = 0x00F00006;

void put32(Bytes& bytes, u32 at, u32 value) { put_be32(&bytes[at], value); }
u32 get32(const Bytes& bytes, u32 at) { return be32(&bytes[at]); }

void put_piece(Bytes& bytes, u32 index, const std::vector<u32>& words) {
    for (u32 i = 0; i < 8; ++i) put32(bytes, kTableAt + index * 0x20 + i * 4, words[i]);
}

u32 module_address(u32 index) { return 0x13A80000 + (index - 4) * 0x10000; }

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
    put_piece(bytes, 2, {1, 0x34, 0x138F0000, 0x138F0000, kListsBytes, kListsBytes, 0x00F00004, 0x1000});
    put_piece(bytes, 3, {1, kKernelOffset, 0xFFFF0000, 0x0D410000, kKernelBytes, kKernelBytes, 5, 0x8000});
    for (u32 i = 4; i < kPieces; ++i) {
        put_piece(bytes, i, {1, kModulesOffset + (i - 4) * kModuleBytes, module_address(i), module_address(i),
                             kModuleBytes, 0x2000, i << 20 | 5, 0x8000});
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
    EXPECT_EQ(put_ios_piece(bytes.data(), bytes.size(), image, modules, 1, out.data(), out.size(), error), why.empty());
    EXPECT_EQ(error, why);
    return why;
}

Bytes changed() {
    const Bytes bytes = make_image();
    const IosImage image = parsed(bytes);
    Bytes out(ios_piece_image_bytes(image), 0xEE);
    std::string error;
    EXPECT_TRUE(put_ios_piece(bytes.data(), bytes.size(), image, kModules, kStartNumber, out.data(), out.size(), error));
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
    EXPECT_EQ(after.size(), before.size() + kShift + ios_piece::kFileBytes);
    EXPECT_EQ(ios_image_bytes(image), after.size());
    EXPECT_TRUE(image.kernel == old_image.kernel);
    EXPECT_EQ(image.segments.size(), std::size_t{kPieces + 1});

    // The header, loader and ELF header: only the size and the count changed.
    Bytes head(before.begin(), before.begin() + kTableAt);
    put32(head, 8, kElfBytes + kShift + ios_piece::kFileBytes);
    put_be16(&head[kElfAt + 44], kPieces + 1);
    EXPECT_TRUE(same(head, 0, after, 0, kTableAt));

    // The piece is in front of the first one at a higher address: the lists.
    const IosSegment& piece = image.segments[2];
    EXPECT_EQ(piece.virtual_address, ios_piece::kAddress);
    EXPECT_EQ(piece.physical_address, ios_piece::kAddress);
    EXPECT_EQ(piece.file_size, ios_piece::kFileBytes);
    EXPECT_EQ(piece.memory_size, ios_piece::kMemoryBytes);
    EXPECT_EQ(piece.flags, kShared);
    EXPECT_EQ(piece.file_offset + piece.file_size, image.elf_size);
    EXPECT_TRUE(std::is_sorted(image.segments.begin() + 2, image.segments.end(),
                               [](const IosSegment& a, const IosSegment& b) { return a.virtual_address < b.virtual_address; }) ==
                std::is_sorted(old_image.segments.begin() + 2, old_image.segments.end(),
                               [](const IosSegment& a, const IosSegment& b) { return a.virtual_address < b.virtual_address; }));

    // The lists' own entries grew, by one entry each.
    EXPECT_EQ(image.segments[0].file_size, (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[0].memory_size, (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].file_offset, 0x34 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].virtual_address, 0x138F0000 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].physical_address, 0x138F0000 + (kPieces + 1) * 0x20);
    EXPECT_EQ(image.segments[1].file_size, kNotesBytes + 0x28);
    EXPECT_EQ(image.segments[1].memory_size, kNotesBytes + 0x28);
    EXPECT_EQ(image.segments[3].file_offset, 0x34u);
    EXPECT_EQ(image.segments[3].file_size, kListsBytes + kShift);
    EXPECT_EQ(image.segments[3].memory_size, kListsBytes + kShift);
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
    const u32 process[] = {0x0B, 4, 9, 0x13700000, 0x7D, 0x48, 0x7E, 0x800, 0x7F, 0x13701000};
    for (u32 i = 0; i < 10; ++i) EXPECT_EQ(get32(after, notes + kNotesBytes + i * 4), process[i]);

    // The room for the image must be exactly right.
    Bytes out(after.size() + 4);
    std::string error;
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, 1, out.data(), out.size(), error));
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, 1, out.data(), after.size() - 4, error));
    EXPECT_FALSE(put_ios_piece(before.data(), before.size(), old_image, kModules, 1, nullptr, after.size(), error));
    EXPECT_FALSE(error.empty());
    // A changed image does not take a second one.
    EXPECT_FALSE(ios_piece_problem(after.data(), after.size(), image, kModules).empty());
}

// The piece is put by address, wherever that is in the table.
void test_place_in_table() {
    Bytes bytes = make_image();
    put32(bytes, kTableAt + 2 * 0x20 + 8, 0x138F0000);
    put_piece(bytes, 3, {1, kModulesOffset, 0x13600000, 0x13600000, kModuleBytes, 0x2000, kShared, 0x1000});
    put_piece(bytes, 4, {1, kKernelOffset, 0xFFFF0000, 0x0D410000, kKernelBytes, kKernelBytes, 5, 0x8000});
    std::swap_ranges(bytes.begin() + kTableAt + 3 * 0x20, bytes.begin() + kTableAt + 4 * 0x20,
                     bytes.begin() + kTableAt + 14 * 0x20);
    const IosImage image = parsed(bytes);
    Bytes out(ios_piece_image_bytes(image));
    std::string error;
    EXPECT_TRUE(put_ios_piece(bytes.data(), bytes.size(), image, kModules, 1, out.data(), out.size(), error));
    EXPECT_EQ(parsed(out).segments[15].virtual_address, ios_piece::kAddress);
    EXPECT_EQ(parsed(out).segments[14].virtual_address, 0x13600000u);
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
        {kTableAt + 0x54, 0xFC0, "no room to grow: they are at 0x138f0000, 0x0000023c bytes in the file and "
                                 "0x00000fc0 in memory, up to 0x138f0fc0; 96 bytes more would cross into the page at 0x138f1000"},
        {kTableAt + 4 * 0x20 + 12, 0x138F0280, "up to 0x138f023c; piece 4 is in the way at 0x138f0280 (0x00002000 bytes)"},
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

// Each thing in the way is named, and only what is.
void test_room_reasons() {
    Bytes bytes = make_image();
    put32(bytes, kTableAt + 4 * 0x20 + 12, 0x138F0280);
    EXPECT_TRUE(problem(bytes).find("cross") == std::string::npos);
    bytes = make_image();
    put32(bytes, kTableAt + 0x54, 0xFC0);
    EXPECT_TRUE(problem(bytes).find("in the way") == std::string::npos);
    put32(bytes, kTableAt + 4 * 0x20 + 12, 0x138F1000);
    const std::string both = problem(bytes);
    EXPECT_TRUE(both.find("cross into the page") != std::string::npos);
    EXPECT_TRUE(both.find("piece 4 is in the way at 0x138f1000") != std::string::npos);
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
    EXPECT_FALSE(problem(make_image(), {module_at(0x13700FFC, 4)}).empty());
    EXPECT_FALSE(problem(make_image(), {module_at(0x13780000, 0x1000, 0x00300006)}).empty());
    EXPECT_EQ(problem(make_image(), {module_at(0x136FF000)}), "");
    EXPECT_EQ(problem(make_image(), {module_at(0x13701000)}), "");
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

// The piece as the kernel starts it, with IOS's calls played by the test.
struct Piece {
    arm926::Arm arm;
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
        arm.cpsr = arm926::kUserMode;
        arm.control = 0x1001;  // no data cache: IOS's calls write to memory here
        arm.r[13] = at + ios_piece::kMemoryBytes;
        arm.r[14] = 0xFFFF0100;  // where a process ends
        arm.ios_call = [this, at](u32 number) {
            ++calls;
            const u32 r0 = arm.r[0], r1 = arm.r[1];
            if (number == refused_call) {
                arm.r[0] = static_cast<u32>(-4);
                return true;
            }
            switch (number) {
            case 0x0A:
                EXPECT_EQ(r0, at + ios_piece::kQueueAt);
                EXPECT_EQ(r1, 4u);
                arm.r[0] = 9;
                break;
            case 0x1B:
                for (u32 i = r0; i < r0 + 32; ++i) {
                    const char c = static_cast<char>(arm.memory[i & ~3u] >> (24 - (i & 3) * 8));
                    if (c == 0) break;
                    device += c;
                }
                EXPECT_EQ(r1, 9u);
                arm.r[0] = 0;
                break;
            case 0x0E:
                EXPECT_EQ(r0, 9u);
                EXPECT_EQ(r1, at + ios_piece::kMessageAt);
                EXPECT_EQ(arm.r[2], 0u);
                if (replies.size() == requests.size()) return false;  // it sleeps
                arm.memory[r1] = requests[replies.size()];
                arm.r[0] = 0;
                break;
            case 0x2A:
                replies.emplace_back(r0, r1);
                arm.r[0] = 0;
                break;
            default: EXPECT_EQ(number, 0u); return false;
            }
            // A call may lose these.
            arm.r[1] = arm.r[2] = arm.r[3] = arm.r[12] = 0xDEADBEEF;
            return true;
        };
    }
    void ask(u32 command, u32 argument) {
        const u32 at = 0x13400000 + static_cast<u32>(requests.size()) * 0x40;
        arm.memory[at] = command;
        arm.memory[at + 12] = argument;
        requests.push_back(at);
    }
};

void test_piece_answers() {
    Piece p(changed());
    p.ask(1, 0x13400800);  // open: the argument is where the name is
    p.ask(6, ios_piece::kAskMagic);
    p.ask(6, ios_piece::kAskVersion);
    p.ask(6, ios_piece::kAskStartNumber);
    p.ask(6, 0);
    p.ask(6, 4);
    p.ask(7, ios_piece::kAskMagic);  // an ioctlv
    p.ask(3, 1);                     // a read
    p.ask(2, 0);                     // close
    const u32 unknown = static_cast<u32>(ios_piece::kUnknownRequest);
    const u32 expected[] = {0, 0x52494654, 1, kStartNumber, unknown, unknown, unknown, unknown, 0};
    p.arm.run(ios_piece::kAddress, 0xFFFF0100);
    EXPECT_FALSE(p.arm.failed);
    EXPECT_EQ(p.device, "/dev/riftwii");
    EXPECT_EQ(p.replies.size(), std::size(expected));
    for (std::size_t i = 0; i < p.replies.size() && i < std::size(expected); ++i) {
        EXPECT_EQ(p.replies[i].first, p.requests[i]);
        EXPECT_EQ(p.replies[i].second, expected[i]);
    }
    EXPECT_EQ(p.arm.r[13], ios_piece::kAddress + ios_piece::kMemoryBytes);
    // Its code never writes memory itself; only IOS's calls did.
    EXPECT_TRUE(p.arm.written.empty());
}

// A call IOS refuses ends the process instead of keeping the processor busy.
void test_piece_stops() {
    const std::pair<u32, u32> cases[] = {{0x0A, 1}, {0x1B, 2}, {0x0E, 3}};
    for (const auto& [call, calls] : cases) {
        Piece p(changed());
        p.refused_call = call;
        EXPECT_EQ(p.arm.run(ios_piece::kAddress, 0xFFFF0100), 0xFFFF0100u);
        EXPECT_FALSE(p.arm.failed);
        EXPECT_EQ(p.calls, calls);
        EXPECT_TRUE(p.replies.empty());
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
    test_place_in_table();
    test_refused_images();
    test_room_reasons();
    test_refused_memory();
    test_piece_answers();
    test_piece_stops();
    test_other_files();
    if (g_failures == 0) std::cout << "All iospiece tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

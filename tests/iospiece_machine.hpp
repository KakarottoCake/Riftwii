// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// RiftWii's piece in a copy of an IOS, its ARM words on the stand-in of arm926.hpp, with
// IOS's calls, the card slot with a card and the disc drive's program played by the tests
// (iospiece_tests.cpp, iospiecesaves_tests.cpp). The images are made up: Nintendo's are
// not in the repository.

#include "riftwii/iospiece.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../runtime/ios/iosrt_usb.h"
#include "arm926.hpp"
#include "fake_usb_drives.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/iosstart.hpp"

inline int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;
using arm926::u32;
using u8 = std::uint8_t;
using Bytes = std::vector<u8>;

namespace piece_machine {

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

IosPieceOptions disc_options(const IosDiscModule& disc, bool put_detours) {
    IosPieceOptions options = with_number(kStartNumber);
    options.disc = &disc;
    options.put_detours = put_detours;
    return options;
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
    u32 status_errors = 0;                    // in the next status after a write only, as a card forgets them once told
    u32 quiet_after_write = 0;                // so many statuses after a write are not answered
    u32 quiet = 0;                            // and so many from now on
    bool has_errors = false;
    u32 address = 0x12340000;                 // the card's, which another one has not
    int busy = 0;                             // so many times it is still at the last write
    int stays_busy = 0;                       // after each write
    int waits_for_more = 0;                   // so many writes, answered or not, leave it waiting for blocks
    bool receiving = false;                   // so it takes nothing but a status and a stop
    int stops = 0;
    u32 stop_answer = 0xC00;                  // to the next stop alone
    u32 write_answer = 0x900;                 // what the next write alone is answered with
    int statuses = 0;
    u32 wii_sector = 0x80000000;  // has the word of a Wii disc's start
    // A card with these bytes instead, for tests with a file system. What becomes of a
    // write of so many sectors is on_write's to say.
    enum class After { Fine, Refused, Silent, Gone };
    struct Outcome {
        u32 reached;  // so many of the first sectors are on the card
        After after;  // the answer: good, an error, or no more from the card but to reads, or to nothing
    };
    Bytes* image = nullptr;
    std::function<Outcome(u32 sector, u32 blocks)> on_write{};
    bool gone = false, silent = false;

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
    // The card goes out and this one, or it again, comes in: nobody has selected it. `up`:
    // IOS's driver has brought it up by itself.
    void swap(Bytes* other, bool up, u32 its_address) {
        image = other;
        ready = up;
        address = its_address;
        selected = receiving = gone = silent = false;
        busy = 0;
    }
    u32 ioctl(u32 command, u32 in, u32 in_bytes, u32 out, u32 out_bytes) {
        EXPECT_TRUE(opens == closes + 1);
        if (gone) return static_cast<u32>(-5);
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
        if (command == fails_command || gone || (silent && command != 0x12)) return static_cast<u32>(-5);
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
            if (image != nullptr) {
                const std::size_t from = std::size_t{sector} * 512;
                if (from + blocks * 512 > image->size()) return static_cast<u32>(-5);
                for (u32 i = 0; i < blocks * 512; i += 4) arm.memory[data + i] = be32(&(*image)[from + i]);
                return answer(reply, {0x900});
            }
            for (u32 i = 0; i < blocks * 128; ++i) {
                const auto now = written.empty() ? written.end() : written.find(sector * 128 + i);
                arm.memory[data + i * 4] = now != written.end() ? now->second : word_on_card(sector + i / 128, i % 128);
            }
            if (sector == wii_sector) arm.memory[data + 24] = 0x5D1C9EA3;
            return answer(reply, {0x900});
        }
        case 0x0D: {
            ++statuses;
            EXPECT_TRUE(takes_writes && argument == 0x12340000 && blocks == 0);
            if (quiet != 0) {
                --quiet;
                return static_cast<u32>(-5);
            }
            if (argument != address || !ready) return static_cast<u32>(-5);
            if (!selected) return answer(reply, {0x700});
            const u32 errors = std::exchange(has_errors, false) ? std::exchange(status_errors, 0) : 0;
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
            has_errors = true;
            quiet = quiet_after_write;
            busy = stays_busy;
            if (waits_for_more != 0) {
                --waits_for_more;
                receiving = true;
            }
            if (refused_writes != 0) {
                --refused_writes;
                return static_cast<u32>(-5);
            }
            if (image != nullptr) {
                const std::size_t to = std::size_t{sector} * 512;
                EXPECT_TRUE(to + blocks * 512 <= image->size());
                const Outcome is = on_write ? on_write(sector, blocks) : Outcome{blocks, After::Fine};
                for (u32 i = 0; i < is.reached * 512; i += 4) put_be32(&(*image)[to + i], arm.memory[data + i]);
                gone = is.after == After::Gone;
                silent = is.after == After::Silent;
                return is.after == After::Fine ? answer(reply, {0x900}) : static_cast<u32>(-5);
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
    u32 shared_write(u32 sector, u32 count, u32 from) {
        arm.memory[kWordsAt] = sector;
        arm.memory[kWordsAt + 4] = count;
        slot.shared_to = from;
        slot.shared_bytes = count * 512;
        return shared_vectors({{kWordsAt, 4}, {kWordsAt + 4, 4}, {from, count * 512}}, 3, 0, IOSRT_SHARED_WRITE);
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

constexpr u32 kCardError = static_cast<u32>(IOSRT_CARD_ERROR), kBadRequest = static_cast<u32>(IOSRT_BAD_REQUEST);

constexpr u32 kUsbError = static_cast<u32>(IOSRT_DRIVE_ERROR);

inline iosrt_drive as_seen(const FakeDrive& drive) {
    iosrt_drive out{drive.vendor_product, drive.lun, drive.last_sector, {0, 0}};
    for (u32 i = 0; i < 128; ++i) iosrt_sum_word(&out.first_sector, drive.word(0, i));
    return out;
}
inline u32 start_drive(Piece& p, const iosrt_drive& wanted, u32 bytes = sizeof(iosrt_drive)) {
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
inline u32 start_first(Piece& p) { return start_drive(p, as_seen(p.usb.drives[0])); }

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
    std::vector<Fragment> places = files;
    Bytes out(ios_write_list_bytes(files.size()));
    std::size_t bytes = 0;
    EXPECT_TRUE(put_ios_write_list(first, count, places, out.data(), out.size(), bytes, error));
    EXPECT_EQ(error, "");
    out.resize(bytes);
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

}  // namespace piece_machine

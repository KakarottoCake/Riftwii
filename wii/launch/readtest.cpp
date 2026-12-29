// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "readtest.hpp"

#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "di.hpp"
#include "iosmemory.hpp"
#include "launchsession.hpp"
#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/readplan.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii::wii {
namespace {

constexpr char kSumsPath[] = "sd:/riftwii/readtest.txt";
constexpr int kRounds = 3;

struct Timing {
    u64 bytes = 0;
    u64 ticks = 0;  // in the reads alone, not in the sum
    u64 slowest = 0;
};

// Everything the reads need, in one piece of MEM2.
struct Room {
    u8 data[kReadTestBigBytes];
    ReadTestPart parts[kReadTestParts];
};
using RoomPointer = std::unique_ptr<Room, decltype(&std::free)>;

bool ReadParts(Room& room, u32 from, u32 count, u32 bytes, Timing& timing, Sha1& sum, std::string& error) {
    for (u32 i = from; i < from + count; ++i) {
        const u64 start = gettime();
        if (!di::read(room.data, bytes, room.parts[i].word_offset, error)) return false;
        const u64 ticks = gettime() - start;
        timing.bytes += bytes;
        timing.ticks += ticks;
        timing.slowest = std::max(timing.slowest, ticks);
        sum.update(room.data, bytes);
    }
    return true;
}

void LogTiming(int round, const char* what, u32 count, const Timing& timing) {
    const u64 us = std::max<u64>(ticks_to_microsecs(timing.ticks), 1);
    logf("Read test: round %d, %s: %u reads, %u KiB in %u.%03u ms, %u KiB/s, the slowest read %u us\n", round, what,
         static_cast<unsigned>(count), static_cast<unsigned>(timing.bytes / 1024), static_cast<unsigned>(us / 1000),
         static_cast<unsigned>(us % 1000), static_cast<unsigned>(timing.bytes * 1000000 / 1024 / us),
         static_cast<unsigned>(ticks_to_microsecs(timing.slowest)));
}

// Compares with the earlier lines for the same game and reads, then adds this one.
bool KeepSum(const std::string& game, const std::string& sum, const std::string& way, std::string& error) {
    unsigned same = 0;
    if (FILE* const file = std::fopen(kSumsPath, "r")) {
        char line[160];
        while (std::fgets(line, sizeof(line), file) != nullptr) {
            line[std::strcspn(line, "\r\n")] = '\0';
            if (std::strncmp(line, game.c_str(), game.size()) != 0) continue;
            const char* const rest = line + game.size();
            if (std::strncmp(rest, sum.c_str(), sum.size()) == 0) {
                ++same;
                logf("Read test: the same data as in an earlier test through%s\n", rest + sum.size());
            } else {
                error = "other data than in an earlier test of this game: " + std::string(rest);
            }
        }
        if (std::ferror(file) != 0 && error.empty()) error = std::string(kSumsPath) + " could not be read to its end";
        std::fclose(file);
    }
    if (!error.empty()) return false;
    if (same == 0) logf("Read test: no earlier test of this game to compare with\n");
    FILE* const file = std::fopen(kSumsPath, "a");
    bool written = file != nullptr && std::fprintf(file, "%s%s %s\n", game.c_str(), sum.c_str(), way.c_str()) > 0;
    if (file != nullptr && std::fclose(file) != 0) written = false;
    if (!written) error = std::string(kSumsPath) + " could not be written";
    return written;
}

}  // namespace

bool RunReadTest(const LaunchSource& source, std::string& error) {
    if (source.game.gamecube) {
        error = "readtest is for Wii games";
        return false;
    }
    std::size_t allocation = (sizeof(Room) + 31) & ~std::size_t(31);
    RoomPointer room(static_cast<Room*>(mem::TryMem2Alloc(allocation)), &std::free);
    if (room == nullptr) {
        error = "no room in MEM2 for the reads";
        return false;
    }
    Timing timings[kRounds][2];
    Sha1Digest sums[kRounds];
    u32 big = 0, small = 0;
    std::string game, way;
    {
        // Its end gives the card back when the piece has it.
        Session session(source, "sd:/riftwii/autorun.log");
        if (!session.use_ios_piece(error) || !session.ensure_layout(error)) return false;
        if (di::has_partition_resolver()) {
            error = "RiftWii itself reads this image (an RVZ), so there is nothing to compare";
            return false;
        }
        way = IosPieceHasGame() ? "RiftWii's piece" : di::frag_device() != 0 ? "d2x" : "the disc drive";
        way += " on IOS" + std::to_string(IOS_GetVersion());
        plan_read_test(session.partition.fst, room->parts, big, small);
        if (big == 0 || small == 0) {
            error = "the game has no files large enough";
            return false;
        }
        const DiscHeader& header = session.probe.header;
        game = header.game_id + " " + std::to_string(header.disc_number) + " " + std::to_string(header.version) + " " +
               std::to_string(big) + " " + std::to_string(small) + " ";
        // No line is logged between the reads: that would use the card.
        for (int round = 0; round < kRounds; ++round) {
            Sha1 sum;
            if (!ReadParts(*room, 0, big, kReadTestBigBytes, timings[round][0], sum, error) ||
                !ReadParts(*room, big, small, kReadTestSmallBytes, timings[round][1], sum, error)) {
                error = "round " + std::to_string(round + 1) + ": " + error;
                return false;
            }
            sums[round] = sum.finish();
        }
        if (IosPieceHasGame() && !LogIosPieceState("after the reads", error)) return false;
    }
    logf("Read test: %s through %s\n", game.c_str(), way.c_str());
    for (int round = 0; round < kRounds; ++round) {
        LogTiming(round + 1, "in order", big, timings[round][0]);
        LogTiming(round + 1, "all over", small, timings[round][1]);
        if (sums[round] != sums[0]) error = "round " + std::to_string(round + 1) + " read other data than round 1";
    }
    if (!error.empty()) return false;
    std::string sum;
    for (const u8 byte : sums[0]) append_hex(sum, byte, 2);
    logf("Read test: all %d rounds read the same data, SHA-1 %s\n", kRounds, sum.c_str());
    return KeepSum(game, sum, way, error);
}

}  // namespace riftwii::wii

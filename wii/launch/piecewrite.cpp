// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "piecewrite.hpp"

#include <gccore.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "d2xsd.hpp"
#include "di.hpp"
#include "iosmemory.hpp"
#include "launchsession.hpp"
#include "log.hpp"
#include "memlimits.hpp"
#include "netsock.hpp"
#include "riftwii/fat32.hpp"
#include "riftwii/iospiece.hpp"

namespace riftwii::wii {
namespace {

constexpr char kFolder[] = "sd:/riftwii/piecewrite";
constexpr u32 kPart = 0x8000;
constexpr u32 kGameBytes = 0x8000;

struct Room {
    u8 data[2 * kPart];  // not always used from its start: libfat then goes the other way
    u8 game[kGameBytes];
    u8 again[kGameBytes];
};
using RoomPointer = std::unique_ptr<Room, decltype(&std::free)>;

// The files' bytes. The script that looks at the card afterwards makes the same.
u8 ByteOf(u32 seed, u32 at) { return static_cast<u8>(((at + seed) * 2654435761u) >> 24); }

struct Patch {
    u32 at, bytes, seed;  // none: 0 bytes
};
struct TestFile {
    const char* name;
    u32 bytes, seed;
    Patch patch;
};
constexpr TestFile kBig = {"big.bin", 3 * 1024 * 1024 + 123, 1, {1024 * 1024 + 7, 70001, 2}};
constexpr TestFile kRenamed = {"second name.bin", 40008, 3, {0, 0, 0}};
constexpr u32 kAppended = 5;  // of those, in a second go
constexpr char kFirstName[] = "first name.bin";
constexpr TestFile kGone = {"gone.bin", 100000, 4, {0, 0, 0}};

u8 ByteOf(const TestFile& file, u32 at) {
    const bool patched = at >= file.patch.at && at - file.patch.at < file.patch.bytes;
    return ByteOf(patched ? file.patch.seed : file.seed, at);
}

std::string PathOf(const char* name) { return std::string(kFolder) + "/" + name; }

// Bytes [from, from + bytes) of a file, all from one seed.
bool PutBytes(Room& room, const std::string& path, const char* mode, u32 seed, u32 from, u32 bytes,
              std::string& error) {
    FILE* const file = std::fopen(path.c_str(), mode);
    bool ok = file != nullptr && std::fseek(file, static_cast<long>(from), SEEK_SET) == 0;
    u8* const data = room.data + (from % 32);
    for (u32 done = 0; ok && done < bytes;) {
        const u32 now = std::min(bytes - done, kPart);
        for (u32 i = 0; i < now; ++i) data[i] = ByteOf(seed, from + done + i);
        ok = std::fwrite(data, 1, now, file) == now;
        done += now;
    }
    if (file != nullptr && std::fclose(file) != 0) ok = false;
    if (!ok) error = path + " could not be written";
    return ok;
}

// Only when the card says so: an error is no answer.
bool IsGone(const std::string& path) {
    struct stat info;
    return stat(path.c_str(), &info) != 0 && errno == ENOENT;
}

bool CheckFile(Room& room, const TestFile& wanted, std::string& error) {
    const std::string path = PathOf(wanted.name);
    FILE* const file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        error = path + " could not be opened";
        return false;
    }
    u32 at = 0;
    bool same = true;
    for (std::size_t got; same && (got = std::fread(room.data, 1, kPart, file)) != 0;)
        for (std::size_t i = 0; same && i < got; ++i, ++at)
            same = at < wanted.bytes && room.data[i] == ByteOf(wanted, at);
    same = same && at == wanted.bytes && std::ferror(file) == 0;
    std::fclose(file);
    if (!same) error = path + " came back different at byte " + std::to_string(at);
    return same;
}

bool CheckFiles(Room& room, const char* through, std::string& error) {
    if (!CheckFile(room, kBig, error) || !CheckFile(room, kRenamed, error)) {
        error += std::string(", through ") + through;
        return false;
    }
    if (IsGone(PathOf(kFirstName)) && IsGone(PathOf(kGone.name))) return true;
    error = std::string("a renamed or deleted file is still there, through ") + through;
    return false;
}

// The start of the game's partition is still what it was before the writes.
bool GameIsSame(Room& room, std::string& error) {
    if (!di::read(room.again, kGameBytes, 0, error)) return false;
    if (std::memcmp(room.game, room.again, kGameBytes) == 0) return true;
    error = "the game's data changed while the card was written";
    return false;
}

// Asks for a write the piece must refuse, always with what is there already, so that
// one it does carry out changes nothing. `asked` counts those it had to refuse.
bool RefusedWrite(Room& room, const char* what, u64 first, u32 count, const PieceWrites& before, u32& asked,
                  std::string& error) {
    if (first + count > 0x100000000ull || !d2x_sd_read(static_cast<u32>(first), count, room.data)) {
        error = what + std::string(" could not be read");
        return false;
    }
    ++asked;
    if (d2x_sd_write(static_cast<u32>(first), count, room.data)) {
        error = std::string("the piece took a write to ") + what;
        return false;
    }
    PieceWrites now;
    if (!AskPieceWrites(now, error)) return false;
    if (now.refused != before.refused + asked || now.done != before.done || now.failed != 0 || now.stopped) {
        error = std::string("a write to ") + what + " failed, but the piece did not refuse it";
        return false;
    }
    SayWithIosPiece(std::string("Piece write test: ") + what + " (" + std::to_string(count) + " sectors from " +
                    std::to_string(first) + "): refused");
    return true;
}

// The places no write may go to, each asked for once. `head`: where the game's file
// starts. `map`: where the card has the disc as it is, so nothing for an RVZ.
bool AllRefused(Room& room, u64 start, u64 blocks, u64 head, const std::vector<Fragment>& files,
                const D2xFragmentList& map, PieceWrites& before, u32& asked, std::string& error) {
    const auto refused = [&](const char* what, u64 first, u32 count) {
        return RefusedWrite(room, what, first, count, before, asked, error);
    };
    const u64 first = files.front().sector, end = files.back().sector + files.back().sector_count;
    if (!refused("the volume's first sector", start, 1) || !refused("it and the next one", start, 2) ||
        !refused("the volume's last sector", start + blocks - 1, 1) ||
        !refused("the first sector of the game's file, a WBFS file's header", head, 1) ||
        !refused("the second sector of the game's file, a WBFS file's table", head + 1, 1) ||
        !refused("the start of the game's files", first, 1) ||
        !refused("a place that runs into the game's files", first - 1, 2) ||
        !refused("the end of the game's files", end - 1, 1) ||
        !refused("a place that runs out of the game's files", end - 1, 2))
        return false;
    if (!map.entries.empty()) {
        const D2xFragment& last = map.entries.back();
        if (!refused("the start of the disc", map.entries.front().sector, 1) ||
            !refused("the end of the disc", u64(last.sector) + last.count - 1, 1))
            return false;
    }
    // A WBFS file's header and table, its blocks without data, all of an RVZ.
    std::vector<Fragment> unused = outside_of_disc(files, map);
    constexpr std::size_t kMost = 8;
    if (unused.size() > kMost) unused.erase(unused.begin() + kMost / 2, unused.end() - kMost / 2);
    const char* const part = map.entries.empty() ? "a part of the game's files"
                                                 : "a part of the game's files that the disc has nothing of";
    for (const Fragment& place : unused) {
        if (!refused(part, place.sector, 1) ||
            !refused("the end of that part", place.sector + place.sector_count - 1, 1))
            return false;
    }
    return true;
}

// Everything while the piece has the card. `asked`: the writes it had to refuse, on top of `before`.
bool WriteBesideGame(Room& room, const ImageGame& game, PieceWrites& before, u32& asked, std::string& error) {
    PieceWritePlaces places;
    if (!FindPieceWritePlaces(game, {}, places, error)) return false;
    const u64 start = u64(places.first) - 1, blocks = u64(places.count) + 2;
    std::vector<Fragment> files = places.keep_out;
    const u64 head = files.front().sector;
    std::sort(files.begin(), files.end(), [](const Fragment& a, const Fragment& b) { return a.sector < b.sector; });
    const bool rvz = game.format == UsbImageFormat::Rvz;
    const D2xFragmentList map = rvz ? D2xFragmentList{} : game.fragments;
    if (map.entries.empty() != rvz) {
        error = "the game has no place that could be guarded";
        return false;
    }
    if (!di::read(room.game, kGameBytes, 0, error)) return false;
    if (!LetSdWritesThroughPiece(places.first, places.count, files, error)) return false;
    // libfat may have mended its own notes as it was mounted.
    if (!AskPieceWrites(before, error) || !AllRefused(room, start, blocks, head, files, map, before, asked, error))
        return false;

    if (mkdir(kFolder, 0777) != 0) {
        error = std::string(kFolder) + " could not be made (" + std::to_string(errno) + ")";
        return false;
    }
    if (!PutBytes(room, PathOf(kBig.name), "wb", kBig.seed, 0, kBig.bytes, error) || !GameIsSame(room, error) ||
        !PutBytes(room, PathOf(kBig.name), "r+b", kBig.patch.seed, kBig.patch.at, kBig.patch.bytes, error) ||
        !PutBytes(room, PathOf(kFirstName), "wb", kRenamed.seed, 0, kRenamed.bytes - kAppended, error) ||
        !PutBytes(room, PathOf(kFirstName), "r+b", kRenamed.seed, kRenamed.bytes - kAppended, kAppended, error) ||
        !PutBytes(room, PathOf(kGone.name), "wb", kGone.seed, 0, kGone.bytes, error))
        return false;
    if (std::rename(PathOf(kFirstName).c_str(), PathOf(kRenamed.name).c_str()) != 0 ||
        unlink(PathOf(kGone.name).c_str()) != 0) {
        error = "a file could not be renamed or deleted";
        return false;
    }
    // Mounted anew, or libfat's own cache would answer.
    return EndSdWritesThroughPiece(error) && CheckFiles(room, "the piece", error) && GameIsSame(room, error);
}

const std::string kCheckCard =
    ". THE CARD MAY BE DAMAGED: check it for errors on a computer before you use it again";

bool g_saves_allowed = false;
PieceWrites g_before_saves;  // the piece counts from its own start on

bool AllWentWell(const PieceWrites& now) {
    return now.refused == g_before_saves.refused && now.failed == g_before_saves.failed && !now.stopped;
}

// What the piece counted at the very end, whatever came of the rest. `error` may have that already.
void JudgeWrites(const PieceWrites& before, u32 asked, std::string& error) {
    PieceWrites now;
    bool known = false;
    if (!TakeLastPieceWrites(now, known)) return;  // it was never told to write
    const u32 refused = now.refused - before.refused;
    if (known)
        SayWithIosPiece("Piece write test: " + std::to_string(now.done) + " writes of " + std::to_string(now.sectors) +
                        " sectors, " + std::to_string(refused) + " of " + std::to_string(asked) +
                        " refused, " + std::to_string(now.failed) + " failed, " + std::to_string(now.tried_again) +
                        " tries went wrong, " + std::to_string(now.told_to_stop) + " good ones needed a stop");
    constexpr u32 kLeast = (kBig.bytes + kRenamed.bytes + kGone.bytes) / 512;
    const std::string sep = error.empty() ? "" : "; ";
    if (!known || now.failed != 0 || now.stopped)
        error += sep + (known ? "not all of the writes were done" : "nobody knows whether the writes were done") +
                 kCheckCard;
    else if (refused != asked)
        // More than asked for: one that libfat needed was among them.
        error += sep + "the piece refused " + std::to_string(refused) + " writes, but " + std::to_string(asked) +
                 " were meant to be refused" +
                 (refused > asked ? ", so some of the files' own are missing" + kCheckCard : std::string());
    else if (error.empty() && now.sectors < kLeast)
        error = "the piece counted fewer sectors than were written";
}

}  // namespace

bool PieceSavesAllowed() { return g_saves_allowed; }

bool FindPieceWritePlaces(const ImageGame& game, const std::vector<rt_entry>& entries, PieceWritePlaces& out,
                          std::string& error) {
    out = {};
    Fat32Volume volume;
    const BlockReader reader = [](std::uint64_t first, std::uint32_t count, std::uint8_t* to) {
        return first <= 0xFFFFFFFFull && sd_interface()->readSectors(static_cast<sec_t>(first), count, to);
    };
    if (!Fat32Volume::mount(reader, volume, error)) return false;
    const Fat32Geometry& geometry = volume.geometry();
    const u64 start = geometry.volume_lba;
    const u64 blocks = u64(geometry.total_sectors) * geometry.blocks_per_sector();
    std::vector<Fragment> files;
    if (!piece_game_files(game, files, error)) return false;
    if (blocks < 3 || start + blocks > 0x100000000ull || files.empty()) {
        error = "the card's volume or the game has no place that could be written or guarded";
        return false;
    }
    const std::vector<Fragment> packs = card_places(entries);
    files.insert(files.end(), packs.begin(), packs.end());
    if (!packs.empty()) {
        u64 sectors = 0;
        for (const Fragment& place : packs) sectors += place.sector_count;
        SayWithIosPiece("Piece saves: the packs' files that the game reads are " + std::to_string(sectors) +
                        " sectors in " + std::to_string(packs.size()) + " places, and are only read");
    }
    // Not the volume's first sector, nor its last: files only get there on a full card.
    out.first = static_cast<u32>(start + 1);
    out.count = static_cast<u32>(blocks - 2);
    out.keep_out = std::move(files);
    return true;
}

bool BeginPieceSaves(const PieceWritePlaces& places, std::string& error) {
    NetWaitForBackground();  // nothing else may use the card meanwhile
    return AskPieceWrites(g_before_saves, error) &&
           LetSdWritesThroughPiece(places.first, places.count, places.keep_out, error);
}

bool EndPieceSaves(std::string& error) {
    if (!EndSdWritesThroughPiece(error)) return false;
    PieceWrites now;
    if (!AskPieceWrites(now, error)) return false;
    SayWithIosPiece("Piece saves: before the game " + std::to_string(now.done - g_before_saves.done) + " writes of " +
                    std::to_string(now.sectors - g_before_saves.sectors) + " sectors went well, " +
                    std::to_string(now.refused - g_before_saves.refused) + " were refused and " +
                    std::to_string(now.failed - g_before_saves.failed) +
                    " failed. From here on the game's saves and the packs' own files are written");
    if (AllWentWell(now)) return true;
    error = "not all of what the save needs could be written to the card";
    return false;
}

static std::string PieceSavesTrouble() {
    PieceWrites now;
    bool known = false;
    if (!TakeLastPieceWrites(now, known)) return "";
    if (!known) return "nobody knows whether all writes to the card were done" + kCheckCard;
    if (AllWentWell(now)) return "";
    return "not all writes to the card were done" + kCheckCard;
}

bool LaunchWithPieceSaves(bool allowed, std::string& error, const std::function<bool()>& launch) {
    g_saves_allowed = allowed;
    const bool started = launch();
    g_saves_allowed = false;
    const std::string trouble = PieceSavesTrouble();
    if (!trouble.empty()) error += (error.empty() ? "" : "; ") + trouble;
    return started;
}

bool RunPieceWriteTest(const LaunchSource& source, std::string& error) {
    if (source.game.gamecube) {
        error = "piecewritetest is for Wii games";
        return false;
    }
    std::size_t allocation = (sizeof(Room) + 31) & ~std::size_t(31);
    RoomPointer room(static_cast<Room*>(mem::TryMem2Alloc(allocation)), &std::free);
    if (room == nullptr) {
        error = "no room in MEM2 for the write test";
        return false;
    }
    if (!IsGone(kFolder)) {
        error = std::string(kFolder) + " is there already, or the card can't be read: delete it first";
        return false;
    }
    NetWaitForBackground();  // nothing else may use the card meanwhile
    PieceWrites before;
    u32 asked = 0;
    bool ok = false;
    {
        // Its end gives the card back.
        Session session(source, "sd:/riftwii/autorun.log");
        if (!session.use_ios_piece(error)) return false;
        if (!session.from_ios_piece) {
            error = "piecewritetest needs `iosmemory 58 piece count` and a game on the card before it";
            return false;
        }
        ok = session.ensure_layout(error) && WriteBesideGame(*room, session.source.game, before, asked, error);
    }
    if (ok) error.clear();
    JudgeWrites(before, asked, error);
    if (sd_held_by_ios_piece())
        error += std::string(error.empty() ? "" : "; ") + "the card did not come back from the piece";
    if (!error.empty()) return false;
    if (!CheckFiles(*room, "RiftWii's own driver", error)) return false;
    logf("Piece write test: all files came back right, through the piece and through RiftWii's own driver\n");
    return true;
}

}  // namespace riftwii::wii

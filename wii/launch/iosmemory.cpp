// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-FileCopyrightText: 2025 Techflash (NPLL) <https://github.com/Wii-Linux/NPLL>
// SPDX-FileCopyrightText: 2022-2023 Palapeli (saoirse) <https://github.com/mkwcat/saoirse>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "iosmemory.hpp"

#include <fat.h>
#include <gccore.h>
#include <ogc/cache.h>
#include <ogc/ipc.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <vector>

#include "d2xsd.hpp"
#include "di.hpp"
#include "ios_reload.hpp"
#include "iosimages.hpp"
#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/iosimage.hpp"
#include "riftwii/iospiece.hpp"
#include "riftwii/iosstart.hpp"
#include "boot.hpp"
#include "gcadapter.hpp"
#include "hidpads.hpp"
#include "padhook.hpp"
#include "sdfile.hpp"
#include "umsdev.hpp"
#include "usbcatalog.hpp"
#include "usbhold.hpp"
#include "usbinput.hpp"
#include "usbscanlimit.hpp"

namespace riftwii::wii {
namespace {

// The memory controller's MEM2 protection, as keepaccess.c and
// nandpermissions.cpp open and close it.
constexpr u32 kMemProt = 0x0D8B420A;
constexpr u32 kAhbProt = 0x0D800064;
// The ARM's address 0 is the start of MEM1 (the PowerPC's 0x80000000), and
// the idle thread starts there when the /dev/sha context write zeroes its
// saved PC. The ARM reads the landing words from this memory.
constexpr u32 kLandingAddress = 0x80000000;
// /dev/sha ioctl 0 writes its 7-word SHA context to the output vector
// without checking the vector's length. Pointed at the idle thread's saved
// context (base 0xFFFE0000), the last two words are zero: LR and PC. The
// idle thread then resumes at ARM address 0 in kernel mode. (The spawned
// SHA state words are not used: the landing sets its own stack, and the
// idle thread never returns.)
constexpr u32 kIdleContextWrite = 0xFFFE0028;
constexpr int kHookWaitMs = 1000;
// How long the new IOS gets to start the piece.
constexpr int kPieceWaitMs = 1000;
// And how long one request to it may take.
constexpr int kPieceReplyMs = 2000;
// One about the card, which the piece may have to wake or ask three times.
constexpr int kCardReplyMs = 15000;
// The drive's: a silent one is asked for a sector for 20 s, and one that is still
// starting up gets 10 s for that as well.
constexpr int kDriveReplyMs = 60000;
// How often the piece is told to let go of the card, when closing the slot fails.
constexpr int kStopTries = 2;
constexpr s32 kNoSuchDevice = -6;
// How long the disc drive's program may take to be loaded.
constexpr int kDiscWaitMs = 2000;
// The number the running copy's piece must answer with, 0 when no copy with a
// piece was started last.
u32 g_piece_start_number = 0;
IosPiece g_piece_kind = IosPiece::None;
int g_piece_ios = 0;
bool g_piece_has_game = false;
bool g_game_on_usb = false;  // where the game's disc the piece has is, or was last: an RVZ's headers are on the card
// The piece may have been told where to write; and the end of the last such turn.
bool g_piece_may_write = false;
struct LastWrites {
    bool was = false, known = false;
    PieceWrites counts;
};
LastWrites g_last_writes;
// As the piece and d2xsd.cpp had counted when writes were let through, as both count on.
struct {
    PieceWrites piece;
    u32 bad_requests = 0, failed_here = 0;
    u32 to_be_refused = 0;  // since then
} g_before_writes;
// Who has the card since RiftWii last let go of it for the piece.
IosCardTurn g_card_turn;
IosDriveTurn g_drive_turn;

std::string hex(u32 value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08x", static_cast<unsigned>(value));
    return text;
}

// Also to the console's debug port, which needs no IOS and no card: Dolphin puts
// it in its own log, so it is still there when the card's log is closed.
void Say(const std::string& line) {
    logf("%s\n", line.c_str());
    SYS_Report("%s\n", line.c_str());
}

// read32() addresses memory as 0xC0000000 | address: for a cached MEM2
// pointer (0x9xxxxxxx) that is its uncached mirror (0xDxxxxxxx). The PPC's
// data cache may still hold the block as it was before the ARM wrote its
// answers, so every answer is read this way.
u32 ReadBlockWord(const u8* block, u32 offset) {
    return read32(reinterpret_cast<u32>(block) + offset);
}

// Opens MEM2's protection while it lives and puts the old register value
// back on every path out. The block is RiftWii's own memory, below the part
// of MEM2 that IOS keeps, so this is a precaution for the first run of ARM
// code from there: the hook is not known to need it.
struct Mem2Open {
    u16 saved = 0;
    bool open = false;

    bool Open() {
        saved = read16(kMemProt);
        write16(kMemProt, 2);
        for (int tries = 0; tries < 1000; ++tries) {
            if ((read16(kMemProt) & 1) == 0) {
                open = true;
                return true;
            }
        }
        write16(kMemProt, saved);
        return false;
    }

    void Restore() {
        if (!open) return;
        write16(kMemProt, saved);
        open = false;
    }

    ~Mem2Open() { Restore(); }
};

bool LoadImage(IosFiles& files, int ios, const char* what, NandBytes& bytes, u32& size, IosImage& image,
               std::string& why) {
    Sha1Digest sha1{};
    if (!files.read_boot_content(ios, bytes, size, sha1, why)) {
        why = std::string(what) + " IOS" + std::to_string(ios) + ": " + why;
        return false;
    }
    std::string parse_error;
    if (!parse_ios_image(bytes.get(), size, image, parse_error)) {
        why = std::string(what) + " IOS" + std::to_string(ios) + ": " + parse_error;
        return false;
    }
    return true;
}

// Where everything of the target goes, before anything is decided about it:
// addresses, sizes and flags only.
void LogImageMap(int ios, const IosImage& image) {
    logf("IOS memory: IOS%d map: %u entries, %u processes\n", ios, static_cast<unsigned>(image.segments.size()),
         static_cast<unsigned>(ios_process_count(image)));
    for (std::size_t i = 0; i < image.segments.size(); ++i) {
        const IosSegment& segment = image.segments[i];
        logf("IOS memory: IOS%d map %u: type %u, virtual %s, physical %s, file %s, memory %s, flags %s\n", ios,
             static_cast<unsigned>(i), static_cast<unsigned>(segment.type), hex(segment.virtual_address).c_str(),
             hex(segment.physical_address).c_str(), hex(segment.file_size).c_str(), hex(segment.memory_size).c_str(),
             hex(segment.flags).c_str());
    }
}

// Runs change_word once through the /dev/sha landing, waits for its answer,
// and puts MEM1's first line back. MEM2's protection must already be open.
// With no answer in time (`answer` 0) the landing stays: the idle thread may
// still arrive there, and what was in MEM1 before is not code.
bool TriggerChangeWord(u8* block, u32 arm_address, u32& answer, std::string& why) {
    static char kShaPath[32] ATTRIBUTE_ALIGN(32) = "/dev/sha";
    const s32 sha = IOS_Open(kShaPath, 0);
    if (sha < 0) {
        why = "could not open /dev/sha (" + std::to_string(sha) + ")";
        return false;
    }
    // Keep what was at the start of MEM1. The line is written whole (all 8
    // words) and flushed, so a store into a line the cache has dropped
    // cannot leave stale bytes. The public /dev/sha exploit uses the same
    // output vector (vec[2], the unused hash vector) to have libogc flush
    // the landing before the call and drop the PPC's line after it.
    volatile u32* const landing = reinterpret_cast<volatile u32*>(kLandingAddress);
    u32 saved_landing[8] = {};
    for (u32 i = 0; i < 8; ++i) saved_landing[i] = landing[i];
    const std::array<u32, 8> words = ios_landing_words(arm_address);
    for (u32 i = 0; i < words.size(); ++i) landing[i] = words[i];
    DCFlushRange(reinterpret_cast<void*>(kLandingAddress), 32);

    ioctlv vectors[3] ATTRIBUTE_ALIGN(32) = {};
    vectors[0].data = nullptr;
    vectors[0].len = 0;
    vectors[1].data = reinterpret_cast<void*>(static_cast<std::uintptr_t>(kIdleContextWrite));
    vectors[1].len = 0;
    vectors[2].data = reinterpret_cast<void*>(static_cast<std::uintptr_t>(kLandingAddress));
    vectors[2].len = 32;
    const s32 triggered = IOS_Ioctlv(sha, 0, 1, 2, vectors);
    IOS_Close(sha);

    // The idle thread runs the landing only once IOS schedules it, which may
    // be after the ioctl has returned. Wait for the answer change_word leaves
    // before putting MEM1's first line back.
    answer = 0;
    if (triggered >= 0) {
        for (int waited = 0; waited < kHookWaitMs; ++waited) {
            answer = ReadBlockWord(block, ios_start::kChangeAnswer);
            if (answer != 0) break;
            usleep(1000);
        }
    }
    if (triggered < 0 || answer != 0) {
        for (u32 i = 0; i < 8; ++i) landing[i] = saved_landing[i];
        DCFlushRange(reinterpret_cast<void*>(kLandingAddress), 32);
    }
    if (triggered < 0) {
        why = "the /dev/sha request failed (" + std::to_string(triggered) + ")";
        return false;
    }
    return true;
}

// Turns the block's next-IOS code into one that swaps nothing, for a hook that
// did not go as it should but may still be there or come later. Only the
// block's first line is written: the ARM's answers are in others.
void DisarmBlock(u8* block) {
    put_be32(block + ios_start::kArmed, 0);
    DCFlushRange(block, 32);
}

// A number for one start, never 0 or negative: it comes back as an ioctl's result.
u32 NewStartNumber() {
    const u64 ticks = gettime();
    const u32 number = (static_cast<u32>(ticks) * 2654435761u ^ static_cast<u32>(ticks >> 32)) & 0x7FFFFFFF;
    return number == 0 ? 1 : number;
}

// The answer of the one request to the piece that is under way, as di.cpp's
// stop_motor waits for its own. After a timeout g_piece_waiting stays set and
// nothing more is asked, so a late answer is never taken for another's.
volatile bool g_piece_done = false;
volatile s32 g_piece_result = 0;
bool g_piece_waiting = false;

s32 OnPieceReply(s32 result, void*) {
    g_piece_result = result;
    g_piece_done = true;
    return 0;
}

void ExpectPieceReply() {
    g_piece_done = false;
    g_piece_waiting = true;
}

// Waits for the request just submitted (`submitted` is what that returned).
// False when no answer came in time.
bool WaitForPiece(s32 submitted, s32& result, int limit_ms = kPieceReplyMs) {
    if (submitted < 0) {
        result = submitted;
        g_piece_waiting = false;
        return true;
    }
    for (int waited = 0; !g_piece_done; ++waited) {
        if (waited >= limit_ms) return false;
        usleep(1000);
    }
    result = g_piece_result;
    g_piece_waiting = false;
    return true;
}

// Opens the piece's device, waiting for it to appear. `handle` is IOS's answer:
// a handle, or a negative number. False when IOS gave none in time.
bool OpenPiece(s32& handle) {
    static char kPath[32] ATTRIBUTE_ALIGN(32) = {};
    if (g_piece_waiting) return false;
    std::memcpy(kPath, ios_piece::kDeviceName, sizeof(ios_piece::kDeviceName));
    Say("IOS memory: asking IOS" + std::to_string(IOS_GetVersion()) + " for " + ios_piece::kDeviceName);
    handle = kNoSuchDevice;
    for (int waited = 0; waited < kPieceWaitMs; waited += 20) {
        ExpectPieceReply();
        if (!WaitForPiece(IOS_OpenAsync(kPath, 0, OnPieceReply, nullptr), handle)) return false;
        if (handle != kNoSuchDevice) break;
        usleep(20000);
    }
    if (handle == kNoSuchDevice) {
        g_card_turn.no_device();
        g_drive_turn.no_device();
    }
    return true;
}

bool ClosePiece(s32 handle) {
    s32 result = 0;
    ExpectPieceReply();
    return WaitForPiece(IOS_CloseAsync(handle, OnPieceReply, nullptr), result) && result >= 0;
}

// One request to the piece. False when no answer came in time.
bool AskOne(s32 handle, u32 question, void* out, u32 out_bytes, s32& answer, void* in = nullptr, u32 in_bytes = 0,
            int limit_ms = kPieceReplyMs) {
    ExpectPieceReply();
    g_card_turn.asked(question);
    g_drive_turn.asked(question);
    if (!WaitForPiece(IOS_IoctlAsync(handle, static_cast<s32>(question), in, static_cast<s32>(in_bytes), out,
                                     static_cast<s32>(out_bytes), OnPieceReply, nullptr),
                      answer, limit_ms))
        return false;
    g_card_turn.answered(answer);
    g_drive_turn.answered(answer);
    return true;
}

// Whether the piece answers, and is the one with this start number. After a
// request that got no answer in time the handle stays open until the next
// reload: the command fails then, and nothing more is asked.
bool AskPiece(u32 start_number, std::string& error) {
    s32 handle = 0;
    if (!OpenPiece(handle)) {
        error = std::string(ios_piece::kDeviceName) + " did not answer the open in time";
        return false;
    }
    if (handle < 0) {
        error = std::string(ios_piece::kDeviceName) + " could not be opened (" + std::to_string(handle) + ")";
        return false;
    }
    constexpr u32 kQuestions[3] = {IOSRT_ASK_MAGIC, IOSRT_ASK_VERSION, IOSRT_ASK_START_NUMBER};
    s32 answers[3] = {};
    for (int i = 0; i < 3; ++i) {
        if (!AskOne(handle, kQuestions[i], nullptr, 0, answers[i])) {
            error = std::string(ios_piece::kDeviceName) + " opened, but did not answer question " +
                    std::to_string(kQuestions[i]) + " in time";
            return false;
        }
    }
    if (!ClosePiece(handle)) {
        error = std::string(ios_piece::kDeviceName) + " answered, but did not close";
        return false;
    }
    const s32 magic = answers[0], version = answers[1], number = answers[2];
    Say("IOS memory: RiftWii's piece in IOS" + std::to_string(IOS_GetVersion()) + " answered " +
        hex(static_cast<u32>(magic)) + ", version " + std::to_string(version) + ", start number " +
        hex(static_cast<u32>(number)));
    if (static_cast<u32>(magic) != ios_piece::kMagic || static_cast<u32>(version) != ios_piece::kVersion) {
        error = "what answered is not RiftWii's piece";
        return false;
    }
    if (static_cast<u32>(number) != start_number) {
        error = "the piece that answered is not from this start (" + hex(start_number) + ")";
        return false;
    }
    return true;
}

const char* DetourText(u32 detour) {
    switch (detour) {
    case IOSRT_NOT_SEEN: return "the disc drive's program was not seen";
    case IOSRT_INSTALLED: return "the detours are in the disc drive's program";
    case IOSRT_ONLY_LOOKED: return "the disc drive's program is as expected and was left alone";
    case IOSRT_OTHER_BUILD: return "the disc drive's program is another build and was left alone";
    case IOSRT_OTHER_WORDS: return "the disc drive's program has other code there and was left alone";
    default: return "an unknown answer";
    }
}

// The debug port cuts a line at 256 characters, so a long list takes several.
void SayCounts(const std::string& start, const u32* counts) {
    constexpr int kOnALine = 12;
    std::string text;
    int here = 0, lines = 0;
    for (u32 i = 0; i < 256; ++i) {
        if (counts[i] == 0) continue;
        char one[24];
        std::snprintf(one, sizeof one, " %02x:%u", static_cast<unsigned>(i), static_cast<unsigned>(counts[i]));
        text += one;
        if (++here < kOnALine) continue;
        Say(start + text);
        text.clear();
        here = 0;
        ++lines;
    }
    if (!text.empty() || lines == 0) Say(start + (text.empty() ? " none" : text));
}

const char* CardErrorText(u32 error) {
    constexpr const char* kTexts[] = {"no error",
                                      "it was not started",
                                      "the slot's device did not open or close",
                                      "no card is in",
                                      "the slot gave no status",
                                      "the slot's registers did not answer as they should",
                                      "the card did not identify itself",
                                      "the card could not be selected",
                                      "the card's settings were refused",
                                      "sectors no such card can have",
                                      "a read failed",
                                      "a write failed, or nobody knows what became of it",
                                      "it was not surely the card from the start any more, so nothing was written"};
    return error < std::size(kTexts) ? kTexts[error] : "an unknown error";
}

void SayCard(const std::string& start, const iosrt_card_state& card) {
    Say(start + "card " + (card.started ? "in use" : "not in use") + (card.high_capacity ? ", SDHC" : "") + ", " +
        std::to_string(card.reads) + " reads, " + std::to_string(card.sectors) + " sectors, " +
        std::to_string(card.read_errors) + " failed; " + CardErrorText(card.error) + " (" +
        std::to_string(card.error) + ", " + std::to_string(card.answer) + ", " + std::to_string(card.detail) + ")");
}

const char* DriveErrorText(u32 error) {
    constexpr const char* kTexts[] = {"no error",
                                      "it was not started",
                                      "IOS's USB driver did not open",
                                      "IOS's USB driver is another version",
                                      "IOS gave no list of USB devices",
                                      "the drive is not plugged in",
                                      "more than one drive fits",
                                      "the drive did not say what it is",
                                      "the device is no drive",
                                      "the drive did not get ready",
                                      "the drive gave no size",
                                      "the drive's sectors are not 512 bytes",
                                      "it is another drive",
                                      "sectors the drive does not have",
                                      "a read failed",
                                      "IOS's USB driver did not close"};
    return error < std::size(kTexts) ? kTexts[error] : "an unknown error";
}

void SayDrive(const std::string& start, const iosrt_drive_state& drive) {
    Say(start + "USB drive " + (drive.started ? "in use" : "not in use") +
        (drive.stuck ? ", WITH A REQUEST IOS NEVER ANSWERED" : "") + ", " + std::to_string(drive.reads) + " reads, " +
        std::to_string(drive.sectors) + " sectors, " + std::to_string(drive.read_errors) + " failed");
    Say(start + "USB drive: " + std::to_string(drive.resets) + " resets, " + std::to_string(drive.timeouts) +
        " timeouts, told to start " + std::to_string(drive.wakes) + " times, sense " + hex(drive.sense) +
        "; " + DriveErrorText(drive.error) + " (" + std::to_string(drive.error) + ", " + std::to_string(drive.answer) + ", " + std::to_string(drive.detail) + ")");
}

void SayGame(const std::string& start, const iosrt_disc_state& disc) {
    Say(start + "game's image " + (disc.set ? "in the drive's place" : "not set") + ", " +
        std::to_string(disc.sectors) + " sectors in " + std::to_string(disc.pieces) + " pieces, " +
        std::to_string(disc.reads) + " reads of " + std::to_string(disc.read_sectors) + " sectors");
    Say(start + "reads outside the disc " + std::to_string(disc.refused) + ", failed " + std::to_string(disc.failed) +
        ", to a forbidden place " + std::to_string(disc.bad_places) + ", longer than their room " +
        std::to_string(disc.short_rooms) + "; the last of these four: word " + hex(disc.last_at) + ", " +
        std::to_string(disc.last_bytes) + " bytes to " + hex(disc.last_to) + " (" + std::to_string(disc.last_answer) +
        ")");
}

void SayShared(const std::string& start, const char* device, const iosrt_shared_state& shared) {
    Say(start + device + " for others " + (shared.registered ? "offered" : "NOT offered") + ", " +
        std::to_string(shared.opens) + " opens, " + std::to_string(shared.reads) + " reads of " +
        std::to_string(shared.sectors) + " sectors, failed " + std::to_string(shared.failed) + ", bad requests " +
        std::to_string(shared.bad_requests) + ", writes refused " + std::to_string(shared.writes));
    if (shared.writable_sectors == 0 && shared.written == 0 && shared.failed_writes == 0) return;
    Say(start + device + "'s writes: allowed in " + std::to_string(shared.writable_sectors) + " sectors from " +
        std::to_string(shared.writable_from) + ", done " + std::to_string(shared.written) + " of " +
        std::to_string(shared.written_sectors) + " sectors, failed " + std::to_string(shared.failed_writes) +
        ", the last refused at " + std::to_string(shared.refused_at));
}

void SayState(const char* when, const iosrt_state& state) {
    const std::string start = std::string("IOS memory: piece ") + when + ": ";
    Say(start + std::to_string(state.module_calls) + " module calls, " + std::to_string(state.odd_calls) +
        " without a module's header, the last with " + hex(state.last_header));
    std::string entries;
    for (u32 i = 0; i < state.module_calls && i < IOSRT_MODULES; ++i) entries += " " + hex(state.entries[i]);
    Say("IOS memory: module entries" + (entries.empty() ? " none" : entries));
    Say(start + DetourText(state.detour) + " (" + std::to_string(state.detour) + ")");
    SayCounts(start + "requests", state.ioctls);
    SayCounts(start + "drive commands", state.commands);
    SayCard(start, state.card);
    SayDrive(start, state.drive);
    SayGame(start, state.disc);
    SayShared(start, "card", state.shared);
    SayShared(start, "USB drive", state.shared_drive);
}

// The piece's state. With `wait_for_disc`, as it is once the disc drive's
// program was loaded, or after kDiscWaitMs.
bool ReadPieceState(bool wait_for_disc, iosrt_state& state, std::string& error) {
    constexpr u32 kBytes = (sizeof(iosrt_state) + 31) & ~31u;
    std::size_t allocation = kBytes;
    void* const raw = mem::TryMem2Alloc(allocation);
    if (raw == nullptr) {
        error = "no room in MEM2 for the piece's answer";
        return false;
    }
    NandBytes room(static_cast<u8*>(raw), &std::free);
    s32 handle = 0;
    if (!OpenPiece(handle) || handle < 0) {
        error = std::string(ios_piece::kDeviceName) + " could not be opened";
        return false;
    }
    for (int waited = 0;; waited += 20) {
        std::memset(room.get(), 0, kBytes);
        s32 answer = 0;
        if (!AskOne(handle, IOSRT_ASK_STATE, room.get(), kBytes, answer)) {
            // It may still write there.
            room.release();
            error = "the piece did not tell its state in time";
            return false;
        }
        if (answer != 0) {
            ClosePiece(handle);
            error = "the piece did not tell its state (" + std::to_string(answer) + ")";
            return false;
        }
        std::memcpy(&state, room.get(), sizeof(state));
        if (!wait_for_disc || state.detour != IOSRT_NOT_SEEN || waited >= kDiscWaitMs) break;
        usleep(20000);
    }
    if (ClosePiece(handle)) return true;
    error = std::string(ios_piece::kDeviceName) + " told its state, but did not close";
    return false;
}

// For SayAnnounced: the block of the start under way.
const std::uint8_t* g_announced_block = nullptr;

// The new IOS's kernel runs. Should its programs hang now, RiftWii waits for
// them for ever, so what the stub did is said before that.
void SayAnnounced() {
    const u32 start = ReadBlockWord(g_announced_block, ios_start::kStartAnswer);
    const char* const did = start == static_cast<u32>(IosStartAnswer::Swapped) ? "the copy was put in place"
                                                                               : "the copy was not put in place";
    std::printf("IOS memory: the new IOS announced itself; %s (%u)\n", did, static_cast<unsigned>(start));
    SYS_Report("IOS memory: the new IOS announced itself; %s (%u)\n", did, static_cast<unsigned>(start));
}

}  // namespace

void SayWithIosPiece(const std::string& line) { Say(line); }

bool IosPieceStarted() { return g_piece_start_number != 0; }

bool IosPieceHasDisc() {
    return IosPieceStarted() && (g_piece_kind == IosPiece::Look || g_piece_kind == IosPiece::Count);
}

bool LogIosPieceState(const char* when, std::string& error) {
    if (!IosPieceStarted()) return true;
    iosrt_state state;
    if (!ReadPieceState(false, state, error)) return false;
    SayState(when, state);
    if (!g_piece_has_game) return true;
    const iosrt_disc_state& disc = state.disc;
    if (disc.set && disc.reads != 0 && disc.failed == 0 && disc.bad_places == 0 && disc.short_rooms == 0) return true;
    error = "the game's reads were not all answered by RiftWii's piece";
    return false;
}

namespace {

// RiftWii off the card, for the piece: the log closed, the card unmounted, the
// driver stopped, and nothing of RiftWii's starts it again until TakeCard. False,
// with the reason, when the driver did not stop; the card is mounted then. Also
// false while an earlier turn of the piece is not surely over: that stays known.
bool LetGoOfCard(std::string& error) {
    if (sd_held_by_ios_piece()) {
        error = "RiftWii's piece may still have the card from before";
        return false;
    }
    LogClose();
    fatUnmount("sd:");
    if (!sd_interface()->shutdown()) {
        error = "RiftWii's own card driver did not stop";
        if (fatMountSimple("sd", sd_interface())) LogReopen();
        return false;
    }
    hold_sd_for_ios_piece(true);
    g_card_turn.begin();
    return true;
}

// The card mounted again while the piece has it, through the piece, and without
// writes but for the write test. The log stays closed: LogReopen would only fail.
bool MountSharedCard(std::string& error, bool writes = false) {
    share_sd_with_ios_piece(true, writes);
    use_d2x_sd(true);
    if (d2x_sd_open(error) && fatMountSimple("sd", sd_interface())) return true;
    error = "the card could not be read through the piece" + (error.empty() ? "" : " (" + error + ")");
    return false;
}

// Before the piece stops the card: RiftWii off that way to it again.
void UnmountSharedCard() {
    if (!sd_shared_by_ios_piece()) return;
    fatUnmount("sd:");
    d2x_sd_forget();
    share_sd_with_ios_piece(false);
}

// The card back, once the piece surely does not have it. False, with the reason,
// otherwise: RiftWii then stays off it until an IOS reload.
bool TakeCard(std::string& why) {
    if (!g_card_turn.is_over()) {
        why = "RiftWii's piece may still have the card, so RiftWii stays off it";
        return false;
    }
    hold_sd_for_ios_piece(false);
    if (!fatMountSimple("sd", sd_interface())) {
        why = "the card could not be mounted again";
        return false;
    }
    if (sd_kept_unwritten()) {
        Say("IOS memory: RiftWii has the card back, but only reads it: not all writes surely went well");
        return true;
    }
    LogReopen();
    Say("IOS memory: RiftWii has the card back");
    return true;
}

// Sectors of a file to compare, and their sum as RiftWii's own driver read them.
struct DevicePart {
    iosrt_card_range range;
    iosrt_sum sum;
};

// The start and the end of the first fragments and of the last one: more than
// the piece reads at once where there is that much.
std::vector<DevicePart> PartsOf(const std::vector<Fragment>& fragments) {
    constexpr std::size_t kFirst = 3;
    constexpr u64 kSectors = IOSRT_CARD_ROOM_SECTORS * 3 + 5;
    std::vector<DevicePart> parts;
    const auto add = [&parts](u64 sector, u64 count) {
        if (count != 0 && sector + count <= 0x100000000ull)
            parts.push_back({{static_cast<u32>(sector), static_cast<u32>(count)}, {0, 0}});
    };
    for (std::size_t i = 0; i < fragments.size(); ++i) {
        if (i >= kFirst && i + 1 != fragments.size()) continue;
        const Fragment& fragment = fragments[i];
        const u64 count = std::min<u64>(fragment.sector_count, kSectors);
        add(fragment.sector, count);
        if (fragment.sector_count > count) add(fragment.sector + fragment.sector_count - count, count);
    }
    return parts;
}

// The parts' sums as RiftWii's own driver reads them, 32 KiB at a time. `room` is
// lost after a failed read: a request that was given up may still write to it.
using ReadSectors = bool (*)(u32 sector, u32 count, u8* out);
bool SumParts(std::vector<DevicePart>& parts, ReadSectors read, NandBytes& room, std::string& error) {
    for (DevicePart& part : parts) {
        for (u32 done = 0; done < part.range.count;) {
            const u32 now = std::min<u32>(part.range.count - done, IOSRT_CARD_ROOM_SECTORS);
            if (!read(part.range.sector + done, now, room.get())) {
                room.release();
                error = "RiftWii itself could not read sector " + std::to_string(part.range.sector + done);
                return false;
            }
            for (u32 i = 0; i < now * IOSRT_SECTOR_BYTES; i += 4) iosrt_sum_word(&part.sum, be32(room.get() + i));
            done += now;
        }
    }
    return true;
}

// The piece's requests for a device, and how long an answer may take.
struct PieceDevice {
    const char* name;
    u32 start, sum, stop;
    int limit_ms;
};
constexpr PieceDevice kCard = {"card", IOSRT_CARD_START, IOSRT_CARD_SUM, IOSRT_CARD_STOP, kCardReplyMs};
constexpr PieceDevice kDrive = {"USB drive", IOSRT_DRIVE_START, IOSRT_DRIVE_SUM, IOSRT_DRIVE_STOP, kDriveReplyMs};

// What the piece does with the card or the drive while RiftWii has let go of it.
// False, with the reason, unless every sum came out the same. The first
// `start_bytes` of `room` go with the start. `room` is lost when an answer may
// still be written to it.
bool ComparePartsInPiece(const PieceDevice& device, u32 start_bytes, const std::vector<DevicePart>& parts,
                         NandBytes& room, std::string& error) {
    s32 handle = 0;
    if (!OpenPiece(handle) || handle < 0) {
        error = std::string(ios_piece::kDeviceName) + " could not be opened";
        return false;
    }
    u8* const in = room.get();
    u8* const out = room.get() + 32;
    s32 answer = 0;
    const auto ask = [&](u32 question, u32 in_bytes, u32 out_bytes) {
        if (AskOne(handle, question, out_bytes != 0 ? out : nullptr, out_bytes, answer, in_bytes != 0 ? in : nullptr,
                   in_bytes, device.limit_ms)) {
            return true;
        }
        room.release();
        error = "the piece did not answer request " + std::to_string(question) + " in time";
        return false;
    };
    const std::string name = device.name;
    if (!ask(device.start, start_bytes, 0)) return false;
    std::string why;
    if (answer != 0) why = "the piece could not start the " + name + " (" + std::to_string(answer) + ")";
    for (std::size_t i = 0; why.empty() && i < parts.size(); ++i) {
        const DevicePart& part = parts[i];
        std::memcpy(in, &part.range, sizeof(part.range));
        std::memset(out, 0, 32);
        if (!ask(device.sum, sizeof(part.range), 32)) return false;
        iosrt_sum sum;
        std::memcpy(&sum, out, sizeof(sum));
        const bool same = answer == 0 && sum.words == part.sum.words && sum.order == part.sum.order;
        Say("IOS memory: " + name + " part " + std::to_string(i + 1) + " of " + std::to_string(parts.size()) + ": " +
            std::to_string(part.range.count) + " sectors from " + std::to_string(part.range.sector) + ", RiftWii " +
            hex(part.sum.words) + " " + hex(part.sum.order) + ", the piece " + hex(sum.words) + " " + hex(sum.order) +
            " (" + std::to_string(answer) + "): " + (same ? "the same" : "DIFFERENT"));
        if (!same) why = "the piece did not read the same from the " + name;
    }
    for (int tries = 0; tries < kStopTries && (tries == 0 || answer != 0); ++tries)
        if (!ask(device.stop, 0, 0)) return false;
    if (answer != 0 && why.empty()) why = "the piece could not let go of the " + name + " (" + std::to_string(answer) + ")";
    if (!ClosePiece(handle) && why.empty()) why = std::string(ios_piece::kDeviceName) + " did not close";
    if (why.empty()) return true;
    error = why;
    return false;
}

}  // namespace

bool CompareIosCard(const std::string& path, std::string& error) {
    if (!IosPieceStarted()) {
        error = "no copy with RiftWii's piece runs";
        return false;
    }
    Fat32File file;
    if (!resolve_sd_file(path, file, error)) return false;
    std::vector<DevicePart> parts = PartsOf(file.fragments);
    if (parts.empty()) {
        error = path + " has no sectors on the card";
        return false;
    }
    constexpr u32 kRoomBytes = IOSRT_CARD_ROOM_SECTORS * IOSRT_SECTOR_BYTES;
    std::size_t allocation = kRoomBytes;
    void* const raw = mem::TryMem2Alloc(allocation);
    if (raw == nullptr) {
        error = "no room in MEM2 for the card's sectors";
        return false;
    }
    NandBytes room(static_cast<u8*>(raw), &std::free);
    const ReadSectors read = [](u32 sector, u32 count, u8* out) { return sd_interface()->readSectors(sector, count, out); };
    if (!SumParts(parts, read, room, error)) return false;
    logf("IOS memory: %s is in %u fragments; comparing %u parts\n", path.c_str(),
         static_cast<unsigned>(file.fragments.size()), static_cast<unsigned>(parts.size()));
    Say("IOS memory: RiftWii lets go of the card for its piece; no log is written until it is back");
    if (!LetGoOfCard(error)) return false;
    const bool same = ComparePartsInPiece(kCard, 0, parts, room, error);
    std::string why;
    if (!TakeCard(why)) {
        error = why + (same ? std::string() : "; before that, " + error);
        Say("IOS memory: " + error);
        return false;
    }
    std::string state_error;
    if (!LogIosPieceState("after the card", state_error)) {
        if (same) error = state_error;
        return false;
    }
    return same;
}

namespace {

// What must be known of the drive before RiftWii lets go of it. `room` has its
// sector 0, and is written to behind that.
bool FindDrive(const u8* sector0, u8* work, iosrt_drive& out, std::string& error) {
    UsbDriveSeen seen;
    if (!find_usb_drive(sector0, work, seen, error)) return false;
    out = {static_cast<u32>(seen.vid) << 16 | seen.pid, seen.lun, seen.last_sector, {0, 0}};
    for (u32 i = 0; i < IOSRT_SECTOR_BYTES; i += 4) iosrt_sum_word(&out.first_sector, be32(sector0 + i));
    return true;
}

// RiftWii off the USB drive, for the piece: libogc's USB shut down, and nothing of
// RiftWii's starts it again until TakeDrive. `sector0` (512 bytes) is the drive's,
// `work` as much again behind it. After a refusal libogc's USB may be started, and
// the drive is not mounted. Also false while an earlier turn may not be over.
bool LetGoOfDrive(const u8* sector0, u8* work, iosrt_drive& drive, std::string& error) {
    if (usb_held_by_ios_piece()) {
        error = "RiftWii's piece may still have the USB drive from before";
        return false;
    }
    // Their transfers must not outlive libogc's USB.
    GcAdapterStop();
    UsbInputStop();
    release_usb_driver();
    if (!FindDrive(sector0, work, drive, error)) return false;
    if (UsbRequestsUnanswered()) {
        error = "IOS has not answered all of RiftWii's own USB requests, so the drive stays with RiftWii";
        return false;
    }
    release_menu_usb_for_game();  // it also keeps the list of controllers for the launch
    hold_usb_for_ios_piece(true);
    g_drive_turn.begin();
    return true;
}

// The hold on the drive over, once the piece surely does not have it. False, with
// the reason, otherwise: RiftWii then stays off it until an IOS reload.
bool EndDriveHold(std::string& why) {
    if (!g_drive_turn.is_over()) {
        why = "RiftWii's piece may still have the USB drive, so RiftWii stays off it";
        return false;
    }
    hold_usb_for_ios_piece(false);
    return true;
}

bool TakeDrive(std::string& why) {
    if (!EndDriveHold(why)) return false;
    std::string problem;
    if (!mount_usb_files(problem)) {
        why = "the USB drive could not be mounted again: " + problem;
        return false;
    }
    Say("IOS memory: RiftWii has the USB drive back");
    return true;
}

}  // namespace

bool CompareIosUsb(const std::string& path, std::string& error) {
    if (!IosPieceStarted()) {
        error = "no copy with RiftWii's piece runs";
        return false;
    }
    if (usb_held_by_ios_piece()) {
        error = "RiftWii's piece may still have the USB drive from before";
        return false;
    }
    if (!mount_usb_files(error)) return false;
    std::uint64_t size = 0;
    std::vector<Fragment> fragments;
    if (!usb_file_pieces(path, size, fragments, error)) {
        error = path + ": " + error;
        return false;
    }
    std::vector<DevicePart> parts = PartsOf(fragments);
    if (parts.empty()) {
        error = path + " has no sectors on the USB drive";
        return false;
    }
    std::size_t allocation = IOSRT_CARD_ROOM_SECTORS * IOSRT_SECTOR_BYTES;
    void* const raw = mem::TryMem2Alloc(allocation);
    if (raw == nullptr) {
        error = "no room in MEM2 for the USB drive's sectors";
        return false;
    }
    NandBytes room(static_cast<u8*>(raw), &std::free);
    if (!SumParts(parts, read_usb_sectors, room, error)) return false;
    if (!read_usb_sectors(0, 1, room.get())) {
        room.release();
        error = "RiftWii itself could not read the USB drive's sector 0";
        return false;
    }
    logf("IOS memory: %s is in %u fragments; comparing %u parts\n", path.c_str(),
         static_cast<unsigned>(fragments.size()), static_cast<unsigned>(parts.size()));
    Say("IOS memory: RiftWii lets go of the USB drive for its piece");
    iosrt_drive drive;
    bool same = false;
    if (LetGoOfDrive(room.get(), room.get() + IOSRT_SECTOR_BYTES, drive, error)) {
        std::memcpy(room.get(), &drive, sizeof(drive));
        same = ComparePartsInPiece(kDrive, sizeof(drive), parts, room, error);
    }
    std::string why;
    if (!TakeDrive(why)) {
        error = why + (same ? std::string() : "; before that, " + error);
        Say("IOS memory: " + error);
        return false;
    }
    std::string state_error;
    if (!LogIosPieceState("after the USB drive", state_error)) {
        if (same) error = state_error;
        return false;
    }
    return same;
}

namespace {

constexpr int kOnlyIos = 58;

const char* FormatName(UsbImageFormat format) {
    return format == UsbImageFormat::Iso ? "ISO" : format == UsbImageFormat::Wbfs ? "WBFS" : "RVZ's headers";
}

// One request, on a handle of its own. `known`: whether the piece surely is done
// with it; `room`, whose `bytes` from `from` on go with it, is lost otherwise. -6 when
// there is no such device.
s32 AskAlone(u32 question, NandBytes* room, u32 bytes, bool& known, int limit_ms = kCardReplyMs, u32 from = 0) {
    s32 handle = 0, answer = 0;
    known = OpenPiece(handle);
    if (!known || handle < 0) return known ? handle : -1;
    known = AskOne(handle, question, nullptr, 0, answer, room != nullptr ? room->get() + from : nullptr, bytes,
                   limit_ms);
    if (!known) {
        if (room != nullptr) room->release();
        return -1;
    }
    ClosePiece(handle);
    return answer;
}

PieceWrites WritesOf(const iosrt_state& state) {
    const PieceWrites& before = g_before_writes.piece;
    PieceWrites out;
    out.refused = state.shared.writes - before.refused;
    out.done = state.shared.written - before.done;
    out.sectors = state.shared.written_sectors - before.sectors;
    out.failed = state.shared.failed_writes - before.failed;
    out.tried_again = state.card.write_errors - before.tried_again;
    out.told_to_stop = state.card.good_stops - before.told_to_stop;
    out.stopped = state.card.writes_stopped != 0;
    out.all_well = out.failed == 0 && !out.stopped && state.shared.bad_requests == g_before_writes.bad_requests &&
                   out.refused == g_before_writes.to_be_refused &&
                   failed_ios_piece_writes() - g_before_writes.failed_here == g_before_writes.to_be_refused;
    return out;
}

bool CountWritesFromNow(std::string& error) {
    iosrt_state state;
    if (!ReadPieceState(false, state, error)) return false;
    g_before_writes = {};
    const PieceWrites now = WritesOf(state);
    g_before_writes.piece = now;
    g_before_writes.bad_requests = state.shared.bad_requests;
    g_before_writes.failed_here = failed_ios_piece_writes();
    return true;
}

// After libfat has written what it kept back, which it only does as it is unmounted, and
// before the piece starts anew with the card: what became of the writes. Unless all is
// surely well, RiftWii writes nothing more to this card, before it has even mounted it.
void KeepLastWrites() {
    if (!g_piece_may_write) return;
    g_piece_may_write = false;
    iosrt_state state;
    std::string why;
    g_last_writes = {};
    g_last_writes.was = true;
    g_last_writes.known = ReadPieceState(false, state, why);
    if (!g_last_writes.known) {
        keep_sd_unwritten();
        Say("IOS memory: the piece did not say what became of the writes: " + why);
        return;
    }
    g_last_writes.counts = WritesOf(state);
    if (g_last_writes.counts.all_well) ios_piece_writes_went_well();
    else keep_sd_unwritten();
    SayShared("IOS memory: piece after the last write: ", "card", state.shared);
}

// The game's image out of the disc drive's place and the card and the USB drive back
// from the piece, whichever RiftWii had let go of and whatever the piece had started of
// them. False, with the reasons, as TakeCard and TakeDrive.
bool EndGameInPiece(std::string& why) {
    const bool drive = usb_held_by_ios_piece(), card = sd_held_by_ios_piece();
    UnmountSharedCard();
    KeepLastWrites();
    ums::Forget();  // RiftWii's own way to the drive through the piece
    bool known = false;
    const s32 cleared = AskAlone(IOSRT_DISC_CLEAR, nullptr, 0, known);
    const auto stop = [&](const PieceDevice& device) {
        s32 stopped = cleared;
        for (int tries = 0; known && cleared == 0 && tries < kStopTries && (tries == 0 || stopped != 0); ++tries)
            stopped = AskAlone(device.stop, nullptr, 0, known, device.limit_ms);
    };
    // The card first, as the log is on it: after a request without an answer nothing
    // more is asked, and a drive can leave one unanswered more easily than the card.
    if (card) stop(kCard);
    if (drive) stop(kDrive);
    if ((!drive || g_drive_turn.is_over()) && (!card || g_card_turn.is_over())) g_piece_has_game = false;
    // Taken back in the same order.
    const bool card_back = !card || TakeCard(why);
    std::string drive_why;
    const bool drive_back = !drive || TakeDrive(drive_why);
    if (!drive_back) why += (why.empty() ? "" : "; ") + drive_why;
    return card_back && drive_back;
}

}  // namespace

std::string IosPieceHeldProblem() {
    return ios_piece_held_problem(sd_held_by_ios_piece(), usb_held_by_ios_piece());
}

std::string IosPieceGameProblem(const LaunchSource& source) {
    const ImageGame& game = source.game;
    if (!IosPieceStarted()) return "no copy with RiftWii's piece runs";
    if (g_piece_kind != IosPiece::Count) return "the piece was started without its detours: use `iosmemory 58 piece count`";
    if (g_piece_ios != kOnlyIos || IOS_GetVersion() != kOnlyIos)
        return "games play through the piece on a copy of IOS58 only, not IOS" + std::to_string(IOS_GetVersion());
    const bool on_usb = source.kind == LaunchSource::Kind::Usb;
    if ((!on_usb && source.kind != LaunchSource::Kind::Sd) || on_usb != (game.device == ImageDevice::Usb))
        return "this is not a game on the SD card or a USB drive";
    const std::string held = IosPieceHeldProblem();
    if (!held.empty()) return held;
    if (on_usb && usb_is_raw_disc())
        return "RiftWii's piece reads USB drives with 512-byte sectors only, and a USB DVD drive's have 2048";
    if (game.gamecube) return "RiftWii's piece plays no GameCube games";
    if (game.share) return "RiftWii's piece can't read a network share";
    const std::string refused = ios_piece_game_problem(game.id);
    if (!refused.empty()) return refused;
    if (game.format != UsbImageFormat::Iso && game.format != UsbImageFormat::Wbfs &&
        game.format != UsbImageFormat::Rvz)
        return "RiftWii's piece plays an ISO, a WBFS or an RVZ only";
    if (!game.checked) return "the game was not opened before the launch";
    return "";
}

bool IosPieceHasGame() { return g_piece_has_game; }
bool IosPieceGameOnUsb() { return g_piece_has_game && g_game_on_usb; }
bool IosPieceHasDrive() { return g_piece_has_game && usb_held_by_ios_piece(); }

namespace {

// Why the game can't have the drive because of what else is on USB, or empty. An
// Xbox 360 pad is read through /dev/usb/ven, as the drive is. Two programs on that
// at once were never tried.
std::string UsbPadProblem() {
    HidPadsPreload(true);
    if (HidPadsXboxPlugged() != 0)
        return "an Xbox 360 controller is plugged in, which needs the same part of IOS as the USB drive: unplug it";
    return "";
}

// The same for the controllers on /dev/usb/hid, once libogc's USB is shut down: on
// an IOS whose hid has no version they are read through /dev/usb/ven too.
std::string UsbHidProblem() {
    // Automatic never reads them beside the drive (boot.cpp, settle_gc_adapter).
    if (CurrentLaunchExtras().gc_adapter != GcAdapterMode::On || usb_hid_present()) return "";
    return "the GameCube adapter and USB controllers can't be read on /dev/usb/hid here, and the USB drive needs the "
           "other way: turn both off";
}

}  // namespace

bool StartIosPieceGame(const ImageGame& game, const D2xFragmentList& map, std::string& error) {
    if (!CheckIosPiece(error)) return false;
    // An RVZ on a drive: the disc's headers are a file on the card, and RiftWii's code
    // beside the game reads the rest from the drive, so the piece needs both.
    const bool needs_drive = game.device == ImageDevice::Usb;
    const bool needs_card = !needs_drive || game.format == UsbImageFormat::Rvz;
    if (needs_drive) {
        error = UsbPadProblem();
        if (!error.empty() || !mount_usb_files(error)) return false;
    }
    // In MEM2 as it goes to IOS, in whole cache lines. Behind the list, two sectors
    // for what names the USB drive.
    constexpr u32 kRoom = (ios_piece::kDiscListBytes + 31) & ~31u;
    std::size_t allocation = kRoom + 2 * IOSRT_SECTOR_BYTES;
    void* const raw = mem::TryMem2Alloc(allocation);
    if (raw == nullptr) {
        error = "no room in MEM2 for the image's list of pieces";
        return false;
    }
    NandBytes room(static_cast<u8*>(raw), &std::free);
    std::size_t bytes = 0;
    if (!put_ios_disc_list(map, needs_card ? IOSRT_ON_CARD : IOSRT_ON_DRIVE, room.get(),
                           ios_piece::kDiscListBytes, bytes, error))
        return false;
    if (needs_drive && !read_usb_sectors(0, 1, room.get() + kRoom)) {
        room.release();  // a request that was given up may still write to it
        error = "RiftWii itself could not read the USB drive's sector 0";
        return false;
    }
    // The real drive still answers. An error is a fact to log too: the game must
    // not need the drive.
    bool inserted = false;
    std::string drive;
    if (!di::open(drive) || !di::cover_status(inserted, drive)) drive = "the drive did not say (" + drive + ")";
    else drive = inserted ? "a disc is in the drive" : "the drive is empty";
    Say("IOS memory: before the game: " + drive);
    Say("IOS memory: " + game.id + " (" + FormatName(game.format) + ") is in " +
        std::to_string(map.entries.size()) + " fragments on the " + (needs_card ? "card, " : "USB drive, ") +
        std::to_string(map.size) + " sectors in all; the list takes " + std::to_string(bytes) + " bytes");
    std::string ignored;
    di::close_partition(ignored);
    g_game_on_usb = !needs_card;
    bool known = true;
    s32 answer = 0;
    const char* step = "";
    if (needs_drive) {
        Say(std::string("IOS memory: RiftWii lets go of the USB drive for good and ") +
            (needs_card ? "reads the game from it through its piece" : "its piece plays the game from it"));
        iosrt_drive drive;
        std::string why;
        if (!LetGoOfDrive(room.get() + kRoom, room.get() + kRoom + IOSRT_SECTOR_BYTES, drive, error) ||
            !(error = UsbHidProblem()).empty()) {
            if (!TakeDrive(why)) error += "; " + why;
            return false;
        }
        std::memcpy(room.get() + kRoom, &drive, sizeof(drive));
        answer = AskAlone(IOSRT_DRIVE_START, &room, sizeof(drive), known, kDriveReplyMs, kRoom);
        step = "start the USB drive";
    }
    if (needs_card && known && answer == 0) {
        Say(std::string("IOS memory: RiftWii lets go of the card for good and its piece plays ") +
            (needs_drive ? "the game's headers" : "the game") + " from it. The log on the card ends here; more lines "
            "follow only if the launch comes back. RiftWii only reads the card through it now");
        if (!LetGoOfCard(error)) {
            std::string why;
            if (needs_drive && !EndGameInPiece(why)) error += "; " + why;
            return false;
        }
        step = "start the card";
        answer = AskAlone(IOSRT_CARD_START, nullptr, 0, known);
    }
    if (known && answer == 0) {
        step = "take the image's list";
        answer = AskAlone(IOSRT_DISC_SET, &room, static_cast<u32>(bytes), known);
    }
    if (known && answer == 0 && (!needs_card || MountSharedCard(error))) {
        g_piece_has_game = true;
        Say("IOS memory: RiftWii's piece answers for the disc drive now");
        return true;
    }
    if (!known || answer != 0)
        error = std::string("RiftWii's piece could not ") + step + " (" + std::to_string(answer) + ")";
    std::string why;
    if (!EndGameInPiece(why)) error += "; " + why;
    SYS_Report("IOS memory: %s\n", error.c_str());
    if (known) LogIosPieceState("after the refusal", ignored);
    return false;
}

bool LetSdWritesThroughPiece(std::uint32_t first, std::uint32_t count, std::vector<Fragment>& keep_out,
                             std::string& error) {
    if (!g_piece_has_game) {
        error = "RiftWii's piece has no game";
        return false;
    }
    // The piece refuses it too (iosrt_image_allow).
    if (g_game_on_usb || usb_held_by_ios_piece() || !sd_held_by_ios_piece()) {
        error = "RiftWii's piece writes to the card only for a game on the card, without a USB drive";
        return false;
    }
    if (sd_kept_unwritten()) {
        error = "an earlier write to the card went wrong, so RiftWii writes nothing more to it";
        return false;
    }
    if (!g_piece_may_write && !CountWritesFromNow(error)) return false;
    // In MEM2 as it goes to IOS, in whole cache lines.
    const std::size_t most_bytes = ios_write_list_bytes(keep_out.size());
    std::size_t allocation = (most_bytes + 31) & ~std::size_t{31};
    void* const raw = mem::TryMem2Alloc(allocation);
    if (raw == nullptr) {
        error = "no room in MEM2 for the places the piece must not write to";
        return false;
    }
    NandBytes room(static_cast<u8*>(raw), &std::free);
    std::size_t list_bytes = 0;
    if (!put_ios_write_list(first, count, keep_out, room.get(), most_bytes, list_bytes, error)) return false;
    Say("IOS memory: A TEST: RiftWii WRITES to the card through its piece from here on, in " + std::to_string(count) +
        " sectors from " + std::to_string(first) + " without the files that are only read (" +
        std::to_string(keep_out.size()) + " places)");
    UnmountSharedCard();
    bool known = false;
    g_piece_may_write = true;  // also when no answer comes
    const s32 answer = AskAlone(IOSRT_WRITES_ALLOW, &room, static_cast<u32>(list_bytes), known);
    if (known && answer == 0) return MountSharedCard(error, true);
    error = "RiftWii's piece did not allow writes (" + std::to_string(answer) + ")";
    iosrt_state state;
    std::string ignored;
    if (known && answer == IOSRT_BAD_REQUEST && ReadPieceState(false, state, ignored) && state.disc.set) {
        const std::size_t places = keep_out.size();
        const std::uint32_t most = ios_write_places(state.disc.pieces);
        if (places > most)
            error += ": the files that are only read are in " + std::to_string(places) +
                     " places on the card and only " + std::to_string(most) + " fit beside the disc's list; copy the " +
                     "game and the packs to the card again, so that they are in fewer pieces";
    }
    return false;
}

bool EndSdWritesThroughPiece(std::string& error) {
    UnmountSharedCard();
    return MountSharedCard(error);
}

bool AskPieceWrites(PieceWrites& out, std::string& error) {
    iosrt_state state;
    if (!ReadPieceState(false, state, error)) return false;
    out = WritesOf(state);
    return true;
}

void ExpectRefusedPieceWrite() { ++g_before_writes.to_be_refused; }

bool TakeLastPieceWrites(PieceWrites& out, bool& known) {
    if (!g_last_writes.was) return false;
    out = g_last_writes.counts;
    known = g_last_writes.known;
    g_last_writes = {};
    return true;
}

void EndIosPieceGame() {
    if (!g_piece_has_game) return;
    std::string why;
    LogIosPieceState("at the end of the launch", why);
    if (!EndGameInPiece(why)) Say("IOS memory: " + why);
}

bool CheckIosPiece(std::string& error) {
    if (g_piece_start_number == 0) return true;
    std::string why;
    if (AskPiece(g_piece_start_number, why)) return true;
    error = "the running IOS" + std::to_string(IOS_GetVersion()) + " could not be shown to have RiftWii's piece: " + why;
    SYS_Report("IOS memory: %s\n", error.c_str());
    return false;
}

bool StartIosFromMemory(int ios, IosPiece piece, bool mismatch_for_test, std::string& error) {
    const bool with_piece = piece != IosPiece::None;
    const bool with_disc = piece == IosPiece::Look || piece == IosPiece::Count;
    if (ios < 3 || ios > 255) {
        error = "IOS number " + std::to_string(ios) + " is not 3 to 255";
        return false;
    }
    if (read32(kAhbProt) != 0xFFFFFFFF) {
        error = "no hardware access (AHBPROT is closed), so IOS's memory cannot be changed";
        return false;
    }

    const int running_ios = IOS_GetVersion();
    IosImage target;
    IosImage running;
    NandBytes target_bytes(nullptr, &std::free);
    u32 target_size = 0;
    std::vector<IosSegment> modules;  // of the target's other files
    IosDiscModule disc;
    {
        IosFiles files("IOS memory");
        if (!files.is_open()) {
            error = "the Wii's filesystem could not be opened";
            return false;
        }
        std::string why;
        if (!LoadImage(files, ios, "target", target_bytes, target_size, target, why)) {
            error = why;
            return false;
        }
        error = ios_image_problem(target);
        if (!error.empty()) {
            error = "IOS" + std::to_string(ios) + " cannot be started from memory: " + error;
            return false;
        }
        if (with_piece) {
            LogImageMap(ios, target);
            if (!files.read_module_segments(ios, modules, disc, why)) {
                error = "target IOS" + std::to_string(ios) + ": " + why;
                return false;
            }
            const std::string memory = ios_piece_memory_problem(target_bytes.get(), target_size, target, modules);
            logf("IOS memory: IOS%d memory for the piece: %s\n", ios, memory.empty() ? "free" : memory.c_str());
            error = ios_piece_problem(target_bytes.get(), target_size, target, modules);
            if (!error.empty()) {
                error = "IOS" + std::to_string(ios) + " cannot take RiftWii's piece: " + error;
                return false;
            }
            error = with_disc ? ios_disc_problem(disc) : "";
            if (!error.empty()) {
                error = "IOS" + std::to_string(ios) + "'s disc drive program is left alone: " + error;
                return false;
            }
        }
        NandBytes running_bytes(nullptr, &std::free);
        u32 running_size = 0;
        if (!LoadImage(files, running_ios, "running", running_bytes, running_size, running, why)) {
            error = why;
            return false;
        }
        if (running.kernel == IosKernel::Unknown) {
            error = "the running IOS" + std::to_string(running_ios) + "'s kernel is not one RiftWii knows";
            return false;
        }
    }

    const u32 image_bytes = ios_image_bytes(target);
    if (image_bytes != target_size) {
        error = "IOS" + std::to_string(ios) + "'s boot content is " + std::to_string(target_size) +
                " bytes, but its header, loader and kernel are " + std::to_string(image_bytes);
        return false;
    }

    // The block, its copy and the answers are in RiftWii's MEM2 (above
    // mem::kMem2Floor): an IOS reload only overwrites the low MEM2 below it,
    // and reload_ios waits out the ~10-30 ms window where MEM2 reads zeroes
    // before it returns. TryMem2Alloc keeps it out of MEM1 and 32-byte
    // aligned, as a cache line.
    const u32 changed_bytes = with_piece ? ios_piece_image_bytes(target) : 0;
    const u32 block_bytes =
        with_piece ? ios_start_block_bytes(image_bytes, changed_bytes) : ios_start_block_bytes(image_bytes);
    std::size_t allocation = block_bytes;
    void* const raw = mem::TryMem2Alloc(allocation);
    if (raw == nullptr) {
        error = "no room in MEM2 for the copy (" + std::to_string(block_bytes) + " bytes)";
        return false;
    }
    NandBytes block(static_cast<u8*>(raw), &std::free);
    const u32 block_address = reinterpret_cast<u32>(block.get());
    if ((block_address & 31) != 0 || block_address < 0x90000000 || block_address >= 0x94000000) {
        error = "the copy's memory is not a 32-byte aligned MEM2 address (" + hex(block_address) + ")";
        return false;
    }
    const u32 arm_address = block_address - 0x80000000u;

    Mem2Open mem2;
    if (!mem2.Open()) {
        error = "MEM2's protection did not turn off";
        return false;
    }

    if (!make_ios_start_block(running, image_bytes, arm_address, block.get(), error)) return false;
    std::memcpy(block.get() + ios_start::kCopyAt, target_bytes.get(), image_bytes);
    const u32 start_number = with_piece ? NewStartNumber() : 0;
    if (with_piece) {
        // Behind the copy, which stays what the loaded image is compared
        // with. Nothing is written past what a reload overwrites anyway.
        IosPieceOptions options;
        options.start_number = start_number;
        if (with_disc) options.disc = &disc;
        options.put_detours = piece == IosPiece::Count;
        // Only with the detours, which are what a game is played with. Without it
        // everything but a changed game image still works.
        if (options.put_detours) {
            u32 checks[kIosSignatureChecks];
            std::string why;
            options.take_any_signature = find_ios_signature_checks(target_bytes.get(), target_size, target, checks, why);
            if (options.take_any_signature)
                logf("IOS memory: the copy for IOS%d is made to take any signature, for game images somebody changed\n", ios);
            else
                logf("IOS memory: the copy for IOS%d will still check signatures, so it won't open a game image somebody "
                     "changed: %s\n", ios, why.c_str());
        }
        if (!put_ios_piece(target_bytes.get(), target_size, target, modules, options,
                           block.get() + ios_changed_image_at(image_bytes), changed_bytes, error) ||
            !use_changed_image(block.get(), changed_bytes, mem::kMem2Floor - 0x80000000u, error)) {
            return false;
        }
        logf("IOS memory: IOS%d gets RiftWii's piece at %s (%u pieces, %u bytes), start number %s\n", ios,
             hex(ios_piece::kAddress).c_str(), static_cast<unsigned>(target.segments.size() + 1),
             static_cast<unsigned>(changed_bytes), hex(start_number).c_str());
    }
    target_bytes.reset();
    if (mismatch_for_test) {
        u8* const last = block.get() + ios_start::kCopyAt + image_bytes - 4;
        put_be32(last, be32(last) ^ 1u);
        logf("IOS memory: test switch: changed the copy's last word (byte %u of %u)\n",
             static_cast<unsigned>(image_bytes - 4), static_cast<unsigned>(image_bytes));
    }
    // The ARM reads the block directly; the PowerPC's dirty lines must reach
    // memory first. No PowerPC instruction cache is involved (the ARM runs
    // the code, and its own cache is handled in the stub).
    DCFlushRange(block.get(), block_bytes);

    u32 change = 0;
    std::string trigger_error;
    const bool triggered = TriggerChangeWord(block.get(), arm_address, change, trigger_error);
    mem2.Restore();
    if (!triggered) {
        logf("IOS memory: hook on IOS%d: %s\n", running_ios, trigger_error.c_str());
        error = "could not hook IOS" + std::to_string(running_ios) + "'s kernel: " + trigger_error;
        return false;
    }
    const std::string hook_answer = describe_ios_change(change);
    logf("IOS memory: hook on IOS%d: %s\n", running_ios, hook_answer.c_str());
    if (change != static_cast<u32>(IosChangeAnswer::Changed)) {
        // change_word parks the idle thread in the block, whether or not it
        // changed the kernel word: keep the block while IOS runs. Without an
        // answer it may still get there, so the block stays then too.
        DisarmBlock(block.get());
        block.release();
        if (change == static_cast<u32>(IosChangeAnswer::None)) {
            logf("IOS memory: no answer in %d ms. IOS%d's idle thread may still run RiftWii's code later, so that "
                 "code stays in memory, called off. If the console hangs, hold POWER, or unplug a Wii U\n",
                 kHookWaitMs, running_ios);
        } else {
            logf("IOS memory: the block stays in MEM2 because IOS%d's idle thread runs there\n", running_ios);
        }
        error = "could not hook IOS" + std::to_string(running_ios) + "'s kernel: " + hook_answer;
        return false;
    }

    // The PPC has not written the block since the flush above. Dropping its
    // lines makes sure that nothing of it is left in the PPC's cache for
    // reload_ios's flush of MEM2 to write over the ARM's answers.
    DCInvalidateRange(block.get(), block_bytes);

    // Whatever comes up now, the last copy's piece is gone. Only a reload that
    // never happened leaves it running (old_kernel below).
    const u32 last_start_number = g_piece_start_number;
    g_piece_start_number = 0;
    LogClose();
    fatUnmount("sd:");
    libogc_sd_stop();
    SYS_Report("IOS memory: IOS%d is started now\n", ios);
    g_announced_block = block.get();
    g_test_ios_announced = SayAnnounced;
    const ReloadResult reload = reload_ios(ios, error, true);
    g_test_ios_announced = nullptr;
    g_announced_block = nullptr;
    g_piece_waiting = false;  // no request outlives a reload
    // reload_ios ends the hold with the old IOS
    if (!sd_held_by_ios_piece() && !usb_held_by_ios_piece()) g_piece_has_game = false;
    if (reload == ReloadResult::Terminal) {
        // What the stub did is told apart here: called and done, or never
        // called. reload_ios only returns this once MEM2 reads back, and as
        // it does itself, this goes to the screen; the debug port has both.
        // Nothing here asks IOS.
        const std::string result =
            "IOS memory: IOS" + std::to_string(ios) + " copy result: " +
            describe_ios_start(ReadBlockWord(block.get(), ios_start::kStartAnswer),
                               ReadBlockWord(block.get(), ios_start::kLoadedAt),
                               ReadBlockWord(block.get(), ios_start::kDifferentAt), image_bytes, changed_bytes);
        std::printf("%s\n", result.c_str());
        SYS_Report("IOS memory: %s\n%s\n", error.c_str(), result.c_str());
        // The console stops here, and what IOS still does is not known: the
        // heap must not write into a block the ARM may be running.
        block.release();
        return false;
    }
    const bool card = libogc_sd_start() && fatMountSimple("sd", sd_interface());
    if (card) LogReopen();
    // Said after a failed reload too: another IOS than the asked one can have
    // come up through RiftWii's code. Read before the undo below runs any more
    // of the block.
    const u32 start = ReadBlockWord(block.get(), ios_start::kStartAnswer);
    const u32 loaded_at = ReadBlockWord(block.get(), ios_start::kLoadedAt);
    const u32 different_at = ReadBlockWord(block.get(), ios_start::kDifferentAt);
    const std::string answer = describe_ios_start(start, loaded_at, different_at, image_bytes, changed_bytes);
    logf("IOS memory: IOS%d copy result: %s\n", ios, answer.c_str());
    if (reload != ReloadResult::Ok) {
        // The reload did not start a new IOS: the old kernel may still run
        // with its next-IOS word pointing at this block. Take the word back
        // before the block goes back to the heap. A new IOS that came up
        // without starting the asked one (g_reload_detail says so) has a
        // kernel of its own, so nothing of ours is in it.
        const bool old_kernel = last_reload_detail().empty() && IOS_GetVersion() == running_ios;
        if (old_kernel) {
            g_piece_start_number = last_start_number;
            Mem2Open undo_protection;
            u32 undo_answer = 0;
            std::string undo_why;
            bool undone = undo_protection.Open();
            // Written even when the protection stayed on: it also calls the
            // block off.
            undo_ios_start_block(block.get());
            DCFlushRange(block.get(), block_bytes);
            if (!undone) {
                undo_why = "MEM2's protection did not turn off";
            } else if (!TriggerChangeWord(block.get(), arm_address, undo_answer, undo_why)) {
                undone = false;
            } else if (undo_answer != static_cast<u32>(IosChangeAnswer::Changed)) {
                undone = false;
                undo_why = describe_ios_change(undo_answer);
            }
            undo_protection.Restore();
            if (undone) {
                logf("IOS memory: the hook on IOS%d was taken out again (%s)\n", running_ios,
                     describe_ios_change(undo_answer).c_str());
            } else {
                logf("IOS memory: the hook on IOS%d could not be taken out (%s)\n", running_ios,
                     undo_why.c_str());
            }
            // Even with the kernel word back, the idle thread runs in the
            // block's park loop: do not give it back to the heap.
            block.release();
            logf("IOS memory: the block stays in MEM2 because IOS%d's idle thread runs there\n", running_ios);
        }
        return false;
    }

    // An IOS runs either way. Anything but the expected answer fails the
    // command, so that a script stops here and no game run on the installed
    // IOS passes for one on the copy.
    const IosStartAnswer expected = mismatch_for_test ? IosStartAnswer::Different : IosStartAnswer::Swapped;
    if (start != static_cast<u32>(expected)) {
        error = "IOS" + std::to_string(ios) + (mismatch_for_test ? " did not refuse the changed copy: "
                                                                 : " was not started from the copy: ") + answer;
        return false;
    }
    if (!card) {
        error = "IOS" + std::to_string(ios) + " started, but the SD card could not be mounted again";
        return false;
    }
    if (!with_piece) return true;
    if (mismatch_for_test) {
        // The installed IOS runs, so nothing may answer.
        s32 handle = 0;
        if (!OpenPiece(handle)) {
            error = "the installed IOS did not answer the open of " + std::string(ios_piece::kDeviceName) + " in time";
            return false;
        }
        if (handle >= 0) ClosePiece(handle);
        logf("IOS memory: %s in the installed IOS%d: %d\n", ios_piece::kDeviceName, ios, static_cast<int>(handle));
        if (handle == kNoSuchDevice) return true;
        error = std::string(ios_piece::kDeviceName) + " is there in the installed IOS (" + std::to_string(handle) + ")";
        return false;
    }
    if (!AskPiece(start_number, error)) {
        error = "IOS" + std::to_string(ios) + " started from the changed copy, but " + error;
        return false;
    }
    if (with_disc) {
        iosrt_state state;
        if (!ReadPieceState(true, state, error)) return false;
        SayState("after the start", state);
        const u32 wanted = piece == IosPiece::Count ? IOSRT_INSTALLED : IOSRT_ONLY_LOOKED;
        if (state.detour != wanted) {
            error = "IOS" + std::to_string(ios) + " runs with RiftWii's piece, but " + DetourText(state.detour);
            return false;
        }
    }
    g_piece_start_number = start_number;
    g_piece_kind = piece;
    g_piece_ios = ios;
    return true;
}

}  // namespace riftwii::wii

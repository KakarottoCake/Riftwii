// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pieceagain.hpp"

#include <fat.h>
#include <gccore.h>
#include <ogc/machine/processor.h>
#include <wiiuse/wpad.h>

#include <cerrno>
#include <cstdio>

#include "console.hpp"
#include "d2xsd.hpp"
#include "ios_reload.hpp"
#include "log.hpp"
#include "riftwii/fat32.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kRequestFile = "sd:/riftwii/restart.txt";
constexpr std::size_t kRequestBytes = 512;

std::string g_game;
bool g_answered_by_test_card = false;

// Within what a 4:3 TV shows of the picture's 640 points, of which a letter takes 8: from 60 to 572.
void Say(const std::string& text) {
    std::printf("%s", console_text(text, 64, 5).c_str());
    SYS_Report("%s\n", text.c_str());
}

// The first bytes of a file. False when it can't be read; Present once it could be opened.
bool ReadStart(const char* path, std::string& text, PieceFileSeen& seen) {
    text.clear();
    errno = 0;
    FILE* const file = std::fopen(path, "rb");
    seen = file != nullptr ? PieceFileSeen::Present
           : errno == ENOENT || errno == ENOTDIR ? PieceFileSeen::Absent : PieceFileSeen::Unknown;
    if (file == nullptr) return false;
    text.resize(kRequestBytes);
    text.resize(std::fread(&text[0], 1, text.size(), file));
    const bool good = std::ferror(file) == 0;
    std::fclose(file);
    return good;
}

// Dolphin running the console's real IOS has no /dev/dolphin, which running_in_dolphin asks
// for. What gives it away there is that it has no data cache: a line that was changed and then
// invalidated keeps the change, and memory has it at once. A processor with a cache drops the
// change every time but one in which the line happened to be written out just then.
bool NoDataCache() {
    alignas(32) volatile u32 line[8] = {};
    volatile u32* const memory = static_cast<volatile u32*>(MEM_K0_TO_K1(const_cast<u32*>(line)));
    bool none = true;
    for (u32 i = 1; i <= 64; ++i) {
        u32 level;
        _CPU_ISR_Disable(level);
        line[0] = ~i;
        DCFlushRange(const_cast<u32*>(line), sizeof(line));
        line[0] = i;
        none = memory[0] == i && none;
        DCInvalidateRange(const_cast<u32*>(line), sizeof(line));
        none = line[0] == i && none;
        _CPU_ISR_Restore(level);
    }
    return none;
}

// The question's picture, in MEM2, and only as long as the question is there: no part of a
// launch knows of it, so a pack's memory patch could go into it while the log is still written
// on it, and the menu would have that much less. From the arena's high end, as the heap grows
// from the low one.
u32 g_picture = 0, g_picture_end = 0;
void TakePictureInMem2() {
    VIDEO_Init();
    const u32 bytes = (VIDEO_GetFrameBufferSize(VIDEO_GetPreferredMode(nullptr)) + 31) & ~31u;
    u32 level;
    _CPU_ISR_Disable(level);
    const u32 lo = reinterpret_cast<u32>(SYS_GetArena2Lo());
    const u32 hi = reinterpret_cast<u32>(SYS_GetArena2Hi());
    if (g_picture == 0 && lo <= hi && bytes + 32 <= hi - lo) {
        g_picture = (hi - bytes) & ~31u;
        g_picture_end = hi;
        SYS_SetArena2Hi(reinterpret_cast<void*>(g_picture));
    }
    _CPU_ISR_Restore(level);
    if (g_picture == 0) return;  // ConsoleStart takes one in MEM1, which stays
    DCInvalidateRange(reinterpret_cast<void*>(g_picture), bytes);
    ConsoleUsePicture(reinterpret_cast<void*>(g_picture));
}
// Once nothing shows it or writes to it any more.
void GivePictureBack() {
    u32 level;
    _CPU_ISR_Disable(level);
    if (g_picture != 0 && reinterpret_cast<u32>(SYS_GetArena2Hi()) == g_picture) {
        SYS_SetArena2Hi(reinterpret_cast<void*>(g_picture_end));
        g_picture = 0;
    }
    _CPU_ISR_Restore(level);
}

bool ReadBlocks(std::uint64_t first, std::uint32_t count, std::uint8_t* to) {
    return first <= 0xFFFFFFFFull && sd_interface()->readSectors(static_cast<sec_t>(first), count, to);
}

class CardFile final : public ByteSource {
public:
    CardFile(const Fat32Volume& volume, const Fat32File& file) : volume_(volume), file_(file) {}
    std::uint64_t size() const override { return file_.entry.size; }
    bool read(std::uint64_t offset, std::uint8_t* out, std::size_t length) const override {
        return volume_.read(file_, offset, out, length);
    }

private:
    const Fat32Volume& volume_;
    const Fat32File& file_;
};

// Empty when the file that the request names still is its game.
std::string ImageProblem(const Fat32Volume& volume, const std::vector<std::string>& args, const std::string& game) {
    std::string path;
    for (const std::string& arg : args)
        if (arg.compare(0, 5, "path=") == 0) path = arg.substr(5);
    Fat32File file;
    std::string error;
    if (path.compare(0, 4, "sd:/") != 0 || !volume.lookup(path.substr(3), file, error) || file.entry.is_directory)
        return "the game's file " + path + " can't be found or read";
    return piece_image_problem(CardFile(volume, file), path.substr(path.find_last_of('/') + 1), game);
}

// One controller. A button that was held before this looked, or that turned a Wii Remote on,
// is no answer: all must have been up for half a second.
struct Pressed {
    int up = 0;
    u32 operator()(bool there, u32 held) {
        if (!there) return up = 0;
        if (up >= 30) {
            if (held != 0) up = 0;
            return held;
        }
        up = held == 0 ? up + 1 : 0;
        return 0;
    }
};

// Without a time limit.
PieceAnswer AskPlayer(bool may_start) {
    PAD_Init();
    WPAD_Init();
    Pressed pads[4], remotes[4];
    PieceAnswer answer = PieceAnswer::None;
    while (answer == PieceAnswer::None) {
        VIDEO_WaitVSync();
        const u32 connected = PAD_ScanPads();
        WPAD_ScanPads();
        u32 pad = 0, remote = 0;
        for (int i = 0; i < 4; ++i) {
            u32 type = 0;
            pad |= pads[i]((connected & (1u << i)) != 0, PAD_ButtonsHeld(i));
            remote |= remotes[i](WPAD_Probe(i, &type) == WPAD_ERR_NONE, WPAD_ButtonsHeld(i));
        }
        answer = piece_buttons_answer(
            (pad & PAD_BUTTON_A) != 0 || (remote & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A)) != 0,
            (pad & PAD_BUTTON_B) != 0 || (remote & (WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B)) != 0,
            (pad & PAD_BUTTON_START) != 0 || (remote & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME)) != 0, may_start);
    }
    WPAD_Shutdown();
    return answer;
}

class Card : public PieceAgainCard {
public:
    Card(bool (*mount)(const DISC_INTERFACE*), std::vector<std::string>& args) : mount_(mount), args_(args) {}

    bool mount_to_read() override { return Mount(sd_interface_only_read()); }
    bool mount_to_write() override { return Mount(sd_interface()); }
    void unmount() override { fatUnmount("sd:"); }

    PieceRequestFound look(std::string& why) override {
        std::string text;
        PieceFileSeen seen = PieceFileSeen::Unknown;
        if (!ReadStart(kRequestFile, text, seen)) return unread_piece_request(seen, ReadBlocks, why);
        const PieceRequestFound found = find_piece_request(text, args_, why);
        if (found != PieceRequestFound::Whole) return found;
        Fat32Volume volume;
        std::string error;
        if (!Fat32Volume::mount(ReadBlocks, volume, error)) {
            why = is_small_fat_card(ReadBlocks) ? "the card is FAT12 or FAT16, and a request is only ever made on a FAT32 one"
                                                : "the card's file system can't be read (" + error + ")";
            return PieceRequestFound::Refused;
        }
        std::uint32_t serial = 0;
        if (!read_fat32_serial(ReadBlocks, volume, serial)) {
            why = "the card's serial number can't be read";
            return PieceRequestFound::Refused;
        }
        if (!take_piece_request(args_, serial, request, why)) return PieceRequestFound::Refused;
        why = ImageProblem(volume, args_, request.game);
        return why.empty() ? PieceRequestFound::Whole : PieceRequestFound::Refused;
    }

    PieceAnswer ask(PieceRequestFound found, const std::string& why) override {
        const bool may_start = found == PieceRequestFound::Whole;
        TakePictureInMem2();
        ConsoleStart(false);
        LogEchoToScreen(false);  // only the question is on it
        std::printf("\n");
        const std::string title = may_start ? GameTitleOnCard(request.game) : "";
        Say(piece_question_text(found, title.empty() ? request.game : title + " (" + request.game + ")", why));
        std::string file;
        PieceFileSeen seen = PieceFileSeen::Unknown;
        PieceAnswer answer = PieceAnswer::None;
        if (ReadStart(RIFTWII_PIECE_AGAIN_FILE, file, seen)) {
            const bool in_dolphin = running_in_dolphin() || NoDataCache();
            answer = piece_file_answer(file, in_dolphin, may_start);
            if (!in_dolphin) Say("Piece request: " RIFTWII_PIECE_AGAIN_FILE " is ignored: this is not Dolphin");
        }
        g_answered_by_test_card = answer != PieceAnswer::None;
        const bool fail = answer == PieceAnswer::Start && file == "fail";
        if (fail) fail_next_sd_write();
        if (!g_answered_by_test_card) answer = AskPlayer(may_start);
        Say(std::string("Piece request: the answer is ") +
            (answer == PieceAnswer::Start ? "yes" : answer == PieceAnswer::Menu ? "menu" : "leave") +
            (g_answered_by_test_card ? ", from the test card's file" : "") + (fail ? ", and the next write fails on purpose" : ""));
        return answer;
    }

    // One that is not there any more is as good.
    bool remove_request() override { return std::remove(kRequestFile) == 0 || errno == ENOENT; }

    bool request_is_gone() override {
        return libogc_sd_start() && piece_request_gone(ReadBlocks, [this] {
                   std::string text;
                   PieceFileSeen seen = PieceFileSeen::Unknown;
                   const bool gone = mount_to_read() && !ReadStart(kRequestFile, text, seen) && seen == PieceFileSeen::Absent;
                   unmount();
                   return gone;
               });
    }

    bool write_failed() override { return sd_write_failed(); }
    void first_failure_ends_writes(bool on) override { first_failed_sd_write_ends_all(on); }
    void write_nothing_more() override { keep_sd_unwritten(); }

    PieceRequest request;

private:
    bool Mount(const DISC_INTERFACE* card) {
        fatUnmount("sd:");
        return mount_(card);
    }

    bool (*mount_)(const DISC_INTERFACE*);
    std::vector<std::string>& args_;
};

}  // namespace

PieceAgain MountAndAskPieceAgain(bool (*mount)(const DISC_INTERFACE* card), std::vector<std::string>& args) {
    Card card(mount, args);
    std::string why;
    const PieceAgain again = piece_again(card, why);
    if (again == PieceAgain::Start || again == PieceAgain::Menu)
        Say("Piece request: it is off the card, which was read back");
    if (again == PieceAgain::Start) {
        g_game = card.request.game;
        if (g_picture != 0) ConsoleStart(true);  // the launch's own picture, as at any other start of one
        else LogEchoToScreen(true);              // the question had that one
        GivePictureBack();
    } else if (again == PieceAgain::Menu) {
        ConsoleLeavePicture();
        GivePictureBack();
    }
    if (again == PieceAgain::Failed) {
        std::printf("\x1b[2J\x1b[3;0H");
        Say("Piece request: NOT TAKEN: " + why +
            ". THE CARD MAY BE DAMAGED: check it for errors on a computer.\n\n"
            "B or HOME: leave RiftWii. It writes nothing more to the card.");
        if (!g_answered_by_test_card) AskPlayer(false);
    }
    return again;
}

PieceLateCard MountUnlessPieceAsks(bool (*mount)(const DISC_INTERFACE* card)) {
    std::vector<std::string> args;
    Card card(mount, args);
    return piece_mount_without_asking(card);
}

void SayPieceQuestionLeaves(const char* where) { Say(std::string("Piece request: leaving RiftWii for ") + where); }

bool TakePieceAgain(std::string& game) {
    game.swap(g_game);
    g_game.clear();
    return !game.empty();
}

bool PieceAgainAnsweredByTestCard() { return g_answered_by_test_card; }

}  // namespace riftwii::wii

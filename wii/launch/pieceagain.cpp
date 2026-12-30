// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pieceagain.hpp"

#include <fat.h>
#include <gccore.h>
#include <wiiuse/wpad.h>

#include <cstdio>
#include <strings.h>

#include "console.hpp"
#include "d2xsd.hpp"
#include "log.hpp"
#include "riftwii/fat32.hpp"
#include "riftwii/iospiece.hpp"
#include "riftwii/launchargs.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {
namespace {

constexpr const char* kRequestFile = "sd:/riftwii/restart.txt";
constexpr const char* kRequestOnCard = "/riftwii/restart.txt";
constexpr std::size_t kRequestBytes = 512;

std::string g_game;
bool g_answered_by_test_card = false;

void Say(const std::string& line) {
    std::printf("%s\n", line.c_str());
    SYS_Report("%s\n", line.c_str());
}

std::string ReadStart(const char* path) {
    std::string text(kRequestBytes, '\0');
    FILE* const file = std::fopen(path, "rb");
    if (file == nullptr) return std::string();
    text.resize(std::fread(&text[0], 1, text.size(), file));
    std::fclose(file);
    return text;
}

bool ReadRequest(std::vector<std::string>& args) {
    return launch_lines_from_text(ReadStart(kRequestFile), args) && has_piece_request(args);
}

bool MountAgain(const DISC_INTERFACE* card) {
    fatUnmount("sd:");
    return libogc_sd_start() && fatMountSimple("sd", card);
}

PieceAgain OnlyMenu() {
    keep_sd_unwritten();
    if (!MountAgain(sd_interface())) Say("The card could not be mounted again.");
    LogEchoToScreen(false);
    return PieceAgain::MenuOnly;
}

bool ReadBlocks(std::uint64_t first, std::uint32_t count, std::uint8_t* to) {
    return first <= 0xFFFFFFFFull && sd_interface()->readSectors(static_cast<sec_t>(first), count, to);
}

std::uint32_t CardSerial() {
    Fat32Volume volume;
    std::string error;
    alignas(32) u8 first[kFatBlockBytes];
    if (!Fat32Volume::mount(ReadBlocks, volume, error) || !ReadBlocks(volume.geometry().volume_lba, 1, first)) return 0;
    return fat32_serial(first);
}

// Off the card, so that no later start finds it, and looked up without libfat, whose cache
// would answer.
bool TakeRequestOff(std::string& error) {
    if (!MountAgain(sd_interface())) {
        error = "the card could not be mounted again";
        return false;
    }
    const bool removed = std::remove(kRequestFile) == 0;
    fatUnmount("sd:");
    Fat32Volume volume;
    Fat32File found;
    bool missing = false;
    if (!libogc_sd_start() || !Fat32Volume::mount(ReadBlocks, volume, error)) {
        error = "the card could not be read back";
        return false;
    }
    if (volume.lookup(kRequestOnCard, found, missing, error) || !missing || !removed) {
        error = "restart.txt could not be deleted from the card";
        return false;
    }
    if (fatMountSimple("sd", sd_interface())) return true;
    error = "the card could not be mounted again";
    return false;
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

// Without a time limit. `may_start`: whether A is an answer.
bool PlayerSaysYes(bool may_start) {
    PAD_Init();
    WPAD_Init();
    Pressed pads[4], remotes[4];
    bool yes = false, no = false;
    while (!yes && !no) {
        VIDEO_WaitVSync();
        const u32 connected = PAD_ScanPads();
        WPAD_ScanPads();
        for (int i = 0; i < 4; ++i) {
            u32 type = 0;
            const u32 pad = pads[i]((connected & (1u << i)) != 0, PAD_ButtonsHeld(i));
            const u32 remote = remotes[i](WPAD_Probe(i, &type) == WPAD_ERR_NONE, WPAD_ButtonsHeld(i));
            if ((pad & (PAD_BUTTON_B | PAD_BUTTON_START)) != 0 ||
                (remote & (WPAD_BUTTON_B | WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_B | WPAD_CLASSIC_BUTTON_HOME)) != 0)
                no = true;
            if (may_start && ((pad & PAD_BUTTON_A) != 0 || (remote & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A)) != 0))
                yes = true;
        }
    }
    WPAD_Shutdown();
    return yes && !no;
}

}  // namespace

PieceAgain AskPieceAgain(std::vector<std::string>& args) {
    if (!ReadRequest(args)) return PieceAgain::NoRequest;
    ConsoleStart(false);
    PieceRequest request;
    std::string error;
    const bool only_read = MountAgain(sd_interface_only_read());
    if (!only_read) error = "the card could not be mounted for reading only";
    const bool good = only_read && take_piece_request(args, CardSerial(), request, error);
    if (!good) {
        Say("Piece request: NOT TAKEN: " + error + ". Nothing was written to the card.\n\n"
            "On this card is a request to start a game again with RiftWii's own program in IOS and writes to the card "
            "allowed.\nDelete riftwii/restart.txt on a computer to be rid of it. If you do not know where it comes from, "
            "check the card for errors there too.\n\n"
            "B or HOME: RiftWii's menu. The card is only read then, and no game starts.");
        PlayerSaysYes(false);
        return OnlyMenu();
    }
    const std::string title = GameTitleOnCard(request.game);
    Say("Piece request: ASKING: start " + (title.empty() ? request.game : title + " (" + request.game + ")") +
        " again, with writes to the SD card allowed?\n\n"
        "It played through RiftWii's own program in IOS, which may write to this card. This is a test: the card may be "
        "lost.\n\n"
        "If the game did not reset itself just now (the power went, or it froze), THE CARD MAY BE DAMAGED: "
        "check it for errors on a computer first.\n\n"
        "A: start it again, with writes to the card allowed.\n"
        "B or HOME: RiftWii's menu. The card is only read then, no game starts, and the next start asks again. "
        "Delete riftwii/restart.txt on a computer to be rid of the question.");
    const std::string answer = ReadStart(RIFTWII_PIECE_AGAIN_FILE);
    g_answered_by_test_card = answer == "yes" || answer == "no";
    const bool yes = g_answered_by_test_card ? answer == "yes" : PlayerSaysYes(true);
    Say(std::string("Piece request: the answer is ") + (yes ? "yes" : "no") +
        (g_answered_by_test_card ? ", from the test card's file" : ""));
    if (!yes) return OnlyMenu();
    if (!TakeRequestOff(error)) {
        Say("Piece request: NOT TAKEN: " + error + ". THE CARD MAY BE DAMAGED: check it on a computer.\n\n"
            "B or HOME: RiftWii's menu. The card is only read then, and no game starts.");
        keep_sd_unwritten();
        PlayerSaysYes(false);
        return OnlyMenu();
    }
    Say("Piece request: it is off the card, which was read back");
    g_game = request.game;
    return PieceAgain::Start;
}

bool KeepCardWithPieceRequest() {
    std::vector<std::string> args;
    if (!ReadRequest(args)) return true;
    keep_sd_unwritten();
    return MountAgain(sd_interface());
}

bool TakePieceAgain(std::string& game) {
    game.swap(g_game);
    g_game.clear();
    return !game.empty();
}

bool PieceAgainAnsweredByTestCard() { return g_answered_by_test_card; }

bool CardOnlyReadProblem(std::string& error) {
    if (!sd_kept_unwritten()) return false;
    error = "RiftWii only reads the SD card until it is started again, so no game starts";
    return true;
}

}  // namespace riftwii::wii

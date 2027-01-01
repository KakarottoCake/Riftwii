// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-FileCopyrightText: 2025 Techflash (NPLL) <https://github.com/Wii-Linux/NPLL>
// SPDX-FileCopyrightText: 2022-2023 Palapeli (saoirse) <https://github.com/mkwcat/saoirse>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

#include "usbcatalog.hpp"

// Starting a copy of an installed IOS from MEM2 (docs/OWN_IOS.md), unchanged or
// with a small piece of RiftWii's own in it. Test builds only: autorun's
// `iosmemory <ios> [piece [look|count]] [mismatch]`. It reads the IOS as ES would load it,
// hooks the running kernel's next-IOS call, reloads the IOS, and logs whether
// the copy or the installed image started.
namespace riftwii::wii {

// What of RiftWii's goes into the copy.
enum class IosPiece {
    None,
    Alone,  // the piece answers, and touches nothing of the IOS's own
    Look,   // it also finds the disc drive's program when the kernel loads it, and checks it
    Count,  // it also puts its detours in there, which count what goes by and pass it on,
            // or answer it from a game's image on the card or the USB drive (StartIosPieceGame)
};

// `mismatch_for_test` changes one word of the copy so the stub must refuse it
// and leave the normal reload in place. True only when the copy was put in
// place, or refused under `mismatch_for_test`; any other answer is an error,
// though an IOS usually runs then too. With a `piece` the copy that goes in has
// riftwii/iospiece.hpp's, and it is true only when that then answers (or, under
// `mismatch_for_test`, is not there) and says that it did what was asked.
bool StartIosFromMemory(int ios, IosPiece piece, bool mismatch_for_test, std::string& error);

// Whether the last StartIosFromMemory started a copy with the piece. Only a Wii
// game's launch asks it again, so autorun refuses the others then.
bool IosPieceStarted();

// Whether that copy's piece knows the disc drive's program. A game's launch keeps
// the copy running then, whichever IOS the game asks for.
bool IosPieceHasDisc();

// Logs what that piece has seen up to now, and also sends it to the debug port:
// `when` says at which point. Does nothing when no piece was started. While it has
// a game, false unless the drive's program has read that and nothing failed.
bool LogIosPieceState(const char* when, std::string& error);

// A line for the log and the debug port: once the piece has the card, the log can't
// be written and only the port keeps it.
void SayWithIosPiece(const std::string& line);

// Has the piece read parts of a file's sectors from the card, and compares them
// with RiftWii's own reads of the same. RiftWii lets go of the card meanwhile, so
// `sd:` is mounted anew after it; when the piece may still have the card it stays
// away. Nothing is written to the card but the log.
bool CompareIosCard(const std::string& path, std::string& error);

// The same with a file on the USB drive (its usb: path). libogc's USB driver is shut
// down meanwhile, and stays so when the piece may still have the drive. Nothing is
// written to the drive, and the piece has no way to.
bool CompareIosUsb(const std::string& path, std::string& error);

// Why that piece can't play this game from the card or the USB drive, or empty. Asked before
// anything is changed.
std::string IosPieceGameProblem(const LaunchSource& source);

// Why no launch at all may start now: an earlier one could not get the card or the drive
// back from the piece. Empty otherwise. Only asked before a launch lets go of them itself.
std::string IosPieceHeldProblem();

// Gives the piece the card or the USB drive with the game's image, which is in the
// disc drive's place from then on. With an ISO or a WBFS on a USB drive the piece gets the
// drive, and the card stays RiftWii's as for a disc. With an RVZ there it gets both.
// While it has the drive, libogc's USB stays off, and packs on the drive or the RVZ are
// read through the piece (ums::Open). Refused, each with its reason: more than one drive
// that fits, and controllers that would need /dev/usb/ven as the drive does.
// While it has the card, the log on it has ended: later lines are on screen and on the
// debug port, and reach the log only when the card comes back. After a refusal RiftWii
// has the devices again, unless the piece may still have them.
// `map` is what the drive's program sees as the disc: the game's own fragments, or an
// RVZ's headers (prepare_piece_image).
bool StartIosPieceGame(const ImageGame& game, const D2xFragmentList& map, std::string& error);

// Whether the piece answers for the disc drive now.
bool IosPieceHasGame();
// The same, and what it answers with is on the USB drive.
bool IosPieceGameOnUsb();
// The same, and it has the USB drive, if only for an RVZ on it: RiftWii's code beside the
// game reads that one, and the disc's headers are on the card.
bool IosPieceHasDrive();

// For piecewrite.hpp alone, with a game from the card in the piece, which must not have the
// USB drive: the card is mounted anew so that
// writes go through the piece, which takes them inside of these sectors and never in one
// of `keep_out`, all of the game's files and more, which it puts in order. EndIosPieceGame ends it. After a
// failure `sd:` may be gone until then.
bool LetSdWritesThroughPiece(std::uint32_t first, std::uint32_t count, std::vector<Fragment>& keep_out,
                             std::string& error);
// The card mounted anew, for reading only: what was written is on it then, and what is
// read comes from it. The piece still takes writes, but none of RiftWii's own.
bool EndSdWritesThroughPiece(std::string& error);
// What the piece counted since writes were let through to it: writes it refused, did (and
// their sectors) and could not do, tries that went wrong, good ones the card had to be told
// were over, and whether it writes no more after one it isn't sure of.
struct PieceWrites {
    std::uint32_t refused = 0, done = 0, sectors = 0, failed = 0, tried_again = 0, told_to_stop = 0;
    bool stopped = false;
    // None failed or was refused, on RiftWii's side either, but for those that were to be.
    bool all_well = false;
};
bool AskPieceWrites(PieceWrites& out, std::string& error);
// The next write is one the piece has to refuse.
void ExpectRefusedPieceWrite();
// The last word on a turn with writes, after EndIosPieceGame: what the piece counted once
// libfat had let go of the card, so with all it had kept back. False when no such turn
// was, or the piece did not say (`known`), so nobody knows. When not all went well,
// RiftWii has already stopped writing to the card for good (keep_sd_unwritten, d2xsd.hpp).
bool TakeLastPieceWrites(PieceWrites& out, bool& known);

// Takes the card or the drive back after a launch that came back. Nothing when the piece has
// no game.
void EndIosPieceGame();

// Asks the piece again, for a launch: false, with the reason, when the last
// StartIosFromMemory started one and the running IOS does not have it any more.
// True without asking when none was started.
bool CheckIosPiece(std::string& error);

}  // namespace riftwii::wii

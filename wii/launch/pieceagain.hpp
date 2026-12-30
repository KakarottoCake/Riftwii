// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

// Test builds only. A game that played through RiftWii's piece in IOS with writes to the card
// allowed leaves a request in sd:/riftwii/restart.txt at its own Reset (iospiece.hpp,
// PieceRequest). It can also be there without one: after a power cut, or when the write of
// the request got no answer. So RiftWii never takes it up by itself.
#define RIFTWII_PIECE_AGAIN_FILE "sd:/riftwii/test/piece_again"

namespace riftwii::wii {

enum class PieceAgain {
    NoRequest,  // none on the card: RiftWii starts as ever
    Start,      // the player said yes, and the request is off the card, which was read back
    MenuOnly,   // no, or a request that can't be taken: the card is only read, and no game starts
};

// With the card mounted, before anything else could write to it. With a request there the card
// is only read until the player has answered, however long that takes. `args` is the launch
// without the piece's line, for Start.
// In Dolphin nobody can answer: a test card's RIFTWII_PIECE_AGAIN_FILE with just `yes` or
// `no` in it does. No other card may have that file.
PieceAgain AskPieceAgain(std::vector<std::string>& args);
// For a card that was mounted too late to ask: with a request on it, it is only read from
// here on. False when it could not be mounted again.
bool KeepCardWithPieceRequest();

// Whether this start is one that was answered with yes, and for which game. True once.
bool TakePieceAgain(std::string& game);
bool PieceAgainAnsweredByTestCard();

// Why no game may start: RiftWii may not write to the card any more, and what runs beside a
// game would.
bool CardOnlyReadProblem(std::string& error);

}  // namespace riftwii::wii

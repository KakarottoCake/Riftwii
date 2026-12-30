// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <ogc/disc_io.h>

#include <string>
#include <vector>

#include "riftwii/iospiece.hpp"

// Test builds only. A game that played through RiftWii's piece in IOS with writes to the card
// allowed leaves a request in sd:/riftwii/restart.txt at its own Reset (iospiece.hpp,
// PieceRequest). It can also be there without one: after a power cut, or when the write of
// the request got no answer. So RiftWii never takes it up by itself.
// In Dolphin nobody can answer: there, and nowhere else, a test card's file with just `yes`,
// `menu` or `leave` in it does.
#define RIFTWII_PIECE_AGAIN_FILE "sd:/riftwii/test/piece_again"

namespace riftwii::wii {

// Mounts the card as sd: for RiftWii's start, with a request on it only after the player has
// answered, however long that takes (iospiece.hpp, piece_again). `mount` mounts it through
// that interface. `args` is the launch without the piece's line, for Start. After Leave and
// Failed the caller has to leave RiftWii.
PieceAgain MountAndAskPieceAgain(bool (*mount)(const DISC_INTERFACE* card), std::vector<std::string>& args);
// For a card that comes while the menu is open: false, and the card left alone, when it has a
// request on it or a restart.txt that nobody can read. RiftWii's next start asks.
bool MountUnlessPieceAsks(bool (*mount)(const DISC_INTERFACE* card));
// Says so below the question and on the debug port.
void SayPieceQuestionLeaves(const char* where);

// Whether this start is one that was answered with Start, and for which game. True once.
bool TakePieceAgain(std::string& game);
bool PieceAgainAnsweredByTestCard();

}  // namespace riftwii::wii

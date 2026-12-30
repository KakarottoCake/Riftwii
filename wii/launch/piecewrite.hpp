// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "riftwii/fat32.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/iospiece.hpp"
#include "riftwii/usbgame.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {

// What an autorun line has to say after `piecewritetest`.
inline constexpr char kPieceWriteConsent[] = "this card may be lost";

// And after `launch`, for a game that plays through the piece: it writes to the card then
// for as long as the game runs, which RiftWii can't watch.
inline constexpr char kPieceSaveConsent[] = "with saves on the card, this card may be lost";

// Set for one launch: by autorun after those words, and for the game that such a launch
// started and that then reset itself. Everything else leaves it off: the
// piece then only reads the card, and launches with saves on it are refused.
bool PieceSavesAllowed();
// `launch` with that set to `allowed`, which it is not before or after. When it comes back
// and not every write surely went well, this does not: RiftWii says so and leaves
// (cardindoubt.hpp).
bool LaunchWithPieceSaves(bool allowed, std::string& error, const std::function<bool()>& launch);

// Where the piece may write (PieceWritePlaces, iospiece.hpp), without the game's own files
// and what the packs' entries read of the card, which must hold the game. The piece must
// have the game already.
bool FindPieceWritePlaces(const ImageGame& game, const std::vector<rt_entry>& entries, PieceWritePlaces& out,
                          std::string& error);

// Around what RiftWii itself writes for a game's saves before it starts. Begin mounts the
// card with writes through the piece. End mounts it for reading only, so that nothing of
// RiftWii's is left to be written, and is false unless every write went well; from then on
// only the code beside the game writes. The log on the card stays closed. The places are
// only needed for Begin, which empties their list.
bool BeginPieceSaves(PieceWritePlaces& places, std::string& error);
bool EndPieceSaves(std::string& error);

// Autorun's `piecewritetest` (test builds only, docs/OWN_IOS.md), which has RiftWii's
// piece in IOS WRITE to the card without starting the game: with the picked game in the piece,
// asks for writes that must be refused, then makes, changes, renames and deletes files
// in sd:/riftwii/piecewrite, and reads them back through the piece and again through
// RiftWii's own driver. False when anything came back different. When a write failed, or one
// that must be refused was not, the card may be damaged: RiftWii says so and leaves.
bool RunPieceWriteTest(const LaunchSource& source, std::string& error);

}  // namespace riftwii::wii

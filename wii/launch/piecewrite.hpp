// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "usbcatalog.hpp"

namespace riftwii::wii {

// What an autorun line has to say after `piecewritetest`.
inline constexpr char kPieceWriteConsent[] = "this card may be lost";

// Autorun's `piecewritetest` (test builds only, docs/OWN_IOS.md), the only thing that
// ever has RiftWii's piece in IOS WRITE to the card: with the picked game in the piece,
// asks for writes that must be refused, then makes, changes, renames and deletes files
// in sd:/riftwii/piecewrite, and reads them back through the piece and again through
// RiftWii's own driver. It ends without starting the game. False when a write that must
// be refused was not, one failed (the card may be damaged then, and `error` says so), or
// anything came back different.
bool RunPieceWriteTest(const LaunchSource& source, std::string& error);

}  // namespace riftwii::wii

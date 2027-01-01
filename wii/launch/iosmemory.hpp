// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-FileCopyrightText: 2025 Techflash (NPLL) <https://github.com/Wii-Linux/NPLL>
// SPDX-FileCopyrightText: 2022-2023 Palapeli (saoirse) <https://github.com/mkwcat/saoirse>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

// Starting a copy of an installed IOS from MEM2 (docs/OWN_IOS.md), unchanged or
// with a small piece of RiftWii's own in it. Test builds only: autorun's
// `iosmemory <ios> [piece] [mismatch]`. It reads the IOS as ES would load it,
// hooks the running kernel's next-IOS call, reloads the IOS, and logs whether
// the copy or the installed image started.
namespace riftwii::wii {

// `mismatch_for_test` changes one word of the copy so the stub must refuse it
// and leave the normal reload in place. True only when the copy was put in
// place, or refused under `mismatch_for_test`; any other answer is an error,
// though an IOS usually runs then too. With `with_piece` the copy that goes in
// has riftwii/iospiece.hpp's piece, and it is true only when that piece then
// answers (or, under `mismatch_for_test`, is not there).
bool StartIosFromMemory(int ios, bool with_piece, bool mismatch_for_test, std::string& error);

// Whether the last StartIosFromMemory started a copy with the piece. Only a Wii
// game's launch asks it again, so autorun refuses the others then.
bool IosPieceStarted();

// Asks the piece again, for a launch: false, with the reason, when the last
// StartIosFromMemory started one and the running IOS does not have it any more.
// True without asking when none was started.
bool CheckIosPiece(std::string& error);

}  // namespace riftwii::wii

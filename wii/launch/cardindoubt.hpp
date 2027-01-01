// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace riftwii::wii {

// Test builds only: RiftWii wrote to the card through its piece in IOS, and not every write
// surely went well (ios_piece_writes_in_doubt, d2xsd.hpp).

// Says so on screen and on the debug port. Asks for no memory.
void SayCardInDoubt();

// The way out then: says it, writes what libfat still keeps back only if no write has gone
// wrong yet (the card is better off with that than without), and leaves RiftWii, which
// writes nothing to the card after that. Asks for no memory, so it is also for a launch that ran out of it.
[[noreturn]] void LeaveWithCardInDoubt();

}  // namespace riftwii::wii

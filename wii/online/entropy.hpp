// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>

// Randomness for TLS. The Wii gives homebrew no random source, and seeding
// from the clock alone left a handshake's secrets within reach of anyone
// who saw its first message (SEC-01). So the seed is a SHA-256 pool that
// gathers, all session long, what an onlooker cannot know:
// - a secret seed file on the SD card (sd:/riftwii/seed.bin), read at start
//   and replaced at once, and again after every seeding, so no two starts
//   or connections share it;
// - the console's own ID, which RiftWii sends to nobody (a network pack's
//   paths with {$__ngid} in them are not asked of the PC, docs/RIIFS.md);
// - the time base at events with real jitter: every frame's Wii Remote
//   data (sensor noise, IR, the moment it came), and each seeding.
// The first start has no seed file. It mixes the clock, console ID,
// available console settings and Remote input before the first connection.
namespace riftwii::wii {

// At start, once the card is mounted: the seed file and the console's ID.
// The menu's start calls it; a start that did not gets the same from its
// first EntropyTake.
void EntropyStart();
// Mixes `size` bytes of `data` into the pool, with the time base now.
void EntropyAdd(const void* data, std::size_t size);
// `size` bytes from the pool for a seeding; the pool moves on (what was
// given cannot be worked out from it later) and the seed file is renewed,
// unless it is there and could not be read: then it is left as it is.
// Without an EntropyStart before it, the first call must be the only one
// running: it makes the locks.
void EntropyTake(void* out, std::size_t size);

}  // namespace riftwii::wii

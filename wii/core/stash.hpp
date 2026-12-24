// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

#include <string>

// The start-up stash (include/riftwii/stashimage.hpp, docs/MEMORY.md):
// the menu's translations and the GPL's text, which boot.dol
// carries as one more section just above .bss, where the heap grows.
//
// crt0 calls TakeStash (from __wrap___CheckARGV, before .bss is cleared):
// a fresh image there is copied to mem::kStashArea in MEM2 and its magic
// erased, so its MEM1 bytes can become heap. On a warm restart those bytes
// are heap leftovers and the copy in MEM2 from the first start is used.
extern "C" void riftwii_take_stash();

namespace riftwii::wii::stash {

// Checks the copy in MEM2 once (its checksum and this build's version).
// mem::Init calls it first thing in main, before anything uses MEM2.
void Check();
// Available before BSS initialization, immediately after take_stash.
bool FreshStart();

// The end of the copy in MEM2 when it is good, else mem::kStashArea: arena
// 2 starts above it.
u32 ReservedEnd();

// An entry ("es.str.zst", "licence.zst"); false when the
// stash is missing (riftwii.elf started directly has none) or damaged.
bool Find(const char* name, const u8*& data, u32& size);

// Code a game gets at its launch (Makefile.wii's STASHFILES), as it is in the
// stash: only a launch reads it, so it stays out of the menu's MEM1.
// Empty, with `why` for the log, when the stash is missing or damaged.
struct LaunchBlob {
    const u8* data = nullptr;
    u32 size = 0;
};
LaunchBlob GetLaunchBlob(const char* name);
constexpr const char* kNoLaunchBlob = "RiftWii's start-up data is missing or damaged; copy its boot.dol to the card again";

// An entry unpacked (the stash's entries are zstd-compressed), up to
// 1 MiB, asking for its memory first; false when it is missing, damaged
// or doesn't fit. `no_memory`, when given, is set to whether the failure
// was only a lack of memory, which a later try may not have. The text is
// a fresh copy, so the caller frees it once done with it.
bool UnpackText(const char* name, std::string& text, bool* no_memory = nullptr);

// session.log: what crt0 found and how much MEM2 the copy holds.
void Log();

}  // namespace riftwii::wii::stash

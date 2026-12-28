// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/codeledger.hpp"
#include "riftwii/blobstate.hpp"
#include "riftwii/dol.hpp"
#include "riftwii/patch.hpp"

// A game's crashes (runtime/fault): the blob hooks the game's
// __OSUnhandledException and writes what the processor held when the
// game crashed to the NAND (/shared2/riftwii/crash.bin); the menu makes
// sd:/riftwii/gamecrash.txt of it at its next start and offers to send a
// report (wii/online/reportsend.hpp). A game that freezes without an exception
// leaves nothing, except in RiftPlay with `watch_freezes`: once the game has
// stood still for 30 seconds, where it stands is saved the same way.
//
// With `answer_bca` it also answers the game's BCA read as a retail disc
// does (runtime/fault/fault_hook.h), for images that have none, when the
// resident runtime (which can do the same) is not installed anyway.
// Without `record_crashes` it hooks only that read: a code mod's crash
// logs switched off, on an image that needs the answer (#496).
//
// The blob goes below the MEM1 arena's top, under the other blobs; its
// state (the record, an IPC request and its own 4 KB stack) at the bottom
// of the MEM2 arena, above theirs. Anything in the way turns it off with
// a reason for the log, never fails the launch.
namespace riftwii::wii {

struct FaultHook {
    bool active = false;
    std::uint32_t function = 0;    // __OSUnhandledException (0: not hooked)
    std::uint32_t ioctl = 0;       // IOS_IoctlAsync, for the BCA (0: not hooked)
    std::uint32_t code_base = 0;   // the blob (MEM1, or MEM2 with `veneer`)
    std::uint32_t code_bytes = 0;
    std::uint32_t state_base = 0;  // state (MEM2)
    std::uint32_t state_bytes = 0;
    std::uint32_t new_arena1_hi = 0;
    std::uint32_t new_arena2_lo = 0;
    // A code build or RE4/007 uses all of MEM1: code and state go to the top
    // of the MEM2 arena instead (its end, new_arena2_hi, comes down), the
    // game's function reaching them through a 16-byte veneer in low MEM1.
    std::uint32_t veneer = 0;  // 0: the blob is in MEM1
    std::uint32_t new_arena2_hi = 0;  // top code or state reservation, else zero
    bool watches_freezes = false;     // the blob's freeze watch is in place (install_freeze_watch hooks it)
    std::uint32_t panic_halt = 0;     // with it: the call find_panic_halt found (0: none) and its word
    std::uint32_t panic_call = 0;
};

// Before the <memory> patches; `arena1_hi` and `arena2_lo` are the arena
// ends the other blobs left. The placement can move code and state to
// MEM2's top through a veneer, or move only state above a private floor.
bool plan_fault_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor, std::uint32_t arena2_lo,
                     bool answer_bca, const std::vector<MemoryPatch>& patches, FaultHook& out, std::string& why,
                     bool record_crashes = true, const BlobHookPlacement& placement = {},
                     bool watch_freezes = false);

// After the patches, the cheats and the other blobs' hooks.
bool install_fault_hook(FaultHook& hook, CodeLedger& ledger, std::string& why);

// After RiftPlay's own hooks, which it goes in front of: `clock` is the
// game's OSGetTime, `watch` RiftPlay's state (WiinetHook::freeze_watch).
bool install_freeze_watch(FaultHook& hook, std::uint32_t clock, std::uint32_t watch, CodeLedger& ledger,
                          std::string& why);

}  // namespace riftwii::wii

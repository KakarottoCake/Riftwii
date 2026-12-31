// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

#include "riftwii/checkedalloc.hpp"

#include <new>
#include <string>
#include <utility>
#include <vector>

// The Wii's memory as this loader may use it, in one place, and enforced.
//
// MEM1 (24 MiB, 0x80000000-0x81800000): the game's DOL fills it from
// 0x80004000 up and its apploader is loaded at 0x81200000. The loader is
// linked at 0x80A00000 (Makefile.wii); its heap runs from the end of its
// image to kMem1Ceiling.
//
// MEM2 (64 MiB, 0x90000000-0x94000000): IOS owns the top (above arena 2's
// high end, 0x933E0000 under the usual IOS), and an IOS reload stages the
// new kernel in the low part and overwrites it (1.0.5-1.0.8 crashed after
// every reload: heap chunks at 0x9011E000-0x9014C500 destroyed). Nothing
// of ours lives below kMem2Floor: the heap's MEM2 part, the menu's
// textures and its font sit between kMem2Floor and arena 2's high end.
//
// Dolphin reloads IOS without touching guest memory, so there
// PoisonReloadArea() overwrites that low part the way the Wii does: a bug
// that keeps something there then crashes in Dolphin too.
namespace riftwii::wii::mem {

constexpr u32 kMem1Ceiling = 0x81200000;  // the game's apploader
constexpr u32 kMem2Floor = 0x90800000;    // below: an IOS reload's
// The first bytes above the floor hold the restart snapshot and handoff
// (wii/core/restart.hpp); the heap starts after them.
constexpr u32 kRestartArea = kMem2Floor;
constexpr u32 kRestartBytes = 0x9000;
// The restart snapshot and handoff end before this tail (restart.cpp).
// Two cache-aligned slots survive BSS clearing and IOS reloads.
constexpr u32 kStartupTrace = kRestartArea + 0x8800;
constexpr u32 kNandPermissionNote = kRestartArea + 0x8900;
// Above the restart area: the start-up stash, copied there by crt0
// (wii/core/stash.hpp), up to 2 MiB; the heap's MEM2 part starts after it.
// Clear of the GameCube runtime's MEM2 (0x91200000 up) and IOS at the top.
constexpr u32 kStashArea = kMem2Floor + kRestartBytes;

// The heap's pieces as [start, end) addresses, for keeping a game's memory
// patches off them while the loader still runs. When the table of pieces
// overflowed, the whole span the heap may grow into in each MEM.
std::vector<std::pair<u32, u32>> HeapPieces();

// First thing in main: applies the limits above to libogc's arenas.
void Init();

// A quiet, freeable heap allocation in MEM2. `bytes` is raised past the
// entire MEM1 heap's size if necessary, so malloc cannot put it there.
// Return this block with std::free, not skin::Mem2Release.
void* TryMem2Alloc(std::size_t& bytes);

// Test builds only (make WII_DEFINES=-DRIFTWII_TEST_LIMITS): once the SD
// card is up, sd:/riftwii/test_limits.txt's "ballast_kib = N" holds N KiB
// of the heap back for the whole run, in "chunk_kib = M" pieces (default
// 256), so Dolphin can run as short of memory as a tester's Wii. A no-op
// in other builds.
void TestBallast();
// Test builds only: test_limits.txt's "mem2_arena_left_kib = N" (with
// "heap_grow_kib = H") takes the MEM2 arena down to N KiB, as a large
// library's menu leaves it, at autorun's "fillarena" or "launch", whichever
// comes first. False when the script step must fail: the setting was refused
// or could not be applied, or `required` ("fillarena") and there is nothing
// to apply (no setting, or a build without test limits). The log says why.
bool TestFillArena(bool required);

// Test builds only: test_limits.txt's "game_mem1_kib = N",
// "game_mem2_kib = M" and "game_mem2_top_kib = T": N KiB taken off the top
// of the game's MEM1 arena, M KiB off the bottom of its MEM2 arena and T
// KiB off its top at the launch, so Dolphin can run a game as short of
// memory as on a tester's Wii (where an SD image, a pack's files or a blob
// take more of it). All 0 in other builds.
void TestGameSqueeze(u32& mem1_kib, u32& mem2_kib, u32& mem2_top_kib);
// Test builds: test_limits.txt "wii_mem2_top = 1" gives the game MEM2's
// top as a Wii's IOS leaves it, in Dolphin, whose IOS ends 2 MiB higher.
bool TestWiiMem2Top();
// Test builds: "console_type_as_wii = 1" writes the console type at the
// launch in Dolphin too, as on a Wii.
bool TestConsoleTypeAsWii();
// Test builds: "wii_u_card_slots = 1" treats the console as a Wii U's vWii,
// with no memory card slots, for the codes reaching slot B (Dolphin).
bool TestWiiUCardSlots();
// Test builds: "wii_u_picture = 1" treats the console as a Wii U where the
// picture's shape is set (tvshape.hpp), so Gecko shows the writes.
bool TestWiiUPicture();
// Test builds: "jelly_cut_after = N" makes the SD card stop taking in-place
// writes to CTGP-R's jelly.bin after N blocks of a HASH update's install, as
// a power cut would leave it (its own undo fails too), so the start-up
// replay of the jelly journal can be proven in Dolphin. 0 (off) in other
// builds.
u32 TestJellyCutAfter();
// Asks IOS once whether this is Dolphin, for PoisonReloadArea. Logs
// nothing, so a launch path that never opens the session log (headless)
// still sets it before its first IOS reload.
void DetectDolphin();
// session.log lines: the limits and the physical sizes (Dolphin's memory
// size override shows here), then, with LogUsage, what is used and free.
void LogLimits();
void LogUsage(const char* when);

// The kernel heap's free bytes, for the log lines that follow its use.
u32 KernelHeapFree();
// Walks every chunk of the heap after logging `when`: their sizes, and a
// free chunk's links and end. A damaged heap is logged there (the chunk,
// the one before it, and the bytes around as hex and text: an overrun
// shows what wrote it) instead of crashing later, so the log names the
// step that damaged it. Then the free lists (mallinfo), for the total.
// False when the heap is damaged.
bool CheckHeap(const char* when);

// The same check without logging, for while the log is closed (across an
// IOS reload): false, with `problem` saying what and where, when the heap
// is damaged.
bool HeapIntact(std::string& problem);

// For the menu's own steps (a cover download, a disc probe, a screen
// change): silent while the heap is whole; the first damage of the run is
// logged as CheckHeap logs it, so a report names the step it followed.
bool WatchHeap(const char* when);

// What a launch that runs out of memory says (a big pack: RiiMajor's 5.9 MB
// main.dol and its files). Once, that aborted RiftWii straight back to the
// Homebrew Channel with nothing said.
extern const char* const kLaunchOutOfMemory;
std::string LaunchOutOfMemoryMessage();

// Logs the step's own error before GuardLaunchMemory replaces it.
void LogLaunchOutOfMemory(const std::string& step_error);

// While it lives, a failed allocation ends the launch with
// kLaunchOutOfMemory instead of throwing std::bad_alloc, which the Wii
// build cannot catch (no C++ exceptions, issue #242). The launch's big
// buffers are checked where they are made (riftwii/checkedalloc.hpp) and
// fail as an ordinary error with that message; any other allocation that
// fails comes to operator new's handler, which logs the failed launch and
// restarts RiftWii with the message on screen (as A does on the failed
// launch screen), or leaves to the Homebrew Channel when it cannot.
// Nested guards share the outermost one's handler.
class LaunchMemoryGuard {
public:
    LaunchMemoryGuard();
    ~LaunchMemoryGuard();
    LaunchMemoryGuard(const LaunchMemoryGuard&) = delete;
    LaunchMemoryGuard& operator=(const LaunchMemoryGuard&) = delete;
};

// Runs a launch (the menu's, autorun's or a headless one) under a
// LaunchMemoryGuard. It also covers the menu-side GameCube patch build
// (gcpatch.cpp), where an unchecked allocation that fails now restarts
// RiftWii through operator new's handler instead of showing the menu's own
// error: intended, for a genuine out-of-memory. A launch that failed
// because a checked allocation found no room (riftwii/checkedalloc.hpp)
// ends with kLaunchOutOfMemory as `error`, whatever step it failed in; that
// step's own words are logged.
template <typename Run>
bool GuardLaunchMemory(std::string& error, Run run) {
    LaunchMemoryGuard guard;
    OutOfMemoryScope out_of_memory;
    const bool ok = run();
    if (!ok && out_of_memory.failed()) {
        LogLaunchOutOfMemory(error);
        error = LaunchOutOfMemoryMessage();
    }
    return ok;
}

// The menu's own guard, from the menu's start until it closes. Without it
// an allocation that fails outside the checked ones (riftwii/checkedalloc.hpp)
// left RiftWii for the Homebrew Channel with nothing logged and no crash
// file (a tester's 348 games, 2610-810). The first failure lets go of a
// spare block, so the request is tried again and the menu goes on, logs
// it, and has the menu restart RiftWii at its next turn
// (MenuOutOfMemoryRestartDue). A second one restarts it at once, from
// whichever of the menu's threads asked; a thread that runs out while that
// restart runs stops where it is and waits for it.
// `restart_notice` is what Home shows after the restart, already
// translated: the handler cannot make a string.
void GuardMenuMemory(const std::string& restart_notice);
void EndMenuMemoryGuard();
// True once the menu has run out: its loops call RestartAfterMenuOutOfMemory.
bool MenuOutOfMemoryRestartDue();
// Restarts RiftWii with the notice, or leaves for the Homebrew Channel when
// it cannot. Right after a restart for the same reason it leaves too,
// rather than restart for ever.
[[noreturn]] void RestartAfterMenuOutOfMemory();

// In Dolphin only (a no-op on a Wii): fills MEM2 from where libogc left
// arena 2's low end up to kMem2Floor with 0xDEADBEEF. Called by
// reload_ios once the new IOS is launched.
void PoisonReloadArea();

// Writes back every line of RiftWii's MEM2 (from where libogc left arena
// 2's low end up to its top at start) that the data cache holds changed.
// reload_ios calls it just before the new IOS starts, whose start-up
// loses what is written to MEM2 for a few milliseconds.
void FlushMem2Cache();

}  // namespace riftwii::wii::mem

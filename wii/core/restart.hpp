// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

// Starting RiftWii again without the Homebrew Channel: after a launch
// that failed, and after a crash (wii/core/crash.cpp).
//
// crt0 calls __CheckARGV before it clears .bss; Makefile.wii wraps it, so
// every start first copies the image's writable data (.ctors to .sdata,
// about 20 KB) to a snapshot at the bottom of the MEM2 limit
// (memlimits.hpp). A restart shuts libogc down, puts that copy back over
// the data and jumps to crt0's entry: the program then starts exactly as
// the Homebrew Channel started it, argv included. A small handoff record
// beside the snapshot tells the new start why it happened; it then
// reloads IOS (dropping every handle the old run left open) and shows
// the reason on Home.
namespace riftwii::wii {

// BurnedDisc: the menu runs under a d2x cIOS for the new session, which
// reads burned discs (wii/launch/menuios.hpp, BurnedDiscSlot).
// SdRetry: "Try again" on the screen that says no SD card could be read;
// the fresh IOS of a restart lets go of a card the last run left held.
// DiscCopy: the menu runs under a d2x cIOS for the new session, which
// reads a whole disc for Settings > Copy a game disc (wii/storage/disccopy.hpp).
// OutOfMemory: the menu ran out (wii/core/memlimits.hpp, GuardMenuMemory);
// the new start asks for a problem report.
// LaunchCancelled: restore the menu's IOS and skip starting the last game.
// SettingsChanged: apply saved menu settings, including the chosen IOS.
enum class RestartKind : unsigned {
    None = 0,
    LaunchFailed = 1,
    Crashed = 2,
    ChannelDone = 3,
    BurnedDisc = 4,
    Theme = 5,
    MenuFont = 6,
    UsbCheck = 7,
    SdRetry = 8,
    DiscCopy = 9,
    OutOfMemory = 10,
    LaunchCancelled = 11,
    SettingsChanged = 12,
};

// What the previous run left, read once at startup (and cleared).
struct RestartNote {
    RestartKind kind = RestartKind::None;
    std::string message;
    unsigned crash_restarts = 0;  // crash restarts in a row, this one included
};
RestartNote TakeRestartNote();
const RestartNote& CurrentRestartNote();

// Set once a game's launch has been counted as a play (gameextras.hpp,
// KeepPlayUndo). A game that starts never comes back to this run, so any
// restart with it set means the launch failed. Every restart passes it on, the
// no-SD screen's "Try again" included, until SettleLastPlay has had the card.
void SetPlayUnsettled(bool on);
bool PlayUnsettled();

// Whether the snapshot is in place (a restart is possible).
bool CanRestart();

// Restarts RiftWii; returns only if it cannot (no snapshot). `unmount`
// is false after a crash, when the card's lock may be held.
bool WarmRestart(RestartKind kind, const std::string& message, bool unmount = true);

// A launch that changes memory it must put back if it fails names how
// (wii/launch/boot.cpp, StarterLeftovers: the Homebrew Channel's return
// stub). The ways out that never go back to the launch, the out-of-memory
// handler (memlimits.cpp) and the crash handler (crash.cpp), run it before
// they restart RiftWii or leave. Runs it at most once; nothing set, nothing
// done. The undo must not log or touch the card (a crash may hold its lock).
void SetLaunchUndo(void (*undo)());
void RunLaunchUndo();

}  // namespace riftwii::wii

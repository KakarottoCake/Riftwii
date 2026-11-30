// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

#include "riftwii/symsearch.hpp"

// A Wii game's own restart (the HOME Menu's Reset, the console's Reset
// button): finding the SDK's OSRestart and OSSleepThread in main.dol, and
// the test switch that calls OSRestart on a timer.
//
// Left to itself the game restarts without RiftWii: OSRestart shuts the
// devices down and, for a disc game, reads the disc's apploader again and
// runs it, which loads main.dol and the file table over the running game.
// Every change RiftWii made at launch is gone after that (the runtime's
// hooks that serve a pack's files, the memory patches, the cheats' hook).
// So the runtime takes OSRestart instead (runtime/resident/rt_hook.c,
// rt_reset_on_os_restart): it writes a launch request, the same "--launch"
// text another loader would pass (docs/HEADLESS.md), and leaves for the
// RiftWii channel, which starts RiftWii; RiftWii reads the request and
// starts the same game again, headless, with the same packs and choices.
// Without the channel the hook is not installed and the game restarts as
// it always did.
namespace riftwii {

// The SDK's OSRestart(resetCode): the one function that takes the
// application type into r0 (`clrlwi r0,rN,24`), compares it with 0x81 (a
// channel: its title is launched again) and, a few words later, with
// 0x80 (a disc game: __OSReboot). Its address (the function's `stwu`),
// or 0 when there is not exactly one. Found in Mario Kart Wii.
std::uint32_t find_os_restart(const std::vector<CodeRange>& text);

// The SDK's OSSleepThread(queue): the one function that marks the running
// thread waiting (`li r0,4`, `sth r0,0x2C8(rT)`: OSThread.state past its
// OSContext) and stores the queue in it (`stw rQ,0x2DC(rT)`). Its address
// (the function's `stwu`), or 0. Found in Mario Kart Wii.
std::uint32_t find_os_sleep_thread(const std::vector<CodeRange>& text);

// Where the SDK's disc library keeps the command it is running: the r13
// offset of the word its reset preparation (which OSReturnToMenu calls)
// tests and clears the callback of (`lwz r3,d(r13)`, `cmpwi r3,0`, `beq`
// over the next word, `stw rX,0x28(r3)`). 0 when there is not exactly one
// such offset. Found once in each of 60 dumped Wii games (Excite Truck:
// -0x3038); the way back waits for no disc command before it leaves.
std::int32_t find_disc_running_sda(const std::vector<CodeRange>& text);

// The SDK's OSSuspendThread(thread): the one function that adds 1 to a
// thread's suspend count (`lwz rX,0x2CC(rT)`, `addi rY,rX,1`, `stw
// rY,0x2CC(rT)`: OSThread.suspend; OSResumeThread takes 1 away). Its
// address (the function's `stwu`), or 0. Found in Cruis'n USA (Virtual
// Console), Mario Kart Wii and Super Smash Bros. Brawl.
std::uint32_t find_os_suspend_thread(const std::vector<CodeRange>& text);

// The pad hook takes the game's own Reset where no runtime does (#458):
// a launch with no mods, saves on the SD card or RVZ has no resident
// runtime, so nothing took OSRestart and the game restarted the way the
// console always does, without the adapter, the USB controllers or the
// way back. With the GameCube adapter or USB controllers in use, the pad
// blob (runtime/pad) hooks OSRestart itself, writes the same request to
// the card and leaves through the game's OSReturnToMenu, which Return to
// RiftWii points at the channel. What stands in its way, from what is
// known before the game's code is searched.
struct PadResetLaunch {
    bool reset_wanted = false;  // the launch has a restart request to leave (LaunchExtras::restart_args)
    bool pads_on = false;       // the adapter's and USB controllers' hook is on for this launch
    bool runtime_in = false;    // the resident runtime is in: it takes the Reset itself
    bool code_build = false;    // Project+ and the like: the pad blob is in MEM2, out of OSRestart's reach
    bool hooks_allowed = true;  // false for a game that checks its own code (MetaFortress)
    bool sd_card_free = true;   // false while d2x's NAND emulation holds the card
};
// Whether the pad hook takes the Reset in this launch. When it does not,
// `why` is the reason for boot.log, or nullptr when there is no Reset to
// keep (no request, no pads, or the runtime takes it).
bool pad_hook_takes_reset(const PadResetLaunch& launch, const char*& why);

// Test switch (settings.txt `debug_reset = N`): the game restarts itself
// as the HOME Menu's Reset does, N seconds after its main thread first
// sleeps, so Dolphin can show a restart with no controller driven. The
// main thread (the OS's default thread, 0x800000D8, running: 0x800000E4)
// sleeps every frame, waiting for the retrace or its next message. The
// stub at `stub_address`, entered from OSSleepThread's first word, notes
// the time base at the first such call; once `ticks` have passed it turns
// interrupts on and calls OSRestart(0), once; otherwise it runs
// `displaced` (OSSleepThread's first instruction) and goes on at
// `sleep_thread` + 4. Empty when `displaced` cannot run elsewhere.
std::vector<std::uint32_t> restart_trigger_stub(std::uint32_t stub_address, std::uint32_t sleep_thread,
                                                std::uint32_t displaced, std::uint32_t ticks,
                                                std::uint32_t os_restart);
// The stub's words from its start: the first sleep's time base, the ticks
// to wait, OSRestart, and whether it has fired.
constexpr std::uint32_t kRestartTriggerDataOffset = 0x80;
constexpr std::uint32_t kRestartTriggerBytes = 0x90;
// The Wii's time base: the bus clock (243 MHz) over 4.
constexpr std::uint32_t kTimeBaseTicksPerSecond = 60750000;

}  // namespace riftwii

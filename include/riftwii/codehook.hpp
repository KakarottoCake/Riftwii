// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "riftwii/mempatch.hpp"
#include "riftwii/symsearch.hpp"

// Where the Gecko code handler (vendor-gecko/) is called from in a game.
// Each hook is found by four instructions every SDK build of the function
// contains (the same patterns other loaders use); the first `blr` after
// them becomes a branch to the handler's entry, whose own `blr` then
// returns to the function's caller.
//   Retrace     the end of the video retrace handler, once per frame
//               (RiftWii's choice; Gecko OS hook type 1)
//   AudioFrame  the end of AXNextFrame, once per audio frame (hook type
//               7, which Project+ builds ask for in gameconfig.txt)
//   GcRetrace   the end of a GameCube game's video retrace handler
//               (__VIRetraceHandler), whose SDK builds lack Retrace's
//               words: it is found by its check of the second display
//               interrupt (lis r3,0xCC00; lhzu r4,0x2034(r3);
//               rlwinm. r0,r4,0,16,16; beq), the same in Luigi's Mansion's
//               2001 SDK and Super Mario Sunshine's 2002 one
// A second executable the game starts is hooked the same way, by
// wii/launch/dolswitch_stub.S (find_dol_jumps).
namespace riftwii {

constexpr std::uint32_t kCodeHandlerAddress = 0x80001800;
constexpr std::uint32_t kCodeHandlerEntry = 0x800018A8;
constexpr std::uint32_t kCodeListAddress = 0x800022A8;
// When low-memory veneers occupy 0x80002300 up (resident runtime / virtual SD
// card, crash recorder, screenshots, Wii Remote log), an ordinary cheat list
// is relocated past them in low MEM1 so C2/C0 assembly codes can still branch
// into it.
constexpr std::uint32_t kLowCodeListStart = 0x80002480;
constexpr std::uint32_t kCodeListEnd = 0x80003000;

enum class CodeHook { Retrace, AudioFrame, GcRetrace };

// The address of the `blr` to replace, or 0 when no text has the pattern.
std::uint32_t find_code_hook(const std::vector<CodeRange>& text, CodeHook hook);
inline std::uint32_t find_cheat_hook(const std::vector<CodeRange>& text) {
    return find_code_hook(text, CodeHook::Retrace);
}
// A GameCube game's: its SDK's retrace handler, else the Wii one's (a late
// GameCube SDK may already be built like the Wii's).
inline std::uint32_t find_gc_cheat_hook(const std::vector<CodeRange>& text) {
    const std::uint32_t gc = find_code_hook(text, CodeHook::GcRetrace);
    return gc != 0 ? gc : find_code_hook(text, CodeHook::Retrace);
}

// The `b` from `from` to `to`, or 0 when out of reach.
std::uint32_t encode_b(std::uint32_t from, std::uint32_t to);

// The four instructions a hook is found by.
const std::uint32_t* code_hook_pattern(CodeHook hook);

// A game that starts another executable: its DOL loader ends with
// "sync; isync; mtctr r31; bctr". The addresses of those `bctr`s, which
// install_cheats points at wii/launch/dolswitch_stub.S (at kDolSwitchStub) so the
// next executable is hooked too (USB Loader GX's multidol hook does the
// same).
std::vector<std::uint32_t> find_dol_jumps(const std::vector<CodeRange>& text);

// A game that already branches (b or bl) to kCodeHandlerEntry: an image
// patched to run a code handler that Dolphin or another loader puts
// there (Phantasy Star Online with Sylverant's patches). The first such
// branch's address, or 0 when the game has none.
std::uint32_t find_builtin_handler_branch(const std::vector<CodeRange>& text);
constexpr std::uint32_t kDolSwitchStub = 0x80001000;
constexpr std::uint32_t kDolSwitchStubEnd = 0x80001300;  // the next exception vector the OS uses

// Points a copy of the handler at a code list elsewhere than
// kCodeListAddress (a big list, where gameconfig.txt says): the handler
// loads the list's address with `lis r15, hi` / `ori r15, r15, lo`.
// False, and the copy untouched, when those two instructions are not
// where they are expected.
bool relocate_code_list(std::uint8_t* handler, std::size_t size, std::uint32_t address);

// A mod with code of its own often puts it at the handler's usual place
// (Newer Super Mario Bros. Wii's loader is 2,552 bytes at 0x80001800).
// Where the handler and its list fit in what is left up to `end` (at most
// kCodeListEnd), with the most room for the list; `handler` is 0 when they
// don't. `taken` is everything already there, in any order; it is sorted in
// place, so a caller that has no more use for it moves it in and nothing is
// copied (a mod decides how long it is).
struct CodeHandlerRoom {
    std::uint32_t handler = 0;
    std::uint32_t list = 0;
    std::uint32_t list_end = 0;
};
CodeHandlerRoom find_code_handler_room(std::vector<MemoryRegion> taken, std::uint32_t handler_bytes,
                                       std::uint32_t end);

// Makes a copy of the plain handler run at `address` (below 0x80008000)
// instead of kCodeHandlerAddress: all its jumps are relative, and it holds
// two addresses of its own, of the Gecko registers (8 bytes in) and, in the
// first of them, of the four bytes it freezes for codes. False, and the copy
// untouched, when those aren't where they are expected.
bool relocate_code_handler(std::uint8_t* handler, std::size_t size, std::uint32_t address);

// The handler with the WiiRD debugger (vendor-gecko/codehandler.bin for a
// USB Gecko in slot B, codehandlerslota.bin for slot A), loaded at the
// same address with the same entry. It is longer, so its code list starts
// after it; the word at kDebuggerPauseFlag set to 1 holds the game at its
// first frame until the PC on the USB Gecko lets it go. The addresses are
// the ones USB Loader GX's and WiiFlow Lite's load_handler write.
constexpr std::uint32_t kDebuggerCodeListAddress = 0x800028B8;
constexpr std::uint32_t kDebuggerPauseFlag = 0x80002774;
// As relocate_code_list, for a debugger handler: it loads the list's
// address twice, `lis r12` / `ori r12` when the PC sends new codes and
// `lis r15` / `ori r15` when it runs them. Both or neither are changed.
bool relocate_debugger_code_list(std::uint8_t* handler, std::size_t size, std::uint32_t address);

}  // namespace riftwii

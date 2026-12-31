// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

namespace riftwii {

// The first 16 MiB of MEM2 stand in for ARAM. Keep the card, code and
// buffers together, leaving one window for Reset below the loader and IOS.
constexpr std::uint32_t kGcAramBase = 0x90000000;
constexpr std::uint32_t kGcCardBase = kGcAramBase + 0x01000000;
constexpr std::uint32_t kGcMem2DataMax = 0x00100000;
constexpr std::uint32_t kGcRvzCacheMax = 0x00200000;
constexpr std::uint32_t kGcRestartStackBytes = 0x1000;
constexpr std::uint32_t kGcRestartEnd = 0x92D00000;

struct GcMem2Plan {
    std::uint32_t body = 0;
    std::uint32_t data = 0;
    std::uint32_t cache = 0;
    std::uint32_t restart = 0;
    std::uint32_t restart_bytes = 0;  // includes the private stack at the end
};

// card_bytes includes the dirty bitmap and sector list. An empty plan
// means even the fixed windows and restart stack would not fit.
GcMem2Plan plan_gc_mem2(std::uint32_t card_bytes, std::uint32_t body_bytes, bool rvz);

// Where RiftWii's GameCube loader (plugins/gamecube/gcnative.cpp) puts its part
// of a running GameCube game, and what of the game's own layout it has to
// stay clear of.
//
// A GameCube game's OS arena runs from ArenaLo up to ArenaHi. RiftWii usually
// keeps its blob above ArenaHi, under the FST. Most games link their stack
// right after their sections, far below. Some link it at the very top of
// MEM1 instead: Mario Golf: Toadstool Tour and Mario Power Tennis set r1 to
// 0x817dc000 in __init_registers, with ArenaLo right there. An ArenaHi
// below that has OSInit clear the arena with a size that wraps, past
// MEM1's end, and the stack runs down through whatever lies under it.

// One instruction word of the game's code at `address`; false where the
// DOL has no text.
using GcCodeReader = std::function<bool(std::uint32_t address, std::uint32_t& word)>;

// A range of addresses in MEM1, [start, end).
struct GcAddressRange {
    std::uint32_t start = 0;
    std::uint32_t end = 0;
};
using GcTextRange = GcAddressRange;

struct GcStackTop {
    std::uint32_t address = 0;  // r1 as __init_registers sets it; 0: not found
    std::uint32_t set_at = 0;   // the instruction that completes it
};

// The game's initial stack pointer: the `lis r1` and `ori r1,r1` (or
// `addi r1,r1`) pair of __init_registers, the first call of __start at
// the DOL's entry point, or the same pair in __start itself.
GcStackTop find_gc_stack_top(const GcCodeReader& read, std::uint32_t entry);

// The SDK's ArenaLo when the boot info leaves it 0 (the usual launch):
// OSInit's `lwz rX,0x30(rY)` of the boot info's arenaLo, `cmplwi rX,0`,
// and, where it is 0, `lis rX` and `addi rX,rX` of the linked __ArenaLo.
// A nonzero boot value skips the linked default.
// 0 when the sequence is not there.
std::uint32_t find_gc_arena_lo(const GcCodeReader& read, const std::vector<GcTextRange>& text);

// __OSUnhandledException(exception, context, dsisr, dar): the function that
// references the "Unhandled Exception %d" format string at `text_addr`.
// Stops each scan at `blr` so an earlier function sharing the same string
// block (such as OSPanic in the 2001 SDK, Super Monkey Ball) is never
// mistaken for __OSUnhandledException. 0 when not found.
std::uint32_t find_gc_unhandled_exception(const GcCodeReader& read, const std::vector<GcTextRange>& text,
                                          std::uint32_t text_addr);

// The pieces RiftWii keeps in MEM1 around the DI registers' stand-in.
// Its address must end in 0x6000, as the game adds that to the upper half
// it loads.
struct GcMem1Piece {
    std::uint32_t bytes = 0;
    std::uint32_t address = 0;  // out
};

struct GcMem1Plan {
    std::uint32_t di_regs = 0;
    std::uint32_t bi2 = 0;
    std::uint32_t arena_hi = 0;
    std::uint32_t arena_lo = 0;  // 0 lets OSInit use the game's linked default
    std::uint32_t bottom_start = 0;  // start of the reservation when ArenaLo is raised
};

constexpr std::uint32_t kGcDiRegsBytes = 0x40;

// Places `pieces` in the order given (the biggest first packs best): each
// goes right under the FST, above the DI stand-in, while there is room
// there, and under the DI stand-in otherwise. The stand-in is the highest
// address ending in 0x6000 that leaves it under the FST: with every piece
// together under 64 KB, a lower one could only lower the arena's top.
// BI2's copy is below every piece, at the new arena top.
// An FST address outside MEM1, or one the stand-in does not fit under (a
// header's room words may be 0 or anything), is refused with an empty plan
// whose arena top is 0, which no caller accepts.
GcMem1Plan plan_gc_mem1(std::uint32_t fst_addr, std::vector<GcMem1Piece>& pieces, std::uint32_t bi2_bytes);

// Starts at the higher of the game's ArenaLo and stack top, rounded up.
// The first stand-in address at or above that start splits the room in two.
// Pieces that fit go before the stand-in, and the rest go after it. The
// reservation ends at the raised ArenaLo and the boot ArenaHi is the FST.
// BI2 goes in the reservation unless it has arguments: __start may set
// ArenaHi inside BI2 in that case, so its copy needs to sit under the FST.
// The layout must fit before the FST and clear of occupied ranges (the
// game's sections and BSS, the live loader, and low memory). On refusal the
// plan is empty and the pieces are left as supplied.
GcMem1Plan plan_gc_mem1_bottom(std::uint32_t fst_addr, std::uint32_t arena_lo, std::uint32_t stack_top,
                               const std::vector<GcAddressRange>& occupied, std::vector<GcMem1Piece>& pieces,
                               std::uint32_t bi2_bytes, std::uint32_t bi2_arg_offset);

}  // namespace riftwii

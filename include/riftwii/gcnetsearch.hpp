// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

#include "riftwii/symsearch.hpp"

// GameCube netplay pattern finders used when none of the built-in JSystem,
// direct-manager or LCG patterns match a disc (plugins/gamecube/gcnative.cpp).
namespace riftwii {

struct GcNetCallbackMatch {
    std::uint32_t callback = 0;
    std::uint32_t setter = 0;
    std::vector<std::uint32_t> registrations;  // instructions to replace with `li r3, 0`
};

struct GcMersenneTwister {
    std::uint32_t mti = 0;  // sign-extended r13 displacement or RAM address, or 0
    std::uint32_t mt = 0;   // start of mt[624] in RAM, or 0
};

// Finds OSRestoreInterrupts from VIWaitForRetrace (its third call, after
// OSDisableInterrupts and OSSleepThread). 0 if not found.
std::uint32_t find_gc_os_restore_interrupts(const std::vector<CodeRange>& text, std::uint32_t vi_wait);

// Finds __DVDThreadQueue's small-data displacement when DVDReadPrio does not
// have the older `li r31,-3; b +0x10` loop (such as Super Mario Strikers' SDK).
std::uint32_t find_gc_dvd_queue_fallback(const std::vector<CodeRange>& text, std::uint32_t sleep,
                                         std::uint32_t restore);

// Finds a unique callback registered with VISetPreRetraceCallback,
// VISetPostRetraceCallback or PADSetSamplingCallback whose code calls
// `pad_read`. Returns callback == 0 when none or more than one match.
GcNetCallbackMatch find_gc_pad_callback(const std::vector<CodeRange>& text, std::uint32_t pad_read,
                                        std::uint32_t disable_irq, std::uint32_t restore_irq,
                                        std::uint32_t pad_sampling);

// Recognizes a Mersenne Twister's `mti` index and `mt` array start by its
// constants (0x9908B0DF or 1812433253 / 0x6C078965).
GcMersenneTwister find_gc_mersenne_twister(const std::vector<CodeRange>& text);

// Finds the Dolphin SDK's PADReset(u32 mask) near `pad_read` by its
// EnabledBits update, Spec == 4 check and OSDisableInterrupts/OSRestoreInterrupts
// framing (distinguished from PADRecalibrate and PADInit). 0 if not unique.
std::uint32_t find_gc_pad_reset(const std::vector<CodeRange>& text, std::uint32_t pad_read,
                                std::int32_t pad_enabled_offset, std::uint32_t disable_irq,
                                std::uint32_t restore_irq);

// Finds the Dolphin SDK's VIGetRetraceCount, the two-word small-data getter
// `lwz r3,disp(r13); blr` whose word is the retrace count that
// VIWaitForRetrace (`vi_wait`) loads from the same r13 displacement.
// Returns the getter's address, or 0 when it is not unique.
std::uint32_t find_gc_retrace_count(const std::vector<CodeRange>& text, std::uint32_t vi_wait);

// A callback call in the Dolphin SDK's VI retrace handler: where it loads
// the retrace count into r3 and calls the registered callback, and the
// small-data displacement of that callback pointer (`lwz r12, disp(r13)`
// just before it; 0 when not found).
struct GcRetraceCallback {
    std::uint32_t site = 0;
    std::int32_t pointer_offset = 0;
};

// Finds the SDK VI retrace handler's calls to the pre- and post-retrace
// callbacks: `lwz r3, disp(r13); mtlr r12; blrl`, with the same small-data
// word as `retrace_count`. Returns every site found (usually two), sorted
// by address, with the callback pointer's small-data displacement.
std::vector<GcRetraceCallback> find_gc_retrace_callbacks(const std::vector<CodeRange>& text,
                                                         std::uint32_t retrace_count);

// Bounds the Dolphin SDK code range `[set_alarm, sdk_end]` that keeps the real
// hardware clock in `gc_net_clock`. Using the end of the whole `.text` section
// breaks games that link the Dolphin SDK before their own game code (such as
// Mario Kart: Double Dash!!), where every game call to OSGetTime/OSGetTick
// would fall inside `[set_alarm, text_end]` and read the local timebase.
std::uint32_t compute_gc_net_sdk_end(std::uint32_t set_alarm, std::uint32_t text_end,
                                     const std::vector<std::uint32_t>& anchors);

}  // namespace riftwii

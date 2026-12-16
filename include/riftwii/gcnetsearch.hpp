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

}  // namespace riftwii

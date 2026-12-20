// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

#include "riftwii/symsearch.hpp"

// GameCube netplay pattern finders used when none of the built-in JSystem,
// direct-manager or LCG patterns match a disc (plugins/gamecube/gcnative.cpp).
namespace riftwii {

// A game loop that saves the current retrace count, waiting one field if
// unchanged. Leave SDK polling loops and the interrupt's own count alone.
std::uint32_t find_gc_retrace_update(const std::vector<CodeRange>& text, std::uint32_t vi_wait);

// The two callbacks a game registers with the SDK for the VI retrace
// interrupt (pre and post, in handler order). Each entry is the `mtlr r12`
// of `lwz r12, slot(r13); ...; lwz r3, field(r13); mtlr r12; blrl` in the
// interrupt handler, with the small-data displacement of its callback slot.
struct GcRetraceCallbacks {
    std::uint32_t site[2] = {0, 0};
    std::uint32_t slot[2] = {0, 0};  // sign-extended small-data displacement
    unsigned count = 0;
};
GcRetraceCallbacks find_gc_retrace_callbacks(const std::vector<CodeRange>& text, std::uint32_t vi_wait);

struct GcNetCallbackMatch {
    std::uint32_t callback = 0;
    std::uint32_t setter = 0;
    std::vector<std::uint32_t> registrations;  // instructions to replace with `li r3, 0`
};

struct GcMersenneTwister {
    std::uint32_t mti = 0;  // sign-extended r13 displacement or RAM address, or 0
    std::uint32_t mt = 0;   // start of mt[624] in RAM, or 0
};

// A game that reads the pads from a periodic OS alarm handler (HSD's pad
// management): the alarm keeps running in real time, and netplay gates the
// handler's pad-read call site and, when the queue push is a separate call,
// skips that push while no shared update is ready.
struct GcPeriodicPadMatch {
    std::uint32_t callback = 0;      // the periodic alarm handler
    std::uint32_t registration = 0;  // its `bl OSSetPeriodicAlarm` call site
    std::uint32_t read_fn = 0;       // function the handler calls that reaches PADRead
    std::uint32_t read_site = 0;     // that `bl` call site in the handler
    std::uint32_t push_fn = 0;       // function that pushes the raw pad queue, when separate
    std::uint32_t push_site = 0;     // its `bl` call site in the handler, when separate
    bool combined = false;           // read_fn also pushes the queue (read_site does both)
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

// Finds the Dolphin SDK's OSSetPeriodicAlarm near `set_alarm` (OSSetAlarm) by
// its OSDisableInterrupts/InsertAlarm/OSRestoreInterrupts calls and stores to
// OSAlarm::period (0x18/0x1c) and OSAlarm::start (0x20/0x24). 0 if not unique.
std::uint32_t find_gc_os_set_periodic_alarm(const std::vector<CodeRange>& text, std::uint32_t set_alarm,
                                            std::uint32_t disable_irq, std::uint32_t restore_irq);

// Finds a unique `bl OSSetPeriodicAlarm` call site whose constant handler in
// r9 reaches `pad_read`, then the handler's pad-read call and the call that
// writes HSD's raw pad queue (the same call when one function reads the pads
// and pushes the queue). Returns callback == 0 if any part is not unique.
GcPeriodicPadMatch find_gc_periodic_pad(const std::vector<CodeRange>& text, std::uint32_t pad_read,
                                        std::uint32_t periodic_alarm);

// Finds HSD's HSD_PadGetRawQueueCount: a small function that disables and
// restores interrupts around one byte load from offset 3 (PadLibData::qcount)
// and returns that byte. 0 if not unique.
std::uint32_t find_gc_pad_queue_count(const std::vector<CodeRange>& text, std::uint32_t disable_irq,
                                      std::uint32_t restore_irq);

// Recognizes a Mersenne Twister's `mti` index and `mt` array start by its
// constants (0x9908B0DF or 1812433253 / 0x6C078965).
GcMersenneTwister find_gc_mersenne_twister(const std::vector<CodeRange>& text);

// A game loop that keeps stirring its random generators while it waits for
// a video retrace callback to advance a byte flag, as Soulcalibur II's main
// loop does to gather randomness from the player's timing:
//   loop: bl stir; lbz r0,flag(rA); (copies, extsb); cmpw r0,rB; beq loop
// where `stir` calls the SDK's rand() (state * 1103515245 + 12345 in a
// small-data word). Each console waits a different time, so each stirs a
// different number of times; netplay leaves the stir out. Not unique: all zero.
struct GcRandomStir {
    std::uint32_t branch = 0;     // the `beq` back to the stir call
    std::uint32_t wait = 0;       // the flag read just after the stir call
    std::uint32_t rand_word = 0;  // rand()'s state, sign-extended small-data displacement
};
GcRandomStir find_gc_random_stir(const std::vector<CodeRange>& text);

// Finds the Dolphin SDK's PADReset(u32 mask) near `pad_read` by its
// EnabledBits update, Spec == 4 check and OSDisableInterrupts/OSRestoreInterrupts
// framing (distinguished from PADRecalibrate and PADInit). 0 if not unique.
std::uint32_t find_gc_pad_reset(const std::vector<CodeRange>& text, std::uint32_t pad_read,
                                std::int32_t pad_enabled_offset, std::uint32_t disable_irq,
                                std::uint32_t restore_irq);

// Bounds the Dolphin SDK code range `[set_alarm, sdk_end]` that keeps the real
// hardware clock in `gc_net_clock`. Using the end of the whole `.text` section
// breaks games that link the Dolphin SDK before their own game code (such as
// Mario Kart: Double Dash!!), where every game call to OSGetTime/OSGetTick
// would fall inside `[set_alarm, text_end]` and read the local timebase.
std::uint32_t compute_gc_net_sdk_end(std::uint32_t set_alarm, std::uint32_t text_end,
                                     const std::vector<std::uint32_t>& anchors);

}  // namespace riftwii

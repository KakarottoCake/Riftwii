// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

#include "riftwii/hbmsearch.hpp"

namespace riftwii {

struct WiinetGameSymbols {
    std::uint32_t os_get_tick = 0;
    std::uint32_t os_get_system_time = 0;
    std::uint32_t os_get_time = 0;
    std::uint32_t retrace_count_addr = 0;
    std::uint32_t retrace_queue_addr = 0;  // the thread queue VIWaitForRetrace sleeps on
    std::uint32_t os_sleep_thread = 0;     // set with the two above
    std::uint32_t rng_seed = 0;
    std::uint32_t sc_find_byte_array = 0;
};

// Finds OSGetTick, __OSGetSystemTime, OSGetTime, VI's sdata retraceCount
// word with the queue VIWaitForRetrace sleeps on (and OSSleepThread), the
// game RNG seed and the SDK's SCFindByteArrayItem by Revolution SDK
// instruction structure.
WiinetGameSymbols find_wiinet_game_symbols(const std::vector<CodeRange>& text,
                                           const std::vector<CodeRange>& all,
                                           std::uint32_t dol_entry);

// The "is this background job done" check of the engine behind Super Mario
// Galaxy and Super Mario Galaxy 2 (FunctionAsyncExecutor::isEnd), found by
// its instruction shape (checked on both games' US releases). 0 when
// the shape is missing or appears more than once.
std::uint32_t find_async_end(const std::vector<CodeRange>& text);

// Wii Sports' scene loop, just before it polls the loader's message queue.
// Only a unique loop with a null-safe receive helper is usable.
std::uint32_t find_scene_poll(const std::vector<CodeRange>& text);

// The step where New Super Mario Bros. Wii's loader thread marks a load
// finished (its disc library's command done), found by its shape (checked
// on the US release). 0 when the shape is missing or appears more than once.
std::uint32_t find_load_done(const std::vector<CodeRange>& text);

struct MusicBeatSite {
    std::uint32_t store = 0;
    std::int16_t tempo_offset = 0;
    std::int16_t beat_offset = 0;
};

MusicBeatSite find_music_beat(const std::vector<CodeRange>& text);

}  // namespace riftwii

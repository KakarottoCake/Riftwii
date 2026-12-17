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
    std::uint32_t rng_seed = 0;
    std::uint32_t sc_find_byte_array = 0;
    std::uint32_t async_exec_is_end = 0;
};

// Finds OSGetTick, __OSGetSystemTime, OSGetTime, VI's sdata retraceCount
// word, the game RNG seed, the SDK's SCFindByteArrayItem and Super Mario
// Galaxy 1 and 2's FunctionAsyncExecutor::isEnd by Revolution
// SDK instruction structure.
WiinetGameSymbols find_wiinet_game_symbols(const std::vector<CodeRange>& text,
                                           const std::vector<CodeRange>& all,
                                           std::uint32_t dol_entry);

}  // namespace riftwii

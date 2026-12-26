// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <ogc/cache.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdint>

#include "riftwii/blobstate.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/padplace.hpp"
#include "riftwii/patch.hpp"

namespace riftwii::wii {

inline std::uint32_t align_up(std::uint32_t value) { return (value + 31u) & ~31u; }

inline void store_words(std::uint32_t address, const std::uint32_t* words, std::size_t count) {
    auto* destination = reinterpret_cast<volatile std::uint32_t*>(address);
    for (std::size_t index = 0; index < count; ++index) destination[index] = words[index];
}

inline void sync_hook_code(std::uint32_t address, std::uint32_t bytes) {
    DCFlushRange(reinterpret_cast<void*>(address), bytes);
    ICInvalidateRange(reinterpret_cast<void*>(address), bytes);
}

// A plain `b` (not bl, not absolute): another blob's hook.
inline bool is_plain_branch(std::uint32_t word, std::uint32_t at, std::uint32_t& target) {
    if ((word & 0xFC000003u) != 0x48000000u) return false;
    std::int32_t delta = static_cast<std::int32_t>(word & 0x03FFFFFCu);
    if (delta & 0x02000000) delta -= 0x04000000;
    target = at + static_cast<std::uint32_t>(delta);
    return true;
}

// Replay the existing hook's branch. From MEM2, reaching MEM1 may take
// all four replay words and the same scratch register (r12) as the jump back.
inline bool chain_hook(std::uint32_t at, std::uint32_t target, bool has_veneer, std::uint32_t (&replay)[4],
                       std::uint32_t& chained_word, std::uint8_t& chained_words) {
    if (encode_branch(at, target, replay[0])) {
        chained_word = replay[0];
        chained_words = 1;
    } else if (has_veneer) {
        const auto jump = encode_absolute_jump(12, target);
        std::copy(jump.begin(), jump.end(), replay);
        chained_word = replay[0];
        chained_words = 4;
    } else {
        return false;
    }
    return true;
}

// Only for installers that compare the offset as written, without resolving aliases.
inline bool raw_overlap(const MemoryPatch& patch, std::uint32_t start, std::uint32_t bytes) {
    if (!patch.has_offset || patch.value.empty()) return false;
    return patch.offset < static_cast<std::uint64_t>(start) + bytes && patch.offset + patch.value.size() > start;
}

// These hooks publish the new arena limits only after checking the pack's
// patches. Keep the proposed state separate until those checks pass.
template <typename Hook>
bool plan_hook_memory(std::uint32_t arena1_hi, std::uint32_t mem1_floor, std::uint32_t arena2_lo,
                      std::uint32_t read_arena2_end, const BlobHookPlacement& placement, Hook& out,
                      BlobStatePlacement& state, std::string& why) {
    const std::uint32_t arena2_end = placement.arena2_hi != 0
                                        ? std::min(read_arena2_end, placement.arena2_hi) : read_arena2_end;
    if (placement.mem1_veneer != 0) {
        const std::uint32_t loader_top = std::max(placement.loader_mem2_hi, placement.state_top_floor);
        Mem2TopBlobLayout placed;
        if (!lay_out_mem2_top_blob(arena2_lo, arena2_end, loader_top, out.code_bytes, out.state_bytes, placed, why))
            return false;
        out.code_base = placed.code_base;
        out.state_base = placed.state_base;
        out.veneer = placement.mem1_veneer;
        out.new_arena2_hi = placed.new_arena2_hi;
    } else {
        out.code_base = (arena1_hi - out.code_bytes) & ~31u;
        const bool state_fits = plan_blob_state(arena2_lo, arena2_end, out.state_bytes,
                                                 placement.state_top_floor, state);
        out.state_base = state.base;
        out.new_arena2_hi = state.new_arena2_hi;
        if (arena1_hi < out.code_bytes || out.code_base < mem1_floor || !state_fits) {
            char buf[160];
            std::snprintf(buf, sizeof(buf), "no room (MEM1 arena top 0x%08x, floor 0x%08x; MEM2 arena 0x%08x-0x%08x)",
                          arena1_hi, mem1_floor, arena2_lo, arena2_end);
            why = buf;
            return false;
        }
    }
    return true;
}

}  // namespace riftwii::wii

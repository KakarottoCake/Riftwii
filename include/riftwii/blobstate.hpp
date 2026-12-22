// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace riftwii {

// Optional placement for the Wii's extra hooks. A veneer moves code and
// state to MEM2's top; a state floor alone leaves code in MEM1.
struct BlobHookPlacement {
    std::uint32_t state_top_floor = 0;
    std::uint32_t mem1_veneer = 0;
    std::uint32_t arena2_hi = 0;       // zero: use the current arena end
    std::uint32_t loader_mem2_hi = 0;  // caller supplies the live loader end for a veneer
    bool code_in_mem2 = false;         // code and state at MEM2's bottom, its jumps at the MEM1 arena's top
};

struct BlobStatePlacement {
    std::uint32_t base = 0;
    std::uint32_t new_arena2_lo = 0;
    std::uint32_t new_arena2_hi = 0;
};

// Extras must stay below both temporary copies and in-place reservations.
// A zero limit means that launch has no allocation of that kind.
inline std::uint32_t blob_top_limit(std::uint32_t arena_end, std::uint32_t resident_limit,
                                   std::uint32_t vsd_stage, std::uint32_t vsd_state_limit) {
    std::uint32_t end = arena_end;
    const std::uint32_t limits[] = {resident_limit, vsd_stage, vsd_state_limit};
    for (const std::uint32_t limit : limits) {
        if (limit != 0 && limit < end) end = limit;
    }
    return end;
}

// Shared downward allocation for state alone or a code-and-state image.
// Accept the combined size before narrowing it so oversized images fail.
inline bool plan_blob_top(std::uint32_t arena2_lo, std::uint32_t arena2_end,
                          std::uint64_t bytes, std::uint32_t floor, BlobStatePlacement& out) {
    out = BlobStatePlacement{};
    if (bytes > arena2_end) return false;
    const std::uint32_t base = (arena2_end - static_cast<std::uint32_t>(bytes)) & ~31u;
    if (base < floor || base < arena2_lo) return false;
    out.base = base;
    out.new_arena2_lo = arena2_lo;
    out.new_arena2_hi = base;
    return true;
}

// A nonzero top_floor keeps state at MEM2's top, above both the game's
// private memory and the loader's live memory. Otherwise reserve from the
// bottom, where blobs that initialize their own state can use it after boot.
inline bool plan_blob_state(std::uint32_t arena2_lo, std::uint32_t arena2_end,
                            std::uint32_t bytes, std::uint32_t top_floor, BlobStatePlacement& out) {
    out = BlobStatePlacement{};
    if (top_floor != 0) {
        return plan_blob_top(arena2_lo, arena2_end, bytes, top_floor, out);
    } else {
        const std::uint64_t base = (std::uint64_t{arena2_lo} + 31u) & ~std::uint64_t{31u};
        const std::uint64_t end = base + bytes;
        if (end > arena2_end) return false;
        out.base = static_cast<std::uint32_t>(base);
        out.new_arena2_lo = static_cast<std::uint32_t>(end);
    }
    return true;
}

}  // namespace riftwii

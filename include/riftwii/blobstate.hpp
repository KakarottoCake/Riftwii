// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace riftwii {

struct BlobStatePlacement {
    std::uint32_t base = 0;
    std::uint32_t new_arena2_lo = 0;
    std::uint32_t new_arena2_hi = 0;
};

// A nonzero top_floor keeps state at MEM2's top, above both the game's
// private memory and the loader's live memory. Otherwise reserve from the
// bottom, where blobs that initialize their own state can use it after boot.
inline bool plan_blob_state(std::uint32_t arena2_lo, std::uint32_t arena2_end,
                            std::uint32_t bytes, std::uint32_t top_floor, BlobStatePlacement& out) {
    out = BlobStatePlacement{};
    if (top_floor != 0) {
        if (bytes > arena2_end) return false;
        const std::uint32_t base = (arena2_end - bytes) & ~31u;
        if (base < top_floor || base < arena2_lo) return false;
        out.base = base;
        out.new_arena2_lo = arena2_lo;
        out.new_arena2_hi = base;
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

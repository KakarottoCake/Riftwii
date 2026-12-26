// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <ogc/cache.h>

#include <cstddef>
#include <cstdint>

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

// Only for installers that compare the offset as written, without resolving aliases.
inline bool raw_overlap(const MemoryPatch& patch, std::uint32_t start, std::uint32_t bytes) {
    if (!patch.has_offset || patch.value.empty()) return false;
    return patch.offset < static_cast<std::uint64_t>(start) + bytes && patch.offset + patch.value.size() > start;
}

}  // namespace riftwii::wii

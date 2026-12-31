// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/nandcheck.hpp"

namespace riftwii {

bool find_nand_check(const std::uint8_t* mem, std::size_t size, std::size_t& offset) {
    if (!mem) return false;
    for (std::size_t at = 0; at + sizeof kNandCheck <= size; at += 2) {
        bool same = true;
        for (std::size_t i = 0; same && i < sizeof kNandCheck; ++i) same = mem[at + i] == kNandCheck[i];
        if (same) {
            offset = at;
            return true;
        }
    }
    return false;
}

std::uint32_t ios_memory_from(std::uint32_t ipc_buffer_end) {
    constexpr std::uint32_t kLowest = 0x93400000, kEnd = 0x94000000, kLine = 32;
    if (ipc_buffer_end <= kLowest) return kLowest;
    if (ipc_buffer_end >= kEnd) return kEnd;
    return (ipc_buffer_end + kLine - 1) & ~(kLine - 1);
}

CacheSplit split_for_cache(std::uint32_t from, std::uint32_t length, std::uint32_t ios_from) {
    CacheSplit split;
    const std::uint32_t end = from + length;
    if (from < ios_from) {
        split.flush_from = from;
        split.flush_length = (end < ios_from ? end : ios_from) - from;
    }
    if (end > ios_from) {
        split.invalidate_from = from > ios_from ? from : ios_from;
        split.invalidate_length = end - split.invalidate_from;
    }
    return split;
}

NandCheckStore nand_check_store(std::uint32_t match_address) {
    NandCheckStore s;
    s.word = (match_address + 2) & ~3u;
    s.shift = ((match_address + 2) & 3) == 0 ? 16 : 0;
    return s;
}

std::uint32_t nand_check_neighbour(std::uint32_t word, unsigned shift) {
    constexpr std::uint32_t kCode = 0xD3400000, kCodeEnd = 0xD4000000;
    if (word < kCode || word >= kCodeEnd) return 0;
    if (shift == 0) return word + 4 < kCodeEnd ? word + 4 : 0;
    return word > kCode ? word - 4 : 0;
}

bool nand_check_at(std::uint32_t before, std::uint32_t neighbour, unsigned shift) {
    // 428B D001 | 2566 ....  or  .... 428B | D001 2566
    if (shift == 0) return before == 0x428BD001 && (neighbour >> 16) == 0x2566;
    return before == 0xD0012566 && (neighbour & 0xFFFF) == 0x428B;
}

std::uint32_t nand_check_opened(std::uint32_t word, unsigned shift) {
    return (word & ~(0xFFFFu << shift)) | (0xE001u << shift);
}

std::uint16_t nand_check_half(std::uint32_t word, unsigned shift) {
    return static_cast<std::uint16_t>(word >> shift);
}

bool nand_check_closed(std::uint32_t current, std::uint32_t before, unsigned shift, std::uint32_t& out) {
    if (nand_check_half(current, shift) != 0xE001) return false;
    const std::uint32_t mask = 0xFFFFu << shift;
    out = (current & ~mask) | (before & mask);
    return true;
}

}  // namespace riftwii

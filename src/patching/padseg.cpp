// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/padseg.hpp"

#include <cstring>

namespace riftwii {

namespace {

constexpr std::uint32_t kTableMagic = 0x50534547u;  // 'PSEG'
constexpr std::uint32_t kTableVersion = 1;
constexpr std::uint32_t kTableHeaderBytes = 16;
constexpr std::uint32_t kSizeWordAt = 8;  // rt_pad_header.size
constexpr std::uint32_t kOffsetMask = (1u << 26) - 1;
constexpr std::uint32_t kZero = 1u << 27;
constexpr std::uint32_t kDown = 1u << 26;

// The builds are big-endian (the Wii's own order); the host tests read them
// on little-endian machines, so every word goes through these.
std::uint32_t read_be32(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}

void write_be32(std::uint8_t* p, std::uint32_t value) {
    p[0] = static_cast<std::uint8_t>(value >> 24);
    p[1] = static_cast<std::uint8_t>(value >> 16);
    p[2] = static_cast<std::uint8_t>(value >> 8);
    p[3] = static_cast<std::uint8_t>(value);
}

struct Span {
    std::uint32_t start;
    std::uint32_t end;
};

}  // namespace

std::uint32_t pad_build_game_bytes(const std::uint8_t* build, std::uint32_t file_bytes) {
    if (build == nullptr || file_bytes < kSizeWordAt + 4) return 0;
    const std::uint32_t size = read_be32(build + kSizeWordAt);
    return size <= file_bytes ? size : 0;
}

std::uint32_t pad_close_up(std::uint8_t* build, std::uint32_t file_bytes, std::uint32_t drop) {
    const std::uint32_t size = pad_build_game_bytes(build, file_bytes);
    if (size < kTableHeaderBytes || size % 4 != 0) return 0;
    // The table, checked whole before a byte of the build changes.
    const std::uint32_t room = file_bytes - size;
    if (room < kTableHeaderBytes) return 0;
    const std::uint8_t* table = build + size;
    if (read_be32(table) != kTableMagic || read_be32(table + 4) != kTableVersion) return 0;
    const std::uint32_t count = read_be32(table + 8);
    const std::uint32_t entry_count = read_be32(table + 12);
    if (count != kPadSegments) return 0;
    const std::uint64_t table_bytes = std::uint64_t(kTableHeaderBytes) + 8u * count + 4u * std::uint64_t(entry_count);
    if (table_bytes > room) return 0;
    if (drop >> kPadSegments != 0) return 0;

    // Each segment after the header, 32-byte aligned, in order, inside the
    // build.
    Span spans[kPadSegments];
    std::uint32_t previous_end = kTableHeaderBytes;
    for (std::uint32_t i = 0; i < count; ++i) {
        const Span span{read_be32(table + kTableHeaderBytes + 8 * i), read_be32(table + kTableHeaderBytes + 8 * i + 4)};
        if (span.start % 32 != 0 || span.end % 32 != 0 || span.start > span.end || span.start < previous_end ||
            span.end > size)
            return 0;
        spans[i] = span;
        previous_end = span.end;
    }
    const std::uint8_t* entries = table + kTableHeaderBytes + 8 * count;
    for (std::uint32_t i = 0; i < entry_count; ++i) {
        const std::uint32_t entry = read_be32(entries + 4 * i);
        const std::uint32_t offset = entry & kOffsetMask;
        if (entry >> 28 >= count || offset % 4 != 0 || offset > size - 4) return 0;
    }
    if (drop == 0) return size;

    // A word inside a segment that goes is left alone: it goes with it.
    const auto goes = [&](std::uint32_t offset) {
        for (std::uint32_t i = 0; i < count; ++i)
            if ((drop & (1u << i)) != 0 && spans[i].start <= offset && offset < spans[i].end) return true;
        return false;
    };
    // 1. The words that refer across a segment that goes: corrected by its
    //    size, or zeroed (a hook the game won't get, with its replay and way
    //    back). A word across two that go is corrected by both.
    for (std::uint32_t i = 0; i < entry_count; ++i) {
        const std::uint32_t entry = read_be32(entries + 4 * i);
        const std::uint32_t segment = entry >> 28;
        const std::uint32_t offset = entry & kOffsetMask;
        if ((drop & (1u << segment)) == 0 || goes(offset)) continue;
        const std::uint32_t segment_bytes = spans[segment].end - spans[segment].start;
        const std::uint32_t word = read_be32(build + offset);
        std::uint32_t corrected;
        if ((entry & kZero) != 0)
            corrected = 0;
        else if ((entry & kDown) != 0)
            corrected = word + segment_bytes;
        else
            corrected = word - segment_bytes;
        write_be32(build + offset, corrected);
    }
    // 2. The rest moved down over the segments that go, in order.
    std::uint32_t to = 0;
    std::uint32_t from = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        if ((drop & (1u << i)) == 0) continue;
        const std::uint32_t kept = spans[i].start - from;
        std::memmove(build + to, build + from, kept);
        to += kept;
        from = spans[i].end;
    }
    std::memmove(build + to, build + from, size - from);
    const std::uint32_t new_size = to + (size - from);
    // The header's size word refers across every segment, so the table
    // corrected it with the rest: one that doesn't match is a damaged table.
    if (read_be32(build + kSizeWordAt) != new_size) return 0;
    return new_size;
}

}  // namespace riftwii

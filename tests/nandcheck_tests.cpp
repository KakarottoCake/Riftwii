// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The NAND permission patch (wii/launch/boot.cpp) on a copy of memory: the first
// match only, and the 32-bit store changing just the branch.
#include "riftwii/nandcheck.hpp"

#include <cstring>
#include <iostream>
#include <utility>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

std::uint32_t be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}
void put32(std::uint8_t* p, std::uint32_t v) {
    p[0] = std::uint8_t(v >> 24); p[1] = std::uint8_t(v >> 16); p[2] = std::uint8_t(v >> 8); p[3] = std::uint8_t(v);
}

// Patches `mem` as the console does (base 0x13400000) and returns the
// match's offset, or -1.
long patch(std::vector<std::uint8_t>& mem) {
    std::size_t at = 0;
    if (!find_nand_check(mem.data(), mem.size(), at)) return -1;
    const std::uint32_t base = 0x13400000;
    const NandCheckStore s = nand_check_store(base + static_cast<std::uint32_t>(at));
    std::uint8_t* w = mem.data() + (s.word - base);
    const std::uint32_t after = nand_check_opened(be32(w), s.shift);
    put32(w, after);
    EXPECT_EQ(nand_check_half(be32(w), s.shift), 0xE001u);
    return static_cast<long>(at);
}

}  // namespace

int main() {
    // The match at a word boundary and at a halfword one: only the beq's
    // two bytes change, the rest of the word is kept.
    for (std::size_t at : {std::size_t(0x100), std::size_t(0x102)}) {
        std::vector<std::uint8_t> mem(0x400);
        for (std::size_t i = 0; i < mem.size(); ++i) mem[i] = static_cast<std::uint8_t>(i * 7 + 3);
        std::memcpy(mem.data() + at, kNandCheck, sizeof kNandCheck);
        std::vector<std::uint8_t> before = mem;
        EXPECT_EQ(patch(mem), static_cast<long>(at));
        EXPECT_EQ(mem[at + 2], 0xE0);
        EXPECT_EQ(mem[at + 3], 0x01);
        before[at + 2] = 0xE0;
        before[at + 3] = 0x01;
        EXPECT_TRUE(mem == before);
    }
    // Where the check is, by the word with the branch and its neighbour.
    {
        const std::uint32_t code = 0xD3400000, end = 0xD4000000;
        EXPECT_EQ(nand_check_neighbour(code + 0x100, 0), code + 0x104);
        EXPECT_EQ(nand_check_neighbour(code + 0x100, 16), code + 0xFC);
        EXPECT_EQ(nand_check_neighbour(code, 0), code + 4);
        EXPECT_EQ(nand_check_neighbour(code, 16), 0u);
        EXPECT_EQ(nand_check_neighbour(end - 4, 0), 0u);
        EXPECT_EQ(nand_check_neighbour(end - 4, 16), end - 8);
        EXPECT_EQ(nand_check_neighbour(code - 4, 0), 0u);
        for (std::size_t at : {std::size_t(0x100), std::size_t(0x102)}) {
            std::vector<std::uint8_t> mem(0x400, 0x5A);
            std::memcpy(mem.data() + at, kNandCheck, sizeof kNandCheck);
            const NandCheckStore s = nand_check_store(code + static_cast<std::uint32_t>(at));
            const std::uint32_t word = be32(mem.data() + (s.word - code));
            const std::uint32_t beside = be32(mem.data() + (nand_check_neighbour(s.word, s.shift) - code));
            EXPECT_TRUE(nand_check_at(word, beside, s.shift));
            EXPECT_TRUE(!nand_check_at(word, beside, s.shift ^ 16));
            EXPECT_TRUE(!nand_check_at(word ^ (1u << (s.shift ^ 16)), beside, s.shift));
            EXPECT_TRUE(!nand_check_at(word, beside ^ (s.shift == 0 ? 0x10000u : 1u), s.shift));
        }
    }
    // Two copies (one in a heap, say): only the first is written.
    {
        std::vector<std::uint8_t> mem(0x400, 0);
        std::memcpy(mem.data() + 0x40, kNandCheck, sizeof kNandCheck);
        std::memcpy(mem.data() + 0x200, kNandCheck, sizeof kNandCheck);
        EXPECT_EQ(patch(mem), 0x40L);
        EXPECT_EQ(mem[0x202], 0xD0);
    }
    // At an odd offset it is not Thumb code: not found. Nor past the end.
    {
        std::vector<std::uint8_t> mem(0x40, 0);
        std::memcpy(mem.data() + 0x11, kNandCheck, sizeof kNandCheck);
        EXPECT_EQ(patch(mem), -1L);
        std::vector<std::uint8_t> tail(kNandCheck, kNandCheck + 5);
        EXPECT_EQ(patch(tail), -1L);
    }
    // Piece by piece (as the Wii searches through the cache): the same first
    // match as the whole search wherever it lies, across a piece's end too;
    // the match's bytes all within a piece that was touched before and after
    // it was read; no piece touched past the match's; an odd piece size
    // refused.
    {
        constexpr std::size_t kSize = 0x100, kPiece = 0x20;
        std::vector<long> wanted_by_place;
        for (std::size_t place = 0; place + sizeof kNandCheck <= kSize; ++place) {
            std::vector<std::uint8_t> mem(kSize, 0);
            std::memcpy(mem.data() + place, kNandCheck, sizeof kNandCheck);
            std::size_t whole = 0, pieces = 0;
            const bool whole_found = find_nand_check(mem.data(), mem.size(), whole);
            std::vector<std::pair<std::size_t, std::size_t>> touched;
            const bool pieces_found = find_nand_check_in_pieces(
                mem.data(), mem.size(), kPiece, pieces,
                [&](std::size_t start, std::size_t length) { touched.emplace_back(start, length); });
            EXPECT_EQ(pieces_found, whole_found);
            EXPECT_EQ(whole_found, place % 2 == 0);
            EXPECT_EQ(touched.size() % 2, 0u);
            for (std::size_t i = 0; i + 1 < touched.size(); i += 2) EXPECT_TRUE(touched[i] == touched[i + 1]);
            if (!whole_found || touched.empty()) continue;
            EXPECT_EQ(pieces, whole);
            const auto last = touched.back();
            EXPECT_EQ(last.first, (place / kPiece) * kPiece);
            EXPECT_TRUE(place >= last.first && place + sizeof kNandCheck <= last.first + last.second);
        }
        std::vector<std::uint8_t> mem(kSize, 0);
        std::size_t ignored = 0;
        int touches = 0;
        EXPECT_TRUE(!find_nand_check_in_pieces(mem.data(), mem.size(), kPiece, ignored,
                                               [&](std::size_t, std::size_t) { ++touches; }));
        EXPECT_EQ(touches, static_cast<int>(2 * kSize / kPiece));
        std::memcpy(mem.data() + 0x40, kNandCheck, sizeof kNandCheck);
        EXPECT_TRUE(!find_nand_check_in_pieces(mem.data(), mem.size(), kPiece + 1, ignored,
                                               [](std::size_t, std::size_t) {}));
    }
    // Where IOS's memory starts: the IPC buffer's end as IOS wrote it, held
    // to IOS's code range and rounded up to a whole cache line.
    EXPECT_EQ(ios_memory_from(0x93400000u), 0x93400000u);
    EXPECT_EQ(ios_memory_from(0x935E0000u), 0x935E0000u);
    EXPECT_EQ(ios_memory_from(0x935E0001u), 0x935E0020u);
    EXPECT_EQ(ios_memory_from(0u), 0x93400000u);
    EXPECT_EQ(ios_memory_from(0x933E0000u), 0x93400000u);
    EXPECT_EQ(ios_memory_from(0xFFFFFFFFu), 0x94000000u);
    // A piece split there: below it flushed, from it invalidated, every
    // byte in exactly one part.
    {
        const std::uint32_t ios = 0x935E0000;
        CacheSplit s = split_for_cache(0x93400000, 0x10005, ios);
        EXPECT_EQ(s.flush_from, 0x93400000u);
        EXPECT_EQ(s.flush_length, 0x10005u);
        EXPECT_EQ(s.invalidate_length, 0u);
        s = split_for_cache(0x935D0000, 0x10005, ios);
        EXPECT_EQ(s.flush_from, 0x935D0000u);
        EXPECT_EQ(s.flush_length, 0x10000u);
        EXPECT_EQ(s.invalidate_from, 0x935E0000u);
        EXPECT_EQ(s.invalidate_length, 5u);
        s = split_for_cache(0x935E0000, 0x10005, ios);
        EXPECT_EQ(s.flush_length, 0u);
        EXPECT_EQ(s.invalidate_from, 0x935E0000u);
        EXPECT_EQ(s.invalidate_length, 0x10005u);
        s = split_for_cache(0x93400000, 0x10005, 0x93400000);
        EXPECT_EQ(s.flush_length, 0u);
        EXPECT_EQ(s.invalidate_from, 0x93400000u);
        EXPECT_EQ(s.invalidate_length, 0x10005u);
        s = split_for_cache(0x93FF0000, 0x10000, 0x94000000);
        EXPECT_EQ(s.flush_length, 0x10000u);
        EXPECT_EQ(s.invalidate_length, 0u);
    }
    // The close puts back only the patched halfword, at either place in the
    // word, keeping a change IOS made to the other halfword; a halfword
    // that no longer holds the opening is left alone.
    for (unsigned shift : {0u, 16u}) {
        const std::uint32_t before = shift ? 0xD001428Bu : 0x428BD001u;
        const std::uint32_t after = nand_check_opened(before, shift);
        std::uint32_t out = 0;
        EXPECT_TRUE(nand_check_closed(after, before, shift, out));
        EXPECT_EQ(out, before);
        const std::uint32_t other = 0xFFFFu << (16 - shift);
        const std::uint32_t changed = (after & ~other) | (0x1234u << (16 - shift));
        EXPECT_TRUE(nand_check_closed(changed, before, shift, out));
        EXPECT_EQ(nand_check_half(out, shift), 0xD001u);
        EXPECT_EQ(nand_check_half(out, 16 - shift), 0x1234u);
        out = 0x5A5A5A5Au;
        EXPECT_TRUE(!nand_check_closed(before, before, shift, out));
        EXPECT_TRUE(!nand_check_closed(changed ^ (0x0100u << shift), before, shift, out));
        EXPECT_EQ(out, 0x5A5A5A5Au);
    }
    if (g_failures == 0) {
        std::cout << "nandcheck tests passed" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}

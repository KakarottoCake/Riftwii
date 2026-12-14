// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/menuheap.hpp"

#include <array>
#include <iostream>

namespace {
int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { \
    std::cerr << "Failed at line " << __LINE__ << ": " #condition "\n"; \
    ++failures; } } while (0)

struct Arena {
    alignas(32) std::array<std::uint8_t, 1024> storage{};
    std::uintptr_t start = reinterpret_cast<std::uintptr_t>(storage.data());
    std::uintptr_t low = start;
    std::uintptr_t high = start + storage.size();
    riftwii::MenuHeap heap;

    std::uint8_t* take(std::size_t bytes) { return heap.allocate(bytes, low, high); }
    bool give(std::uint8_t* block, std::size_t bytes) { return heap.release(block, bytes, low); }
};

void bounds() {
    Arena arena;
    arena.low += 1;
    arena.high -= 32;  // A plugin has lowered the ceiling.
    EXPECT(!arena.take(0));
    EXPECT(!arena.take(SIZE_MAX));
    EXPECT(!arena.take(929));
    EXPECT(arena.low == arena.start + 1);
    auto* block = arena.take(927);
    EXPECT(block == arena.storage.data() + 64);
    EXPECT(arena.low == arena.high);
    EXPECT(!arena.take(1));
    EXPECT(!arena.give(nullptr, 927));
    EXPECT(!arena.give(block, 928));
    EXPECT(arena.give(block, 927));
    EXPECT(arena.low == arena.start + 1);
    EXPECT(!arena.give(block, 927));
}

void merge_both_neighbors() {
    Arena arena;
    auto* first = arena.take(32);
    auto* middle = arena.take(32);
    auto* last = arena.take(32);
    auto* guard = arena.take(800);
    EXPECT(guard && arena.low == arena.high);
    EXPECT(arena.give(last, 32));
    EXPECT(arena.give(first, 32));
    EXPECT(!arena.give(first, 32));
    EXPECT(!arena.take(64));
    EXPECT(arena.give(middle, 32));
    EXPECT(arena.heap.reusable_bytes() == 192);
    EXPECT(arena.take(160) == first);
    EXPECT(arena.give(first, 160));
    EXPECT(arena.give(guard, 800));
    EXPECT(arena.low == arena.start);
    EXPECT(arena.heap.reusable_bytes() == 0);
}

void interleaved_growth() {
    Arena arena;
    auto* large = arena.take(512);
    const auto heap_start = arena.low;
    arena.low += 128;  // Simulate _sbrk_r between menu allocations.
    const auto heap_end = arena.low;
    auto* slot = arena.take(64);
    auto* guard = arena.take(224);
    EXPECT(arena.low == arena.high);
    EXPECT(arena.give(large, 512));
    EXPECT(arena.give(slot, 64));
    EXPECT(!arena.take(544));
    EXPECT(arena.take(64) == slot);
    for (int visit = 0; visit < 1000; ++visit) {
        auto* picture = arena.take(192);
        auto* work = arena.take(256);  // Absorb a spare 32-byte tail.
        EXPECT(picture == large && work != nullptr);
        EXPECT(arena.heap.reusable_bytes() == 0);
        EXPECT(arena.give(picture, 192));
        EXPECT(arena.give(work, 256));
        EXPECT(arena.heap.reusable_bytes() == 544);
    }
    EXPECT(arena.give(guard, 224));
    EXPECT(arena.give(slot, 64));
    EXPECT(arena.low == heap_end);
    EXPECT(arena.take(512) == large);
    EXPECT(reinterpret_cast<std::uintptr_t>(large) + 512 == heap_start);
    EXPECT(arena.low == heap_end);
}
// The heap below the menu's first block shrinks once that block is given
// back, so the next block starts lower; it must still be given back.
void below_first_block() {
    Arena arena;
    arena.low += 256;  // The heap holds the bottom of the arena.
    auto* first = arena.take(64);
    EXPECT(first != nullptr);
    EXPECT(arena.give(first, 64));
    arena.low -= 192;  // free() trims the heap.
    auto* lower = arena.take(64);
    EXPECT(lower != nullptr && lower < first);
    EXPECT(arena.give(lower, 64));
    EXPECT(arena.low == arena.start + 64);
}
}  // namespace

int main() {
    bounds();
    merge_both_neighbors();
    interleaved_growth();
    below_first_block();
    return failures ? 1 : 0;
}

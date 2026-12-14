// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/menuheap.hpp"

#include <new>

namespace riftwii {
namespace {

std::uintptr_t address(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

}  // namespace

std::uint8_t* MenuHeap::allocate(std::size_t bytes, std::uintptr_t& low, std::uintptr_t high) {
    constexpr std::size_t mask = alignof(Header) - 1;
    if (!bytes || bytes > SIZE_MAX - mask - sizeof(Header)) return nullptr;
    const std::size_t needed = sizeof(Header) + ((bytes + mask) & ~mask);

    // Prefer exact slot reuse. Otherwise split the smallest suitable gap,
    // leaving larger ones intact for the next visit to the theme browser.
    Header** best = nullptr;
    for (Header** link = &free_; *link; link = &(*link)->next) {
        const std::size_t span = (*link)->span;
        if (span < needed) continue;
        if (!best || span < (*best)->span) best = link;
        if (span == needed) break;
    }
    if (best) {
        Header* header = *best;
        const std::size_t remainder = header->span - needed;
        if (remainder > sizeof(Header)) {
            void* tail = reinterpret_cast<void*>(address(header) + needed);
            *best = new (tail) Header{remainder, 0, header->next, address(tail)};
            header->span = needed;
        } else {
            // A single spare cache line cannot hold both a header and data.
            *best = header->next;
        }
        reusable_ -= header->span;
        header->requested = bytes;
        header->next = nullptr;
        return reinterpret_cast<std::uint8_t*>(header + 1);
    }

    if (low > UINTPTR_MAX - mask) return nullptr;
    const auto start = (low + mask) & ~std::uintptr_t(mask);
    if (start > high || needed > high - start) return nullptr;
    auto* header = new (reinterpret_cast<void*>(start)) Header{needed, bytes, nullptr, low};
    // The lowest block ever handed out: the heap below can shrink after the
    // first one is given back, so a later block may start lower still.
    if (!floor_ || start < floor_) floor_ = start;
    low = start + needed;
    return reinterpret_cast<std::uint8_t*>(header + 1);
}

bool MenuHeap::release(std::uint8_t* block, std::size_t bytes, std::uintptr_t& low) {
    if (!floor_ || !bytes || address(block) % alignof(Header) != 0 ||
        address(block) < floor_ + sizeof(Header) || address(block) >= low) return false;
    auto* header = reinterpret_cast<Header*>(address(block) - sizeof(Header));
    if (header->requested != bytes) return false;

    // The list is in address order. Only touching spans belong together:
    // any gap could belong to newlib, even if no menu block lives there.
    Header** link = &free_;
    while (*link && address(*link) + (*link)->span < address(header)) {
        link = &(*link)->next;
    }
    reusable_ += header->span;
    header->requested = 0;
    if (*link && address(*link) + (*link)->span == address(header)) {
        (*link)->span += header->span;
        header = *link;
    } else {
        header->next = *link;
        *link = header;
    }
    Header* next = header->next;
    if (next && address(header) + header->span == address(next)) {
        header->span += next->span;
        header->next = next->next;
    }
    if (address(header) + header->span == low) {
        // Restore any leading alignment padding too, so malloc can continue
        // its previous segment without a gap.
        low = header->original_low;
        reusable_ -= header->span;
        *link = header->next;
    }
    return true;
}

}  // namespace riftwii

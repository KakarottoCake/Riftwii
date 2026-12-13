// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace riftwii {

// The caller locks the shared arena and passes its current bounds on each
// operation. Only the low end can change, and only on success.
class MenuHeap {
public:
    std::uint8_t* allocate(std::size_t bytes, std::uintptr_t& low, std::uintptr_t high);
    bool release(std::uint8_t* block, std::size_t bytes, std::uintptr_t& low);
    std::size_t reusable_bytes() const { return reusable_; }

private:
    // Keep the bookkeeping off malloc and on a separate cache line from DMA.
    struct alignas(32) Header {
        std::size_t span;
        std::size_t requested;
        Header* next;
        std::uintptr_t original_low;
    };

    Header* free_ = nullptr;
    std::size_t reusable_ = 0;
    std::uintptr_t floor_ = 0;
};

}  // namespace riftwii

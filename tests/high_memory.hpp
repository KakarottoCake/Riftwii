// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The runtime keeps addresses in 32 bits. Where a host has no memory below 4 GiB for
// that (lowbuffer.hpp), its code runs here with addresses that count from a place of the
// test's own: high_runtime_*.cpp build it with `uintptr_t` as HighAddress.

#include <cstddef>
#include <cstdint>

struct HighAddress {
    // A multiple of 4 GiB, with as many bytes behind it as the test asked for.
    static inline std::uint8_t* base = nullptr;
    std::uint8_t* at;
    HighAddress() : at(nullptr) {}
    HighAddress(std::uint32_t address) : at(address == 0 ? nullptr : base + address) {}
    template <typename T>
    HighAddress(T* pointer)
        : at(const_cast<std::uint8_t*>(reinterpret_cast<const volatile std::uint8_t*>(pointer))) {}
    template <typename T>
    explicit operator T*() const { return reinterpret_cast<T*>(at); }
    explicit operator std::uint32_t() const { return at == nullptr ? 0 : static_cast<std::uint32_t>(at - base); }
};

inline std::uint32_t operator+(HighAddress a, std::uint32_t b) { return std::uint32_t(a) + b; }
inline std::uint32_t operator|(HighAddress a, HighAddress b) { return std::uint32_t(a) | std::uint32_t(b); }
inline std::uint32_t operator~(HighAddress a) { return ~std::uint32_t(a); }

// Where the memory starts, in whole pages of any host, so that no address in it is 0.
constexpr std::uint32_t kHighMemoryAt = 0x10000;
// Sets HighAddress::base.
bool TakeHighMemory(std::size_t bytes);

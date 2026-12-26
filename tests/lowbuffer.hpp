// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

#if defined(_WIN32) || defined(__CYGWIN__)
#include <windows.h>
#elif defined(__linux__)
#include <sys/mman.h>
#endif

// The runtime stores addresses in 32-bit fields even on a 64-bit host.
inline std::uint8_t* LowBuffer(std::size_t bytes) {
#if defined(_WIN32) || defined(__CYGWIN__)
    for (std::uintptr_t hint = 0x10000000; hint < 0x70000000; hint += 0x01000000) {
        void* p = VirtualAlloc(reinterpret_cast<void*>(hint), bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (p) return static_cast<std::uint8_t*>(p);
    }
    return nullptr;
#elif defined(__linux__) && defined(MAP_32BIT)
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    return p == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(p);
#else
    (void)bytes;
    return nullptr;
#endif
}

// Some blobs also distinguish the Wii's memory banks by address.
inline std::uint8_t* FixedBuffer(std::uintptr_t at, std::size_t bytes) {
#if defined(_WIN32) || defined(__CYGWIN__)
    return static_cast<std::uint8_t*>(
        VirtualAlloc(reinterpret_cast<void*>(at), bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
#elif defined(__linux__) && defined(MAP_FIXED_NOREPLACE)
    void* p = mmap(reinterpret_cast<void*>(at), bytes, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    return p == MAP_FAILED || p != reinterpret_cast<void*>(at) ? nullptr : static_cast<std::uint8_t*>(p);
#else
    (void)at;
    (void)bytes;
    return nullptr;
#endif
}

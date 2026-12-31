// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "stash.hpp"

#include <gccore.h>
#include <ogc/cache.h>

#include <cstring>

#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/stashimage.hpp"
#include "zstd.h"

// libogc's linker script: the end of .bss. The heap (__Arena1Lo) starts
// at it rounded up to 32 bytes, and tools/dol_stash.py puts the stash there.
extern "C" char __bss_end[];

namespace riftwii::wii::stash {
namespace {

// Before the image in MEM2: what crt0 did this start. Written by crt0,
// so it lives at a fixed address, not in .data or .bss.
struct Note {
    u32 magic;
    u32 outcome;
    u32 mem1_address;  // where the DOL's copy was
    u32 reserved[5];
};
static_assert(sizeof(Note) == 32, "the image after the note stays 32-byte aligned");

constexpr u32 kNoteMagic = 0x52575354;  // "RWST"
constexpr u32 kTakenNow = 1;            // copied from the DOL's section this start
constexpr u32 kKept = 2;                // none in MEM1: the copy from an earlier start (a warm restart)
constexpr u32 kMem1Top = 0x81800000;

Note* note() { return reinterpret_cast<Note*>(mem::kStashArea); }
u8* image() { return reinterpret_cast<u8*>(mem::kStashArea + sizeof(Note)); }
constexpr u32 kAvailable = kStashMaxBytes;

u32 Mem1Address() { return (reinterpret_cast<u32>(__bss_end) + 31) & ~31u; }

bool g_checked = false;
u32 g_total = 0;  // the good copy's size, 0 when there is none

}  // namespace
}  // namespace riftwii::wii::stash

// Runs inside crt0, before .bss is cleared and before libogc is up: fixed
// addresses, the pure checks of stashimage.cpp and memcpy only.
extern "C" void riftwii_take_stash() {
    using namespace riftwii::wii::stash;
    const u32 from = Mem1Address();
    const u8* fresh = reinterpret_cast<const u8*>(from);
    const u32 total = riftwii::stash_check(fresh, kMem1Top - from, RIFTWII_VERSION);
    Note* n = note();
    n->magic = kNoteMagic;
    n->mem1_address = from;
    if (total != 0) {
        std::memcpy(image(), fresh, total);
        // A warm restart finds heap bytes here; never the image again.
        *reinterpret_cast<volatile u32*>(from) = 0;
        n->outcome = kTakenNow;
    } else {
        n->outcome = kKept;
    }
    DCFlushRange(n, sizeof(Note) + (total + 31) / 32 * 32);
}

namespace riftwii::wii::stash {

bool FreshStart() {
    return note()->magic == kNoteMagic && note()->outcome == kTakenNow;
}

static void Check() {
    if (g_checked) return;
    g_checked = true;
    g_total = riftwii::stash_check(image(), kAvailable, RIFTWII_VERSION);
}

u32 ReservedEnd() {
    Check();
    if (g_total == 0) return mem::kStashArea;
    return (mem::kStashArea + sizeof(Note) + g_total + 0xFFF) & ~0xFFFu;
}

bool Find(const char* name, const u8*& data, u32& size) {
    Check();
    if (g_total == 0) return false;
    return riftwii::stash_find(image(), name, data, size);
}

LaunchBlob GetLaunchBlob(const char* name) {
    // Checked again in full before its directory is read: a launch writes
    // the game's program to memory by then, and code damaged by that must
    // not get into the game.
    Check();
    if (g_total == 0 || riftwii::stash_check(image(), g_total, RIFTWII_VERSION) != g_total) return {};
    LaunchBlob blob;
    if (!riftwii::stash_find(image(), name, blob.data, blob.size)) return {};
    return blob;
}

bool UnpackText(const char* name, std::string& text, bool* no_memory) {
    text.clear();
    if (no_memory != nullptr) *no_memory = false;
    const u8* packed = nullptr;
    u32 packed_size = 0;
    if (!Find(name, packed, packed_size)) return false;
    const unsigned long long size = ZSTD_getFrameContentSize(packed, packed_size);
    constexpr unsigned long long kMaxBytes = 1u << 20;
    if (size == ZSTD_CONTENTSIZE_UNKNOWN || size == ZSTD_CONTENTSIZE_ERROR || size == 0 || size > kMaxBytes) {
        return false;
    }
    // A std::string holds a terminating zero past its text.
    if (!riftwii::can_allocate(static_cast<std::size_t>(size) + 1)) {
        if (no_memory != nullptr) *no_memory = true;
        return false;
    }
    text.resize(static_cast<std::size_t>(size));
    // ZSTD_decompress borrows its own working memory (about 100 KiB) from
    // the heap, so a shortage can also show up here, as an error code.
    const std::size_t unpacked = ZSTD_decompress(&text[0], text.size(), packed, packed_size);
    if (unpacked != text.size()) {
        if (no_memory != nullptr && ZSTD_isError(unpacked) &&
            ZSTD_getErrorCode(unpacked) == ZSTD_error_memory_allocation) {
            *no_memory = true;
        }
        text.clear();
        return false;
    }
    return true;
}

void Log() {
    Check();
    const Note* n = note();
    const char* how = "not recorded";
    if (n->magic == kNoteMagic && n->outcome == kTakenNow) how = "copied from the DOL at this start";
    if (n->magic == kNoteMagic && n->outcome == kKept) how = "none in the DOL at this start, kept from an earlier one";
    if (g_total != 0) {
        logf("Start-up data: %u KiB in MEM2 at 0x%08x (%s); its %u KiB in MEM1 at 0x%08x are the heap's\n",
             static_cast<unsigned>(g_total >> 10), static_cast<unsigned>(reinterpret_cast<u32>(image())), how,
             static_cast<unsigned>(g_total >> 10), static_cast<unsigned>(n->mem1_address));
    } else {
        logf("Start-up data: MISSING (%s; riftwii.elf has none, start the .dol): no translations or license text\n",
             how);
    }
}

}  // namespace riftwii::wii::stash

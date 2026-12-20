// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace riftwii {

// The parts of the menu that take MEM2 blocks of their own (skin::Mem2Alloc
// on the Wii). A problem report's memory lines name them, so a menu that ran
// out says who was holding the memory.
enum class Mem2Part : std::uint8_t {
    NotNamed,
    MenuPictures,
    MovingBackdrop,
    Fonts,
    Covers,
    Covers3d,
    ShelfBoxes,
    ChannelBanners,
    AppIcons,
    ModPictures,
    MadeUpCovers,
    RatingBadges,
    MenuMusic,
    MenuSounds,
    ThemeSounds,
    WiiMenuSounds,
    ThemeBrowser,
    RiiTag,
    Screenshots,
    Transitions,
    Controllers,
    UsbDrives,
    Downloads,
    GameCubeSaveImport,
    CrashRecorder,
    MeetingRoom,
    MemoryLog,
    TestBuild,
    Count,
};

constexpr std::size_t kMem2PartCount = static_cast<std::size_t>(Mem2Part::Count);
using Mem2PartBytes = std::array<std::uint32_t, kMem2PartCount>;

// The part's name in log lines ("3D covers").
const char* mem2_part_name(Mem2Part part);

struct Mem2Block {
    std::uint32_t address;
    std::uint32_t bytes;
    Mem2Part part;
};

// Who holds which MEM2 block. The totals count every block; the table keeps
// the blocks (as many as it has room for) so a block given back by address
// is taken off its own part. No heap: the table is the caller's memory, so
// the Wii can place it anywhere and the counting itself never allocates.
class Mem2Ledger {
public:
    // The table for the blocks; until there is one (or when it is full) a
    // block still counts for its part but can't be taken off again.
    void attach(Mem2Block* table, std::size_t capacity);
    void add(std::uint32_t address, std::uint32_t bytes, Mem2Part part);
    // Takes the block at `address` off its part. False for a block the table
    // doesn't hold (taken before it was attached, or past its room).
    bool remove(std::uint32_t address);

    const Mem2PartBytes& bytes() const { return totals_; }
    // Blocks counted that the table could not hold.
    std::uint32_t unlisted_blocks() const { return unlisted_; }

private:
    Mem2PartBytes totals_{};
    Mem2Block* table_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t count_ = 0;
    std::uint32_t unlisted_ = 0;
};

// One log line's worth: "heap 9216 KiB, covers 2520 KiB, ..., not named
// 468 KiB", biggest first, parts holding nothing left out. `heap_bytes` is
// the heap's share of MEM2 and `not_named_bytes` what MEM2 has taken beyond
// the heap and the listed parts (IOS's and libogc's own, or a part not
// tagged); both join the parts in the order. Written into `out` (cut short
// if it doesn't fit) without taking any heap, as the memory log writes it
// when the menu has run out; returns the line's length.
std::size_t mem2_parts_summary(const Mem2PartBytes& parts, std::uint32_t heap_bytes, std::uint32_t not_named_bytes,
                               char* out, std::size_t out_size);

}  // namespace riftwii

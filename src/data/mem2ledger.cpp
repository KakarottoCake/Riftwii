// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/mem2ledger.hpp"

#include <algorithm>
#include <array>
#include <cstdio>

namespace riftwii {

const char* mem2_part_name(Mem2Part part) {
    switch (part) {
        case Mem2Part::NotNamed: return "not named";
        case Mem2Part::MenuPictures: return "menu pictures";
        case Mem2Part::MovingBackdrop: return "moving backdrop";
        case Mem2Part::Fonts: return "fonts";
        case Mem2Part::Covers: return "covers";
        case Mem2Part::Covers3d: return "3D covers";
        case Mem2Part::ShelfBoxes: return "shelf boxes";
        case Mem2Part::ChannelBanners: return "channel banners";
        case Mem2Part::AppIcons: return "app icons";
        case Mem2Part::ModPictures: return "mod pictures";
        case Mem2Part::MadeUpCovers: return "made-up covers";
        case Mem2Part::RatingBadges: return "rating badges";
        case Mem2Part::MenuMusic: return "menu music";
        case Mem2Part::MenuSounds: return "menu sounds";
        case Mem2Part::ThemeSounds: return "theme sounds";
        case Mem2Part::WiiMenuSounds: return "Wii Menu sounds and music";
        case Mem2Part::ThemeBrowser: return "theme browser";
        case Mem2Part::RiiTag: return "RiiTag";
        case Mem2Part::Screenshots: return "screenshots";
        case Mem2Part::Transitions: return "screen transitions";
        case Mem2Part::Controllers: return "controllers";
        case Mem2Part::UsbDrives: return "USB drives";
        case Mem2Part::Downloads: return "downloads";
        case Mem2Part::GameCubeSaveImport: return "GameCube save import";
        case Mem2Part::CrashRecorder: return "crash recorder";
        case Mem2Part::MeetingRoom: return "LAN play room paths";
        case Mem2Part::MemoryLog: return "this memory log";
        case Mem2Part::TestBuild: return "test build";
        case Mem2Part::Count: break;
    }
    return "not named";
}

void Mem2Ledger::attach(Mem2Block* table, std::size_t capacity) {
    table_ = table;
    capacity_ = table ? capacity : 0;
    count_ = 0;
}

void Mem2Ledger::add(std::uint32_t address, std::uint32_t bytes, Mem2Part part) {
    const std::size_t index = static_cast<std::size_t>(part);
    if (index >= kMem2PartCount) part = Mem2Part::NotNamed;
    totals_[static_cast<std::size_t>(part)] += bytes;
    if (count_ < capacity_) {
        table_[count_] = Mem2Block{address, bytes, part};
        ++count_;
    } else {
        ++unlisted_;
    }
}

bool Mem2Ledger::remove(std::uint32_t address) {
    for (std::size_t i = 0; i < count_; ++i) {
        if (table_[i].address != address) continue;
        std::uint32_t& total = totals_[static_cast<std::size_t>(table_[i].part)];
        total -= std::min(total, table_[i].bytes);
        // Order doesn't matter: the last block fills the gap.
        table_[i] = table_[count_ - 1];
        --count_;
        return true;
    }
    return false;
}

std::size_t mem2_parts_summary(const Mem2PartBytes& parts, std::uint32_t heap_bytes, std::uint32_t not_named_bytes,
                               char* out, std::size_t out_size) {
    if (out_size == 0) return 0;
    struct Entry {
        const char* name;
        std::uint32_t bytes;
    };
    // The heap, the not-named rest and every other part: a fixed table, so
    // the line can be written while the menu is out of memory.
    std::array<Entry, kMem2PartCount + 1> entries{};
    std::size_t count = 0;
    entries[count++] = Entry{"heap", heap_bytes};
    // Untagged blocks and what MEM2 took outside the ledger are one entry.
    const std::uint32_t not_named = not_named_bytes + parts[static_cast<std::size_t>(Mem2Part::NotNamed)];
    entries[count++] = Entry{mem2_part_name(Mem2Part::NotNamed), not_named};
    for (std::size_t i = 0; i < kMem2PartCount; ++i) {
        const Mem2Part part = static_cast<Mem2Part>(i);
        if (part == Mem2Part::NotNamed) continue;
        entries[count++] = Entry{mem2_part_name(part), parts[i]};
    }
    // Biggest first; equal sizes keep the list's order, so the line is stable.
    // (std::stable_sort may take a buffer from the heap; an insertion sort of
    // 28 entries does not.)
    for (std::size_t i = 1; i < count; ++i) {
        const Entry moving = entries[i];
        std::size_t j = i;
        while (j > 0 && entries[j - 1].bytes < moving.bytes) {
            entries[j] = entries[j - 1];
            --j;
        }
        entries[j] = moving;
    }

    std::size_t length = 0;
    out[0] = '\0';
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t kib = (entries[i].bytes + 1023) / 1024;
        if (kib == 0) continue;
        const char* separator = length == 0 ? "" : ", ";
        const int written = std::snprintf(out + length, out_size - length, "%s%s %u KiB", separator, entries[i].name,
                                          static_cast<unsigned>(kib));
        if (written < 0) break;
        // Cut short at the buffer's end, still ended by its '\0'.
        length = std::min(length + static_cast<std::size_t>(written), out_size - 1);
        if (length == out_size - 1) break;
    }
    if (length == 0) length = static_cast<std::size_t>(std::snprintf(out, out_size, "nothing taken"));
    return std::min(length, out_size - 1);
}

}  // namespace riftwii

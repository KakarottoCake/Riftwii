// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/mem2ledger.hpp"

#include <algorithm>
#include <vector>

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

std::string mem2_parts_summary(const Mem2PartBytes& parts, std::uint32_t heap_bytes, std::uint32_t not_named_bytes) {
    struct Entry {
        const char* name;
        std::uint32_t bytes;
    };
    std::vector<Entry> entries;
    entries.reserve(kMem2PartCount + 1);
    entries.push_back(Entry{"heap", heap_bytes});
    // Untagged blocks and what MEM2 took outside the ledger are one entry.
    std::uint32_t not_named = not_named_bytes + parts[static_cast<std::size_t>(Mem2Part::NotNamed)];
    entries.push_back(Entry{mem2_part_name(Mem2Part::NotNamed), not_named});
    for (std::size_t i = 0; i < kMem2PartCount; ++i) {
        const Mem2Part part = static_cast<Mem2Part>(i);
        if (part == Mem2Part::NotNamed) continue;
        entries.push_back(Entry{mem2_part_name(part), parts[i]});
    }
    // Biggest first; equal sizes keep the list's order, so the line is stable.
    std::stable_sort(entries.begin(), entries.end(),
                     [](const Entry& a, const Entry& b) { return a.bytes > b.bytes; });

    std::string line;
    for (const Entry& entry : entries) {
        const std::uint32_t kib = (entry.bytes + 1023) / 1024;
        if (kib == 0) continue;
        if (!line.empty()) line += ", ";
        line += entry.name;
        line += ' ';
        line += std::to_string(kib);
        line += " KiB";
    }
    return line.empty() ? std::string("nothing taken") : line;
}

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/mem2ledger.hpp"

#include <cstring>
#include <iostream>
#include <string>

namespace {

int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

using riftwii::Mem2Block;
using riftwii::Mem2Ledger;
using riftwii::Mem2Part;

std::uint32_t part_bytes(const Mem2Ledger& ledger, Mem2Part part) {
    return ledger.bytes()[static_cast<std::size_t>(part)];
}

// Blocks count for their part, and a block given back comes off that part
// only, wherever it sits in the table.
void test_add_and_remove() {
    Mem2Block table[8];
    Mem2Ledger ledger;
    ledger.attach(table, 8);
    ledger.add(0x90000000, 4096, Mem2Part::Covers);
    ledger.add(0x90001000, 8192, Mem2Part::ThemeBrowser);
    ledger.add(0x90003000, 2048, Mem2Part::Covers);
    CHECK(part_bytes(ledger, Mem2Part::Covers) == 6144);
    CHECK(part_bytes(ledger, Mem2Part::ThemeBrowser) == 8192);

    CHECK(ledger.remove(0x90001000));
    CHECK(part_bytes(ledger, Mem2Part::ThemeBrowser) == 0);
    CHECK(part_bytes(ledger, Mem2Part::Covers) == 6144);
    // Given back twice, or never taken: nothing changes.
    CHECK(!ledger.remove(0x90001000));
    CHECK(!ledger.remove(0x12345678));
    CHECK(ledger.remove(0x90000000));
    CHECK(part_bytes(ledger, Mem2Part::Covers) == 2048);
    CHECK(ledger.remove(0x90003000));
    CHECK(part_bytes(ledger, Mem2Part::Covers) == 0);
}

// A full table (or none yet) still counts the block, but can't take it off.
void test_full_table() {
    Mem2Ledger ledger;
    ledger.add(0x90000000, 100, Mem2Part::Fonts);  // before the table
    Mem2Block table[2];
    ledger.attach(table, 2);
    ledger.add(0x90001000, 200, Mem2Part::Fonts);
    ledger.add(0x90002000, 300, Mem2Part::Fonts);
    ledger.add(0x90003000, 400, Mem2Part::Fonts);  // past its room
    CHECK(part_bytes(ledger, Mem2Part::Fonts) == 1000);
    CHECK(ledger.unlisted_blocks() == 2);
    CHECK(!ledger.remove(0x90000000));
    CHECK(!ledger.remove(0x90003000));
    CHECK(ledger.remove(0x90002000));
    CHECK(part_bytes(ledger, Mem2Part::Fonts) == 700);
    // Its room back, the next block is listed again.
    ledger.add(0x90004000, 50, Mem2Part::Fonts);
    CHECK(ledger.remove(0x90004000));
    CHECK(ledger.unlisted_blocks() == 2);
}

// Biggest first, empty parts left out, the heap and what is not named among
// them; sizes round up to whole KiB, so a small block still shows.
void test_summary() {
    riftwii::Mem2PartBytes parts{};
    parts[static_cast<std::size_t>(Mem2Part::Covers)] = 2520 * 1024;
    parts[static_cast<std::size_t>(Mem2Part::ThemeBrowser)] = 4243 * 1024;
    parts[static_cast<std::size_t>(Mem2Part::MemoryLog)] = 100;
    parts[static_cast<std::size_t>(Mem2Part::NotNamed)] = 1024;
    char line[256];
    const std::size_t length = riftwii::mem2_parts_summary(parts, 9216 * 1024, 467 * 1024, line, sizeof(line));
    const std::string expected =
        "heap 9216 KiB, theme browser 4243 KiB, covers 2520 KiB, not named 468 KiB, this memory log 1 KiB";
    CHECK(line == expected);
    CHECK(length == expected.size());

    const riftwii::Mem2PartBytes none{};
    riftwii::mem2_parts_summary(none, 0, 0, line, sizeof(line));
    CHECK(std::string(line) == "nothing taken");

    // A buffer too small is cut short and still ends.
    char tiny[12];
    const std::size_t cut = riftwii::mem2_parts_summary(parts, 9216 * 1024, 0, tiny, sizeof(tiny));
    CHECK(cut == sizeof(tiny) - 1);
    CHECK(std::string(tiny) == "heap 9216 K");
}

// Every part has its own name, and none is the fallback's.
void test_names() {
    for (std::size_t i = 1; i < riftwii::kMem2PartCount; ++i) {
        const char* name = riftwii::mem2_part_name(static_cast<Mem2Part>(i));
        CHECK(std::strcmp(name, "not named") != 0);
        for (std::size_t j = 1; j < i; ++j)
            CHECK(std::strcmp(name, riftwii::mem2_part_name(static_cast<Mem2Part>(j))) != 0);
    }
}

}  // namespace

int main() {
    test_add_and_remove();
    test_full_table();
    test_summary();
    test_names();
    if (failures == 0) std::cout << "mem2ledger: all passed\n";
    return failures ? 1 : 0;
}

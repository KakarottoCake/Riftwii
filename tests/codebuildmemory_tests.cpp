// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The loader-write scan (codes_writing_into) with its memory refused: the
// note of a long list's jumps and the list of the codes found grow with
// the list, so they try for the memory first (checkedalloc.hpp), and a
// refusal must end the scan with out_of_memory rather than stop RiftWii.
// The slot B check's list of the codes it switched off, the same: a
// refusal leaves codes unlisted, never on. Linux only, as
// covermemory_tests: it replaces malloc with the linker's wrapper.
#include "riftwii/cheats.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {

// Every malloc of this many bytes or more is refused while it is nonzero.
std::size_t refuse_from_bytes = 0;
int failures = 0;

void expect(bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    ++failures;
}

void put(std::vector<std::uint8_t>& bytes, std::uint32_t word) {
    for (int shift = 24; shift >= 0; shift -= 8) bytes.push_back(static_cast<std::uint8_t>(word >> shift));
}

}  // namespace

extern "C" void* __real_malloc(std::size_t bytes);
extern "C" void* __wrap_malloc(std::size_t bytes) {
    if (refuse_from_bytes != 0 && bytes >= refuse_from_bytes) return nullptr;
    return __real_malloc(bytes);
}

int main() {
    using namespace riftwii;
    // 8,192 gotos (two landings each) and a word written into the range
    // after them: the landings outgrow 64 KiB, the scan's other buffers
    // stay far below it.
    std::vector<std::uint8_t> list;
    put(list, 0x00D0C0DE);
    put(list, 0x00D0C0DE);
    for (int i = 0; i < 8192; ++i) {
        put(list, 0x66000000);
        put(list, 0);
    }
    put(list, 0x04A00000);
    put(list, 0x60000000);
    put(list, 0xF0000000);
    put(list, 0);

    KeptOutScan scan;
    std::vector<KeptOutCode> found = codes_writing_into(list.data(), list.size(), 0x80A00000u, 0x81800000u, &scan);
    expect(scan.complete && !scan.out_of_memory && found.size() == 1,
           "With memory free, the scan must walk the whole list and find the write");

    refuse_from_bytes = 64 * 1024;
    found = codes_writing_into(list.data(), list.size(), 0x80A00000u, 0x81800000u, &scan);
    refuse_from_bytes = 0;
    expect(scan.out_of_memory, "A refused note of the jumps must say so in the scan");
    expect(!scan.complete, "A refused note of the jumps must leave the scan incomplete");
    expect(found.empty(), "A refused note of the jumps must return no codes");

    // 8,192 words written into the range: the list of the codes found
    // outgrows 64 KiB, so its growth is refused the same way.
    std::vector<std::uint8_t> writes;
    put(writes, 0x00D0C0DE);
    put(writes, 0x00D0C0DE);
    for (int i = 0; i < 8192; ++i) {
        put(writes, 0x04A00000u + 4u * static_cast<std::uint32_t>(i));
        put(writes, 0x60000000);
    }
    put(writes, 0xF0000000);
    put(writes, 0);

    found = codes_writing_into(writes.data(), writes.size(), 0x80A00000u, 0x81800000u, &scan);
    expect(scan.complete && !scan.out_of_memory && found.size() == 8192,
           "With memory free, the scan must find all 8,192 writes");

    refuse_from_bytes = 64 * 1024;
    found = codes_writing_into(writes.data(), writes.size(), 0x80A00000u, 0x81800000u, &scan);
    refuse_from_bytes = 0;
    expect(scan.out_of_memory, "A refused list of the codes found must say so in the scan");
    expect(!scan.complete, "A refused list of the codes found must leave the scan incomplete");
    expect(found.empty(), "A refused list of the codes found must return no codes");

    // 8,192 hooks whose one line holds a slot B address (0xCD006814): each
    // is switched off for a Wii U. The list of them for boot.log outgrows
    // 32 KiB, so its growth is refused: the codes are still all switched
    // off, the rest only counted.
    std::vector<std::uint8_t> slot_b;
    put(slot_b, 0x00D0C0DE);
    put(slot_b, 0x00D0C0DE);
    for (int i = 0; i < 8192; ++i) {
        put(slot_b, 0xC2004000u + 4u * static_cast<std::uint32_t>(i));
        put(slot_b, 1);
        put(slot_b, 0xCD006814);
        put(slot_b, 0);
    }
    put(slot_b, 0xF0000000);
    put(slot_b, 0);
    const std::vector<std::uint8_t> slot_b_clean = slot_b;
    // Each hook's first line as the switch leaves it: a goto over its one
    // line (66200001) and a zero second word, the form the walk skips.
    const auto all_switched_off = [](const std::vector<std::uint8_t>& gct) {
        const auto word = [&gct](std::size_t at) {
            return std::uint32_t(gct[at]) << 24 | std::uint32_t(gct[at + 1]) << 16 |
                   std::uint32_t(gct[at + 2]) << 8 | gct[at + 3];
        };
        for (std::size_t at = 8; at + 16 < gct.size(); at += 16) {
            if (word(at) != 0x66200001u || word(at + 4) != 0) return false;
        }
        return true;
    };

    SlotBScan slot_scan;
    std::vector<SlotBCode> off = switch_off_slot_b_codes(slot_b, &slot_scan);
    expect(slot_scan.complete && off.size() == 8192 && slot_scan.unlisted == 0 && all_switched_off(slot_b),
           "With memory free, every slot B code must be switched off and listed");

    slot_b = slot_b_clean;
    refuse_from_bytes = 32 * 1024;
    off = switch_off_slot_b_codes(slot_b, &slot_scan);
    refuse_from_bytes = 0;
    expect(all_switched_off(slot_b), "A refused list of slot B codes must still switch every one off");
    expect(slot_scan.unlisted != 0 && off.size() + slot_scan.unlisted == 8192,
           "A refused list of slot B codes must count the ones it couldn't list");
    expect(slot_scan.complete, "A refused list of slot B codes must still walk the whole list");

    if (failures != 0) return 1;
    std::cout << "The loader-write scan handles a refused note of the jumps and of the codes found, and the slot B "
                 "check a refused list of the codes it switched off.\n";
    return 0;
}

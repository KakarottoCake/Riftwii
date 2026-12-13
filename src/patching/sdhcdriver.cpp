// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 quatric
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/sdhcdriver.hpp"

#include <cstddef>

namespace riftwii {
namespace {

// An instruction as a pattern: the bits under `mask` must equal `bits`.
struct Masked {
    std::uint32_t bits;
    std::uint32_t mask;
};

constexpr std::uint32_t kExact = 0xFFFFFFFFu;
constexpr std::uint32_t kBranch = 0xFC000003u;      // b: any displacement
constexpr std::uint32_t kCondBranch = 0xFFFF0003u;  // bc: same condition, any displacement

constexpr Masked exact(std::uint32_t word) { return {word, kExact}; }

// The words at a site and around it, and how often the driver has them:
// the read and the write function are compiled alike, so their sites come
// in pairs (read first, as they are laid out).
struct Site {
    const char* name;
    const Masked* pattern;
    std::size_t length;
    std::size_t at;     // the site's index in the pattern
    unsigned expected;  // 1, or 2 for a read/write pair
};

// pfd_sddrv_get_total_sectors, just after the CSD is read to r1+8: the
// first layout's maths, which ends at the `clrlwi r3,r0,16` 16 words on
// with r6 = the card's size in blocks and r0 = log2 of the block length.
// Only the old driver comes here straight from the read (`b` before it);
// a later one tests the layout first (kHandlesSdhc).
constexpr Masked kCapacity[] = {
    {0x48000000u, kBranch},  // b to the error return
    exact(0x80A1000Cu),      // lwz r5,12(r1)       <- the site
    exact(0x38800001u),      // li r4,1
    exact(0x80C10010u),      // lwz r6,16(r1)
    exact(0x38000009u),      // li r0,9
    exact(0x54A3CF7Eu),      // rlwinm r3,r5,25,29,31  C_SIZE_MULT
    exact(0x54A555BEu),      // srwi r5,r5,22
    exact(0x38630002u),      // addi r3,r3,2
    exact(0x54C7C73Eu),      // rlwinm r7,r6,24,28,31  READ_BL_LEN
    exact(0x7C831830u),      // slw r3,r4,r3
    exact(0x50C5552Au),      // rlwimi r5,r6,10,20,21  C_SIZE
    exact(0x38850001u),      // addi r4,r5,1
    exact(0x28070009u),      // cmplwi r7,9
    exact(0x5463043Eu),      // clrlwi r3,r3,16
    exact(0x7CC419D6u),      // mullw r6,r4,r3
    exact(0x41800008u),      // blt +8
    exact(0x7CE03B78u),      // mr r0,r7
    exact(0x5403043Eu),      // clrlwi r3,r0,16     <- where the new maths rejoins
};
constexpr std::size_t kCapacitySite = 1;
constexpr std::uint32_t kCapacityRejoin = 0x40;  // bytes from the site

// The later driver's test of the CSD layout before the same maths
// (rlwinm. r0,r0,0,9,9 is CSD_STRUCTURE == 1).
constexpr Masked kHandlesSdhc[] = {
    exact(0x80010014u),          // lwz r0,20(r1)
    exact(0x54000253u),          // rlwinm. r0,r0,0,9,9
    {0x40820000u, kCondBranch},  // bne to its SDHC maths
    exact(0x80A1000Cu),          // lwz r5,12(r1)
    exact(0x38800001u),          // li r4,1
    exact(0x80C10010u),          // lwz r6,16(r1)
    exact(0x38000009u),          // li r0,9
};

// ISD_{Read,Write}MultiBlockAsync: the offset must be a multiple of 512.
constexpr Masked kAlign[] = {
    exact(0x5480002Cu),          // rlwinm r0,r4,0,0,22
    exact(0x7C040040u),          // cmplw r4,r0         <- the site
    {0x41820000u, kCondBranch},  // beq on
};

// pfd_sddrv_physical_{read,write}: the sector number times 512. The `bne`
// after it tests the clrlwi.'s result, which the replacement leaves alone.
constexpr Masked kScale[] = {
    exact(0x548006FFu),          // clrlwi. r0,r4,27
    exact(0x7F2531D6u),          // mullw r25,r5,r6     <- the site
    exact(0x3800FFFFu),          // li r0,-1
    exact(0x90070000u),          // stw r0,0(r7)
    {0x40820000u, kCondBranch},  // bne
};

// The same functions' loop: the address advances one sector's bytes.
constexpr Masked kStep[] = {
    exact(0x7FDEBA14u),          // add r30,r30,r23
    exact(0x7F39BA14u),          // add r25,r25,r23     <- the site
    exact(0x3B180001u),          // addi r24,r24,1
    exact(0x7C18E840u),          // cmplw r24,r29
    {0x41800000u, kCondBranch},  // blt back
};

template <std::size_t N>
constexpr Site site(const char* name, const Masked (&pattern)[N], std::size_t at, unsigned expected) {
    return Site{name, pattern, N, at, expected};
}

constexpr Site kCapacitySiteDef = site("the capacity", kCapacity, kCapacitySite, 1);
constexpr Site kHandlesSdhcDef = site("the SDHC capacity", kHandlesSdhc, 0, 1);
constexpr Site kAlignDef = site("the offset check", kAlign, 1, 2);
constexpr Site kScaleDef = site("the address", kScale, 1, 2);
constexpr Site kStepDef = site("the address step", kStep, 1, 2);

std::uint32_t word_at(const std::uint8_t* p) {
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}

// The addresses the pattern matches at (the site's, not the pattern's
// start): one past the expected count is enough to tell it is wrong.
std::vector<std::uint32_t> find_site(const std::vector<CodeRange>& text, const Site& s) {
    std::vector<std::uint32_t> found;
    for (const CodeRange& range : text) {
        const std::size_t words = range.size / 4;
        if (range.bytes == nullptr || words < s.length) continue;
        for (std::size_t i = 0; i + s.length <= words; ++i) {
            bool match = true;
            for (std::size_t k = 0; k < s.length && match; ++k) {
                const std::uint32_t word = word_at(range.bytes + 4 * (i + k));
                match = (word & s.pattern[k].mask) == s.pattern[k].bits;
            }
            if (!match) continue;
            found.push_back(range.address + static_cast<std::uint32_t>(4 * (i + s.at)));
            if (found.size() > s.expected) return found;
        }
    }
    return found;
}

// The new capacity maths over the first instructions of the old: r6 =
// (C_SIZE + 1) * 1024 blocks of 512 bytes, r0 = 9, then on to the end of
// the old maths. C_SIZE is 22 bits of the word at r1+12.
void add_capacity_words(std::uint32_t at, std::vector<SdhcWord>& words) {
    const std::uint32_t code[] = {
        0x8061000Cu,  // lwz r3,12(r1)
        0x5463C2BEu,  // rlwinm r3,r3,24,10,31
        0x38630001u,  // addi r3,r3,1
        0x1CC30400u,  // mulli r6,r3,0x400
        0x38000009u,  // li r0,9
    };
    for (std::size_t i = 0; i < sizeof code / sizeof code[0]; ++i) {
        const std::uint32_t address = at + static_cast<std::uint32_t>(4 * i);
        const Masked& was = kCapacity[kCapacitySite + i];
        words.push_back({address, was.bits, code[i]});
    }
    const std::uint32_t jump_from = at + static_cast<std::uint32_t>(4 * (sizeof code / sizeof code[0]));
    const std::uint32_t jump = 0x48000000u | ((at + kCapacityRejoin - jump_from) & 0x03FFFFFCu);
    words.push_back({jump_from, kCapacity[kCapacitySite + sizeof code / sizeof code[0]].bits, jump});
}

}  // namespace

SdhcDriverPlan plan_sdhc_driver(const std::vector<CodeRange>& text) {
    SdhcDriverPlan plan;
    const std::vector<std::uint32_t> handles = find_site(text, kHandlesSdhcDef);
    const std::vector<std::uint32_t> capacity = find_site(text, kCapacitySiteDef);
    if (!handles.empty() && capacity.empty()) {
        plan.kind = SdhcDriver::HandlesSdhc;
        return plan;
    }
    if (!handles.empty()) {
        plan.why = "it has both an SD card driver that reads SDHC cards and one that does not";
        return plan;
    }

    struct Found {
        const Site* site;
        std::vector<std::uint32_t> at;
    };
    const Found found[] = {
        {&kCapacitySiteDef, capacity},
        {&kAlignDef, find_site(text, kAlignDef)},
        {&kScaleDef, find_site(text, kScaleDef)},
        {&kStepDef, find_site(text, kStepDef)},
    };
    for (const Found& f : found) {
        if (f.at.size() != f.site->expected) {
            plan.why = "its SD card driver is not one RiftWii knows (" + std::string(f.site->name) + " was found " +
                       (f.at.size() > f.site->expected ? "more than " + std::to_string(f.site->expected) + " times"
                                                       : std::to_string(f.at.size()) + " times, not " +
                                                             std::to_string(f.site->expected)) +
                       ")";
            return plan;
        }
    }

    add_capacity_words(found[0].at[0], plan.words);
    for (std::uint32_t at : found[1].at) plan.words.push_back({at, 0x7C040040u, 0x7C042040u});  // cmplw r4,r4
    for (std::uint32_t at : found[2].at) plan.words.push_back({at, 0x7F2531D6u, 0x7CB92B78u});  // mr r25,r5
    for (std::uint32_t at : found[3].at) plan.words.push_back({at, 0x7F39BA14u, 0x3B390001u});  // addi r25,r25,1
    plan.kind = SdhcDriver::Patchable;
    return plan;
}

}  // namespace riftwii

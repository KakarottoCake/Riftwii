// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The old SDK SD card driver found and fixed for SDHC cards
// (riftwii/sdhcdriver.hpp), on made-up code laid out as the driver is:
// the capacity maths, the read and write functions' offset checks,
// addresses and address steps, with other code between them.
#include <cstdint>
#include <iostream>
#include <vector>

#include "riftwii/sdhcdriver.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) EXPECT_TRUE((a) == (b))

namespace {

using riftwii::SdhcDriver;
using riftwii::SdhcDriverPlan;

constexpr std::uint32_t kBase = 0x80100000u;
constexpr std::uint32_t kNop = 0x60000000u;

// The old driver's capacity maths, after its `b` to the error return.
const std::uint32_t kOldCapacity[] = {
    0x48000084u, 0x80A1000Cu, 0x38800001u, 0x80C10010u, 0x38000009u, 0x54A3CF7Eu,
    0x54A555BEu, 0x38630002u, 0x54C7C73Eu, 0x7C831830u, 0x50C5552Au, 0x38850001u,
    0x28070009u, 0x5463043Eu, 0x7CC419D6u, 0x41800008u, 0x7CE03B78u, 0x5403043Eu,
};
// A later driver's: the CSD layout tested first.
const std::uint32_t kNewCapacity[] = {
    0x80010014u, 0x54000253u, 0x4082007Cu, 0x80A1000Cu, 0x38800001u, 0x80C10010u, 0x38000009u,
};
const std::uint32_t kAlign[] = {0x5480002Cu, 0x7C040040u, 0x41820020u};
const std::uint32_t kScale[] = {0x548006FFu, 0x7F2531D6u, 0x3800FFFFu, 0x90070000u, 0x408200A0u};
const std::uint32_t kStep[] = {0x7FDEBA14u, 0x7F39BA14u, 0x3B180001u, 0x7C18E840u, 0x4180FF60u};

struct Code {
    std::vector<std::uint32_t> words;
    std::vector<std::uint8_t> bytes;

    template <std::size_t N>
    std::uint32_t put(const std::uint32_t (&run)[N]) {
        const std::uint32_t at = kBase + static_cast<std::uint32_t>(4 * words.size());
        words.insert(words.end(), run, run + N);
        for (int i = 0; i < 7; ++i) words.push_back(kNop);
        return at;
    }
    std::vector<riftwii::CodeRange> ranges() {
        bytes.clear();
        for (std::uint32_t w : words) {
            bytes.push_back(static_cast<std::uint8_t>(w >> 24));
            bytes.push_back(static_cast<std::uint8_t>(w >> 16));
            bytes.push_back(static_cast<std::uint8_t>(w >> 8));
            bytes.push_back(static_cast<std::uint8_t>(w));
        }
        return {riftwii::CodeRange{kBase, bytes.data(), bytes.size()}};
    }
};

// Where each part landed, for the checks.
struct OldDriver {
    std::uint32_t capacity, read_scale, read_step, write_scale, write_step, read_align, write_align;
};

OldDriver put_old_driver(Code& code, bool with_write_align = true) {
    OldDriver d{};
    d.read_scale = code.put(kScale) + 4;
    d.read_step = code.put(kStep) + 4;
    d.write_scale = code.put(kScale) + 4;
    d.write_step = code.put(kStep) + 4;
    d.capacity = code.put(kOldCapacity) + 4;
    d.read_align = code.put(kAlign) + 4;
    if (with_write_align) d.write_align = code.put(kAlign) + 4;
    return d;
}

std::uint32_t replacement_at(const SdhcDriverPlan& plan, std::uint32_t address) {
    for (const riftwii::SdhcWord& w : plan.words) {
        if (w.address == address) return w.replacement;
    }
    return 0;
}

void test_old_driver_is_patched() {
    Code code;
    const OldDriver d = put_old_driver(code);
    const SdhcDriverPlan plan = riftwii::plan_sdhc_driver(code.ranges());
    EXPECT_TRUE(plan.kind == SdhcDriver::Patchable);
    EXPECT_EQ(plan.words.size(), 12u);
    // Every word replaces what is there.
    for (const riftwii::SdhcWord& w : plan.words) {
        EXPECT_EQ(code.words[(w.address - kBase) / 4], w.original);
    }
    EXPECT_EQ(replacement_at(plan, d.read_align), 0x7C042040u);   // cmplw r4,r4
    EXPECT_EQ(replacement_at(plan, d.write_align), 0x7C042040u);
    EXPECT_EQ(replacement_at(plan, d.read_scale), 0x7CB92B78u);   // mr r25,r5
    EXPECT_EQ(replacement_at(plan, d.write_scale), 0x7CB92B78u);
    EXPECT_EQ(replacement_at(plan, d.read_step), 0x3B390001u);    // addi r25,r25,1
    EXPECT_EQ(replacement_at(plan, d.write_step), 0x3B390001u);
    // The capacity: C_SIZE from r1+12, (C_SIZE + 1) * 1024, r0 = 9, and a
    // `b` from the sixth word to the old maths' last step.
    EXPECT_EQ(replacement_at(plan, d.capacity), 0x8061000Cu);
    EXPECT_EQ(replacement_at(plan, d.capacity + 4), 0x5463C2BEu);
    EXPECT_EQ(replacement_at(plan, d.capacity + 8), 0x38630001u);
    EXPECT_EQ(replacement_at(plan, d.capacity + 12), 0x1CC30400u);
    EXPECT_EQ(replacement_at(plan, d.capacity + 16), 0x38000009u);
    EXPECT_EQ(replacement_at(plan, d.capacity + 20), 0x4800002Cu);
    EXPECT_EQ(code.words[(d.capacity + 0x40 - kBase) / 4], 0x5403043Eu);
}

void test_later_driver_needs_nothing() {
    Code code;
    code.put(kNewCapacity);
    code.put(kAlign);
    const SdhcDriverPlan plan = riftwii::plan_sdhc_driver(code.ranges());
    EXPECT_TRUE(plan.kind == SdhcDriver::HandlesSdhc);
    EXPECT_TRUE(plan.words.empty());
}

void test_part_missing_is_unknown() {
    Code code;
    put_old_driver(code, false);
    const SdhcDriverPlan plan = riftwii::plan_sdhc_driver(code.ranges());
    EXPECT_TRUE(plan.kind == SdhcDriver::Unknown);
    EXPECT_TRUE(plan.words.empty());
    EXPECT_TRUE(plan.why.find("offset check was found 1 times, not 2") != std::string::npos);
}

void test_extra_copies_are_unknown() {
    Code code;
    put_old_driver(code);
    for (int i = 0; i < 5; ++i) code.put(kAlign);
    const SdhcDriverPlan plan = riftwii::plan_sdhc_driver(code.ranges());
    EXPECT_TRUE(plan.kind == SdhcDriver::Unknown);
    EXPECT_TRUE(plan.words.empty());
    EXPECT_TRUE(plan.why.find("offset check was found more than 2 times") != std::string::npos);
}

void test_two_drivers_are_unknown() {
    Code code;
    put_old_driver(code);
    code.put(kNewCapacity);
    const SdhcDriverPlan plan = riftwii::plan_sdhc_driver(code.ranges());
    EXPECT_TRUE(plan.kind == SdhcDriver::Unknown);
    EXPECT_TRUE(plan.words.empty());
}

void test_no_driver_is_unknown() {
    Code code;
    code.put(kAlign);
    EXPECT_TRUE(riftwii::plan_sdhc_driver(code.ranges()).kind == SdhcDriver::Unknown);
    EXPECT_TRUE(riftwii::plan_sdhc_driver({}).kind == SdhcDriver::Unknown);
}

}  // namespace

int main() {
    test_old_driver_is_patched();
    test_later_driver_needs_nothing();
    test_part_missing_is_unknown();
    test_extra_copies_are_unknown();
    test_two_drivers_are_unknown();
    test_no_driver_is_unknown();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "sdhcdriver: all tests passed" << std::endl;
    return 0;
}

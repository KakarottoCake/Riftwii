// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Finding the two places in an IOS's disc program (riftwii/iosdisc.hpp). The
// programs here are made up: Nintendo's are not in the repository.
#include "riftwii/iosdisc.hpp"

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "riftwii/byteorder.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using Bytes = std::vector<std::uint8_t>;

namespace {

constexpr u32 kNotesOffset = 0x100;
constexpr u32 kCodeOffset = 0x200;
constexpr u32 kCodeBytes = 0x3000;
constexpr u32 kHashCallAt = 0x20201200;

// Two routines that start as made-up ones do: push, then five plain
// instructions.
constexpr u32 kStart[3] = {0xB5F01C04, 0x1C0D9000, 0x2600B082};

void put_code(Bytes& bytes, u32 address, u32 word) { put_be32(&bytes[kCodeOffset + address - 0x20200000], word); }
void put_half(Bytes& bytes, u32 address, u16 op) { put_be16(&bytes[kCodeOffset + address - 0x20200000], op); }

void put_call(Bytes& bytes, u32 from, u32 to) {
    const u32 distance = to - (from + 4);
    put_half(bytes, from, static_cast<u16>(0xF000 | ((distance >> 12) & 0x7FF)));
    put_half(bytes, from + 2, static_cast<u16>(0xF800 | ((distance >> 1) & 0x7FF)));
}

Bytes make_module(const ios_disc::Build& build = ios_disc::kBuilds[0]) {
    Bytes bytes(kCodeOffset + kCodeBytes);
    put_be32(&bytes[0], 0x7F454C46);
    put_be32(&bytes[24], 0x20200000);
    put_be32(&bytes[28], 0x34);
    put_be16(&bytes[42], 0x20);
    put_be16(&bytes[44], 3);
    const u32 pieces[3][8] = {
        {4, kNotesOffset, 0, 0, 0x34, 0x34, 0x00300004, 4},
        {1, kCodeOffset, 0x20200000, 0x13AB0000, kCodeBytes, kCodeBytes, 0x00300005, 0x8000},
        {1, 0, 0x20208000, 0x13AB8000, 0, 0x26000, 0x00300006, 0x8000},
    };
    for (u32 i = 0; i < 3; ++i)
        for (u32 j = 0; j < 8; ++j) put_be32(&bytes[0x34 + i * 0x20 + j * 4], pieces[i][j]);
    const u32 notes[] = {0, 0x28, 6, 0x0B, 3, 9, 0x20200000, 0x7D, 0x54, 0x7E, 0x2000, 0x7F, 0x2022E000};
    for (u32 i = 0; i < 13; ++i) put_be32(&bytes[kNotesOffset + i * 4], notes[i]);
    put_code(bytes, ios_disc::kMarkAt, build.mark);
    for (const u32 at : {ios_disc::kIoctlAt, ios_disc::kCommandAt})
        for (u32 i = 0; i < 3; ++i) put_code(bytes, at + i * 4, kStart[i]);
    put_call(bytes, 0x20200100, ios_disc::kIoctlAt);
    put_call(bytes, 0x20200502, ios_disc::kCommandAt);
    put_call(bytes, 0x20201000, ios_disc::kCommandAt);  // backward
    put_code(bytes, 0x20200A00, ios_disc::kCommandAt | 1);
    put_half(bytes, build.read_hash_at, 0xB570);
    put_call(bytes, kHashCallAt, build.read_hash_at);
    return bytes;
}

IosDiscModule read(const Bytes& bytes) {
    IosDiscModule module;
    std::string error;
    EXPECT_TRUE(read_ios_disc_module(bytes.data(), bytes.size(), module, error));
    EXPECT_EQ(error, "");
    return module;
}

void test_known(const ios_disc::Build& build) {
    const Bytes bytes = make_module(build);
    EXPECT_TRUE(is_ios_disc_module(bytes.data(), bytes.size()));
    const IosDiscModule module = read(bytes);
    EXPECT_EQ(ios_disc_problem(module), "");
    EXPECT_EQ(module.entry, 0x20200000u);
    EXPECT_EQ(module.mark, build.mark);
    EXPECT_TRUE(module.build == &build);
    EXPECT_EQ(module.read_hash.address, build.read_hash_at);
    EXPECT_EQ(module.read_hash.calls, 1u);
    EXPECT_EQ(module.read_hash.problem, "");
    EXPECT_EQ(module.processes, 1u);
    EXPECT_EQ(module.process, 3u);
    EXPECT_EQ(module.priority, 0x54u);
    EXPECT_EQ(module.stack_bytes, 0x2000u);
    EXPECT_EQ(module.segments.size(), std::size_t{3});
    for (const IosDiscPlace* const place : {&module.ioctl, &module.command})
        for (u32 i = 0; i < 3; ++i) EXPECT_EQ(place->words[i], kStart[i]);
    EXPECT_EQ(module.ioctl.calls, 1u);
    EXPECT_EQ(module.ioctl.pointers, 0u);
    EXPECT_EQ(module.command.calls, 2u);
    EXPECT_EQ(module.command.pointers, 1u);
    EXPECT_EQ(module.memory_from, 0x20200000u);
    EXPECT_EQ(module.memory_to, 0x2022E000u);
    EXPECT_EQ(module.image_problem, "");
}

// A program with a known build's word, and something else where that build has
// the two places that differ.
void test_word_without_its_layout() {
    for (const ios_disc::Build& build : ios_disc::kBuilds) {
        Bytes bytes = make_module(build);
        put_half(bytes, build.read_hash_at, 0xB470);  // a push without the way back
        IosDiscModule module = read(bytes);
        EXPECT_TRUE(module.build == &build);
        EXPECT_EQ(ios_disc_problem(module), std::string("it has the word of ") + build.name +
                                                ", but what reads a disc's hash is not where it should be");
        EXPECT_FALSE(module.read_hash.problem.empty());
        // A routine that starts there, but that nothing uses: not the one meant.
        bytes = make_module(build);
        put_code(bytes, kHashCallAt, 0);
        module = read(bytes);
        EXPECT_EQ(module.read_hash.calls, 0u);
        EXPECT_EQ(ios_disc_problem(module), std::string("it has the word of ") + build.name +
                                                ", but nothing in it uses what should read a disc's hash");
        EXPECT_FALSE(module.read_hash.problem.empty());
        // A word with its address is a use too.
        put_code(bytes, kHashCallAt, build.read_hash_at | 1);
        module = read(bytes);
        EXPECT_EQ(module.read_hash.pointers, 1u);
        EXPECT_EQ(ios_disc_problem(module), "");
        bytes = make_module(build);
        put_be32(&bytes[0x34 + 2 * 0x20 + 20], build.read_control_at + 1 - 0x20208000);
        EXPECT_TRUE(ios_disc_problem(read(bytes)).find("no memory") != std::string::npos);
        // In a gap: the piece starts behind it, and the program's memory goes on.
        bytes = make_module(build);
        put_be32(&bytes[0x34 + 2 * 0x20 + 8], build.read_control_at + 1);
        put_be32(&bytes[0x34 + 2 * 0x20 + 12], build.read_control_at + 1);
        module = read(bytes);
        EXPECT_TRUE(module.memory_from < build.read_control_at && module.memory_to > build.read_control_at + 2);
        EXPECT_TRUE(ios_disc_problem(module).find("no memory") != std::string::npos);
    }
    // One build's word in the other's program, both ways.
    for (std::size_t i = 0; i < 2; ++i) {
        const ios_disc::Build& word = ios_disc::kBuilds[i];
        Bytes bytes = make_module(ios_disc::kBuilds[1 - i]);
        put_code(bytes, ios_disc::kMarkAt, word.mark);
        const IosDiscModule module = read(bytes);
        EXPECT_TRUE(module.build == &word);
        EXPECT_TRUE(ios_disc_problem(module).find(std::string("the word of ") + word.name) != std::string::npos);
    }
    EXPECT_FALSE(IosDiscModule().image_problem.empty());
    EXPECT_EQ(ios_disc_problem(IosDiscModule()), "RiftWii finds no disc drive program among its files");
}

void test_refused() {
    Bytes bytes = make_module();
    put_code(bytes, ios_disc::kMarkAt, 0x20207DB8);
    const IosDiscModule unknown = read(bytes);
    EXPECT_TRUE(unknown.build == nullptr);
    EXPECT_FALSE(unknown.image_problem.empty());
    EXPECT_EQ(ios_disc_problem(unknown),
              "it is another build than those RiftWii knows (0x20207db8, not 0x20207ea8 of a Wii's build or "
              "0x20207ec4 of a Wii U's build)");

    // Branches and calls into the moved instructions; to the routine's start or
    // right behind them they are fine.
    const struct {
        u16 op;
        u32 at;
        bool refused;
    } branches[] = {
        {0xE7FD, ios_disc::kIoctlAt + 12, true},   // b to +10
        {0xE7FE, ios_disc::kIoctlAt + 12, false},  // b to +12
        {0xD0F9, ios_disc::kIoctlAt + 12, true},   // beq to +2
        {0xD0F8, ios_disc::kIoctlAt + 12, false},  // beq to +0
        {0xDFF9, ios_disc::kIoctlAt + 12, false},  // svc
    };
    for (const auto& branch : branches) {
        bytes = make_module();
        put_half(bytes, branch.at, branch.op);
        EXPECT_EQ(ios_disc_problem(read(bytes)).find("middle of its start") != std::string::npos, branch.refused);
    }
    bytes = make_module();
    put_call(bytes, 0x20201100, ios_disc::kCommandAt + 6);
    EXPECT_TRUE(ios_disc_problem(read(bytes)).find("commands the drive") != std::string::npos);

    // The file ends before the second place.
    bytes = make_module();
    put_be32(&bytes[0x34 + 0x20 + 16], 0xF00);
    EXPECT_TRUE(ios_disc_problem(read(bytes)).find("nothing there") != std::string::npos);
}

void test_moved_instructions() {
    const u32 good[3] = {0xB5F01C04, 0x1C0D9000, 0x2600B082};
    EXPECT_EQ(moved_thumb_problem(good), "");
    const u32 no_return[3] = {0xB4F01C04, 0x1C0D9000, 0x2600B082};
    EXPECT_TRUE(moved_thumb_problem(no_return).find("routine") != std::string::npos);
    // Each of these as the last of the six.
    const u16 staying[] = {0xD001, 0xE001, 0xF000, 0xF801, 0x4801, 0xA001, 0x4718, 0x4798, 0x4678, 0x4687,
                           0x447B, 0xBD10, 0xBE00, 0xB140, 0xB662, 0xDF00, 0xBF00};
    for (const u16 op : staying) {
        const u32 words[3] = {good[0], good[1], good[2] >> 16 << 16 | op};
        if (moved_thumb_problem(words) != "its instruction 6 can't run elsewhere") {
            std::cerr << std::hex << op << std::dec << " passed" << std::endl;
            ++g_failures;
        }
    }
    const u16 moving[] = {0x4657, 0x4646, 0x46C2, 0x6805, 0xB4C0, 0xBC30, 0x4288, 0xC810, 0xA801, 0xB084, 0x9001};
    for (const u16 op : moving) {
        const u32 words[3] = {good[0], good[1], good[2] >> 16 << 16 | op};
        EXPECT_EQ(moved_thumb_problem(words), "");
    }
}

void test_other_files() {
    Bytes bytes = make_module();
    put_be32(&bytes[0x34 + 0x20 + 8], 0x20300000);
    EXPECT_FALSE(is_ios_disc_module(bytes.data(), bytes.size()));
    EXPECT_FALSE(is_ios_disc_module(nullptr, 0));
    bytes = make_module();
    bytes.resize(0x300);  // a piece ends behind the file
    EXPECT_FALSE(is_ios_disc_module(bytes.data(), bytes.size()));
    IosDiscModule module;
    std::string error;
    EXPECT_FALSE(read_ios_disc_module(bytes.data(), bytes.size(), module, error));
    EXPECT_FALSE(error.empty());
}

}  // namespace

int main() {
    // d2x's two builds of IOS58's disc program.
    static_assert(sizeof ios_disc::kBuilds / sizeof ios_disc::kBuilds[0] == 2, "test_word_without_its_layout");
    EXPECT_EQ(ios_disc::kBuilds[1].mark, 0x20207EC4u);
    EXPECT_EQ(ios_disc::kBuilds[1].read_hash_at, 0x20202958u);
    EXPECT_EQ(ios_disc::kBuilds[1].read_control_at, 0x2022DD60u);
    for (const ios_disc::Build& build : ios_disc::kBuilds) test_known(build);
    test_refused();
    test_word_without_its_layout();
    test_moved_instructions();
    test_other_files();
    if (g_failures == 0) std::cout << "All iosdisc tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

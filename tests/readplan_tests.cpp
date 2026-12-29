// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Which parts of a game `readtest` reads (riftwii/readplan.hpp).
#include "riftwii/readplan.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include "riftwii/byteorder.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

namespace {

struct File {
    u64 offset;
    u32 size;
};

// A root with a folder, and the files in that.
Fst make_fst(const std::vector<File>& files) {
    std::vector<std::uint8_t> bytes((files.size() + 2) * 12);
    const u32 count = static_cast<u32>(files.size() + 2);
    put_be32(&bytes[0], 0x01000000);
    put_be32(&bytes[8], count);
    put_be32(&bytes[12], 0x01000001);
    put_be32(&bytes[20], count);
    for (std::size_t i = 0; i < files.size(); ++i) {
        put_be32(&bytes[24 + i * 12], static_cast<u32>(3 + i * 6));
        put_be32(&bytes[28 + i * 12], static_cast<u32>(files[i].offset >> 2));
        put_be32(&bytes[32 + i * 12], files[i].size);
    }
    const auto add = [&bytes](const std::string& name) {
        bytes.insert(bytes.end(), name.begin(), name.end());
        bytes.push_back(0);
    };
    add("");
    add("d");
    for (std::size_t i = 0; i < files.size(); ++i) add("f" + std::to_string(1000 + i));
    Fst fst;
    std::string error;
    EXPECT_TRUE(Fst::parse(bytes.data(), bytes.size(), true, fst, error));
    EXPECT_EQ(error, "");
    return fst;
}

bool inside(const std::vector<File>& files, u32 word, u32 bytes) {
    const u64 at = u64(word) << 2;
    return std::any_of(files.begin(), files.end(),
                       [&](const File& f) { return at >= f.offset && at + bytes <= f.offset + f.size; });
}

void test_large_game() {
    // One behind 4 GB, one too small for any read, one that is not whole reads.
    const std::vector<File> files = {{0x10000, 5 << 20}, {0x700000, 0x7FFF}, {0x800004, 0x50001},
                                     {0x100000000, 200u << 20}, {0x140000000, 0x8000}};
    const Fst fst = make_fst(files);
    std::vector<ReadTestPart> parts(kReadTestParts), again(kReadTestParts);
    u32 big = 0, small = 0;
    plan_read_test(fst, parts.data(), big, small);
    EXPECT_EQ(big, kReadTestBigParts);
    EXPECT_EQ(small, kReadTestSmallParts);
    u32 outside = 0;
    std::set<u32> places;
    for (u32 i = 0; i < big; ++i)
        if (!inside(files, parts[i].word_offset, kReadTestBigBytes)) ++outside;
    for (u32 i = big; i < big + small; ++i) {
        if (!inside(files, parts[i].word_offset, kReadTestSmallBytes)) ++outside;
        places.insert(parts[i].word_offset);
    }
    EXPECT_EQ(outside, 0u);
    EXPECT_EQ(parts[0].word_offset, 0x4000u);
    EXPECT_EQ(parts[1].word_offset, 0x4000u + kReadTestBigBytes / 4);
    EXPECT_EQ(parts[40].word_offset, 0x800004u / 4);
    EXPECT_EQ(parts[42].word_offset, 0x40000000u);
    // Really all over, and not in order.
    EXPECT_TRUE(places.size() > 500);
    u32 back = 0;
    for (u32 i = big + 1; i < big + small; ++i) back += parts[i].word_offset < parts[i - 1].word_offset;
    EXPECT_TRUE(back > 100);
    plan_read_test(fst, again.data(), big, small);
    EXPECT_TRUE(std::equal(parts.begin(), parts.end(), again.begin(),
                           [](const ReadTestPart& a, const ReadTestPart& b) { return a.word_offset == b.word_offset; }));
}

void test_small_games() {
    std::vector<ReadTestPart> parts(kReadTestParts);
    u32 big = 9, small = 9;
    plan_read_test(make_fst({{0x10000, 0x7FFF}}), parts.data(), big, small);
    EXPECT_EQ(big + small, 0u);
    plan_read_test(Fst(), parts.data(), big, small);
    EXPECT_EQ(big + small, 0u);
    plan_read_test(make_fst({{0x10000, 0x8000}}), parts.data(), big, small);
    EXPECT_EQ(big, 0u);
    EXPECT_EQ(small, kReadTestSmallParts);
    EXPECT_EQ(parts[kReadTestSmallParts - 1].word_offset, 0x4000u);
    plan_read_test(make_fst({{0x10000, 3 * kReadTestBigBytes}}), parts.data(), big, small);
    EXPECT_EQ(big, 3u);
}

}  // namespace

int main() {
    test_large_game();
    test_small_games();
    if (g_failures == 0) std::cout << "All readplan tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

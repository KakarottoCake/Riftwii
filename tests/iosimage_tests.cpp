// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Reading an IOS's boot content (riftwii/iosimage.hpp). The images here are
// made up: Nintendo's are not in the repository.
#include "riftwii/iosimage.hpp"

#include <cstddef>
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

namespace {

constexpr std::uint32_t kLoaderSize = 0x40;
constexpr std::uint32_t kElfAt = 0x10 + kLoaderSize;
constexpr std::uint32_t kTableAt = 0x34;
constexpr std::uint32_t kKernelAt = 0x240;  // in the ELF, behind the table
constexpr std::uint16_t kSegments = 15;
constexpr std::uint32_t kKernelSize = 0x3000;
constexpr std::uint32_t kModuleAddress = 0x13A80000;
constexpr std::uint32_t kModuleSize = 0x2000;

struct KernelWords {
    std::uint32_t module_call_at, module_call, next_ios_call_at, next_ios_call, game_end_at;
};
constexpr KernelWords kWii56To80 = {0x17D4, 0xFFFF2488, 0x131C, 0xFFFF2564, 0x1AC};
constexpr KernelWords kWii37To55 = {0x1788, 0xFFFF22C8, 0x12E8, 0xFFFF23A4, 0x1AC};
constexpr KernelWords kWii28To38 = {0x1778, 0xFFFF2278, 0x12E4, 0xFFFF2348, 0x1AC};
constexpr KernelWords kWii36 = {0x175C, 0xFFFF2208, 0x12DC, 0xFFFF22D8, 0x1AC};
constexpr KernelWords k56To80 = {0x17D4, 0xFFFF24A8, 0x131C, 0xFFFF2584, 0x1B8};
constexpr KernelWords k37To55 = {0x1788, 0xFFFF22E8, 0x12E8, 0xFFFF23C4, 0x1B8};
constexpr KernelWords k28To38 = {0x1778, 0xFFFF2298, 0x12E4, 0xFFFF2368, 0x1B8};

void put16(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint16_t value) { put_be16(&bytes[at], value); }
void put32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) { put_be32(&bytes[at], value); }

void put_segment(std::vector<std::uint8_t>& bytes, int index, std::uint32_t type, std::uint32_t offset,
                 std::uint32_t virtual_address, std::uint32_t physical_address, std::uint32_t file_size,
                 std::uint32_t memory_size) {
    const std::size_t at = kElfAt + kTableAt + static_cast<std::size_t>(index) * 0x20;
    const std::uint32_t words[] = {type, offset, virtual_address, physical_address, file_size, memory_size};
    for (std::size_t i = 0; i < 6; ++i) put32(bytes, at + i * 4, words[i]);
}

// The table, a kernel and modules that have more memory than file.
std::vector<std::uint8_t> make_image(const KernelWords& kernel, std::uint32_t game_end = 0x935E0000) {
    const std::uint32_t elf_size = kKernelAt + kKernelSize;
    std::vector<std::uint8_t> bytes(kElfAt + elf_size, 0);
    put32(bytes, 0, 0x10);
    put32(bytes, 4, kLoaderSize);
    put32(bytes, 8, elf_size);
    put32(bytes, kElfAt, 0x7F454C46);
    put32(bytes, kElfAt + 24, 0xFFFF0000);
    put32(bytes, kElfAt + 28, kTableAt);
    put16(bytes, kElfAt + 42, 0x20);
    put16(bytes, kElfAt + 44, kSegments);
    put_segment(bytes, 0, 6, kTableAt, 0x138F0000, 0x138F0000, 0x60, 0x60);
    put_segment(bytes, 1, 1, kKernelAt, 0xFFFF0000, 0x0D410000, kKernelSize, kKernelSize);
    for (int i = 2; i < kSegments; ++i) {
        const std::uint32_t address = kModuleAddress + static_cast<std::uint32_t>(i - 2) * 0x10000;
        put_segment(bytes, i, 1, kKernelAt, address, address, 0x10, kModuleSize);
    }
    const std::size_t words = kElfAt + kKernelAt;
    put32(bytes, words + kernel.module_call_at, kernel.module_call);
    put32(bytes, words + kernel.next_ios_call_at, kernel.next_ios_call);
    put32(bytes, words + kernel.game_end_at, game_end);
    return bytes;
}

bool parses(const std::vector<std::uint8_t>& bytes, IosImage& image) {
    std::string error;
    const bool ok = parse_ios_image(bytes.data(), bytes.size(), image, error);
    EXPECT_EQ(ok, error.empty());
    return ok;
}

void test_known_kernels() {
    const struct {
        KernelWords words;
        IosKernel kernel;
    } cases[] = {{kWii56To80, IosKernel::WiiIos56To80},   {kWii37To55, IosKernel::WiiIos37And41To55},
                 {kWii28To38, IosKernel::WiiIos28To35And38}, {kWii36, IosKernel::WiiIos36},
                 {k56To80, IosKernel::WiiUIos56To80},    {k37To55, IosKernel::WiiUIos37And41To55},
                 {k28To38, IosKernel::WiiUIos28To38}};
    for (const auto& c : cases) {
        IosImage image;
        EXPECT_TRUE(parses(make_image(c.words), image));
        EXPECT_TRUE(image.kernel == c.kernel);
        EXPECT_EQ(image.segments.size(), std::size_t(kSegments));
        EXPECT_EQ(image.game_mem2_end, 0x935E0000u);
        // Where iosstart.cpp changes the kernel, and what it checks first.
        EXPECT_EQ(image.module_call_at, 0xFFFF0000u + c.words.module_call_at);
        EXPECT_EQ(image.module_call, c.words.module_call);
        EXPECT_EQ(image.next_ios_call_at, 0xFFFF0000u + c.words.next_ios_call_at);
        EXPECT_EQ(image.next_ios_call, c.words.next_ios_call);
        EXPECT_EQ(ios_image_problem(image), std::string());
    }
}

// One word off is another kernel: it is read, but never built on.
void test_unknown_kernel() {
    for (const std::uint32_t at : {k56To80.module_call_at, k56To80.next_ios_call_at}) {
        std::vector<std::uint8_t> bytes = make_image(k56To80);
        bytes[kElfAt + kKernelAt + at + 3] ^= 4;
        IosImage image;
        EXPECT_TRUE(parses(bytes, image));
        EXPECT_TRUE(image.kernel == IosKernel::Unknown);
        EXPECT_FALSE(ios_image_problem(image).empty());
    }
}

// IOS28: a known kernel that gives games the memory the others keep.
void test_other_memory_split() {
    IosImage image;
    for (const KernelWords& kernel : {k28To38, kWii28To38}) {
        EXPECT_TRUE(parses(make_image(kernel, 0x937E0000), image));
        EXPECT_TRUE(image.kernel != IosKernel::Unknown);
        EXPECT_EQ(image.game_mem2_end, 0x937E0000u);
        EXPECT_FALSE(ios_image_problem(image).empty());
    }
}

// The versions Nintendo emptied: the kernel is known, but games need more.
void test_emptied_ios() {
    std::vector<std::uint8_t> bytes = make_image(kWii56To80);
    put16(bytes, kElfAt + 44, 12);
    IosImage image;
    EXPECT_TRUE(parses(bytes, image));
    EXPECT_TRUE(image.kernel == IosKernel::WiiIos56To80);
    EXPECT_FALSE(ios_image_problem(image).empty());
}

void test_other_entry() {
    std::vector<std::uint8_t> bytes = make_image(k56To80);
    put32(bytes, kElfAt + 24, 0x20000000);
    IosImage image;
    EXPECT_TRUE(parses(bytes, image));
    EXPECT_FALSE(ios_image_problem(image).empty());
}

void test_free_memory() {
    IosImage image;
    EXPECT_TRUE(parses(make_image(k56To80), image));
    EXPECT_TRUE(ios_memory_is_free(image, kModuleAddress - 0x1000, 0x1000));
    EXPECT_FALSE(ios_memory_is_free(image, kModuleAddress - 0x1000, 0x1001));
    // Past what the file fills, but the module clears it for itself.
    EXPECT_FALSE(ios_memory_is_free(image, kModuleAddress + kModuleSize - 4, 4));
    EXPECT_TRUE(ios_memory_is_free(image, kModuleAddress + kModuleSize, 0x1000));
    // The end of the address space does not wrap round to a free range.
    EXPECT_FALSE(ios_memory_is_free(image, 0x10000000, 0xFFFFFFFF));
}

void test_damaged_images() {
    IosImage image;
    std::string error;
    EXPECT_FALSE(parse_ios_image(nullptr, 0, image, error));
    const std::vector<std::uint8_t> good = make_image(k56To80);
    // Cut off anywhere.
    for (std::size_t size = 0; size < good.size(); size += 0x31) {
        // A copy of exactly that size, so a read past its end is caught.
        const std::vector<std::uint8_t> cut(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size));
        EXPECT_FALSE(parse_ios_image(cut.data(), cut.size(), image, error));
    }
    const struct {
        std::size_t at;
        std::uint32_t value;
    } damage[] = {
        {0, 0x20},                             // another header
        {4, 0xFFFFFFF0},                       // a loader larger than any
        {8, 0xFFFFFFFC},                       // a kernel larger than any
        {8, 0x30},                             // no room for its header
        {kElfAt, 0x7F454C47},                  // not an ELF
        {kElfAt + 28, 0xFFFFFFF0},             // the table outside the file
        {kElfAt + 44, 0},                      // no pieces
        {kElfAt + 44, 0xFFFF0000},             // too many pieces
        {kElfAt + kTableAt + 0x24, 0xFFFFFFF0},  // a piece outside the file
        {kElfAt + kTableAt + 0x30, 0xFFFFFFF0},  // a piece longer than the file
    };
    for (const auto& d : damage) {
        std::vector<std::uint8_t> bytes = good;
        put32(bytes, d.at, d.value);
        EXPECT_FALSE(parse_ios_image(bytes.data(), bytes.size(), image, error));
        EXPECT_FALSE(error.empty());
    }
}

// One word of a Wii's kernel and one of a Wii U's are neither.
void test_mixed_kernel() {
    const KernelWords mixed = {0x17D4, 0xFFFF2488, 0x131C, 0xFFFF2584, 0x1AC};
    IosImage image;
    EXPECT_TRUE(parses(make_image(mixed), image));
    EXPECT_TRUE(image.kernel == IosKernel::Unknown);
    EXPECT_EQ(image.game_mem2_end, 0u);
}

// The words are looked for by address, so a kernel shorter than they are
// far in has none.
void test_short_kernel() {
    std::vector<std::uint8_t> bytes = make_image(k56To80);
    put32(bytes, kElfAt + kTableAt + 0x20 + 16, 0x17D6);
    IosImage image;
    EXPECT_TRUE(parses(bytes, image));
    EXPECT_TRUE(image.kernel == IosKernel::Unknown);
}

}  // namespace

int main() {
    test_known_kernels();
    test_unknown_kernel();
    test_other_memory_split();
    test_emptied_ios();
    test_other_entry();
    test_free_memory();
    test_damaged_images();
    test_short_kernel();
    test_mixed_kernel();
    if (g_failures == 0) std::cout << "All iosimage tests passed." << std::endl;
    return g_failures == 0 ? 0 : 1;
}

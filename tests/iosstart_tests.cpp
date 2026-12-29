// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Starting an IOS from a copy in memory (riftwii/iosstart.hpp): the block's
// own ARM words run here on a small ARM stand-in, with a data cache that
// loses what was not written back, against a made-up kernel and image.
// Nothing of Nintendo's is in the repository.
#include "riftwii/iosstart.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "arm926.hpp"
#include "riftwii/byteorder.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

using u8 = std::uint8_t;
using namespace arm926;

constexpr u32 kReturnAddress = 0xFFFF1300;  // where the made-up kernel calls from

constexpr u32 kBlock = 0x11000000;
constexpr u32 kLoaded = 0x10100000;
constexpr u32 kImageBytes = 0x1230;

IosImage made_up_kernel() {
    IosImage image;
    image.kernel = IosKernel::WiiIos56To80;
    image.loader_size = 0x230;
    image.elf_size = 0xFF0;
    image.module_call_at = 0xFFFF17D4;
    image.module_call = 0xFFFF2488;
    image.next_ios_call_at = 0xFFFF131C;
    image.next_ios_call = 0xFFFF2564;
    return image;
}

u32 image_word(u32 at) { return 0x1D000000u + at * 0x10001u; }

struct Setup {
    std::vector<u8> block;
    Arm arm;

    Setup() : block(ios_start_block_bytes(kImageBytes)) {
        const IosImage kernel = made_up_kernel();
        std::string error;
        EXPECT_EQ(ios_image_bytes(kernel), kImageBytes);
        EXPECT_TRUE(make_ios_start_block(kernel, kImageBytes, kBlock, block.data(), error));
        EXPECT_EQ(error, "");
        for (u32 at = 0; at < kImageBytes; at += 4) {
            put_be32(&block[ios_start::kCopyAt + at], image_word(at));
            arm.memory[kLoaded + at] = image_word(at);
        }
        arm.memory[kernel.module_call_at] = kernel.module_call;
        arm.memory[kernel.next_ios_call_at] = kernel.next_ios_call;
        arm.protected_word = kernel.next_ios_call_at;
        const std::array<u32, 8> landing = ios_landing_words(kBlock);
        for (u32 i = 0; i < 8; ++i) arm.memory[i * 4] = landing[i];
        put_block();
    }
    // The PowerPC writes the block to memory; the ARM's cache isn't told.
    void put_block() {
        for (u32 at = 0; at < block.size(); at += 4) arm.memory[kBlock + at] = be32(&block[at]);
    }
    u32 in_block(u32 at) { return arm.memory[kBlock + at]; }
    u32 hook() { return arm.memory[0xFFFF131C]; }

    // As IOS's idle thread arrives.
    u32 change(u32 mode_bits) {
        arm.cpsr = mode_bits;
        return arm.run(0, 0xFFFFFFF0);
    }
    // As the kernel calls it. What is left changed by it is checked here.
    // r0-r3 and r12 are caller-saved; r4-r11, r13, r14 and the CPSR control
    // bits must come back as the kernel had them.
    void start(u32 loaded = kLoaded) {
        for (u32 i = 0; i < 13; ++i) arm.r[i] = 0xA0000000 + i;
        arm.r[13] = 0x5000;
        arm.r[6] = loaded;
        arm.r[14] = kReturnAddress;
        arm.cpsr = kSupervisorMode | 0x80;
        arm.control = 0x1005;
        arm.written.clear();
        arm.wrote_while_on = false;
        EXPECT_EQ(arm.run(kBlock + ios_start::kNextIosCode, kReturnAddress), kReturnAddress);
        EXPECT_FALSE(arm.failed);
        for (u32 i = 4; i < 12; ++i) EXPECT_EQ(arm.r[i], i == 6 ? loaded : 0xA0000000 + i);
        EXPECT_EQ(arm.r[13], 0x5000u);
        EXPECT_EQ(arm.r[14], kReturnAddress);
        EXPECT_EQ(arm.cpsr & 0xFF, kSupervisorMode | 0x80);
    }
    bool wrote_only_in_the_scratch() {
        for (const auto& [address, value] : arm.written) {
            if (address < kBlock + ios_start::kChangeAnswer || address >= kBlock + ios_start::kChangeWordCode) return false;
        }
        return true;
    }
    u32 answer() { return in_block(ios_start::kStartAnswer); }
};

u32 number(IosStartAnswer answer) { return static_cast<u32>(answer); }
u32 number(IosChangeAnswer answer) { return static_cast<u32>(answer); }

void test_change_word() {
    // Thumb the first time, ARM after RiftWii's own loop had the thread.
    for (u32 instruction_set : {kThumb, 0u}) {
        Setup s;
        EXPECT_EQ(s.change(kSystemMode | instruction_set), kBlock + 0x178);
        EXPECT_FALSE(s.arm.failed);
        EXPECT_EQ(s.hook(), kBlock + ios_start::kNextIosCode);
        EXPECT_EQ(s.in_block(ios_start::kChangeAnswer), number(IosChangeAnswer::Changed));
        EXPECT_EQ(s.arm.domains, kSomeDomains);
        EXPECT_EQ(s.arm.cpsr & 0xFF, kSystemMode);  // interrupts on, ARM
        for (const auto& [address, value] : s.arm.written)
            EXPECT_TRUE((address & ~31u) == (0xFFFF131Cu & ~31u) || (address & ~31u) == kBlock + ios_start::kChangeAnswer);

        // And back, on the same ARM, whose cache may still hold the first order.
        undo_ios_start_block(s.block.data());
        s.put_block();
        EXPECT_EQ(s.change(s.arm.cpsr), kBlock + 0x178);
        EXPECT_EQ(s.hook(), 0xFFFF2564u);
        EXPECT_EQ(s.in_block(ios_start::kChangeAnswer), number(IosChangeAnswer::Changed));
    }
}

void test_change_word_refuses() {
    for (u32 word : {0xFFFF131Cu, 0xFFFF17D4u}) {
        Setup s;
        s.arm.memory[word] = 0x12345678;
        s.change(kSystemMode | kThumb);
        EXPECT_FALSE(s.arm.failed);
        EXPECT_EQ(s.in_block(ios_start::kChangeAnswer), number(IosChangeAnswer::NotAsKnown));
        EXPECT_EQ(s.arm.memory[word], 0x12345678u);
        EXPECT_EQ(s.hook(), word == 0xFFFF131C ? 0x12345678u : 0xFFFF2564u);
        EXPECT_EQ(s.arm.domains, kSomeDomains);
    }
    // Without the kernel's rights: nothing at all, not even an answer.
    Setup s;
    EXPECT_EQ(s.change(kUserMode | kThumb), kBlock + 0x178);
    EXPECT_FALSE(s.arm.failed);
    EXPECT_TRUE(s.arm.written.empty());
}

void test_swap() {
    Setup s;
    s.start();
    EXPECT_EQ(s.answer(), number(IosStartAnswer::Swapped));
    EXPECT_EQ(s.in_block(ios_start::kLoadedAt), kLoaded);
    EXPECT_EQ(s.arm.instruction_cache_dropped, 1);
    EXPECT_EQ(s.arm.whole_cache_cleans, 1);
    EXPECT_EQ(s.arm.control & kMmuAndCache, 0u);
    EXPECT_FALSE(s.arm.wrote_while_on);  // nothing written before MMU and cache were off
    // Every word of the image was wiped, all of them before the copy went in.
    std::vector<std::pair<u32, u32>> image_writes;
    for (const auto& write : s.arm.written)
        if (write.first >= kLoaded && write.first < kLoaded + kImageBytes) image_writes.push_back(write);
    EXPECT_EQ(image_writes.size(), std::size_t{kImageBytes / 4 * 2});
    for (u32 i = 0; i < image_writes.size(); ++i) {
        const u32 at = i * 4 % kImageBytes;
        EXPECT_EQ(image_writes[i].first, kLoaded + at);
        EXPECT_EQ(image_writes[i].second, i < kImageBytes / 4 ? 0u : image_word(at));
    }
    for (u32 at = 0; at < kImageBytes; at += 4) EXPECT_EQ(s.arm.memory[kLoaded + at], image_word(at));
    // Its neighbours, and the copy, are as they were.
    EXPECT_EQ(s.arm.memory.count(kLoaded - 4), 0u);
    EXPECT_EQ(s.arm.memory.count(kLoaded + kImageBytes), 0u);
    for (u32 at = ios_start::kChangeWordCode; at < s.block.size(); at += 4) EXPECT_EQ(s.in_block(at), be32(&s.block[at]));
}

// A kernel that did not write its cache back before the call: memory still has
// old words of the image, and the right ones are only in the cache.
void test_swap_after_no_flush() {
    Setup s;
    for (u32 at : {0u, 0x24u, kImageBytes - 4}) {
        s.arm.memory[kLoaded + at] = 0x0BAD0000 + at;
        s.arm.leave_in_cache(kLoaded + at, image_word(at));
        EXPECT_EQ(s.arm.memory[kLoaded + at], 0x0BAD0000 + at);
    }
    s.start();
    EXPECT_EQ(s.answer(), number(IosStartAnswer::Swapped));
    for (u32 at = 0; at < kImageBytes; at += 4) EXPECT_EQ(s.arm.memory[kLoaded + at], image_word(at));
}

void test_different() {
    for (u32 at : {0u, 0x10u, 0x700u, kImageBytes - 4}) {
        Setup s;
        put_be32(&s.block[ios_start::kCopyAt + at], image_word(at) ^ 1);
        s.put_block();
        s.start();
        EXPECT_EQ(s.answer(), number(IosStartAnswer::Different));
        EXPECT_EQ(s.in_block(ios_start::kDifferentAt), at);
        EXPECT_TRUE(s.wrote_only_in_the_scratch());
        EXPECT_FALSE(s.arm.wrote_while_on);
        EXPECT_EQ(s.arm.control & kMmuAndCache, 0u);
    }
}

void test_bad_places() {
    constexpr u32 kBlockBytes = 0x1540;  // ios_start_block_bytes(kImageBytes)
    EXPECT_EQ(ios_start_block_bytes(kImageBytes), kBlockBytes);
    const std::pair<u32, IosStartAnswer> places[] = {
        {0, IosStartAnswer::BadAddress},
        {kLoaded + 2, IosStartAnswer::BadAddress},
        {0x0FFFFFFC, IosStartAnswer::BadAddress},
        {0x14000000, IosStartAnswer::BadAddress},
        {0x14000000 - kImageBytes + 4, IosStartAnswer::BadAddress},
        {0xFFFFFFFC, IosStartAnswer::BadAddress},
        {kBlock, IosStartAnswer::Overlaps},
        {kBlock - kImageBytes + 4, IosStartAnswer::Overlaps},
        {kBlock + kBlockBytes - 4, IosStartAnswer::Overlaps},
        {kBlock - kImageBytes, IosStartAnswer::Different},  // allowed; the memory there is empty
        {kBlock + kBlockBytes, IosStartAnswer::Different},
        {0x14000000 - kImageBytes, IosStartAnswer::Different},
    };
    for (const auto& [loaded, expected] : places) {
        Setup s;
        s.start(loaded);
        EXPECT_EQ(s.answer(), number(expected));
        EXPECT_TRUE(s.wrote_only_in_the_scratch());
        EXPECT_FALSE(s.arm.wrote_while_on);
        EXPECT_EQ(s.arm.control & kMmuAndCache, 0u);
    }
}

// A bigger, changed image behind the copy: the loaded one is compared with the
// copy, and the changed one goes in, up to the limit and no further.
constexpr u32 kChangedBytes = kImageBytes + 0x140;
constexpr u32 kLimit = 0x10800000;
u32 changed_word(u32 at) { return 0x2C000000u + at * 0x30007u; }

struct ChangedSetup : Setup {
    ChangedSetup() {
        block.resize(ios_start_block_bytes(kImageBytes, kChangedBytes));
        std::string error;
        EXPECT_TRUE(use_changed_image(block.data(), kChangedBytes, kLimit, error));
        EXPECT_EQ(error, "");
        for (u32 at = 0; at < kChangedBytes; at += 4)
            put_be32(&block[ios_changed_image_at(kImageBytes) + at], changed_word(at));
        put_block();
    }
};

void test_changed_image() {
    ChangedSetup s;
    // Behind the loaded image, where the end of the changed one goes.
    s.arm.memory[kLoaded + kImageBytes] = 0x0BAD0BAD;
    s.start();
    EXPECT_EQ(s.answer(), number(IosStartAnswer::Swapped));
    std::vector<std::pair<u32, u32>> image_writes;
    for (const auto& write : s.arm.written)
        if (write.first < kBlock) image_writes.push_back(write);
    EXPECT_EQ(image_writes.size(), std::size_t{kChangedBytes / 4 * 2});
    for (u32 i = 0; i < image_writes.size(); ++i) {
        const u32 at = i * 4 % kChangedBytes;
        EXPECT_EQ(image_writes[i].first, kLoaded + at);
        EXPECT_EQ(image_writes[i].second, i < kChangedBytes / 4 ? 0u : changed_word(at));
    }
    for (u32 at = 0; at < kChangedBytes; at += 4) EXPECT_EQ(s.arm.memory[kLoaded + at], changed_word(at));
    EXPECT_EQ(s.arm.memory.count(kLoaded + kChangedBytes), 0u);
    for (u32 at = ios_start::kChangeWordCode; at < s.block.size(); at += 4) EXPECT_EQ(s.in_block(at), be32(&s.block[at]));
}

// One word of the loaded image differs from the copy, or the changed image is
// what was loaded: nothing is written, whatever the changed image holds.
void test_changed_image_refused() {
    for (u32 at : {0u, 0x700u, kImageBytes - 4}) {
        ChangedSetup s;
        s.arm.memory[kLoaded + at] ^= 1;
        s.start();
        EXPECT_EQ(s.answer(), number(IosStartAnswer::Different));
        EXPECT_EQ(s.in_block(ios_start::kDifferentAt), at);
        EXPECT_TRUE(s.wrote_only_in_the_scratch());
    }
    ChangedSetup same;
    for (u32 at = 0; at < kChangedBytes; at += 4) same.arm.memory[kLoaded + at] = changed_word(at);
    same.start();
    EXPECT_EQ(same.answer(), number(IosStartAnswer::Different));
    EXPECT_TRUE(same.wrote_only_in_the_scratch());
}

void test_changed_image_places() {
    const u32 block_end = kBlock + ios_start_block_bytes(kImageBytes, kChangedBytes);
    const std::pair<u32, IosStartAnswer> places[] = {
        {kLimit - kChangedBytes, IosStartAnswer::Different},  // allowed; the memory there is empty
        {kLimit - kChangedBytes + 4, IosStartAnswer::BadAddress},
        // Room for the loaded image, but not for the bigger one.
        {kLimit - kImageBytes, IosStartAnswer::BadAddress},
        {kLimit, IosStartAnswer::BadAddress},
        {kBlock, IosStartAnswer::BadAddress},
        {0xFFFFFFFC, IosStartAnswer::BadAddress},
    };
    for (const auto& [loaded, expected] : places) {
        ChangedSetup s;
        s.start(loaded);
        EXPECT_EQ(s.answer(), number(expected));
        EXPECT_TRUE(s.wrote_only_in_the_scratch());
    }
    // With all of MEM2 allowed, the block and both of its images still are not.
    const std::pair<u32, IosStartAnswer> near_block[] = {
        {kBlock - kChangedBytes, IosStartAnswer::Different},
        {kBlock - kChangedBytes + 4, IosStartAnswer::Overlaps},
        {kBlock - kImageBytes, IosStartAnswer::Overlaps},
        {block_end - 4, IosStartAnswer::Overlaps},
        {block_end, IosStartAnswer::Different},
    };
    for (const auto& [loaded, expected] : near_block) {
        ChangedSetup s;
        std::string error;
        EXPECT_TRUE(use_changed_image(s.block.data(), kChangedBytes, 0x14000000, error));
        s.put_block();
        s.start(loaded);
        EXPECT_EQ(s.answer(), number(expected));
        EXPECT_TRUE(s.wrote_only_in_the_scratch());
    }
}

void test_changed_image_sizes() {
    Setup s;
    std::string error;
    const std::vector<u8> before = s.block;
    EXPECT_FALSE(use_changed_image(s.block.data(), kImageBytes - 4, kLimit, error));  // smaller than what it replaces
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(use_changed_image(s.block.data(), kChangedBytes + 2, kLimit, error));
    EXPECT_FALSE(use_changed_image(s.block.data(), 0xFFFFFFFC, kLimit, error));
    EXPECT_FALSE(use_changed_image(s.block.data(), 0x03000000, kLimit, error));  // past the end of MEM2
    EXPECT_FALSE(use_changed_image(s.block.data(), kChangedBytes, 0x10000000, error));
    EXPECT_FALSE(use_changed_image(s.block.data(), kChangedBytes, 0x14000004, error));
    EXPECT_TRUE(s.block == before);
}

void test_called_off_and_cache_on() {
    Setup off;
    undo_ios_start_block(off.block.data());
    off.put_block();
    off.start();
    EXPECT_EQ(off.answer(), number(IosStartAnswer::NotArmed));
    EXPECT_TRUE(off.wrote_only_in_the_scratch());
    EXPECT_FALSE(off.arm.wrote_while_on);
    EXPECT_EQ(off.arm.control & kMmuAndCache, 0u);

    Setup on;
    on.arm.control_writable = false;
    on.start();
    EXPECT_EQ(on.answer(), number(IosStartAnswer::CacheStillOn));
    EXPECT_TRUE(on.wrote_only_in_the_scratch());
    EXPECT_TRUE((on.arm.control & kMmuAndCache) != 0);
}

void test_block_refused() {
    std::vector<u8> block(ios_start_block_bytes(kImageBytes));
    std::string error;
    IosImage unknown = made_up_kernel();
    unknown.kernel = IosKernel::Unknown;
    EXPECT_FALSE(make_ios_start_block(unknown, kImageBytes, kBlock, block.data(), error));
    const IosImage kernel = made_up_kernel();
    EXPECT_FALSE(make_ios_start_block(kernel, 0, kBlock, block.data(), error));
    EXPECT_FALSE(make_ios_start_block(kernel, kImageBytes + 2, kBlock, block.data(), error));
    EXPECT_FALSE(make_ios_start_block(kernel, 0xFFFFFFFC, kBlock, block.data(), error));
    EXPECT_FALSE(make_ios_start_block(kernel, kImageBytes, kBlock + 4, block.data(), error));
    EXPECT_FALSE(make_ios_start_block(kernel, kImageBytes, 0x00800000, block.data(), error));  // MEM1
    EXPECT_FALSE(make_ios_start_block(kernel, kImageBytes, 0x14000000 - 32, block.data(), error));
    EXPECT_FALSE(error.empty());
    IosImage no_words = made_up_kernel();
    no_words.next_ios_call_at = 0;
    EXPECT_FALSE(make_ios_start_block(no_words, kImageBytes, kBlock, block.data(), error));
    no_words = made_up_kernel();
    no_words.module_call = 0;
    EXPECT_FALSE(make_ios_start_block(no_words, kImageBytes, kBlock, block.data(), error));
}

void test_words() {
    EXPECT_EQ(describe_ios_change(1), "done");
    EXPECT_TRUE(describe_ios_change(99).find("0x00000063") != std::string::npos);
    EXPECT_TRUE(describe_ios_start(2, kLoaded, 0, 400).find("400 bytes the Wii had loaded at 0x10100000") != std::string::npos);
    EXPECT_TRUE(describe_ios_start(2, kLoaded, 0, 400).find("the copy put there") != std::string::npos);
    EXPECT_TRUE(describe_ios_start(2, kLoaded, 0, 400, 440).find("the changed image (440 bytes) put there") != std::string::npos);
    EXPECT_TRUE(describe_ios_start(7, kLoaded, 12, 400).find("word at byte 12 of 400") != std::string::npos);
    EXPECT_TRUE(describe_ios_start(8, kLoaded, 0, 400).find("did not finish") != std::string::npos);
    EXPECT_TRUE(describe_ios_start(99, 0, 0, 0).find("0x00000063") != std::string::npos);
}

}  // namespace

int main() {
    test_change_word();
    test_change_word_refuses();
    test_swap();
    test_swap_after_no_flush();
    test_different();
    test_bad_places();
    test_changed_image();
    test_changed_image_refused();
    test_changed_image_places();
    test_changed_image_sizes();
    test_called_off_and_cache_on();
    test_block_refused();
    test_words();
    if (g_failures == 0) std::cout << "iosstart: all passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}

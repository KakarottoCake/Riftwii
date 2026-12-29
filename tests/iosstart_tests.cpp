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
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "riftwii/byteorder.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

constexpr u32 kSystemMode = 0x1F, kSupervisorMode = 0x13, kUserMode = 0x10;
constexpr u32 kThumb = 0x20;
constexpr u32 kMmuAndCache = 0x5;
constexpr u32 kReturnAddress = 0xFFFF1300;  // where the made-up kernel calls from
constexpr u32 kSomeDomains = 0x55555555;

// Only the instructions the block uses; any other one fails the test.
class Arm {
public:
    std::map<u32, u32> memory;  // words by address, what is really in memory
    std::vector<std::pair<u32, u32>> written;  // words that reached memory, in order
    std::array<u32, 16> r{};
    u32 cpsr = kSystemMode;
    u32 control = 0x1005;  // MMU, data cache, instruction cache
    u32 domains = kSomeDomains;
    bool control_writable = true;  // false: the SCTLR write does nothing
    int whole_cache_cleans = 0;
    int instruction_cache_dropped = 0;
    bool wrote_while_on = false;  // a store happened while the MMU or cache was on
    bool failed = false;
    u32 protected_word = 0;  // only "manager" rights may write here

    // Runs until it reaches `end`, or a branch to itself. Where it stopped.
    u32 run(u32 from, u32 end) {
        r[15] = from;
        for (long steps = 0; steps < 2000000 && !failed; ++steps) {
            const u32 at = r[15];
            if (at == end) return at;
            if (cpsr & kThumb) thumb(at);
            else arm(at);
            if (r[15] == at) return at;
        }
        failed = true;
        return 0;
    }

    // A word the kernel changed that is still only in the data cache.
    void leave_in_cache(u32 address, u32 value) {
        load(address);
        store(address, value);
    }

private:
    struct Line {
        std::array<u32, 8> words{};
        bool dirty = false;
    };
    std::map<u32, Line> cache;

    void fail(const char* what, u32 value) {
        std::cerr << "ARM stand-in: " << what << " 0x" << std::hex << value << " at 0x" << r[15] << std::dec << std::endl;
        failed = true;
    }
    u32 raw(u32 address) {
        const auto it = memory.find(address);
        return it == memory.end() ? 0 : it->second;
    }
    void store_raw(u32 address, u32 value) {
        memory[address] = value;
        written.emplace_back(address, value);
    }
    bool cached() const { return (control & 4) != 0; }
    void clean(u32 address) {
        const auto it = cache.find(address & ~31u);
        if (it == cache.end() || !it->second.dirty) return;
        for (u32 i = 0; i < 8; ++i) store_raw(it->first + i * 4, it->second.words[i]);
        it->second.dirty = false;
    }
    u32 load(u32 address) {
        if (address & 3) fail("a load that is not on a word", address);
        if (!cached()) return raw(address);
        const auto [line, is_new] = cache.try_emplace(address & ~31u);
        for (u32 i = 0; is_new && i < 8; ++i) line->second.words[i] = raw((address & ~31u) + i * 4);
        return line->second.words[(address & 31) / 4];
    }
    void store(u32 address, u32 value) {
        if (address & 3) fail("a store that is not on a word", address);
        if (address == protected_word && domains != 0xFFFFFFFF) fail("a store without the rights", address);
        if ((control & kMmuAndCache) != 0) wrote_while_on = true;
        // As on the ARM926: only a line that is in the cache already takes a store.
        const auto it = cached() ? cache.find(address & ~31u) : cache.end();
        if (it == cache.end()) return store_raw(address, value);
        it->second.words[(address & 31) / 4] = value;
        it->second.dirty = true;
    }
    void jump(u32 to) {
        if (to & 1) cpsr |= kThumb;
        else cpsr &= ~kThumb;
        r[15] = to & ~1u;
    }
    void thumb(u32 at) {
        const u32 word = raw(at & ~3u);
        const u32 op = (at & 2) ? word & 0xFFFF : word >> 16;
        if ((op & 0xF800) == 0xE000) {
            r[15] = at + 4 + (op & 0x7FF) * 2;
        } else if ((op & 0xF800) == 0x4800) {
            r[(op >> 8) & 7] = load(((at + 4) & ~3u) + (op & 0xFF) * 4);
            r[15] = at + 2;
        } else if ((op & 0xFF87) == 0x4700) {
            jump(r[(op >> 3) & 15]);
        } else {
            fail("unknown Thumb instruction", op);
        }
    }
    bool wanted(u32 condition) const {
        const bool zero = (cpsr >> 30) & 1, carry = (cpsr >> 29) & 1;
        switch (condition) {
        case 0x0: return zero;
        case 0x1: return !zero;
        case 0x2: return carry;
        case 0x3: return !carry;
        case 0x8: return carry && !zero;
        case 0x9: return !carry || zero;
        default: return condition == 0xE;
        }
    }
    void set_zero(u32 value) { cpsr = (cpsr & ~0xC0000000u) | (value == 0 ? 0x40000000u : 0) | (value & 0x80000000u); }
    u32 reg(u32 n, u32 at) const { return n == 15 ? at + 8 : r[n]; }

    void coprocessor(u32 op) {
        const u32 crn = (op >> 16) & 15, crm = op & 15, op2 = (op >> 5) & 7, rd = (op >> 12) & 15;
        const bool read = (op >> 20) & 1;
        if ((cpsr & 0x1F) == kUserMode) return fail("a coprocessor access in user mode", op);
        if (read && crn == 1) r[rd] = control;
        else if (!read && crn == 1) {
            if (control_writable) control = r[rd];
        }
        else if (read && crn == 3) r[rd] = domains;
        else if (!read && crn == 3) domains = r[rd];
        else if (read && crn == 7 && crm == 14 && op2 == 3) {
            // Test, clean and invalidate DCache: clean one dirty line per
            // call and set bit 30 when the cache is clean (Z for bne loop).
            for (auto& [base, line] : cache) {
                if (!line.dirty) continue;
                clean(base);
                break;
            }
            bool left = false;
            for (const auto& [base, line] : cache)
                if (line.dirty) left = true;
            if (!left) {
                cache.clear();
                ++whole_cache_cleans;
            }
            const u32 result = left ? 0u : 0x40000000u;
            if (rd == 15) cpsr = (cpsr & 0x0FFFFFFFu) | (result & 0xF0000000u);
            else r[rd] = result;
        }
        else if (!read && crn == 7 && crm == 6 && op2 == 1) cache.erase(r[rd] & ~31u);
        else if (!read && crn == 7 && crm == 10 && op2 == 1) clean(r[rd]);
        else if (!read && crn == 7 && crm == 10 && op2 == 4) return;
        else if (!read && crn == 7 && crm == 14 && op2 == 1) {
            clean(r[rd]);
            cache.erase(r[rd] & ~31u);
        } else if (!read && crn == 7 && crm == 5 && op2 == 0) ++instruction_cache_dropped;
        else fail("unknown coprocessor access", op);
    }
    void arm(u32 at) {
        const u32 op = raw(at);
        r[15] = at + 4;
        if (!wanted(op >> 28)) return;
        const u32 rn = (op >> 16) & 15, rd = (op >> 12) & 15, rm = op & 15;
        if ((op & 0x0FFFFFF0) == 0x012FFF10) return jump(reg(rm, at));
        if ((op & 0x0FFF0FFF) == 0x010F0000) {
            r[rd] = cpsr;
            return;
        }
        if ((op & 0x0FFFFFF0) == 0x0121F000) {
            if ((cpsr & 0x1F) != kUserMode) cpsr = (cpsr & ~0xFFu) | (r[rm] & 0xFF);
            return;
        }
        if ((op & 0x0F000010) == 0x0E000010) return coprocessor(op);
        if ((op & 0x0F000000) == 0x0A000000) {
            u32 distance = op & 0xFFFFFF;
            if (distance & 0x800000) distance |= 0xFF000000;
            r[15] = at + 8 + distance * 4;
            return;
        }
        if ((op & 0x0E400000) == 0x08000000) {  // ldm, stm: increment after, no write-back
            if ((op & 0x01A00000) != 0x00800000) return fail("unknown block transfer", op);
            u32 address = reg(rn, at);
            for (u32 i = 0; i < 15; ++i) {
                if (!((op >> i) & 1)) continue;
                if ((op >> 20) & 1) r[i] = load(address);
                else store(address, r[i]);
                address += 4;
            }
            return;
        }
        if ((op & 0x0C000000) == 0x04000000) {  // ldr, str: a word, no write-back
            if ((op & 0x01600000) != 0x01000000) return fail("unknown transfer", op);
            const u32 offset = (op >> 25) & 1 ? r[rm] : op & 0xFFF;
            const u32 address = (op >> 23) & 1 ? reg(rn, at) + offset : reg(rn, at) - offset;
            if (!((op >> 20) & 1)) store(address, reg(rd, at));
            else if (rd == 15) jump(load(address));
            else r[rd] = load(address);
            return;
        }
        if ((op & 0x0C000000) != 0) return fail("unknown instruction", op);
        u32 second = 0;
        if ((op >> 25) & 1) {
            const u32 turn = ((op >> 8) & 15) * 2, value = op & 0xFF;
            second = turn == 0 ? value : (value >> turn) | (value << (32 - turn));
        } else {
            if ((op & 0xFF0) != 0) return fail("a shifted register", op);
            second = reg(rm, at);
        }
        const u32 first = reg(rn, at);
        switch ((op >> 21) & 15) {
        case 0x0: r[rd] = first & second; break;
        case 0x2: r[rd] = first - second; break;
        case 0x4: r[rd] = first + second; break;
        case 0x8: set_zero(first & second); break;
        case 0xA:
            set_zero(first - second);
            cpsr = (cpsr & ~0x20000000u) | (first >= second ? 0x20000000u : 0);
            break;
        case 0xC: r[rd] = first | second; break;
        case 0xD: r[rd] = second; break;
        case 0xE: r[rd] = first & ~second; break;
        case 0xF: r[rd] = ~second; break;
        default: fail("unknown operation", op);
        }
    }
};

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
    test_called_off_and_cache_on();
    test_block_refused();
    test_words();
    if (g_failures == 0) std::cout << "iosstart: all passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}

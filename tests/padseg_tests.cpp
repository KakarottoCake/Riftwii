// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The pad builds' close-up (include/riftwii/padseg.hpp): a made-up build
// with five segments and the table tools/pad_segments.py would give it,
// closed up for each set of segments a launch can leave out, and damaged
// tables refused before a byte changes.
#include <cstdint>
#include <iostream>
#include <vector>

#include "riftwii/padseg.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) EXPECT_TRUE((a) == (b))

using namespace riftwii;

namespace {

std::uint32_t word(const std::vector<std::uint8_t>& b, std::uint32_t at) {
    return (std::uint32_t{b[at]} << 24) | (std::uint32_t{b[at + 1]} << 16) | (std::uint32_t{b[at + 2]} << 8) | b[at + 3];
}

void put(std::vector<std::uint8_t>& b, std::uint32_t at, std::uint32_t value) {
    b[at] = static_cast<std::uint8_t>(value >> 24);
    b[at + 1] = static_cast<std::uint8_t>(value >> 16);
    b[at + 2] = static_cast<std::uint8_t>(value >> 8);
    b[at + 3] = static_cast<std::uint8_t>(value);
}

constexpr std::uint32_t kZero = 1u << 27;
constexpr std::uint32_t kDown = 1u << 26;
constexpr std::uint32_t entry(unsigned segment, std::uint32_t offset, std::uint32_t flags = 0) {
    return (std::uint32_t{segment} << 28) | flags | offset;
}

// The core 0x00-0x40 (header 0x00-0x20, code after), then info 0x40-0x60,
// wread 0x60-0xA0, unified 0xA0-0xC0, native 0xC0-0x100, gesture
// 0x100-0x140. Every other word is its own offset with 0xC0DE0000 added, so
// a word's place after a move shows where it came from.
constexpr std::uint32_t kCoreEnd = 0x40, kInfoEnd = 0x60, kWreadEnd = 0xA0, kUnifiedEnd = 0xC0, kNativeEnd = 0x100,
                        kSize = 0x140;
constexpr std::uint32_t kInfoBytes = kInfoEnd - kCoreEnd, kWreadBytes = kWreadEnd - kInfoEnd,
                        kUnifiedBytes = kUnifiedEnd - kWreadEnd, kNativeBytes = kNativeEnd - kUnifiedEnd,
                        kGestureBytes = kSize - kNativeEnd;
// The words the table corrects.
constexpr std::uint32_t kHookInfo = 0x10;     // header: the info hook (into info)
constexpr std::uint32_t kReplayInfo = 0x14;   // header: its replay (in the core)
constexpr std::uint32_t kNativeFrom = 0x18;   // header: the native code's start
constexpr std::uint32_t kHookUnified = 0x1C;  // header: the unified hook (into unified)
constexpr std::uint32_t kCoreToNative = 0x24; // core: a reference past info, wread and unified
constexpr std::uint32_t kWreadToCore = 0x70;  // wread: a reference back to the core (no change)
constexpr std::uint32_t kNativeToCore = 0xD0; // native: a reference back past unified, wread and info (down)
// A guarded call from the core into the gesture player (rtshape_step's): no
// entry for gesture itself (it never runs once gesture is left out), one for
// each segment before it. And one from the gesture player back to the core.
constexpr std::uint32_t kCoreToGesture = 0x2C;
constexpr std::uint32_t kGestureToCore = 0x110;

std::vector<std::uint8_t> make_build(std::vector<std::uint32_t> entries, std::uint32_t version = 1,
                                     std::uint32_t count = 5) {
    std::vector<std::uint8_t> b(kSize);
    for (std::uint32_t at = 0; at < kSize; at += 4) put(b, at, 0xC0DE0000u + at);
    put(b, 0, 0x52575044u);  // 'RWPD'
    put(b, 4, 7);
    put(b, 8, kSize);
    put(b, 12, 0x20);
    put(b, kHookInfo, kCoreEnd);
    put(b, kReplayInfo, 0x30);
    put(b, kNativeFrom, kUnifiedEnd);
    put(b, kHookUnified, kWreadEnd);
    put(b, kCoreToNative, kUnifiedEnd - kCoreToNative);
    put(b, kNativeToCore, 0u - (kNativeToCore - 0x28));  // back to 0x28
    put(b, kCoreToGesture, kNativeEnd - kCoreToGesture);
    put(b, kGestureToCore, 0u - (kGestureToCore - 0x28));  // back to 0x28
    const std::uint32_t spans[5][2] = {{kCoreEnd, kInfoEnd},
                                       {kInfoEnd, kWreadEnd},
                                       {kWreadEnd, kUnifiedEnd},
                                       {kUnifiedEnd, kNativeEnd},
                                       {kNativeEnd, kSize}};
    std::vector<std::uint32_t> table = {0x50534547u, version, count, static_cast<std::uint32_t>(entries.size())};
    for (std::uint32_t i = 0; i < count && i < 5; ++i) {
        table.push_back(spans[i][0]);
        table.push_back(spans[i][1]);
    }
    table.insert(table.end(), entries.begin(), entries.end());
    for (const std::uint32_t w : table) {
        b.resize(b.size() + 4);
        put(b, static_cast<std::uint32_t>(b.size() - 4), w);
    }
    return b;
}

std::vector<std::uint32_t> good_entries() {
    return {
        // The size word refers across all five.
        entry(0, 8), entry(1, 8), entry(2, 8), entry(3, 8), entry(4, 8),
        // The info hook, zeroed with its replay when info goes.
        entry(0, kHookInfo, kZero), entry(0, kReplayInfo, kZero),
        // native_from: across info, wread and unified, zeroed when native goes.
        entry(0, kNativeFrom), entry(1, kNativeFrom), entry(2, kNativeFrom), entry(3, kNativeFrom, kZero),
        // The unified hook: across info and wread, zeroed when unified goes.
        entry(0, kHookUnified), entry(1, kHookUnified), entry(2, kHookUnified, kZero),
        entry(0, kCoreToNative), entry(1, kCoreToNative), entry(2, kCoreToNative),
        entry(0, kNativeToCore, kDown), entry(1, kNativeToCore, kDown), entry(2, kNativeToCore, kDown),
        // The guarded call into gesture: across the four before it only.
        entry(0, kCoreToGesture), entry(1, kCoreToGesture), entry(2, kCoreToGesture), entry(3, kCoreToGesture),
        entry(0, kGestureToCore, kDown), entry(1, kGestureToCore, kDown), entry(2, kGestureToCore, kDown),
        entry(3, kGestureToCore, kDown),
    };
}

// What a word of the original build is after the close-up, found by its
// marker (an unmarked word is one the table corrected).
std::uint32_t moved_to(const std::vector<std::uint8_t>& b, std::uint32_t size, std::uint32_t original) {
    for (std::uint32_t at = 0; at < size; at += 4)
        if (word(b, at) == 0xC0DE0000u + original) return at;
    return 0xFFFFFFFFu;
}

void test_game_bytes() {
    const auto b = make_build(good_entries());
    EXPECT_EQ(pad_build_game_bytes(b.data(), static_cast<std::uint32_t>(b.size())), kSize);
    EXPECT_EQ(pad_build_game_bytes(b.data(), kSize - 4), 0u);  // the size word past the file
    EXPECT_EQ(pad_build_game_bytes(b.data(), 8), 0u);
    EXPECT_EQ(pad_build_game_bytes(nullptr, 64), 0u);
}

void test_drop_nothing() {
    auto b = make_build(good_entries());
    const auto before = b;
    EXPECT_EQ(pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()), 0), kSize);
    EXPECT_TRUE(b == before);
}

void test_drop_info() {
    auto b = make_build(good_entries());
    const std::uint32_t size = pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()), pad_segment_bit(kPadSegmentInfo));
    EXPECT_EQ(size, kSize - kInfoBytes);
    EXPECT_EQ(word(b, 8), size);
    EXPECT_EQ(word(b, kHookInfo), 0u);
    EXPECT_EQ(word(b, kReplayInfo), 0u);
    EXPECT_EQ(word(b, kNativeFrom), kUnifiedEnd - kInfoBytes);
    EXPECT_EQ(word(b, kHookUnified), kWreadEnd - kInfoBytes);
    EXPECT_EQ(word(b, kCoreToNative), kUnifiedEnd - kCoreToNative - kInfoBytes);
    // The core stays; wread and native move down by info's size.
    EXPECT_EQ(moved_to(b, size, 0x20), 0x20u);
    EXPECT_EQ(moved_to(b, size, kInfoEnd), kCoreEnd);
    EXPECT_EQ(moved_to(b, size, kWreadToCore), kWreadToCore - kInfoBytes);
    EXPECT_EQ(moved_to(b, size, kSize - 4), size - 4);
    // The reference back from native, moved and corrected: still 0x28.
    const std::uint32_t back_at = kNativeToCore - kInfoBytes;
    EXPECT_EQ(back_at + word(b, back_at), 0x28u);
    EXPECT_EQ(moved_to(b, size, kCoreEnd), 0xFFFFFFFFu);  // info's words are gone
}

void test_drop_native() {
    auto b = make_build(good_entries());
    const std::uint32_t size =
        pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()), pad_segment_bit(kPadSegmentNative));
    EXPECT_EQ(size, kSize - kNativeBytes);
    EXPECT_EQ(word(b, 8), size);
    EXPECT_EQ(word(b, kNativeFrom), 0u);
    EXPECT_EQ(word(b, kHookUnified), kWreadEnd);
    // A reference to native's start that isn't the header's stays (the
    // build tool only allows guarded calls there, which never run).
    EXPECT_EQ(word(b, kCoreToNative), kUnifiedEnd - kCoreToNative);
    EXPECT_EQ(word(b, kHookInfo), kCoreEnd);
    EXPECT_EQ(moved_to(b, size, kWreadToCore), kWreadToCore);
    // The gesture player moves down over native, its call in and its call
    // back corrected.
    EXPECT_EQ(kCoreToGesture + word(b, kCoreToGesture), kNativeEnd - kNativeBytes);
    const std::uint32_t back_at = kGestureToCore - kNativeBytes;
    EXPECT_EQ(back_at + word(b, back_at), 0x28u);
}

// The gesture player alone (every launch but a gesture pack's): the core's
// guarded call into it stays as it was (it never runs), the rest is whole.
void test_drop_gesture() {
    auto b = make_build(good_entries());
    const std::uint32_t size =
        pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()), pad_segment_bit(kPadSegmentGesture));
    EXPECT_EQ(size, kSize - kGestureBytes);
    EXPECT_EQ(word(b, 8), size);
    EXPECT_EQ(word(b, kCoreToGesture), kNativeEnd - kCoreToGesture);
    EXPECT_EQ(word(b, kHookInfo), kCoreEnd);
    EXPECT_EQ(word(b, kHookUnified), kWreadEnd);
    EXPECT_EQ(word(b, kNativeFrom), kUnifiedEnd);
    EXPECT_EQ(word(b, kNativeToCore), 0u - (kNativeToCore - 0x28));  // native stays where it was
    EXPECT_EQ(moved_to(b, size, kNativeEnd - 4), kNativeEnd - 4);
    EXPECT_EQ(moved_to(b, size, kGestureToCore + 4), 0xFFFFFFFFu);  // gesture's words are gone
}

void test_drop_all() {
    auto b = make_build(good_entries());
    const std::uint32_t all = pad_segment_bit(kPadSegmentInfo) | pad_segment_bit(kPadSegmentWread) |
                              pad_segment_bit(kPadSegmentUnified) | pad_segment_bit(kPadSegmentNative) |
                              pad_segment_bit(kPadSegmentGesture);
    const std::uint32_t size = pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()), all);
    EXPECT_EQ(size, kCoreEnd);
    EXPECT_EQ(word(b, 8), kCoreEnd);
    EXPECT_EQ(word(b, kHookInfo), 0u);
    EXPECT_EQ(word(b, kNativeFrom), 0u);
    EXPECT_EQ(word(b, kHookUnified), 0u);
    EXPECT_EQ(word(b, kCoreToNative), kUnifiedEnd - kCoreToNative - kInfoBytes - kWreadBytes - kUnifiedBytes);
    EXPECT_EQ(moved_to(b, size, 0x3C), 0x3Cu);
}

void test_drop_info_and_wread() {
    auto b = make_build(good_entries());
    const std::uint32_t size = pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()),
                                            pad_segment_bit(kPadSegmentInfo) | pad_segment_bit(kPadSegmentWread));
    EXPECT_EQ(size, kSize - kInfoBytes - kWreadBytes);
    EXPECT_EQ(word(b, kNativeFrom), kCoreEnd + kUnifiedBytes);
    EXPECT_EQ(word(b, kHookUnified), kCoreEnd);
    EXPECT_EQ(moved_to(b, size, kWreadEnd), kCoreEnd);
    const std::uint32_t back_at = kNativeToCore - kInfoBytes - kWreadBytes;
    EXPECT_EQ(back_at + word(b, back_at), 0x28u);
}

// KPADGetUnifiedWpadStatus's alone (a game with WPADRead and the info
// answer but no unified read): its hook zeroed, the rest kept.
void test_drop_unified() {
    auto b = make_build(good_entries());
    const std::uint32_t size =
        pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()), pad_segment_bit(kPadSegmentUnified));
    EXPECT_EQ(size, kSize - kUnifiedBytes);
    EXPECT_EQ(word(b, 8), size);
    EXPECT_EQ(word(b, kHookUnified), 0u);
    EXPECT_EQ(word(b, kHookInfo), kCoreEnd);
    EXPECT_EQ(word(b, kNativeFrom), kUnifiedEnd - kUnifiedBytes);
    EXPECT_EQ(word(b, kCoreToNative), kUnifiedEnd - kCoreToNative - kUnifiedBytes);
    EXPECT_EQ(moved_to(b, size, kWreadToCore), kWreadToCore);
    EXPECT_EQ(moved_to(b, size, kUnifiedEnd), kWreadEnd);
    const std::uint32_t back_at = kNativeToCore - kUnifiedBytes;
    EXPECT_EQ(back_at + word(b, back_at), 0x28u);
    EXPECT_EQ(moved_to(b, size, kWreadEnd), 0xFFFFFFFFu);  // unified's words are gone
}

// Each damaged table is refused with the build untouched.
void expect_refused(std::vector<std::uint8_t> b, std::uint32_t drop, int line) {
    const auto before = b;
    const std::uint32_t size = pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()), drop);
    if (size != 0 || b != before) {
        std::cerr << "FAILED: a damaged table was used (line " << line << ")" << std::endl;
        g_failures++;
    }
}

void test_damaged() {
    const std::uint32_t info = pad_segment_bit(kPadSegmentInfo);
    expect_refused(make_build(good_entries(), 2), info, __LINE__);     // another version
    expect_refused(make_build(good_entries(), 1, 3), info, __LINE__);  // another segment count
    expect_refused(make_build(good_entries(), 1, 4), info, __LINE__);  // a build from before the gesture player
    {
        auto b = make_build(good_entries());
        put(b, kSize, 0x50534548u);  // not 'PSEG'
        expect_refused(b, info, __LINE__);
    }
    {
        auto entries = good_entries();
        entries.push_back(entry(0, kSize));  // past the build's end
        expect_refused(make_build(entries), info, __LINE__);
    }
    {
        auto entries = good_entries();
        entries.push_back(entry(0, 0x22));  // not a word
        expect_refused(make_build(entries), info, __LINE__);
    }
    {
        auto entries = good_entries();
        entries.push_back(entry(5, 0x20));  // a segment that isn't there
        expect_refused(make_build(entries), info, __LINE__);
    }
    {
        auto b = make_build(good_entries());
        put(b, kSize + 16, kCoreEnd + 4);  // info not 32-byte aligned
        expect_refused(b, info, __LINE__);
    }
    {
        auto b = make_build(good_entries());
        put(b, kSize + 16 + 8, kCoreEnd);  // wread starting inside info
        expect_refused(b, info, __LINE__);
    }
    {
        auto b = make_build(good_entries());
        put(b, kSize + 12, 1000);  // more entries than the file holds
        expect_refused(b, info, __LINE__);
    }
    {
        auto b = make_build(good_entries());
        b.resize(b.size() - 4);  // the last entry cut off
        expect_refused(b, info, __LINE__);
    }
    expect_refused(make_build(good_entries()), 1u << 5, __LINE__);  // a segment the build has no room for
    // The size word not corrected: found after the move, so the build is
    // damaged (0), whatever it holds now.
    {
        auto entries = good_entries();
        entries.erase(entries.begin());  // the size word's entry for info
        auto b = make_build(entries);
        EXPECT_EQ(pad_close_up(b.data(), static_cast<std::uint32_t>(b.size()), info), 0u);
    }
}

}  // namespace

int main() {
    test_game_bytes();
    test_drop_nothing();
    test_drop_info();
    test_drop_native();
    test_drop_gesture();
    test_drop_all();
    test_drop_info_and_wread();
    test_drop_unified();
    test_damaged();
    if (g_failures) {
        std::cerr << g_failures << " padseg check(s) failed" << std::endl;
        return 1;
    }
    std::cout << "padseg: all checks passed" << std::endl;
    return 0;
}

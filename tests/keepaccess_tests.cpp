// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// channel/common/keepaccess.c on memory at IOS's addresses: what it changes
// in the running IOS, and putting it back when the reload didn't happen.
#include <cstddef>  // NULL, which the Wii's gccore.h brings

#include "../channel/common/keepaccess.c"

#include <cstring>
#include <iostream>
#include <vector>

#if defined(__linux__)
#include <sys/mman.h>
#endif

namespace {
u16 protection = 1;
bool hardware = true;
bool stuck = false;
}  // namespace

u16 read16(u32) { return protection; }
u32 read32(u32) { return hardware ? 0xFFFFFFFF : 0; }
void write16(u32, u16 value) {
    if (!stuck || value != 2) protection = value == 2 ? 0 : value;
}

int main() {
#if defined(__linux__)
    void* const at = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0xD3400000u));
    void* const mapped = mmap(at, 0xC00000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    u8* const code = mapped == MAP_FAILED ? nullptr : static_cast<u8*>(mapped);
#else
    u8* const code = nullptr;
#endif
    if (code == nullptr) {
        std::cout << "No memory at the Wii's addresses\n";
        return 77;
    }
    int failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << "Line " << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)
    // The start of the sequence keepaccess.c looks for, and more code.
    const u8 rights[] = {0x68, 0x5B, 0x22, 0xEC, 0x00, 0x52, 0x18, 0x9B, 0x68, 0x1B, 0x46, 0x98, 0x07, 0xDB};
    std::vector<u8> original(0x400, 0x5A);
    std::memcpy(original.data() + 0x102, rights, sizeof rights);
    const auto fresh = [&] { std::memcpy(code, original.data(), original.size()); };
    const auto same = [&] { return std::memcmp(code, original.data(), original.size()) == 0; };

    fresh();
    keepaccess_change change{};
    CHECK(keepaccess_undo(&change) == KEEPACCESS_NOTHING_TO_UNDO && same());
    CHECK(keepaccess_for_next_ios(&change) == 1 && change.count == 1 && !same() && protection == 1);
    CHECK(keepaccess_undo(&change) == KEEPACCESS_UNDONE && same() && protection == 1);
    // Once more: the words are as they were already.
    CHECK(keepaccess_undo(&change) == KEEPACCESS_NOTHING_TO_UNDO && same() && protection == 1);

    // A caller that doesn't put it back.
    CHECK(keepaccess_for_next_ios(nullptr) == 1 && !same());
    fresh();

    // A second caller finds it done and notes nothing, so its undo leaves the
    // first one's patch; the first one's still has the original.
    keepaccess_change second{};
    CHECK(keepaccess_for_next_ios(&change) == 1 && keepaccess_for_next_ios(&second) == 1);
    CHECK(change.count == 1 && second.count == 0);
    CHECK(keepaccess_undo(&second) == KEEPACCESS_NOTHING_TO_UNDO && !same());
    CHECK(keepaccess_undo(&change) == KEEPACCESS_UNDONE && same());

    // Another IOS runs by then, with the same code there: nothing to do.
    CHECK(keepaccess_for_next_ios(&change) == 1);
    fresh();
    CHECK(keepaccess_undo(&change) == KEEPACCESS_NOTHING_TO_UNDO && same());

    // Or with other code: a word that isn't the patched one is its own. Here
    // nothing like it, every byte changed, the original with one byte changed
    // but not to 1, all ones (the patched byte too), and the patched word with
    // one other byte changed.
    u32* const patched_word = reinterpret_cast<u32*>(code + ((0x102 + 25) & ~3));
    const u32 original_word = *patched_word;
    CHECK(keepaccess_for_next_ios(&change) == 1);
    const u32 patched = *patched_word;
    CHECK(patched == ((original_word & ~0xFFu) | 0x01u));
    for (const u32 other : {0x12345678u, patched ^ 0x02020202u, original_word ^ 0x02u, 0x01010101u,
                            patched ^ 0x02000000u}) {
        *patched_word = other;
        CHECK(keepaccess_undo(&change) == KEEPACCESS_NOT_UNDONE && *patched_word == other && protection == 1);
    }
    *patched_word = patched;
    CHECK(keepaccess_undo(&change) == KEEPACCESS_UNDONE && same());

    // Whole words and ranges are compared from here on: which byte of a word
    // the patch changes in memory depends on the host's byte order.
    const auto reads = [&](const std::vector<u8>& expected) {
        return std::memcmp(code, expected.data(), expected.size()) == 0;
    };
    const auto put_word = [](std::vector<u8>& in, std::size_t offset, u32 value) {
        std::memcpy(in.data() + offset, &value, sizeof value);
    };
    constexpr std::size_t kFirstWord = (0x102 + 25) & ~3;

    // Two places far apart: both go back, and a word that isn't as it was
    // left doesn't keep the other from it.
    constexpr std::size_t kSecondWord = (0x202 + 25) & ~3;
    std::vector<u8> two_places = original;
    std::memcpy(two_places.data() + 0x202, rights, sizeof rights);
    std::vector<u8> two_patched = two_places;
    put_word(two_patched, kFirstWord, patched);
    put_word(two_patched, kSecondWord, patched);
    std::memcpy(code, two_places.data(), two_places.size());
    CHECK(keepaccess_for_next_ios(&change) == 2 && change.count == 2 && reads(two_patched));
    CHECK(keepaccess_undo(&change) == KEEPACCESS_UNDONE && reads(two_places));
    CHECK(keepaccess_for_next_ios(&change) == 2 && reads(two_patched));
    *patched_word = 0x12345678u;
    std::vector<u8> first_taken = two_places;
    put_word(first_taken, kFirstWord, 0x12345678u);
    CHECK(keepaccess_undo(&change) == KEEPACCESS_NOT_UNDONE && reads(first_taken));

    // More places than a change holds: the rest is left alone.
    std::vector<u8> many = original;
    for (int i = 0; i <= KEEPACCESS_PLACES; ++i) std::memcpy(many.data() + 0x102 + i * 0x40, rights, sizeof rights);
    std::vector<u8> many_patched = many;
    for (int i = 0; i < KEEPACCESS_PLACES; ++i) put_word(many_patched, kFirstWord + i * 0x40, patched);
    std::memcpy(code, many.data(), many.size());
    CHECK(keepaccess_for_next_ios(&change) == KEEPACCESS_PLACES && change.count == KEEPACCESS_PLACES);
    CHECK(reads(many_patched));
    CHECK(keepaccess_undo(&change) == KEEPACCESS_UNDONE && reads(many));

    // Two places in one word: undone last one first. ES's code can't have
    // them so close, so the change is written by hand.
    fresh();
    const u32 word_at = static_cast<u32>(reinterpret_cast<std::uintptr_t>(patched_word));
    change = keepaccess_change{{word_at, word_at}, {0x5A5A5A5Au, 0x5A015A5Au}, 2};
    *patched_word = 0x5A015A01u;
    CHECK(keepaccess_undo(&change) == KEEPACCESS_UNDONE && *patched_word == 0x5A5A5A5Au);

    // Not reachable: left alone, and undone once it is.
    fresh();
    CHECK(keepaccess_for_next_ios(&change) == 1);
    hardware = false;
    CHECK(keepaccess_undo(&change) == KEEPACCESS_NOT_UNDONE && !same());
    CHECK(keepaccess_for_next_ios(&second) == KEEPACCESS_NO_ACCESS && second.count == 0);
    hardware = true;
    stuck = true;
    CHECK(keepaccess_undo(&change) == KEEPACCESS_NOT_UNDONE && !same() && protection == 1);
    CHECK(keepaccess_for_next_ios(&second) == KEEPACCESS_PROTECTION_ON && second.count == 0);
    stuck = false;
    CHECK(keepaccess_undo(&change) == KEEPACCESS_UNDONE && same());
    std::cout << failures << " failures\n";
    return failures ? 1 : 0;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The menu's SD watch (riftwii/sdhotplug.hpp): two polls the other way
// confirm a change, one alone does not.
#include <iostream>

#include "riftwii/sdhotplug.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using riftwii::SdHotplug;
using riftwii::SdHotplugEvent;
using riftwii::SdLeftAlone;

static void TestRemovalNeedsTwoMisses() {
    SdHotplug watch(true);
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.mounted());
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.mounted());
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.mounted());
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::Removed);
    EXPECT_TRUE(!watch.mounted());
}

static void TestInsertionNeedsTwoHits() {
    SdHotplug watch(false);
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::None);
    EXPECT_TRUE(!watch.mounted());
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::Inserted);
    EXPECT_TRUE(watch.mounted());
}

static void TestSingleHitDoesNotInsert() {
    SdHotplug watch(false);
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::None);
    EXPECT_TRUE(!watch.mounted());
    // The miss started the count over: two hits again to insert.
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::Inserted);
    EXPECT_TRUE(watch.mounted());
}

static void TestRemovalDuringRescanNeedsTwoMisses() {
    SdHotplug watch(true);
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::None);
    // Pulled again while the rescan runs: one miss, back, one miss.
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.mounted());
    EXPECT_TRUE(watch.update(true) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.mounted());
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::Removed);
}

static void TestUsbOnlyStaysUnmounted() {
    SdHotplug watch(false);
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::None);
    EXPECT_TRUE(watch.update(false) == SdHotplugEvent::None);
    EXPECT_TRUE(!watch.mounted());
}

// As Home polls: whether that poll ended it.
static bool Poll(SdHotplug& watch, SdLeftAlone& left, bool inserted, bool read = true, std::uint32_t first = 7) {
    return left.update(watch.update(left.still_in(inserted, read, first)));
}

static void TestLeftAloneUntilTakenOut() {
    SdHotplug watch(false);
    SdLeftAlone left;
    Poll(watch, left, true);
    EXPECT_TRUE(!left.may_look(watch));
    Poll(watch, left, true, false);  // nobody reads a card before it is left alone
    EXPECT_TRUE(left.may_look(watch));
    left.looked(true, true, 7);
    for (int i = 0; i < 10; ++i) EXPECT_TRUE(!Poll(watch, left, true) && left.on() && !left.may_look(watch));
    // One miss is none.
    EXPECT_TRUE(!Poll(watch, left, false) && !Poll(watch, left, true) && !Poll(watch, left, true, false));
    EXPECT_TRUE(!Poll(watch, left, true) && left.on());
    EXPECT_TRUE(!Poll(watch, left, false) && left.on());
    EXPECT_TRUE(Poll(watch, left, false) && !left.on() && !left.may_look(watch));
    // The next card is looked at, and mounts.
    EXPECT_TRUE(!Poll(watch, left, true, false, 9) && !left.may_look(watch));
    EXPECT_TRUE(!Poll(watch, left, true, false, 9) && left.may_look(watch));
    left.looked(false, true, 9);
    EXPECT_TRUE(!left.on());
    for (int i = 0; i < 3; ++i) EXPECT_TRUE(!Poll(watch, left, true, false) && watch.mounted());
}

static void TestLeftAloneEndsWithASwapNobodySaw() {
    for (const bool read : {false, true}) {
        SdHotplug watch(true);
        SdLeftAlone left;
        left.looked(true, true, 7);
        EXPECT_TRUE(!Poll(watch, left, true, read, 9) && left.on());
        EXPECT_TRUE(Poll(watch, left, true, read, 9) && !left.on());
        Poll(watch, left, true, read, 9);
        Poll(watch, left, true, read, 9);
        EXPECT_TRUE(left.may_look(watch));
    }
}

static void TestUnreadableCardIsNotLeftAlone() {
    SdHotplug watch(true);
    SdLeftAlone left;
    left.looked(true, false, 0);
    EXPECT_TRUE(!left.on() && left.may_look(watch) && !Poll(watch, left, true, false));
}

int main() {
    TestLeftAloneUntilTakenOut();
    TestLeftAloneEndsWithASwapNobodySaw();
    TestUnreadableCardIsNotLeftAlone();
    TestRemovalNeedsTwoMisses();
    TestInsertionNeedsTwoHits();
    TestSingleHitDoesNotInsert();
    TestRemovalDuringRescanNeedsTwoMisses();
    TestUsbOnlyStaysUnmounted();
    if (g_failures == 0) std::cout << "sdhotplug: all tests passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}

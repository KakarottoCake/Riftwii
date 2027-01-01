// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <iostream>

#include "riftwii/barfocus.hpp"

static int g_failures = 0;
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " at line " << __LINE__ << std::endl; ++g_failures; } } while (0)

using namespace riftwii;

static KeyPress fresh_down() {
    KeyPress p;
    p.down = p.fresh_down = true;
    return p;
}
static KeyPress fresh_up() {
    KeyPress p;
    p.up = p.fresh_up = true;
    return p;
}
static KeyPress left() {
    KeyPress p;
    p.left = true;
    return p;
}
static KeyPress right() {
    KeyPress p;
    p.right = true;
    return p;
}

static KeyPress fresh_left() {
    KeyPress p = left();
    p.fresh_left = true;
    return p;
}
static KeyPress fresh_right() {
    KeyPress p = right();
    p.fresh_right = true;
    return p;
}

static void test_fresh_press() {
    FreshPress down;
    // Held when the screen opened: not a new press until let go.
    EXPECT_EQ(down.update(false, true, 0, 40), false);
    EXPECT_EQ(down.update(false, false, 0, 40), false);
    EXPECT_EQ(down.update(true, true, 0, 40), true);
    EXPECT_EQ(down.update(false, true, 0, 40), false);
    EXPECT_EQ(down.update(false, false, 0, 40), false);
    // A stick: once past the line, not again while it rests near it.
    EXPECT_EQ(down.update(false, false, 50, 40), true);
    EXPECT_EQ(down.update(false, false, 35, 40), false);
    EXPECT_EQ(down.update(false, false, 50, 40), false);
    EXPECT_EQ(down.update(false, false, 10, 40), false);
    EXPECT_EQ(down.update(false, false, 50, 40), true);
}

static const float kCentres[5] = {60, 140, 450, 500, 560};
static const bool kAll[5] = {true, true, true, true, true};

static void test_home() {
    BarKeys keys;
    int last = 0;
    HomeContent grid;
    grid.present = true;
    grid.can_go_down = true;
    home_bar_keys(keys, last, fresh_down(), grid, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);
    grid.can_go_down = false;
    // A held Down repeating at the bottom row stays there.
    KeyPress repeat;
    repeat.down = true;
    home_bar_keys(keys, last, repeat, grid, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);
    grid.has_x = true;
    grid.x = 470;
    home_bar_keys(keys, last, fresh_down(), grid, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, 2);
    home_bar_keys(keys, last, right(), grid, kCentres, kAll, 5);
    home_bar_keys(keys, last, right(), grid, kCentres, kAll, 5);
    home_bar_keys(keys, last, right(), grid, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, 4);  // no wrap
    home_bar_keys(keys, last, fresh_up(), grid, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);
    EXPECT_EQ(last, 4);
    // The shelf: the button lit last.
    grid.has_x = false;
    home_bar_keys(keys, last, fresh_down(), grid, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, 4);
    // A pointer ends it.
    KeyPress pointing;
    pointing.pointer = true;
    home_bar_keys(keys, last, pointing, grid, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);
    // Genres, letters, carrying: never into the bar, and out of it.
    HomeContent held = grid;
    held.letters_held = true;
    home_bar_keys(keys, last, fresh_down(), held, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);
    home_bar_keys(keys, last, fresh_down(), grid, kCentres, kAll, 5);
    KeyPress nothing;
    home_bar_keys(keys, last, nothing, held, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, 4);  // B alone keeps the bar
    KeyPress a;
    a.a = true;
    home_bar_keys(keys, last, a, held, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);
    home_bar_keys(keys, last, fresh_down(), grid, kCentres, kAll, 5);
    HomeContent turned = grid;
    turned.moved = true;
    home_bar_keys(keys, last, nothing, turned, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);
    HomeContent carrying = grid;
    carrying.blocked = true;
    home_bar_keys(keys, last, fresh_down(), carrying, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);
}

static void test_home_empty() {
    BarKeys keys;
    int last = 0;
    HomeContent nothing_above;
    home_bar_keys(keys, last, right(), nothing_above, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, -1);  // a repeat, not a press
    KeyPress p = right();
    p.fresh_right = true;
    home_bar_keys(keys, last, p, nothing_above, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, 0);
    // Nowhere to go up to: the bar keeps the keys.
    home_bar_keys(keys, last, fresh_up(), nothing_above, kCentres, kAll, 5);
    EXPECT_EQ(keys.lit, 0);
}

static void test_rows() {
    const bool shown[3] = {true, false, true};
    BarKeys keys;
    row_keys(keys, left(), shown, 3);
    EXPECT_EQ(keys.lit, -1);  // Left and Right change the game
    row_keys(keys, fresh_down(), shown, 3);
    EXPECT_EQ(keys.lit, 2);
    row_keys(keys, left(), shown, 3);
    EXPECT_EQ(keys.lit, 0);  // the hidden star is skipped
    row_keys(keys, left(), shown, 3);
    EXPECT_EQ(keys.lit, 0);
    row_keys(keys, right(), shown, 3);
    EXPECT_EQ(keys.lit, 2);
    row_keys(keys, fresh_up(), shown, 3);
    EXPECT_EQ(keys.lit, -1);

    above_keys(keys, fresh_up(), true, false);
    EXPECT_EQ(keys.lit, -1);
    above_keys(keys, fresh_up(), false, true);
    EXPECT_EQ(keys.lit, -1);
    above_keys(keys, fresh_up(), true, true);
    EXPECT_EQ(keys.lit, 0);
    above_keys(keys, fresh_down(), true, true);
    EXPECT_EQ(keys.lit, -1);

    const bool pair[2] = {true, true};
    side_keys(keys, right(), pair, 2);
    EXPECT_EQ(keys.lit, 1);
    side_keys(keys, left(), pair, 2);
    EXPECT_EQ(keys.lit, 0);
    side_keys(keys, left(), pair, 2);
    EXPECT_EQ(keys.lit, 0);
}

static void test_pair() {
    BarKeys keys;
    // Only a new Left or Right moves it: one held since before the question
    // opened does not.
    pair_keys(keys, right(), false);
    pair_keys(keys, left(), false);
    pair_keys(keys, fresh_down(), false);
    pair_keys(keys, fresh_up(), false);
    EXPECT_EQ(keys.lit, -1);
    pair_keys(keys, fresh_right(), false);
    EXPECT_EQ(keys.lit, 1);
    pair_keys(keys, fresh_right(), false);
    EXPECT_EQ(keys.lit, 1);
    pair_keys(keys, fresh_left(), false);
    EXPECT_EQ(keys.lit, 0);
    pair_keys(keys, fresh_up(), false);
    pair_keys(keys, fresh_down(), false);
    EXPECT_EQ(keys.lit, 0);
    KeyPress pointing = fresh_right();
    pointing.pointer = true;
    pair_keys(keys, pointing, false);
    EXPECT_EQ(keys.lit, -1);

    // Left and Right taken by the box: only a new Down gets in.
    pair_keys(keys, fresh_left(), true);
    pair_keys(keys, fresh_right(), true);
    EXPECT_EQ(keys.lit, -1);
    KeyPress held_down;
    held_down.down = true;
    pair_keys(keys, held_down, true);
    EXPECT_EQ(keys.lit, -1);
    pair_keys(keys, fresh_down(), true);
    EXPECT_EQ(keys.lit, 0);
    pair_keys(keys, fresh_right(), true);
    EXPECT_EQ(keys.lit, 1);
    pair_keys(keys, fresh_left(), true);
    EXPECT_EQ(keys.lit, 0);
    pair_keys(keys, fresh_right(), true);
    pair_keys(keys, fresh_down(), true);
    EXPECT_EQ(keys.lit, 1);
    KeyPress held_up;
    held_up.up = true;
    pair_keys(keys, held_up, true);
    EXPECT_EQ(keys.lit, 1);
    pair_keys(keys, fresh_up(), true);
    EXPECT_EQ(keys.lit, -1);
    pair_keys(keys, fresh_down(), true);
    pair_keys(keys, pointing, true);
    EXPECT_EQ(keys.lit, -1);
}

int main() {
    test_fresh_press();
    test_home();
    test_home_empty();
    test_rows();
    test_pair();
    if (g_failures) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "barfocus tests passed" << std::endl;
    return 0;
}

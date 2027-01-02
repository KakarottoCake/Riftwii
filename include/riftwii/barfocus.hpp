// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cmath>

// Which buttons the D-pad has, for the buttons that stand beside a grid or
// a list (Home's bar, the banner screen's row, a search button). The menu
// feeds it one controller's input at a time; a live pointer always takes
// the screen back, so the D-pad only has buttons when nothing points.
namespace riftwii {

// One controller's directions this frame.
struct KeyPress {
    bool pointer = false;  // some controller is pointing at the screen
    bool a = false;
    // A step: a press, or a held direction repeating.
    bool up = false, down = false, left = false, right = false;
    // A direction newly pressed, not a repeat of one held.
    bool fresh_up = false, fresh_down = false, fresh_left = false, fresh_right = false;
};

// Tells a new push of one direction from one still held: a held Down that
// ran to the bottom row of a grid must not go on into the bar.
class FreshPress {
public:
    // `pressed`: the button went down this frame. `button_held`: it is down.
    // `stick`: how far a stick leans that way, `line` how far counts.
    bool update(bool pressed, bool button_held, int stick, int line) {
        // A stick resting near the line does not count as new pushes.
        const int needed = stick_held_ ? line * 7 / 10 : line;
        stick_held_ = stick > needed;
        const bool held = button_held || stick_held_;
        const bool fresh = pressed || (held && !held_);
        held_ = held;
        return fresh;
    }

private:
    // Taken as held until seen let go: a screen that opens with a direction
    // still down from the last one gets no new press from it.
    bool held_ = true;
    bool stick_held_ = false;
};

// The lit button's place in the screen's row of them, -1 for none.
struct BarKeys {
    int lit = -1;
    bool active() const { return lit >= 0; }
    void leave() { lit = -1; }
};

inline int first_shown(const bool* shown, int count) {
    for (int i = 0; i < count; ++i)
        if (shown[i]) return i;
    return -1;
}

inline int last_shown(const bool* shown, int count) {
    for (int i = count - 1; i >= 0; --i)
        if (shown[i]) return i;
    return -1;
}

// The next shown button from `from` towards `dir` (-1 or 1), without
// wrapping: `from` itself when there is none.
inline int step_shown(const bool* shown, int count, int from, int dir) {
    for (int i = from + dir; i >= 0 && i < count; i += dir)
        if (shown[i]) return i;
    return from;
}

// The shown button whose middle is nearest `x`, -1 when none is shown.
inline int nearest_by_x(const float* centres, const bool* shown, int count, float x) {
    int best = -1;
    for (int i = 0; i < count; ++i) {
        if (!shown[i]) continue;
        if (best < 0 || std::fabs(centres[i] - x) < std::fabs(centres[best] - x)) best = i;
    }
    return best;
}

// Home: what the grid (or the empty view's tiles) above the bar is doing.
struct HomeContent {
    bool blocked = false;       // a game is carried, a cover is up close, genres are being picked
    bool letters_held = false;  // B (L on a GameCube controller) is held
    bool present = false;       // there is a tile to go back up to
    bool can_go_down = false;   // a tile below the focused one
    bool moved = false;         // a page turn or a letter jump since the last call
    bool has_x = false;         // false: no tile to come down from (the shelf)
    float x = 0;                // the focused tile's middle
};

// Home's bar. `last` is the button lit last, kept by the caller between
// visits. The bar has the keys while `keys` is active.
inline void home_bar_keys(BarKeys& keys, int& last, const KeyPress& press, const HomeContent& content,
                          const float* centres, const bool* shown, int count) {
    if (press.pointer || content.blocked) {
        keys.leave();
        return;
    }
    const bool direction = press.up || press.down || press.left || press.right;
    if (keys.active()) {
        // B held with a direction is the letters' or the genres', and with A
        // picks a game up: the grid's, as is a page turned from the bar.
        if (content.moved || !shown[keys.lit] || (content.letters_held && (direction || press.a))) {
            keys.leave();
            return;
        }
        if (press.left) keys.lit = step_shown(shown, count, keys.lit, -1);
        else if (press.right) keys.lit = step_shown(shown, count, keys.lit, 1);
        else if (press.fresh_up && content.present) {
            keys.leave();
            return;
        }
        last = keys.lit;
        return;
    }
    if (content.letters_held) return;
    const bool any_fresh = press.fresh_up || press.fresh_down || press.fresh_left || press.fresh_right;
    const bool sideways = press.left || press.right;
    const bool wanted = content.present ? press.fresh_down && !content.can_go_down && !sideways : any_fresh;
    if (!wanted) return;
    if (content.present && content.has_x) keys.lit = nearest_by_x(centres, shown, count, content.x);
    else keys.lit = last >= 0 && last < count && shown[last] ? last : first_shown(shown, count);
    if (keys.lit >= 0) last = keys.lit;
}

// A row that Down or Up wakes, its rightmost button lit (the banner
// screen's Start), and Up leaves.
inline void row_keys(BarKeys& keys, const KeyPress& press, const bool* shown, int count) {
    if (press.pointer) {
        keys.leave();
    } else if (!keys.active()) {
        if (press.fresh_up || press.fresh_down) keys.lit = last_shown(shown, count);
    } else if (press.fresh_up) {
        keys.leave();
    } else if (press.left) {
        keys.lit = step_shown(shown, count, keys.lit, -1);
    } else if (press.right) {
        keys.lit = step_shown(shown, count, keys.lit, 1);
    }
}

// One button above a list or tiles (a search button): Up from the top of
// them lights it, Down goes back.
inline void above_keys(BarKeys& keys, const KeyPress& press, bool shown, bool at_top) {
    if (press.pointer || !shown) keys.leave();
    else if (!keys.active()) {
        if (press.fresh_up && at_top) keys.lit = 0;
    } else if (press.fresh_down) {
        keys.leave();
    }
}

// Buttons side by side on a page with nothing else to move between: Left
// lights the leftmost or steps left, Right the same the other way.
inline void side_keys(BarKeys& keys, const KeyPress& press, const bool* shown, int count) {
    if (press.pointer) keys.leave();
    else if (press.left)
        keys.lit = keys.active() ? step_shown(shown, count, keys.lit, -1) : first_shown(shown, count);
    else if (press.right)
        keys.lit = keys.active() ? step_shown(shown, count, keys.lit, 1) : last_shown(shown, count);
}

// A question's two buttons, 0 on the left and 1 on the right: Left lights
// the left one, Right the right one. `sideways_taken`: Left and Right do
// something else in this box (turn its cards), so a new Down gives them to
// the buttons and a new Up gives them back. New presses only: a Right still
// held from the grid as the question opens must not light its second button.
inline void pair_keys(BarKeys& keys, const KeyPress& press, bool sideways_taken) {
    if (press.pointer) keys.leave();
    else if (sideways_taken && !keys.active()) {
        if (press.fresh_down) keys.lit = 0;
    } else if (sideways_taken && press.fresh_up) keys.leave();
    else if (press.fresh_left) keys.lit = 0;
    else if (press.fresh_right) keys.lit = 1;
}

}  // namespace riftwii

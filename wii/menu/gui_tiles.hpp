// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

#include "libwiigui/gui.h"
#include "skin.hpp"
#include "gui_motion.hpp"

// Tiles for the game page and Settings: large cards placed anywhere on
// the screen, each with an icon, a name and its current value, in place of
// a long list. One is lit (an accent ring, never colour
// alone); the D-pad moves to the nearest tile that way, the pointer lights
// the one it is on, and A acts on the lit one. A primary tile (Play) is
// tinted so the eye finds it first.
struct TileSpec {
    int x = 0, y = 0, w = 0, h = 0;  // on the 640x480 screen
    std::string label;                          // empty with no value: the icon alone, in the middle
    std::string value;                          // under the name, smaller; empty for none
    const riftwii::wii::skin::Tex* icon = nullptr;  // 28x28
    bool primary = false;
    bool opensPage = false;  // opens another screen or a choice; a chevron at the right
    bool on = false;   // the value in the accent's colour (something switched on)
    bool dim = false;  // greyed: still lit and pressed, its page says why
    bool warn = false; // the value in the theme's warning colour (a memory card that is full)
    bool hidden = false; // not drawn: lit and pressed as any other, drawn by its own element (the game page's box)
    // The name's size in points before a long one steps down; 0 for the
    // usual 20 (26 for a primary tile).
    int labelPoints = 0;
    // The icon larger, in the middle near the top, and the name centred
    // under it, as the Wii Menu's own tiles (Settings' sections). For a
    // tile with a name and no value.
    bool stacked = false;
    // A name that must fit whole (Settings' Exit RiftWii in a translation):
    // it steps down to 12 points, on its own, before "..." cuts it.
    bool ownSize = false;
    // The smallest size a name steps down to before "..." cuts it; 0 for 15.
    int minPoints = 0;
};

class GuiTiles : public GuiElement {
public:
    GuiTiles();
    ~GuiTiles() override;
    void SetTiles(const std::vector<TileSpec>* tiles);  // must outlive the tiles
    void Refresh();                                     // after the tiles' texts changed
    void Select(int index);
    // The lit tile, or the one the D-pad lit last while the pointer is
    // off the tiles.
    int Selected() const { return hover >= 0 ? hover : focus; }
    bool Hovered() const { return hover >= 0; }  // the pointer is on a tile
    // Whether the D-pad has a tile to go to that way (-1, 0 or 1 each).
    bool CanMove(int dx, int dy) const { return Count() > 0 && Neighbour(Selected(), dx, dy) >= 0; }
    // The tile A was pressed on since the last call; -1 when none.
    int GetClicked();
    // Settings' section list sits beside another list. While keys are off
    // the D-pad and A leave these tiles alone and none is lit by the focus
    // (the pointer still lights and presses them). With side keys on, Right
    // is not a move between tiles: TakeRight() reports it instead, as the
    // way into the other list.
    void SetKeysActive(bool on) { keysActive = on; }
    void SetSideKeys(bool on) { sideKeys = on; }
    bool TakeRight() {
        const bool r = rightPressed;
        rightPressed = false;
        return r;
    }
    // The tile a page is on while the focus is elsewhere: its name in the
    // accent colour and a thin bar at its side, no ring. -1 for none.
    void SetCurrent(int index) { current = index; }
    // How lit the tile looks, 0 to 1, for a hidden tile's own element.
    float Lift(int index) const {
        return index >= 0 && index < static_cast<int>(lift.size()) ? lift[index] : 0.0f;
    }
    float PressedScale(int index) const { return index == pressedTile ? pressScale : 1.0f; }
    void Draw() override;
    void Update(GuiTrigger* t) override;

private:
    int Count() const { return tiles ? static_cast<int>(tiles->size()) : 0; }
    int TileAt(int x, int y) const;
    void ForgetLit();
    int Neighbour(int from, int dx, int dy) const;
    void Layout(int index);
    void LayoutStacked(int index, int points);  // Layout for TileSpec::stacked
    void EvenTextSizes();

    const std::vector<TileSpec>* tiles = nullptr;
    int focus = 0, hover = -1, clicked = -1, current = -1;
    // The tile drawn lit on this frame and on the one before it (-1 for
    // none). Update runs after this frame's Draw, but the player has only
    // seen the frame before, so A without a pointer on a tile presses
    // litSeen, never a focus the player can't see.
    int litShown = -1, litSeen = -1;
    // The focus was moved by a direction press and has been drawn lit
    // ever since. A quick direction-then-A presses the tile the player
    // steered to even before a frame showing it went by; a focus the
    // pointer left behind never counts.
    bool focusFromKeys = false;
    bool keysActive = true, sideKeys = false, rightPressed = false;
    int pressedTile = -1;
    float pressElapsed = -1.0f, pressScale = 1.0f;
    std::vector<float> lift;  // each tile's lit look, eased 0 to 1
    std::vector<riftwii::wii::HoverSwell> swell;
    std::vector<GuiText*> label;
    std::vector<GuiText*> value;
    std::vector<int> labelSize;  // the size Layout picked for each tile's name
    std::vector<char> labelMarked;   // names drawn in the accent colour (SetCurrent)
    std::vector<char> chevronShown;  // opensPage, unless the name needed its room
    bool dirty = true;
    GuiSound* soundOver;
    GuiSound* soundClick;
    GuiText chevron;
};

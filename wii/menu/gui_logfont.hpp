// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gccore.h>
#include <string>

namespace riftwii::wii {

// The launch console writes straight to the framebuffer after the GUI
// stops. Use its glyphs as a texture while the GUI is still drawing.
class GuiLogFont {
public:
    GuiLogFont();
    ~GuiLogFont();
    GuiLogFont(const GuiLogFont&) = delete;
    GuiLogFont& operator=(const GuiLogFont&) = delete;

    // Empty if any character needs the menu's Unicode font.
    std::string Encode(const std::string& text) const;
    float CellWidth() const { return cellWidth; }
    float CellHeight() const { return cellHeight; }
    void Draw(const std::string& text, float x, float y, GXColor ink);

private:
    u8* pixels = nullptr;
    GXTexObj texture;
    float cellWidth, cellHeight;
};

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gui_logfont.hpp"

#include <cstdlib>
#include <malloc.h>
#include <string_view>

#include "video.h"

extern "C" u8 console_font_8x16[];

namespace riftwii::wii {

GuiLogFont::GuiLogFont() {
    float across, down;
    Menu_GlyphPixels(&across, &down);
    cellWidth = 8 / across;
    cellHeight = 16 / down;

    // The 16 by 16 glyph atlas uses two 8x8 I4 tiles per character.
    constexpr unsigned bytes = 256 * 64;
    pixels = static_cast<u8*>(memalign(32, bytes));
    if (!pixels) return;
    for (unsigned code = 0; code < 256; ++code) {
        for (unsigned y = 0; y < 16; ++y) {
            const u8 bits = console_font_8x16[code * 16 + y];
            const unsigned tile = ((code / 16) * 2 + y / 8) * 16 + code % 16;
            u8* row = pixels + tile * 32 + (y % 8) * 4;
            for (unsigned x = 0; x < 4; ++x) {
                const unsigned pair = bits >> (6 - 2 * x);
                row[x] = ((pair & 2) ? 0xf0 : 0) | ((pair & 1) ? 0x0f : 0);
            }
        }
    }
    DCFlushRange(pixels, bytes);
    GX_InitTexObj(&texture, pixels, 128, 256, GX_TF_I4, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&texture, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

GuiLogFont::~GuiLogFont() {
    std::free(pixels);
}

std::string GuiLogFont::Encode(const std::string& text) const {
    if (!pixels) return {};
    // The launch font's CP437 characters starting at 0x80. Only accept
    // exact matches. Dropping an accent could name a different file.
    constexpr std::u16string_view accents = u"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒáíóúñÑ";
    std::string codes;
    codes.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const u8 ch = text[i];
        if (ch >= 32 && ch <= 126) {
            codes += text[i];
            continue;
        }
        if ((ch != 0xc2 && ch != 0xc3) || i + 1 == text.size()) return {};
        const u8 next = text[++i];
        if ((next & 0xc0) != 0x80) return {};
        const char16_t letter = ((ch & 3) << 6) | (next & 0x3f);
        const auto at = accents.find(letter);
        if (at == accents.npos) return {};
        codes += static_cast<char>(0x80 + at);
    }
    return codes;
}

void GuiLogFont::Draw(const std::string& text, float x, float y, GXColor ink) {
    if (!pixels || text.empty()) return;
    Menu_SnapToPixel(&x, &y);
    GX_LoadTexObj(&texture, GX_TEXMAP0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    Mtx view;
    guMtxIdentity(view);
    guMtxTransApply(view, view, 0, 0, -50);
    GX_LoadPosMtxImm(view, GX_PNMTX0);
    const auto corner = [&](float px, float py, float u, float v) {
        GX_Position3f32(px, py, 0);
        GX_Color4u8(ink.r, ink.g, ink.b, ink.a);
        GX_TexCoord2f32(u, v);
    };
    GX_Begin(GX_QUADS, GX_VTXFMT0, static_cast<u16>(text.size() * 4));
    constexpr float step = 1 / 16.0f;
    for (unsigned char ch : text) {
        const float u = (ch % 16) * step, v = (ch / 16) * step;
        corner(x, y, u, v);
        corner(x + cellWidth, y, u + step, v);
        corner(x + cellWidth, y + cellHeight, u + step, v + step);
        corner(x, y + cellHeight, u, v + step);
        x += cellWidth;
    }
    GX_End();
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GX_SetVtxDesc(GX_VA_TEX0, GX_NONE);
}

}  // namespace riftwii::wii

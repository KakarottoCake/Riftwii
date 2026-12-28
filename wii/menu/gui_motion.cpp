// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gui_motion.hpp"

#include <algorithm>
#include <cmath>

#include "libwiigui/gui.h"
#include "menutheme.hpp"
#include "skin.hpp"
#include "transition.hpp"
#include "riftwii/menumotion.hpp"
#include "video.h"
#include "wiidrc.h"

namespace riftwii::wii {

bool AnyPointer() {
    for (int i = 0; i < 4; i++)
        if (userInput[i].wpad && userInput[i].wpad->ir.valid) return true;
    return false;
}

bool Pressed(GuiTrigger* t, u32 wpad, u16 pad, u16 drc) {
    return (t->wpad && (t->wpad->btns_d & wpad)) || (t->pad.btns_d & pad) || (t->wiidrcdata.btns_d & drc);
}

bool PressedPage(GuiTrigger* t, int delta) {
    const u32 wpad = delta < 0 ? (WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS)
                               : (WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS);
    const u32 drc = delta < 0 ? WIIDRC_BUTTON_MINUS : WIIDRC_BUTTON_PLUS;
    return (t->wpad && (t->wpad->btns_d & wpad)) || (t->wiidrcdata.btns_d & drc);
}

bool PressedA(GuiTrigger* t) {
    return Pressed(t, WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A, WIIDRC_BUTTON_A);
}

bool HeldA(GuiTrigger* t) {
    return (t->wpad && (t->wpad->btns_h & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A))) || (t->pad.btns_h & PAD_BUTTON_A) ||
           (t->wiidrcdata.btns_h & WIIDRC_BUTTON_A);
}

bool PressedB(GuiTrigger* t) {
    return Pressed(t, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B, WIIDRC_BUTTON_B);
}

float HoverSwell::Advance(bool selected) {
    if (selected != selected_) {
        selected_ = selected;
        from_ = amount_;
        elapsed_ = 0;
    }
    const float duration = selected_ ? 240.0f : 180.0f;
    elapsed_ = std::min(duration, elapsed_ + transition::FrameMilliseconds());
    const float progress = elapsed_ / duration;
    const float eased = selected_ ? riftwii::menumotion::ease_back(progress) : riftwii::menumotion::ease_out(progress);
    const float target = selected_ ? 1.0f : 0.0f;
    amount_ = from_ + (target - from_) * eased;
    return amount_;
}

float ButtonSwellScale(float width, float amount) {
    // At most eight pixels added at either end, even for a full-width Play.
    return 1 + std::min(0.06f, 16.0f / std::max(1.0f, width)) * amount;
}

void DrawButtonGlint(float x, float y, float w, float h, float radius, int alpha) {
    const float phase = transition::Cycle(3500.0f);
    constexpr float kSweep = 600.0f / 3500.0f;
    if (phase >= kSweep || alpha <= 0) return;

    radius = std::min(h / 2, radius * MenuTheme().corners);
    const float progress = phase / kSweep;
    const float band = std::min(56.0f, w * 0.2f);
    const float centre = x - band - h * 0.3f + (w + 2 * band + h * 0.6f) * progress;
    // White over a light button needs a strong light to show at all (at
    // under 50 it changed the lit Play's brightness by a fifth of a step).
    const int brightness = (skin::kCard.r + skin::kCard.g + skin::kCard.b) / 3;
    const float strength = (70 + brightness * 70 / 255) * alpha / 255.0f;

    // Each horizontal slice stops inside the rounded edge. No scissor is
    // changed: this also works inside a popup's scaled entrance camera.
    for (float row = 2; row < h - 2; row += 2) {
        const float cornerY = std::max(0.0f, std::max(radius - row, row + 2 - (h - radius)));
        const float inset = radius - std::sqrt(std::max(0.0f, radius * radius - cornerY * cornerY)) + 2;
        const float diagonal = centre + (h / 2 - row) * 0.6f;
        for (int strip = -4; strip < 4; ++strip) {
            const float left = std::max(x + inset, diagonal + strip * band / 4);
            const float right = std::min(x + w - inset, diagonal + (strip + 1) * band / 4);
            if (right <= left) continue;
            const float fade = 1 - std::fabs((strip + 0.5f) / 4);
            const auto light = static_cast<u8>(strength * fade * fade);
            Menu_DrawRectangle(left, y + row, right - left, std::min(2.0f, h - 2 - row),
                               (GXColor){255, 255, 255, light}, 1);
        }
    }
}

void DrawInvitingArrow(const skin::Tex& plain, const skin::Tex& over,
                      float x, float y, int dx, int dy, bool lit,
                      float& lift, int alpha) {
    lift = transition::Follow(lift, lit ? 1.0f : 0.0f, 47.0f);
    const float phase = transition::Cycle(1600.0f);
    const float triangle = phase < 0.5f ? phase * 2 : (1 - phase) * 2;
    const float inward = 3.0f * transition::Ease(triangle) + 3.0f * lift;
    const float scale = 1.0f + 0.08f * lift;
    Menu_PushCamera(scale, x + plain.w / 2.0f, y + plain.h / 2.0f,
                    -dx * inward, -dy * inward);
    skin::Draw(plain, x, y, alpha);
    if (lift > 0.001f) skin::Draw(over, x, y, static_cast<int>(alpha * lift));
    Menu_PopCamera();
}

}  // namespace riftwii::wii

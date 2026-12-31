// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The size of the picture bannerdump draws a layout into. Apart from the
// tool, so that tests/bnr_tests.cpp can check it.
#pragma once

namespace riftwii {

// A real banner is 608x456; this leaves room for any other.
constexpr int kMaxBannerCanvas = 4096;

// A layout's `width` and `height` (floats from the file) as whole pixels,
// the width stretched by 1 / `wide_x` for a 16:9 menu. False when a side is
// not a number or not 1 to kMaxBannerCanvas pixels.
inline bool banner_canvas_size(float width, float height, float wide_x, int& out_width, int& out_height) {
    const float stretched = width / wide_x + 0.5f;
    // Written so that a side that is not a number fails too.
    const auto fits = [](float side) { return side >= 1.0f && side < kMaxBannerCanvas + 1.0f; };
    if (!fits(stretched) || !fits(height)) return false;
    out_width = static_cast<int>(stretched);
    out_height = static_cast<int>(height);
    return true;
}

}  // namespace riftwii

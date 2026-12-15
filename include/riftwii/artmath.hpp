// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Square roots for the menu's painted art, which takes one for nearly every
// pixel near a rounded edge, circle or line.
//
// The Wii's CPU has no square-root instruction, so std::sqrt is the C
// library's software routine, and at start-up painting the theme's art
// spent about a third of its time there (1.1 s of art on a vWii; a Gecko
// emulator profile, 15 Dec 2026). The CPU does have a reciprocal square
// root estimate (frsqrte); three Newton steps take it from the estimate's
// few correct bits to past a float's 24, so the result is the library's to
// within a float's last bit, which the art (bytes of colour and coverage)
// never shows. The host build keeps std::sqrt.
#pragma once

#include <cmath>

namespace riftwii {

inline float art_sqrt(float value) {
#if defined(GEKKO)
    // Also NaN: the art only asks for a distance, never of a negative.
    if (!(value > 0.0f)) return 0.0f;
    const double x = value;
    double estimate;  // of 1 / sqrt(x)
    __asm__("frsqrte %0,%1" : "=f"(estimate) : "f"(x));
    for (int step = 0; step < 3; ++step) estimate = estimate * (1.5 - 0.5 * x * estimate * estimate);
    return static_cast<float>(x * estimate);
#else
    return std::sqrt(value);
#endif
}

// Distance from the origin to (dx, dy): what std::hypot gives for the art's
// sizes, which are far from overflowing a float when squared.
inline float art_hypot(float dx, float dy) { return art_sqrt(dx * dx + dy * dy); }

}  // namespace riftwii

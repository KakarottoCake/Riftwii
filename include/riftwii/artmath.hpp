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
// never shows. The host build keeps std::sqrt; tests/canvas_tests.cpp checks
// the Newton steps on the host from deliberately rough estimates.
#pragma once

#include <cmath>

namespace riftwii {

// Three Newton steps for 1 / sqrt(x), starting from an estimate within 1/32
// of it (the worst the PowerPC manuals allow frsqrte), then x times that.
// Each step doubles the correct bits: 5, 10, 20, 40.
inline float art_sqrt_from_estimate(double x, double estimate) {
    for (int step = 0; step < 3; ++step) {
        estimate = estimate * (1.5 - 0.5 * x * estimate * estimate);
    }
    return static_cast<float>(x * estimate);
}

inline float art_sqrt(float value) {
    // Zero, a negative or NaN gives 0 on both builds: the art only asks for
    // a distance, so a negative can only be a rounding slip below zero.
    if (!(value > 0.0f)) return 0.0f;
    // Infinity's estimate is 0, which the steps would turn into NaN.
    if (std::isinf(value)) return value;
#if defined(GEKKO)
    const double x = value;
    double estimate;  // of 1 / sqrt(x)
    __asm__("frsqrte %0,%1" : "=f"(estimate) : "f"(x));
    return art_sqrt_from_estimate(x, estimate);
#else
    return std::sqrt(value);
#endif
}

// Distance from the origin to (dx, dy). Close to std::hypot (it squares in
// float, so the last bit can round differently), and the art's sizes are
// far from overflowing a float when squared.
inline float art_hypot(float dx, float dy) { return art_sqrt(dx * dx + dy * dy); }

}  // namespace riftwii

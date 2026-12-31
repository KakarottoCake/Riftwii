// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The Disc drive's box as 256 colours (disccase_data.cpp, made by
// tools/make_disc_case.py from tools/art/disc_case.png). Internal to
// src/art/skinpaint.cpp.
namespace riftwii {

constexpr int kDiscCaseWidth = 128;
constexpr int kDiscCaseHeight = 176;

// A pixel at the rounded corners that is neither clear nor opaque.
struct DiscCaseEdge {
    unsigned short pixel;  // y * kDiscCaseWidth + x
    unsigned char alpha;
};

extern const unsigned char kDiscCasePalette[256 * 3];  // index 0 is clear
extern const unsigned char kDiscCaseIndices[kDiscCaseWidth * kDiscCaseHeight];
extern const DiscCaseEdge kDiscCaseEdge[];
extern const unsigned kDiscCaseEdgeCount;

}  // namespace riftwii

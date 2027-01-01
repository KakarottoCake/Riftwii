// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Stands in for the last header video.cpp reads before libwiigui's own
// input.h and gui.h. CMakeLists.txt switches those two off for this test (they
// need fonts, sound and controllers), so what video.cpp takes from them is here.
#pragma once
#include "video.h"

void FreeRetiredGlyphs();

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The part of Tremor that vendor-libgui/source/oggplayer.c uses; the test
// decodes (tests/oggplayer_tests.cpp).
#pragma once
typedef struct {
    int channels;
    long rate;
} vorbis_info;

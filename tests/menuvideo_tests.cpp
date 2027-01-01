// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The menu's video code (vendor-libgui/source/video.cpp) against a pretend
// graphics chip that forgets its colour source when it is reset, as a Wii is
// thought to do. A launch resets the chip and then asks a question on screen
// ("Mod files are missing"): without that setting every plain colour, the
// text included, came out white (#951).
#include <cstdint>
#include <iostream>

#include <gccore.h>
#include <wiiuse/wpad.h>

#include "mem1tail.h"

namespace {

int g_failures = 0;

// The chip: where a shape's colour comes from, and the last colour shown.
bool g_colour_from_vertex = false;
GXColor g_shown = {0, 0, 0, 0};

GXRModeObj g_mode = {};
std::uint32_t g_frame[2] = {};
int g_frames_given = 0;

void ExpectShown(const char* when, GXColor wanted) {
    const bool same = g_shown.r == wanted.r && g_shown.g == wanted.g && g_shown.b == wanted.b && g_shown.a == wanted.a;
    if (same) return;
    std::cerr << "FAILED: " << when << ": the rectangle shows as " << int(g_shown.r) << "," << int(g_shown.g) << ","
              << int(g_shown.b) << "," << int(g_shown.a) << std::endl;
    ++g_failures;
}

}  // namespace

unsigned char riftwii_gx_fifo[RIFTWII_GX_FIFO_BYTES];
void FreeRetiredGlyphs() {}

// libogc's GX_Init sets the colour source; its GX_AbortFrame only resets the
// chip and doesn't set it again.
void GX_Init(void*, u32) {
    g_colour_from_vertex = true;
}
void GX_AbortFrame() {
    g_colour_from_vertex = false;
}
void GX_SetChanCtrl(s32 channel, u8 enable, u8, u8 material_source, u8, u8, u8) {
    if (channel == GX_COLOR0A0) g_colour_from_vertex = enable == GX_DISABLE && material_source == GX_SRC_VTX;
}
void GX_Color4u8(u8 r, u8 g, u8 b, u8 a) {
    g_shown = g_colour_from_vertex ? GXColor{r, g, b, a} : GXColor{255, 255, 255, 255};
}
GXRModeObj* VIDEO_GetPreferredMode(GXRModeObj*) {
    return &g_mode;
}
void* SYS_AllocateFramebuffer(const GXRModeObj*) {
    return &g_frame[g_frames_given++ % 2];
}

int main() {
    g_mode.fbWidth = 640;
    g_mode.efbHeight = 480;
    g_mode.xfbHeight = 480;
    const GXColor ink = {46, 46, 54, 255};  // the default theme's text

    InitVideo();
    Menu_DrawRectangle(0, 0, 10, 10, ink, 1);
    ExpectShown("in the menu", ink);

    // The launch: the chip is stopped, then the question sets it up again.
    // Twice, as a launch can ask two questions.
    for (int question = 0; question < 2; ++question) {
        StopGXKeepPicture();
        ResetVideo_Menu();
        Menu_DrawRectangle(0, 0, 10, 10, ink, 1);
        ExpectShown("in a question during the launch", ink);
    }

    if (g_failures == 0) std::cout << "menuvideo: all passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}

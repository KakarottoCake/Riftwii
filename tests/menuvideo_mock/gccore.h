// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The parts of libogc that the menu's video code (vendor-libgui/source/video.cpp)
// calls, for tests/menuvideo_tests.cpp. Only the calls that the test follows
// are functions there; the rest do nothing. The numbers of the settings the
// test compares are the graphics chip's own.
#pragma once

#include <cstddef>
#include <cstdint>

using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using s32 = std::int32_t;
using f32 = float;
using Mtx = f32[3][4];
using Mtx44 = f32[4][4];

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

struct GXColor {
    u8 r, g, b, a;
};
struct GXTexObj {
    u32 val[8];
};
struct guVector {
    f32 x, y, z;
};
struct GXRModeObj {
    u32 viTVMode;
    u16 fbWidth, efbHeight, xfbHeight, viXOrigin, viYOrigin, viWidth, viHeight;
    u32 xfbMode;
    u8 field_rendering, aa;
    u8 sample_pattern[12][2];
    u8 vfilter[7];
};

enum { GX_FALSE = 0, GX_TRUE = 1, GX_DISABLE = 0, GX_ENABLE = 1 };
enum { GX_SRC_REG = 0, GX_SRC_VTX = 1 };
enum { GX_COLOR0A0 = 4, GX_LIGHTNULL = 0, GX_DF_NONE = 0, GX_AF_NONE = 2 };
enum { GX_NONE = 0, GX_DIRECT = 1 };
enum { GX_VA_POS = 9, GX_VA_CLR0 = 11, GX_VA_TEX0 = 13, GX_VTXFMT0 = 0 };
enum { GX_POS_XYZ = 1, GX_CLR_RGBA = 1, GX_TEX_ST = 1, GX_F32 = 4, GX_RGBA8 = 5 };
enum { GX_LEQUAL = 3, GX_PASSCLR = 4, GX_MODULATE = 0 };
enum { GX_TEVSTAGE0 = 0, GX_TEXCOORD0 = 0, GX_TEXMAP0 = 0, GX_IDENTITY = 60 };
enum { GX_TG_MTX2x4 = 1, GX_TG_TEX0 = 4, GX_PNMTX0 = 0, GX_ORTHOGRAPHIC = 1 };
enum { GX_BM_BLEND = 1, GX_BL_SRCALPHA = 4, GX_BL_INVSRCALPHA = 5, GX_LO_CLEAR = 0 };
enum { GX_PF_RGB8_Z24 = 0, GX_PF_RGB565_Z16 = 2, GX_ZC_LINEAR = 0 };
enum { GX_GM_1_0 = 0, GX_CULL_NONE = 0, GX_CLAMP = 0, GX_TF_RGBA8 = 6 };
enum { GX_QUADS = 0x80, GX_TRIANGLEFAN = 0xA0, GX_LINESTRIP = 0xB0 };
enum { VI_NON_INTERLACE = 1, VI_MAX_WIDTH_PAL = 720, CONF_ASPECT_16_9 = 1, COLOR_BLACK = 0 };

// Followed by the test.
void GX_Init(void* fifo, u32 size);
void GX_AbortFrame();
void GX_SetChanCtrl(s32 channel, u8 enable, u8 ambient_source, u8 material_source, u8 lights, u8 diffuse,
                    u8 attenuation);
void GX_Color4u8(u8 r, u8 g, u8 b, u8 a);
GXRModeObj* VIDEO_GetPreferredMode(GXRModeObj* mode);
void* SYS_AllocateFramebuffer(const GXRModeObj* mode);

// Everything else, with any arguments.
#define MENUVIDEO_IGNORED(name) \
    template <typename... Arguments> \
    void name(const Arguments&...) {}
MENUVIDEO_IGNORED(GX_Begin)
MENUVIDEO_IGNORED(GX_ClearVtxDesc)
MENUVIDEO_IGNORED(GX_CopyDisp)
MENUVIDEO_IGNORED(GX_DrawDone)
MENUVIDEO_IGNORED(GX_End)
MENUVIDEO_IGNORED(GX_Flush)
MENUVIDEO_IGNORED(GX_InitTexObj)
MENUVIDEO_IGNORED(GX_InvVtxCache)
MENUVIDEO_IGNORED(GX_InvalidateTexAll)
MENUVIDEO_IGNORED(GX_LoadPosMtxImm)
MENUVIDEO_IGNORED(GX_LoadProjectionMtx)
MENUVIDEO_IGNORED(GX_LoadTexObj)
MENUVIDEO_IGNORED(GX_Position3f32)
MENUVIDEO_IGNORED(GX_SetAlphaUpdate)
MENUVIDEO_IGNORED(GX_SetBlendMode)
MENUVIDEO_IGNORED(GX_SetColorUpdate)
MENUVIDEO_IGNORED(GX_SetCopyClear)
MENUVIDEO_IGNORED(GX_SetCopyFilter)
MENUVIDEO_IGNORED(GX_SetCullMode)
MENUVIDEO_IGNORED(GX_SetDispCopyDst)
MENUVIDEO_IGNORED(GX_SetDispCopyGamma)
MENUVIDEO_IGNORED(GX_SetDispCopySrc)
MENUVIDEO_IGNORED(GX_SetFieldMode)
MENUVIDEO_IGNORED(GX_SetNumChans)
MENUVIDEO_IGNORED(GX_SetNumTexGens)
MENUVIDEO_IGNORED(GX_SetPixelFmt)
MENUVIDEO_IGNORED(GX_SetScissor)
MENUVIDEO_IGNORED(GX_SetTevOp)
MENUVIDEO_IGNORED(GX_SetTevOrder)
MENUVIDEO_IGNORED(GX_SetTexCoordGen)
MENUVIDEO_IGNORED(GX_SetViewport)
MENUVIDEO_IGNORED(GX_SetVtxAttrFmt)
MENUVIDEO_IGNORED(GX_SetVtxDesc)
MENUVIDEO_IGNORED(GX_SetZMode)
MENUVIDEO_IGNORED(GX_TexCoord2f32)
MENUVIDEO_IGNORED(VIDEO_ClearFrameBuffer)
MENUVIDEO_IGNORED(VIDEO_Configure)
MENUVIDEO_IGNORED(VIDEO_Flush)
MENUVIDEO_IGNORED(VIDEO_Init)
MENUVIDEO_IGNORED(VIDEO_SetBlack)
MENUVIDEO_IGNORED(VIDEO_SetNextFramebuffer)
MENUVIDEO_IGNORED(VIDEO_WaitVSync)
MENUVIDEO_IGNORED(DCInvalidateRange)
MENUVIDEO_IGNORED(guMtxConcat)
MENUVIDEO_IGNORED(guMtxIdentity)
MENUVIDEO_IGNORED(guMtxRotAxisDeg)
MENUVIDEO_IGNORED(guMtxScaleApply)
MENUVIDEO_IGNORED(guMtxTransApply)
MENUVIDEO_IGNORED(guOrtho)
#undef MENUVIDEO_IGNORED

inline f32 GX_GetYScaleFactor(u16, u16) { return 1.0f; }
inline u32 GX_SetDispCopyYScale(f32) { return 480; }
inline u32 VIDEO_GetNextField() { return 0; }
inline u32 VIDEO_GetFrameBufferSize(const GXRModeObj*) { return 0; }
inline s32 CONF_GetAspectRatio() { return 0; }
#define MEM_K0_TO_K1(address) (address)

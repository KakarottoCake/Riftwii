// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The Home grid's shelf: the games' boxes standing spine out on a plank,
// in perspective. The focused box slides out towards you and turns to show
// its front; the boxes beside it lean apart to make room. Each box's
// corners are worked out here, once a frame: the same points are drawn,
// tested for which faces look at you, and used to find the box a pointer
// is on.
//
// Around them: a soft reflection below the plank, a shadow behind the
// focused box, the boxes further from it a little darker, a sheen on its
// sleeve, and behind it all a blurred copy of its cover. Up or Down turns
// it round to show its back; it sways a little while the focus rests. A
// held direction speeds up, and the pointer with A held drags the shelf
// and lets it glide.
//
// The same input and backdrop serve the 3D covers view (DrawRing): large
// cover pictures along the top of a big wheel, the focused one at its
// top, the others lower and leaning out with the rim. One row only, with
// overlapping neighbours and no first or last game.
#include <gccore.h>
#include <ogc/lwp_watchdog.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "boxart.hpp"
#include "mem1tail.h"
#include "madecover.hpp"
#include "transition.hpp"
#include "cover3d.hpp"
#include "covers.hpp"
#include "gameextras.hpp"
#include "gui_gamegrid.hpp"
#include "i18n.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "menutheme.hpp"
#include "riftwii/coverart.hpp"
#include "skin.hpp"
#include "spinetext.hpp"
#include "video.h"
#include "wiidrc.h"
#include "wiimenusounds.hpp"

namespace skin = riftwii::wii::skin;

namespace {

// World units are screen pixels on the plane z = 0, y down; the eye looks
// at that plane's centre from kEye in front, so z = 0 is drawn 1:1.
constexpr float kEye = 600.0f;
constexpr float kFovY = 43.6028f;  // 2 * atan(240 / kEye), in degrees

// A Wii case, to scale: 190 tall, 135 wide, 14 thick (mm).
constexpr float kBoxH = 164.0f;
// A Wii case's shape: a DVD keep case, 190 x 135 x 14 mm.
constexpr float kBoxW = kBoxH * 135.0f / 190.0f;  // spine to front edge, along z
// The case's own 14 mm. GameTDB's full cover prints the spine 58 of its 680
// rows wide, a little more than 14 mm because the paper wraps round the
// case's edges; the stored spine's outer column on each side is that wrap
// (kSpineWrapU), left off so the spine's art keeps its shape on a case of
// the real thickness instead of making every box fatter to fit it.
constexpr float kBoxT = kBoxH * 14.0f / 190.0f;
// The keep case's plastic lip round the paper on the front and the back,
// as on a real Wii case: about 4.5 mm above and below the insert and 5 mm
// along the open edge, wide enough to read as the case's colour on a box
// in the carousel or at the shelf's focus. The spine's is narrower (3 mm),
// so its printed name and logos keep their height. The lip is a moulded
// bevel at the edge, catching the light, then a flat ledge in a slightly
// deeper shade where it meets the paper (kRimBevelPart of it is bevel).
constexpr float kRimHeight = 4.5f / 190.0f;
constexpr float kRimOpenEdge = 5.0f / 135.0f;
constexpr float kSpineRimHeight = 3.0f / 190.0f;
constexpr float kRimBevelPart = 0.55f;
constexpr float kRimLedgeShade = 0.86f;
// The plank lands on the lower shelf a theme paints under Home's second
// row of covers (themes/Bookshelf): its top seen from 247 to 250, its front
// edge down to 268.
constexpr float kShelfY = 248.0f;
constexpr float kPitch = kBoxT + 2.0f;          // spine to spine on the shelf
constexpr float kOpen = kBoxW / 2.0f + 19.0f;   // the focused box's room each side
constexpr float kPullZ = 70.0f;                 // how far the focused box comes out
constexpr float kLift = 10.0f;                  // a spine under the pointer rises
constexpr int kReach = 13;                      // boxes drawn each side of the focus
constexpr float kBoxResponseMs = 58.0f;
constexpr float kSpineLabelPart = 0.78f;  // stop above the spine's colour band
// A spine to go with a made-up cover: a strip from the left of the
// theme's blank cover (skin::blankCover), stretched down the spine, so its
// band crowns the spine and its foot strip ends it. The name goes between
// them, above a thin line in the game's colour along the foot strip's top
// edge (the painted blank cover's band ends 16 of its 224 pixels down and
// its foot strip starts at 195, inside the case's rim). The name gets
// about as much of the spine as on a bare one.
constexpr float kPaperSpineU0 = riftwii::wii::kMadeUpSpineLeft / 160.0f;
constexpr float kPaperSpineU1 = riftwii::wii::kMadeUpSpineRight / 160.0f;
constexpr float kPaperLabelTop = 0.07f;  // the text keeps its own margin under the band
constexpr float kPaperLabelPart = 0.845f;
constexpr float kPaperStripeTop = 0.85f;
constexpr float kPaperStripeBottom = 0.872f;
// The reflection: below the plank's front edge (16 tall), as if the floor
// in front of the shelf were glossy; the part of each box nearest the
// floor, fading out.
constexpr float kMirrorY = kShelfY + 16.0f;
// The carousel: the boxes on an arc of this radius, this far apart (in
// radians) and as many each side; each turned away from the middle by
// part of its angle, and lower the further out it stands.
constexpr float kArcRadius = 700.0f;
constexpr float kArcStep = 0.16f;
constexpr int kArcReach = 7;
constexpr float kArcTurn = 1.5f;
constexpr float kArcDrop = 150.0f;
// Where the reflection's mirror lies: under the plank's edge, or (the
// carousel, no plank) right under the boxes.
float g_mirrorY = kMirrorY;
// The 3D covers view: the pictures stand along the top of a wheel of
// kRingRadius whose middle is far below the screen, kRingStep (radians)
// apart, so only the top of it shows. The focused one stands at the top,
// kRingFrontH tall with its top at kRingTop, lifted kRingLift above where
// the rim would put it; the others are kRingSide of its height, lower the
// further out and leaning out by kRingLean of their angle (a little less
// than the rim, which reads better than full radial cards). About nine
// pictures span 16:9, seven 4:3; kRingReach also covers the picture
// entering during a scroll, out to the visible edge of a widescreen menu
// at 80% Screen size (x 853: a picture 5.5 out starts at x 809, 6 out at
// 850). Only pictures on screen load.
constexpr int kRingReach = 6;
constexpr float kRingRadius = 900.0f;
constexpr float kRingStep = 0.13f;
constexpr float kRingLean = 0.6f;
constexpr float kRingFrontH = 256.0f;
constexpr float kRingSide = 0.74f;
constexpr float kRingTop = 50.0f;
constexpr float kRingLift = 10.0f;
constexpr float kRingCaptionY = 300.0f;
constexpr float kRingReflect = 0.22f;  // of a picture's height, mirrored under its foot
constexpr float kReflectPart = 0.30f;
constexpr int kReflectAlpha = 54;
constexpr float kDragStep = 30.0f;  // pointer pixels a box (dragging, gliding)
constexpr float kTau = 6.2831853f;
// The sway's two waves (0.03 and 0.045 radians a frame) meet again every
// 2*pi/0.015 frames: the clock wraps there, so a menu left open for days
// keeps a float clock precise enough for a smooth sway.
constexpr float kSwayCycle = kTau / 0.015f;

// The texture's spine, front and back, across its kBoxWidth.
constexpr float kSpineU = static_cast<float>(riftwii::kBoxSpineWidth) / riftwii::kBoxWidth;
// One stored column each side of the spine: the paper wrapping round the
// case's edges (see kBoxT).
constexpr float kSpineWrapU = 1.0f / riftwii::kBoxWidth;
constexpr float kBackU = static_cast<float>(riftwii::kBoxSpineWidth + riftwii::kBoxFrontWidth) / riftwii::kBoxWidth;

struct V3 {
    float x, y, z;
};

V3 Sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Where a world point lands on the screen.
void Project(V3 p, float& sx, float& sy) {
    const float k = kEye / (kEye - p.z);
    sx = 320.0f + (p.x - 320.0f) * k;
    sy = 240.0f + (p.y - 240.0f) * k;
}

// Layout and Search occupy the top corners. Start lowering a picture
// 32px before it reaches either button, so the ring keeps moving smoothly
// while leaving an 8px gap below the buttons (which end at y 60).
constexpr float kHomeCornerTop = 68.0f;
float HomeCornerWeight(float left, float right) {
    f32 safeX, safeW;
    Menu_SafeArea(&safeX, &safeW);
    const float wide = safeX < 0 ? -safeX : 0;
    const float byLeft = std::clamp((112.0f - wide - left) / 32.0f, 0.0f, 1.0f);
    const float byRight = std::clamp((right - (528.0f + wide)) / 32.0f, 0.0f, 1.0f);
    return std::max(byLeft, byRight);
}

struct RingPicture {
    V3 corners[4];
    float left, top, right, bottom;
};

void RingBounds(RingPicture& picture) {
    picture.left = picture.top = 10000.0f;
    picture.right = picture.bottom = -10000.0f;
    for (const V3& corner : picture.corners) {
        float x, y;
        Project(corner, x, y);
        picture.left = std::min(picture.left, x);
        picture.top = std::min(picture.top, y);
        picture.right = std::max(picture.right, x);
        picture.bottom = std::max(picture.bottom, y);
    }
}

RingPicture MakeRingPicture(float distance, float aspect, float hover = 0.0f, float bob = 0.0f, float size = 1.0f) {
    const float angle = distance * kRingStep;
    const float front = std::max(0.0f, 1.0f - std::fabs(distance));
    const float height = kRingFrontH * size * (kRingSide + (1.0f - kRingSide) * front) * (1.0f + 0.04f * hover);
    const float halfWidth = height * aspect / 2.0f;
    const float halfHeight = height / 2.0f;
    // The picture's middle on the rim: the further round, the lower.
    const float centreX = 320.0f + kRingRadius * std::sin(angle);
    const float centreY = kRingTop + kRingFrontH / 2.0f + kRingRadius * (1.0f - std::cos(angle)) -
                          kRingLift * front - 8.0f * hover - bob;
    // Leaning out with the rim: a picture right of the focus turns
    // clockwise (screen y runs down), one left of it the other way.
    const float lean = angle * kRingLean;
    const float leanCos = std::cos(lean);
    const float leanSin = std::sin(lean);
    RingPicture picture;
    for (int corner = 0; corner < 4; ++corner) {
        const float localX = (corner == 0 || corner == 3) ? -halfWidth : halfWidth;
        const float localY = corner < 2 ? -halfHeight : halfHeight;
        picture.corners[corner] = {centreX + localX * leanCos - localY * leanSin,
                                   centreY + localX * leanSin + localY * leanCos, 0.0f};
    }
    RingBounds(picture);
    // Lower the picture enough to clear both corner buttons, even at full
    // hover. It stands in the screen's plane (z 0), so a screen pixel is
    // a world unit.
    const float cornerWeight = HomeCornerWeight(picture.left, picture.right);
    const float lowering = std::max(0.0f, kHomeCornerTop - picture.top) * cornerWeight;
    if (lowering > 0.0f) {
        for (V3& corner : picture.corners) corner.y += lowering;
        RingBounds(picture);
    }
    return picture;
}

struct RingEntry {
    int index;
    float distance;
};

// A library this big fills the wheel's reach on both sides, so where the
// last game meets the first is always off the screen and the wheel can
// go round for ever. A smaller one would show that seam: its games lie in
// one row instead, and the wheel turns back to the first game.
bool RingWraps(int count) { return count >= 2 * kRingReach + 1; }

bool InsideQuad(float x, float y, const float (&cornerX)[4], const float (&cornerY)[4]) {
    for (int corner = 0; corner < 4; ++corner) {
        const int next = (corner + 1) % 4;
        const float edgeX = cornerX[next] - cornerX[corner];
        const float edgeY = cornerY[next] - cornerY[corner];
        const float cross = edgeX * (y - cornerY[corner]) - edgeY * (x - cornerX[corner]);
        if (cross < 0.0f) return false;
    }
    return true;
}

// Shared by drawing and fetching: each game once, nearest first, and no
// pictures beyond the screen. Work stays bounded even for a large library.
std::vector<RingEntry> RingEntries(int count, float position) {
    std::vector<RingEntry> entries;
    if (count <= 0) return entries;
    entries.reserve(2 * kRingReach + 1);
    const int base = static_cast<int>(std::floor(position));
    for (int offset = -kRingReach; offset <= kRingReach; ++offset) {
        const int index = ((base + offset) % count + count) % count;
        const float distance = RingWraps(count) ? base + offset - position : index - position;
        auto found = std::find_if(entries.begin(), entries.end(), [index](const RingEntry& entry) {
            return entry.index == index;
        });
        if (found == entries.end()) entries.push_back({index, distance});
        else if (std::fabs(distance) < std::fabs(found->distance)) found->distance = distance;
    }
    // The whole visible screen, which is wider than the safe area when the
    // Screen size setting is under 100%.
    f32 screenX, screenY, screenW, screenH;
    Menu_VisibleArea(&screenX, &screenY, &screenW, &screenH);
    entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const RingEntry& entry) {
        const float aspect = static_cast<float>(riftwii::kCover3dWidth) / riftwii::kCover3dHeight;
        const RingPicture picture = MakeRingPicture(entry.distance, aspect);
        return picture.right <= screenX || picture.left >= screenX + screenW;
    }), entries.end());
    std::sort(entries.begin(), entries.end(), [](const RingEntry& a, const RingEntry& b) {
        return std::fabs(a.distance) < std::fabs(b.distance);
    });
    return entries;
}

bool PressedPage(GuiTrigger* t, int delta) {
    const u32 wpad = delta < 0 ? (WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS) : (WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS);
    const u32 drc = delta < 0 ? WIIDRC_BUTTON_MINUS : WIIDRC_BUTTON_PLUS;
    return (t->wpad && (t->wpad->btns_d & wpad)) || (t->wiidrcdata.btns_d & drc);
}

// + or - held: -1, +1, or 0 for neither.
int HeldStep(GuiTrigger* t) {
    const u32 minus = WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS, plus = WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS;
    const u32 held = t->wpad ? t->wpad->btns_h : 0;
    const u32 drc = t->wiidrcdata.btns_h;
    if ((held & minus) || (drc & WIIDRC_BUTTON_MINUS)) return -1;
    if ((held & plus) || (drc & WIIDRC_BUTTON_PLUS)) return 1;
    return 0;
}

bool PressedA(GuiTrigger* t) {
    return (t->wpad && (t->wpad->btns_d & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A))) || (t->pad.btns_d & PAD_BUTTON_A) ||
           (t->wiidrcdata.btns_d & WIIDRC_BUTTON_A);
}

bool AnyPointer() {
    for (int i = 0; i < 4; i++)
        if (userInput[i].wpad && userInput[i].wpad->ir.valid) return true;
    return false;
}

// One face of a box: four corners (clockwise as seen from outside, top
// left first), its outward normal, and what covers it.
struct Face {
    V3 c[4];
    V3 normal;
    const u8* tex = nullptr;  // RGB5A3, or RGBA8 with `rgba8`
    int texW = 0, texH = 0;
    float u0 = 0, u1 = 1;
    float v0 = 0, v1 = 1;
    bool rgba8 = false;
    // Drawn solid whatever the texture's alpha: a stored cover's corners
    // are rounded off for the grid's tiles (riftwii/coverart.hpp), but on
    // a box's front they showed as pixelated notches.
    bool opaque = false;
    // Repeats across (the plank's wood). Only for power-of-two sizes: GX
    // wraps with a power-of-two mask, so the 40x40 disc icon drawn with
    // GX_REPEAT came out as broken arcs on a Wii (Dolphin drew it whole).
    bool repeat = false;
    GXColor color;
    u8 fade[4] = {255, 255, 255, 255};  // each corner's share of the alpha (a gradient)
    // A back cover made up for a game without GameTDB's full scan: a Wii
    // case's back laid out from its front cover (`art`) and colour.
    bool madeUpBack = false;
    const u8* art = nullptr;
    GXColor accent = {0, 0, 0, 255};
    // The open edge of a keep case: rounded across its thickness.
    bool rounded = false;
    // The case's plastic lip round the paper, each side's share of the
    // face (0: the paper runs to that edge), in `rimColor`. The paper is
    // drawn inside it and the lip as four strips round it, never under the
    // paper, so a box drawn faded shows no colour through its picture.
    float rimLeft = 0, rimRight = 0, rimTop = 0, rimBottom = 0;
    GXColor rimColor = {0, 0, 0, 0};
};

V3 Mix(V3 a, V3 b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }
V3 Add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 Scale(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
float Light(V3 n) { return 0.62f + 0.38f * std::max(0.0f, (n.z * 0.85f - n.y * 0.35f - n.x * 0.25f)); }

// One quad, flat colour or textured (RGB5A3 `tex` of w x h, its part u0..u1, v0..v1);
// with `opaque`, its alpha the colour's alone, not the texture's.
void Quad(const V3 (&c)[4], GXColor col, const u8* fade, const u8* tex, int w, int h, float u0, float u1, float v0,
          float v1, bool rgba8, bool repeat, bool opaque = false) {
    if (tex) {
        GXTexObj obj;
        GX_InitTexObj(&obj, const_cast<u8*>(tex), static_cast<u16>(w), static_cast<u16>(h), rgba8 ? GX_TF_RGBA8 : GX_TF_RGB5A3,
                      repeat ? GX_REPEAT : GX_CLAMP, GX_CLAMP, GX_FALSE);
        GX_InitTexObjLOD(&obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
        GX_LoadTexObj(&obj, GX_TEXMAP0);
        GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
        if (opaque) GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_RASA);
        GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    } else {
        GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
        GX_SetVtxDesc(GX_VA_TEX0, GX_NONE);
    }
    const float us[4] = {u0, u1, u1, u0};
    const float vs[4] = {v0, v0, v1, v1};
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    for (int i = 0; i < 4; ++i) {
        GX_Position3f32(c[i].x, c[i].y, c[i].z);
        GX_Color4u8(col.r, col.g, col.b, static_cast<u8>(col.a * fade[i] / 255));
        if (tex) GX_TexCoord2f32(us[i], vs[i]);
    }
    GX_End();
}

// One untextured quad with a colour per corner, for a shade that blends
// across it (the case's lip) in one layer.
void ShadedQuad(const V3 (&c)[4], const GXColor (&colours)[4]) {
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GX_SetVtxDesc(GX_VA_TEX0, GX_NONE);
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    for (int i = 0; i < 4; ++i) {
        GX_Position3f32(c[i].x, c[i].y, c[i].z);
        GX_Color4u8(colours[i].r, colours[i].g, colours[i].b, colours[i].a);
    }
    GX_End();
}

// A 3D covers picture and its reflection: its foot mirrored down its own
// leaning sides, fading away from the foot. No texture: plain colour.
void DrawRingPart(const V3 (&q)[4], GXColor colour, const u8* texture, int width, int height, bool rgba8,
                  bool opaque) {
    const V3 mirrored[4] = {q[3], q[2], Add(q[2], Scale(Sub(q[2], q[1]), kRingReflect)),
                            Add(q[3], Scale(Sub(q[3], q[0]), kRingReflect))};
    static const u8 kReflectionFade[4] = {70, 70, 0, 0};
    static const u8 kFull[4] = {255, 255, 255, 255};
    Quad(mirrored, colour, kReflectionFade, texture, width, height, 0, 1, 1, 1 - kRingReflect, rgba8, false, opaque);
    Quad(q, colour, kFull, texture, width, height, 0, 1, 0, 1, rgba8, false, opaque);
}

// The made-up back (Face::madeUpBack) over its paper: a grey band along
// the top as on Wii cases, the cover's middle as the big picture, two
// crops of it as screenshots, lines of text, a rating box and a barcode.
void DrawMadeUpBack(const Face& f, float light, u8 a) {
    const auto at = [&](float u, float v) { return Mix(Mix(f.c[0], f.c[1], u), Mix(f.c[3], f.c[2], u), v); };
    const auto lit = [&](GXColor c) {
        const auto sh = [&](u8 x) { return static_cast<u8>(std::min(255.0f, x * light)); };
        return GXColor{sh(c.r), sh(c.g), sh(c.b), a};
    };
    const u8 full[4] = {255, 255, 255, 255};
    const auto rect = [&](float u0, float v0, float u1, float v1, GXColor c, const u8* tex = nullptr, float tu0 = 0,
                          float tu1 = 1, float tv0 = 0, float tv1 = 1) {
        const V3 q[4] = {at(u0, v0), at(u1, v0), at(u1, v1), at(u0, v1)};
        Quad(q, lit(c), full, tex, riftwii::kCoverWidth, riftwii::kCoverHeight, tu0, tu1, tv0, tv1, false, false);
    };
    const GXColor white = {255, 255, 255, 255};
    // A theme's own back (blank_back): its picture is the paper, band, text
    // and all, and the cover's three crops go in the same places as below.
    if (skin::blankBack.data) {
        const V3 whole[4] = {at(0, 0), at(1, 0), at(1, 1), at(0, 1)};
        Quad(whole, lit(white), full, skin::blankBack.data, skin::blankBack.w, skin::blankBack.h, 0, 1, 0, 1, true, false,
             true);
        if (f.art) {
            // The cover's middle as the big picture: on a made-up cover,
            // its name, set as the back's title.
            rect(0.08f, 0.14f, 0.92f, 0.47f, white, f.art, 0.0f, 1.0f, 0.22f, 0.62f);
            // Two crops of real box art as screenshots; a made-up cover's
            // would be cut-off words, so the theme's own picture stays.
            if (!riftwii::wii::IsMadeUpCover(f.art)) {
                rect(0.08f, 0.51f, 0.48f, 0.66f, white, f.art, 0.05f, 0.50f, 0.58f, 0.86f);
                rect(0.52f, 0.51f, 0.92f, 0.66f, white, f.art, 0.50f, 0.95f, 0.30f, 0.58f);
            }
        }
        return;
    }
    rect(0.0f, 0.0f, 1.0f, 0.085f, {206, 208, 212, 255});  // the Wii band
    rect(0.0f, 0.085f, 1.0f, 0.095f, f.accent);
    if (f.art && !riftwii::wii::IsMadeUpCover(f.art)) {
        rect(0.08f, 0.14f, 0.92f, 0.47f, white, f.art, 0.0f, 1.0f, 0.22f, 0.62f);
        rect(0.08f, 0.51f, 0.48f, 0.66f, white, f.art, 0.05f, 0.50f, 0.58f, 0.86f);
        rect(0.52f, 0.51f, 0.92f, 0.66f, white, f.art, 0.50f, 0.95f, 0.30f, 0.58f);
    } else if (f.art) {
        // A made-up cover: its name as the big picture, plain places for
        // the screenshots (its crops would be cut-off words).
        rect(0.08f, 0.14f, 0.92f, 0.47f, white, f.art, 0.0f, 1.0f, 0.22f, 0.62f);
        rect(0.08f, 0.51f, 0.48f, 0.66f, {150, 154, 160, 255});
        rect(0.52f, 0.51f, 0.92f, 0.66f, {150, 154, 160, 255});
    } else {
        rect(0.08f, 0.14f, 0.92f, 0.47f, f.accent);
        rect(0.08f, 0.51f, 0.48f, 0.66f, {150, 154, 160, 255});
        rect(0.52f, 0.51f, 0.92f, 0.66f, {150, 154, 160, 255});
    }
    const GXColor ink = {176, 178, 182, 255};
    rect(0.08f, 0.71f, 0.92f, 0.725f, ink);
    rect(0.08f, 0.745f, 0.92f, 0.76f, ink);
    rect(0.08f, 0.78f, 0.66f, 0.795f, ink);
    rect(0.08f, 0.85f, 0.20f, 0.95f, {30, 30, 32, 255});  // the rating
    rect(0.66f, 0.86f, 0.92f, 0.94f, white);                // the barcode
    for (int i = 0; i < 9; ++i) {
        const float u = 0.675f + i * 0.026f;
        rect(u, 0.87f, u + (i % 3 == 0 ? 0.012f : 0.006f), 0.93f, {24, 24, 24, 255});
    }
}

void DrawFace(const Face& f, int alpha);

V3 Normalised(V3 v) {
    const float len = std::sqrt(Dot(v, v));
    return len > 0 ? Scale(v, 1.0f / len) : v;
}

// A face with a plastic lip (Face::rimLeft...): the paper inside it, then
// each side's lip as a strip from the face's edge to the paper's, mitred at
// the corners. The strip is the flat ledge round the paper, a little deeper
// in tone so the lip reads as plastic even on a white case, with the
// moulded edge's light laid over it: lit as if it sloped back from the
// paper at 45 degrees (the top lip catches the light, the bottom one is in
// shade), strongest at the face's edge and gone kRimBevelPart of the way
// in. One smooth blend rather than two flat bands: on a tilted box, the
// hard line between two bands broke into visible steps.
void DrawRimmedFace(const Face& f, int alpha) {
    const auto at = [&](float u, float v) { return Mix(Mix(f.c[0], f.c[1], u), Mix(f.c[3], f.c[2], u), v); };
    const auto fadeAt = [&](float u, float v) {
        const float top = f.fade[0] + (f.fade[1] - f.fade[0]) * u;
        const float bottom = f.fade[3] + (f.fade[2] - f.fade[3]) * u;
        return static_cast<u8>(top + (bottom - top) * v);
    };
    const float left = f.rimLeft, right = 1 - f.rimRight, top = f.rimTop, bottom = 1 - f.rimBottom;

    Face paper = f;
    paper.rimLeft = paper.rimRight = paper.rimTop = paper.rimBottom = 0;
    paper.c[0] = at(left, top);
    paper.c[1] = at(right, top);
    paper.c[2] = at(right, bottom);
    paper.c[3] = at(left, bottom);
    paper.fade[0] = fadeAt(left, top);
    paper.fade[1] = fadeAt(right, top);
    paper.fade[2] = fadeAt(right, bottom);
    paper.fade[3] = fadeAt(left, bottom);
    DrawFace(paper, alpha);

    // Each strip: its two corners on the face's edge, then the paper's two
    // corners inside them, and the way out across that edge.
    struct Strip {
        float share;
        float u[4], v[4];
        V3 outward;
    };
    const V3 up = Normalised(Sub(f.c[0], f.c[3]));
    const V3 across = Normalised(Sub(f.c[1], f.c[0]));
    const Strip strips[4] = {
        {f.rimTop, {0, 1, right, left}, {0, 0, top, top}, up},
        {f.rimRight, {1, 1, right, right}, {0, 1, bottom, top}, across},
        {f.rimBottom, {1, 0, left, right}, {1, 1, bottom, bottom}, Scale(up, -1)},
        {f.rimLeft, {0, 0, left, left}, {1, 0, top, bottom}, Scale(across, -1)},
    };
    const u8 a = static_cast<u8>(f.rimColor.a * alpha / 255);
    for (const Strip& strip : strips) {
        if (strip.share <= 0) continue;
        // Corners 0 and 1 on the face's edge, 2 inside 1 and 3 inside 0;
        // the bevel's light fades out kRimBevelPart of the way in (4, 5).
        float u[6], v[6];
        for (int i = 0; i < 4; ++i) {
            u[i] = strip.u[i];
            v[i] = strip.v[i];
        }
        u[4] = strip.u[0] + (strip.u[3] - strip.u[0]) * kRimBevelPart;
        v[4] = strip.v[0] + (strip.v[3] - strip.v[0]) * kRimBevelPart;
        u[5] = strip.u[1] + (strip.u[2] - strip.u[1]) * kRimBevelPart;
        v[5] = strip.v[1] + (strip.v[2] - strip.v[1]) * kRimBevelPart;
        // Two parts side by side, never one over the other: a translucent
        // box (its reflection, a fade) would show an overlap twice as
        // strong. The bevel shades from its own light at the edge into the
        // ledge's colour at 4 and 5, so there is no hard line between them.
        const float bevelLight = Light(Normalised(Add(f.normal, strip.outward)));
        const float ledgeLight = Light(f.normal) * kRimLedgeShade;
        const auto lit = [&](float light, float cu, float cv) {
            const auto shade = [&](u8 c) { return static_cast<u8>(std::min(255.0f, c * light)); };
            return GXColor{shade(f.rimColor.r), shade(f.rimColor.g), shade(f.rimColor.b),
                           static_cast<u8>(a * fadeAt(cu, cv) / 255)};
        };
        const auto drawPart = [&](const int (&index)[4], const float (&lights)[4]) {
            V3 corners[4];
            GXColor colours[4];
            for (int i = 0; i < 4; ++i) {
                corners[i] = at(u[index[i]], v[index[i]]);
                colours[i] = lit(lights[i], u[index[i]], v[index[i]]);
            }
            ShadedQuad(corners, colours);
        };
        const int bevel[4] = {0, 1, 5, 4};
        const int ledge[4] = {4, 5, 2, 3};
        drawPart(bevel, {bevelLight, bevelLight, ledgeLight, ledgeLight});
        drawPart(ledge, {ledgeLight, ledgeLight, ledgeLight, ledgeLight});
    }
}

void DrawFace(const Face& f, int alpha) {
    if (f.rimLeft > 0 || f.rimRight > 0 || f.rimTop > 0 || f.rimBottom > 0) {
        DrawRimmedFace(f, alpha);
        return;
    }
    // Lit from above and the left, never darker than half.
    const float light = Light(f.normal);
    const auto shade = [&](u8 c) { return static_cast<u8>(std::min(255.0f, c * light)); };
    const u8 a = static_cast<u8>(f.color.a * alpha / 255);
    if (f.rounded) {
        // Half a round rod: from the front cover's edge round to the
        // back's, bulging out by a third of the thickness.
        const V3 across = Sub(f.c[1], f.c[0]);
        const float half = std::sqrt(Dot(across, across)) / 2;
        if (half <= 0.0f) return;
        const V3 ax = Scale(across, 1.0f / (2 * half));
        const float bulge = half * 0.66f;
        const V3 midTop = Mix(f.c[0], f.c[1], 0.5f), midBottom = Mix(f.c[3], f.c[2], 0.5f);
        constexpr int kSteps = 6;
        for (int i = 0; i < kSteps; ++i) {
            const float t0 = -1.5707963f + 3.1415926f * i / kSteps, t1 = -1.5707963f + 3.1415926f * (i + 1) / kSteps;
            const auto ring = [&](V3 mid, float t) { return Add(Add(mid, Scale(ax, std::sin(t) * half)), Scale(f.normal, std::cos(t) * bulge)); };
            const V3 q[4] = {ring(midTop, t0), ring(midTop, t1), ring(midBottom, t1), ring(midBottom, t0)};
            const float tm = (t0 + t1) / 2;
            const V3 n = Add(Scale(ax, std::sin(tm)), Scale(f.normal, std::cos(tm)));
            const float l = Light(n);
            const auto sh = [&](u8 c) { return static_cast<u8>(std::min(255.0f, c * l)); };
            Quad(q, GXColor{sh(f.color.r), sh(f.color.g), sh(f.color.b), a}, f.fade, nullptr, 0, 0, 0, 1, 0, 1, false, false);
        }
        return;
    }
    Quad(f.c, GXColor{shade(f.color.r), shade(f.color.g), shade(f.color.b), a}, f.fade, f.tex, f.texW, f.texH, f.u0, f.u1,
         f.v0, f.v1, f.rgba8, f.repeat, f.opaque);
    if (f.madeUpBack) DrawMadeUpBack(f, light, a);
}

// A box's eight corners, standing on the shelf at (x, z), turned `turn`
// radians about its upright axis (towards you: the front comes round).
struct Box {
    V3 p[8];  // index bits: 1 = +x (front cover side), 2 = +y (bottom), 4 = +z (spine)
    V3 centre;
};

Box MakeBox(float x, float z, float turn, float lift) {
    Box b;
    const float cs = std::cos(turn), sn = std::sin(turn);
    for (int i = 0; i < 8; ++i) {
        const float lx = (i & 1) ? kBoxT / 2 : -kBoxT / 2;
        const float ly = (i & 2) ? 0.0f : -kBoxH;
        const float lz = (i & 4) ? kBoxW / 2 : -kBoxW / 2;
        b.p[i] = {x + lx * cs - lz * sn, kShelfY - lift + ly, z + lx * sn + lz * cs};
    }
    b.centre = {x, kShelfY - lift - kBoxH / 2, z};
    return b;
}

// A hovered spine or a box turning near a corner can rise into a button.
// Use its projected bounds, including its depth, and lower the whole box
// enough that even the vertex with the smallest perspective scale clears.
float HomeCornerLowering(const Box& box) {
    float left, top;
    Project(box.p[0], left, top);
    float right = left;
    float minScale = kEye / (kEye - box.p[0].z);
    for (const V3& point : box.p) {
        float x, y;
        Project(point, x, y);
        left = std::min(left, x);
        right = std::max(right, x);
        top = std::min(top, y);
        minScale = std::min(minScale, kEye / (kEye - point.z));
    }
    const float lowering = std::max(0.0f, kHomeCornerTop - top) * HomeCornerWeight(left, right);
    return lowering / minScale;
}

bool FacesEye(const Face& f) {
    const V3 eye = {320.0f, 240.0f, kEye};
    const V3 mid = {(f.c[0].x + f.c[2].x) / 2, (f.c[0].y + f.c[2].y) / 2, (f.c[0].z + f.c[2].z) / 2};
    return Dot(f.normal, Sub(eye, mid)) > 0.0f;
}

V3 Normal(const Box& b, V3 a, V3 c) {
    // The face through corners a..c points away from the box's centre.
    const V3 mid = {(a.x + c.x) / 2, (a.y + c.y) / 2, (a.z + c.z) / 2};
    V3 n = Sub(mid, b.centre);
    const float len = std::sqrt(Dot(n, n));
    if (len > 0) n = {n.x / len, n.y / len, n.z / len};
    return n;
}

void LoadPerspective() {
    Mtx44 p;
    guPerspective(p, kFovY, 640.0f / 480.0f, 10.0f, 3000.0f);
    Menu_ScaleProjection(p);  // widescreen and screen size, as the 2D view
    GX_LoadProjectionMtx(p, GX_PERSPECTIVE);
    // The world (y down, the eye at z = kEye) into GX's camera space.
    Mtx view = {{1, 0, 0, -320.0f}, {0, -1, 0, 240.0f}, {0, 0, 1, -kEye}};
    GX_LoadPosMtxImm(view, GX_PNMTX0);
    GX_SetZMode(GX_FALSE, GX_LEQUAL, GX_FALSE);
}

// The case's plastic in the game's case colour (GridItem::caseColour):
// white a little off so it is not paper, and a black one lifted a little
// so its edges show.
GXColor CasePlastic(const std::string& id, GXColor caseColour) {
    if (id.empty()) return {184, 205, 230, 255};  // the disc drive's box: pale blue, as its picture
    const bool white = caseColour.r == 255 && caseColour.g == 255 && caseColour.b == 255;
    if (white) return {238, 238, 236, 255};
    return {static_cast<u8>(28 + caseColour.r * 210 / 255), static_cast<u8>(28 + caseColour.g * 210 / 255),
            static_cast<u8>(28 + caseColour.b * 210 / 255), 255};
}

// A box's five faces you can see (not its bottom), covered with its scan,
// its cover or plain white. Spine, front, back, top, open edge; the top
// and the open edge are the case's own plastic, in its colour (a scan is
// drawn through its face's colour, so the paper faces stay white). With
// no scan the spine is the bare plastic too, as an empty case's is.
void BoxFaces(const std::string& id, const Box& b, const u8* art, const u8* cover, GXColor hue, GXColor caseColour,
              Face (&faces)[5]) {
    const GXColor plastic = {238, 238, 236, 255};
    // Corners by bits: x (1) y (2) z (4).
    const auto face = [&](int a, int bb, int c, int d) {
        Face f;
        f.c[0] = b.p[a];
        f.c[1] = b.p[bb];
        f.c[2] = b.p[c];
        f.c[3] = b.p[d];
        f.normal = Normal(b, b.p[a], b.p[c]);
        f.color = plastic;
        return f;
    };
    // The spine (+z): left edge at -x as you face it.
    faces[0] = face(4, 5, 7, 6);
    // The front cover (+x): seen from +x, the spine's edge (+z) on the left.
    faces[1] = face(5, 1, 3, 7);
    // The back cover (-x): the spine on the right.
    faces[2] = face(0, 4, 6, 2);
    // The top (-y) and the open edge (-z).
    faces[3] = face(0, 1, 5, 4);
    faces[4] = face(1, 0, 2, 3);
    const GXColor casePlastic = CasePlastic(id, caseColour);
    faces[3].color = faces[4].color = casePlastic;
    faces[4].rounded = true;
    // The plastic lip round the front's and the back's paper: above, below
    // and along the open edge (the paper wraps round the spine's side).
    faces[1].rimTop = faces[1].rimBottom = kRimHeight;
    faces[1].rimRight = kRimOpenEdge;  // the front: c[1] is on the open edge
    faces[2].rimTop = faces[2].rimBottom = kRimHeight;
    faces[2].rimLeft = kRimOpenEdge;  // the back: c[0] is on the open edge
    for (Face& f : faces) f.rimColor = casePlastic;
    // The paper (a scan or a cover) through plain white: through the
    // plastic's off-white, every picture came out a little grey.
    constexpr GXColor kPaper = {255, 255, 255, 255};
    if (art) {
        faces[0].color = faces[1].color = faces[2].color = kPaper;
        faces[0].tex = art;
        faces[0].texW = riftwii::kBoxWidth;
        faces[0].texH = riftwii::kBoxHeight;
        faces[0].u0 = kSpineWrapU;
        faces[0].u1 = kSpineU - kSpineWrapU;
        // The spine's paper stops at the lip above and below it too.
        faces[0].rimTop = faces[0].rimBottom = kSpineRimHeight;
        faces[1].tex = art;
        faces[1].texW = riftwii::kBoxWidth;
        faces[1].texH = riftwii::kBoxHeight;
        faces[1].u0 = kSpineU;
        faces[1].u1 = kBackU;
        // The back cover, its spine edge (+z) on the right as you face it.
        faces[2].tex = art;
        faces[2].texW = riftwii::kBoxWidth;
        faces[2].texH = riftwii::kBoxHeight;
        faces[2].u0 = kBackU;
        faces[2].u1 = 1;
    } else if (cover) {
        faces[1].color = kPaper;
        faces[1].tex = cover;
        faces[1].texW = riftwii::kCoverWidth;
        faces[1].texH = riftwii::kCoverHeight;
        faces[1].opaque = true;
    } else if (id.empty() && skin::discCase.data) {
        // The disc drive: its own box on the front and the back, the spine
        // in its pale blue.
        for (const int k : {1, 2}) {
            faces[k].tex = skin::discCase.data;
            faces[k].texW = skin::discCase.w;
            faces[k].texH = skin::discCase.h;
            faces[k].rgba8 = true;
        }
        faces[0].color = {214, 228, 244, 255};
        return;
    }
    // No scan: a back made up from the front cover, laid out as a Wii
    // case's back is, and a paper spine to go with the made-up cover
    // (bare plastic if the theme has no blank cover).
    if (!art) {
        if (skin::blankCover.data) {
            faces[0].tex = skin::blankCover.data;
            faces[0].texW = skin::blankCover.w;
            faces[0].texH = skin::blankCover.h;
            faces[0].rgba8 = true;
            faces[0].u0 = kPaperSpineU0;
            faces[0].u1 = kPaperSpineU1;
            faces[0].color = {255, 255, 255, 255};
            // Solid, as paper is: the picture's colours as they are, so the
            // name's ink (MadeUpSpineInk, judged from those colours) shows
            // up on it whatever the case's plastic or a theme's alpha.
            faces[0].opaque = true;
        } else {
            faces[0].color = faces[3].color;
        }
        faces[2].color = {244, 244, 242, 255};
        faces[2].madeUpBack = true;
        faces[2].art = cover;
        faces[2].accent = {hue.r, hue.g, hue.b, 255};
    }
}

// The game whose box is flying (DrawShelfFlight): the shelf leaves its
// place empty until it lands.
std::string g_flying;

// Back to libgui's 2D view (vendor-libgui video.cpp).
void LoadFlat() {
    Menu_LoadOrtho();
    Mtx view;
    guMtxIdentity(view);
    guMtxTransApply(view, view, 0.0f, 0.0f, -50.0f);
    GX_LoadPosMtxImm(view, GX_PNMTX0);
    GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    GX_SetVtxDesc(GX_VA_TEX0, GX_NONE);
}

V3 Lerp(V3 a, V3 b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }

void Dim(Face& f, float k) {
    f.color.r = static_cast<u8>(f.color.r * k);
    f.color.g = static_cast<u8>(f.color.g * k);
    f.color.b = static_cast<u8>(f.color.b * k);
    // The lip round the paper darkens with it.
    f.rimColor.r = static_cast<u8>(f.rimColor.r * k);
    f.rimColor.g = static_cast<u8>(f.rimColor.g * k);
    f.rimColor.b = static_cast<u8>(f.rimColor.b * k);
}

// The upright faces' lower part, mirrored under the plank and fading out
// downwards. `k` darkens it with its box.
void DrawReflection(const Face (&faces)[5], float k, int alpha) {
    const auto mirror = [](V3 p) { return V3{p.x, g_mirrorY + (kShelfY - p.y), p.z}; };
    for (const int i : {0, 1, 2, 4}) {
        const Face& f = faces[i];
        Face r = f;
        // Corners: 0, 1 the top edge, 3, 2 the bottom (on the plank).
        r.c[0] = mirror(f.c[3]);
        r.c[1] = mirror(f.c[2]);
        r.c[2] = mirror(Lerp(f.c[2], f.c[1], kReflectPart));
        r.c[3] = mirror(Lerp(f.c[3], f.c[0], kReflectPart));
        r.normal = {f.normal.x, -f.normal.y, f.normal.z};
        if (!FacesEye(r)) continue;
        r.v0 = f.v1;
        r.v1 = f.v1 - (f.v1 - f.v0) * kReflectPart;
        r.fade[0] = r.fade[1] = 255;
        r.fade[2] = r.fade[3] = 0;
        // Upside down and only part of the face: the lip under the paper
        // comes first, at its share of the reflected part; the top one is
        // never reflected.
        r.rimTop = std::min(1.0f, f.rimBottom / kReflectPart);
        r.rimBottom = 0;
        r.madeUpBack = false;
        Dim(r, k);
        r.color.a = static_cast<u8>(r.color.a * kReflectAlpha / 255);
        // The lip's reflection is as faint as the paper's: at its own
        // strength it drew a bright outline under every box.
        r.rimColor.a = static_cast<u8>(r.rimColor.a * kReflectAlpha / 255);
        DrawFace(r, alpha);
    }
}

// The focused box's soft shadow on the wall behind the shelf: a few
// growing, faint copies of its outline, down and to the right.
void DrawWallShadow(const Box& b, float strength, int alpha) {
    if (strength <= 0.02f) return;
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (const V3& p : b.p) {
        x0 = std::min(x0, p.x);
        x1 = std::max(x1, p.x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
    }
    const float z = -kBoxW / 2 - 8, dx = 30, dy = 16;
    for (int layer = 0; layer < 4; ++layer) {
        const float g = 2.5f * layer;
        Face s;
        s.c[0] = {x0 + dx - g, y0 + dy - g, z};
        s.c[1] = {x1 + dx + g, y0 + dy - g, z};
        s.c[2] = {x1 + dx + g, y1 + dy + g, z};
        s.c[3] = {x0 + dx - g, y1 + dy + g, z};
        s.normal = {0, 0, 1};
        s.color = {0, 0, 0, static_cast<u8>(26 * strength)};
        DrawFace(s, alpha);
    }
}

// The clear sleeve over a cover catching the light: brightest at the top
// corner on the spine's side, gone by the far corner; `phase` (the sway)
// moves it a little.
void DrawSheen(const Face& f, float phase, int alpha) {
    if (!FacesEye(f)) return;
    Face g = f;
    g.rimLeft = g.rimRight = g.rimTop = g.rimBottom = 0;  // the sleeve covers the lip too
    for (V3& c : g.c) {
        c.x += f.normal.x * 0.5f;
        c.y += f.normal.y * 0.5f;
        c.z += f.normal.z * 0.5f;
    }
    g.tex = nullptr;
    g.color = {255, 255, 255, 62};
    const float m = 0.75f + 0.25f * phase;
    g.fade[0] = static_cast<u8>(255 * m);
    g.fade[1] = static_cast<u8>(70 * m);
    g.fade[2] = 0;
    g.fade[3] = static_cast<u8>(70 * m);
    DrawFace(g, alpha);
}

// A narrow accent rim stays on the case, even when the player turns it
// round. It follows the existing face geometry, so no new texture is needed.
void DrawFocusRim(const Face& face, int alpha) {
    if (!FacesEye(face)) return;
    const V3 centre = Mix(face.c[0], face.c[2], 0.5f);
    V3 outer[4], inner[4];
    for (int corner = 0; corner < 4; ++corner) {
        // Astride the face's edge, half over the lip's moulded edge and half
        // outside it: wholly outside, it stood off the box with the case's
        // top showing through the gap; wholly inside, it hid the lip.
        V3 edge = face.c[corner];
        edge.x += face.normal.x * 0.7f;
        edge.y += face.normal.y * 0.7f;
        edge.z += face.normal.z * 0.7f;
        inner[corner] = Mix(edge, centre, 0.009f);
        outer[corner] = Mix(edge, centre, -0.009f);
    }
    const int opacity = static_cast<int>(alpha * riftwii::wii::transition::Pulse());
    for (int edge = 0; edge < 4; ++edge) {
        const int next = (edge + 1) % 4;
        Face strip;
        strip.normal = face.normal;
        strip.color = skin::kAccent;
        strip.c[0] = outer[edge];
        strip.c[1] = outer[next];
        strip.c[2] = inner[next];
        strip.c[3] = inner[edge];
        DrawFace(strip, opacity);
    }
}

// The backdrop: a blurred copy of the focused game's cover across the
// screen, far behind the shelf, the last one fading out as the next one
// fades in.
// In the pinned buffers past .bss (wii/core/mem1tail.h): a picture is
// made in it before it is drawn (g_backId names the ones that hold one).
static_assert(RIFTWII_SHELF_BACKDROP_BYTES == 2 * riftwii::kBackdropBytes, "mem1tail.h sizes the backdrop pictures");
u8 (&g_backPx)[2][riftwii::kBackdropBytes] =
    *reinterpret_cast<u8 (*)[2][riftwii::kBackdropBytes]>(riftwii_shelf_backdrop);
std::string g_backId[2];
float g_backShown[2] = {0, 0};
int g_backCur = 0;

// `id` "*disc": the disc drive's box (skin::discCase).
constexpr const char* kDiscBackdrop = "*disc";

// `cover_name`: the tile's (CoverName): the player's own cover (#384) or a mod tile's own (#385)
// comes before GameTDB's box here too, as on the box itself.
void UpdateBackdrop(const std::string& id, const std::string& cover_name, bool still) {
    const bool disc = id == kDiscBackdrop;
    const u8* front = disc || id.empty() ? nullptr : riftwii::wii::CoverTexture(cover_name);
    // Made again once the player's own cover is in memory, when the cover
    // is read again (another GameTDB set, for a game without a box), and
    // when the box comes after the cover stood in for it. A mod tile's own
    // box is another box than its game's.
    const unsigned fill = front ? riftwii::wii::CoverFill(cover_name) : 0;
    bool tile_box = false;
    const u8* art = disc || id.empty() ? nullptr : riftwii::wii::TileBoxTexture(cover_name, id, front, &tile_box);
    const bool own = !art && front && riftwii::wii::CoverBeforeBox(cover_name);
    const u8* cover = art || disc ? nullptr : front;
    const std::string key =
        art ? (tile_box ? cover_name : id) + "#box" : (own ? cover_name + "#own" : id) + "#" + std::to_string(fill);
    if (g_backId[g_backCur] != key && still && !id.empty()) {
        if (art || cover || (disc && skin::discCase.data)) {
            const int next = 1 - g_backCur;
            if (disc)
                riftwii::make_backdrop(skin::discCase.data, skin::discCase.w, skin::discCase.h, 0, skin::discCase.w,
                                       g_backPx[next], true);
            else if (art)
                riftwii::make_backdrop(art, riftwii::kBoxWidth, riftwii::kBoxHeight, riftwii::kBoxSpineWidth,
                                       riftwii::kBoxSpineWidth + riftwii::kBoxFrontWidth, g_backPx[next]);
            else
                riftwii::make_backdrop(cover, riftwii::kCoverWidth, riftwii::kCoverHeight, 0, riftwii::kCoverWidth,
                                       g_backPx[next]);
            DCFlushRange(g_backPx[next], sizeof(g_backPx[next]));
            GX_InvalidateTexAll();
            g_backId[next] = key;
            g_backShown[next] = 0;
            g_backCur = next;
        }
    }
    for (int k = 0; k < 2; ++k) {
        const float target = k == g_backCur && g_backId[k] == key ? 1.0f : 0.0f;
        g_backShown[k] = riftwii::wii::transition::Follow(g_backShown[k], target, 200.0f);
    }
}

void DrawBackdrop(int alpha) {
    if (riftwii::wii::MenuTheme().clock_dials) return;  // the clock faces are the point
    f32 vx, vy, vw, vh;
    Menu_VisibleArea(&vx, &vy, &vw, &vh);
    // At z = -kEye a world unit is half a screen pixel.
    const float z = -kEye, k = 0.5f;
    const float sx0 = vx - 8, sx1 = vx + vw + 8, sy0 = vy - 8, sy1 = vy + vh + 8;
    // It stops above the bottom bar, fading out over its last stretch, so
    // the clock in the bar's dip stays crisp.
    const float fadeTop = 300, fadeEnd = 348;
    const auto wx = [&](float sx) { return 320.0f + (sx - 320.0f) / k; };
    const auto wy = [&](float sy) { return 240.0f + (sy - 240.0f) / k; };
    // The picture's whole width across the screen; as much of its height
    // as that leaves, from near its top (where a cover's title is).
    const float aspect = (sx1 - sx0) / (sy1 - sy0);
    const float span = std::min(1.0f, (static_cast<float>(riftwii::kBackdropWidth) / riftwii::kBackdropHeight) / aspect);
    const float v0 = std::min(0.12f, 1.0f - span);
    const auto vAt = [&](float sy) { return v0 + span * (sy - sy0) / (sy1 - sy0); };
    for (const int which : {1 - g_backCur, g_backCur}) {
        if (g_backShown[which] < 0.01f || g_backId[which].empty()) continue;
        // Two bands: whole down to fadeTop, then fading to nothing at fadeEnd.
        for (const int band : {0, 1}) {
            const float ya = band == 0 ? sy0 : fadeTop, yb = band == 0 ? fadeTop : fadeEnd;
            Face f;
            f.c[0] = {wx(sx0), wy(ya), z};
            f.c[1] = {wx(sx1), wy(ya), z};
            f.c[2] = {wx(sx1), wy(yb), z};
            f.c[3] = {wx(sx0), wy(yb), z};
            f.normal = {0, 0, 1};
            f.tex = g_backPx[which];
            f.texW = riftwii::kBackdropWidth;
            f.texH = riftwii::kBackdropHeight;
            f.v0 = vAt(ya);
            f.v1 = vAt(yb);
            f.color = {150, 150, 156, static_cast<u8>(150 * g_backShown[which])};
            if (band == 1) f.fade[2] = f.fade[3] = 0;
            DrawFace(f, alpha);
        }
    }
}

}  // namespace

// Under the focused game's name: where it is, its region, how often it
// was played, whether it has mods.
std::string GameCaptionInfo(const GridItem& item) {
    using riftwii::wii::tr;
    std::string out;
    const auto add = [&](const std::string& part) {
        if (part.empty()) return;
        if (!out.empty()) out += "   \u00b7   ";
        out += part;
    };
    if (item.badge == "USB") add(tr("USB drive"));
    else if (item.badge == tr("NET")) add(tr("Network share"));
    else if (item.badge == "SD") add(tr("SD card"));
    else if (item.badge == "GC") add(tr("GameCube"));
    else if (item.key.rfind("emu-", 0) == 0) add(tr(item.badge.c_str()));
    if (item.id.size() >= 4) {
        switch (item.id[3]) {
            case 'E': add(tr("USA")); break;
            case 'P': case 'X': case 'Y': case 'Z': add(tr("Europe")); break;
            case 'J': add(tr("Japan")); break;
            case 'K': add(tr("Korea")); break;
            case 'W': add(tr("Taiwan")); break;
            default: break;
        }
        // Play history off (Settings): no count, as the game page shows none.
        // Launches are recorded under the tile's key (a profile's own, not
        // its game's), as the Recently played view reads them.
        const riftwii::PlayRecord* played = riftwii::wii::History().find(item.key);
        const unsigned count = played ? played->count : 0;
        if (riftwii::wii::Settings().play_history != "off")
            add(count == 0   ? std::string(tr("Not played yet"))
                : count == 1 ? std::string(tr("Played once"))
                             : tr("Played {1} times", {std::to_string(count)}));
    }
    if (item.to_build) add(tr("Not made yet"));
    else if (item.mods) add(tr("Mods"));
    return out;
}

namespace {

// How many boxes the shelf draws each side of the focus: enough to reach
// past the screen's edges (a widescreen menu's are further out), so they
// come and go off screen: at kReach they appeared and vanished in view on
// a 16:9 menu. The carousel's arc has its own.
int ShelfReach(bool carousel) {
    if (carousel) return kArcReach;
    f32 vx, vy, vw, vh;
    Menu_VisibleArea(&vx, &vy, &vw, &vh);
    return std::max(kReach, static_cast<int>((320.0f - vx + 60.0f - kOpen - kBoxT / 2) / kPitch) + 2);
}

// The pictures each box in reach shows this frame (DrawShelf), looked up
// once: the reflection and the box itself drew from two lookups, and a box
// read in between showed its reflection a frame before the box.
struct ShelfArt {
    const u8* art = nullptr;    // the full box
    const u8* front = nullptr;  // else the flat cover (or a made-up one)
};
std::vector<ShelfArt> g_shelfArt;

}  // namespace

std::vector<int> GuiGameGrid::ShelfWanted() const {
    std::vector<int> out;
    if (!shelf) return out;
    if (ring) {
        const float position = ringPlaced ? ringPos : static_cast<float>(focus);
        for (const RingEntry& entry : RingEntries(Count(), position)) out.push_back(entry.index);
        return out;
    }
    // Every box the shelf draws, not only kReach of them: on a 16:9 menu it
    // draws about 21 each side, and the outer ones were never fetched until
    // the player scrolled towards them.
    const int reach = ShelfReach(carousel);
    for (int d = 0; d <= reach; ++d) {
        if (focus + d < Count()) out.push_back(focus + d);
        if (d > 0 && focus - d >= 0) out.push_back(focus - d);
    }
    return out;
}

void GuiGameGrid::BoxArrived(const std::string& id) { riftwii::wii::ForgetBox(id); }
void GuiGameGrid::Cover3dArrived(const std::string& id) { riftwii::wii::ForgetCover3d(id); }

void GuiGameGrid::ShelfStep(int delta) {
    // The ring has no ends: past the last game comes the first.
    const int n = Count();
    if (n <= 0) return;
    const int target = ring ? ((focus + delta) % n + n) % n : std::clamp(focus + delta, 0, n - 1);
    if (target == focus) return;
    focus = target;
    page = focus / kPerPage;
    soundOver->Play();
}

int GuiGameGrid::ShelfHit(int x, int y) const {
    // A box pointed at rises (kLift, 8 px in the 3D covers view), so a pointer at its
    // foot was below it the next frame: it fell, was pointed at again and
    // rose, over and over, which shook it (a tester's photo, the ring). The
    // box pointed at keeps the pointer as far below it as it rose.
    constexpr float kRiseSlack = 14.0f;
    auto keepsHover = [&](const SpineRect& r) {
        if (r.index != shelfHover) return false;
        // Turned pictures have sloping feet: retain the hover below that
        // edge, rather than below the bounds' bottom.
        if (r.quad) return InsideQuad(x, y - kRiseSlack, r.cornerX, r.cornerY);
        return x >= r.x0 && x < r.x1 && y >= r.y1 && y < r.y1 + kRiseSlack;
    };
    // The nearest drawn box first: they were stored back to front. The
    // pointed-at box keeps the pointer before any box behind it is tried:
    // in the 3D covers view a picture that rose uncovered its neighbour
    // behind, which took the pointer, so the caption and the hover sound
    // went back and forth (CodeRabbit on #744).
    for (auto it = spineRects.rbegin(); it != spineRects.rend(); ++it) {
        if (keepsHover(*it)) return it->index;
        if (x < it->x0 || x >= it->x1 || y < it->y0 || y >= it->y1) continue;
        if (!it->quad || InsideQuad(x, y, it->cornerX, it->cornerY)) return it->index;
    }
    return -1;
}

void GuiGameGrid::DrawShelf(int alpha) {
    if (ring) {
        DrawRing(alpha);
        return;
    }
    if (static_cast<int>(poses.size()) != Count()) poses.assign(Count(), BoxPose{});
    const float elapsedFrames = riftwii::wii::transition::FrameMilliseconds() * (60.0f / 1000.0f);
    shelfClock = std::fmod(shelfClock + elapsedFrames, kSwayCycle);
    if (shelfFlipFor != focus) {
        shelfFlipFor = focus;
        shelfFlip = false;
        shelfStill = 0;
    } else if (shelfStill < 100000) {
        shelfStill += elapsedFrames;
    }
    // A flick's glide: steps while it slows down.
    if (!dragging && glide != 0.0f) {
        glideAccum += riftwii::wii::transition::Coast(glide, 130.0f);
        while (glideAccum >= kDragStep) {
            ShelfStep(-1);
            glideAccum -= kDragStep;
        }
        while (glideAccum <= -kDragStep) {
            ShelfStep(1);
            glideAccum += kDragStep;
        }
        if (std::fabs(glide) < 0.8f) glide = glideAccum = 0.0f;
    }
    // The sway fades in once the focus has rested a moment.
    const float settle = std::clamp((shelfStill - 40) / 60.0f, 0.0f, 1.0f);
    const float swing = std::sin(shelfClock * 0.03f);
    const int reach = ShelfReach(carousel);
    g_mirrorY = carousel ? kShelfY + 2.0f : kMirrorY;
    const int first = std::max(0, focus - reach), last = std::min(Count() - 1, focus + reach);

    // Where each box near the focus wants to be, and a step towards it.
    // From the focus outwards, so a box's neighbour nearer the focus has
    // its place for this frame already.
    std::vector<int>& outward = shelfOutward;
    outward.clear();
    for (int i = focus; i <= last; ++i) outward.push_back(i);
    for (int i = focus - 1; i >= first; --i) outward.push_back(i);
    for (const int i : outward) {
        const int d = i - focus;
        const int ad = d < 0 ? -d : d;
        BoxPose& p = poses[i];
        BoxPose want;
        if (carousel) {
            // On the arc: further round and further back the further from
            // the focus; facing out, turned partly away from the middle.
            const float a = d * kArcStep;
            want.x = 320.0f + kArcRadius * std::sin(a);
            want.z = (d == 0 ? kPullZ : 0.0f) + kArcRadius * (std::cos(a) - 1.0f);
            want.turn = static_cast<float>(M_PI) / 2 - kArcTurn * a + (d == 0 ? 0.07f * swing * settle : 0.0f) +
                        (d == 0 && shelfFlip ? static_cast<float>(M_PI) : 0.0f);
            want.lift = -kArcDrop * (1.0f - std::cos(a)) +
                        (d == 0 ? 3.0f * (0.5f + 0.5f * std::sin(shelfClock * 0.045f)) * settle : 0.0f);
            if (!p.placed) {
                p = want;
                p.placed = true;
                continue;
            }
        } else if (d == 0) {
            want.x = 320.0f;
            want.z = kPullZ;
            want.turn = static_cast<float>(M_PI) / 2 + (shelfFlip ? static_cast<float>(M_PI) : 0.0f) + 0.07f * swing * settle;
            want.lift = 3.0f * (0.5f + 0.5f * std::sin(shelfClock * 0.045f)) * settle;
        } else {
            const float off = kOpen + kBoxT / 2 + (ad - 1) * kPitch;
            want.x = 320.0f + (d < 0 ? -off : off);
            // Turned past a half (its back was shown): on round, not back.
            want.turn = p.placed && p.turn > static_cast<float>(M_PI) ? kTau : 0.0f;
        }
        if (!p.placed) {
            // Coming into reach: a spine beside its neighbour nearer the
            // focus, wherever that one is now, so the row moves as one (put
            // straight at its place it overlapped the boxes still sliding).
            const int n = d < 0 ? i + 1 : i - 1;
            if (d != 0 && n != focus && n >= first && n <= last && poses[n].placed) {
                p = BoxPose{};
                p.x = poses[n].x + (d < 0 ? -kPitch : kPitch);
            } else {
                p = want;
            }
            p.placed = true;
            continue;
        }
        p.x = riftwii::wii::transition::Follow(p.x, want.x, kBoxResponseMs);
        p.z = riftwii::wii::transition::Follow(p.z, want.z, kBoxResponseMs);
        p.turn = riftwii::wii::transition::Follow(p.turn, want.turn, kBoxResponseMs);
        // Keep the shelf's positioning glide separate from the springy
        // hover, so following the target does not erase its overshoot.
        const float previousHover = p.hover.Amount();
        const float hover = p.hover.Advance(i == shelfHover);
        p.lift = riftwii::wii::transition::Follow(p.lift - kLift * previousHover, want.lift, kBoxResponseMs) + kLift * hover;
        if (want.turn == kTau && p.turn > kTau - 0.01f) p.turn = 0.0f;
    }
    // Include newly placed boxes too, before drawing them or recording
    // their hit areas; their first frame must leave the same corner gap.
    for (int index = first; index <= last; ++index) {
        BoxPose& pose = poses[index];
        pose.lift -= HomeCornerLowering(MakeBox(pose.x, pose.z, pose.turn, pose.lift));
    }
    // Boxes that fell out of reach start again from their place next time.
    for (int i = 0; i < Count(); ++i)
        if (i < first || i > last) poses[i].placed = false;

    // Back to front: the farthest from the middle first, the focused one last.
    std::vector<int>& order = shelfOrder;
    order.clear();
    for (int i = first; i <= last; ++i) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        const float da = std::fabs(poses[a].x - 320.0f) - poses[a].z, db = std::fabs(poses[b].x - 320.0f) - poses[b].z;
        return da > db;
    });

    // How much darker a box is the further it stands from the focus.
    const auto dimFor = [&](int i) {
        const int ad = i < focus ? focus - i : i - focus;
        return (1.0f - 0.045f * std::min(ad, 7)) * (ad == 1 ? 0.93f : 1.0f);
    };
    // The pictures, nearest the focus first: the card's reader takes the
    // first box asked for that isn't in memory, so the focus and its
    // neighbours come in before the far ends. (The reflections, drawn back
    // to front, asked first and gave every read to the farthest box, so the
    // boxes round the focus came in last.) The player's own cover (#384)
    // comes before GameTDB's full box; a mod tile's own box, then its own
    // cover (#385), before the game's.
    g_shelfArt.assign(static_cast<std::size_t>(std::max(0, last - first + 1)), ShelfArt{});
    const auto look_up = [&](int i) {
        const GridItem& item = (*items)[i];
        ShelfArt& a = g_shelfArt[i - first];
        a.front = riftwii::wii::CoverTexture(CoverName(item));
        a.art = riftwii::wii::TileBoxTexture(CoverName(item), item.id, a.front);
        // A preferred front can hide a box without evicting it (#595). Only
        // that is logged: a box that is merely read again (after its
        // download or a new card) is gone for a frame or two, which says
        // nothing. A few lines a session, at the change, not every frame.
        static int takeoversLogged = 0;
        if (poses[i].hadBox && !a.art && a.front && takeoversLogged < 3) {
            const std::string& name = CoverName(item);
            if (riftwii::wii::CoverBeforeBox(name)) {
                const char* reason = riftwii::wii::CoverIsOwn(name) ? "your own cover comes first"
                                                                   : "its second-set or mod cover comes first";
                riftwii::wii::logf("Shelf: %s shows a plain case instead of its box, as %s.\n", name.c_str(), reason);
                ++takeoversLogged;
            }
        }
        poses[i].hadBox = a.art != nullptr;
        if (!a.art && !a.front) a.front = MadeUpCoverFor(item);
    };
    for (int d = 0; d <= reach; ++d) {
        if (focus + d <= last) look_up(focus + d);
        if (d > 0 && focus - d >= first) look_up(focus - d);
    }

    LoadPerspective();
    const std::string backdrop = focus < 0 || focus >= Count()      ? std::string()
                                 : (*items)[focus].badge == "DISC" ? std::string(kDiscBackdrop)
                                                                   : (*items)[focus].id;
    UpdateBackdrop(backdrop, focus < 0 || focus >= Count() ? std::string() : CoverName((*items)[focus]), shelfStill >= 8);
    DrawBackdrop(alpha);
    if (!carousel && focus >= first && focus <= last && poses[focus].placed &&
        (g_flying.empty() || (*items)[focus].id != g_flying)) {
        const BoxPose& p = poses[focus];
        DrawWallShadow(MakeBox(p.x, p.z, p.turn, p.lift), std::fabs(std::sin(p.turn)), alpha);
    }
    for (const int i : order) {
        const GridItem& item = (*items)[i];
        if (!g_flying.empty() && item.id == g_flying) continue;
        const BoxPose& p = poses[i];
        const ShelfArt& a = g_shelfArt[i - first];
        Face faces[5];
        BoxFaces(item.id, MakeBox(p.x, p.z, p.turn, p.lift), a.art, a.art ? nullptr : a.front,
                 item.hue, item.caseColour, faces);
        DrawReflection(faces, dimFor(i), alpha);
    }
    // The plank: its top, then its front edge, wider than the screen (none
    // under the carousel).
    if (!carousel) {
        const bool pic = skin::shelfPlank.data != nullptr;
        const GXColor wood = pic ? GXColor{255, 255, 255, 255} : skin::kShelfWood;
        const GXColor edgeWood = pic ? GXColor{255, 255, 255, 255} : skin::kShelfEdge;
        const auto textured = [&](Face& f, float v0, float v1) {
            if (!pic) return;
            f.tex = skin::shelfPlank.data;
            f.texW = skin::shelfPlank.w;
            f.texH = skin::shelfPlank.h;
            f.rgba8 = true;
            f.repeat = true;  // 256x64 (src/art/theme.cpp)
            // The picture's width covers 256 units of the plank.
            f.u0 = -400.0f / 256.0f;
            f.u1 = 1040.0f / 256.0f;
            f.v0 = v0;
            f.v1 = v1;
        };
        const float zb = -kBoxW / 2 - 12, zf = kPullZ + kBoxT / 2 + 14;
        Face top;
        top.c[0] = {-400, kShelfY, zb};
        top.c[1] = {1040, kShelfY, zb};
        top.c[2] = {1040, kShelfY, zf};
        top.c[3] = {-400, kShelfY, zf};
        top.normal = {0, -1, 0};
        top.color = wood;
        textured(top, 0.0f, 48.0f / 64);
        DrawFace(top, alpha);
        Face edge;
        edge.c[0] = {-400, kShelfY, zf};
        edge.c[1] = {1040, kShelfY, zf};
        edge.c[2] = {1040, kShelfY + 16, zf};
        edge.c[3] = {-400, kShelfY + 16, zf};
        edge.normal = {0, 0, 1};
        edge.color = edgeWood;
        textured(edge, 48.0f / 64, 1.0f);
        DrawFace(edge, alpha);
    }

    spineRects.clear();
    std::vector<SpineLabel>& labels = spineLabels;
    labels.clear();
    for (const int i : order) {
        const GridItem& item = (*items)[i];
        const BoxPose& p = poses[i];
        const Box b = MakeBox(p.x, p.z, p.turn, p.lift);
        const u8* art = g_shelfArt[i - first].art;
        const u8* cover = art ? nullptr : g_shelfArt[i - first].front;
        // In flight to or from a game's page: drawn by DrawShelfFlight.
        if (!g_flying.empty() && item.id == g_flying) continue;
        Face faces[5];
        BoxFaces(item.id, b, art, cover, item.hue, item.caseColour, faces);
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        bool spineShown = false;
        const float k = dimFor(i);
        if (k < 1.0f)
            for (Face& f : faces) Dim(f, k);
        for (const Face& f : faces) {
            if (!FacesEye(f)) continue;
            DrawFace(f, alpha);
            if (&f == &faces[0]) spineShown = true;
            for (const V3& c : f.c) {
                float sx, sy;
                Project(c, sx, sy);
                x0 = std::min(x0, sx);
                y0 = std::min(y0, sy);
                x1 = std::max(x1, sx);
                y1 = std::max(y1, sy);
            }
        }
        if (!art && spineShown) {
            // A plain spine: the game's colour in a band along it; on a
            // paper spine, a thin line over its foot strip.
            const bool paper = faces[0].tex != nullptr;
            Face band = faces[0];
            band.rimTop = band.rimBottom = 0;
            const auto along = [&](V3 top, V3 bottom, float t) {
                return V3{top.x + (bottom.x - top.x) * t, top.y + (bottom.y - top.y) * t, top.z + (bottom.z - top.z) * t};
            };
            const V3 tl = faces[0].c[0], tr = faces[0].c[1], br = faces[0].c[2], bl = faces[0].c[3];
            const float bandTop = paper ? kPaperStripeTop : 0.80f;
            const float bandBottom = paper ? kPaperStripeBottom : 0.93f;
            band.c[0] = along(tl, bl, bandTop);
            band.c[1] = along(tr, br, bandTop);
            band.c[2] = along(tr, br, bandBottom);
            band.c[3] = along(tl, bl, bandBottom);
            band.color = item.badge == "DISC" ? GXColor{52, 108, 196, 255} : item.hue;
            band.color.a = 255;
            band.tex = nullptr;
            DrawFace(band, alpha);
            const float labelStart = paper ? kPaperLabelTop : 0.0f;
            const float labelEnd = paper ? kPaperLabelPart : kSpineLabelPart;
            float leftTopX, leftTopY, rightTopX, rightTopY;
            float leftBottomX, leftBottomY, rightBottomX, rightBottomY;
            Project(along(tl, bl, labelStart), leftTopX, leftTopY);
            Project(along(tr, br, labelStart), rightTopX, rightTopY);
            Project(along(tl, bl, labelEnd), leftBottomX, leftBottomY);
            Project(along(tr, br, labelEnd), rightBottomX, rightBottomY);
            // Use the space inside both edges: perspective can put their
            // tops and bottoms at slightly different screen positions.
            const float labelLeft = std::max(leftTopX, leftBottomX);
            const float labelRight = std::min(rightTopX, rightBottomX);
            const float labelTop = std::max(leftTopY, rightTopY);
            const float labelBottom = std::min(leftBottomY, rightBottomY);
            // Not while the box still turns (to or from the focus): its name
            // lay across the next spine's.
            if (p.turn < 0.12f) {
                labels.push_back({i, (labelLeft + labelRight) / 2, labelTop, labelBottom, labelRight - labelLeft, paper});
            }
        }
        if (item.badge == "DISC" && !art && !cover && !skin::discCase.data && FacesEye(faces[1]) && skin::iconDisc.data) {
            // The disc drive has no box art: the Disc drive tile's disc
            // (as on the grid), square in the middle of the front.
            const Face& fr = faces[1];
            const auto at = [&](float u, float v) {
                const V3 t{fr.c[0].x + (fr.c[1].x - fr.c[0].x) * u, fr.c[0].y + (fr.c[1].y - fr.c[0].y) * u,
                           fr.c[0].z + (fr.c[1].z - fr.c[0].z) * u};
                const V3 b{fr.c[3].x + (fr.c[2].x - fr.c[3].x) * u, fr.c[3].y + (fr.c[2].y - fr.c[3].y) * u,
                           fr.c[3].z + (fr.c[2].z - fr.c[3].z) * u};
                return V3{t.x + (b.x - t.x) * v, t.y + (b.y - t.y) * v, t.z + (b.z - t.z) * v};
            };
            const auto len = [](V3 a, V3 b) {
                return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
            };
            const float wide = len(fr.c[0], fr.c[1]), tall = len(fr.c[0], fr.c[3]);
            const float su = 0.6f, sv = tall > 0 ? su * wide / tall : su;
            const float v0 = 0.42f - sv / 2;
            Face disc = fr;
            disc.rimLeft = disc.rimRight = disc.rimTop = disc.rimBottom = 0;
            disc.c[0] = at(0.2f, v0);
            disc.c[1] = at(0.8f, v0);
            disc.c[2] = at(0.8f, v0 + sv);
            disc.c[3] = at(0.2f, v0 + sv);
            // A little in front of the cover, so the depth test keeps it.
            for (V3& c : disc.c) {
                c.x += fr.normal.x * 0.6f;
                c.y += fr.normal.y * 0.6f;
                c.z += fr.normal.z * 0.6f;
            }
            disc.tex = skin::iconDisc.data;
            disc.texW = skin::iconDisc.w;
            disc.texH = skin::iconDisc.h;
            disc.rgba8 = true;
            disc.u0 = disc.v0 = 0;
            disc.u1 = disc.v1 = 1;
            disc.color = {255, 255, 255, 255};
            DrawFace(disc, alpha);
        }
        if (i == focus) {
            DrawFocusRim(faces[1], alpha);
            DrawFocusRim(faces[2], alpha);
        }
        if (i == focus && (art || cover || (item.badge == "DISC" && skin::discCase.data))) {
            DrawSheen(faces[1], swing * settle, alpha);
            if (art) DrawSheen(faces[2], swing * settle, alpha);
        }
        if (x1 > x0) spineRects.push_back({i, x0, y0, x1, y1});
    }
    LoadFlat();

    // The names down the plain spines, read top to bottom as on a Wii case
    // (Nintendo's spines in America and Europe).
    if (static_cast<int>(spineFit.size()) != Count()) spineFit.assign(Count(), {});
    for (const SpineLabel& l : labels) {
        namespace spine = riftwii::wii;
        auto& fit = spineFit[l.index];
        const GridItem& item = (*items)[l.index];
        const std::string& title = item.title;
        const float length = l.y1 - l.y0;
        const float normalLength = kBoxH * (l.paper ? kPaperLabelPart - kPaperLabelTop : kSpineLabelPart);
        const spine::SpineTextLayout layout = spine::FitSpineTextLayout(length, l.width, normalLength, fit.room);
        if (layout.fontSize == 0) continue;
        if (fit.title != title || fit.room != layout.room || fit.fontSize != layout.fontSize) {
            measure->SetFontSize(layout.fontSize);
            fit = {title, Fit(title, layout.room), layout.room, layout.fontSize};
            measure->SetFontSize(spine::kSpineTextSize);
        }
        // On paper, an ink for the strip of the blank cover it shows. On
        // plastic, dark letters on a light case, light ones on a dark case
        // (black, red: Rec. 601 brightness under half).
        const GXColor plastic = CasePlastic(item.id, item.caseColour);
        const int brightness = (plastic.r * 299 + plastic.g * 587 + plastic.b * 114) / 1000;
        const GXColor plasticInk = brightness < 128 ? GXColor{240, 240, 236, 255} : GXColor{40, 40, 48, 255};
        spineText->SetColor(l.paper ? riftwii::wii::MadeUpSpineInk() : plasticInk);
        spineText->SetText(fit.text.c_str());
        spineText->SetFontSize(layout.fontSize);
        spineText->SetAlpha(alpha);
        const float w = static_cast<float>(spineText->GetTextWidth());
        // Fit keeps an ellipsis even when a single character and the dots
        // are too wide. Leave such a tiny label blank rather than overrun.
        if (fit.text.empty() || w > layout.room) continue;
        // Turned a quarter right about the label's own start, at the top:
        // the line runs down and the letters' tops face right, so the
        // text's height lies left of px.
        // The menu font sits low in its line, so a line centred on the
        // spine left its letters about a quarter of the font size toward their
        // foot, the spine's left edge (measured on Dolphin screenshots):
        // move them back to the middle.
        const float lowFont = layout.fontSize * 0.25f;
        const float px = l.x + layout.fontSize / 2.0f + lowFont, py = l.y0 + spine::kSpineTextMargin;
        // The text sits at whole pixels (GuiText) and is turned about a
        // whole pixel, then moved by what is left after the turn: rounded
        // before it, a sliding spine's fraction of a pixel went into the
        // text's place along the spine, and the names bobbed up and down
        // as the row moved.
        const float along = std::max(0.0f, (length - 2 * spine::kSpineTextMargin - w) / 2);
        const int ix = static_cast<int>(std::floor(px)), iy = static_cast<int>(std::floor(py));
        Mtx view, rot, m, mv;
        guMtxIdentity(view);
        guMtxTransApply(view, view, 0.0f, 0.0f, -50.0f);
        guMtxIdentity(m);
        guMtxTransApply(m, m, static_cast<float>(-ix), static_cast<float>(-iy), 0);
        guMtxRotDeg(rot, 'z', 90.0f);
        guMtxConcat(rot, m, m);
        guMtxTransApply(m, m, px, py + along, 0);
        guMtxConcat(view, m, mv);
        GX_LoadPosMtxImm(mv, GX_PNMTX0);
        spineText->SetPosition(ix, iy);
        // Font bearings and pixel snapping can extend a glyph past its
        // measured advance. Keep those last pixels inside the plain spine.
        Menu_Scissor(l.x - l.width / 2 + 1, py, l.width - 2, length - 2 * spine::kSpineTextMargin);
        spineText->Draw();
        GX_SetScissor(0, 0, Menu_XfbWidth(), Menu_EfbHeight());
        GX_LoadPosMtxImm(view, GX_PNMTX0);
    }

    DrawShelfCaption(alpha);
}

// The focused (or pointed at) game's name under the shelf or the ring, and
// under it where the game is, its region, how often it was played.
void GuiGameGrid::DrawShelfCaption(int alpha) {
    const int shown = shelfHover >= 0 ? shelfHover : focus;
    if (shown != captionFor) {
        captionFor = shown;
        measure->SetFontSize(18);
        caption->SetText(shown >= 0 && shown < Count() ? Fit((*items)[shown].title, 560).c_str() : "");
        measure->SetFontSize(13);
    }
    caption->Draw();
    if (shown != infoFor) {
        infoFor = shown;
        captionInfo->SetText(shown >= 0 && shown < Count() ? GameCaptionInfo((*items)[shown]).c_str() : "");
    }
    captionInfo->SetAlpha(alpha);
    captionInfo->Draw();
}

void GuiGameGrid::DrawRing(int alpha) {
    const int n = Count();
    if (n <= 0) return;
    if (static_cast<int>(poses.size()) != n) poses.assign(n, BoxPose{});
    const float elapsedFrames = riftwii::wii::transition::FrameMilliseconds() * (60.0f / 1000.0f);
    shelfClock = std::fmod(shelfClock + elapsedFrames, kSwayCycle);
    if (shelfFlipFor != focus) {
        shelfFlipFor = focus;
        shelfStill = 0;
    } else if (shelfStill < 100000) {
        shelfStill += elapsedFrames;
    }
    // A flick's glide, as on the shelf.
    if (!dragging && glide != 0.0f) {
        glideAccum += riftwii::wii::transition::Coast(glide, 130.0f);
        while (glideAccum >= kDragStep) {
            ShelfStep(-1);
            glideAccum -= kDragStep;
        }
        while (glideAccum <= -kDragStep) {
            ShelfStep(1);
            glideAccum += kDragStep;
        }
        if (std::fabs(glide) < 0.8f) glide = glideAccum = 0.0f;
    }
    // Turn the wheel towards the focus: the short way across the wrap when
    // it goes round (RingWraps), else straight along the row.
    if (!ringPlaced) {
        ringPos = static_cast<float>(focus);
        ringPlaced = true;
    }
    float ahead = focus - ringPos;
    if (RingWraps(n)) {
        while (ahead > n / 2.0f) ahead -= n;
        while (ahead < -n / 2.0f) ahead += n;
    }
    ringPos = riftwii::wii::transition::Follow(ringPos, ringPos + ahead, 75.0f, 0.002f);
    while (ringPos >= n) ringPos -= n;
    while (ringPos < 0) ringPos += n;

    LoadPerspective();
    const std::string backdrop = (*items)[focus].badge == "DISC" ? std::string(kDiscBackdrop) : (*items)[focus].id;
    UpdateBackdrop(backdrop, CoverName((*items)[focus]), shelfStill >= 8);
    DrawBackdrop(alpha);
    LoadFlat();

    const std::vector<RingEntry> placed = RingEntries(n, ringPos);
    const float settle = std::clamp((shelfStill - 40) / 60.0f, 0.0f, 1.0f);
    // The card gives one picture a frame, nearest first. Drawing below
    // only uses these same visible games, so it cannot fetch a hidden row.
    for (const RingEntry& entry : placed) {
        const GridItem& item = (*items)[entry.index];
        riftwii::wii::TileCover3dTexture(CoverName(item), item.id, nullptr);
    }
    LoadPerspective();
    spineRects.clear();
    for (auto it = placed.rbegin(); it != placed.rend(); ++it) {
        const RingEntry& entry = *it;
        const GridItem& item = (*items)[entry.index];
        const float hover = poses[entry.index].hover.Advance(entry.index == shelfHover);
        const float bob = entry.index == focus
            ? 3.0f * (0.5f + 0.5f * std::sin(shelfClock * 0.045f)) * settle : 0.0f;
        const u8 shade = static_cast<u8>(255.0f * (1.0f - 0.035f * std::min(4.0f, std::fabs(entry.distance))));
        const u8 pictureAlpha = static_cast<u8>(alpha);
        GXColor colour = {shade, shade, shade, pictureAlpha};
        // The player's own cover and a mod tile's own art retain their
        // usual priority. Every fallback uses the same turned plane.
        const u8* flat = riftwii::wii::CoverTexture(CoverName(item));
        const u8* texture = riftwii::wii::TileCover3dTexture(CoverName(item), item.id, flat);
        int width = riftwii::kCover3dWidth;
        int height = riftwii::kCover3dHeight;
        bool rgba8 = false;
        bool opaque = false;
        // The disc drive's own 3D case (skin::DiscCase3d), the size of a
        // GameTDB 3D picture. Anything else but a 3D picture is only a
        // front: as tall as the front of a case in a 3D picture, not as
        // the whole picture.
        float size = 1.0f;
        const skin::Tex& discCase3d = item.badge == "DISC" && !texture ? skin::DiscCase3d() : skin::Tex();
        if (discCase3d.data) {
            texture = discCase3d.data;
            width = discCase3d.w;
            height = discCase3d.h;
            rgba8 = true;
        } else if (!texture) {
            size = 0.92f;
            if (!flat) flat = MadeUpCoverFor(item);
            texture = flat;
            width = riftwii::kCoverWidth;
            height = riftwii::kCoverHeight;
            opaque = true;  // tile art's rounded corners do not cut the case
            if (!texture && item.badge == "DISC" && skin::discCase.data) {
                texture = skin::discCase.data;
                width = skin::discCase.w;
                height = skin::discCase.h;
                rgba8 = true;
                opaque = false;
            } else if (!texture) {
                colour.r = static_cast<u8>(item.hue.r * shade / 255);
                colour.g = static_cast<u8>(item.hue.g * shade / 255);
                colour.b = static_cast<u8>(item.hue.b * shade / 255);
            }
        }
        const float aspect = static_cast<float>(width) / height;
        const RingPicture picture = MakeRingPicture(entry.distance, aspect, hover, bob, size);
        DrawRingPart(picture.corners, colour, texture, width, height, rgba8, opaque);
        // Keep both bounds and the actual projected outline. Reverse draw
        // order in ShelfHit gives the overlapping, nearer picture priority.
        SpineRect hit = {entry.index, picture.left, picture.top, picture.right, picture.bottom};
        hit.quad = true;
        for (int corner = 0; corner < 4; ++corner)
            Project(picture.corners[corner], hit.cornerX[corner], hit.cornerY[corner]);
        spineRects.push_back(hit);
    }
    LoadFlat();
    caption->SetPosition(0, kRingCaptionY);
    captionInfo->SetPosition(0, kRingCaptionY + 24);
    DrawShelfCaption(alpha);
}

bool GuiGameGrid::ShelfFlightFrom(int index, ShelfFlight& out) const {
    // The ring's pictures are not boxes: a game opens with the usual zoom.
    if (ring) return false;
    if (!shelf || index < 0 || index >= Count() || index >= static_cast<int>(poses.size()) || !poses[index].placed)
        return false;
    // The disc drive's box is a plain one, and its page shows the disc's
    // game: it zooms instead.
    if ((*items)[index].badge == "DISC") return false;
    const BoxPose& p = poses[index];
    out.id = (*items)[index].id;
    out.coverName = CoverName((*items)[index]);
    out.hue = (*items)[index].hue;
    out.caseColour = (*items)[index].caseColour;
    out.x = p.x;
    out.z = p.z;
    out.turn = p.turn;
    out.lift = p.lift;
    return true;
}

ShelfFlight ShelfFocusedPose(const std::string& id, GXColor hue, GXColor caseColour) {
    ShelfFlight f;
    f.id = id;
    f.hue = hue;
    f.caseColour = caseColour;
    f.x = 320.0f;
    f.z = kPullZ;
    f.turn = static_cast<float>(M_PI) / 2;
    return f;
}

void DrawShelfFlight(const ShelfFlight& from, float toX, float toY, float toW, float toH, float e, int alpha,
                     bool reverse) {
    // Where the box's front, facing you, lands on (toX, toY, toW x toH):
    // as tall as that on screen at its depth, its middle on the spot's.
    const float k = toH / kBoxH;
    const float zFront = kEye - kEye / k;
    ShelfFlight to = from;
    to.turn = static_cast<float>(M_PI) / 2;
    to.z = zFront - kBoxT / 2;
    to.x = 320.0f + (toX + toW / 2 - 320.0f) / k;
    to.lift = kShelfY - kBoxH / 2 - (240.0f + (toY + toH / 2 - 240.0f) / k);
    const ShelfFlight& a = reverse ? to : from;
    const ShelfFlight& b = reverse ? from : to;
    // An arc: up and back out of the shelf, then down onto the spot.
    const float arc = std::sin(e * static_cast<float>(M_PI)) * 40.0f;
    const Box box = MakeBox(a.x + (b.x - a.x) * e, a.z + (b.z - a.z) * e, a.turn + (b.turn - a.turn) * e,
                            a.lift + (b.lift - a.lift) * e + arc);
    // As the shelf drew it: by the tile's cover name, the player's own cover
    // (#384) or a mod tile's own (#385) before the game's box, then the
    // made-up cover its tile showed, if it has one.
    const std::string& coverName = from.coverName.empty() ? from.id : from.coverName;
    const u8* front = riftwii::wii::CoverTexture(coverName);
    const u8* art = riftwii::wii::TileBoxTexture(coverName, from.id, front);
    const u8* cover = art ? nullptr : front;
    if (!art && !cover) cover = riftwii::wii::MadeUpCoverMade(coverName);
    Face faces[5];
    BoxFaces(from.id, box, art, cover, from.hue, from.caseColour, faces);
    LoadPerspective();
    // Back to front by distance from the eye: the faces of one box.
    int order[5] = {0, 1, 2, 3, 4};
    const auto depth = [&](int i) {
        const Face& f = faces[i];
        return (f.c[0].z + f.c[2].z) / 2;
    };
    std::sort(order, order + 5, [&](int x, int y) { return depth(x) < depth(y); });
    for (const int i : order)
        if (FacesEye(faces[i])) DrawFace(faces[i], alpha);
    LoadFlat();
}

void SetShelfFlying(const std::string& id) { g_flying = id; }

namespace {

// A real disc is 120 mm across in a case 190 mm tall.
constexpr float kDiscRadius = kBoxH * 60.0f / 190.0f;
// Out all the way, the disc's middle stands this far past the open edge,
// in disc radii: most of it out, its last part still in the case.
constexpr float kDiscOutReach = 0.82f;

// Where the disc's middle is along the case (z), `out` of the way out:
// from a radius inside the open edge (its rim just touching it, none of it
// out) to kDiscOutReach radii past it.
float DiscMiddle(float out) { return -kBoxW / 2 + kDiscRadius - out * (1.0f + kDiscOutReach) * kDiscRadius; }

// A point of the inspected box from the box's own frame: x across its
// thickness (+x the front cover), y down, z from the open edge (-z) to
// the spine (+z), all in the shelf's box units around the box's middle.
struct InspectFrame {
    float cx, cy, cz, k;
    float cosYaw, sinYaw, cosPitch, sinPitch;
    V3 Place(float lx, float ly, float lz) const {
        // Facing you (yaw 0): the front (+x) towards the eye (+z), the
        // spine (+z) on your left (-x), as a case held up in front of you.
        const float x0 = -lz, y0 = ly, z0 = lx;
        // Turned about the upright axis: positive yaw swings the front to
        // your right.
        const float x1 = x0 * cosYaw + z0 * sinYaw;
        const float z1 = -x0 * sinYaw + z0 * cosYaw;
        // Tipped about the across axis: positive pitch brings the top
        // (-y) towards you.
        const float y2 = y0 * cosPitch + z1 * sinPitch;
        const float z2 = -y0 * sinPitch + z1 * cosPitch;
        return {cx + x1 * k, cy + y2 * k, cz + z2 * k};
    }
};

// The disc's outline: this many points round it. Enough for a smooth
// edge at the close-up's size (a disc some 200 pixels across).
constexpr int kDiscPoints = 40;

// The part of the disc outside the case, flat in the case's middle plane
// (x = 0): its round outline cut where it meets the open edge (the rest is
// inside, hidden by the case), each point with its place in the picture,
// turned by `turn` so the picture spins while the outline stays put. A
// round shape rather than a square: a turned square's corners reached past
// the picture's own circle and smeared its edge pixels outwards. Returns
// the number of points, 0 when none of it is out.
int DiscOutside(const InspectFrame& frame, float out, float turn, V3 (&points)[kDiscPoints + 2],
                float (&u)[kDiscPoints + 2], float (&v)[kDiscPoints + 2]) {
    const float r = kDiscRadius;
    const float middle = DiscMiddle(out);
    const float edge = -kBoxW / 2;                               // the open edge
    if (middle - r >= edge - 0.5f) return 0;
    // The outline in the disc's own frame (along z, along y), then cut by
    // the edge: points inside the case are dropped, and where the outline
    // crosses the edge a point goes on the edge.
    float zs[kDiscPoints + 2], ys[kDiscPoints + 2];
    int count = 0;
    const auto inside = [&](float z) { return z <= edge; };
    for (int i = 0; i < kDiscPoints; ++i) {
        const float a0 = 6.2831853f * i / kDiscPoints, a1 = 6.2831853f * (i + 1) / kDiscPoints;
        const float z0 = middle + r * std::cos(a0), y0 = r * std::sin(a0);
        const float z1 = middle + r * std::cos(a1), y1 = r * std::sin(a1);
        if (inside(z0)) {
            zs[count] = z0;
            ys[count] = y0;
            ++count;
        }
        if (inside(z0) != inside(z1) && count < kDiscPoints + 2) {
            const float t = (edge - z0) / (z1 - z0);
            zs[count] = edge;
            ys[count] = y0 + (y1 - y0) * t;
            ++count;
        }
    }
    if (count < 3) return 0;
    const float c = std::cos(turn), s = std::sin(turn);
    for (int i = 0; i < count; ++i) {
        points[i] = frame.Place(0.0f, ys[i], zs[i]);
        // The point in the disc's own frame (its middle 0, its edge 1),
        // turned back by the spin: the picture turns, not the outline.
        const float dx = (middle - zs[i]) / r, dy = ys[i] / r;
        const float tx = dx * c + dy * s, ty = -dx * s + dy * c;
        u[i] = 0.5f + 0.5f * tx;
        v[i] = 0.5f + 0.5f * ty;
    }
    return count;
}

void DrawInspectDisc(const BoxInspectPose& pose, const InspectFrame& frame, int alpha) {
    V3 points[kDiscPoints + 2];
    float u[kDiscPoints + 2], v[kDiscPoints + 2];
    if (!pose.disc || pose.discOut <= 0.0f) return;
    const int count = DiscOutside(frame, pose.discOut, pose.discTurn, points, u, v);
    if (count == 0) return;
    // The disc's picture, blended: its edge is soft.
    const int side = std::max(pose.discW, pose.discH);
    GXTexObj obj;
    GX_InitTexObj(&obj, const_cast<u8*>(pose.disc), static_cast<u16>(pose.discW), static_cast<u16>(pose.discH),
                  GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_LoadTexObj(&obj, GX_TEXMAP0);
    // Its label faces the front cover, as in a real case. From the back's
    // side you see the disc's underside instead: plain silver in the
    // picture's shape (its edge and middle hole).
    const V3 middle = frame.Place(0.0f, 0.0f, 0.0f), labelSide = Sub(frame.Place(1.0f, 0.0f, 0.0f), middle);
    const bool underside = Dot(labelSide, Sub(V3{320.0f, 240.0f, kEye}, middle)) < 0.0f;
    if (underside) {
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
        GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    } else {
        GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    }
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    // A square picture in a texture rounded up to whole tiles: its own
    // part only.
    const float su = static_cast<float>(side) / pose.discW, sv = static_cast<float>(side) / pose.discH;
    const u8 a = static_cast<u8>(alpha);
    // A fan from the first point: the outline is convex, cut or whole.
    GX_Begin(GX_TRIANGLEFAN, GX_VTXFMT0, static_cast<u16>(count));
    for (int i = 0; i < count; ++i) {
        GX_Position3f32(points[i].x, points[i].y, points[i].z);
        if (underside) {
            GX_Color4u8(150, 152, 164, a);
        } else {
            GX_Color4u8(255, 255, 255, a);
        }
        GX_TexCoord2f32(u[i] * su, v[i] * sv);
    }
    GX_End();
}

}  // namespace

float BoxInspectDiscShift(float yaw, float height, float discOut) {
    // How far the disc reaches past the open edge (its rim, DiscMiddle's
    // radius further out); half of that is the room each side.
    const float pastEdge = std::max(0.0f, -kBoxW / 2 - (DiscMiddle(discOut) - kDiscRadius)) * height / kBoxH;
    return std::cos(yaw) * pastEdge / 2.0f;
}

void DrawBoxInspect(const BoxInspectPose& pose, int alpha) {
    InspectFrame frame;
    frame.k = pose.height / kBoxH;
    frame.cx = pose.cx;
    frame.cy = pose.cy;
    // The front facing you stands on the 2D view's plane, so the box
    // starts exactly over the page's flat one.
    frame.cz = -frame.k * kBoxT / 2;
    frame.cosYaw = std::cos(pose.yaw);
    frame.sinYaw = std::sin(pose.yaw);
    frame.cosPitch = std::cos(pose.pitch);
    frame.sinPitch = std::sin(pose.pitch);
    // The corners by the shelf's bits (1: front side, 2: bottom, 4: spine).
    Box box;
    for (int i = 0; i < 8; ++i) {
        const float lx = (i & 1) ? kBoxT / 2 : -kBoxT / 2;
        const float ly = (i & 2) ? kBoxH / 2 : -kBoxH / 2;
        const float lz = (i & 4) ? kBoxW / 2 : -kBoxW / 2;
        box.p[i] = frame.Place(lx, ly, lz);
    }
    box.centre = frame.Place(0.0f, 0.0f, 0.0f);
    // The art as the page and the shelf pick it.
    const std::string& coverName = pose.coverName.empty() ? pose.id : pose.coverName;
    const u8* front = riftwii::wii::CoverTexture(coverName);
    const u8* art = riftwii::wii::TileBoxTexture(coverName, pose.id, front);
    const u8* cover = art ? nullptr : front;
    if (!art && !cover) cover = riftwii::wii::MadeUpCoverMade(coverName);
    Face faces[6];
    Face five[5];
    BoxFaces(pose.id, box, art, cover, pose.hue, pose.caseColour, five);
    for (int i = 0; i < 5; ++i) faces[i] = five[i];
    // Tipped, the bottom shows too: the case's plastic, as its top.
    Face& bottom = faces[5];
    bottom = five[3];
    bottom.c[0] = box.p[2];
    bottom.c[1] = box.p[6];
    bottom.c[2] = box.p[7];
    bottom.c[3] = box.p[3];
    bottom.normal = Normal(box, box.p[2], box.p[7]);
    LoadPerspective();
    // The disc comes out of the open edge (face 4): seen from that side it
    // is in front of the case, else behind it, where the case hides the
    // part next to it.
    const bool discInFront = FacesEye(faces[4]);
    if (!discInFront) DrawInspectDisc(pose, frame, alpha);
    int order[6] = {0, 1, 2, 3, 4, 5};
    const auto depth = [&](int i) {
        const Face& f = faces[i];
        return (f.c[0].z + f.c[2].z) / 2;
    };
    std::sort(order, order + 6, [&](int x, int y) { return depth(x) < depth(y); });
    for (const int i : order)
        if (FacesEye(faces[i])) DrawFace(faces[i], alpha);
    if (discInFront) DrawInspectDisc(pose, frame, alpha);
    LoadFlat();
}

void DrawMadeUpBoxBack(const u8* cover, GXColor hue, float x, float y, float w, float h, int alpha) {
    // At z = 0 the shelf's view puts a point where the 2D view does.
    Face f;
    f.c[0] = {x, y, 0.0f};
    f.c[1] = {x + w, y, 0.0f};
    f.c[2] = {x + w, y + h, 0.0f};
    f.c[3] = {x, y + h, 0.0f};
    f.normal = {0.0f, 0.0f, 1.0f};
    f.madeUpBack = true;
    f.art = cover;
    f.accent = {hue.r, hue.g, hue.b, 255};
    const u8 a = static_cast<u8>(alpha);
    LoadPerspective();
    // Its paper, unshaded: it faces you, flat.
    Quad(f.c, GXColor{244, 244, 242, a}, f.fade, nullptr, 0, 0, 0, 1, 0, 1, false, false);
    DrawMadeUpBack(f, 1.0f, a);
    LoadFlat();
}

void GuiGameGrid::UpdateShelf(GuiTrigger* t) {
    // Digital L/R clicks take the same one-box step in Update, shared
    // with the grid's letter-jump and screenshot-chord handling.
    // + and -: one box at a time (a grid's page means nothing on the
    // shelf: it skipped 12 boxes), and held, they keep going.
    // Timed in milliseconds, not frames: counted in frames, the shelf
    // scrolled slower whenever a frame was dropped.
    if (t->chan >= 0 && t->chan < 4) {
        constexpr float kRepeatAfterMs = 400.0f;        // 24 frames at 60 Hz, as before
        constexpr float kRepeatEveryMs = 1000.0f / 12;  // 5 frames
        const int step = HeldStep(t);
        float& held = shelfStepHeldMs[t->chan];
        if (step == 0) {
            held = 0.0f;
        } else {
            if (PressedPage(t, step)) {
                held = 0.0f;
                ShelfStep(step);
            } else {
                // One step when a repeat fell due this frame. A frame is
                // capped at 50 ms (menumotion::frame_ms), under the 83 ms
                // between repeats, so it can never owe two.
                const float before = held;
                held += riftwii::wii::transition::FrameMilliseconds();
                const auto repeats = [&](float ms) {
                    return ms < kRepeatAfterMs ? 0 : 1 + static_cast<int>((ms - kRepeatAfterMs) / kRepeatEveryMs);
                };
                if (repeats(held) > repeats(before)) ShelfStep(step);
            }
            return;
        }
    }
    // Up or Down: the focused box turns round (not again until it has).
    // Without GameTDB's full scan its back is made up (DrawMadeUpBack).
    if (!ring && (t->Up() || t->Down()) && shelfStill > 15) {
        shelfFlip = !shelfFlip;
        shelfStill = 0;
        soundOver->Play();
    }
    if (t->wpad && t->wpad->ir.valid) {
        const float x = t->wpad->ir.x;
        const int hit = ShelfHit(static_cast<int>(x), static_cast<int>(t->wpad->ir.y));
        if (!dragging) {
            if (hit != shelfHover && hit >= 0) soundOver->Play();
            shelfHover = hit;
        }
        const u32 a = WPAD_BUTTON_A;
        if (dragArmed && t->chan != dragChan) {
            // Another controller's pointer while one drags: only hovers.
        } else if (t->wpad->btns_d & a) {
            // A goes down: a click, unless the pointer moves off with it held.
            dragArmed = true;
            dragging = false;
            dragPress = hit;
            dragChan = t->chan;
            dragStartX = dragLastX = x;
            dragAccum = dragSpeed = 0.0f;
            glide = glideAccum = 0.0f;
        } else if (dragArmed && (t->wpad->btns_h & a)) {
            const float dx = x - dragLastX;
            dragLastX = x;
            if (!dragging && std::fabs(x - dragStartX) > 16.0f) {
                dragging = true;
                shelfHover = -1;
                dragAccum = x - dragStartX;
            } else if (dragging) {
                dragAccum += dx;
            }
            if (dragging) {
                const float frameMs = riftwii::wii::transition::FrameMilliseconds();
                if (frameMs > 0.0f) {
                    const float velocity = dx * (1000.0f / 60.0f) / frameMs;
                    dragSpeed = riftwii::wii::transition::Follow(dragSpeed, velocity, 24.0f);
                }
                // Dragged right: the shelf moves right, the focus left.
                while (dragAccum >= kDragStep) {
                    ShelfStep(-1);
                    dragAccum -= kDragStep;
                }
                while (dragAccum <= -kDragStep) {
                    ShelfStep(1);
                    dragAccum += kDragStep;
                }
            }
        } else if (dragArmed) {
            dragArmed = false;
            if (dragging) {
                dragging = false;
                glide = std::clamp(dragSpeed, -24.0f, 24.0f);
                glideAccum = dragAccum;
            } else if (dragPress >= 0) {
                if (dragPress == focus) {
                    clicked = focus;
                    riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Tile);
                } else {
                    // A box on the shelf is pulled out first; A again opens it.
                    focus = dragPress;
                    page = focus / kPerPage;
                    shelfHover = -1;
                    riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Tile);
                }
            }
        } else if (PressedA(t) && hit >= 0) {
            // A Classic Controller's or a GameCube controller's A while pointing.
            if (hit == focus) {
                clicked = focus;
                riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Tile);
            } else {
                focus = hit;
                page = focus / kPerPage;
                shelfHover = -1;
                riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Tile);
            }
        }
        return;
    }
    // The dragging controller's pointer left the screen: the drag ends there.
    if (dragArmed && t->chan == dragChan) {
        dragArmed = false;
        if (dragging) {
            dragging = false;
            glide = std::clamp(dragSpeed, -24.0f, 24.0f);
            glideAccum = dragAccum;
        }
    }
    if (AnyPointer()) return;
    shelfHover = -1;
    const bool right = t->Right(), left = !right && t->Left();
    if (right || left) {
        // Steps close together (a direction held): two, then three at a time.
        const u64 now = gettime();
        shelfStreak = shelfLastStep != 0 && diff_msec(shelfLastStep, now) < 300 ? shelfStreak + 1 : 0;
        shelfLastStep = now;
        ShelfStep((right ? 1 : -1) * (shelfStreak > 12 ? 3 : shelfStreak > 5 ? 2 : 1));
    }
    if (PressedA(t)) {
        clicked = focus;
        riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Tile);
    }
}

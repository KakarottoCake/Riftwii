// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gui_gamegrid.hpp"
#include "loadersettings.hpp"
#include "transition.hpp"
#include "gui_motion.hpp"

#include <ogc/lwp_watchdog.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "bannerplay.hpp"
#include "boxart.hpp"
#include "covers.hpp"
#include "madecover.hpp"
#include "menutheme.hpp"
#include "riftwii/coverart.hpp"
#include "riftwii/emulatorart.hpp"
#include "riftwii/titles.hpp"
#include "riftwii/skinpaint.hpp"
#include "skin.hpp"
#include "usbinput.hpp"
#include "wiimenusounds.hpp"
#include "wiidrc.h"

namespace skin = riftwii::wii::skin;

riftwii::PlayerActed GuiGameGrid::acted;

const u8* MadeUpCoverFor(const GridItem& item, int textBottom) {
    if (item.badge == "DISC") return nullptr;
    // Apps and emulator games have internal picture keys, not IDs to print.
    const bool app = item.key.compare(0, 4, "app:") == 0;
    const std::string id = app || riftwii::emulator_cover_id(item.id) ? std::string() : item.id;
    return riftwii::wii::MadeUpCover(CoverName(item), item.title, id, textBottom);
}

namespace {

// Whether this controller's input of the frame is the player acting: any
// button newly pressed (Wii Remote with its expansions, Classic, GameCube,
// Wii U Pro/GamePad) or a stick crossing the dead zone libwiigui uses (not
// resting past it: a worn pad). The pointer moving is not input here. Read
// at the input, not from the focus, which the menu moves itself and the
// pointer's hover moves too. One edge detector per controller channel.
bool PlayerActedThisFrame(GuiTrigger* t) {
    static riftwii::StickEdge sticks[5];
    std::uint32_t pressed = t->pad.btns_d | t->wiidrcdata.btns_d;
    if (t->wpad) pressed |= t->wpad->btns_d;
    const bool outside = std::abs(static_cast<int>(t->pad.stickX)) > PADCAL || std::abs(static_cast<int>(t->pad.stickY)) > PADCAL ||
        std::abs(static_cast<int>(t->WPAD_StickX(0))) > PADCAL || std::abs(static_cast<int>(t->WPAD_StickY(0))) > PADCAL ||
        std::abs(static_cast<int>(t->wiidrcdata.stickX)) > WIIDRCCAL || std::abs(static_cast<int>(t->wiidrcdata.stickY)) > WIIDRCCAL;
    const int channel = t->chan >= 0 && t->chan < 4 ? t->chan : 4;
    return riftwii::counts_as_player_action(pressed, sticks[channel].crossed(outside));
}

constexpr int kTitleSize = 15;       // names: the tile's two lines
constexpr int kCoverTitleSize = 13;  // covers: a tile without a cover
constexpr int kCoverBadgeSize = 12;  // covers: readable TV-sized source/mods badges
constexpr int kCaptionSize = 18;     // channels and shelf: the lit game's name
constexpr int kCoverCaptionSize = 19;  // covers: title inside the focused game card
constexpr int kCoverInfoSize = 13;     // covers: metadata line inside the focused game card
constexpr int kCaptionY = 266;
constexpr int kCaptionBandHeight = 26;  // the 18-unit font's ascender and descender together
constexpr int kShelfCaptionY = 276;  // under the shelf (wii/menu/gui_shelf.cpp)
constexpr int kTextLeft = 11;
constexpr int kCoverTextLeft = 6;
// Everything on Home stays inside a TV's overscan: 5% of the screen in from
// each edge (x 32 to 608, y 24 to 456 on a 4:3 menu), which the Wii U and
// many TVs crop. The page arrows (36 across in a 48 canvas, drawn 2 to the
// left) end at those edges.
constexpr int kArrowLeftX = 26, kArrowRightX = 570;
// The tiles between the arrows: covers sized generously for both 4:3
// (76 x 106, filling the safe width between the arrows) and widescreen
// (86 x 120, leaving clean room above and below for the focused game card);
// names and channels 92% as wide, as wide again as a widescreen menu is.
constexpr float kCoverScale4x3 = 0.95f, kCoverScaleWide = 1.075f;
constexpr float kTileNarrow = 0.92f;

// How much wider than 640 the menu is (1 on a 4:3 menu).
float WideFactor() {
    if (!skin::WideMenu()) return 1.0f;
    f32 safeX, safeW;
    Menu_SafeArea(&safeX, &safeW);
    return safeW > 640.0f ? safeW / 640.0f : 1.0f;
}

// The frame's pixels per menu unit across at the full screen size (a
// widescreen menu fits 4/3 as many units into the same pixels).
float PixelsPerUnitX() { return skin::WideMenu() ? 0.75f : 1.0f; }

// `u` (menu units across, or down) moved onto the nearest edge between
// two of the frame's pixels, as the display scale puts it.
float SnapX(float u) {
    const float k = 320.0f / (320.0f - Menu_ScreenToMenuX(0.0f));  // pixels per unit
    return 320.0f + std::round((u - 320.0f) * k) / k;
}
float SnapY(float u) {
    const float k = 240.0f / (240.0f - Menu_ScreenToMenuY(0.0f)) * Menu_EfbHeight() / 480.0f;
    return 240.0f + std::round((u - 240.0f) * k) / k;
}

// A channel's icon is 128 x 96 and drawn one texel to a pixel, as the Wii
// Menu does: shrunk into a smaller tile (it was 84%) every pixel of the
// game's art was resampled and the icons looked fuzzy. The channel shows
// it 128 x 88, a few lines cut at its top and bottom (the Wii Menu's
// shape); 12 apart, so the page arrows sit over the outer columns' edges.
constexpr float kIconPixelsW = 128.0f, kIconPixelsH = 96.0f;
constexpr int kChannelPixelsH = 88, kChannelGapPixelsX = 12, kChannelGapY = 10;
// As the other views' tiles; the search button moves to the bar
// (rift_menu.cpp), the fourth column reaching the corner it had.
constexpr int kChannelTop = 36;
// Roomy spacing (grid_spacing = roomy): a tester found the grid cramped
// beside the Wii Menu, which leaves wider gaps at the sides. The channels
// are 7/8 the size (112 x 77, the icons scaled with them, so no longer
// one texel to a pixel) and 16 apart, which leaves about 70 pixels at each
// side on a 4:3 menu and keeps the page arrows (x 26 to 62 and 570 to 606)
// clear of the tiles, even lit; the grid stays centred down the screen.
constexpr float kRoomyIconScale = 0.875f;
constexpr int kRoomyChannelGapPixelsX = 16, kRoomyChannelGapY = 14, kRoomyChannelTop = 42;

// Names: 4x3 wide tiles. Covers: 6x2 at the stored cover size, the name
// line under them. Both between the arrows.
constexpr int kNameCols = 4;
constexpr int kCoverCols = 6;

// A turned page slides in from this far to the side, easing in.
constexpr float kSlideFrom = 150.0f;
// Channels and Covers with page_peek on: the neighbouring pages' tiles at this much
// of their alpha, more while the pointer is on them (that page's arrow).
constexpr float kPeekDim = 0.5f, kPeekLit = 0.8f;

bool PressedPage(GuiTrigger* t, int delta) {
    const u32 wpad = delta < 0 ? (WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS) : (WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS);
    const u32 drc = delta < 0 ? WIIDRC_BUTTON_MINUS : WIIDRC_BUTTON_PLUS;
    return (t->wpad && (t->wpad->btns_d & wpad)) || (t->wiidrcdata.btns_d & drc);
}

bool AnyPointer() {
    for (int i = 0; i < 4; i++)
        if (userInput[i].wpad && userInput[i].wpad->ir.valid) return true;
    return false;
}

bool PressedA(GuiTrigger* t) {
    return (t->wpad && (t->wpad->btns_d & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A))) || (t->pad.btns_d & PAD_BUTTON_A) ||
           (t->wiidrcdata.btns_d & WIIDRC_BUTTON_A);
}

bool HeldA(GuiTrigger* t) {
    return (t->wpad && (t->wpad->btns_h & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A))) || (t->pad.btns_h & PAD_BUTTON_A) ||
           (t->wiidrcdata.btns_h & WIIDRC_BUTTON_A);
}

// B as the grid's letters take it: L on a GameCube controller, whose B
// has no place beside A for holding both.
bool HeldLetterB(GuiTrigger* t) {
    return (t->wpad && (t->wpad->btns_h & (WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B))) || (t->pad.btns_h & PAD_TRIGGER_L) ||
           (t->wiidrcdata.btns_h & WIIDRC_BUTTON_B);
}

bool PressedB(GuiTrigger* t) {
    return (t->wpad && (t->wpad->btns_d & (WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B))) || (t->pad.btns_d & PAD_BUTTON_B) ||
           (t->wiidrcdata.btns_d & WIIDRC_BUTTON_B);
}

// Home's search button answers a GameCube controller's B and a Classic
// Controller's ZL (rift_menu.cpp): while a game is carried, by the pointer
// or the D-pad, from any controller, or a cover is up close (and on the
// press that starts either), they don't reach it (#382).
void KeepFromSearch(GuiTrigger* t) {
    t->pad.btns_d &= ~PAD_BUTTON_B;
    if (t->wpad) t->wpad->btns_d &= ~WPAD_CLASSIC_BUTTON_ZL;
}

// The cover zoom (GuiGameGrid::CoverZoomed): the cover comes up this tall,
// in the middle of the screen and inside a TV's overscan (y 64 to 416),
// in this long each way, over Home dimmed this much.
constexpr float kZoomHeight = 352.0f;
constexpr float kZoomMs = 260.0f;
constexpr int kZoomDim = 175;

// What the zoom shows: the front of the game's shelf box when one is kept
// (128 x 176, sharper made large), else its cover (80 x 112). A box the
// shelf has turned round (Up or Down) shows its back instead: the box's
// own, or one made up from the cover as the shelf makes it up.
struct ZoomArt {
    const u8* data = nullptr;
    int texW = 0, texH = 0;
    float u0 = 0.0f, u1 = 1.0f;
    float aspect = 1.0f;  // width over height of the part drawn
    bool madeUpBack = false;  // `data` is the cover to make the back up from
};

ZoomArt ZoomArtFor(const std::string& id, const std::string& cover_name, bool back) {
    ZoomArt art;
    if (id.empty()) return art;
    // The player's own cover (#384) comes before GameTDB's full box; a mod
    // tile's own box, then its own cover (#385), before the game's box.
    const u8* front = riftwii::wii::CoverTexture(cover_name);
    if (const u8* box = riftwii::wii::TileBoxTexture(cover_name, id, front)) {
        const int from = riftwii::kBoxSpineWidth + (back ? riftwii::kBoxFrontWidth : 0);
        const int width = back ? riftwii::kBoxBackWidth : riftwii::kBoxFrontWidth;
        art.data = box;
        art.texW = riftwii::kBoxWidth;
        art.texH = riftwii::kBoxHeight;
        art.u0 = static_cast<float>(from) / riftwii::kBoxWidth;
        art.u1 = static_cast<float>(from + width) / riftwii::kBoxWidth;
        art.aspect = static_cast<float>(width) / riftwii::kBoxHeight;
    } else if (const u8* cover = riftwii::wii::CoverTexture(cover_name)) {
        art.data = cover;
        art.texW = riftwii::kCoverWidth;
        art.texH = riftwii::kCoverHeight;
        art.aspect = static_cast<float>(riftwii::kCoverWidth) / riftwii::kCoverHeight;
        art.madeUpBack = back;
    }
    return art;
}

// A game picked up is drawn this much larger, over the others.
constexpr float kCarryScale = 1.12f;
// The pointer waits this many frames at a side before the page turns
// (half a second), and this many more for each page after.
constexpr int kEdgeTurnFrames = 30, kEdgeRepeatFrames = 45;

GuiText* MakeText(GuiElement* parent, int size, GXColor color) {
    GuiText* t = new GuiText(nullptr, size, color);
    t->SetParent(parent);
    t->SetAlignment(ALIGN_H::LEFT, ALIGN_V::TOP);
    return t;
}

// A cut at byte `n` moved back to the start of a UTF-8 character, so a
// name is never split inside one.
std::size_t CharBoundary(const std::string& s, std::size_t n) {
    while (n > 0 && n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return n;
}

// A GameCube game's badge in the GameCube's indigo, so it stands out
// among the Wii games; the theme's badge colour for the rest.
GXColor BadgeColor(const GridItem& item) {
    if (item.badge == "GC") return GXColor{92, 76, 178, 255};
    return skin::kBadge;
}

// The tiny labels' text on `background`: near-black on a light one, white
// on a dark one, whatever the theme makes them (Midnight's pale accent
// left MODS white on pale blue, almost unreadable on a TV).
GXColor ReadableOn(GXColor background) {
    // Whichever of the two stands out more from the badge, by the contrast
    // of their relative luminances (mid tones too, where a plain brightness
    // cut-off gave white on a badge dark text reads better on).
    const auto linear = [](std::uint8_t channel) {
        const float c = channel / 255.0f;
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    const auto luminance = [&](GXColor c) {
        return 0.2126f * linear(c.r) + 0.7152f * linear(c.g) + 0.0722f * linear(c.b);
    };
    const GXColor dark{24, 28, 36, 255};
    const GXColor white{255, 255, 255, 255};
    const float back = luminance(background);
    const float withWhite = (1.0f + 0.05f) / (back + 0.05f);
    const float withDark = (back + 0.05f) / (luminance(dark) + 0.05f);
    return withDark > withWhite ? dark : white;
}

// A tiny label (WII, GC, SD, MODS), drawn twice a pixel apart: at 10
// pixels the single-pixel strokes of I, l and T blurred into grey on a TV.
// Its box is a pixel wider to match (kTinyBold).
constexpr int kTinyBold = 1;
void DrawTinyLabel(GuiText* text, int x, int y) {
    text->SetPosition(x, y);
    text->Draw();
    text->SetPosition(x + kTinyBold, y);
    text->Draw();
}

}  // namespace

GuiGameGrid::GuiGameGrid(int homeBarTop) : homeBarTop(homeBarTop) {
    width = screenwidth;
    height = screenheight;
    selectable = true;
    for (Slot* set : {slots, leaving}) {
        for (int i = 0; i < kPerPage; ++i) {
            Slot& s = set[i];
            for (GuiText*& line : s.lines) line = MakeText(this, kTitleSize, skin::kInk);
            // The softer ink, not the dim one: through a composite cable
            // the ID came to about 2:1.
            s.id = MakeText(this, 11, skin::kInkSoft);
            s.badge = MakeText(this, 10, skin::kInkSoft);
            s.mods = MakeText(this, 10, skin::kTextOnAccent);
        }
    }
    measure = new GuiText(nullptr, kTitleSize, skin::kInk);
    caption = new GuiText(nullptr, kCaptionSize, skin::kInk);
    caption->SetParent(this);
    caption->SetAlignment(ALIGN_H::CENTRE, ALIGN_V::TOP);
    caption->SetPosition(0, kCaptionY);
    captionInfo = new GuiText(nullptr, 14, skin::kInkSoft);
    captionInfo->SetParent(this);
    captionInfo->SetAlignment(ALIGN_H::CENTRE, ALIGN_V::TOP);
    captionInfo->SetPosition(0, kShelfCaptionY + 24);
    spineText = new GuiText(nullptr, 13, GXColor{40, 40, 48, 255});
    spineText->SetAlignment(ALIGN_H::LEFT, ALIGN_V::TOP);
    soundOver = new GuiSound(button_over_pcm, button_over_pcm_size, SOUND::PCM);
    soundClick = new GuiSound(button_click_pcm, button_click_pcm_size, SOUND::PCM);
    for (int& item : shownItem) item = -1;
}

GuiGameGrid::~GuiGameGrid() {
    for (Slot* set : {slots, leaving}) {
        for (int i = 0; i < kPerPage; ++i) {
            for (GuiText* line : set[i].lines) delete line;
            delete set[i].id;
            delete set[i].badge;
            delete set[i].mods;
        }
    }
    delete measure;
    delete caption;
    delete letterText;
    delete captionInfo;
    delete spineText;
    delete soundOver;
    delete soundClick;
}

// Channels on a widescreen menu: the Wii Menu stretches its 4:3 menu
// across a 16:9 screen, its channels with it; so does the grid (its
// tiles, their pictures and icons, the page arrows), about the middle;
// the icons' logos keep their shape.
float GuiGameGrid::Stretch() const {
    if (covers || shelf) return 1.0f;
    // Names and channels alike: across a widescreen menu's width.
    return kTileNarrow * WideFactor();
}

float GuiGameGrid::CoverScale() const {
    return WideFactor() > 1.0f ? kCoverScaleWide : kCoverScale4x3;
}

const GuiGameGrid::Geometry& GuiGameGrid::Geo() const {
    // The top row leaves room above it for the grown ring and its shadow.
    // 120 x 84, the Wii Menu's channel shape (about 1.43 to 1 on a 4:3
    // menu).
    static const Geometry names = {kNameCols, 120, 84, 61, 36, 13, 12};  // channels: channelGeo
    // Roomy: 9/10 the size and 18 apart, about 77 at each side, the rows
    // centred where the normal ones are.
    static const Geometry roomyNames = {kNameCols, 108, 76, 77, 40, 18, 14};
    if (covers) {
        // Six across centred between the page arrows, with clean margins
        // from top overscan (y 24) and room below row 2 for the focused
        // game card. 4:3: 76 x 106 (x 72..568, y 46..272); 16:9: 86 x 120
        // (x 17..623, y 34..286).
        const float k = CoverScale();
        const bool wide = k > 1.0f;
        const int w = static_cast<int>(riftwii::kCoverWidth * k + 0.5f);
        const int h = static_cast<int>(riftwii::kCoverHeight * k + 0.5f);
        const int gapX = wide ? 18 : 8;
        const int gapY = wide ? 12 : 14;
        const int top = wide ? 34 : 46;
        coverGeo = {kCoverCols, w, h, 320 - (kCoverCols * w + (kCoverCols - 1) * gapX) / 2, top, gapX, gapY};
        return coverGeo;
    }
    if (channels) {
        const float px = PixelsPerUnitX();
        const float iconScale = IconScale();
        const int w = static_cast<int>(kIconPixelsW * iconScale / px + 0.5f);
        const int h = static_cast<int>(kChannelPixelsH * iconScale + 0.5f);
        const int gapPixels = roomy ? kRoomyChannelGapPixelsX : kChannelGapPixelsX;
        const int gap = static_cast<int>(gapPixels / px + 0.5f);
        const int top = roomy ? kRoomyChannelTop : kChannelTop;
        const int gapY = roomy ? kRoomyChannelGapY : kChannelGapY;
        channelGeo = {kNameCols, w, h, 320 - (kNameCols * w + (kNameCols - 1) * gap) / 2, top, gap, gapY};
        return channelGeo;
    }
    const Geometry& base = roomy ? roomyNames : names;
    const float k = Stretch();
    if (k == 1.0f) return base;
    stretched = base;
    stretched.left = static_cast<int>(320 + (base.left - 320) * k + 0.5f);
    stretched.tileW = static_cast<int>(base.tileW * k + 0.5f);
    stretched.gapX = static_cast<int>(base.gapX * k + 0.5f);
    return stretched;
}

int GuiGameGrid::CoverCardY(bool hasInfo) const {
    const int cardH = hasInfo ? 50 : 34;
    const int row2Bottom = BaseY(kPerPage - 1) + Geo().tileH;
    // Stay clear of the bar's side curves (y 349) and the LCD clock (y 348).
    const int bandBottom = WideFactor() > 1.0f ? 348 : 344;
    return row2Bottom + std::max(6, (bandBottom - row2Bottom - cardH) / 2);
}

int GuiGameGrid::CoverCaptionY() const {
    // Under the channels' taller grid, 4 under it: centred between the
    // tiles and the clock (8 under left it 4 nearer the clock).
    // From the last row's resting place, not where a carried tile is now:
    // carried down to the bar it took the caption off the screen.
    const int gap = channels ? 4 : 8;
    return std::max(kCaptionY, BaseY(kPerPage - 1) + Geo().tileH + gap);
}

int GuiGameGrid::ArrowX(int dir) const {
    // At the safe area's edges, which a widescreen Channels view widens.
    const int base = dir < 0 ? kArrowLeftX : kArrowRightX;
    const float out = covers || shelf ? WideFactor() : Stretch() / kTileNarrow;
    return static_cast<int>(320 + (base + 22 - 320) * out + 0.5f) - 22;
}

// A tile's picture (`t` has the tile's 7-unit margin), stretched with
// the grid and scaled about the tile's middle; the tile at (x, y).
void GuiGameGrid::DrawTilePicture(const skin::Tex& t, float x, float y, int alpha, float scale) const {
    const float k = Stretch();
    if (k == 1.0f) {
        skin::Draw(t, x - 7, y - 7, alpha, scale);
        return;
    }
    if (!t.data || alpha <= 0) return;
    const float cx = x + Geo().tileW / 2.0f, cy = y + Geo().tileH / 2.0f;
    // Menu_DrawImg scales about the picture's middle: put it on the tile's.
    Menu_DrawImg(cx - t.w / 2.0f, cy - t.h / 2.0f, static_cast<u16>(t.w), static_cast<u16>(t.h), t.data, 0, scale * k,
                 scale, static_cast<u8>(alpha > 255 ? 255 : alpha));
}

int GuiGameGrid::BaseX(int slot) const { return Geo().left + (slot % Geo().cols) * (Geo().tileW + Geo().gapX); }
int GuiGameGrid::BaseY(int slot) const { return Geo().top + (slot / Geo().cols) * (Geo().tileH + Geo().gapY); }
int GuiGameGrid::TileX(int slot) const {
    return BaseX(slot) + static_cast<int>(slide) + static_cast<int>(std::lround(shiftX[slot]));
}
int GuiGameGrid::TileY(int slot) const { return BaseY(slot) + static_cast<int>(std::lround(shiftY[slot])); }

int GuiGameGrid::ArrowY() const {
    const int rows = kPerPage / Geo().cols;
    return Geo().top + (rows * Geo().tileH + (rows - 1) * Geo().gapY) / 2 - 22;
}

void GuiGameGrid::SetItems(const std::vector<GridItem>* list) {
    items = list;
    // A click not yet taken was an index into the old list: after a rescan
    // the same place is another game (the old grid stays live meanwhile).
    clicked = -1;
    blockedMove = false;
    // A game being moved was an index into the old list as well: it goes
    // back (a rescan, another view).
    carryFrom = carryTo = -1;
    carryDropped = false;
    shiftPage = -1;
    EndCoverZoom();  // its index was into the old list too
    for (BoxPose& pose : poses) pose.hadBox = false;  // the same index may now be another game
    if (focus >= Count()) focus = Count() > 0 ? Count() - 1 : 0;
    page = focus / kPerPage;
    laidOut = false;
    leavingPage = -1;  // its names were the old list's
    captionFor = -1;
    infoFor = -1;  // a search's first game is another game at the same index
}

void GuiGameGrid::SetCovers(bool on) {
    if (covers == on) return;
    covers = on;
    EndCoverZoom();
    for (Slot* set : {slots, leaving}) {
        for (int i = 0; i < kPerPage; ++i) {
            for (GuiText* line : set[i].lines) line->SetFontSize(covers ? kCoverTitleSize : kTitleSize);
            set[i].badge->SetFontSize(covers ? kCoverBadgeSize : 10);
            set[i].mods->SetFontSize(covers ? kCoverBadgeSize : 10);
        }
    }
    caption->SetFontSize(covers && !shelf ? kCoverCaptionSize : kCaptionSize);
    captionInfo->SetFontSize(covers && !shelf ? kCoverInfoSize : 14);
    leavingPage = -1;
    laidOut = false;
    captionFor = -1;
    infoFor = -1;
}

void GuiGameGrid::SetRoomy(bool on) {
    if (roomy == on) return;
    roomy = on;
    laidOut = false;  // the names wrap to the tiles' new width
    captionFor = -1;
}

void GuiGameGrid::SetPagePeek(bool on) {
    if (pagePeek == on) return;
    pagePeek = on;
    laidOut = false;  // Covers fits its names to the new tile width.
    leavingPage = -1;
    slide = 0.0f;
}

float GuiGameGrid::IconScale() const { return roomy ? kRoomyIconScale : 1.0f; }

void GuiGameGrid::CoverArrived(const std::string& id) { riftwii::wii::ForgetCover(id); }

void GuiGameGrid::SetChannels(bool on, IconDrawer icon) {
    channels = on;
    iconDrawer = on ? std::move(icon) : IconDrawer();
    captionFor = -1;
    if (channels) SetCovers(false);
}

void GuiGameGrid::SetCarousel(bool on) {
    if (carousel == on) return;
    carousel = on;
    EndCoverZoom();  // its box's place on screen was the old layout's
    poses.clear();
}

void GuiGameGrid::SetRing(bool on) {
    if (ring == on) return;
    ring = on;
    EndCoverZoom();
    ringPlaced = false;
    poses.clear();
    if (!on) {
        caption->SetPosition(0, shelf ? kShelfCaptionY : kCaptionY);
        captionInfo->SetPosition(0, kShelfCaptionY + 24);
    }
}

void GuiGameGrid::SetShelf(bool on) {
    if (shelf == on) return;
    shelf = on;
    EndCoverZoom();
    poses.clear();
    spineFit.clear();
    captionFor = -1;
    infoFor = -1;
    caption->SetFontSize(covers && !shelf ? kCoverCaptionSize : kCaptionSize);
    captionInfo->SetFontSize(covers && !shelf ? kCoverInfoSize : 14);
    caption->SetPosition(0, shelf ? kShelfCaptionY : kCaptionY);
    if (shelf) SetCovers(true);
}

void GuiGameGrid::Focus(int index, bool crossfade) {
    if (index < 0 || index >= Count()) index = 0;
    focus = index;
    if (page != focus / kPerPage) {
        // Another page at once (a letter, a search): crossfaded, unless the
        // caller is placing the focus while Home builds up (the scan), where a
        // fade would swallow a press (Home takes none while one runs).
        if (crossfade) riftwii::wii::transition::BeginAuto();
        page = focus / kPerPage;
        laidOut = false;
        leavingPage = -1;
        slide = 0.0f;
    }
}

bool GuiGameGrid::TileRect(int index, float& x, float& y, float& w, float& h) const {
    if (shelf) {
        // Nearest last: the box in front.
        for (auto r = spineRects.rbegin(); r != spineRects.rend(); ++r) {
            if (r->index != index) continue;
            x = r->x0;
            y = r->y0;
            w = r->x1 - r->x0;
            h = r->y1 - r->y0;
            return w > 0 && h > 0;
        }
        return false;
    }
    if (index < 0 || index / kPerPage != page) return false;
    const int slot = index % kPerPage;
    x = static_cast<float>(TileX(slot));
    y = static_cast<float>(TileY(slot));
    w = static_cast<float>(Geo().tileW);
    h = static_cast<float>(Geo().tileH);
    return true;
}

int GuiGameGrid::Pages() const { return Count() == 0 ? 1 : (Count() + kPerPage - 1) / kPerPage; }

int GuiGameGrid::GetClicked() {
    const int c = clicked;
    clicked = -1;
    return c;
}

std::string GuiGameGrid::Fit(const std::string& text, int widthLimit) {
    const auto width_of = [&](const std::string& s) {
        measure->SetText(s.c_str());
        return measure->GetTextWidth();
    };
    if (text.empty() || width_of(text) <= widthLimit) return text;
    std::string cut = text;
    while (cut.size() > 1 && width_of(cut + "...") > widthLimit) cut.resize(CharBoundary(cut, cut.size() - 1));
    while (!cut.empty() && cut.back() == ' ') cut.pop_back();
    return cut + "...";
}

// Greedy word wrap, at spaces and after hyphens; a name without either
// (Japanese) is cut by characters.
std::vector<std::string> GuiGameGrid::Wrap(const std::string& text, int widthLimit, int lines) {
    const auto width_of = [&](const std::string& s) {
        measure->SetText(s.c_str());
        return measure->GetTextWidth();
    };
    std::vector<std::string> out;
    std::string rest = text;
    wrapCut = false;
    wrapSplit = false;
    for (int l = 0; l < lines; ++l) {
        while (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
        if (rest.empty()) break;
        if (l == lines - 1) {
            const std::string fitted = Fit(rest, widthLimit);
            wrapCut = fitted != rest;
            out.push_back(fitted);
            break;
        }
        // Words onto the line while they fit.
        std::string line;
        std::size_t at = 0;
        while (at < rest.size()) {
            std::size_t next = rest.find_first_of(" -", at);
            if (next == std::string::npos) next = rest.size();
            else if (rest[next] == '-') ++next;  // the hyphen stays on the line
            const std::string candidate = rest.substr(0, next);
            if (width_of(candidate) > widthLimit) break;
            line = candidate;
            at = next < rest.size() && rest[next] == ' ' ? next + 1 : next;
        }
        if (line.empty()) {
            // One long word: cut it by characters.
            std::size_t n = rest.size();
            while (n > 1 && width_of(rest.substr(0, n)) > widthLimit) n = CharBoundary(rest, n - 1);
            line = rest.substr(0, n);
            at = n;
            wrapSplit = n < rest.size() && rest[n] != ' ';
        }
        out.push_back(line);
        rest = at < rest.size() ? rest.substr(at) : "";
    }
    return out;
}

void GuiGameGrid::Layout() {
    laidOut = true;
    const int size = covers ? kCoverTitleSize : kTitleSize;
    const int textWidth = covers ? Geo().tileW - 2 * kCoverTextLeft : Geo().tileW - 2 * kTextLeft;
    const int lineCount = covers ? 3 : 2;
    measure->SetFontSize(size);
    for (int i = 0; i < kPerPage; ++i) {
        Slot& s = slots[i];
        s.scale = 1.0f;
        if (page * kPerPage + i >= Count()) continue;
        const GridItem& item = (*items)[ItemAt(i)];
        // A name tile's disc (top right, its 40-pixel picture from
        // tileW - 46) keeps its name 2 short of it.
        const bool disc = !covers && item.badge == "DISC";
        // A profile's name keeps short of its picture in the corner.
        const bool corner = item.profile && (channels || ProfilePictureOf(ItemAt(i)));
        const int pictureRoom = !covers && corner ? static_cast<int>(ProfilePictureSize()) + 2 : 0;
        const int nameWidth = disc ? Geo().tileW - 46 - kTextLeft - 2 : textWidth - pictureRoom;
        std::vector<std::string> lines = Wrap(item.title, nameWidth, lineCount);
        // A name tile's name that two lines cut, or that breaks inside a
        // word ("Disc Channel" beside the disc on a 4:3 menu), steps down
        // to smaller and more lines, the first that shows all of it whole
        // ("Mario & Sonic at the London 2012 Olympic Games" takes four on a
        // 4:3 menu); a channel without its icon too. A roomy grid's shorter
        // tile has no room for more lines above the ID. With no step that
        // fits, the two lines stay, the second ending in "...".
        s.nameLines = 2;
        int namePoints = kTitleSize;
        if (!covers && Geo().tileH >= 84 && (wrapCut || wrapSplit)) {
            struct Step { int points, lines; };
            static constexpr Step kSteps[] = {{13, 2}, {13, 3}, {12, 2}, {12, 3}, {12, 4}};
            for (const Step& step : kSteps) {
                measure->SetFontSize(step.points);
                std::vector<std::string> tried = Wrap(item.title, nameWidth, step.lines);
                if (wrapCut || wrapSplit) continue;
                lines = std::move(tried);
                s.nameLines = step.lines;
                namePoints = step.points;
                break;
            }
            measure->SetFontSize(size);
        }
        for (int l = 0; l < 4; ++l) {
            if (!covers) s.lines[l]->SetFontSize(namePoints);
            s.lines[l]->SetText(l < static_cast<int>(lines.size()) ? lines[l].c_str() : "");
        }
        // Apps' folder keys and emulator picture hashes stay out of the UI;
        // their badges say what they are.
        const bool app = item.key.compare(0, 4, "app:") == 0;
        s.id->SetText(app || riftwii::emulator_cover_id(item.id) ? "" : item.id.c_str());
        std::string badge = item.badge;
        s.badge->SetText(badge.c_str());
        // An emulator author names the system; a long name must stay
        // inside its tile just as the short built-in source badges do.
        while (!badge.empty() && s.badge->GetTextWidth() > textWidth - 10) {
            badge.resize(CharBoundary(badge, badge.size() - 1));
            s.badge->SetText(badge.c_str());
        }
        s.badge->SetColor(ReadableOn(BadgeColor(item)));
        s.mods->SetColor(ReadableOn(skin::kAccentInk));
        // The tag beside the badge: BUILD before MODS, as the game must be
        // made before a mod can run on it.
        s.mods->SetText(item.to_build ? "BUILD" : item.mods ? "MODS" : "");
    }
}

void GuiGameGrid::TurnPage(int delta) {
    const int target = page + delta;
    if (target < 0 || target >= Pages()) return;
    const int cols = Cols();
    const int row = (focus % kPerPage) / cols;
    // Not with a game picked up: the old page's picture (or its names,
    // peeking) had it in it, and it stays where it is held.
    const bool peek = PagePeek() && carryFrom < 0;
    if (peek) {
        // The pages are one strip: it slides by a page, the column that
        // peeked in becoming the page's first (or last), the old page
        // drawn beside it with the names it had (Draw).
        std::swap(slots, leaving);
        for (Slot& s : leaving) s.scale = 1.0f;
        leavingPage = page;
    } else if (carryFrom < 0) {
        // The old page slides out the other way inside the rows' band,
        // while this one slides in (Draw).
        f32 vx, vy, vw, vh;
        Menu_VisibleArea(&vx, &vy, &vw, &vh);
        const float top = static_cast<float>(TileY(0) - 16);
        int bottom = std::min(TileY(kPerPage - 1) + Geo().tileH + (covers ? 14 : 30), homeBarTop);
        // Covers: above the name card (the higher one, with a details
        // line) and its shadow, 6 above it (Painter::Sheet), which stay
        // put, or the old page's card slid over the new. That is 5 under
        // the tiles on a 4:3 menu and at their bottom edge on 16:9.
        if (covers && !shelf) bottom = std::min(bottom, CoverCardY(true) - 6);
        if (channels) {
            const int captionTop = CoverCaptionY();
            const int captionBottom = captionTop + kCaptionBandHeight;
            if (captionBottom < homeBarTop) {
                bottom = std::max(bottom, captionBottom);
            } else {
                // Keep the whole name live when its descenders reach into the dip.
                // Leave room for the font snapping to the nearest screen pixel.
                bottom = std::min(bottom, captionTop - 1);
            }
        }
        // Across the tiles' columns only (their lit edge included): the
        // page arrows stay out, or the sliding picture took a copy of them
        // along (a tester saw a button's ghost).
        const Geometry& g = Geo();
        const float left = std::max({vx, static_cast<float>(g.left - 12), static_cast<float>(ArrowX(-1) + 44)});
        const float right = std::min({vx + vw, static_cast<float>(g.left + cols * g.tileW + (cols - 1) * g.gapX + 12),
                                      static_cast<float>(ArrowX(1))});  // the right arrow starts here
        if (right > left && bottom > top) {
            riftwii::wii::transition::Begin(delta > 0 ? riftwii::wii::transition::Kind::PageForward
                                                      : riftwii::wii::transition::Kind::PageBack,
                                            riftwii::wii::transition::Rect{left, top, right - left, bottom - top});
        }
    }
    page = target;
    // Enter the new page at the facing column of the same row.
    int slot = row * cols + (delta > 0 ? 0 : cols - 1);
    while (page * kPerPage + slot >= Count() && slot > 0) --slot;
    focus = page * kPerPage + slot;
    laidOut = false;
    // Peeking, the strip goes on from where it was (a turn during a turn),
    // at most two pages behind (DrawNeighbourPages draws three either side).
    slide = peek ? std::max(-2 * PageStride(), std::min(2 * PageStride(), slide + delta * PageStride()))
                 : delta * kSlideFrom;
    turning = delta;
    riftwii::wii::PlayMenuSound(delta > 0 ? riftwii::wii::MenuSoundEvent::PageNext
                                      : riftwii::wii::MenuSoundEvent::PagePrevious);
}

int GuiGameGrid::SlotAt(int x, int y) const {
    if (PagePeek()) {
        // Beside the page's columns is the peeking pages' (their arrow):
        // a tile sliding in under a pointer resting there is not lit.
        const Geometry& g = Geo();
        if (x < g.left || x >= g.left + PageStride() - g.gapX) return -1;
    }
    for (int i = 0; i < kPerPage; ++i) {
        if (page * kPerPage + i >= Count()) break;
        if (x >= TileX(i) && x < TileX(i) + Geo().tileW && y >= TileY(i) && y < TileY(i) + Geo().tileH) return i;
    }
    return -1;
}

int GuiGameGrid::ArrowAt(int x, int y) const {
    // The side pages' band runs the tiles' height (Layout and Search are
    // on the bar, under it).
    if (PagePeek() && y >= TileY(0) && y < TileY(kPerPage - 1) + Geo().tileH) {
        // A neighbouring page's column is its arrow, from the screen's edge
        // to the page's own columns.
        const Geometry& g = Geo();
        if (page > 0 && x < g.left) return -1;
        if (page + 1 < Pages() && x >= g.left + Cols() * (g.tileW + g.gapX) - g.gapX) return 1;
    }
    if (y < ArrowY() || y >= ArrowY() + 44) return 0;
    if (page > 0 && x >= ArrowX(-1) && x < ArrowX(-1) + 44) return -1;
    if (page + 1 < Pages() && x >= ArrowX(1) && x < ArrowX(1) + 44) return 1;
    return 0;
}

void GuiGameGrid::DrawNameTile(int index, Slot& s, float x, float y, bool on, int alpha) {
    const int tileW = Geo().tileW, tileH = Geo().tileH;
    const GridItem& item = (*items)[index];
    if (PagePeek()) {
        // The texts are drawn at the grid's alpha times their own: as faded
        // as the tile, peeking or sliding along the strip. (Elsewhere they
        // stay as they were, whole while the tile fades.)
        const int gridAlpha = GetAlpha();
        const int textAlpha = gridAlpha > 0 ? std::min(255, alpha * 255 / gridAlpha) : 0;
        for (GuiText* line : s.lines) line->SetAlpha(textAlpha);
        for (GuiText* t : {s.id, s.badge, s.mods}) t->SetAlpha(textAlpha);
    }
    if (channels && skin::channelCard9.data) {
        // A game without a banner in the Channels view: the channel's own
        // box (as the icons' and the empty places'), with its name in it.
        const float m = static_cast<float>(riftwii::kChannelFrameMargin);
        const float w = tileW * s.scale, h = tileH * s.scale;
        const float cx = x + tileW / 2.0f, cy = y + tileH / 2.0f;
        skin::DrawNine(skin::channelCard9, cx - w / 2 - m, cy - h / 2 - m, w + 2 * m,
                       h + 2 * m, riftwii::kChannelFrameCorner, alpha);
        if (on) skin::DrawNine(skin::channelCardOver9, cx - w / 2 - m, cy - h / 2 - m, w + 2 * m,
                              h + 2 * m, riftwii::kChannelFrameCorner,
                              static_cast<int>(alpha * riftwii::wii::transition::Pulse()));
    } else {
        DrawTilePicture(skin::tile, x, y, alpha, s.scale);
        if (on) DrawTilePicture(skin::tileOver, x, y,
                                static_cast<int>(alpha * riftwii::wii::transition::Pulse()), s.scale);
    }
    // The game's colour along the bottom, inset from the round corners.
    const float grow = (s.scale - 1.0f);
    const float bx = x + 12 - grow * tileW / 2, bw = tileW - 24 + grow * tileW;
    const float by = y + tileH - 7 + grow * tileH / 2;
    Menu_DrawRectangle(bx, by, bw, 3, skin::WithAlpha(item.hue, alpha), 1);
    const float dx = -grow * (tileW / 2.0f - kTextLeft), dy = -grow * (tileH / 2.0f - 9);
    // Two lines 18 apart or three smaller ones 15 apart, ending above the
    // ID (y + tileH - 26); four 13 apart take the ID's place, from higher
    // up so the fourth line's letters end above the badge row's boxes
    // (source and MODS, from y + tileH - 27).
    const int lineCount = s.nameLines;
    const int firstLine = lineCount == 4 ? 3 : lineCount == 3 ? 7 : 9;
    const int lineGap = lineCount == 4 ? 13 : lineCount == 3 ? 15 : 18;
    for (int l = 0; l < lineCount; ++l) {
        s.lines[l]->SetPosition(static_cast<int>(x + kTextLeft + dx), static_cast<int>(y + firstLine + l * lineGap + dy));
        s.lines[l]->Draw();
    }
    if (item.badge == "DISC")
        skin::Draw(skin::iconDisc, x + tileW - 46 - dx, y + 8 + dy, alpha, s.scale);
    // Source badge and MODS tag along the bottom line.
    const int baseY = static_cast<int>(y + tileH - 26 + grow * (tileH / 2.0f - 26));
    const int badgeW = s.badge->GetTextWidth() + 10 + kTinyBold;
    const int badgeX = static_cast<int>(x + tileW - kTextLeft - badgeW - dx);
    // The ID gives way to the MODS tag on a tile too narrow for both, and
    // to a name's fourth line, which reaches down to it (the game's page
    // still shows the ID).
    const int idX = static_cast<int>(x + kTextLeft + dx);
    const int modsLeft = item.mods || item.to_build ? badgeX - (s.mods->GetTextWidth() + 10 + kTinyBold) - 5 : badgeX;
    if (s.nameLines < 4 && idX + s.id->GetTextWidth() + 4 <= modsLeft) {
        s.id->SetPosition(idX, baseY);
        s.id->Draw();
    }
    Menu_DrawRectangle(badgeX, baseY - 1, badgeW, 15, skin::WithAlpha(BadgeColor(item), alpha), 1);
    DrawTinyLabel(s.badge, badgeX + 5, baseY);
    if (item.mods || item.to_build) {
        const int modsW = s.mods->GetTextWidth() + 10 + kTinyBold;
        const int modsX = badgeX - modsW - 5;
        Menu_DrawRectangle(modsX, baseY - 1, modsW, 15, skin::WithAlpha(skin::kAccentInk, alpha), 1);
        DrawTinyLabel(s.mods, modsX + 5, baseY);
    }
}

bool GuiGameGrid::DrawChannelTile(int index, float x, float y, float scale, bool on, int alpha) {
    // The icon fills the tile inside its border, 4:3 across the
    // tile's width (its top and bottom cut off), with the tile's
    // round corners; scaled about the tile's centre. A widescreen
    // menu's wider tile stretches the icon across it, as the Wii
    // Menu does, and the player narrows back the panes the icon
    // flags to keep their shape (its logo).
    const float tileW = Geo().tileW * scale, tileH = Geo().tileH * scale;
    const float cx = x + Geo().tileW / 2.0f, cy = y + Geo().tileH / 2.0f;
    // The icon runs to the channel's rim, which is drawn over its
    // edge (the Wii Menu's), its shadow in the frame's margin.
    const float border = 1.0f;
    const float m = static_cast<float>(riftwii::kChannelFrameMargin);
    const auto frame = [&](const skin::Tex& t, bool glow = false) {
        skin::DrawNine(t, cx - tileW / 2 - m, cy - tileH / 2 - m, tileW + 2 * m, tileH + 2 * m,
                       riftwii::kChannelFrameCorner,
                       glow ? static_cast<int>(alpha * riftwii::wii::transition::Pulse()) : alpha);
    };
    const auto rim = [&]() {
        frame(skin::channelFrame9);
        if (on) frame(skin::channelFrameOver9, true);
    };
    IconBox box;
    box.clipW = tileW - 2 * border;
    box.clipH = tileH - 2 * border;
    box.clipX = cx - box.clipW / 2;
    box.clipY = cy - box.clipH / 2;
    box.radius = std::max(0.0f, riftwii::kChannelRadius * skin::ChannelCorners() * scale - border);
    // The icon at its own size across the channel's width (a
    // widescreen menu's units stretch it as the Wii Menu does), on
    // whole pixels so each texel is one pixel; lit, it grows with
    // the tile.
    box.w = kIconPixelsW * IconScale() / PixelsPerUnitX() * scale;
    box.h = kIconPixelsH * IconScale() * scale;
    box.x = cx - box.w / 2;
    box.y = cy - box.h / 2;
    if (scale == 1.0f) {
        box.x = SnapX(box.x);
        box.y = SnapY(box.y);
    }
    box.alpha = alpha;
    if (channel_backdrop) {
        const float m = static_cast<float>(riftwii::kChannelFrameMargin);
        skin::DrawNine(skin::channelCard9, cx - tileW / 2 - m, cy - tileH / 2 - m, tileW + 2 * m,
                       tileH + 2 * m, riftwii::kChannelFrameCorner, alpha);
    }
    if (iconDrawer(index, box)) {
        rim();
        return true;
    }
    if ((*items)[index].badge == "DISC" && skin::discChannel.data && skin::discChannelDisc.data) {
        DrawDiscChannel(box, cx);
        rim();
        return true;
    }
    return false;
}

// The disc drive with no disc in, as the Wii Menu's Disc Channel shows it
// (watched in Dolphin): a white glossy face, a silver disc about three
// quarters of the tile high a little above the middle, its reflection on the floor
// under it. Every six seconds or so the disc makes a half turn about its
// upright line, speeding up then slowing down, and rests facing front.
void GuiGameGrid::DrawDiscChannel(const IconBox& box, float cx) {
    riftwii::wii::RoundClip clip;
    clip.x = box.clipX;
    clip.y = box.clipY;
    clip.w = box.clipW;
    clip.h = box.clipH;
    clip.radius = box.radius;
    riftwii::wii::DrawRoundPicture(skin::discChannel.data, skin::discChannel.w, skin::discChannel.h, GX_TF_RGBA8, clip,
                                   box.alpha);

    constexpr float kCycleMs = 5950.0f;     // one rest and one turn
    constexpr float kTurnShare = 0.42f;     // the turn's part of the cycle (2.5 s)
    constexpr float kDiscRows = 64.0f;      // the disc's rows in the picture, its reflection under them
    const float phase = riftwii::wii::transition::Cycle(kCycleMs);
    float turn = 0.0f;
    if (phase > 1.0f - kTurnShare) turn = riftwii::wii::transition::Ease((phase - (1.0f - kTurnShare)) / kTurnShare);
    // Seen from the front, a disc turned by an angle is that much narrower.
    const float narrowing = std::fabs(std::cos(turn * 3.14159265f));
    const skin::Tex& disc = skin::discChannelDisc;
    const float k = box.clipH * 0.78f / kDiscRows;
    // The disc's middle at 47% of the tile's height, as the Wii Menu's.
    const float discMiddleY = box.clipY + box.clipH * 0.47f;
    const float pictureMiddleY = discMiddleY + (disc.h / 2.0f - kDiscRows / 2.0f) * k;
    // Menu_DrawImg scales about the picture's middle.
    Menu_DrawImg(cx - disc.w / 2.0f, pictureMiddleY - disc.h / 2.0f, static_cast<u16>(disc.w), static_cast<u16>(disc.h),
                 disc.data, 0, k * narrowing, k, static_cast<u8>(box.alpha));
}

void GuiGameGrid::DrawCoverTile(int index, Slot* text, float x, float y, float scale, bool on, int alpha) {
    const int tileW = Geo().tileW, tileH = Geo().tileH;
    const GridItem& item = (*items)[index];
    bool idShown = false;  // a tile without a cover: its ID goes over the labels
    if (text) {
        // GuiText also inherits the grid's alpha. Fade every label with
        // its cover as it moves between the page and the dimmed sides.
        const int gridAlpha = GetAlpha();
        int textAlpha = 255;
        if (PagePeek()) {
            textAlpha = 0;
            if (gridAlpha > 0) textAlpha = std::min(255, alpha * 255 / gridAlpha);
        }
        for (GuiText* line : text->lines) line->SetAlpha(textAlpha);
        for (GuiText* label : {text->id, text->badge, text->mods}) label->SetAlpha(textAlpha);
    }
    // A point of the tile, scaled about its centre with the tile.
    const auto at_x = [&](float off) { return static_cast<int>(x + tileW / 2.0f + (off - tileW / 2.0f) * scale); };
    const auto at_y = [&](float off) { return static_cast<int>(y + tileH / 2.0f + (off - tileH / 2.0f) * scale); };
    // The stored cover and its frame, drawn at CoverScale() about the tile's middle.
    const float kCoverScale = CoverScale();
    const float cx = x + tileW / 2.0f, cy = y + tileH / 2.0f;
    // Taller 18px badges (12pt text) inset cleanly from the cover's bottom.
    constexpr int kBadgeHeight = 18;
    constexpr int kBadgeBaselineInset = 25;
    const int baseY = at_y(tileH - kBadgeBaselineInset);
    // The name and ID are printed into the made-up texture. Reserve the
    // badge row in that texture's units, with room for rounding and filtering.
    // Use the resting tile so growing or carrying it does not remake its cover.
    constexpr int kTextBadgeGap = 8;  // the ID keeps clear of the badge
    const int badgeTop = tileH - kBadgeBaselineInset - 2;
    const float coverTop = (tileH - riftwii::kCoverHeight * kCoverScale) / 2.0f;
    const int textBottom = static_cast<int>(std::floor((badgeTop - kTextBadgeGap - coverTop) / kCoverScale));
    // No cover: one made up (the name on a blank cover) once it is made.
    const u8* cover = riftwii::wii::CoverTexture(CoverName(item));
    const u8* madeUp = cover ? nullptr : MadeUpCoverFor(item, textBottom);
    // Real box art, not a made-up cover (which prints the name and ID into
    // its own picture, where MODS moved up a row would cover the ID).
    const bool boxArt = cover != nullptr;
    // A cover stands on its own, a made-up one too: a soft drop shadow
    // lifts it off the backdrop so every poster feels grounded, deepening
    // when focused alongside the pulsing accent ring.
    //
    // The card pictures (cover_tile, cover_tile_over) are a cover-sized card
    // 7 in from their edges, padded 2 more on the right and at the foot to a
    // texture's multiple of 4: their middle is the card's plus a pixel each
    // way. The lit card's ring is drawn just inside the card's edge; at the
    // cover's size the cover hid it, and a pixel off its middle only its
    // top and left showed. Lit, the card is drawn a ring's width larger all
    // round, so the ring shows whole, just outside the cover.
    constexpr float kCardPadding = 1.0f;  // the picture's middle past the card's
    constexpr float kRingWidth = 2.5f;    // as skinpaint.cpp's Card() draws it
    const auto draw_card = [&](const skin::Tex& t, int cardAlpha, bool ringOutside) {
        if (!t.data || cardAlpha <= 0) return;
        const float k = scale * kCoverScale;
        const float kx = ringOutside ? k * riftwii::kCoverWidth / (riftwii::kCoverWidth - 2 * kRingWidth) : k;
        const float ky = ringOutside ? k * riftwii::kCoverHeight / (riftwii::kCoverHeight - 2 * kRingWidth) : k;
        // Menu_DrawImg scales about the picture's middle: put the card's on
        // the tile's.
        Menu_DrawImg(cx + kCardPadding * kx - t.w / 2.0f, cy + kCardPadding * ky - t.h / 2.0f, static_cast<u16>(t.w),
                     static_cast<u16>(t.h), t.data, 0, kx, ky, static_cast<u8>(cardAlpha > 255 ? 255 : cardAlpha));
    };
    // A cover stands on its own (#422) unless the theme frames every one.
    const bool framed = riftwii::wii::MenuTheme().cover_frames;
    if (!framed && skin::dropShadow9.data && (cover || madeUp || (item.badge == "DISC" && skin::discCase.data))) {
        const float drawW = tileW * scale, drawH = tileH * scale;
        const float m = riftwii::kShadowMargin * 0.55f;
        const float drop = on ? 5.0f : 3.0f;
        const int shadowAlpha = alpha * (on ? 185 : 115) / 255;
        skin::DrawNine(skin::dropShadow9, cx - drawW / 2.0f - m + 1.0f, cy - drawH / 2.0f - m + drop,
                       drawW + 2.0f * m - 2.0f, drawH + 2.0f * m, riftwii::kShadowCorner * 0.55f, shadowAlpha);
    }
    if (on || framed || (!cover && !madeUp)) draw_card(skin::coverTile, alpha, on);
    if (on) draw_card(skin::coverTileOver, static_cast<int>(alpha * riftwii::wii::transition::Pulse()), true);
    if (madeUp) {
        riftwii::wii::DrawMadeUpCover(madeUp, cx - riftwii::kCoverWidth / 2.0f, cy - riftwii::kCoverHeight / 2.0f, alpha,
                                      scale * kCoverScale);
        cover = madeUp;
    } else if (cover) {
        skin::DrawRgb5a3(cover, riftwii::kCoverWidth, riftwii::kCoverHeight, cx - riftwii::kCoverWidth / 2.0f,
                         cy - riftwii::kCoverHeight / 2.0f, alpha, scale * kCoverScale);
    } else if (item.badge == "DISC" && skin::discCase.data) {
        // The disc drive's own box, at a cover's size.
        const float k = static_cast<float>(tileH) / skin::discCase.h;
        skin::Draw(skin::discCase, x + tileW / 2.0f - skin::discCase.w / 2.0f, y + tileH / 2.0f - skin::discCase.h / 2.0f,
                   alpha, scale * k);
    } else if (text) {
        // No cover: the name, the ID and the game's colour, as a name tile.
        for (int l = 0; l < 3; ++l) {
            text->lines[l]->SetPosition(at_x(kCoverTextLeft), at_y(8 + l * 16));
            text->lines[l]->Draw();
        }
        // The ID is drawn with the labels below: on a narrow tile it gives
        // way to MODS moved up a row beside it.
        idShown = true;
        // The disc drive has no box art: a disc instead.
        if (item.badge == "DISC") skin::Draw(skin::iconDisc, at_x(20), at_y(44), alpha, scale);
        Menu_DrawRectangle(at_x(8), at_y(tileH - 6), (tileW - 16) * scale, 3, skin::WithAlpha(item.hue, alpha), 1);
    }
    if (!text) return;
    // Source badge and MODS tag along the bottom, over the cover. The disc
    // drive's box says what it is: no DISC badge over its disc.
    const int badgeW = text->badge->GetTextWidth() + 12 + kTinyBold;
    const int badgeX = at_x(tileW - 5) - badgeW;
    const bool tagged = item.mods || item.to_build;
    const int modsW = text->mods->GetTextWidth() + 12 + kTinyBold;
    const int modsX = at_x(5);
    // A narrow cover (4:3) has no room for MODS and the source side by side
    // with a gap, rather than touching it ("MODSSD"): over box art MODS goes
    // a row up, at the cover's right like the badge; over a made-up cover,
    // whose name and ID fill the middle, into the top right corner, on the
    // cover's own band. A bare tile (no cover, not even a made-up one) has
    // its name from the top: MODS goes a row up as over box art, and the ID
    // on that row gives way when the two would touch.
    constexpr int kGap = 4;
    const bool sideBySide = modsX + modsW + kGap <= badgeX;
    const bool bareTile = idShown;
    const int tagX = sideBySide ? modsX : badgeX + badgeW - modsW;
    const int tagY = sideBySide ? baseY : boxArt || bareTile ? baseY - (kBadgeHeight + 3) : at_y(6);
    if (idShown && tagged && !sideBySide) {
        const int idRight = at_x(kCoverTextLeft) + text->id->GetTextWidth();
        if (idRight + kGap > tagX) idShown = false;
    }
    if (idShown) {
        text->id->SetPosition(at_x(kCoverTextLeft), at_y(tileH - 44));
        text->id->Draw();
    }
    if (item.badge == "DISC" && !cover && skin::discCase.data) return;
    const auto draw_badge_box = [&](int bx, int by, int bw, GXColor fill) {
        // Subtle 1px dark rim keeps light badges readable against white box art.
        const GXColor rim = {0, 0, 0, static_cast<u8>(alpha * 70 / 255)};
        Menu_DrawRectangle(bx - 1, by - 2, bw + 2, kBadgeHeight + 2, rim, 1);
        Menu_DrawRectangle(bx, by - 1, bw, kBadgeHeight, skin::WithAlpha(skin::WithAlpha(fill, 245), alpha), 1);
    };
    draw_badge_box(badgeX, baseY, badgeW, BadgeColor(item));
    DrawTinyLabel(text->badge, badgeX + 6, baseY - 1);
    if (tagged) {
        draw_badge_box(tagX, tagY, modsW, skin::kAccentInk);
        DrawTinyLabel(text->mods, tagX + 6, tagY - 1);
    }
}

// A profile's picture: a quarter or so of the tile, in its top right
// corner, so the game's own icon, cover or name still shows which game it is.
float GuiGameGrid::ProfilePictureSize() const {
    if (covers) return Geo().tileW * 0.46f;
    return Geo().tileH * (channels ? 0.46f : 0.40f);
}

const u8* GuiGameGrid::ProfilePictureOf(int index) const {
    if (!pictureSource || pictureSide <= 0 || index < 0 || index >= Count() || !(*items)[index].profile) return nullptr;
    return pictureSource(index);
}

void GuiGameGrid::DrawProfilePicture(int slot, float scale, int alpha) {
    // No picture: in Channels, where the tile shows the game's own banner,
    // the Mods icon in the corner tells the profile's tile from the game's;
    // in Names and Covers the tile's name and MODS tag say it, and a Mods
    // icon there was taken for something else on a Wii.
    const u8* picture = ProfilePictureOf(ItemAt(slot));
    if (!picture && !channels) return;
    const float tileW = Geo().tileW * scale, tileH = Geo().tileH * scale;
    const float cx = TileX(slot) + Geo().tileW / 2.0f, cy = TileY(slot) + Geo().tileH / 2.0f;
    const float size = ProfilePictureSize() * scale;
    const float inset = (covers ? 3.0f : 6.0f) * scale;
    const float x = cx + tileW / 2 - inset - size, y = cy - tileH / 2 + inset;
    // On a card of its own, as a sticker on the tile: a soft shadow, a
    // light rim, the picture (or the Mods icon) inside it.
    const float rim = 2.0f * scale;
    Menu_DrawRectangle(x - rim + 1, y - rim + 2, size + 2 * rim, size + 2 * rim, (GXColor){0, 0, 0, static_cast<u8>(alpha * 70 / 255)}, 1);
    Menu_DrawRectangle(x - rim, y - rim, size + 2 * rim, size + 2 * rim, skin::WithAlpha(skin::kBadge, alpha), 1);
    if (!picture) {
        Menu_DrawRectangle(x, y, size, size, skin::WithAlpha(skin::kAccentInk, alpha), 1);
        const skin::Tex& icon = skin::iconMods;
        if (icon.data && icon.w > 0 && icon.h > 0) {
            const float iconScale = size * 0.72f / std::max(icon.w, icon.h);
            skin::Draw(icon, x + size / 2 - icon.w / 2.0f, y + size / 2 - icon.h / 2.0f, alpha, iconScale);
        }
        return;
    }
    const float k = size / pictureSide;
    // Menu_DrawImg scales about the picture's middle: put it on the square's.
    Menu_DrawImg(x + size / 2 - pictureSide / 2.0f, y + size / 2 - pictureSide / 2.0f, static_cast<u16>(pictureSide),
                 static_cast<u16>(pictureSide), const_cast<u8*>(picture), 0, k, k, static_cast<u8>(alpha));
}

// Channels uses the sliding strip with neighbouring columns peeking at the
// sides. Covers shows a clean 6x2 page between unobstructed page arrows,
// and Names/Shelf keep their own page turns and pointer controls.
bool GuiGameGrid::PagePeek() const {
    if (!pagePeek || shelf) return false;
    return channels && iconDrawer && skin::channelCard9.data;
}

// A page's columns and the gap after the last: the next page's first
// column stands one gap beyond this page's last, as the columns do.
float GuiGameGrid::PageStride() const { return static_cast<float>(Cols() * (Geo().tileW + Geo().gapX)); }

// Whole inside the page's columns; outside, dimmed by how far the tile's
// middle is out of them, to kPeekDim one column out (where a peeking
// column rests). A sliding column brightens as it comes in.
int GuiGameGrid::PeekAlpha(float x, int alpha) const {
    const Geometry& g = Geo();
    const float middle = x + g.tileW / 2.0f;
    const float pageLeft = static_cast<float>(g.left);
    const float pageRight = pageLeft + PageStride() - g.gapX;
    const float out = middle < pageLeft ? pageLeft - middle : middle > pageRight ? middle - pageRight : 0.0f;
    const float column = g.tileW / 2.0f + g.gapX;
    const float t = std::min(1.0f, out / column);
    // The side the pointer is on (its page's arrow lit) a little brighter.
    const int side = middle < pageLeft ? -1 : middle > pageRight ? 1 : 0;
    const float dim = side != 0 && side == arrowHover ? kPeekLit : kPeekDim;
    return static_cast<int>(alpha * (1.0f - (1.0f - dim) * t));
}

// The pages either side of the one shown, on the strip it is part of:
// up to three either way, as turns in quick succession leave the old
// pages sliding off. Only tiles on screen are drawn: at rest a column a side,
// at most six tiles more than the page's twelve. Icons come from the
// menu's loaded banners; covers from PrefetchCovers' background reads.
// Not lit or pointable; the column a side is that page's arrow.
void GuiGameGrid::DrawNeighbourPages(int alpha) {
    f32 vx, vy, vw, vh;
    Menu_VisibleArea(&vx, &vy, &vw, &vh);
    const Geometry& g = Geo();
    const float m = covers ? 7.0f * CoverScale() : static_cast<float>(riftwii::kChannelFrameMargin);
    for (int p = page - 3; p <= page + 3; ++p) {
        if (p == page || p < 0 || p >= Pages()) continue;
        const float offset = (p - page) * PageStride();
        for (int i = 0; i < kPerPage; ++i) {
            // At the slots' own places: the glide is the page shown's.
            const float x = BaseX(i) + slide + offset, y = static_cast<float>(BaseY(i));
            if (x + g.tileW + m <= vx || x - m >= vx + vw) continue;
            const int a = PeekAlpha(x, alpha);
            const int index = ShownItem(p * kPerPage + i);
            if (covers) {
                if (index >= Count()) {
                    skin::Draw(skin::coverTile, x + g.tileW / 2.0f - skin::coverTile.w / 2.0f,
                               y + g.tileH / 2.0f - skin::coverTile.h / 2.0f, a * 70 / 255, CoverScale());
                } else {
                    Slot* text = p == leavingPage ? &leaving[i] : nullptr;
                    // CoverTexture never reads the card here. Missing art
                    // uses the same made-up cover or frame as this page.
                    DrawCoverTile(index, text, x, y, 1.0f, false, a);
                }
                continue;
            }
            if (index >= Count()) {
                // The page's empty places, as the page's own.
                skin::DrawNine(skin::channelCard9, x - m, y - m, g.tileW + 2 * m, g.tileH + 2 * m,
                               riftwii::kChannelFrameCorner, a * 110 / 255);
                continue;
            }
            if (DrawChannelTile(index, x, y, 1.0f, false, a)) continue;
            if (p == leavingPage) {
                // The page just left: its names as they were laid out.
                DrawNameTile(index, leaving[i], x, y, false, a);
                continue;
            }
            // A game without its icon on a page not laid out: its channel
            // and colour, its name when its page is shown.
            skin::DrawNine(skin::channelCard9, x - m, y - m, g.tileW + 2 * m, g.tileH + 2 * m,
                           riftwii::kChannelFrameCorner, a);
            Menu_DrawRectangle(x + 12, y + g.tileH - 7, g.tileW - 24, 3, skin::WithAlpha((*items)[index].hue, a), 1);
        }
    }
}

// The neighbouring pages' covers, read ahead in the background so turning
// finds them in memory: the next two the way the pages last turned, then
// the one behind.
void GuiGameGrid::PrefetchCovers() {
    int rank = 1;
    for (const int p : {page + turning, page + 2 * turning, page - turning}) {
        if (p >= 0 && p < Pages()) {
            for (int i = p * kPerPage; i < (p + 1) * kPerPage && i < Count(); ++i)
                riftwii::wii::CoverPrefetch(CoverName((*items)[i]), rank);
        }
        ++rank;
    }
}

// Room for every game's cover (or as many as MEM2 spares, CoverReserve),
// and the loader told to read them, from the page shown onwards: when they
// all fit, no page waits for its covers. Again when the list changes (a
// filter, a rescan).
void GuiGameGrid::ReadAllCovers() {
    const std::string first = Count() > 0 ? (*items)[0].id : "", last = Count() > 0 ? (*items)[Count() - 1].id : "";
    if (items == readAllItems && Count() == readAllCount && first == readAllFirst && last == readAllLast) return;
    readAllItems = items;
    readAllCount = Count();
    readAllFirst = first;
    readAllLast = last;
    riftwii::wii::CoverReserve(Count() + 1);  // and the game page's
    std::vector<std::string> ids;
    ids.reserve(Count());
    // By the cover each tile draws (a mod tile's key), as CoverPrefetch.
    for (int k = 0; k < Count(); ++k) ids.push_back(CoverName((*items)[(page * kPerPage + k) % Count()]));
    riftwii::wii::CoverReadAll(ids);
}

// An empty place in the grid (past the last game, or where a game held
// by the pointer would land), at the slot's own place.
void GuiGameGrid::DrawEmptyPlace(int i, int alpha) const {
    const float x = static_cast<float>(BaseX(i)) + slide, y = static_cast<float>(BaseY(i));
    const float tileW = static_cast<float>(Geo().tileW), tileH = static_cast<float>(Geo().tileH);
    if (channels && iconDrawer && skin::channelCard9.data) {
        // As the Wii Menu's empty channel: the very box a channel's
        // icon fills (its size, place and rim), faded and blank. The
        // Names view's empty tile, smaller and rounder, stood out
        // beside the icons.
        const float m = static_cast<float>(riftwii::kChannelFrameMargin);
        skin::DrawNine(skin::channelCard9, x - m, y - m, tileW + 2 * m, tileH + 2 * m, riftwii::kChannelFrameCorner,
                       alpha * 110 / 255);
        return;
    }
    if (covers) {
        skin::Draw(skin::coverTile, x + tileW / 2.0f - skin::coverTile.w / 2.0f,
                   y + tileH / 2.0f - skin::coverTile.h / 2.0f, alpha * 70 / 255, CoverScale());
        return;
    }
    DrawTilePicture(skin::tileEmpty.data ? skin::tileEmpty : skin::tile, x, y,
                    skin::tileEmpty.data ? alpha : alpha * 70 / 255, 1.0f);
}

int GuiGameGrid::ItemAt(int slot) const { return ShownItem(page * kPerPage + slot); }

int GuiGameGrid::ShownItem(int shown) const {
    if (carryFrom < 0 || shown >= Count()) return shown;
    if (shown == carryTo) return carryFrom;
    // The games between where it was and where it would land close up.
    if (carryFrom < carryTo && shown >= carryFrom && shown < carryTo) return shown + 1;
    if (carryTo < carryFrom && shown > carryTo && shown <= carryFrom) return shown - 1;
    return shown;
}

// Each tile starts from where its game was drawn last frame and glides to
// its slot; the game held by a pointer hangs from the pointer instead.
void GuiGameGrid::EaseShifts() {
    if (shiftPage != page) {
        // Another page: it slides in whole, nothing glides across.
        shiftPage = page;
        for (int i = 0; i < kPerPage; ++i) {
            shownItem[i] = -1;
            shiftX[i] = shiftY[i] = 0.0f;
        }
    }
    int was[kPerPage];
    float wasX[kPerPage], wasY[kPerPage];
    for (int i = 0; i < kPerPage; ++i) {
        was[i] = shownItem[i];
        wasX[i] = BaseX(i) + shiftX[i];
        wasY[i] = BaseY(i) + shiftY[i];
    }
    for (int i = 0; i < kPerPage; ++i) {
        const int item = page * kPerPage + i < Count() ? ItemAt(i) : -1;
        if (item != was[i]) {
            shiftX[i] = shiftY[i] = 0.0f;
            for (int j = 0; j < kPerPage && item >= 0; ++j) {
                if (was[j] != item) continue;
                shiftX[i] = wasX[j] - BaseX(i);
                shiftY[i] = wasY[j] - BaseY(i);
                break;
            }
            shownItem[i] = item;
            laidOut = false;
        }
        shiftX[i] = riftwii::wii::transition::Follow(shiftX[i], 0.0f, 47.0f);
        shiftY[i] = riftwii::wii::transition::Follow(shiftY[i], 0.0f, 47.0f);
        if (std::fabs(shiftX[i]) < 0.5f) shiftX[i] = 0.0f;
        if (std::fabs(shiftY[i]) < 0.5f) shiftY[i] = 0.0f;
    }
    const int carrySlot = carryFrom >= 0 && carryTo / kPerPage == page ? carryTo % kPerPage : -1;
    if (carrySlot >= 0 && carryPointer) {
        // Held by its middle, a little above the pointer's tip.
        shiftX[carrySlot] = carryX - Geo().tileW / 2.0f - BaseX(carrySlot) - slide;
        shiftY[carrySlot] = carryY - Geo().tileH / 2.0f - BaseY(carrySlot) - 6.0f;
    }
    if (!laidOut) Layout();
}

void GuiGameGrid::Draw() {
    if (!IsVisible()) return;
    if (!laidOut) Layout();
    const int alpha = GetAlpha();
    if (covers) ReadAllCovers();
    if (shelf) {
        DrawShelf(alpha);
        DrawLetter(alpha);
        UpdateEffects();
        return;
    }
    // A turned page eases in from the side, fading up as it comes (with
    // the pages peeking, the strip slides and each tile's place says how
    // bright it is).
    const bool peek = PagePeek();
    if (slide != 0.0f) {
        slide = riftwii::wii::transition::Follow(slide, 0.0f, 58.0f);
        if (slide > -0.5f && slide < 0.5f) slide = 0.0f;
    }
    const float away = peek ? 0.0f : (slide < 0.0f ? -slide : slide) / kSlideFrom;
    const int tileAlpha = static_cast<int>(alpha * (1.0f - 0.9f * away));
    EaseShifts();
    const int focusSlot = focus / kPerPage == page ? focus % kPerPage : -1;
    // A game picked up is the lit one, drawn last over the others.
    const int carrySlot = carryFrom >= 0 && carryTo / kPerPage == page ? carryTo % kPerPage : -1;
    const int lit = carrySlot >= 0 ? carrySlot : hover >= 0 ? hover : (AnyPointer() ? -1 : focusSlot);
    if (peek && covers) {
        // Only a slice of the neighbouring cover belongs on screen. Keep
        // it inside the same 5% safe inset as the page arrows, including
        // while the strip slides. The wider menu has wider safe bounds.
        f32 safeX, safeW, vx, vy, vw, vh;
        Menu_SafeArea(&safeX, &safeW);
        Menu_VisibleArea(&vx, &vy, &vw, &vh);
        Menu_Scissor(safeX + safeW * 0.05f, vy, safeW * 0.9f, vh);
    }
    if (peek) DrawNeighbourPages(alpha);
    // Empty places first, then tiles, the lit one last so it sits on top.
    for (int i = 0; i < kPerPage; ++i) {
        if (page * kPerPage + i < Count()) continue;
        if (channels && iconDrawer && skin::channelCard9.data) {
            // As the Wii Menu's empty channel: the very box a channel's
            // icon fills (its size, place and rim), faded and blank. The
            // Names view's empty tile, smaller and rounder, stood out
            // beside the icons.
            const float m = static_cast<float>(riftwii::kChannelFrameMargin);
            const int a = peek ? PeekAlpha(TileX(i), alpha) : tileAlpha;
            skin::DrawNine(skin::channelCard9, TileX(i) - m, TileY(i) - m, Geo().tileW + 2 * m, Geo().tileH + 2 * m,
                           riftwii::kChannelFrameCorner, a * 110 / 255);
            continue;
        }
        if (covers) {
            const int a = peek ? PeekAlpha(TileX(i), alpha) : tileAlpha;
            skin::Draw(skin::coverTile, TileX(i) + Geo().tileW / 2.0f - skin::coverTile.w / 2.0f,
                       TileY(i) + Geo().tileH / 2.0f - skin::coverTile.h / 2.0f, a * 70 / 255, CoverScale());
        } else {
            DrawTilePicture(skin::tileEmpty.data ? skin::tileEmpty : skin::tile, TileX(i), TileY(i),
                            skin::tileEmpty.data ? tileAlpha : tileAlpha * 70 / 255, 1.0f);
        }
    }
    // Where a game held by the pointer would land: an empty place there.
    if (carrySlot >= 0 && carryPointer) DrawEmptyPlace(carrySlot, tileAlpha);
    const auto draw_tile_body = [&](int i) {
        Slot& s = slots[i];
        const bool on = i == lit;
        const float swell = s.swell.Advance(on);
        if (i == carrySlot) s.scale = riftwii::wii::transition::Follow(s.scale, kCarryScale, 40.0f);
        else s.scale = 1.0f + 0.06f * swell;
        if (!on && s.scale < 1.002f) s.scale = 1.0f;  // settled: a channel's icon back on whole pixels
        const int index = ItemAt(i);  // with a game picked up, the tiles shifted round it
        const int a = peek ? PeekAlpha(TileX(i), alpha) : tileAlpha;
        const bool iconShown = channels && iconDrawer && DrawChannelTile(index, TileX(i), TileY(i), s.scale, on, a);
        if (iconShown) return;
        if (covers) DrawCoverTile(index, &s, TileX(i), TileY(i), s.scale, on, a);
        else DrawNameTile(index, s, TileX(i), TileY(i), on, a);
    };
    // A profile's picture over its tile, the item and alpha as the tile's
    // (a carried game shifts the others; the page peek fades the sides).
    const auto draw_tile = [&](int i) {
        draw_tile_body(i);
        if ((*items)[ItemAt(i)].profile) DrawProfilePicture(i, slots[i].scale, peek ? PeekAlpha(TileX(i), alpha) : tileAlpha);
    };
    for (int i = 0; i < kPerPage; ++i) {
        if (i == lit || page * kPerPage + i >= Count()) continue;
        draw_tile(i);
    }
    if (lit >= 0 && page * kPerPage + lit < Count()) draw_tile(lit);
    if (peek && covers) {
        f32 vx, vy, vw, vh;
        Menu_VisibleArea(&vx, &vy, &vw, &vh);
        Menu_Scissor(vx, vy, vw, vh);
    }
    // Covers: a grounded theme card under the grid showing the focused game's
    // title and metadata. Channels keeps its plain single-line name under the
    // taller 4x3 icon grid.
    if (covers) {
        const int shown = lit >= 0 ? ItemAt(lit) : focus;
        DrawCoverCaption(alpha, shown);
        PrefetchCovers();
    } else if (channels) {
        const int shown = lit >= 0 ? ItemAt(lit) : focus;
        if (shown != captionFor) {
            captionFor = shown;
            measure->SetFontSize(kCaptionSize);
            caption->SetText(shown >= 0 && shown < Count() ? Fit((*items)[shown].title, 560).c_str() : "");
            measure->SetFontSize(kTitleSize);
        }
        caption->SetPosition(0, CoverCaptionY());
        caption->Draw();
    }
    if (page > 0)
        riftwii::wii::DrawInvitingArrow(skin::arrowLeft, skin::arrowLeftOver, ArrowX(-1) - 2, ArrowY() - 2,
                                      -1, 0, arrowHover < 0, arrowLift[0], alpha);
    if (page + 1 < Pages())
        riftwii::wii::DrawInvitingArrow(skin::arrowRight, skin::arrowRightOver, ArrowX(1) - 2, ArrowY() - 2,
                                      1, 0, arrowHover > 0, arrowLift[1], alpha);
    DrawLetter(alpha);
    UpdateEffects();
}

void GuiGameGrid::DrawCoverCaption(int alpha, int shown) {
    if (shown < 0 || shown >= Count()) return;
    const GridItem& item = (*items)[shown];
    const bool wide = WideFactor() > 1.0f;
    const int maxTextW = wide ? 440 : 420;
    if (shown != captionFor) {
        captionFor = shown;
        // A long name steps down a size or two before it is cut ("Mario &
        // Sonic at the London 2012 Olympic Games" at 19 is wider than the
        // card can grow).
        static constexpr int kTitlePoints[] = {kCoverCaptionSize, 17, 15};
        for (const int points : kTitlePoints) {
            captionPoints = points;
            measure->SetFontSize(points);
            measure->SetText(item.title.c_str());
            if (measure->GetTextWidth() <= maxTextW) break;
        }
        caption->SetFontSize(captionPoints);
        caption->SetText(Fit(item.title, maxTextW).c_str());
        measure->SetFontSize(kCoverTitleSize);
    }
    if (shown != infoFor) {
        infoFor = shown;
        const std::string info = GameCaptionInfo(item);
        if (info.empty()) {
            captionInfo->SetText("");
        } else {
            measure->SetFontSize(kCoverInfoSize);
            captionInfo->SetText(Fit(info, maxTextW).c_str());
            measure->SetFontSize(kCoverTitleSize);
        }
    }
    const int titleW = caption->GetTextWidth();
    const int infoW = captionInfo->GetTextWidth();
    const bool hasInfo = infoW > 0;
    const int cardW = std::clamp(std::max(titleW, infoW) + 40, 220, maxTextW + 40);
    const int cardH = hasInfo ? 50 : 34;
    const int cardY = CoverCardY(hasInfo);
    const float cardX = 320.0f - cardW / 2.0f;
    // Plain theme sheet (card9, not a glossy button) so it reads as an
    // informational nameplate rather than a pressable control.
    skin::DrawNine(skin::card9, cardX - 8.0f, cardY - 8.0f, cardW + 16.0f, cardH + 16.0f, riftwii::kCardCorner, alpha);
    caption->SetAlpha(alpha);
    // The card's visible sheet runs from cardY + 2 to cardY + cardH - 3
    // (card9's shadow fills the rest): the text sits in its middle, about
    // 7 px from its top and bottom edges.
    // A smaller title keeps the middle of the 19-point line.
    const int smaller = (kCoverCaptionSize - captionPoints) / 2;
    caption->SetPosition(0, cardY + (hasInfo ? 2 : 3) + smaller);
    caption->Draw();
    if (hasInfo) {
        captionInfo->SetAlpha(alpha);
        captionInfo->SetPosition(0, cardY + 25);
        captionInfo->Draw();
    }
}

void GuiGameGrid::ShowLetter(int item) {
    if (item < 0 || item >= Count()) return;
    const std::string& title = (*items)[static_cast<std::size_t>(item)].title;
    const char letter = riftwii::sort_letter(title);
    std::string shown(1, letter);
    if (letter == riftwii::kOtherScriptLetter) {
        // Another script's group: the game's own first character (a kana,
        // a hangul syllable) rather than a sign that means nothing.
        const std::size_t from = riftwii::sort_name_start(title);
        std::size_t end = from + 1;
        while (end < title.size() && (static_cast<unsigned char>(title[end]) & 0xC0) == 0x80) ++end;
        shown = title.substr(from, end - from);
    }
    if (!letterText) letterText = new GuiText(nullptr, 64, skin::kInk);
    letterText->SetText(shown.c_str());
    // About a second on screen, the last third fading out.
    letterFrames = 54;
}

void GuiGameGrid::DrawLetter(int alpha) {
    if (letterFrames <= 0 || !letterText) return;
    --letterFrames;
    const int fade = letterFrames >= 18 ? 255 : letterFrames * 255 / 18;
    const int a = alpha * fade / 255;
    // In the middle of the games, on a card of its own. The letter is
    // placed as the caption is, from the grid's own top and middle.
    const float size = 104.0f;
    const float cx = GetLeft() + GetWidth() / 2.0f;
    f32 vx, vy, vw, vh;
    Menu_VisibleArea(&vx, &vy, &vw, &vh);
    const float cy = shelf ? vy + vh * 0.4f : (TileY(0) + TileY(kPerPage - 1) + Geo().tileH) / 2.0f;
    skin::DrawNine(skin::card9, cx - size / 2, cy - size / 2, size, size, riftwii::kCardCorner, a);
    letterText->SetParent(this);
    letterText->SetAlignment(ALIGN_H::CENTRE, ALIGN_V::TOP);
    // The menu font sits low in its line: its top a little above the
    // card's middle less half its size.
    letterText->SetPosition(0, static_cast<int>(cy - GetTop() - 40.0f));
    letterText->SetAlpha(a);
    letterText->Draw();
}

// The first game (in the view's order) whose name starts with the letter
// after (dir 1) or before (-1) the focused one's, wrapping round. Names that
// start with a digit or a sign come before A, names in another script (not
// Latin) after Z; the disc tile (when Home has it) has no letter.
int GuiGameGrid::LetterTarget(int dir) const {
    const auto letter = [&](int i) -> int {
        if ((*items)[static_cast<std::size_t>(i)].badge == "DISC") return -1;
        // As Home sorts them: past a leading "The", accents taken off.
        return static_cast<int>(riftwii::sort_letter((*items)[static_cast<std::size_t>(i)].title));
    };
    const int n = Count();
    if (n <= 1) return focus;
    // From the disc tile, forward is the first letter and back the last.
    const int at = focus >= 0 && focus < n ? letter(focus) : -1;
    const int from = at >= 0 ? at : (dir > 0 ? 0 : 0x7F);
    int want = -1;  // the letter to go to
    int lowest = 0x7F, highest = -1;
    for (int i = 0; i < n; ++i) {
        const int l = letter(i);
        if (l < 0) continue;
        lowest = std::min(lowest, l);
        highest = std::max(highest, l);
        if (dir > 0 && l > from && (want < 0 || l < want)) want = l;
        if (dir < 0 && l < from && l > want) want = l;
    }
    if (want < 0) want = dir > 0 ? lowest : highest;
    for (int i = 0; i < n; ++i)
        if (letter(i) == want) return i;
    return focus;
}

void GuiGameGrid::ForgetLetterPress() {
    for (bool& used : letterUsed) used = true;
}

void GuiGameGrid::LettersDone(GuiTrigger* t) {
    const int ch = t->chan;
    if (ch < 0 || ch > 3) return;
    letterHeld[ch] = true;
    letterUsed[ch] = true;
    letterPadHeld[ch] = (t->pad.btns_h & PAD_TRIGGER_L) != 0;
}

bool GuiGameGrid::LetterKeys(GuiTrigger* t) {
    if (t->chan < 0 || t->chan > 3) return false;
    const int ch = t->chan;
    // A letter jump means something only in A to Z order (Home order:
    // Recently played or Most played jumped to games out of order).
    if (riftwii::wii::Settings().home_sort != "az") {
        const bool padHeld = (t->pad.btns_h & PAD_TRIGGER_L) != 0;
        if (padHeld && !letterPadHeld[ch]) letterUsed[ch] = false;
        letterPadHeld[ch] = padHeld;
        letterHeld[ch] = false;
        return false;
    }
    const bool held = (t->wpad && (t->wpad->btns_h & (WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B))) ||
                      (t->pad.btns_h & PAD_TRIGGER_L) || (t->wiidrcdata.btns_h & WIIDRC_BUTTON_B);
    const auto go = [&](int target) {
        if (target == focus) return;
        Focus(target);
        ShowLetter(target);
        shelfHover = -1;
        hover = -1;
        soundOver->Play();
    };
    if (!held) {
        if (letterHeld[ch] && !letterUsed[ch] && !letterPadHeld[ch]) go(LetterTarget(1));
        letterHeld[ch] = false;
        letterPadHeld[ch] = false;
        return false;
    }
    if (!letterHeld[ch]) {
        letterHeld[ch] = true;
        letterUsed[ch] = false;
    }
    letterPadHeld[ch] = (t->pad.btns_h & PAD_TRIGGER_L) != 0;
    // L and R together are the screenshot combo (with Down): not letters,
    // and letting go of L afterwards is no letter either.
    if (t->pad.btns_h & PAD_TRIGGER_R) {
        letterUsed[ch] = true;
        return true;
    }
    if (t->Right() || t->Left()) {
        go(LetterTarget(t->Right() ? 1 : -1));
        letterUsed[ch] = true;
    } else if (t->Down() || t->Up()) {
        const int delta = t->Down() ? 1 : -1;
        if (shelf) ShelfStep(delta * kPerPage);
        else TurnPage(delta);
        letterUsed[ch] = true;
    }
    return true;
}

bool GuiGameGrid::GenreKeys(GuiTrigger* t) {
    if (!genreKeys || t->chan < 0 || t->chan > 3 || !HeldLetterB(t)) return false;
    // L and R together are the screenshot combo (with Down), not a genre.
    if (t->pad.btns_h & PAD_TRIGGER_R) return false;
    const bool down = t->Down();
    if (!down && !t->Up()) return false;
    genreStep = down ? 1 : -1;
    genreHeld = true;
    genreChan = t->chan;
    soundOver->Play();
    // Letting go of B (or L) afterwards is no letter jump or page either.
    LettersDone(t);
    return true;
}

int GuiGameGrid::TakeGenreStep() {
    const int step = genreStep;
    genreStep = 0;
    return step;
}

void GuiGameGrid::SetMovable(bool on, int fixed) {
    movable = on;
    fixedFirst = fixed < 0 ? 0 : fixed;
    if (!on && carryFrom >= 0 && !carryDropped) {
        carryFrom = carryTo = -1;
        laidOut = false;
    }
}

bool GuiGameGrid::TakeBlockedMove() {
    const bool blocked = blockedMove;
    blockedMove = false;
    return blocked;
}

bool GuiGameGrid::TakeMove(int& from, int& to) {
    if (!carryDropped) return false;
    from = carryFrom;
    to = carryTo;
    // The list the caller now moves the game in has every index between
    // the two shifted by one: so are the ones the slots showed, or every
    // tile would glide.
    for (int& item : shownItem) {
        if (item < 0) continue;
        if (item == from) item = to;
        else if (from < to && item > from && item <= to) --item;
        else if (to < from && item >= to && item < from) ++item;
    }
    carryFrom = carryTo = -1;
    carryDropped = false;
    focus = to;
    laidOut = false;
    captionFor = -1;
    return true;
}

// The place a pointer at (x, y) would put a game down: the slot under it,
// or the nearest one when it is between or beside the tiles.
int GuiGameGrid::NearestIndex(int x, int y) const {
    const Geometry& g = Geo();
    const int rows = kPerPage / g.cols;
    const int column = std::clamp((x - g.left + g.gapX / 2) / (g.tileW + g.gapX), 0, g.cols - 1);
    const int row = std::clamp((y - g.top + g.gapY / 2) / (g.tileH + g.gapY), 0, rows - 1);
    const int index = page * kPerPage + row * g.cols + column;
    return std::clamp(index, fixedFirst, Count() - 1);
}

void GuiGameGrid::CarryTo(int index) {
    index = std::clamp(index, fixedFirst, Count() - 1);
    if (index == carryTo) return;
    carryTo = index;
    focus = index;
    soundOver->Play();
    // Without a pointer, the page follows the game to its new place.
    const int targetPage = index / kPerPage;
    if (targetPage != page) {
        const int delta = targetPage > page ? 1 : -1;
        TurnPage(delta);
        page = targetPage;
        focus = index;
    }
}

void GuiGameGrid::PutDown() {
    soundClick->Play();
    carryPointer = false;  // it glides from the pointer into its place
    edgeFrames = 0;
    if (carryTo == carryFrom) {
        carryFrom = carryTo = -1;
        laidOut = false;
        return;
    }
    carryDropped = true;  // shown moved until TakeMove
}

// Picking a game up, moving it and putting it down (SetMovable). True
// while that has the controller's buttons.
bool GuiGameGrid::CarryKeys(GuiTrigger* t, int shoulderPage) {
    if (carryDropped) {
        KeepFromSearch(t);
        return true;
    }
    const int ch = t->chan;
    if (carryFrom < 0) {
        if (!PressedA(t) || !HeldLetterB(t)) return false;
        const bool pointing = t->wpad && t->wpad->ir.valid;
        int index = focus;
        if (pointing && shelf) {
            index = ShelfHit(static_cast<int>(t->wpad->ir.x), static_cast<int>(t->wpad->ir.y));
        } else if (pointing) {
            const int slot = SlotAt(static_cast<int>(t->wpad->ir.x), static_cast<int>(t->wpad->ir.y));
            if (slot < 0) return false;
            index = page * kPerPage + slot;
            carryX = t->wpad->ir.x;
            carryY = t->wpad->ir.y;
        } else if (AnyPointer() || (!shelf && focus / kPerPage != page)) {
            return false;
        }
        if (index < 0 || index >= Count()) return false;
        // A blocked pickup must not open the tile or jump a letter on B release.
        if (!movable || shelf || index < fixedFirst) {
            blockedMove = true;
            LettersDone(t);
            KeepFromSearch(t);
            return true;
        }
        carryFrom = carryTo = index;
        carryChan = ch;
        carryPointer = pointing;
        edgeFrames = 0;
        focus = index;
        hover = -1;
        arrowHover = 0;
        LettersDone(t);
        KeepFromSearch(t);
        soundClick->Play();
        return true;
    }
    const bool back = PressedB(t);
    KeepFromSearch(t);
    // Another controller waits while one moves a game.
    if (ch != carryChan) return true;
    if (carryPointer) {
        if (t->wpad && t->wpad->ir.valid) {
            carryX = t->wpad->ir.x;
            carryY = t->wpad->ir.y;
            const int x = static_cast<int>(carryX), y = static_cast<int>(carryY);
            const Geometry& g = Geo();
            // Over a page arrow, or past the tiles' sides: that way's page.
            int side = ArrowAt(x, y);
            if (side == 0 && x < g.left - g.gapX && page > 0) side = -1;
            if (side == 0 && x > g.left + g.cols * g.tileW + (g.cols - 1) * g.gapX + g.gapX && page + 1 < Pages()) side = 1;
            arrowHover = side;
            if (side != 0 && ++edgeFrames >= kEdgeTurnFrames) {
                edgeFrames = kEdgeTurnFrames - kEdgeRepeatFrames;
                TurnPage(side);
            } else if (side == 0) {
                edgeFrames = 0;
            }
            const int target = NearestIndex(x, y);
            if (target != carryTo) {
                carryTo = target;
                soundOver->Play();
            }
            focus = carryTo;
        }
        // A pointer lost off the screen keeps the game where it was.
        if (!HeldA(t)) {
            arrowHover = 0;
            PutDown();
        }
        return true;
    }
    if (PressedA(t)) {
        PutDown();
        return true;
    }
    if (back) {
        // Back where it was, nothing moved.
        CarryTo(carryFrom);
        PutDown();
        LettersDone(t);
        return true;
    }
    const int cols = Cols();
    const int slot = carryTo % kPerPage, column = slot % cols;
    const int rowStart = carryTo - column;
    int target = carryTo;
    if (shoulderPage != 0 || PressedPage(t, -1) || PressedPage(t, 1)) {
        int delta = shoulderPage;
        if (delta == 0) delta = PressedPage(t, -1) ? -1 : 1;
        target = carryTo + delta * kPerPage;
    } else if (t->Right()) {
        // Past the right column: the next page, the same row's first place.
        target = column == cols - 1 ? rowStart + kPerPage : carryTo + 1;
    } else if (t->Left()) {
        target = column == 0 ? rowStart - kPerPage + cols - 1 : carryTo - 1;
    } else if (t->Down()) {
        if (slot + cols < kPerPage) target = carryTo + cols;
    } else if (t->Up()) {
        if (slot >= cols) target = carryTo - cols;
    }
    if (target == carryTo || target < fixedFirst || target / kPerPage >= Pages()) return true;
    // A place past the last game (an empty one) is the last game's.
    CarryTo(std::min(target, Count() - 1));
    return true;
}

int GuiGameGrid::ShoulderPage(GuiTrigger* t) {
    if (t->chan < 0 || t->chan > 3) return 0;
    const int channel = t->chan;
    riftwii::HomeShoulderInput pad;
    // Digital clicks only. Analogue triggerL/triggerR never enter this path.
    pad.left_pressed = (t->pad.btns_d & PAD_TRIGGER_L) != 0;
    pad.right_pressed = (t->pad.btns_d & PAD_TRIGGER_R) != 0;
    pad.left_held = (t->pad.btns_h & PAD_TRIGGER_L) != 0;
    pad.right_held = (t->pad.btns_h & PAD_TRIGGER_R) != 0;
    if (pad.left_held && !padPageHeld[channel]) letterUsed[channel] = false;
    padPageHeld[channel] = pad.left_held;
    pad.left_used = letterUsed[channel];
    const int padPage = padPages[channel].update(pad);

    riftwii::HomeShoulderInput classic;
    if (t->wpad) {
        classic.left_pressed = (t->wpad->btns_d & WPAD_CLASSIC_BUTTON_FULL_L) != 0;
        classic.right_pressed = (t->wpad->btns_d & WPAD_CLASSIC_BUTTON_FULL_R) != 0;
        classic.left_held = (t->wpad->btns_h & WPAD_CLASSIC_BUTTON_FULL_L) != 0;
        classic.right_held = (t->wpad->btns_h & WPAD_CLASSIC_BUTTON_FULL_R) != 0;
    }
    const int classicPage = classicPages[channel].update(classic);
    return padPage != 0 ? padPage : classicPage;
}

void GuiGameGrid::Update(GuiTrigger* t) {
    // Nothing disables the grid itself: a popup, the search keyboard or a
    // banner screen over Home disables its parent window, which then does not
    // call this Update at all, and those are the player's own doing (they end
    // the start-up focus in the menu). So the input is counted for every call.
    if (t) acted.see(PlayerActedThisFrame(t));
    // Before anything that returns early: B let go always ends the picking.
    if (t && genreHeld && t->chan == genreChan && !HeldLetterB(t)) genreHeld = false;
    if (state == STATE::DISABLED || !t || Count() == 0) return;
    if (CoverZoomKeys(t)) return;
    int shoulderPage = ShoulderPage(t);
    // Page Up and Page Down on a USB keyboard and a mouse's wheel turn a
    // page as the shoulder buttons do, one a frame (player 1's controls).
    if (t->chan == 0 && shoulderPage == 0) {
        const int usbPages = riftwii::wii::UsbInputTakePages();
        shoulderPage = usbPages > 0 ? 1 : usbPages < 0 ? -1 : 0;
    }
    if (t->chan >= 0 && t->chan < 4 &&
        (padPages[t->chan].chord || classicPages[t->chan].chord)) return;
    if (CarryKeys(t, shoulderPage)) return;
    if (GenreKeys(t)) return;
    if (LetterKeys(t)) return;
    if (shoulderPage != 0) {
        if (shelf) ShelfStep(shoulderPage);
        else TurnPage(shoulderPage);
        hover = shelfHover = -1;
        return;
    }
    if (shelf) {
        UpdateShelf(t);
        return;
    }
    // Minus and Plus: the previous and the next page, pointing or not.
    if (PressedPage(t, -1) || PressedPage(t, 1)) {
        TurnPage(PressedPage(t, -1) ? -1 : 1);
        hover = -1;
        return;
    }
    if (t->wpad && t->wpad->ir.valid) {
        const int x = static_cast<int>(t->wpad->ir.x), y = static_cast<int>(t->wpad->ir.y);
        const int slot = SlotAt(x, y);
        if (slot != hover && slot >= 0) soundOver->Play();
        hover = slot;
        arrowHover = ArrowAt(x, y);
        if (slot >= 0) focus = page * kPerPage + slot;
        if (PressedA(t)) {
            if (arrowHover != 0) {
                TurnPage(arrowHover);
                hover = -1;
            } else if (slot >= 0) {
                clicked = page * kPerPage + slot;
                riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Tile);
            }
        }
        return;
    }
    if (AnyPointer()) return;  // another channel points; it decides
    hover = -1;
    arrowHover = 0;
    const int cols = Cols();
    const int slot = focus % kPerPage, column = slot % cols;
    int target = focus;
    // A page turned here moves the focus onto the new page itself: the
    // target follows it (it was the old page's, which kept the focus there
    // while the new page showed, nothing lit and the D-pad lost).
    if (t->Right()) {
        if (column == cols - 1 || focus + 1 >= Count()) {
            TurnPage(1);
            target = focus;
        } else {
            target = focus + 1;
        }
    } else if (t->Left()) {
        if (column == 0) {
            TurnPage(-1);
            target = focus;
        } else {
            target = focus - 1;
        }
    } else if (t->Down()) {
        if (slot + cols < kPerPage && focus + cols < Count()) target = focus + cols;
    } else if (t->Up()) {
        if (slot >= cols) target = focus - cols;
    }
    if (target != focus) {
        focus = target;
        soundOver->Play();
    }
    if (PressedA(t)) {
        clicked = focus;
        riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Tile);
    }
}

bool GuiGameGrid::CoverZoomKeys(GuiTrigger* t) {
    // 1 and 2, and what is 1 and 2 on Home for the controllers that point:
    // a Classic Controller's (or Wii U Pro Controller's) Y and X, a
    // GameCube controller's Y and Z. The GamePad has no pointer.
    constexpr u32 kZoomKeys = WPAD_BUTTON_1 | WPAD_BUTTON_2 | WPAD_CLASSIC_BUTTON_Y | WPAD_CLASSIC_BUTTON_X;
    constexpr u16 kPadZoomKeys = PAD_BUTTON_Y | PAD_TRIGGER_Z;
    if (zoomItem >= 0) {
        // Up (or on its way down): the zoom takes 1, 2, A and B from every
        // controller, so neither a tile under it nor the bar's buttons
        // (View on 1, Settings on 2) answer them, and the grid stays still.
        const bool zoomKey = (t->wpad && (t->wpad->btns_d & kZoomKeys)) || (t->pad.btns_d & kPadZoomKeys);
        if (zoomClosing && zoomKey) {
            // 1 or 2 again on its way down brings it back up from where it
            // is; A and B only ever put it back.
            zoomClosing = false;
            riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Popup);
        } else if (!zoomClosing && (zoomKey || PressedA(t) || PressedB(t))) {
            zoomClosing = true;
            riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Back);
        }
        // LetterKeys does not run meanwhile: B that closed the zoom, let go
        // after it has gone, must not jump to the next letter as well.
        LettersDone(t);
        if (t->wpad) t->wpad->btns_d &= ~(kZoomKeys | WPAD_BUTTON_A | WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_A | WPAD_CLASSIC_BUTTON_B);
        t->pad.btns_d &= ~(kPadZoomKeys | PAD_BUTTON_A | PAD_BUTTON_B);
        KeepFromSearch(t);
        t->wiidrcdata.btns_d &= ~(WIIDRC_BUTTON_A | WIIDRC_BUTTON_B | WIIDRC_BUTTON_X | WIIDRC_BUTTON_Y);
        return true;
    }
    // Only a pointer on a cover in the Covers view, or on a box on the shelf
    // or the carousel (not the ring's pictures): 1 and 2 stay the bar's
    // everywhere else. A GameCube or Classic Controller's stick pointer is
    // one too: UpdatePadPointers writes it into this channel's ir.
    if (channels || carryFrom >= 0 || (shelf ? ring : !covers)) return false;
    if (!t->wpad || !t->wpad->ir.valid || !((t->wpad->btns_d & kZoomKeys) || (t->pad.btns_d & kPadZoomKeys))) return false;
    const int px = static_cast<int>(t->wpad->ir.x), py = static_cast<int>(t->wpad->ir.y);
    int index = -1, slot = -1;
    bool back = false;
    if (shelf) {
        index = ShelfHit(px, py);
        if (index < 0) return false;
        // From the box as last drawn; the focused box turned round shows
        // its back up close too.
        const SpineRect* rect = nullptr;
        for (const SpineRect& r : spineRects)
            if (r.index == index) rect = &r;
        if (!rect) return false;
        zoomFromX = (rect->x0 + rect->x1) / 2.0f;
        zoomFromY = (rect->y0 + rect->y1) / 2.0f;
        zoomFromH = rect->y1 - rect->y0;
        back = index == focus && shelfFlip;
    } else {
        slot = SlotAt(px, py);
        if (slot < 0 || page * kPerPage + slot >= Count()) return false;
        index = ItemAt(slot);
        // A tile drawn as a name (no cover yet) keeps 1 and 2 for the bar,
        // even when the game's box is already on the card.
        if (!riftwii::wii::CoverTexture(CoverName((*items)[index]))) return false;
    }
    if (!ZoomArtFor((*items)[index].id, CoverName((*items)[index]), back).data) return false;  // nothing to show up close
    zoomItem = index;
    zoomSlot = slot;
    zoomBack = back;
    zoomClosing = false;
    zoomShown = 0.0f;
    zoomLastFrame = 0;
    t->wpad->btns_d &= ~kZoomKeys;
    t->pad.btns_d &= ~kPadZoomKeys;
    KeepFromSearch(t);
    riftwii::wii::PlayMenuSound(riftwii::wii::MenuSoundEvent::Popup);
    return true;
}

void GuiGameGrid::DrawCoverZoom() {
    if (zoomItem < 0) return;
    if (!IsVisible() || zoomItem >= Count() || (!shelf && zoomSlot < 0)) {
        EndCoverZoom();
        return;
    }
    // Paced by the clock rather than by frames, so it takes as long at
    // 50 Hz as at 60. A frame held up (a card read) is counted as a short
    // one, so the zoom is still seen moving instead of jumping to its end.
    const u64 now = gettime();
    float frameMs = zoomLastFrame ? ticks_to_microsecs(now - zoomLastFrame) / 1000.0f : 0.0f;
    zoomLastFrame = now;
    frameMs = std::min(frameMs, 50.0f);
    const float step = frameMs / (kZoomMs * riftwii::wii::transition::SlowMotion());
    zoomShown = zoomClosing ? std::max(0.0f, zoomShown - step) : std::min(1.0f, zoomShown + step);
    if (zoomClosing && zoomShown <= 0.0f) {
        EndCoverZoom();
        return;
    }
    const ZoomArt art = ZoomArtFor((*items)[zoomItem].id, CoverName((*items)[zoomItem]), zoomBack);
    if (!art.data) {
        EndCoverZoom();
        return;
    }
    // One curve both ways, so a zoom sent back halfway up turns round
    // where it is.
    const float e = riftwii::wii::transition::Ease(zoomShown);
    const int alpha = GetAlpha();
    // From the cover as its tile draws it (lit, a little larger), or the
    // box as the shelf drew it, to the middle of the screen.
    float fromW, fromH, fromCx, fromCy;
    if (zoomSlot >= 0) {
        const float tileScale = slots[zoomSlot].scale * CoverScale();
        fromH = riftwii::kCoverHeight * tileScale;
        fromW = riftwii::kCoverWidth * tileScale;
        fromCx = TileX(zoomSlot) + Geo().tileW / 2.0f;
        fromCy = TileY(zoomSlot) + Geo().tileH / 2.0f;
    } else {
        fromH = zoomFromH;
        fromW = zoomFromH * art.aspect;
        fromCx = zoomFromX;
        fromCy = zoomFromY;
    }
    const float toH = kZoomHeight, toW = kZoomHeight * art.aspect;
    const float w = fromW + (toW - fromW) * e, h = fromH + (toH - fromH) * e;
    const float cx = fromCx + (320.0f - fromCx) * e, cy = fromCy + (240.0f - fromCy) * e;
    const float x = cx - w / 2.0f, y = cy - h / 2.0f;
    Menu_FillWholeScreen((GXColor){0, 0, 0, static_cast<u8>(kZoomDim * e * alpha / 255)});
    // A soft shadow under it, as if lifted off the screen, growing with it.
    const float m = riftwii::kShadowMargin;
    const float drop = 8.0f * e;
    skin::DrawNine(skin::dropShadow9, x - m + 2, y - m + drop, w + 2 * m - 4, h + 2 * m, riftwii::kShadowCorner,
                   static_cast<int>(alpha * e));
    if (art.madeUpBack) DrawMadeUpBoxBack(art.data, (*items)[zoomItem].hue, x, y, w, h, alpha);
    else skin::DrawRgb5a3Part(art.data, art.texW, art.texH, art.u0, art.u1, x, y, w, h, alpha);
}

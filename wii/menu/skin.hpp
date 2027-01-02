// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <string>

#include "libwiigui/gui.h"
#include "riftwii/mem2ledger.hpp"

// The menu's look: a light, Wii-Menu-like theme drawn by RiftWii itself.
// Every panel, tile, button, icon and the pointer is painted once at start
// on the software canvas (riftwii/canvas.hpp) into GX textures in MEM2, so
// the menu ships no artwork files and the GPU only blits. A theme
// (wii/menu/menutheme.hpp, docs/THEMES.md) changes the colours below and may
// replace any painted picture with its own PNG.
namespace riftwii { struct QrCode; }

namespace riftwii::wii::skin {

void DrawTitleBand(int height, int alpha = 255);
void DrawControlsBand(int alpha = 255);
void DrawQr(const QrCode& code, float left, float top, int module, int alpha = 255);

// So callers can write skin::Mem2Part::Covers.
using riftwii::Mem2Part;
using riftwii::Mem2PartBytes;

// The theme's colours: RiftWii's own until Init() reads the theme.
extern GXColor kInk, kInkSoft, kInkDim, kClock, kAccent, kAccentInk, kWarn;
extern GXColor kTextOnAccent;  // text on the accent or on a game's colour
extern GXColor kBar, kDivider, kScrollTrack, kScrollThumb, kBadge;
extern GXColor kShelfWood, kShelfEdge;  // Home's shelf: the plank's top and front
extern GXColor kCard;  // tiles', buttons' and panels' colour
extern GXColor kChipOn, kChipOff, kChipOffEdge;  // the option chips' (and the search keys') fill and edge
// Always white (a QR code's background).
constexpr GXColor kWhite = {255, 255, 255, 255};

struct Tex {
    u8* data = nullptr;
    int w = 0, h = 0;
};

// Built by Init(); each has a transparent margin for its shadow or glow.
extern Tex keys[4];                      // 40x40 search keys (riftwii::paint_key), nine-sliced
extern Tex card9;                        // 64x64 card (riftwii::paint_card9), nine-sliced
extern Tex dropShadow9;                  // 64x64 soft shadow (riftwii::paint_drop_shadow9), nine-sliced
extern Tex channelFrame9, channelFrameOver9;  // 80x80 channel frames (riftwii::paint_channel_frame9), nine-sliced
extern Tex channelCard9, channelCardOver9;    // the same with the card within (a channel without an icon)
// The channel frames' corners (Settings()' channel_corners over the theme's
// corners): painted again for `choice`, on the menu thread. ChannelCorners()
// is the radius multiplier the frames now have, for the icons' clip.
void SetChannelCorners(const std::string& choice);
float ChannelCorners();
extern Tex label9;                       // 48x44 a lit channel's name pill (riftwii::paint_label9), nine-sliced
// A controller's picture (Kenney's Input Prompts, riftwii/inputicons.hpp)
// in the theme's glyph colour, 40x40; a game pad for one without its own.
const Tex& ControlIcon(const std::string& type);
// The theme's picture `name` (riftwii/theme.hpp's list): the theme's PNG or
// RiftWii's own. One the menu does not load at start is read now and kept.
// A Tex without data for an unknown name or a wall.
const Tex& Picture(const std::string& name);
// The disc drive's 3D case, 176x248 RGBA8 like a GameTDB 3D cover (the
// 3D covers view): the theme's disc_case3d.png, else RiftWii's own
// (wii/assets/disc_case3d.png). Read the first time it is asked for;
// no data if neither can be read.
const Tex& DiscCase3d();
// A button's picture ("A", "B", "+", "-", "1", "2", "HOME", "C", "Z") at
// `size` x `size`, or a Tex without data for a button that has none.
const Tex& ButtonIcon(const std::string& button, int size);
extern Tex discShadow;                   // 96x96 round soft shadow (riftwii::paint_disc_shadow)
extern Tex capsule9;                     // 48x48 outlined black capsule, nine-sliced
// The D-pad's highlight behind a round button `size` across (80, 48 or 40:
// riftwii::paint_round_focus), drawn about the button's middle; nullptr for
// another size.
const Tex* RoundFocus(int size);
// A theme with home_menu = ios6 (HomeIos6): the HOME Menu's red button,
// its Close and the linen behind it.
extern Tex homeBtnDanger, homeBtnDangerOver;  // 264x88, as homeBtn
extern Tex iosClose, iosCloseOver;            // 128x48: a 120x40 button at 4,4
extern Tex linen;                             // 64x64, repeating
bool HomeIos6();
// Reads the theme's walls for the menu's shape now (16:9 or 4:3), the
// first time each is needed; after the shape changes.
void EnsureBackgrounds();
// Home is shown (the theme's background), or another screen (its
// background_plain, when it has one). Also takes Home's view (Settings()'
// home_tiles) for its wall: called on the menu thread whenever either
// changes, so the GUI thread never reads the settings.
void SetOnHome(bool home);
extern Tex noticeIcon[2];                // 28x28 Home's notice signs: news, error
extern Tex clockDigits;                  // 308x44: Home's clock figures 0-9 and the colon, 28 apart
extern Tex tile, tileOver;               // 134x84 game tiles, drawn at -7,-7
extern Tex tileEmpty;                    // 134x84 an empty place, drawn at -7,-7
extern Tex coverTile, coverTileOver;     // 80x112 cover tiles, drawn at -7,-7
extern Tex shelfPlank;                   // 256x64 RGBA8: the plank's top, then its front edge
extern Tex roundBtn, roundBtnOver;       // 76 round buttons, drawn at -2,-2
extern Tex pill, pillOver;               // 244x52 buttons, drawn at -4,-4
extern Tex pillPrimary, pillPrimaryOver;
extern Tex homeBtn, homeBtnOver;        // 248x72 HOME Menu buttons, drawn at -8,-8
extern Tex chipOff, chipOn;              // 208x30 option chips, drawn at -2,-3
extern Tex rowFocus;                     // 548x44 highlighted list row
extern Tex stepBack, stepBackOver, stepForward, stepForwardOver;  // 34 round arrow buttons, drawn at -4,-4
extern Tex switchOn, switchOff;          // 60x30 On/Off switches, drawn at -3,-4
extern Tex panelGame, panelSettings;     // 572x232 and 572x276 white panels, drawn at -4,-4
extern Tex popup;                        // 572x276 popup box, as the Wii Menu's (bands top and bottom), drawn at -4,-4
extern Tex bar;                          // 640x124 bottom bar
extern Tex bannerStripes;                // 640x192 overlay for the game banner
extern Tex arrowLeft, arrowLeftOver, arrowRight, arrowRightOver;  // 44 page arrows, drawn at -2,-2
extern Tex scrollUp, scrollUpOver, scrollDown, scrollDownOver;    // 34 list scroll arrows, drawn at -4,-4
extern Tex iconDrives, iconGear, iconSearch;  // 28x28
extern Tex layoutIcons[6];               // 28x28: covers, 3D, carousel, shelf, channels, names
extern Tex iconStar, iconStarOn;         // 28x28 the banner screen's favourite button: off, on
extern Tex discCase;                    // 128x176 RGBA8: the disc drive's box (covers, shelf)
extern Tex blankCover;                  // 160x224 RGBA8: a game's cover without art (madecover.hpp)
extern Tex blankBack;                   // 160x224 RGBA8: its box's back, a theme's own only (gui_shelf.cpp)
extern Tex iconDisc;                     // 40x40, the Disc drive tile's picture
extern Tex iconStore;                    // 28x28, the Rift Store's button on Home's bar
// The Disc Channel with no disc in (Channels view): its 64x64 face, stretched
// over the tile, and its 64x76 silver disc with the reflection under it.
extern Tex discChannel, discChannelDisc;
// The game page's and Settings' tiles (wii/menu/gui_tiles.hpp), 64x64
// nine-sliced with corner kTileCorner: plain, lit, primary, primary lit.
extern Tex tile9, tile9Over, tile9Primary, tile9PrimaryOver;
constexpr float kTileCorner = 24.0f;
extern Tex promptButton;                 // 24x24, a button's badge in the prompts bar
// 28x28 tile icons.
extern Tex iconPlay, iconMods, iconCheats, iconSaves, iconInfo, iconHelp, iconPicture, iconControllers,
    iconOnline, iconHome, iconSound, iconPower, iconExit;
// 28x28 Home's Show choices: Wii games, GameCube games.
extern Tex iconWii, iconGameCube;
extern Tex hand[4];                      // 96x96 pointers, fingertip at the centre
extern Tex background;                   // 640x480, a theme's (else none: GuiBackdrop paints)
// 856 across, a theme's for a widescreen menu (else none: the 640 ones are
// mirrored outward, DrawExtended).
extern Tex backgroundWide, barWide;

// Takes `bytes` of MEM2, 32-byte aligned, for the rest of the menu phase;
// nullptr when MEM2 is full. `part` is who holds it, for the memory log's
// "MEM2 by part" line (riftwii/mem2ledger.hpp).
u8* Mem2Alloc(std::size_t bytes, Mem2Part part = Mem2Part::NotNamed);
// Return a live Mem2Alloc block with its original size, in any order.
bool Mem2Release(u8* block, std::size_t bytes);

// A page keeps its block between visits if the arena cannot take it back.
struct PageBlock {
    u8* data = nullptr;
    std::size_t bytes = 0;

    bool Ensure(std::size_t need, Mem2Part part);
    std::size_t GiveBack();
};

// How much of MEM2 each part holds now (the memory log's "MEM2 by part").
Mem2PartBytes Mem2Parts();
// For the memory log, sampled with interrupts off alongside the arena ends.
std::size_t Mem2ReusableBytes();
// MEM2 the arena keeps free for the menu's heap, which grows into the same
// arena from its low end. What a feature takes for the rest of the session
// late in it has to stop short of this: the covers' slots (covers.cpp) and
// the Wii Menu's sounds and music turned on in Settings (wiimenusounds.cpp).
constexpr std::size_t kMem2KeptForHeap = 12u << 20;
// MEM2 still free at the arena's low end, where the heap can grow (the
// menu's own reusable gaps not counted).
std::size_t Mem2Free();

// A hover name's rounded box (riftwii/skinpaint.hpp), `w` x `h` plus
// its shadow's margin; painted once per size and kept.
Tex HintBox(int w, int h);
// The Mods page's picture popup's card, `w` x `h` plus the same margin.
Tex ArtFrame(int w, int h);

// Reads the theme (wii/menu/menutheme.hpp), then paints or loads every picture.
void Init();
// Reads the theme and takes its colours only, no pictures: for a screen
// drawn before (or without) the menu, such as a restart's launch screen.
void LoadThemeColors();

// A colour of the tile palette for a game ID (stable across runs).
GXColor HueFor(const std::string& id);
// The theme's banner_tint (its alpha says how much of it is mixed in).
GXColor BannerTint();

// `alpha` 0-255; `scale` about the texture's centre.
void Draw(const Tex& t, float x, float y, int alpha = 255, float scale = 1.0f);
// `t` stretched to w x h at (x, y), its `corner`-wide edges kept as they are.
void DrawNine(const Tex& t, float x, float y, float w, float h, float corner, int alpha = 255);
GXColor WithAlpha(GXColor c, int alpha);
enum class QuadTransform { Scale, Turn };
void DrawCentredQuad(float x, float y, float width, float height, int alpha, QuadTransform transform, float value);
// A w x h RGB5A3 texture (a cover, wii/menu/covers.hpp), like Draw.
void DrawRgb5a3(const u8* data, int w, int h, float x, float y, int alpha = 255, float scale = 1.0f);
// Columns u0..u1 (0 to 1) of a w x h RGB5A3 texture, drawn smoothed into
// the dw x dh box at (x, y): the front of a game's box (wii/menu/boxart.hpp).
// With `opaque`, solid whatever the texture's alpha (a stored cover's
// rounded-off corners, where the cover stands in for a square case).
void DrawRgb5a3Part(const u8* data, int w, int h, float u0, float u1, float x, float y, float dw, float dh,
                    int alpha = 255, bool opaque = false);
// The whole w x h RGB5A3 texture drawn smoothed into the dw x dh box at
// (x, y), turned `angle` radians (clockwise on the screen) about the box's
// middle: the disc held up close, spinning.
void DrawRgb5a3Turned(const u8* data, int w, int h, float x, float y, float dw, float dh, float angle,
                      int alpha = 255);
// Texels [u0, u1) x [v0, v1) of a w x h RGB5A3 texture drawn at (x, y),
// dw x dh, its colour multiplied by `top` along the top edge and `bottom`
// along the bottom (a darkening gradient, or a fade); `opaque` as above.
void DrawRgb5a3Region(const u8* data, int w, int h, float u0, float v0, float u1, float v1, float x, float y, float dw,
                      float dh, GXColor top, GXColor bottom, bool opaque = false);

// Whether the menu is drawn for a 16:9 TV (Menu_SafeArea wider than 640).
bool WideMenu();

// `t` at x, y, 1:1, and the rectangle [left, right) x [top, bottom) around
// it filled with mirror images of its edges: its first and last `bandX`
// columns going outward, back and forth, then its first and last `bandY`
// rows the same way. Mirrored, an edge meets its own copy, so no seam
// shows and nothing is stretched. A band of 0 leaves that side empty.
void DrawExtended(const Tex& t, float x, float y, float left, float top, float right, float bottom, int bandX,
                  int bandY);

// The striped light background, drawn under every screen.
class GuiBackdrop : public GuiElement {
public:
    GuiBackdrop();
    void Draw() override;

private:
    void DrawBackdrop();
};

}  // namespace riftwii::wii::skin

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "libwiigui/gui.h"
#include "riftwii/homeinput.hpp"
#include "riftwii/settingsfile.hpp"
#include "skin.hpp"
#include "gui_motion.hpp"

namespace riftwii::wii {
// Consume one line at spaces or after hyphens, splitting long words only at character boundaries.
std::string TakeTitleLine(GuiText& measure, std::string& rest, int widthLimit, bool* split = nullptr);
}  // namespace riftwii::wii

// A game's box on the shelf, in the shelf's own terms: where it stands
// (x along the shelf, z out of it), how far it is turned and lifted.
struct ShelfFlight {
    std::string id;
    // The tile's CoverName: a profile's made-up cover is kept under its
    // key, not the game's ID. Empty: the ID's.
    std::string coverName;
    GXColor hue = {0, 0, 0, 255};
    GXColor caseColour = {255, 255, 255, 255};  // GridItem's
    float x = 0, z = 0, turn = 0, lift = 0;
};
// The box flying between the shelf and a spot on screen (the game page's
// cover, toX..toH in menu units), `e` of the way (0 to 1; `reverse`: from
// the spot back to `from`). Drawn over everything, then the 2D view back.
void DrawShelfFlight(const ShelfFlight& from, float toX, float toY, float toW, float toH, float e, int alpha,
                     bool reverse);
// The focused box's place (where a game coming back from its page lands).
ShelfFlight ShelfFocusedPose(const std::string& id, GXColor hue, GXColor caseColour);
// The shelf leaves this game's place empty while its box flies ("" none).
void SetShelfFlying(const std::string& id);
// A box's back made up from its cover (as the shelf makes one up without
// GameTDB's full scan), flat at x, y, w x h on screen: the cover zoom of a
// box turned round.
void DrawMadeUpBoxBack(const u8* cover, GXColor hue, float x, float y, float w, float h, int alpha);
// The game's box up close on its page (the cover close-up), in 3D: its
// middle at (cx, cy) in menu units, `height` tall where its front would
// stand facing you, turned `yaw` radians about its upright axis (0: the
// front towards you, positive: turned to your right, pi: its back) and
// tipped `pitch` radians (positive: its top towards you). `disc`, GameTDB's
// picture of the game's disc (RGB5A3, discW x discH, round), slides out of
// the case's open edge `discOut` of the way (0: inside, 1: out but for its
// last part) and is turned `discTurn` radians. Drawn over everything, then
// the 2D view back.
struct BoxInspectPose {
    std::string id;
    std::string coverName;  // as ShelfFlight's
    GXColor hue = {0, 0, 0, 255};
    GXColor caseColour = {255, 255, 255, 255};
    float cx = 320, cy = 240, height = 206, yaw = 0, pitch = 0;
    const u8* disc = nullptr;
    int discW = 0, discH = 0;
    float discOut = 0, discTurn = 0;
};
void DrawBoxInspect(const BoxInspectPose& pose, int alpha);
// How far to move the box's middle to your left so that it and its disc,
// `discOut` of the way out, stay centred together: the disc comes out of
// the open edge, which points right with the front towards you and left
// with the back (negative: move right).
float BoxInspectDiscShift(float yaw, float height, float discOut);

struct GridItem {
    std::string title;  // the display name, fitted to the tile
    std::string id;     // shown small under the title; the cover's game
    // What Home keys the tile on (focus, favourites, history): the game ID,
    // or a profile's "<game ID>@<slug>" (riftwii/profiles.hpp).
    std::string key;
    std::string badge;  // DISC, USB, SD, GC (a GameCube game, on the SD card)
    bool mods = false;  // packs exist for this game
    bool to_build = false;  // a GameCube game still to be made from its patch
    // One of the game's profiles: its picture in the tile's top right corner.
    bool profile = false;
    GXColor hue = {90, 90, 100, 255};
    // The colour of the game's case on the shelf, as on a real one: the
    // player's, GameTDB's (its database on the card, else the built-in
    // list) for its exact ID, or its console's
    // (riftwii/casecolour.hpp's resolve_case_colour).
    GXColor caseColour = {255, 255, 255, 255};
};

// The name a tile's 2D cover is asked by (covers.hpp): a mod's tile asks by
// its key, so the player's own riftwii/covers/<game ID>@<slug>.png shows on
// it (else the game's cover). An app asks by its folder key, resolved to
// its metadata/folder PNG or its GameTDB cover by homebrewart.hpp.
inline const std::string& CoverName(const GridItem& item) {
    return item.profile || item.key.compare(0, 4, "app:") == 0 ? item.key : item.id;
}

// The tile's made-up cover (madecover.hpp): its name on a blank cover, for
// a game with no cover, or nullptr until it is made. Not for the disc drive.
// `textBottom` reserves any overlaid labels, in stored cover pixels.
const u8* MadeUpCoverFor(const GridItem& item, int textBottom = 95);

// Formatted metadata line under the focused game's title (source, region,
// play count, mods): shared by the shelf and the covers grid.
std::string GameCaptionInfo(const GridItem& item);

// The home screen's games: a page of 12 tiles like the Wii Menu's
// channels, either names (4x3 wide tiles) or box art (6x2 covers, the
// lit game's name under them; a game without a cover shows its name), or
// a shelf of game boxes standing spine out, the focused one pulled out
// and turned to show its cover (wii/menu/gui_shelf.cpp).
// Point and press A, or move the focus with the D-pad; stepping past the
// left or right column, or the arrows at the sides, turns the page. The
// widget covers the whole screen and lays tiles out itself.
class GuiGameGrid : public GuiElement {
public:
    static constexpr int kPerPage = 12;

    explicit GuiGameGrid(int homeBarTop);
    ~GuiGameGrid() override;
    void SetItems(const std::vector<GridItem>* items);  // must outlive the grid
    // Covers (6x2) or names (4x3).
    void SetCovers(bool on);
    bool Covers() const { return covers && !shelf; }
    // The shelf instead of either (covers drawn on its boxes' fronts).
    void SetShelf(bool on);
    bool Shelf() const { return shelf; }
    // With the shelf on: its boxes fanned out along an arc, every one
    // showing its front, the focused one forward in the middle (no plank).
    void SetCarousel(bool on);
    // With the shelf on: GameTDB's 3D covers (pictures of the cases, not
    // models) along the top of a big wheel turning under the screen: past
    // the last game comes the first. The focused one stands largest at
    // the top, the others smaller and leaning as they go down its sides.
    void SetRing(bool on);
    bool Ring() const { return ring; }
    // A 3D cover was stored for `id`: draw it from now on.
    void Cover3dArrived(const std::string& id);
    // The shelf's games near the focus, nearest first: whose boxes to fetch.
    std::vector<int> ShelfWanted() const;
    // A box was stored for `id`: draw it from now on.
    void BoxArrived(const std::string& id);
    // Channels: the names' 4x3 tiles, each showing the game's own animated
    // icon from its banner when `icon` draws one (item index, the box to
    // fill in screen pixels, alpha); a game without one shows its name.
    struct IconBox {
        float x, y, w, h;                         // where the icon goes (may stick out of the tile)
        float clipX, clipY, clipW, clipH, radius;  // the tile's inside, with its round corners
        int alpha;
    };
    using IconDrawer = std::function<bool(int index, const IconBox& box)>;
    void SetChannels(bool on, IconDrawer icon);
    void SetChannelBackdrop(bool on) { channel_backdrop = on; }
    bool Channels() const { return channels; }
    // A profile's tile: its picture (item index), an RGBA8 texture `side`
    // texels square, drawn in the tile's corner; nullptr when it has none:
    // Channels shows the Mods icon there, Names and Covers nothing. Not on
    // the shelf.
    using PictureSource = std::function<const u8*(int index)>;
    void SetPictureSource(PictureSource source, int side) {
        pictureSource = std::move(source);
        pictureSide = side;
    }
    // Roomy spacing: names and channels smaller, with wider gaps and sides
    // (grid_spacing = roomy). Covers and the shelf keep their own sizes.
    void SetRoomy(bool on);
    // Channels: the neighbouring pages' nearest columns at the screen's
    // sides (page_peek), read from the settings when Home is built: the
    // GUI thread asks every frame, so not from the settings' string.
    void SetPagePeek(bool on);
    // The items on the page shown: whose icons to have ready.
    int PageFirst() const { return page * kPerPage; }
    // A cover was stored for `id`: draw it from now on.
    void CoverArrived(const std::string& id);
    // B held for something else (Home's random game on the search button):
    // letting go of it is not the jump to the next letter.
    void ForgetLetterPress();
    // Home's genres: B held (L on a GameCube controller) with Down or Up
    // steps to the next or the previous genre instead of turning a page,
    // in any Home order; held, they keep stepping. The step since the last
    // call: 1, -1, or 0. GenreHeld: B is still held since the last step
    // (Home shows the genres until it is let go).
    void SetGenreKeys(bool on) { genreKeys = on; }
    int TakeGenreStep();
    bool GenreHeld() const { return genreHeld; }
    // B (L on a GameCube controller) held: the letters' and genres' button.
    static bool LettersHeld(GuiTrigger* t);
    // Home's bar below the grid (riftwii/barfocus.hpp). While it has the
    // D-pad (ParkKeys), the grid lights no tile and leaves the D-pad and A
    // alone; its page, letter and genre buttons still work.
    void ParkKeys(bool on) { parked = on; }
    bool HasTiles() const { return Count() > 0; }
    // Whether Down has a tile to go to from the focused one (never on the
    // shelf: its Down goes to the bar).
    bool CanStepDown() const {
        return !shelf && focus % kPerPage + Cols() < kPerPage && focus + Cols() < Count();
    }
    // Counts pages turned and letters jumped to by a button: the player has
    // moved in the grid, which takes the keys back from the bar.
    unsigned Moves() const { return moves; }
    // Keeps the focus on `index` (and its page).
    void Focus(int index, bool crossfade = true);
    int FocusedIndex() const { return focus; }
    // Where a game's tile (or box, on the shelf) is on screen, when it is
    // shown: what a transition zooms from.
    bool TileRect(int index, float& x, float& y, float& w, float& h) const;
    bool ShelfFlightFrom(int index, ShelfFlight& out) const;  // the box as last drawn
    int Page() const { return page; }
    int Pages() const;
    // Whether the player has pressed a button or pushed a stick on any
    // controller since the program started (Update sees every frame's
    // input). The pointer moving does not count, nor does a focus the menu
    // or the hover sets. Set on the GUI thread, read by the menu's.
    static const riftwii::PlayerActed& Acted() { return acted; }
    // The item A was pressed on since the last call, or -1.
    int GetClicked();
    // Moving games (Home order: Your order), as the Wii Menu moves its
    // channels: hold B (L on a GameCube controller) and press A on a game
    // to pick it up. Pointing, it follows the pointer while A stays held,
    // the other tiles making room where it would land; held over a page
    // arrow or past the tiles' sides it turns the page; letting go of A
    // puts it down. Without a pointer the D-pad (and - and +) moves it, A
    // puts it down and B puts it back. Not on the shelf. The first `fixed`
    // tiles stay where they are (the disc drive's).
    void SetMovable(bool on, int fixed);
    // True once after B+A on a tile that can't be moved here, for the
    // notice that says why.
    bool TakeBlockedMove();
    bool Carrying() const { return carryFrom >= 0; }
    bool CarryingWithPointer() const { return carryFrom >= 0 && carryPointer; }
    // The game put down since the last call moved from `from` to `to`
    // (indices into the list). The caller moves it in the list as well,
    // in the same halt of the GUI: until then the grid shows it moved.
    bool TakeMove(int& from, int& to);
    // Covers: 1 or 2 on a Wii Remote pointing at a cover zooms that cover
    // up large in the middle of the screen, the rest dimmed behind it; 1,
    // 2, A or B zooms it back down into its tile. While it is up those
    // presses are the zoom's only (not the View or Settings button's). A
    // tile without a cover leaves 1 and 2 to the bar. On the shelf and the
    // carousel it is a box pointed at, its back if it is the focused box
    // turned round (Up). Drawn by
    // GuiCoverZoom, over everything else on Home.
    bool CoverZoomed() const { return zoomItem >= 0; }
    void DrawCoverZoom();
    void Draw() override;
    void Update(GuiTrigger* t) override;

private:
    const int homeBarTop;

    struct Slot {
        GuiText* lines[4];
        GuiText* id;
        GuiText* badge;
        GuiText* mods;
        float scale = 1.0f;
        int nameLines = 2;  // a name tile's lines: more, and smaller, for a long name
        riftwii::wii::HoverSwell swell;
    };
    struct Geometry {
        int cols, tileW, tileH, left, top, gapX, gapY;
    };
    const Geometry& Geo() const;
    float CoverScale() const;       // stored cover to tile, allowing room for the side pages
    float Stretch() const;          // how much wider Channels is drawn on a widescreen menu (1 otherwise)
    float IconScale() const;        // a channel's icon against its own size (1 unless roomy)
    mutable Geometry stretched{};   // Geo()'s, when stretched
    mutable Geometry coverGeo{};    // Geo()'s for covers (their size follows the menu's width)
    mutable Geometry channelGeo{};  // Geo()'s for channels (in pixels: the icons drawn one texel to a pixel)
    int CoverCaptionY() const;      // the lit game's name, under the covers or channels
    int CoverCardY(bool hasInfo) const;  // the covers' name card's top (its sheet starts 2 lower)
    int captionPoints = 0;          // the covers' name card's title size, for the game in captionFor
    int ArrowX(int dir) const;      // a page arrow's left edge (-1 left, +1 right)
    void DrawTilePicture(const riftwii::wii::skin::Tex& t, float x, float y, int alpha, float scale) const;
    int Cols() const { return Geo().cols; }
    int TileX(int slot) const;
    int TileY(int slot) const;
    int ArrowY() const;
    int Count() const { return items ? static_cast<int>(items->size()) : 0; }
    // `text` in at most `lines` lines of `width` at the measure's size; the
    // last one cut with an ellipsis when it is longer still.
    // wrapCut says whether the last call had to cut it, wrapSplit whether
    // a word too long for a line was broken inside it.
    std::vector<std::string> Wrap(const std::string& text, int width, int lines);
    bool wrapCut = false;
    bool wrapSplit = false;
    std::string Fit(const std::string& text, int width);
    void Layout();  // fits the visible titles
    void TurnPage(int delta);
    // Letters, as WiiFlow does: B held (L on a GameCube controller) with
    // right or left goes to the first game of the next or the previous
    // letter, wrapping round; with down or up, a page (a genre on Home,
    // GenreKeys). B pressed alone goes
    // to the next letter when it is let go; L alone pages left. True while
    // B is held: the directions are the letters', not the focus's.
    bool LetterKeys(GuiTrigger* t);
    // B (or L) let go after this is no letter: it was another control's.
    void LettersDone(GuiTrigger* t);
    int LetterTarget(int dir) const;
    // B held with Down or Up while genreKeys is on (SetGenreKeys).
    bool GenreKeys(GuiTrigger* t);
    bool genreKeys = false;
    bool parked = false;  // ParkKeys
    unsigned moves = 0;   // Moves
    int genreStep = 0;  // waiting for TakeGenreStep
    bool genreHeld = false;
    int genreChan = -1;  // the controller that stepped
    bool letterHeld[4] = {};
    bool letterPadHeld[4] = {};  // L alone pages on release; B alone jumps letters
    bool padPageHeld[4] = {};    // starts a fresh L click even while carrying a tile
    riftwii::HomeShoulderPages padPages[4], classicPages[4];
    int ShoulderPage(GuiTrigger* t);
    float shelfStepHeldMs[4] = {};  // how long + or - has been held on the shelf, per controller
    bool letterUsed[4] = {};
    // The letter a jump went to, shown large over the games for a moment
    // so a press of B reads as "on to M" rather than a random hop.
    void ShowLetter(int item);
    void DrawLetter(int alpha);
    GuiText* letterText = nullptr;
    int letterFrames = 0;
    int SlotAt(int x, int y) const;
    // Moving a game (SetMovable). carryFrom is its index in the list,
    // carryTo the place it would land; the tiles between them shift by one.
    bool movable = false;
    bool blockedMove = false;
    int fixedFirst = 0;
    int carryFrom = -1, carryTo = -1, carryChan = -1;
    bool carryPointer = false;  // following a pointer (else the D-pad's)
    bool carryDropped = false;  // put down, waiting for TakeMove
    float carryX = 0, carryY = 0;  // the pointer, where the game hangs from
    int edgeFrames = 0;            // how long the pointer has waited at a side
    // The item each slot shows, with a game picked up (its own index for
    // the place it would land).
    int ItemAt(int slot) const;
    int ShownItem(int index) const;  // the same for any place in the list (a peeking page's)
    bool CarryKeys(GuiTrigger* t, int shoulderPage);
    void CarryTo(int index);
    void PutDown();
    int NearestIndex(int x, int y) const;  // the place under (or nearest) a pointer
    // Tiles glide to their new places: each slot's offset from it, eased
    // away, and the item it showed last frame (-1 none).
    float shiftX[kPerPage] = {}, shiftY[kPerPage] = {};
    int shownItem[kPerPage];
    int shiftPage = -1;  // the page they were measured on
    void EaseShifts();
    int BaseX(int slot) const;  // a slot's place, without the slide or the glide
    int BaseY(int slot) const;
    void DrawEmptyPlace(float x, float y, int alpha) const;
    int ArrowAt(int x, int y) const;  // -1 left, +1 right, 0 none
    void DrawNameTile(int index, Slot& s, float x, float y, bool on, int alpha);
    // Channels: the game's icon (or the disc drive's disc) in its channel
    // at (x, y); false when it has neither (its name is drawn instead).
    bool DrawChannelTile(int index, float x, float y, float scale, bool on, int alpha);
    void DrawDiscChannel(const IconBox& box, float cx);
    // Channels, page_peek on: the pages either side, their nearest column
    // showing at the screen's sides, dimmed, carried along by a page turn.
    bool PagePeek() const;  // SetPagePeek's, in Channels only
    float PageStride() const;  // one page to the next, in menu units
    int PeekAlpha(float x, int alpha) const;  // a tile at x: dimmed the further out of the page's columns
    void DrawNeighbourPages(int alpha);
    void DrawCoverTile(int index, Slot& text, float x, float y, float scale, bool on, int alpha);
    void DrawCoverCaption(int alpha, int shown);
    // The cover zoom (CoverZoomed). zoomItem is the game zoomed (-1 none),
    // zoomSlot its tile (-1 on the shelf, which zooms from the box's middle
    // and height, zoomFrom*); zoomBack shows the box's back. zoomShown runs
    // from 0 (in its tile) to 1 (up), towards 0 once zoomClosing, at the
    // pace of the time between frames.
    bool CoverZoomKeys(GuiTrigger* t);
    void EndCoverZoom() { zoomItem = zoomSlot = -1; }
    int zoomItem = -1, zoomSlot = -1;
    bool zoomClosing = false, zoomBack = false;
    float zoomFromX = 0.0f, zoomFromY = 0.0f, zoomFromH = 0.0f;
    float zoomShown = 0.0f;
    u64 zoomLastFrame = 0;
    void PrefetchCovers();
    void ReadAllCovers();
    // The shelf (wii/menu/gui_shelf.cpp).
    struct BoxPose {
        float x = 320.0f, z = 0.0f, turn = 0.0f, lift = 0.0f;
        bool placed = false;
        bool hadBox = false;  // full art on the last draw of this tile
        riftwii::wii::HoverSwell hover;
    };
    struct SpineRect {
        int index;
        float x0, y0, x1, y1;
        bool quad = false;
        float cornerX[4] = {}, cornerY[4] = {};
    };
    void StepShelfPixels(float& pixels);
    void AdvanceShelf();
    void ChooseShelfBox(int index);
    void DrawShelf(int alpha);
    void DrawRing(int alpha);
    void DrawShelfCaption(int alpha);
    void UpdateShelf(GuiTrigger* t);
    void ShelfStep(int delta);
    // The same for a button: counted in `moves` when the shelf moved.
    void ShelfStepByButton(int delta);
    int ShelfHit(int x, int y) const;
    std::vector<BoxPose> poses;
    std::vector<SpineRect> spineRects;  // the boxes as last drawn, nearest last
    // A box without its art: where its name goes up its spine.
    struct SpineLabel {
        int index;
        float x, y0, y1, width;
        bool paper;  // a spine to go with a made-up cover, not bare plastic
    };
    // Reused every frame: the boxes in drawing order, the names to write.
    std::vector<int> shelfOrder;
    std::vector<int> shelfOutward;  // the boxes in reach, from the focus outwards (DrawShelf)
    std::vector<SpineLabel> spineLabels;
    GuiText* spineText = nullptr;       // a box without its art: the name up its spine
    // Each name is measured again only when its title, room or size changes.
    struct SpineFit {
        std::string title;
        std::string text;
        int room = 0;
        int fontSize = 0;
    };
    std::vector<SpineFit> spineFit;
    bool shelf = false;
    bool carousel = false;
    bool ring = false;
    float ringPos = 0.0f;  // the ring's turn, in games (0 to Count()), following the focus
    bool ringPlaced = false;
    int shelfHover = -1;                // the box a pointer is on
    // The focused box turned round to its back (Up), for that box
    // only; elapsed time in nominal 60 Hz frames (the sway and backdrop
    // keep the same pace at 50 Hz).
    bool shelfFlip = false;
    int shelfFlipFor = -1;
    float shelfStill = 0;
    float shelfClock = 0;
    // A held direction speeds up: the steps that came close together.
    u64 shelfLastStep = 0;
    int shelfStreak = 0;
    // The pointer with A held drags the shelf sideways; let go moving, it
    // glides on and slows down.
    bool dragArmed = false, dragging = false;
    int dragPress = -1;  // the box A went down on
    int dragChan = -1;   // the controller dragging (Update runs once for each)
    float dragStartX = 0, dragLastX = 0, dragAccum = 0, dragSpeed = 0;
    float glide = 0, glideAccum = 0;
    GuiText* captionInfo = nullptr;  // under the shelf's name: where the game is, its region, play count, mods
    int infoFor = -1;
    bool channels = false;
    bool channel_backdrop = false;
    bool roomy = false;  // grid_spacing = roomy
    IconDrawer iconDrawer;
    PictureSource pictureSource;
    int pictureSide = 0;
    const u8* ProfilePictureOf(int index) const;
    // A profile's picture in the corner of tile `slot` (drawn at `scale`).
    void DrawProfilePicture(int slot, float scale, int alpha);
    float ProfilePictureSize() const;
    // What ReadAllCovers last gave the loader.
    const std::vector<GridItem>* readAllItems = nullptr;
    int readAllCount = -1;
    std::string readAllFirst, readAllLast;
    int turning = 1;  // the way the pages last turned: +1 or -1

    const std::vector<GridItem>* items = nullptr;
    Slot slots[kPerPage];
    // The page turned away from, its names as laid out (Channels and Covers with
    // page_peek on draws it sliding away, then beside the page).
    Slot leaving[kPerPage];
    int leavingPage = -1;
    bool pagePeek = false;
    GuiText* measure;
    GuiText* caption;    // covers and channels: the lit game's name
    int captionFor = -1;
    GuiSound* soundOver;
    GuiSound* soundClick;
    bool covers = false;
    static riftwii::PlayerActed acted;
    int page = 0;
    float slide = 0.0f;  // the page's offset while it slides in
    int focus = 0;       // item index
    int hover = -1;      // slot under a pointer, -1 when none
    float arrowLift[2] = {};
    int arrowHover = 0;
    int clicked = -1;
    bool laidOut = false;
};

// The grid's zoomed cover (GuiGameGrid::DrawCoverZoom), as an element of
// its own: appended last to Home's window, so the cover comes up over the
// bar and its buttons, which the grid is drawn under.
class GuiCoverZoom : public GuiElement {
public:
    explicit GuiCoverZoom(GuiGameGrid& grid) : grid(grid) {}
    void Draw() override { grid.DrawCoverZoom(); }

private:
    GuiGameGrid& grid;
};

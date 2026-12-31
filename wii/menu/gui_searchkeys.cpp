// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gui_searchkeys.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "gui_motion.hpp"
#include "i18n.hpp"
#include "riftwii/skinpaint.hpp"
#include "skin.hpp"
#include "transition.hpp"
#include "usbinput.hpp"
#include "wiidrc.h"

namespace skin = riftwii::wii::skin;
using riftwii::wii::tr;

using riftwii::wii::AnyPointer;
using riftwii::wii::PressedA;

namespace {

constexpr int kPanelX = 34, kPanelY = 102;
constexpr int kKeyLeft = 60, kKeyPitch = 52, kKeyW = 48, kKeyH = 30;
constexpr int kFirstRowY = 190, kRowPitch = 35, kActionRowY = 334, kActionH = 34;
constexpr int kRows = 5;  // four of letters, one of actions
// The PIN mode's keypad: wider keys and bigger digits than the letters'.
constexpr int kPinKeyW = 100, kPinPitch = 108, kPinCaptionSize = 22;
// The box above the card (a cheat value's note, Home's live matches): clear
// of a TV's overscan at the top, ending above the card (kPanelY 102).
constexpr int kBoxY = 24, kBoxH = 70;

// Forty positions on the connection keyboard; Symbols gives every ASCII
// punctuation character without changing the other keyboard modes.
constexpr char kNetworkKeys[] = "1234567890QWERTYUIOPASDFGHJKL/ZXCVBNM-_.";
constexpr char kNetworkSymbols[] = "!@#$%^&*()-_=+[]{}\\|;:'\",.<>/?`~01234567";
static_assert(sizeof kNetworkKeys == sizeof kNetworkSymbols, "one symbol per key");

bool Pressed(GuiTrigger* t, u32 wpad, u32 drc) {
    return (t->wpad && (t->wpad->btns_d & wpad)) || (t->wiidrcdata.btns_d & drc);
}

}  // namespace

int GuiSearchKeys::Y(int row) const { return row == kRows - 1 ? kActionRowY : kFirstRowY + row * kRowPitch; }

GuiSearchKeys::GuiSearchKeys(const std::string& start, const std::string& titleText)
    : text(start.substr(0, kMaxLength)) {
    Build(titleText.empty() ? std::string(tr("Search games")) : titleText, "", Mode::Search);
}

GuiSearchKeys::GuiSearchKeys(const std::string& start, const std::string& titleText, const std::string& noteText,
                             std::size_t maxLength)
    : text(start.substr(0, maxLength)), maxLength(maxLength) {
    Build(titleText, noteText, Mode::Hex);
}

GuiSearchKeys::GuiSearchKeys(const std::string& start, const std::string& titleText, std::size_t maxLength)
    : text(start.substr(0, maxLength)), maxLength(maxLength) {
    Build(titleText, "", Mode::Name);
}

GuiSearchKeys::GuiSearchKeys(Pin, const std::string& titleText, const std::string& noteText) : maxLength(4) {
    Build(titleText, noteText, Mode::Pin);
}

GuiSearchKeys::GuiSearchKeys(Secret, const std::string& titleText) : maxLength(128) {
    Build(titleText, "", Mode::Secret);
}

GuiSearchKeys::GuiSearchKeys(Network field, const std::string& start, const std::string& titleText,
                             std::size_t maxLength)
    : text(start.substr(0, maxLength)), maxLength(maxLength), masked(field.masked) {
    Build(titleText, "", Mode::Network);
}

std::string GuiSearchKeys::Shown() const {
    const bool hide = mode == Mode::Pin || mode == Mode::Secret || masked;
    return hide ? std::string(text.size(), '*') : text;
}

void GuiSearchKeys::Build(const std::string& titleText, const std::string& noteText, Mode selectedMode) {
    mode = selectedMode;
    width = screenwidth;
    height = screenheight;
    selectable = true;
    const int wide = 4 * kKeyPitch - 4, mid = 2 * kKeyPitch - 4;
    const auto addRow = [&](int row, const char* characters) {
        for (int col = 0; characters[col]; ++col) {
            const char ch = characters[col];
            keys.push_back({std::string(1, ch), ch, Key::Act::Type, row, kKeyLeft + col * kKeyPitch, kKeyW, nullptr});
        }
    };
    const auto addActions = [&]() {
        keys.push_back({tr("Clear"), 0, Key::Act::Clear, 4, kKeyLeft + 2 * kKeyPitch, mid, nullptr});
        keys.push_back({tr("Cancel"), 0, Key::Act::Cancel, 4, kKeyLeft + 4 * kKeyPitch, mid, nullptr});
        keys.push_back({tr("OK"), 0, Key::Act::Search, 4, kKeyLeft + 6 * kKeyPitch, wide, nullptr});
    };
    if (mode == Mode::Pin) {
        // A phone's (and a cash machine's) keypad, in the middle of the card:
        // 1 2 3 / 4 5 6 / 7 8 9 / _ 0 _, filling the four rows above the
        // action row. Del joins the actions, so the blanks beside 0 stay blank.
        const char* const rows[4] = {"123", "456", "789", " 0 "};
        const int padLeft = kKeyLeft + (10 * kKeyPitch - 4 - (2 * kPinPitch + kPinKeyW)) / 2;
        for (int r = 0; r < 4; ++r) {
            for (int col = 0; col < 3; ++col) {
                const char digit = rows[r][col];
                if (digit == ' ') continue;
                keys.push_back({std::string(1, digit), digit, Key::Act::Type, r, padLeft + col * kPinPitch, kPinKeyW,
                                nullptr, kPinCaptionSize});
            }
        }
        keys.push_back({tr("Del"), 0, Key::Act::Back, 4, kKeyLeft, mid, nullptr});
        addActions();
    } else if (mode == Mode::Hex) {
        // Two rows of digits; the action row two rows down, as the letters'.
        addRow(0, "0123456789");
        addRow(1, "ABCDEF");
        keys.push_back({tr("Del"), 0, Key::Act::Back, 1, kKeyLeft + 9 * kKeyPitch, kKeyW, nullptr});
        addActions();
    } else if (mode == Mode::Network) {
        for (int index = 0; index < 40; ++index) {
            const char ch = kNetworkKeys[index];
            keys.push_back({std::string(1, ch), ch, Key::Act::Type, index / 10,
                            kKeyLeft + (index % 10) * kKeyPitch, kKeyW, nullptr});
        }
        const Key::Act actions[] = {Key::Act::Space, Key::Act::Shift, Key::Act::Symbols,
                                   Key::Act::Back, Key::Act::Clear, Key::Act::Cancel, Key::Act::Search};
        const char* labels[] = {tr("Space"), tr("Shift"), tr("Symbols"), tr("Del"), tr("Clear"), tr("Cancel"), tr("OK")};
        for (int index = 0; index < 7; ++index) {
            keys.push_back({labels[index], 0, actions[index], 4, kKeyLeft + index * 74, 70, nullptr});
        }
    } else {
        const bool secret = mode == Mode::Secret;
        addRow(0, "1234567890");
        addRow(1, "QWERTYUIOP");
        addRow(2, "ASDFGHJKL");
        addRow(3, secret ? "ZXCVBNM-_" : "ZXCVBNM-'.");
        // The third row is one short: the delete key takes the last place.
        keys.push_back({tr("Del"), 0, Key::Act::Back, 2, kKeyLeft + 9 * kKeyPitch, kKeyW, nullptr});
        if (UsesShift()) {
            // Keys never contain spaces: give Shift that room in secret
            // mode. Names keep Space, Shift, Clear, Cancel and OK.
            if (!secret) keys.push_back({tr("Space"), ' ', Key::Act::Space, 4, kKeyLeft, mid, nullptr});
            keys.push_back({tr("Shift"), 0, Key::Act::Shift, 4, secret ? kKeyLeft : kKeyLeft + 2 * kKeyPitch,
                            secret ? wide : mid, nullptr});
            keys.push_back({tr("Clear"), 0, Key::Act::Clear, 4, kKeyLeft + 4 * kKeyPitch, mid, nullptr});
            keys.push_back({tr("Cancel"), 0, Key::Act::Cancel, 4, kKeyLeft + 6 * kKeyPitch, mid, nullptr});
            keys.push_back({tr("OK"), 0, Key::Act::Search, 4, kKeyLeft + 8 * kKeyPitch, mid, nullptr});
        } else {
            // Actions: Space, Clear, Cancel and Search across the card's width.
            keys.push_back({tr("Space"), ' ', Key::Act::Space, 4, kKeyLeft, wide, nullptr});
            keys.push_back({tr("Clear"), 0, Key::Act::Clear, 4, kKeyLeft + 4 * kKeyPitch, mid, nullptr});
            keys.push_back({tr("Cancel"), 0, Key::Act::Cancel, 4, kKeyLeft + 6 * kKeyPitch, mid, nullptr});
            // A plugin's own text (a netplay room's code or address) is no search.
            const bool search = titleText != tr("Type here");
            keys.push_back({search ? tr("Search") : tr("OK"), 0, Key::Act::Search, 4, kKeyLeft + 8 * kKeyPitch, mid, nullptr});
        }
    }
    for (Key& k : keys) {
        k.caption = new GuiText(k.label.c_str(), 18, skin::kInk);
        k.caption->SetParent(this);
        k.caption->SetAlignment(ALIGN_H::LEFT, ALIGN_V::TOP);
        // Translated action names share the same keys as their short
        // English labels. Fit them before centring, as the page tiles do.
        const int textRoom = k.w - 8;
        for (int size = k.captionSize; size >= 12; --size) {
            k.captionSize = size;
            k.caption->SetFontSize(size);
            if (k.caption->GetTextWidth() <= textRoom) break;
        }
        k.caption->SetMaxWidth(textRoom);
    }
    // Search (or OK) when there is text (A straight away), else Q, the
    // first letter (0 in hex, 1 on the PIN pad).
    focus = text.empty() ? (mode == Mode::Hex || mode == Mode::Pin ? 0 : 10) : static_cast<int>(keys.size()) - 1;
    if (!noteText.empty()) {
        note = new GuiText(noteText.c_str(), 16, skin::kInk);
        note->SetParent(this);
        note->SetAlignment(ALIGN_H::LEFT, ALIGN_V::TOP);
        note->SetPosition(kPanelX + 10, kBoxY + 8);
        note->SetWrap(true, 572 - 20, 3);
        note->SetScroll(SCROLL::VERTICAL);  // a long note rolls up through the box
    }
    title = new GuiText(titleText.c_str(), 24, skin::kInk);
    title->SetParent(this);
    // Centred on the card (x 34 to 606, around the screen's middle), as the
    // Show and Layout cards and the popups have their titles.
    title->SetAlignment(ALIGN_H::CENTRE, ALIGN_V::TOP);
    title->SetPosition(0, 112);  // clear of the text field at y 148, descenders included
    title->SetMaxWidth(540);
    matches = new GuiText("", 16, skin::kInk);
    matches->SetParent(this);
    matches->SetAlignment(ALIGN_H::LEFT, ALIGN_V::TOP);
    matches->SetPosition(kPanelX + 10, kBoxY + 8);
    matches->SetWrap(true, 572 - 20, 3);
    count = new GuiText("", 18, skin::kInkSoft);
    count->SetParent(this);
    count->SetAlignment(ALIGN_H::RIGHT, ALIGN_V::TOP);
    count->SetPosition(-(screenwidth - (kKeyLeft + 10 * kKeyPitch - 4)), 118);
    shown = new GuiText(Shown().c_str(), 22, skin::kInk);
    shown->SetParent(this);
    shown->SetAlignment(ALIGN_H::LEFT, ALIGN_V::TOP);
    shown->SetPosition(kKeyLeft + 10, 154);
    soundOver = new GuiSound(button_over_pcm, button_over_pcm_size, SOUND::PCM);
    soundClick = new GuiSound(button_click_pcm, button_click_pcm_size, SOUND::PCM);
    if (UsesShift()) {
        shift = mode != Mode::Name ? riftwii::NameShift::Off : riftwii::name_shift_for_text(text);
        ShowCase();
    }
    riftwii::wii::UsbInputTyping(true);
}

char GuiSearchKeys::TypedCharacter(char key) const {
    if (mode == Mode::Network) {
        if (key == ' ') return key;
        if (symbols) {
            const char* position = std::strchr(kNetworkKeys, key);
            return position ? kNetworkSymbols[position - kNetworkKeys] : key;
        }
        return static_cast<char>(shift == riftwii::NameShift::Off
            ? std::tolower(static_cast<unsigned char>(key)) : key);
    }
    if (mode == Mode::Secret) {
        if (shift != riftwii::NameShift::Off) return key;
        return static_cast<char>(std::tolower(static_cast<unsigned char>(key)));
    }
    return UsesShift() ? riftwii::name_key_char(key, shift) : key;
}

void GuiSearchKeys::ShowCase() {
    for (Key& k : keys) {
        if (k.act != Key::Act::Type) continue;
        const bool letter = std::isalpha(static_cast<unsigned char>(k.ch));
        if (mode != Mode::Network && !letter && !riftwii::name_key_has_symbol(k.ch)) continue;
        const char typed = TypedCharacter(k.ch);
        k.caption->SetText(std::string(1, typed).c_str());
    }
}

GuiSearchKeys::~GuiSearchKeys() {
    riftwii::wii::UsbInputTyping(false);
    for (Key& k : keys) delete k.caption;
    delete note;
    delete title;
    delete count;
    delete matches;
    delete shown;
    delete soundOver;
    delete soundClick;
}

void GuiSearchKeys::SetCount(const std::string& line) { count->SetText(line.c_str()); }

void GuiSearchKeys::SetAvailable(const std::string& chars) {
    available = chars;
    limited = true;
    if (Live(keys[static_cast<std::size_t>(focus)])) return;
    // The focused key went dead: the nearest live one in its row, else Search.
    const Key& f = keys[static_cast<std::size_t>(focus)];
    const int best = NearestKey(f.row, f.x, false);
    focus = best >= 0 ? best : static_cast<int>(keys.size()) - 1;
}

bool GuiSearchKeys::Live(const Key& k) const {
    if (!limited || (k.act != Key::Act::Type && k.act != Key::Act::Space)) return true;
    const char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
    return available.find(lower) != std::string::npos;
}

void GuiSearchKeys::SetMatches(const std::string& text) {
    matches->SetText(text.c_str());
    showMatches = !text.empty();
}

int GuiSearchKeys::KeyAt(int x, int y) const {
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const Key& k = keys[i];
        const int ky = Y(k.row), kh = k.row == kRows - 1 ? kActionH : kKeyH;
        if (x >= k.x && x < k.x + k.w && y >= ky && y < ky + kh) return static_cast<int>(i);
    }
    return -1;
}

// The key in the row above or below whose middle is nearest this one's.
int GuiSearchKeys::Neighbour(int from, int dRow) const {
    const Key& f = keys[static_cast<std::size_t>(from)];
    for (int row = f.row + dRow; row >= 0 && row < kRows; row += dRow) {
        const int best = NearestKey(row, f.x + f.w / 2, true);
        if (best >= 0) return best;
    }
    return from;
}

// A search update compares left edges; vertical navigation compares centres.
int GuiSearchKeys::NearestKey(int row, int x, bool centres) const {
    int best = -1, gap = 1 << 30;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (keys[i].row != row || !Live(keys[i])) continue;
        const int position = keys[i].x + (centres ? keys[i].w / 2 : 0);
        const int d = std::abs(position - x);
        if (d < gap) {
            gap = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// The last character off `text`, a whole one: a name may start with a
// pack's title, which can hold letters of several bytes.
static void DeleteLast(std::string& text) {
    while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back();
    if (!text.empty()) text.pop_back();
}

void GuiSearchKeys::Press(const Key& k) {
    switch (k.act) {
    case Key::Act::Type:
    case Key::Act::Space:
        if (Live(k) && text.size() < maxLength) {
            const char typed = mode == Mode::Network && k.act == Key::Act::Space ? ' ' : TypedCharacter(k.ch);
            text += typed;
            // The fourth digit lights OK (the last key): from the 0 alone at
            // the bottom, Down would otherwise land on Cancel, the nearest
            // action, and lose what was typed.
            if (mode == Mode::Pin && text.size() == maxLength) focus = static_cast<int>(keys.size()) - 1;
        }
        break;
    case Key::Act::Back:
        DeleteLast(text);
        break;
    case Key::Act::Clear:
        text.clear();
        break;
    case Key::Act::Shift:
        shift = riftwii::name_shift_pressed(shift);
        break;
    case Key::Act::Symbols:
        symbols = !symbols;
        break;
    case Key::Act::Cancel:
        result = -1;
        break;
    case Key::Act::Search:
        if (mode == Mode::Hex && text.empty()) break;  // a value needs a digit
        if (mode == Mode::Pin && text.size() != maxLength) break;  // all four digits
        result = 1;
        break;
    }
    if (mode == Mode::Name && k.act != Key::Act::Shift) shift = riftwii::name_shift_for_text(text);
    if (UsesShift()) ShowCase();
    shown->SetText(Shown().c_str());
}

void GuiSearchKeys::TypeFromKeyboard() {
    namespace key = riftwii::wii::key;
    riftwii::wii::KeyPress press;
    while (result == 0 && riftwii::wii::UsbInputTyped(press)) {
        const auto act = [&](Key::Act a) {
            for (const Key& k : keys)
                if (k.act == a) Press(k);
        };
        if (press.code == key::kEnter || press.code == key::kPadEnter) {
            soundClick->Play();
            act(Key::Act::Search);
            continue;
        }
        if (press.code == key::kEscape) {
            result = -1;
            continue;
        }
        if (press.code == key::kBackspace) {
            soundClick->Play();
            act(Key::Act::Back);
            continue;
        }
        if (press.ch == 0) continue;
        if (mode == Mode::Network) {
            if (press.ch >= 32 && press.ch < 127 && text.size() < maxLength) {
                text += press.ch;
                soundClick->Play();
                shown->SetText(Shown().c_str());
            }
            continue;
        }
        // The card's key for the character (its letters are capitals),
        // which must be one that can be typed now. A name also takes the
        // symbols its keys carry under Shift ("Project+", "(English)").
        const char wanted = static_cast<char>(std::toupper(static_cast<unsigned char>(press.ch)));
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const Key& k = keys[i];
            if ((k.act != Key::Act::Type && k.act != Key::Act::Space) || !Live(k)) continue;
            const bool symbol = UsesShift() && mode != Mode::Secret && riftwii::name_key_has_symbol(k.ch) &&
                                riftwii::name_key_char(k.ch, riftwii::NameShift::On) == press.ch;
            if (k.ch != wanted && !symbol) continue;
            focus = static_cast<int>(i);
            soundClick->Play();
            if (UsesShift()) {
                // The character typed, whatever the card's Shift says: a
                // digit stays a digit with Shift on.
                if (text.size() < maxLength) text += press.ch;
                if (mode != Mode::Secret) shift = riftwii::name_shift_for_text(text);
                ShowCase();
                shown->SetText(Shown().c_str());
            } else {
                Press(k);
            }
            break;
        }
    }
}

void GuiSearchKeys::Update(GuiTrigger* t) {
    if (state == STATE::DISABLED || !t || result != 0) return;
    // The keyboard is player 1's: read once a frame, with channel 1.
    if (t->chan == 0) TypeFromKeyboard();
    if (result != 0) return;
    if (Pressed(t, WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B | WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME,
                WIIDRC_BUTTON_B | WIIDRC_BUTTON_HOME) ||
        (t->pad.btns_d & PAD_BUTTON_B)) {
        result = -1;
        return;
    }
    // Plus (Start on a GameCube controller) as the Search or OK key.
    if (Pressed(t, WPAD_BUTTON_PLUS | WPAD_CLASSIC_BUTTON_PLUS, WIIDRC_BUTTON_PLUS) || (t->pad.btns_d & PAD_BUTTON_START)) {
        for (const Key& k : keys)
            if (k.act == Key::Act::Search) Press(k);
        return;
    }
    if (Pressed(t, WPAD_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_MINUS, WIIDRC_BUTTON_MINUS)) {
        for (const Key& k : keys)
            if (k.act == Key::Act::Back) Press(k);
        return;
    }
    if (t->wpad && t->wpad->ir.valid) {
        const int x = static_cast<int>(t->wpad->ir.x), y = static_cast<int>(t->wpad->ir.y);
        const int at = KeyAt(x, y);
        if (at != hover && at >= 0) soundOver->Play();
        hover = at;
        if (at >= 0) focus = at;
        if (at >= 0 && PressedA(t)) {
            soundClick->Play();
            Press(keys[static_cast<std::size_t>(at)]);
        }
        return;
    }
    if (AnyPointer()) return;  // another controller points; it decides
    hover = -1;
    int to = focus;
    const Key& f = keys[static_cast<std::size_t>(focus)];
    if (t->Up()) {
        to = Neighbour(focus, -1);
    } else if (t->Down()) {
        to = Neighbour(focus, 1);
    } else if (t->Left()) {
        // Same row, the key just left of this one.
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (keys[i].row == f.row && keys[i].x < f.x && Live(keys[i]) &&
                (to == focus || keys[i].x > keys[static_cast<std::size_t>(to)].x))
                to = static_cast<int>(i);
    } else if (t->Right()) {
        for (std::size_t i = 0; i < keys.size(); ++i)
            if (keys[i].row == f.row && keys[i].x > f.x && Live(keys[i]) &&
                (to == focus || keys[i].x < keys[static_cast<std::size_t>(to)].x))
                to = static_cast<int>(i);
    }
    if (to != focus) {
        focus = to;
        soundOver->Play();
    }
    if (PressedA(t)) {
        soundClick->Play();
        Press(keys[static_cast<std::size_t>(focus)]);
    }
}

void GuiSearchKeys::Draw() {
    Menu_FillWholeScreen((GXColor){0, 0, 0, 150});
    if (note || showMatches) {
        // On a box of its own: what is behind is dimmed, any colour.
        Menu_DrawRectangle(kPanelX, kBoxY, 572, kBoxH, skin::kBadge, 1);
        (note ? note : matches)->Draw();
    }
    skin::Draw(skin::panelSettings, kPanelX - 4, kPanelY - 4);
    title->Draw();
    count->Draw();
    // The text field, with a caret that blinks. Every colour is the theme's
    // (a dark one has light ink), as in the rest of the menu.
    const int fx = kKeyLeft, fy = 148, fw = 10 * kKeyPitch - 4, fh = 34;
    Menu_DrawRectangle(fx, fy, fw, fh, skin::kBadge, 1);
    Menu_DrawRectangle(fx, fy + fh - 2, fw, 2, skin::kAccent, 1);
    // Keep the insertion point visible for long names and cheat values.
    // The stored text is unchanged; only its displayed beginning scrolls.
    const int textRoom = fw - 24;
    std::size_t firstShown = 0;
    while (shown->GetTextWidth() > textRoom && firstShown < text.size()) {
        ++firstShown;
        // An existing name can contain UTF-8 even though the keys type ASCII.
        while (firstShown < text.size() && (static_cast<unsigned char>(text[firstShown]) & 0xC0) == 0x80)
            ++firstShown;
        shown->SetText(Shown().substr(firstShown).c_str());
    }
    shown->Draw();
    blink = std::fmod(blink + riftwii::wii::transition::FrameMilliseconds(), 1000.0f);
    if (blink < 580.0f) {
        const int cx = kKeyLeft + 10 + (text.empty() ? 0 : shown->GetTextWidth()) + 2;
        Menu_DrawRectangle(cx, fy + 6, 2, 22, skin::kInk, 1);
    }
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const Key& k = keys[i];
        const bool on = static_cast<int>(i) == focus && (hover >= 0 || !AnyPointer());
        const int ky = Y(k.row), kh = k.row == kRows - 1 ? kActionH : kKeyH;
        // Keys as the Wii's: shaded and glossy; Search filled with the
        // accent; a lit key ringed in the accent, with its glow.
        // The name mode's Shift is lit while the next letter is a capital
        // (the number row shows when it also types symbols).
        const bool shiftLit = (k.act == Key::Act::Shift && shift != riftwii::NameShift::Off) ||
                              (k.act == Key::Act::Symbols && symbols);
        const bool primary = k.act == Key::Act::Search || shiftLit;
        skin::DrawNine(skin::keys[(primary ? 2 : 0) + (on ? 1 : 0)], k.x - 4, ky - 4, k.w + 8, kh + 8, riftwii::kKeyCorner);
        const bool live = Live(k);
        k.caption->SetColor(primary ? skin::kTextOnAccent : live ? skin::kInk : skin::kInkSoft);
        const int captionWidth = std::min(k.w - 8, k.caption->GetTextWidth());
        k.caption->SetPosition(k.x + (k.w - captionWidth) / 2, ky + (kh - k.captionSize) / 2 - 1);
        k.caption->Draw();
        if (!live) {
            // Faded into the card: still there (the layout stays put), clearly out.
            GXColor veil = skin::kBadge;
            veil.a = 150;
            Menu_DrawRectangle(k.x - 2, ky - 2, k.w + 4, kh + 4, veil, 1);
        }
    }
}

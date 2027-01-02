// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "riftwii/canvas.hpp"
#include "riftwii/theme.hpp"

// The menu's own pictures, painted in a theme's colours and corners: what
// the Wii shows when a theme has no <name>.png, and the templates in the
// theme kit (tools/theme_kit.cpp). Free of libogc so both use one painter.
namespace riftwii {

// Paints theme_images()'s `name` at its listed size into `out`. False for
// a name theme_images() does not list.
bool paint_theme_image(const std::string& name, const Theme& theme, Canvas& out);

// The rounded box behind a hover name, `w` x `h` with a margin of
// kHintBoxMargin all round for its shadow. Sized to the text, so it is
// painted on the Wii as needed rather than listed for themes.
constexpr int kHintBoxMargin = 6;
void paint_hint_box(const Theme& theme, int w, int h, Canvas& out);
// The Mods page's picture popup: a card `w` x `h`, the same margin.
void paint_art_frame(const Theme& theme, int w, int h, Canvas& out);
// Home's clock figures: 0 to 9 then the colon, each 28 x 44, side by side.
void paint_clock_digits(const Theme& theme, Canvas& out);
// The search keyboard's key, 40 x 40 (a 32 x 32 key with a 4 margin), drawn
// nine-sliced to each key's size: kind 0 a key, 1 lit, 2 Search, 3 Search lit.
constexpr int kKeyCorner = 12;
void paint_key(const Theme& theme, int kind, Canvas& out);
// A card 64 x 64 (48 x 48 with an 8 margin for its shadow), drawn
// nine-sliced to any size: Home's notices.
constexpr int kCardCorner = 24;
void paint_card9(const Theme& theme, Canvas& out);
// A soft drop shadow 64 x 64, nine-sliced kShadowCorner in from each edge:
// a rounded 32 x 32 shape's at (16, 16), in the theme's shadow colour made
// deeper, fading out over 16. Under a game page's box.
// A channel as the Wii Menu frames one, 80 x 80 to be nine-sliced
// kChannelFrameCorner in: a soft shadow in its kChannelFrameMargin, a thin
// grey rim with small corners (kChannelRadius) and a white line inside it,
// see-through within so the icon shows (`fill`: the card's colour within,
// for a channel without an icon); lit, the accent's rim and glow. The
// corner slice holds the roundest rim (kChannelRadius at corners 2, the
// most a theme or Settings' Channel corners asks for), so no part of its
// curve is stretched along the edges.
constexpr int kChannelFrameMargin = 8;
constexpr int kChannelFrameCorner = 24;
constexpr float kChannelRadius = 6.0f;
void paint_channel_frame9(const Theme& theme, bool over, bool fill, Canvas& out);
// The name label under a lit channel, 48 x 44, nine-sliced kLabelCorner
// in: a card-coloured pill with a fine edge and a soft shadow, 6 in from
// each side (the label's text box is the inside).
constexpr int kLabelCorner = 20;
constexpr int kLabelMargin = 6;
void paint_label9(const Theme& theme, Canvas& out);
constexpr int kShadowCorner = 24;
constexpr int kShadowMargin = 16;
void paint_drop_shadow9(const Theme& theme, Canvas& out);
// The same shadow for a round shape: kDiscShadowSize square, a circle
// kDiscShadowDisc across at its centre, fading out over kDiscShadowBlur.
// Under the disc on a game's page.
constexpr int kDiscShadowSize = 96;
constexpr int kDiscShadowBlur = 12;
constexpr int kDiscShadowDisc = kDiscShadowSize - 2 * kDiscShadowBlur;
void paint_disc_shadow(const Theme& theme, Canvas& out);
// A black capsule with a light grey outline, 48 x 48 (40 x 40 inside a 4
// margin), nine-sliced: the HOME Menu's batteries.
constexpr int kCapsuleCorner = 24;
void paint_capsule9(Canvas& out);
// A theme with home_menu = ios6: the HOME Menu's red button (Power off),
// 264 x 88 as home_button; its Close (an iOS bar button, 128 x 48, a 4
// margin); and the dark linen between its bars, 64 x 64, repeating.
void paint_home_danger(const Theme& theme, bool over, Canvas& out);
void paint_ios_bar_button(const Theme& theme, bool over, Canvas& out);
void paint_linen(Canvas& out);
// A notice's sign, 28 x 28: news ("i" on the accent) or an error ("!" on
// the warning colour).
void paint_notice_icon(const Theme& theme, bool error, Canvas& out);
// The D-pad's highlight behind a round button whose picture is `size` on
// screen (80, 48 or 40): the accent's ring just outside the rim, the theme's
// glow fading out from it, clear within. `size` + 2 * kRoundFocusMargin
// square. Painted at each size, so the ring is as thick round small buttons.
constexpr int kRoundFocusMargin = 8;
void paint_round_focus(const Theme& theme, int size, Canvas& out);

}  // namespace riftwii

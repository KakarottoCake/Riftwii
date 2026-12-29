// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "riftwii/settingsfile.hpp"

// RiftWii's settings (sd:/riftwii/settings.txt, riftwii/settingsfile.hpp),
// read once when first asked for and written on every change.
namespace riftwii::wii {

LoaderSettings& Settings();
bool SaveSettings();
// The card was taken out and put back (maybe a different one): read
// settings.txt again. Missing on the new card means the defaults, not the
// old card's choices.
void ReloadSettings();

// The menu's language: the setting, or with "auto" the Wii's own when
// RiftWii has it (English otherwise). "en", "es", "ja", "pt", "it", "ko", "fr" or "ru".
std::string MenuLanguage();

// Whether the menu draws for a 16:9 TV: the setting, or with "auto" the
// Wii's own widescreen setting.
bool MenuWidescreen();
// The menu's display scale from the widescreen and screen size settings
// (vendor-libgui video.cpp's Menu_SetDisplayScale); again after a change.
void ApplyMenuDisplay();
// The menu laid out for a TV showing 16:9 (or 4:3), whatever the setting:
// the launch screen, which goes with the game's shape on a Wii U.
void SetMenuDisplayShape(bool wide);

}  // namespace riftwii::wii

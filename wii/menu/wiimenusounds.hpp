// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

#include <cstddef>

namespace riftwii::wii {

void StopVoicesUsing(const u8* pcm);
enum class MenuSoundEvent { Hover, Click, Tile, Back, Popup, PageNext, PagePrevious, Start, HomeOpen, HomeClose, Count };

// Called on the menu thread, before GUI construction or with the GUI halted.
// Each resource is attempted once per session and kept in memory only.
// Loads the Wii Menu's sound effects when the setting is on. False when they
// were held back for the next start because MEM2 is short (see RoomToLoad).
bool LoadWiiMenuSounds();
// Releases the decoded Wii Menu sound effects (and the sound archive when
// Wii Menu music is not using it) when the setting is turned off. Call with
// the GUI halted, after Settings().wii_menu_sounds is false.
void ReleaseWiiMenuSounds();
// The theme resolver calls this after trying the theme's replacement.
void SubstituteWiiMenuSound(const u8*& sound, s32& length, s32& rate);
// Context-specific events. Uses the theme's click (or RiftWii's) as fallback.
void PlayMenuSound(MenuSoundEvent event);
// The Wii Menu's opening sound (WIPL_SE_WII_START), played as the menu
// opens: how long it lasts in milliseconds, so the music can start as it
// ends, or 0 when it didn't play (Wii Menu sounds off, or not loaded).
// Never a fallback click.
unsigned PlayWiiMenuOpeningSound();
std::size_t WiiMenuSoundBytes();

bool WiiMenuMusicFound();
// Whether the last WiiMenuMusicFound stopped because MEM2 is short: the music
// then waits for the next start (an archive that can't be read is not this).
bool WiiMenuMusicHeldBack();
// Forgets that answer, before the music starts again: a theme's or the card's
// own music never looks for the Wii Menu's, so it would otherwise stay.
void WiiMenuMusicForgetHeldBack();
bool WiiMenuMusicStart();
// Consumes a producer failure on the menu/GUI thread, allowing Ogg fallback.
bool WiiMenuMusicFailed();
void WiiMenuMusicStop();
// Stops Wii Menu music and releases its stream buffers (and the sound
// archive when Wii Menu sounds are off). Call with the GUI halted.
void ReleaseWiiMenuMusic();
void WiiMenuMusicPause(bool pause);
void WiiMenuMusicVolume(int volume);

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

// DOL-side MP3 playback over the mp3 plugin (plugins/mp3/mp3.c): owns the
// decoder thread, the double PCM buffers in MEM2 and ASND voice 0, while
// libmad itself stays out of the DOL in the MEM2 plugin arena.
namespace riftwii::wii {

bool Mp3PlayerStart(const u8* data, long bytes, int volume);
void Mp3PlayerStop();
bool Mp3PlayerIsPlaying();
void Mp3PlayerPause(bool pause);
void Mp3PlayerVolume(int volume);

}  // namespace riftwii::wii

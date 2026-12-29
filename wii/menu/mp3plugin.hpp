// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

#include "riftwii/musiclist.hpp"

// DOL-side MP3 playback over the mp3 plugin (plugins/mp3/mp3.c): owns the
// decoder thread, the double PCM buffers in MEM2 and ASND voice 0, while
// libmad itself stays out of the DOL in the MEM2 plugin arena.
namespace riftwii::wii {

// Mp3Unavailable when the mp3 add-on itself can't be used; SongFailed when
// this song could not be started for any other reason.
MusicTry Mp3PlayerStart(const u8* data, long bytes, int volume);
void Mp3PlayerStop();
bool Mp3PlayerIsPlaying();
void Mp3PlayerPause(bool pause);
void Mp3PlayerVolume(int volume);
// A new song was read into the music block: its decoder notes are logged
// again (the block is reused, so its address can't tell songs apart).
void Mp3PlayerNewSong();

}  // namespace riftwii::wii

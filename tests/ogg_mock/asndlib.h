// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The part of asndlib that vendor-libgui/source/oggplayer.c uses. The test
// plays the mixer (tests/oggplayer_tests.cpp).
#pragma once
#include <gccore.h>

#define SND_OK 0
#define SND_INVALID (-1)
#define SND_UNUSED 0
#define SND_WORKING 1
#define VOICE_MONO_16BIT 1
#define VOICE_STEREO_16BIT 3

typedef void (*ASNDVoiceCallback)(s32 voice);

#ifdef __cplusplus
extern "C" {
#endif
void ASND_Pause(s32 pause);
s32 ASND_SetVoice(s32 voice, s32 format, s32 rate, s32 delay, void* sound, s32 bytes, s32 left, s32 right,
                  ASNDVoiceCallback callback);
s32 ASND_AddVoice(s32 voice, void* sound, s32 bytes);
s32 ASND_StopVoice(s32 voice);
s32 ASND_StatusVoice(s32 voice);
s32 ASND_TestPointer(s32 voice, void* sound);
s32 ASND_TestVoiceBufferReady(s32 voice);
s32 ASND_ChangeVolumeVoice(s32 voice, s32 left, s32 right);
#ifdef __cplusplus
}
#endif

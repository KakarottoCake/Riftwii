// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The part of Tremor that vendor-libgui/source/oggplayer.c uses; the test
// decodes (tests/oggplayer_tests.cpp).
#pragma once
#include <stddef.h>
#include <stdint.h>

#include "ivorbiscodec.h"

#define OV_HOLE (-3)
typedef int64_t ogg_int64_t;
typedef struct {
    int unused;
} OggVorbis_File;
typedef struct {
    size_t (*read_func)(void*, size_t, size_t, void*);
    int (*seek_func)(void*, ogg_int64_t, int);
    int (*close_func)(void*);
    long (*tell_func)(void*);
} ov_callbacks;

#ifdef __cplusplus
extern "C" {
#endif
int ov_open_callbacks(void* source, OggVorbis_File* file, const char* initial, long initial_bytes,
                      ov_callbacks callbacks);
vorbis_info* ov_info(OggVorbis_File* file, int link);
long ov_read(OggVorbis_File* file, void* out, int bytes, int* section);
int ov_time_seek(OggVorbis_File* file, ogg_int64_t milliseconds);
ogg_int64_t ov_time_tell(OggVorbis_File* file);
int ov_clear(OggVorbis_File* file);
#ifdef __cplusplus
}
#endif

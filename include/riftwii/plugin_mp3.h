/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_PLUGIN_MP3_H
#define RIFTWII_PLUGIN_MP3_H

/* The mp3 plugin's request (docs/PLUGINS.md): carries libmad's MPEG audio
 * decoder out of the DOL so its code and buffers live in the MEM2 plugin
 * arena only while MP3 menu music plays. The DOL owns the playback thread,
 * the double PCM buffers and ASND voice 0; the plugin only decodes MP3
 * bytes into 16-bit signed PCM samples. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RWP_MP3_OP_OPEN 1u
#define RWP_MP3_OP_DECODE 2u
#define RWP_MP3_OP_CLOSE 3u

#define RWP_MP3_OK 0

#define RWP_MP3_ERROR_BYTES 128u

/* Converts one libmad fixed-point sample (28 fractional bits, signed 32-bit
 * in [-MAD_F_ONE, MAD_F_ONE)) to a signed 16-bit PCM sample with rounding
 * and saturation. Shared with host tests so the scaling rule is verified
 * without needing PowerPC hardware. */
static inline int16_t rwp_mp3_scale_sample(int32_t sample) {
    /* MAD_F_FRACBITS is 28; MAD_F_ONE is 0x10000000. */
    const int32_t round_bias = 1 << (28 - 16);
    const int32_t max_sample = 0x10000000 - 1;
    const int32_t min_sample = -0x10000000;
    if (sample >= max_sample - round_bias) return 32767;
    if (sample < min_sample) return -32768;
    sample += round_bias;
    if (sample >= max_sample) sample = max_sample;
    else if (sample < min_sample) sample = min_sample;
    return (int16_t)(sample >> (28 + 1 - 16));
}

typedef struct rwp_mp3_request {
    uint32_t size;       /* sizeof(rwp_mp3_request) */
    uint32_t op;         /* RWP_MP3_OP_* */
    const uint8_t* input; /* OPEN: MP3 bytes in memory (kept valid until CLOSE) */
    uint32_t input_bytes; /* OPEN: byte length of input */
    uint8_t* out;        /* OPEN/DECODE: destination PCM buffer (16-bit native endian) */
    uint32_t out_capacity; /* OPEN/DECODE: byte capacity of out */
    uint32_t out_bytes;  /* out: PCM bytes written to out */
    uint32_t sample_rate; /* out: sampling rate in Hz (e.g. 44100, 48000) */
    uint32_t channels;   /* out: 1 (mono) or 2 (stereo) */
    uint32_t eof;        /* out: 1 when the stream ended and all PCM has been returned */
    char error[RWP_MP3_ERROR_BYTES]; /* out: plain reason on failure */
} rwp_mp3_request;

#ifdef __cplusplus
}
#endif

#endif /* RIFTWII_PLUGIN_MP3_H */

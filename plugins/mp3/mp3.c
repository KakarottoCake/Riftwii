/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The mp3 plugin (docs/PLUGINS.md): wraps libmad's MPEG audio decoder so
 * libmad and its buffers stay out of the DOL. The DOL owns the playback
 * thread, PCM buffers and ASND voice 0; this plugin only opens an MP3
 * memory buffer, decodes frames into 16-bit signed PCM, and closes it. */
#include <mad.h>
#include <stddef.h>
#include <stdint.h>

#include "riftwii/plugin_api.h"
#include "riftwii/plugin_mp3.h"

#define MP3_PLUGIN_VERSION 1u
#define MP3_TAIL_BYTES 4096u
#define MP3_MAX_BAD_FRAMES 256u

static const rwp_host* g_host;

typedef struct mp3_session {
    uint32_t open;
    const uint8_t* input;
    uint32_t input_bytes;
    uint32_t input_pos;
    uint32_t fed_tail;
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t pcm_offset;
    uint32_t pcm_length;
    uint32_t eof;
    /* A later frame had another sample rate or channel count than the
     * first: the song ends there (the voice keeps the first format). */
    uint32_t format_changed;
    struct mad_stream stream;
    struct mad_frame frame;
    struct mad_synth synth;
    uint8_t tail[MP3_TAIL_BYTES + MAD_BUFFER_GUARD];
} mp3_session;

static mp3_session g_session;

/* C library functions libmad's decoder objects call, forwarded to rwp_host. */
void* malloc(size_t bytes) {
    if (g_host == 0 || bytes == 0 || bytes > 0xFFFFFFFFu) return 0;
    return g_host->mem1_alloc((uint32_t)bytes);
}

void* calloc(size_t count, size_t size) {
    uint64_t total;
    void* block;
    if (g_host == 0 || count == 0 || size == 0) return 0;
    total = (uint64_t)count * (uint64_t)size;
    if (total > 0xFFFFFFFFu) return 0;
    block = g_host->mem1_alloc((uint32_t)total);
    if (block != 0) g_host->fill_bytes(block, 0, (uint32_t)total);
    return block;
}

void free(void* block) {
    if (g_host != 0 && block != 0) g_host->mem1_free(block);
}

void* memcpy(void* to, const void* from, size_t bytes) {
    if (bytes == 0) return to;
    return g_host->move_bytes(to, from, (uint32_t)bytes);
}

void* memmove(void* to, const void* from, size_t bytes) {
    if (bytes == 0) return to;
    return g_host->move_bytes(to, from, (uint32_t)bytes);
}

void* memset(void* to, int value, size_t bytes) {
    if (bytes == 0) return to;
    return g_host->fill_bytes(to, (int32_t)value, (uint32_t)bytes);
}

int32_t rwp_init(const rwp_host* host);
void rwp_shutdown(void);
static int32_t mp3_launch(const void* request, uint32_t request_bytes);

const rwp_plugin rwp_exports = {
    sizeof(rwp_plugin), RWP_API_VERSION, MP3_PLUGIN_VERSION, 0, 0, rwp_shutdown, mp3_launch,
};

static void say(rwp_mp3_request* r, const char* text) {
    uint32_t i = 0;
    while (text[i] != '\0' && i + 1 < RWP_MP3_ERROR_BYTES) {
        r->error[i] = text[i];
        ++i;
    }
    r->error[i] = '\0';
}

static void mp3_close_session(void) {
    if (!g_session.open) return;
    mad_synth_finish(&g_session.synth);
    mad_frame_finish(&g_session.frame);
    mad_stream_finish(&g_session.stream);
    g_host->fill_bytes(&g_session, 0, (uint32_t)sizeof(g_session));
}

int32_t rwp_init(const rwp_host* host) {
    if (host->api_version != RWP_API_VERSION || !RWP_HOST_HAS(host, move_bytes) || !RWP_HOST_HAS(host, fill_bytes))
        return 1;
    g_host = host;
    return 0;
}

void rwp_shutdown(void) {
    mp3_close_session();
}

/* Skips an ID3v2 tag at the start of the MP3 buffer if present so libmad
 * starts right on MPEG frames instead of scanning through tag artwork. */
static uint32_t skip_id3v2(const uint8_t* data, uint32_t bytes) {
    uint32_t tag_size;
    if (bytes < 10u) return 0;
    if (data[0] != 'I' || data[1] != 'D' || data[2] != '3') return 0;
    if ((data[6] & 0x80u) || (data[7] & 0x80u) || (data[8] & 0x80u) || (data[9] & 0x80u)) return 0;
    tag_size = ((uint32_t)data[6] << 21) | ((uint32_t)data[7] << 14) | ((uint32_t)data[8] << 7) | (uint32_t)data[9];
    tag_size += 10u;
    if (data[5] & 0x10u) tag_size += 10u; /* optional footer */
    return tag_size < bytes ? tag_size : 0;
}

/* Feeds the next slice of input into libmad, appending MAD_BUFFER_GUARD
 * zero bytes at the end of the stream so the last frame decodes cleanly.
 * Returns 1 if more input was supplied, 0 when the stream is exhausted. */
static int32_t feed_stream(void) {
    uint32_t keep = 0;
    if (g_session.fed_tail) return 0;
    if (g_session.stream.next_frame != 0 && g_session.stream.bufend != 0 &&
        g_session.stream.next_frame <= g_session.stream.bufend) {
        keep = (uint32_t)(g_session.stream.bufend - g_session.stream.next_frame);
    }
    if (g_session.input_pos < g_session.input_bytes && keep == 0) {
        /* First feed: hand libmad the whole input buffer directly. */
        const uint32_t start = g_session.input_pos;
        g_session.input_pos = g_session.input_bytes;
        mad_stream_buffer(&g_session.stream, g_session.input + start, g_session.input_bytes - start);
        return 1;
    }
    /* End of the main buffer: copy the trailing partial frame into `tail`
     * with MAD_BUFFER_GUARD zero bytes so libmad finishes the last frame. */
    if (keep > MP3_TAIL_BYTES) keep = MP3_TAIL_BYTES;
    if (keep > 0) g_host->move_bytes(g_session.tail, g_session.stream.next_frame, keep);
    g_host->fill_bytes(g_session.tail + keep, 0, MAD_BUFFER_GUARD);
    g_session.fed_tail = 1;
    mad_stream_buffer(&g_session.stream, g_session.tail, keep + MAD_BUFFER_GUARD);
    return 1;
}

/* Copies already-synthesised PCM samples from g_session.synth.pcm into
 * out[written .. out_capacity). Updates written and g_session.pcm_offset. */
static void drain_pcm(uint8_t* out, uint32_t out_capacity, uint32_t* written) {
    const uint32_t channels = g_session.channels;
    const uint32_t frame_bytes = channels * 2u;
    int16_t* dst;
    uint32_t available;
    uint32_t space;
    uint32_t take;
    uint32_t i;
    if (g_session.pcm_offset >= g_session.pcm_length || frame_bytes == 0) return;
    available = g_session.pcm_length - g_session.pcm_offset;
    space = (out_capacity - *written) / frame_bytes;
    take = available < space ? available : space;
    if (take == 0) return;
    dst = (int16_t*)(out + *written);
    if (channels == 1u) {
        for (i = 0; i < take; ++i) {
            *dst++ = rwp_mp3_scale_sample(g_session.synth.pcm.samples[0][g_session.pcm_offset + i]);
        }
    } else {
        const uint32_t right_ch = g_session.synth.pcm.channels >= 2u ? 1u : 0u;
        for (i = 0; i < take; ++i) {
            const uint32_t idx = g_session.pcm_offset + i;
            *dst++ = rwp_mp3_scale_sample(g_session.synth.pcm.samples[0][idx]);
            *dst++ = rwp_mp3_scale_sample(g_session.synth.pcm.samples[right_ch][idx]);
        }
    }
    g_session.pcm_offset += take;
    *written += take * frame_bytes;
}

/* Decodes one valid MPEG frame into g_session.synth.pcm. Returns 1 on a
 * decoded frame, 0 on EOF or unrecoverable error. */
static int32_t decode_one_frame(void) {
    uint32_t bad = 0;
    while (bad < MP3_MAX_BAD_FRAMES) {
        if (mad_frame_decode(&g_session.frame, &g_session.stream) == 0) {
            mad_synth_frame(&g_session.synth, &g_session.frame);
            if (g_session.synth.pcm.samplerate == 0 || g_session.synth.pcm.channels == 0 ||
                g_session.synth.pcm.channels > 2u || g_session.synth.pcm.length == 0) {
                ++bad;
                continue;
            }
            if (g_session.sample_rate == 0) {
                g_session.sample_rate = g_session.synth.pcm.samplerate;
                g_session.channels = g_session.synth.pcm.channels;
            } else if (g_session.synth.pcm.samplerate != g_session.sample_rate ||
                       g_session.synth.pcm.channels != g_session.channels) {
                /* The DOL set the voice's rate and layout from the first
                 * frame; copying this one would play at the wrong speed. */
                g_session.format_changed = 1;
                g_session.eof = 1;
                return 0;
            }
            g_session.pcm_offset = 0;
            g_session.pcm_length = g_session.synth.pcm.length;
            return 1;
        }
        if (g_session.stream.error == MAD_ERROR_BUFLEN) {
            if (!feed_stream()) {
                g_session.eof = 1;
                return 0;
            }
            continue;
        }
        if (!MAD_RECOVERABLE(g_session.stream.error)) {
            g_session.eof = 1;
            return 0;
        }
        ++bad;
    }
    g_session.eof = 1;
    return 0;
}

static void fill_output(rwp_mp3_request* r) {
    uint32_t written = 0;
    if (r->out != 0 && r->out_capacity >= 4u) {
        for (;;) {
            drain_pcm(r->out, r->out_capacity, &written);
            if (g_session.pcm_offset < g_session.pcm_length) break;
            if (g_session.eof) break;
            if (r->out_capacity - written < g_session.channels * 2u) break;
            if (!decode_one_frame()) break;
        }
    }
    if (g_session.format_changed && r->error[0] == '\0')
        say(r, "the song changes its sample rate or channel count part way, so it stops there");
    r->out_bytes = written;
    r->sample_rate = g_session.sample_rate;
    r->channels = g_session.channels;
    r->eof = (g_session.eof && g_session.pcm_offset >= g_session.pcm_length) ? 1u : 0u;
}

static int32_t op_open(rwp_mp3_request* r) {
    mp3_close_session();
    if (r->input == 0 || r->input_bytes == 0) {
        say(r, "empty MP3 buffer");
        return RWP_LAUNCH_FAILED;
    }
    g_host->fill_bytes(&g_session, 0, (uint32_t)sizeof(g_session));
    mad_stream_init(&g_session.stream);
    /* mad_frame_init in libogc's frame.o uses R_PPC_EMB_SDA21 on
     * mad_timer_zero; zeroing the whole struct is identical and lets
     * --gc-sections drop frame.o's mad_frame_init. */
    g_host->fill_bytes(&g_session.frame, 0, (uint32_t)sizeof(g_session.frame));
    mad_synth_init(&g_session.synth);
    g_session.open = 1;
    g_session.input = r->input;
    g_session.input_bytes = r->input_bytes;
    g_session.input_pos = skip_id3v2(r->input, r->input_bytes);
    feed_stream();
    if (!decode_one_frame()) {
        mp3_close_session();
        say(r, "not a valid MP3 stream");
        return RWP_LAUNCH_FAILED;
    }
    fill_output(r);
    return RWP_MP3_OK;
}

static int32_t op_decode(rwp_mp3_request* r) {
    if (!g_session.open) {
        say(r, "MP3 stream is not open");
        return RWP_LAUNCH_FAILED;
    }
    fill_output(r);
    return RWP_MP3_OK;
}

static int32_t mp3_launch(const void* request, uint32_t request_bytes) {
    rwp_mp3_request* r = (rwp_mp3_request*)request;
    if (request_bytes != sizeof(rwp_mp3_request) || r == 0 || r->size != sizeof(rwp_mp3_request))
        return RWP_LAUNCH_FAILED;
    r->out_bytes = 0;
    r->sample_rate = 0;
    r->channels = 0;
    r->eof = 0;
    r->error[0] = '\0';
    if (r->op == RWP_MP3_OP_OPEN) return op_open(r);
    if (r->op == RWP_MP3_OP_DECODE) return op_decode(r);
    if (r->op == RWP_MP3_OP_CLOSE) {
        mp3_close_session();
        return RWP_MP3_OK;
    }
    say(r, "unknown MP3 plugin operation");
    return RWP_LAUNCH_FAILED;
}

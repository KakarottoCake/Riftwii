/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The pads plugin (docs/PLUGINS.md, "The pads plugin"): carries the
 * builds of the in-game pad code (runtime/pad: the GameCube adapter, the
 * other USB pads, the HOME Menu by the controller and the Wii controller
 * stand-ins), which the DOL used to embed. Each is kept as a zstd frame
 * packed against one dictionary the builds share (padsblobs.S); its launch
 * unpacks the dictionary into the plugin arena, then the build the DOL asks
 * for into the DOL's buffer, with the loader's decoder (rwp_host's zstd_*);
 * the DOL checks it, shuts the plugin down and puts it into the game itself
 * (wii/hooks/padhook.cpp), as before. */
#include "riftwii/plugin_api.h"
#include "riftwii/plugin_pads.h"

#define PADS_VERSION 1u

typedef struct pads_build {
    const uint8_t* bytes;
    uint32_t size;
} pads_build;

/* padsblobs.S: the builds' zstd frames, in padhook.cpp's BlobKind order,
 * and the dictionary they were packed against, a plain zstd frame. */
extern const pads_build pads_builds[RWP_PAD_BUILDS];
extern const pads_build pads_dict;

static const rwp_host* g_host;
/* The dictionary unpacked, in the plugin arena: taken by the first launch
 * and kept (the arena has no free; it goes back when the plugin does). */
static void* g_dict;
static uint32_t g_dict_bytes;

int32_t rwp_init(const rwp_host* host);
void rwp_shutdown(void);
static int32_t pads_launch(const void* request, uint32_t request_bytes);

const rwp_plugin rwp_exports = {
    sizeof(rwp_plugin), RWP_API_VERSION, PADS_VERSION, 0, 0, rwp_shutdown, pads_launch,
};

int32_t rwp_init(const rwp_host* host) {
    /* move_bytes is API 2's, zstd_decompress_dict later: an older table is
     * refused before it is used. */
    if (host->api_version != RWP_API_VERSION || !RWP_HOST_HAS(host, move_bytes) ||
        !RWP_HOST_HAS(host, zstd_decompress_dict))
        return 1;
    g_host = host;
    return 0;
}

void rwp_shutdown(void) {}

static void say(rwp_pads_request* r, const char* text) {
    uint32_t i = 0;
    while (text[i] != '\0' && i + 1 < RWP_PADS_ERROR_BYTES) {
        r->error[i] = text[i];
        ++i;
    }
    r->error[i] = '\0';
}

/* The dictionary into the plugin arena, once: RWP_PADS_COPIED, or a
 * launch failure with the reason in the request. */
static int32_t unpack_dict(rwp_pads_request* r) {
    unsigned long long bytes;
    size_t got;
    void* to;
    if (g_dict != 0) return RWP_PADS_COPIED;
    bytes = g_host->zstd_frame_size(pads_dict.bytes, pads_dict.size);
    if (bytes == 0 || bytes > 0xFFFFFFFFull) {
        say(r, "the pad builds' dictionary in the plugin is damaged");
        return RWP_LAUNCH_FAILED;
    }
    to = g_host->arena_alloc((uint32_t)bytes);
    if (to == 0) {
        say(r, "no room in the plugin arena for the pad builds' dictionary");
        return RWP_LAUNCH_NO_MEMORY;
    }
    got = g_host->zstd_decompress(to, (size_t)bytes, pads_dict.bytes, pads_dict.size);
    if (g_host->zstd_is_error(got) || got != bytes) {
        say(r, "the pad builds' dictionary in the plugin is damaged");
        return RWP_LAUNCH_FAILED;
    }
    g_dict = to;
    g_dict_bytes = (uint32_t)got;
    return RWP_PADS_COPIED;
}

static int32_t pads_launch(const void* request, uint32_t request_bytes) {
    rwp_pads_request* r = (rwp_pads_request*)request;
    const pads_build* b;
    unsigned long long bytes;
    size_t got;
    if (request_bytes != sizeof(rwp_pads_request) || r == 0 || r->size != sizeof(rwp_pads_request))
        return RWP_LAUNCH_FAILED; /* no request of this plugin's to say why in */
    r->written = 0;
    r->error[0] = '\0';
    if (r->build >= RWP_PAD_BUILDS) {
        say(r, "no such pad build");
        return RWP_LAUNCH_FAILED;
    }
    b = &pads_builds[r->build];
    /* The build's own size, from its frame. */
    bytes = g_host->zstd_frame_size(b->bytes, b->size);
    if (bytes == 0 || bytes > 0xFFFFFFFFull) {
        say(r, "the pad build in the plugin is damaged");
        return RWP_LAUNCH_FAILED;
    }
    if (r->out == 0 || ((uint32_t)(uintptr_t)r->out & 31u) != 0 || r->capacity < bytes) {
        say(r, "the buffer for the pad build is too small or not aligned");
        return RWP_LAUNCH_FAILED;
    }
    {
        const int32_t dict = unpack_dict(r);
        if (dict != RWP_PADS_COPIED) return dict;
    }
    got = g_host->zstd_decompress_dict(r->out, r->capacity, b->bytes, b->size, g_dict, g_dict_bytes);
    if (g_host->zstd_is_error(got) || got != bytes) {
        say(r, "the pad build in the plugin is damaged");
        return RWP_LAUNCH_FAILED;
    }
    g_host->flush_range(r->out, (uint32_t)got);
    r->written = (uint32_t)got;
    return RWP_PADS_COPIED;
}

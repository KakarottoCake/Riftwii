/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_GC_NETPLAY_H
#define RIFTWII_GC_NETPLAY_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define GC_NET_WINDOW 32u
#define GC_NET_BATCH 16u
#define GC_NET_BYTES 320u
#define GC_NET_HOST 1u
#define GC_NET_GUEST 2u

struct gc_net_pad {
    uint8_t data[10]; /* PADStatus without error and padding. */
};

struct gc_net_sample {
    struct gc_net_pad pad;
    uint32_t reads;
};

struct gc_net_rate {
    uint32_t sent, sent_bytes, received, received_bytes;
};

struct gc_netplay {
    uint32_t role, delay, session;
    uint32_t frame, sampled, received, ack, advertised;
    uint32_t hash_frame, hash, peer_frame, peer_hash, comparisons, mismatch;
    uint32_t completed, jitter, last_send, last_poll, rate_start;
    struct gc_net_rate current, previous;
    uint32_t callback, random_word[3], seed;
    struct gc_net_pad live;
    struct gc_net_sample local[GC_NET_WINDOW], remote[GC_NET_WINDOW];
    uint32_t pending_read, media_count, media_reads;
    struct { uint32_t start, bytes; } media[16];
};

/* Call with zeroed storage and a negotiated delay of 1..12. */
int gc_net_sample_input(struct gc_netplay* play);
int gc_net_ready(const struct gc_netplay* play);
int gc_net_release_read(const struct gc_netplay* play);
void gc_net_pads(const struct gc_netplay* play, uint8_t* status);
uint32_t gc_net_encode(const struct gc_netplay* play, uint8_t* packet);
int gc_net_receive(struct gc_netplay* play, const uint8_t* packet, uint32_t size);
void gc_net_checkpoint(struct gc_netplay* play, uint32_t hash);
int gc_net_due(const struct gc_netplay* play, uint32_t elapsed);

#ifdef __cplusplus
}
#endif
#endif

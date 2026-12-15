/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "gc_netplay.h"

#define HEADER 32u
#define SLOT(frame) ((frame) % GC_NET_WINDOW)

static void put_word(uint8_t* dest, uint32_t value) {
    dest[0] = value >> 24;
    dest[1] = value >> 16;
    dest[2] = value >> 8;
    dest[3] = value;
}

static uint32_t word(const uint8_t* src) {
    return (uint32_t)src[0] << 24 | (uint32_t)src[1] << 16 | (uint32_t)src[2] << 8 | src[3];
}

int gc_net_sample_input(struct gc_netplay* play) {
    struct gc_net_sample* sample;
    if (play->frame >= 0x7fffffffu || play->sampled - play->ack >= GC_NET_WINDOW - 1) return 0;
    if (!play->sampled) play->sampled = play->delay;
    ++play->sampled;
    sample = &play->local[SLOT(play->sampled)];
    sample->pad = play->live;
    sample->reads = play->role == GC_NET_HOST ? play->completed : 0;
    return 1;
}

int gc_net_ready(const struct gc_netplay* play) {
    uint32_t next = play->frame + 1;
    if (next > play->received || next > play->sampled) return 0;
    if (play->role == GC_NET_HOST) return 1;
    /* The sample taken at the boundary carries the host's last completed
     * read there. Its input belongs to a later update, its fence to now. */
    next += play->delay;
    if (next > play->received) return 0;
    /* A future request cannot finish until the game gets to issue it.
     * Only stall for data already requested and due on this boundary. */
    return !play->pending_read || play->completed >= play->remote[SLOT(next)].reads;
}

int gc_net_release_read(const struct gc_netplay* play) {
    uint32_t fence = play->frame + 1 + play->delay;
    if (!play->frame || play->role == GC_NET_HOST) return 1;
    return fence <= play->received && play->completed < play->remote[SLOT(fence)].reads;
}

void gc_net_pads(const struct gc_netplay* play, uint8_t* status) {
    uint32_t index;
    uint32_t local = play->role == GC_NET_HOST ? 0 : 12;
    for (index = 0; index < 48; ++index) status[index] = 0;
    for (index = 0; index < 10; ++index) {
        status[local + index] = play->local[SLOT(play->frame)].pad.data[index];
        status[12 - local + index] = play->remote[SLOT(play->frame)].pad.data[index];
    }
    status[34] = status[46] = 0xff;
}

int gc_net_due(const struct gc_netplay* play, uint32_t elapsed) {
    uint32_t cadence = play->delay < 4 ? play->delay : 4;
    if (!play->advertised || play->sampled - play->advertised >= cadence) return 1;
    if (play->sampled > play->ack || play->received <= play->frame) return elapsed >= 4050000u;
    return elapsed >= 20250000u;
}

static void compare(struct gc_netplay* play) {
    if (!play->hash_frame || play->peer_frame != play->hash_frame) return;
    if (play->hash != play->peer_hash && !play->mismatch) play->mismatch = play->hash_frame;
    ++play->comparisons;
}

void gc_net_checkpoint(struct gc_netplay* play, uint32_t hash) {
    play->hash_frame = play->frame;
    play->hash = hash;
    compare(play);
}

uint32_t gc_net_encode(const struct gc_netplay* play, uint8_t* packet) {
    struct gc_net_sample previous;
    uint32_t count = play->sampled - play->ack;
    uint32_t offset = HEADER;
    uint32_t run = 0;
    uint32_t index;
    /* The sender never overwrites the acknowledged baseline until a
     * newer ACK arrives. This also suppresses unchanged read counters. */
    previous = play->local[SLOT(play->ack)];
    if (count > GC_NET_BATCH) count = GC_NET_BATCH;
    put_word(packet, 0x52574241u);
    packet[4] = 1;
    packet[5] = 2;
    put_word(packet + 8, play->session);
    put_word(packet + 12, play->ack + 1);
    put_word(packet + 16, play->received);
    put_word(packet + 20, play->hash_frame);
    put_word(packet + 24, play->hash);
    packet[28] = play->role;
    packet[29] = play->delay;
    packet[30] = count;
    packet[31] = 0;
    for (index = 0; index < count; ++index) {
        const struct gc_net_sample* sample = &play->local[SLOT(play->ack + 1 + index)];
        uint32_t mask = sample->reads != previous.reads ? 1024 : 0;
        uint32_t field;
        for (field = 0; field < 10; ++field)
            if (sample->pad.data[field] != previous.pad.data[field]) mask |= 1u << field;
        if (!mask) {
            if (!run) packet[offset++] = 0x80;
            packet[offset - 1] = 0x80 | ++run;
            continue;
        }
        run = 0;
        packet[offset++] = mask >> 8;
        packet[offset++] = mask;
        for (field = 0; field < 10; ++field)
            if (mask & (1u << field)) packet[offset++] = sample->pad.data[field];
        if (mask & 1024) {
            put_word(packet + offset, sample->reads);
            offset += 4;
        }
        previous = *sample;
    }
    packet[6] = (offset - 8) >> 8;
    packet[7] = offset - 8;
    return offset;
}

int gc_net_receive(struct gc_netplay* play, const uint8_t* packet, uint32_t size) {
    struct gc_net_sample decoded[GC_NET_BATCH];
    struct gc_net_sample sample;
    uint32_t first, ack, count, checkpoint, index = 0, offset = HEADER;
    if (size < HEADER || size > GC_NET_BYTES || word(packet) != 0x52574241u ||
        packet[4] != 1 || packet[5] != 2 || (uint32_t)packet[6] * 256 + packet[7] != size - 8 ||
        word(packet + 8) != play->session || packet[28] != 3 - play->role ||
        packet[29] != play->delay || packet[31]) return 0;
    first = word(packet + 12);
    ack = word(packet + 16);
    checkpoint = word(packet + 20);
    count = packet[30];
    if (!first || first > play->received + 1 || count > GC_NET_BATCH || ack > play->sampled ||
        first + count > play->frame + GC_NET_WINDOW || checkpoint > play->frame + GC_NET_WINDOW ||
        checkpoint % 60) return 0;
    /* Decode to scratch: even a malformed final byte must not publish an ACK. */
    if (play->received - (first - 1) >= GC_NET_WINDOW) return 0;
    sample = play->remote[SLOT(first - 1)];
    while (index < count) {
        uint32_t mask, field;
        if (offset == size) return 0;
        mask = packet[offset++];
        if (mask & 128) {
            uint32_t run = mask & 127;
            if (!run || run > count - index) return 0;
            while (run--) decoded[index++] = sample;
            continue;
        }
        if (mask > 7 || offset == size) return 0;
        mask = mask * 256 + packet[offset++];
        if (!mask) return 0;
        for (field = 0; field < 10; ++field) {
            if (!(mask & (1u << field))) continue;
            if (offset == size) return 0;
            sample.pad.data[field] = packet[offset++];
        }
        if (mask & 1024) {
            if (play->role != GC_NET_GUEST || size - offset < 4) return 0;
            sample.reads = word(packet + offset);
            offset += 4;
        }
        decoded[index++] = sample;
    }
    if (offset != size) return 0;
    for (index = 0; index < count; ++index) {
        if (first + index <= play->received) continue;
        play->remote[SLOT(first + index)] = decoded[index];
        play->received = first + index;
    }
    if (ack > play->ack) play->ack = ack;
    if (checkpoint > play->peer_frame) {
        play->peer_frame = checkpoint;
        play->peer_hash = word(packet + 24);
        compare(play);
    }
    return 1;
}

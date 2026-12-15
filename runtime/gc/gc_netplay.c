/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "gc_netplay.h"

#define HEADER 64u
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

uint32_t gc_net_period(uint32_t delay, uint32_t latency) {
    if (latency >= delay) return 1;
    return delay - latency + 1;
}

uint32_t gc_net_targets(uint32_t sample, uint32_t effective, uint32_t old_delay,
                        uint32_t new_delay, uint32_t* first) {
    *first = sample + (sample <= effective ? old_delay : new_delay);
    if (sample != effective) return 1;
    /* For a one-step increase the first target repeats the previous pad.
     * On a decrease discard this sample, never the already queued one. */
    if (new_delay < old_delay) return 0;
    return new_delay > old_delay ? 2 : 1;
}

static uint32_t differences(const struct gc_net_digest* left, const struct gc_net_digest* right) {
    uint32_t mask = 0;
    unsigned index;
    for (index = 0; index < 3; ++index)
        if (left->random[index] != right->random[index]) mask |= 1u << index;
    if (left->inputs != right->inputs) mask |= 8;
    if (left->reads != right->reads || left->count != right->count) mask |= 16;
    if (left->logic != right->logic) mask |= 32;
    if (left->history != right->history) mask |= 64;
    return mask;
}

int gc_net_vote(struct gc_net_judge* judge, uint32_t players, uint32_t player,
                uint32_t frame, const struct gc_net_digest* digest) {
    uint32_t bit;
    if (players < 2 || players > 4 || !player || player > players || frame != judge->frame) return 0;
    bit = 1u << (player - 1);
    if (judge->reports & bit) return 0;
    if (!judge->reports) judge->reference = *digest;
    judge->differences |= differences(&judge->reference, digest);
    judge->reports |= bit;
    return judge->reports == (1u << players) - 1;
}

static uint32_t mix(uint32_t hash, uint32_t value) {
    return (hash ^ value) * 16777619u;
}

/* Independent second lane across both streams, including their order. */
static uint32_t history_mix(uint32_t hash, uint32_t value) {
    hash += value + 0x9e3779b9u;
    return ((hash << 13) | (hash >> 19)) * 0x85ebca6bu;
}

void gc_net_read(struct gc_netplay* play, uint32_t offset, uint32_t bytes) {
    uint32_t slot = play->completed % 32;
    play->report.disc[slot].frame = play->frame;
    play->report.disc[slot].offset = offset;
    play->report.disc[slot].bytes = bytes;
    play->read_hash = mix(mix(mix(play->read_hash, play->frame), offset), bytes);
    play->history = history_mix(history_mix(history_mix(play->history, play->frame), offset), bytes);
}

void gc_net_record(struct gc_netplay* play, const uint8_t* pads) {
    unsigned index;
    uint8_t* history = play->report.pads[play->frame % 180];
    play->input_hash = mix(play->input_hash, play->frame);
    play->history = history_mix(play->history, play->frame);
    for (index = 0; index < 20; ++index) {
        history[index] = pads[index < 10 ? index : index + 2];
        play->input_hash = mix(play->input_hash, history[index]);
        play->history = history_mix(play->history, history[index]);
    }
}

int gc_net_wait(struct gc_netplay* play, uint32_t elapsed) {
    if (elapsed >= GC_NET_SECOND / 4 && !play->report.waiting) {
        play->report.waiting = 3 - play->role;
        play->waiting_frame = play->frame;
        ++play->waits;
    }
    if (elapsed >= GC_NET_TIMEOUT) play->report.timeout = play->report.waiting;
    return play->report.timeout != 0;
}

int gc_net_sample_input(struct gc_netplay* play) {
    struct gc_net_sample* sample;
    if (play->frame >= 0x7fffffffu || play->sampled - play->ack >= GC_NET_WINDOW - 1) return 0;
    if (!play->sampled) play->sampled = play->delay;
    ++play->sampled;
    sample = &play->local[SLOT(play->sampled)];
    sample->pad = play->live;
    sample->reads = play->role == GC_NET_HOST ? play->completed : 0;
    if (play->delay <= play->latency + 1) {
        const struct gc_net_sample* previous = &play->local[SLOT(play->sampled - 1)];
        unsigned index;
        for (index = 0; index < 10; ++index)
            if (sample->pad.data[index] != previous->pad.data[index]) play->urgent = 1;
    }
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
    /* A chain of reads can have a gap between callbacks. Absence of a
     * pending request is not proof that the loading thread is finished. */
    if (play->held_frame == play->frame + 1) return 1;
    return play->completed == play->remote[SLOT(next)].reads;
}

int gc_net_release_read(const struct gc_netplay* play) {
    uint32_t fence = play->frame + 1 + play->delay;
    if (play->stopped) return 0;
    /* Once the host publishes its fence the next completion must belong
     * to the next update, even if the host is still waiting for input. */
    if (play->role == GC_NET_HOST) return play->sampled < fence;
    if (!play->frame) return 1;
    if (play->held_frame == play->frame + 1) return 0;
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
    uint32_t cadence = gc_net_period(play->delay, play->latency);
    if (play->urgent) return 1;
    if (play->hash_frame && play->peer_verdict < play->hash_frame && elapsed >= 4050000u) return 1;
    if (!play->advertised || play->sampled - play->advertised >= cadence) return 1;
    if (play->sampled > play->ack || play->received <= play->frame) return elapsed >= 4050000u;
    return elapsed >= 20250000u;
}

static void compare(struct gc_netplay* play) {
    struct gc_net_judge judge;
    if (!play->hash_frame || play->peer_frame != play->hash_frame || play->compared == play->hash_frame) return;
    judge.frame = play->hash_frame;
    judge.reports = 0;
    judge.differences = 0;
    gc_net_vote(&judge, 2, play->role, judge.frame, &play->report.own);
    gc_net_vote(&judge, 2, 3 - play->role, judge.frame, &play->report.peer);
    play->compared = judge.frame;
    play->report.differences = judge.differences;
    if (play->hash != play->peer_hash || judge.differences) play->mismatch = judge.frame;
    play->urgent = 1;
    ++play->comparisons;
}

void gc_net_checkpoint(struct gc_netplay* play, uint32_t hash) {
    play->hash_frame = play->frame;
    play->hash = hash;
    play->urgent = 1;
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
    packet[5] = GC_NET_INPUT;
    put_word(packet + 8, play->session);
    put_word(packet + 12, play->ack + 1);
    put_word(packet + 16, play->received);
    put_word(packet + 20, play->hash_frame);
    put_word(packet + 24, play->hash);
    packet[28] = play->role;
    packet[29] = play->delay;
    packet[30] = count;
    packet[31] = 0;
    if (play->compared && play->compared == play->hash_frame)
        packet[31] = play->role == GC_NET_HOST && play->mismatch == play->hash_frame ? 2 : 1;
    for (index = 0; index < 3; ++index) put_word(packet + 32 + index * 4, play->report.own.random[index]);
    put_word(packet + 44, play->report.own.inputs);
    put_word(packet + 48, play->report.own.reads);
    put_word(packet + 52, play->report.own.count);
    put_word(packet + 56, play->report.own.logic);
    put_word(packet + 60, play->report.own.history);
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
        packet[4] != 1 || packet[5] != GC_NET_INPUT || (uint32_t)packet[6] * 256 + packet[7] != size - 8 ||
        word(packet + 8) != play->session || packet[28] != 3 - play->role ||
        packet[29] != play->delay || packet[31] > 2 || (packet[31] == 2 && play->role != GC_NET_GUEST)) return 0;
    first = word(packet + 12);
    ack = word(packet + 16);
    checkpoint = word(packet + 20);
    count = packet[30];
    if (!first || first > play->received + 1 || count > GC_NET_BATCH || ack > play->sampled ||
        first + count > play->frame + GC_NET_WINDOW || checkpoint > play->frame + GC_NET_WINDOW ||
        checkpoint % GC_NET_INTERVAL || (!checkpoint && packet[31])) return 0;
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
        for (index = 0; index < 3; ++index) play->report.peer.random[index] = word(packet + 32 + index * 4);
        play->report.peer.inputs = word(packet + 44);
        play->report.peer.reads = word(packet + 48);
        play->report.peer.count = word(packet + 52);
        play->report.peer.logic = word(packet + 56);
        play->report.peer.history = word(packet + 60);
        play->peer_frame = checkpoint;
        play->peer_hash = word(packet + 24);
        compare(play);
    }
    if (packet[31] && checkpoint == play->peer_frame) {
        play->peer_verdict = checkpoint;
        if (packet[31] == 2 && checkpoint == play->hash_frame) play->mismatch = checkpoint;
    }
    return 1;
}

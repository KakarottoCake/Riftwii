/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "gc_netplay.h"

#define HEADER 32u
#define CHECKPOINT_BYTES 32u
#define SLOT(frame) ((frame) % GC_NET_WINDOW)

static void gc_net_put_word(uint8_t* dest, uint32_t value) {
    dest[0] = value >> 24;
    dest[1] = value >> 16;
    dest[2] = value >> 8;
    dest[3] = value;
}

static uint32_t gc_net_word(const uint8_t* src) {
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

static uint32_t gc_net_differences(const struct gc_net_digest* left, const struct gc_net_digest* right) {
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
    judge->differences |= gc_net_differences(&judge->reference, digest);
    judge->reports |= bit;
    return judge->reports == (1u << players) - 1;
}

static uint32_t gc_net_mix(uint32_t hash, uint32_t value) {
    return (hash ^ value) * 16777619u;
}

/* Independent second lane across both streams, including their order. */
static uint32_t gc_net_history_mix(uint32_t hash, uint32_t value) {
    hash += value + 0x9e3779b9u;
    return ((hash << 13) | (hash >> 19)) * 0x85ebca6bu;
}

/* Whether a read was one of the requests held back from an interrupt or
 * another thread. gc_net_admit files admission n at slot n % 128, and only
 * the last GC_NET_REQUESTS can still be waiting for their delivery. */
int gc_net_was_held(const struct gc_netplay* play, uint32_t offset, uint32_t bytes) {
    for (uint32_t back = 0; back < GC_NET_REQUESTS && back < play->pushed; ++back) {
        const unsigned slot = (play->pushed - back) % 128;
        if (play->admissions[slot].offset == offset && play->admissions[slot].bytes == bytes) return 1;
    }
    return 0;
}

void gc_net_read(struct gc_netplay* play, uint32_t offset, uint32_t bytes, uint32_t result) {
    if (gc_net_was_held(play, offset, bytes)) {
        play->stream_hash = gc_net_mix(gc_net_mix(play->stream_hash, offset), bytes);
        ++play->stream_reads;
        return;
    }
    uint32_t slot = play->completed % 32;
    play->report.disc[slot].frame = play->frame;
    play->report.disc[slot].offset = offset;
    play->report.disc[slot].bytes = bytes;
    /* The result too: a read that worked on one console and failed on
     * another hands the games different data at the same update
     * (CodeRabbit on #798). */
    play->read_hash = gc_net_mix(gc_net_mix(gc_net_mix(gc_net_mix(play->read_hash, play->frame), offset), bytes), result);
    play->history =
        gc_net_history_mix(gc_net_history_mix(gc_net_history_mix(gc_net_history_mix(play->history, play->frame), offset), bytes), result);
}

void gc_net_record(struct gc_netplay* play, const uint8_t* pads) {
    unsigned index;
    uint8_t* history = play->report.pads[play->frame % 180];
    play->input_hash = gc_net_mix(play->input_hash, play->frame);
    play->history = gc_net_history_mix(play->history, play->frame);
    for (index = 0; index < 40; ++index) {
        uint8_t value = pads[index + 2 * (index / 10)];
        if (index < 20) history[index] = value;
        play->input_hash = gc_net_mix(play->input_hash, value);
        play->history = gc_net_history_mix(play->history, value);
    }
}

/* The player whose console hasn't sent its input for the next update yet:
 * that console's first seat, counted from 1, so a stall names the one that
 * stopped rather than always "player 2" (CodeRabbit on #798). */
uint32_t gc_net_missing_player(const struct gc_netplay* play) {
    const uint32_t next = play->frame + 1;
    unsigned index;
    if (play->links == 0) return 3 - play->role;  /* the original two-console form */
    for (index = 0; index < play->links; ++index) {
        const struct gc_net_link* peer = &play->peers[index];
        if (peer->received >= next) continue;
        return peer->seats ? peer->first + 1 : GC_NET_SOMEONE;
    }
    return GC_NET_SOMEONE;
}

int gc_net_wait(struct gc_netplay* play, uint32_t elapsed) {
    if (elapsed >= GC_NET_SECOND / 4 && !play->report.waiting) {
        play->report.waiting = gc_net_missing_player(play);
        play->waiting_frame = play->frame;
        ++play->waits;
    }
    if (elapsed >= GC_NET_TIMEOUT) play->report.timeout = play->report.waiting;
    return play->report.timeout != 0;
}

/* Avoid compiler-generated libc calls for the four-controller records. */
static void gc_net_copy_pad(struct gc_net_pad* dest, const struct gc_net_pad* source) {
    for (unsigned index = 0; index < sizeof(dest->data); ++index) dest->data[index] = source->data[index];
}

static void gc_net_copy_sample(struct gc_net_sample* dest, const struct gc_net_sample* source) {
    gc_net_copy_pad(&dest->pad, &source->pad);
    dest->reads = source->reads;
    dest->held = source->held;
}

/* Sort only the agreed prefix, never a later request which happens to
 * have a lower offset on one console. */
int gc_net_take_request(struct gc_netplay* play, struct gc_net_request* result) {
    const unsigned slot = SLOT(play->frame);
    uint32_t limit = play->local[slot].held;
    if (play->remote[slot].held < limit) limit = play->remote[slot].held;
    if (play->pushed >= limit || limit > play->held) return 0;

    struct gc_net_request* first = &play->requests[play->pushed % GC_NET_REQUESTS];
    struct gc_net_request* best = first;
    for (uint32_t index = play->pushed + 1; index < limit; ++index) {
        struct gc_net_request* item = &play->requests[index % GC_NET_REQUESTS];
        if (item->offset < best->offset || (item->offset == best->offset && item->bytes < best->bytes))
            best = item;
    }
    *result = *best;
    *best = *first;
    ++play->pushed;
    return 1;
}

int gc_net_sample_input(struct gc_netplay* play) {
    struct gc_net_sample* sample;
    if (play->frame >= 0x7fffffffu || play->sampled - play->ack >= GC_NET_WINDOW - 1) return 0;
    if (!play->sampled) play->sampled = play->delay;
    ++play->sampled;
    sample = &play->local[SLOT(play->sampled)];
    gc_net_copy_pad(&sample->pad, &play->live);
    sample->reads = play->available;
    sample->held = play->held;
    if (play->delay <= play->latency + 1) {
        const struct gc_net_sample* previous = &play->local[SLOT(play->sampled - 1)];
        unsigned index;
        for (index = 0; index < sizeof(sample->pad.data); ++index)
            if (sample->pad.data[index] != previous->pad.data[index]) play->urgent = 1;
    }
    return 1;
}

/* A controller manager that reads once per update can give the next
 * contiguous chunk of a stream a fixed deadline. The previous chunk's
 * delivery is already synchronized. Wait for local storage at the next
 * update instead of adding a whole input delay to every 4 KiB chunk.
 * Interrupt-driven samplers and independently started reads still need
 * the ordinary shared completion count. */
static int gc_net_stream_continues(const struct gc_netplay* play) {
    if (!play->direct_stream || !play->frame || play->issued < 2) return 0;
    unsigned current = play->issued % 512;
    unsigned previous = (play->issued - 1) % 512;
    if (play->trace[current].delivery != UINT32_MAX || play->trace[current].issue != play->frame ||
        play->trace[previous].delivery != play->frame) return 0;
    uint32_t start = play->trace[previous].offset;
    uint32_t next = play->trace[current].offset;
    return next > start && next - start == play->trace[previous].bytes;
}

int gc_net_ready(const struct gc_netplay* play) {
    uint32_t next = play->frame + 1;
    if (gc_net_stream_continues(play) && play->finished != play->issued) return 0;
    return next <= play->received && next <= play->sampled;
}

int gc_net_release_read(const struct gc_netplay* play) {
    uint32_t next = play->frame + 1;
    if (play->stopped || !gc_net_ready(play) || play->held_frame == next) return 0;
    if (gc_net_stream_continues(play)) return play->pending_read != 0;
    const uint32_t retired = play->completed + play->discarded;
    return retired < play->local[SLOT(next)].reads && retired < play->remote[SLOT(next)].reads;
}

void gc_net_capture(struct gc_netplay* play, const uint8_t* status) {
    for (unsigned port = 0; port < play->seats; ++port) {
        const uint8_t* pad = status + port * 12;
        for (unsigned field = 0; field < 10; ++field)
            play->live.data[port * 10 + field] = pad[10] ? 0 : pad[field];
    }
}

void gc_net_pads(const struct gc_netplay* play, uint8_t* status) {
    const unsigned slot = SLOT(play->frame);
    const unsigned total = play->total ? play->total : 2;
    const unsigned first = play->total ? play->first : play->role - 1;
    const unsigned seats = play->total ? play->seats : 1;
    for (unsigned port = 0; port < 4; ++port) {
        uint8_t* pad = status + port * 12;
        const int local = port >= first && port < first + seats;
        const unsigned remote_index = port < first ? port : port - seats;
        const unsigned source = local ? port - first : remote_index;
        const struct gc_net_sample* sample = local ? &play->local[slot] : &play->remote[slot];
        for (unsigned field = 0; field < 10; ++field)
            pad[field] = port < total ? sample->pad.data[source * 10 + field] : 0;
        pad[10] = port < total ? 0 : 0xff;
        pad[11] = 0;
    }
}

uint32_t gc_net_send_limit(const struct gc_netplay* play) {
    if (play->links > 1 && play->received < play->sampled) return play->received;
    return play->sampled;
}

int gc_net_due(const struct gc_netplay* play, uint32_t elapsed) {
    uint32_t cadence = gc_net_period(play->delay, play->latency);
    if (play->urgent) return 1;
    if (play->hash_frame && play->peer_verdict < play->hash_frame && elapsed >= 4050000u) return 1;
    uint32_t limit = gc_net_send_limit(play);
    if ((!play->advertised && limit) || limit - play->advertised >= cadence) return 1;
    if (play->received <= play->frame) return elapsed >= 4050000u;
    if (play->advertised > play->ack) return elapsed >= (cadence + 3) * 1012500u;
    return elapsed >= 20250000u;
}

static void gc_net_compare(struct gc_netplay* play) {
    struct gc_net_judge judge;
    if (!play->hash_frame || play->peer_frame != play->hash_frame || play->compared == play->hash_frame) return;
    judge.frame = play->hash_frame;
    judge.reports = 0;
    judge.differences = 0;
    const unsigned links = play->links ? play->links : 1;
    gc_net_vote(&judge, links + 1, 1, judge.frame, &play->report.own);
    for (unsigned index = 0; index < links; ++index) {
        const struct gc_net_link* peer = &play->peers[index];
        gc_net_vote(&judge, links + 1, index + 2, judge.frame, &peer->digest);
        if (peer->hash != play->hash || gc_net_differences(&play->report.own, &peer->digest))
            play->report.peer = peer->digest;
        if (peer->hash != play->hash) play->mismatch = judge.frame;
    }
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
    gc_net_compare(play);
}

uint32_t gc_net_encode(const struct gc_netplay* play, uint8_t* packet) {
    return gc_net_encode_for(play, 0, packet);
}

/* The hub sends the other seats in player order. A guest already has
 * its own delayed inputs, so it never has to receive them back. */
static void gc_net_outgoing_sample(const struct gc_netplay* play, unsigned link, unsigned slot,
                            struct gc_net_sample* result) {
    gc_net_copy_sample(result, &play->local[slot]);
    if (play->links <= 1) return;
    const struct gc_net_link* guest = &play->peers[link];
    const struct gc_net_sample* remote = &play->remote[slot];
    if (remote->reads < result->reads) result->reads = remote->reads;
    if (remote->held < result->held) result->held = remote->held;
    unsigned dest = play->seats * 10;
    for (unsigned seat = play->seats; seat < play->total; ++seat) {
        if (seat >= guest->first && seat < guest->first + guest->seats) continue;
        for (unsigned field = 0; field < 10; ++field)
            result->pad.data[dest++] = remote->pad.data[(seat - play->seats) * 10 + field];
    }
}

uint32_t gc_net_encode_for(const struct gc_netplay* play, unsigned link, uint8_t* packet) {
    struct gc_net_sample previous;
    uint32_t count = gc_net_send_limit(play) - play->ack;
    uint32_t offset = HEADER;
    uint32_t run = 0;
    uint32_t index;
    /* The sender never overwrites the acknowledged baseline until a
     * newer ACK arrives. This also suppresses unchanged read counters. */
    gc_net_outgoing_sample(play, link, SLOT(play->ack), &previous);
    if (count > GC_NET_BATCH) count = GC_NET_BATCH;
    gc_net_put_word(packet, 0x52574241u);
    packet[4] = 2;
    packet[5] = GC_NET_INPUT;
    gc_net_put_word(packet + 8, play->links ? play->peers[link].session : play->session);
    gc_net_put_word(packet + 12, play->ack + 1);
    gc_net_put_word(packet + 16, play->received);
    /* A peer verdict proves the digest arrived. Keep repeating the verdict
     * in case our last reply was lost, but not the eight digest words. */
    const int report = play->hash_frame > play->peer_verdict;
    gc_net_put_word(packet + 20, report ? play->hash_frame : 0);
    gc_net_put_word(packet + 24, report ? play->hash : play->compared);
    packet[28] = play->role;
    packet[29] = play->delay;
    packet[30] = count;
    packet[31] = 0;
    if (play->compared && play->compared == play->hash_frame)
        packet[31] = play->role == GC_NET_HOST && play->mismatch == play->hash_frame ? 2 : 1;
    if (report) {
        for (index = 0; index < 3; ++index) gc_net_put_word(packet + 32 + index * 4, play->report.own.random[index]);
        gc_net_put_word(packet + 44, play->report.own.inputs);
        gc_net_put_word(packet + 48, play->report.own.reads);
        gc_net_put_word(packet + 52, play->report.own.count);
        gc_net_put_word(packet + 56, play->report.own.logic);
        gc_net_put_word(packet + 60, play->report.own.history);
        offset += CHECKPOINT_BYTES;
    }
    for (index = 0; index < count; ++index) {
        struct gc_net_sample sample;
        gc_net_outgoing_sample(play, link, SLOT(play->ack + 1 + index), &sample);
        unsigned changed = sample.reads != previous.reads ? 16 : 0;
        if (sample.held != previous.held) changed |= 32;
        unsigned masks[4];
        for (unsigned port = 0; port < 4; ++port) {
            masks[port] = 0;
            for (unsigned field = 0; field < 10; ++field) {
                unsigned byte = port * 10 + field;
                if (sample.pad.data[byte] != previous.pad.data[byte]) masks[port] |= 1u << field;
            }
            if (masks[port]) changed |= 1u << port;
        }
        if (!changed) {
            if (!run) packet[offset++] = 0x80;
            packet[offset - 1] = 0x80 | ++run;
            continue;
        }
        run = 0;
        packet[offset++] = changed;
        for (unsigned port = 0; port < 4; ++port) {
            if (!masks[port]) continue;
            packet[offset++] = masks[port] >> 8;
            packet[offset++] = masks[port];
            for (unsigned field = 0; field < 10; ++field)
                if (masks[port] & (1u << field)) packet[offset++] = sample.pad.data[port * 10 + field];
        }
        if (changed & 16) {
            gc_net_put_word(packet + offset, sample.reads);
            offset += 4;
        }
        if (changed & 32) {
            gc_net_put_word(packet + offset, sample.held);
            offset += 4;
        }
        gc_net_copy_sample(&previous, &sample);
    }
    packet[6] = (offset - 8) >> 8;
    packet[7] = offset - 8;
    return offset;
}

int gc_net_receive(struct gc_netplay* play, const uint8_t* packet, uint32_t size) {
    return gc_net_receive_from(play, 0, packet, size);
}

/* Publish only the contiguous prefix confirmed by every console. The
 * slowest acknowledgement also pins the delta baseline for all links. */
static void gc_net_collect(struct gc_netplay* play) {
    const unsigned links = play->links ? play->links : 1;
    uint32_t received = play->peers[0].received;
    play->ack = play->peers[0].ack;
    play->peer_frame = play->peers[0].checkpoint;
    play->peer_verdict = play->peers[0].verdict;
    for (unsigned index = 1; index < links; ++index) {
        const struct gc_net_link* peer = &play->peers[index];
        if (peer->received < received) received = peer->received;
        if (peer->ack < play->ack) play->ack = peer->ack;
        if (peer->checkpoint < play->peer_frame) play->peer_frame = peer->checkpoint;
        if (peer->verdict < play->peer_verdict) play->peer_verdict = peer->verdict;
    }
    while (play->received < received) {
        unsigned slot = SLOT(++play->received);
        struct gc_net_sample* merged = &play->remote[slot];
        merged->reads = play->peers[0].samples[slot].reads;
        merged->held = play->peers[0].samples[slot].held;
        unsigned dest = 0;
        for (unsigned index = 0; index < links; ++index) {
            const struct gc_net_link* peer = &play->peers[index];
            const struct gc_net_sample* sample = &peer->samples[slot];
            if (sample->reads < merged->reads) merged->reads = sample->reads;
            if (sample->held < merged->held) merged->held = sample->held;
            unsigned seats = play->links ? peer->seats : 1;
            for (unsigned byte = 0; byte < seats * 10; ++byte)
                merged->pad.data[dest++] = sample->pad.data[byte];
        }
    }
    if (play->peer_frame && play->peer_frame != play->compared) {
        play->peer_hash = play->peers[0].hash;
        play->report.peer = play->peers[0].digest;
        gc_net_compare(play);
    }
}

int gc_net_receive_from(struct gc_netplay* play, unsigned link, const uint8_t* packet, uint32_t size) {
    if (link >= (play->links ? play->links : 1)) return 0;
    struct gc_net_link* peer = &play->peers[link];
    struct gc_net_sample* decoded = play->decoded;
    struct gc_net_sample sample;
    uint32_t first, ack, count, checkpoint, index = 0, offset = HEADER;
    if (size < HEADER || size > GC_NET_BYTES || gc_net_word(packet) != 0x52574241u ||
        packet[4] != 2 || packet[5] != GC_NET_INPUT || (uint32_t)packet[6] * 256 + packet[7] != size - 8 ||
        gc_net_word(packet + 8) != (play->links ? peer->session : play->session) || packet[28] != 3 - play->role ||
        packet[29] != play->delay || packet[31] > 2 || (packet[31] == 2 && play->role != GC_NET_GUEST)) return 0;
    first = gc_net_word(packet + 12);
    ack = gc_net_word(packet + 16);
    checkpoint = gc_net_word(packet + 20);
    count = packet[30];
    if (!first || first > peer->received + 1 || count > GC_NET_BATCH || ack > gc_net_send_limit(play) ||
        first + count > play->frame + GC_NET_WINDOW || checkpoint > play->frame + GC_NET_WINDOW ||
        checkpoint % GC_NET_INTERVAL) return 0;
    uint32_t verdict = checkpoint ? checkpoint : gc_net_word(packet + 24);
    if (checkpoint) offset += CHECKPOINT_BYTES;
    if (size < offset || (!checkpoint && verdict > peer->checkpoint) ||
        (packet[31] && (!verdict || verdict % GC_NET_INTERVAL || verdict > play->hash_frame))) return 0;
    /* Decode to scratch: even a malformed final byte must not publish an ACK. */
    if (peer->received - (first - 1) >= GC_NET_WINDOW) return 0;
    gc_net_copy_sample(&sample, &peer->samples[SLOT(first - 1)]);
    while (index < count) {
        if (offset == size) return 0;
        unsigned changed = packet[offset++];
        if (changed & 128) {
            unsigned run = changed & 127;
            if (!run || run > count - index) return 0;
            while (run--) gc_net_copy_sample(&decoded[index++], &sample);
            continue;
        }
        const unsigned seats = play->links ? peer->seats : 1;
        if (!changed || (changed & ~(48u | ((1u << seats) - 1)))) return 0;
        for (unsigned port = 0; port < seats; ++port) {
            if (!(changed & (1u << port))) continue;
            if (size - offset < 2) return 0;
            unsigned mask = packet[offset] * 256u + packet[offset + 1];
            offset += 2;
            if (!mask || mask > 1023) return 0;
            for (unsigned field = 0; field < 10; ++field) {
                if (!(mask & (1u << field))) continue;
                if (offset == size) return 0;
                sample.pad.data[port * 10 + field] = packet[offset++];
            }
        }
        if (changed & 16) {
            if (size - offset < 4 || gc_net_word(packet + offset) < sample.reads) return 0;
            sample.reads = gc_net_word(packet + offset);
            offset += 4;
        }
        if (changed & 32) {
            if (size - offset < 4 || gc_net_word(packet + offset) < sample.held) return 0;
            sample.held = gc_net_word(packet + offset);
            offset += 4;
        }
        gc_net_copy_sample(&decoded[index++], &sample);
    }
    if (offset != size) return 0;
    for (index = 0; index < count; ++index) {
        if (first + index <= peer->received) continue;
        gc_net_copy_sample(&peer->samples[SLOT(first + index)], &decoded[index]);
        peer->received = first + index;
    }
    if (ack > peer->ack) peer->ack = ack;
    if (checkpoint > peer->checkpoint) {
        for (index = 0; index < 3; ++index) peer->digest.random[index] = gc_net_word(packet + 32 + index * 4);
        peer->digest.inputs = gc_net_word(packet + 44);
        peer->digest.reads = gc_net_word(packet + 48);
        peer->digest.count = gc_net_word(packet + 52);
        peer->digest.logic = gc_net_word(packet + 56);
        peer->digest.history = gc_net_word(packet + 60);
        peer->checkpoint = checkpoint;
        peer->hash = gc_net_word(packet + 24);
    }
    if (packet[31] && verdict == peer->checkpoint) {
        peer->verdict = verdict;
        if (packet[31] == 2 && verdict == play->hash_frame) play->mismatch = verdict;
    }
    gc_net_collect(play);
    return 1;
}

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

/* Updates between sends. The delay's spare frames (delay minus travel)
 * are the room a late packet has before both games pause, so a sample
 * waits for company at most a third of them and the other two thirds are
 * kept for Wi-Fi hiccups and a lost packet's repeat in the next send.
 * Batching them all away left no room at all: a real Wii to Dolphin
 * Mario Party 6 game over Wi-Fi stuttered at slack 4 (one send every 5
 * updates). Normal (slack 4) now sends every 2 updates, about 30 small
 * packets a second; Long (slack 8) every 3 with 6 frames to spare. */
uint32_t gc_net_period(uint32_t delay, uint32_t latency) {
    if (latency >= delay) return 1;
    return 1 + (delay - latency) / 3u;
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

void gc_net_read(struct gc_netplay* play, uint32_t offset, uint32_t bytes, uint32_t result) {
    uint32_t slot = play->recorded % 32;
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

void gc_net_complete_read(struct gc_netplay* play, uint32_t offset, uint32_t bytes, uint32_t result) {
    const unsigned capacity = sizeof(play->results) / sizeof(play->results[0]);
    if (play->completed - play->recorded >= capacity) {
        /* Never overwrite an unchecked result or wait for input in a DVD callback. */
        play->report.timeout = GC_NET_SOMEONE;
        return;
    }
    struct gc_net_result* entry = &play->results[play->completed % capacity];
    entry->offset = offset;
    entry->bytes = bytes;
    entry->result = result;
    ++play->completed;
}

/* Mix the agreed prefix before this update's pads. Changing only the
 * timestamp would still put a callback on different sides of a pad. */
static void gc_net_record_reads(struct gc_netplay* play) {
    const unsigned capacity = sizeof(play->results) / sizeof(play->results[0]);
    const uint32_t local = gc_net_reads_of(play->local[SLOT(play->frame)].reads);
    const uint32_t remote = gc_net_reads_of(play->remote[SLOT(play->frame)].reads);
    while (play->recorded < local && play->recorded < remote && play->recorded < play->completed) {
        const struct gc_net_result* entry = &play->results[play->recorded % capacity];
        gc_net_read(play, entry->offset, entry->bytes, entry->result);
        ++play->recorded;
    }
}

void gc_net_record(struct gc_netplay* play, const uint8_t* pads) {
    gc_net_record_reads(play);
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
}

int gc_net_sample_input(struct gc_netplay* play) {
    struct gc_net_sample* sample;
    if (play->frame >= 0x7fffffffu || play->sampled - play->ack >= GC_NET_WINDOW - 1) return 0;
    if (!play->sampled) play->sampled = play->delay;
    ++play->sampled;
    sample = &play->local[SLOT(play->sampled)];
    gc_net_copy_pad(&sample->pad, &play->live);
    sample->reads = gc_net_read_word(play->available, play->loads_seen);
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

/* DVDReadPrio's completion stub wakes the SDK's DVD queue. Recognize
 * its queue argument before dispatch, not by racing the caller to sleep.
 * The SDK can schedule the addi on either side of the stack setup. */
int gc_net_join_callback(const uint32_t* code, uint32_t base, uint32_t queue) {
    if (!queue || !code) return 0;
    for (unsigned index = 0; index < 8; ++index) {
        const uint32_t word = code[index];
        if ((word >> 16) == 0x386du && base + (int16_t)word == queue) return 1;
        if (word == 0x4e800020u || (word >> 26) == 18u) break;
    }
    return 0;
}

void gc_net_note_waiter(struct gc_netplay* play, uint32_t offset, uint32_t bytes) {
    struct gc_net_waiter* slot = &play->waiters[play->next_waiter++ % 8u];
    slot->offset = offset;
    slot->bytes = bytes;
}

int gc_net_take_waiter(struct gc_netplay* play, uint32_t offset, uint32_t bytes) {
    for (unsigned index = 0; index < 8u; ++index) {
        struct gc_net_waiter* slot = &play->waiters[index];
        if (bytes && slot->offset == offset && slot->bytes == bytes) {
            slot->bytes = 0;
            return 1;
        }
    }
    return 0;
}

/* The first request can already be inside a track. Match the containing
 * file, not a chunk length or an address from one pressing of a disc. */
int gc_net_media_file(const uint8_t* fst, uint32_t size, uint32_t offset, uint32_t bytes, uint32_t local_files) {
    if (!bytes || size < 12 || fst[0] != 1) return 0;
    const uint32_t count = gc_net_word(fst + 8);
    if (!count || count > size / 12u) return 0;
    const uint32_t names = count * 12u;
    for (uint32_t index = 1; index < count; ++index) {
        const uint8_t* entry = fst + index * 12u;
        const uint32_t start = gc_net_word(entry + 4);
        if (entry[0] || offset < start) continue;
        const uint32_t length = gc_net_word(entry + 8);
        const uint32_t position = offset - start;
        if (position >= length) continue;
        /* The drive rounds a file's last transfer to a cache line. */
        const uint32_t remaining = length - position;
        if (bytes > remaining && bytes - remaining >= 32u) return 0;
        const uint32_t name = gc_net_word(entry);
        if (name >= size - names) return 0;
        const uint32_t begin = names + name;
        uint32_t end = begin;
        while (end < size && fst[end] && end - begin < 256u) ++end;
        if (end == size || fst[end] || end - begin < 5u) return 0;
        const uint32_t suffix = gc_net_word(fst + end - 4) | 0x00202020u;
        /* Audio and H4M playback can seek before reading the header
         * as well as play at each console's own sound pace. Gating each
         * H4M chunk starves the movie's controller queue. Each console
         * paces a THP movie with its own video, so the number of pieces
         * it reads differs; keep THP local by disc file. Sound effects
         * (.dsp) are requested by the sound side during scenes that load
         * other files (Strikers' entrance cutscene), and those requests
         * land on different updates; keep them local too. .dat and .afs
         * files are local only for games on the list in gcnative.cpp
         * (gc_net_local_files): many games keep level data in them. */
        if (end - begin >= 6u && fst[end - 5] == '.' && (suffix | 0x20000000u) == 0x69647370u) return 1;
        switch (suffix) {
        case 0x2e616478u: /* .adx */
        case 0x2e706474u: /* .pdt */
        case 0x2e73736du: /* .ssm */
        case 0x2e687073u: /* .hps */
        case 0x2e617374u: /* .ast */
        case 0x2e737472u: /* .str */
        case 0x2e68346du: /* .h4m */
        case 0x2e746870u: /* .thp */
        case 0x2e647370u: /* .dsp */
            return 1;
        case 0x2e646174u: /* .dat */
            return (local_files & GC_NET_LOCAL_DAT) != 0;
        case 0x2e616673u: /* .afs */
            return (local_files & GC_NET_LOCAL_AFS) != 0;
        default:
            return 0;
        }
    }
    return 0;
}

int gc_net_card_due(const struct gc_netplay* play, uint32_t now, int asleep, int reading) {
    return play->stopped || play->mismatch || !play->thread || play->card_wanted ||
           (!reading && now - play->card_since >= (asleep ? GC_NET_CARD_WAIT : GC_NET_SECOND));
}

void gc_net_card_done(struct gc_netplay* play, uint32_t now) {
    play->card_wanted = 0;
    play->card_since = now;
}

int gc_net_release_read(const struct gc_netplay* play) {
    uint32_t next = play->frame + 1;
    if (play->stopped || !gc_net_ready(play) || play->held_frame == next) return 0;
    if (gc_net_stream_continues(play)) return play->pending_read != 0;
    return play->completed < gc_net_reads_of(play->local[SLOT(next)].reads) &&
           play->completed < gc_net_reads_of(play->remote[SLOT(next)].reads);
}

/* Called once the update is admitted (play->frame is the new update):
 * 1 when every console's sample for it shows the next load finished. */
int gc_net_release_load(const struct gc_netplay* play) {
    const uint32_t local = gc_net_loads_of(play->local[SLOT(play->frame)].reads);
    const uint32_t remote = gc_net_loads_of(play->remote[SLOT(play->frame)].reads);
    return play->load_word && gc_net_loads_behind(play->loads_released, local) &&
           gc_net_loads_behind(play->loads_released, remote);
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

/* Let the game move past a checkpoint while the digest and verdicts cross
 * the network, avoiding a round-trip pause every second. Block once
 * GC_NET_CHECK_LAG updates have passed without both verdicts; this must
 * finish before the next capture (GC_NET_INTERVAL) because there is only
 * one digest slot. */
int gc_net_check_blocks(const struct gc_netplay* play) {
    if (!play->hash_frame || play->frame < play->hash_frame + GC_NET_CHECK_LAG) return 0;
    return !(play->verdict == play->hash_frame && play->peer_verdict == play->hash_frame);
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
    result->reads = gc_net_min_word(result->reads, remote->reads);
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
    gc_net_put_word(packet, GC_NET_MAGIC);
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
    /* Each of the header's last four bytes carries a few bits of the
     * sender's update number in its high bits: four alive consoles' short
     * names (role, delay, count, verdict) left them spare. */
    const uint32_t frame = play->frame & 0x7FFFFu;
    unsigned status = 0;
    if (play->compared && play->compared == play->hash_frame)
        status = play->role == GC_NET_HOST && play->mismatch == play->hash_frame ? 2 : 1;
    packet[28] = (uint8_t)((play->role & 3u) | ((frame & 0x3Fu) << 2));
    packet[29] = (uint8_t)((play->delay & 15u) | (((frame >> 6) & 15u) << 4));
    packet[30] = (uint8_t)((count & 31u) | (((frame >> 10) & 7u) << 5));
    packet[31] = (uint8_t)((status & 3u) | (((frame >> 13) & 0x3Fu) << 2));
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
        unsigned dest = 0;
        for (unsigned index = 0; index < links; ++index) {
            const struct gc_net_link* peer = &play->peers[index];
            const struct gc_net_sample* sample = &peer->samples[slot];
            merged->reads = gc_net_min_word(merged->reads, sample->reads);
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
    const uint32_t session = play->links ? peer->session : play->session;
    if (!gc_net_input_header(packet, size, session, 3 - play->role, play->delay)) return 0;
    const unsigned packet_status = packet[31] & 3u;
    const uint32_t packet_frame = ((packet[28] >> 2) & 0x3Fu) | (((packet[29] >> 4) & 15u) << 6) |
                                  (((packet[30] >> 5) & 7u) << 10) | (((packet[31] >> 2) & 0x3Fu) << 13);
    first = gc_net_word(packet + 12);
    ack = gc_net_word(packet + 16);
    checkpoint = gc_net_word(packet + 20);
    count = packet[30] & 31u;
    if (!first || first > peer->received + 1 || count > GC_NET_BATCH || ack > gc_net_send_limit(play) ||
        first + count > play->frame + GC_NET_WINDOW || checkpoint > play->frame + GC_NET_WINDOW ||
        checkpoint % GC_NET_INTERVAL) return 0;
    uint32_t verdict = checkpoint ? checkpoint : gc_net_word(packet + 24);
    if (checkpoint) offset += CHECKPOINT_BYTES;
    if (size < offset || (!checkpoint && verdict > peer->checkpoint) ||
        (packet_status && (!verdict || verdict % GC_NET_INTERVAL || verdict > play->hash_frame))) return 0;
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
        if (!changed || (changed & ~(16u | ((1u << seats) - 1)))) return 0;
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
            if (size - offset < 4 ||
                gc_net_reads_of(gc_net_word(packet + offset)) < gc_net_reads_of(sample.reads) ||
                gc_net_loads_behind(gc_net_loads_of(gc_net_word(packet + offset)), gc_net_loads_of(sample.reads)))
                return 0;
            sample.reads = gc_net_word(packet + offset);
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
    peer->frame_mod = packet_frame;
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
    if (packet_status && verdict == peer->checkpoint) {
        peer->verdict = verdict;
        if (packet_status == 2 && verdict == play->hash_frame) play->mismatch = verdict;
    }
    gc_net_collect(play);
    return 1;
}

/* A game's own VI retrace callback runs at most once per agreed update:
 * fields that fall during a shared-input wait must not advance the game's
 * own field count past the other console's. */
int gc_net_retrace_due(struct gc_netplay* play, uint32_t which) {
    if (!play || which > 1u) return 0;
    if (!play->sdk_input || !play->frame) return 1;
    if (play->retrace_frame[which] == play->frame) return 0;
    play->retrace_frame[which] = play->frame;
    play->retrace_done = play->frame;
    return 1;
}

uint32_t gc_net_resolve_word(uint32_t value, uint32_t small_data_base) {
    uint32_t address;
    if (!value) return 0;
    if (value >= 0x80004000u && value <= 0x817ffffcu && (value & 3u) == 0u) return value;
    address = small_data_base + value;
    if (address < 0x80004000u || address > 0x817ffffcu || (address & 3u) != 0u) return 0;
    return address;
}

int gc_net_frame_gate(struct gc_netplay* play, uint32_t msr, uint32_t thread, uint32_t video_wait) {
    if (!play) return 0;
    if (play->sdk_input) {
        if (!(msr & 0x8000u)) {
            if (!video_wait) play->interrupt_sampler = 1;
            return 0;
        }
        if (video_wait != play->interrupt_sampler) return 0;
        if (!thread || (play->thread && play->thread != thread)) return 0;
        return 1;
    }
    if (!video_wait) return 0;
    if (play->retrace_gate) {
        if (!(msr & 0x8000u) || !thread || (play->thread && play->thread != thread)) return 0;
    }
    return 1;
}

uint32_t gc_net_pad_reset_mask(struct gc_netplay* play, uint32_t enabled, const uint8_t* status) {
    uint32_t seats, local_mask, mask = 0;
    if (!play || !play->pad_reset || !status) return 0;
    seats = play->seats ? play->seats : 1u;
    if (seats > 4u) seats = 4u;
    local_mask = 0xffffffffu << (32u - seats);
    if ((play->pad_reset_done & local_mask) == local_mask) return 0;
    play->pad_reset_done |= enabled & local_mask;
    for (uint32_t port = 0; port < seats; ++port) {
        const uint32_t bit = 0x80000000u >> port;
        if (!(play->pad_reset_done & bit) && status[port * 12u + 10u] == 0xffu) mask |= bit;
    }
    play->pad_reset_done |= mask;
    return mask;
}

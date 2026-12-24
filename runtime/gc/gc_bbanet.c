/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube Broadband Adapter LAN/internet datagram framing and peer table
 * (gc_bbanet.h). No globals, no heap and no libc calls so the same C source
 * builds for both host tests and the GameCube blob's MEM2 body. */
#include "gc_bbanet.h"

static int bbanet_bytes_eq(const uint8_t* a, const uint8_t* b, uint32_t len) {
    uint32_t i;
    for (i = 0u; i < len; ++i) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static void bbanet_copy(uint8_t* dst, const uint8_t* src, uint32_t len) {
    uint32_t i;
    for (i = 0u; i < len; ++i) {
        dst[i] = src[i];
    }
}

static uint16_t bbanet_be16(const uint8_t* p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void bbanet_put16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void bbanet_put_header(uint8_t* out, uint8_t kind, uint16_t payload_len) {
    out[0] = GC_BBA_NET_MAGIC0;
    out[1] = GC_BBA_NET_MAGIC1;
    out[2] = GC_BBA_NET_MAGIC2;
    out[3] = GC_BBA_NET_MAGIC3;
    out[4] = GC_BBA_NET_VERSION;
    out[5] = kind;
    bbanet_put16(out + 6u, payload_len);
}

static void bbanet_clear_peer(struct gc_bbanet_peer* peer) {
    uint32_t j;
    for (j = 0u; j < 6u; ++j) {
        peer->mac[j] = 0u;
    }
    peer->valid = 0u;
    peer->helloed = 0u;
    peer->ip = 0u;
    peer->port = 0u;
    peer->pad = 0u;
    peer->seq = 0u;
    peer->last_seen_ms = 0u;
}

int gc_bbanet_kind(const uint8_t* dgram, uint32_t dgram_len) {
    if (dgram == 0 || dgram_len < GC_BBA_NET_HEADER_BYTES) {
        return -1;
    }
    if (dgram[0] != GC_BBA_NET_MAGIC0 || dgram[1] != GC_BBA_NET_MAGIC1 ||
        dgram[2] != GC_BBA_NET_MAGIC2 || dgram[3] != GC_BBA_NET_MAGIC3) {
        return -1;
    }
    if (dgram[4] != GC_BBA_NET_VERSION) {
        return -1;
    }
    return (int)dgram[5];
}

uint32_t gc_bbanet_encode(uint8_t* out, uint32_t out_max, const uint8_t* frame, uint32_t frame_len) {
    uint32_t total;
    if (out == 0 || frame == 0) {
        return 0u;
    }
    if (frame_len < GC_BBA_NET_MIN_FRAME || frame_len > GC_BBA_MAX_FRAME) {
        return 0u;
    }
    total = GC_BBA_NET_HEADER_BYTES + frame_len;
    if (out_max < total) {
        return 0u;
    }
    bbanet_put_header(out, GC_BBA_NET_KIND_FRAME, (uint16_t)frame_len);
    /* Support direct wrapping after gc_bba_take_sent_frame into MEM2. */
    if (frame != out + GC_BBA_NET_HEADER_BYTES) {
        bbanet_copy(out + GC_BBA_NET_HEADER_BYTES, frame, frame_len);
    }
    return total;
}

int gc_bbanet_decode(const uint8_t* dgram, uint32_t dgram_len, const uint8_t** out_frame, uint32_t* out_len) {
    uint32_t frame_len;
    if (dgram == 0 || out_frame == 0 || out_len == 0) {
        return 0;
    }
    if (dgram_len < GC_BBA_NET_HEADER_BYTES + GC_BBA_NET_MIN_FRAME || dgram_len > GC_BBA_NET_MAX_DGRAM) {
        return 0;
    }
    if (gc_bbanet_kind(dgram, dgram_len) != (int)GC_BBA_NET_KIND_FRAME) {
        return 0;
    }
    frame_len = ((uint32_t)dgram[6] << 8) | (uint32_t)dgram[7];
    if (frame_len < GC_BBA_NET_MIN_FRAME || frame_len > GC_BBA_MAX_FRAME) {
        return 0;
    }
    if (GC_BBA_NET_HEADER_BYTES + frame_len != dgram_len) {
        return 0;
    }
    *out_frame = dgram + GC_BBA_NET_HEADER_BYTES;
    *out_len = frame_len;
    return 1;
}

uint32_t gc_bbanet_encode_bundle(uint8_t* out, uint32_t out_max, const uint8_t* const* frames, const uint32_t* lens,
                                 uint32_t count) {
    uint32_t pos = GC_BBA_NET_HEADER_BYTES;
    uint32_t payload_len;
    uint32_t i;
    if (out == 0 || frames == 0 || lens == 0 || count == 0u || count > GC_BBA_NET_BUNDLE_MAX_RX) {
        return 0u;
    }
    if (out_max < GC_BBA_NET_HEADER_BYTES) {
        return 0u;
    }
    for (i = 0u; i < count; ++i) {
        const uint32_t flen = lens[i];
        if (frames[i] == 0 || flen < GC_BBA_NET_MIN_FRAME || flen > GC_BBA_MAX_FRAME) {
            return 0u;
        }
        if (2u + flen > out_max - pos) {
            return 0u;
        }
        bbanet_put16(out + pos, (uint16_t)flen);
        pos += 2u;
        bbanet_copy(out + pos, frames[i], flen);
        pos += flen;
    }
    payload_len = pos - GC_BBA_NET_HEADER_BYTES;
    bbanet_put_header(out, GC_BBA_NET_KIND_BUNDLE, (uint16_t)payload_len);
    return pos;
}

uint32_t gc_bbanet_pack_frames(uint8_t* out, uint32_t out_max, const uint8_t* const* frames, const uint32_t* lens,
                               uint32_t count) {
    if (count == 0u || frames == 0 || lens == 0) {
        return 0u;
    }
    /* Single frames use kind 0 to save 2 bytes and stay compatible with
     * stage 3/4 peers that only decode kind 0. */
    if (count == 1u) {
        return gc_bbanet_encode(out, out_max, frames[0], lens[0]);
    }
    return gc_bbanet_encode_bundle(out, out_max, frames, lens, count);
}

int gc_bbanet_decode_bundle(const uint8_t* dgram, uint32_t dgram_len, const uint8_t** out_frames, uint32_t* out_lens,
                            uint32_t max_frames, uint32_t* out_count) {
    uint32_t payload_len;
    uint32_t pos = GC_BBA_NET_HEADER_BYTES;
    uint32_t count = 0u;
    if (out_count != 0) {
        *out_count = 0u;
    }
    if (dgram == 0 || out_frames == 0 || out_lens == 0 || out_count == 0 || max_frames == 0u) {
        return 0;
    }
    if (dgram_len < GC_BBA_NET_HEADER_BYTES + 2u + GC_BBA_NET_MIN_FRAME || dgram_len > GC_BBA_NET_BUF_BYTES) {
        return 0;
    }
    if (gc_bbanet_kind(dgram, dgram_len) != (int)GC_BBA_NET_KIND_BUNDLE) {
        return 0;
    }
    payload_len = bbanet_be16(dgram + 6u);
    if (payload_len > GC_BBA_NET_BUF_BYTES - GC_BBA_NET_HEADER_BYTES ||
        GC_BBA_NET_HEADER_BYTES + payload_len != dgram_len) {
        return 0;
    }
    while (pos < dgram_len) {
        uint32_t flen;
        if (dgram_len - pos < 2u) {
            return 0;
        }
        flen = bbanet_be16(dgram + pos);
        pos += 2u;
        if (flen < GC_BBA_NET_MIN_FRAME || flen > GC_BBA_MAX_FRAME || flen > dgram_len - pos) {
            return 0;
        }
        if (count >= max_frames) {
            return 0;
        }
        out_frames[count] = dgram + pos;
        out_lens[count] = flen;
        count++;
        pos += flen;
    }
    if (count == 0u || pos != dgram_len) {
        return 0;
    }
    *out_count = count;
    return 1;
}

void gc_bbanet_txq_reset(struct gc_bbanet_tx_queue* q) {
    if (q == 0) {
        return;
    }
    q->head = 0u;
    q->tail = 0u;
    q->count = 0u;
    q->first_ms = 0u;
}

int gc_bbanet_txq_push(struct gc_bbanet_tx_queue* q, const uint8_t* frame, uint32_t frame_len, uint32_t now_ms) {
    struct gc_bbanet_tx_slot* slot;
    if (q == 0 || frame == 0 || frame_len < GC_BBA_NET_MIN_FRAME || frame_len > GC_BBA_MAX_FRAME) {
        return 0;
    }
    if (q->count >= GC_BBA_NET_TX_QUEUE_CAP) {
        return 0;
    }
    slot = &q->slots[q->tail];
    slot->len = (uint16_t)frame_len;
    slot->pad = 0u;
    bbanet_copy(slot->data, frame, frame_len);
    if (q->count == 0u) {
        q->first_ms = now_ms;
    }
    q->tail = (q->tail + 1u) % GC_BBA_NET_TX_QUEUE_CAP;
    q->count++;
    return 1;
}

uint32_t gc_bbanet_txq_bundle_bytes(const struct gc_bbanet_tx_queue* q) {
    uint32_t total = GC_BBA_NET_HEADER_BYTES;
    uint32_t i;
    if (q == 0 || q->count == 0u) {
        return 0u;
    }
    for (i = 0u; i < q->count && i < GC_BBA_NET_TX_QUEUE_CAP; ++i) {
        const uint32_t idx = (q->head + i) % GC_BBA_NET_TX_QUEUE_CAP;
        total += 2u + (uint32_t)q->slots[idx].len;
    }
    return total;
}

int gc_bbanet_txq_should_flush(const struct gc_bbanet_tx_queue* q, uint32_t bundle_hold_ms, uint32_t max_bytes,
                               uint32_t now_ms) {
    uint32_t bytes;
    if (q == 0 || q->count == 0u) {
        return 0;
    }
    if (bundle_hold_ms == 0u || q->count >= GC_BBA_NET_TX_QUEUE_CAP) {
        return 1;
    }
    bytes = gc_bbanet_txq_bundle_bytes(q);
    if (bytes >= max_bytes || bytes + 2u + GC_BBA_NET_MIN_FRAME > max_bytes) {
        return 1;
    }
    if ((uint32_t)(now_ms - q->first_ms) >= bundle_hold_ms) {
        return 1;
    }
    return 0;
}

int gc_bbanet_source_ok(uint32_t mode, uint32_t src_ip, uint32_t host_ip, uint32_t local_ip, uint32_t netmask) {
    if (mode == GC_BBA_NET_MODE_JOIN) {
        return host_ip != 0u && src_ip == host_ip;
    }
    if (mode == GC_BBA_NET_MODE_HOST) {
        return src_ip != 0u;
    }
    return ((src_ip ^ local_ip) & netmask) == 0u;
}

uint32_t gc_bbanet_encode_hello(uint8_t* out, uint32_t out_max, const uint8_t game_id[6], uint8_t disc_rev,
                                const uint8_t mac[6]) {
    if (out == 0 || game_id == 0 || mac == 0 || out_max < GC_BBA_NET_HELLO_DGRAM) {
        return 0u;
    }
    if ((mac[0] & 0x01u) != 0u) {
        return 0u;
    }
    bbanet_put_header(out, GC_BBA_NET_KIND_HELLO, GC_BBA_NET_HELLO_BYTES);
    bbanet_copy(out + 8u, game_id, 6u);
    out[14] = disc_rev;
    out[15] = 0u;
    bbanet_copy(out + 16u, mac, 6u);
    out[22] = 0u;
    out[23] = 0u;
    return GC_BBA_NET_HELLO_DGRAM;
}

int gc_bbanet_decode_hello(const uint8_t* dgram, uint32_t dgram_len, struct gc_bbanet_hello* out) {
    uint32_t payload_len;
    if (dgram == 0 || out == 0 || dgram_len != GC_BBA_NET_HELLO_DGRAM) {
        return 0;
    }
    if (gc_bbanet_kind(dgram, dgram_len) != (int)GC_BBA_NET_KIND_HELLO) {
        return 0;
    }
    payload_len = ((uint32_t)dgram[6] << 8) | (uint32_t)dgram[7];
    if (payload_len != GC_BBA_NET_HELLO_BYTES) {
        return 0;
    }
    if ((dgram[16] & 0x01u) != 0u) {
        return 0;
    }
    bbanet_copy(out->game_id, dgram + 8u, 6u);
    out->disc_rev = dgram[14];
    out->flags = dgram[15];
    bbanet_copy(out->mac, dgram + 16u, 6u);
    return 1;
}

int gc_bbanet_accept_hello(const struct gc_bbanet_hello* hello, const uint8_t game_id[6], uint8_t disc_rev,
                           const uint8_t own_mac[6]) {
    if (hello == 0 || game_id == 0 || own_mac == 0) {
        return 0;
    }
    if ((hello->mac[0] & 0x01u) != 0u) {
        return 0;
    }
    if (bbanet_bytes_eq(hello->mac, own_mac, 6u)) {
        return 0;
    }
    if (!bbanet_bytes_eq(hello->game_id, game_id, 6u) || hello->disc_rev != disc_rev) {
        return 0;
    }
    return 1;
}

int gc_bbanet_joiner_needs_hello(uint32_t hello_tx, uint32_t force_hello, uint32_t join_acked, uint32_t now_ms,
                                 uint32_t last_hello_ms, uint32_t last_tx_to_host_ms, uint32_t interval_ms) {
    if (hello_tx == 0u || force_hello != 0u) {
        return 1;
    }
    /* Retry every interval_ms until the host acknowledges our hello or sends
     * us a frame, so a lost initial hello still recovers even if frames flow. */
    if (join_acked == 0u) {
        return (uint32_t)(now_ms - last_hello_ms) >= interval_ms;
    }
    /* Suppress idle hellos while frames are flowing to the host, but not
     * for longer than the refresh: frames alone can't tell a host that
     * forgot this joiner who it is (DeepSeek on #797). */
    if ((uint32_t)(now_ms - last_hello_ms) >= GC_BBA_NET_JOIN_REFRESH_MS) {
        return 1;
    }
    return (uint32_t)(now_ms - last_tx_to_host_ms) >= interval_ms;
}

int gc_bbanet_host_needs_hello_reply(uint8_t peer_tx_seen, uint32_t last_tx_ms, uint32_t now_ms,
                                     uint32_t interval_ms) {
    if (peer_tx_seen == 0u) {
        return 1;
    }
    return (uint32_t)(now_ms - last_tx_ms) >= interval_ms;
}

void gc_bbanet_table_reset(struct gc_bbanet_table* table) {
    uint32_t i;
    if (table == 0) {
        return;
    }
    table->next_seq = 1u;
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        bbanet_clear_peer(&table->entries[i]);
    }
}

/* Keeps sequence numbers bounded without wrap ambiguity across long sessions. */
static void bbanet_renumber(struct gc_bbanet_table* table) {
    uint32_t rank[GC_BBA_NET_PEERS];
    uint32_t i;
    uint32_t j;
    uint32_t max_rank = 0u;
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        uint32_t r = 1u;
        if (table->entries[i].valid == 0u) {
            rank[i] = 0u;
            continue;
        }
        for (j = 0u; j < GC_BBA_NET_PEERS; ++j) {
            if (table->entries[j].valid != 0u && table->entries[j].seq < table->entries[i].seq) {
                r++;
            }
        }
        rank[i] = r;
        if (r > max_rank) {
            max_rank = r;
        }
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        table->entries[i].seq = rank[i];
    }
    table->next_seq = max_rank + 1u;
}

void gc_bbanet_learn(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip) {
    uint32_t i;
    uint32_t slot = 0u;
    int found_empty = 0;
    if (table == 0 || src_mac == 0 || src_ip == 0u || src_ip == 0xFFFFFFFFu) {
        return;
    }
    /* Ethernet source addresses are always unicast (I/G bit clear). */
    if ((src_mac[0] & 0x01u) != 0u) {
        return;
    }
    if (table->next_seq == 0u || table->next_seq >= 0x80000000u) {
        bbanet_renumber(table);
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        if (table->entries[i].valid != 0u && bbanet_bytes_eq(table->entries[i].mac, src_mac, 6u)) {
            table->entries[i].ip = src_ip;
            table->entries[i].seq = table->next_seq++;
            return;
        }
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        if (table->entries[i].valid == 0u) {
            slot = i;
            found_empty = 1;
            break;
        }
    }
    if (!found_empty) {
        slot = 0u;
        for (i = 1u; i < GC_BBA_NET_PEERS; ++i) {
            if (table->entries[i].seq < table->entries[slot].seq) {
                slot = i;
            }
        }
    }
    bbanet_copy(table->entries[slot].mac, src_mac, 6u);
    table->entries[slot].valid = 1u;
    table->entries[slot].helloed = 0u;
    table->entries[slot].ip = src_ip;
    table->entries[slot].port = 0u;
    table->entries[slot].pad = 0u;
    table->entries[slot].seq = table->next_seq++;
    table->entries[slot].last_seen_ms = 0u;
}

/* Whether this joiner still holds its seat (the once-a-second expiry may not
 * have cleared a silent one yet). */
static int bbanet_seat_live(const struct gc_bbanet_peer* peer, uint32_t now_ms) {
    return peer->valid != 0u && peer->helloed != 0u &&
           (uint32_t)(now_ms - peer->last_seen_ms) < GC_BBA_NET_PEER_TIMEOUT_MS;
}

int gc_bbanet_hub_learn_ex(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                           uint16_t src_port, uint32_t now_ms, uint32_t max_peers, int* out_slot,
                           int* out_endpoint_changed) {
    uint32_t i;
    uint32_t limit;
    uint32_t same_address = 0u;
    int slot = -1;
    if (out_slot != 0) {
        *out_slot = -1;
    }
    if (out_endpoint_changed != 0) {
        *out_endpoint_changed = 0;
    }
    if (table == 0 || src_mac == 0 || src_ip == 0u || src_ip == 0xFFFFFFFFu || src_port == 0u) {
        return 0;
    }
    if ((src_mac[0] & 0x01u) != 0u || max_peers == 0u) {
        return 0;
    }
    limit = max_peers > GC_BBA_NET_PEERS ? GC_BBA_NET_PEERS : max_peers;
    if (table->next_seq == 0u || table->next_seq >= 0x80000000u) {
        bbanet_renumber(table);
    }
    for (i = 0u; i < limit; ++i) {
        struct gc_bbanet_peer* peer = &table->entries[i];
        if (peer->valid == 0u || !bbanet_bytes_eq(peer->mac, src_mac, 6u)) {
            continue;
        }
        if (peer->ip == src_ip && peer->port == src_port) {
            peer->helloed = 1u;
            peer->seq = table->next_seq++;
            peer->last_seen_ms = now_ms;
            if (out_slot != 0) {
                *out_slot = (int)i;
            }
            return 1;
        }
        /* A seat belongs to the address that took it for as long as anything
         * comes from there. A joiner whose router gave it another port gets
         * back in once the old seat has been silent for the peer timeout. */
        if (bbanet_seat_live(peer, now_ms)) {
            return 0;
        }
        bbanet_clear_peer(peer);
    }
    for (i = 0u; i < limit; ++i) {
        const struct gc_bbanet_peer* peer = &table->entries[i];
        if (peer->valid == 0u) {
            if (slot < 0) {
                slot = (int)i;
            }
            continue;
        }
        if (peer->ip == src_ip) {
            /* One console has one adapter: a socket never holds two seats. */
            if (peer->port == src_port) {
                return 0;
            }
            same_address++;
        }
    }
    if (slot < 0 || same_address >= GC_BBA_NET_SEATS_PER_ADDRESS) {
        return 0;
    }
    bbanet_copy(table->entries[slot].mac, src_mac, 6u);
    table->entries[slot].valid = 1u;
    table->entries[slot].helloed = 1u;
    table->entries[slot].ip = src_ip;
    table->entries[slot].port = src_port;
    table->entries[slot].pad = 0u;
    table->entries[slot].seq = table->next_seq++;
    table->entries[slot].last_seen_ms = now_ms;
    if (out_slot != 0) {
        *out_slot = slot;
    }
    if (out_endpoint_changed != 0) {
        *out_endpoint_changed = 1;
    }
    return 1;
}

int gc_bbanet_hub_learn(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                        uint16_t src_port, uint32_t now_ms, uint32_t max_peers) {
    return gc_bbanet_hub_learn_ex(table, src_mac, src_ip, src_port, now_ms, max_peers, 0, 0);
}

uint32_t gc_bbanet_expire_peers(struct gc_bbanet_table* table, uint32_t now_ms, uint32_t timeout_ms) {
    uint32_t i;
    uint32_t dropped = 0u;
    if (table == 0 || timeout_ms == 0u) {
        return 0u;
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        if (table->entries[i].valid != 0u && table->entries[i].helloed != 0u &&
            (uint32_t)(now_ms - table->entries[i].last_seen_ms) >= timeout_ms) {
            bbanet_clear_peer(&table->entries[i]);
            dropped++;
        }
    }
    return dropped;
}

int gc_bbanet_find_sender(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                          uint16_t src_port, uint32_t now_ms) {
    uint32_t i;
    if (table == 0 || src_mac == 0 || src_ip == 0u || src_port == 0u) {
        return -1;
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        struct gc_bbanet_peer* peer = &table->entries[i];
        if (peer->valid != 0u && peer->helloed != 0u && peer->ip == src_ip && peer->port == src_port &&
            bbanet_bytes_eq(peer->mac, src_mac, 6u)) {
            peer->last_seen_ms = now_ms;
            return (int)i;
        }
    }
    return -1;
}

static uint32_t hub_all_except_mask(const struct gc_bbanet_table* table, int sender_index) {
    uint32_t i;
    uint32_t mask = 0u;
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        const struct gc_bbanet_peer* peer = &table->entries[i];
        if ((int)i == sender_index || peer->valid == 0u || peer->helloed == 0u) {
            continue;
        }
        mask |= (1u << i);
    }
    return mask;
}

void gc_bbanet_hub_route_slots(const struct gc_bbanet_table* table, const uint8_t* frame, uint32_t frame_len,
                                 int sender_index, const uint8_t own_mac[6], int* out_deliver_local,
                                 uint32_t* out_slot_mask) {
    uint32_t i;
    const uint8_t* dst;
    if (out_deliver_local != 0) {
        *out_deliver_local = 0;
    }
    if (out_slot_mask != 0) {
        *out_slot_mask = 0u;
    }
    if (table == 0 || frame == 0 || frame_len < GC_BBA_NET_MIN_FRAME || own_mac == 0 ||
        out_deliver_local == 0 || out_slot_mask == 0) {
        return;
    }
    dst = frame;
    if ((dst[0] & 0x01u) != 0u) {
        *out_deliver_local = sender_index >= 0 ? 1 : 0;
        *out_slot_mask = hub_all_except_mask(table, sender_index);
        return;
    }
    if (bbanet_bytes_eq(dst, own_mac, 6u)) {
        *out_deliver_local = sender_index >= 0 ? 1 : 0;
        return;
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        const struct gc_bbanet_peer* peer = &table->entries[i];
        if (peer->valid != 0u && peer->helloed != 0u && bbanet_bytes_eq(peer->mac, dst, 6u)) {
            if ((int)i != sender_index) {
                *out_slot_mask = (1u << i);
            }
            return;
        }
    }
    *out_slot_mask = hub_all_except_mask(table, sender_index);
}

void gc_bbanet_hub_route_frame(const struct gc_bbanet_table* table, const uint8_t* frame, uint32_t frame_len,
                               int sender_index, const uint8_t own_mac[6], struct gc_bbanet_hub_route* out) {
    int deliver_local = 0;
    uint32_t mask = 0u;
    uint32_t i;
    if (out == 0) {
        return;
    }
    gc_bbanet_hub_route_slots(table, frame, frame_len, sender_index, own_mac, &deliver_local, &mask);
    out->deliver_local = deliver_local;
    out->target_count = 0u;
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        if ((mask & (1u << i)) != 0u) {
            out->target_ips[out->target_count] = table->entries[i].ip;
            out->target_ports[out->target_count] = table->entries[i].port;
            out->target_count++;
        }
    }
}

uint32_t gc_bbanet_dest_ip(const struct gc_bbanet_table* table, const uint8_t dst_mac[6], uint32_t broadcast_ip) {
    uint32_t i;
    if (dst_mac == 0) {
        return broadcast_ip;
    }
    /* Broadcast (ff:ff:ff:ff:ff:ff) and multicast both have bit 0 set. */
    if ((dst_mac[0] & 0x01u) != 0u) {
        return broadcast_ip;
    }
    if (table == 0) {
        return broadcast_ip;
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        if (table->entries[i].valid != 0u && bbanet_bytes_eq(table->entries[i].mac, dst_mac, 6u)) {
            return table->entries[i].ip;
        }
    }
    return broadcast_ip;
}

int gc_bbanet_is_own_frame(const uint8_t* frame, uint32_t frame_len, const uint8_t own_mac[6]) {
    if (frame == 0 || own_mac == 0 || frame_len < GC_BBA_NET_MIN_FRAME) {
        return 0;
    }
    return bbanet_bytes_eq(frame + 6, own_mac, 6u);
}

int gc_bbanet_is_to_own_mac(const uint8_t* frame, uint32_t frame_len, const uint8_t own_mac[6]) {
    if (frame == 0 || own_mac == 0 || frame_len < GC_BBA_NET_MIN_FRAME) {
        return 0;
    }
    return bbanet_bytes_eq(frame, own_mac, 6u);
}

static int bbanet_ip_is_unicast(const uint8_t ip[4]) {
    if (ip[0] == 0u && ip[1] == 0u && ip[2] == 0u && ip[3] == 0u) {
        return 0;
    }
    if (ip[0] == 255u && ip[1] == 255u && ip[2] == 255u && ip[3] == 255u) {
        return 0;
    }
    /* Multicast (224.0.0.0/4) and loopback (127.0.0.0/8) are never peer IPs. */
    if (ip[0] >= 224u || ip[0] == 127u) {
        return 0;
    }
    return 1;
}

static int bbanet_is_arp_v4(const uint8_t* arp) {
    return bbanet_be16(arp) == 1u && bbanet_be16(arp + 2u) == 0x0800u && arp[4] == 6u && arp[5] == 4u;
}

void gc_bbanet_arp_reset(struct gc_bbanet_arp_table* table) {
    uint32_t i;
    uint8_t* raw = (uint8_t*)table;
    if (table == 0) {
        return;
    }
    for (i = 0u; i < (uint32_t)sizeof(*table); ++i) {
        raw[i] = 0u;
    }
}

/* `contested` entries: two consoles say they have this address, so neither
 * is named by a local answer; the game's question goes to the network. */
#define BBANET_ARP_CONTESTED 1u

/* A console said in an ARP packet that `ip` is its address. */
static void bbanet_arp_claim(struct gc_bbanet_arp_table* table, const uint8_t mac[6], const uint8_t ip[4],
                             uint32_t now_ms) {
    uint32_t i;
    uint32_t slot = 0u;
    uint32_t oldest_age = 0u;
    int empty_slot = -1;
    int own_slot = -1;
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        struct gc_bbanet_arp_entry* e = &table->entries[i];
        const uint32_t age = (uint32_t)(now_ms - e->last_seen_ms);
        if (e->valid == 0u) {
            if (empty_slot < 0) empty_slot = (int)i;
            continue;
        }
        if (bbanet_bytes_eq(e->ip, ip, 4u)) {
            const int same_mac = bbanet_bytes_eq(e->mac, mac, 6u);
            if (age < GC_BBA_NET_PEER_TIMEOUT_MS && (!same_mac || e->contested != 0u)) {
                if (!same_mac) {
                    /* Another console had it until just now. Contested until
                     * only one has claimed it for the whole timeout. */
                    bbanet_copy(e->mac, mac, 6u);
                    e->contested = BBANET_ARP_CONTESTED;
                    e->last_seen_ms = now_ms;
                }
                return;
            }
            /* Its owner again, or an entry nobody has used for a while. */
            own_slot = (int)i;
            continue;
        }
        if (bbanet_bytes_eq(e->mac, mac, 6u)) {
            /* This console's earlier address: out of date now (CodeRabbit
             * on #797). */
            e->valid = 0u;
            if (empty_slot < 0) empty_slot = (int)i;
            continue;
        }
        if (age >= oldest_age) {
            oldest_age = age;
            slot = i;
        }
    }
    if (own_slot >= 0) {
        slot = (uint32_t)own_slot;
    } else if (empty_slot >= 0) {
        slot = (uint32_t)empty_slot;
    }
    bbanet_copy(table->entries[slot].mac, mac, 6u);
    bbanet_copy(table->entries[slot].ip, ip, 4u);
    table->entries[slot].valid = 1u;
    table->entries[slot].contested = 0u;
    table->entries[slot].last_seen_ms = now_ms;
}

/* An ordinary IPv4 packet: it keeps a known (MAC, IPv4) pair fresh, but
 * doesn't make one, as on a real network only ARP says who has an address. */
static void bbanet_arp_refresh(struct gc_bbanet_arp_table* table, const uint8_t mac[6], const uint8_t ip[4],
                               uint32_t now_ms) {
    uint32_t i;
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        struct gc_bbanet_arp_entry* e = &table->entries[i];
        if (e->valid != 0u && e->contested == 0u && bbanet_bytes_eq(e->mac, mac, 6u) &&
            bbanet_bytes_eq(e->ip, ip, 4u)) {
            e->last_seen_ms = now_ms;
            return;
        }
    }
}

void gc_bbanet_arp_learn_frame(struct gc_bbanet_arp_table* table, const uint8_t* frame, uint32_t frame_len,
                               const uint8_t own_mac[6], uint32_t now_ms) {
    uint16_t eth_type;
    const uint8_t* src_mac;
    if (table == 0 || frame == 0 || own_mac == 0 || frame_len < GC_BBA_NET_MIN_FRAME) {
        return;
    }
    src_mac = frame + 6u;
    if ((src_mac[0] & 0x01u) != 0u || bbanet_bytes_eq(src_mac, own_mac, 6u)) {
        return;
    }
    eth_type = bbanet_be16(frame + 12u);
    if (eth_type == 0x0806u && frame_len >= 42u) {
        const uint8_t* arp = frame + 14u;
        const uint16_t oper = bbanet_be16(arp + 6u);
        /* Only learn when ARP sender MAC matches Ethernet source MAC. */
        if (bbanet_is_arp_v4(arp) && (oper == 1u || oper == 2u) && bbanet_bytes_eq(arp + 8u, src_mac, 6u) &&
            bbanet_ip_is_unicast(arp + 14u)) {
            bbanet_arp_claim(table, src_mac, arp + 14u, now_ms);
        }
    } else if (eth_type == 0x0800u && frame_len >= 34u) {
        const uint8_t* ip = frame + 14u;
        if ((ip[0] >> 4) == 4u && (ip[0] & 0x0Fu) >= 5u) {
            bbanet_arp_refresh(table, src_mac, ip + 12u, now_ms);
        }
    }
}

int gc_bbanet_arp_answer(const struct gc_bbanet_arp_table* table, const uint8_t* frame, uint32_t frame_len,
                         const uint8_t own_mac[6], uint32_t now_ms, uint32_t max_age_ms, uint8_t* out_reply,
                         uint32_t out_max, uint32_t* out_len) {
    const uint8_t* arp;
    const uint8_t* sha;
    const uint8_t* spa;
    const uint8_t* tpa;
    const uint8_t* peer_mac = 0;
    uint32_t i;
    if (out_len != 0) {
        *out_len = 0u;
    }
    if (table == 0 || frame == 0 || own_mac == 0 || out_reply == 0 || out_len == 0 ||
        out_max < GC_BBA_ARP_REPLY_BYTES || frame_len < 42u) {
        return 0;
    }
    if (frame[12] != 0x08u || frame[13] != 0x06u) {
        return 0;
    }
    arp = frame + 14u;
    if (!bbanet_is_arp_v4(arp) || bbanet_be16(arp + 6u) != 1u) {
        return 0;
    }
    sha = arp + 8u;
    spa = arp + 14u;
    tpa = arp + 24u;
    if ((sha[0] & 0x01u) != 0u) {
        return 0;
    }
    /* Do not intercept link-local Duplicate Address Detection probes
     * (spa == 0.0.0.0) or gratuitous ARP announcements (spa == tpa), so
     * address conflict detection and announcements still reach live peers. */
    if (!bbanet_ip_is_unicast(spa) || bbanet_bytes_eq(spa, tpa, 4u) || !bbanet_ip_is_unicast(tpa)) {
        return 0;
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        const struct gc_bbanet_arp_entry* entry = &table->entries[i];
        if (entry->valid != 0u && entry->contested == 0u && bbanet_bytes_eq(entry->ip, tpa, 4u) &&
            !bbanet_bytes_eq(entry->mac, own_mac, 6u) &&
            (max_age_ms == 0u || (uint32_t)(now_ms - entry->last_seen_ms) < max_age_ms)) {
            peer_mac = entry->mac;
            break;
        }
    }
    if (peer_mac == 0) {
        return 0;
    }
    for (i = 0u; i < GC_BBA_ARP_REPLY_BYTES; ++i) {
        out_reply[i] = 0u;
    }
    bbanet_copy(out_reply + 0u, sha, 6u);
    bbanet_copy(out_reply + 6u, peer_mac, 6u);
    out_reply[12] = 0x08u;
    out_reply[13] = 0x06u;
    bbanet_put16(out_reply + 14u, 1u);
    bbanet_put16(out_reply + 16u, 0x0800u);
    out_reply[18] = 6u;
    out_reply[19] = 4u;
    bbanet_put16(out_reply + 20u, 2u);
    bbanet_copy(out_reply + 22u, peer_mac, 6u);
    bbanet_copy(out_reply + 28u, tpa, 4u);
    bbanet_copy(out_reply + 32u, sha, 6u);
    bbanet_copy(out_reply + 38u, spa, 4u);
    *out_len = GC_BBA_ARP_REPLY_BYTES;
    return 1;
}

uint32_t gc_bbanet_poll_ticks(uint32_t now_ms, uint32_t last_activity_ms, uint32_t idle_polls) {
    if ((uint32_t)(now_ms - last_activity_ms) < GC_BBA_NET_POLL_FAST_MS) {
        return GC_BBA_NET_POLL_TICKS;
    }
    if (idle_polls < 2u) {
        return GC_BBA_NET_POLL_TICKS * 2u;
    }
    if (idle_polls < 4u) {
        return GC_BBA_NET_POLL_TICKS * 4u;
    }
    return GC_BBA_NET_POLL_TICKS * 6u;
}

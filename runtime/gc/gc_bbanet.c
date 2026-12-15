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
    out[0] = GC_BBA_NET_MAGIC0;
    out[1] = GC_BBA_NET_MAGIC1;
    out[2] = GC_BBA_NET_MAGIC2;
    out[3] = GC_BBA_NET_MAGIC3;
    out[4] = GC_BBA_NET_VERSION;
    out[5] = GC_BBA_NET_KIND_FRAME;
    out[6] = (uint8_t)((frame_len >> 8) & 0xFFu);
    out[7] = (uint8_t)(frame_len & 0xFFu);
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

uint32_t gc_bbanet_encode_hello(uint8_t* out, uint32_t out_max, const uint8_t game_id[6], uint8_t disc_rev,
                                const uint8_t mac[6]) {
    if (out == 0 || game_id == 0 || mac == 0 || out_max < GC_BBA_NET_HELLO_DGRAM) {
        return 0u;
    }
    if ((mac[0] & 0x01u) != 0u) {
        return 0u;
    }
    out[0] = GC_BBA_NET_MAGIC0;
    out[1] = GC_BBA_NET_MAGIC1;
    out[2] = GC_BBA_NET_MAGIC2;
    out[3] = GC_BBA_NET_MAGIC3;
    out[4] = GC_BBA_NET_VERSION;
    out[5] = GC_BBA_NET_KIND_HELLO;
    out[6] = 0u;
    out[7] = GC_BBA_NET_HELLO_BYTES;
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

int gc_bbanet_hub_learn(struct gc_bbanet_table* table, const uint8_t src_mac[6], uint32_t src_ip,
                        uint16_t src_port, uint32_t now_ms, uint32_t max_peers) {
    uint32_t i;
    uint32_t limit;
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
        if (table->entries[i].valid != 0u && bbanet_bytes_eq(table->entries[i].mac, src_mac, 6u)) {
            table->entries[i].ip = src_ip;
            table->entries[i].port = src_port;
            table->entries[i].helloed = 1u;
            table->entries[i].seq = table->next_seq++;
            table->entries[i].last_seen_ms = now_ms;
            return 1;
        }
    }
    for (i = 0u; i < limit; ++i) {
        if (table->entries[i].valid == 0u) {
            bbanet_copy(table->entries[i].mac, src_mac, 6u);
            table->entries[i].valid = 1u;
            table->entries[i].helloed = 1u;
            table->entries[i].ip = src_ip;
            table->entries[i].port = src_port;
            table->entries[i].pad = 0u;
            table->entries[i].seq = table->next_seq++;
            table->entries[i].last_seen_ms = now_ms;
            return 1;
        }
    }
    return 0;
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

static void hub_add_all_except(const struct gc_bbanet_table* table, int sender_index,
                               struct gc_bbanet_hub_route* out) {
    uint32_t i;
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        const struct gc_bbanet_peer* peer = &table->entries[i];
        if ((int)i == sender_index || peer->valid == 0u || peer->helloed == 0u) {
            continue;
        }
        out->target_ips[out->target_count] = peer->ip;
        out->target_ports[out->target_count] = peer->port;
        out->target_count++;
    }
}

void gc_bbanet_hub_route_frame(const struct gc_bbanet_table* table, const uint8_t* frame, uint32_t frame_len,
                               int sender_index, const uint8_t own_mac[6], struct gc_bbanet_hub_route* out) {
    uint32_t i;
    const uint8_t* dst;
    if (out == 0) {
        return;
    }
    out->deliver_local = 0;
    out->target_count = 0u;
    if (table == 0 || frame == 0 || frame_len < GC_BBA_NET_MIN_FRAME || own_mac == 0) {
        return;
    }
    dst = frame;
    if ((dst[0] & 0x01u) != 0u) {
        out->deliver_local = sender_index >= 0 ? 1 : 0;
        hub_add_all_except(table, sender_index, out);
        return;
    }
    if (bbanet_bytes_eq(dst, own_mac, 6u)) {
        out->deliver_local = sender_index >= 0 ? 1 : 0;
        return;
    }
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        const struct gc_bbanet_peer* peer = &table->entries[i];
        if (peer->valid != 0u && peer->helloed != 0u && bbanet_bytes_eq(peer->mac, dst, 6u)) {
            if ((int)i != sender_index) {
                out->target_ips[0] = peer->ip;
                out->target_ports[0] = peer->port;
                out->target_count = 1u;
            }
            return;
        }
    }
    hub_add_all_except(table, sender_index, out);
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

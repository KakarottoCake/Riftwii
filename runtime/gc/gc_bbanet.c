/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GameCube Broadband Adapter LAN datagram framing and peer table (gc_bbanet.h).
 * No globals, no heap and no libc calls so the same C source builds for
 * both host tests and the GameCube blob's MEM2 body. */
#include "gc_bbanet.h"

static int bbanet_mac_eq(const uint8_t a[6], const uint8_t b[6]) {
    uint32_t i;
    for (i = 0u; i < 6u; ++i) {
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
    out[5] = 0u;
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
    if (dgram[0] != GC_BBA_NET_MAGIC0 || dgram[1] != GC_BBA_NET_MAGIC1 ||
        dgram[2] != GC_BBA_NET_MAGIC2 || dgram[3] != GC_BBA_NET_MAGIC3) {
        return 0;
    }
    if (dgram[4] != GC_BBA_NET_VERSION) {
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

void gc_bbanet_table_reset(struct gc_bbanet_table* table) {
    uint32_t i;
    uint32_t j;
    if (table == 0) {
        return;
    }
    table->next_seq = 1u;
    for (i = 0u; i < GC_BBA_NET_PEERS; ++i) {
        for (j = 0u; j < 6u; ++j) {
            table->entries[i].mac[j] = 0u;
        }
        table->entries[i].valid = 0u;
        table->entries[i].pad = 0u;
        table->entries[i].ip = 0u;
        table->entries[i].seq = 0u;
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
        if (table->entries[i].valid != 0u && bbanet_mac_eq(table->entries[i].mac, src_mac)) {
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
    table->entries[slot].pad = 0u;
    table->entries[slot].ip = src_ip;
    table->entries[slot].seq = table->next_seq++;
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
        if (table->entries[i].valid != 0u && bbanet_mac_eq(table->entries[i].mac, dst_mac)) {
            return table->entries[i].ip;
        }
    }
    return broadcast_ip;
}

int gc_bbanet_is_own_frame(const uint8_t* frame, uint32_t frame_len, const uint8_t own_mac[6]) {
    if (frame == 0 || own_mac == 0 || frame_len < GC_BBA_NET_MIN_FRAME) {
        return 0;
    }
    return bbanet_mac_eq(frame + 6, own_mac);
}

/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_STATEBLOCK_H
#define RIFTWII_STATEBLOCK_H

#include "gc/gc_pack.h"

/* In front of each block. */
struct gc_state_block {
    uint32_t number;
    uint32_t bytes;            /* unpacked */
    uint32_t stored;           /* the same: stored as it is */
    uint32_t sum;              /* of the three above and the stored words (gc_state_block_sum) */
};
#define GC_STATE_BLOCK_SUMMED_WORDS 3u
#define GC_STATE_BLOCK_BYTES (GC_PACK_BLOCK_WORDS * 4u)
/* The sum a block should have, its stored words behind it. A damaged length
 * shows here too: found only while the blocks are put in place, it would
 * cost the player the running game. */
static inline uint32_t gc_state_block_sum(const struct gc_state_block* block) {
    const uint32_t sum = gc_pack_sum(GC_PACK_SUM_START, &block->number, GC_STATE_BLOCK_SUMMED_WORDS);
    return gc_pack_sum(sum, (const uint32_t*)(const void*)(block + 1), block->stored / 4u);
}
#define GC_STATE_STORED_MAX ((uint32_t)sizeof(struct gc_state_block) + GC_STATE_BLOCK_BYTES)

#endif

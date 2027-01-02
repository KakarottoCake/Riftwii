/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_STATERESIDENT_H
#define RIFTWII_STATERESIDENT_H

#include <stddef.h>
#include "resident/rt_hook.h"
#include "rtstate.h"
#include "gc/gc_pack.h"

/* Build a cleared IOS request and its three physical vectors. */
static inline void rtstate_card_request(uint32_t* block, uint32_t physical, uint32_t fd, uint32_t mode,
                                        uint32_t sector, uint32_t count, uint32_t buffer, int writing) {
    uint32_t* vec = block + 16;
    uint32_t* command = block + 24;
    uint32_t i;
    for (i = 0; i < 48; ++i) block[i] = 0;
    block[0] = 7;
    block[2] = fd;
    block[6] = physical + 64;
    vec[0] = physical + 96;
    if (mode == RT_SD_D2X) {
        /* The RVZ stub is on d2x's disc device. Its card handle takes
         * separate sector and count vectors and no response buffer. */
        block[3] = writing ? 3 : 2;
        block[4] = writing ? 3 : 2;
        block[5] = writing ? 0 : 1;
        command[0] = sector;
        command[1] = count;
        vec[1] = 4;
        vec[2] = physical + 100;
        vec[3] = 4;
        vec[4] = buffer & 0x3FFFFFFFu;
        vec[5] = count * 512u;
        return;
    }
    block[3] = 7;
    block[4] = 2;
    block[5] = 1;
    vec[1] = 36;
    vec[2] = buffer & 0x3FFFFFFFu;
    vec[3] = count * 512u;
    vec[4] = physical + 160;
    vec[5] = 16;
    command[0] = writing ? 25 : 18;
    command[1] = 3;
    command[2] = 1;
    command[3] = mode ? sector : sector * 512u;
    command[4] = count;
    command[5] = 512;
    command[6] = buffer;
    command[7] = 1;
}

/* Idle runs with interrupts masked. No callback can claim another record
 * between this check and the end of the last polled transfer. */
static inline int rtstate_at_rest(const struct rt_context* ctx, const struct rt_fs_state* st,
                                  const struct rt_rvz_state* rvz) {
    uint32_t i;
    if (!ctx) return 1;
    if (ctx->magic != RT_CONTEXT_MAGIC || ctx->restart.asked != ctx->restart.refused) return 0;
    for (i = 0; i < RT_MAX_PENDING; ++i) {
        /* A released record keeps the count of its failed tries. */
        if (ctx->pending[i].in_use) return 0;
    }
    if (rvz && (rvz->busy || rvz->net_ahead || rvz->on_net)) return 0;
    if (!st) return 1;
    if (st->dead || st->fs.busy || st->fs.volume.mutation_uncertain || st->pend.in_use ||
        st->queue_count || st->job.tag.in_use || st->copy_busy || st->clone_pending ||
        st->card_busy || st->card_wanted || st->gate || st->backing_off || st->io_flags ||
        st->cardlog_writing || st->wrote == RT_FS_WRITE_WITH_IOS || st->dlc.titles) return 0;
    for (i = 0; i < RT_FS_SNOOPS; ++i) {
        if (st->snoop[i].in_use) return 0;
    }
    for (i = 0; i < RT_FS_DELIVERS; ++i) {
        if (st->deliver[i].in_use) return 0;
    }
    for (i = 0; i < RTFS_MAX_FDS; ++i) {
        if (st->fs.files[i].in_use && st->fs.files[i].fat.entry_dirty) return 0;
    }
    return 1;
}

typedef char rtstate_save_slots[RTFS_MAX_FDS == 8 && sizeof(struct rtstate_files) <= 2560 ? 1 : -1];

/* An empty file can acquire its first cluster as it grows. A nonempty
 * open file keeps its chain even when more clusters are appended. */
static inline int rtstate_same_save(const struct rtstate_open_save* saved, const struct rtfs_file* file) {
    return file->in_use && saved->generation == file->generation && saved->size <= file->fat.size &&
           (!saved->first_cluster || saved->first_cluster == file->fat.first_cluster);
}

/* Closed slots retain scratch and generation numbers. Only a live slot
 * can be referenced by the game, including its current seek position. */
static inline uint32_t rtstate_handles(const struct rtfs_context* fs) {
    uint32_t i;
    uint32_t sum = GC_PACK_SUM_START ^ (uint32_t)fs->fs_fd;
    for (i = 0; i < RTFS_MAX_FDS; ++i) {
        const struct rtfs_file* file = fs->files + i;
        /* The cached cluster pair is only a shortcut. Dirty entries
         * already prevent the resident from coming to rest. */
        if (file->in_use) {
            /* An append can grow the file without invalidating the old
             * position. The size has a separate lower bound. */
            sum = gc_pack_sum(sum ^ i, (const uint32_t*)file, offsetof(struct rtfs_file, fat) / 4);
            sum = gc_pack_sum(sum, &file->fat.position, 3);
        }
    }
    for (i = 0; i < RTFS_MAX_DIRS; ++i) {
        const struct rtfs_dir* dir = fs->dirs + i;
        if (dir->in_use) sum = gc_pack_sum(sum ^ (RTFS_MAX_FDS + i), (const uint32_t*)dir, sizeof(*dir) / 4);
    }
    return sum;
}

/* Index in this block of a boundary of the live MEM1 reservation. */
static inline uint32_t rtstate_boundary(uint32_t address, uint32_t boundary) {
    if (boundary <= address) return 0;
    if (boundary - address >= 65536u) return 16384u;
    return (boundary - address) / 4;
}
#endif

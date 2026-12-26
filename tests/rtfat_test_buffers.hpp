// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "fat32_image.hpp"
#include "rtfat.h"

inline rtfat_volume volume_of(const fatimg::Image& image, std::uint32_t folder, std::uint32_t hint) {
    rtfat_volume volume{};
    volume.sectors_per_cluster = image.spc;
    volume.fat_lba = image.reserved;
    volume.fat_count = image.fats;
    volume.fat_sectors = image.fat_sectors;
    volume.data_lba = static_cast<std::uint32_t>(image.data_start_sector());
    volume.cluster_count = image.clusters;
    volume.dir_cluster = folder;
    volume.alloc_hint = hint;
    return volume;
}

// Low-memory fixtures reserve two sectors immediately after the operation
// (or the enclosing request). Classification deliberately leaves them unbound.
inline void BindFatTestBuffers(rtfat_op& op) {
#ifndef RTFAT_REFERENCE
    const auto end = reinterpret_cast<std::uintptr_t>(&op) + sizeof(op);
    const auto aligned = (end + 31) & ~std::uintptr_t(31);
    op.fat_sector = reinterpret_cast<std::uint8_t*>(aligned);
    op.sector = op.fat_sector + RTFAT_SECTOR_BYTES;
#else
    (void)op;
#endif
}

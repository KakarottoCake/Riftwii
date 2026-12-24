// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sdfile.hpp"

#include <sdcard/wiisd_io.h>

#include "covers.hpp"
#include "d2xsd.hpp"
#include "log.hpp"

namespace riftwii::wii {
namespace {

Fat32Volume g_volume;
bool g_mounted = false;

bool read_blocks(std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
    if (lba > 0xFFFFFFFFull) return false;
    // Not alongside libfat's reads on the cover loader's thread.
    CoverLoaderHold();
    return sd_interface()->readSectors(static_cast<sec_t>(lba), count, out);
}

bool write_blocks(std::uint64_t lba, std::uint32_t count, const std::uint8_t* data) {
    if (lba > 0xFFFFFFFFull) return false;
    CoverLoaderHold();
    return sd_interface()->writeSectors(static_cast<sec_t>(lba), count, data);
}

bool ensure_mounted(std::string& error) {
    if (g_mounted) return true;
    if (!Fat32Volume::mount(&read_blocks, g_volume, error)) return false;
    const Fat32Geometry& g = g_volume.geometry();
    logf("SD volume: FAT32 at block %llu, %u-byte sectors, %u per cluster, %u clusters\n",
         static_cast<unsigned long long>(g.volume_lba), g.bytes_per_sector, g.sectors_per_cluster, g.cluster_count);
    g_mounted = true;
    return true;
}

}  // namespace

bool sd_volume_end_bytes(std::uint64_t& out, std::string& error) {
    if (!ensure_mounted(error)) return false;
    const Fat32Geometry& g = g_volume.geometry();
    out = g.volume_lba * kFatBlockBytes + std::uint64_t(g.total_sectors) * g.bytes_per_sector;
    return true;
}

bool sd_volume_start(std::uint64_t& lba, std::string& error) {
    if (!ensure_mounted(error)) return false;
    lba = g_volume.geometry().volume_lba;
    return true;
}

bool read_sd_boot_sector(std::uint64_t& volume_lba, std::vector<std::uint8_t>& sector, std::string& error) {
    if (!ensure_mounted(error)) return false;
    volume_lba = g_volume.geometry().volume_lba;
    alignas(32) std::uint8_t block[512];
    if (!read_blocks(volume_lba, 1, block)) {
        error = "cannot read the SD card's boot sector";
        return false;
    }
    sector.assign(block, block + 512);
    return true;
}

std::uint32_t sd_folder_cluster(const std::string& sd_path) {
    std::string error;
    Fat32File folder;
    if (sd_path.compare(0, 4, "sd:/") != 0 || !ensure_mounted(error) ||
        !g_volume.lookup(sd_path.substr(3), folder, error) || !folder.entry.is_directory) {
        return 0;
    }
    return folder.entry.first_cluster;
}

bool resolve_sd_directory(const std::string& sd_path, rtfat_volume& out, std::string& error) {
    if (sd_path.compare(0, 4, "sd:/") != 0) {
        error = "'" + sd_path + "' is not an sd:/ folder path";
        return false;
    }
    if (!ensure_mounted(error)) return false;
    // The folder may have just been created through libfat.
    g_volume.forget_cached();
    const Fat32Geometry& g = g_volume.geometry();
    if (g.bytes_per_sector != 512) {
        error = "the SD card has " + std::to_string(g.bytes_per_sector) + "-byte sectors; savegame redirection needs 512";
        return false;
    }
    Fat32File dir;
    if (sd_path.size() == 4) {
        dir.entry.is_directory = true;
        dir.entry.first_cluster = g.root_cluster;
    } else if (!g_volume.lookup(sd_path.substr(3), dir, error)) {
        return false;
    }
    if (!dir.entry.is_directory || dir.entry.first_cluster < 2) {
        error = "'" + sd_path + "' is not a directory";
        return false;
    }
    out = rtfat_volume{};
    out.sectors_per_cluster = g.sectors_per_cluster;
    out.fat_lba = static_cast<std::uint32_t>(g.volume_lba + g.reserved_sectors);
    out.fat_count = g.fat_count;
    if (g.active_fat != 0) {
        // Mirroring off, and a FAT other than the first in use (as the
        // loader reads it): the runtime reads and writes that one alone;
        // FAT 0 is stale and would hand out clusters already taken.
        out.fat_lba += g.active_fat * g.fat_sectors;
        out.fat_count = 1;
    }
    out.fat_sectors = g.fat_sectors;
    out.data_lba = static_cast<std::uint32_t>(g.volume_lba + g.data_start_sector);
    out.cluster_count = g.cluster_count;
    out.dir_cluster = dir.entry.first_cluster;
    out.root_cluster = g.root_cluster;
    out.alloc_hint = 2;
    // FSInfo (boot sector word 0x30 names its sector): "RRaA" at 0,
    // "rrAa" at 0x1E4, next free cluster at 0x1EC.
    alignas(32) std::uint8_t sector[512];
    if (read_blocks(g.volume_lba, 1, sector)) {
        const std::uint32_t fsinfo = sector[0x30] | (sector[0x31] << 8);
        if (fsinfo != 0 && fsinfo != 0xFFFF && fsinfo < g.reserved_sectors && read_blocks(g.volume_lba + fsinfo, 1, sector)) {
            const auto le32 = [&](std::size_t at) {
                return static_cast<std::uint32_t>(sector[at]) | (static_cast<std::uint32_t>(sector[at + 1]) << 8) |
                       (static_cast<std::uint32_t>(sector[at + 2]) << 16) | (static_cast<std::uint32_t>(sector[at + 3]) << 24);
            };
            const std::uint32_t next_free = le32(0x1EC);
            if (le32(0) == 0x41615252u && le32(0x1E4) == 0x61417272u && next_free >= 2 &&
                next_free < g.cluster_count + 2) {
                out.alloc_hint = next_free;
            }
        }
    }
    // The search for a free cluster is one sector of the FAT at a time once
    // the game runs, and the game waits for it in its first save: 6 seconds
    // on a tester's nearly full card, whose hint said 2. Here it takes a
    // fraction of one.
    const std::uint32_t card_hint = out.alloc_hint;
    std::uint32_t free_cluster = 0;
    if (g_volume.first_free_cluster(card_hint, free_cluster)) out.alloc_hint = free_cluster;
    logf("SD folder %s: cluster %u, %u clusters of %u sectors, FATs at %u (%u x %u sectors), data at %u, next free %u (the card says %u)\n",
         sd_path.c_str(), out.dir_cluster, out.cluster_count, out.sectors_per_cluster, out.fat_lba, out.fat_count,
         out.fat_sectors, out.data_lba, out.alloc_hint, card_hint);
    error.clear();
    return true;
}

bool resolve_sd_file(const std::string& sd_path, Fat32File& out, std::string& error) {
    bool missing = false;
    return resolve_sd_file(sd_path, out, missing, error);
}

bool resolve_sd_file(const std::string& sd_path, Fat32File& out, bool& missing, std::string& error) {
    missing = false;
    if (sd_path.compare(0, 4, "sd:/") != 0) {
        error = "'" + sd_path + "' is not an sd:/ path";
        return false;
    }
    if (!ensure_mounted(error)) return false;
    if (!g_volume.lookup(sd_path.substr(3), out, missing, error)) return false;
    if (out.entry.is_directory) {
        error = "'" + sd_path + "' is a directory";
        return false;
    }
    error.clear();
    return true;
}

bool list_sd_directory(const std::string& sd_path, std::vector<Fat32Entry>& out, bool& missing,
                       std::string& error) {
    missing = false;
    if (sd_path.compare(0, 4, "sd:/") != 0) {
        error = "'" + sd_path + "' is not an sd:/ folder path";
        return false;
    }
    if (!ensure_mounted(error)) return false;
    return g_volume.list(sd_path.substr(3), out, missing, error);
}

bool read_sd_file(const Fat32File& file, std::uint64_t offset, std::uint8_t* out, std::size_t length) {
    return g_mounted && g_volume.read(file, offset, out, length);
}

bool read_sd_file_from_card(const std::string& sd_path, std::uint64_t offset, std::uint8_t* out, std::size_t length) {
    std::string error;
    if (sd_path.compare(0, 4, "sd:/") != 0 || !ensure_mounted(error)) return false;
    // Called once per journal entry (32 KiB), so only what an append to
    // this file changes is read again: its folder's listing (the entry's
    // size and first cluster) and the FAT (its chain). The folders above
    // keep their cached listings, which an append never changes. About four
    // small reads plus the entry's own bytes, some 15 ms on a Wii's SD card.
    // Everything this allocates is the DOL's and is given back before it
    // returns (the listing cache aside, which is the DOL's to keep), and it
    // never calls into the plugin, so the plugin's escape can't stop it
    // halfway. It logs only when the check fails, which ends the update.
    g_volume.forget_folder_of(sd_path.substr(3));
    Fat32File file;
    if (!resolve_sd_file(sd_path, file, error)) {
        logf("SD: %s could not be found on the card to check a write: %s\n", sd_path.c_str(), error.c_str());
        return false;
    }
    if (offset > file.entry.size || length > file.entry.size - offset) {
        logf("SD: the card's entry for %s says %u bytes, short of what was written (%llu)\n", sd_path.c_str(),
             unsigned(file.entry.size), static_cast<unsigned long long>(offset + length));
        return false;
    }
    return read_sd_file(file, offset, out, length);
}

bool write_sd_file_in_place(const Fat32File& file, std::uint64_t offset, const std::uint8_t* data, std::size_t length) {
    if (!g_mounted) return false;
    std::string error;
    if (fat32_write_in_place(file, &write_blocks, offset, data, length, error)) return true;
    logf("SD: in-place write of %s failed: %s\n", file.entry.name.c_str(), error.c_str());
    return false;
}

void forget_sd_layout() {
    if (g_mounted) g_volume.forget_cached();
}

}  // namespace riftwii::wii

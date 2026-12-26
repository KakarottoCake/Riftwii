// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/fat32.hpp"
#include "rtfat.h"

// Where an SD file's bytes are on the card: the raw device sectors the
// resident runtime will read without a file system (riftwii/fat32.hpp's
// walker over libogc's SD driver, so the card must be mounted). Paths are
// the sd:/ paths the rest of the loader uses.
namespace riftwii::wii {

bool resolve_sd_file(const std::string& sd_path, Fat32File& out, std::string& error);
// The same, telling a missing file or folder (`missing`) from a card that
// cannot be read.
bool resolve_sd_file(const std::string& sd_path, Fat32File& out, bool& missing, std::string& error);
// A folder's entries, read raw like the lookups above (and cached with
// them).
bool list_sd_directory(const std::string& sd_path, std::vector<Fat32Entry>& out, bool& missing,
                       std::string& error);
// The card's FAT32 volume: where it starts (in 512-byte blocks) and its
// boot sector, read raw. The CTGP-R launch hands the game a partition made
// from it (riftwii/ctgpfat.hpp).
bool read_sd_boot_sector(std::uint64_t& volume_lba, std::vector<std::uint8_t>& sector, std::string& error);
// Bytes of a file found above, read raw from the card.
bool read_sd_file(const Fat32File& file, std::uint64_t offset, std::uint8_t* out, std::size_t length);
// Bytes of the file at `sd_path` as the card itself holds them, for checking
// that a write through libfat reached it: libfat's cache (libdvm) drops the
// result of the sector writes it flushes, and its fsync always says yes.
// Its folder's cached listing and the FAT window are dropped first, so the
// file's directory entry, its cluster chain and its data are all read from
// the card; false if the entry says the file is shorter than offset + length.
bool read_sd_file_from_card(const std::string& sd_path, std::uint64_t offset, std::uint8_t* out, std::size_t length);
// Overwrites whole 512-byte blocks of a file found above, where they already
// lie on the card (riftwii/fat32.hpp's fat32_write_in_place): the FAT, FSInfo
// and every directory sector are left alone, so the file's entry (its times,
// size and first cluster) never changes. For CTGP-R's jelly.bin, whose key is
// made from those times. The writes go straight to the card (libogc's SD
// driver writes synchronously); libfat never reads that file's data, so no
// libfat cache holds it.
bool write_sd_file_in_place(const Fat32File& file, std::uint64_t offset, const std::uint8_t* data, std::size_t length);
// How far the card's FAT32 volume reaches, in bytes: its start plus its
// size (one boot sector read, kept). Past 32 GiB the card is an SDXC one
// (an SDHC card holds 32 GB at most).
bool sd_volume_end_bytes(std::uint64_t& out, std::string& error);
// The device block where that volume starts (its boot sector).
bool sd_volume_start(std::uint64_t& lba, std::string& error);
// Drops the folder listings and FAT blocks remembered by the lookups, for
// after libfat has written the card (a save folder created, say).
void forget_sd_layout();

// The volume as the resident FAT engine (runtime/rtfat.h) needs it and
// the first cluster of a directory on it, for the savegame redirect: the
// card must have 512-byte sectors (the engine's only size). The
// allocation hint is FSInfo's next-free cluster when the sector is valid,
// else 2. Reads the card raw, so it also works right after fatUnmount
// (which flushes libfat's cache) while the device is still up. "sd:/"
// is the card's root. The root's cluster is filled in either way.
bool resolve_sd_directory(const std::string& sd_path, rtfat_volume& out, std::string& error);

// The first cluster of a folder on the card ("sd:/riftwii"), 0 when the card
// has no such folder or cannot be read.
std::uint32_t sd_folder_cluster(const std::string& sd_path);

}  // namespace riftwii::wii

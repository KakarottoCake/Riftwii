// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "riftwii/redirect.hpp"

namespace riftwii {

// Read-only FAT32 walker whose job is to turn "/riivolution/mod/file.bin"
// into the list of raw SD sectors that hold the file, so the resident
// runtime can fetch them straight from /dev/sdio/slot0 without a file
// system. Everything is addressed in 512-byte device blocks (what the SD
// card and the redirect table speak), whatever the file system's own
// sector size is. Every FAT index, directory sector and chain length is
// bounds-checked against the volume geometry.

// Reads `count` consecutive 512-byte blocks starting at `lba` into `out`.
using BlockReader = std::function<bool(std::uint64_t lba, std::uint32_t count, std::uint8_t* out)>;

constexpr std::uint32_t kFatBlockBytes = 512;

struct Fat32Geometry {
    std::uint64_t volume_lba = 0;      // device block where the boot sector lives
    std::uint32_t bytes_per_sector = 0;
    std::uint32_t sectors_per_cluster = 0;
    std::uint32_t reserved_sectors = 0;
    std::uint32_t fat_count = 0;
    std::uint32_t fat_sectors = 0;      // sectors per FAT
    std::uint32_t active_fat = 0;       // which copy is walked
    std::uint32_t root_cluster = 0;
    std::uint32_t total_sectors = 0;
    std::uint32_t cluster_count = 0;    // data clusters, numbered 2 .. cluster_count + 1
    std::uint32_t data_start_sector = 0;  // first sector of cluster 2, relative to the volume

    std::uint32_t blocks_per_sector() const { return bytes_per_sector / kFatBlockBytes; }
    std::uint64_t cluster_bytes() const { return std::uint64_t(bytes_per_sector) * sectors_per_cluster; }
    // Absolute device block of the first byte of a data cluster.
    std::uint64_t cluster_lba(std::uint32_t cluster) const;
};

struct Fat32Entry {
    std::string name;                 // long name when present, else the 8.3 name (UTF-8)
    std::string short_name;           // the 8.3 name as displayed ("mod.xml", "MYLONG~1.XML")
    bool is_directory = false;
    std::uint32_t size = 0;           // zero for directories
    std::uint32_t first_cluster = 0;  // zero for empty files
    // The directory entry's FAT times and dates (CTGP-R's jelly.bin key is
    // made from them, riftwii/ctgpefa.hpp).
    std::uint16_t create_time = 0, create_date = 0, write_time = 0, write_date = 0;
};

struct Fat32File {
    Fat32Entry entry;
    std::vector<Fragment> fragments;  // absolute device blocks, coalesced, whole clusters
};

// Writes `count` consecutive 512-byte blocks starting at `lba` from `data`.
using BlockWriter = std::function<bool(std::uint64_t lba, std::uint32_t count, const std::uint8_t* data)>;

// Overwrites whole 512-byte blocks of a file where they already lie on the
// device, through `file`'s fragments and nothing else: the FAT, FSInfo and
// every directory sector (the file's own entry, with its times and size)
// are left exactly as they are. `offset` and `length` must be multiples of
// 512 and the range must end within the file's size, so nothing past its
// last whole block is ever written and the file can never grow. CTGP-R's
// jelly.bin needs this: its key is made from its entry's times.
// The fragments are used as given, never looked up again: the caller passes
// a map from a fresh lookup and keeps the file's layout unchanged until its
// last write. A false return can follow blocks already written (the device
// refused a later one); a caller that needs all or nothing arranges its own
// undo (the CTGP-R updater's journal, riftwii/ctgpjournal.hpp).
bool fat32_write_in_place(const Fat32File& file, const BlockWriter& write, std::uint64_t offset,
                          const std::uint8_t* data, std::size_t length, std::string& error);

// What reading the free space of a volume says about writing a file of a
// given size into it (Fat32Volume::free_pieces).
enum class FreeSpaceVerdict {
    Fits,             // the file would lie in `pieces` pieces, within the allowed number
    TooFragmented,    // it would need more than the allowed number of pieces
    NotEnoughSpace,   // the free space is smaller than the file
    Unchecked,        // the read was cut off at its bound before it could tell
};

struct FreeSpaceReport {
    FreeSpaceVerdict verdict = FreeSpaceVerdict::Unchecked;
    std::uint64_t pieces = 0;          // Fits: the pieces needed; TooFragmented: at least this many
    std::uint64_t free_clusters = 0;   // free clusters seen up to where the read stopped
    std::uint64_t fat_blocks_read = 0; // 512-byte blocks of the FAT read
    std::uint32_t cluster_bytes = 0;
};

struct Fat32Limits {
    std::uint32_t max_depth = 64;              // path components
    std::uint32_t max_directory_entries = 65536;
    std::uint32_t max_name = 255;              // UCS-2 units in a long name
    // Separate pieces a file may lie in: 1 MiB of list. d2x plays a game of
    // at most 20,000; the pieces of one file cannot be counted before its
    // chain is read.
    std::uint32_t max_file_pieces = 65536;
};

class Fat32Volume {
public:
    // Mounts the volume at block 0, or the first FAT32 partition listed in
    // an MBR at block 0. Fails when neither parses.
    static bool mount(BlockReader reader, Fat32Volume& out, std::string& error,
                      const Fat32Limits& limits = Fat32Limits());
    // Mounts a volume whose boot sector is known to sit at `volume_lba`.
    static bool mount_at(BlockReader reader, std::uint64_t volume_lba, Fat32Volume& out,
                         std::string& error, const Fat32Limits& limits = Fat32Limits());

    const Fat32Geometry& geometry() const { return geo_; }

    // Resolves an absolute path ("/dir/file", case-insensitive ASCII, long
    // and short names both match) to its entry and fragment list.
    bool lookup(const std::string& path, Fat32File& out, std::string& error) const;
    // The same, telling a missing file or folder (`missing` set, false
    // returned) from a volume that cannot be read.
    bool lookup(const std::string& path, Fat32File& out, bool& missing, std::string& error) const;
    // Lists a directory's entries (no "." / "..", no volume label).
    bool list(const std::string& path, std::vector<Fat32Entry>& out, std::string& error) const;
    bool list(const std::string& path, std::vector<Fat32Entry>& out, bool& missing, std::string& error) const;
    // Follows a cluster chain into coalesced fragments. Rejects free, bad
    // and out-of-range entries and any chain longer than the volume. With
    // `max_clusters`, stops after that many (a file needs no more than its
    // size: a crafted 1-byte file could otherwise name two million
    // fragments); the entry after the last is still checked.
    bool chain(std::uint32_t first_cluster, std::vector<Fragment>& out, std::string& error,
               std::uint64_t max_clusters = UINT64_MAX) const;
    // Reads file bytes through the fragment list (a test oracle and the
    // basis of an SD-backed ByteSource). Fails past the end of the file.
    bool read(const Fat32File& file, std::uint64_t offset, std::uint8_t* out, std::size_t length) const;
    // How many pieces a file of `file_bytes` would lie in if it were written
    // into this volume's free space now, taking the free runs in cluster
    // order, the way a FAT driver hands space out (libfat starts from where
    // it last allocated and wraps, so the real count can differ a little).
    // `also_free`: device blocks (whole clusters, as lookup() gives them)
    // counted as free as well, such as an old copy of the file that is
    // deleted first. Read-only. The FAT is read in order and the read stops
    // as soon as it knows: the file fits, the pieces pass `max_pieces`, or
    // `max_fat_blocks` blocks were read (verdict Unchecked): a card of
    // hundreds of GB has a FAT of tens of MB.
    bool free_pieces(std::uint64_t file_bytes, std::uint64_t max_pieces, std::uint64_t max_fat_blocks,
                     const std::vector<Fragment>& also_free, FreeSpaceReport& out, std::string& error) const;
    // The first free cluster at `from` or after it, wrapping round to the
    // start of the card once. False when there is none, when the FAT can't be
    // read or when there is no memory for reading it. The FAT is read 64 KiB
    // at a time and no further than the answer.
    bool first_free_cluster(std::uint32_t from, std::uint32_t& out) const;
    // Drops the FAT window and the directory listings kept from earlier
    // lookups; needed once something else (libfat) has written the volume.
    void forget_cached() const;
    // Less than that, for a file something else keeps writing (an undo
    // journal libfat appends to): drops the FAT window and the listing of
    // the folder holding `path`, and keeps the listings above it, whose
    // entries such a write does not change. Everything goes when the folder
    // can't be found from what is cached.
    void forget_folder_of(const std::string& path) const;

private:
    bool next_cluster(std::uint32_t cluster, std::uint32_t& next, std::string& error) const;
    bool find_in_directory(std::uint32_t directory_cluster, const std::string& name,
                           Fat32Entry& out, bool& found, std::string& error) const;
    bool walk_directory(std::uint32_t directory_cluster,
                        const std::function<bool(const Fat32Entry&, bool& stop)>& visit,
                        std::string& error) const;
    bool resolve_directory(const std::string& path, std::uint32_t& cluster, std::string& error,
                           bool* missing = nullptr) const;
    // A directory's entries, read whole once and then served from memory:
    // a mod of two thousand files looks each one up from the root, and
    // walking the same folders sector by sector every time took minutes on
    // a Wii's SD card.
    bool directory_entries(std::uint32_t directory_cluster, const std::vector<Fat32Entry>*& out,
                           std::string& error) const;

    BlockReader reader_;
    Fat32Geometry geo_;
    Fat32Limits limits_;
    // Windows of FAT blocks for chain traversal: a multi-GB image's chain
    // spans hundreds of KiB of FAT, and one USB read per 512-byte block
    // made a game list take minutes. Several windows, not one: a pack's
    // thousands of files lie all over the card, and re-reading one window
    // per file took 20 seconds for Retro Rewind. Windows are aligned to
    // kFatCacheBlocks from the FAT's start, keyed by their first block, and
    // dropped whole past kFatCacheWindows (1 MiB). Mutable because all
    // public volume lookups remain logically const; heap-backed so the
    // volume stays small enough for the stack.
    static constexpr std::uint32_t kFatCacheBlocks = 64;
    static constexpr std::size_t kFatCacheWindows = 32;
    mutable std::map<std::uint64_t, std::vector<std::uint8_t>> fat_cache_;
    // How much of a folder's first cluster is read before the rest of it:
    // 4 KiB, 128 entries, which is all of a game's folder and one read on
    // the Wii's SD card (walk_directory).
    static constexpr std::uint32_t kDirHeadBlocks = 8;
    // Listings by first cluster, dropped whole past kDirCacheEntries.
    static constexpr std::size_t kDirCacheEntries = 32768;
    mutable std::map<std::uint32_t, std::vector<Fat32Entry>> dir_cache_;
    mutable std::size_t dir_cache_entries_ = 0;
};

}  // namespace riftwii

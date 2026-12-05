// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/wbfspart.hpp"

#include <algorithm>
#include <cstring>
#include <memory>

#include "riftwii/disc.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/imagevolume.hpp"
#include "riftwii/byteorder.hpp"

namespace riftwii {
namespace {

constexpr std::uint32_t kHeaderBytes = 12;          // magic, sector count, two shifts, version, padding
constexpr std::uint64_t kWiiDiscSectors = 143432ull * 2;  // 32 KiB sectors of a dual-layer disc
constexpr std::uint32_t kDiscHeaderCopy = 0x100;

// Bytes of a run of device blocks, read a block at a time where a read is
// not block aligned.
class BlockRangeSource final : public ByteSource {
public:
    BlockRangeSource(BlockReader reader, std::uint64_t lba, std::uint64_t blocks)
        : reader_(std::move(reader)), lba_(lba), bytes_(blocks * 512) {}
    std::uint64_t size() const override { return bytes_; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        if (offset > bytes_ || length > bytes_ - offset) return false;
        std::uint8_t block[512];
        while (length) {
            const std::uint64_t lba = lba_ + offset / 512;
            const std::size_t skip = static_cast<std::size_t>(offset % 512);
            if (skip == 0 && length >= 512) {
                const std::size_t whole = std::min<std::size_t>(length / 512, 2048);
                if (!reader_(lba, static_cast<std::uint32_t>(whole), destination)) return false;
                offset += whole * 512; destination += whole * 512; length -= whole * 512;
                continue;
            }
            const std::size_t take = std::min(length, 512 - skip);
            if (!reader_(lba, 1, block)) return false;
            std::memcpy(destination, block + skip, take);
            offset += take; destination += take; length -= take;
        }
        return true;
    }

private:
    BlockReader reader_;
    std::uint64_t lba_ = 0;
    std::uint64_t bytes_ = 0;
};

bool is_wbfs(const std::uint8_t* block) { return std::memcmp(block, "WBFS", 4) == 0; }

// Reads the header at `lba`; false with `error` empty when it is not WBFS.
bool try_partition(const BlockReader& reader, std::uint64_t lba, std::uint64_t partition_blocks,
                   WbfsPartition& out, std::string& error) {
    error.clear();
    std::uint8_t block[512];
    if (!reader(lba, 1, block) || !is_wbfs(block)) return false;
    WbfsPartition p;
    p.lba = lba;
    if (!parse_wbfs_header(block, p.layout, error)) {
        error = "WBFS at block " + std::to_string(lba) + ": " + error;
        return false;
    }
    if (partition_blocks != 0 && p.layout.hd_sectors > partition_blocks) {
        error = "WBFS at block " + std::to_string(lba) + " claims " + std::to_string(p.layout.hd_sectors) +
                " sectors but its partition holds " + std::to_string(partition_blocks);
        return false;
    }
    out = std::move(p);
    return true;
}

}  // namespace

bool parse_wbfs_header(const std::uint8_t* block, WbfsLayout& out, std::string& error) {
    if (!is_wbfs(block)) {
        error = "WBFS magic is missing";
        return false;
    }
    WbfsLayout l;
    l.hd_sectors = be32(block + 4);
    const std::uint8_t hd_shift = block[8], wbfs_shift = block[9];
    if (hd_shift != 9) {
        error = "its sector-size shift is " + std::to_string(hd_shift) + "; only 512-byte sectors are supported";
        return false;
    }
    if (wbfs_shift < 15 || wbfs_shift > 30) {
        error = "its block-size shift " + std::to_string(wbfs_shift) + " is out of range";
        return false;
    }
    l.block_sectors = std::uint32_t(1) << (wbfs_shift - 9);
    l.blocks = l.hd_sectors >> (wbfs_shift - 9);
    // Block 0 holds the tables; libwbfs sizes the blocks so a u16 names each.
    if (l.blocks < 2 || l.blocks > 0x10000) {
        error = "its " + std::to_string(l.blocks) + " blocks of " + std::to_string(l.block_sectors * 512ull) +
                " bytes do not make a valid WBFS";
        return false;
    }
    l.disc_blocks = static_cast<std::uint32_t>(kWiiDiscSectors >> (wbfs_shift - 15));
    l.disc_info_sectors = (kDiscHeaderCopy + l.disc_blocks * 2 + 511) / 512;
    // libwbfs keeps the free-block bitmap at the end of block 0, and the
    // disc infos fill the blocks between the header and it.
    const std::uint64_t block_bytes = std::uint64_t(l.block_sectors) * 512;
    const std::uint64_t bitmap_bytes = l.blocks / 8;
    const std::uint64_t bitmap_lba = (block_bytes - bitmap_bytes) / 512;
    const std::uint64_t fit = bitmap_lba > 1 ? (bitmap_lba - 1) / l.disc_info_sectors : 0;
    l.slots = static_cast<std::uint32_t>(std::min<std::uint64_t>(fit, 512 - kHeaderBytes));
    if (l.slots == 0) {
        error = "its first block has no room for a disc table";
        return false;
    }
    for (std::uint32_t i = 0; i < l.slots; ++i) {
        if (block[kHeaderBytes + i] != 0) l.used.push_back(i);
    }
    out = std::move(l);
    error.clear();
    return true;
}

bool find_wbfs_partition(const BlockReader& reader, WbfsPartition& out, std::string& error) {
    if (!reader) {
        error = "no block reader";
        return false;
    }
    std::uint8_t mbr[512];
    if (!reader(0, 1, mbr)) {
        error = "cannot read block 0";
        return false;
    }
    if (try_partition(reader, 0, 0, out, error)) return true;
    if (!error.empty()) return false;
    for (const DrivePartition& p : drive_partitions(reader, mbr)) {
        if (try_partition(reader, p.lba, p.blocks, out, error)) return true;
        if (!error.empty()) return false;
    }
    error = "no WBFS partition found";
    return false;
}

bool find_wbfs_partitions(const BlockReader& reader, std::vector<WbfsPartition>& out, std::string& error) {
    out.clear();
    std::uint8_t block0[512];
    if (!reader || !reader(0, 1, block0)) {
        error = "cannot read block 0";
        return false;
    }
    WbfsPartition whole;
    if (try_partition(reader, 0, 0, whole, error)) {
        if (!try_push_back(out, std::move(whole))) {
            error = "there is not enough memory to keep the WBFS partition";
            return false;
        }
        return true;
    }
    std::string first_error = error;
    unsigned number = 0;
    for (const DrivePartition& partition : drive_partitions(reader, block0)) {
        ++number;
        const auto duplicate = std::find_if(out.begin(), out.end(), [&](const WbfsPartition& mounted) {
            return mounted.lba == partition.lba;
        });
        if (duplicate != out.end()) continue;
        WbfsPartition mounted;
        std::string why;
        if (try_partition(reader, partition.lba, partition.blocks, mounted, why)) {
            mounted.partition = number;
            if (!try_push_back(out, std::move(mounted))) {
                out.clear();
                error = "there is not enough memory to keep the WBFS partitions";
                return false;
            }
        } else if (first_error.empty() && !why.empty()) {
            first_error = why;
        }
    }
    if (out.empty()) {
        error = first_error.empty() ? "no WBFS partition found" : first_error;
        return false;
    }
    error.clear();
    return true;
}

bool list_wbfs_discs(const BlockReader& reader, const WbfsPartition& partition, std::vector<WbfsDisc>& out,
                     std::vector<std::string>& skipped, std::string& error, bool (*stop)()) {
    out.clear();
    skipped.clear();
    const WbfsLayout& l = partition.layout;
    bool any_read = false;
    for (std::uint32_t slot : l.used) {
        if (stop && stop()) {
            out.clear();
            skipped.clear();
            error = "WBFS listing deferred";
            return false;
        }
        const std::uint64_t lba = partition.lba + 1 + std::uint64_t(slot) * l.disc_info_sectors;
        std::uint8_t block[512];
        if (!reader(lba, 1, block)) {
            skipped.push_back("slot " + std::to_string(slot) + ": cannot read its disc info");
            continue;
        }
        any_read = true;
        DiscHeader header;
        std::string why;
        if (!parse_disc_header(block, sizeof(block), header, why) || !header.wii_magic) {
            // Named by what it holds: loaders keep their own entries in
            // slots too (Configurable USB Loader's "__CFG_" settings).
            std::string seen;
            for (std::size_t i = 0; i < 6; ++i) seen += (block[i] >= 0x20 && block[i] < 0x7F) ? char(block[i]) : '?';
            skipped.push_back("slot " + std::to_string(slot) + " (\"" + seen + "\"): " +
                              (why.empty() ? "not a Wii disc" : why));
            continue;
        }
        out.push_back({slot, header.game_id, header.title});
    }
    if (!l.used.empty() && !any_read) {
        error = "cannot read the WBFS disc infos";
        return false;
    }
    error.clear();
    return true;
}

UsbImage wbfs_slot_image(const BlockReader& reader, const WbfsPartition& partition, std::uint32_t slot) {
    const std::uint64_t blocks = partition.layout.hd_sectors;
    UsbImagePiece piece;
    piece.source = std::make_shared<BlockRangeSource>(reader, partition.lba, blocks);
    piece.file.entry.size = blocks * 512;
    piece.file.fragments.push_back({partition.lba, blocks});
    UsbImage image;
    image.format = UsbImageFormat::Wbfs;
    image.pieces.push_back(std::move(piece));
    image.wbfs_slot = slot;
    return image;
}

}  // namespace riftwii

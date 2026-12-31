// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "riftwii/fat32.hpp"
#include "riftwii/overlay.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii {

// The file systems a drive of game images may carry: FAT32 or NTFS. The
// image catalog only lists directories, reads headers and asks where a
// file's bytes lie (the device blocks d2x is given), so this read-only
// view is all it needs. Sizes are 64-bit: an ISO on NTFS may pass 4 GiB.

struct VolumeEntry {
    std::string name;  // UTF-8
    bool is_directory = false;
    std::uint64_t size = 0;  // zero for directories
    // When the file was last written, as the volume keeps it (FAT: date << 16 | time;
    // NTFS: the 64-bit stamp in the directory index). Only compared with itself.
    std::uint64_t modified = 0;
};

// A FAT32 directory entry as a volume lists it, with the same `modified`:
// the SD card's own walker (wii/storage/sdfile.hpp) and the FAT32 volume give
// one file the same stamp, so the image cache matches it from either.
VolumeEntry volume_entry_from_fat(const Fat32Entry& e);

struct VolumeFile {
    VolumeEntry entry;
    std::vector<Fragment> fragments;  // absolute 512-byte device blocks, in file order, coalesced
    // NTFS keeps a small file (up to about 700 bytes) inside its MFT record:
    // its bytes are here and it has no fragments.
    std::vector<std::uint8_t> inline_bytes;
};

class ImageVolume {
public:
    virtual ~ImageVolume() = default;
    virtual const char* kind() const = 0;  // "FAT32", "NTFS"
    // Absolute path ("/wbfs/Game [ID]/ID.wbfs"), ASCII case-insensitive.
    virtual bool lookup(const std::string& path, VolumeFile& out, std::string& error) const = 0;
    // A directory's entries, without "." and "..".
    virtual bool list(const std::string& path, std::vector<VolumeEntry>& out, std::string& error) const = 0;
    // File bytes through the fragment list; fails past the end of the file.
    virtual bool read(const VolumeFile& file, std::uint64_t offset, std::uint8_t* out, std::size_t length) const = 0;
    // A FAT32 volume's first device block (its boot sector's); false for
    // any other file system.
    virtual bool fat32_start(std::uint64_t& lba) const {
        (void)lba;
        return false;
    }
};

// A partition the drive's MBR (or the GPT behind a protective MBR) lists:
// its first device block and how many blocks it holds.
struct DrivePartition {
    std::uint64_t lba = 0;
    std::uint64_t blocks = 0;
};
// The partitions in `mbr` (the drive's block 0), in table order (an
// extended partition's logical ones in its place), leaving out empty and
// extended entries. Empty when block 0 is not an MBR.
std::vector<DrivePartition> drive_partitions(const BlockReader& reader, const std::uint8_t* mbr);

// Mounts whichever file system the drive holds: FAT32 or NTFS, at block 0
// or in an MBR (primary or logical) or GPT partition. With several, the
// one whose top folder holds the most of `wanted` wins (earlier names
// weigh more; ASCII case-insensitive), then the first. `error` names
// what was tried when none mounts. `notes`, when given, gets one line per
// partition of a partitioned drive (where it starts, what it holds, how
// well it matched), so a log can show which one was used and which were
// left out.
bool mount_image_volume(BlockReader reader, std::unique_ptr<ImageVolume>& out, std::string& error);
bool mount_image_volume(BlockReader reader, std::unique_ptr<ImageVolume>& out, std::string& error,
                        const std::vector<std::string>& wanted, std::vector<std::string>* notes = nullptr);

// The top folders mount_image_volume looks for by default: game folders
// first, then the mod packs.
const std::vector<std::string>& default_wanted_folders();

// USB partition names use table order, including entries we cannot mount.
// usb:/ remains the preferred volume chosen by mount_image_volume, so old
// settings keep their meaning. Other volumes use usb1:/, usb2:/, ... .
constexpr unsigned kMaxDrivePartitions = 128;
struct MountedImageVolume {
    unsigned partition = 0;  // 1-based table order; 0 for an unpartitioned drive
    std::uint64_t lba = 0;
    bool preferred = false;
    std::unique_ptr<ImageVolume> volume;
};
struct ImagePartitionFailure {
    unsigned partition = 0;
    std::uint64_t lba = 0;
    std::uint64_t blocks = 0;  // 512-byte blocks, zero if the table did not give a size
    std::string format;        // empty when the boot sector does not identify it
    std::string reason;
    bool boot_readable = false;
};
bool mount_image_volumes(BlockReader reader, std::vector<MountedImageVolume>& out, std::string& error,
                         const std::vector<std::string>& wanted,
                         std::vector<std::string>* notes = nullptr,
                         const std::uint64_t* preferred_lba = nullptr,
                         std::vector<ImagePartitionFailure>* failures = nullptr);
std::string usb_volume_prefix(const MountedImageVolume& volume);  // includes :/
// 0 names the legacy preferred volume; numbered paths name table entries.
// Rejects malformed names, leading zeros and numbers above the drive limit.
bool usb_path_partition(const std::string& path, unsigned& partition);
bool is_usb_path(const std::string& path);
std::string usb_path_device(const std::string& path);  // usb: or usb2:, empty if invalid
// Whether `error`, from ImageVolume::list, says that there is no such folder
// (or a file has its name), as opposed to one that can't be read.
bool volume_folder_missing(const std::string& error);
std::string image_volume_path(const std::string& path);  // /games/... without the device
const ImageVolume* find_image_volume(const std::vector<MountedImageVolume>& volumes, const std::string& path);

// Which partition d2x's FAT module mounts for an emulated NAND on the USB
// drive (#487), for the volume that starts at block `lba`. Its FatFs
// reads a FAT volume in block 0 itself (a drive with no table: `index`
// -1, let it look), else one of the four entries of block 0's MBR table
// (`index` 0 to 3, the entry whose first block is `lba`). It knows no
// GPT and no logical partitions: false with the reason for those.
bool d2x_usb_partition(const std::uint8_t* block0, std::uint64_t lba, std::int32_t& index, std::string& why);

// What a drive's first 512-byte block says about it, before anything is
// mounted. A Wii U formats its own storage drive with no partition table
// and encrypts every block with the console's key, so its block 0 reads
// as random bytes; a drive nothing has formatted reads as zeros. Players
// on a Wii U often leave that drive plugged in while RiftWii runs, so it
// is recognised and left alone rather than reported as a broken drive.
enum class DriveBlock0 {
    Readable,  // 0x55AA at its end: a partition table, or a FAT32, exFAT or NTFS volume
    Wbfs,      // a drive a USB loader formatted as WBFS
    WiiU,      // random-looking bytes: most likely a Wii U's own (encrypted) drive
    Empty,     // all zeros: not formatted, or a format with nothing in block 0
    Unknown,
};
DriveBlock0 classify_drive_block0(const std::uint8_t* block0);

// A file of an ImageVolume as a ByteSource (the volume must outlive it).
class VolumeFileSource final : public ByteSource {
public:
    VolumeFileSource(const ImageVolume& volume, VolumeFile file) : volume_(volume), file_(std::move(file)) {}
    std::uint64_t size() const override { return file_.entry.size; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        return volume_.read(file_, offset, destination, length);
    }

private:
    const ImageVolume& volume_;
    VolumeFile file_;
};

}  // namespace riftwii

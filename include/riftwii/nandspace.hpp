// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>

namespace riftwii {

// What the Wii's memory has free, as IOS counts it: 16 KiB clusters, and
// entries for files and folders. ISFS_GetStats gives seven words.
constexpr std::uint32_t kNandClusterBytes = 16 * 1024;
struct NandSpace {
    std::uint32_t clusters = 0;
    std::uint32_t entries = 0;
};

// Free space from ISFS_GetStats' words (cluster size, free, used, bad and
// reserved clusters, free and used entries). False when they make no sense.
inline bool nand_space(const std::uint32_t (&words)[7], NandSpace& space) {
    if (words[0] != kNandClusterBytes || words[1] > 0x8000 || words[5] > 0x1800) return false;
    space = {words[1], words[5]};
    return true;
}

// The most a series of file copies needs at once, when each file is
// written whole beside the one it replaces and then takes its place.
class NandSpaceNeed {
public:
    void folder() { peak_entries_ = std::max(peak_entries_, ++entries_); }
    void file(std::uint64_t bytes) { add(bytes, false, 0); }
    void file_over(std::uint64_t bytes, std::uint64_t old_bytes) { add(bytes, true, old_bytes); }

    bool fits(const NandSpace& free, std::uint32_t spare_clusters, std::uint32_t spare_entries) const {
        return peak_clusters_ + spare_clusters <= free.clusters && peak_entries_ + spare_entries <= free.entries;
    }
    std::int64_t clusters() const { return peak_clusters_; }
    std::int64_t entries() const { return peak_entries_; }

private:
    static std::int64_t clusters_of(std::uint64_t bytes) {
        return static_cast<std::int64_t>((bytes + kNandClusterBytes - 1) / kNandClusterBytes);
    }
    void add(std::uint64_t bytes, bool over, std::uint64_t old_bytes) {
        clusters_ += clusters_of(bytes);
        ++entries_;
        peak_clusters_ = std::max(peak_clusters_, clusters_);
        peak_entries_ = std::max(peak_entries_, entries_);
        if (!over) return;
        clusters_ -= clusters_of(old_bytes);
        --entries_;
    }
    std::int64_t clusters_ = 0, peak_clusters_ = 0, entries_ = 0, peak_entries_ = 0;
};

}  // namespace riftwii

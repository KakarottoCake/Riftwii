// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

#include "riftwii/overlay.hpp"

namespace riftwii {

// Upper bound for a file the patch model composes: a disc file, an
// external, a patch range or the result. They are streamed through
// ReadOverlay and never held whole, so the limit is the formats' own: FST
// sizes and redirect entries are 32-bit, and a FAT32 file is at most
// 4 GiB - 1. (Other M Redux patches 270 MB movies.)
constexpr std::uint64_t kMaxPatchFileBytes = 0xFFFFFFFFULL;

// Why an open failed. Only NotFound may be turned into "an empty original"
// by create="true"; every other status must surface as an error so that an
// unreadable or oversized disc file is never silently replaced by zeros.
enum class OpenStatus {
    Ok,
    NotFound,   // the path does not exist
    IoError,    // exists but cannot be opened/read (permissions, device error)
    TooLarge,   // exceeds the source's size limit
    Invalid,    // malformed path or not a regular file
};

const char* to_string(OpenStatus status);

// In-memory byte source. Used for tests, for missing-disc "empty file"
// handling (create="true"), and as oracle data in the end-to-end test.
class MemorySource final : public ByteSource {
public:
    explicit MemorySource(std::vector<std::uint8_t> data);
    std::uint64_t size() const override;
    bool read(std::uint64_t offset, std::uint8_t* destination,
              std::size_t length) const override;

private:
    std::vector<std::uint8_t> data_;
};

// Bytes someone else holds, read where they are: for a program already in
// memory, too big to copy on the Wii. They must outlive it.
class MemoryView final : public ByteSource {
public:
    explicit MemoryView(const std::vector<std::uint8_t>& data) : data_(data) {}
    std::uint64_t size() const override { return data_.size(); }
    bool read(std::uint64_t offset, std::uint8_t* destination,
              std::size_t length) const override;

private:
    const std::vector<std::uint8_t>& data_;
};

// Infinite zero source used for explicit zero-fill extents. The read overlay
// only returns zeroes for regions past the original file; regions *inside*
// the original file fall back to original bytes unless covered by an extent,
// so padding (external smaller than length) needs a real zero extent.
class ZeroSource final : public ByteSource {
public:
    ZeroSource() = default;
    std::uint64_t size() const override;
    bool read(std::uint64_t offset, std::uint8_t* destination,
              std::size_t length) const override;
};

}  // namespace riftwii

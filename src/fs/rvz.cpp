// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/rvz.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/disc.hpp"
#include "riftwii/wiicrypt.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/byteorder.hpp"
#include "rvz_error.hpp"
#include "zstd.h"

namespace riftwii {
namespace {

constexpr std::uint32_t kSector = 0x8000;
constexpr std::uint32_t kSectorData = 0x7C00;
constexpr std::uint32_t kTwoMiB = 0x200000;
constexpr std::uint32_t kFileHead = 0x48;
constexpr std::uint32_t kDiscStruct = 0xDC;
constexpr std::uint32_t kPartEntry = 0x30;
constexpr std::uint32_t kRawEntry = 24;
constexpr std::uint32_t kRvzGroupEntry = 12;
// Most exceptions a list may hold when a group's size decoded is not
// recorded in its frame: Dolphin's own limit, enough for every hash and
// all padding in 2 MiB.
constexpr std::uint32_t kMaxExceptions = 52 * 64;
// Guards on what an image may ask for. A Wii disc is at most 8.5 GB, so a
// larger one is not a disc; chunks past 32 MiB are allowed by the format
// but no writer makes them, and they would cost a group buffer that size.
// A packed group (RVZ's junk-aware packing) is never much larger than the
// data it holds: a few size words and seeds per group.
constexpr std::uint64_t kMaxIsoSize = std::uint64_t(1) << 34;
constexpr std::uint32_t kMaxOpenChunk = 32u << 20;
constexpr std::uint32_t kZstdSlack = 4096;

bool digest_is(const std::uint8_t* data, std::size_t length, const std::uint8_t* expected) {
    const Sha1Digest d = sha1(data, length);
    return std::memcmp(d.data(), expected, d.size()) == 0;
}

std::string version_text(std::uint32_t v) {
    // AABBCCDD = A.BB, or A.BB.CC when CC is not zero.
    char buf[24];
    const unsigned a = v >> 24, b = (v >> 16) & 0xFF, c = (v >> 8) & 0xFF;
    if (c != 0) {
        std::snprintf(buf, sizeof buf, "%x.%02x.%02x", a, b, c);
    } else {
        std::snprintf(buf, sizeof buf, "%x.%02x", a, b);
    }
    return buf;
}

std::string size_text(std::uint64_t bytes) {
    char buf[32];
    if (bytes >= 1024 * 1024 && bytes % (1024 * 1024) == 0) {
        std::snprintf(buf, sizeof buf, "%llu MiB", static_cast<unsigned long long>(bytes / (1024 * 1024)));
    } else if (bytes % 1024 == 0) {
        std::snprintf(buf, sizeof buf, "%llu KiB", static_cast<unsigned long long>(bytes / 1024));
    } else {
        std::snprintf(buf, sizeof buf, "%llu bytes", static_cast<unsigned long long>(bytes));
    }
    return buf;
}

bool chunk_size_valid(std::uint32_t chunk, bool wia) {
    if (chunk == 0) return false;
    if (chunk >= kTwoMiB || wia) return chunk % kTwoMiB == 0;
    return chunk >= kSector && (chunk & (chunk - 1)) == 0;
}

// The checked resize for the group buffers. It does not tell an
// OutOfMemoryScope (checkedalloc.hpp): each caller turns a false into its
// own "out of memory for a group" error, and the gamecube plugin, which is
// built from this file, has a scope table of its own that nothing reads and
// no room for the 132 bytes it takes. One copy, not inlined at each call,
// for the same reason.
__attribute__((noinline)) bool resize_group_buffer(std::vector<std::uint8_t>& buffer, std::size_t size) {
    if (size > buffer.capacity() && (!within_checked_cap(size, 1) || !detail::fits_now(size))) return false;
    buffer.reserve(size);  // exactly what was checked, not the doubling resize() would take
    buffer.resize(size);
    return true;
}

}  // namespace

const char* to_string(RvzMethod method) {
    switch (method) {
    case RvzMethod::None: return "no compression";
    case RvzMethod::Purge: return "Purge";
    case RvzMethod::Bzip2: return "bzip2";
    case RvzMethod::Lzma: return "LZMA";
    case RvzMethod::Lzma2: return "LZMA2";
    case RvzMethod::Zstd: return "Zstandard";
    }
    return "an unknown method";
}

bool read_rvz_head(const ByteSource& file, RvzHead& out, std::string& error) {
    out = RvzHead{};
    std::uint8_t head[kFileHead];
    if (file.size() < kFileHead + kDiscStruct || !file.read(0, head, sizeof head)) {
        error = "too short to be an RVZ file";
        return false;
    }
    if (std::memcmp(head, "RVZ\x01", 4) == 0) {
        out.wia = false;
    } else if (std::memcmp(head, "WIA\x01", 4) == 0) {
        out.wia = true;
    } else {
        error = "not an RVZ file";
        return false;
    }
    if (!digest_is(head, 0x34, head + 0x34)) {
        error = "the file header is damaged (its SHA-1 does not match)";
        return false;
    }
    out.version = be32(head + 4);
    out.version_compatible = be32(head + 8);
    const std::uint32_t disc_bytes = be32(head + 0x0C);
    out.iso_size = be64(head + 0x24);
    out.file_size = be64(head + 0x2C);
    if (disc_bytes < kDiscStruct || disc_bytes > 0x1000 || kFileHead + disc_bytes > file.size()) {
        error = "the disc header has an impossible size";
        return false;
    }
    std::vector<std::uint8_t> disc(disc_bytes);
    if (!file.read(kFileHead, disc.data(), disc.size())) {
        error = "cannot read the disc header";
        return false;
    }
    if (!digest_is(disc.data(), disc.size(), head + 0x10)) {
        error = "the disc header is damaged (its SHA-1 does not match)";
        return false;
    }
    const std::uint8_t* d = disc.data();
    out.disc_type = be32(d);
    out.method = be32(d + 4);
    out.level = static_cast<std::int32_t>(be32(d + 8));
    out.chunk_size = be32(d + 0x0C);
    std::memcpy(out.disc_header.data(), d + 0x10, out.disc_header.size());
    const std::uint32_t part_count = be32(d + 0x90);
    const std::uint32_t part_bytes = be32(d + 0x94);
    const std::uint64_t part_offset = be64(d + 0x98);
    out.raw_count = be32(d + 0xB4);
    out.raw_table_offset = be64(d + 0xB8);
    out.raw_table_bytes = be32(d + 0xC0);
    out.group_count = be32(d + 0xC4);
    out.group_table_offset = be64(d + 0xC8);
    out.group_table_bytes = be32(d + 0xD0);
    if (part_count > 64 || (part_count != 0 && (part_bytes == 0 || part_bytes > 0x1000))) {
        error = "the partition table has an impossible size";
        return false;
    }
    if (part_count != 0) {
        std::vector<std::uint8_t> parts(std::size_t(part_count) * part_bytes);
        if (part_offset > file.size() || parts.size() > file.size() - part_offset ||
            !file.read(part_offset, parts.data(), parts.size())) {
            error = "cannot read the partition table";
            return false;
        }
        if (!digest_is(parts.data(), parts.size(), d + 0xA0)) {
            error = "the partition table is damaged (its SHA-1 does not match)";
            return false;
        }
        for (std::uint32_t i = 0; i < part_count; ++i) {
            // A shorter entry reads as if padded with zeroes.
            std::uint8_t e[kPartEntry] = {};
            std::memcpy(e, parts.data() + std::size_t(i) * part_bytes, std::min(part_bytes, kPartEntry));
            RvzPartition p;
            std::memcpy(p.title_key.data(), e, 16);
            for (int k = 0; k < 2; ++k) {
                const std::uint8_t* q = e + 16 + 16 * k;
                p.data[k] = RvzPartData{be32(q), be32(q + 4), be32(q + 8), be32(q + 12)};
            }
            out.partitions.push_back(p);
        }
    }
    return true;
}

RvzVerdict check_rvz(const RvzHead& head, std::uint64_t file_bytes) {
    RvzVerdict v;
    std::vector<std::string> refuse, risk;
    if (head.wia) {
        refuse.push_back("This is a WIA file. RiftWii plays RVZ files only: convert it in Dolphin to RVZ with Zstandard.");
    } else {
        if (head.version_compatible > kRvzVersion) {
            refuse.push_back("It uses RVZ " + version_text(head.version_compatible) + ", newer than the " +
                             version_text(kRvzVersion) + " RiftWii can read.");
        } else if (head.version < kRvzOldestVersion) {
            refuse.push_back("It was made before RVZ " + version_text(kRvzOldestVersion) +
                             " was finished: convert it again with a current Dolphin.");
        } else if (head.version > kRvzVersion) {
            risk.push_back("It was made by a newer Dolphin (RVZ " + version_text(head.version) +
                           "); RiftWii was tested with " + version_text(kRvzVersion) + ".");
        }
        const auto method = static_cast<RvzMethod>(head.method);
        if (method == RvzMethod::Bzip2 || method == RvzMethod::Lzma || method == RvzMethod::Lzma2) {
            refuse.push_back(std::string("It is compressed with ") + to_string(method) +
                             ", too slow to decompress on a Wii: convert it again with Zstandard.");
        } else if (method != RvzMethod::Zstd && method != RvzMethod::None) {
            refuse.push_back("It uses compression method " + std::to_string(head.method) + ", which RVZ does not define.");
        } else if (method == RvzMethod::Zstd && head.level > kRvzMaxZstdLevel) {
            risk.push_back("Zstandard level " + std::to_string(head.level) + " is above the highest level (" +
                           std::to_string(kRvzMaxZstdLevel) + "): it was made by a tool RiftWii was not tested with.");
        }
        if (!chunk_size_valid(head.chunk_size, false)) {
            refuse.push_back("Its chunk size (" + std::to_string(head.chunk_size) + " bytes) is not one RVZ allows.");
        } else if (head.chunk_size > kRvzMaxChunk) {
            refuse.push_back("Its " + size_text(head.chunk_size) + " chunks are too large to read during play (at most " +
                             size_text(kRvzMaxChunk) + "): convert it again with " + size_text(kRvzTestedChunk) + ".");
        } else if (head.chunk_size > kRvzTestedChunk) {
            risk.push_back("Its " + size_text(head.chunk_size) + " chunks are larger than the tested " +
                           size_text(kRvzTestedChunk) + ": loading may be slower and may stutter.");
        }
    }
    // A GameCube disc has no partitions: the whole disc is raw data, read
    // as it is (RvzDiscSource, and the GameCube blob in game).
    if (head.disc_type == 1) {
        if (!head.partitions.empty()) refuse.push_back("It is a GameCube disc that claims Wii partitions.");
    } else if (head.disc_type != 2) {
        refuse.push_back("It is not a Wii or GameCube disc (disc type " + std::to_string(head.disc_type) + ").");
    } else if (head.partitions.empty()) {
        refuse.push_back("It holds no Wii partitions.");
    }
    if (file_bytes < head.file_size) {
        refuse.push_back("The file is incomplete: " + std::to_string(file_bytes) + " of " +
                         std::to_string(head.file_size) + " bytes.");
    } else if (file_bytes > head.file_size) {
        refuse.push_back("The file is larger than its header says (" + std::to_string(file_bytes) + " bytes, not " +
                         std::to_string(head.file_size) + ").");
    }
    if (!refuse.empty()) {
        v.support = RvzSupport::Unsupported;
        v.reasons = refuse;
    } else if (!risk.empty()) {
        v.support = RvzSupport::AtOwnRisk;
        v.reasons = risk;
    }
    return v;
}

std::string describe_rvz(const RvzHead& head) {
    std::string s = head.wia ? "WIA " : "RVZ ";
    s += version_text(head.version) + ", ";
    const auto method = static_cast<RvzMethod>(head.method);
    s += to_string(method);
    if (method != RvzMethod::None) s += " level " + std::to_string(head.level);
    s += ", " + size_text(head.chunk_size) + " chunks";
    return s;
}

RvzImage::~RvzImage() {
    if (dctx_ != nullptr) ZSTD_freeDCtx(static_cast<ZSTD_DCtx*>(dctx_));
}

bool RvzImage::fail(std::string message) const {
    error_ = std::move(message);
    return false;
}

bool RvzImage::open(std::shared_ptr<const ByteSource> file, std::unique_ptr<RvzImage>& out, std::string& error) {
    std::unique_ptr<RvzImage> image(new RvzImage());
    RvzHead& head = image->head_;
    if (!read_rvz_head(*file, head, error)) return false;
    if (head.wia) {
        error = "WIA files are not read, only RVZ";
        return false;
    }
    const auto method = static_cast<RvzMethod>(head.method);
    if (method != RvzMethod::None && method != RvzMethod::Zstd) {
        error = std::string("cannot decompress ") + to_string(method);
        return false;
    }
    if (!chunk_size_valid(head.chunk_size, false) || head.chunk_size > kMaxOpenChunk) {
        error = "invalid chunk size " + std::to_string(head.chunk_size);
        return false;
    }
    if (head.iso_size == 0 || head.iso_size > kMaxIsoSize) {
        error = "the image claims an impossible disc size";
        return false;
    }
    image->file_ = std::move(file);
    if (method == RvzMethod::Zstd) {
        image->dctx_ = ZSTD_createDCtx();
        if (image->dctx_ == nullptr) {
            error = "out of memory for the Zstandard decoder";
            return false;
        }
    }
    const bool compressed = method == RvzMethod::Zstd;
    // Every group holds at most one chunk of the disc, for one raw entry or
    // one partition segment: twice the disc's chunks plus one per table
    // entry is more than any writer needs, and keeps a damaged count from
    // asking for hundreds of MB of table.
    const std::uint64_t max_groups =
        2 * (head.iso_size / head.chunk_size + 1) + head.raw_count + 2 * head.partitions.size();
    if (head.raw_count > 0x10000 || head.group_count > max_groups) {
        error = "the image's tables have impossible sizes";
        return false;
    }
    std::vector<std::uint8_t> table;
    if (!image->decode(head.raw_table_offset, head.raw_table_bytes, compressed, head.raw_count * kRawEntry, table) ||
        table.size() != std::size_t(head.raw_count) * kRawEntry) {
        error = "cannot read the raw data table: " + image->error_;
        return false;
    }
    for (std::uint32_t i = 0; i < head.raw_count; ++i) {
        const std::uint8_t* e = table.data() + std::size_t(i) * kRawEntry;
        const std::uint64_t offset = be64(e);
        const std::uint64_t size = be64(e + 8);
        Raw r;
        // The first entry starts at 0x80 but holds data from 0: offsets are
        // rounded down to a sector, keeping the end.
        r.start = offset - offset % kSector;
        r.end = offset + size;
        r.group_index = be32(e + 16);
        r.group_count = be32(e + 20);
        if (r.end < offset || r.end > head.iso_size || r.group_index > head.group_count ||
            r.group_count > head.group_count - r.group_index ||
            (r.end - r.start + head.chunk_size - 1) / head.chunk_size > r.group_count) {
            error = "raw data entry " + std::to_string(i) + " is out of range";
            return false;
        }
        if (!try_push_back(image->raw_, r)) {
            error = "not enough memory for the image's tables";
            return false;
        }
    }
    if (!image->decode(head.group_table_offset, head.group_table_bytes, compressed, head.group_count * kRvzGroupEntry,
                       table) ||
        table.size() != std::size_t(head.group_count) * kRvzGroupEntry) {
        error = "cannot read the group table: " + image->error_;
        return false;
    }
    // What a group can hold once decoded (load_group's bound: its body,
    // at most twice a chunk, and its hash exception lists), and so what it
    // can take in the file: a stored size past that (up to 2 GiB) was
    // allocated whole by decode.
    const std::uint32_t lists = head.chunk_size >= kTwoMiB ? head.chunk_size / kTwoMiB : 1;
    const std::uint64_t most_stored =
        2ull * head.chunk_size + std::uint64_t(lists) * (2 + 22 * kMaxExceptions) + kZstdSlack;
    if (!try_reserve(image->groups_, head.group_count)) {
        error = "not enough memory for the image's tables";
        return false;
    }
    for (std::uint32_t i = 0; i < head.group_count; ++i) {
        const std::uint8_t* e = table.data() + std::size_t(i) * kRvzGroupEntry;
        const Group g{be32(e), be32(e + 4), be32(e + 8)};
        if (g.packed > 2 * head.chunk_size || (g.size & 0x7FFFFFFFu) > most_stored) {
            error = "group " + std::to_string(i) + " claims an impossible size";
            return false;
        }
        image->groups_.push_back(g);
    }
    const std::uint32_t per_group = head.chunk_size / kSector;
    for (std::size_t p = 0; p < head.partitions.size(); ++p) {
        const RvzPartition& part = head.partitions[p];
        for (const RvzPartData& pd : part.data) {
            if (pd.sector_count == 0) continue;
            if (pd.first_sector < part.data[0].first_sector ||
                (std::uint64_t(pd.first_sector) + pd.sector_count) * kSector > head.iso_size ||
                pd.group_index > head.group_count || pd.group_count > head.group_count - pd.group_index ||
                (std::uint64_t(pd.sector_count) + per_group - 1) / per_group > pd.group_count) {
                error = "partition " + std::to_string(p) + "'s data is out of range";
                return false;
            }
        }
    }
    out = std::move(image);
    return true;
}

bool RvzImage::decode(std::uint64_t file_offset, std::uint32_t stored, bool compressed, std::uint32_t expected,
                      std::vector<std::uint8_t>& out) const {
    if (file_offset > file_->size() || stored > file_->size() - file_offset) {
        return fail("data at " + std::to_string(file_offset) + " runs past the end of the file");
    }
    // A damaged table can name up to the whole file: the sizes below are
    // checked so that is a failed read, not the end of RiftWii.
    if (!compressed) {
        if (!resize_group_buffer(out, stored)) return fail("out of memory for a group");
        if (stored != 0 && !file_->read(file_offset, out.data(), stored)) return fail("read error");
        return true;
    }
    if (!resize_group_buffer(stored_, stored)) return fail("out of memory for a group");
    if (stored != 0 && !file_->read(file_offset, stored_.data(), stored)) return fail("read error");
    std::size_t capacity = expected;
    const unsigned long long known = ZSTD_getFrameContentSize(stored_.data(), stored_.size());
    if (known == ZSTD_CONTENTSIZE_ERROR) return fail("not Zstandard data");
    if (known != ZSTD_CONTENTSIZE_UNKNOWN) {
        if (known > std::uint64_t(expected) + kZstdSlack) return fail("a group claims an impossible size");
        capacity = static_cast<std::size_t>(known);
    }
    if (!resize_group_buffer(out, capacity)) return fail("out of memory for a group");
    const std::size_t got =
        ZSTD_decompressDCtx(static_cast<ZSTD_DCtx*>(dctx_), out.data(), out.size(), stored_.data(), stored_.size());
    if (ZSTD_isError(got)) {
        return fail(rvz_zstd_error(ZSTD_getErrorCode(got), ZSTD_getErrorName(got)));
    }
    out.resize(got);
    return true;
}

bool RvzImage::load_group(std::uint32_t index, std::uint32_t payload, std::uint64_t data_offset,
                          std::uint32_t lists) const {
    // A group is decoded for one size, place and kind of read. The same
    // group asked for differently (a damaged table, or one naming it from
    // both a raw entry and a partition) is decoded again: reusing it would
    // copy past the end of the smaller decode.
    if (cached_ == index && cached_payload_ == payload && cached_offset_ == data_offset && cached_lists_ == lists) {
        return true;
    }
    cached_ = UINT32_MAX;
    if (index >= groups_.size()) return fail("group " + std::to_string(index) + " does not exist");
    const Group& g = groups_[index];
    const std::uint32_t stored = g.size & 0x7FFFFFFFu;
    if (!resize_group_buffer(cache_, payload)) return fail("out of memory for a group");
    if (stored == 0) {
        std::fill(cache_.begin(), cache_.end(), 0);
        remember(index, payload, data_offset, lists);
        return true;
    }
    const bool compressed = (g.size & 0x80000000u) != 0 && static_cast<RvzMethod>(head_.method) == RvzMethod::Zstd;
    const std::uint32_t body = g.packed != 0 ? g.packed : payload;
    const std::uint64_t expected64 = std::uint64_t(body) + std::uint64_t(lists) * (2 + 22 * kMaxExceptions);
    if (expected64 > 0xFFFFFFFFu) return fail("group " + std::to_string(index) + " claims an impossible size");
    const auto expected = static_cast<std::uint32_t>(expected64);
    if (!decode(std::uint64_t(g.offset4) * 4, stored, compressed, expected, unpacked_)) {
        return fail("group " + std::to_string(index) + ": " + error_);
    }
    const std::uint32_t have = static_cast<std::uint32_t>(unpacked_.size());
    std::uint32_t at = 0;
    if (lists != 0 && rtrvz_exception_bytes(unpacked_.data(), have, lists, !compressed, &at) != RTRVZ_OK) {
        return fail("group " + std::to_string(index) + ": its hash exceptions are cut short");
    }
    if (have - at < body) return fail("group " + std::to_string(index) + " holds less data than it should");
    if (g.packed != 0) {
        if (rtrvz_unpack(unpacked_.data() + at, g.packed, data_offset, 0, cache_.data(), payload, &junk_) !=
            RTRVZ_OK) {
            return fail("group " + std::to_string(index) + ": its packed data is damaged");
        }
    } else {
        std::memcpy(cache_.data(), unpacked_.data() + at, payload);
    }
    remember(index, payload, data_offset, lists);
    return true;
}

void RvzImage::remember(std::uint32_t index, std::uint32_t payload, std::uint64_t data_offset, std::uint32_t lists) const {
    cached_ = index;
    cached_payload_ = payload;
    cached_offset_ = data_offset;
    cached_lists_ = lists;
}

bool RvzImage::open_disc(std::shared_ptr<const ByteSource> disc, DiscFileMap map, const TitleKeyReader& title_key,
                         bool holes, std::unique_ptr<RvzImage>& out, std::string& error,
                         DiscKeyFailure* failure) {
    // Anything that returns false below is Other unless it says otherwise.
    DiscKeyFailure unused = DiscKeyFailure::None;
    DiscKeyFailure& kind = failure ? *failure : unused;
    kind = DiscKeyFailure::Other;
    constexpr std::uint32_t kWiiMagic = 0x5D1C9EA3;
    constexpr std::uint32_t kGameCubeMagic = 0xC2339F3D;
    constexpr std::uint64_t kSingleLayerBytes = 143432ull * kSector;  // as d2x sizes a disc
    std::unique_ptr<RvzImage> image(new RvzImage());
    RvzHead& head = image->head_;
    if (!disc || !map || !title_key) {
        error = "no disc to read";
        return false;
    }
    if (!disc->read(0, head.disc_header.data(), head.disc_header.size())) {
        error = "cannot read the disc header";
        return false;
    }
    if (be32(head.disc_header.data() + 0x1C) == kGameCubeMagic) {
        error = "it is a GameCube disc";
        return false;
    }
    if (be32(head.disc_header.data() + 0x18) != kWiiMagic) {
        error = "it is not a Wii disc";
        return false;
    }
    std::vector<PartitionEntry> table;
    if (!read_partition_table(*disc, table, error)) return false;
    PartitionEntry game;
    if (!find_game_partition(table, game)) {
        error = "the disc has no game partition";
        return false;
    }
    std::size_t game_index = SIZE_MAX;
    std::uint64_t data_end = 0;
    for (const PartitionEntry& entry : table) {
        PartitionHeader header;
        if (!read_partition_header(*disc, entry.offset, header, error)) return false;
        if (header.data_offset % kSector != 0 || header.data_size % kSector != 0 || header.data_size == 0 ||
            header.data_offset / kSector + header.data_size / kSector > UINT32_MAX) {
            error = "the partition at disc offset " + std::to_string(entry.offset) + " is not in whole clusters";
            return false;
        }
        RvzPartition part;
        std::vector<std::uint8_t> ticket(kTicketBytes);
        if (!disc->read(entry.offset, ticket.data(), ticket.size())) {
            error = "cannot read the ticket of the partition at disc offset " + std::to_string(entry.offset);
            return false;
        }
        const bool keyed = title_key(ticket, part.title_key.data());
        if (!keyed) {
            // An update partition whose key cannot be unwrapped is listed
            // for the stub; reading it fails (read_disc_partition) rather
            // than giving noise.
            if (entry.offset == game.offset) {
                error = "the game partition's title key could not be unwrapped";
                kind = DiscKeyFailure::NoKey;
                return false;
            }
            part.title_key.fill(0);
        }
        image->disc_keyed_.push_back(keyed);
        part.data[0].first_sector = static_cast<std::uint32_t>(header.data_offset / kSector);
        part.data[0].sector_count = static_cast<std::uint32_t>(header.data_size / kSector);
        if (entry.offset == game.offset) game_index = head.partitions.size();
        head.partitions.push_back(part);
        data_end = std::max(data_end, header.data_offset + header.data_size);
    }
    head.disc_type = 2;
    head.method = static_cast<std::uint32_t>(RvzMethod::None);
    head.chunk_size = kSector;
    // A disc whose data passes the first layer's end is dual-layer: the
    // size d2x is told, and games check reads just past a layer's end.
    head.iso_size = data_end > kSingleLayerBytes ? 2 * kSingleLayerBytes : kSingleLayerBytes;
    head.file_size = disc->size();
    image->disc_ = std::move(disc);
    image->disc_map_ = std::move(map);
    if (!holes) {
        // An ISO holds every cluster of every partition: one past the
        // file's end is an incomplete copy, which would otherwise play (or
        // install an update) with zeros where its data should be.
        for (const RvzPartition& part : head.partitions) {
            for (std::uint32_t c = 0; c < part.data[0].sector_count; ++c) {
                std::uint64_t file_offset = 0;
                const std::uint64_t at = (std::uint64_t(part.data[0].first_sector) + c) * kSector;
                if (!image->disc_map_(at, kSector, file_offset)) {
                    error = "the file ends before the disc's data does (the copy is not complete)";
                    return false;
                }
            }
        }
    }
    // A wrong common key (an emulator without the console's keys) decrypts
    // to noise: the game partition starts with its own copy of the disc
    // header, whose game ID must match.
    std::uint8_t id[6] = {};
    if (!image->read_partition(game_index, 0, id, sizeof(id))) {
        error = "cannot read the game partition: " + image->last_error();
        return false;
    }
    if (std::memcmp(id, head.disc_header.data(), sizeof(id)) != 0) {
        error = "the title key does not decrypt this game (its game ID does not match)";
        kind = DiscKeyFailure::WrongKey;
        return false;
    }
    out = std::move(image);
    error.clear();
    kind = DiscKeyFailure::None;
    return true;
}

bool RvzImage::read_disc_partition(std::size_t index, std::uint64_t offset, std::uint8_t* destination,
                                   std::size_t length) const {
    const RvzPartition& part = head_.partitions[index];
    const std::uint64_t data_start = std::uint64_t(part.data[0].first_sector) * kSector;
    if (index >= disc_keyed_.size() || !disc_keyed_[index]) {
        return fail("partition " + std::to_string(index) + "'s title key could not be unwrapped");
    }
    if (disc_cluster_.size() != kSector && !try_resize(disc_cluster_, kSector)) {
        return fail("not enough memory for a cluster");
    }
    while (length > 0) {
        const std::uint64_t cluster = offset / kSectorData;
        if (disc_cached_partition_ != index || disc_cached_cluster_ != cluster) {
            std::vector<std::uint8_t>& raw = disc_cluster_;
            disc_cached_partition_ = SIZE_MAX;
            std::uint64_t file_offset = 0;
            if (!disc_map_(data_start + cluster * kSector, kSector, file_offset)) {
                // A WBFS's dropped block: zeros, as the runtime serves it
                // (a zero table entry), not zeros decrypted into noise.
                std::fill(raw.begin(), raw.end(), std::uint8_t(0));
            } else if (!disc_->read(data_start + cluster * kSector, raw.data(), kSector)) {
                return fail("cannot read cluster " + std::to_string(cluster) + " of partition " + std::to_string(index));
            } else {
                // The data's IV is in the hash block, which is decrypted
                // after it: copied out first, as the data overwrites its place.
                std::uint8_t iv[16];
                std::memcpy(iv, raw.data() + 0x3D0, sizeof(iv));
                const Aes128 aes(part.title_key.data());
                aes.cbc_decrypt(iv, raw.data() + 0x400, raw.data(), kSectorData);
            }
            disc_cached_partition_ = index;
            disc_cached_cluster_ = cluster;
        }
        const auto within = static_cast<std::size_t>(offset - cluster * kSectorData);
        const std::size_t take = std::min<std::size_t>(length, kSectorData - within);
        std::memcpy(destination, disc_cluster_.data() + within, take);
        destination += take;
        offset += take;
        length -= take;
    }
    return true;
}

bool RvzImage::disc_runtime_table_for(std::size_t index, RvzRuntimeTable& out, std::string& error) const {
    const RvzPartition& part = head_.partitions[index];
    const std::uint32_t clusters = part.data[0].sector_count;
    // An update partition whose key could not be unwrapped stays in the
    // stub, but a table for it would have the runtime decrypt with zeros.
    if (index >= disc_keyed_.size() || !disc_keyed_[index]) {
        error = "partition " + std::to_string(index) + "'s title key could not be unwrapped";
        return false;
    }
    out.encrypted = true;
    out.title_key = part.title_key;
    out.group_kib = kSectorData / 1024;
    out.data_kib = clusters * (kSectorData / 1024);
    out.split_kib = out.data_kib;
    out.lists = 0;
    if (!try_reserve(out.entries, std::size_t(clusters) * 8)) {
        error = "not enough memory for the game's cluster table";
        return false;
    }
    for (std::uint32_t j = 0; j < clusters; ++j) {
        const std::uint64_t disc_offset = (std::uint64_t(part.data[0].first_sector) + j) * kSector;
        std::uint64_t file_offset = 0;
        std::uint32_t words[2] = {0, 0};
        // A cluster the file does not hold (a WBFS's dropped block) reads
        // as zeros, as the stored size 0 says.
        if (disc_map_(disc_offset, kSector, file_offset)) {
            if (file_offset % 512 != 0 || file_offset / 4 > UINT32_MAX) {
                error = "cluster " + std::to_string(j) + " lies where the runtime cannot read it";
                return false;
            }
            words[0] = static_cast<std::uint32_t>(file_offset / 4);
            words[1] = kSector | 0x20000000u;
            out.max_stored = kSector;
            out.max_encrypted = kSector;
            out.max_body = kSectorData;
        }
        for (std::uint32_t w : words) {
            for (int shift = 24; shift >= 0; shift -= 8) out.entries.push_back(static_cast<std::uint8_t>(w >> shift));
        }
        ++out.group_count;
    }
    out.first_groups = out.group_count;
    error.clear();
    return true;
}

bool RvzImage::read_raw(std::uint64_t disc_offset, std::uint8_t* destination, std::size_t length) const {
    // last_error() is about the latest read only: a failure a caller got
    // past must not explain a later, unrelated one.
    error_.clear();
    if (disc_) {
        // The file holds partition data encrypted: a raw read must stay
        // out of it, as an RVZ's must (a read ending where it starts is fine).
        for (const RvzPartition& part : head_.partitions) {
            const std::uint64_t start = std::uint64_t(part.data[0].first_sector) * kSector;
            const std::uint64_t end = start + std::uint64_t(part.data[0].sector_count) * kSector;
            if (disc_offset < end && disc_offset + length > start) {
                return fail("disc offset " + std::to_string(disc_offset) + " reaches into a partition's encrypted data");
            }
        }
        if (!disc_->read(disc_offset, destination, length)) {
            return fail("cannot read the disc at " + std::to_string(disc_offset));
        }
        return true;
    }
    while (length > 0) {
        const Raw* raw = nullptr;
        for (const Raw& r : raw_) {
            if (disc_offset >= r.start && disc_offset < r.end) {
                raw = &r;
                break;
            }
        }
        if (raw == nullptr) {
            for (std::size_t p = 0; p < head_.partitions.size(); ++p) {
                const std::uint64_t start = partition_data_disc_offset(p);
                const std::uint64_t end = start + partition_data_size(p) / kSectorData * kSector;
                if (disc_offset >= start && disc_offset < end) {
                    return fail("disc offset " + std::to_string(disc_offset) + " is inside partition " +
                                std::to_string(p) + "'s encrypted data");
                }
            }
            return fail("disc offset " + std::to_string(disc_offset) + " is not stored in the image");
        }
        const std::uint64_t j = (disc_offset - raw->start) / head_.chunk_size;
        const std::uint64_t group_start = raw->start + j * head_.chunk_size;
        const auto payload = static_cast<std::uint32_t>(std::min<std::uint64_t>(head_.chunk_size, raw->end - group_start));
        if (!load_group(raw->group_index + static_cast<std::uint32_t>(j), payload, group_start, 0)) return false;
        const auto within = static_cast<std::size_t>(disc_offset - group_start);
        const std::size_t take = std::min<std::size_t>(length, payload - within);
        std::memcpy(destination, cache_.data() + within, take);
        // The first 0x80 bytes of the disc live in the disc header struct.
        for (std::size_t i = 0; i < take && disc_offset + i < head_.disc_header.size(); ++i) {
            destination[i] = head_.disc_header[static_cast<std::size_t>(disc_offset + i)];
        }
        destination += take;
        disc_offset += take;
        length -= take;
    }
    return true;
}

bool RvzImage::runtime_table(std::size_t index, RvzRuntimeTable& out, std::string& error) const {
    out = RvzRuntimeTable{};
    if (index >= head_.partitions.size()) {
        error = "no partition " + std::to_string(index);
        return false;
    }
    if (disc_) return disc_runtime_table_for(index, out, error);
    const RvzPartition& part = head_.partitions[index];
    const std::uint32_t per_group = head_.chunk_size / kSector;
    const bool zstd = static_cast<RvzMethod>(head_.method) == RvzMethod::Zstd;
    if (per_group == 0 || part.data[0].sector_count == 0) {
        error = "partition " + std::to_string(index) + " holds no data";
        return false;
    }
    if (part.data[1].sector_count != 0 &&
        part.data[1].first_sector != part.data[0].first_sector + part.data[0].sector_count) {
        error = "partition " + std::to_string(index) + "'s data is stored in two separate pieces";
        return false;
    }
    out.group_kib = per_group * (kSectorData / 1024);
    out.split_kib = part.data[0].sector_count * (kSectorData / 1024);
    out.data_kib = static_cast<std::uint32_t>(partition_data_size(index) / 1024);
    out.lists = head_.chunk_size >= kTwoMiB ? head_.chunk_size / kTwoMiB : 1;
    for (std::size_t s = 0; s < 2; ++s) {
        const RvzPartData& pd = part.data[s];
        if (pd.sector_count == 0) continue;
        const std::uint32_t needed = (pd.sector_count + per_group - 1) / per_group;
        if (pd.group_count < needed || std::uint64_t(pd.group_index) + needed > groups_.size()) {
            error = "partition " + std::to_string(index) + " has fewer groups than its data needs";
            return false;
        }
        if (s == 0) out.first_groups = needed;
        for (std::uint32_t j = 0; j < needed; ++j) {
            const Group& g = groups_[pd.group_index + j];
            const std::uint32_t stored = g.size & 0x7FFFFFFFu;
            const std::uint32_t sectors = std::min<std::uint32_t>(per_group, pd.sector_count - j * per_group);
            const std::uint32_t body = g.packed != 0 ? g.packed : sectors * kSectorData;
            if (stored > 0x1FFFFFFFu || g.packed > 0x1FFFFFFFu) {
                error = "group " + std::to_string(pd.group_index + j) + " is too large";
                return false;
            }
            std::uint32_t word1 = stored;
            if (stored != 0 && zstd && (g.size & 0x80000000u) != 0) word1 |= 0x80000000u;
            if (stored != 0 && g.packed != 0) word1 |= 0x40000000u;
            const std::uint32_t words[2] = {g.offset4, word1};
            for (std::uint32_t w : words) {
                for (int shift = 24; shift >= 0; shift -= 8) out.entries.push_back(static_cast<std::uint8_t>(w >> shift));
            }
            out.max_stored = std::max(out.max_stored, stored);
            if (word1 & 0x80000000u) {
                out.max_compressed = std::max(out.max_compressed, stored);
            } else {
                out.max_raw = std::max(out.max_raw, stored);
            }
            if (stored != 0) out.max_body = std::max(out.max_body, body);
            ++out.group_count;
        }
    }
    error.clear();
    return true;
}

bool RvzImage::disc_runtime_table(RvzRuntimeTable& out, std::string& error) const {
    out = RvzRuntimeTable{};
    if (!head_.partitions.empty()) {
        error = "the image has partitions: its disc is not read as raw data";
        return false;
    }
    const bool zstd = static_cast<RvzMethod>(head_.method) == RvzMethod::Zstd;
    const std::uint64_t chunk = head_.chunk_size;
    const std::uint64_t chunks = (head_.iso_size + chunk - 1) / chunk;
    if (chunks > 0xFFFFFu) {
        error = "the disc has too many chunks";
        return false;
    }
    out.group_kib = static_cast<std::uint32_t>(chunk / 1024);
    out.data_kib = static_cast<std::uint32_t>(head_.iso_size / 1024);
    out.split_kib = out.data_kib;
    out.lists = 0;  // raw data carries no hash exceptions
    for (std::uint64_t j = 0; j < chunks; ++j) {
        const std::uint64_t start = j * chunk;
        const auto payload = static_cast<std::uint32_t>(std::min<std::uint64_t>(chunk, head_.iso_size - start));
        // The raw entry that holds this chunk as one whole group of its own.
        std::uint32_t group = UINT32_MAX;
        for (const Raw& r : raw_) {
            if (start < r.start || start >= r.end) continue;
            if ((start - r.start) % chunk != 0) break;
            // The runtime has no raw-entry bounds: mapping a shorter entry
            // would also expose bytes that read_raw refuses beyond its end.
            if (r.end - start < payload) break;
            group = r.group_index + static_cast<std::uint32_t>((start - r.start) / chunk);
            break;
        }
        if (group == UINT32_MAX || group >= groups_.size()) {
            error = "disc offset " + std::to_string(start) + " is not stored as a whole group";
            return false;
        }
        const Group& g = groups_[group];
        const std::uint32_t stored = g.size & 0x7FFFFFFFu;
        if (stored > 0x3FFFFFFFu || g.packed > 0x3FFFFFFFu) {
            error = "group " + std::to_string(group) + " is too large";
            return false;
        }
        std::uint32_t word1 = stored;
        if (stored != 0 && zstd && (g.size & 0x80000000u) != 0) word1 |= 0x80000000u;
        if (stored != 0 && g.packed != 0) word1 |= 0x40000000u;
        const std::uint32_t words[2] = {g.offset4, word1};
        for (std::uint32_t w : words) {
            for (int shift = 24; shift >= 0; shift -= 8) out.entries.push_back(static_cast<std::uint8_t>(w >> shift));
        }
        out.max_stored = std::max(out.max_stored, stored);
        if (word1 & 0x80000000u) {
            out.max_compressed = std::max(out.max_compressed, stored);
        } else {
            out.max_raw = std::max(out.max_raw, stored);
        }
        if (stored != 0) out.max_body = std::max(out.max_body, g.packed != 0 ? g.packed : payload);
        ++out.group_count;
    }
    out.first_groups = out.group_count;
    error.clear();
    return true;
}

bool RvzDiscSource::open(std::shared_ptr<const ByteSource> file, std::unique_ptr<RvzDiscSource>& out,
                         std::string& error) {
    std::unique_ptr<RvzImage> image;
    if (!RvzImage::open(std::move(file), image, error)) return false;
    if (!image->head().partitions.empty()) {
        error = "it is a Wii disc: its game is read from its partitions";
        return false;
    }
    out.reset(new RvzDiscSource(std::move(image)));
    return true;
}

RvzBufferSizes rvz_buffer_sizes(const RvzRuntimeTable& table, bool on_net) {
    const auto align = [](std::uint32_t n) { return (n + 31u) & ~31u; };
    constexpr std::uint32_t kRounding = 2 * 512;  // a fetch starts mid-sector and ends on a whole one
    RvzBufferSizes out;
    std::uint32_t group = table.max_raw != 0 ? table.max_raw + kRounding : 0;
    if (table.max_compressed != 0) {
        out.stored = align(table.max_compressed + kRounding);
        out.decoder = true;
        const std::uint32_t decoded = std::max(table.max_body, table.group_kib * 1024u) +
                                      table.lists * (2 + 22 * kRvzExceptionAllowance) + 64;
        group = std::max(group, decoded);
    }
    if (table.max_encrypted != 0) {
        // Whole clusters at sector-aligned offsets: no rounding.
        out.stored = std::max(out.stored, align(table.max_encrypted));
        // Two adjacent ISO/WBFS clusters share one network READ. Keep the
        // second encrypted cluster here until the game needs it, without
        // growing the decoded buffer or fetching unrequested clusters.
        if (on_net) out.stored = std::max(out.stored, std::uint32_t(0x10000));
        out.aes = true;
        group = std::max(group, table.max_body);
    }
    if (on_net && table.max_raw != 0) {
        // Speculation must preserve the decoded group if the connection
        // fails or the game seeks back. Raw RVZ groups need a separate
        // landing area too; keep it within one network READ.
        const std::uint32_t ahead = std::min(align(table.max_raw + kRounding), std::uint32_t(0x10000));
        out.stored = std::max(out.stored, ahead);
    }
    if (on_net && out.stored != 0) {
        out.stored_slot = out.stored;
        // Six independently replaceable ranges retain interleaved streams.
        // Large RVZ groups keep one slot rather than multiplying MiB buffers.
        if (out.stored_slot <= 0x10000u) out.stored *= 6u;
    }
    out.group = align(group);
    return out;
}

std::uint64_t RvzImage::partition_data_disc_offset(std::size_t index) const {
    if (index >= head_.partitions.size()) return 0;
    return std::uint64_t(head_.partitions[index].data[0].first_sector) * kSector;
}

std::uint64_t RvzImage::partition_data_size(std::size_t index) const {
    if (index >= head_.partitions.size()) return 0;
    const RvzPartition& part = head_.partitions[index];
    std::uint64_t end = 0;
    for (const RvzPartData& pd : part.data) {
        if (pd.sector_count == 0) continue;
        end = std::max<std::uint64_t>(
            end, (std::uint64_t(pd.first_sector - part.data[0].first_sector) + pd.sector_count) * kSectorData);
    }
    return end;
}

std::size_t RvzImage::partition_at(std::uint64_t disc_offset) const {
    for (std::size_t p = 0; p < head_.partitions.size(); ++p) {
        if (partition_data_disc_offset(p) == disc_offset && partition_data_size(p) != 0) return p;
    }
    return SIZE_MAX;
}

bool build_rvz_stub(const RvzImage& image, RvzStub& out, std::string& error) {
    out = RvzStub{};
    const RvzRawSource raw(image);
    std::vector<PartitionEntry> table;
    if (!read_partition_table(raw, table, error)) {
        error = "the RVZ's partition table: " + error;
        return false;
    }
    std::vector<RvzStubRange> ranges;
    ranges.push_back(RvzStubRange{0, 0, 0x50000});
    for (const PartitionEntry& entry : table) {
        PartitionHeader header;
        if (!read_partition_header(raw, entry.offset, header, error)) {
            error = "partition at 0x" + std::to_string(entry.offset) + ": " + error;
            return false;
        }
        // Every partition on the disc must be one the RVZ holds data for.
        if (image.partition_at(header.data_offset) == SIZE_MAX) {
            error = "the RVZ holds no data for the partition at disc offset " + std::to_string(entry.offset);
            return false;
        }
        const std::uint64_t length = header.data_offset - entry.offset;
        if (header.data_offset <= entry.offset || length > 0x100000 || entry.offset % 0x8000 != 0) {
            error = "the partition at disc offset " + std::to_string(entry.offset) + " has an impossible header size";
            return false;
        }
        ranges.push_back(RvzStubRange{entry.offset, 0, length});
    }
    std::sort(ranges.begin(), ranges.end(),
              [](const RvzStubRange& a, const RvzStubRange& b) { return a.disc_offset < b.disc_offset; });
    for (const RvzStubRange& r : ranges) {
        if (!out.ranges.empty()) {
            RvzStubRange& last = out.ranges.back();
            if (r.disc_offset < last.disc_offset + last.length) {
                error = "partition headers overlap on the disc";
                return false;
            }
            if (r.disc_offset == last.disc_offset + last.length) {
                last.length += r.length;
                continue;
            }
        }
        out.ranges.push_back(r);
    }
    std::uint64_t at = 0;
    for (RvzStubRange& r : out.ranges) {
        r.stub_offset = at;
        at += r.length;
    }
    if (!try_resize(out.bytes, static_cast<std::size_t>(at))) {
        error = "not enough memory for the disc's headers";
        return false;
    }
    for (const RvzStubRange& r : out.ranges) {
        if (!image.read_raw(r.disc_offset, out.bytes.data() + r.stub_offset, static_cast<std::size_t>(r.length))) {
            error = "cannot read the disc at " + std::to_string(r.disc_offset) + " from the RVZ: " + image.last_error();
            return false;
        }
    }
    return true;
}

bool RvzImage::read_partition(std::size_t index, std::uint64_t offset, std::uint8_t* destination,
                              std::size_t length) const {
    error_.clear();  // as read_raw: about this read only
    if (index >= head_.partitions.size()) return fail("no partition " + std::to_string(index));
    const std::uint64_t size = partition_data_size(index);
    if (offset > size || length > size - offset) {
        return fail("partition read at " + std::to_string(offset) + " runs past its end");
    }
    if (disc_) return read_disc_partition(index, offset, destination, length);
    const RvzPartition& part = head_.partitions[index];
    const std::uint32_t per_group = head_.chunk_size / kSector;
    const std::uint32_t lists = head_.chunk_size >= kTwoMiB ? head_.chunk_size / kTwoMiB : 1;
    while (length > 0) {
        const RvzPartData* pd = nullptr;
        std::uint64_t base = 0;
        for (const RvzPartData& candidate : part.data) {
            if (candidate.sector_count == 0) continue;
            const std::uint64_t start = std::uint64_t(candidate.first_sector - part.data[0].first_sector) * kSectorData;
            if (offset >= start && offset < start + std::uint64_t(candidate.sector_count) * kSectorData) {
                pd = &candidate;
                base = start;
                break;
            }
        }
        if (pd == nullptr) return fail("partition offset " + std::to_string(offset) + " is not stored in the image");
        const std::uint64_t group_bytes = std::uint64_t(per_group) * kSectorData;
        const std::uint64_t j = (offset - base) / group_bytes;
        const std::uint32_t sectors = std::min<std::uint32_t>(per_group, pd->sector_count - static_cast<std::uint32_t>(j) * per_group);
        const std::uint32_t payload = sectors * kSectorData;
        const std::uint64_t group_start = base + j * group_bytes;
        if (!load_group(pd->group_index + static_cast<std::uint32_t>(j), payload, group_start, lists)) return false;
        const auto within = static_cast<std::size_t>(offset - group_start);
        const std::size_t take = std::min<std::size_t>(length, payload - within);
        std::memcpy(destination, cache_.data() + within, take);
        destination += take;
        offset += take;
        length -= take;
    }
    return true;
}

}

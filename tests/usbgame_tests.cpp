// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/source.hpp"
#include "riftwii/usbgame.hpp"
#include "riftwii/apply.hpp"
#include "riftwii/patch.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <memory>
#include <string>

using namespace riftwii;

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto va_ = (a); const auto vb_ = (b); if (va_ != vb_) { std::cerr << "FAILED: " #a " == " #b " (" << va_ << " != " << vb_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {
constexpr std::size_t kWbfsBlock = 1u << 15;
constexpr std::size_t kDiscInfo = 512;
constexpr std::size_t kWlba = kDiscInfo + 0x100;

void be16(std::vector<std::uint8_t>& v, std::size_t at, std::uint16_t x) { v[at] = x >> 8; v[at + 1] = x; }
void be32(std::vector<std::uint8_t>& v, std::size_t at, std::uint32_t x) {
    v[at] = x >> 24; v[at + 1] = x >> 16; v[at + 2] = x >> 8; v[at + 3] = x;
}

UsbImagePiece piece(std::vector<std::uint8_t> bytes, std::uint64_t sector) {
    UsbImagePiece p;
    p.source = std::make_shared<MemorySource>(std::move(bytes));
    p.file.entry.size = static_cast<std::uint32_t>(p.source->size());
    p.file.fragments.push_back({sector, (p.source->size() + 511) / 512});
    return p;
}

UsbImage iso_image(bool contiguous = false) {
    std::vector<std::uint8_t> a(1024), b(1024);
    for (unsigned i = 0; i < a.size(); ++i) a[i] = static_cast<std::uint8_t>(i);
    for (unsigned i = 0; i < b.size(); ++i) b[i] = static_cast<std::uint8_t>(i + 7);
    UsbImage x; x.format = UsbImageFormat::Iso;
    x.pieces.push_back(piece(std::move(a), 100));
    x.pieces.push_back(piece(std::move(b), contiguous ? 102 : 200));
    return x;
}

UsbImage wbfs_image(bool active = true, std::uint16_t wlba = 20, bool split = true, bool truncate = false,
                    std::uint8_t shift = 15) {
    constexpr std::size_t kEntries = 143432u * 2;
    const std::size_t table_bytes = kEntries * 2;
    const std::size_t data = static_cast<std::size_t>(wlba) * kWbfsBlock;
    const std::size_t bytes = truncate ? 700 : std::max(kWlba + table_bytes, data + kWbfsBlock);
    std::vector<std::uint8_t> all(bytes);
    if (bytes >= 13) {
        std::memcpy(all.data(), "WBFS", 4); be32(all, 4, 2000); all[8] = 9; all[9] = shift; all[12] = active ? 1 : 0;
    }
    if (!truncate && bytes >= kWlba + table_bytes) {
        all[kDiscInfo] = 'R'; all[kDiscInfo + 1] = 'M'; all[kDiscInfo + 2] = 'C'; all[kDiscInfo + 3] = 'E';
        be32(all, kDiscInfo + 0x18, 0x5D1C9EA3); be16(all, kWlba, wlba);
        if (data + 512 <= all.size()) { all[data] = 0xAA; all[data + 511] = 0xBB; }
    }
    UsbImage x; x.format = UsbImageFormat::Wbfs;
    if (split && !truncate && data + 16 * 512 < all.size()) {
        const std::size_t cut = data + 16 * 512;
        std::vector<std::uint8_t> first(all.begin(), all.begin() + cut);
        std::vector<std::uint8_t> second(all.begin() + cut, all.end());
        x.pieces.push_back(piece(std::move(first), 1000));
        x.pieces.push_back(piece(std::move(second), 5000));
    } else x.pieces.push_back(piece(std::move(all), 1000));
    return x;
}

// A source with a huge reported size but only a small served prefix.
// Models multi-GB images without allocating them; reads outside the
// prefix fail, like an unmapped region would.
class BigSource final : public ByteSource {
public:
    BigSource(std::uint64_t size, std::vector<std::uint8_t> prefix)
        : size_(size), prefix_(std::move(prefix)) {}
    std::uint64_t size() const override { return size_; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        if (offset > size_ || static_cast<std::uint64_t>(length) > size_ - offset) return false;
        if (length == 0) return true;
        if (destination == nullptr) return false;
        if (offset + length > prefix_.size()) return false;
        std::memcpy(destination, prefix_.data() + static_cast<std::size_t>(offset), length);
        return true;
    }
private:
    std::uint64_t size_;
    std::vector<std::uint8_t> prefix_;
};

// A huge sparse file with byte ranges placed at explicit offsets. This lets
// the USB mapper prove second-layer reads without allocating an image-sized
// buffer.
class SparseSource final : public ByteSource {
public:
    struct Span { std::uint64_t offset; std::vector<std::uint8_t> bytes; };
    SparseSource(std::uint64_t size, std::vector<Span> spans) : size_(size), spans_(std::move(spans)) {}
    std::uint64_t size() const override { return size_; }
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        if (offset > size_ || static_cast<std::uint64_t>(length) > size_ - offset) return false;
        for (const Span& span : spans_) {
            if (offset < span.offset || static_cast<std::uint64_t>(length) > span.bytes.size() ||
                offset - span.offset > span.bytes.size() - length) continue;
            std::memcpy(destination, span.bytes.data() + static_cast<std::size_t>(offset - span.offset), length);
            return true;
        }
        return length == 0;
    }
private:
    std::uint64_t size_;
    std::vector<Span> spans_;
};

UsbImagePiece big_piece(std::uint64_t bytes, std::uint64_t sector, std::vector<std::uint8_t> prefix) {
    UsbImagePiece p;
    p.source = std::make_shared<BigSource>(bytes, std::move(prefix));
    p.file.entry.size = static_cast<std::uint32_t>(bytes);
    p.file.fragments.push_back({sector, bytes / 512});
    return p;
}

// ContentProvider serving the disc side from a USB image source and the
// SD side from memory. The disc path is cosmetic here: file-to-FST mapping
// is loader-side, while this proves plan output applies over a USB-mapped
// source through the same overlay machinery as disc images.
class UsbTestProvider final : public ContentProvider {
public:
    UsbTestProvider(std::vector<std::uint8_t> disc, std::map<std::string, std::vector<std::uint8_t>> ext)
        : disc_(std::move(disc)), ext_(std::move(ext)) {}
    OpenStatus open_disc(const std::string&, std::unique_ptr<ByteSource>& out, std::string& error) override {
        if (disc_.empty()) { error = "no disc"; return OpenStatus::NotFound; }
        out.reset(new MemorySource(disc_));
        return OpenStatus::Ok;
    }
    OpenStatus open_external(const std::string& p, std::unique_ptr<ByteSource>& out, std::string& error) override {
        auto it = ext_.find(p);
        if (it == ext_.end()) { error = "no such external"; return OpenStatus::NotFound; }
        out.reset(new MemorySource(it->second));
        return OpenStatus::Ok;
    }
private:
    std::vector<std::uint8_t> disc_;
    std::map<std::string, std::vector<std::uint8_t>> ext_;
};

void test_basic() {
    std::string error; D2xFragmentList list; std::vector<std::uint8_t> bytes;
    UsbImage iso = iso_image();
    EXPECT_TRUE(build_usb_fragments(iso, list, error));
    EXPECT_EQ(list.size, std::uint32_t(4));
    EXPECT_EQ(list.num, std::uint32_t(2));
    EXPECT_EQ(list.entries[0].sector, std::uint32_t(100));
    EXPECT_EQ(list.entries[1].offset, std::uint32_t(2));
    EXPECT_EQ(list.entries[1].sector, std::uint32_t(200));
    std::unique_ptr<UsbDiscSource> disc;
    EXPECT_TRUE(UsbDiscSource::open(iso, disc, error));
    std::uint8_t out[4] = {};
    EXPECT_TRUE(disc->read(1022, out, sizeof(out)) && out[0] == 254 && out[2] == 7);
    EXPECT_TRUE(build_usb_fragments(iso_image(true), list, error) && list.num == 1 && list.entries[0].count == 4);

    UsbImage wbfs = wbfs_image();
    EXPECT_TRUE(build_usb_fragments(wbfs, list, error));
    EXPECT_EQ(list.size, std::uint32_t(143432u * 64u));  // single layer: nothing past 4.7 GB
    EXPECT_EQ(list.num, std::uint32_t(2));
    EXPECT_EQ(list.entries[0].offset, std::uint32_t(0));
    EXPECT_EQ(list.entries[0].sector, std::uint32_t(2280));
    EXPECT_EQ(list.entries[0].count, std::uint32_t(16));
    EXPECT_EQ(list.entries[1].sector, std::uint32_t(5000));
    EXPECT_EQ(list.entries[1].count, std::uint32_t(48));
    EXPECT_TRUE(UsbDiscSource::open(wbfs, disc, error));
    EXPECT_TRUE(disc->read(0, out, 2) && out[0] == 0xAA && out[1] == 0);
    // A block the WBFS never stored reads as zeros, as on the disc; a read
    // from the stored block into it gets both.
    out[0] = 0x55;
    EXPECT_TRUE(disc->read(kWbfsBlock, out, 1) && out[0] == 0);
    {
        std::vector<std::uint8_t> span(4, 0x55);
        EXPECT_TRUE(disc->read(kWbfsBlock - 2, span.data(), span.size()));
        EXPECT_TRUE(span[2] == 0 && span[3] == 0);
    }
    EXPECT_FALSE(disc->read(disc->size(), out, 1));  // past the end

    EXPECT_FALSE(build_usb_fragments(wbfs_image(false), list, error));
    EXPECT_FALSE(build_usb_fragments(wbfs_image(true, 20, false, true), list, error));
    EXPECT_FALSE(build_usb_fragments(wbfs_image(true, 40), list, error));
    // A split .wbfs whose first piece ends 100 bytes into a block: d2x
    // cannot be pointed at that block, which reads 100 bytes from one piece
    // and the rest from the next. Refused, not mapped to the wrong sectors.
    {
        const UsbImage whole = wbfs_image(true, 20, false);
        std::vector<std::uint8_t> all(static_cast<std::size_t>(whole.pieces[0].source->size()));
        EXPECT_TRUE(whole.pieces[0].source->read(0, all.data(), all.size()));
        const std::size_t cut = 20 * kWbfsBlock + 100;
        UsbImage ragged; ragged.format = UsbImageFormat::Wbfs;
        ragged.pieces.push_back(piece(std::vector<std::uint8_t>(all.begin(), all.begin() + cut), 1000));
        ragged.pieces.push_back(piece(std::vector<std::uint8_t>(all.begin() + cut, all.end()), 5000));
        EXPECT_FALSE(build_usb_fragments(ragged, list, error));
        EXPECT_TRUE(error.find("not sector aligned") != std::string::npos);
    }
    EXPECT_FALSE(build_usb_fragments(wbfs_image(true, 20, false, false, 14), list, error));

    D2xFragmentList bad; bad.size = 4; bad.num = 2; bad.entries = {{0, 1, 3}, {2, 5, 1}};
    EXPECT_FALSE(bad.encode(bytes, error));
    bad.size = 4; bad.num = 1; bad.entries = {{0, 0xFFFFFFFFu, 2}};
    EXPECT_FALSE(bad.encode(bytes, error));

    UsbImage excessive; excessive.format = UsbImageFormat::Iso;
    for (std::uint32_t i = 0; i <= kD2xFragmentLimit; ++i) excessive.pieces.push_back(piece(std::vector<std::uint8_t>(512), i * 2));
    EXPECT_FALSE(build_usb_fragments(excessive, list, error));
}

void test_large_iso() {
    // Two 3 GiB pieces: far past the 256 MiB streaming cap, served by
    // FAT-sized fake sources. d2x reads bulk bytes itself; only the
    // mapping math and small header reads run here.
    constexpr std::uint64_t kThreeGiB = 3ull * 1024 * 1024 * 1024;
    std::vector<std::uint8_t> prefix(1024);
    for (std::size_t i = 0; i < prefix.size(); ++i) prefix[i] = static_cast<std::uint8_t>(i);
    UsbImage x; x.format = UsbImageFormat::Iso;
    x.pieces.push_back(big_piece(kThreeGiB, 100, prefix));
    const std::uint64_t second_local = 1024ull * 1024 * 1024 + 0x40;
    std::vector<std::uint8_t> second_bytes = {0xD1, 0xD2, 0xD3, 0xD4};
    UsbImagePiece second;
    second.source = std::make_shared<SparseSource>(kThreeGiB,
        std::vector<SparseSource::Span>{{second_local, second_bytes}});
    second.file.entry.size = static_cast<std::uint32_t>(kThreeGiB);
    second.file.fragments.push_back({9000000, kThreeGiB / 512});
    second.path = "usb:/games/dual.iso";
    x.pieces.push_back(std::move(second));
    std::string error; D2xFragmentList list;
    EXPECT_TRUE(build_usb_fragments(x, list, error));
    EXPECT_EQ(list.size, std::uint32_t(12582912));
    EXPECT_EQ(list.num, std::uint32_t(2));
    EXPECT_EQ(list.entries[0].offset, std::uint32_t(0));
    EXPECT_EQ(list.entries[0].sector, std::uint32_t(100));
    EXPECT_EQ(list.entries[0].count, std::uint32_t(6291456));
    EXPECT_EQ(list.entries[1].offset, std::uint32_t(6291456));
    EXPECT_EQ(list.entries[1].sector, std::uint32_t(9000000));
    EXPECT_EQ(list.entries[1].count, std::uint32_t(6291456));
    std::vector<std::uint8_t> bytes;
    EXPECT_TRUE(list.encode(bytes, error));
    EXPECT_EQ(bytes.size(), std::size_t(12 + 2 * 12));
    std::unique_ptr<UsbDiscSource> disc;
    EXPECT_TRUE(UsbDiscSource::open(x, disc, error));
    EXPECT_EQ(disc->size(), kThreeGiB * 2);
    std::uint8_t out[4] = {};
    EXPECT_TRUE(disc->read(0, out, sizeof(out)) && out[0] == 0 && out[3] == 3);
    EXPECT_TRUE(disc->read(kThreeGiB + second_local, out, sizeof(out)));
    EXPECT_EQ(out[0], std::uint8_t(0xD1));
    EXPECT_EQ(out[3], std::uint8_t(0xD4));
    EXPECT_FALSE(disc->read(kThreeGiB - 2, out, sizeof(out)));  // beyond the served prefix

    // UsbDiscSource uses the same d2x-sized logical sector field as the
    // fragment list; do not truncate a synthetic larger raw container.
    UsbImage oversized;
    oversized.format = UsbImageFormat::Iso;
    constexpr std::uint64_t kPieceBytes = 0xFFFFFE00ull;
    for (unsigned i = 0; i < 513; ++i) oversized.pieces.push_back(big_piece(kPieceBytes, i, {}));
    EXPECT_FALSE(UsbDiscSource::open(oversized, disc, error));
}

void test_large_wbfs() {
    // A 4 GiB container file with a valid header/table mapping one Wii
    // block, placed past the table like real images do. hd sectors and
    // WLBA targets exceed any 32-bit long file offsets on purpose.
    constexpr std::size_t kPrefixBytes = 2 * 1024 * 1024;
    constexpr std::uint64_t kBlockSector = 2048;  // container sector of Wii block 0
    std::vector<std::uint8_t> prefix(kPrefixBytes, 0);
    std::memcpy(prefix.data(), "WBFS", 4);
    auto put32 = [&](std::size_t at, std::uint32_t v) {
        prefix[at] = v >> 24; prefix[at + 1] = v >> 16; prefix[at + 2] = v >> 8; prefix[at + 3] = v;
    };
    put32(4, 16777216); prefix[8] = 9; prefix[9] = 15; prefix[12] = 1;
    prefix[kDiscInfo] = 'R'; prefix[kDiscInfo + 1] = 'M';
    prefix[kDiscInfo + 2] = 'C'; prefix[kDiscInfo + 3] = 'E';
    put32(kDiscInfo + 0x18, 0x5D1C9EA3);
    prefix[kWlba] = 0; prefix[kWlba + 1] = 32;  // block 0 lives at container sector 2048
    for (int i = 0; i < 64; ++i) prefix[kBlockSector * 512 + i] = static_cast<std::uint8_t>(0xA0 + i);
    UsbImage x; x.format = UsbImageFormat::Wbfs;
    UsbImagePiece p;
    p.source = std::make_shared<BigSource>(0xFFFFFFFFull, std::move(prefix));
    p.file.entry.size = 0xFFFFFFFFu;
    p.file.fragments.push_back({1000, 2000000});
    p.path = "usb:/wbfs/big.wbfs";
    x.pieces.push_back(std::move(p));
    std::string error; D2xFragmentList list;
    EXPECT_TRUE(build_usb_fragments(x, list, error));
    EXPECT_EQ(list.num, std::uint32_t(1));
    EXPECT_EQ(list.entries[0].offset, std::uint32_t(0));
    EXPECT_EQ(list.entries[0].sector, std::uint32_t(3048));
    EXPECT_EQ(list.entries[0].count, std::uint32_t(64));
    std::unique_ptr<UsbDiscSource> disc;
    EXPECT_TRUE(UsbDiscSource::open(x, disc, error));
    std::uint8_t out[4] = {};
    EXPECT_TRUE(disc->read(0, out, sizeof(out)));
    EXPECT_EQ(out[0], std::uint8_t(0xA0));
    EXPECT_EQ(out[3], std::uint8_t(0xA3));
}

void test_fragmented_wbfs_near_four_gib() {
    constexpr std::uint64_t block_sectors = 2048;
    constexpr std::uint64_t split_sector = (4ull << 30) / 512 - 64;
    constexpr std::uint64_t crossing_sector = 4095 * block_sectors;
    constexpr std::uint64_t second_sectors = 64 + block_sectors;
    std::vector<std::uint8_t> header(32 * 1024, 0);
    std::memcpy(header.data(), "WBFS", 4);
    be32(header, 4, static_cast<std::uint32_t>(split_sector + second_sectors));
    header[8] = 9;
    header[9] = 20;
    header[12] = 1;
    be32(header, kDiscInfo + 0x18, 0x5D1C9EA3);
    be16(header, kWlba, 4095);
    be16(header, kWlba + 2, 1);
    be16(header, kWlba + 6, 4096);

    UsbImage image;
    image.format = UsbImageFormat::Wbfs;
    UsbImagePiece first = big_piece(split_sector * 512, 1000, std::move(header));
    first.file.fragments = {{1000, block_sectors},
                            {10000, crossing_sector + 1 - block_sectors},
                            {10000000, split_sector - crossing_sector - 1}};
    image.pieces.push_back(std::move(first));
    UsbImagePiece second = big_piece(second_sectors * 512, 20000000, {});
    second.file.fragments = {{20000000, 65}, {30000000, block_sectors - 1}};
    image.pieces.push_back(std::move(second));

    const D2xFragment expected[] = {
        // Block zero starts one sector before a FAT break and ends in .wbf1.
        {0, 10000 + crossing_sector - block_sectors, 1},
        {1, 10000000, block_sectors - 65},
        {block_sectors - 64, 20000000, 64},
        {block_sectors, 10000, block_sectors},
        // Block two is a hole; block three starts inside the first .wbf1 run.
        {3 * block_sectors, 20000064, 1},
        {3 * block_sectors + 1, 30000000, block_sectors - 1},
    };
    std::string error;
    D2xFragmentList list;
    EXPECT_TRUE(build_usb_fragments(image, list, error));
    EXPECT_EQ(list.size, std::uint32_t(143432u * 64u));
    EXPECT_EQ(list.entries.size(), std::size(expected));
    for (std::size_t index = 0; index < std::min(list.entries.size(), std::size(expected)); ++index) {
        EXPECT_EQ(list.entries[index].offset, expected[index].offset);
        EXPECT_EQ(list.entries[index].sector, expected[index].sector);
        EXPECT_EQ(list.entries[index].count, expected[index].count);
    }
}

void test_dual_layer_split_wbfs() {
    // A two-piece .wbfs/.wbf1 container. Its one mapped Wii block is well
    // into the second layer and physically beyond 4 GiB of the split file.
    constexpr std::uint64_t kFirstBytes = 0xFFFFFE00ull;
    constexpr std::uint64_t kSecondBytes = 0x80000000ull;
    constexpr std::uint32_t kWbfsShift = 20;
    constexpr std::uint64_t kBlockBytes = std::uint64_t(1) << kWbfsShift;
    constexpr std::uint64_t kBlockSectors = kBlockBytes / 512;
    constexpr std::uint64_t kSecondLayerBlock = 6000;
    constexpr std::uint16_t kWlbaSecondLayer = 6000;
    constexpr std::uint64_t kContainerBytes = std::uint64_t(kWlbaSecondLayer) * kBlockBytes;
    constexpr std::uint64_t kSecondLocal = kContainerBytes - kFirstBytes;
    std::vector<std::uint8_t> prefix(2 * 1024 * 1024, 0);
    std::memcpy(prefix.data(), "WBFS", 4);
    be32(prefix, 4, 0xFFFFFFFFu);
    prefix[8] = 9;
    prefix[9] = kWbfsShift;
    prefix[12] = 1;
    prefix[kDiscInfo] = 'R'; prefix[kDiscInfo + 1] = 'M';
    prefix[kDiscInfo + 2] = 'C'; prefix[kDiscInfo + 3] = 'E';
    be32(prefix, kDiscInfo + 0x18, 0x5D1C9EA3);
    be16(prefix, kWlba + kSecondLayerBlock * 2, kWlbaSecondLayer);

    UsbImage image;
    image.format = UsbImageFormat::Wbfs;
    UsbImagePiece first;
    first.source = std::make_shared<BigSource>(kFirstBytes, std::move(prefix));
    first.file.entry.size = static_cast<std::uint32_t>(kFirstBytes);
    first.file.fragments.push_back({1000, kFirstBytes / 512});
    first.path = "usb:/wbfs/dual.wbfs";
    image.pieces.push_back(std::move(first));
    UsbImagePiece second;
    second.source = std::make_shared<SparseSource>(kSecondBytes,
        std::vector<SparseSource::Span>{{kSecondLocal + 7, {0xE1, 0xE2, 0xE3, 0xE4}}});
    second.file.entry.size = static_cast<std::uint32_t>(kSecondBytes);
    second.file.fragments.push_back({20000000, kSecondBytes / 512});
    second.path = "usb:/wbfs/dual.wbf1";
    image.pieces.push_back(std::move(second));

    std::string error;
    D2xFragmentList list;
    EXPECT_TRUE(build_usb_fragments(image, list, error));
    EXPECT_EQ(list.size, std::uint32_t(143432u * 2u * 64u));
    EXPECT_EQ(list.num, std::uint32_t(1));
    EXPECT_EQ(list.entries[0].offset, static_cast<std::uint32_t>(kSecondLayerBlock * kBlockSectors));
    EXPECT_EQ(list.entries[0].sector, static_cast<std::uint32_t>(20000000ull + kSecondLocal / 512));
    EXPECT_EQ(list.entries[0].count, static_cast<std::uint32_t>(kBlockSectors));

    std::unique_ptr<UsbDiscSource> disc;
    EXPECT_TRUE(UsbDiscSource::open(image, disc, error));
    std::uint8_t out[4] = {};
    EXPECT_TRUE(disc->read(kSecondLayerBlock * kBlockBytes + 7, out, sizeof(out)));
    EXPECT_EQ(out[0], std::uint8_t(0xE1));
    EXPECT_EQ(out[3], std::uint8_t(0xE4));
}

// A single-layer disc: d2x takes the list's size as the disc's, so it must
// end at the single-layer length (d2x DVD5_LENGTH) even though the WBFS
// block holding the disc's last sectors runs past it. Games read just past
// that end and expect an error, as from a real drive (Error #001 otherwise).
void test_single_layer_wbfs_size() {
    constexpr std::uint32_t kWbfsShift = 21;
    constexpr std::uint64_t kBlockBytes = std::uint64_t(1) << kWbfsShift;
    constexpr std::uint64_t kBlockSectors = kBlockBytes / 512;
    constexpr std::uint64_t kSingleLayerSectors = 143432ull * 64;
    constexpr std::uint64_t kLastBlock = kSingleLayerSectors / kBlockSectors;  // straddles the end
    std::vector<std::uint8_t> prefix(64 * 1024, 0);
    std::memcpy(prefix.data(), "WBFS", 4);
    be32(prefix, 4, 0xFFFFFFFFu);
    prefix[8] = 9;
    prefix[9] = kWbfsShift;
    prefix[12] = 1;
    prefix[kDiscInfo] = 'S'; prefix[kDiscInfo + 1] = 'B';
    prefix[kDiscInfo + 2] = '4'; prefix[kDiscInfo + 3] = 'E';
    be32(prefix, kDiscInfo + 0x18, 0x5D1C9EA3);
    be16(prefix, kWlba, 2);                  // disc block 0 -> WBFS block 2
    be16(prefix, kWlba + kLastBlock * 2, 1);  // the straddling block -> WBFS block 1

    UsbImage image;
    image.format = UsbImageFormat::Wbfs;
    UsbImagePiece only;
    only.source = std::make_shared<BigSource>(3 * kBlockBytes, std::move(prefix));
    only.file.entry.size = static_cast<std::uint32_t>(3 * kBlockBytes);
    only.file.fragments.push_back({1000, 3 * kBlockBytes / 512});
    only.path = "usb:/wbfs/SB4E01.wbfs";
    image.pieces.push_back(std::move(only));

    std::string error;
    D2xFragmentList list;
    EXPECT_TRUE(build_usb_fragments(image, list, error));
    EXPECT_EQ(list.size, static_cast<std::uint32_t>(kSingleLayerSectors));
    EXPECT_EQ(list.num, std::uint32_t(2));
    EXPECT_EQ(list.entries[1].offset, static_cast<std::uint32_t>(kLastBlock * kBlockSectors));
    EXPECT_EQ(list.entries[1].sector, static_cast<std::uint32_t>(1000 + kBlockSectors));
    EXPECT_EQ(list.entries[1].count, static_cast<std::uint32_t>(kSingleLayerSectors - kLastBlock * kBlockSectors));
    // The game's check read (word 0x460A0000) and d2x's layer probe (word
    // 0x47000000) both lie past the list.
    EXPECT_TRUE(0x460A0000ull * 4 / 512 >= list.size);
    EXPECT_TRUE(0x47000000ull * 4 / 512 >= list.size);
}

void test_collect_split_pieces() {
    std::string error; std::vector<std::string> out;
    EXPECT_TRUE(collect_split_pieces("usb:/wbfs", "game.iso", {"game.iso"}, UsbImageFormat::Iso, out, error));
    EXPECT_EQ(out.size(), std::size_t(1));
    std::vector<std::string> siblings = {"RMCE01.wbfs", "other.wbfs", "RMCE01.wbf1", "RMCE01.wbf2"};
    EXPECT_TRUE(collect_split_pieces("usb:/wbfs", "RMCE01.wbfs", siblings, UsbImageFormat::Wbfs, out, error));
    EXPECT_EQ(out.size(), std::size_t(3));
    EXPECT_EQ(out[1], std::string("usb:/wbfs/RMCE01.wbf1"));
    EXPECT_EQ(out[2], std::string("usb:/wbfs/RMCE01.wbf2"));
    // The collector deliberately receives a source-neutral directory.  The
    // SD catalog uses the identical split-image rule and mapper.
    EXPECT_TRUE(collect_split_pieces("sd:/wbfs", "RMCE01.wbfs", siblings, UsbImageFormat::Wbfs, out, error));
    EXPECT_EQ(out[1], std::string("sd:/wbfs/RMCE01.wbf1"));
    std::vector<std::string> gap = {"RMCE01.wbfs", "RMCE01.wbf1", "RMCE01.wbf3"};
    EXPECT_FALSE(collect_split_pieces("usb:/wbfs", "RMCE01.wbfs", gap, UsbImageFormat::Wbfs, out, error));
    EXPECT_FALSE(error.empty());
    std::vector<std::string> mixed = {"RMCE01.WBFS", "rmce01.WBF1"};
    EXPECT_TRUE(collect_split_pieces("usb:/wbfs", "RMCE01.WBFS", mixed, UsbImageFormat::Wbfs, out, error));
    EXPECT_EQ(out.size(), std::size_t(2));
    EXPECT_EQ(out[1], std::string("usb:/wbfs/RMCE01.wbf1"));  // same FAT file as rmce01.WBF1
    std::vector<std::string> unrelated = {"OTHER.wbf5", "notes.txt"};
    EXPECT_TRUE(collect_split_pieces("usb:/wbfs", "RMCE01.wbfs", unrelated, UsbImageFormat::Wbfs, out, error));
    EXPECT_EQ(out.size(), std::size_t(1));
    EXPECT_FALSE(collect_split_pieces("", "x.wbfs", siblings, UsbImageFormat::Wbfs, out, error));
}

void test_cios_readiness() {
    CiosSlotState none[] = {{249, false}, {250, false}, {251, false}};
    EXPECT_TRUE(cios_readiness(none, 3) == CiosReadiness::Missing);
    CiosSlotState one[] = {{249, false}, {250, true}, {251, false}};
    EXPECT_TRUE(cios_readiness(one, 3) == CiosReadiness::Present);
    CiosSlotState all[] = {{249, true}, {250, true}, {251, true}};
    EXPECT_TRUE(cios_readiness(all, 3) == CiosReadiness::Present);
    // The scans add every other slot holding a d2x a launch would try
    // (readiness_slots, usbcatalog.cpp): d2x only in 252 is not "no cIOS".
    CiosSlotState unusual[] = {{249, false}, {250, false}, {251, false}, {252, true}};
    EXPECT_TRUE(cios_readiness(unusual, 4) == CiosReadiness::Present);
    EXPECT_TRUE(cios_readiness(nullptr, 0) == CiosReadiness::Unknown);
    EXPECT_TRUE(cios_readiness(nullptr, 3) == CiosReadiness::Unknown);
    EXPECT_TRUE(cios_readiness(none, 0) == CiosReadiness::Unknown);
    EXPECT_TRUE(cios_revision_is_stub(65280));
    EXPECT_FALSE(cios_revision_is_stub(65535));  // guided d2x installs stamp this whatever the version
    EXPECT_FALSE(cios_revision_is_stub(21011));  // d2x v11 beta1
    EXPECT_FALSE(cios_revision_is_stub(21010));  // d2x v10 beta52
    EXPECT_FALSE(cios_revision_is_stub(21008));  // d2x v8 final
    EXPECT_FALSE(cios_revision_is_stub(5662));   // stock IOS56 revision
}

void test_ciso_detection() {
    EXPECT_TRUE(is_ciso_image_name("game.ciso"));
    EXPECT_TRUE(is_ciso_image_name("Luigi's Mansion [GLME01].CISO"));
    EXPECT_TRUE(is_ciso_image_name("x.CiSo"));
    EXPECT_FALSE(is_ciso_image_name("._game.ciso"));  // a Mac's AppleDouble file, not an image
    EXPECT_FALSE(is_ciso_image_name(".ciso"));
    EXPECT_FALSE(is_ciso_image_name("game.iso"));
    EXPECT_FALSE(is_ciso_image_name("game.rvz"));
    EXPECT_FALSE(is_ciso_image_name("game.ciso.txt"));
    EXPECT_FALSE(is_ciso_image_name(""));

    CisoFinds none;
    EXPECT_TRUE(ciso_popup_body(none, "help", "and {1} more").empty());
    EXPECT_TRUE(ciso_log_line(none).empty());

    CisoFinds one;
    one.note("sd:/games/Test [GXXE01]/game.ciso");
    EXPECT_EQ(ciso_popup_body(one, "Convert it.", "and {1} more"),
              std::string("Convert it.\n\nsd:/games/Test [GXXE01]/game.ciso"));
    EXPECT_EQ(ciso_log_line(one),
              std::string("Home: CISO DETECTED: sd:/games/Test [GXXE01]/game.ciso (RiftWii plays .iso, .gcm and "
                          ".rvz; convert it with Dolphin)"));

    // A file two scans reach (a game folder inside another) counts once.
    CisoFinds twice;
    twice.note("sd:/Wii Games/x/a.ciso");
    twice.note("sd:/Wii Games/x/a.ciso");
    EXPECT_EQ(twice.total, static_cast<std::size_t>(1));
    EXPECT_EQ(twice.paths.size(), static_cast<std::size_t>(1));
    // FAT ignores case: the same file spelled two ways is one.
    twice.note("sd:/wii games/X/A.ciso");
    EXPECT_EQ(twice.total, static_cast<std::size_t>(1));
    // A merge keeps it once too, and a later note of a merged path doesn't
    // count it again.
    CisoFinds other;
    other.note("sd:/Wii Games/x/a.ciso");
    other.note("usb:/b.ciso");
    twice.merge(other);
    EXPECT_EQ(twice.total, static_cast<std::size_t>(2));
    twice.note("usb:/B.ciso");
    EXPECT_EQ(twice.total, static_cast<std::size_t>(2));

    // Past kSeenKept paths every find is counted, and nothing more is kept.
    CisoFinds flood;
    for (std::size_t i = 0; i < CisoFinds::kSeenKept + 10; ++i) flood.note("sd:/x/" + std::to_string(i) + ".ciso");
    EXPECT_EQ(flood.total, CisoFinds::kSeenKept + 10);
    EXPECT_EQ(flood.seen.size(), CisoFinds::kSeenKept);
    // A merge of one that ran past its names counts the rest as found once,
    // and keeps no more than kSeenKept names.
    CisoFinds into;
    into.note("usb:/z.ciso");
    into.merge(flood);
    EXPECT_EQ(into.total, CisoFinds::kSeenKept + 11);
    EXPECT_EQ(into.seen.size(), CisoFinds::kSeenKept);
    CisoFinds fresh;
    fresh.merge(flood);
    EXPECT_EQ(fresh.total, flood.total);
    EXPECT_EQ(fresh.seen.size(), CisoFinds::kSeenKept);

    // Two spellings of one file on FAT are one path (the scan lists a game
    // two folders reach once, by this).
    EXPECT_EQ(path_fold_case("sd:/WBFS/A [RMCE01]/RMCE01.wbfs"), path_fold_case("sd:/wbfs/a [rmce01]/rmce01.wbfs"));
    EXPECT_TRUE(scan_reaches_path("sd:/Wii Games", "sd:/wii games/X/a.iso", true));
    EXPECT_TRUE(scan_reaches_path("sd:/Wii Games/", "sd:/Wii Games/a.iso", false));
    EXPECT_FALSE(scan_reaches_path("sd:/Wii Games", "sd:/Wii Games/X/a.iso", false));
    // Only one level down, as the scan reads.
    EXPECT_FALSE(scan_reaches_path("sd:/Wii Games", "sd:/Wii Games/X/Y/a.iso", true));
    EXPECT_FALSE(scan_reaches_path("sd:/Wii Games", "sd:/Wii Games2/a.iso", true));
    EXPECT_FALSE(scan_reaches_path("sd:/Wii Games", "usb:/Wii Games/a.iso", true));

    // Many: only the first few paths are kept, the count goes on.
    CisoFinds many;
    for (int i = 0; i < 10; ++i) many.note("sd:/games/g" + std::to_string(i) + ".ciso");
    EXPECT_EQ(many.total, static_cast<std::size_t>(10));
    EXPECT_EQ(many.paths.size(), CisoFinds::kPathsKept);
    EXPECT_EQ(ciso_popup_body(many, "Help.", "y {1} más"), std::string("Help.\n\nsd:/games/g0.ciso y 9 más"));
    EXPECT_TRUE(ciso_log_line(many).find("sd:/games/g0.ciso and 9 more (") != std::string::npos);

    // The SD card's finds and the USB drive's, said together: the first
    // paths in order, every one counted.
    CisoFinds sd;
    sd.note("sd:/games/a/a.ciso");
    CisoFinds usb;
    for (int i = 0; i < 5; ++i) usb.note("usb:/games/u" + std::to_string(i) + "/game.ciso");
    sd.merge(usb);
    EXPECT_EQ(sd.total, static_cast<std::size_t>(6));
    EXPECT_EQ(sd.paths.size(), CisoFinds::kPathsKept);
    EXPECT_EQ(sd.paths[0], std::string("sd:/games/a/a.ciso"));
    EXPECT_EQ(sd.paths[1], std::string("usb:/games/u0/game.ciso"));
    CisoFinds only_usb;
    only_usb.merge(usb);
    EXPECT_EQ(ciso_log_line(only_usb).find("Home: CISO DETECTED: usb:/games/u0/game.ciso and 4 more ("),
              static_cast<std::size_t>(0));
}

void test_d2x_usb_capacity() {
    EXPECT_FALSE(d2x_usb_capacity_available(0, 512));
    EXPECT_TRUE(d2x_usb_capacity_available(1, 512));
    EXPECT_TRUE(d2x_usb_capacity_available(1000000, 512));
    EXPECT_TRUE(d2x_usb_capacity_available(INT32_MAX, 512));
    EXPECT_TRUE(d2x_usb_capacity_available(INT32_MIN, 512));
    EXPECT_TRUE(d2x_usb_capacity_available(INT32_MIN + 1, 512));
    EXPECT_TRUE(d2x_usb_capacity_available(-0x100001, 512));

    // READ CAPACITY's all-ones value is not an IOS error when it also
    // supplies a usable sector size. No capacity bound can be inferred.
    EXPECT_TRUE(d2x_usb_capacity_available(-1, 512));
    EXPECT_TRUE(d2x_usb_capacity_available(-1, 2048));
    EXPECT_FALSE(d2x_usb_capacity_available(-1, 4096));
    EXPECT_FALSE(d2x_usb_capacity_available(-1, 32 * 1024));
    EXPECT_FALSE(d2x_usb_capacity_available(-1, 0));
    EXPECT_FALSE(d2x_usb_capacity_available(-1, 256));
    EXPECT_FALSE(d2x_usb_capacity_available(-1, 513));
    EXPECT_FALSE(d2x_usb_capacity_available(-1, 64 * 1024));

    // d2x on bases 57 to 59 before the drive is ready: the failed request's
    // 1, and no sector size.
    EXPECT_FALSE(d2x_usb_capacity_available(1, 0));
    EXPECT_FALSE(d2x_usb_capacity_available(1000000, 0));
    EXPECT_EQ(d2x_usb_start_problem(0, 1, 0), std::string("d2x sees no USB drive in this port"));
    EXPECT_EQ(d2x_usb_start_problem(0, -22, 0), std::string("the USB drive did not start through d2x (0, -22)"));
    EXPECT_EQ(d2x_usb_start_problem(-100, 1, 0), std::string("the USB drive did not start through d2x (-100, 1)"));
    // Beside a port whose drive is still starting, an empty port doesn't hide
    // that, and a failed request keeps its number.
    EXPECT_EQ(d2x_usb_start_problem(-100, 1, 0, true), std::string("d2x sees no USB drive in this port"));
    EXPECT_EQ(d2x_usb_start_problem(0, -22, 0, true), std::string("the USB drive did not start through d2x (0, -22)"));
    EXPECT_EQ(d2x_usb_start_problem(-5, 1, 0, true), std::string("the USB drive did not start through d2x (-5, 1)"));

    for (const std::int32_t error : {-2, -4, -6, -12, -22, -1017, -0x100000}) {
        EXPECT_FALSE(d2x_usb_capacity_available(error, 512));
    }
}

// A Wii U's d2x often sees one rear port only: the launch must stop with
// a reason instead of starting a game d2x cannot read.
void test_d2x_usb_checks() {
    EXPECT_EQ(d2x_sector_size_problem(0, "GameCube games"), std::string("d2x sees no USB drive in this port"));
    EXPECT_EQ(d2x_sector_size_problem(4096, "GameCube games"),
              std::string("the USB drive has 4096-byte sectors; GameCube games need 512"));
    EXPECT_EQ(d2x_sector_size_problem(2048, nullptr), std::string("the USB drive has 2048-byte sectors"));

    std::uint8_t sector[512] = {};
    std::memcpy(sector, "RMGE01", 6);
    EXPECT_TRUE(d2x_first_sector_is_game(sector, 512, 0, "RMGE01"));
    EXPECT_FALSE(d2x_first_sector_is_game(sector, 512, 0, "SMNE01"));
    // Not judged: a fragment list that does not start at the disc's start,
    // a DVD drive's 2048-byte sectors, an ID that is not six characters.
    EXPECT_TRUE(d2x_first_sector_is_game(sector, 512, 8, "SMNE01"));
    EXPECT_TRUE(d2x_first_sector_is_game(sector, 2048, 0, "SMNE01"));
    EXPECT_TRUE(d2x_first_sector_is_game(sector, 512, 0, ""));

    const std::string unreadable = d2x_usb_unreadable_error("d2x sees no USB drive in this port");
    EXPECT_TRUE(unreadable.find("d2x can't read the USB drive in this port (d2x sees no USB drive") == 0);
    EXPECT_TRUE(unreadable.find("other USB port") != std::string::npos);
    EXPECT_TRUE(d2x_usb_unreadable_error("").find("port. Try") != std::string::npos);

    // A call d2x never answered (a tester's Wii U froze in the first one).
    EXPECT_EQ(d2x_usb_stuck_log_line("open", 10),
              std::string("d2x did not answer the drive's open in 10 s; the drive is stuck in d2x"));
    EXPECT_TRUE(d2x_usb_unreadable_error(kD2xStuckReason)
                    .find("d2x can't read the USB drive in this port (d2x stopped answering). Try") == 0);

    EXPECT_EQ(d2x_usb_slots_summary({{249, "E"}, {250, "E"}, {251, "E"}}, ""),
              std::string("E (tried with IOS249, IOS250, IOS251)"));
    EXPECT_EQ(d2x_usb_slots_summary({{250, "E"}}, "IOS slot 249: no ticket"),
              std::string("E (tried with IOS250); also: IOS slot 249: no ticket"));
    // Each slot keeps its own reason, grouped in the order first seen.
    EXPECT_EQ(d2x_usb_slots_summary({{249, "unreadable"}, {250, "other drive"}, {251, "unreadable"}}, ""),
              std::string("unreadable (tried with IOS249, IOS251); other drive (tried with IOS250)"));
    EXPECT_EQ(d2x_usb_slots_summary({}, "only this"), std::string("only this"));
}

void test_gc_container_by_magic() {
    const std::uint8_t ciso[] = {'C', 'I', 'S', 'O', 0, 0, 0x20, 0};
    const std::uint8_t gcz[] = {0x01, 0xC0, 0x0B, 0xB1, 0, 0, 0, 0};
    const std::uint8_t wia[] = {'W', 'I', 'A', 0x01, 0, 0, 0, 0};
    const std::uint8_t rvz[] = {'R', 'V', 'Z', 0x01, 0, 0, 0, 0};
    const std::uint8_t plain[] = {'G', 'A', 'L', 'E', '0', '1', 0, 0};
    EXPECT_TRUE(gc_container_by_magic(ciso, sizeof ciso) == GcContainer::Ciso);
    EXPECT_TRUE(gc_container_by_magic(gcz, sizeof gcz) == GcContainer::Gcz);
    EXPECT_TRUE(gc_container_by_magic(wia, sizeof wia) == GcContainer::Wia);
    EXPECT_TRUE(gc_container_by_magic(rvz, sizeof rvz) == GcContainer::Rvz);
    EXPECT_TRUE(gc_container_by_magic(plain, sizeof plain) == GcContainer::None);
    EXPECT_TRUE(gc_container_by_magic(ciso, 3) == GcContainer::None);
    EXPECT_TRUE(gc_container_by_magic(nullptr, 8) == GcContainer::None);

    // Each says what it is and what to do; CISO is never played.
    EXPECT_TRUE(gc_container_skip_reason(GcContainer::None).empty());
    EXPECT_TRUE(gc_container_skip_reason(GcContainer::Ciso).find("CISO image named like an ISO") != std::string::npos);
    EXPECT_TRUE(gc_container_skip_reason(GcContainer::Ciso).find("does not play CISO") != std::string::npos);
    EXPECT_TRUE(gc_container_skip_reason(GcContainer::Gcz).find("Convert File") != std::string::npos);
    EXPECT_TRUE(gc_container_skip_reason(GcContainer::Wia).find("WIA image") != std::string::npos);
    EXPECT_TRUE(gc_container_skip_reason(GcContainer::Rvz).find(".rvz") != std::string::npos);
}

// A two-disc game's folder (issue #173, Splinter Cell Double Agent): disc 2
// goes with disc 1, in either order the folder lists them; alone, or beside
// another game's first disc, it is listed itself.
void test_gc_second_disc_of() {
    std::vector<int> first = gc_second_disc_of({{"GWYE41", 0}, {"GWYE41", 1}});
    EXPECT_EQ(first[0], -1);
    EXPECT_EQ(first[1], 0);
    first = gc_second_disc_of({{"GWYE41", 1}, {"GWYE41", 0}});
    EXPECT_EQ(first[0], 1);
    EXPECT_EQ(first[1], -1);
    first = gc_second_disc_of({{"GWYE41", 1}});
    EXPECT_EQ(first[0], -1);
    first = gc_second_disc_of({{"GALE01", 0}, {"GWYE41", 1}});
    EXPECT_EQ(first[1], -1);
    EXPECT_TRUE(gc_second_disc_of({}).empty());
}

// The disc a two-disc game changes to (runtime/gc/gc_disc.h): the same ID's
// disc 2 in the folder, whatever its place; another ID's disc 2 never, and
// said; none for a game started from its second disc.
void test_gc_disc_change_partner() {
    std::vector<std::size_t> other;
    EXPECT_EQ(gc_disc_change_partner({{"GBIE08", 0}, {"GBIE08", 1}}, 0, &other), 1);
    EXPECT_TRUE(other.empty());
    EXPECT_EQ(gc_disc_change_partner({{"GBIE08", 1}, {"GALE01", 0}, {"GBIE08", 0}}, 2, &other), 0);
    EXPECT_EQ(gc_disc_change_partner({{"GBIE08", 0}, {"GBIP08", 1}}, 0, &other), -1);
    EXPECT_EQ(other.size(), 1u);
    EXPECT_EQ(other[0], 1u);
    EXPECT_EQ(gc_disc_change_partner({{"GBIE08", 1}, {"GBIE08", 0}}, 0), -1);
    EXPECT_EQ(gc_disc_change_partner({{"GBIE08", 0}}, 0), -1);
    EXPECT_EQ(gc_disc_change_partner({{"GBIE08", 0}, {"GBIE08", 1}}, 5), -1);
    // Two copies of disc 2 (an ISO and an RVZ): the first.
    EXPECT_EQ(gc_disc_change_partner({{"GBIE08", 0}, {"GBIE08", 1}, {"GBIE08", 1}}, 0), 1);
}

void test_catalog_folder_rules() {
    // The same rule is used for SD and USB, loose images and the files
    // one level down in Title [ID]/. WBFS split pieces are not games.
    for (UsbImageFormat folder : {UsbImageFormat::Iso, UsbImageFormat::Wbfs, UsbImageFormat::Rvz}) {
        UsbImageFormat format = UsbImageFormat::Wbfs;
        EXPECT_TRUE(catalog_image_format("Mario.RVZ", folder, format));
        EXPECT_TRUE(format == UsbImageFormat::Rvz);
        EXPECT_TRUE(catalog_image_format("RMGE01.rvz", folder, format));
        EXPECT_TRUE(format == UsbImageFormat::Rvz);
        EXPECT_TRUE(catalog_image_format("RMGE01.ISO", folder, format));
        EXPECT_TRUE(format == UsbImageFormat::Iso);
        EXPECT_EQ(catalog_image_format("RMGE01.wbfs", folder, format), folder != UsbImageFormat::Iso);
        EXPECT_FALSE(catalog_image_format("RMGE01.wbf1", folder, format));
        EXPECT_FALSE(catalog_image_format("._RMGE01.rvz", folder, format));
        EXPECT_FALSE(catalog_image_format("../RMGE01.rvz", folder, format));
        EXPECT_FALSE(catalog_image_format(".rvz", folder, format));
        EXPECT_FALSE(catalog_image_format("", folder, format));
    }
    for (const std::string name : {"Luigi.rvz", "Luigi.ISO", "game.iso", "game.rvz", "disc2.RVZ", "game.gcm"}) {
        EXPECT_TRUE(is_gc_image_name(name));
        std::string path;
        for (const std::string root : {"sd:/games", "sd:/wbfs", "usb:/games", "usb:/wbfs", "usb2:/games", "usb2:/wbfs"}) {
            EXPECT_TRUE(join_game_path(root, name, path));
            EXPECT_EQ(path, root + "/" + name);
            EXPECT_TRUE(join_game_path(root + "/Luigi [GLME01]", name, path));
        }
    }
    EXPECT_FALSE(is_gc_image_name("._game.rvz"));
    EXPECT_FALSE(is_gc_image_name("../game.iso"));
    EXPECT_FALSE(is_gc_image_name("game.wbfs"));
    EXPECT_FALSE(is_gc_image_name(""));
    std::string path;
    EXPECT_FALSE(join_game_path("sd:/games", "..", path));
    EXPECT_FALSE(join_game_path("sd:/games", "a/b.iso", path));
    EXPECT_FALSE(join_game_path("sd:/games", "a\\b.iso", path));
    EXPECT_FALSE(join_game_path("sd:/games", "usb:game.iso", path));
    EXPECT_FALSE(join_game_path("sd:/games", std::string("x\0.iso", 6), path));
    EXPECT_TRUE(join_game_path("sd:/games", std::string(230, 'a'), path));
    EXPECT_EQ(path.size(), std::size_t(240));
    EXPECT_FALSE(join_game_path("sd:/games", std::string(231, 'a'), path));
}

void test_gc_catalog_selection() {
    for (const std::string root : {"sd:/games", "sd:/wbfs", "usb:/games", "usb:/wbfs", "usb2:/games", "usb2:/wbfs"}) {
        std::vector<GcCatalogImage> images = {
            {root + "/Luigi.rvz", "GLME01", 0},
            {root + "/Luigi [GLME01]/game.iso", "GLME01", 0},
            {root + "/Luigi mod [GLME01]/game.rvz", "GLME01", 0},
            {root + "/Other.iso", "GMSE01", 0},
        };
        auto hidden = gc_catalog_hidden_by(images);
        EXPECT_EQ(hidden[0], 1);  // Prefer the folder copy; keep distinct mod folders.
        EXPECT_EQ(hidden[1], -1);
        EXPECT_EQ(hidden[2], -1);
        EXPECT_EQ(hidden[3], -1);
        std::reverse(images.begin(), images.end());
        hidden = gc_catalog_hidden_by(images);
        EXPECT_EQ(hidden[3], 1);  // Independent of directory listing order.
        EXPECT_EQ(hidden[0], -1);

        // One file two scans reach in two spellings (game_folders' "WBFS/Mario"
        // and the built-in "wbfs") is listed once.
        images = {{"sd:/wbfs/Mario/game.iso", "GXXE01", 0}, {"sd:/WBFS/Mario/game.iso", "GXXE01", 0}};
        EXPECT_TRUE(gc_catalog_hidden_by(images) == (std::vector<int>{-1, 0}));

        images = {{root + "/disc2.rvz", "GXXE01", 1}, {root + "/game.iso", "GXXE01", 0}};
        hidden = gc_catalog_hidden_by(images);
        EXPECT_EQ(hidden[0], 1);
        EXPECT_EQ(hidden[1], -1);
        images[1].id = "GYYE01";
        EXPECT_EQ(gc_catalog_hidden_by(images)[0], -1);
        images.pop_back();
        EXPECT_EQ(gc_catalog_hidden_by(images)[0], -1);  // Disc 2 alone remains listed.
        images = {{root + "/Pair [GXXE01]/disc2.iso", "GXXE01", 1},
                  {root + "/Pair [GXXE01]/game.rvz", "GXXE01", 0}};
        EXPECT_EQ(gc_catalog_hidden_by(images)[0], 1);
        images[1].path = root + "/Different folder/game.rvz";
        EXPECT_EQ(gc_catalog_hidden_by(images)[0], -1);  // Never pair across folders.

        // A folder containing only disc 1 must not replace a loose pair:
        // the game needs disc 2 in the same directory when it changes discs.
        images = {{root + "/game.iso", "GXXE01", 0},
                  {root + "/disc2.iso", "GXXE01", 1},
                  {root + "/Copy/game.iso", "GXXE01", 0}};
        hidden = gc_catalog_hidden_by(images);
        EXPECT_TRUE(hidden == (std::vector<int>{-1, 0, 0}));
        std::reverse(images.begin(), images.end());
        EXPECT_TRUE(gc_catalog_hidden_by(images) == (std::vector<int>{2, 2, -1}));
        std::reverse(images.begin(), images.end());

        // Once the folder has its own disc 2, prefer that complete copy.
        images.push_back({root + "/Copy/disc2.iso", "GXXE01", 1});
        EXPECT_TRUE(gc_catalog_hidden_by(images) == (std::vector<int>{2, 0, -1, 2}));
        std::reverse(images.begin(), images.end());
        EXPECT_TRUE(gc_catalog_hidden_by(images) == (std::vector<int>{1, -1, 0, 1}));

        // With no disc 2 in either place, the folder still takes priority.
        images = {{root + "/game.iso", "GXXE01", 0},
                  {root + "/Copy/game.iso", "GXXE01", 0}};
        EXPECT_TRUE(gc_catalog_hidden_by(images) == (std::vector<int>{1, -1}));
        std::reverse(images.begin(), images.end());
        EXPECT_TRUE(gc_catalog_hidden_by(images) == (std::vector<int>{-1, 0}));

        // A loose pair hidden by a complete folder copy must not also hide
        // another folder's incomplete copy: the two folder copies stay apart.
        images = {{root + "/game.iso", "GXXE01", 0},
                  {root + "/disc2.iso", "GXXE01", 1},
                  {root + "/A/game.iso", "GXXE01", 0},
                  {root + "/A/disc2.iso", "GXXE01", 1},
                  {root + "/B/game.iso", "GXXE01", 0}};
        EXPECT_TRUE(gc_catalog_hidden_by(images) == (std::vector<int>{2, 0, -1, 2, -1}));
    }
    const std::vector<GcCatalogImage> separate_devices = {
        {"sd:/games/Luigi.iso", "GLME01", 0}, {"usb:/games/Luigi/game.rvz", "GLME01", 0}
    };
    EXPECT_EQ(gc_catalog_hidden_by(separate_devices)[0], -1);
    const std::vector<GcCatalogImage> overlapping_roots = {
        {"sd:/games/Luigi/game.rvz", "GLME01", 0}, {"sd:/games/Luigi/game.rvz", "GLME01", 0}
    };
    EXPECT_EQ(gc_catalog_hidden_by(overlapping_roots)[0], -1);
    EXPECT_EQ(gc_catalog_hidden_by(overlapping_roots)[1], 0);
    EXPECT_TRUE(gc_catalog_hidden_by({}).empty());
}

void test_gc_catalog_selection_other_roots() {
    // A game folder in a top folder the scan found (game1) or in a
    // game_folders folder is a folder copy too: the loose copy yields.
    const std::vector<std::string> roots = {"usb:/game1", "usb:/iso/gc"};
    std::vector<GcCatalogImage> images = {
        {"usb:/games/Luigi.iso", "GLME01", 0},
        {"usb:/game1/Luigi [GLME01]/game.iso", "GLME01", 0},
    };
    EXPECT_TRUE(gc_catalog_hidden_by(images, roots) == (std::vector<int>{1, -1}));
    std::reverse(images.begin(), images.end());
    EXPECT_TRUE(gc_catalog_hidden_by(images, roots) == (std::vector<int>{-1, 0}));
    EXPECT_TRUE(gc_catalog_hidden_by(images) == (std::vector<int>{-1, -1}));  // Without the root, both stay.

    images = {{"usb:/wbfs/Luigi.rvz", "GLME01", 0}, {"usb:/iso/gc/Luigi/game.rvz", "GLME01", 0}};
    EXPECT_TRUE(gc_catalog_hidden_by(images, roots) == (std::vector<int>{1, -1}));

    // An image loose in the root itself is not a folder copy, a root only
    // matches whole folder names, and a root never reaches another device.
    images = {{"usb:/games/Luigi.iso", "GLME01", 0}, {"usb:/game1/Luigi.iso", "GLME01", 0}};
    EXPECT_TRUE(gc_catalog_hidden_by(images, roots) == (std::vector<int>{-1, -1}));
    images = {{"usb:/games/Luigi.iso", "GLME01", 0}, {"usb:/game10/Luigi/game.iso", "GLME01", 0}};
    EXPECT_TRUE(gc_catalog_hidden_by(images, roots) == (std::vector<int>{-1, -1}));
    images = {{"sd:/games/Luigi.iso", "GLME01", 0}, {"usb:/game1/Luigi/game.iso", "GLME01", 0}};
    EXPECT_TRUE(gc_catalog_hidden_by(images, roots) == (std::vector<int>{-1, -1}));

    // Two folder copies in different roots stay separate (they may be mods).
    images = {{"usb:/games/Luigi/game.iso", "GLME01", 0}, {"usb:/game1/Luigi/game.iso", "GLME01", 0}};
    EXPECT_TRUE(gc_catalog_hidden_by(images, roots) == (std::vector<int>{-1, -1}));

    // A loose pair keeps its place over a folder copy holding only disc 1.
    images = {{"usb:/games/game.iso", "GXXE01", 0},
              {"usb:/games/disc2.iso", "GXXE01", 1},
              {"usb:/game1/Copy/game.iso", "GXXE01", 0}};
    EXPECT_TRUE(gc_catalog_hidden_by(images, roots) == (std::vector<int>{-1, 0, 0}));
}

void test_gc_scan_preserves_wii_lazy_listing() {
    for (const std::string root : {"sd:/wbfs", "usb:/wbfs", "sd:/games", "usb:/games"}) {
        EXPECT_FALSE(gc_scan_should_open(root + "/Deca Sports [R2SE18]/R2SE18.rvz", false));
        EXPECT_FALSE(gc_scan_should_open(root + "/Galaxy [SB4E01]/SB4E01.iso", false));
        EXPECT_FALSE(gc_scan_should_open(root + "/RMGE01.iso", false));
        EXPECT_FALSE(gc_scan_should_open(root + "/Deca.rvz", true));
        EXPECT_FALSE(gc_scan_should_open(root + "/Wii.iso", true));
        EXPECT_TRUE(gc_scan_should_open(root + "/Unknown.rvz", false));
        EXPECT_TRUE(gc_scan_should_open(root + "/Luigi [GLME01]/game.rvz", false));
        EXPECT_TRUE(gc_scan_should_open(root + "/Luigi [GLME01]/game.iso", false));
        EXPECT_TRUE(gc_scan_should_open(root + "/GLME01.iso", false));
        EXPECT_TRUE(gc_scan_should_open(root + "/D43E01.gcm", false));
        EXPECT_TRUE(gc_scan_should_open(root + "/PXXE01.rvz", false));
        EXPECT_TRUE(gc_scan_should_open(root + "/UXXE01.iso", false));
        EXPECT_TRUE(gc_scan_should_open(root + "/Rubbish.iso", false));
    }
}

void test_gc_top_folder_probe() {
    // Nintendont's names for a game folder's images, in any case.
    EXPECT_TRUE(is_gc_game_folder_image_name("game.iso"));
    EXPECT_TRUE(is_gc_game_folder_image_name("GAME.GCM"));
    EXPECT_TRUE(is_gc_game_folder_image_name("game.rvz"));
    EXPECT_TRUE(is_gc_game_folder_image_name("disc2.iso"));
    EXPECT_FALSE(is_gc_game_folder_image_name("._game.iso"));
    EXPECT_FALSE(is_gc_game_folder_image_name("game.ciso"));
    EXPECT_FALSE(is_gc_game_folder_image_name("game.nkit.iso"));
    EXPECT_FALSE(is_gc_game_folder_image_name("ubuntu.iso"));
    EXPECT_FALSE(is_gc_game_folder_image_name("GALE01.iso"));
    EXPECT_FALSE(is_gc_game_folder_image_name(""));

    // A folder of games copied somewhere else is looked into; the folders
    // the scans already walk and those of homebrew and loaders are not.
    EXPECT_TRUE(gc_scan_probes_top_folder("game1"));
    EXPECT_TRUE(gc_scan_probes_top_folder("GameCube"));
    EXPECT_TRUE(gc_scan_probes_top_folder("games (old)"));
    EXPECT_FALSE(gc_scan_probes_top_folder("games"));
    EXPECT_FALSE(gc_scan_probes_top_folder("GAMES"));
    EXPECT_FALSE(gc_scan_probes_top_folder("wbfs"));
    EXPECT_FALSE(gc_scan_probes_top_folder("apps"));
    EXPECT_FALSE(gc_scan_probes_top_folder("wiiflow"));
    EXPECT_FALSE(gc_scan_probes_top_folder("riivolution"));
    EXPECT_FALSE(gc_scan_probes_top_folder(".Trashes"));
    EXPECT_FALSE(gc_scan_probes_top_folder("System Volume Information"));
    EXPECT_FALSE(gc_scan_probes_top_folder("a/b"));
    EXPECT_FALSE(gc_scan_probes_top_folder(""));
}

void test_gc_folder_skip_reason() {
    // Images RiftWii plays, hidden names, .ciso (reported on its own) and
    // files beside an image get no line.
    EXPECT_TRUE(gc_folder_skip_reason("game.iso").empty());
    EXPECT_TRUE(gc_folder_skip_reason("GAME.GCM").empty());
    EXPECT_TRUE(gc_folder_skip_reason("game.rvz").empty());
    EXPECT_TRUE(gc_folder_skip_reason("game.nkit.iso").empty());
    EXPECT_TRUE(gc_folder_skip_reason("._game.gcz").empty());
    EXPECT_TRUE(gc_folder_skip_reason("game.ciso").empty());
    EXPECT_TRUE(gc_folder_skip_reason("cover.PNG").empty());
    EXPECT_TRUE(gc_folder_skip_reason("readme.txt").empty());
    EXPECT_TRUE(gc_folder_skip_reason("").empty());

    // The formats players have, each with what to do.
    EXPECT_EQ(gc_folder_skip_reason("Simpsons.gcz").find("a Dolphin .gcz image"), static_cast<std::size_t>(0));
    EXPECT_EQ(gc_folder_skip_reason("game.nkit.gcz").find("an NKit image"), static_cast<std::size_t>(0));
    EXPECT_EQ(gc_folder_skip_reason("game.WIA").find("a .wia image"), static_cast<std::size_t>(0));
    EXPECT_EQ(gc_folder_skip_reason("game.7z").find("an archive"), static_cast<std::size_t>(0));
    EXPECT_TRUE(gc_folder_skip_reason("game.gcz").find("Convert File") != std::string::npos);
    EXPECT_EQ(gc_folder_skip_reason("game.dec"), std::string("not an image RiftWii plays (it plays .iso, .gcm and .rvz)"));
}

void test_plan_over_usb() {
    // XML -> plan -> replacement over a USB-mapped disc source, consumed
    // through the read overlay. File-to-FST mapping is loader-side; here
    // the planned file applies over the mapped bytes directly.
    const std::string xml =
        std::string("<wiidisc version=\"1\" root=\"/riivolution\">") +
        "<options><section name=\"Mods\">"
        "<option name=\"Mod\" default=\"1\">"
        "<choice name=\"On\"><patch id=\"p\"/></choice>"
        "</option></section></options>"
        "<patch id=\"p\"><file disc=\"/DATA/sys.bin\" external=\"mod.bin\""
        " offset=\"8\" length=\"16\" resize=\"false\" create=\"false\"/></patch>"
        "</wiidisc>";
    Package pkg; std::string err;
    EXPECT_TRUE(parse_package(xml, pkg, err));
    Plan plan; PlanOptions opts;
    EXPECT_TRUE(plan_package(pkg, DiscIdentity{"ABCDEF", 0, 0}, opts, plan, err));
    EXPECT_EQ(plan.files.size(), std::size_t(1));
    EXPECT_EQ(plan.files[0].external, std::string("/riivolution/mod.bin"));
    std::vector<std::uint8_t> orig(64);
    for (std::size_t i = 0; i < orig.size(); ++i) orig[i] = static_cast<std::uint8_t>(i);
    std::vector<std::uint8_t> mod(16, 0xA0);
    UsbTestProvider provider(orig, {{"/riivolution/mod.bin", mod}});
    std::unique_ptr<AppliedFile> applied;
    EXPECT_TRUE(build_replacement(plan.files[0], provider, applied, err));
    EXPECT_EQ(applied->size(), std::uint64_t(64));
    std::vector<std::uint8_t> got(64, 0);
    EXPECT_TRUE(applied->read(0, got.data(), got.size()));
    std::vector<std::uint8_t> want = orig;
    std::copy(mod.begin(), mod.end(), want.begin() + 8);
    EXPECT_TRUE(got == want);
}

// An RVZ game's stub: two ranges of one file placed on an otherwise empty
// disc, the file itself in two pieces on the device.
void test_sparse_fragments() {
    UsbImage stub;
    UsbImagePiece p;
    p.source = std::make_shared<MemorySource>(std::vector<std::uint8_t>(0x70000));
    p.file.entry.size = 0x70000;
    p.file.fragments.push_back({300, 0x100});   // file bytes 0 .. 0x20000
    p.file.fragments.push_back({9000, 0x280});  // 0x20000 .. 0x70000
    stub.pieces.push_back(p);
    const std::vector<DiscRange> ranges = {{0, 0, 0x50000}, {0xF800000, 0x50000, 0x20000}};
    D2xFragmentList list;
    std::string error;
    EXPECT_TRUE(build_sparse_fragments(stub, ranges, 0x118240000ull, list, error));
    EXPECT_EQ(list.size, 143432u * 64);
    EXPECT_EQ(list.entries.size(), std::size_t(3));
    if (list.entries.size() == 3) {
        EXPECT_EQ(list.entries[0].offset, 0u);
        EXPECT_EQ(list.entries[0].sector, 300u);
        EXPECT_EQ(list.entries[0].count, 0x100u);
        EXPECT_EQ(list.entries[1].offset, 0x100u);
        EXPECT_EQ(list.entries[1].sector, 9000u);
        EXPECT_EQ(list.entries[1].count, 0x180u);
        EXPECT_EQ(list.entries[2].offset, 0xF800000u / 512);
        EXPECT_EQ(list.entries[2].sector, 9000u + 0x180);
        EXPECT_EQ(list.entries[2].count, 0x100u);
    }
    std::vector<std::uint8_t> bytes;
    EXPECT_TRUE(list.encode(bytes, error));
    // A disc past one layer is sized as two.
    EXPECT_TRUE(build_sparse_fragments(stub, ranges, 0x118240000ull + 0x8000, list, error));
    EXPECT_EQ(list.size, 143432u * 128);
    EXPECT_FALSE(build_sparse_fragments(stub, {{0, 0, 0x100}}, 0x118240000ull, list, error));
    EXPECT_FALSE(build_sparse_fragments(stub, {{0, 0x60000, 0x20000}}, 0x118240000ull, list, error));
    EXPECT_FALSE(build_sparse_fragments(stub, {{0, 0, 0x20000}, {0x10000, 0x20000, 0x20000}}, 0x118240000ull, list, error));
    EXPECT_FALSE(build_sparse_fragments(stub, {{0x118240000ull, 0, 0x200}}, 0x118240000ull, list, error));
}

void test_unordered_sparse_fragments() {
    constexpr std::uint32_t sector_count = kD2xFragmentLimit + 1;
    UsbImage image;
    image.pieces.push_back(big_piece(std::uint64_t(sector_count) * 512, 1000, {}));

    // Even sectors followed by odd sectors exceed the limit in input order,
    // but form one contiguous fragment when mapped in disc order.
    std::vector<DiscRange> ranges;
    for (std::uint32_t parity = 0; parity < 2; ++parity) {
        for (std::uint32_t sector = parity; sector < sector_count; sector += 2) {
            const std::uint64_t offset = std::uint64_t(sector) * 512;
            ranges.push_back({offset, offset, 512});
        }
    }

    D2xFragmentList list;
    std::string error;
    EXPECT_TRUE(build_sparse_fragments(image, ranges, std::uint64_t(sector_count) * 512, list, error));
    EXPECT_TRUE(error.empty());
    EXPECT_EQ(list.num, 1u);
    EXPECT_EQ(list.entries.size(), std::size_t(1));
    if (list.entries.size() == 1) {
        EXPECT_EQ(list.entries[0].offset, 0u);
        EXPECT_EQ(list.entries[0].sector, 1000u);
        EXPECT_EQ(list.entries[0].count, sector_count);
    }
    EXPECT_EQ(ranges[1].disc_offset, std::uint64_t(1024));
    EXPECT_EQ(ranges[1].file_offset, std::uint64_t(1024));

    // Gaps in disc order prevent merging, so the same count must still fail.
    for (DiscRange& range : ranges) range.disc_offset *= 2;
    EXPECT_FALSE(build_sparse_fragments(image, ranges, std::uint64_t(sector_count) * 1024, list, error));
    EXPECT_EQ(error, std::string("USB image needs more than 20000 d2x fragments"));
}

// A Wii disc burned to a DVD in a USB DVD drive: one fragment in the
// drive's 2048-byte sectors, sized by where the last partition ends.
void test_raw_disc_fragments() {
    constexpr std::uint64_t kDual = 143432ull * 2 * 0x8000;
    constexpr std::uint64_t kSingle = 143432ull * 0x8000;
    constexpr std::uint64_t kPart = 0xF800000;
    const auto disc = [&](std::uint64_t data_size) {
        std::vector<std::uint8_t> table(0x28, 0);
        be32(table, 0x00, 1);                 // group 0: one partition
        be32(table, 0x04, (0x40000 + 0x20) >> 2);
        be32(table, 0x20, static_cast<std::uint32_t>(kPart >> 2));
        be32(table, 0x24, 0);                 // a game partition
        std::vector<std::uint8_t> header(0x2C0, 0);
        be32(header, 0x2A4, 0x208);           // TMD size
        be32(header, 0x2A8, 0x2C0 >> 2);
        be32(header, 0x2B8, 0x20000 >> 2);    // data offset
        be32(header, 0x2BC, static_cast<std::uint32_t>(data_size >> 2));
        return SparseSource(kDual, {{0x40000, table}, {kPart, header}});
    };
    std::string error;
    std::uint64_t end = 0;
    EXPECT_TRUE(disc_data_end(disc(0x100000000ull), end, error));
    EXPECT_EQ(end, kPart + 0x20000 + 0x100000000ull);
    D2xFragmentList list;
    EXPECT_TRUE(build_raw_disc_fragments(end, 2048, list, error));
    EXPECT_EQ(list.size, static_cast<std::uint32_t>(kSingle / 2048));
    EXPECT_EQ(list.num, 1u);
    EXPECT_EQ(list.entries[0].offset, 0u);
    EXPECT_EQ(list.entries[0].sector, 0u);
    EXPECT_EQ(list.entries[0].count, static_cast<std::uint32_t>((end + 2047) / 2048));
    std::vector<std::uint8_t> bytes;
    EXPECT_TRUE(list.encode(bytes, error));
    // Past one layer: sized as two.
    EXPECT_TRUE(disc_data_end(disc(0x200000000ull), end, error));
    EXPECT_TRUE(build_raw_disc_fragments(end, 2048, list, error));
    EXPECT_EQ(list.size, static_cast<std::uint32_t>(kDual / 2048));
    // A hard drive's sectors work the same way.
    EXPECT_TRUE(build_raw_disc_fragments(kSingle, 512, list, error));
    EXPECT_EQ(list.entries[0].count, static_cast<std::uint32_t>(kSingle / 512));
    EXPECT_EQ(list.size, static_cast<std::uint32_t>(kSingle / 512));
    EXPECT_FALSE(build_raw_disc_fragments(end, 3000, list, error));
    EXPECT_FALSE(build_raw_disc_fragments(0, 2048, list, error));
    EXPECT_FALSE(build_raw_disc_fragments(kDual + 1, 2048, list, error));
}

void test_channel_partition_layout() {
    std::vector<std::uint8_t> raw(512, 0);
    be32(raw, 0, 2);
    be32(raw, 4, 0x40020 / 4);
    be32(raw, 0x20, 0xf800000 / 4);
    be32(raw, 0x28, 0x1155d0000ull / 4);
    be32(raw, 0x2c, 2);
    std::array<std::uint8_t, 512> sector;
    std::copy(raw.begin(), raw.end(), sector.begin());
    const auto original = sector;
    bool changed = false;
    std::string error;
    EXPECT_TRUE(second_game_partition(sector, 0x230480000ull, changed, error));
    EXPECT_TRUE(changed);
    EXPECT_TRUE(std::equal(sector.begin() + 0x20, sector.begin() + 0x28, original.begin() + 0x28));
    EXPECT_TRUE(std::equal(sector.begin() + 0x28, sector.begin() + 0x30, original.begin() + 0x20));
    for (std::size_t i = 0; i < sector.size(); ++i)
        if (i < 0x20 || i >= 0x30) EXPECT_EQ(sector[i], original[i]);
    const auto corrected = sector;
    EXPECT_TRUE(second_game_partition(sector, 0x230480000ull, changed, error));
    EXPECT_FALSE(changed);
    EXPECT_TRUE(sector == corrected);

    // A game-only image gets a second alias to the real partition.
    sector = original;
    sector[3] = 1;
    std::fill(sector.begin() + 0x28, sector.end(), 0);
    EXPECT_TRUE(second_game_partition(sector, 0x230480000ull, changed, error));
    EXPECT_TRUE(changed);
    EXPECT_EQ(sector[3], 2);
    EXPECT_TRUE(std::equal(sector.begin() + 0x20, sector.begin() + 0x28, sector.begin() + 0x28));
    EXPECT_TRUE(second_game_partition(sector, 0x230480000ull, changed, error));
    EXPECT_FALSE(changed);

    sector = original;
    sector[3] = 61;
    EXPECT_FALSE(second_game_partition(sector, 0x230480000ull, changed, error));
    sector = original;
    sector[7] = 0;
    EXPECT_FALSE(second_game_partition(sector, 0x230480000ull, changed, error));
    sector = original;
    sector[11] = 1;
    EXPECT_FALSE(second_game_partition(sector, 0x230480000ull, changed, error));
    sector = original;
    EXPECT_FALSE(second_game_partition(sector, 0x100000, changed, error));

    // A game-only image whose scrubber left an old entry in the slot after
    // the count (here the dropped channel partition's) still gets the alias.
    sector = original;
    sector[3] = 1;
    EXPECT_TRUE(second_game_partition(sector, 0x230480000ull, changed, error));
    EXPECT_TRUE(changed);
    EXPECT_EQ(sector[3], 2);
    EXPECT_TRUE(std::equal(sector.begin() + 0x20, sector.begin() + 0x28, original.begin() + 0x20));
    EXPECT_TRUE(std::equal(sector.begin() + 0x28, sector.begin() + 0x30, original.begin() + 0x20));
    for (std::size_t i = 0x30; i < sector.size(); ++i) EXPECT_EQ(sector[i], original[i]);
    EXPECT_TRUE(second_game_partition(sector, 0x230480000ull, changed, error));
    EXPECT_FALSE(changed);

    // The same when the leftover is the dropped update partition's entry.
    sector = original;
    sector[3] = 1;
    const std::uint8_t update_entry[8] = {0x00, 0x01, 0x40, 0x00, 0x00, 0x00, 0x00, 0x01};  // 0x50000, type 1
    std::copy(update_entry, update_entry + 8, sector.begin() + 0x28);
    EXPECT_TRUE(second_game_partition(sector, 0x230480000ull, changed, error));
    EXPECT_TRUE(changed);
    EXPECT_EQ(sector[3], 2);
    EXPECT_TRUE(std::equal(sector.begin() + 0x20, sector.begin() + 0x28, sector.begin() + 0x28));

    // The same when the leftover is a copy of the game entry itself.
    sector = original;
    sector[3] = 1;
    std::copy(original.begin() + 0x20, original.begin() + 0x28, sector.begin() + 0x28);
    EXPECT_TRUE(second_game_partition(sector, 0x230480000ull, changed, error));
    EXPECT_TRUE(changed);
    EXPECT_EQ(sector[3], 2);
    EXPECT_TRUE(std::equal(sector.begin() + 0x20, sector.begin() + 0x28, sector.begin() + 0x28));
}

void test_replace_d2x_sector() {
    D2xFragmentList list;
    list.size = 1024;
    list.entries = {{0, 1000, 600}, {700, 5000, 100}};
    list.num = 2;
    std::string error;
    EXPECT_TRUE(replace_d2x_sector(list, 0x40000 / 512, 9000, error));
    std::vector<std::uint8_t> encoded;
    EXPECT_TRUE(list.encode(encoded, error));
    EXPECT_EQ(list.entries.size(), 4u);
    auto resolve = [&](std::uint32_t logical) {
        for (const auto& entry : list.entries)
            if (logical >= entry.offset && logical - entry.offset < entry.count)
                return entry.sector + logical - entry.offset;
        return 0u;
    };
    for (std::uint32_t i = 0; i < 1024; ++i) {
        const std::uint32_t expected = i == 512 ? 9000 : i < 600 ? 1000 + i :
                                       i >= 700 && i < 800 ? 5000 + i - 700 : 0;
        EXPECT_EQ(resolve(i), expected);
    }
    EXPECT_TRUE(replace_d2x_sector(list, 511, 8999, error));
    EXPECT_EQ(resolve(510), 1510u);
    EXPECT_EQ(resolve(511), 8999u);
    EXPECT_EQ(resolve(512), 9000u);
    EXPECT_TRUE(list.encode(encoded, error));
    EXPECT_TRUE(replace_d2x_sector(list, 650, 9100, error));
    EXPECT_EQ(resolve(649), 0u);
    EXPECT_EQ(resolve(650), 9100u);
    EXPECT_EQ(resolve(651), 0u);
    EXPECT_EQ(resolve(700), 5000u);
    EXPECT_TRUE(list.encode(encoded, error));
    EXPECT_FALSE(replace_d2x_sector(list, 1024, 1, error));
    EXPECT_TRUE(replace_d2x_sector(list, 0, 0xffffffffu, error));
    EXPECT_EQ(resolve(0), 0xffffffffu);
    EXPECT_EQ(resolve(1), 1001u);
    EXPECT_TRUE(list.encode(encoded, error));
    D2xFragmentList invalid = list;
    invalid.entries.push_back({512, 12, 1});
    invalid.num = static_cast<std::uint32_t>(invalid.entries.size());
    EXPECT_FALSE(replace_d2x_sector(invalid, 512, 9000, error));
}

}  // namespace

int main() {
    test_channel_partition_layout();
    test_replace_d2x_sector();
    test_raw_disc_fragments();
    test_sparse_fragments();
    test_unordered_sparse_fragments();
    test_basic();
    test_large_iso();
    test_large_wbfs();
    test_fragmented_wbfs_near_four_gib();
    test_dual_layer_split_wbfs();
    test_single_layer_wbfs_size();
    test_collect_split_pieces();
    test_cios_readiness();
    test_plan_over_usb();
    test_ciso_detection();
    test_gc_second_disc_of();
    test_gc_disc_change_partner();
    test_gc_top_folder_probe();
    test_gc_folder_skip_reason();
    test_catalog_folder_rules();
    test_gc_catalog_selection();
    test_gc_catalog_selection_other_roots();
    test_gc_scan_preserves_wii_lazy_listing();
    test_gc_container_by_magic();
    test_d2x_usb_capacity();
    test_d2x_usb_checks();
    if (g_failures == 0) std::cout << "usbgame tests passed\n";
    else std::cerr << g_failures << " TEST CHECKS FAILED\n";
    return g_failures == 0 ? 0 : 1;
}

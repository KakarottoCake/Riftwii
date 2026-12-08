// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// RVZ reading and the guards on what RiftWii will play. The images in
// tests/fixtures/rvz are made by tools/rvz/make_test_disc.py from a disc
// built from scratch; manifest.txt holds the SHA-1 of every 0x8000 bytes a
// reader must return.
#include "riftwii/hook.hpp"
#include "riftwii/redirect.hpp"
#include "riftwii/rvz.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/smbsign.hpp"
#include "riftwii/source.hpp"
#include "riftwii/wiicrypt.hpp"
#include "rt_hook.h"
#include "rtsign.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#if defined(_WIN32) || defined(__CYGWIN__)
#include <windows.h>
#elif defined(__linux__)
#include <sys/mman.h>
#endif

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

std::string g_dir;

std::vector<std::uint8_t> load(const std::string& name) {
    std::ifstream f(g_dir + "/rvz/" + name, std::ios::binary);
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::shared_ptr<const ByteSource> source(std::vector<std::uint8_t> bytes) {
    return std::make_shared<MemorySource>(std::move(bytes));
}

std::string hex(const Sha1Digest& d) {
    std::string s;
    char b[3];
    for (std::uint8_t c : d) {
        std::snprintf(b, sizeof b, "%02x", c);
        s += b;
    }
    return s;
}

struct Manifest {
    std::uint64_t disc_size = 0;
    std::uint64_t part_disc = 0;
    std::uint64_t part_size = 0;
    std::map<std::uint64_t, std::string> raw, part;
};

Manifest read_manifest() {
    Manifest m;
    std::ifstream f(g_dir + "/rvz/manifest.txt");
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        std::string key;
        in >> key;
        if (key == "disc_size") {
            in >> std::hex >> m.disc_size;
        } else if (key == "partition_data") {
            in >> std::hex >> m.part_disc >> m.part_size;
        } else if (key == "raw" || key == "part") {
            std::uint64_t off;
            std::string digest;
            in >> std::hex >> off >> digest;
            (key == "raw" ? m.raw : m.part)[off] = digest;
        }
    }
    return m;
}

void TestSha1() {
    const std::string abc = "abc";
    EXPECT_EQ(hex(sha1(reinterpret_cast<const std::uint8_t*>(abc.data()), abc.size())),
              std::string("a9993e364706816aba3e25717850c26c9cd0d89d"));
    EXPECT_EQ(hex(sha1(nullptr, 0)), std::string("da39a3ee5e6b4b0d3255bfef95601890afd80709"));
    const std::string two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    EXPECT_EQ(hex(sha1(reinterpret_cast<const std::uint8_t*>(two.data()), two.size())),
              std::string("84983e441c3bd26ebaae4aa1f95129e5e54670f1"));
    Sha1 split;  // the same, fed in odd pieces across block edges
    for (std::size_t i = 0; i < two.size(); i += 7) {
        split.update(reinterpret_cast<const std::uint8_t*>(two.data()) + i, std::min<std::size_t>(7, two.size() - i));
    }
    EXPECT_EQ(hex(split.finish()), std::string("84983e441c3bd26ebaae4aa1f95129e5e54670f1"));
}

void put32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back(static_cast<std::uint8_t>(x >> s));
}

// Any window of a packed stream decodes to the same bytes as the whole.
void TestUnpackWindows() {
    std::vector<std::uint8_t> packed;
    put32(packed, 5);
    for (int i = 0; i < 5; ++i) packed.push_back(static_cast<std::uint8_t>(0xA0 + i));
    put32(packed, 0x80000000u | 5000);
    for (int i = 0; i < 68; ++i) packed.push_back(static_cast<std::uint8_t>(i * 37 + 1));
    put32(packed, 3);
    packed.insert(packed.end(), {1, 2, 3});
    const std::uint32_t total = 5008;
    rtrvz_junk junk;
    for (std::uint64_t base : {std::uint64_t(0), std::uint64_t(0x7FF0), std::uint64_t(0x123456)}) {
        std::vector<std::uint8_t> whole(total);
        EXPECT_EQ(rtrvz_unpack(packed.data(), static_cast<std::uint32_t>(packed.size()), base, 0, whole.data(), total, &junk),
                  RTRVZ_OK);
        EXPECT_EQ(int(whole[4]), 0xA4);
        EXPECT_EQ(int(whole[5007]), 3);
        // Suspending during padding generation must keep the same seed,
        // position and output, including a stream near a 0x8000 boundary.
        std::uint32_t checkpoints = 0;
        const auto on_yield = [](void* io) {
            ++*static_cast<std::uint32_t*>(io);
        };
        std::vector<std::uint8_t> cooperative(total);
        EXPECT_EQ(rtrvz_unpack_yield(packed.data(), static_cast<std::uint32_t>(packed.size()), base, 0,
                                     cooperative.data(), total, &junk, on_yield, &checkpoints), RTRVZ_OK);
        EXPECT_TRUE(checkpoints > 0);
        EXPECT_TRUE(cooperative == whole);
        for (std::uint32_t skip : {0u, 1u, 4u, 5u, 6u, 2083u, 2084u, 2090u, 5004u}) {
            for (std::uint32_t len : {1u, 3u, 100u, 3000u}) {
                if (skip + len > total) continue;
                std::vector<std::uint8_t> part(len);
                EXPECT_EQ(rtrvz_unpack(packed.data(), static_cast<std::uint32_t>(packed.size()), base, skip, part.data(),
                                       len, &junk),
                          RTRVZ_OK);
                EXPECT_TRUE(std::memcmp(part.data(), whole.data() + skip, len) == 0);
            }
        }
    }
    std::vector<std::uint8_t> out(total + 1);
    EXPECT_EQ(rtrvz_unpack(packed.data(), static_cast<std::uint32_t>(packed.size()), 0, 0, out.data(), total + 1, &junk),
              RTRVZ_ERR_SHORT);
    EXPECT_EQ(rtrvz_unpack(packed.data(), 40, 0, 0, out.data(), total, &junk), RTRVZ_ERR_TRUNCATED);
    EXPECT_EQ(rtrvz_unpack(packed.data(), 7, 0, 0, out.data(), 5, &junk), RTRVZ_ERR_TRUNCATED);

    // Exception lists: one with two entries, one empty, then padding.
    std::vector<std::uint8_t> lists = {0, 2};
    lists.resize(2 + 44, 0x11);
    lists.insert(lists.end(), {0, 0});
    std::uint32_t at = 0;
    EXPECT_EQ(rtrvz_exception_bytes(lists.data(), static_cast<std::uint32_t>(lists.size()), 2, 0, &at), RTRVZ_OK);
    EXPECT_EQ(at, 48u);
    EXPECT_EQ(rtrvz_exception_bytes(lists.data(), 30, 1, 0, &at), RTRVZ_ERR_TRUNCATED);
    // Stored uncompressed, an empty list (2 bytes) is padded to 4.
    const std::uint8_t empty[4] = {0, 0, 0, 0};
    EXPECT_EQ(rtrvz_exception_bytes(empty, 4, 1, 1, &at), RTRVZ_OK);
    EXPECT_EQ(at, 4u);
    EXPECT_EQ(rtrvz_exception_bytes(empty, 3, 1, 1, &at), RTRVZ_ERR_TRUNCATED);
    EXPECT_EQ(rtrvz_exception_bytes(empty, 3, 1, 0, &at), RTRVZ_OK);
    EXPECT_EQ(at, 2u);
}

void CheckImage(const std::string& name, const Manifest& m) {
    auto bytes = load(name);
    EXPECT_FALSE(bytes.empty());
    std::unique_ptr<RvzImage> image;
    std::string error;
    if (!RvzImage::open(source(bytes), image, error)) {
        std::cerr << name << ": " << error << std::endl;
        EXPECT_TRUE(false);
        return;
    }
    EXPECT_EQ(image->head().iso_size, m.disc_size);
    EXPECT_EQ(image->head().partitions.size(), std::size_t(1));
    EXPECT_EQ(image->partition_data_disc_offset(0), m.part_disc);
    EXPECT_EQ(image->partition_data_size(0), m.part_size);
    std::vector<std::uint8_t> block(0x8000);
    int bad = 0;
    for (const auto& [off, digest] : m.raw) {
        if (!image->read_raw(off, block.data(), block.size())) {
            std::cerr << name << ": raw " << off << ": " << image->last_error() << std::endl;
            ++bad;
        } else if (hex(sha1(block.data(), block.size())) != digest) {
            std::cerr << name << ": raw block at " << std::hex << off << std::dec << " differs" << std::endl;
            ++bad;
        }
    }
    std::vector<std::uint8_t> whole(m.part_size);
    if (!image->read_partition(0, 0, whole.data(), whole.size())) {
        std::cerr << name << ": " << image->last_error() << std::endl;
        ++bad;
    }
    for (const auto& [off, digest] : m.part) {
        const std::size_t n = std::min<std::uint64_t>(0x8000, m.part_size - off);
        if (hex(sha1(whole.data() + off, n)) != digest) {
            std::cerr << name << ": partition block at " << std::hex << off << std::dec << " differs" << std::endl;
            ++bad;
        }
    }
    EXPECT_EQ(bad, 0);
    // Small reads in any order agree with the whole, across chunk and
    // sector edges.
    const std::uint64_t offsets[] = {0, 0x7BFF, 0x7C00, 0x1EFFD, 0x1F000, 0x3E001, 0x1F0000, 0x1FFFFF,
                                     0x3A1230, 0x3E7FFF, m.part_size - 3};
    for (int round = 0; round < 2; ++round) {
        for (std::uint64_t off : offsets) {
            for (std::size_t len : {std::size_t(1), std::size_t(3), std::size_t(0x7C01), std::size_t(0x40005)}) {
                if (off + len > m.part_size) continue;
                std::vector<std::uint8_t> got(len);
                EXPECT_TRUE(image->read_partition(0, off, got.data(), len));
                EXPECT_TRUE(std::memcmp(got.data(), whole.data() + off, len) == 0);
            }
        }
    }
    // Unaligned raw reads, including the disc header's first 0x80 bytes.
    std::uint8_t id[6];
    EXPECT_TRUE(image->read_raw(0, id, 6));
    EXPECT_TRUE(std::memcmp(id, "RVZT01", 6) == 0);
    std::uint8_t span[0x100];
    EXPECT_TRUE(image->read_raw(0x7F, span, sizeof span));
    // Encrypted partition data and bytes past the disc are not there.
    EXPECT_FALSE(image->read_raw(m.part_disc + 0x10, span, 4));
    EXPECT_TRUE(image->last_error().find("encrypted") != std::string::npos);
    EXPECT_FALSE(image->read_raw(m.disc_size, span, 4));
    EXPECT_FALSE(image->read_raw(m.part_disc - 2, span, 4));
    EXPECT_FALSE(image->read_partition(0, m.part_size - 2, span, 4));
    EXPECT_FALSE(image->read_partition(1, 0, span, 4));
}

void TestImages() {
    const Manifest m = read_manifest();
    EXPECT_EQ(m.disc_size, 0x6F0000u);
    EXPECT_EQ(m.part.size(), std::size_t(0x5D0000 / 0x8000));
    for (const char* name : {"zstd-128k-l5.rvz", "zstd-32k-l19.rvz", "zstd-256k-l22.rvz", "zstd-2m-l3.rvz", "none-128k.rvz"}) {
        CheckImage(name, m);
    }
    std::unique_ptr<RvzImage> image;
    std::string error;
    EXPECT_FALSE(RvzImage::open(source(load("lzma-128k.rvz")), image, error));
    EXPECT_TRUE(error.find("LZMA") != std::string::npos);
    EXPECT_FALSE(RvzImage::open(source(load("lzma2-2m.wia")), image, error));
}

// The stub d2x boots from, and the sources the loader reads through.
void TestStub() {
    std::unique_ptr<RvzImage> image;
    std::string error;
    EXPECT_TRUE(RvzImage::open(source(load("zstd-128k-l5.rvz")), image, error));
    if (!image) return;
    EXPECT_EQ(image->partition_at(0x70000), std::size_t(0));
    EXPECT_EQ(image->partition_at(0x50000), SIZE_MAX);
    RvzStub stub;
    EXPECT_TRUE(build_rvz_stub(*image, stub, error));
    // The system area and the partition header are adjacent here: one range.
    EXPECT_EQ(stub.ranges.size(), std::size_t(1));
    EXPECT_EQ(stub.bytes.size(), std::size_t(0x70000));
    if (!stub.ranges.empty()) {
        EXPECT_EQ(stub.ranges[0].disc_offset, 0u);
        EXPECT_EQ(stub.ranges[0].length, 0x70000u);
    }
    const Manifest m = read_manifest();
    int bad = 0;
    for (std::uint64_t off = 0; off < stub.bytes.size(); off += 0x8000) {
        if (hex(sha1(stub.bytes.data() + off, 0x8000)) != m.raw.at(off)) ++bad;
    }
    EXPECT_EQ(bad, 0);
    EXPECT_TRUE(std::memcmp(stub.bytes.data(), "RVZT01", 6) == 0);
    const RvzPartitionSource data(*image, 0);
    EXPECT_EQ(data.size(), m.part_size);
    std::uint8_t id[6];
    EXPECT_TRUE(data.read(0, id, 6));
    EXPECT_TRUE(std::memcmp(id, "RVZT01", 6) == 0);
    const RvzRawSource raw(*image);
    EXPECT_EQ(raw.size(), m.disc_size);
}

RvzVerdict verdict_of(const std::string& name, RvzHead* head_out = nullptr) {
    auto bytes = load(name);
    RvzHead head;
    std::string error;
    EXPECT_TRUE(read_rvz_head(MemorySource(bytes), head, error));
    if (head_out != nullptr) *head_out = head;
    return check_rvz(head, bytes.size());
}

bool mentions(const RvzVerdict& v, const std::string& text) {
    for (const auto& r : v.reasons) {
        if (r.find(text) != std::string::npos) return true;
    }
    return false;
}

void TestVerdicts() {
    RvzHead base;
    RvzVerdict v = verdict_of("zstd-128k-l5.rvz", &base);
    EXPECT_TRUE(v.support == RvzSupport::Supported);
    EXPECT_TRUE(v.reasons.empty());
    EXPECT_EQ(describe_rvz(base), std::string("RVZ 1.00, Zstandard level 5, 128 KiB chunks"));
    EXPECT_EQ(base.version_compatible, 0x00030000u);
    EXPECT_TRUE(verdict_of("zstd-32k-l19.rvz").support == RvzSupport::Supported);
    EXPECT_TRUE(verdict_of("none-128k.rvz").support == RvzSupport::Supported);

    v = verdict_of("zstd-256k-l22.rvz");
    EXPECT_TRUE(v.support == RvzSupport::AtOwnRisk);
    EXPECT_EQ(v.reasons.size(), std::size_t(1));
    EXPECT_TRUE(mentions(v, "256 KiB chunks are larger"));

    v = verdict_of("zstd-2m-l3.rvz");
    EXPECT_TRUE(v.support == RvzSupport::Unsupported);
    EXPECT_TRUE(mentions(v, "2 MiB chunks are too large"));

    v = verdict_of("lzma-128k.rvz");
    EXPECT_TRUE(v.support == RvzSupport::Unsupported);
    EXPECT_TRUE(mentions(v, "compressed with LZMA,"));

    // The WIA fixture keeps its headers only, so it is also incomplete.
    v = verdict_of("lzma2-2m.wia");
    EXPECT_TRUE(v.support == RvzSupport::Unsupported);
    EXPECT_TRUE(mentions(v, "WIA file"));
    EXPECT_TRUE(mentions(v, "incomplete"));

    const std::uint64_t size = base.file_size;
    RvzHead h = base;
    h.version_compatible = 0x02000000;
    v = check_rvz(h, size);
    EXPECT_TRUE(v.support == RvzSupport::Unsupported);
    EXPECT_TRUE(mentions(v, "RVZ 2.00, newer"));
    h = base;
    h.version = 0x01010000;
    v = check_rvz(h, size);
    EXPECT_TRUE(v.support == RvzSupport::AtOwnRisk);
    EXPECT_TRUE(mentions(v, "newer Dolphin (RVZ 1.01)"));
    h = base;
    h.version = 0x00020000;
    EXPECT_TRUE(check_rvz(h, size).support == RvzSupport::Unsupported);
    h = base;
    h.disc_type = 1;
    EXPECT_TRUE(mentions(check_rvz(h, size), "GameCube"));
    h = base;
    h.partitions.clear();
    EXPECT_TRUE(check_rvz(h, size).support == RvzSupport::Unsupported);
    h = base;
    h.method = 2;
    EXPECT_TRUE(mentions(check_rvz(h, size), "bzip2"));
    h = base;
    h.method = 1;
    EXPECT_TRUE(mentions(check_rvz(h, size), "method 1,"));
    h = base;
    h.chunk_size = 0x30000;
    EXPECT_TRUE(mentions(check_rvz(h, size), "not one RVZ allows"));
    h = base;
    h.chunk_size = 0x4000;
    EXPECT_TRUE(check_rvz(h, size).support == RvzSupport::Unsupported);
    h = base;
    h.level = -5;
    EXPECT_TRUE(check_rvz(h, size).support == RvzSupport::Supported);
    h.level = 22;
    EXPECT_TRUE(check_rvz(h, size).support == RvzSupport::Supported);
    h.level = 23;
    v = check_rvz(h, size);
    EXPECT_TRUE(v.support == RvzSupport::AtOwnRisk);
    EXPECT_TRUE(mentions(v, "level 23 is above the highest"));
    // A refusal lists only why it is refused.
    h.disc_type = 1;
    v = check_rvz(h, size);
    EXPECT_EQ(v.reasons.size(), std::size_t(1));
    EXPECT_TRUE(mentions(v, "GameCube"));
    EXPECT_TRUE(mentions(check_rvz(base, size - 1), "incomplete"));
    EXPECT_TRUE(mentions(check_rvz(base, size + 1), "larger than its header"));
}

void TestDamage() {
    const auto good = load("zstd-128k-l5.rvz");
    RvzHead head;
    std::string error;
    for (std::size_t at : {std::size_t(0x20), std::size_t(0x60), std::size_t(0x124 + 3)}) {
        auto bytes = good;
        bytes[at] ^= 1;
        EXPECT_FALSE(read_rvz_head(MemorySource(bytes), head, error));
        EXPECT_TRUE(error.find("damaged") != std::string::npos);
    }
    auto bytes = good;
    bytes[1] = 'X';
    EXPECT_FALSE(read_rvz_head(MemorySource(bytes), head, error));
    EXPECT_EQ(error, std::string("not an RVZ file"));
    EXPECT_FALSE(read_rvz_head(MemorySource(std::vector<std::uint8_t>(good.begin(), good.begin() + 0x100)), head, error));

    // A valid frame header with a reserved block type reaches the decoder,
    // rather than the frame-size guard. Its code survives stripped strings
    // in Wii builds and still identifies which RVZ table could not decode.
    EXPECT_TRUE(read_rvz_head(MemorySource(good), head, error));
    const std::uint8_t corrupt_frame[] = {0x28, 0xB5, 0x2F, 0xFD, 0x20, 0x01, 0x07, 0x00, 0x00};
    EXPECT_TRUE(head.group_table_bytes >= sizeof(corrupt_frame));
    if (head.group_table_bytes >= sizeof(corrupt_frame)) {
        auto damaged = good;
        std::memcpy(damaged.data() + head.group_table_offset, corrupt_frame, sizeof(corrupt_frame));
        std::unique_ptr<RvzImage> refused;
        EXPECT_FALSE(RvzImage::open(source(damaged), refused, error));
        EXPECT_EQ(error, std::string("cannot read the group table: Zstandard error code 20 (corruption detected)"));
    }

    // A raw block containing "A" with an incorrect frame checksum reaches
    // a different decoder failure before the remaining table bytes matter.
    const std::uint8_t checksum_frame[] = {
        0x28, 0xB5, 0x2F, 0xFD, 0x24, 0x01, 0x09, 0x00, 0x00, 0x41, 0x00, 0x00, 0x00, 0x00
    };
    EXPECT_TRUE(head.group_table_bytes >= sizeof(checksum_frame));
    if (head.group_table_bytes >= sizeof(checksum_frame)) {
        auto damaged = good;
        std::memcpy(damaged.data() + head.group_table_offset, checksum_frame, sizeof(checksum_frame));
        std::unique_ptr<RvzImage> refused;
        EXPECT_FALSE(RvzImage::open(source(damaged), refused, error));
        EXPECT_EQ(error, std::string("cannot read the group table: Zstandard error code 22 (checksum mismatch)"));
    }

    // Cut short: the headers still read, groups past the end fail cleanly.
    std::unique_ptr<RvzImage> image;
    if (!RvzImage::open(source(std::vector<std::uint8_t>(good.begin(), good.begin() + good.size() / 2)), image, error)) {
        EXPECT_TRUE(false);
        return;
    }
    std::vector<std::uint8_t> out(0x10000);
    bool any_failed = false;
    for (std::uint64_t off = 0; off + out.size() <= image->partition_data_size(0); off += out.size()) {
        if (!image->read_partition(0, off, out.data(), out.size())) {
            any_failed = true;
            EXPECT_TRUE(image->last_error().find("past the end") != std::string::npos);
            break;
        }
    }
    EXPECT_TRUE(any_failed);

    // A read that works after one that failed leaves no old reason behind
    // (CodeRabbit on #202: the GameCube plugin adds last_error() to a
    // launch failure, so a stale one would explain the wrong read).
    std::unique_ptr<RvzImage> whole;
    if (!RvzImage::open(source(good), whole, error)) {
        EXPECT_TRUE(false);
        return;
    }
    EXPECT_FALSE(whole->read_partition(0, whole->partition_data_size(0), out.data(), out.size()));
    EXPECT_FALSE(whole->last_error().empty());
    EXPECT_TRUE(whole->read_partition(0, 0, out.data(), out.size()));
    EXPECT_TRUE(whole->last_error().empty());
}

// Big-endian fields of an RVZ, and its three SHA-1s brought back in line
// after an edit, so a test can craft what a damaged or hostile image says.
std::uint32_t Be32(const std::vector<std::uint8_t>& b, std::size_t at) {
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3];
}
std::uint64_t Be64(const std::vector<std::uint8_t>& b, std::size_t at) {
    return std::uint64_t(Be32(b, at)) << 32 | Be32(b, at + 4);
}
void SetBe32(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (24 - 8 * i));
}
void Reseal(std::vector<std::uint8_t>& b) {
    constexpr std::size_t kHead = 0x48;
    const std::size_t disc_bytes = Be32(b, 0x0C);
    const std::size_t d = kHead;
    const std::size_t parts = static_cast<std::size_t>(Be64(b, d + 0x98));
    const std::size_t part_bytes = std::size_t(Be32(b, d + 0x90)) * Be32(b, d + 0x94);
    const Sha1Digest pt = sha1(b.data() + parts, part_bytes);
    std::memcpy(b.data() + d + 0xA0, pt.data(), pt.size());
    const Sha1Digest ds = sha1(b.data() + d, disc_bytes);
    std::memcpy(b.data() + 0x10, ds.data(), ds.size());
    const Sha1Digest fh = sha1(b.data(), 0x34);
    std::memcpy(b.data() + 0x34, fh.data(), fh.size());
}

// A crafted image must fail cleanly, never read or allocate past what it
// holds. Run under AddressSanitizer, the first case overflowed the group
// cache before the fix.
void TestHostile() {
    const auto good = load("none-128k.rvz");  // tables stored as they are
    const std::size_t d = 0x48;
    std::string error;
    std::unique_ptr<RvzImage> image;
    {
        // Raw entry 0 names the partition's first group. Read through the
        // partition first (a group of 0x1F000 bytes), then through the raw
        // entry (0x20000): the cached group was reused at the larger size.
        auto bytes = good;
        RvzHead head;
        EXPECT_TRUE(read_rvz_head(MemorySource(bytes), head, error));
        const std::size_t raw0 = static_cast<std::size_t>(head.raw_table_offset);
        SetBe32(bytes, raw0 + 16, head.partitions[0].data[0].group_index);
        EXPECT_TRUE(RvzImage::open(source(bytes), image, error));
        if (image) {
            std::vector<std::uint8_t> out(0x20000);
            image->read_partition(0, 0, out.data(), 1);
            image->read_raw(0, out.data(), out.size());
            image->read_partition(0, 0, out.data(), 0x1F000);
        }
    }
    {
        // A group count far beyond what the disc could need.
        auto bytes = good;
        SetBe32(bytes, d + 0xC4, 0x00FFFFFF);
        Reseal(bytes);
        EXPECT_FALSE(RvzImage::open(source(bytes), image, error));
        EXPECT_TRUE(error.find("impossible") != std::string::npos);
    }
    {
        // A partition segment so long its sector count wrapped in 32 bits.
        auto bytes = good;
        const std::size_t parts = static_cast<std::size_t>(Be64(bytes, d + 0x98));
        SetBe32(bytes, parts + 16 + 16 + 4, 0xFFFFFFF0);  // data[1].sector_count
        Reseal(bytes);
        EXPECT_FALSE(RvzImage::open(source(bytes), image, error));
        EXPECT_TRUE(error.find("out of range") != std::string::npos);
    }
    {
        // A disc size no Wii disc has.
        auto bytes = good;
        SetBe32(bytes, 0x24, 0x10);  // iso_size's high word: 2^36 and more
        Reseal(bytes);
        EXPECT_FALSE(RvzImage::open(source(bytes), image, error));
    }
    {
        // A packed group claiming 4 GB.
        auto bytes = good;
        RvzHead head;
        EXPECT_TRUE(read_rvz_head(MemorySource(bytes), head, error));
        const std::size_t g = static_cast<std::size_t>(head.group_table_offset) +
                              std::size_t(head.partitions[0].data[0].group_index) * 12;
        SetBe32(bytes, g + 8, 0xFFFFFFF0);
        EXPECT_FALSE(RvzImage::open(source(bytes), image, error));
        EXPECT_TRUE(error.find("impossible") != std::string::npos);
        // A group stored as 1.5 GB (it fits the file's 2 GiB of sizes): it
        // was read whole into memory at the first read of it.
        bytes = good;
        SetBe32(bytes, g + 4, 0x80000000u | 0x60000000u);
        EXPECT_FALSE(RvzImage::open(source(bytes), image, error));
        EXPECT_TRUE(error.find("impossible") != std::string::npos);
    }
}

// ---- An ISO or WBFS read through RvzImage::open_disc ---------------------

// A made-up Wii disc as an ISO holds it: one game partition at 0x50000
// (ticket, header, then `clusters` clusters of data encrypted as a real
// disc's), its data starting with the disc's game ID as a game's does.
constexpr std::uint8_t kTestCommonKey[16] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7,
                                             0xA8, 0xA9, 0xAA, 0xAB, 0xAC, 0xAD, 0xAE, 0xAF};
constexpr std::uint64_t kDiscPartition = 0x50000;
constexpr std::uint64_t kDiscDataAt = 0x20000;  // from the partition's start
constexpr std::uint32_t kDiscClusters = 40;
constexpr std::size_t kClusterBytes = 0x8000;
constexpr std::size_t kClusterData = 0x7C00;

void PutBe32(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (24 - 8 * i));
}

std::vector<std::uint8_t> MakeDisc(std::vector<std::uint8_t>& plain, std::uint8_t title_key[16],
                                 std::uint32_t cluster_count = kDiscClusters) {
    for (int i = 0; i < 16; ++i) title_key[i] = static_cast<std::uint8_t>(0x30 + 3 * i);
    std::vector<std::uint8_t> disc(kDiscPartition + kDiscDataAt + cluster_count * kClusterBytes, 0);
    std::memcpy(disc.data(), "RTSTE1", 6);
    PutBe32(disc, 0x18, 0x5D1C9EA3);
    PutBe32(disc, 0x40000, 1);
    PutBe32(disc, 0x40004, 0x40020 >> 2);
    PutBe32(disc, 0x40020, static_cast<std::uint32_t>(kDiscPartition >> 2));
    PutBe32(disc, 0x40024, 0);  // the game partition
    // Ticket: the title key encrypted with the common key, the title ID as IV.
    const std::uint8_t title_id[8] = {0, 1, 0, 0, 'R', 'T', 'S', 'T'};
    std::memcpy(disc.data() + kDiscPartition + 0x1DC, title_id, 8);
    std::uint8_t iv[16] = {};
    std::memcpy(iv, title_id, 8);
    Aes128(kTestCommonKey).cbc_encrypt(iv, title_key, disc.data() + kDiscPartition + 0x1BF, 16);
    PutBe32(disc, kDiscPartition + 0x2A4, 0x208);
    PutBe32(disc, kDiscPartition + 0x2A8, 0x2C0 >> 2);
    PutBe32(disc, kDiscPartition + 0x2B8, static_cast<std::uint32_t>(kDiscDataAt >> 2));
    PutBe32(disc, kDiscPartition + 0x2BC, static_cast<std::uint32_t>((cluster_count * kClusterBytes) >> 2));
    plain.resize(cluster_count * kClusterData);
    for (std::size_t i = 0; i < plain.size(); ++i) {
        const std::size_t cluster = i / kClusterData;
        // Distant streams must differ even when their byte offsets share
        // the old pattern's period. Include both bytes of the cluster index.
        const std::size_t cluster_byte = (i & 1u) ? cluster >> 8 : cluster;
        plain[i] = static_cast<std::uint8_t>((i * 31) ^ (i >> 9) ^ cluster_byte);
    }
    std::memcpy(plain.data(), "RTSTE1", 6);
    const Aes128 aes(title_key);
    for (std::uint32_t c = 0; c < cluster_count; ++c) {
        std::uint8_t* cluster = disc.data() + kDiscPartition + kDiscDataAt + c * kClusterBytes;
        for (int i = 0; i < 0x400; ++i) cluster[i] = static_cast<std::uint8_t>(i * 13 + c);  // stand-in hashes
        aes.cbc_encrypt(cluster + 0x3D0, plain.data() + c * kClusterData, cluster + 0x400, kClusterData);
    }
    return disc;
}

// Title keys unwrapped with a common key, as the Wii's console key would.
RvzImage::TitleKeyReader KeyReader(const std::uint8_t* common_key) {
    return [common_key](const std::vector<std::uint8_t>& ticket, std::uint8_t title_key[16]) {
        std::string why;
        return decrypt_title_key(ticket.data(), ticket.size(), common_key, title_key, why);
    };
}

// An ISO: the file is the disc, byte for byte.
bool OpenIso(const std::vector<std::uint8_t>& disc, const std::uint8_t common_key[16], std::unique_ptr<RvzImage>& out,
             std::string& error) {
    const std::uint64_t size = disc.size();
    const RvzImage::DiscFileMap map = [size](std::uint64_t at, std::uint64_t length, std::uint64_t& file_offset) {
        if (at + length > size) return false;
        file_offset = at;
        return true;
    };
    return RvzImage::open_disc(source(disc), map, KeyReader(common_key), false, out, error);
}

void TestDiscImage() {
    std::vector<std::uint8_t> plain;
    std::uint8_t title_key[16];
    const std::vector<std::uint8_t> disc = MakeDisc(plain, title_key);
    std::unique_ptr<RvzImage> image;
    std::string error;
    EXPECT_TRUE(OpenIso(disc, kTestCommonKey, image, error));
    if (!image) {
        std::cerr << "disc: " << error << std::endl;
        return;
    }
    EXPECT_TRUE(image->is_disc());
    EXPECT_EQ(image->head().disc_type, 2u);
    EXPECT_EQ(image->head().chunk_size, 0x8000u);
    EXPECT_EQ(image->head().iso_size, 143432ull * 0x8000);
    EXPECT_EQ(image->partition_data_size(0), std::uint64_t(plain.size()));
    // Across a cluster's seam, and the whole of the last cluster.
    std::vector<std::uint8_t> got(0x8000);
    EXPECT_TRUE(image->read_partition(0, kClusterData - 0x100, got.data(), 0x200));
    EXPECT_EQ(std::memcmp(got.data(), plain.data() + kClusterData - 0x100, 0x200), 0);
    EXPECT_TRUE(image->read_partition(0, plain.size() - kClusterData, got.data(), kClusterData));
    EXPECT_EQ(std::memcmp(got.data(), plain.data() + plain.size() - kClusterData, kClusterData), 0);
    // The runtime's table: one encrypted cluster per entry, at its place in
    // the file, with the title key handed over.
    RvzRuntimeTable table;
    EXPECT_TRUE(image->runtime_table(0, table, error));
    EXPECT_TRUE(table.encrypted);
    EXPECT_EQ(std::memcmp(table.title_key.data(), title_key, 16), 0);
    EXPECT_EQ(table.group_count, kDiscClusters);
    EXPECT_EQ(table.group_kib, 31u);
    EXPECT_EQ(table.entries.size(), std::size_t(kDiscClusters) * 8);
    if (table.entries.size() == std::size_t(kDiscClusters) * 8) {
        auto word = [&table](std::size_t at) {
            return std::uint32_t(table.entries[at]) << 24 | std::uint32_t(table.entries[at + 1]) << 16 |
                   std::uint32_t(table.entries[at + 2]) << 8 | table.entries[at + 3];
        };
        EXPECT_EQ(word(8 * 3), static_cast<std::uint32_t>((kDiscPartition + kDiscDataAt + 3 * kClusterBytes) / 4));
        EXPECT_EQ(word(8 * 3 + 4), 0x20008000u);
    }
    const RvzBufferSizes buffers = rvz_buffer_sizes(table);
    EXPECT_TRUE(buffers.aes);
    EXPECT_FALSE(buffers.decoder);
    EXPECT_TRUE(buffers.stored >= 0x8000 && buffers.group >= 0x7C00);

    // A WBFS that dropped cluster 5's block: a zero entry, which the
    // runtime serves as zeros.
    {
        const std::uint64_t hole = kDiscPartition + kDiscDataAt + 5 * kClusterBytes;
        const std::uint64_t size = disc.size();
        const RvzImage::DiscFileMap map = [size, hole](std::uint64_t at, std::uint64_t length, std::uint64_t& file_offset) {
            if (at + length > size || (at < hole + kClusterBytes && at + length > hole)) return false;
            file_offset = at;
            return true;
        };
        std::unique_ptr<RvzImage> holed;
        RvzRuntimeTable holed_table;
        EXPECT_TRUE(RvzImage::open_disc(source(disc), map, KeyReader(kTestCommonKey), true, holed, error));
        if (holed) {
            EXPECT_TRUE(holed->runtime_table(0, holed_table, error));
            // One entry for every cluster, the dropped one too.
            EXPECT_EQ(holed_table.entries.size(), table.entries.size());
            if (holed_table.entries.size() == table.entries.size()) {
                for (std::size_t i = 0; i < 8; ++i) EXPECT_EQ(holed_table.entries[8 * 5 + i], 0u);
                EXPECT_EQ(holed_table.entries[8 * 6 + 4], 0x20u);
            }
            // The loader reads the hole as zeros too, and its neighbours
            // as they are.
            std::vector<std::uint8_t> across(2 * kClusterData);
            EXPECT_TRUE(holed->read_partition(0, 5 * kClusterData - 0x100, across.data(), across.size()));
            EXPECT_EQ(std::memcmp(across.data(), plain.data() + 5 * kClusterData - 0x100, 0x100), 0);
            EXPECT_TRUE(std::all_of(across.begin() + 0x100, across.begin() + 0x100 + kClusterData,
                                    [](std::uint8_t b) { return b == 0; }));
            EXPECT_EQ(std::memcmp(across.data() + 0x100 + kClusterData, plain.data() + 6 * kClusterData,
                                  kClusterData - 0x100), 0);
        }
        // The same file as an ISO: an incomplete copy, refused.
        std::unique_ptr<RvzImage> cut_iso;
        EXPECT_FALSE(RvzImage::open_disc(source(disc), map, KeyReader(kTestCommonKey), false, cut_iso, error));
        EXPECT_TRUE(error.find("not complete") != std::string::npos);
    }
    // An ISO cut short in its last cluster: its partition header already
    // says more data than the file holds.
    {
        const std::vector<std::uint8_t> short_iso(disc.begin(), disc.end() - 0x100);
        std::unique_ptr<RvzImage> cut;
        EXPECT_FALSE(OpenIso(short_iso, kTestCommonKey, cut, error));
        EXPECT_TRUE(error.find("exceeds the disc") != std::string::npos);
    }

    // Another console's key (or an emulator without one) decrypts noise:
    // refused by name rather than started.
    std::uint8_t wrong_key[16];
    std::memcpy(wrong_key, kTestCommonKey, 16);
    wrong_key[3] ^= 0x40;
    std::unique_ptr<RvzImage> wrong;
    EXPECT_FALSE(OpenIso(disc, wrong_key, wrong, error));
    EXPECT_TRUE(error.find("game ID does not match") != std::string::npos);
    const RvzImage::DiscFileMap whole = [&disc](std::uint64_t at, std::uint64_t length, std::uint64_t& file_offset) {
        file_offset = at;
        return at + length <= disc.size();
    };
    {
        RvzImage::DiscKeyFailure failure = RvzImage::DiscKeyFailure::None;
        EXPECT_FALSE(RvzImage::open_disc(source(disc), whole, KeyReader(wrong_key), false, wrong, error, &failure));
        EXPECT_TRUE(failure == RvzImage::DiscKeyFailure::WrongKey);
        EXPECT_TRUE(RvzImage::open_disc(source(disc), whole, KeyReader(kTestCommonKey), false, wrong, error, &failure));
        EXPECT_TRUE(failure == RvzImage::DiscKeyFailure::None);
    }
    // A key that cannot be unwrapped at all (IOS refusing the ticket).
    const RvzImage::TitleKeyReader refuse = [](const std::vector<std::uint8_t>&, std::uint8_t*) { return false; };
    RvzImage::DiscKeyFailure refused = RvzImage::DiscKeyFailure::None;
    EXPECT_FALSE(RvzImage::open_disc(source(disc), whole, refuse, false, wrong, error, &refused));
    EXPECT_TRUE(error.find("unwrapped") != std::string::npos);
    EXPECT_TRUE(refused == RvzImage::DiscKeyFailure::NoKey);
    // A GameCube disc, and a file that is no disc at all.
    std::vector<std::uint8_t> gamecube(disc.begin(), disc.begin() + 0x50000);
    PutBe32(gamecube, 0x18, 0);
    PutBe32(gamecube, 0x1C, 0xC2339F3D);
    EXPECT_FALSE(OpenIso(gamecube, kTestCommonKey, wrong, error));
    EXPECT_TRUE(error.find("GameCube") != std::string::npos);
    std::vector<std::uint8_t> junk(0x50000, 0x5A);
    EXPECT_FALSE(OpenIso(junk, kTestCommonKey, wrong, error));
    {
        // Not about the key: another way to unwrap it would fail the same.
        RvzImage::DiscKeyFailure failure = RvzImage::DiscKeyFailure::None;
        EXPECT_FALSE(RvzImage::open_disc(source(junk), whole, KeyReader(kTestCommonKey), false, wrong, error, &failure));
        EXPECT_TRUE(failure == RvzImage::DiscKeyFailure::Other);
    }
    // A partition table that points past the file.
    std::vector<std::uint8_t> cut(disc.begin(), disc.begin() + kDiscPartition + 0x100);
    EXPECT_FALSE(OpenIso(cut, kTestCommonKey, wrong, error));
}

// ---- The in-game runtime serving an RVZ game (rt_hook.c, RT_RVZ) --------

// The runtime addresses memory with 32-bit fields, so on a 64-bit host its
// context, state, buffers and the game's buffer must sit below 4 GiB.
std::uint8_t* LowBuffer(std::size_t bytes) {
#if defined(_WIN32) || defined(__CYGWIN__)
    for (std::uintptr_t hint = 0x10000000; hint < 0x70000000; hint += 0x01000000) {
        void* p = VirtualAlloc(reinterpret_cast<void*>(hint), bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (p) return static_cast<std::uint8_t*>(p);
    }
    return nullptr;
#elif defined(__linux__)
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    return p == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(p);
#else
    (void)bytes;
    return nullptr;
#endif
}

std::uint32_t Low(const void* p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)); }

constexpr std::uint32_t kCompleteEntry = 0x935D0100;
constexpr std::uint32_t kGameCallback = 0x80005000;

// The card: 512-byte sectors, the RVZ and its groups file scattered on it.
// With the RVZ on USB, the RVZ is on the drive instead (d2x's /dev/usb2,
// fd 11) and only the groups file is on the card.
std::vector<std::uint8_t> g_card;
std::vector<std::uint8_t> g_usb;
constexpr std::uint32_t kUsbFd = 11;
bool g_d2x = false;
unsigned g_usb_reads = 0;
unsigned g_issued = 0;
unsigned g_status_trips = 0;
unsigned g_largest_request = 0;
rt_pending* g_record = nullptr;
std::int32_t g_async_result = 0;
bool g_async_clock = false;
std::uint32_t g_ready_ticks = 0;

void DeviceCopy(const std::vector<std::uint8_t>& device, std::uint32_t sector, std::uint32_t count, std::uint32_t dst) {
    EXPECT_EQ(dst % 32, 0u);
    EXPECT_TRUE(count >= 1 && count <= RT_RVZ_REQUEST_SECTORS);
    g_largest_request = std::max(g_largest_request, count);
    if ((std::uint64_t(sector) + count) * 512 > device.size()) {
        EXPECT_TRUE(false);
        return;
    }
    std::memcpy(reinterpret_cast<void*>(static_cast<std::uintptr_t>(dst)), device.data() + std::size_t(sector) * 512,
                std::size_t(count) * 512);
}
void CardCopy(std::uint32_t sector, std::uint32_t count, std::uint32_t dst) { DeviceCopy(g_card, sector, count, dst); }

std::int32_t RvzIoctlv(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t in_count, std::uint32_t out_count,
                       rt_ioctlv* vec, std::uint32_t callback, rt_pending* record) {
    EXPECT_EQ(callback, kCompleteEntry);
    g_record = record;
    ++g_issued;
    if (fd == kUsbFd) {  // d2x's /dev/usb2: the card's d2x request, another number
        EXPECT_EQ(ioctl, RT_UMS_READ_SECTORS);
        EXPECT_EQ(in_count, 2u);
        EXPECT_EQ(out_count, 1u);
        const auto* sector = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[0].data));
        const auto* count = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[1].data));
        EXPECT_EQ(vec[2].len, *count * 512u);
        DeviceCopy(g_usb, *sector, *count, vec[2].data);
        ++g_usb_reads;
        return 0;
    }
    EXPECT_EQ(fd, 9u);
    if (ioctl == RT_SDHC_ISINSERTED) {  // d2x's null round trip
        EXPECT_TRUE(g_d2x);
        EXPECT_EQ(in_count + out_count, 0u);
        return 0;
    }
    EXPECT_EQ(in_count, 2u);
    EXPECT_EQ(out_count, 1u);
    if (ioctl == RT_SDHC_READ) {
        EXPECT_TRUE(g_d2x);
        const auto* sector = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[0].data));
        const auto* count = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[1].data));
        EXPECT_EQ(vec[2].len, *count * 512u);
        CardCopy(*sector, *count, vec[2].data);
        return 0;
    }
    EXPECT_FALSE(g_d2x);
    EXPECT_EQ(ioctl, 7u);
    const auto* rq = reinterpret_cast<const rt_sdio_request*>(static_cast<std::uintptr_t>(vec[0].data));
    EXPECT_EQ(rq->cmd, 0x12u);
    EXPECT_EQ(vec[1].data, rq->dma_addr);
    CardCopy(rq->arg, rq->blk_cnt, rq->dma_addr);  // SDHC: a sector number
    return 0;
}

std::int32_t RvzIoctl(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t*, std::uint32_t, std::uint32_t,
                      std::uint32_t out_len, std::uint32_t callback, rt_pending* record) {
    EXPECT_FALSE(g_d2x);  // /dev/sdio/slot0's null round trip
    EXPECT_EQ(fd, 9u);
    EXPECT_EQ(ioctl, RT_SDIO_GETSTATUS);
    EXPECT_EQ(out_len, 4u);
    EXPECT_EQ(callback, kCompleteEntry);
    g_record = record;
    ++g_issued;
    ++g_status_trips;
    return 0;
}

// Places `bytes` on the card in pieces of `piece` sectors, each piece
// `gap` sectors after the last, from `sector` on.
std::vector<rt_rvz_extent> Place(std::vector<std::uint8_t>& device, const std::vector<std::uint8_t>& bytes,
                                 std::uint32_t sector, std::uint32_t piece, std::uint32_t gap) {
    std::vector<rt_rvz_extent> out;
    const std::uint32_t sectors = static_cast<std::uint32_t>((bytes.size() + 511) / 512);
    for (std::uint32_t at = 0; at < sectors; at += piece) {
        const std::uint32_t n = std::min(piece, sectors - at);
        if ((std::size_t(sector) + n) * 512 > device.size()) device.resize((std::size_t(sector) + n) * 512);
        std::memcpy(device.data() + std::size_t(sector) * 512, bytes.data() + std::size_t(at) * 512,
                    std::min<std::size_t>(std::size_t(n) * 512, bytes.size() - std::size_t(at) * 512));
        out.push_back(rt_rvz_extent{at, sector, n});
        sector += n + gap;
    }
    return out;
}

// One DVDLowRead through the hook, its requests answered in order until
// the game's callback. Returns the result the game sees.
std::int32_t RuntimeRead(rt_context& ctx, std::uint64_t offset, std::uint32_t length, std::uint8_t* out) {
    std::uint32_t di_cmd[8] = {0x71000000, length, static_cast<std::uint32_t>(offset >> 2), 0, 0, 0, 0, 0};
    std::uintptr_t args[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(di_cmd), 0x20,
                              reinterpret_cast<std::uintptr_t>(out), length, kGameCallback, 0x80006000};
    std::uint32_t result = 0xFFFF;
    const auto* state = reinterpret_cast<const rt_rvz_state*>(static_cast<std::uintptr_t>(ctx.rvz_state));
    const bool ahead = state != nullptr && state->net_ahead != 0;
    rt_pending* background_record = ahead ? g_record : nullptr;
    const std::int32_t background_result = g_async_result;
    const std::uint32_t background_ready = g_ready_ticks;
    g_issued = 0;
    if (!ahead) {
        g_record = nullptr;
        g_async_result = 0;
    }
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 1);  // answered: nothing reaches the drive
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(g_issued, 1u);
    rt_pending* rec = g_record;
    if (rec == nullptr) return -100;
    for (int step = 0; step < 100000; ++step) {
        if (g_async_clock && g_ready_ticks > rt_host_rvz_ticks) rt_host_rvz_ticks = g_ready_ticks;
        const unsigned before = g_issued;
        std::int32_t res = g_async_result;
        std::uintptr_t cb = 0xFFFF;
        std::uintptr_t ud = 0;
        rt_on_di_complete(&ctx, &res, rec, &cb, &ud);
        if (cb != 0) {
            EXPECT_EQ(cb, kGameCallback);
            EXPECT_EQ(ud, 0x80006000u);
            if (state == nullptr || state->net_ahead == 0 ||
                rec != &ctx.pending[state->net_ahead - 1u]) {
                EXPECT_EQ(rec->in_use, 0u);
            }
            if (background_record != nullptr) {
                // The foreground null trip/cache hit completed while the
                // socket operation remained queued with its own callback.
                EXPECT_EQ(state->net_ahead, static_cast<std::uint32_t>(background_record - ctx.pending) + 1u);
                g_record = background_record;
                g_async_result = background_result;
                g_ready_ticks = background_ready;
            }
            return res;
        }
        if (g_issued == before && background_record != nullptr && state->net_waiter != 0) {
            // Only a read needing the transport or table yields to the
            // outstanding network operation. Other reads finish first.
            rec = background_record;
            background_record = nullptr;
            g_record = rec;
            g_async_result = background_result;
            g_ready_ticks = background_ready;
            continue;
        }
        EXPECT_EQ(g_issued, before + 1);  // each step issues exactly the next request
        if (g_issued != before + 1) return -101;
        rec = g_record;
    }
    return -102;
}

// `mod`: a mod's table on top of the RVZ (memory, a file on the card, a
// file on the USB drive, a relocated disc range), as modplan builds one.
// `name` kDiscName: the made-up ISO (MakeDisc), whose clusters the runtime
// decrypts.
constexpr const char* kDiscName = "made-up ISO";

void CheckRuntime(const char* name, bool d2x, std::uint32_t piece, bool usb = false, bool mod = false,
                  bool full_table = false) {
    std::unique_ptr<RvzImage> image;
    std::string error;
    const bool disc = std::string(name) == kDiscName;
    std::vector<std::uint8_t> file;
    if (disc) {
        std::vector<std::uint8_t> plain;
        std::uint8_t title_key[16];
        file = MakeDisc(plain, title_key);
        EXPECT_TRUE(OpenIso(file, kTestCommonKey, image, error));
    } else {
        file = load(name);
        EXPECT_TRUE(RvzImage::open(source(file), image, error));
    }
    if (!image) return;
    RvzRuntimeTable table;
    EXPECT_TRUE(image->runtime_table(0, table, error));
    EXPECT_EQ(std::uint64_t(table.data_kib) * 1024, image->partition_data_size(0));
    EXPECT_EQ(table.entries.size(), std::size_t(table.group_count) * 8);

    g_card.assign(512 * 64, 0);
    g_usb.assign(512 * 2048, 0);
    g_d2x = d2x;
    g_largest_request = 0;
    g_usb_reads = 0;
    // The file in pieces: groups straddle them, and a request never
    // crosses one (nor passes 128 sectors on the card, 64 on USB).
    const std::vector<rt_rvz_extent> extents = Place(usb ? g_usb : g_card, file, usb ? 4096 : 64, piece, 5);
    // Put a small real table in the last of 32 separate sectors to make
    // the reader walk every allowed extent, including the final slot.
    std::vector<std::uint8_t> table_file;
    const std::uint32_t table_sector = full_table ? RT_RVZ_TABLE_EXTENTS - 1 : 0;
    if (full_table) EXPECT_TRUE(table.entries.size() <= 512);
    table_file.resize(table_sector * 512);
    table_file.insert(table_file.end(), table.entries.begin(), table.entries.end());
    const std::vector<rt_rvz_extent> table_extents =
        Place(g_card, table_file, static_cast<std::uint32_t>(g_card.size() / 512) + 3, 1, 2);
    if (full_table) EXPECT_EQ(table_extents.size(), RT_RVZ_TABLE_EXTENTS);
    EXPECT_TRUE(extents.size() <= RT_RVZ_MAX_EXTENTS);
    EXPECT_TRUE(table_extents.size() <= RT_RVZ_TABLE_EXTENTS);

    // As resident.cpp lays it out: context, state, two buffers, the
    // decoder's workspace (the host library's is larger), the game's buffer.
    const RvzBufferSizes buffers = rvz_buffer_sizes(table);
    EXPECT_EQ(buffers.decoder, std::string(name).compare(0, 4, "zstd") == 0);
    EXPECT_EQ(buffers.aes, disc);
    EXPECT_EQ(table.encrypted, disc);
    EXPECT_EQ(buffers.stored != 0, buffers.decoder || buffers.aes);
    EXPECT_TRUE(buffers.group >= table.max_raw && buffers.stored >= table.max_compressed &&
                buffers.stored >= table.max_encrypted);
    EXPECT_EQ(table.max_stored, std::max({table.max_raw, table.max_compressed, table.max_encrypted}));
    // The decoder's workspace, or for an ISO the AES tables in its place
    // (rounded up so the game's buffer after it stays aligned).
    const std::uint32_t aes_bytes = (RTAES_WORKSPACE_BYTES + 31) & ~31u;
    const std::uint32_t dctx_bytes = buffers.decoder ? 0x40000 : buffers.aes ? aes_bytes : 0;
    const std::uint32_t state_bytes = rt_rvz_state_bytes(extents.size(), table_extents.size());
    const std::uint32_t aligned_state_bytes = (state_bytes + 31) & ~31u;
    const std::size_t low_bytes = 0x10000 + aligned_state_bytes + 32 + std::size_t(buffers.stored) + buffers.group +
                                  dctx_bytes + 0x70000;
    std::uint8_t* low = LowBuffer(low_bytes);
    EXPECT_TRUE(low != nullptr);
    if (low == nullptr) return;
    std::memset(low, 0, low_bytes);
    rt_context& ctx = *reinterpret_cast<rt_context*>(low);
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.complete_entry = kCompleteEntry;
    ctx.sdio_fd = 9;
    ctx.sdio_sdhc = d2x ? RT_SD_D2X : 1;
    ctx.ioctlv_async = 0x8019445C;
    ctx.di_read_entry = 0x80194000;
    rt_rvz_state& st = *reinterpret_cast<rt_rvz_state*>(low + 0x10000);
    std::uint8_t* guard = low + 0x10000 + state_bytes;
    std::memset(guard, 0xA5, 32);
    std::uint8_t* stored = low + 0x10000 + aligned_state_bytes + 32;
    std::uint8_t* group = stored + buffers.stored;
    std::uint8_t* dctx = group + buffers.group;
    std::uint8_t* out = dctx + dctx_bytes;
    st.magic = RT_RVZ_MAGIC;
    st.data_kib = table.data_kib;
    st.group_kib = table.group_kib;
    st.split_kib = table.split_kib;
    st.first_groups = table.first_groups;
    st.group_count = table.group_count;
    st.lists = table.lists;
    st.stored_bytes = buffers.stored;
    st.group_bytes = buffers.group;
    st.stored_buffer = Low(stored);
    st.group_buffer = Low(group);
    st.dctx_buffer = Low(dctx);
    st.dctx_bytes = dctx_bytes;
    if (table.encrypted) std::copy(table.title_key.begin(), table.title_key.end(), st.title_key);
    st.table_sector = table_sector;
    st.extent_count = static_cast<std::uint32_t>(extents.size());
    st.table_extent_count = static_cast<std::uint32_t>(table_extents.size());
    st.on_usb = usb ? 1 : 0;
    ctx.usb_fd = usb ? kUsbFd : 0xFFFFFFFFu;
    st.cached_group = RT_RVZ_NO_GROUP;
    st.entry_sector = RT_RVZ_NO_GROUP;
    std::copy(extents.begin(), extents.end(), st.extents);
    std::copy(table_extents.begin(), table_extents.end(), rt_rvz_table_extents(&st));
    ctx.rvz_state = Low(&st);
    rt_host_ioctlv_async = &RvzIoctlv;
    rt_host_ioctl_async = &RvzIoctl;

    const std::uint64_t size = image->partition_data_size(0);
    // The mod: what each range must read as instead of the RVZ's bytes.
    struct Overlay {
        std::uint64_t at;
        std::vector<std::uint8_t> bytes;
    };
    std::vector<Overlay> overlays;
    if (mod) {
        PayloadPieces pieces;
        MemReplacement m;
        m.virtual_offset = 0x10000;
        for (int i = 0; i < 0x300; ++i) m.bytes.push_back(static_cast<std::uint8_t>(i * 7 + 1));
        pieces.mem.push_back(m);
        // A file on the card: 2000 bytes from byte 100 of sector 8 (below
        // the RVZ's pieces, which start at sector 64).
        for (std::size_t k = 8 * 512; k < 16 * 512; ++k) g_card[k] = static_cast<std::uint8_t>(k * 13 + 5);
        SdReplacement sd;
        sd.virtual_offset = 0x20000;
        EXPECT_TRUE(place_on_fragments({{8, 8}}, 100, 2000, sd.runs, error));
        pieces.sd.push_back(sd);
        // A pack's file on the USB drive: 1500 bytes of sector 10 on.
        for (std::size_t k = 10 * 512; k < 14 * 512; ++k) g_usb[k] = static_cast<std::uint8_t>(k * 29 + 3);
        SdReplacement on_usb;
        on_usb.virtual_offset = 0x30000;
        EXPECT_TRUE(place_on_fragments({{10, 4}}, 0, 1500, on_usb.runs, error, RT_KIND_USB));
        pieces.sd.push_back(on_usb);
        // A relocated file: the game's bytes from elsewhere in the partition.
        DiscReplacement d;
        d.virtual_offset = 0x40000;
        d.disc_offset = 0x123450;
        d.length = 0x1000;
        pieces.disc.push_back(d);
        EXPECT_TRUE(pieces.needs_usb());
        const std::uint32_t table_address = Low(out) + 0x48000;
        std::vector<std::uint8_t> payload;
        EXPECT_TRUE(build_payload(pieces, table_address, 0, 9, payload, error));
        EXPECT_TRUE(payload.size() < 0x18000);
        std::memcpy(out + 0x48000, payload.data(), payload.size());
        ctx.table = table_address;
        ctx.usb_fd = kUsbFd;
        // The records' bounce buffers, which the table's card and drive runs use.
        for (std::uint32_t i = 0; i < RT_MAX_PENDING; ++i) ctx.pending[i].bounce = Low(out + 0x60000) + i * RT_BOUNCE_BYTES;  // one /dev/usb2 handle for packs and an RVZ alike
        overlays.push_back({0x10000, m.bytes});
        overlays.push_back({0x20000, std::vector<std::uint8_t>(g_card.begin() + 8 * 512 + 100,
                                                               g_card.begin() + 8 * 512 + 2100)});
        overlays.push_back({0x30000, std::vector<std::uint8_t>(g_usb.begin() + 10 * 512, g_usb.begin() + 10 * 512 + 1500)});
        std::vector<std::uint8_t> moved(0x1000);
        EXPECT_TRUE(image->read_partition(0, 0x123450, moved.data(), moved.size()));
        overlays.push_back({0x40000, moved});
    }
    std::vector<std::uint8_t> want(0x40000);
    std::uint64_t seed = 0x9E3779B97F4A7C15ull;
    auto next = [&seed]() {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return seed;
    };
    auto check = [&](std::uint64_t offset, std::uint32_t length) {
        std::memset(out, 0xEE, length + 64);
        const std::int32_t res = RuntimeRead(ctx, offset, length, out);
        EXPECT_EQ(res, RT_DI_SUCCESS);
        EXPECT_TRUE(image->read_partition(0, offset, want.data(), length));
        for (const Overlay& o : overlays) {
            const std::uint64_t from = std::max(offset, o.at);
            const std::uint64_t to = std::min(offset + length, o.at + o.bytes.size());
            if (from < to) std::memcpy(want.data() + (from - offset), o.bytes.data() + (from - o.at), to - from);
        }
        const bool same = std::memcmp(out, want.data(), length) == 0;
        if (!same) std::cerr << name << ": read at 0x" << std::hex << offset << " + 0x" << length << std::dec
                             << " differs (last error " << st.last_error << ")" << std::endl;
        EXPECT_TRUE(same);
        EXPECT_EQ(out[length], 0xEE);
    };
    // The start (the boot and FST segment), the split, the end, then
    // random reads of every size a game makes, small ones in a row.
    check(0, 0x440);
    if (mod) {
        // Every edge of every replacement, and one read over all of them.
        check(0x10000 - 0x20, 0x340);
        check(0x1FF00, 0x900);
        check(0x2FFE0, 0x800);
        check(0x3F000, 0x3000);
        check(0x8000, 0x38000);
    }
    if (table.split_kib < table.data_kib) check(std::uint64_t(table.split_kib) * 1024 - 0x100, 0x200);  // an ISO has no split
    check(size - 0x8000, 0x8000);
    for (int i = 0; i < 60; ++i) {
        const std::uint32_t length = static_cast<std::uint32_t>(next() % 0x3FFE0 + 0x20) & ~31u;
        const std::uint64_t offset = (next() % (size - length)) & ~std::uint64_t(3);
        check(offset, length);
        if (i % 10 == 0) check(offset + length, 0x20);  // the next read, from the cached group
    }
    EXPECT_EQ(st.failures, 0u);
    EXPECT_TRUE(st.groups_loaded > 0);
    EXPECT_EQ(g_usb_reads != 0, usb || mod);  // the groups come from the drive holding the RVZ
    EXPECT_TRUE(g_largest_request >= 1 && g_largest_request <= std::min(piece, usb ? RT_RVZ_USB_REQUEST_SECTORS : RT_RVZ_REQUEST_SECTORS));

    // Past the partition's data: the drive's refusal, as a layer check expects.
    EXPECT_EQ(RuntimeRead(ctx, size - 0x20, 0x40, out), RT_DI_ERROR);
    EXPECT_EQ(st.past_end, 1u);
    EXPECT_EQ(RuntimeRead(ctx, size + 0x8000, 0x20, out), RT_DI_ERROR);

    // A second read while one is being served: refused, the first unharmed.
    {
        std::uint32_t cmd1[8] = {0x71000000, 0x800, 0, 0, 0, 0, 0, 0};
        std::uintptr_t args1[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(cmd1), 0x20,
                                   reinterpret_cast<std::uintptr_t>(out), 0x800, kGameCallback, 0x80006000};
        std::uint32_t r1 = 0xFFFF;
        EXPECT_EQ(rt_on_ioctl_async(&ctx, args1, &r1), 1);
        rt_pending* first = g_record;
        std::uint32_t cmd2[8] = {0x71000000, 0x20, 0x100, 0, 0, 0, 0, 0};
        std::uintptr_t args2[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(cmd2), 0x20,
                                   reinterpret_cast<std::uintptr_t>(out + 0x1000), 0x20, kGameCallback, 0x80006000};
        std::uint32_t r2 = 0;
        EXPECT_EQ(rt_on_ioctl_async(&ctx, args2, &r2), 1);
        EXPECT_EQ(r2, 0xFFFFFFFFu);
        EXPECT_EQ(st.busy_refusals, 1u);
        std::uintptr_t cb = 0;
        std::uintptr_t ud = 0;
        for (int step = 0; step < 1000 && cb == 0; ++step) {
            std::int32_t res = 0;
            rt_on_di_complete(&ctx, &res, first, &cb, &ud);
            if (cb != 0) EXPECT_EQ(res, RT_DI_SUCCESS);
        }
        EXPECT_EQ(cb, kGameCallback);
        EXPECT_TRUE(image->read_partition(0, 0, want.data(), 0x800));
        EXPECT_EQ(std::memcmp(out, want.data(), 0x800), 0);
        EXPECT_EQ(st.busy, 0u);
    }

    // An SD failure: the read fails, and the next one still works.
    {
        st.cached_group = RT_RVZ_NO_GROUP;
        std::uint32_t cmd[8] = {0x71000000, 0x20, static_cast<std::uint32_t>((size / 2) >> 2), 0, 0, 0, 0, 0};
        std::uintptr_t args[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(cmd), 0x20,
                                  reinterpret_cast<std::uintptr_t>(out), 0x20, kGameCallback, 0x80006000};
        std::uint32_t r = 0;
        EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &r), 1);
        rt_pending* rec = g_record;
        std::int32_t res = 0;
        std::uintptr_t cb = 0;
        std::uintptr_t ud = 0;
        rt_on_di_complete(&ctx, &res, rec, &cb, &ud);  // the null round trip: the first request goes out
        EXPECT_EQ(cb, 0u);
        res = -4;                                     // which the card refuses
        rt_on_di_complete(&ctx, &res, rec, &cb, &ud);
        EXPECT_EQ(cb, kGameCallback);
        EXPECT_EQ(res, RT_DI_ERROR);
        check(size / 2, 0x20);
    }

    // On /dev/sdio/slot0 a read of the card waits while a savegame
    // command wants the card (null round trips), then goes out.
    if (!d2x && !usb && !mod) {
        std::uint8_t* fs_bytes = LowBuffer(sizeof(rt_fs_state));
        EXPECT_TRUE(fs_bytes != nullptr);
        if (fs_bytes != nullptr) {
            std::memset(fs_bytes, 0, sizeof(rt_fs_state));
            rt_fs_state& fs = *reinterpret_cast<rt_fs_state*>(fs_bytes);
            fs.card_rca = 7;
            fs.card_wanted = 1;
            ctx.fs_state = Low(&fs);
            ctx.flags |= RT_FLAG_FS;
            st.cached_group = RT_RVZ_NO_GROUP;
            st.entry_sector = RT_RVZ_NO_GROUP;
            const std::uint64_t at = (size / 3) & ~std::uint64_t(3);
            std::uint32_t cmd[8] = {0x71000000, 0x40, static_cast<std::uint32_t>(at >> 2), 0, 0, 0, 0, 0};
            std::uintptr_t args[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(cmd), 0x20,
                                      reinterpret_cast<std::uintptr_t>(out), 0x40, kGameCallback, 0x80006000};
            std::uint32_t r = 0;
            std::memset(out, 0xEE, 0x40);
            EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &r), 1);
            rt_pending* rec = g_record;
            std::int32_t res = 0;
            std::uintptr_t cb = 0;
            std::uintptr_t ud = 0;
            const unsigned trips0 = g_status_trips;
            for (int i = 0; i < 3; ++i) {
                res = 0;
                rt_on_di_complete(&ctx, &res, rec, &cb, &ud);  // the start, then waits: another wait each time
                EXPECT_EQ(cb, 0u);
                EXPECT_EQ(rec->phase, RT_PHASE_RVZ_WAIT);
            }
            EXPECT_EQ(g_status_trips, trips0 + 3);
            fs.card_wanted = 0;  // the savegame command is over
            for (int step = 0; step < 1000 && cb == 0; ++step) {
                res = 0;
                rt_on_di_complete(&ctx, &res, rec, &cb, &ud);
                EXPECT_TRUE(cb != 0 || rec->phase != RT_PHASE_RVZ_WAIT);
            }
            EXPECT_EQ(cb, kGameCallback);
            EXPECT_EQ(res, RT_DI_SUCCESS);
            EXPECT_TRUE(image->read_partition(0, at, want.data(), 0x40));
            EXPECT_EQ(std::memcmp(out, want.data(), 0x40), 0);
            ctx.flags &= ~RT_FLAG_FS;
            ctx.fs_state = 0;
        }
    }

    if (full_table) {
        // Removing the final piece must refuse its sector without
        // reaching outside the compact state allocation.
        st.table_extent_count--;
        st.cached_group = RT_RVZ_NO_GROUP;
        st.entry_sector = RT_RVZ_NO_GROUP;
        EXPECT_EQ(RuntimeRead(ctx, 0, 0x20, out), RT_DI_ERROR);
    }
    EXPECT_TRUE(std::all_of(guard, guard + 32, [](std::uint8_t byte) { return byte == 0xA5; }));
    rt_host_ioctlv_async = nullptr;
    rt_host_ioctl_async = nullptr;
#if defined(_WIN32) || defined(__CYGWIN__)
    VirtualFree(low, 0, MEM_RELEASE);
#elif defined(__linux__)
    munmap(low, low_bytes);
#endif
}

// Model IOS's timed poll separately from nonblocking socket calls. A silent
// server consumes the supplied timeout in one poll, without a wall-clock wait.
struct NetworkReply {
    rt_rvz_state* state = nullptr;
    std::vector<std::uint8_t> data;
    std::vector<std::uint8_t> sent;
    std::vector<std::uint64_t> read_offsets;  // each READ's offset, as sent
    std::vector<std::uint8_t> reply;
    std::size_t received = 0;
    unsigned send_waits = 0;
    unsigned recv_waits = 0;
    unsigned interim_replies = 0;
    unsigned calls = 0;
    unsigned sends = 0;
    unsigned recvs = 0;
    unsigned early_polls = 0;
    std::vector<std::uint32_t> poll_events;
    std::vector<std::uint32_t> poll_timeouts;
    std::uint32_t ready_event = 0;
    std::uint32_t send_delay_ms = 0;
    std::uint32_t recv_delay_ms = 0;
    std::uint32_t poll_delay_ms = 0;
    std::uint32_t eagain_ticks = 60750u * 125;
    std::uint32_t socket_ticks = 0;
    std::uint32_t hangup = 0;
    std::uint32_t hangup_on_recv = 0;  // reported, alone, on every wait for the reply
    std::uint32_t delay_each_read_ms = 0;  // the share's think time before each READ's reply
    std::int32_t poll_error = 0;
    std::int32_t poll_queue_error = 0;
    std::int32_t send_queue_error = 0;
    std::size_t refuse_send_after = 0;
    std::int32_t recv_queue_error = 0;
    std::size_t stall_send_after = 0;
    std::size_t stall_recv_after = 0;
    std::uint32_t send_chunk = RTNET_REQUEST_BYTES;
    std::uint32_t recv_chunk = RTNET_MAX_READ;
    std::uint32_t reply_limit = RTNET_MAX_READ;
    std::vector<std::uint32_t> read_lengths;
    std::uint64_t data_bytes = 0;
    bool silent = false;
    bool send_silent = false;
    bool silence_after_eagain = false;
    bool unwanted_event = false;
    bool unwanted_at_deadline = false;
    bool closed = false;
    bool adapter_timing = false;
    unsigned ahead_before_decode = 0;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> read_intervals;
};
NetworkReply g_network;
constexpr std::uint32_t kNetFd = 12;

// SMB signing (#715): when on, the runtime's SMB2 connection gets the
// loader's CMAC context, and the fake share checks each READ's signature
// with the menu's own signing code (src/net/smbsign.cpp, a separate
// implementation) and signs its final replies with it.
struct NetSigning {
    bool on = false;
    riftwii::netshare::SmbKey key{};
    rtaes_cmac context{};
    unsigned checked = 0;     // signed READs the share accepted
    unsigned bad = 0;         // READs that came unsigned or wrongly signed
    bool tamper = false;      // flip a data byte after signing
    bool unsigned_reply = false;
};
NetSigning g_signing;

rtaes_cmac* NetSignContext(std::uint32_t protocol) {
    return g_signing.on && protocol == RTNET_SMB2 ? &g_signing.context : nullptr;
}

// The bytes the current READ asks for: from the start of the piece being
// fetched, as many as the runtime wants.
// The offset and length the READ on the wire asks for: SMB2's READ body
// (count at 4, offset at 8, little endian), NFS's READ4args at the end of
// the call (offset, then count, big endian).
std::vector<std::uint8_t> NetReadData() {
    const std::vector<std::uint8_t>& rq = g_network.sent;
    std::uint64_t offset = 0;
    std::uint32_t length = 0;
    if (g_network.state->net.protocol == RTNET_SMB2) {
        for (int i = 7; i >= 0; --i) offset = offset << 8 | rq[4 + 64 + 8 + i];
        for (int i = 3; i >= 0; --i) length = length << 8 | rq[4 + 64 + 4 + i];
    } else {
        const std::size_t at = rq.size() - 12;
        for (int i = 0; i < 8; ++i) offset = offset << 8 | rq[at + i];
        for (int i = 0; i < 4; ++i) length = length << 8 | rq[at + 8 + i];
    }
    g_network.read_offsets.push_back(offset);
    g_network.read_lengths.push_back(length);
    if (offset >= g_network.data.size()) return {};
    const std::size_t start = static_cast<std::size_t>(offset);
    const std::size_t count = std::min<std::size_t>({length, g_network.reply_limit, g_network.data.size() - start});
    g_network.data_bytes += count;
    if (g_network.adapter_timing) {
        const std::uint32_t duration_ms = 5u + static_cast<std::uint32_t>((count + 999u) / 1000u);
        g_network.recv_delay_ms = duration_ms;
        g_network.read_intervals.emplace_back(rt_host_rvz_ticks,
                                               rt_host_rvz_ticks + duration_ms * 60750u);
    }
    return std::vector<std::uint8_t>(g_network.data.begin() + static_cast<std::ptrdiff_t>(start),
                                     g_network.data.begin() + static_cast<std::ptrdiff_t>(start + count));
}

void NetPutLe32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

void NetAppendSmbReply(std::uint32_t status, bool interim) {
    const std::uint64_t id = g_network.state->net.expect_id;
    const std::size_t start = g_network.reply.size();
    const std::vector<std::uint8_t> data = interim ? std::vector<std::uint8_t>() : NetReadData();
    const std::size_t body = interim ? 9 : 16 + data.size();
    std::vector<std::uint8_t> reply(4 + 64 + body, 0);
    SetBe32(reply, 0, static_cast<std::uint32_t>(reply.size() - 4));
    reply[4] = 0xFE;
    reply[5] = 'S';
    reply[6] = 'M';
    reply[7] = 'B';
    reply[8] = 64;
    NetPutLe32(reply, 12, status);
    reply[16] = 8;  // READ
    NetPutLe32(reply, 20, interim ? 3 : 1);
    NetPutLe32(reply, 28, static_cast<std::uint32_t>(id));
    NetPutLe32(reply, 32, static_cast<std::uint32_t>(id >> 32));
    reply[68] = interim ? 9 : 17;
    if (!interim) {
        reply[70] = 80;
        NetPutLe32(reply, 72, static_cast<std::uint32_t>(data.size()));
        std::copy(data.begin(), data.end(), reply.begin() + 84);
        if (g_signing.on && !g_signing.unsigned_reply) {
            riftwii::netshare::smb2_sign(reply.data() + 4, reply.size() - 4, g_signing.key);
            if (g_signing.tamper) reply[reply.size() - 1] ^= 1;
        }
    }
    g_network.reply.resize(start + reply.size());
    std::copy(reply.begin(), reply.end(), g_network.reply.begin() + start);
}

void NetBuildReply() {
    g_network.reply.clear();
    g_network.received = 0;
    if (g_network.delay_each_read_ms != 0) g_network.recv_delay_ms = g_network.delay_each_read_ms;
    if (g_network.state->net.protocol == RTNET_SMB2) {
        for (unsigned i = 0; i < g_network.interim_replies; ++i) {
            NetAppendSmbReply(0x103, true);
        }
        NetAppendSmbReply(0, false);
        return;
    }
    const std::vector<std::uint8_t> data = NetReadData();
    auto& reply = g_network.reply;
    const std::size_t padding = (4 - (data.size() % 4)) % 4;
    reply.assign(64 + data.size() + padding, 0);
    SetBe32(reply, 0, 0x80000000u | static_cast<std::uint32_t>(reply.size() - 4));
    SetBe32(reply, 4, static_cast<std::uint32_t>(g_network.state->net.expect_id));
    SetBe32(reply, 8, 1);   // RPC REPLY, accepted, empty verifier, SUCCESS
    SetBe32(reply, 36, 2);  // COMPOUND: PUTFH and READ
    SetBe32(reply, 40, 22);
    SetBe32(reply, 48, 25);
    SetBe32(reply, 60, static_cast<std::uint32_t>(data.size()));
    std::copy(data.begin(), data.end(), reply.begin() + 64);
}

std::int32_t NetworkIoctl(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t* in,
                          std::uint32_t in_len, std::uint32_t out, std::uint32_t out_len,
                          std::uint32_t callback, rt_pending* record) {
    EXPECT_EQ(fd, kNetFd);
    EXPECT_EQ(ioctl, 11u);
    EXPECT_EQ(in_len, 8u);
    EXPECT_EQ(out_len, 12u);  // one IOS pollsd, not the padded allocation's size
    EXPECT_EQ(callback, kCompleteEntry);
    EXPECT_EQ(record->phase, RT_PHASE_NET_POLL);
    EXPECT_EQ(in, g_network.state->net_params);
    EXPECT_EQ(out, Low(g_network.state->net_poll));
    EXPECT_EQ(Low(in) % 32, 0u);
    EXPECT_EQ(out % 32, 0u);
    EXPECT_EQ(in[0], 0u);  // high word of the 64-bit timeout
    const std::uint32_t timeout_ms = in[1];
    const std::uint32_t elapsed = rt_host_rvz_ticks - g_network.state->net_start_ticks;
    EXPECT_TRUE(elapsed < RT_RVZ_NET_READ_TICKS);
    EXPECT_EQ(timeout_ms, (RT_RVZ_NET_READ_TICKS - elapsed + 60749u) / 60750u);
    EXPECT_TRUE(timeout_ms >= 1 && timeout_ms <= 10000);
    auto* poll = reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(out));
    EXPECT_EQ(poll[0], 5u);
    EXPECT_EQ(poll[2], 0u);  // no stale readiness from the last completion
    const std::uint32_t events = poll[1];
    EXPECT_TRUE(events == 3u || events == 8u);  // Wii POLLIN / POLLOUT
    g_network.poll_events.push_back(events);
    g_network.poll_timeouts.push_back(timeout_ms);
    g_network.ready_event = 0;
    g_record = record;
    ++g_issued;
    ++g_network.calls;
    if (g_network.poll_queue_error != 0) return g_network.poll_queue_error;
    g_async_result = g_network.poll_error;
    if (g_async_result < 0) return 0;
    if (g_network.hangup != 0) {
        // A closed or failed socket with nothing left to read or send: the
        // error bit alone (readiness with it would hand over what is left).
        poll[2] = g_network.hangup;
        g_async_result = 1;
        return 0;
    }
    const bool sending = events == 8u;
    if (!sending && g_network.hangup_on_recv != 0) {
        // The share closed after its reply: the hang-up alone, with what it
        // sent (if anything) still waiting to be received.
        poll[2] = g_network.hangup_on_recv;
        g_network.ready_event = events;
        g_async_result = 1;
        return 0;
    }
    const bool silent = sending ? g_network.send_silent && g_network.sent.size() >= g_network.stall_send_after
                                : g_network.silent && g_network.received >= g_network.stall_recv_after;
    auto& initial_delay = sending ? g_network.send_delay_ms : g_network.recv_delay_ms;
    const std::uint32_t delay_ms = initial_delay + g_network.poll_delay_ms;
    initial_delay = 0;
    if (silent || delay_ms >= timeout_ms || g_network.unwanted_at_deadline) {
        rt_host_rvz_ticks += timeout_ms * 60750u;
        poll[2] = g_network.unwanted_at_deadline ? (sending ? 3u : 8u) : 0;
        g_async_result = g_network.unwanted_at_deadline ? 1 : 0;
        return 0;
    }
    if (g_async_clock) {
        g_ready_ticks = rt_host_rvz_ticks + delay_ms * 60750u;
    } else {
        rt_host_rvz_ticks += delay_ms * 60750u;
    }
    if (g_network.early_polls != 0) {
        --g_network.early_polls;
        poll[2] = g_network.unwanted_event ? (sending ? 3u : 8u) : 0;
        g_async_result = g_network.unwanted_event ? 1 : 0;
        return 0;
    }
    poll[2] = events;
    g_network.ready_event = events;
    g_async_result = 1;
    return 0;
}

std::int32_t NetworkIoctlv(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t in_count,
                           std::uint32_t out_count, rt_ioctlv* vec, std::uint32_t callback, rt_pending* record) {
    g_async_result = 0;
    if (fd != kNetFd) {
        if (g_async_clock) g_ready_ticks = rt_host_rvz_ticks;
        return RvzIoctlv(fd, ioctl, in_count, out_count, vec, callback, record);
    }
    EXPECT_EQ(callback, kCompleteEntry);
    g_record = record;
    ++g_issued;
    ++g_network.calls;
    rt_host_rvz_ticks += g_network.socket_ticks;
    if (g_async_clock) g_ready_ticks = rt_host_rvz_ticks;
    const unsigned params_index = ioctl == 13 ? 1 : 0;
    const auto* params = reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[params_index].data));
    EXPECT_EQ(params[0], 5u);
    EXPECT_EQ(params[1], 4u);  // IOS's per-call nonblocking flag, on every call
    if (ioctl == 13) {
        if (g_network.send_queue_error != 0 && g_network.state->net_sent >= g_network.refuse_send_after) {
            return g_network.send_queue_error;
        }
        EXPECT_TRUE(g_network.ready_event == 8u ||
                    (g_network.state->net_ahead != 0 && g_network.state->net_sent == 0));
        g_network.ready_event = 0;
        ++g_network.sends;
        if (g_network.state->net_ahead != 0 && g_network.state->net_sent == 0 &&
            g_network.state->cached_group == RT_RVZ_NO_GROUP) {
            ++g_network.ahead_before_decode;
        }
        // A new request (the next READ of the same disc read) starts over.
        if (g_network.state->net_sent == 0) {
            EXPECT_TRUE(g_network.reply.empty() || g_network.received == g_network.reply.size());
            const auto& state = *g_network.state;
            const std::uint64_t target = state.fetch_target;
            const std::uint64_t end = target + state.fetch_sectors * RT_SECTOR_BYTES;
            for (const auto& cache : state.net_cache) {
                EXPECT_TRUE(cache.bytes == 0 || end <= cache.target || target >= cache.target + cache.bytes);
            }
            g_network.sent.clear();
        }
        EXPECT_EQ(in_count, 2u);
        EXPECT_EQ(out_count, 0u);
        if (g_network.send_waits != 0) {
            --g_network.send_waits;
            rt_host_rvz_ticks += g_network.eagain_ticks;
            if (g_network.silence_after_eagain) g_network.send_silent = true;
            g_async_result = -6;
            return 0;
        }
        const std::uint32_t count = std::min(vec[0].len, g_network.send_chunk);
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(vec[0].data));
        g_network.sent.insert(g_network.sent.end(), bytes, bytes + count);
        g_async_result = static_cast<std::int32_t>(count);
        if (g_network.sent.size() == g_network.state->net_request_len) {
            EXPECT_TRUE(std::equal(g_network.sent.begin(), g_network.sent.end(), g_network.state->net_request));
            if (g_signing.on && g_network.state->net.protocol == RTNET_SMB2) {
                const bool flagged = (g_network.sent[4 + 16] & 8) != 0;
                if (flagged && riftwii::netshare::smb2_signature_valid(g_network.sent.data() + 4,
                                                                      g_network.sent.size() - 4, g_signing.key)) {
                    ++g_signing.checked;
                } else {
                    ++g_signing.bad;
                }
            } else if (g_network.state->net.protocol == RTNET_SMB2) {
                // Without signing the request is as it always was.
                EXPECT_EQ(g_network.sent[4 + 16] & 8, 0);
                for (unsigned i = 0; i < 16; ++i) EXPECT_EQ(g_network.sent[4 + 48 + i], 0);
            }
            NetBuildReply();
        }
        return 0;
    }
    EXPECT_EQ(ioctl, 12u);
    if (g_network.recv_queue_error != 0) return g_network.recv_queue_error;
    EXPECT_EQ(g_network.ready_event, 3u);
    g_network.ready_event = 0;
    ++g_network.recvs;
    EXPECT_EQ(in_count, 1u);
    EXPECT_EQ(out_count, 2u);
    if (g_network.recv_waits != 0) {
        --g_network.recv_waits;
        rt_host_rvz_ticks += g_network.eagain_ticks;
        if (g_network.silence_after_eagain) g_network.silent = true;
        g_async_result = -6;
        return 0;
    }
    if (g_network.closed) return 0;
    const std::size_t count = std::min<std::size_t>({vec[1].len, g_network.recv_chunk,
                                                     g_network.reply.size() - g_network.received});
    std::memcpy(reinterpret_cast<void*>(static_cast<std::uintptr_t>(vec[1].data)),
                g_network.reply.data() + g_network.received, count);
    g_network.received += count;
    g_async_result = static_cast<std::int32_t>(count);
    return 0;
}

void TestRuntimeNetwork() {
    enum class Reply {
        Normal, Silent, Slow, SendSlow, RecvAgain, SendAgain, RecvAgainStalled, SendAgainStalled,
        SendStalled, SendSplit, Fragmented,
        RecvPartStalled, SendPartStalled, FragmentDeadline, Interim, Late, Closed,
        Hangup, PollEventError, PollInvalid, PollError, PollQueueError, SendQueueError,
        PartialSendQueueError, RecvQueueError,
        EarlyEmpty, Unwanted, UnwantedDeadline, LastMillisecond,
        HangupWithReply, HangupEmpty, HangupAgain, TwoReads, Encrypted, Tampered, UnsignedReply
    };
    unsigned cases = 0;
    for (const auto protocol : {RTNET_SMB2, RTNET_NFS4}) {
        for (const auto kind : {Reply::Normal, Reply::Silent, Reply::Slow, Reply::SendSlow,
                                Reply::RecvAgain, Reply::SendAgain, Reply::RecvAgainStalled, Reply::SendAgainStalled,
                                Reply::SendStalled, Reply::SendSplit, Reply::Fragmented, Reply::RecvPartStalled,
                                Reply::SendPartStalled, Reply::FragmentDeadline, Reply::Interim, Reply::Late,
                                Reply::Closed, Reply::Hangup, Reply::PollEventError, Reply::PollInvalid,
                                Reply::PollError, Reply::PollQueueError, Reply::SendQueueError,
                                Reply::PartialSendQueueError, Reply::RecvQueueError,
                                Reply::EarlyEmpty, Reply::Unwanted, Reply::UnwantedDeadline, Reply::LastMillisecond,
                                Reply::HangupWithReply, Reply::HangupEmpty, Reply::HangupAgain, Reply::TwoReads,
                                Reply::Encrypted, Reply::Tampered, Reply::UnsignedReply}) {
            if (kind == Reply::Interim && protocol != RTNET_SMB2) continue;
            const bool signature_case = kind == Reply::Tampered || kind == Reply::UnsignedReply;
            if (signature_case && (!g_signing.on || protocol != RTNET_SMB2)) continue;
            // Repeat across the low time-base word's wrap, as on a running Wii.
            for (const std::uint32_t start : {0u, 0xF0000000u}) {
                constexpr std::size_t allocation = 0x40000;
                std::uint8_t* low = LowBuffer(allocation);
                EXPECT_TRUE(low != nullptr);
                if (low == nullptr) return;
                std::memset(low, 0, allocation);
                auto& ctx = *reinterpret_cast<rt_context*>(low);
                auto& st = *reinterpret_cast<rt_rvz_state*>(low + 0x10000);
                std::uint8_t* out = low + 0x30000;
                ctx.magic = RT_CONTEXT_MAGIC;
                ctx.complete_entry = kCompleteEntry;
                ctx.ioctlv_async = 0x8019445C;
                ctx.di_read_entry = 0x80195560;
                ctx.sdio_fd = 9;
                ctx.sdio_sdhc = RT_SD_D2X;
                ctx.rvz_state = Low(&st);
                st.magic = RT_RVZ_MAGIC;
                st.data_kib = 31;
                st.group_kib = 31;
                st.split_kib = 31;
                st.first_groups = 1;
                st.group_count = 1;
                st.group_buffer = Low(low + 0x20000);
                st.group_bytes = 0x8000;
                st.cached_group = RT_RVZ_NO_GROUP;
                st.entry_sector = 0;  // the table already holds one raw group at file offset 0
                auto* entry = reinterpret_cast<std::uint8_t*>(st.entries);
                entry[6] = 0x7C;     // stored size 31 KiB, big endian
                st.on_net = 1;
                st.net_fd = kNetFd;
                st.net_file_bytes = 31 * 1024;
                st.net_max_read = RTNET_MAX_READ;
                st.net.protocol = protocol;
                st.net.socket = 5;
                st.net.fh_len = 28;
                st.net.sign = NetSignContext(protocol);
                st.net.sign_hook = st.net.sign != nullptr ? rtsign_hook : nullptr;
                g_network = NetworkReply{};
                g_network.state = &st;
                g_network.data.resize(31 * 1024);
                for (std::size_t i = 0; i < g_network.data.size(); ++i) {
                    g_network.data[i] = static_cast<std::uint8_t>(i * 7 + 1);
                }
                g_network.silent = kind == Reply::Silent;
                g_network.closed = kind == Reply::Closed;
                g_signing.tamper = kind == Reply::Tampered;
                g_signing.unsigned_reply = kind == Reply::UnsignedReply;
                if (kind == Reply::Slow) g_network.recv_delay_ms = 9000;
                if (kind == Reply::SendSlow) g_network.send_delay_ms = 9000;
                if (kind == Reply::RecvAgain) g_network.recv_waits = 1;
                if (kind == Reply::SendAgain) g_network.send_waits = 1;
                if (kind == Reply::RecvAgainStalled || kind == Reply::SendAgainStalled) {
                    g_network.silence_after_eagain = true;
                    g_network.recv_waits = kind == Reply::RecvAgainStalled ? 1 : 0;
                    g_network.send_waits = kind == Reply::SendAgainStalled ? 1 : 0;
                }
                if (kind == Reply::SendStalled || kind == Reply::SendPartStalled) {
                    g_network.send_silent = true;
                    if (kind == Reply::SendPartStalled) {
                        g_network.send_chunk = 32;
                        g_network.stall_send_after = 32;
                    }
                }
                if (kind == Reply::SendSplit) {
                    g_network.send_chunk = 32;
                    g_network.poll_delay_ms = 100;
                }
                if (kind == Reply::Fragmented || kind == Reply::FragmentDeadline || kind == Reply::RecvPartStalled) {
                    g_network.recv_chunk = 4096;
                    g_network.poll_delay_ms = kind == Reply::FragmentDeadline ? 1250 : 100;
                }
                if (kind == Reply::RecvPartStalled) {
                    g_network.silent = true;
                    g_network.stall_recv_after = 4096;
                }
                if (kind == Reply::Interim) {
                    g_network.interim_replies = 8;
                    g_network.poll_delay_ms = 625;
                }
                // A socket call completes exactly at the limit: even a positive
                // result must fail once this READ's deadline has passed.
                if (kind == Reply::Late) g_network.socket_ticks = RT_RVZ_NET_READ_TICKS / 4;
                if (kind == Reply::Hangup) g_network.hangup = 0x40;
                if (kind == Reply::HangupWithReply || kind == Reply::HangupEmpty || kind == Reply::HangupAgain) {
                    g_network.hangup_on_recv = 0x40;
                }
                if (kind == Reply::HangupEmpty) g_network.closed = true;
                if (kind == Reply::HangupAgain) g_network.recv_waits = 1;
                if (kind == Reply::TwoReads) {
                    // The 31 KiB group takes two READs, and the share thinks
                    // six seconds before each reply: twelve in all, but each
                    // READ has its own ten.
                    st.net_max_read = 16 * 1024;
                    g_network.delay_each_read_ms = 6000;
                }
                // An ISO's cluster: 0x8000 bytes as on the disc, which the
                // runtime decrypts into the 31 KiB the game reads.
                std::vector<std::uint8_t> encrypted_plain;
                if (kind == Reply::Encrypted) {
                    std::uint8_t title_key[16];
                    const std::vector<std::uint8_t> disc = MakeDisc(encrypted_plain, title_key);
                    const std::size_t first = kDiscPartition + kDiscDataAt;
                    g_network.data.assign(disc.begin() + first, disc.begin() + first + kClusterBytes);
                    encrypted_plain.resize(kClusterData);
                    entry[4] = 0x20;  // stored size 0x8000, encrypted
                    entry[6] = 0x80;
                    st.net_file_bytes = kClusterBytes;
                    st.stored_buffer = Low(low + 0x28000);
                    st.stored_bytes = kClusterBytes;
                    st.dctx_buffer = Low(low + 0x3C000);
                    st.dctx_bytes = RTAES_WORKSPACE_BYTES;
                    std::copy(title_key, title_key + 16, st.title_key);
                }
                if (kind == Reply::PollEventError) g_network.hangup = 0x20;
                if (kind == Reply::PollInvalid) g_network.hangup = 0x80;
                if (kind == Reply::PollError) g_network.poll_error = -15;
                if (kind == Reply::PollQueueError) g_network.poll_queue_error = -22;
                if (kind == Reply::SendQueueError || kind == Reply::PartialSendQueueError) {
                    g_network.send_queue_error = -22;
                    if (kind == Reply::PartialSendQueueError) {
                        g_network.send_chunk = 16;
                        g_network.refuse_send_after = 16;
                    }
                }
                if (kind == Reply::RecvQueueError) g_network.recv_queue_error = -22;
                if (kind == Reply::EarlyEmpty || kind == Reply::Unwanted) {
                    g_network.early_polls = 1;
                    g_network.unwanted_event = kind == Reply::Unwanted;
                    g_network.poll_delay_ms = 100;
                }
                if (kind == Reply::UnwantedDeadline) g_network.unwanted_at_deadline = true;
                if (kind == Reply::LastMillisecond) {
                    g_network.recv_waits = 1;
                    g_network.eagain_ticks = RT_RVZ_NET_READ_TICKS - 1;
                    g_network.silence_after_eagain = true;
                }
                rt_host_rvz_ticks = start;
                rt_host_ioctlv_async = &NetworkIoctlv;
                rt_host_ioctl_async = &NetworkIoctl;
                g_d2x = true;
                const bool success = kind == Reply::Normal || kind == Reply::Slow || kind == Reply::SendSlow ||
                                     kind == Reply::RecvAgain || kind == Reply::SendAgain ||
                                     kind == Reply::SendSplit || kind == Reply::Fragmented ||
                                     kind == Reply::EarlyEmpty || kind == Reply::Unwanted ||
                                     kind == Reply::HangupWithReply || kind == Reply::TwoReads ||
                                     kind == Reply::Encrypted;
                const bool closed = kind == Reply::Closed || kind == Reply::Hangup ||
                                    kind == Reply::PollEventError || kind == Reply::PollInvalid ||
                                    kind == Reply::HangupEmpty || kind == Reply::HangupAgain;
                const unsigned reads_per_disc_read = kind == Reply::TwoReads ? 2u : 1u;
                std::int32_t failure = closed ? RTNET_ERR_CLOSED : RTNET_ERR_TIMEOUT;
                if (kind == Reply::PollError) failure = -15;
                const bool refused_before_send = kind == Reply::PollQueueError || kind == Reply::SendQueueError;
                if (refused_before_send || kind == Reply::PartialSendQueueError) failure = -22;
                if (kind == Reply::RecvQueueError) failure = -1;
                if (signature_case) failure = RTNET_ERR_SIGNATURE;
                // Two READs: a disc read across the pieces' seam at 16 KiB.
                const std::uint32_t read_bytes = kind == Reply::TwoReads ? 0x6000 : 0x400;
                const auto result = RuntimeRead(ctx, 0, read_bytes, out);
                EXPECT_EQ(result, success ? RT_DI_SUCCESS : RT_DI_ERROR);
                EXPECT_EQ(st.busy, 0u);
                EXPECT_EQ(st.net_broken, success || refused_before_send ? 0u : 1u);
                EXPECT_TRUE(g_network.calls <= 40);
                if (kind == Reply::Normal) {
                    // One readiness wait and one operation for each send/recv,
                    // independent of the time IOS spends waiting for the share.
                    EXPECT_EQ(g_network.poll_timeouts.size(), g_network.sends + g_network.recvs);
                    EXPECT_EQ(g_network.calls, 2 * (g_network.sends + g_network.recvs));
                    EXPECT_TRUE(g_network.calls <= 10);
                }
                if (kind == Reply::Silent) {
                    EXPECT_EQ(g_network.poll_events.size(), 2u);
                    EXPECT_EQ(g_network.poll_events.back(), 3u);
                    EXPECT_EQ(g_network.poll_timeouts.back(), 10000u);
                    EXPECT_EQ(g_network.sends, 1u);
                    EXPECT_EQ(g_network.recvs, 0u);
                    EXPECT_EQ(g_network.calls, 3u);
                }
                if (kind == Reply::SendStalled) {
                    EXPECT_EQ(g_network.poll_events.size(), 1u);
                    EXPECT_EQ(g_network.sends + g_network.recvs, 0u);
                    EXPECT_EQ(g_network.calls, 1u);
                }
                if (kind == Reply::RecvAgain || kind == Reply::SendAgain) {
                    const std::size_t before = kind == Reply::SendAgain ? 0 : 1;
                    EXPECT_EQ(g_network.poll_events[before], g_network.poll_events[before + 1]);
                    EXPECT_EQ(g_network.poll_timeouts[before + 1], g_network.poll_timeouts[before] - 125);
                    EXPECT_EQ(g_network.poll_timeouts.size(), g_network.sends + g_network.recvs);
                }
                if (kind == Reply::RecvAgainStalled || kind == Reply::SendAgainStalled) {
                    EXPECT_EQ(g_network.poll_timeouts.back(), 9875u);
                    EXPECT_EQ(g_network.recvs, kind == Reply::RecvAgainStalled ? 1u : 0u);
                    EXPECT_EQ(g_network.sends, 1u);
                    EXPECT_EQ(g_network.calls, kind == Reply::RecvAgainStalled ? 5u : 3u);
                }
                if (kind == Reply::EarlyEmpty || kind == Reply::Unwanted) {
                    EXPECT_EQ(g_network.poll_timeouts[1], 9900u);
                    EXPECT_EQ(g_network.poll_timeouts.size(), g_network.sends + g_network.recvs + 1);
                }
                if (kind == Reply::LastMillisecond) EXPECT_EQ(g_network.poll_timeouts.back(), 1u);
                if (kind == Reply::HangupWithReply) EXPECT_TRUE(g_network.recvs >= 1);
                if (kind == Reply::HangupEmpty || kind == Reply::HangupAgain) {
                    // One receive after the hang-up, then the read fails: no
                    // second poll that would only report the hang-up again.
                    EXPECT_EQ(g_network.recvs, 1u);
                    EXPECT_EQ(g_network.poll_events.size(), 2u);
                    EXPECT_EQ(g_network.calls, 4u);
                }
                if (kind == Reply::TwoReads) EXPECT_TRUE(rt_host_rvz_ticks - start > RT_RVZ_NET_READ_TICKS);
                if (kind == Reply::Late) EXPECT_TRUE(g_async_result > 0);
                if (kind == Reply::Fragmented) EXPECT_TRUE(g_network.recvs > 8);
                if (kind == Reply::SendSplit) EXPECT_TRUE(g_network.sends > 1);
                if (success) {
                    const std::uint8_t* expected =
                        kind == Reply::Encrypted ? encrypted_plain.data() : g_network.data.data();
                    EXPECT_EQ(std::memcmp(out, expected, read_bytes), 0);
                    EXPECT_EQ(st.net_reads, reads_per_disc_read);
                    if (kind == Reply::TwoReads) {
                        EXPECT_EQ(g_network.read_offsets.size(), 2u);
                        if (g_network.read_offsets.size() == 2) EXPECT_EQ(g_network.read_offsets[1], 16u * 1024);
                    }
                    EXPECT_EQ(st.failures, 0u);
                    // The next READ gets a fresh budget. The slow cases take
                    // total connection use past ten seconds on this second read.
                    st.cached_group = RT_RVZ_NO_GROUP;
                    std::memset(st.net_cache, 0, sizeof(st.net_cache));
                    g_network.sent.clear();
                    if (kind == Reply::Slow) g_network.recv_delay_ms = 9000;
                    if (kind == Reply::SendSlow) g_network.send_delay_ms = 9000;
                    if (kind == Reply::HangupWithReply) {
                        // The share has hung up: no reply comes for the next
                        // READ, which fails, whether at once or at the end of
                        // the stream.
                        g_network.closed = true;
                        EXPECT_EQ(RuntimeRead(ctx, 0, 0x400, out), RT_DI_ERROR);
                        EXPECT_EQ(st.net_broken, 1u);
                    } else {
                        EXPECT_EQ(RuntimeRead(ctx, 0, 0x400, out), RT_DI_SUCCESS);
                        EXPECT_EQ(st.net_reads, 2u * reads_per_disc_read);
                        EXPECT_EQ(st.net_broken, 0u);
                    }
                } else if (refused_before_send) {
                    EXPECT_EQ(st.net_last, failure);
                    EXPECT_EQ(st.failures, 1u);
                    EXPECT_EQ(g_network.read_offsets.size(), 0u);
                    EXPECT_EQ(st.net.message_id, 0u);
                    EXPECT_EQ(st.net.xid, 0u);
                    g_network.poll_queue_error = 0;
                    g_network.send_queue_error = 0;
                    EXPECT_EQ(RuntimeRead(ctx, 0, 0x400, out), RT_DI_SUCCESS);
                    EXPECT_EQ(std::memcmp(out, g_network.data.data(), 0x400), 0);
                    EXPECT_EQ(st.net_broken, 0u);
                } else {
                    EXPECT_EQ(st.net_last, failure);
                    EXPECT_EQ(st.last_error, 11u);  // existing network disc-read failure path
                    EXPECT_EQ(st.failures, 1u);
                    const unsigned calls = g_network.calls;
                    g_network.silent = false;  // even a recovered server cannot reuse this stream
                    g_network.send_waits = 0;
                    EXPECT_EQ(RuntimeRead(ctx, 0, 0x400, out), RT_DI_ERROR);
                    EXPECT_EQ(g_network.calls, calls);
                    EXPECT_EQ(st.net_broken, 1u);
                    EXPECT_EQ(st.failures, 2u);
                    EXPECT_EQ(st.busy, 0u);
                }
                ++cases;
#if defined(_WIN32) || defined(__CYGWIN__)
                VirtualFree(low, 0, MEM_RELEASE);
#elif defined(__linux__)
                munmap(low, allocation);
#endif
            }
        }
    }
    rt_host_ioctlv_async = nullptr;
    rt_host_ioctl_async = nullptr;
    rt_host_rvz_ticks = 0;
    g_async_result = 0;
    std::cout << "RVZ network deadline: " << cases << " cases checked" << std::endl;
}

// Deliver outstanding speculative completions without issuing a game read.
// With a time limit, leave a queued IOS operation pending until it is ready.
void NetworkWork(rt_context& ctx, rt_rvz_state& st, std::uint32_t milliseconds = 0) {
    const std::uint32_t until = rt_host_rvz_ticks + milliseconds * 60750u;
    for (unsigned step = 0; st.net_ahead != 0 && step < 100000; ++step) {
        if (milliseconds != 0 && g_async_clock && g_ready_ticks > until) break;
        if (g_async_clock && g_ready_ticks > rt_host_rvz_ticks) rt_host_rvz_ticks = g_ready_ticks;
        std::int32_t result = g_async_result;
        std::uintptr_t callback = 0xFFFF;
        std::uintptr_t user_data = 0;
        rt_on_di_complete(&ctx, &result, g_record, &callback, &user_data);
        EXPECT_EQ(callback, 0u);
    }
    if (milliseconds != 0 && g_async_clock) rt_host_rvz_ticks = until;
    if (milliseconds == 0) EXPECT_EQ(st.net_ahead, 0u);
}

// Exercise real image tables and bytes through the asynchronous socket
// path. Count READs on the wire as well as checking every returned byte:
// host timing alone would hide round trips on a slower Wii connection.
void CheckNetworkStream(const char* name, std::uint32_t protocol, std::uint32_t max_read,
                        std::uint32_t reply_limit, bool streaming = false, bool interleaved = false) {
    std::vector<std::uint8_t> file;
    std::unique_ptr<RvzImage> image;
    std::string error;
    const bool disc = std::string(name) == "iso" || std::string(name) == "wbfs";
    const bool wbfs = std::string(name) == "wbfs";
    if (disc) {
        std::vector<std::uint8_t> plain;
        std::uint8_t title_key[16];
        file = MakeDisc(plain, title_key, interleaved ? 1200u : streaming ? 220u : kDiscClusters);
        if (interleaved) {
            EXPECT_TRUE(std::memcmp(plain.data() + kClusterData, plain.data() + 129u * kClusterData,
                                    kClusterData) != 0);
        }
        if (wbfs) {
            const auto logical_disc = source(file);
            // A dropped block and two blocks stored out of disc order.
            // Neither boundary may be crossed by a combined READ.
            const std::size_t data = kDiscPartition + kDiscDataAt;
            std::swap_ranges(file.begin() + data + 8 * kClusterBytes,
                             file.begin() + data + 9 * kClusterBytes,
                             file.begin() + data + 10 * kClusterBytes);
            const auto map = [&file, data](std::uint64_t at, std::uint64_t length, std::uint64_t& offset) {
                if (at + length > file.size()) return false;
                offset = at;
                if (at >= data) {
                    const std::uint64_t cluster = (at - data) / kClusterBytes;
                    if (cluster == 5) return false;
                    if (cluster == 8) offset += 2 * kClusterBytes;
                    if (cluster == 10) offset -= 2 * kClusterBytes;
                }
                return true;
            };
            EXPECT_TRUE(RvzImage::open_disc(logical_disc, map, KeyReader(kTestCommonKey), true, image, error));
        } else {
            EXPECT_TRUE(OpenIso(file, kTestCommonKey, image, error));
        }
    } else {
        file = load(name);
        EXPECT_TRUE(RvzImage::open(source(file), image, error));
    }
    if (!image) return;
    RvzRuntimeTable table;
    EXPECT_TRUE(image->runtime_table(0, table, error));
    const RvzBufferSizes local_buffers = rvz_buffer_sizes(table);
    const RvzBufferSizes buffers = rvz_buffer_sizes(table, true);
    EXPECT_EQ(buffers.group, local_buffers.group);
    const auto raw_ahead = table.max_raw == 0 ? 0u : std::min((table.max_raw + 1024u + 31u) & ~31u, 65536u);
    const auto expected_stored = std::max(local_buffers.stored, disc ? 65536u : raw_ahead);
    EXPECT_EQ(buffers.stored_slot, expected_stored);
    EXPECT_EQ(buffers.stored, expected_stored <= 65536u ? expected_stored * RT_RVZ_NET_SLOTS : expected_stored);
    // The host Zstandard library needs its larger workspace. AES uses the
    // loader's exact size.
    const std::uint32_t workspace = buffers.decoder ? 0x40000 : buffers.aes ? RTAES_WORKSPACE_BYTES : 0;
    const std::uint32_t stream_bytes = static_cast<std::uint32_t>(image->partition_data_size(0));
    const std::size_t allocation = 0x20000 + buffers.stored + buffers.group + workspace + stream_bytes + 64u;
    std::uint8_t* low = LowBuffer(allocation);
    EXPECT_TRUE(low != nullptr);
    if (low == nullptr) return;
    std::memset(low, 0, allocation);
    auto& ctx = *reinterpret_cast<rt_context*>(low);
    auto& st = *reinterpret_cast<rt_rvz_state*>(low + 0x10000);
    auto* stored = low + 0x20000;
    auto* group = stored + buffers.stored;
    auto* dctx = group + buffers.group;
    const auto out_address = (Low(dctx) + workspace + 31u) & ~31u;
    auto* out = reinterpret_cast<std::uint8_t*>(static_cast<std::uintptr_t>(out_address));
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.complete_entry = kCompleteEntry;
    ctx.ioctlv_async = 0x8019445C;
    ctx.di_read_entry = 0x80195560;
    ctx.sdio_fd = 9;
    ctx.sdio_sdhc = RT_SD_D2X;
    ctx.rvz_state = Low(&st);
    st.magic = RT_RVZ_MAGIC;
    st.data_kib = table.data_kib;
    st.group_kib = table.group_kib;
    st.split_kib = table.split_kib;
    st.first_groups = table.first_groups;
    st.group_count = table.group_count;
    st.lists = table.lists;
    st.stored_buffer = Low(stored);
    st.stored_bytes = buffers.stored;
    st.net_slot_bytes = buffers.stored_slot;
    st.group_buffer = Low(group);
    st.group_bytes = buffers.group;
    st.dctx_buffer = Low(dctx);
    st.dctx_bytes = workspace;
    std::copy(table.title_key.begin(), table.title_key.end(), st.title_key);
    st.cached_group = RT_RVZ_NO_GROUP;
    st.entry_sector = RT_RVZ_NO_GROUP;
    st.on_net = 1;
    st.net_fd = kNetFd;
    st.net_file_bytes = file.size();
    st.net_max_read = max_read;
    st.net.protocol = protocol;
    st.net.socket = 5;
    st.net.fh_len = 28;
    st.net.sign = NetSignContext(protocol);
    st.net.sign_hook = st.net.sign != nullptr ? rtsign_hook : nullptr;
    g_card.clear();
    const auto extents = Place(g_card, table.entries, 64, 1000, 0);
    st.table_extent_count = static_cast<std::uint32_t>(extents.size());
    std::copy(extents.begin(), extents.end(), rt_rvz_table_extents(&st));
    g_d2x = true;
    rt_host_ioctlv_async = &NetworkIoctlv;
    rt_host_ioctl_async = &NetworkIoctl;
    rt_host_rvz_ticks = 0;
    auto reset = [&]() {
        NetworkWork(ctx, st);
        st.cached_group = RT_RVZ_NO_GROUP;
        std::memset(st.net_cache, 0, sizeof(st.net_cache));
        st.net_broken = 0;
        std::memset(st.net_streams, 0, sizeof(st.net_streams));
        st.net_sequential = 0;
        st.net_test_reads = 0;
        st.net_test_bytes = 0;
        st.net_test_ahead_reads = 0;
        st.net_test_ahead_hits = 0;
        st.net_test_ahead_misses = 0;
        st.net_test_wait_ticks = 0;
        st.net_test_waiting = 0;
        rt_host_rvz_ticks = 0;
        g_ready_ticks = 0;
        g_network = NetworkReply{};
        g_network.state = &st;
        g_network.data = file;
        g_network.reply_limit = reply_limit;
        g_network.delay_each_read_ms = 5;
    };
    auto check = [&](std::uint64_t at, std::uint32_t bytes) {
        std::vector<std::uint8_t> expected(bytes);
        EXPECT_TRUE(image->read_partition(0, at, expected.data(), bytes));
        out[bytes] = 0xA5;
        EXPECT_EQ(RuntimeRead(ctx, at, bytes, out), RT_DI_SUCCESS);
        if (std::memcmp(out, expected.data(), bytes) != 0) {
            std::cerr << name << " network data differs at " << at << " + " << bytes << '\n';
        }
        EXPECT_EQ(std::memcmp(out, expected.data(), bytes), 0);
        EXPECT_EQ(out[bytes], 0xA5);
        EXPECT_TRUE(std::all_of(g_network.read_lengths.begin(), g_network.read_lengths.end(),
                               [max_read](std::uint32_t bytes) { return bytes <= max_read; }));
    };
    if (interleaved) {
        reset();
        g_async_clock = true;
        g_network.adapter_timing = true;
        std::uint64_t asked = 0;
        std::uint32_t stream_hits[2] = {};
        std::set<std::uint32_t> requested_groups;
        for (std::uint32_t step = 0; step < 180u; ++step) {
            const std::uint32_t starts[] = {0x954u + step * 0x8000u,
                                           0x800444u + step * 0x22000u};
            const std::uint32_t lengths[] = {16384u, 40960u};
            for (unsigned stream = 0; stream < 2u; ++stream) {
                const auto hits = st.net_test_ahead_hits;
                check(starts[stream], lengths[stream]);
                stream_hits[stream] += st.net_test_ahead_hits - hits;
                asked += lengths[stream];
                const auto first = starts[stream] / kClusterData;
                const auto last = (starts[stream] + lengths[stream] - 1u) / kClusterData;
                for (auto group = first; group <= last; ++group) {
                    if ((Be32(table.entries, 8u * group + 4u) & RT_RVZ_SIZE_MASK) != 0) {
                        requested_groups.insert(group);
                    }
                }
                const auto table_loads = st.entry_loads;
                NetworkWork(ctx, st, 80);
                EXPECT_EQ(st.entry_loads, table_loads);  // no speculative table reads
            }
        }
        NetworkWork(ctx, st);
        const auto rounded_bytes = requested_groups.size() * kClusterBytes;
        EXPECT_TRUE(st.net_test_bytes >= rounded_bytes);
        EXPECT_TRUE(st.net_test_bytes <= rounded_bytes + 4u * kClusterBytes);
        EXPECT_TRUE(st.net_test_ahead_misses <= 2u);
        EXPECT_TRUE(stream_hits[0] > 100u && stream_hits[1] > 100u);
        std::cout << "Interleaved " << name << " protocol=" << protocol << ": " << asked
                  << " disc bytes, " << st.net_test_reads << " READs, " << st.net_test_bytes
                  << " network bytes, " << st.net_test_ahead_reads << " ahead READs, "
                  << st.net_test_ahead_hits << " hits, " << st.net_test_ahead_misses
                  << " misses, "
                  << st.net_test_wait_ticks / 60750u << " ms game wait; " << rounded_bytes
                  << " unique rounded bytes; stream hits " << stream_hits[0] << ", " << stream_hits[1] << '\n';
        g_async_clock = false;

        // Repeating playback still stays within the same traffic bound.
        const auto replay_reads = st.net_test_reads;
        const auto replay_bytes = st.net_test_bytes;
        for (std::uint32_t step = 0; step < 180u; ++step) {
            check(0x954u + step * 0x8000u, 16384u);
            NetworkWork(ctx, st, 80);
            check(0x800444u + step * 0x22000u, 40960u);
            NetworkWork(ctx, st, 80);
        }
        NetworkWork(ctx, st);
        const auto repeated_reads = st.net_test_reads - replay_reads;
        const auto repeated_bytes = st.net_test_bytes - replay_bytes;
        EXPECT_TRUE(repeated_reads > 0u);
        EXPECT_TRUE(repeated_bytes <= rounded_bytes + 4u * kClusterBytes);
        std::cout << "Replay " << name << " protocol=" << protocol << ": "
                  << repeated_reads << " READs, " << repeated_bytes << " network bytes\n";

        // Four independent contiguous streams retain their own histories.
        reset();
        bool four_confirmed[4] = {};
        bool four_predictions[4] = {};
        for (unsigned step = 0; step < 12u; ++step) {
            for (unsigned stream = 0; stream < 4u; ++stream) {
                check(stream * 128u * kClusterData + step * kClusterData, kClusterData);
                four_confirmed[stream] = four_confirmed[stream] || st.net_sequential != 0;
                four_predictions[stream] = four_predictions[stream] || st.net_ahead != 0;
                NetworkWork(ctx, st);
            }
        }
        // Four histories survive even when six cache slots cannot retain
        // both the current and predicted group of all four streams.
        EXPECT_TRUE(std::all_of(std::begin(four_confirmed), std::end(four_confirmed),
                                [](bool confirmed) { return confirmed; }));
        EXPECT_TRUE(std::all_of(std::begin(four_predictions), std::end(four_predictions),
                                [](bool predicted) { return predicted; }));

        // A nearby one-off seek starts a different stream. Returning to the
        // learned continuation must keep its prediction and retained bytes.
        reset();
        check(0, kClusterData);
        check(kClusterData, kClusterData);
        check(2u * kClusterData, kClusterData);
        const auto learned_slot = st.net_stream;
        const auto learned = st.net_streams[learned_slot];
        check(6u * kClusterData, 2048u);
        EXPECT_EQ(st.net_sequential, 0u);
        EXPECT_TRUE(st.net_stream != learned_slot);
        EXPECT_EQ(std::memcmp(&st.net_streams[learned_slot], &learned, sizeof(learned)), 0);
        const auto reads_before_return = st.net_test_reads;
        check(3u * kClusterData, kClusterData);
        EXPECT_EQ(st.net_stream, learned_slot);
        EXPECT_EQ(st.net_sequential, 1u);
        EXPECT_TRUE(st.net_test_reads <= reads_before_return + 1u);  // only the next prediction

        // Visit six distant clusters, refresh the oldest, then overflow the
        // cache. Only the least recently used cluster needs fetching again.
        reset();
        auto distant = [&](unsigned index) {
            std::memset(st.net_streams, 0, sizeof(st.net_streams));
            check(index * 128u * kClusterData, 2048u);
        };
        for (unsigned index = 0; index < RT_RVZ_NET_SLOTS; ++index) distant(index);
        const auto filled = st.net_test_reads;
        distant(0);
        EXPECT_EQ(st.net_test_reads, filled);
        distant(RT_RVZ_NET_SLOTS);
        distant(0);
        EXPECT_EQ(st.net_test_reads, filled + 1u);
        distant(1);
        EXPECT_EQ(st.net_test_reads, filled + 2u);
    } else if (streaming) {
        std::cout << "Streaming buffers " << name << ": stored " << local_buffers.stored << " -> "
                  << buffers.stored << ", decoded " << buffers.group << " bytes\n";
        for (const bool ahead : {false, true}) {
            reset();
            g_async_clock = true;
            g_network.adapter_timing = true;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> work;
            const std::uint32_t bytes = std::min(stream_bytes, 400u * 16384u);
            for (std::uint32_t at = 0; at < bytes; at += 16384u) {
                if (!ahead) std::memset(st.net_streams, 0, sizeof(st.net_streams));
                check(at, std::min(16384u, bytes - at));
                const std::uint32_t start = rt_host_rvz_ticks;
                NetworkWork(ctx, st, 40);
                work.emplace_back(start, rt_host_rvz_ticks);
            }
            NetworkWork(ctx, st);
            std::uint64_t overlap = 0;
            std::uint64_t duration = 0;
            std::map<std::uint32_t, unsigned> overlaps;
            for (const auto& read : g_network.read_intervals) {
                std::uint32_t shared = 0;
                for (const auto& interval : work) {
                    const auto start = std::max(interval.first, read.first);
                    const auto end = std::min(interval.second, read.second);
                    if (end > start) shared += end - start;
                }
                EXPECT_TRUE(shared <= read.second - read.first);
                overlap += shared;
                duration += read.second - read.first;
                overlaps[shared / 60750u]++;
            }
            EXPECT_EQ(st.net_test_reads, g_network.read_offsets.size());
            EXPECT_EQ(st.net_test_bytes, g_network.data_bytes);
            if (ahead && st.stored_bytes != 0 && max_read == RTNET_MAX_READ) {
                EXPECT_TRUE(st.net_test_ahead_hits > 0);
                EXPECT_TRUE(overlap > 0);
            }
            if (!ahead) EXPECT_EQ(overlap, 0u);
            if (disc && max_read < kClusterBytes) EXPECT_EQ(st.net_test_ahead_reads, 0u);
            std::cout << "Streaming " << name << " protocol=" << protocol << " ahead=" << ahead
                      << ": " << bytes << " disc bytes, " << st.net_test_reads << " READs, "
                      << st.net_test_bytes << " network bytes, " << st.net_test_ahead_reads
                      << " ahead READs, " << st.net_test_ahead_hits << " hits, "
                      << overlap / 60750u << "/" << duration / 60750u << " ms overlap, "
                      << st.net_test_wait_ticks / 60750u << " ms game wait; per-READ overlap ms: ";
            for (const auto& item : overlaps) std::cout << item.first << "x" << item.second << " ";
            std::cout << '\n';
            g_async_clock = false;
        }
        if (disc && max_read == RTNET_MAX_READ && reply_limit == RTNET_MAX_READ) {
            reset();
            check(0, kClusterData);
            check(kClusterData, kClusterData);
            check(2u * kClusterData, kClusterData);
            EXPECT_TRUE(g_network.ahead_before_decode > 0);
            NetworkWork(ctx, st);
            auto start_ahead = [&]() {
                reset();
                check(0, 16384);
                check(16384, 16384);
                check(32768, 16384);
                EXPECT_TRUE(st.net_ahead != 0);
            };
            // Neither decoded nor retained encrypted bytes wait for an
            // unrelated READ. Its table, request and DMA destination survive.
            start_ahead();
            g_async_clock = true;
            g_network.recv_delay_ms = 500;
            NetworkWork(ctx, st, 1);
            EXPECT_TRUE(st.net_ahead != 0u);
            EXPECT_EQ(g_record->phase, RT_PHASE_NET_POLL);
            const auto transport = st;
            const auto network_calls = g_network.calls;
            const auto wait_ticks = st.net_test_wait_ticks;
            const auto clock_before_hits = rt_host_rvz_ticks;
            check(kClusterData + 128u, 2048u);
            check(128u, 2048u);  // retained cluster, decrypted during read-ahead
            EXPECT_EQ(st.net_ahead, transport.net_ahead);
            EXPECT_EQ(st.net_waiter, 0u);
            EXPECT_EQ(st.net_test_wait_ticks, wait_ticks);
            EXPECT_EQ(rt_host_rvz_ticks, clock_before_hits);
            EXPECT_EQ(g_network.calls, network_calls);
            EXPECT_EQ(st.fetch_group, transport.fetch_group);
            EXPECT_EQ(st.fetch_word0, transport.fetch_word0);
            EXPECT_EQ(st.fetch_word1, transport.fetch_word1);
            EXPECT_EQ(st.fetch_file_sector, transport.fetch_file_sector);
            EXPECT_EQ(st.fetch_sectors, transport.fetch_sectors);
            EXPECT_EQ(st.fetch_done, transport.fetch_done);
            EXPECT_EQ(st.fetch_last, transport.fetch_last);
            EXPECT_EQ(st.fetch_target, transport.fetch_target);
            EXPECT_EQ(st.fetch_skip, transport.fetch_skip);
            EXPECT_EQ(std::memcmp(&st.net, &transport.net, sizeof(st.net)), 0);
            EXPECT_EQ(std::memcmp(st.net_request, transport.net_request, sizeof(st.net_request)), 0);
            EXPECT_EQ(std::memcmp(st.net_params, transport.net_params, sizeof(st.net_params)), 0);
            EXPECT_EQ(std::memcmp(st.net_poll, transport.net_poll, sizeof(st.net_poll)), 0);
            EXPECT_EQ(std::memcmp(st.entries, transport.entries, sizeof(st.entries)), 0);
            NetworkWork(ctx, st);
            g_async_clock = false;
            check(2u * kClusterData, 2048u);

            // An uncached seek must first let the socket finish. Changing
            // table sectors must also wait, even with stored slots present.
            for (const auto group_index : {12u, 64u}) {
                start_ahead();
                const auto completed_before = st.net_reads;
                check(group_index * kClusterData, 2048u);
                EXPECT_EQ(st.net_ahead, 0u);
                EXPECT_TRUE(st.net_reads >= completed_before + 2u);
                EXPECT_TRUE(st.net_test_wait_ticks > 0u);
            }

            // Refused speculation leaves the socket and older slots usable.
            reset();
            check(0, 16384u);
            check(16384u, 16384u);
            g_network.send_queue_error = -22;
            check(32768u, 16384u);
            EXPECT_EQ(st.net_ahead, 0u);
            EXPECT_EQ(st.net_broken, 0u);
            EXPECT_EQ(st.net_last, -22);
            EXPECT_EQ(st.net_test_ahead_reads, 0u);
            const auto refused_id = st.net.expect_id;
            EXPECT_EQ(protocol == RTNET_SMB2 ? st.net.message_id : st.net.xid, refused_id);
            g_network.send_queue_error = 0;
            const auto retained_reads = st.net_test_reads;
            check(128u, 2048u);
            EXPECT_EQ(st.net_test_reads, retained_reads);
            check(2u * kClusterData, 2048u);
            EXPECT_EQ(st.net_broken, 0u);

            // Memory replacements leave learned histories untouched, and
            // predictions stop before a fully replaced disc group.
            reset();
            PayloadPieces pieces;
            MemReplacement replacement;
            replacement.virtual_offset = 3u * kClusterData;
            replacement.bytes.assign(kClusterData / 2u, 0x6D);
            pieces.mem.push_back(replacement);
            replacement.virtual_offset += replacement.bytes.size();
            replacement.bytes.assign(kClusterData / 2u, 0xA7);
            pieces.mem.push_back(replacement);
            std::vector<std::uint8_t> payload;
            const auto table_address = Low(low + 0x18000);
            EXPECT_TRUE(build_payload(pieces, table_address, 0, 9, payload, error));
            EXPECT_TRUE(payload.size() <= 0x8000u);
            std::memcpy(low + 0x18000, payload.data(), payload.size());
            ctx.table = table_address;
            check(0, kClusterData);
            check(kClusterData, kClusterData);
            check(2u * kClusterData, kClusterData);
            EXPECT_EQ(st.net_ahead, 0u);
            const auto trained = st;
            const auto before_memory = g_network.calls;
            for (const auto& memory : pieces.mem) {
                EXPECT_EQ(RuntimeRead(ctx, memory.virtual_offset, static_cast<std::uint32_t>(memory.bytes.size()), out),
                          RT_DI_SUCCESS);
                EXPECT_EQ(std::memcmp(out, memory.bytes.data(), memory.bytes.size()), 0);
            }
            EXPECT_EQ(std::memcmp(st.net_streams, trained.net_streams, sizeof(st.net_streams)), 0);
            EXPECT_EQ(g_network.calls, before_memory);
            ctx.table = 0;

            // The same memory-only read completes while read-ahead owns IOS's
            // network buffers, without moving a stream or draining the READ.
            start_ahead();
            ctx.table = table_address;
            const auto background = st;
            const auto before_replacement = g_network.calls;
            EXPECT_EQ(RuntimeRead(ctx, pieces.mem[0].virtual_offset,
                                  static_cast<std::uint32_t>(pieces.mem[0].bytes.size()), out), RT_DI_SUCCESS);
            EXPECT_EQ(std::memcmp(out, pieces.mem[0].bytes.data(), pieces.mem[0].bytes.size()), 0);
            EXPECT_EQ(st.net_ahead, background.net_ahead);
            EXPECT_EQ(std::memcmp(st.net_streams, background.net_streams, sizeof(st.net_streams)), 0);
            EXPECT_EQ(g_network.calls, before_replacement);
            ctx.table = 0;

            // Demand the in-flight bytes: one READ serves both requests.
            start_ahead();
            const auto sent = g_network.read_offsets.size();
            check(2u * kClusterData, 2048);
            EXPECT_EQ(g_network.read_offsets.size(), sent);
            EXPECT_EQ(st.net_test_ahead_hits, 1u);

            // A retained seek completes without draining the exchange.
            start_ahead();
            const auto before_seek = g_network.read_offsets.size();
            check(0, 2048);
            EXPECT_EQ(g_network.read_offsets.size(), before_seek);
            EXPECT_EQ(st.net_test_ahead_misses, 0u);  // both streams' stored bytes survive
            EXPECT_TRUE(st.net_ahead != 0u);  // the existing prediction remains queued

            // Failure after handoff does not poison the decoded cluster.
            start_ahead();
            const auto failures = st.failures;
            g_network.closed = true;
            NetworkWork(ctx, st);
            EXPECT_EQ(st.net_broken, 1u);
            EXPECT_EQ(st.failures, failures);
            check(kClusterData + 128u, 2048);
            const auto calls = g_network.calls;
            EXPECT_EQ(RuntimeRead(ctx, 2u * kClusterData, 2048, out), RT_DI_ERROR);
            EXPECT_EQ(g_network.calls, calls);

            // The same failure with a waiting game read fails that read.
            start_ahead();
            g_network.silent = true;
            EXPECT_EQ(RuntimeRead(ctx, 2u * kClusterData, 2048, out), RT_DI_ERROR);
            EXPECT_EQ(st.net_broken, 1u);
            EXPECT_EQ(st.net_last, RTNET_ERR_TIMEOUT);

            // A decoded hit completes before a background failure is known.
            start_ahead();
            g_network.closed = true;
            check(kClusterData + 128u, 2048);
            EXPECT_EQ(st.net_broken, 0u);
            NetworkWork(ctx, st);
            EXPECT_EQ(st.net_broken, 1u);

            reset();
            check(62u * kClusterData, kClusterData);
            check(63u * kClusterData, kClusterData);
            EXPECT_EQ(st.entry_sector, 0u);
            EXPECT_EQ(st.net_ahead, 0u);  // the next table sector is not held

            reset();
            check(0, 16384);
            st.net_file_bytes = kDiscPartition + kDiscDataAt + 2u * kClusterBytes;
            check(16384, 16384);
            check(32768, 16384);
            EXPECT_EQ(st.net_ahead, 0u);
            st.net_file_bytes = file.size();

            if (wbfs) {
                reset();
                check(3u * kClusterData, kClusterData);
                check(4u * kClusterData, kClusterData);
                EXPECT_EQ(st.net_ahead, 0u);  // dropped cluster 5 stops read-ahead
            }
            reset();
            check(stream_bytes - 4096u, 2048);
            check(stream_bytes - 2048u, 2048);
            EXPECT_EQ(st.net_ahead, 0u);  // no group beyond the partition's end
        } else if (!disc) {
            reset();
            for (std::uint32_t at = 0; at + 16384u <= stream_bytes && st.net_ahead == 0; at += 16384u) {
                check(at, 16384);
            }
            EXPECT_TRUE(st.net_ahead != 0);
            const auto cached_at = std::uint64_t(st.cached_start_kib) << 10;
            const auto failures = st.failures;
            g_network.closed = true;
            NetworkWork(ctx, st);
            EXPECT_EQ(st.net_broken, 1u);
            EXPECT_EQ(st.failures, failures);
            check(cached_at, 128);  // raw and compressed RVZ caches survive failed speculation
        }
        NetworkWork(ctx, st);
    } else {
        reset();
        check(0, 2048);
        const unsigned reads = st.net_reads;
        const unsigned decoded = st.groups_loaded;
        check(2048, 2048);
        EXPECT_EQ(st.net_reads, reads);
        EXPECT_EQ(st.groups_loaded, decoded);
        if (disc) {
            // Non-sector short replies can repeat their final few bytes when
            // the runtime resumes at the last complete sector.
            EXPECT_TRUE(g_network.data_bytes >= kClusterBytes && g_network.data_bytes < kClusterBytes + 64);
            for (std::uint32_t at = 4096; at < kClusterData; at += 2048) {
                check(at, std::min<std::uint32_t>(2048, kClusterData - at));
            }
            EXPECT_EQ(std::count(g_network.read_offsets.begin(), g_network.read_offsets.end(),
                                 kDiscPartition + kDiscDataAt), 1);
            EXPECT_EQ(st.groups_loaded, decoded);
        }

        reset();
        check(0, stream_bytes);
        std::cout << "Network stream " << name << " protocol=" << protocol << " max=" << max_read
                  << " reply=" << reply_limit << ": " << stream_bytes << " disc bytes, "
                  << g_network.read_offsets.size() << " READs, " << g_network.data_bytes
                  << " network bytes, " << g_network.calls << " socket IPC calls, "
                  << g_network.read_offsets.size() * 5 << " ms modelled LAN wait\n";
        if (disc && max_read == RTNET_MAX_READ && reply_limit == RTNET_MAX_READ) {
            EXPECT_EQ(g_network.read_offsets.size(), wbfs ? 22u : 20u);
            EXPECT_EQ(g_network.data_bytes, (kDiscClusters - (wbfs ? 1 : 0)) * kClusterBytes);
            // The WBFS hole shifts the pairs, leaving its last cluster alone.
            const unsigned first_cached = kDiscClusters - (wbfs ? 3 : 2);
            if (wbfs) check(first_cached * kClusterData, 2 * kClusterData);
            const unsigned fetched = st.net_reads;
            check(first_cached * kClusterData + 32, 2048);
            check((first_cached + 1) * kClusterData + 32, 2048);
            EXPECT_EQ(st.net_reads, fetched);
        }
        // A backwards seek and the final group must not reuse bytes from an
        // unrelated fetch, including an RVZ's partially filled last sector.
        check(0, 4096);
        check(stream_bytes - 2048, 2048);
        EXPECT_EQ(st.failures, 0u);

        // Stop in the middle of a combined fetch. Its partial bytes cannot
        // become a cache hit for the next group, even if the server recovers.
        if (disc) {
            reset();
            g_network.silent = true;
            g_network.recv_chunk = 1024;
            g_network.stall_recv_after = 1024;
            EXPECT_EQ(RuntimeRead(ctx, 0, 2 * kClusterData, out), RT_DI_ERROR);
            EXPECT_TRUE(std::all_of(std::begin(st.net_cache), std::end(st.net_cache),
                                    [](const rt_rvz_net_cache& cache) { return cache.bytes == 0; }));
            const unsigned calls = g_network.calls;
            g_network.silent = false;
            EXPECT_EQ(RuntimeRead(ctx, kClusterData, 2048, out), RT_DI_ERROR);
            EXPECT_EQ(g_network.calls, calls);
        }
        NetworkWork(ctx, st);
    }
#if defined(_WIN32) || defined(__CYGWIN__)
    VirtualFree(low, 0, MEM_RELEASE);
#elif defined(__linux__)
    munmap(low, allocation);
#endif
    rt_host_ioctlv_async = nullptr;
    rt_host_ioctl_async = nullptr;
    rt_host_rvz_ticks = 0;
}

void TestNetworkStreams() {
    for (const auto protocol : {RTNET_SMB2, RTNET_NFS4}) {
        for (const char* name : {"iso", "wbfs"}) {
            CheckNetworkStream(name, protocol, RTNET_MAX_READ, RTNET_MAX_READ, false, true);
        }
        for (const char* name : {"iso", "wbfs", "none-128k.rvz", "zstd-32k-l19.rvz",
                                 "zstd-128k-l5.rvz", "zstd-256k-l22.rvz", "zstd-2m-l3.rvz"}) {
            CheckNetworkStream(name, protocol, RTNET_MAX_READ, RTNET_MAX_READ);
        }
        CheckNetworkStream("iso", protocol, 4096, RTNET_MAX_READ);
        CheckNetworkStream("iso", protocol, RTNET_MAX_READ, 4097);
        CheckNetworkStream("zstd-32k-l19.rvz", protocol, RTNET_MAX_READ, 4097);
        for (const char* name : {"iso", "wbfs", "zstd-32k-l19.rvz", "zstd-128k-l5.rvz", "none-128k.rvz"}) {
            CheckNetworkStream(name, protocol, RTNET_MAX_READ, RTNET_MAX_READ, true);
        }
        CheckNetworkStream("iso", protocol, 4096, RTNET_MAX_READ, true);
        CheckNetworkStream("iso", protocol, RTNET_MAX_READ, 4097, true);
    }
}

void TestRuntime() {
    for (const char* name : {"zstd-128k-l5.rvz", "zstd-32k-l19.rvz", "zstd-256k-l22.rvz", "zstd-2m-l3.rvz", "none-128k.rvz"}) {
        CheckRuntime(name, true, 37);
        CheckRuntime(name, false, 1000);
        CheckRuntime(name, true, 53, true);  // on USB, the card through d2x (the stub's device)
        CheckRuntime(name, true, 1000, true);  // on USB with pieces over 64 sectors: still capped at 64
    }
    // A mod on top, the RVZ on the card (both SD modes) and on the drive.
    CheckRuntime("zstd-128k-l5.rvz", true, 37, false, true);
    CheckRuntime("zstd-128k-l5.rvz", false, 1000, false, true);
    CheckRuntime("zstd-32k-l19.rvz", true, 53, true, true);
    CheckRuntime("none-128k.rvz", false, 37, false, true);
    CheckRuntime("zstd-2m-l3.rvz", true, 37, false, false, true);
    CheckRuntime("zstd-2m-l3.rvz", false, 37, true, false, true);
    // An ISO's encrypted clusters, decrypted by the runtime: on the card in
    // pieces that split clusters, on the drive, and with a mod on top.
    CheckRuntime(kDiscName, true, 37);
    CheckRuntime(kDiscName, false, 1000);
    CheckRuntime(kDiscName, true, 53, true);
    CheckRuntime(kDiscName, true, 37, false, true);
    // The KiB geometry of a dual-layer game's partition passes 4 GiB of
    // data, which the table and the runtime's arithmetic must carry.
    EXPECT_EQ(0x1D0000000ull / 1024 / (0x7C00 / 1024), 0x1D0000000ull / 0x7C00);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: rvz_tests <tests/fixtures>" << std::endl;
        return 2;
    }
    g_dir = argv[1];
    TestSha1();
    TestUnpackWindows();
    TestImages();
    TestStub();
    TestVerdicts();
    TestDamage();
    TestHostile();
    TestDiscImage();
    // The runtime keeps 32-bit addresses, so its tests need memory below
    // 4 GiB, which not every host gives (macOS has no way to ask for it).
    // The image tests above have run and still count.
    if (LowBuffer(4096) == nullptr) {
        std::cerr << "no memory below 4 GiB on this host; skipping the runtime tests" << std::endl;
        return g_failures == 0 ? 77 : 1;  // 77: ctest counts the run skipped, not passed
    }
    TestRuntime();
    TestRuntimeNetwork();
    TestNetworkStreams();
    // Again with SMB signing (#715): every READ signed, every reply checked,
    // through the same deadlines, interim replies, split receives and the
    // read-ahead streams; and a tampered or unsigned reply breaks it.
    g_signing.on = true;
    for (std::uint8_t i = 0; i < 16; ++i) g_signing.key[i] = static_cast<std::uint8_t>(0x30 + i * 5);
    rtaes_cmac_setup(&g_signing.context, g_signing.key.data());
    TestRuntimeNetwork();
    TestNetworkStreams();
    EXPECT_TRUE(g_signing.checked > 100);
    EXPECT_EQ(g_signing.bad, 0u);
    std::cout << "RVZ network signing: " << g_signing.checked << " signed READs checked" << std::endl;
    g_signing = NetSigning{};
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "rvz: all tests passed" << std::endl;
    return 0;
}

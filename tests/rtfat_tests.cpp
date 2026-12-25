// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The resumable FAT32 engine against an image built in memory: names,
// lookups, reads across clusters, writes that grow files and allocate
// clusters, creation with short and long names, deletion, renaming,
// listing, transfer failures and corrupt chains. Every mutation is
// cross-checked with the host resolver (riftwii/fat32.hpp), which reads
// the same image independently.
#include "rtfat.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "fat32_image.hpp"
#include "rtfat_test_buffers.hpp"
#include "fs_trace.hpp"
#include "riftwii/fat32.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
// Each side is evaluated once: several checks call the engine, whose result changes state.
#define EXPECT_EQ(a, b) do { const auto va_ = (a); const auto vb_ = (b); if (va_ != vb_) { std::cerr << "FAILED: " #a " == " #b " (" << va_ << " != " << vb_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using Bytes = std::vector<std::uint8_t>;
using fatimg::Image;
using fatimg::lfn_entries;
using fatimg::short_entry;
using fatimg::ucs;

// The engine addresses buffers with 32-bit fields (it is a 32-bit
// target), so driving it on a 64-bit host needs memory below 4 GiB.
#if defined(_WIN32) || defined(__CYGWIN__)
#include <windows.h>
static std::uint8_t* LowBuffer(std::size_t bytes) {
    for (std::uintptr_t hint = 0x10000000; hint < 0x70000000; hint += 0x10000000) {
        void* p = VirtualAlloc(reinterpret_cast<void*>(hint), bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (p) return static_cast<std::uint8_t*>(p);
    }
    return nullptr;
}
#elif defined(__linux__)
#include <sys/mman.h>
static std::uint8_t* LowBuffer(std::size_t bytes) {
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    return p == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(p);
}
#else
static std::uint8_t* LowBuffer(std::size_t) { return nullptr; }
#endif

namespace {

std::uint32_t Addr(const void* p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)); }

Bytes pattern(std::size_t n, std::uint8_t seed) {
    Bytes b(n);
    for (std::size_t i = 0; i < n; ++i) b[i] = static_cast<std::uint8_t>(seed + i * 13 + (i >> 8));
    return b;
}

void cat(Bytes& to, const Bytes& from) { to.insert(to.end(), from.begin(), from.end()); }

// Low memory shared by the tests: the operation record, a bounce buffer
// and a data buffer.
struct Low {
    std::uint8_t* base = nullptr;
    rtfat_op* op = nullptr;
    std::uint8_t* bounce = nullptr;
    std::uint8_t* data = nullptr;
    static constexpr std::size_t kBounce = 2048;
    static constexpr std::size_t kData = 1 << 20;
    Low() {
        base = LowBuffer(sizeof(rtfat_op) + 1024 + 64 + kBounce + kData);
        if (!base) return;
        std::uintptr_t p = (reinterpret_cast<std::uintptr_t>(base) + 31) & ~std::uintptr_t(31);
        op = reinterpret_cast<rtfat_op*>(p);
        p = (p + sizeof(rtfat_op) + 31) & ~std::uintptr_t(31);
        bounce = reinterpret_cast<std::uint8_t*>(p + 1024);
        data = bounce + kBounce;
    }
};

// A device over the image: performs the engine's transfers, counts them,
// and fails the n-th one when asked.
struct Device {
    struct Attempt { std::uint32_t lba, write; };
    Image& img;
    std::uint32_t reads = 0, writes = 0, attempts = 0;
    std::uint32_t fail_at = 0;  // 1-based transfer index to fail, 0 = never
    std::uint32_t fail_at2 = 0; // optional second one-shot failure (recovery tests)
    std::vector<Attempt> history;
    explicit Device(Image& i) : img(i) {}
    void reset() { reads = writes = attempts = 0; fail_at = fail_at2 = 0; history.clear(); }
    int transfer(const rtfat_op& op) {
        ++fs_trace::transfers;
        fs_trace::Value(op.io_lba);
        fs_trace::Value(op.io_count);
        fs_trace::Value(op.io_write);
        const int status = perform_transfer(op);
        fs_trace::Value(status);
        if (status == 0) {
            const auto* data = reinterpret_cast<const std::uint8_t*>(static_cast<std::uintptr_t>(op.io_buffer));
            fs_trace::Bytes(data, std::size_t(op.io_count) * 512);
        }
        return status;
    }
    int perform_transfer(const rtfat_op& op) {
        const std::uint64_t start = std::uint64_t(op.io_lba) * 512;
        const std::uint64_t bytes = std::uint64_t(op.io_count) * 512;
        ++attempts;
        history.push_back({op.io_lba, op.io_write});
        if (attempts == fail_at || attempts == fail_at2) return -1;
        if (start + bytes > img.bytes.size() || op.io_count == 0) return -2;
        std::uint8_t* mem = reinterpret_cast<std::uint8_t*>(static_cast<std::uintptr_t>(op.io_buffer));
        if (op.io_write) {
            std::memcpy(img.bytes.data() + start, mem, static_cast<std::size_t>(bytes));
            ++writes;
        } else {
            std::memcpy(mem, img.bytes.data() + start, static_cast<std::size_t>(bytes));
            ++reads;
        }
        return 0;
    }
};

// Runs an operation to completion the synchronous way: step, transfer, step...
std::int32_t Run(rtfat_volume& vol, rtfat_op& op, Device& dev, std::uint32_t kind) {
    BindFatTestBuffers(op);
    rtfat_begin(&op, kind);
    for (int guard = 0; guard < 100000; ++guard) {
        const int r = rtfat_step(&vol, &op);
        if (r == RTFAT_DONE) {
            fs_trace::Value(kind);
            fs_trace::Value(op.result);
            // What the old engine has too, without sort_names.
            fs_trace::Bytes(&vol, offsetof(rtfat_volume, root_cluster) + sizeof(vol.root_cluster));
            const auto trace_entry = [](const rtfat_dirent& entry) {
                // A scan fills names through their NUL, not their unused
                // tail or structure padding, which can contain stack bytes.
                fs_trace::Bytes(&entry, offsetof(rtfat_dirent, name));
                fs_trace::Bytes(entry.name, std::strlen(entry.name) + 1);
                fs_trace::Bytes(entry.alias, std::strlen(entry.alias) + 1);
            };
            trace_entry(op.found);
            trace_entry(op.source);
            fs_trace::Value(op.usage_blocks);
            fs_trace::Value(op.cursor_cluster);
            fs_trace::Value(op.cursor_sector);
            fs_trace::Value(op.cursor_index);
            if (kind == RTFAT_OP_READ && op.buffer != 0) {
                fs_trace::Bytes(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(op.buffer)), op.data_done);
            }
            if (kind == RTFAT_OP_LIST && op.buffer != 0) {
                fs_trace::Bytes(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(op.buffer)), op.list_bytes);
            }
            if (op.file) fs_trace::Value(*op.file);
            fs_trace::Image(dev.img.bytes.data(), dev.img.bytes.size());
            return op.result;
        }
        op.io_status = dev.transfer(op);
    }
    std::cerr << "FAILED: operation did not finish" << std::endl;
    g_failures++;
    return -999;
}

void SetName(char* field, const char* name) {
    std::memset(field, 0, RTFAT_NAME_MAX + 1);
    std::strncpy(field, name, RTFAT_NAME_MAX);
}

// The image: 512-byte sectors, small clusters so chains matter, the save
// folder at cluster 3 ("save" in the root), its files spread about.
struct Fixture {
    Image img;
    Device dev;
    rtfat_volume vol{};
    Bytes banner, rksys, wiimote;
    explicit Fixture(std::uint32_t spc = 2) : img(512, spc, 0), dev(img) {
        const std::uint32_t cb = img.cluster_bytes();
        banner = pattern(cb + 300, 0x21);         // two clusters, second partly used
        rksys = pattern(3 * cb, 0x33);            // exactly three clusters
        wiimote = pattern(77, 0x55);              // one cluster, mostly empty
        img.write_data({10, 11}, banner);
        img.write_data({12, 14, 13}, rksys);      // out of order on purpose
        img.write_data({20}, wiimote);
        img.write_data({30}, pattern(cb, 0));     // the deleted entry's old cluster, now free
        img.set_fat(30, 0);
        img.chain({40, 41});
        img.set_fat(41, 40);                      // a loop for the corrupt-chain test

        Bytes root;
        cat(root, short_entry("RIFTWII    ", 0x08, 0, 0));
        cat(root, short_entry("SAVE       ", 0x10, 3, 0));
        if (!img.write_dir({2}, root)) g_failures++;

        Bytes save;
        cat(save, short_entry(".          ", 0x10, 3, 0));
        cat(save, short_entry("..         ", 0x10, 0, 0));
        cat(save, short_entry("BANNER  BIN", 0x20, 10, static_cast<std::uint32_t>(banner.size()), 0x18));
        cat(save, short_entry("RKSYS   DAT", 0x20, 12, static_cast<std::uint32_t>(rksys.size())));
        cat(save, lfn_entries(ucs(u"wiimote.data"), "WIIMOT~1DAT", 0x20, 20, static_cast<std::uint32_t>(wiimote.size())));
        cat(save, short_entry("\xE5LD     SAV", 0x20, 30, 100));
        cat(save, short_entry("LOOP    BIN", 0x20, 40, (img.clusters + 10) * cb));  // longer than the volume
        cat(save, lfn_entries(ucs(u"Too Long A Name For ISFS.txt"), "TOOLON~1TXT", 0x20, 0, 0));
        cat(save, short_entry("SUB        ", 0x10, 50, 0));
        if (!img.write_dir({3, 4}, save)) g_failures++;

        vol.sectors_per_cluster = spc;
        vol.fat_lba = img.reserved;
        vol.fat_count = img.fats;
        vol.fat_sectors = img.fat_sectors;
        vol.data_lba = static_cast<std::uint32_t>(img.data_start_sector());
        vol.cluster_count = img.clusters;
        vol.dir_cluster = 3;
        vol.alloc_hint = 2;
    }
    std::uint32_t fat(std::uint32_t c, std::uint32_t copy = 0) const {
        const std::uint8_t* p = img.bytes.data() + (std::uint64_t(img.reserved) + std::uint64_t(copy) * img.fat_sectors) * 512 + std::uint64_t(c) * 4;
        return (std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24)) & 0x0FFFFFFF;
    }
    // The host resolver's view of the same image.
    bool host_lookup(const std::string& name, riftwii::Fat32File& out) {
        riftwii::Fat32Volume v;
        std::string err;
        if (!riftwii::Fat32Volume::mount(img.reader(), v, err)) {
            std::cerr << "host mount failed: " << err << std::endl;
            return false;
        }
        return v.lookup("/save/" + name, out, err);
    }
    Bytes host_read(const std::string& name) {
        riftwii::Fat32Volume v;
        riftwii::Fat32File f;
        std::string err;
        Bytes out;
        if (!riftwii::Fat32Volume::mount(img.reader(), v, err) || !v.lookup("/save/" + name, f, err)) return out;
        out.resize(f.entry.size);
        if (!out.empty() && !v.read(f, 0, out.data(), out.size())) out.clear();
        return out;
    }
    std::vector<std::string> host_names() {
        riftwii::Fat32Volume v;
        std::vector<riftwii::Fat32Entry> entries;
        std::string err;
        std::vector<std::string> names;
        if (riftwii::Fat32Volume::mount(img.reader(), v, err) && v.list("/save", entries, err)) {
            for (const auto& e : entries) names.push_back(e.name);
        }
        return names;
    }
};

bool FatCopiesAgree(const Fixture& fx) {
    for (std::uint32_t c = 0; c < fx.img.clusters + 2; ++c) {
        for (std::uint32_t copy = 1; copy < fx.vol.fat_count; ++copy) {
            if (fx.fat(c, copy) != fx.fat(c)) return false;
        }
    }
    return true;
}

void FillDirectoryForGrowth(Fixture& fx, rtfat_op& op) {
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "data.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);  // the deleted slot
    for (int i = 0; i < 51; ++i) {  // 13 used entries plus these fill the two clusters
        char n[16];
        std::snprintf(n, sizeof n, "F%03d.SAV", i);
        SetName(op.name, n);
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    }
    EXPECT_EQ(fx.fat(4), 0x0FFFFFFFu);
    EXPECT_TRUE(FatCopiesAgree(fx));
}

}  // namespace

// ---- names ----------------------------------------------------------------

static void TestNames() {
    EXPECT_TRUE(rtfat_valid_name("banner.bin"));
    EXPECT_TRUE(rtfat_valid_name("wiimote.data"));
    EXPECT_TRUE(rtfat_valid_name("wiimote01.dat"));     // 13 characters: past NAND's limit, fine on the card
    EXPECT_TRUE(rtfat_valid_name("BlueCoinData.bin"));  // Galaxy 63's second save file
    EXPECT_TRUE(rtfat_valid_name(std::string(63, 'x').c_str()));
    EXPECT_FALSE(rtfat_valid_name(std::string(64, 'x').c_str()));  // no longer fits a path
    EXPECT_TRUE(rtfat_valid_name("a"));
    EXPECT_FALSE(rtfat_valid_name(""));
    EXPECT_FALSE(rtfat_valid_name("a/b"));
    EXPECT_FALSE(rtfat_valid_name("."));
    EXPECT_FALSE(rtfat_valid_name(".."));
    EXPECT_FALSE(rtfat_valid_name("a:b"));
    EXPECT_FALSE(rtfat_valid_name(nullptr));
    EXPECT_FALSE(rtfat_valid_name("a "));
    EXPECT_FALSE(rtfat_valid_name(" "));
#ifndef RTFAT_REFERENCE
    // A pack's own files may have spaces; the frozen engine refused them.
    // Save files may not: rtfs_tests' "/bad name".
    EXPECT_TRUE(rtfat_valid_name("a b"));
    EXPECT_TRUE(rtfat_valid_name("My Pack.xml"));
#endif

    std::uint8_t s[11];
    std::uint8_t flags = 0xFF;
    EXPECT_TRUE(rtfat_fits_short("banner.bin", s, &flags));
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "BANNER  BIN");
    EXPECT_EQ(int(flags), 0x18);
    EXPECT_TRUE(rtfat_fits_short("RKSYS.DAT", s, &flags));
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "RKSYS   DAT");
    EXPECT_EQ(int(flags), 0);
    EXPECT_TRUE(rtfat_fits_short("save", s, &flags));
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "SAVE       ");
    EXPECT_EQ(int(flags), 0x08);
    EXPECT_TRUE(rtfat_fits_short("DATA.bin", s, &flags));
    EXPECT_EQ(int(flags), 0x10);
    EXPECT_FALSE(rtfat_fits_short("Banner.bin", s, &flags));  // mixed case: long name
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "BANNER~1BIN");
    EXPECT_FALSE(rtfat_fits_short("wiimote.data", s, &flags));  // a four-character extension
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "WIIMOT~1DAT");
    EXPECT_FALSE(rtfat_fits_short("a.b.c", s, &flags));
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "AB~1    C  ");
    EXPECT_FALSE(rtfat_fits_short("save.", s, &flags));  // trailing dot
    EXPECT_FALSE(rtfat_fits_short(".hidden", s, &flags));
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "_~1     HID");
    EXPECT_FALSE(rtfat_fits_short("x+y.txt", s, &flags));
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "XY~1    TXT");
    EXPECT_FALSE(rtfat_fits_short("longbasename", s, &flags));
    EXPECT_EQ(std::string(reinterpret_cast<char*>(s), 11), "LONGBA~1   ");

    const std::uint8_t n[11] = {'W', 'I', 'I', 'M', 'O', 'T', '~', '1', 'D', 'A', 'T'};
    EXPECT_EQ(rtfat_short_checksum(n), std::uint32_t(fatimg::checksum11("WIIMOT~1DAT")));
}

// ---- lookup ----------------------------------------------------------------

static void TestLookup(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "banner.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(op.found.first_cluster, 10u);
    EXPECT_EQ(op.found.size, std::uint32_t(fx.banner.size()));
    EXPECT_EQ(std::string(op.found.name), "banner.bin");
    EXPECT_EQ(op.found.lfn_count, 0u);
    EXPECT_EQ(op.found.entry_index, 2u);
    EXPECT_EQ(fx.dev.reads, 1u);  // the first directory sector

    SetName(op.name, "WIIMOTE.DATA");  // long name, case-insensitive
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(op.found.first_cluster, 20u);
    EXPECT_EQ(std::string(op.found.name), "wiimote.data");
    EXPECT_EQ(op.found.lfn_count, 1u);
    EXPECT_EQ(op.found.lfn_index, 4u);
    EXPECT_EQ(op.found.entry_index, 5u);

    SetName(op.name, "rksys.dat");  // stored upper case
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(std::string(op.found.name), "RKSYS.DAT");

    SetName(op.name, "old.sav");  // deleted
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
    SetName(op.name, "sub");  // a directory is not a file
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
    SetName(op.name, "missing.bin");
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
    EXPECT_EQ(fx.dev.reads, 1u);  // the end-of-directory marker sits in the first sector
    SetName(op.name, "bad/name");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_EINVAL);
}

// ---- read --------------------------------------------------------------------

static void TestRead(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "rksys.dat");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    rtfat_file file{};
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    file.entry_lba = op.found.entry_lba;
    file.entry_index = op.found.entry_index;

    // The whole file in one call, across three out-of-order clusters.
    op.file = &file;
    op.buffer = Addr(low.data);
    op.length = 100000;
    op.bounce = Addr(low.bounce);
    op.bounce_bytes = Low::kBounce;
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), std::int32_t(fx.rksys.size()));
    EXPECT_EQ(std::memcmp(low.data, fx.rksys.data(), fx.rksys.size()), 0);
    EXPECT_EQ(file.position, std::uint32_t(fx.rksys.size()));
    EXPECT_EQ(fx.dev.reads, 4u);  // one FAT sector, three clusters
    EXPECT_EQ(fx.dev.writes, 0u);

    // At the end: nothing more.
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), 0);

    // An unaligned window in the middle, through the cluster cache.
    file.position = 700;
    op.length = 900;
    std::memset(low.data, 0xAA, 2000);
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), 900);
    EXPECT_EQ(std::memcmp(low.data, fx.rksys.data() + 700, 900), 0);
    EXPECT_EQ(low.data[900], 0xAA);
    EXPECT_EQ(file.position, 1600u);

    // Clamped at the end.
    file.position = std::uint32_t(fx.rksys.size()) - 10;
    op.length = 100;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), 10);
    EXPECT_EQ(std::memcmp(low.data, fx.rksys.data() + fx.rksys.size() - 10, 10), 0);

    // Zero-length and a position past the end.
    op.length = 0;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), 0);
    file.position = std::uint32_t(fx.rksys.size()) + 5;
    op.length = 10;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), 0);

    // A tiny bounce buffer still works, one sector at a time.
    file.position = 0;
    file.cache_cluster = 0;
    op.length = std::uint32_t(fx.banner.size());
    SetName(op.name, "banner.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    op.bounce_bytes = 512;
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), std::int32_t(fx.banner.size()));
    EXPECT_EQ(std::memcmp(low.data, fx.banner.data(), fx.banner.size()), 0);
    EXPECT_EQ(fx.dev.reads, 1u + 3u);  // FAT once, then 2 + 1 sectors

    // A looping chain (the file claims more clusters than the volume has) is refused, not followed forever.
    SetName(op.name, "loop.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    file.position = 0;
    file.cache_cluster = 0;
    op.length = file.size;
    op.bounce_bytes = Low::kBounce;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), RTFAT_ECORRUPT);

    // A failing transfer ends the operation with EIO.
    SetName(op.name, "rksys.dat");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    file.position = 0;
    file.cache_cluster = 0;
    op.length = file.size;
    fx.dev.reset();
    fx.dev.fail_at = 3;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), RTFAT_EIO);
    fx.dev.reset();
}

// ---- write -------------------------------------------------------------------

static void TestWrite(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    const std::uint32_t cb = fx.img.cluster_bytes();

    // Append within the last cluster: a partial sector is read, merged, written.
    SetName(op.name, "banner.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    rtfat_file file{};
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    file.entry_lba = op.found.entry_lba;
    file.entry_index = op.found.entry_index;
    file.position = file.size;
    Bytes model = fx.banner;
    Bytes add = pattern(100, 0x77);
    std::memcpy(low.data, add.data(), add.size());
    op.file = &file;
    op.buffer = Addr(low.data);
    op.length = 100;
    op.bounce = Addr(low.bounce);
    op.bounce_bytes = Low::kBounce;
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), 100);
    cat(model, add);
    EXPECT_EQ(file.size, std::uint32_t(model.size()));
    EXPECT_EQ(file.position, std::uint32_t(model.size()));
    EXPECT_EQ(fx.dev.writes, 2u);  // the data sector and the directory entry
    EXPECT_TRUE(fx.host_read("banner.bin") == model);

    // Grow past the cluster: allocation from the hint, both FATs, entry updated.
    Bytes more = pattern(cb + 50, 0x99);
    std::memcpy(low.data, more.data(), more.size());
    op.length = std::uint32_t(more.size());
    fx.vol.alloc_hint = 2;
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), std::int32_t(more.size()));
    cat(model, more);
    EXPECT_TRUE(fx.host_read("banner.bin") == model);
    EXPECT_EQ(fx.fat(11), 5u);        // the first free cluster after the directory's 3 and 4
    EXPECT_EQ(fx.fat(5), 0x0FFFFFFFu); // 624 bytes fit in cluster 11, the remaining 450 in one more
    EXPECT_EQ(fx.fat(11, 1), 5u);     // second copy too
    EXPECT_EQ(fx.fat(5, 1), 0x0FFFFFFFu);
    EXPECT_EQ(fx.fat(6), 0u);
    EXPECT_EQ(fx.vol.alloc_hint, 6u);

    // Overwrite in the middle without changing the size: no entry write.
    file.position = 600;
    Bytes mid = pattern(1000, 0xCC);
    std::memcpy(low.data, mid.data(), mid.size());
    op.length = 1000;
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), 1000);
    std::memcpy(model.data() + 600, mid.data(), mid.size());
    EXPECT_TRUE(fx.host_read("banner.bin") == model);
    EXPECT_EQ(file.size, std::uint32_t(model.size()));
    EXPECT_EQ(fx.dev.writes, 2u);  // 1000 bytes from 600 span two clusters of 1024: two data writes
    EXPECT_EQ(file.position, 1600u);

    // Into an empty file: the first cluster is allocated and the entry points at it.
    SetName(op.name, "fresh.sav");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    rtfat_file fresh{};
    fresh.entry_lba = op.found.entry_lba;
    fresh.entry_index = op.found.entry_index;
    Bytes content = pattern(3 * cb + 7, 0xEE);
    std::memcpy(low.data, content.data(), content.size());
    op.file = &fresh;
    op.length = std::uint32_t(content.size());
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), std::int32_t(content.size()));
    EXPECT_EQ(fresh.first_cluster, 6u);
    EXPECT_EQ(fresh.size, std::uint32_t(content.size()));
    EXPECT_TRUE(fx.host_read("fresh.sav") == content);
    riftwii::Fat32File hf;
    EXPECT_TRUE(fx.host_lookup("fresh.sav", hf));
    EXPECT_EQ(hf.entry.first_cluster, 6u);
    EXPECT_EQ(hf.fragments.size(), 1u);  // 6, 7, 8, 9 were free
    EXPECT_EQ(fx.fat(9), 0x0FFFFFFFu);
    // Four clusters: each marked in both FATs, three of them linked in both; four data writes; the entry.
    EXPECT_EQ(fx.dev.writes, 4u * fx.vol.fat_count + 3u * fx.vol.fat_count + 4u + 1u);

    // Reading it back through the engine.
    fresh.position = 0;
    fresh.cache_cluster = 0;
    std::memset(low.data, 0, content.size());
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), std::int32_t(content.size()));
    EXPECT_EQ(std::memcmp(low.data, content.data(), content.size()), 0);

    // Writing beyond the end is refused; zero length does nothing.
    fresh.position = fresh.size + 1;
    op.length = 1;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), RTFAT_EINVAL);
    fresh.position = fresh.size;
    op.length = 0;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), 0);

    // A full FAT: every free cluster taken, the next allocation fails and
    // what was written before stays.
    for (std::uint32_t c = 2; c < fx.img.clusters + 2; ++c) {
        if (fx.fat(c) == 0) fx.img.set_fat(c, 0x0FFFFFFF);
    }
    fresh.position = fresh.size;
    op.length = cb;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), RTFAT_ENOSPC);
    EXPECT_TRUE(fx.host_read("fresh.sav") == content);
}

static bool IsFatWrite(const Fixture& fx, const Device::Attempt& a) {
    return a.write != 0 && a.lba >= fx.vol.fat_lba &&
           a.lba < fx.vol.fat_lba + fx.vol.fat_count * fx.vol.fat_sectors;
}

static void BeginBannerAppend(Fixture& fx, rtfat_op& op, Low& low, rtfat_file& file) {
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "banner.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    file = rtfat_file{};
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    file.position = file.size;
    file.entry_lba = op.found.entry_lba;
    file.entry_index = op.found.entry_index;
    const Bytes append = pattern(fx.img.cluster_bytes() + 800, 0x8A);
    std::memcpy(low.data, append.data(), append.size());
    op.file = &file;
    op.buffer = Addr(low.data);
    op.length = std::uint32_t(append.size());
    op.bounce = Addr(low.bounce);
    op.bounce_bytes = Low::kBounce;
}

// A directory extension has an explicit rollback.  Ordinary file chain
// mutations do not, so any failed mirrored FAT write poisons the volume and
// the caller must remount before trying another mutation.
static void TestOrdinaryFatMutationPoison(Low& low) {
    Fixture grow_ok;
    rtfat_op& probe = *low.op;
    rtfat_file probe_file{};
    BeginBannerAppend(grow_ok, probe, low, probe_file);
    grow_ok.dev.reset();
    EXPECT_TRUE(Run(grow_ok.vol, probe, grow_ok.dev, RTFAT_OP_WRITE) > 0);

    int grew_cases = 0;
    for (std::size_t i = 0; i < grow_ok.dev.history.size(); ++i) {
        if (!IsFatWrite(grow_ok, grow_ok.dev.history[i])) continue;
        Fixture fx;
        rtfat_op& op = *low.op;
        rtfat_file file{};
        BeginBannerAppend(fx, op, low, file);
        fx.dev.reset();
        fx.dev.fail_at = std::uint32_t(i + 1);
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), RTFAT_EIO);
        EXPECT_EQ(fx.vol.mutation_uncertain, 1u);
        SetName(op.name, "later.sav");
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_EIO);
        SetName(op.name, "rksys.dat");
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
        ++grew_cases;
    }
    EXPECT_TRUE(grew_cases >= 4);  // candidate marks and parent links, both copies

    Fixture delete_ok;
    rtfat_op& delete_probe = *low.op;
    std::memset(&delete_probe, 0, sizeof(delete_probe));
    SetName(delete_probe.name, "wiimote.data");
    delete_ok.dev.reset();
    EXPECT_EQ(Run(delete_ok.vol, delete_probe, delete_ok.dev, RTFAT_OP_DELETE), RTFAT_OK);

    int delete_cases = 0;
    for (std::size_t i = 0; i < delete_ok.dev.history.size(); ++i) {
        if (!IsFatWrite(delete_ok, delete_ok.dev.history[i])) continue;
        Fixture fx;
        rtfat_op& op = *low.op;
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, "wiimote.data");
        fx.dev.reset();
        fx.dev.fail_at = std::uint32_t(i + 1);
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_EIO);
        EXPECT_EQ(fx.vol.mutation_uncertain, 1u);
        SetName(op.name, "later.sav");
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_EIO);
        SetName(op.name, "rksys.dat");
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
        ++delete_cases;
    }
    EXPECT_EQ(delete_cases, int(delete_ok.vol.fat_count));
}

// ---- create ------------------------------------------------------------------

static void TestCreate(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));

    // An 8.3 name in lower case: one entry with the NT flags.
    SetName(op.name, "data.bin");
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.lfn_count, 0u);
    EXPECT_EQ(op.found.first_cluster, 0u);
    EXPECT_EQ(op.found.size, 0u);
    EXPECT_EQ(op.found.entry_index, 6u);  // the deleted entry's slot, reused
    riftwii::Fat32File hf;
    EXPECT_TRUE(fx.host_lookup("data.bin", hf));
    EXPECT_EQ(hf.entry.name, "data.bin");
    EXPECT_EQ(hf.entry.short_name, "data.bin");
    EXPECT_EQ(fx.dev.writes, 1u);

    // A long name: two entries, alias ~1, checksum right (the host parses it).
    SetName(op.name, "wiimote.dat2");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.lfn_count, 1u);
    EXPECT_EQ(op.found.lfn_index, 13u);  // after the fixture's 13 entries
    EXPECT_EQ(op.found.entry_index, 14u);
    EXPECT_TRUE(fx.host_lookup("wiimote.dat2", hf));
    EXPECT_EQ(hf.entry.name, "wiimote.dat2");
    EXPECT_EQ(hf.entry.short_name, "WIIMOT~2.DAT");  // ~1 belongs to wiimote.data

    // Existing names, in any case, are refused.
    SetName(op.name, "BANNER.BIN");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_EEXIST);
    SetName(op.name, "Wiimote.Data");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_EEXIST);
    SetName(op.name, "");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_EINVAL);

    // The engine's own lookup finds them, and lists them.
    SetName(op.name, "wiimote.dat2");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(op.found.entry_index, 14u);

    // Fill the directory past its two clusters (64 entries, 15 in use):
    // it grows by a cluster each time the entries run out, the new
    // cluster zeroed and chained after cluster 4, and every file is
    // found afterwards, by the engine and by the host.
    EXPECT_EQ(fx.fat(4), 0x0FFFFFFFu);
    for (int i = 0; i < 100; ++i) {
        char n[16];
        std::snprintf(n, sizeof n, "F%03d.SAV", i);
        SetName(op.name, n);
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    }
    const std::uint32_t third = fx.fat(4);
    EXPECT_TRUE(third >= 2 && third < 0x0FFFFFF8u);
    const std::uint32_t fourth = fx.fat(third);
    EXPECT_TRUE(fourth >= 2 && fourth < 0x0FFFFFF8u);
    EXPECT_EQ(fx.fat(fourth), 0x0FFFFFFFu);  // 115 entries: four clusters of 32
    EXPECT_EQ(fx.fat(third, 1), fourth);      // the second FAT copy too
    EXPECT_EQ(fx.host_names().size(), std::size_t(6 + 2 + 100));  // the host lists the too-long name and the directory too
    const auto cluster_lba = [&](std::uint32_t c) { return fx.vol.data_lba + (c - 2) * fx.vol.sectors_per_cluster; };
    SetName(op.name, "F099.SAV");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(op.found.entry_lba, cluster_lba(fourth) + 1);  // entry 114: the fourth cluster's second sector
    EXPECT_EQ(op.found.entry_index, 2u);
    SetName(op.name, "F049.SAV");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(op.found.entry_lba, cluster_lba(third));  // entry 64: the first of the grown cluster
    EXPECT_EQ(op.found.entry_index, 0u);
    // A long name (two entries) with one entry left in the last sector:
    // never split across sectors, so the directory grows once more and
    // the name starts the fifth cluster.
    for (int i = 100; i < 112; ++i) {
        char n[16];
        std::snprintf(n, sizeof n, "F%03d.SAV", i);
        SetName(op.name, n);
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    }
    EXPECT_EQ(fx.fat(fourth), 0x0FFFFFFFu);  // 127 entries used, one free
    SetName(op.name, "longname9.sv");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    const std::uint32_t fifth = fx.fat(fourth);
    EXPECT_TRUE(fifth >= 2 && fifth < 0x0FFFFFF8u);
    EXPECT_EQ(op.found.lfn_lba, cluster_lba(fifth));
    EXPECT_EQ(op.found.lfn_index, 0u);
    EXPECT_EQ(op.found.entry_index, 1u);
    riftwii::Fat32File grown;
    EXPECT_TRUE(fx.host_lookup("longname9.sv", grown));
    EXPECT_EQ(grown.entry.name, "longname9.sv");
    // The same with room left in the cluster: the name starts the next
    // sector of the fifth cluster, and the entry it skipped is marked
    // deleted so scans read on. (F112 takes the entry marked deleted
    // in the fourth cluster; 13 more fill the fifth's first sector but one.)
    for (int i = 112; i < 126; ++i) {
        char n[16];
        std::snprintf(n, sizeof n, "F%03d.SAV", i);
        SetName(op.name, n);
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    }
    SetName(op.name, "longname8.sv");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(fx.fat(fifth), 0x0FFFFFFFu);
    EXPECT_EQ(op.found.lfn_lba, cluster_lba(fifth) + 1);
    EXPECT_EQ(op.found.lfn_index, 0u);
    EXPECT_TRUE(fx.host_lookup("longname8.sv", grown));
    EXPECT_EQ(fx.img.bytes[(cluster_lba(fifth) * 512) + 15 * 32], 0xE5);  // the skipped entry
    // The engine lists them all.
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_COUNT), 5 + 2 + 112 + 1 + 14 + 1);
    EXPECT_EQ(fx.host_names().size(), std::size_t(6 + 2 + 112 + 1 + 14 + 1));

    // Each possible one-shot failure while extending a full directory is
    // unwound: every FAT copy agrees, the old tail is EOC, the candidate
    // is free, and the directory bytes match the pre-operation image.
    // That includes candidate mark/zero/link and the first dirent write.
    Fixture success;
    rtfat_op& os = *low.op;
    FillDirectoryForGrowth(success, os);
    success.dev.reset();
    SetName(os.name, "GROWN.SAV");
    EXPECT_EQ(Run(success.vol, os, success.dev, RTFAT_OP_CREATE), RTFAT_OK);
    const std::uint32_t growth_transfers = success.dev.attempts;
    EXPECT_TRUE(growth_transfers > 8);
    EXPECT_TRUE(FatCopiesAgree(success));

    for (std::uint32_t fail_at = 1; fail_at <= growth_transfers; ++fail_at) {
        Fixture fy;
        rtfat_op& oy = *low.op;
        FillDirectoryForGrowth(fy, oy);
        const Bytes before = fy.img.bytes;
        fy.dev.reset();
        fy.dev.fail_at = fail_at;
        SetName(oy.name, "GROWN.SAV");
        EXPECT_EQ(Run(fy.vol, oy, fy.dev, RTFAT_OP_CREATE), RTFAT_EIO);
        EXPECT_EQ(fy.vol.mutation_uncertain, 0u);
        EXPECT_TRUE(FatCopiesAgree(fy));
        EXPECT_EQ(fy.fat(4), 0x0FFFFFFFu);
        if (oy.alloc_cluster != 0) {
            // A retry may start at the old hint or at the restored candidate,
            // but it must never skip that known-free candidate.
            EXPECT_TRUE(fy.vol.alloc_hint <= oy.alloc_cluster);
        }
        EXPECT_TRUE(fy.img.bytes == before);
        riftwii::Fat32File missing;
        EXPECT_FALSE(fy.host_lookup("GROWN.SAV", missing));
        EXPECT_TRUE(fy.host_read("rksys.dat") == fy.rksys);
    }

    // A second failure during the recovery sweep leaves consistency
    // unproven.  The volume is poisoned, later mutations fail EIO, and
    // lookups can still safely read the surviving directory.
    int saw_poison = 0;
    for (std::uint32_t fail_at = 1; fail_at <= growth_transfers && !saw_poison; ++fail_at) {
        Fixture fy;
        rtfat_op& oy = *low.op;
        FillDirectoryForGrowth(fy, oy);
        fy.dev.reset();
        fy.dev.fail_at = fail_at;
        fy.dev.fail_at2 = fail_at + 1;
        SetName(oy.name, "GROWN.SAV");
        EXPECT_EQ(Run(fy.vol, oy, fy.dev, RTFAT_OP_CREATE), RTFAT_EIO);
        if (fy.vol.mutation_uncertain == 0) continue;  // first failure preceded the extension
        saw_poison = 1;
        EXPECT_TRUE(fy.dev.attempts > fail_at + 1);  // the remaining recovery copies were still attempted
        SetName(oy.name, "LATER.SAV");
        EXPECT_EQ(Run(fy.vol, oy, fy.dev, RTFAT_OP_CREATE), RTFAT_EIO);
        SetName(oy.name, "rksys.dat");
        EXPECT_EQ(Run(fy.vol, oy, fy.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    }
    EXPECT_TRUE(saw_poison);
}

// ---- delete and rename ---------------------------------------------------------

static void TestDeleteRename(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));

    // Delete a long-named file: both entries gone, the chain released in both FATs.
    SetName(op.name, "wiimote.data");
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_OK);
    riftwii::Fat32File hf;
    EXPECT_FALSE(fx.host_lookup("wiimote.data", hf));
    EXPECT_EQ(fx.fat(20), 0u);
    EXPECT_EQ(fx.fat(20, 1), 0u);
    EXPECT_EQ(fx.img.bytes[fx.img.cluster_lba(3) * 512 + 4 * 32], 0xE5);
    EXPECT_EQ(fx.img.bytes[fx.img.cluster_lba(3) * 512 + 5 * 32], 0xE5);
    EXPECT_EQ(fx.dev.writes, 1u + 1u * fx.vol.fat_count);
    SetName(op.name, "wiimote.data");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_ENOENT);

    // Delete a three-cluster file: all three released.
    SetName(op.name, "rksys.dat");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_OK);
    EXPECT_EQ(fx.fat(12), 0u);
    EXPECT_EQ(fx.fat(13), 0u);
    EXPECT_EQ(fx.fat(14), 0u);
    EXPECT_FALSE(fx.host_lookup("rksys.dat", hf));

    // Rename to a long name: same clusters and size, old entry gone.
    SetName(op.name, "banner.bin");
    SetName(op.name2, "Banner:O.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_EINVAL);  // a colon is not allowed
    SetName(op.name2, "Banner1.bin");  // mixed case: a long name with a short alias
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_OK);
    EXPECT_TRUE(fx.host_lookup("Banner1.bin", hf));
    EXPECT_EQ(hf.entry.first_cluster, 10u);
    EXPECT_EQ(hf.entry.size, std::uint32_t(fx.banner.size()));
    EXPECT_EQ(hf.entry.short_name, "BANNER~1.BIN");
    EXPECT_FALSE(fx.host_lookup("banner.bin", hf));
    EXPECT_TRUE(fx.host_read("Banner1.bin") == fx.banner);

    // Rename onto an existing name, or a missing source, is refused.
    SetName(op.name, "Banner1.bin");
    SetName(op.name2, "loop.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_EEXIST);
    SetName(op.name, "nothere.bin");
    SetName(op.name2, "x.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_ENOENT);
    // Onto itself (the same name to FAT, or its own 8.3 alias): nothing
    // changes, and the file is still there.
    SetName(op.name, "Banner1.bin");
    SetName(op.name2, "banner1.bin");
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_OK);
    EXPECT_EQ(fx.dev.writes, 0u);
    SetName(op.name2, "BANNER~1.BIN");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_OK);
    EXPECT_EQ(fx.dev.writes, 0u);
    EXPECT_TRUE(fx.host_lookup("Banner1.bin", hf));
    EXPECT_TRUE(fx.host_read("Banner1.bin") == fx.banner);
    SetName(op.name, "nothere.bin");
    SetName(op.name2, "NOTHERE.BIN");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_ENOENT);

    // And back to a short one.
    SetName(op.name, "Banner1.bin");
    SetName(op.name2, "banner.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_OK);
    EXPECT_TRUE(fx.host_lookup("banner.bin", hf));
    EXPECT_EQ(hf.entry.short_name, "banner.bin");
    EXPECT_FALSE(fx.host_lookup("Banner1.bin", hf));
}

// A folder is deleted only when empty: deleting one with files in it would
// free the folder's own cluster and leave its files' chains taken with
// nothing pointing at them (lost clusters). Hidden files count too.
static void TestDeleteFolder(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "dir");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_MKDIR), RTFAT_OK);
    SetName(op.name, "dir");
    op.want_dirs = 1;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    const std::uint32_t dir = op.found.first_cluster;
    EXPECT_TRUE(dir >= 2);

    // A file in it, with a cluster of data.
    op.dir_cluster = dir;
    op.want_dirs = 0;
    SetName(op.name, "x.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    rtfat_file file{};
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    file.entry_lba = op.found.entry_lba;
    file.entry_index = op.found.entry_index;
    const Bytes data = pattern(600, 0x42);
    std::memcpy(low.data, data.data(), data.size());
    op.file = &file;
    op.buffer = Addr(low.data);
    op.length = std::uint32_t(data.size());
    op.bounce = Addr(low.bounce);
    op.bounce_bytes = Low::kBounce;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), std::int32_t(data.size()));
    const std::uint32_t xc = file.first_cluster;
    EXPECT_TRUE(xc >= 2);
    EXPECT_EQ(fx.fat(xc), 0x0FFFFFFFu);

    // Not empty: refused, nothing changed.
    op.dir_cluster = 0;
    op.want_dirs = 1;
    SetName(op.name, "dir");
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_EACCESS);
    EXPECT_EQ(fx.dev.writes, 0u);
    EXPECT_EQ(fx.fat(dir), 0x0FFFFFFFu);
    EXPECT_EQ(fx.fat(xc), 0x0FFFFFFFu);
    riftwii::Fat32File hf;
    EXPECT_TRUE(fx.host_lookup("dir/x.bin", hf));

    // A hidden file keeps it from going too.
    op.dir_cluster = dir;
    op.want_dirs = 0;
    SetName(op.name, "x.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_OK);
    EXPECT_EQ(fx.fat(xc), 0u);
    op.want_hidden = 1;
    SetName(op.name, "h.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    op.want_hidden = 0;
    op.dir_cluster = 0;
    op.want_dirs = 1;
    SetName(op.name, "dir");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_EACCESS);
    op.dir_cluster = dir;
    op.want_dirs = 0;
    op.want_hidden = 1;
    SetName(op.name, "h.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_OK);
    op.want_hidden = 0;

    // Empty ("." and ".." only, deleted entries ignored): it goes, and its
    // cluster is released in both FATs.
    op.dir_cluster = 0;
    op.want_dirs = 1;
    SetName(op.name, "dir");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_OK);
    EXPECT_EQ(fx.fat(dir), 0u);
    EXPECT_TRUE(FatCopiesAgree(fx));
    EXPECT_FALSE(fx.host_lookup("dir", hf));
}

// Every long name gets its own 8.3 alias: past ~9 the number grows to two
// digits on a five-character base (~10..~99), and a name's own "~" stays
// out of the alias, whose only "~" is the one before its number.
static void TestAliases(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    std::vector<std::string> names;
    for (int i = 0; i < 12; ++i) {
        char n[32];
        std::snprintf(n, sizeof n, "ghostfile%02d.rkg", i);
        names.push_back(n);
    }
    names.push_back("a~b~longname1.bin");
    names.push_back("a~b~longname2.bin");
    std::vector<std::string> aliases;
    for (const std::string& name : names) {
        SetName(op.name, name.c_str());
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
        riftwii::Fat32File hf;
        EXPECT_TRUE(fx.host_lookup(name, hf));
        aliases.push_back(hf.entry.short_name);
    }
    for (std::size_t i = 0; i < aliases.size(); ++i) {
        for (std::size_t j = i + 1; j < aliases.size(); ++j) {
            if (aliases[i] == aliases[j]) {
                std::cerr << "FAILED: " << names[i] << " and " << names[j] << " share " << aliases[i] << std::endl;
                g_failures++;
            }
        }
    }
    EXPECT_EQ(aliases[0], std::string("GHOSTF~1.RKG"));
    EXPECT_EQ(aliases[8], std::string("GHOSTF~9.RKG"));
    EXPECT_EQ(aliases[9], std::string("GHOST~10.RKG"));
    EXPECT_EQ(aliases[11], std::string("GHOST~12.RKG"));
    EXPECT_EQ(aliases[12], std::string("ABLONG~1.BIN"));
    EXPECT_EQ(aliases[13], std::string("ABLONG~2.BIN"));
    // Each opens by its alias too.
    SetName(op.name, "GHOST~11.RKG");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
}

// A folder whose chain loops is corrupt once it passes FAT's limit of
// 65,536 entries (2 MiB), not after as many clusters as the volume has:
// on a card that scan held the game for minutes.
static void TestLoopingFolder(Low& low) {
    Image img(512, 1, 0, 8192);  // 4 MiB of one-sector clusters
    Device dev(img);
    Bytes deleted(2 * 512, 0);  // entries that do not end the folder
    for (std::size_t i = 0; i < deleted.size(); i += 32) deleted[i] = 0xE5;
    img.write_data({2, 3}, deleted);
    img.set_fat(3, 2);
    rtfat_volume vol{};
    vol.sectors_per_cluster = 1;
    vol.fat_lba = img.reserved;
    vol.fat_count = img.fats;
    vol.fat_sectors = img.fat_sectors;
    vol.data_lba = static_cast<std::uint32_t>(img.data_start_sector());
    vol.cluster_count = img.clusters;
    vol.dir_cluster = 2;
    vol.alloc_hint = 4;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "nothere.bin");
    EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_LOOKUP), RTFAT_ECORRUPT);
    EXPECT_TRUE(dev.reads <= 4096u + 2u * img.fat_sectors);  // 2 MiB of entries, and the FAT
}

static std::uint32_t ReadFat(const fatimg::Image& img, std::uint32_t c) {
    const std::uint8_t* p = img.bytes.data() + (std::uint64_t(img.reserved) * 512) + std::uint64_t(c) * 4;
    return (std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24)) & 0x0FFFFFFFu;
}

// A folder at FAT's limit (65,536 entries, 2 MiB) is full: a new entry is
// refused instead of growing it past what every later scan accepts (BUG-09).
static void TestFullFolder(Low& low) {
    const std::uint32_t spc = 128;                 // 64 KiB clusters: the limit is 32 of them
    Image img(512, spc, 0, 64);
    Device dev(img);
    std::vector<std::uint32_t> chain;
    for (std::uint32_t c = 2; c < 2 + 32; ++c) chain.push_back(c);
    Bytes entries;
    for (std::uint32_t i = 0; i < 65536; ++i) {
        char name[12];
        std::snprintf(name, sizeof name, "F%07uBIN", static_cast<unsigned>(i));
        cat(entries, short_entry(name, 0x20, 0, 0));
    }
    if (!img.write_dir(chain, entries)) g_failures++;
    rtfat_volume vol{};
    vol.sectors_per_cluster = spc;
    vol.fat_lba = img.reserved;
    vol.fat_count = img.fats;
    vol.fat_sectors = img.fat_sectors;
    vol.data_lba = static_cast<std::uint32_t>(img.data_start_sector());
    vol.cluster_count = img.clusters;
    vol.dir_cluster = 2;
    vol.alloc_hint = 40;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "NEW.BIN");
    EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_CREATE), RTFAT_ENOSPC);
    EXPECT_EQ(ReadFat(img, 33), 0x0FFFFFFFu);      // the folder still ends where it did
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "F0000007.BIN");
    EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_LOOKUP), RTFAT_OK);  // and is still read
}

// ---- names longer than NAND allows ----------------------------------------------

// Riivolution keeps saves on the card under any name that fits a path;
// packs rely on that (Galaxy 63 stores its Blue Coins in BlueCoinData.bin).
// Such a name is created, found, written, read, renamed and deleted by its
// full name, and listed under its 8.3 alias, which opens the same file.
static void TestLongNames(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    const int before = Run(fx.vol, op, fx.dev, RTFAT_OP_COUNT);

    SetName(op.name, "BlueCoinData.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.lfn_count, 2u);  // 16 characters: two long entries
    EXPECT_EQ(std::string(op.found.name), "BlueCoinData.bin");
    EXPECT_EQ(std::string(op.found.alias), "BLUECO~1.BIN");
    riftwii::Fat32File hf;
    EXPECT_TRUE(fx.host_lookup("BlueCoinData.bin", hf));
    EXPECT_EQ(hf.entry.short_name, "BLUECO~1.BIN");
    SetName(op.name, "bluecoindata.BIN");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_EEXIST);  // any case

    // Found by its name, in any case, and by its alias.
    SetName(op.name, "BLUECOINDATA.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(std::string(op.found.name), "BlueCoinData.bin");
    SetName(op.name, "bleuco~1.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
    SetName(op.name, "blueco~1.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);

    // Written and read back.
    rtfat_file file{};
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    file.entry_lba = op.found.entry_lba;
    file.entry_index = op.found.entry_index;
    Bytes data = pattern(117, 0x42);
    std::memcpy(low.data, data.data(), data.size());
    op.file = &file;
    op.buffer = Addr(low.data);
    op.length = std::uint32_t(data.size());
    op.bounce = Addr(low.bounce);
    op.bounce_bytes = Low::kBounce;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), std::int32_t(data.size()));
    EXPECT_TRUE(fx.host_read("BlueCoinData.bin") == data);
    file.position = 0;
    std::memset(low.data, 0, data.size());
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), std::int32_t(data.size()));
    EXPECT_TRUE(std::memcmp(low.data, data.data(), data.size()) == 0);

    // Listed under the alias, so a ReadDir buffer of 13 bytes per name
    // always holds it; counted like any file.
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_COUNT), before + 1);
    std::memset(low.data, 0xAA, 13 * 8);
    op.buffer = Addr(low.data);
    op.length = 8;
    const int listed = Run(fx.vol, op, fx.dev, RTFAT_OP_LIST);
    EXPECT_EQ(listed, before + 1);
    {
        const char* p = reinterpret_cast<const char*>(low.data);
        std::size_t at = 0;
        bool seen = false;
        for (int i = 0; i < listed; ++i) {
            const std::string n(p + at);
            EXPECT_TRUE(n.size() <= 12);
            if (n == "BLUECO~1.BIN") seen = true;
            at += n.size() + 1;
        }
        EXPECT_TRUE(seen);
        EXPECT_TRUE(at <= std::size_t(13) * 8);
    }

    // Renamed to another long name and deleted by it.
    SetName(op.name, "BlueCoinData.bin");
    SetName(op.name2, "BlueCoinDataOld.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_OK);
    EXPECT_TRUE(fx.host_read("BlueCoinDataOld.bin") == data);
    EXPECT_FALSE(fx.host_lookup("BlueCoinData.bin", hf));
    SetName(op.name, "BlueCoinDataOld.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_OK);
    EXPECT_FALSE(fx.host_lookup("BlueCoinDataOld.bin", hf));
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_COUNT), before);

    // The longest name a path holds.
    const std::string longest(63, 'n');
    SetName(op.name, longest.c_str());
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.lfn_count, 5u);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_TRUE(fx.host_lookup(longest, hf));
}

// ---- a long name straddling two sectors ------------------------------------------

static void TestStraddle(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    // Entries 13 and 14 of the first sector filled, then a long name whose
    // long entry is the sector's last (15) and whose short entry opens the
    // next sector.
    std::uint8_t* dir = fx.img.cluster(3);
    Bytes fill;
    cat(fill, short_entry("PAD0    BIN", 0x20, 0, 0));
    cat(fill, short_entry("PAD1    BIN", 0x20, 0, 0));
    cat(fill, lfn_entries(ucs(u"strad.dle1"), "STRAD~1 DLE", 0x20, 20, 77));
    std::memcpy(dir + 13 * 32, fill.data(), fill.size());

    SetName(op.name, "strad.dle1");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(op.found.lfn_index, 15u);
    EXPECT_EQ(op.found.lfn_lba, std::uint32_t(fx.img.cluster_lba(3)));
    EXPECT_EQ(op.found.entry_lba, std::uint32_t(fx.img.cluster_lba(3)) + 1);
    EXPECT_EQ(op.found.entry_index, 0u);
    riftwii::Fat32File hf;
    EXPECT_TRUE(fx.host_lookup("strad.dle1", hf));

    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_OK);
    EXPECT_FALSE(fx.host_lookup("strad.dle1", hf));
    EXPECT_TRUE(fx.host_lookup("pad1.bin", hf));  // the neighbour survives
    EXPECT_EQ(dir[15 * 32], 0xE5);
    EXPECT_EQ(dir[16 * 32], 0xE5);
    EXPECT_EQ(fx.dev.writes, 2u + 1u * fx.vol.fat_count);  // two directory sectors, the FAT copies
    EXPECT_EQ(fx.fat(20), 0u);

    // The freed slots (15 in sector 0, 0 in sector 1) are not one run: a
    // two-entry name goes to the first sector holding two free entries in a
    // row, the second sector's 0 (freed) and 1 (never used).
    SetName(op.name, "Mixed.cas");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.lfn_lba, std::uint32_t(fx.img.cluster_lba(3)) + 1);
    EXPECT_EQ(op.found.lfn_index, 0u);
    EXPECT_EQ(op.found.entry_index, 1u);
    EXPECT_TRUE(fx.host_lookup("Mixed.cas", hf));
    EXPECT_EQ(hf.entry.short_name, "MIXED~1.CAS");
}

// New entries over the end-of-directory entry leave an end behind them
// (BUG-17): the slots after the 0x00 hold whatever was on the card, and
// read as entries once the 0x00 before them is gone.
static void TestEndMarker(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    std::uint8_t* dir = fx.img.cluster(3);
    EXPECT_EQ(dir[13 * 32], 0u);  // the save folder ends at slot 13
    // Left-over entries past the end: one in the end's own sector, one at
    // the start of the next.
    const Bytes ghost_a = short_entry("GHOSTA  BIN", 0x20, 0, 0);
    const Bytes ghost_b = short_entry("GHOSTB  BIN", 0x20, 0, 0);
    std::memcpy(dir + 15 * 32, ghost_a.data(), 32);
    std::memcpy(dir + 16 * 32, ghost_b.data(), 32);
    riftwii::Fat32File hf;
    SetName(op.name, "ghosta.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);

    // The deleted slot 6 taken first, so that what follows goes to the end.
    SetName(op.name, "new.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.entry_index, 6u);

    // Two entries at slots 13 and 14: slot 15 after them is zeroed.
    SetName(op.name, "Mixed.cas");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.entry_index, 14u);
    EXPECT_EQ(dir[15 * 32], 0u);
    SetName(op.name, "ghosta.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
    EXPECT_FALSE(fx.host_lookup("ghosta.bin", hf));

    // One entry at slot 15 fills the sector: the next one gets the end.
    SetName(op.name, "last.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.entry_lba, std::uint32_t(fx.img.cluster_lba(3)));
    EXPECT_EQ(op.found.entry_index, 15u);
    EXPECT_EQ(dir[16 * 32], 0u);
    SetName(op.name, "ghostb.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
    EXPECT_FALSE(fx.host_lookup("ghostb.bin", hf));
    EXPECT_TRUE(fx.host_lookup("Mixed.cas", hf));
    EXPECT_TRUE(fx.host_lookup("last.bin", hf));
}

// ---- list, count, usage -----------------------------------------------------------

static void TestList(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    const std::uint32_t cb = fx.img.cluster_bytes();

    // Files only: no directories, no label, no deleted; a long name ISFS
    // cannot hold appears under its short alias (and opens by it).
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_COUNT), 5);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_USAGE), 5);
    const std::uint32_t blocks = (std::uint32_t(fx.banner.size()) + 16383) / 16384 + (3 * cb + 16383) / 16384 +
                                 (77 + 16383) / 16384 + ((fx.img.clusters + 10) * cb + 16383) / 16384;
    EXPECT_EQ(op.usage_blocks, blocks);

    // The names are packed as IOS packs them: one after another, each
    // NUL-terminated, in a buffer of 13 bytes per name asked for.
    std::memset(low.data, 0xAA, 13 * 8);
    op.buffer = Addr(low.data);
    op.length = 8;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LIST), 5);
    {
        const char* p = reinterpret_cast<const char*>(low.data);
        const char* expect[5] = {"banner.bin", "RKSYS.DAT", "wiimote.data", "LOOP.BIN", "TOOLON~1.TXT"};
        std::size_t at = 0;
        for (const char* e : expect) {
            EXPECT_EQ(std::string(p + at), e);
            at += std::string(e).size() + 1;
        }
        EXPECT_EQ(at, std::size_t(11 + 10 + 13 + 9 + 13));
        EXPECT_EQ(low.data[at], 0xAA);  // untouched beyond the names
    }
    SetName(op.name, "toolon~1.txt");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);

#ifndef RTFAT_REFERENCE
    // In netplay: in order of their characters, and the first ones when not all fit.
    std::FILE* const transcript = fs_trace::output;
    const std::uint64_t transfers = fs_trace::transfers;
    fs_trace::output = nullptr;
    fx.vol.sort_names = 1;
    for (const std::uint32_t room : {8u, 5u, 3u, 1u, 0u}) {
        std::memset(low.data, 0xAA, 13 * 8);
        op.buffer = Addr(low.data);
        op.length = room;
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LIST), int(std::min(room, 5u)));
        const char* p = reinterpret_cast<const char*>(low.data);
        const char* expect[5] = {"LOOP.BIN", "RKSYS.DAT", "TOOLON~1.TXT", "banner.bin", "wiimote.data"};
        std::size_t at = 0;
        for (std::uint32_t n = 0; n < std::min(room, 5u); ++n) {
            EXPECT_EQ(std::string(p + at), expect[n]);
            at += std::string(expect[n]).size() + 1;
        }
        for (std::size_t past = 13 * room; past < 13 * 8; ++past) EXPECT_EQ(low.data[past], 0xAA);
    }
    fx.vol.sort_names = 0;
    fs_trace::transfers = transfers;
    fs_trace::output = transcript;
#endif

    op.length = 2;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LIST), 2);
    op.length = 0;
    op.buffer = 0;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LIST), 0);
    op.length = 1;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LIST), RTFAT_EINVAL);

    // A hidden entry (the runtime's clone marker): skipped by lookups,
    // listings and usage unless the operation asks for hidden entries;
    // a creation of its name still collides. The host sees it as any file.
    SetName(op.name, "riftwii.cln");
    op.want_hidden = 1;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    EXPECT_EQ(op.found.attributes, 0x22u);
    riftwii::Fat32File marker;
    EXPECT_TRUE(fx.host_lookup("riftwii.cln", marker));
    op.want_hidden = 0;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_COUNT), 5);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_USAGE), 5);
    op.buffer = Addr(low.data);
    op.length = 8;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LIST), 5);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_EEXIST);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_ENOENT);
    op.want_hidden = 1;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(op.found.attributes, 0x22u);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_COUNT), 6);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_DELETE), RTFAT_OK);
    EXPECT_FALSE(fx.host_lookup("riftwii.cln", marker));
    op.want_hidden = 0;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);  // the name is free again

    // Internal staging names can be promoted without exposing the stage:
    // force-hidden CREATE, then force-visible RENAME.
    SetName(op.name, "stage.sav");
    op.want_hidden = 1;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    SetName(op.name, "stage.sav");
    SetName(op.name2, "dest.sav");
    op.want_hidden = 2;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_RENAME), RTFAT_OK);
    op.want_hidden = 0;
    SetName(op.name, "dest.sav");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    EXPECT_EQ(op.found.attributes, 0x20u);
}

static void TestUsageSizeLimits(Low& low) {
    Fixture fx;
    rtfat_op& op = *low.op;
    struct UsageCase {
        std::uint32_t size;
        std::uint32_t blocks;
    };
    const UsageCase cases[] = {
        {0u, 0u},
        {1u, 1u},
        {16383u, 1u},
        {16384u, 1u},
        {16385u, 2u},
        {0xFFFFC000u, 262143u},
        {0xFFFFC001u, 262144u},
        {0xFFFFF000u, 262144u},
        {0xFFFFFFFFu, 262144u},
    };
    for (const UsageCase& usage : cases) {
        // GetUsage only reads directory metadata, so the image needs no
        // multi-gigabyte data chain for these FAT32 size-limit cases.
        const Bytes entry = short_entry("LARGE   BIN", 0x20, 10, usage.size);
        EXPECT_TRUE(fx.img.write_dir({3}, entry));
        std::memset(&op, 0, sizeof(op));
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_USAGE), 1);
        EXPECT_EQ(op.usage_blocks, usage.blocks);
    }
}

// ---- a bigger geometry: 8 sectors per cluster, the FAT crossing sectors -----------------

static void TestGeometry(Low& low) {
    Fixture fx(8);
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    // 256 clusters of 4 KiB: the FAT spans two sectors (128 entries each);
    // allocate past cluster 128 to cross them.
    for (std::uint32_t c = 2; c < 130; ++c) {
        if (fx.fat(c) == 0) fx.img.set_fat(c, 0x0FFFFFFF);
    }
    SetName(op.name, "big.sav");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_CREATE), RTFAT_OK);
    rtfat_file f{};
    f.entry_lba = op.found.entry_lba;
    f.entry_index = op.found.entry_index;
    const Bytes content = pattern(5 * fx.img.cluster_bytes() + 123, 0x5A);
    std::memcpy(low.data, content.data(), content.size());
    op.file = &f;
    op.buffer = Addr(low.data);
    op.length = std::uint32_t(content.size());
    op.bounce = Addr(low.bounce);
    op.bounce_bytes = Low::kBounce;
    fx.vol.alloc_hint = 100;
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), std::int32_t(content.size()));
    EXPECT_EQ(f.first_cluster, 130u);
    EXPECT_EQ(fx.fat(130), 131u);
    EXPECT_EQ(fx.fat(134), 135u);
    EXPECT_EQ(fx.fat(135), 0x0FFFFFFFu);  // five full clusters and 123 bytes: six
    EXPECT_TRUE(fx.host_read("big.sav") == content);
    f.position = 0;
    f.cache_cluster = 0;
    std::memset(low.data, 0, content.size());
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), std::int32_t(content.size()));
    EXPECT_EQ(std::memcmp(low.data, content.data(), content.size()), 0);
    EXPECT_EQ(fx.vol.alloc_hint, 136u);
}

// ---- atomic-commit ghost: hidden stage renamed visible, old must die ----
static void TestCommitGhost(Low& low) {
    // Single-sector clusters like the SD card; the save folder grows past
    // one sector during the run, like the 37-entry folder on the card.
    // Each round mimics the atomic import commit: hidden stage created,
    // written, renamed visible. Afterwards the stage name must resolve
    // to nothing (even hidden-aware), and no two live files may share a
    // cluster (the card showed a stage sharing banner.bin's chain).
    fatimg::Image img(512, 1, 0, 1024);
    Device dev(img);
    rtfat_volume vol{};
    vol.sectors_per_cluster = 1;
    vol.fat_lba = img.reserved;
    vol.fat_count = img.fats;
    vol.fat_sectors = img.fat_sectors;
    vol.data_lba = static_cast<std::uint32_t>(img.data_start_sector());
    vol.cluster_count = img.clusters;
    vol.dir_cluster = 3;
    vol.alloc_hint = 4;
    Bytes root;
    cat(root, short_entry("SAVE       ", 0x10, 3, 0));
    EXPECT_TRUE(img.write_dir({2}, root));
    Bytes dot;
    cat(dot, short_entry(".          ", 0x10, 3, 0));
    cat(dot, short_entry("..         ", 0x10, 2, 0));
    EXPECT_TRUE(img.write_dir({3}, dot));
    rtfat_op& op = *low.op;
    Bytes payload = pattern(3 * 512 + 100, 0x5A);
    std::vector<std::uint32_t> dst_first;
    for (int i = 0; i < 30; ++i) {
        char dst[16];
        std::snprintf(dst, sizeof dst, "F%03d.BIN", i);
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, ".rwstage.tmp");
        op.want_hidden = 1;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_CREATE), RTFAT_OK);
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, ".rwstage.tmp");
        op.want_hidden = 1;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_LOOKUP), RTFAT_OK);
        rtfat_file file{};
        file.first_cluster = op.found.first_cluster;
        file.size = 0;
        file.position = 0;
        file.entry_lba = op.found.entry_lba;
        file.entry_index = op.found.entry_index;
        std::memcpy(low.data, payload.data(), payload.size());
        op.file = &file;
        op.buffer = Addr(low.data);
        op.length = static_cast<std::uint32_t>(payload.size());
        op.bounce = Addr(low.bounce);
        op.bounce_bytes = Low::kBounce;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_WRITE), std::int32_t(payload.size()));
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, ".rwstage.tmp");
        SetName(op.name2, dst);
        op.want_hidden = 2;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_RENAME), RTFAT_OK);
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, ".rwstage.tmp");
        op.want_hidden = 1;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, dst);
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_LOOKUP), RTFAT_OK);
        dst_first.push_back(op.found.first_cluster);
    }
    EXPECT_EQ(dst_first.size(), std::size_t(30));
    // Every live chain exclusive: walk each file, no cluster twice.
    std::vector<char> seen(img.clusters + 2, 0);
    seen[3] = 1;
    for (std::uint32_t first : dst_first) {
        std::uint32_t c = first;
        std::uint32_t n = 0;
        while (c >= 2 && c < 0x0FFFFFF8u && n < 100) {
            EXPECT_FALSE(seen[c]);
            seen[c] = 1;
            c = ReadFat(img, c);
            ++n;
        }
        EXPECT_TRUE(c >= 0x0FFFFFF8u);
    }
    // The host reader agrees: every file present with its bytes, the
    // stage name resolving to nothing.
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(img.reader(), v, err));
    std::vector<riftwii::Fat32Entry> entries;
    EXPECT_TRUE(v.list("/save", entries, err));
    std::size_t files = 0;
    for (const auto& e : entries) {
        if (e.name != "." && e.name != "..") ++files;
    }
    EXPECT_EQ(files, std::size_t(30));
    riftwii::Fat32File f;
    EXPECT_FALSE(v.lookup("/save/.rwstage.tmp", f, err));
    for (int i = 0; i < 30; ++i) {
        char dst[16];
        std::snprintf(dst, sizeof dst, "/save/F%03d.BIN", i);
        EXPECT_TRUE(v.lookup(dst, f, err));
        EXPECT_EQ(f.entry.size, std::uint32_t(payload.size()));
    }
    for (int i = 0; i < 30; i += 7) {
        char dst[16];
        std::snprintf(dst, sizeof dst, "/save/F%03d.BIN", i);
        EXPECT_TRUE(v.lookup(dst, f, err));
        Bytes out(f.entry.size);
        EXPECT_TRUE(v.read(f, 0, out.data(), out.size()));
        EXPECT_TRUE(out == payload);
    }
}

// ---- NSMBW's first save through the import (seen on a Dolphin card) ----
static void TestCommitOverExisting(Low& low) {
    // The game creates an empty NerSMBW.sav on the card, then renames its
    // NAND copy over it (backup, stage in, backup out), then imports
    // banner.bin into a new name. The card was left with the stage's
    // entry next to banner.bin, both on one chain.
    fatimg::Image img(512, 64, 0, 256);
    Device dev(img);
    rtfat_volume vol{};
    vol.sectors_per_cluster = 64;
    vol.fat_lba = img.reserved;
    vol.fat_count = img.fats;
    vol.fat_sectors = img.fat_sectors;
    vol.data_lba = static_cast<std::uint32_t>(img.data_start_sector());
    vol.cluster_count = img.clusters;
    vol.dir_cluster = 3;
    vol.alloc_hint = 4;
    Bytes root;
    cat(root, short_entry("SAVE       ", 0x10, 3, 0));
    EXPECT_TRUE(img.write_dir({2}, root));
    Bytes dot;
    cat(dot, short_entry(".          ", 0x10, 3, 0));
    cat(dot, short_entry("..         ", 0x10, 2, 0));
    EXPECT_TRUE(img.write_dir({3}, dot));
    rtfat_op& op = *low.op;
    const Bytes payload = pattern(57 * 512 + 160, 0x33);
    auto make = [&](const char* name) {
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, name);
        op.want_hidden = 1;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_CREATE), RTFAT_OK);
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, name);
        op.want_hidden = 1;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_LOOKUP), RTFAT_OK);
        rtfat_file file{};
        file.first_cluster = op.found.first_cluster;
        file.entry_lba = op.found.entry_lba;
        file.entry_index = op.found.entry_index;
        std::memcpy(low.data, payload.data(), payload.size());
        op.file = &file;
        op.buffer = Addr(low.data);
        op.length = static_cast<std::uint32_t>(payload.size());
        op.bounce = Addr(low.bounce);
        op.bounce_bytes = Low::kBounce;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_WRITE), std::int32_t(payload.size()));
    };
    auto rename = [&](const char* from, const char* to, int hidden) {
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, from);
        SetName(op.name2, to);
        op.want_hidden = hidden;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_RENAME), RTFAT_OK);
    };
    auto gone = [&](const char* name) {
        std::memset(&op, 0, sizeof(op));
        SetName(op.name, name);
        op.want_hidden = 1;
        EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_LOOKUP), RTFAT_ENOENT);
    };
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "NerSMBW.sav");
    EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_CREATE), RTFAT_OK);
    make(".rwstage.tmp");
    rename("NerSMBW.sav", ".rwback.tmp", 1);
    rename(".rwstage.tmp", "NerSMBW.sav", 2);
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, ".rwback.tmp");
    op.want_hidden = 1;
    EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_DELETE), RTFAT_OK);
    gone(".rwstage.tmp");
    gone(".rwback.tmp");
    make(".rwstage.tmp");
    rename(".rwstage.tmp", "banner.bin", 2);
    gone(".rwstage.tmp");
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "banner.bin");
    EXPECT_EQ(Run(vol, op, dev, RTFAT_OP_LOOKUP), RTFAT_OK);
}

static void TestRecoveryFailures(Low& low) {
    Fixture prepared;
    FillDirectoryForGrowth(prepared, *low.op);
    const Bytes full_directory = prepared.img.bytes;
    const rtfat_volume volume = prepared.vol;
    auto grow = [&](Fixture& fixture, std::uint32_t first_failure, std::uint32_t second_failure) {
        fixture.img.bytes = full_directory;
        fixture.vol = volume;
        fixture.dev.reset();
        fixture.dev.fail_at = first_failure;
        fixture.dev.fail_at2 = second_failure;
        std::memset(low.op, 0, sizeof(*low.op));
        SetName(low.op->name, "GROWN.SAV");
        return Run(fixture.vol, *low.op, fixture.dev, RTFAT_OP_CREATE);
    };
    Fixture success;
    EXPECT_EQ(grow(success, 0, 0), RTFAT_OK);
    const auto ordinary_transfers = success.dev.attempts;
    std::uint32_t recovery_failures = 0;
    for (std::uint32_t first = 1; first <= ordinary_transfers; ++first) {
        Fixture recovered;
        EXPECT_EQ(grow(recovered, first, 0), RTFAT_EIO);
        EXPECT_EQ(recovered.vol.mutation_uncertain, 0u);
        const auto recovery_end = recovered.dev.attempts;
        // Inject an additional failure at every read and write in every
        // recovery sweep, including both FAT copies and both clusters.
        for (std::uint32_t second = first + 1; second <= recovery_end; ++second) {
            Fixture failed;
            EXPECT_EQ(grow(failed, first, second), RTFAT_EIO);
            EXPECT_TRUE(failed.dev.attempts >= second);
            EXPECT_EQ(failed.vol.mutation_uncertain, 1u);
            ++recovery_failures;
        }
    }
    EXPECT_TRUE(recovery_failures >= 32u);
}

static void TestTransferBufferCalls(Low& low) {
    Fixture fx(64);
    auto* bounce = LowBuffer(16384);
    if (!bounce) {
        ++g_failures;
        return;
    }
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    SetName(op.name, "banner.bin");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    const rtfat_dirent entry = op.found;
    auto read_with_buffer = [&](std::uint32_t bounce_bytes) {
        rtfat_file file{};
        file.first_cluster = entry.first_cluster;
        file.size = entry.size;
        file.entry_lba = entry.entry_lba;
        file.entry_index = entry.entry_index;
        op.file = &file;
        op.buffer = Addr(low.data);
        op.length = entry.size;
        op.bounce = Addr(bounce);
        op.bounce_bytes = bounce_bytes;
        fx.dev.reset();
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), static_cast<std::int32_t>(entry.size));
        EXPECT_TRUE(std::memcmp(low.data, fx.banner.data(), fx.banner.size()) == 0);
        return fx.dev.attempts;
    };
    // Two fragmented clusters: the unchanged 16 KiB buffer takes three
    // data reads and one FAT read. Halving it adds two IOS requests.
    EXPECT_EQ(read_with_buffer(16384), 4u);
    EXPECT_EQ(read_with_buffer(8192), 6u);
}

#ifndef RTFAT_REFERENCE
// ---- direct transfers ----------------------------------------------------------

// With fast_io, whole sectors that sit 32-byte aligned in the caller's
// buffer move straight between it and the card, a cluster per transfer;
// partial sectors and misaligned buffers go through the bounce as before.
// The reference engine has no fast_io, so this runs with the transcript
// paused: the differential test compares the scenarios both engines share.
static void TestDirect(Low& low) {
    std::FILE* const transcript = fs_trace::output;
    const std::uint64_t transfers = fs_trace::transfers;
    fs_trace::output = nullptr;
    Fixture fx(16);  // 8 KiB clusters, four times the 2 KiB bounce
    rtfat_op& op = *low.op;
    std::memset(&op, 0, sizeof(op));
    const std::uint32_t cb = fx.img.cluster_bytes();
    EXPECT_EQ(cb, 8192u);
    SetName(op.name, "rksys.dat");
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_LOOKUP), RTFAT_OK);
    rtfat_file file{};
    file.first_cluster = op.found.first_cluster;
    file.size = op.found.size;
    file.entry_lba = op.found.entry_lba;
    file.entry_index = op.found.entry_index;
    op.file = &file;
    op.bounce = Addr(low.bounce);
    op.bounce_bytes = Low::kBounce;

    struct ReadCase {
        std::uint32_t fast_io, misalign, reads;
    };
    const ReadCase reads[] = {
        {0, 0, 1 + 3 * 4},  // the FAT sector, then each cluster in four bounce loads
        {1, 0, 1 + 3},      // each cluster in one transfer, into the buffer itself
        {1, 4, 1 + 3 * 4},  // misaligned: through the bounce
    };
    for (const ReadCase& rc : reads) {
        std::uint8_t* const buffer = low.data + rc.misalign;
        std::memset(low.data, 0xAA, 3 * cb + 64);
        file.position = 0;
        file.cache_cluster = 0;
        op.fast_io = rc.fast_io;
        op.buffer = Addr(buffer);
        op.length = 3 * cb;
        fx.dev.reset();
        EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), std::int32_t(3 * cb));
        EXPECT_EQ(std::memcmp(buffer, fx.rksys.data(), 3 * cb), 0);
        EXPECT_EQ(buffer[3 * cb], 0xAA);  // nothing past the request
        EXPECT_EQ(fx.dev.reads, rc.reads);
    }

    // A read that starts and ends inside sectors: the partial sectors at
    // both ends through the bounce, the whole ones between straight in.
    file.position = 100;
    file.cache_cluster = 0;
    op.fast_io = 1;
    op.buffer = Addr(low.data);
    op.length = 2 * cb;
    std::memset(low.data, 0xAA, 2 * cb + 64);
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_READ), std::int32_t(2 * cb));
    EXPECT_EQ(std::memcmp(low.data, fx.rksys.data() + 100, 2 * cb), 0);
    EXPECT_EQ(low.data[2 * cb], 0xAA);

    // Overwriting the whole file: one write per cluster, no reads of the
    // old content and no entry write (the size is unchanged).
    Bytes model = pattern(3 * cb, 0x5A);
    std::memcpy(low.data, model.data(), model.size());
    file.position = 0;
    file.cache_cluster = 0;
    op.length = 3 * cb;
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), std::int32_t(3 * cb));
    EXPECT_EQ(fx.dev.writes, 3u);
    EXPECT_EQ(fx.dev.reads, 1u);  // the FAT sector for the chain
    EXPECT_TRUE(fx.host_read("rksys.dat") == model);

    // Ending inside a sector over existing content: the whole sectors
    // straight out, the last partial one read, merged and written.
    Bytes part = pattern(cb + 700, 0x6B);
    std::memcpy(low.data, part.data(), part.size());
    file.position = 0;
    file.cache_cluster = 0;
    op.length = std::uint32_t(part.size());
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), std::int32_t(part.size()));
    std::memcpy(model.data(), part.data(), part.size());
    EXPECT_TRUE(fx.host_read("rksys.dat") == model);
    EXPECT_EQ(fx.dev.writes, 3u);  // the first cluster, its next sector, the partial one
    EXPECT_EQ(fx.dev.reads, 2u);   // the FAT sector and the partial sector's old bytes

    // Growing the file straight from the buffer: new clusters, both FATs,
    // the entry, and the data where it belongs.
    Bytes grow = pattern(2 * cb, 0x7C);
    std::memcpy(low.data, grow.data(), grow.size());
    file.position = file.size;
    op.length = std::uint32_t(grow.size());
    fx.dev.reset();
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), std::int32_t(grow.size()));
    cat(model, grow);
    EXPECT_EQ(file.size, std::uint32_t(model.size()));
    EXPECT_TRUE(fx.host_read("rksys.dat") == model);
    // Two new clusters, each taken and linked in one write per FAT copy
    // (the fixture keeps two): 2 x 2 FAT writes, the two clusters' data,
    // the entry.
    EXPECT_EQ(fx.dev.writes, 2u * 2u + 2u + 1u);
    {
        const std::uint32_t last = file.first_cluster;
        std::uint32_t c = last;
        std::uint32_t chain = 1;
        while (fx.fat(c) < 0x0FFFFFF8u && chain < 10) {
            EXPECT_EQ(fx.fat(c), fx.fat(c, 1));  // both copies agree
            c = fx.fat(c);
            ++chain;
        }
        EXPECT_EQ(chain, 5u);  // three clusters before, two new
        EXPECT_EQ(fx.fat(c, 1), 0x0FFFFFFFu);
    }

    // A failed direct write ends the operation with EIO, as a bounced one does.
    file.position = 0;
    file.cache_cluster = 0;
    op.length = cb;
    fx.dev.reset();
    fx.dev.fail_at = 1;  // the first cluster needs no FAT read: the data write itself
    EXPECT_EQ(Run(fx.vol, op, fx.dev, RTFAT_OP_WRITE), RTFAT_EIO);
    fx.dev.reset();
    op.fast_io = 0;
    fs_trace::transfers = transfers;
    fs_trace::output = transcript;
}
#endif

int main(int argc, char** argv) {
    fs_trace::Open(argc, argv);
    Low low;
    if (!low.op) {
        std::cerr << "no memory below 4 GiB on this host; skipping the engine tests" << std::endl;
        TestNames();
        return g_failures == 0 ? 77 : 1;  // 77: ctest counts the run skipped, not passed
    }
    TestNames();
    TestLookup(low);
    TestRead(low);
    TestWrite(low);
    TestOrdinaryFatMutationPoison(low);
    TestCreate(low);
    TestDeleteRename(low);
    TestDeleteFolder(low);
    TestAliases(low);
    TestLoopingFolder(low);
    TestFullFolder(low);
    TestCommitGhost(low);
    TestCommitOverExisting(low);
    TestStraddle(low);
    TestEndMarker(low);
    TestLongNames(low);
    TestList(low);
    TestUsageSizeLimits(low);
    TestGeometry(low);
    TestTransferBufferCalls(low);
    TestRecoveryFailures(low);
#ifndef RTFAT_REFERENCE
    TestDirect(low);
#endif
    if (g_failures == 0) std::cout << "rtfat tests passed" << std::endl;
    fs_trace::Close();
    return g_failures == 0 ? 0 : 1;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// FAT32 resolver against a FAT32 image built in memory: boot sector, two
// FATs, a root directory with a long-named subdirectory, one contiguous and
// one deliberately fragmented file, broken chains of every kind, and the
// same volume behind an MBR with a bigger sector/cluster geometry.
#include "riftwii/fat32.hpp"

#include "fat32_image.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_CONTAINS(s, sub) do { if (std::string(s).find(sub) == std::string::npos) { std::cerr << "FAILED: '" << (s) << "' should contain '" << (sub) << "' at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using Bytes = std::vector<std::uint8_t>;
using riftwii::Fragment;
using fatimg::Image;
using fatimg::short_entry;
using fatimg::lfn_entries;
using fatimg::ucs;
using fatimg::put16;
using fatimg::put32;

namespace {

Bytes pattern(std::size_t n, std::uint8_t seed) {
    Bytes b(n);
    for (std::size_t i = 0; i < n; ++i) b[i] = static_cast<std::uint8_t>(seed + i * 13 + (i >> 8));
    return b;
}

void cat(Bytes& to, const Bytes& from) { to.insert(to.end(), from.begin(), from.end()); }

struct Fixture {
    Image img;
    Bytes short_txt, frag_xml, deep_bin;
    std::vector<std::uint32_t> frag_clusters{8, 10, 12, 13, 14, 20};
    explicit Fixture(std::uint32_t bps, std::uint32_t spc, std::uint64_t at) : img(bps, spc, at) {
        const std::uint32_t cb = img.cluster_bytes();
        short_txt = pattern(2 * cb + 276, 0x11);        // three clusters, last partly used
        frag_xml = pattern(6 * cb - 100, 0x77);        // six clusters, four fragments
        deep_bin = {1, 2, 3};
        img.write_data({4, 5, 6}, short_txt);
        img.write_data(frag_clusters, frag_xml);
        img.write_data({7}, pattern(cb, 0));            // belongs to the deleted entry
        img.write_data({40}, pattern(10, 0x40));
        img.chain({30, 31}); img.set_fat(31, 30);       // loop
        img.chain({41, 42}); img.set_fat(42, 0x0FFFFFF7);  // bad cluster
        img.set_fat(43, 0);                             // free
        img.set_fat(44, 5000);                          // out of range
        img.chain({45});
        img.write_data({50}, {'h', 'e', 'l', 'l', 'o'});
        img.write_data({61}, deep_bin);
        img.write_data({62}, pattern(7, 0x62));

        Bytes root;
        cat(root, short_entry("RIFTWII    ", 0x08, 0, 0));
        cat(root, lfn_entries(ucs(u"riivolution"), "RIIVOL~1   ", 0x10, 3, 0));
        cat(root, short_entry("SHORT   TXT", 0x20, 4, static_cast<std::uint32_t>(short_txt.size()), 0x18));
        cat(root, short_entry("\xE5LETED  TXT", 0x20, 7, cb));
        cat(root, lfn_entries(ucs(u"orphan long name.txt"), "ORPHAN  TXT", 0x20, 40, 10, true));
        // Long enough that the broken links lie inside the files' data.
        cat(root, short_entry("LOOP    BIN", 0x20, 30, 10 * cb));
        cat(root, short_entry("BAD     BIN", 0x20, 41, 3 * cb));
        cat(root, short_entry("FREE    BIN", 0x20, 43, 100));
        cat(root, short_entry("RANGE   BIN", 0x20, 44, 100));
        cat(root, short_entry("OVERSIZEBIN", 0x20, 45, 100000));
        cat(root, short_entry("EMPTY   BIN", 0x20, 0, 0));
        if (!img.write_dir({2}, root)) { std::cerr << "test image: directory does not fit" << std::endl; g_failures++; }

        Bytes riiv;
        cat(riiv, short_entry(".          ", 0x10, 3, 0));
        cat(riiv, short_entry("..         ", 0x10, 0, 0));
        cat(riiv, lfn_entries(ucs(u"My Long Fragmented Mod.xml"), "MYLONG~1XML", 0x20, 8, static_cast<std::uint32_t>(frag_xml.size())));
        cat(riiv, lfn_entries(ucs(u"Ünïcode ñame.txt"), "NICODE~1TXT", 0x20, 50, 5));
        cat(riiv, lfn_entries(ucs(u"nested dir"), "NESTED~1   ", 0x10, 60, 0));
        cat(riiv, lfn_entries(ucs(u"abcdefghijklmnopqrstuvwxyz0123.dat"), "ABCDEF~1DAT", 0x20, 62, 7));
        for (int i = 0; i < 4; ++i) {
            char n[12];
            std::snprintf(n, sizeof n, "FILL%d   BIN", i);
            cat(riiv, short_entry(n, 0x20, 0, 0));
        }
        if (!img.write_dir({3, 70}, riiv)) { std::cerr << "test image: directory does not fit" << std::endl; g_failures++; }  // spills into a second cluster at the smallest geometry

        Bytes nested;
        cat(nested, short_entry(".          ", 0x10, 60, 0));
        cat(nested, short_entry("..         ", 0x10, 3, 0));
        cat(nested, lfn_entries(ucs(u"deep.bin"), "DEEP    BIN", 0x20, 61, 3));
        if (!img.write_dir({60}, nested)) { std::cerr << "test image: directory does not fit" << std::endl; g_failures++; }
    }
    std::uint64_t bpc() const { return img.cluster_bytes() / 512; }
};

bool ReadAll(const riftwii::Fat32Volume& v, const riftwii::Fat32File& f, Bytes& out) {
    out.assign(f.entry.size, 0);
    return v.read(f, 0, out.data(), out.size());
}

}  // namespace

static void test_geometry_and_lookup(std::uint32_t bps, std::uint32_t spc, std::uint64_t at) {
    Fixture fx(bps, spc, at);
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
    if (!err.empty()) { std::cerr << err << std::endl; return; }
    const riftwii::Fat32Geometry& g = v.geometry();
    EXPECT_EQ(g.volume_lba, at);
    EXPECT_EQ(g.bytes_per_sector, bps);
    EXPECT_EQ(g.sectors_per_cluster, spc);
    EXPECT_EQ(g.cluster_count, std::uint32_t(256));
    EXPECT_EQ(g.root_cluster, std::uint32_t(2));
    EXPECT_EQ(g.data_start_sector, std::uint32_t(fx.img.data_start_sector()));
    EXPECT_EQ(g.cluster_lba(2), fx.img.cluster_lba(2));
    EXPECT_EQ(g.cluster_lba(9), fx.img.cluster_lba(9));

    riftwii::Fat32File f;
    EXPECT_TRUE(v.lookup("/short.txt", f, err));
    EXPECT_EQ(f.entry.name, std::string("short.txt"));
    EXPECT_EQ(f.entry.short_name, std::string("short.txt"));
    EXPECT_EQ(f.entry.size, std::uint32_t(fx.short_txt.size()));
    EXPECT_FALSE(f.entry.is_directory);
    EXPECT_EQ(f.fragments.size(), std::size_t(1));
    if (!f.fragments.empty()) {
        EXPECT_EQ(f.fragments[0].sector, fx.img.cluster_lba(4));
        EXPECT_EQ(f.fragments[0].sector_count, 3 * fx.bpc());
    }
    Bytes data;
    EXPECT_TRUE(ReadAll(v, f, data));
    EXPECT_TRUE(data == fx.short_txt);
    EXPECT_TRUE(v.lookup("SHORT.TXT", f, err));
    EXPECT_TRUE(v.lookup("\\Short.Txt", f, err));

    EXPECT_TRUE(v.lookup("/riivolution/My Long Fragmented Mod.xml", f, err));
    EXPECT_EQ(f.entry.name, std::string("My Long Fragmented Mod.xml"));
    EXPECT_EQ(f.entry.short_name, std::string("MYLONG~1.XML"));
    EXPECT_EQ(f.entry.size, std::uint32_t(fx.frag_xml.size()));
    EXPECT_EQ(f.fragments.size(), std::size_t(4));
    if (f.fragments.size() == 4) {
        EXPECT_EQ(f.fragments[0].sector, fx.img.cluster_lba(8));
        EXPECT_EQ(f.fragments[0].sector_count, fx.bpc());
        EXPECT_EQ(f.fragments[1].sector, fx.img.cluster_lba(10));
        EXPECT_EQ(f.fragments[2].sector, fx.img.cluster_lba(12));
        EXPECT_EQ(f.fragments[2].sector_count, 3 * fx.bpc());
        EXPECT_EQ(f.fragments[3].sector, fx.img.cluster_lba(20));
        EXPECT_EQ(f.fragments[3].sector_count, fx.bpc());
    }
    EXPECT_TRUE(ReadAll(v, f, data));
    EXPECT_TRUE(data == fx.frag_xml);
    // Straddling reads and the end of the file.
    const std::uint32_t cb = fx.img.cluster_bytes();
    Bytes part(64);
    EXPECT_TRUE(v.read(f, cb - 32, part.data(), part.size()));
    EXPECT_TRUE(std::equal(part.begin(), part.end(), fx.frag_xml.begin() + cb - 32));
    EXPECT_TRUE(v.read(f, 2 * cb - 32, part.data(), part.size()));
    EXPECT_TRUE(std::equal(part.begin(), part.end(), fx.frag_xml.begin() + 2 * cb - 32));
    EXPECT_TRUE(v.read(f, fx.frag_xml.size() - 64, part.data(), part.size()));
    EXPECT_TRUE(std::equal(part.begin(), part.end(), fx.frag_xml.end() - 64));
    EXPECT_FALSE(v.read(f, fx.frag_xml.size() - 63, part.data(), part.size()));
    EXPECT_TRUE(v.read(f, fx.frag_xml.size(), part.data(), 0));
    // Alternate spellings of the same path.
    EXPECT_TRUE(v.lookup("/RIIVOLUTION/my long fragmented mod.xml", f, err));
    EXPECT_TRUE(v.lookup("/RIIVOL~1/MYLONG~1.XML", f, err));
    EXPECT_TRUE(v.lookup("//riivolution/./My Long Fragmented Mod.xml", f, err));

    EXPECT_TRUE(v.lookup("/riivolution/nested dir/deep.bin", f, err));
    EXPECT_EQ(f.entry.size, std::uint32_t(3));
    EXPECT_TRUE(ReadAll(v, f, data));
    EXPECT_TRUE(data == fx.deep_bin);
    EXPECT_TRUE(v.lookup("/riivolution/abcdefghijklmnopqrstuvwxyz0123.dat", f, err));
    EXPECT_EQ(f.entry.name, std::string("abcdefghijklmnopqrstuvwxyz0123.dat"));
    EXPECT_TRUE(v.lookup("/riivolution/\xC3\x9Cn\xC3\xAF" "code \xC3\xB1" "ame.txt", f, err));
    EXPECT_EQ(f.entry.name, std::string("\xC3\x9Cn\xC3\xAF" "code \xC3\xB1" "ame.txt"));
    EXPECT_EQ(f.entry.short_name, std::string("NICODE~1.TXT"));
    EXPECT_TRUE(v.lookup("/riivolution/nicode~1.txt", f, err));
    // Directories resolve too, with their chain.
    EXPECT_TRUE(v.lookup("/riivolution", f, err));
    EXPECT_TRUE(f.entry.is_directory);
    EXPECT_EQ(f.entry.size, std::uint32_t(0));
    EXPECT_EQ(f.fragments.size(), std::size_t(2));
}

static void test_listing_and_edge_entries() {
    Fixture fx(512, 1, 0);
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
    std::vector<riftwii::Fat32Entry> entries;
    EXPECT_TRUE(v.list("/", entries, err));
    EXPECT_EQ(entries.size(), std::size_t(9));
    if (entries.size() == 9) {
        EXPECT_EQ(entries[0].name, std::string("riivolution"));
        EXPECT_TRUE(entries[0].is_directory);
        EXPECT_EQ(entries[1].name, std::string("short.txt"));
        EXPECT_EQ(entries[2].name, std::string("ORPHAN.TXT"));  // its long name failed the checksum
        EXPECT_EQ(entries[8].name, std::string("EMPTY.BIN"));
    }
    EXPECT_TRUE(v.list("/riivolution/", entries, err));
    EXPECT_EQ(entries.size(), std::size_t(8));
    if (entries.size() == 8) {
        EXPECT_EQ(entries[0].name, std::string("My Long Fragmented Mod.xml"));
        EXPECT_EQ(entries[7].name, std::string("FILL3.BIN"));  // lives in the directory's second cluster
    }
    EXPECT_TRUE(v.list("/riivolution/nested dir", entries, err));
    EXPECT_EQ(entries.size(), std::size_t(1));

    riftwii::Fat32File f;
    EXPECT_FALSE(v.lookup("/deleted.txt", f, err));
    EXPECT_CONTAINS(err, "no such file");
    EXPECT_FALSE(v.lookup("/orphan long name.txt", f, err));
    EXPECT_TRUE(v.lookup("/orphan.txt", f, err));
    EXPECT_EQ(f.entry.size, std::uint32_t(10));
    EXPECT_TRUE(v.lookup("/empty.bin", f, err));
    EXPECT_EQ(f.entry.size, std::uint32_t(0));
    EXPECT_TRUE(f.fragments.empty());
    Bytes none;
    EXPECT_TRUE(v.read(f, 0, none.data(), 0));
    EXPECT_FALSE(v.lookup("/loop.bin", f, err));
    EXPECT_CONTAINS(err, "loops");
    EXPECT_FALSE(v.lookup("/bad.bin", f, err));
    EXPECT_CONTAINS(err, "bad cluster");
    EXPECT_FALSE(v.lookup("/free.bin", f, err));
    EXPECT_CONTAINS(err, "free cluster");
    EXPECT_FALSE(v.lookup("/range.bin", f, err));
    EXPECT_CONTAINS(err, "leaves the volume");
    EXPECT_FALSE(v.lookup("/oversize.bin", f, err));
    EXPECT_CONTAINS(err, "larger than its cluster chain");
    EXPECT_FALSE(v.lookup("/", f, err));
    EXPECT_CONTAINS(err, "no file name");
    EXPECT_FALSE(v.lookup("/../short.txt", f, err));
    EXPECT_CONTAINS(err, "'..'");
    EXPECT_FALSE(v.lookup("/short.txt/x", f, err));
    EXPECT_CONTAINS(err, "not a directory");
    EXPECT_FALSE(v.lookup("/missing/x", f, err));
    EXPECT_CONTAINS(err, "no such directory");
    EXPECT_FALSE(v.list("/short.txt", entries, err));
    EXPECT_FALSE(v.lookup("/riivolution/fill0.bin/x", f, err));

    // Volume label never resolves as a file.
    EXPECT_FALSE(v.lookup("/RIFTWII", f, err));

    // Limits.
    riftwii::Fat32Limits tight;
    tight.max_depth = 2;
    riftwii::Fat32Volume lv;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), lv, err, tight));
    EXPECT_FALSE(lv.lookup("/riivolution/nested dir/deep.bin", f, err));
    EXPECT_CONTAINS(err, "too deep");
    EXPECT_TRUE(lv.lookup("/riivolution/fill0.bin", f, err));
    tight.max_depth = 64;
    tight.max_directory_entries = 4;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), lv, err, tight));
    EXPECT_FALSE(lv.lookup("/empty.bin", f, err));
    EXPECT_CONTAINS(err, "too many entries");
    // A folder's own chain is followed no further than its largest allowed
    // listing (MIN-03): with 16 entries of 32 bytes in 512-byte clusters,
    // two clusters at most, where the whole chain is longer.
    {
        // The folder's chain (clusters 3 and 70) run on through two empty
        // clusters, which end its listing but not its chain.
        Fixture longer(512, 1, 0);
        longer.img.set_fat(70, 80);
        longer.img.set_fat(80, 81);
        longer.img.set_fat(81, 0x0FFFFFFF);
        riftwii::Fat32Volume lengthy;
        EXPECT_TRUE(riftwii::Fat32Volume::mount(longer.img.reader(), lengthy, err));
        riftwii::Fat32File whole;
        EXPECT_TRUE(lengthy.lookup("/riivolution", whole, err));
        std::uint64_t whole_blocks = 0;
        for (const auto& frag : whole.fragments) whole_blocks += frag.sector_count;
        EXPECT_EQ(whole_blocks, 4u);
        tight.max_directory_entries = 16;
        EXPECT_TRUE(riftwii::Fat32Volume::mount(longer.img.reader(), lv, err, tight));
        riftwii::Fat32File capped;
        EXPECT_TRUE(lv.lookup("/riivolution", capped, err));
        std::uint64_t capped_blocks = 0;
        for (const auto& frag : capped.fragments) capped_blocks += frag.sector_count;
        EXPECT_EQ(capped_blocks, 2u);
    }

    // A directory chain that loops is caught too.
    Fixture broken(512, 1, 0);
    broken.img.set_fat(3, 3);  // the first (full) cluster points at itself
    EXPECT_TRUE(riftwii::Fat32Volume::mount(broken.img.reader(), v, err));
    EXPECT_FALSE(v.lookup("/riivolution/nothing", f, err));
    EXPECT_CONTAINS(err, "loops");
}

static void test_fast_cycle_detection_and_fat_cache() {
    Fixture fx(512, 1, 0);
    // Advertise a large valid geometry without allocating a matching data
    // area. chain() needs only the first FAT block for these short cycles;
    // the old volume-sized guard would have repeated that read one million
    // times before failing.
    put32(fx.img.boot() + 0x24, 10000);
    put32(fx.img.boot() + 0x20, 1020004);
    fx.img.set_fat(30, 30);
    int reads = 0;
    auto counted = [&fx, &reads](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
        ++reads;
        return fx.img.reader()(lba, count, out);
    };
    riftwii::Fat32Volume v;
    std::string err;
    std::vector<Fragment> fragments;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(counted, v, err));
    EXPECT_TRUE(v.geometry().cluster_count >= 1000000);
    reads = 0;
    EXPECT_FALSE(v.chain(30, fragments, err));
    EXPECT_CONTAINS(err, "loops");
    EXPECT_TRUE(reads <= 2);  // one cached FAT block services a self-cycle

    // Remount invalidates the FAT cache; a two-cluster cycle is still bounded.
    fx.img.set_fat(30, 31);
    fx.img.set_fat(31, 30);
    EXPECT_TRUE(riftwii::Fat32Volume::mount(counted, v, err));
    reads = 0;
    EXPECT_FALSE(v.chain(30, fragments, err));
    EXPECT_CONTAINS(err, "loops");
    EXPECT_TRUE(reads <= 2);

    // A normal contiguous run stays intact and uses that same one FAT block.
    fx.img.chain({40, 41, 42});
    EXPECT_TRUE(riftwii::Fat32Volume::mount(counted, v, err));
    reads = 0;
    EXPECT_TRUE(v.chain(40, fragments, err));
    EXPECT_EQ(fragments.size(), std::size_t(1));
    EXPECT_TRUE(reads <= 2);
}

// A file's chain is followed only as far as its size: a 1-byte file whose
// chain names fifty scattered clusters (or loops after its data) is
// one fragment, not fifty.
static void test_chain_capped_by_size() {
    Fixture fx(512, 1, 0);
    std::vector<std::uint32_t> scattered;
    for (std::uint32_t c = 150; c < 250; c += 2) scattered.push_back(c);
    fx.img.write_data({150}, {'x'});
    fx.img.chain(scattered);  // after the write, which ends its chain at 150
    Bytes root;
    cat(root, short_entry("TINY    BIN", 0x20, 150, 1));
    cat(root, short_entry("WHOLE   BIN", 0x20, 150, static_cast<std::uint32_t>(scattered.size() * fx.img.cluster_bytes())));
    fx.img.write_dir({2}, root);
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
    riftwii::Fat32File f;
    EXPECT_TRUE(v.lookup("/tiny.bin", f, err));
    EXPECT_EQ(f.fragments.size(), std::size_t(1));
    Bytes data;
    EXPECT_TRUE(ReadAll(v, f, data));
    EXPECT_EQ(data.size(), std::size_t(1));
    EXPECT_TRUE(v.lookup("/whole.bin", f, err));
    EXPECT_EQ(f.fragments.size(), scattered.size());
    // The whole chain is still there for a caller that asks for it.
    std::vector<Fragment> all;
    EXPECT_TRUE(v.chain(150, all, err));
    EXPECT_EQ(all.size(), scattered.size());
}

// A short (8.3) name with an accented letter and no long name, as DOS,
// Windows 9x and mtools write "caf\xC3\xA9.bin": its byte 0x82 is code page
// 437's e-acute. The Wii's libfat lists it in UTF-8 that way, so that is the
// name this reader gives and finds too; raw bytes would be no UTF-8 at all,
// and the path libfat listed would not find the file (a mod or game there
// could not start).
static void test_short_names_with_accented_letters() {
    Fixture fx(512, 1, 0);
    fx.img.write_data({150}, {'x'});
    Bytes root;
    cat(root, short_entry("CAF\x82    BIN", 0x20, 150, 1, 0x18));   // caf(e-acute).bin, all lower case
    cat(root, short_entry("\x99K\xE1        ", 0x10, 0, 0));         // (O-umlaut)K(sharp s), a folder name
    cat(root, short_entry("\x05" "IGMA   TXT", 0x20, 150, 1));       // 0x05 stands for 0xE5 (sigma) in first place
    cat(root, short_entry("N\xA5\xA4O    \xFD  ", 0x20, 150, 1));    // N(N-tilde)(n-tilde)O.(superscript two)
    fx.img.write_dir({2}, root);
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
    std::vector<riftwii::Fat32Entry> entries;
    EXPECT_TRUE(v.list("/", entries, err));
    EXPECT_EQ(entries.size(), std::size_t(4));
    if (entries.size() == 4) {
        EXPECT_EQ(entries[0].name, std::string("caf\xC3\xA9.bin"));
        EXPECT_EQ(entries[0].short_name, std::string("caf\xC3\xA9.bin"));
        EXPECT_EQ(entries[1].name, std::string("\xC3\x96K\xC3\x9F"));
        EXPECT_EQ(entries[2].name, std::string("\xCF\x83IGMA.TXT"));
        EXPECT_EQ(entries[3].name, std::string("N\xC3\x91\xC3\xB1O.\xC2\xB2"));
    }
    riftwii::Fat32File f;
    EXPECT_TRUE(v.lookup("/caf\xC3\xA9.bin", f, err));
    EXPECT_EQ(f.entry.size, std::uint32_t(1));
    // The letters A to Z still match in either case; an accented letter
    // matches as it is listed.
    EXPECT_TRUE(v.lookup("/CAF\xC3\xA9.BIN", f, err));
    bool missing = false;
    EXPECT_TRUE(!v.lookup("/caf\x82.bin", f, missing, err) && missing);
    EXPECT_TRUE(v.lookup("/N\xC3\x91\xC3\xB1O.\xC2\xB2", f, err));
}

// Chains all over the FAT, visited in turn, read each window of the FAT
// once: a pack's thousands of files lie all over the card, and one window
// re-read per file took 20 seconds on a Wii.
static void test_fat_windows() {
    Image img(512, 1, 0, 40000);  // 8192 clusters' FAT entries per window
    img.chain({100, 101});
    img.chain({9000});
    img.chain({17000, 17001, 30000});  // crosses into a fourth window
    int reads = 0;
    const riftwii::BlockReader base = img.reader();
    auto counted = [&base, &reads](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
        ++reads;
        return base(lba, count, out);
    };
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(counted, v, err));
    std::vector<Fragment> fragments;
    reads = 0;
    for (int round = 0; round < 3; ++round) {
        EXPECT_TRUE(v.chain(100, fragments, err));
        EXPECT_EQ(fragments.size(), std::size_t(1));
        EXPECT_TRUE(v.chain(9000, fragments, err));
        EXPECT_EQ(fragments.size(), std::size_t(1));
        EXPECT_TRUE(v.chain(17000, fragments, err));
        EXPECT_EQ(fragments.size(), std::size_t(2));
    }
    EXPECT_EQ(reads, 4);
    // forget_cached() drops them: the card may have been written since.
    v.forget_cached();
    reads = 0;
    EXPECT_TRUE(v.chain(9000, fragments, err));
    EXPECT_EQ(reads, 1);
}

// Folders are read once and then served from memory (a big mod looks up
// thousands of files under the same folders); forget_cached() drops them
// after the card was written behind the volume's back.
static void test_directory_cache() {
    Fixture fx(512, 1, 0);
    int reads = 0;
    auto counted = [&fx, &reads](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
        ++reads;
        return fx.img.reader()(lba, count, out);
    };
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(counted, v, err));
    riftwii::Fat32File f;
    bool missing = true;
    EXPECT_TRUE(v.lookup("/riivolution/fill0.bin", f, missing, err));
    EXPECT_FALSE(missing);
    reads = 0;
    EXPECT_TRUE(v.lookup("/RIIVOLUTION/FILL3.BIN", f, err));
    EXPECT_TRUE(v.lookup("/riivolution/nested dir", f, err));
    std::vector<riftwii::Fat32Entry> entries;
    EXPECT_TRUE(v.list("/riivolution", entries, err));
    EXPECT_EQ(entries.size(), std::size_t(8));
    EXPECT_EQ(reads, 0);

    // Missing, as opposed to unreadable.
    EXPECT_FALSE(v.lookup("/riivolution/new.bin", f, missing, err));
    EXPECT_TRUE(missing);
    EXPECT_FALSE(v.lookup("/missing/x", f, missing, err));
    EXPECT_TRUE(missing);
    EXPECT_FALSE(v.lookup("/short.txt/x", f, missing, err));
    EXPECT_TRUE(missing);
    EXPECT_FALSE(v.list("/nowhere", entries, missing, err));
    EXPECT_TRUE(missing);
    EXPECT_FALSE(v.lookup("/loop.bin", f, missing, err));
    EXPECT_FALSE(missing);

    // A file added behind the volume's back shows up only once forgotten.
    Bytes riiv;
    cat(riiv, short_entry(".          ", 0x10, 3, 0));
    cat(riiv, short_entry("..         ", 0x10, 0, 0));
    cat(riiv, short_entry("NEW     BIN", 0x20, 0, 0));
    EXPECT_TRUE(fx.img.write_dir({3, 70}, riiv));
    EXPECT_FALSE(v.lookup("/riivolution/new.bin", f, missing, err));
    EXPECT_TRUE(missing);
    v.forget_cached();
    EXPECT_TRUE(v.lookup("/riivolution/new.bin", f, missing, err));
    EXPECT_FALSE(v.lookup("/riivolution/fill0.bin", f, missing, err));
    EXPECT_TRUE(missing);
}

// A game's folder holds a file or two: only the head of its cluster is
// read (64 blocks a game, on a card with 32 KiB clusters, made a scan of a
// few hundred games read tens of MiB of empty directory blocks). A folder
// whose entries go on past the head is still read whole, in order.
static void test_small_folders_read_only_their_head() {
    Image img(512, 64, 0);
    const std::uint32_t kGames = 3;
    Bytes root;
    cat(root, short_entry("WBFS       ", 0x10, 3, 0));
    cat(root, short_entry("BIG        ", 0x10, 20, 0));
    EXPECT_TRUE(img.write_dir({2}, root));
    Bytes wbfs;
    cat(wbfs, short_entry(".          ", 0x10, 3, 0));
    cat(wbfs, short_entry("..         ", 0x10, 0, 0));
    for (std::uint32_t g = 0; g < kGames; ++g) {
        char short11[12];
        std::snprintf(short11, sizeof short11, "GAME%u~1    ", g);
        const std::u16string name = u"Game " + std::u16string(1, static_cast<char16_t>(u'0' + g)) + u" [AAAA0" +
                                    std::u16string(1, static_cast<char16_t>(u'0' + g)) + u"]";
        cat(wbfs, lfn_entries(ucs(name), short11, 0x10, 10 + g, 0));
        Bytes folder;
        cat(folder, short_entry(".          ", 0x10, 10 + g, 0));
        cat(folder, short_entry("..         ", 0x10, 3, 0));
        const std::u16string image = u"AAAA0" + std::u16string(1, static_cast<char16_t>(u'0' + g)) + u".wbfs";
        cat(folder, lfn_entries(ucs(image), "AAAA0~1 WBF", 0x20, 100 + g, 4096));
        EXPECT_TRUE(img.write_dir({10 + g}, folder));
    }
    EXPECT_TRUE(img.write_dir({3}, wbfs));
    // 1100 files: past the head of the first cluster, and into a second.
    const std::uint32_t kBigFiles = 1100;
    Bytes big;
    for (std::uint32_t i = 0; i < kBigFiles; ++i) {
        char short11[12];
        std::snprintf(short11, sizeof short11, "F%07uBIN", i);
        cat(big, short_entry(short11, 0x20, 0, 0));
    }
    EXPECT_TRUE(img.write_dir({20, 21}, big));

    int reads = 0;
    std::uint64_t blocks = 0;
    const std::uint64_t data_lba = img.cluster_lba(2);
    const riftwii::BlockReader base = img.reader();
    auto counted = [&](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
        if (lba >= data_lba) {  // the folders' own blocks, not the boot block or the FAT
            ++reads;
            blocks += count;
        }
        return base(lba, count, out);
    };
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(counted, v, err));
    std::vector<riftwii::Fat32Entry> entries;
    reads = 0;
    blocks = 0;
    // The root, wbfs and the game's folder: 4 KiB of each.
    EXPECT_TRUE(v.list("/wbfs/Game 0 [AAAA00]", entries, err));
    EXPECT_EQ(entries.size(), std::size_t(1));
    EXPECT_EQ(entries.empty() ? std::string() : entries[0].name, std::string("AAAA00.wbfs"));
    EXPECT_EQ(reads, 3);
    EXPECT_EQ(blocks, std::uint64_t(24));
    // Each further game: its own folder's head, and nothing else.
    for (std::uint32_t g = 1; g < kGames; ++g) {
        const std::string digit(1, static_cast<char>('0' + g));
        EXPECT_TRUE(v.list("/wbfs/Game " + digit + " [AAAA0" + digit + "]", entries, err));
        EXPECT_EQ(entries.size(), std::size_t(1));
        EXPECT_EQ(entries.empty() ? std::string() : entries[0].name, "AAAA0" + digit + ".wbfs");
    }
    EXPECT_EQ(reads, 3 + static_cast<int>(kGames - 1));
    EXPECT_EQ(blocks, std::uint64_t(24 + 8 * (kGames - 1)));

    // The big folder: its first cluster in two reads, its second in one,
    // every file listed once and in the folder's order.
    reads = 0;
    blocks = 0;
    EXPECT_TRUE(v.list("/big", entries, err));
    EXPECT_EQ(entries.size(), std::size_t(kBigFiles));
    bool in_order = entries.size() == kBigFiles;
    for (std::uint32_t i = 0; in_order && i < kBigFiles; ++i) {
        char name[16];
        std::snprintf(name, sizeof name, "F%07u.BIN", i);
        in_order = entries[i].name == name;
    }
    EXPECT_TRUE(in_order);
    EXPECT_EQ(reads, 3);
    EXPECT_EQ(blocks, std::uint64_t(128));
}

static void test_mount_failures() {
    std::string err;
    riftwii::Fat32Volume v;
    {
        Fixture fx(512, 1, 0);
        fx.img.boot()[0x1FE] = 0;
        EXPECT_FALSE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
        EXPECT_CONTAINS(err, "neither");
    }
    {
        Fixture fx(512, 1, 0);
        put16(fx.img.boot() + 0x16, 9);  // FAT16-style size field
        EXPECT_FALSE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
        EXPECT_CONTAINS(err, "not a FAT32");
    }
    {
        Fixture fx(512, 1, 0);
        fx.img.boot()[0x0D] = 3;  // not a power of two
        EXPECT_FALSE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
        EXPECT_CONTAINS(err, "sectors per cluster");
    }
    {
        Fixture fx(512, 1, 0);
        put32(fx.img.boot() + 0x2C, 1000);  // root beyond the volume
        EXPECT_FALSE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
        EXPECT_CONTAINS(err, "root cluster");
    }
    {
        Fixture fx(512, 1, 0);
        put16(fx.img.boot() + 0x28, 0x0085);  // active FAT 5 of 2
        EXPECT_FALSE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
        EXPECT_CONTAINS(err, "active FAT");
    }
    {
        // MBR whose partition does not hold a FAT32 volume.
        Fixture fx(512, 1, 2048);
        fx.img.boot()[0x1FE] = 0;
        EXPECT_FALSE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
        EXPECT_CONTAINS(err, "no FAT32 partition");
        // mount_at still works when told where the boot sector is.
        fx.img.boot()[0x1FE] = 0x55;
        EXPECT_TRUE(riftwii::Fat32Volume::mount_at(fx.img.reader(), 2048, v, err));
    }
    {
        // Reader failures surface as errors rather than garbage.
        Fixture fx(512, 1, 0);
        riftwii::BlockReader flaky = [&fx](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
            if (lba >= fx.img.cluster_lba(3)) return false;  // everything past the root dir fails
            return fx.img.reader()(lba, count, out);
        };
        EXPECT_TRUE(riftwii::Fat32Volume::mount(flaky, v, err));
        riftwii::Fat32File f;
        EXPECT_FALSE(v.lookup("/riivolution/fill0.bin", f, err));
        EXPECT_CONTAINS(err, "cannot read");
        EXPECT_TRUE(v.lookup("/short.txt", f, err));
        Bytes data;
        EXPECT_FALSE(ReadAll(v, f, data));
    }
    EXPECT_FALSE(riftwii::Fat32Volume::mount(nullptr, v, err));
    {
        riftwii::Fat32Volume unmounted;
        riftwii::Fat32File f;
        std::vector<riftwii::Fat32Entry> entries;
        std::vector<Fragment> frags;
        EXPECT_FALSE(unmounted.lookup("/x", f, err));
        EXPECT_CONTAINS(err, "not mounted");
        EXPECT_FALSE(unmounted.list("/", entries, err));
        EXPECT_FALSE(unmounted.chain(2, frags, err));
        EXPECT_FALSE(unmounted.read(f, 0, nullptr, 0));
    }
}

// A big file is read through a bounded buffer: no device read of more
// than 512 blocks, whatever the run (RiiMajor's 5.9 MB main.dol was read
// as one run, a second 5.9 MB on a Wii short of memory), and the bytes
// still come out right across chunks, fragments and a start mid-block.
static void test_big_reads_are_chunked() {
    Fixture fx(512, 1, 0);
    constexpr std::uint64_t kFar = 100000;  // past the image: patterned blocks
    const auto pattern = [](std::uint64_t lba, std::uint32_t i) {
        return static_cast<std::uint8_t>((lba * 7 + i * 13 + (lba >> 8)) & 0xFF);
    };
    std::uint32_t most = 0;
    auto counted = [&](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
        if (lba < kFar) return fx.img.reader()(lba, count, out);
        most = std::max(most, count);
        for (std::uint32_t b = 0; b < count; ++b)
            for (std::uint32_t i = 0; i < 512; ++i) out[b * 512 + i] = pattern(lba + b, i);
        return true;
    };
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(counted, v, err));
    riftwii::Fat32File f;
    f.fragments = {Fragment{kFar, 1500}, Fragment{kFar + 400000, 700}};
    f.entry.size = (1500 + 700) * 512 - 100;
    const auto expected = [&](std::uint64_t offset) {
        const std::uint64_t block = offset / 512;
        const std::uint64_t lba = block < 1500 ? kFar + block : kFar + 400000 + (block - 1500);
        return pattern(lba, static_cast<std::uint32_t>(offset % 512));
    };
    Bytes data;
    EXPECT_TRUE(ReadAll(v, f, data));
    bool same = data.size() == f.entry.size;
    for (std::uint64_t o = 0; same && o < data.size(); ++o) same = data[o] == expected(o);
    EXPECT_TRUE(same);
    Bytes part(600000);
    const std::uint64_t from = 1500 * 512 - 300000 + 77;  // mid-block, across the fragment edge
    EXPECT_TRUE(v.read(f, from, part.data(), part.size()));
    same = true;
    for (std::uint64_t o = 0; same && o < part.size(); ++o) same = part[o] == expected(from + o);
    EXPECT_TRUE(same);
    EXPECT_TRUE(most > 0 && most <= 512);
}

// Issue #129: a tester's WBFS file on a FAT32 drive was refused as "larger
// than its cluster chain" while another loader played it. Each way the
// chain walk could come up short is checked here; all of them hold, so a
// chain the FAT really ends early (a damaged drive) is what is left, and
// the error now says by how much.

// A volume of 64 KiB clusters big enough for a file of 4 GiB - 1 (FAT32's
// largest), backed only as far as its FATs and first clusters: the reader
// answers zeros past that, so the test needs under a megabyte.
struct BigVolume {
    static constexpr std::uint32_t kBps = 512, kSpc = 128, kReserved = 32, kFats = 2, kClusters = 65600;
    std::uint32_t fat_sectors = ((kClusters + 2) * 4 + kBps - 1) / kBps;
    Bytes bytes;
    BigVolume() {
        bytes.assign(static_cast<std::size_t>(data_start() * kBps + 4ull * kSpc * kBps), 0);
        std::uint8_t* b = bytes.data();
        b[0] = 0xEB; b[1] = 0x58; b[2] = 0x90;
        put16(b + 0x0B, kBps);
        b[0x0D] = kSpc;
        put16(b + 0x0E, kReserved);
        b[0x10] = kFats;
        b[0x15] = 0xF8;
        put32(b + 0x20, static_cast<std::uint32_t>(data_start() + std::uint64_t(kClusters) * kSpc));
        put32(b + 0x24, fat_sectors);
        put32(b + 0x2C, 2);
        b[0x1FE] = 0x55; b[0x1FF] = 0xAA;
        set_fat(0, 0x0FFFFFF8); set_fat(1, 0x0FFFFFFF); set_fat(2, 0x0FFFFFFF);
    }
    std::uint64_t data_start() const { return kReserved + std::uint64_t(kFats) * fat_sectors; }
    void set_fat(std::uint32_t c, std::uint32_t v) {
        for (std::uint32_t f = 0; f < kFats; ++f) put32(bytes.data() + (kReserved + std::uint64_t(f) * fat_sectors) * kBps + c * 4ull, v);
    }
    // Clusters [first, first + count) linked in order, onto `then` after the last.
    void run(std::uint32_t first, std::uint32_t count, std::uint32_t then) {
        for (std::uint32_t i = 0; i < count; ++i) set_fat(first + i, i + 1 < count ? first + i + 1 : then);
    }
    void root(const Bytes& entries) { std::memcpy(bytes.data() + data_start() * kBps, entries.data(), entries.size()); }
    riftwii::BlockReader reader() const {
        return [this](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
            for (std::uint32_t i = 0; i < count; ++i) {
                const std::uint64_t at = (lba + i) * 512;
                if (at + 512 <= bytes.size()) std::memcpy(out + i * 512ull, bytes.data() + at, 512);
                else std::memset(out + i * 512ull, 0, 512);
            }
            return true;
        };
    }
};

// A file of 0xFFFFFFFF bytes in two fragments of 32768 clusters each:
// sizes, cluster counts and the fragments' sectors stay 64-bit, and the
// file's last byte reads.
static void test_file_of_four_gib() {
    BigVolume big;
    constexpr std::uint32_t kHalf = 32768;
    big.run(3, kHalf, 32800);
    big.run(32800, kHalf, 0x0FFFFFFF);
    Bytes root;
    cat(root, short_entry("GAME    WBF", 0x20, 3, 0xFFFFFFFFu));
    // Exactly on a cluster boundary: 65535 clusters' worth, from a chain
    // one cluster longer (the cap stops it at 65535).
    cat(root, short_entry("EXACT   WBF", 0x20, 3, 65535u * 65536u));
    big.root(root);
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(big.reader(), v, err));
    riftwii::Fat32File f;
    EXPECT_TRUE(v.lookup("/game.wbf", f, err));
    EXPECT_EQ(f.fragments.size(), std::size_t(2));
    std::uint64_t capacity = 0;
    for (const Fragment& fr : f.fragments) capacity += fr.sector_count * 512;
    EXPECT_EQ(capacity, std::uint64_t(1) << 32);
    EXPECT_EQ(f.fragments[1].sector, big.data_start() + std::uint64_t(32800 - 2) * BigVolume::kSpc);
    std::uint8_t last = 0xAA;
    EXPECT_TRUE(v.read(f, 0xFFFFFFFEu, &last, 1));
    EXPECT_EQ(last, 0);
    EXPECT_TRUE(v.lookup("/exact.wbf", f, err));
    capacity = 0;
    for (const Fragment& fr : f.fragments) capacity += fr.sector_count * 512;
    EXPECT_EQ(capacity, std::uint64_t(f.entry.size));

    // The FAT ends the chain one cluster early: refused, with the counts.
    big.set_fat(32800 + kHalf - 2, 0x0FFFFFFF);
    riftwii::Fat32Volume shorter;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(big.reader(), shorter, err));
    EXPECT_FALSE(shorter.lookup("/game.wbf", f, err));
    EXPECT_CONTAINS(err, "larger than its cluster chain");
    EXPECT_CONTAINS(err, "4294967295 bytes (65536 clusters)");
    EXPECT_CONTAINS(err, "the FAT links 65535 clusters");
    EXPECT_CONTAINS(err, "damaged");
    // The exact-size file needs one cluster fewer and still opens.
    EXPECT_TRUE(shorter.lookup("/exact.wbf", f, err));
}

// FAT32 entries are 28 bits: the top four are reserved and some drivers
// leave them set, on links and on the end mark. Every end mark from
// 0x0FFFFFF8 to 0x0FFFFFFF ends a chain.
static void test_reserved_bits_and_end_marks() {
    Fixture fx(512, 1, 0);
    const std::uint32_t cb = fx.img.cluster_bytes();
    const Bytes data = pattern(3 * cb, 0x5A);
    fx.img.write_data({80, 81, 82}, data);
    fx.img.set_fat(80, 0xF0000051);
    fx.img.set_fat(81, 0xA0000052);
    fx.img.set_fat(82, 0xFFFFFFFF);
    Bytes root;
    cat(root, short_entry("HIGHBITSBIN", 0x20, 80, static_cast<std::uint32_t>(data.size())));
    for (std::uint32_t mark = 0x0FFFFFF8; mark <= 0x0FFFFFFF; ++mark) {
        const std::uint32_t c = 90 + (mark - 0x0FFFFFF8);
        fx.img.set_fat(c, mark);
        char name[12];
        std::snprintf(name, sizeof name, "END%u    BIN", static_cast<unsigned>(mark - 0x0FFFFFF8));
        cat(root, short_entry(name, 0x20, c, cb));
    }
    fx.img.write_dir({2}, root);
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
    riftwii::Fat32File f;
    EXPECT_TRUE(v.lookup("/highbits.bin", f, err));
    EXPECT_EQ(f.fragments.size(), std::size_t(1));
    EXPECT_EQ(f.fragments[0].sector_count, 3 * fx.bpc());
    Bytes back;
    EXPECT_TRUE(ReadAll(v, f, back));
    EXPECT_TRUE(back == data);
    for (int i = 0; i < 8; ++i) {
        const std::string path = "/end" + std::to_string(i) + ".bin";
        EXPECT_TRUE(v.lookup(path, f, err));
        EXPECT_EQ(f.fragments.size(), std::size_t(1));
    }
}

// With mirroring off (bit 7 of the extended flags), the active FAT named
// there is the one walked, not FAT 0.
static void test_active_fat_when_not_mirrored() {
    Fixture fx(512, 1, 0);
    const std::uint32_t cb = fx.img.cluster_bytes();
    fx.img.write_data({100, 101}, pattern(2 * cb, 0x33));
    // FAT 0 alone ends the chain after one cluster.
    put32(fx.img.boot() + fx.img.reserved * 512ull + 100 * 4ull, 0x0FFFFFFF);
    Bytes root;
    cat(root, short_entry("TWO     BIN", 0x20, 100, 2 * cb));
    fx.img.write_dir({2}, root);
    riftwii::Fat32Volume v;
    std::string err;
    riftwii::Fat32File f;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
    EXPECT_FALSE(v.lookup("/two.bin", f, err));  // mirrored: FAT 0 is read, and it is short
    put16(fx.img.boot() + 0x28, 0x81);           // not mirrored, FAT 1 active
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
        EXPECT_EQ(v.geometry().active_fat, std::uint32_t(1));
    EXPECT_TRUE(v.lookup("/two.bin", f, err));
        EXPECT_EQ(f.fragments.size(), std::size_t(1));
    EXPECT_EQ(f.fragments[0].sector_count, 2 * fx.bpc());
}

// The first free cluster, with a FAT of more than one 64 KiB read.
static void test_first_free_cluster() {
    constexpr std::uint32_t kClusters = 40000;  // 313 blocks of FAT
    fatimg::Image img(512, 1, 0, kClusters);
    for (std::uint32_t c = 3; c < kClusters + 2; ++c) img.set_fat(c, 0x0FFFFFFF);
    img.set_fat(35001, 0);
    img.set_fat(35002, 0);
    riftwii::Fat32Volume v;
    std::string err;
    std::uint32_t blocks = 0;
    const riftwii::BlockReader plain = img.reader();
    bool refuse = false;
    const riftwii::BlockReader counted = [&](std::uint64_t lba, std::uint32_t count, std::uint8_t* out) {
        blocks += count;
        return !refuse && plain(lba, count, out);
    };
    EXPECT_TRUE(riftwii::Fat32Volume::mount(counted, v, err));
    std::uint32_t found = 0;
    blocks = 0;
    EXPECT_TRUE(v.first_free_cluster(2, found));
    EXPECT_EQ(found, std::uint32_t(35001));
    EXPECT_TRUE(blocks <= 313 + 1);
    // From a good hint only what is there is read; a hint past the last free
    // cluster goes round once; one outside the card counts as the start.
    EXPECT_TRUE(v.first_free_cluster(35002, found));
    EXPECT_EQ(found, std::uint32_t(35002));
    EXPECT_TRUE(v.first_free_cluster(35003, found));
    EXPECT_EQ(found, std::uint32_t(35001));
    EXPECT_TRUE(v.first_free_cluster(0xFFFFFFFFu, found));
    EXPECT_EQ(found, std::uint32_t(35001));
    // The card's last cluster counts, and the FAT's spare entries past it don't.
    img.set_fat(35001, 0x0FFFFFFF);
    img.set_fat(35002, 0xF0000000);  // the top 4 bits aren't part of the entry
    img.set_fat(kClusters + 1, 0);
    EXPECT_TRUE(v.first_free_cluster(35003, found));
    EXPECT_EQ(found, std::uint32_t(kClusters + 1));
    EXPECT_TRUE(v.first_free_cluster(2, found));
    EXPECT_EQ(found, std::uint32_t(35002));
    img.set_fat(35002, 0x0FFFFFFF);
    img.set_fat(kClusters + 1, 0x0FFFFFFF);
    found = 7;
    EXPECT_FALSE(v.first_free_cluster(2, found));
    EXPECT_EQ(found, std::uint32_t(7));
    img.set_fat(35001, 0);
    refuse = true;
    EXPECT_FALSE(v.first_free_cluster(2, found));
    refuse = false;
    // Mirroring off: only the FAT in use says what is free.
    put16(img.boot() + 0x28, 0x81);
    EXPECT_TRUE(riftwii::Fat32Volume::mount(img.reader(), v, err));
    EXPECT_TRUE(v.first_free_cluster(2, found));
    EXPECT_EQ(found, std::uint32_t(35001));
}

// Free space as pieces of a new file: every third cluster used, so the
// free clusters lie in runs of two.
static void test_free_pieces() {
    fatimg::Image img(512, 1, 0, 2000);
    for (std::uint32_t c = 3; c <= 2001; ++c) {
        if (c % 3 == 0) img.set_fat(c, 0x0FFFFFFF);
    }
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(img.reader(), v, err));
    const std::uint64_t cluster = 512;
    riftwii::FreeSpaceReport r;
    const std::vector<riftwii::Fragment> none;

    // 10 clusters take five runs of two.
    EXPECT_TRUE(v.free_pieces(10 * cluster, 100, 1000, none, r, err));
    EXPECT_TRUE(r.verdict == riftwii::FreeSpaceVerdict::Fits);
    EXPECT_EQ(r.pieces, std::uint64_t(5));
    // One byte past a whole number of clusters takes the next one.
    EXPECT_TRUE(v.free_pieces(9 * cluster + 1, 100, 1000, none, r, err));
    EXPECT_EQ(r.pieces, std::uint64_t(5));
    EXPECT_TRUE(v.free_pieces(8 * cluster, 100, 1000, none, r, err));
    EXPECT_EQ(r.pieces, std::uint64_t(4));
    // More pieces than allowed: said, with the count it stopped at.
    EXPECT_TRUE(v.free_pieces(10 * cluster, 4, 1000, none, r, err));
    EXPECT_TRUE(r.verdict == riftwii::FreeSpaceVerdict::TooFragmented);
    EXPECT_EQ(r.pieces, std::uint64_t(5));
    EXPECT_TRUE(v.free_pieces(1000 * cluster, 100, 1000, none, r, err));
    EXPECT_TRUE(r.verdict == riftwii::FreeSpaceVerdict::TooFragmented);
    // Room for them but over a large allowance.
    EXPECT_TRUE(v.free_pieces(1000 * cluster, 1000, 1000, none, r, err));
    EXPECT_TRUE(r.verdict == riftwii::FreeSpaceVerdict::Fits);
    EXPECT_EQ(r.pieces, std::uint64_t(500));
    // More than the card has free.
    EXPECT_TRUE(v.free_pieces(1990 * cluster, 100000, 1000, none, r, err));
    EXPECT_TRUE(r.verdict == riftwii::FreeSpaceVerdict::NotEnoughSpace);
    // A read cut off at its bound cannot tell.
    EXPECT_TRUE(v.free_pieces(1000 * cluster, 100000, 0, none, r, err));
    EXPECT_TRUE(r.verdict == riftwii::FreeSpaceVerdict::Unchecked);
    EXPECT_EQ(r.fat_blocks_read, std::uint64_t(0));
    // A file the size of nothing fits in nothing.
    EXPECT_TRUE(v.free_pieces(0, 0, 0, none, r, err));
    EXPECT_TRUE(r.verdict == riftwii::FreeSpaceVerdict::Fits);
    // An old copy let go first: clusters 3..52 as a single run, whatever is
    // used there now, so 40 clusters take one piece.
    const std::vector<riftwii::Fragment> old_copy{{img.cluster_lba(3), 50}};
    EXPECT_TRUE(v.free_pieces(40 * cluster, 100, 1000, old_copy, r, err));
    EXPECT_TRUE(r.verdict == riftwii::FreeSpaceVerdict::Fits);
    EXPECT_EQ(r.pieces, std::uint64_t(1));
}

static void test_cycles_at_file_size_cap() {
    for (std::uint32_t prefix = 0; prefix < 4; ++prefix) {
        for (std::uint32_t cycle = 2; cycle <= 5; ++cycle) {
            Image img(512, 1, 0);
            std::vector<std::uint32_t> clusters;
            for (std::uint32_t i = 0; i < prefix + cycle; ++i) clusters.push_back(4 + i);
            img.chain(clusters);
            img.set_fat(clusters.back(), clusters[prefix]);

            for (std::uint32_t needed = 1; needed <= prefix + 2 * cycle; ++needed) {
                // Stop both before and after the first repeated cluster.
                // A 30 -> 31 -> 30 chain previously supplied three file
                // clusters because the size cap beat Brent's detector.
                const Bytes root = short_entry("LOOP    BIN", 0x20, clusters.front(), needed * 512);
                EXPECT_TRUE(img.write_dir({2}, root));
                riftwii::Fat32Volume volume;
                std::string error;
                EXPECT_TRUE(riftwii::Fat32Volume::mount(img.reader(), volume, error));
                riftwii::Fat32File file;
                if (needed <= prefix + cycle) {
                    EXPECT_TRUE(volume.lookup("/loop.bin", file, error));
                } else {
                    EXPECT_FALSE(volume.lookup("/loop.bin", file, error));
                    EXPECT_CONTAINS(error, "loops");
                }
            }
        }
    }
}

// A file something else appends to (the CTGP-R undo journal, written by
// libfat): forget_folder_of drops its folder's listing and the FAT window,
// so the next lookup sees the new size and the longer chain.
static void test_forget_folder_of() {
    Fixture fx(512, 1, 0);
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(fx.img.reader(), v, err));
    riftwii::Fat32File f;
    const std::string path = "/riivolution/nested dir/deep.bin";
    EXPECT_TRUE(v.lookup(path, f, err));
    EXPECT_EQ(f.entry.size, std::uint32_t(3));
    // "libfat" grows the file into a second cluster.
    const std::uint32_t cb = fx.img.cluster_bytes();
    fx.img.chain({61, 63});
    Bytes nested;
    cat(nested, short_entry(".          ", 0x10, 60, 0));
    cat(nested, short_entry("..         ", 0x10, 3, 0));
    cat(nested, lfn_entries(ucs(u"deep.bin"), "DEEP    BIN", 0x20, 61, cb + 3));
    EXPECT_TRUE(fx.img.write_dir({60}, nested));
    EXPECT_TRUE(v.lookup(path, f, err));
    EXPECT_EQ(f.entry.size, std::uint32_t(3));  // still the cached listing
    v.forget_folder_of(path);
    EXPECT_TRUE(v.lookup(path, f, err));
    EXPECT_EQ(f.entry.size, cb + 3);
    EXPECT_EQ(f.fragments.size(), std::size_t(2));
    // A backslash, which lookup() takes too, finds the same folder.
    cat(nested, short_entry("MORE    BIN", 0x20, 0, 0));
    EXPECT_TRUE(fx.img.write_dir({60}, nested));
    EXPECT_TRUE(!v.lookup("/riivolution/nested dir/more.bin", f, err));  // cached listing
    v.forget_folder_of("/riivolution/nested dir\\deep.bin");  // a mixed path: its folder, not riivolution
    EXPECT_TRUE(v.lookup("/riivolution/nested dir/more.bin", f, err));
    // A path whose folder isn't there drops everything, and lookups still work.
    v.forget_folder_of("/no such folder/x.bin");
    EXPECT_TRUE(v.lookup("/short.txt", f, err));
}

int main() {
    test_cycles_at_file_size_cap();
    test_first_free_cluster();
    test_free_pieces();
    test_chain_capped_by_size();
    test_short_names_with_accented_letters();
    test_file_of_four_gib();
    test_reserved_bits_and_end_marks();
    test_active_fat_when_not_mirrored();
    test_geometry_and_lookup(512, 1, 0);
    test_forget_folder_of();
    test_geometry_and_lookup(512, 8, 0);
    test_geometry_and_lookup(1024, 4, 2048);
    test_geometry_and_lookup(4096, 1, 63);
    test_listing_and_edge_entries();
    test_fast_cycle_detection_and_fat_cache();
    test_fat_windows();
    test_directory_cache();
    test_small_folders_read_only_their_head();
    test_mount_failures();
    test_big_reads_are_chunked();
    if (g_failures == 0) {
        std::cout << "ALL FAT32 TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}

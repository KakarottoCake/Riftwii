// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/checkedalloc.hpp"
#include "riftwii/mempatch.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

// MEM1 stand-in: 64 KiB at 0x80000000, plus 4 KiB of "MEM2" at 0x90000000.
class FakeMemory final : public riftwii::MemoryAccess {
public:
    static constexpr std::uint32_t kMem1 = 0x80000000u;
    static constexpr std::uint32_t kMem1Size = 0x10000;
    static constexpr std::uint32_t kMem2 = 0x90000000u;
    static constexpr std::uint32_t kMem2Size = 0x1000;
    std::vector<std::uint8_t> mem1 = std::vector<std::uint8_t>(kMem1Size, 0);
    std::vector<std::uint8_t> mem2 = std::vector<std::uint8_t>(kMem2Size, 0);
    unsigned reads = 0;
    unsigned writes = 0;

    std::uint8_t* at(std::uint32_t address, std::size_t length) {
        if (address >= kMem1 && address - kMem1 + length <= kMem1Size) return mem1.data() + (address - kMem1);
        if (address >= kMem2 && address - kMem2 + length <= kMem2Size) return mem2.data() + (address - kMem2);
        return nullptr;
    }
    bool read(std::uint32_t address, std::uint8_t* out, std::size_t length) override {
        ++reads;
        const std::uint8_t* p = at(address, length);
        if (!p) return false;
        std::memcpy(out, p, length);
        return true;
    }
    bool write(std::uint32_t address, const std::uint8_t* bytes, std::size_t length) override {
        ++writes;
        std::uint8_t* p = at(address, length);
        if (!p) return false;
        std::memcpy(p, bytes, length);
        return true;
    }
    std::uint32_t word(std::uint32_t address) {
        const std::uint8_t* p = at(address, 4);
        return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
    }
    void put_word(std::uint32_t address, std::uint32_t v) {
        std::uint8_t* p = at(address, 4);
        p[0] = std::uint8_t(v >> 24); p[1] = std::uint8_t(v >> 16); p[2] = std::uint8_t(v >> 8); p[3] = std::uint8_t(v);
    }
    void put(std::uint32_t address, const std::string& s) { std::memcpy(at(address, s.size()), s.data(), s.size()); }
    std::string str(std::uint32_t address, std::size_t n) { return std::string(reinterpret_cast<char*>(at(address, n)), n); }
};

static std::vector<std::uint8_t> Bytes(const std::string& s) { return std::vector<std::uint8_t>(s.begin(), s.end()); }

static riftwii::MemoryPatch Plain(std::uint32_t offset, const std::string& value, const std::string& original = "") {
    riftwii::MemoryPatch p;
    p.offset = offset;
    p.has_offset = true;
    p.value = Bytes(value);
    p.original = Bytes(original);
    return p;
}

static const std::vector<riftwii::MemoryRegion> kWritable = {{0x80000000u, 0x10000}, {0x90000000u, 0x1000}};

static void expect_regions(const std::vector<riftwii::MemoryRegion>& actual,
                           const std::vector<riftwii::MemoryRegion>& expected) {
    EXPECT_EQ(actual.size(), expected.size());
    const std::size_t n = std::min(actual.size(), expected.size());
    for (std::size_t i = 0; i < n; ++i) {
        EXPECT_EQ(actual[i].address, expected[i].address);
        EXPECT_EQ(actual[i].length, expected[i].length);
    }
}

static void test_subtract_regions() {
    using riftwii::MemoryRegion;
    // Unsorted, duplicate and touching hook stubs are canonicalised before
    // subtraction. Ordinary gaps remain writable.
    const std::vector<MemoryRegion> writable = {{0x80000000u, 0x100}, {0x90000000u, 0x40}};
    const std::vector<MemoryRegion> hooks = {
        {0x80000040u, 0x10}, {0x80000020u, 0x20}, {0x80000020u, 0x20},
        {0x80000050u, 0x10}, {0x7ffffff0u, 0x20}, {0x90000020u, 0x30},
        {0x80000080u, 0},
    };
    expect_regions(riftwii::subtract_memory_regions(writable, hooks),
                   {{0x80000010u, 0x10}, {0x80000060u, 0xa0}, {0x90000000u, 0x20}});

    // An exclusion can cover a whole region, overlap its edge, or sit
    // outside it. 64-bit endpoint arithmetic prevents an upper-boundary
    // range from wrapping to low RAM.
    expect_regions(riftwii::subtract_memory_regions({{0xfffffff0u, 0x10}, {0x80000100u, 0x20}},
                                                     {{0xfffffff8u, 0x20}, {0x7ffffff0u, 0x20}}),
                   {{0xfffffff0u, 0x8}, {0x80000100u, 0x20}});

    // This mirrors ResidentInstall's complete hook-site list: every
    // installed 16-byte stub is unavailable, while each gap between stubs
    // remains patchable.
    std::vector<MemoryRegion> all_hook_sites;
    std::vector<MemoryRegion> expected_gaps;
    constexpr std::uint32_t kStubBase = 0x80001000u;
    constexpr std::uint32_t kStubStride = 0x20u;
    for (std::uint32_t i = 0; i < 14; ++i) {
        all_hook_sites.push_back({kStubBase + i * kStubStride, 16});
        expected_gaps.push_back({kStubBase + i * kStubStride + 16, 16});
    }
    expect_regions(riftwii::subtract_memory_regions({{kStubBase, 14 * kStubStride}}, all_hook_sites), expected_gaps);

    // A patch in a hook stub is refused, while either side remains eligible.
    FakeMemory mem;
    const std::vector<MemoryRegion> protected_ranges =
        riftwii::subtract_memory_regions(kWritable, {{0x80002000u, 16}, {0x80002100u, 16}});
    std::vector<std::string> notes;
    std::string err;
    EXPECT_FALSE(riftwii::apply_memory_patches({Plain(0x2000, "nope")}, {}, protected_ranges, mem, notes, err));
    EXPECT_TRUE(riftwii::apply_memory_patches({Plain(0x1ffc, "okay"), Plain(0x2010, "safe")}, {},
                                               protected_ranges, mem, notes, err));
    EXPECT_EQ(mem.str(0x80001ffcu, 4), std::string("okay"));
    EXPECT_EQ(mem.str(0x80002010u, 4), std::string("safe"));
}

// A write to memory the loader still uses waits for release(), the bytes
// beside it do not, and a later patch sees what waits.
static void test_held_writes() {
    using riftwii::MemoryRegion;
    FakeMemory mem;
    mem.put(0x800004FC, "keepVECTORS.");
    riftwii::HeldWrites held(mem, {{0x80000100u, 0xF00}, {0x90000100u, 0x100}});
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::apply_memory_patches(
        {Plain(0x80000500, "handler1"), Plain(0x80000500, "HANDLER2", "handler1"), Plain(0x80001800, "right away"),
         Plain(0x800000FC, "pastSTART"), Plain(0x900001FC, "wallBEYOND"), Plain(0x80000504, "skipped", "nothing")},
        {}, kWritable, held, notes, err));
    EXPECT_EQ(held.waiting(), std::size_t(4));
    EXPECT_EQ(mem.str(0x800004FC, 12), std::string("keepVECTORS."));
    EXPECT_EQ(mem.str(0x80001800, 10), std::string("right away"));
    EXPECT_EQ(mem.str(0x800000FC, 4), std::string("past"));
    EXPECT_EQ(mem.word(0x80000100), 0u);
    EXPECT_EQ(mem.word(0x900001FC), 0u);
    EXPECT_EQ(mem.str(0x90000200, 6), std::string("BEYOND"));
    EXPECT_TRUE(held.release());
    EXPECT_EQ(held.waiting(), std::size_t(4));  // kept: release() frees nothing
    EXPECT_EQ(mem.str(0x800004FC, 12), std::string("keepHANDLER2"));
    EXPECT_EQ(mem.str(0x800000FC, 9), std::string("pastSTART"));
    EXPECT_EQ(mem.str(0x900001FC, 10), std::string("wallBEYOND"));
}

// A write there is no memory to keep changes nothing, the part beside the
// held memory included. (More bytes than checkedalloc.hpp ever asks for:
// refused without reading them.)
static void test_held_write_without_memory() {
    FakeMemory mem;
    riftwii::HeldWrites held(mem, {{0x80000100u, 0x20000000u}});
    const std::uint8_t bytes[8] = {'e', 'a', 'r', 'l', 'i', 'e', 'r', '!'};
    EXPECT_TRUE(held.write(0x80000200u, bytes, sizeof(bytes)));
    mem.put(0x800000F8u, "BESIDE..");
    EXPECT_FALSE(held.write(0x800000F8u, bytes, riftwii::kMaxCheckedBytes + 16));
    EXPECT_EQ(held.waiting(), std::size_t(1));
    EXPECT_EQ(mem.str(0x800000F8u, 8), std::string("BESIDE.."));
    EXPECT_TRUE(held.release());
    EXPECT_EQ(mem.str(0x80000200u, 8), std::string("earlier!"));
}

static void test_overlapped_region() {
    const std::vector<riftwii::MemoryRegion> pieces = {{0x80A00000u, 0x600000}, {0x90900000u, 0x1000}, {0xFFFFFFF0u, 0x10}};
    EXPECT_TRUE(riftwii::overlapped_region(pieces, 0x80004000u, 0x9FC000) == nullptr);
    EXPECT_TRUE(riftwii::overlapped_region(pieces, 0x80004000u, 0x9FC001) == &pieces[0]);
    EXPECT_TRUE(riftwii::overlapped_region(pieces, 0x90000000u, 0x900000) == nullptr);
    EXPECT_TRUE(riftwii::overlapped_region(pieces, 0x90900FFFu, 0x20) == &pieces[1]);
    EXPECT_TRUE(riftwii::overlapped_region(pieces, 0x90901000u, 0x20) == nullptr);
    EXPECT_TRUE(riftwii::overlapped_region(pieces, 0xFFFFFF00u, 0x100) == &pieces[2]);
}

static void test_plain() {
    FakeMemory mem;
    mem.put(0x80001000, "Kernel built");
    mem.put(0x80001100, "Console Type");
    std::vector<riftwii::MemoryPatch> patches;
    patches.push_back(Plain(0x1000, "Kernel BUILT", "Kernel built"));       // offset without the 0x80 prefix
    patches.push_back(Plain(0x80001100, "Riftwii Type", "Console Typo"));  // original differs: skipped
    patches.push_back(Plain(0x80001000, "kernel", "Kernel built"));        // no longer matches after the first
    patches.push_back(Plain(0x90000010, "\x01\x02\x03\x04"));
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::apply_memory_patches(patches, {}, kWritable, mem, notes, err));
    // Uncached addresses land on the same RAM through the cached alias.
    std::vector<std::string> uncached_notes;
    EXPECT_TRUE(riftwii::apply_memory_patches({Plain(0xC0001200, "uncached"), Plain(0xD0000020, "mem2")}, {},
                                              kWritable, mem, uncached_notes, err));
    EXPECT_EQ(mem.str(0x80001200, 8), std::string("uncached"));
    EXPECT_EQ(mem.str(0x90000020, 4), std::string("mem2"));
    EXPECT_EQ(mem.str(0x80001000, 12), std::string("Kernel BUILT"));
    EXPECT_EQ(mem.str(0x80001100, 12), std::string("Console Type"));
    EXPECT_EQ(mem.word(0x90000010), std::uint32_t(0x01020304));
    EXPECT_EQ(notes.size(), std::size_t(4));
    if (notes.size() == 4) {
        EXPECT_EQ(notes[0], std::string("memory 0x80001000: 12 bytes written"));
        EXPECT_EQ(notes[1], std::string("memory 0x80001100: skipped, original differs"));
        EXPECT_EQ(notes[2], std::string("memory 0x80001000: skipped, original differs"));
        EXPECT_EQ(notes[3], std::string("memory 0x90000010: 4 bytes written"));
    }

    // Outside the writable ranges, no offset, no value: errors, and the
    // earlier patches in the list still apply.
    patches = {Plain(0x8000FFFE, "abcd")};
    EXPECT_FALSE(riftwii::apply_memory_patches(patches, {}, kWritable, mem, notes, err));
    patches = {Plain(0x80002000, "x"), Plain(0x80003000, "")};
    EXPECT_FALSE(riftwii::apply_memory_patches(patches, {}, kWritable, mem, notes, err));
    EXPECT_EQ(mem.str(0x80002000, 1), std::string("x"));
    patches = {Plain(0x80002000, "x")};
    patches[0].has_offset = false;
    EXPECT_FALSE(riftwii::apply_memory_patches(patches, {}, kWritable, mem, notes, err));
    patches = {Plain(0x80002000, "x")};
    patches[0].valuefile = "/a/b.bin";
    patches[0].value.clear();
    EXPECT_FALSE(riftwii::apply_memory_patches(patches, {}, kWritable, mem, notes, err));
    patches = {Plain(0x8000FFFC, "abcd", "abcdef")};  // the original check reads past the end
    EXPECT_FALSE(riftwii::apply_memory_patches(patches, {}, kWritable, mem, notes, err));
}

static void test_search() {
    FakeMemory mem;
    // Two loaded regions; the pattern appears in the second region first
    // in memory order but the first region is searched first.
    mem.put(0x80003001, "Firmware    ");   // region B, unaligned
    mem.put(0x80008004, "Firmware    ");   // region A
    mem.put(0x80008104, "Firmware    ");   // region A, second occurrence
    const std::vector<riftwii::MemoryRegion> loaded = {{0x80008000u, 0x200}, {0x80003000u, 0x100}};
    riftwii::MemoryPatch p;
    p.search = true;
    p.original = Bytes("Firmware    ");
    p.value = Bytes("Firmware RW ");
    p.align = 4;
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    // Every match at the stride is written, as Riivolution does on a Wii;
    // the unaligned one in B is invisible at stride 4.
    EXPECT_EQ(mem.str(0x80008004, 12), std::string("Firmware RW "));
    EXPECT_EQ(mem.str(0x80008104, 12), std::string("Firmware RW "));
    EXPECT_EQ(mem.str(0x80003001, 12), std::string("Firmware    "));
    if (!notes.empty()) EXPECT_EQ(notes.back(), std::string("memory search: 12 bytes written at 0x80008004, 0x80008104"));
    // Stride 1 finds the unaligned one.
    p.align = 1;
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    EXPECT_EQ(mem.str(0x80003001, 12), std::string("Firmware RW "));
    // Nothing left: a note, not an error.
    const std::size_t before = notes.size();
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    EXPECT_EQ(notes.size(), before + 1);
    if (notes.size() == before + 1) EXPECT_EQ(notes.back(), std::string("memory search: no match for 12 bytes"));

    // Overlapping matches: the search goes on after what was written, so
    // "aaaa" in "aaaaaa" is written once, and a value holding the pattern
    // never matches itself (no endless loop).
    {
        FakeMemory m2;
        m2.put(0x80000000u, "aaaaaa..aaaa");
        riftwii::MemoryPatch q;
        q.search = true;
        q.original = Bytes("aaaa");
        q.value = Bytes("xaaaa");
        q.align = 1;
        EXPECT_TRUE(riftwii::apply_memory_patches({q}, {{0x80000000u, 12}}, kWritable, m2, notes, err));
        EXPECT_EQ(m2.str(0x80000000u, 12), std::string("xaaaaa..xaaa"));
        // Five matches or more: four addresses and a count.
        FakeMemory m3;
        for (std::uint32_t i = 0; i < 6; ++i) m3.put(0x80000000u + i * 8, "patt");
        q.original = Bytes("patt");
        q.value = Bytes("PATT");
        q.align = 4;
        EXPECT_TRUE(riftwii::apply_memory_patches({q}, {{0x80000000u, 48}}, kWritable, m3, notes, err));
        EXPECT_EQ(m3.str(0x80000028u, 4), std::string("PATT"));
        if (!notes.empty())
            EXPECT_EQ(notes.back(), std::string("memory search: 4 bytes written at 0x80000000, 0x80000008, "
                                                "0x80000010, 0x80000018 and 2 more"));
    }

    // A pattern that matches everywhere (BUG-07): the search stops after
    // its cap and says so, instead of running for good.
    {
        FakeMemory zeros;
        riftwii::MemoryPatch everywhere;
        everywhere.search = true;
        everywhere.original = {0x00};
        everywhere.value = {0x01};
        everywhere.align = 1;
        // MEM1's 64 KiB and MEM2's 4 KiB of zeros: 69,632 matches.
        EXPECT_TRUE(riftwii::apply_memory_patches({everywhere}, {{0x80000000u, 0x10000}, {0x90000000u, 0x1000}},
                                                  kWritable, zeros, notes, err));
        EXPECT_TRUE(notes.back().find("stopped after 65536 matches") != std::string::npos);
        EXPECT_EQ(zeros.str(0x8000FFFFu, 1), std::string("\x01"));
        EXPECT_EQ(zeros.str(0x90000000u, 1), std::string(1, '\0'));
        // The matches come from the chunk in hand: a few reads of 32 KiB,
        // where each match read one again (CAV-02).
        EXPECT_TRUE(zeros.reads < 16u);
    }
    // Searches without end through macros (CAV-02): one launch's searches
    // read at most 1 GiB of game memory in all, then the launch stops with
    // a sentence, never half way through for good.
    {
        FakeMemory plain;
        riftwii::MemoryPatch absent;
        absent.search = true;
        absent.original = Bytes("none");
        absent.value = Bytes("NONE");
        absent.align = 4;
        // 68 KiB a search: 16,000 of them are past 1 GiB.
        const std::vector<riftwii::MemoryPatch> many(16000, absent);
        std::vector<std::string> many_notes;
        EXPECT_FALSE(riftwii::apply_memory_patches(many, {{0x80000000u, 0x10000}, {0x90000000u, 0x1000}}, kWritable,
                                                   plain, many_notes, err));
        EXPECT_TRUE(err.find("1024 MiB") != std::string::npos);
        // A hundred are fine.
        const std::vector<riftwii::MemoryPatch> some(100, absent);
        EXPECT_TRUE(riftwii::apply_memory_patches(some, {{0x80000000u, 0x10000}, {0x90000000u, 0x1000}}, kWritable,
                                                  plain, many_notes, err));
    }
    // A match where nothing may be written is passed over and the others
    // still written (MIN-07), where it used to fail the launch.
    {
        FakeMemory two;
        two.put(0x80000000u, "hook");
        two.put(0x80001000u, "hook");
        riftwii::MemoryPatch q;
        q.search = true;
        q.original = Bytes("hook");
        q.value = Bytes("HOOK");
        q.align = 4;
        const std::vector<riftwii::MemoryRegion> only_second = {{0x80001000u, 0x100}};
        EXPECT_TRUE(riftwii::apply_memory_patches({q}, {{0x80000000u, 0x2000}}, only_second, two, notes, err));
        EXPECT_EQ(two.str(0x80000000u, 4), std::string("hook"));
        EXPECT_EQ(two.str(0x80001000u, 4), std::string("HOOK"));
        EXPECT_TRUE(notes.back().find("1 match(es) where RiftWii keeps its own code") != std::string::npos);
    }

    // A pattern across the chunk boundary is still found (chunks overlap).
    FakeMemory big;
    big.put(0x80000000u + 0x7FFA, "boundary");
    p.original = Bytes("boundary");
    p.value = Bytes("BOUNDARY");
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, {{0x80000000u, 0x10000}}, kWritable, big, notes, err));
    EXPECT_EQ(big.str(0x80000000u + 0x7FFA, 8), std::string("BOUNDARY"));
    // And one whose start is exactly the last possible position.
    big.put(0x80000000u + 0x10000 - 3, "end");
    p.original = Bytes("end");
    p.value = Bytes("END");
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, {{0x80000000u, 0x10000}}, kWritable, big, notes, err));
    EXPECT_EQ(big.str(0x80000000u + 0x10000 - 3, 3), std::string("END"));

    // Nothing loaded: a note, not an error; a huge stride does not hang.
    p.original = Bytes("Firmware RW ");
    p.value = Bytes("Firmware ok ");
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, {}, kWritable, mem, notes, err));
    EXPECT_EQ(notes.back(), std::string("memory search: no match for 12 bytes"));
    p.align = 0xFFFFFFFFFFFFFFFFull;
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    p.align = 4;

    // The value may be shorter than what was matched, as in Dolphin.
    FakeMemory shorter;
    shorter.put(0x80008010, "abcdefgh");
    riftwii::MemoryPatch part = p;
    part.original = Bytes("abcdefgh");
    part.value = Bytes("XY");
    EXPECT_TRUE(riftwii::apply_memory_patches({part}, loaded, kWritable, shorter, notes, err));
    EXPECT_EQ(shorter.str(0x80008010, 8), std::string("XYcdefgh"));

    // Malformed: no original, no value, both modes.
    riftwii::MemoryPatch bad = p;
    bad.original.clear();
    EXPECT_FALSE(riftwii::apply_memory_patches({bad}, loaded, kWritable, mem, notes, err));
    bad = p;
    bad.value.clear();
    EXPECT_FALSE(riftwii::apply_memory_patches({bad}, loaded, kWritable, mem, notes, err));
    bad = p;
    bad.ocarina = true;
    EXPECT_FALSE(riftwii::apply_memory_patches({bad}, loaded, kWritable, mem, notes, err));
}

static void test_ocarina() {
    FakeMemory mem;
    // A function: the pattern, two more instructions, then blr; a second
    // blr later must not be touched.
    mem.put_word(0x80004000, 0x7C0802A6);  // mflr r0 (the pattern)
    mem.put_word(0x80004004, 0x90010004);
    mem.put_word(0x80004008, 0x38600000);
    mem.put_word(0x8000400C, 0x4E800020);  // blr
    mem.put_word(0x80004010, 0x4E800020);  // another blr
    const std::vector<riftwii::MemoryRegion> loaded = {{0x80004000u, 0x100}};
    riftwii::MemoryPatch p;
    p.ocarina = true;
    p.has_offset = true;
    p.offset = 0x80005000;
    p.value = {0x7C, 0x08, 0x02, 0xA6};
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    // b 0x80005000 from 0x8000400C: displacement 0xFF4.
    EXPECT_EQ(mem.word(0x8000400C), std::uint32_t(0x48000FF4));
    EXPECT_EQ(mem.word(0x80004010), std::uint32_t(0x4E800020));
    if (!notes.empty()) EXPECT_EQ(notes.back(), std::string("ocarina: match at 0x80004000, blr at 0x8000400c -> b 0x80005000"));

    // A pattern that ends in the blr names that blr (the scan starts at
    // the match, as Dolphin's does), and the pattern is sought at 4-byte
    // steps: the same bytes at an odd offset are not a match.
    mem.put_word(0x8000400C, 0x4E800020);
    riftwii::MemoryPatch ending = p;
    ending.value = {0x38, 0x60, 0x00, 0x00, 0x4E, 0x80, 0x00, 0x20};
    EXPECT_TRUE(riftwii::apply_memory_patches({ending}, loaded, kWritable, mem, notes, err));
    EXPECT_EQ(mem.word(0x8000400C), std::uint32_t(0x48000FF4));
    EXPECT_EQ(mem.word(0x80004010), std::uint32_t(0x4E800020));
    mem.put_word(0x8000400C, 0x4E800020);
    FakeMemory odd;
    odd.put(0x80004001, std::string("\x7C\x08\x02\xA6", 4));
    odd.put_word(0x80004008, 0x4E800020);
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, loaded, kWritable, odd, notes, err));
    EXPECT_EQ(notes.back(), std::string("ocarina: no match for 4 bytes"));
    EXPECT_EQ(odd.word(0x80004008), std::uint32_t(0x4E800020));

    // Backward branch, with the prefix-less offset form.
    mem.put_word(0x8000400C, 0x4E800020);
    p.offset = 0x3000;
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    // 0x80003000 - 0x8000400C = -0x100C -> 0x03FFEFF4 in the field.
    EXPECT_EQ(mem.word(0x8000400C), std::uint32_t(0x4BFFEFF4));

    // Pattern found but no blr after it inside the region; pattern absent.
    mem.put_word(0x8000400C, 0x60000000);
    mem.put_word(0x80004010, 0x60000000);
    const std::size_t before = notes.size();
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, {{0x80004000u, 0x14}}, kWritable, mem, notes, err));
    EXPECT_EQ(notes.size(), before + 1);
    if (notes.size() == before + 1) EXPECT_EQ(notes.back(), std::string("ocarina: match at 0x80004000 but no blr after it"));
    // The whole of MEM1's 64 KiB with no blr after the match: read a chunk
    // at a time, not a word at a time (CodeRabbit on #168).
    {
        FakeMemory nothing;
        nothing.put_word(0x80000000, 0x7C0802A6);
        riftwii::MemoryPatch far = p;
        far.offset = 0x80005000;
        EXPECT_TRUE(riftwii::apply_memory_patches({far}, {{0x80000000u, 0x10000}}, kWritable, nothing, notes, err));
        EXPECT_EQ(notes.back(), std::string("ocarina: match at 0x80000000 but no blr after it"));
        EXPECT_TRUE(nothing.reads < 8u);
    }
    p.value = {0x11, 0x22, 0x33, 0x44};
    EXPECT_TRUE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    EXPECT_EQ(notes.back(), std::string("ocarina: no match for 4 bytes"));

    // Out of branch range, unaligned target, missing offset.
    mem.put_word(0x8000400C, 0x4E800020);
    p.value = {0x7C, 0x08, 0x02, 0xA6};
    p.offset = 0x90000000;
    EXPECT_FALSE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    p.offset = 0x80005002;
    EXPECT_FALSE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    p.offset = 0x80005000;
    p.has_offset = false;
    EXPECT_FALSE(riftwii::apply_memory_patches({p}, loaded, kWritable, mem, notes, err));
    EXPECT_EQ(mem.word(0x8000400C), std::uint32_t(0x4E800020));
}

// A plain patch whose original differs where nothing may be written is
// skipped, as a search passes such matches over, instead of failing the
// launch. A matching original there still fails, at the write.
static void test_plain_original_outside_writable() {
    FakeMemory mem;
    mem.put(0x80002000, "actual");
    const std::vector<riftwii::MemoryRegion> writable =
        riftwii::subtract_memory_regions(kWritable, {{0x80002000u, 16}});
    std::vector<std::string> notes;
    std::string err;
    EXPECT_TRUE(riftwii::apply_memory_patches({Plain(0x80002000, "patch", "expect")}, {}, writable, mem, notes, err));
    EXPECT_EQ(mem.str(0x80002000, 6), std::string("actual"));
    if (!notes.empty()) EXPECT_EQ(notes.back(), std::string("memory 0x80002000: skipped, original differs"));
    EXPECT_FALSE(riftwii::apply_memory_patches({Plain(0x80002000, "patch", "actual")}, {}, writable, mem, notes, err));
    EXPECT_EQ(mem.str(0x80002000, 5), std::string("actua"));
}

// Where a patch lands, as the loader's overlap checks must see it: the
// same address however the offset was written.
static void test_target() {
    riftwii::MemoryPatch p;
    p.offset = 0x1900;
    EXPECT_EQ(riftwii::memory_patch_target(p), 0x80001900u);
    p.offset = 0x80001900;
    EXPECT_EQ(riftwii::memory_patch_target(p), 0x80001900u);
    p.offset = 0xC0001900;
    EXPECT_EQ(riftwii::memory_patch_target(p), 0x80001900u);
    p.offset = 0xD0001000;
    EXPECT_EQ(riftwii::memory_patch_target(p), 0x90001000u);
    p.offset = 0x10001000;
    EXPECT_EQ(riftwii::memory_patch_target(p), 0x90001000u);
}

// A search's value may be longer than what it matched, so it can end past the
// region it was found in: what the launch keeps free there.
void test_search_overrun() {
    riftwii::MemoryPatch search;
    search.search = true;
    search.original = Bytes("ABCD");
    search.value = std::vector<std::uint8_t>(32, 0x11);
    riftwii::MemoryPatch shorter = search;
    shorter.value = Bytes("A");
    riftwii::MemoryPatch plain;
    plain.has_offset = true;
    plain.offset = 0x1800;
    plain.value = std::vector<std::uint8_t>(64, 0x22);
    EXPECT_EQ(riftwii::search_write_overrun({}), 0u);
    EXPECT_EQ(riftwii::search_write_overrun({plain, shorter}), 0u);
    EXPECT_EQ(riftwii::search_write_overrun({shorter, search, plain}), 28u);

    // Matched in the region's last 4 bytes, it writes exactly that far.
    FakeMemory memory;
    memory.put(0x800021FC, "ABCD");
    std::vector<std::string> notes;
    std::string error;
    EXPECT_TRUE(riftwii::apply_memory_patches({search}, {{0x80002100u, 0x100}}, {{FakeMemory::kMem1, FakeMemory::kMem1Size}},
                                              memory, notes, error));
    EXPECT_EQ(memory.word(0x80002200u + 28 - 4), 0x11111111u);
    EXPECT_EQ(memory.word(0x80002200u + 28), 0u);
}

// Mario World Series (Mario Super Sluggers) writes its own code as one
// 1,247,292-byte file at 0x807B7000, past the first limit of 1 MiB. Within
// the limit, written whole, and nothing past its end touched.
static void test_large_value() {
    constexpr std::uint32_t kAt = 0x807B7000u;
    constexpr std::size_t kCodeBytes = 1247292;
    EXPECT_TRUE(kCodeBytes <= riftwii::kMaxMemoryValueBytes);
    EXPECT_TRUE(riftwii::kMaxMemoryValueBytes < riftwii::kMaxPlanMemoryBytes);

    class CodeArea final : public riftwii::MemoryAccess {
    public:
        std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(kCodeBytes + 32, 0xEE);
        bool read(std::uint32_t address, std::uint8_t* out, std::size_t length) override {
            if (address < kAt || address - kAt + length > bytes.size()) return false;
            std::memcpy(out, bytes.data() + (address - kAt), length);
            return true;
        }
        bool write(std::uint32_t address, const std::uint8_t* from, std::size_t length) override {
            if (address < kAt || address - kAt + length > bytes.size()) return false;
            std::memcpy(bytes.data() + (address - kAt), from, length);
            return true;
        }
    } memory;

    riftwii::MemoryPatch code;
    code.offset = kAt;
    code.has_offset = true;
    code.valuefile = "/MarioWorldSeries/code-807B7000.bin";
    code.value.resize(kCodeBytes);
    for (std::size_t i = 0; i < kCodeBytes; ++i) code.value[i] = static_cast<std::uint8_t>(i % 251);

    // MEM1 up to RiftWii's own program, as a launch allows it (boot.cpp).
    const std::vector<riftwii::MemoryRegion> writable = {{0x80000000u, 0x00A00000u}};
    std::vector<std::string> notes;
    std::string error;
    EXPECT_TRUE(riftwii::apply_memory_patches({code}, {}, writable, memory, notes, error));
    EXPECT_EQ(error, std::string());
    EXPECT_TRUE(std::equal(code.value.begin(), code.value.end(), memory.bytes.begin()));
    EXPECT_EQ(int(memory.bytes[kCodeBytes]), 0xEE);

    // The pads' preview reads the code where it will be, without a copy.
    riftwii::PatchedCode preview;
    const std::vector<riftwii::MemoryPatch> patches = {code};
    EXPECT_TRUE(preview.build(patches, memory, error));
    EXPECT_EQ(preview.ranges().size(), std::size_t(1));
    if (preview.ranges().size() == 1) {
        EXPECT_EQ(preview.ranges()[0].address, kAt);
        EXPECT_EQ(preview.ranges()[0].size, kCodeBytes);
        EXPECT_TRUE(preview.ranges()[0].bytes == patches[0].value.data());
    }
}

int main() {
    test_subtract_regions();
    test_target();
    test_held_writes();
    test_held_write_without_memory();
    test_overlapped_region();
    test_plain();
    test_plain_original_outside_writable();
    test_search();
    test_ocarina();
    test_search_overrun();
    test_large_value();
    if (g_failures == 0) {
        std::cout << "ALL MEMPATCH TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}

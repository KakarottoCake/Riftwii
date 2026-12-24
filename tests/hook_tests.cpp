// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/cardlog.hpp"
#include "riftwii/fst.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/symsearch.hpp"
#include "rt_hook.h"
extern "C" {
#include "rtleave.h"
}
#include "rtable.h"
#include "fat32_image.hpp"
#include "riftwii/fat32.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

static int g_failures = 0;
// A drive left out for want of low memory: the run is reported as skipped
// (ctest's SKIP_RETURN_CODE), not passed, though the rest ran.
static bool g_skipped = false;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using Bytes = std::vector<std::uint8_t>;

// The runtime addresses memory with 32-bit fields (it is a 32-bit target),
// so driving it on a 64-bit host needs buffers below 4 GiB.
#if defined(_WIN32) || defined(__CYGWIN__)
#include <windows.h>
static std::uint8_t* LowBuffer(std::size_t bytes) {
    for (std::uintptr_t hint = 0x10000000; hint < 0x70000000; hint += 0x01000000) {
        void* p = VirtualAlloc(reinterpret_cast<void*>(hint), bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (p) return static_cast<std::uint8_t*>(p);
    }
    return nullptr;
}
#elif defined(__linux__)
#include <sys/mman.h>

// The pad hook reads the resident's `wrote` and refuses to leave on this value.
static_assert(RT_FS_WRITE_WITH_IOS == RTLEAVE_RESIDENT_WITH_IOS, "the way back must know a write that is with IOS");

static std::uint8_t* LowBuffer(std::size_t bytes) {
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    return p == MAP_FAILED ? nullptr : static_cast<std::uint8_t*>(p);
}
#else
static std::uint8_t* LowBuffer(std::size_t) { return nullptr; }
#endif

static void Put32(Bytes& b, std::size_t at, std::uint32_t v) {
    b[at] = static_cast<std::uint8_t>(v >> 24);
    b[at + 1] = static_cast<std::uint8_t>(v >> 16);
    b[at + 2] = static_cast<std::uint8_t>(v >> 8);
    b[at + 3] = static_cast<std::uint8_t>(v);
}

// ---- blob header ----------------------------------------------------------

static Bytes MakeBlob() {
    Bytes b(0x1000, 0);
    Put32(b, 0, RT_BLOB_MAGIC);
    Put32(b, 4, RT_BLOB_VERSION);
    Put32(b, 8, 0x1000);
    Put32(b, 12, 0x800);  // context
    for (std::uint32_t i = 0; i < RT_IPC_ENTRIES; ++i) {
        Put32(b, 16 + i * 4, 0x200 + i * 4);
        Put32(b, 16 + RT_IPC_ENTRIES * 4 + i * 4, 0x300 + i * 32);
        Put32(b, 16 + RT_IPC_ENTRIES * 8 + i * 4, 0x310 + i * 32);
    }
    Put32(b, 16 + RT_IPC_ENTRIES * 12, 0x600);  // completion entry
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 4, 0x604);  // savegame completion entry
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 8, 0x608);  // IOS_Open's undo words
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 12, 0x610);
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 16, 0x620);  // OSRestart's hook
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 20, 0x640);  // its replay slot, 16-byte aligned
    Put32(b, 0x800, RT_CONTEXT_MAGIC);
    return b;
}

static void TestBlob() {
    riftwii::ResidentBlob rb;
    std::string error;
    Bytes b = MakeBlob();
    EXPECT_TRUE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    EXPECT_EQ(rb.size, 0x1000u);
    EXPECT_EQ(rb.context_offset, 0x800u);
    EXPECT_EQ(rb.hook_offsets[0], 0x200u);
    EXPECT_EQ(rb.hook_ioctl_async_offset, 0x214u);
    EXPECT_EQ(rb.replay_ioctl_async_offset, 0x3A0u);
    EXPECT_EQ(rb.continue_ioctl_async_offset, 0x3B0u);
    EXPECT_EQ(rb.complete_di_offset, 0x600u);
    EXPECT_EQ(rb.complete_fs_offset, 0x604u);
    EXPECT_EQ(rb.open_undo_offsets[0], 0x608u);
    EXPECT_EQ(rb.open_undo_offsets[1], 0x610u);
    EXPECT_EQ(rb.os_restart_offset, 0x620u);
    EXPECT_EQ(rb.os_restart_replay_offset, 0x640u);
    EXPECT_EQ(RT_IPC_ASYNC(1), 0u);
    EXPECT_EQ(RT_IPC_ASYNC(7), 6u);
    EXPECT_EQ(RT_IPC_SYNC(1), 7u);
    EXPECT_EQ(RT_IPC_SYNC(7), 13u);
    EXPECT_EQ(RT_IPC_ASYNC_IOCTL, 5u);

    b = MakeBlob();
    Put32(b, 0, 0x12345678);
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 4, 99);
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 8, 0xFE0);  // size field disagrees with the data
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 12, 0x900);  // context would run past the end
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 8, 0x314);  // continue slot must follow replay
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 12, 0xFFE);  // completion entry past the end
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 4, 0xFFE);  // savegame completion entry past the end
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 12, 0x1000);  // an undo word past the end
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 8, 0x10);  // an undo word inside the header
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 16, 0x1000);  // OSRestart's hook past the end
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 16, 0x622);  // a hook not on a word
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 12 + 20, 0x648);  // the replay slot off its 16 bytes
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 0x800, 0);  // context magic
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16, 0xFFE);  // one bad hook
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 4 + 4, 0x304);  // one unaligned replay
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 4 + 13 * 4, 0xFF0);  // last replay runs past blob
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 4 + 2 * 4, 0x300);  // duplicate replay/continue region
    Put32(b, 16 + RT_IPC_ENTRIES * 8 + 2 * 4, 0x310);
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 4 + 2 * 4, 0x310);  // overlaps entry 0's continuation half
    Put32(b, 16 + RT_IPC_ENTRIES * 8 + 2 * 4, 0x320);
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    b = MakeBlob();
    Put32(b, 16 + RT_IPC_ENTRIES * 4 + 2 * 4, 0x800);  // writable pair cannot overlap context
    Put32(b, 16 + RT_IPC_ENTRIES * 8 + 2 * 4, 0x810);
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), b.size(), rb, error));
    EXPECT_FALSE(riftwii::parse_resident_blob(b.data(), 16, rb, error));
}

// ---- instruction helpers --------------------------------------------------

// The RVZ blob's relocations (tools/rtreloc.py records) for its address.
static void TestResidentRelocs() {
    Bytes blob(32, 0);
    Bytes rel;
    auto record = [&rel](std::uint32_t offset, std::uint32_t type, std::uint32_t target) {
        for (std::uint32_t w : {offset, type, target}) {
            for (int shift = 24; shift >= 0; shift -= 8) rel.push_back(static_cast<std::uint8_t>(w >> shift));
        }
    };
    record(0, 1, 0x1F00);   // ADDR32
    record(6, 6, 0x9F00);   // ADDR16_HA: the carry from the low half
    record(10, 4, 0x9F00);  // ADDR16_LO
    record(14, 5, 0x9F00);  // ADDR16_HI
    std::string error;
    EXPECT_TRUE(riftwii::apply_resident_relocs(blob.data(), blob.size(), rel.data(), rel.size(), 0x80F00000, error));
    EXPECT_EQ(blob[0], 0x80);
    EXPECT_EQ(blob[1], 0xF0);
    EXPECT_EQ(blob[2], 0x1F);
    EXPECT_EQ(blob[3], 0x00);
    EXPECT_EQ(blob[6], 0x80);  // 0x80F09F00: high adjusted 0x80F1
    EXPECT_EQ(blob[7], 0xF1);
    EXPECT_EQ(blob[10], 0x9F);
    EXPECT_EQ(blob[11], 0x00);
    EXPECT_EQ(blob[14], 0x80);
    EXPECT_EQ(blob[15], 0xF0);
    // Refused whole: an unknown type, a record past the blob, a cut table.
    const Bytes before = blob;
    Bytes bad = rel;
    record(20, 10, 0);  // REL24 is not the loader's to apply
    EXPECT_FALSE(riftwii::apply_resident_relocs(blob.data(), blob.size(), rel.data(), rel.size(), 0x81000000, error));
    EXPECT_TRUE(blob == before);
    rel = bad;
    record(30, 1, 0);
    EXPECT_FALSE(riftwii::apply_resident_relocs(blob.data(), blob.size(), rel.data(), rel.size(), 0x81000000, error));
    EXPECT_FALSE(riftwii::apply_resident_relocs(blob.data(), blob.size(), bad.data(), bad.size() - 1, 0x81000000, error));
    EXPECT_TRUE(blob == before);
}

static void TestJumpAndDisplace() {
    const auto j = riftwii::encode_absolute_jump(0, 0x935D0020);
    EXPECT_EQ(j[0], 0x3C00935Du);  // lis r0, 0x935d
    EXPECT_EQ(j[1], 0x60000020u);  // ori r0, r0, 0x20
    EXPECT_EQ(j[2], 0x7C0903A6u);  // mtctr r0
    EXPECT_EQ(j[3], 0x4E800420u);  // bctr
    const auto k = riftwii::encode_absolute_jump(12, 0x801940C8);
    EXPECT_EQ(k[0], 0x3D808019u);  // lis r12, 0x8019
    EXPECT_EQ(k[1], 0x618C40C8u);  // ori r12, r12, 0x40c8
    EXPECT_EQ(k[2], 0x7D8903A6u);  // mtctr r12

    // The one-word hook: MKWii's IOS_Open (RMCE01) to a runtime at the top
    // of MEM1, forward and backward, and the edges of b's reach.
    std::uint32_t b = 0;
    EXPECT_TRUE(riftwii::encode_branch(0x80193740, 0x817BC640, b));
    EXPECT_EQ(b, 0x49628F00u);
    EXPECT_TRUE(riftwii::encode_branch(0x817BC640, 0x80193740, b));
    EXPECT_EQ(b, 0x4A9D7100u);
    EXPECT_TRUE(riftwii::encode_branch(0x80003100, 0x817FFFFC, b));  // all of MEM1 is in reach
    EXPECT_TRUE(riftwii::encode_branch(0x80000000, 0x81FFFFFC, b));
    EXPECT_EQ(b, 0x49FFFFFCu);
    EXPECT_FALSE(riftwii::encode_branch(0x80000000, 0x82000000, b));
    EXPECT_TRUE(riftwii::encode_branch(0x82000000, 0x80000000, b));
    EXPECT_EQ(b, 0x4A000000u);
    EXPECT_FALSE(riftwii::encode_branch(0x82000004, 0x80000000, b));
    EXPECT_FALSE(riftwii::encode_branch(0x80193742, 0x817BC640, b));
    EXPECT_EQ(riftwii::kHookStubBytes, 4u);  // a caller entering at +4 skips the hook

    std::string why;
    EXPECT_TRUE(riftwii::displaceable(0x9421FFC0, 12, why));   // stwu r1,-0x40(r1)
    EXPECT_TRUE(riftwii::displaceable(0x7C0802A6, 12, why));   // mflr r0
    EXPECT_TRUE(riftwii::displaceable(0x90010044, 12, why));   // stw r0,0x44(r1)
    EXPECT_TRUE(riftwii::displaceable(0x39610040, 12, why));   // addi r11,r1,0x40
    EXPECT_FALSE(riftwii::displaceable(0x4BE8C969, 12, why));  // bl
    EXPECT_FALSE(riftwii::displaceable(0x48000010, 12, why));  // b
    EXPECT_FALSE(riftwii::displaceable(0x4082000C, 12, why));  // bne
    EXPECT_FALSE(riftwii::displaceable(0x4E800020, 12, why));  // blr
    EXPECT_FALSE(riftwii::displaceable(0x4E800420, 12, why));  // bctr
    EXPECT_FALSE(riftwii::displaceable(0x44000002, 12, why));  // sc
    EXPECT_FALSE(riftwii::displaceable(0x00000000, 12, why));
    EXPECT_FALSE(riftwii::displaceable(0x7D8C6378, 12, why));  // mr r12, r12
    EXPECT_FALSE(riftwii::displaceable(0x3D800000, 12, why));  // lis r12, 0
    EXPECT_TRUE(riftwii::displaceable(0x3D600000, 12, why));   // lis r11, 0 is fine
    EXPECT_TRUE(riftwii::displaceable(0x60000000, 12, why));   // nop
    EXPECT_TRUE(riftwii::displaceable(0x60000000, 0, why));    // nop, even with r0 as the scratch
    EXPECT_FALSE(riftwii::displaceable(0x618C1234, 12, why));  // ori r12,r12,0x1234
    EXPECT_FALSE(riftwii::displaceable(0x606C0000, 12, why));  // ori r12,r3,0
    EXPECT_TRUE(riftwii::displaceable(0x60630000, 12, why));   // ori r3,r3,0
    EXPECT_TRUE(riftwii::displaceable(0x38616040, 12, why));   // addi r3,r1,0x6040: immediate, not rB
    EXPECT_TRUE(riftwii::displaceable(0x80616040, 12, why));   // lwz r3,0x6040(r1)
    EXPECT_TRUE(riftwii::displaceable(0x5464603E, 12, why));   // rlwinm r4,r3,12,0,31: SH, not rB
    EXPECT_FALSE(riftwii::displaceable(0x7C836378, 12, why));  // or r3,r4,r12
    EXPECT_FALSE(riftwii::displaceable(0x7C0903A6, 12, why));  // mtctr r0
    EXPECT_FALSE(riftwii::displaceable(0x7C6902A6, 12, why));  // mfctr r3
    EXPECT_FALSE(riftwii::displaceable(0x7C6102A6, 12, why));  // mfxer r3
    EXPECT_TRUE(riftwii::displaceable(0x7C0803A6, 12, why));   // mtlr r0
    EXPECT_TRUE(riftwii::displaceable(0x7C600026, 12, why));   // mfcr r3
}

// ---- placement ------------------------------------------------------------

static void TestPlacement() {
    riftwii::ResidentPlacement p;
    std::string error;
    // Code below the MEM1 arena top (Kirby's Epic Yarn: BI2 at 0x817E9E60),
    // no data: MEM2 untouched.
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 0, p, error));
    EXPECT_EQ(p.code_base, 0x817E7FC0u);
    EXPECT_EQ(p.code_bytes, 7840u);
    EXPECT_EQ(p.new_arena1_hi, 0x817E7FC0u);
    EXPECT_EQ(p.data_base, 0u);
    EXPECT_EQ(p.data_bytes, 0u);
    EXPECT_EQ(p.new_arena2_lo, 0x90000800u);
    // With data: the bottom of the MEM2 arena up to a 32-byte line, staged
    // at the top; the arena end is never moved.
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 1, p, error));
    EXPECT_EQ(p.data_base, 0x90000800u);
    EXPECT_EQ(p.data_bytes, 0x20u);
    EXPECT_EQ(p.new_arena2_lo, 0x90000820u);
    EXPECT_EQ(p.stage_base, 0x935DFFE0u);
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 0xF801, p, error));
    EXPECT_EQ(p.new_arena2_lo, 0x90010020u);
    EXPECT_EQ(p.data_bytes, 0xF820u);
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x933E0000, 7840, 0x20000, p, error));  // IOS58-style end
    EXPECT_EQ(p.new_arena2_lo, 0x90020800u);
    EXPECT_EQ(p.stage_base, 0x933C0000u);
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935DFFE0, 7840, 32, p, error));  // unaligned end: stage rounds down
    EXPECT_EQ(p.stage_base, 0x935DFFC0u);
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000810, 0x935E0000, 7840, 32, p, error));  // unaligned start
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x80000800, 0x935E0000, 7840, 32, p, error));  // MEM1 as MEM2 start
    // The code must clear the floor (loader, apploader image).
    // The code in MEM2: first in the reservation, MEM1 untouched.
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error, true));
    EXPECT_EQ(p.code_base, 0x90000800u);
    EXPECT_EQ(p.data_base, 0x90000800u);
    EXPECT_EQ(p.new_arena1_hi, 0x817E9E60u);
    EXPECT_TRUE(p.data_bytes >= 7840u + 32u);
    EXPECT_EQ(p.new_arena2_hi, 0u);
    // At the top of MEM2: built where it runs, the arena's end lowered.
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error, true,
                                                 true));
    EXPECT_EQ(p.data_bytes, 7840u + 32u);
    EXPECT_EQ(p.data_base, 0x935E0000u - (7840u + 32u));
    EXPECT_EQ(p.code_base, p.data_base);
    EXPECT_EQ(p.stage_base, p.data_base);
    EXPECT_EQ(p.new_arena2_hi, p.data_base);
    EXPECT_EQ(p.new_arena2_lo, 0x90000800u);
    EXPECT_EQ(p.new_arena1_hi, 0x817E9E60u);
    // A game that leaves MEM1 alone can keep its code there and only its
    // data at MEM2's top. No low-memory jumps consume the cheat list.
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error,
                                                 false, true, 0, 0x91100000));
    EXPECT_EQ(p.code_base, 0x817E9E60u - 7840u);
    EXPECT_EQ(p.data_base, 0x935E0000u - 32u);
    EXPECT_EQ(p.new_arena1_hi, p.code_base);
    EXPECT_EQ(p.new_arena2_lo, 0x90000800u);
    EXPECT_EQ(p.new_arena2_hi, p.data_base);
    EXPECT_EQ(p.stage_base, p.data_base);
    EXPECT_EQ(p.veneer_base, 0u);
    EXPECT_TRUE(p.data_base >= 0x91100000u);
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x91100000, 7840, 32, p, error,
                                                  false, true, 0, 0x91100000));
    // The code in MEM2, its veneers at the MEM1 arena's top (Brawl): only
    // their room comes off MEM1, on a 32-byte line.
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error, true,
                                                 false, 240));
    EXPECT_EQ(p.code_base, 0x90000800u);
    EXPECT_EQ(p.veneer_base, 0x817E9E60u - 256u);
    EXPECT_EQ(p.new_arena1_hi, p.veneer_base);
    EXPECT_TRUE(p.data_bytes >= 7840u + 32u);
    EXPECT_EQ(p.new_arena2_hi, 0u);
    // Without veneers there: none.
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error, true));
    EXPECT_EQ(p.veneer_base, 0u);
    // Not for code staying in MEM1, nor at the top of MEM2.
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error,
                                                  false, false, 240));
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error,
                                                  true, true, 240));
    // The veneers must clear the floor too.
    EXPECT_TRUE(riftwii::plan_resident_placement(0x81240100, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error, true,
                                                 false, 256));
    EXPECT_EQ(p.veneer_base, 0x81240000u);
    EXPECT_FALSE(riftwii::plan_resident_placement(0x812400E0, 0x81240000, 0x90000800, 0x935E0000, 7840, 32, p, error,
                                                  true, false, 256));
    EXPECT_TRUE(riftwii::plan_resident_placement(0x81241EA0, 0x81240000, 0x90000800, 0x935E0000, 7840, 0, p, error));
    EXPECT_EQ(p.code_base, 0x81240000u);
    EXPECT_FALSE(riftwii::plan_resident_placement(0x81241E80, 0x81240000, 0x90000800, 0x935E0000, 7840, 0, p, error));
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E70, 0x81240000, 0x90000800, 0x935E0000, 7840, 0, p, error));  // unaligned top
    EXPECT_FALSE(riftwii::plan_resident_placement(0x00000000, 0x81240000, 0x90000800, 0x935E0000, 7840, 0, p, error));  // no arena top
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7841, 0, p, error));  // odd blob
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x80000000, 7840, 32, p, error));  // MEM1 as MEM2 end
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x90800000, 7840, 32, p, error));  // at the floor
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 0x03000000, p, error));  // too big
    EXPECT_FALSE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0x90000800, 0x935E0000, 7840, 0x02000000, p, error));  // data and stage overlap
    EXPECT_TRUE(riftwii::plan_resident_placement(0x817E9E60, 0x81240000, 0, 0x80000000, 7840, 0, p, error));  // no data: MEM2 not looked at
}

// ---- symbol search --------------------------------------------------------

namespace {

// A tiny fake game: words appended with helpers; addresses start at 0x80004000.
struct FakeText {
    Bytes bytes;
    std::uint32_t base = 0x80004000;
    std::uint32_t here() const { return base + static_cast<std::uint32_t>(bytes.size()); }
    void word(std::uint32_t w) {
        bytes.resize(bytes.size() + 4);
        Put32(bytes, bytes.size() - 4, w);
    }
    void li(unsigned reg, std::uint32_t v) { word(0x38000000u | (reg << 21) | (v & 0xFFFF)); }
    void nop() { word(0x60000000); }
    void bl(std::uint32_t target) {
        const std::int32_t d = static_cast<std::int32_t>(target - here());
        word(0x48000001u | (static_cast<std::uint32_t>(d) & 0x03FFFFFCu));
    }
    void prologue() { word(0x9421FFC0); word(0x7C0802A6); word(0x90010044); word(0x4E800020); }
    // stwu / mflr / stw / li r0,<ipc command> / blr: the shape of IOS_Ioctl*Async.
    void ipc_function(std::uint32_t ipc) {
        word(0x9421FFC0);
        word(0x7C0802A6);
        word(0x90010044);
        li(0, ipc);
        word(0x4E800020);
    }
    riftwii::CodeRange range() const { return {base, bytes.data(), bytes.size()}; }
    // An SDK IPC API function as the search sees it: prologue, the block
    // allocated (64, 32), the command stored at its first word, the
    // block handed to `submit` with the callback register (async) or 0
    // (sync); `relaunch` != 0 stores it at 0x28 as the reboot forms do.
    std::uint32_t api_function(std::uint32_t cmd, bool async, std::uint32_t alloc, std::uint32_t submit,
                               std::uint32_t relaunch = 0) {
        const std::uint32_t start = here();
        word(0x9421FFC0);  // stwu r1,-0x40(r1)
        word(0x7C0802A6);  // mflr r0
        word(0x90010044);  // stw r0,0x44(r1)
        word(0x7CBD2B78);  // mr r29,r5 (the callback)
        li(4, 64);
        li(5, 32);
        bl(alloc);
        li(0, cmd);
        word(0x90030000);  // stw r0,0(r3)
        if (relaunch != 0) {
            li(5, relaunch);
            word(0x90A30028);  // stw r5,0x28(r3)
        }
        if (async) {
            word(0x7FA4EB78);  // mr r4,r29
        } else {
            li(4, 0);
        }
        bl(submit);
        word(0x80010044);  // lwz r0,0x44(r1)
        word(0x7C0803A6);  // mtlr r0
        word(0x38210040);  // addi r1,r1,0x40
        word(0x4E800020);  // blr
        return start;
    }
    // The same function from an SDK built without optimization (LEGO Star
    // Wars: The Complete Saga): the arguments spilled to the stack, the
    // command handed to a setup helper as `li r4, N` (it allocates the
    // block and stores the command), a fill helper, then the block to
    // `submit` with the callback register or 0. `with_submit` false is
    // the reboot form of ioctlv, which leaves through another path.
    // `other`, when set, is another function called with the same
    // `li r4, cmd` before the setup helper.
    std::uint32_t unoptimized_function(std::uint32_t cmd, bool async, std::uint32_t setup, std::uint32_t fill,
                                       std::uint32_t submit, bool with_submit = true, std::uint32_t other = 0) {
        const std::uint32_t start = here();
        word(0x9421FFD0);  // stwu r1,-48(r1)
        word(0x7C0802A6);  // mflr r0
        word(0x90010034);  // stw r0,52(r1)
        word(0x90610008);  // stw r3,8(r1)
        word(0x7D3E4B78);  // mr r30,r9 (the callback)
        if (other != 0) {
            li(4, cmd);
            bl(other);
        }
        word(0x80610008);  // lwz r3,8(r1)
        li(4, cmd);
        if (async) {
            word(0x7FC5F378);  // mr r5,r30
        } else {
            li(5, 0);
        }
        word(0x38E10024);  // addi r7,r1,36 (where the block goes)
        bl(setup);
        word(0x80610024);  // lwz r3,36(r1)
        word(0x8081000C);  // lwz r4,12(r1)
        bl(fill);
        if (with_submit) {
            word(0x80610024);  // lwz r3,36(r1)
            if (async) {
                word(0x7FC4F378);  // mr r4,r30
            } else {
                li(4, 0);
            }
            bl(submit);
        }
        word(0x80010034);  // lwz r0,52(r1)
        word(0x7C0803A6);  // mtlr r0
        word(0x38210030);  // addi r1,r1,48
        word(0x4E800020);  // blr
        return start;
    }
};

}  // namespace

static void TestIpcApiSearch() {
    // The helpers, then the API in the SDK's order with a helper without
    // a command between the ioctl and ioctlv pairs, a reboot form of
    // ioctlv, and an unrelated function storing 1 at its argument's first
    // word (not an API function: it uses neither helper).
    FakeText t;
    const std::uint32_t alloc = t.here();
    t.prologue();
    const std::uint32_t submit = t.here();
    t.prologue();
    std::uint32_t async_at[8] = {}, sync_at[8] = {};
    for (std::uint32_t cmd = 1; cmd <= 7; ++cmd) {
        async_at[cmd] = t.api_function(cmd, true, alloc, submit);
        if (cmd == 5) continue;  // the game never calls IOS_Seek: not linked
        sync_at[cmd] = t.api_function(cmd, false, alloc, submit);
        if (cmd == 6) t.prologue();  // the vector helper
    }
    const std::uint32_t reboot = t.api_function(7, false, alloc, submit, 1);
    (void)reboot;
    const std::uint32_t unrelated = t.here();
    t.word(0x9421FFC0);
    t.li(0, 1);
    t.word(0x90030000);
    t.word(0x4E800020);
    (void)unrelated;
    // DI call sites so find_ipc_symbols has something to vote with.
    for (std::uint32_t cmd : {0x71u, 0x70u, 0x8Au, 0x8Du}) {
        t.li(4, cmd);
        t.bl(async_at[6]);
    }
    t.li(4, 0x8B);
    t.li(5, 3);
    t.li(6, 2);
    t.bl(async_at[7]);

    riftwii::IpcSymbols s;
    riftwii::IpcApi api;
    std::string error;
    EXPECT_TRUE(riftwii::find_ipc_symbols({t.range()}, s, error));
    EXPECT_EQ(s.ioctl_async, async_at[6]);
    EXPECT_EQ(s.ioctlv_async, async_at[7]);
    EXPECT_TRUE(riftwii::find_ipc_api({t.range()}, s, api, error));
    for (std::uint32_t cmd = 1; cmd <= 7; ++cmd) {
        EXPECT_EQ(api.async[cmd], async_at[cmd]);
        EXPECT_EQ(api.sync[cmd], sync_at[cmd]);
    }
    EXPECT_EQ(api.sync[5], 0u);
    EXPECT_EQ(api.submit, submit);

    // An unknown IOS_IoctlAsync, or one that is not a prologue.
    riftwii::IpcSymbols bad;
    EXPECT_FALSE(riftwii::find_ipc_api({t.range()}, bad, api, error));
    bad.ioctl_async = async_at[6] + 4;
    EXPECT_FALSE(riftwii::find_ipc_api({t.range()}, bad, api, error));

    // Two asynchronous functions storing the same command: refused.
    FakeText u;
    const std::uint32_t ualloc = u.here();
    u.prologue();
    const std::uint32_t usubmit = u.here();
    u.prologue();
    const std::uint32_t first = u.api_function(6, true, ualloc, usubmit);
    u.api_function(6, true, ualloc, usubmit);
    riftwii::IpcSymbols us;
    us.ioctl_async = first;
    riftwii::IpcApi uapi;
    EXPECT_FALSE(riftwii::find_ipc_api({u.range()}, us, uapi, error));
    EXPECT_TRUE(error.find("two asynchronous") != std::string::npos);

    // The known IOS_IoctlvAsync must agree with the classification.
    riftwii::IpcSymbols disagree = s;
    disagree.ioctlv_async = sync_at[7];
    EXPECT_FALSE(riftwii::find_ipc_api({t.range()}, disagree, api, error));
}

static void TestIpcApiSearchUnoptimized() {
    // An SDK built without optimization (LEGO Star Wars: The Complete
    // Saga, grantendo/wiiu#61): the allocator (no size arguments) behind
    // a setup helper, then the API in the SDK's order with a helper
    // between the pairs, IOS_Seek not linked, and the reboot form of
    // ioctlv, which calls the setup helper with 7 but not submit.
    FakeText t;
    const std::uint32_t alloc = t.here();
    t.prologue();
    const std::uint32_t setup = t.here();
    t.word(0x9421FFD0);  // stwu r1,-48(r1)
    t.word(0x7C0802A6);  // mflr r0
    t.bl(alloc);
    t.word(0x90030000);  // stw r0,0(r3)
    t.word(0x4E800020);  // blr
    const std::uint32_t submit = t.here();
    t.prologue();
    const std::uint32_t fill = t.here();
    t.prologue();
    std::uint32_t async_at[8] = {}, sync_at[8] = {};
    for (std::uint32_t cmd = 1; cmd <= 7; ++cmd) {
        if (cmd == 5) continue;
        async_at[cmd] = t.unoptimized_function(cmd, true, setup, fill, submit);
        sync_at[cmd] = t.unoptimized_function(cmd, false, setup, fill, submit);
        if (cmd == 6) t.prologue();
    }
    t.unoptimized_function(7, false, setup, fill, submit, false);
    for (std::uint32_t cmd : {0x71u, 0x70u, 0x8Au, 0x8Du}) {
        t.li(4, cmd);
        t.bl(async_at[6]);
    }
    t.li(4, 0x8B);
    t.li(5, 3);
    t.li(6, 2);
    t.bl(async_at[7]);

    riftwii::IpcSymbols s;
    riftwii::IpcApi api;
    std::string error;
    EXPECT_TRUE(riftwii::find_ipc_symbols({t.range()}, s, error));
    EXPECT_EQ(s.ioctl_async, async_at[6]);
    EXPECT_EQ(s.ioctlv_async, async_at[7]);
    EXPECT_TRUE(riftwii::find_ipc_api({t.range()}, s, api, error));
    for (std::uint32_t cmd = 1; cmd <= 7; ++cmd) {
        EXPECT_EQ(api.async[cmd], async_at[cmd]);
        EXPECT_EQ(api.sync[cmd], sync_at[cmd]);
    }
    EXPECT_EQ(api.submit, submit);

    // A setup helper only IOS_IoctlAsync calls proves nothing: refused.
    FakeText u;
    const std::uint32_t ualloc = u.here();
    u.prologue();
    const std::uint32_t usetup = u.here();
    u.word(0x9421FFD0);
    u.bl(ualloc);
    u.word(0x4E800020);
    const std::uint32_t usubmit = u.here();
    u.prologue();
    const std::uint32_t ufill = u.here();
    u.prologue();
    riftwii::IpcSymbols us;
    us.ioctl_async = u.unoptimized_function(6, true, usetup, ufill, usubmit);
    riftwii::IpcApi uapi;
    EXPECT_FALSE(riftwii::find_ipc_api({u.range()}, us, uapi, error));

    // r4 changed after its `li` is no longer that command: `li r4, 1`,
    // `ori r4, r4, 2`, then the setup call hands it 3, so neither function
    // below is an IOS_Open; with only r5 and r7 set in between it still is.
    FakeText v;
    const std::uint32_t valloc = v.here();
    v.prologue();
    const std::uint32_t vsetup = v.here();
    v.word(0x9421FFD0);  // stwu r1,-48(r1)
    v.bl(valloc);
    v.word(0x4E800020);  // blr
    const std::uint32_t vsubmit = v.here();
    v.prologue();
    const std::uint32_t vfill = v.here();
    v.prologue();
    const std::uint32_t changed = v.here();
    v.word(0x9421FFD0);  // stwu r1,-48(r1)
    v.li(4, 1);
    v.word(0x60840002);  // ori r4,r4,2
    v.word(0x38E10024);  // addi r7,r1,36
    v.bl(vsetup);
    v.li(4, 0);
    v.bl(vsubmit);
    v.word(0x4E800020);  // blr
    // The same with `lswi r3, r1, 8`, which loads r3 and r4.
    const std::uint32_t loaded = v.here();
    v.word(0x9421FFD0);  // stwu r1,-48(r1)
    v.li(4, 1);
    v.word(0x7C6144AA);  // lswi r3,r1,8
    v.word(0x38E10024);  // addi r7,r1,36
    v.bl(vsetup);
    v.li(4, 0);
    v.bl(vsubmit);
    v.word(0x4E800020);  // blr
    // `lfdux f0, r4, r5` and the paired-single `psq_lux` / `psq_lu` leave
    // an address in r4; a `bctrl` may change r4.
    std::uint32_t clobbered[4] = {};
    const std::uint32_t clobbers[4] = {0x7C042CEEu /* lfdux f0,r4,r5 */, 0x4E800421u /* bctrl */,
                                       0x1004284Cu /* psq_lux f0,r4,r5,0,0 */, 0xE4040000u /* psq_lu f0,0(r4),0,0 */};
    for (int k = 0; k < 4; ++k) {
        clobbered[k] = v.here();
        v.word(0x9421FFD0);  // stwu r1,-48(r1)
        v.li(4, 1);
        v.word(clobbers[k]);
        v.word(0x38E10024);  // addi r7,r1,36
        v.bl(vsetup);
        v.li(4, 0);
        v.bl(vsubmit);
        v.word(0x4E800020);  // blr
    }
    // A branch past the last `li r4`: `li r4, 3; cmpwi r3, 0; beq L;
    // li r4, 1; L: bl setup` hands setup 3 or 1, so no one command.
    const std::uint32_t joined = v.here();
    v.word(0x9421FFD0);  // stwu r1,-48(r1)
    v.li(4, 3);
    v.word(0x2C030000);  // cmpwi r3,0
    v.word(0x41820008);  // beq +8 (to the bl)
    v.li(4, 1);
    v.bl(vsetup);
    v.li(4, 0);
    v.bl(vsubmit);
    v.word(0x4E800020);  // blr
    // Two setup calls with different commands: no one command, so no API
    // function (the allocator path asks the same of its stores).
    const std::uint32_t twice = v.here();
    v.word(0x9421FFD0);  // stwu r1,-48(r1)
    v.li(4, 1);
    v.bl(vsetup);
    v.li(4, 2);
    v.bl(vsetup);
    v.li(4, 0);
    v.bl(vsubmit);
    v.word(0x4E800020);  // blr
    std::uint32_t vasync[8] = {};
    for (std::uint32_t cmd : {2u, 6u, 7u}) vasync[cmd] = v.unoptimized_function(cmd, true, vsetup, vfill, vsubmit);
    riftwii::IpcSymbols vs;
    vs.ioctl_async = vasync[6];
    vs.ioctlv_async = vasync[7];
    riftwii::IpcApi vapi;
    EXPECT_TRUE(riftwii::find_ipc_api({v.range()}, vs, vapi, error));
    EXPECT_EQ(vapi.async[6], vasync[6]);
    EXPECT_EQ(vapi.async[2], vasync[2]);
    EXPECT_EQ(vapi.sync[1], 0u);
    EXPECT_EQ(vapi.sync[2], 0u);
    (void)changed;
    (void)loaded;

    // IOS_IoctlAsync first calls another function with `li r4, 6`, one
    // that no other API function calls (only a function that never
    // submits calls it with 2): the search passes it over and still finds
    // the setup helper after it.
    FakeText w;
    const std::uint32_t walloc = w.here();
    w.prologue();
    const std::uint32_t wsetup = w.here();
    w.word(0x9421FFD0);  // stwu r1,-48(r1)
    w.bl(walloc);
    w.word(0x4E800020);  // blr
    const std::uint32_t wsubmit = w.here();
    w.prologue();
    const std::uint32_t wfill = w.here();
    w.prologue();
    const std::uint32_t wother = w.here();
    w.prologue();
    std::uint32_t wasync[8] = {};
    for (std::uint32_t cmd : {2u, 6u, 7u})
        wasync[cmd] = w.unoptimized_function(cmd, true, wsetup, wfill, wsubmit, true, cmd == 6 ? wother : 0);
    w.unoptimized_function(2, true, wother, wfill, wsubmit, false);
    // An IOS_OpenAsync with a stack local at 0x28(r1), where the reboot
    // forms set relaunch in the block: still an API function.
    const std::uint32_t wopen = w.here();
    w.word(0x9421FFD0);  // stwu r1,-48(r1)
    w.word(0x7C0802A6);  // mflr r0
    w.word(0x90010034);  // stw r0,52(r1)
    w.word(0x7D3E4B78);  // mr r30,r9 (the callback)
    w.word(0x38000001);  // li r0,1
    w.word(0x90010028);  // stw r0,40(r1)
    w.li(4, 1);
    w.word(0x7FC5F378);  // mr r5,r30
    w.word(0x38E10024);  // addi r7,r1,36
    w.bl(wsetup);
    w.word(0x80610024);  // lwz r3,36(r1)
    w.word(0x7FC4F378);  // mr r4,r30
    w.bl(wsubmit);
    w.word(0x80010034);  // lwz r0,52(r1)
    w.word(0x7C0803A6);  // mtlr r0
    w.word(0x38210030);  // addi r1,r1,48
    w.word(0x4E800020);  // blr
    riftwii::IpcSymbols ws;
    ws.ioctl_async = wasync[6];
    riftwii::IpcApi wapi;
    EXPECT_TRUE(riftwii::find_ipc_api({w.range()}, ws, wapi, error));
    EXPECT_EQ(wapi.async[6], wasync[6]);
    EXPECT_EQ(wapi.async[2], wasync[2]);
    EXPECT_EQ(wapi.async[7], wasync[7]);
    EXPECT_EQ(wapi.async[1], wopen);

    // The same other function before the setup helper in both commands 2
    // and 6 (not 7): it passes the helper check as well as the real one,
    // so which is the helper is unclear and the search gives up rather
    // than miss IOS_IoctlvAsync.
    FakeText x;
    const std::uint32_t xalloc = x.here();
    x.prologue();
    const std::uint32_t xsetup = x.here();
    x.word(0x9421FFD0);  // stwu r1,-48(r1)
    x.bl(xalloc);
    x.word(0x4E800020);  // blr
    const std::uint32_t xsubmit = x.here();
    x.prologue();
    const std::uint32_t xfill = x.here();
    x.prologue();
    const std::uint32_t xother = x.here();
    x.prologue();
    std::uint32_t xasync[8] = {};
    for (std::uint32_t cmd : {2u, 6u, 7u})
        xasync[cmd] = x.unoptimized_function(cmd, true, xsetup, xfill, xsubmit, true, cmd == 7 ? 0 : xother);
    riftwii::IpcSymbols xs;
    xs.ioctl_async = xasync[6];
    riftwii::IpcApi xapi;
    EXPECT_FALSE(riftwii::find_ipc_api({x.range()}, xs, xapi, error));
    (void)clobbered;
    (void)twice;
    (void)joined;
}

static void TestReturnToMenuSearch() {
    // The SDK's panic texts: __OSReturnToMenu's at 0x10 (it ends with
    // OSReturnToMenu's bytes, two in), OSReturnToMenu's own at 0x60.
    std::vector<std::uint8_t> data(0x100, 0);
    const char kInner[] = "__OSReturnToMenu(): Falied to boot system menu.\n";
    std::memcpy(&data[0x10], kInner, sizeof(kInner));
    std::memcpy(&data[0x60], riftwii::kOsReturnToMenuText, std::strlen(riftwii::kOsReturnToMenuText) + 1);
    const std::vector<riftwii::CodeRange> strings = {{0x80301000, data.data(), data.size()}};
    const auto words = [](std::initializer_list<std::uint32_t> list) {
        std::vector<std::uint8_t> out;
        for (std::uint32_t w : list) {
            for (int sh = 24; sh >= 0; sh -= 8) out.push_back(static_cast<std::uint8_t>(w >> sh));
        }
        return out;
    };
    const std::uint32_t kPrologue = 0x9421FFE0, kMflr = 0x7C0802A6, kBlr = 0x4E800020;
    // __OSReturnToMenu builds its own text's address (0x80301010), a
    // stray function the address two bytes into it (0x80301012), and
    // OSReturnToMenu its own (0x80301060): only the last counts.
    std::vector<std::uint8_t> code = words({kPrologue, kMflr, 0x3C608030, 0x38631010, kBlr,
                                            kPrologue, kMflr, 0x3C608030, 0x38631012, kBlr,
                                            kPrologue, kMflr, 0x3C608030, 0x38631060, kBlr});
    std::vector<riftwii::CodeRange> text = {{0x80004000, code.data(), code.size()}};
    std::uint32_t found = 0;
    std::string error;
    EXPECT_TRUE(riftwii::find_os_return_to_menu(text, strings, found, error));
    EXPECT_EQ(found, 0x80004028u);
    // Only __OSReturnToMenu's text in the game: refused.
    std::vector<std::uint8_t> inner_only(data.begin(), data.begin() + 0x50);
    const std::vector<riftwii::CodeRange> no_text = {{0x80301000, inner_only.data(), inner_only.size()}};
    EXPECT_FALSE(riftwii::find_os_return_to_menu(text, no_text, found, error));
    EXPECT_EQ(found, 0u);
    // Two functions use OSReturnToMenu's text: refused.
    std::vector<std::uint8_t> twice = words({kPrologue, kMflr, 0x3C608030, 0x38631060, kBlr,
                                             kPrologue, kMflr, 0x3C608030, 0x38631060, kBlr});
    text = {{0x80005000, twice.data(), twice.size()}};
    EXPECT_FALSE(riftwii::find_os_return_to_menu(text, strings, found, error));
    EXPECT_TRUE(error.find("2 functions") != std::string::npos);
}

static void TestSymbolSearch() {
    FakeText t;
    // Functions first: IOS_IoctlAsync at +0, IOS_IoctlvAsync at +0x10, a decoy at +0x20.
    const std::uint32_t ioctl_async = t.here();
    t.ipc_function(6);
    const std::uint32_t ioctlv_async = t.here();
    t.ipc_function(7);
    const std::uint32_t decoy = t.here();
    t.prologue();
    // Call sites: five DI commands to ioctl_async, one 0x71 decoy elsewhere.
    for (std::uint32_t cmd : {0x71u, 0x70u, 0x8Au, 0x8Du, 0xE3u}) {
        t.li(4, cmd);
        t.nop();
        t.li(5, 0x20);
        t.bl(ioctl_async);
    }
    t.li(4, 0x71);
    t.bl(decoy);
    // Open partition through ioctlv_async.
    t.li(4, 0x8B);
    t.li(5, 3);
    t.li(6, 2);
    t.nop();
    t.bl(ioctlv_async);
    // A 0x8B without vector counts must not count.
    t.li(4, 0x8B);
    t.bl(decoy);

    riftwii::IpcSymbols s;
    std::string error;
    EXPECT_TRUE(riftwii::find_ipc_symbols({t.range()}, s, error));
    EXPECT_EQ(s.ioctl_async, ioctl_async);
    EXPECT_EQ(s.ioctl_async_commands, 5u);
    EXPECT_EQ(s.ioctlv_async, ioctlv_async);

    // Too few agreeing commands.
    EXPECT_FALSE(riftwii::find_ipc_symbols({t.range()}, s, error, 6));

    // Without a 0x71 site nothing qualifies.
    FakeText u;
    const std::uint32_t f = u.here();
    u.prologue();
    for (std::uint32_t cmd : {0x70u, 0x8Au, 0x8Du}) {
        u.li(4, cmd);
        u.bl(f);
    }
    EXPECT_FALSE(riftwii::find_ipc_symbols({u.range()}, s, error));

    // A target outside the text (e.g. into data) is rejected.
    FakeText v;
    for (std::uint32_t cmd : {0x71u, 0x70u, 0x8Au}) {
        v.li(4, cmd);
        v.bl(0x80300000);
    }
    EXPECT_FALSE(riftwii::find_ipc_symbols({v.range()}, s, error));

    // A candidate that does not start with stwu is rejected.
    FakeText w;
    const std::uint32_t g = w.here();
    w.nop();
    w.nop();
    for (std::uint32_t cmd : {0x71u, 0x70u, 0x8Au}) {
        w.li(4, cmd);
        w.bl(g);
    }
    EXPECT_FALSE(riftwii::find_ipc_symbols({w.range()}, s, error));

    // A helper called right after the command load by more sites than
    // IOS_IoctlAsync itself (as a flush or lock helper would be) does not
    // win: it has no IPC command number in its body.
    FakeText x;
    const std::uint32_t helper = x.here();
    x.prologue();
    const std::uint32_t real = x.here();
    x.ipc_function(6);
    for (std::uint32_t cmd : {0x71u, 0x70u, 0x8Au, 0x8Du, 0xE3u, 0xE4u}) {
        x.li(4, cmd);
        x.bl(helper);
    }
    for (std::uint32_t cmd : {0x71u, 0x70u, 0x8Au}) {
        x.li(4, cmd);
        x.bl(real);
    }
    EXPECT_TRUE(riftwii::find_ipc_symbols({x.range()}, s, error));
    EXPECT_EQ(s.ioctl_async, real);
    EXPECT_EQ(s.ioctl_async_commands, 3u);

    // The ioctlv vector counts may be loaded before the command.
    FakeText y;
    const std::uint32_t ya = y.here();
    y.ipc_function(6);
    const std::uint32_t yv = y.here();
    y.ipc_function(7);
    for (std::uint32_t cmd : {0x71u, 0x70u, 0x8Au}) {
        y.li(4, cmd);
        y.bl(ya);
    }
    y.li(6, 2);
    y.li(5, 3);
    y.li(4, 0x8B);
    y.bl(yv);
    EXPECT_TRUE(riftwii::find_ipc_symbols({y.range()}, s, error));
    EXPECT_EQ(s.ioctlv_async, yv);

    // Two text ranges: sites in one, function in the other.
    FakeText fn;
    fn.base = 0x80100000;
    const std::uint32_t h = fn.here();
    fn.ipc_function(6);
    FakeText sites;
    for (std::uint32_t cmd : {0x71u, 0x70u, 0xE4u}) {
        sites.li(4, cmd);
        sites.bl(h);
    }
    EXPECT_TRUE(riftwii::find_ipc_symbols({sites.range(), fn.range()}, s, error));
    EXPECT_EQ(s.ioctl_async, h);
    EXPECT_EQ(s.ioctlv_async, 0u);

    // Misaligned range is refused.
    riftwii::CodeRange bad = t.range();
    bad.address = 0x80004002;
    EXPECT_FALSE(riftwii::find_ipc_symbols({bad}, s, error));
}

// ---- resident C code (compiled for the host) ------------------------------

static void TestFsIpcTranslation() {
    const std::uintptr_t args[8] = {0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u,
                                    0x55555555u, 0x66666666u, 0x77777777u, 0x88888888u};
    for (std::uint32_t entry = 0; entry < RT_IPC_ENTRIES; ++entry) {
        const std::uint32_t command = entry % RT_IPC_COMMANDS + 1u;
        const bool async = entry < RT_IPC_COMMANDS;
        rtfs_ipc ipc{};
        EXPECT_TRUE(rt_build_fs_ipc(entry, args, &ipc));
        EXPECT_EQ(ipc.command, command);
        if (command == RTFS_CMD_OPEN) {
            EXPECT_EQ(ipc.args.open.path, 0x11111111u);
            EXPECT_EQ(ipc.args.open.mode, 0x22222222u);
            EXPECT_EQ(ipc.callback, async ? 0x33333333u : 0u);
            EXPECT_EQ(ipc.user_data, async ? 0x44444444u : 0u);
        } else {
            EXPECT_EQ(static_cast<std::uint32_t>(ipc.fd), 0x11111111u);
            if (command == RTFS_CMD_CLOSE) {
                EXPECT_EQ(ipc.callback, async ? 0x22222222u : 0u);
                EXPECT_EQ(ipc.user_data, async ? 0x33333333u : 0u);
            } else if (command == RTFS_CMD_READ || command == RTFS_CMD_WRITE) {
                EXPECT_EQ(ipc.args.readwrite.data, 0x22222222u);
                EXPECT_EQ(ipc.args.readwrite.length, 0x33333333u);
                EXPECT_EQ(ipc.callback, async ? 0x44444444u : 0u);
                EXPECT_EQ(ipc.user_data, async ? 0x55555555u : 0u);
            } else if (command == RTFS_CMD_SEEK) {
                EXPECT_EQ(static_cast<std::uint32_t>(ipc.args.seek.where), 0x22222222u);
                EXPECT_EQ(ipc.args.seek.whence, 0x33333333u);
                EXPECT_EQ(ipc.callback, async ? 0x44444444u : 0u);
                EXPECT_EQ(ipc.user_data, async ? 0x55555555u : 0u);
            } else if (command == RTFS_CMD_IOCTL) {
                EXPECT_EQ(ipc.args.ioctl.request, 0x22222222u);
                EXPECT_EQ(ipc.args.ioctl.in, 0x33333333u);
                EXPECT_EQ(ipc.args.ioctl.in_len, 0x44444444u);
                EXPECT_EQ(ipc.args.ioctl.out, 0x55555555u);
                EXPECT_EQ(ipc.args.ioctl.out_len, 0x66666666u);
                EXPECT_EQ(ipc.callback, async ? 0x77777777u : 0u);
                EXPECT_EQ(ipc.user_data, async ? 0x88888888u : 0u);
            } else {
                EXPECT_EQ(ipc.args.ioctlv.request, 0x22222222u);
                EXPECT_EQ(ipc.args.ioctlv.in_count, 0x33333333u);
                EXPECT_EQ(ipc.args.ioctlv.out_count, 0x44444444u);
                EXPECT_EQ(ipc.args.ioctlv.vectors, 0x55555555u);
                EXPECT_EQ(ipc.callback, async ? 0x66666666u : 0u);
                EXPECT_EQ(ipc.user_data, async ? 0x77777777u : 0u);
            }
        }
    }
    rtfs_ipc bad;
    std::memset(&bad, 0xA5, sizeof(bad));
    EXPECT_FALSE(rt_build_fs_ipc(14, args, &bad));
    for (const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(&bad); p != reinterpret_cast<const std::uint8_t*>(&bad) + sizeof(bad); ++p)
        EXPECT_EQ(*p, 0u);
    std::memset(&bad, 0xA5, sizeof(bad));
    EXPECT_FALSE(rt_build_fs_ipc(0xFFFFFFFFu, args, &bad));
    for (const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(&bad); p != reinterpret_cast<const std::uint8_t*>(&bad) + sizeof(bad); ++p)
        EXPECT_EQ(*p, 0u);
    std::memset(&bad, 0xA5, sizeof(bad));
    EXPECT_FALSE(rt_build_fs_ipc(0, nullptr, &bad));
    for (const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(&bad); p != reinterpret_cast<const std::uint8_t*>(&bad) + sizeof(bad); ++p)
        EXPECT_EQ(*p, 0u);
    EXPECT_FALSE(rt_build_fs_ipc(0, args, nullptr));
}

// ---- synchronous savegame interception (slice 4B2) -------------------------

namespace {

std::uint32_t FsAddr(const void* p) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(p)); }

struct FsCard {
    fatimg::Image image;
    explicit FsCard(std::uint32_t spc = 2, std::uint32_t clusters = 256) : image(512, spc, 0, clusters) {}
    std::uint32_t transfers = 0;
    int transfer(std::uint32_t lba, std::uint32_t count, std::uint32_t buffer, std::uint32_t is_write) {
        ++transfers;
        const std::uint64_t at = std::uint64_t(lba) * 512;
        const std::uint64_t bytes = std::uint64_t(count) * 512;
        if (count == 0 || at + bytes > image.bytes.size()) return -1;
        auto* p = reinterpret_cast<std::uint8_t*>(static_cast<std::uintptr_t>(buffer));
        if (is_write) std::memcpy(image.bytes.data() + at, p, static_cast<std::size_t>(bytes));
        else std::memcpy(p, image.bytes.data() + at, static_cast<std::size_t>(bytes));
        return 0;
    }
};
FsCard* g_fs_card = nullptr;

// The card log as the Wii writes it: big-endian words.
static_assert(sizeof(rt_cardlog) == riftwii::kCardLogBytes, "the card log is one sector");
static_assert(sizeof(rt_cardlog_record) == 32, "card log records are 32 bytes");
static_assert(RT_CARDLOG_MAGIC == riftwii::kCardLogMagic && RT_CARDLOG_VERSION == riftwii::kCardLogVersion &&
                  RT_CARDLOG_RECORDS == riftwii::kCardLogRecords && RT_CARDLOG_NO_WRITE == riftwii::kCardLogNoWrite,
              "rt_hook.h and riftwii/cardlog.hpp agree");
std::vector<std::uint8_t> CardLogBytes(const rt_cardlog& log) {
    std::vector<std::uint8_t> out;
    const auto word = [&](std::uint32_t v) {
        for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(v >> shift));
    };
    word(log.magic); word(log.version); word(log.events); word(log.path);
    word(log.transfers); word(log.failures); word(log.retries); word(log.settle_polls);
    word(log.es_requests); word(log.es_refused); word(log.es_short_reads); word(log.es_card_opens);
    word(log.es_learned);
    word(log.trouble);
    for (int i = 0; i < 2; ++i) word(0);
    for (const rt_cardlog_record& r : log.records) {
        out.push_back(r.kind);
        out.push_back(r.attempt);
        out.push_back(static_cast<std::uint8_t>(r.flags >> 8));
        out.push_back(static_cast<std::uint8_t>(r.flags));
        word(static_cast<std::uint32_t>(r.result)); word(r.sector); word(r.count); word(r.status);
        word(r.time); word(r.since_write); word(r.polls);
    }
    return out;
}
// Something to do once, in the middle of a synchronous card transfer:
// what an IPC callback of the game does while a thread-side request
// holds the engine.
void (*g_on_transfer)() = nullptr;
std::uint32_t g_fail_transfers = 0;  // fail the next N synchronous transfers with an IPC error
std::int32_t FsTransfer(std::uint32_t lba, std::uint32_t count, std::uint32_t buffer, std::uint32_t is_write) {
    if (!g_fs_card) return -1;
    if (g_fail_transfers != 0) {
        --g_fail_transfers;
        return -4;
    }
    if (g_on_transfer) {
        void (*once)() = g_on_transfer;
        g_on_transfer = nullptr;
        once();
    }
    return g_fs_card->transfer(lba, count, buffer, is_write);
}

void FsCopyPath(std::uint8_t* out, const std::string& path) {
    std::memset(out, 0, RTFS_PATH_BYTES);
    std::memcpy(out, path.c_str(), path.size());
}

// A completed import must leave no stage behind: the host reader sees
// hidden entries too, so any live ".rwstage.tmp" (or its RWSTAG alias)
// fails this. Guards the ghost entry once seen on a Dolphin card image,
// where a leftover stage shared its committed file's chain.
void ExpectNoStage(FsCard& card) {
    riftwii::Fat32Volume v;
    std::string err;
    EXPECT_TRUE(riftwii::Fat32Volume::mount(card.image.reader(), v, err));
    std::vector<riftwii::Fat32Entry> es;
    EXPECT_TRUE(v.list("/save", es, err));
    for (const auto& e : es) {
        EXPECT_TRUE(e.name != ".rwstage.tmp");
        EXPECT_TRUE(e.short_name.find("RWSTAG") == std::string::npos);
    }
}

struct CbLog {
    std::uint32_t cb = 0;
    std::int32_t result = 0;
    std::uint32_t ud = 0;
    std::uint32_t calls = 0;
};
CbLog* g_cb_log = nullptr;
void GameCb(std::uint32_t cb, std::int32_t result, std::uint32_t ud) {
    if (!g_cb_log) return;
    g_cb_log->cb = cb;
    g_cb_log->result = result;
    g_cb_log->ud = ud;
    g_cb_log->calls++;
}

// The console's IOS as the savegame path sees it: every request the
// runtime issues (a card transfer, a null round trip) is queued and
// completed later, oldest first, through the FS completion entry, whose
// tail call of the game's callback is recorded as a delivery.
// The fake NAND (below) answers the job's asynchronous requests when the
// fake IOS completes them.
std::int32_t NandOpenSync(const char* path, std::uint32_t mode);
std::int32_t NandCloseSync(std::int32_t fd);
std::int32_t NandReadSync(std::int32_t fd, std::uint32_t buffer, std::uint32_t length);
std::int32_t NandIoctlSync(std::int32_t fd, std::uint32_t request, std::uint32_t in, std::uint32_t in_len, std::uint32_t out,
                           std::uint32_t out_len);
struct FakeIos {
    // 1 transfer, 2 defer, 3 NAND open, 4 NAND close, 5 NAND read, 6 NAND ioctl
    struct Request {
        int kind = 0; void* tag = nullptr; std::uint32_t lba = 0, count = 0, buffer = 0, write = 0;
        std::string path; std::int32_t fd = -1; std::uint32_t a = 0, b = 0, c = 0, d = 0;
    };
    struct Delivery { std::uint32_t cb, ud; std::int32_t result; };
    FsCard* card = nullptr;
    rt_context* ctx = nullptr;
    std::vector<Request> queue;
    std::vector<Delivery> delivered;
    std::uint32_t refuse_issues = 0;   // refuse the next N transfer issues
    std::uint32_t refuse_defers = 0;   // refuse the next N null round trips
    std::uint32_t fail_transfers = 0;  // complete the next N transfers with an IPC error
    std::uint32_t nand_requests = 0;   // NAND requests completed
    bool complete_one() {
        if (queue.empty()) return false;
        const Request r = queue.front();
        queue.erase(queue.begin());
        std::int32_t ios = 0;
        if (r.kind == 1) {
            if (fail_transfers != 0) { --fail_transfers; ios = -4; }
            else ios = card->transfer(r.lba, r.count, r.buffer, r.write);
        } else if (r.kind == 3) { ios = NandOpenSync(r.path.c_str(), r.a); ++nand_requests; }
        else if (r.kind == 4) { ios = NandCloseSync(r.fd); ++nand_requests; }
        else if (r.kind == 5) { ios = NandReadSync(r.fd, r.buffer, r.a); ++nand_requests; }
        else if (r.kind == 6) { ios = NandIoctlSync(r.fd, r.a, r.buffer, r.b, r.c, r.d); ++nand_requests; }
        std::uintptr_t cb = 0xDEADu, ud = 0xDEADu;
        rt_on_fs_complete(ctx, &ios, r.tag, &cb, &ud);
        if (cb != 0) delivered.push_back({static_cast<std::uint32_t>(cb), static_cast<std::uint32_t>(ud), ios});
        return true;
    }
    void drain() { while (complete_one()) {} }
};
FakeIos* g_ios = nullptr;
std::int32_t IosIssue(std::uint32_t lba, std::uint32_t count, std::uint32_t buffer, std::uint32_t write, void* tag) {
    if (!g_ios) return -1;
    if (g_ios->refuse_issues != 0) { --g_ios->refuse_issues; return -1; }
    FakeIos::Request r; r.kind = 1; r.tag = tag; r.lba = lba; r.count = count; r.buffer = buffer; r.write = write;
    g_ios->queue.push_back(r);
    return 0;
}
std::int32_t IosDefer(void* tag) {
    if (!g_ios) return -1;
    if (g_ios->refuse_defers != 0) { --g_ios->refuse_defers; return -1; }
    FakeIos::Request r; r.kind = 2; r.tag = tag;
    g_ios->queue.push_back(r);
    return 0;
}
std::int32_t IosOpenAsync(const char* path, std::uint32_t mode, std::uint32_t, void* tag) {
    if (!g_ios) return -1;
    FakeIos::Request r; r.kind = 3; r.tag = tag; r.path = path; r.a = mode;
    g_ios->queue.push_back(r);
    return 0;
}
std::int32_t IosCloseAsync(std::int32_t fd, std::uint32_t, void* tag) {
    if (!g_ios) return -1;
    FakeIos::Request r; r.kind = 4; r.tag = tag; r.fd = fd;
    g_ios->queue.push_back(r);
    return 0;
}
std::int32_t IosReadAsync(std::int32_t fd, std::uint32_t buffer, std::uint32_t length, std::uint32_t, void* tag) {
    if (!g_ios) return -1;
    FakeIos::Request r; r.kind = 5; r.tag = tag; r.buffer = buffer; r.fd = fd; r.a = length;
    g_ios->queue.push_back(r);
    return 0;
}
std::int32_t IosIoctlAsync(std::int32_t fd, std::uint32_t request, std::uint32_t in, std::uint32_t in_len, std::uint32_t out,
                           std::uint32_t out_len, std::uint32_t, void* tag) {
    if (!g_ios) return -1;
    FakeIos::Request r; r.kind = 6; r.tag = tag; r.buffer = in; r.fd = fd; r.a = request; r.b = in_len; r.c = out; r.d = out_len;
    g_ios->queue.push_back(r);
    return 0;
}
void IosWait(rt_context*) {
    if (g_ios) g_ios->complete_one();
}
std::int32_t IosOpenSync(const char* path, std::uint32_t mode) {
    return std::string(path) == "/dev/fs" && mode == 0 ? 9 : -6;
}
std::int32_t FsCloseOk(std::int32_t fd) {
    return fd == 9 ? 0 : -4;
}

// Game memory below 4 GiB for one FS test: the state block first, then
// scratch buffers. Every pointer the engine touches must live down here:
// it addresses memory through 32-bit fields, so a stack buffer would
// truncate.
struct FsMemory {
    rt_fs_state* st = nullptr;
    std::uint8_t* path = nullptr;
    std::uint8_t* data = nullptr;
    std::uint32_t* out = nullptr;
    rtfs_attr_block* attr = nullptr;
    std::uint8_t* guard = nullptr;
    bool ok = false;
    explicit FsMemory(bool savegame = true, bool clone = false) {
        const std::size_t state_bytes = rt_fs_state_bytes(savegame, clone);
        std::uint8_t* low = LowBuffer(state_bytes + 32 + 0x8000);
        if (!low) return;
        guard = low + state_bytes;
        std::memset(guard, 0xA5, 32);
        std::uint8_t* p = guard + 32;
        st = reinterpret_cast<rt_fs_state*>(low);
        std::memset(st, 0, state_bytes);
        path = p;
        data = p + 0x1000;
        out = reinterpret_cast<std::uint32_t*>(p + 0x2000);
        attr = reinterpret_cast<rtfs_attr_block*>(p + 0x3000);
        std::memset(p, 0, 0x4000);
        ok = true;
    }
    ~FsMemory() {
        if (!ok) return;
        for (std::size_t i = 0; i < 32; ++i) EXPECT_EQ(guard[i], std::uint8_t(0xA5));
    }
};

// The rtfs test fixture's card: the save directory at cluster 3 holding
// SAVE.BIN, two clusters of known bytes.
// `marker`: the loader's hidden clone marker "riftwii.cln" is in the folder.
void FsFillCard(FsCard& card, fatimg::Bytes& content, rtfat_volume& volume, std::uint8_t seed, bool marker = false) {
    const std::uint32_t kClusterBytes = card.image.cluster_bytes();
    content.assign(kClusterBytes + 37, 0);
    for (std::size_t i = 0; i < content.size(); ++i) content[i] = static_cast<std::uint8_t>(i * seed + 3);
    card.image.write_data({10, 11}, content);
    fatimg::Bytes dir;
    fatimg::Bytes save = fatimg::short_entry("SAVE    BIN", 0x20, 10, static_cast<std::uint32_t>(content.size()), 0x18);
    dir.insert(dir.end(), save.begin(), save.end());
    if (marker) {
        fatimg::Bytes m = fatimg::short_entry("RIFTWII CLN", 0x22, 0, 0);
        dir.insert(dir.end(), m.begin(), m.end());
    }
    EXPECT_TRUE(card.image.write_dir({3}, dir));
    // Link the save folder into the root as SAVE so the independent
    // host reader can cross-check the card image (the engine addresses
    // dir_cluster directly and never looks at the root).
    fatimg::Bytes root = fatimg::short_entry("SAVE       ", 0x10, 3, 0);
    EXPECT_TRUE(card.image.write_dir({2}, root));
    volume = rtfat_volume{};
    volume.sectors_per_cluster = card.image.spc;
    volume.fat_lba = card.image.reserved;
    volume.fat_count = card.image.fats;
    volume.fat_sectors = card.image.fat_sectors;
    volume.data_lba = static_cast<std::uint32_t>(card.image.data_start_sector());
    volume.cluster_count = card.image.clusters;
    volume.dir_cluster = 3;
    volume.alloc_hint = 13;
}

}  // namespace

static void TestFsSyncIntercept() {
    FsMemory mem;
    if (!mem.ok) {
        std::cerr << "note: no 32-bit addressable buffer on this host, skipping the FS intercept drive" << std::endl;
        g_skipped = true;
        return;
    }
    FsCard card;
    fatimg::Bytes content;
    rtfat_volume volume;
    FsFillCard(card, content, volume, 7);
    rt_fs_state* st = mem.st;
    std::uint8_t* path = mem.path;
    std::uint8_t* data = mem.data;
    std::uint32_t* out = mem.out;
    const std::string prefix = "/title/00010000/524d4345/data";
    EXPECT_EQ(rtfs_init(&st->fs, &volume, prefix.c_str(), -1), RTFAT_OK);

    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.flags = RT_FLAG_FS;
    ctx.fs_state = FsAddr(st);
    g_fs_card = &card;
    rt_host_fs_transfer = FsTransfer;

    std::uintptr_t args[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::uint32_t result = 0xDEADu;
    const std::uint32_t hijacked0 = ctx.fs_hijacked;

    // Open the save file: hijacked with a fake fd, and the lookup needed
    // card transfers (the NEEDS_IO drive ran, not just an immediate answer).
    FsCopyPath(path, prefix + "/save.bin");
    const std::uint32_t transfers0 = card.transfers;
    args[0] = FsAddr(path); args[1] = 3;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_TRUE(static_cast<std::int32_t>(result) >= static_cast<std::int32_t>(RTFS_FD_BASE));
    EXPECT_TRUE(card.transfers > transfers0);
    EXPECT_EQ(ctx.fs_hijacked, hijacked0 + 1u);
    const std::uint32_t fd = result;

    // Read it back through the dispatcher: bytes match the card image.
    std::memset(data, 0xEE, 512);
    args[0] = fd; args[1] = FsAddr(data); args[2] = 64;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
    EXPECT_EQ(result, 64u);
    EXPECT_TRUE(std::memcmp(data, content.data(), 64) == 0);

    // The read left the position at 64, so seek home, overwrite through the
    // dispatcher, seek home again, read back: the write stuck.
    args[0] = fd; args[1] = 0; args[2] = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
    EXPECT_EQ(result, 0u);
    for (int i = 0; i < 16; ++i) data[i] = static_cast<std::uint8_t>(0xC0 + i);
    args[0] = fd; args[1] = FsAddr(data); args[2] = 16;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(4), args, &result), 1);
    EXPECT_EQ(result, 16u);
    args[0] = fd; args[1] = 0; args[2] = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
    EXPECT_EQ(result, 0u);
    std::memset(data, 0, 16);
    args[0] = fd; args[1] = FsAddr(data); args[2] = 16;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
    EXPECT_EQ(result, 16u);
    for (int i = 0; i < 16; ++i) EXPECT_EQ(data[i], static_cast<std::uint8_t>(0xC0 + i));

    // File stats through the fake-fd ioctl: size and position.
    args[0] = fd; args[1] = 0x0B; args[2] = 0; args[3] = 0; args[4] = FsAddr(out); args[5] = 8;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(out[0], static_cast<std::uint32_t>(content.size()));
    EXPECT_EQ(out[1], 16u);

    // Close, then read-after-close fails from the dispatcher, not the card.
    args[0] = fd;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
    EXPECT_EQ(result, 0u);
    args[0] = fd; args[1] = FsAddr(data); args[2] = 16;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
    EXPECT_TRUE(static_cast<std::int32_t>(result) < 0);

    // Missing file: hijacked NOT_FOUND, never replayed.
    FsCopyPath(path, prefix + "/gone.bin");
    args[0] = FsAddr(path); args[1] = 3;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_ENOENT);

    // Outside the prefix: replayed untouched.
    FsCopyPath(path, "/title/00010000/524d4541/data/save.bin");
    args[0] = FsAddr(path); args[1] = 3;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    FsCopyPath(path, "/dev/fs");
    args[0] = FsAddr(path); args[1] = 3;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);

    // An ISFS ioctl on a real fd with the fs fd unknown: a short buffer is
    // not ours (replayed); a CreateFile block naming a file in the folder
    // is, and runs against the card.
    args[0] = 5; args[1] = 0x09; args[2] = FsAddr(path); args[3] = 64; args[4] = 0; args[5] = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 0);
    rtfs_attr_block* attr = mem.attr;
    std::memset(attr, 0, sizeof(*attr));
    FsCopyPath(reinterpret_cast<std::uint8_t*>(attr->filepath), prefix + "/made.bin");
    attr->ownerperm = 3;
    args[0] = 5; args[1] = 0x09; args[2] = FsAddr(attr); args[3] = sizeof(*attr); args[4] = 0; args[5] = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EEXIST);

    // Async forms are taken over too (TestFsAsyncIntercept): a bad mode
    // completes immediately, but with no round-trip fake in this test the
    // deferred delivery cannot issue, so the engine fails closed with
    // -114 and no callback; callbacks are never inline.
    FsCopyPath(path, prefix + "/save.bin");
    args[0] = FsAddr(path); args[1] = 0; args[2] = 0x80001000; args[3] = 0x80002000;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EIO);
    EXPECT_EQ(st->inline_deliveries, 0u);
    EXPECT_EQ(st->dead, 1u);
    EXPECT_EQ(st->fs.busy, 0u);
    st->dead = 0;

    // Flag off: replay. No state block: replay.
    ctx.flags = 0;
    args[0] = FsAddr(path); args[1] = 3;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    ctx.flags = RT_FLAG_FS;
    ctx.fs_state = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    ctx.fs_state = FsAddr(st);

    // An engine that never comes free (nothing drives it here): the sync
    // arrival waits its bound, then answers -114; the engine untouched.
    st->fs.busy = 1;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EIO);
    EXPECT_EQ(st->waits, 1u);
    EXPECT_EQ(st->wait_timeouts, 1u);
    EXPECT_EQ(st->fs.busy, 1u);
    st->fs.busy = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_TRUE(static_cast<std::int32_t>(result) >= static_cast<std::int32_t>(RTFS_FD_BASE));
    args[0] = result;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);

    // The game's synchronous open of /dev/fs: done through the original
    // (call-through), the fd learned; without the original it replays.
    FsCopyPath(path, "/dev/fs");
    args[0] = FsAddr(path); args[1] = 0;
    st->open_sync = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    EXPECT_EQ(st->fs.fs_fd, -1);
    st->open_sync = 0x80100000u;
    rt_host_fs_open_sync = IosOpenSync;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(result, 9u);
    EXPECT_EQ(st->fs.fs_fd, 9);
    EXPECT_EQ(st->fs_fd_learned, 1u);
    args[1] = 1;  // a mode the stand-in refuses: the failure is the game's, nothing learned anew
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), -6);
    EXPECT_EQ(st->fs.fs_fd, 9);
    // A sync close of the learned fd calls its original explicitly and
    // forgets it; without the original it replays, learning nothing new.
    st->close_sync = 0x80100001u;
    rt_host_fs_close_sync = FsCloseOk;
    args[0] = 9;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->fs.fs_fd, -1);
    st->close_sync = 0;
    rt_host_fs_close_sync = nullptr;
    rt_host_fs_open_sync = nullptr;

    // A dead engine answers -114 without waiting or touching the card.
    st->dead = 1;
    const std::uint32_t transfers_dead = card.transfers;
    FsCopyPath(path, prefix + "/save.bin");
    args[0] = FsAddr(path); args[1] = 3;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EIO);
    EXPECT_EQ(card.transfers, transfers_dead);
    EXPECT_EQ(st->waits, 1u);
    st->dead = 0;

    // A transfer the card refuses every time: the request fails with -114
    // once its tries are spent, the engine is released, and the next
    // request runs.
    rt_host_fs_transfer = nullptr;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EIO);
    EXPECT_EQ(st->fs.busy, 0u);
    EXPECT_EQ(st->dead, 0u);
    EXPECT_EQ(st->failures, RT_SD_TRANSFER_TRIES);
    EXPECT_EQ(st->io_retries, RT_SD_TRANSFER_TRIES - 1u);
    rt_host_fs_transfer = FsTransfer;

    // One that fails and then goes through: the game never sees the failure.
    g_fail_transfers = RT_SD_TRANSFER_TRIES - 1u;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_TRUE(static_cast<std::int32_t>(result) >= static_cast<std::int32_t>(RTFS_FD_BASE));
    EXPECT_EQ(g_fail_transfers, 0u);
    EXPECT_EQ(st->failures, 2u * RT_SD_TRANSFER_TRIES - 1u);
    args[0] = result;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
    FsCopyPath(path, prefix + "/save.bin");
    args[0] = FsAddr(path); args[1] = 3;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_TRUE(static_cast<std::int32_t>(result) >= static_cast<std::int32_t>(RTFS_FD_BASE));
    args[0] = result;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);

    rt_host_fs_transfer = nullptr;
    g_fs_card = nullptr;
}

// ---- asynchronous savegame interception (slice 4B3) ------------------------

static void TestFsFileOnlyAllocation() {
    EXPECT_EQ(rt_fs_state_bytes(0, 0), rt_fs_state_bytes(0, 1));
    EXPECT_EQ(rt_fs_state_bytes(1, 1) - rt_fs_state_bytes(1, 0), RT_FS_CLONE_MAX * RTFAT_SLOT_BYTES);
    EXPECT_EQ(rt_fs_state_bytes(1, 0) - rt_fs_state_bytes(0, 0), RT_FS_IMPORT_BYTES + 4u * RTFS_PATH_BYTES);
    FsMemory mem(false, false);
    if (!mem.ok) {
        g_skipped = true;
        return;
    }
    FsCard card;
    fatimg::Bytes content;
    rtfat_volume volume;
    FsFillCard(card, content, volume, 7);
    volume.root_cluster = 2;
    EXPECT_EQ(rtfs_init(&mem.st->fs, &volume, "", -1), RTFAT_OK);
    EXPECT_EQ(rtfs_enable_file_device(&mem.st->fs), RTFAT_OK);
    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.flags = RT_FLAG_FS;
    ctx.fs_state = FsAddr(mem.st);
    g_fs_card = &card;
    rt_host_fs_transfer = FsTransfer;
    FsCopyPath(mem.path, "file/save/save.bin");
    std::uintptr_t args[8] = {FsAddr(mem.path), 0};
    std::uint32_t result = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    const std::uint32_t fd = result;
    EXPECT_TRUE(fd >= RTFS_FD_BASE);
    args[0] = fd;
    args[1] = FsAddr(mem.data);
    args[2] = 64;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
    EXPECT_EQ(result, 64u);
    EXPECT_TRUE(std::memcmp(mem.data, content.data(), 64) == 0);
    args[0] = fd;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
    EXPECT_EQ(result, 0u);
    rt_host_fs_transfer = nullptr;
    g_fs_card = nullptr;
}

static void TestFsAsyncIntercept() {
    FsMemory mem;
    if (!mem.ok) {
        std::cerr << "note: no 32-bit addressable buffer on this host, skipping the async FS drive" << std::endl;
        g_skipped = true;
        return;
    }
    FsCard card;
    fatimg::Bytes content;
    rtfat_volume volume;
    FsFillCard(card, content, volume, 5);
    rt_fs_state* st = mem.st;
    std::uint8_t* path = mem.path;
    std::uint8_t* data = mem.data;
    st->complete_fs = 0x935D0200;
    const std::string prefix = "/title/00010000/524d4345/data";
    EXPECT_EQ(rtfs_init(&st->fs, &volume, prefix.c_str(), -1), RTFAT_OK);

    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.flags = RT_FLAG_FS;
    ctx.fs_state = FsAddr(st);
    FakeIos ios;
    ios.card = &card;
    ios.ctx = &ctx;
    g_ios = &ios;
    g_fs_card = &card;
    rt_host_fs_transfer = FsTransfer;
    rt_host_fs_issue = IosIssue;
    rt_host_fs_defer = IosDefer;
    rt_host_fs_wait = IosWait;
    rt_host_fs_open_async = IosOpenAsync;
    rt_host_fs_close_async = IosCloseAsync;
    st->open_async = 0x80100000u;
    st->close_async = 0x80100001u;
    CbLog log;
    g_cb_log = &log;
    rt_host_game_callback = GameCb;

    std::uintptr_t args[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::uint32_t result = 0xDEADu;
    std::int32_t ipc_result = 0;
    std::uintptr_t cb = 0xDEADu, ud = 0xDEADu;

    // Async open: accepted (0), a card transfer issued, nothing delivered
    // until IOS completes it; the game's callback then gets the fd.
    FsCopyPath(path, prefix + "/save.bin");
    args[0] = FsAddr(path); args[1] = 3; args[2] = 0x80001000; args[3] = 0x80002000;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(args[2], 0x80001000u);  // the game's registers are not touched: the call is answered, not replayed
    EXPECT_EQ(ios.queue.size(), std::size_t(1));
    EXPECT_EQ(ios.queue[0].kind, 1);
    EXPECT_EQ(ios.queue[0].tag, static_cast<void*>(&st->pend));
    EXPECT_EQ(st->pend.in_use, 1u);
    EXPECT_TRUE(ios.delivered.empty());
    EXPECT_EQ(log.calls, 0u);
    // Classification overlaps an outstanding sector read. It has no
    // sector storage of its own and must not disturb the request or DMA.
    const rtfs_request request_before = st->req;
    std::uint8_t sectors_before[2 * RTFAT_SECTOR_BYTES];
    std::memcpy(sectors_before, st->fat_sector, RTFAT_SECTOR_BYTES);
    std::memcpy(sectors_before + RTFAT_SECTOR_BYTES, st->sector, RTFAT_SECTOR_BYTES);
    rtfs_ipc probe_open{};
    probe_open.command = RTFS_CMD_OPEN;
    probe_open.args.open.path = FsAddr(path);
    probe_open.args.open.mode = 1;
    rtfs_probe(&st->fs, &st->probe, &probe_open);
    EXPECT_EQ(st->probe.classification, RTFS_NEEDS_IO);
    EXPECT_TRUE(st->probe.fat.fat_sector == nullptr);
    EXPECT_TRUE(st->probe.fat.sector == nullptr);
    EXPECT_TRUE(std::memcmp(&request_before, &st->req, sizeof(st->req)) == 0);
    EXPECT_TRUE(std::memcmp(sectors_before, st->fat_sector, RTFAT_SECTOR_BYTES) == 0);
    EXPECT_TRUE(std::memcmp(sectors_before + RTFAT_SECTOR_BYTES, st->sector, RTFAT_SECTOR_BYTES) == 0);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001000u);
    EXPECT_EQ(ios.delivered[0].ud, 0x80002000u);
    EXPECT_TRUE(ios.delivered[0].result >= static_cast<std::int32_t>(RTFS_FD_BASE));
    EXPECT_EQ(st->pend.in_use, 0u);
    EXPECT_EQ(st->fs.busy, 0u);
    EXPECT_TRUE(st->transfers >= 1u);
    const std::uint32_t fd = static_cast<std::uint32_t>(ios.delivered[0].result);
    ios.delivered.clear();

    // Async read: bytes land from the card, the count delivered.
    std::memset(data, 0xEE, 512);
    args[0] = fd; args[1] = FsAddr(data); args[2] = 64; args[3] = 0x80001001; args[4] = 0x80002001;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(3), args, &result), 1);
    EXPECT_EQ(result, 0u);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].result, 64);
    EXPECT_EQ(ios.delivered[0].cb, 0x80001001u);
    EXPECT_TRUE(std::memcmp(data, content.data(), 64) == 0);
    ios.delivered.clear();

    // Async seek completes without I/O: the result rides a null round trip
    // and reaches the callback only when IOS completes that, never inline.
    args[0] = fd; args[1] = 0; args[2] = 0; args[3] = 0x80001002; args[4] = 0x80002002;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(5), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(log.calls, 0u);
    EXPECT_EQ(ios.queue.size(), std::size_t(1));
    EXPECT_EQ(ios.queue[0].kind, 2);
    EXPECT_TRUE(ios.delivered.empty());
    EXPECT_EQ(st->deferred, 1u);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001002u);
    EXPECT_EQ(ios.delivered[0].ud, 0x80002002u);
    EXPECT_EQ(ios.delivered[0].result, 0);
    ios.delivered.clear();

    // Async write, seek home, async read-back.
    for (int i = 0; i < 16; ++i) data[i] = static_cast<std::uint8_t>(0x70 + i);
    args[0] = fd; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x80001003; args[4] = 0x80002003;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(4), args, &result), 1);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].result, 16);
    EXPECT_EQ(ios.delivered[0].cb, 0x80001003u);
    ios.delivered.clear();
    args[0] = fd; args[1] = 0; args[2] = 0; args[3] = 0x80001004; args[4] = 0x80002004;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(5), args, &result), 1);
    ios.drain();
    std::memset(data, 0, 16);
    args[0] = fd; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x80001005; args[4] = 0x80002005;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(3), args, &result), 1);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(2));
    EXPECT_EQ(ios.delivered[1].result, 16);
    for (int i = 0; i < 16; ++i) EXPECT_EQ(data[i], static_cast<std::uint8_t>(0x70 + i));
    ios.delivered.clear();

    // Async close: deferred as well.
    args[0] = fd; args[1] = 0x80001006; args[2] = 0x80002006;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(2), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_TRUE(ios.delivered.empty());
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001006u);
    EXPECT_EQ(ios.delivered[0].result, 0);
    ios.delivered.clear();

    // Async open of a missing file needs the lookup: -106 at completion,
    // never a replay to NAND.
    FsCopyPath(path, prefix + "/gone.bin");
    args[0] = FsAddr(path); args[1] = 3; args[2] = 0x80001007; args[3] = 0x80002007;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(result, 0u);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].result, RTFAT_ENOENT);
    EXPECT_EQ(ios.delivered[0].cb, 0x80001007u);
    ios.delivered.clear();

    // A null game callback: answered (0), nothing to deliver, no round trip.
    const std::uint32_t deferred0 = st->deferred;
    args[0] = FsAddr(path); args[1] = 0; args[2] = 0; args[3] = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_TRUE(ios.queue.empty());
    EXPECT_EQ(st->deferred, deferred0);
    EXPECT_EQ(log.calls, 0u);

    // Device opens call the game's original explicitly under observation:
    // accepted at the call with registers untouched, the queued NAND open
    // completes through our entry, which learns the fd and delivers.
    FsCopyPath(path, "/dev/fs");
    args[0] = FsAddr(path); args[1] = 0; args[2] = 0x80001008; args[3] = 0x80002008;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(args[2], 0x80001008u);
    EXPECT_EQ(args[3], 0x80002008u);
    EXPECT_EQ(ios.queue.size(), std::size_t(1));
    EXPECT_EQ(ios.queue[0].kind, 3);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].result, 9);
    EXPECT_EQ(ios.delivered[0].cb, 0x80001008u);
    EXPECT_EQ(ios.delivered[0].ud, 0x80002008u);
    EXPECT_EQ(st->fs.fs_fd, 9);
    EXPECT_EQ(st->fs_fd_learned, 1u);
    ios.delivered.clear();
    // Two device opens held uncompleted take both snoop slots; a third
    // finds them taken and replays unobserved, its callback pair
    // untouched. Each completion then delivers to its own game callback.
    args[0] = FsAddr(path); args[1] = 0; args[2] = 0x80001020; args[3] = 0x80002020;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(result, 0u);
    args[0] = FsAddr(path); args[1] = 0; args[2] = 0x80001021; args[3] = 0x80002021;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(ios.queue.size(), std::size_t(2));
    EXPECT_TRUE(ios.queue[0].tag != ios.queue[1].tag);
    args[0] = FsAddr(path); args[1] = 0; args[2] = 0x80001022; args[3] = 0x80002022;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 0);
    EXPECT_EQ(args[2], 0x80001022u);
    EXPECT_EQ(args[3], 0x80002022u);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(2));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001020u);
    EXPECT_EQ(ios.delivered[1].cb, 0x80001021u);
    EXPECT_EQ(st->fs.fs_fd, 9);
    ios.delivered.clear();
    // An ISFS ioctl on the learned fd is ours: full takeover cycle.
    FsCopyPath(path, prefix + "/save.bin");
    args[0] = 9; args[1] = 0x06; args[2] = FsAddr(path); args[3] = 64;
    args[4] = FsAddr(mem.attr); args[5] = static_cast<std::uint32_t>(sizeof(rtfs_attr_block));
    args[6] = 0x8000100D; args[7] = 0x8000200D;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
    EXPECT_EQ(result, 0u);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].result, 0);
    EXPECT_EQ(ios.delivered[0].cb, 0x8000100Du);
    EXPECT_EQ(mem.attr->ownerperm, RTFS_META_OWNER_PERM);
    ios.delivered.clear();
    // With the fd learned, the same ioctl on another real fd replays; the
    // device close calls its original explicitly, and once forgotten the
    // same ioctl is ours again by path.
    args[0] = 5; args[1] = 0x06; args[2] = FsAddr(path); args[3] = 64;
    args[4] = FsAddr(mem.attr); args[5] = static_cast<std::uint32_t>(sizeof(rtfs_attr_block));
    args[6] = 0x8000100E; args[7] = 0x8000200E;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 0);
    args[0] = 9; args[1] = 0x80001009; args[2] = 0x80002009;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(2), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(ios.queue.size(), std::size_t(1));
    EXPECT_EQ(ios.queue[0].kind, 4);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001009u);
    EXPECT_EQ(st->fs.fs_fd, -1);
    ios.delivered.clear();
    args[0] = 5; args[1] = 0x06; args[2] = FsAddr(path); args[3] = 64;
    args[4] = FsAddr(mem.attr); args[5] = static_cast<std::uint32_t>(sizeof(rtfs_attr_block));
    args[6] = 0x8000100F; args[7] = 0x8000200F;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].cb, 0x8000100Fu);
    ios.delivered.clear();

    // Arrivals behind a busy engine queue, and start by themselves from the
    // completion that frees it; deliveries keep the order of arrival.
    FsCopyPath(path, prefix + "/save.bin");
    args[0] = FsAddr(path); args[1] = 3; args[2] = 0x80001010; args[3] = 0x80002010;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(st->fs.busy, 1u);
    args[2] = 0x80001011; args[3] = 0x80002011;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->queued, 1u);
    EXPECT_EQ(st->queue_count, 1u);
    // The way back reads the engine as in use (CodeRabbit on #314): a save
    // write queued here has no stamp of its own until it starts.
    EXPECT_EQ(rtleave_resident(st->wrote, 0, st->queue_count), RTLEAVE_RESIDENT_WITH_IOS);
    EXPECT_EQ(ios.queue.size(), std::size_t(1));  // only the first one's transfer is in flight
    ios.drain();
    EXPECT_EQ(st->queue_count, 0u);
    EXPECT_EQ(rtleave_resident(st->wrote, st->fs.busy, st->queue_count), static_cast<int>(st->wrote));
    EXPECT_EQ(ios.delivered.size(), std::size_t(2));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001010u);
    EXPECT_EQ(ios.delivered[1].cb, 0x80001011u);
    EXPECT_TRUE(ios.delivered[0].result >= static_cast<std::int32_t>(RTFS_FD_BASE));
    EXPECT_TRUE(ios.delivered[1].result >= static_cast<std::int32_t>(RTFS_FD_BASE));
    EXPECT_TRUE(ios.delivered[0].result != ios.delivered[1].result);
    const std::uint32_t fd_a = static_cast<std::uint32_t>(ios.delivered[0].result);
    const std::uint32_t fd_b = static_cast<std::uint32_t>(ios.delivered[1].result);
    ios.delivered.clear();
    // A queued request that completes without I/O is deferred like any other.
    args[0] = fd_a; args[1] = FsAddr(data); args[2] = 8; args[3] = 0x80001012; args[4] = 0x80002012;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(3), args, &result), 1);
    args[0] = fd_b; args[1] = 3; args[2] = 0; args[3] = 0x80001013; args[4] = 0x80002013;  // seek, queued
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(5), args, &result), 1);
    EXPECT_EQ(st->queue_count, 1u);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(2));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001012u);
    EXPECT_EQ(ios.delivered[0].result, 8);
    EXPECT_EQ(ios.delivered[1].cb, 0x80001013u);
    EXPECT_EQ(ios.delivered[1].result, 3);
    ios.delivered.clear();
    // The queue is RT_FS_QUEUE deep; one more is refused at the call, with
    // no callback to follow.
    args[0] = fd_a; args[1] = FsAddr(data); args[2] = 8; args[3] = 0x80001014; args[4] = 0x80002014;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(3), args, &result), 1);
    for (std::uint32_t i = 0; i < RT_FS_QUEUE; ++i) {
        args[3] = 0x80001020 + i; args[4] = 0x80002020 + i;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(3), args, &result), 1);
        EXPECT_EQ(result, 0u);
    }
    EXPECT_EQ(st->queue_count, RT_FS_QUEUE);
    args[3] = 0x80001030; args[4] = 0x80002030;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(3), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EACCESS);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1 + RT_FS_QUEUE));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001014u);
    EXPECT_EQ(ios.delivered[RT_FS_QUEUE].cb, 0x80001020u + RT_FS_QUEUE - 1);
    for (const FakeIos::Delivery& d : ios.delivered) EXPECT_EQ(d.result, 8);
    ios.delivered.clear();

    // A synchronous arrival while an async request is in flight waits for
    // the engine (the IPC interrupt drives the request ahead) and then
    // runs; both are answered, the async one first.
    for (int i = 0; i < 16; ++i) data[i] = static_cast<std::uint8_t>(0xA0 + i);
    args[0] = fd_a; args[1] = 0; args[2] = 0; args[3] = 0; args[4] = 0;  // sync seek home
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
    args[0] = fd_a; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x80001040; args[4] = 0x80002040;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(4), args, &result), 1);  // async write, in flight
    EXPECT_EQ(st->fs.busy, 1u);
    args[0] = fd_a; args[1] = 0; args[2] = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);  // sync seek home: waits
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->waits, 1u);
    EXPECT_EQ(st->wait_timeouts, 0u);
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001040u);
    EXPECT_EQ(ios.delivered[0].result, 16);
    ios.delivered.clear();
    std::memset(data + 256, 0, 16);
    args[0] = fd_a; args[1] = FsAddr(data + 256); args[2] = 16;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);  // sync read sees the async write
    EXPECT_EQ(result, 16u);
    for (int i = 0; i < 16; ++i) EXPECT_EQ(data[256 + i], static_cast<std::uint8_t>(0xA0 + i));

    // /dev/sdio/slot0 takes one command at a time: a savegame transfer
    // waits in null round trips while a read of the card is in flight
    // (mod reads hold back meanwhile), and goes out once it is over.
    {
        st->card_rca = 7;  // the raw slot0 path, where the engine waits for the card
        ctx.pending[0].pad_request[1] = 1;  // a mod read in flight
        const std::uint32_t waits0 = st->card_waits;
        for (int i = 0; i < 16; ++i) data[i] = static_cast<std::uint8_t>(0xC0 + i);
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        st->wrote = 0;  // no save write yet, for the way back's quiet check below
        args[0] = fd_a; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x80001046; args[4] = 0x80002046;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(4), args, &result), 1);
        EXPECT_EQ(ios.queue.size(), std::size_t(1));
        EXPECT_EQ(ios.queue[0].kind, 2);  // a wait, not the transfer
        EXPECT_EQ(st->card_wanted, 1u);
        EXPECT_EQ(st->card_busy, 0u);
        EXPECT_EQ(st->wrote, 0u);  // still waiting: nothing has gone out
        // But the engine holds it, so the way back waits (CodeRabbit on #314).
        EXPECT_EQ(st->fs.busy, 1u);
        EXPECT_EQ(rtleave_resident(st->wrote, st->fs.busy, st->queue_count), RTLEAVE_RESIDENT_WITH_IOS);
        ios.complete_one();  // still reading: another wait
        EXPECT_EQ(ios.queue.size(), std::size_t(1));
        EXPECT_EQ(ios.queue[0].kind, 2);
        ctx.pending[0].pad_request[1] = 0;  // the read is over
        ios.complete_one();
        EXPECT_EQ(ios.queue.size(), std::size_t(1));
        EXPECT_EQ(ios.queue[0].kind, 1);  // now the transfer
        EXPECT_EQ(st->card_wanted, 0u);
        EXPECT_EQ(st->card_busy, 1u);  // mod reads wait for it
        // 16 bytes into a sector: the sector is read first (no save write
        // yet), then written. While that write's command is with IOS, not
        // yet answered, the save is marked so (the way back's quiet check
        // reads last_write, then wrote, and never leaves then); its answer
        // ends the mark and stamps the time again.
        EXPECT_EQ(st->wrote, 0u);
        bool write_seen = false;
        std::uint32_t went_out = 0;
        while (!ios.queue.empty()) {
            if (ios.queue[0].kind == 1 && ios.queue[0].write != 0 && !write_seen) {
                write_seen = true;
                EXPECT_EQ(st->wrote, RT_FS_WRITE_WITH_IOS);
                went_out = st->last_write;
            }
            ios.complete_one();
        }
        EXPECT_TRUE(write_seen);
        EXPECT_EQ(st->wrote, 1u);
        EXPECT_TRUE(st->last_write != went_out);
        EXPECT_EQ(ios.delivered.size(), std::size_t(1));
        EXPECT_EQ(ios.delivered[0].cb, 0x80001046u);
        EXPECT_EQ(ios.delivered[0].result, 16);
        EXPECT_EQ(st->card_busy, 0u);
        EXPECT_EQ(st->card_waits, waits0 + 2u);
        ios.delivered.clear();
        st->card_rca = 0;
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        std::memset(data + 256, 0, 16);
        args[0] = fd_a; args[1] = FsAddr(data + 256); args[2] = 16;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
        EXPECT_EQ(result, 16u);
        for (int i = 0; i < 16; ++i) EXPECT_EQ(data[256 + i], static_cast<std::uint8_t>(0xC0 + i));
    }

    // The same while the virtual SD blob beside the runtime has a write
    // the card is still programming (BUG-05): the savegame transfer waits
    // in null round trips, not only mod reads, and goes once the blob has
    // seen the card idle.
    {
        st->card_rca = 7;
        std::uint32_t* writing = reinterpret_cast<std::uint32_t*>(data + 0xF00);
        *writing = 1;
        ctx.vsd_writing = FsAddr(writing);
        const std::uint32_t waits0 = st->card_waits;
        for (int i = 0; i < 16; ++i) data[i] = static_cast<std::uint8_t>(0xD0 + i);
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        args[0] = fd_a; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x80001048; args[4] = 0x80002048;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(4), args, &result), 1);
        EXPECT_EQ(ios.queue.size(), std::size_t(1));
        EXPECT_EQ(ios.queue[0].kind, 2);  // a wait, not the transfer
        EXPECT_EQ(st->card_busy, 0u);
        *writing = 0;  // the blob saw the card idle
        ios.complete_one();
        EXPECT_EQ(ios.queue.size(), std::size_t(1));
        EXPECT_EQ(ios.queue[0].kind, 1);  // now the transfer
        ios.drain();
        EXPECT_EQ(ios.delivered.size(), std::size_t(1));
        EXPECT_EQ(ios.delivered[0].cb, 0x80001048u);
        EXPECT_EQ(ios.delivered[0].result, 16);
        EXPECT_EQ(st->card_waits, waits0 + 1u);
        ios.delivered.clear();
        ctx.vsd_writing = 0;
        st->card_rca = 0;
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        std::memset(data + 256, 0, 16);
        args[0] = fd_a; args[1] = FsAddr(data + 256); args[2] = 16;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
        EXPECT_EQ(result, 16u);
        for (int i = 0; i < 16; ++i) EXPECT_EQ(data[256 + i], static_cast<std::uint8_t>(0xD0 + i));
    }

    // A save write that fails once still counts for the way back's quiet
    // check from the failure on, and completes. (The host clock jumps a
    // whole wait per read, so the pause before it goes again is over at
    // once here; on the Wii rt_fs_back_off stamps it, 512 ms at most.)
    {
        for (int i = 0; i < 16; ++i) data[i] = static_cast<std::uint8_t>(0xE0 + i);
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        st->wrote = 0;
        args[0] = fd_a; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x8000104A; args[4] = 0x8000204A;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(4), args, &result), 1);
        bool failed_write = false;
        while (!ios.queue.empty()) {
            if (!failed_write && ios.queue[0].kind == 1 && ios.queue[0].write != 0) {
                failed_write = true;
                EXPECT_EQ(st->wrote, RT_FS_WRITE_WITH_IOS);
                const std::uint32_t went_out = st->last_write;
                ios.fail_transfers = 1;
                ios.complete_one();
                EXPECT_TRUE(st->last_write != went_out);  // stamped at the failure, before it goes again
                continue;
            }
            ios.complete_one();
        }
        EXPECT_TRUE(failed_write);
        EXPECT_EQ(st->wrote, 1u);  // both tries came back from IOS: no mark left behind
        EXPECT_EQ(ios.delivered.size(), std::size_t(1));
        EXPECT_TRUE(!ios.delivered.empty() && ios.delivered[0].result == 16);
        ios.delivered.clear();
    }

    // A save write whose every try fails: the engine gives up, and no
    // "with IOS" mark is left behind, or the way back would never leave
    // again in this game.
    {
        for (int i = 0; i < 16; ++i) data[i] = static_cast<std::uint8_t>(0xF0 + i);
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        st->wrote = 0;
        args[0] = fd_a; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x8000104C; args[4] = 0x8000204C;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(4), args, &result), 1);
        bool writing = false;
        while (!ios.queue.empty()) {
            if (ios.queue[0].kind == 1 && ios.queue[0].write != 0) {
                writing = true;
                ios.fail_transfers = 1;  // this try fails, and every one after it
            }
            ios.complete_one();
        }
        EXPECT_TRUE(writing);
        EXPECT_EQ(ios.delivered.size(), std::size_t(1));
        EXPECT_TRUE(!ios.delivered.empty() && ios.delivered[0].result < 0);
        EXPECT_EQ(st->wrote, 1u);
        ios.delivered.clear();
        ios.fail_transfers = 0;
    }

    // An async write whose transfer IOS first refuses, then fails: it goes
    // again, the game is told it worked, and the bytes are on the card.
    // Both events land in the card log, written to its sector afterwards.
    {
        const std::uint32_t failures0 = st->failures;
        const std::uint32_t retries0 = st->io_retries;
        const std::uint32_t log_lba = static_cast<std::uint32_t>(card.image.bytes.size() / 512 - 1);
        std::memset(&st->cardlog, 0, sizeof(st->cardlog));
        st->cardlog_lba = log_lba;
        st->dlc.requests = 3;   // the game asked the card for three contents
        st->dlc.learned = 1;    // and opened /dev/es once
        st->dlc.card_opens = 2;
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        EXPECT_EQ(result, 0u);
        for (int i = 0; i < 16; ++i) data[i] = static_cast<std::uint8_t>(0xB0 + i);
        ios.refuse_issues = 1;
        ios.fail_transfers = 1;
        args[0] = fd_a; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x80001044; args[4] = 0x80002044;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(4), args, &result), 1);
        ios.drain();
        EXPECT_EQ(ios.delivered.size(), std::size_t(1));
        EXPECT_EQ(ios.delivered[0].cb, 0x80001044u);
        EXPECT_EQ(ios.delivered[0].result, 16);
        EXPECT_EQ(st->failures, failures0 + 2u);
        EXPECT_EQ(st->io_retries, retries0 + 2u);
        EXPECT_EQ(st->fs.busy, 0u);
        EXPECT_EQ(st->cardlog.events, 2u);
        EXPECT_EQ(st->cardlog.trouble, 2u);
        EXPECT_EQ(st->cardlog.records[0].kind, RT_CARDLOG_REFUSED);
        EXPECT_EQ(st->cardlog.records[0].attempt, 1u);
        EXPECT_EQ(st->cardlog.records[0].flags, RT_CARDLOG_ASYNC);  // the read of the sector the bytes go into
        EXPECT_EQ(st->cardlog.records[1].kind, RT_CARDLOG_FAILED);
        EXPECT_EQ(st->cardlog.records[1].attempt, 2u);
        EXPECT_EQ(st->cardlog.records[1].result, -4);
        EXPECT_EQ(st->cardlog.records[1].count, 1u);
        EXPECT_EQ(st->cardlog.magic, RT_CARDLOG_MAGIC);
        EXPECT_EQ(st->cardlog_dirty, 0u);
        EXPECT_EQ(st->cardlog_writing, 0u);
        EXPECT_EQ(std::memcmp(card.image.bytes.data() + std::size_t(log_lba) * 512, &st->cardlog, 512), 0);
        // A log already full of status checks that got no answer (a tester's
        // card gives three for each save): a write IOS refuses then still
        // gets a place, the last check's, and is counted as trouble. The
        // same bytes again, over themselves.
        const rt_cardlog two_events = st->cardlog;
        for (rt_cardlog_record& record : st->cardlog.records) record.kind = RT_CARDLOG_STATUS_FAILED;
        st->cardlog.events = RT_CARDLOG_RECORDS + 3u;
        st->cardlog.trouble = 0;
        ios.delivered.clear();
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        ios.refuse_issues = 1;
        args[0] = fd_a; args[1] = FsAddr(data); args[2] = 16; args[3] = 0x80001044; args[4] = 0x80002044;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(4), args, &result), 1);
        ios.drain();
        EXPECT_EQ(st->cardlog.events, RT_CARDLOG_RECORDS + 4u);
        EXPECT_EQ(st->cardlog.trouble, 1u);
        EXPECT_EQ(st->cardlog.records[RT_CARDLOG_RECORDS - 2u].kind, RT_CARDLOG_STATUS_FAILED);
        EXPECT_EQ(st->cardlog.records[RT_CARDLOG_RECORDS - 1u].kind, RT_CARDLOG_REFUSED);
        riftwii::CardLog full;
        const std::vector<std::uint8_t> full_bytes = CardLogBytes(st->cardlog);
        EXPECT_TRUE(riftwii::parse_card_log(full_bytes.data(), full_bytes.size(), full));
        EXPECT_EQ(full.trouble, 1u);
        EXPECT_TRUE(riftwii::card_log_trouble(full));
        ios.delivered.clear();
        st->failures -= 1;  // as before, for the checks below
        st->io_retries -= 1;
        st->cardlog = two_events;
        st->cardlog_lba = 0;
        // What the loader reads back from it.
        const std::vector<std::uint8_t> bytes = CardLogBytes(st->cardlog);
        riftwii::CardLog parsed;
        EXPECT_TRUE(riftwii::parse_card_log(bytes.data(), bytes.size(), parsed));
        EXPECT_EQ(parsed.events, 2u);
        EXPECT_EQ(parsed.kept.size(), std::size_t(2));
        EXPECT_EQ(parsed.kept[1].kind, 2u);
        EXPECT_EQ(parsed.kept[1].result, -4);
        EXPECT_EQ(parsed.kept[1].attempt, 2u);
        EXPECT_EQ(parsed.failures, st->failures);
        EXPECT_EQ(parsed.es_requests, 3u);
        EXPECT_EQ(parsed.es_learned, 1u);
        EXPECT_EQ(parsed.es_card_opens, 2u);
        const std::vector<std::string> lines = riftwii::describe_card_log(parsed);
        EXPECT_EQ(lines.size(), std::size_t(4));
        EXPECT_TRUE(lines[1].find("DLC: 3 content request(s)") != std::string::npos);
        EXPECT_TRUE(lines[1].find("2 content file(s) on the card") != std::string::npos);
        EXPECT_TRUE(lines[2].find("save read refused by IOS (try 1): IPC -1") != std::string::npos);
        EXPECT_TRUE(lines[3].find("save read failed (try 2): IPC -4") != std::string::npos);
        EXPECT_TRUE(lines[3].find("from the IPC interrupt") != std::string::npos);
        // The player hears of a transfer that failed, even one that went
        // through when it was sent again.
        EXPECT_TRUE(riftwii::card_log_trouble(parsed));
        // Not of status checks alone that got no answer after writes IOS
        // took (a tester's card: 12 of them in each game, 35 transfers, none
        // failed or sent again): that stays in the log's text.
        riftwii::CardLog checks;
        checks.events = 12;
        checks.path = 1;
        checks.transfers = 35;
        checks.settle_polls = 19;
        checks.kept.resize(12);
        for (riftwii::CardLogEvent& e : checks.kept) {
            e.kind = RT_CARDLOG_STATUS_FAILED;
            e.attempt = 1;
            e.flags = RT_CARDLOG_WRITE;
            e.result = -1056964604;
            e.polls = 1;
        }
        EXPECT_FALSE(riftwii::card_log_trouble(checks));
        const std::vector<std::string> check_lines = riftwii::describe_card_log(checks);
        EXPECT_EQ(check_lines.size(), std::size_t(14));
        EXPECT_TRUE(check_lines[1].find("No save transfer failed") != std::string::npos);
        EXPECT_TRUE(check_lines[2].find("save write status check failed (try 1)") != std::string::npos);
        // Any other event among them is trouble, and so is one past the kept
        // events, which only the counters show.
        for (const unsigned kind : {RT_CARDLOG_REFUSED, RT_CARDLOG_FAILED, RT_CARDLOG_WAIT_TIMEOUT,
                                    RT_CARDLOG_CARD_ERROR, RT_CARDLOG_GAVE_UP, RT_CARDLOG_MOD_READ}) {
            riftwii::CardLog mixed = checks;
            mixed.kept[5].kind = kind;
            EXPECT_TRUE(riftwii::card_log_trouble(mixed));
        }
        riftwii::CardLog later = checks;
        later.trouble = 1;
        EXPECT_TRUE(riftwii::card_log_trouble(later));
        later.trouble = 0;
        later.failures = 1;
        EXPECT_TRUE(riftwii::card_log_trouble(later));
        later.failures = 0;
        later.retries = 1;
        EXPECT_TRUE(riftwii::card_log_trouble(later));
        EXPECT_FALSE(riftwii::card_log_trouble(riftwii::CardLog()));  // only DLC counters
        const std::vector<std::uint8_t> blank(512, 0);
        EXPECT_FALSE(riftwii::parse_card_log(blank.data(), blank.size(), parsed));
        ios.delivered.clear();
        args[0] = fd_a; args[1] = 0; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        std::memset(data + 256, 0, 16);
        args[0] = fd_a; args[1] = FsAddr(data + 256); args[2] = 16;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
        EXPECT_EQ(result, 16u);
        for (int i = 0; i < 16; ++i) EXPECT_EQ(data[256 + i], static_cast<std::uint8_t>(0xB0 + i));
    }

    // A transfer IOS refuses to issue on every try: the request fails with
    // -114 (deferred delivery), the engine is released, later requests run.
    ios.refuse_issues = RT_SD_TRANSFER_TRIES;
    FsCopyPath(path, prefix + "/save.bin");
    args[0] = FsAddr(path); args[1] = 1; args[2] = 0x80001050; args[3] = 0x80002050;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->fs.busy, 0u);
    EXPECT_EQ(st->dead, 0u);
    EXPECT_EQ(ios.queue.size(), std::size_t(1));
    EXPECT_EQ(ios.queue[0].kind, 2);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].cb, 0x80001050u);
    EXPECT_EQ(ios.delivered[0].result, RTFAT_EIO);
    ios.delivered.clear();
    // A transfer that fails at completion on every try: -114 by tail call.
    ios.fail_transfers = RT_SD_TRANSFER_TRIES;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].result, RTFAT_EIO);
    EXPECT_EQ(st->fs.busy, 0u);
    ios.delivered.clear();
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_TRUE(ios.delivered[0].result >= static_cast<std::int32_t>(RTFS_FD_BASE));
    const std::uint32_t fd_c = static_cast<std::uint32_t>(ios.delivered[0].result);
    ios.delivered.clear();

    // No null round trip possible (every retry refused): no callback is
    // made and the engine fails closed with -114 instead; callbacks are
    // never inline.
    ios.refuse_defers = 3;
    args[0] = fd_c; args[1] = 0; args[2] = 0; args[3] = 0x80001060; args[4] = 0x80002060;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(5), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EIO);
    EXPECT_EQ(log.calls, 0u);
    EXPECT_EQ(st->inline_deliveries, 0u);
    EXPECT_EQ(st->dead, 1u);
    EXPECT_TRUE(ios.queue.empty());
    EXPECT_TRUE(ios.delivered.empty());
    ios.refuse_defers = 0;
    st->dead = 0;

    // A dead engine answers -114 (deferred) without touching the card.
    st->dead = 1;
    const std::uint32_t transfers_dead = card.transfers;
    args[0] = fd_c; args[1] = FsAddr(data); args[2] = 8; args[3] = 0x80001061; args[4] = 0x80002061;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(3), args, &result), 1);
    EXPECT_EQ(result, 0u);
    ios.drain();
    EXPECT_EQ(ios.delivered.size(), std::size_t(1));
    EXPECT_EQ(ios.delivered[0].result, RTFAT_EIO);
    EXPECT_EQ(card.transfers, transfers_dead);
    st->dead = 0;
    ios.delivered.clear();

    // Unknown completion tags are swallowed, never tail-called.
    cb = 0xDEADu; ud = 0xDEADu; ipc_result = 42;
    int bogus = 0;
    rt_on_fs_complete(&ctx, &ipc_result, &bogus, &cb, &ud);
    EXPECT_EQ(cb, 0u);

    // Flag off: replay, and completions do nothing.
    ctx.flags = 0;
    args[0] = fd_c; args[1] = 0; args[2] = 0; args[3] = 0x80001070; args[4] = 0x80002070;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(5), args, &result), 0);
    cb = 0xDEADu;
    rt_on_fs_complete(&ctx, &ipc_result, &st->pend, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    ctx.flags = RT_FLAG_FS;

    rt_host_game_callback = nullptr;
    rt_host_fs_transfer = nullptr;
    rt_host_fs_issue = nullptr;
    rt_host_fs_defer = nullptr;
    rt_host_fs_wait = nullptr;
    g_cb_log = nullptr;
    g_fs_card = nullptr;
    g_ios = nullptr;
}

// ---- the rename import (slice 5) ------------------------------------------

namespace {

// The console's NAND as an import sees it: one file, opened for reading
// through the game's synchronous IOS_Open (fd 20), read in pieces, its
// stats answered on that fd, deleted through the /dev/fs fd (9).
struct FakeNand {
    std::string path;
    std::vector<std::uint8_t> bytes;
    bool open = false;
    std::size_t pos = 0;
    std::uint32_t opens = 0, closes = 0, reads = 0;
    std::vector<std::string> deleted;
    long read_error_after = -1;  // >= 0: a read starting at or past this offset fails with -114
    // A directory for the clone: its path and its entries (an entry with
    // no bytes stands for a subdirectory, which no open accepts).
    std::string dir_prefix;
    std::vector<std::pair<std::string, std::vector<std::uint8_t>>> dir;
    std::uint32_t readdirs = 0, fs_opens = 0, fs_closes = 0;
};
FakeNand* g_nand = nullptr;
constexpr std::int32_t kNandFd = 20;
std::int32_t NandOpenSync(const char* path, std::uint32_t mode) {
    if (std::string(path) == "/dev/fs" && mode == 0) {
        if (g_nand) g_nand->fs_opens++;
        return 9;
    }
    if (!g_nand) return RTFAT_ENOENT;
    if (!g_nand->dir_prefix.empty() && std::string(path) != g_nand->path) {
        // A file of the directory becomes the one file the fake serves.
        const std::string p(path);
        for (const auto& e : g_nand->dir) {
            if (p == g_nand->dir_prefix + "/" + e.first && !e.second.empty()) {
                g_nand->path = p;
                g_nand->bytes = e.second;
            }
        }
    }
    if (std::string(path) != g_nand->path || mode != 1 || g_nand->open) return RTFAT_ENOENT;
    g_nand->open = true;
    g_nand->pos = 0;
    g_nand->opens++;
    return kNandFd;
}
// ISFS ReadDir on the /dev/fs fd, both forms: (path) -> count; (path,
// count) -> the names packed one after another, count.
std::int32_t NandIoctlvSync(std::int32_t fd, std::uint32_t request, std::uint32_t in_count, std::uint32_t out_count,
                            rt_ioctlv* vec) {
    if (!g_nand || fd != 9 || request != RTFS_IOCTL_READDIR) return -4;
    g_nand->readdirs++;
    const std::string p(reinterpret_cast<const char*>(static_cast<std::uintptr_t>(vec[0].data)));
    if (p != g_nand->dir_prefix) return RTFAT_ENOENT;
    if (in_count == 1 && out_count == 1) {
        *reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(vec[1].data)) = static_cast<std::uint32_t>(g_nand->dir.size());
        return 0;
    }
    if (in_count != 2 || out_count != 2) return RTFAT_EINVAL;
    const std::uint32_t want = *reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[1].data));
    auto* names = reinterpret_cast<char*>(static_cast<std::uintptr_t>(vec[2].data));
    // Packed as Dolphin's IOS packs them: 13 bytes cleared, the name, a
    // NUL at the 13th byte, then the next name right after this one's NUL.
    std::uint32_t n = 0, at = 0;
    for (const auto& e : g_nand->dir) {
        if (n >= want || vec[2].len < at + 13) break;
        std::memset(names + at, 0, 13);
        std::memcpy(names + at, e.first.c_str(), e.first.size());
        names[at + 12] = 0;
        at += static_cast<std::uint32_t>(e.first.size()) + 1;
        ++n;
    }
    *reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(vec[3].data)) = n;
    return 0;
}
std::int32_t NandCloseSync(std::int32_t fd) {
    if (fd == 9) {
        // Like NandOpenSync's /dev/fs answer: closable without NAND state.
        if (g_nand) g_nand->fs_closes++;
        return 0;
    }
    if (!g_nand || fd != kNandFd || !g_nand->open) return -4;
    g_nand->open = false;
    g_nand->closes++;
    return 0;
}
std::int32_t NandReadSync(std::int32_t fd, std::uint32_t buffer, std::uint32_t length) {
    if (!g_nand || fd != kNandFd || !g_nand->open) return -4;
    g_nand->reads++;
    if (g_nand->read_error_after >= 0 && g_nand->pos >= static_cast<std::size_t>(g_nand->read_error_after)) return RTFAT_EIO;
    const std::size_t n = std::min<std::size_t>(length, g_nand->bytes.size() - g_nand->pos);
    std::memcpy(reinterpret_cast<std::uint8_t*>(static_cast<std::uintptr_t>(buffer)), g_nand->bytes.data() + g_nand->pos, n);
    g_nand->pos += n;
    return static_cast<std::int32_t>(n);
}
std::int32_t NandIoctlSync(std::int32_t fd, std::uint32_t request, std::uint32_t in, std::uint32_t in_len, std::uint32_t out,
                           std::uint32_t out_len) {
    if (!g_nand) return -4;
    if (fd == kNandFd && request == RTFS_IOCTL_GETFILESTATS && out_len >= 8) {
        auto* o = reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(out));
        o[0] = static_cast<std::uint32_t>(g_nand->bytes.size());
        o[1] = static_cast<std::uint32_t>(g_nand->pos);
        return 0;
    }
    if (fd == 9 && request == RTFS_IOCTL_DELETE && in_len == RTFS_PATH_BYTES) {
        const std::string p(reinterpret_cast<const char*>(static_cast<std::uintptr_t>(in)));
        g_nand->deleted.push_back(p);
        if (p != g_nand->path || g_nand->open) return RTFAT_ENOENT;
        g_nand->path.clear();
        g_nand->bytes.clear();
        return 0;
    }
    return -4;
}
void NandFill(FakeNand& nand, const std::string& path, std::size_t size, std::uint8_t seed) {
    nand.path = path;
    nand.bytes.assign(size, 0);
    for (std::size_t i = 0; i < size; ++i) nand.bytes[i] = static_cast<std::uint8_t>(i * seed + 11);
}

}  // namespace

static void TestFsRenameImport() {
    FsMemory mem;
    if (!mem.ok) {
        std::cerr << "note: no 32-bit addressable buffer on this host, skipping the FS import drive" << std::endl;
        g_skipped = true;
        return;
    }
    FsCard card;
    fatimg::Bytes content;
    rtfat_volume volume;
    FsFillCard(card, content, volume, 3);
    rt_fs_state* st = mem.st;
    std::uint8_t* path = mem.path;
    std::uint8_t* data = mem.data;
    std::uint32_t* out = mem.out;
    const std::string prefix = "/title/00010004/524d4345/data";
    EXPECT_EQ(rtfs_init(&st->fs, &volume, prefix.c_str(), -1), RTFAT_OK);
    st->open_sync = st->close_sync = st->read_sync = st->ioctl_sync = 0x80100000u;

    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.flags = RT_FLAG_FS;
    ctx.fs_state = FsAddr(st);
    g_fs_card = &card;
    rt_host_fs_transfer = FsTransfer;
    rt_host_fs_open_sync = NandOpenSync;
    rt_host_fs_close_sync = NandCloseSync;
    rt_host_fs_read_sync = NandReadSync;
    rt_host_fs_ioctl_sync = NandIoctlSync;
    FakeNand nand;
    g_nand = &nand;

    std::uintptr_t args[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::uint32_t result = 0xDEADu;
    const auto rename_args = [&](const std::string& from, const std::string& to) {
        FsCopyPath(path, from);
        FsCopyPath(path + RTFS_PATH_BYTES, to);
        args[0] = 9; args[1] = RTFS_IOCTL_RENAME; args[2] = FsAddr(path); args[3] = 2 * RTFS_PATH_BYTES; args[4] = 0; args[5] = 0;
        args[6] = 0x80001000u; args[7] = 0x80002000u;
    };
    // Opens a card file for reading and checks its size and a window of
    // its bytes against `expect`, through the dispatcher.
    const auto check_card_file = [&](const std::string& name, const std::vector<std::uint8_t>& expect, std::uint32_t at) {
        FsCopyPath(path, prefix + "/" + name);
        args[0] = FsAddr(path); args[1] = 1;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
        EXPECT_TRUE(static_cast<std::int32_t>(result) >= static_cast<std::int32_t>(RTFS_FD_BASE));
        const std::uint32_t fd = result;
        args[0] = fd; args[1] = RTFS_IOCTL_GETFILESTATS; args[2] = 0; args[3] = 0; args[4] = FsAddr(out); args[5] = 8;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
        EXPECT_EQ(result, 0u);
        EXPECT_EQ(out[0], static_cast<std::uint32_t>(expect.size()));
        args[0] = fd; args[1] = at; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        EXPECT_EQ(result, at);
        const std::uint32_t n = std::min<std::uint32_t>(64, static_cast<std::uint32_t>(expect.size()) - at);
        std::memset(data, 0xEE, 64);
        args[0] = fd; args[1] = FsAddr(data); args[2] = n;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
        EXPECT_EQ(result, n);
        EXPECT_TRUE(std::memcmp(data, expect.data() + at, n) == 0);
        args[0] = fd;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
        EXPECT_EQ(result, 0u);
    };
    const auto card_has = [&](const std::string& name) {
        FsCopyPath(path, prefix + "/" + name);
        args[0] = FsAddr(path); args[1] = 1;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
        if (static_cast<std::int32_t>(result) < 0) return false;
        args[0] = result;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
        return true;
    };

    // The SDK's safe write: a file under /tmp renamed into the folder. Two
    // full pieces and a tail come off NAND (three reads), land on the card
    // byte for byte, and the source is deleted; the fd the rename came on
    // is learned as the /dev/fs fd.
    NandFill(nand, "/tmp/rksys.dat", 2 * RT_FS_IMPORT_BYTES + 1234, 5);
    const std::vector<std::uint8_t> rksys = nand.bytes;
    rename_args("/tmp/rksys.dat", prefix + "/rksys.dat");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->imports, 1u);
    EXPECT_EQ(st->import_failures, 0u);
    EXPECT_EQ(nand.opens, 1u);
    EXPECT_EQ(nand.closes, 1u);
    EXPECT_EQ(nand.reads, 3u);
    EXPECT_EQ(nand.deleted.size(), std::size_t(1));
    EXPECT_TRUE(nand.deleted.back() == "/tmp/rksys.dat");
    EXPECT_TRUE(nand.path.empty());
    EXPECT_EQ(st->fs.fs_fd, 9);
    EXPECT_EQ(st->fs.busy, 0u);
    EXPECT_EQ(ctx.fs_hijacked, 1u);
    check_card_file("rksys.dat", rksys, 0);
    check_card_file("rksys.dat", rksys, RT_FS_IMPORT_BYTES - 16);
    check_card_file("rksys.dat", rksys, 2 * RT_FS_IMPORT_BYTES + 1234 - 50);
    ExpectNoStage(card);

    // Renaming onto the file replaces it, size and all.
    NandFill(nand, "/tmp/rksys.dat", 700, 7);
    const std::vector<std::uint8_t> rksys2 = nand.bytes;
    rename_args("/tmp/rksys.dat", prefix + "/rksys.dat");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->imports, 2u);
    EXPECT_EQ(nand.reads, 4u);
    check_card_file("rksys.dat", rksys2, 0);
    check_card_file("rksys.dat", rksys2, 640);

    // Out of the folder: refused, the file stays.
    rename_args(prefix + "/rksys.dat", "/tmp/rksys.dat");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EACCESS);
    EXPECT_EQ(st->import_refused, 1u);
    EXPECT_TRUE(card_has("rksys.dat"));

    // A source NAND lacks: its open's answer is the rename's, nothing made.
    NandFill(nand, "/tmp/other.bin", 10, 1);
    rename_args("/tmp/none.bin", prefix + "/none.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_ENOENT);
    EXPECT_EQ(st->imports, 3u);
    EXPECT_EQ(st->import_failures, 1u);
    EXPECT_FALSE(card_has("none.bin"));

    // A read that fails midway: the destination is removed again, the
    // source closed and left on NAND, the engine free.
    NandFill(nand, "/tmp/big.bin", RT_FS_IMPORT_BYTES + 100, 9);
    nand.read_error_after = static_cast<long>(RT_FS_IMPORT_BYTES);
    rename_args("/tmp/big.bin", prefix + "/big.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EIO);
    EXPECT_EQ(st->import_failures, 2u);
    EXPECT_FALSE(nand.open);
    EXPECT_TRUE(nand.path == "/tmp/big.bin");
    EXPECT_FALSE(card_has("big.bin"));
    EXPECT_EQ(st->fs.busy, 0u);
    nand.read_error_after = -1;

    // Without the game's synchronous functions there is no way to read
    // NAND: refused, the source untouched.
    st->read_sync = 0;
    rename_args("/tmp/big.bin", prefix + "/big.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), RTFAT_EACCESS);
    EXPECT_EQ(st->import_refused, 2u);
    EXPECT_EQ(nand.opens, 3u);
    st->read_sync = 0x80100000u;

    // Neither side in the folder, or a short block: not ours, replayed.
    rename_args("/tmp/a.bin", "/tmp/b.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 0);
    rename_args("/tmp/big.bin", prefix + "/big.bin");
    args[3] = RTFS_PATH_BYTES;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 0);
    // On another real fd once the fs fd is known: not ours either.
    rename_args("/tmp/big.bin", prefix + "/big.bin");
    args[0] = 7;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 0);
    EXPECT_EQ(st->imports, 4u);

    // The async form: an asynchronous import job, from an IPC callback
    // as well as from a thread. The rename returns at once with nothing
    // done; the job runs from the completions of its own requests (NAND
    // through the game's async originals, the card through the engine),
    // and the game's callback is the tail call of the last one.
    FakeIos ios;
    ios.card = &card;
    ios.ctx = &ctx;
    g_ios = &ios;
    rt_host_fs_issue = IosIssue;
    rt_host_fs_defer = IosDefer;
    rt_host_fs_wait = IosWait;
    rt_host_fs_open_async = IosOpenAsync;
    rt_host_fs_close_async = IosCloseAsync;
    rt_host_fs_read_async = IosReadAsync;
    rt_host_fs_ioctl_async = IosIoctlAsync;
    rt_host_game_callback = GameCb;
    st->open_async = st->close_async = st->read_async = 0x80100000u;
    ctx.di_read_entry = 0x80100000u;
    CbLog log;
    g_cb_log = &log;
    rt_host_fs_in_thread = 0;
    NandFill(nand, "/tmp/banner.bin", 2 * RT_FS_IMPORT_BYTES + 1061, 13);
    const std::vector<std::uint8_t> banner = nand.bytes;
    rename_args("/tmp/banner.bin", prefix + "/banner.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->imports, 5u);
    EXPECT_EQ(st->import_jobs, 1u);
    EXPECT_EQ(st->import_failures, 2u);
    EXPECT_EQ(st->job.active, 1u);
    EXPECT_EQ(ios.queue.size(), std::size_t(1));  // the NAND open, nothing else yet
    EXPECT_EQ(nand.opens, 3u);
    EXPECT_EQ(st->fs.busy, 0u);
    EXPECT_EQ(log.calls, 0u);
    // A second import while the job runs, from a thread: refused with
    // -102, not run over the job's scratch and temp names (BUG-08); and a
    // clone that comes due waits for a later call.
    EXPECT_EQ(st->copy_busy, 1u);
    rt_host_fs_in_thread = 1;
    rename_args("/tmp/other.bin", prefix + "/other.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
    EXPECT_EQ(st->import_refused, 3u);
    EXPECT_EQ(st->imports, 5u);
    st->clone_pending = 1;
    FsCopyPath(path, "/dev/stm/immediate");
    args[0] = FsAddr(path); args[1] = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);  // replayed
    EXPECT_EQ(st->clone_pending, 1u);
    EXPECT_EQ(st->clones, 0u);
    st->clone_pending = 0;
    rt_host_fs_in_thread = 0;
    ios.drain();
    EXPECT_EQ(st->job.active, 0u);
    EXPECT_EQ(st->copy_busy, 0u);
    EXPECT_EQ(ios.delivered.size(), std::size_t(2));
    if (ios.delivered.size() == 2) EXPECT_EQ(ios.delivered.front().result, RTFAT_EACCESS);
    EXPECT_EQ(ios.delivered.back().cb, 0x80001000u);
    EXPECT_EQ(ios.delivered.back().ud, 0x80002000u);
    EXPECT_EQ(ios.delivered.back().result, 0);
    EXPECT_EQ(nand.opens, 4u);
    EXPECT_EQ(nand.closes, 4u);
    EXPECT_EQ(nand.reads, 9u);  // three pieces
    EXPECT_EQ(ios.nand_requests, 7u);  // open, stats, 3 reads, close, delete
    EXPECT_TRUE(nand.path.empty());
    EXPECT_EQ(st->import_failures, 2u);
    EXPECT_EQ(st->fs.busy, 0u);
    EXPECT_EQ(st->queue_count, 0u);
    check_card_file("banner.bin", banner, 1000);
    check_card_file("banner.bin", banner, 2 * RT_FS_IMPORT_BYTES + 1061 - 40);
    // Kirby's banner: a full piece and a partial one (61600 bytes).
    NandFill(nand, "/tmp/wibn.bin", 61600, 29);
    const std::vector<std::uint8_t> wibn = nand.bytes;
    rename_args("/tmp/wibn.bin", prefix + "/wibn.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
    ios.drain();
    EXPECT_EQ(ios.delivered.back().result, 0);
    check_card_file("wibn.bin", wibn, 61600 - 40);
    check_card_file("wibn.bin", wibn, RT_FS_IMPORT_BYTES - 16);
    ExpectNoStage(card);

    // A job whose card request finds the engine held by the game's own
    // async read (issued between the job's NAND open and its stats):
    // the job's request queues and starts from the read's completion.
    // And a NAND read that fails midway: the destination is closed and
    // removed again, the source closed and left on NAND, the rename's
    // -114 delivered, the engine free.
    {
        NandFill(nand, "/tmp/big2.bin", RT_FS_IMPORT_BYTES + 100, 9);
        nand.read_error_after = static_cast<long>(RT_FS_IMPORT_BYTES);
        rename_args("/tmp/big2.bin", prefix + "/big2.bin");
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
        EXPECT_EQ(result, 0u);
        EXPECT_TRUE(ios.complete_one());  // the open: the stats request follows
        EXPECT_EQ(ios.queue.size(), std::size_t(1));
        FsCopyPath(path + 2 * RTFS_PATH_BYTES, prefix + "/banner.bin");
        std::uintptr_t a[8] = {FsAddr(path + 2 * RTFS_PATH_BYTES), 1, 0x80001088u, 0x80002088u, 0, 0, 0, 0};
        std::uint32_t r2 = 0xDEADu;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), a, &r2), 1);  // the game's open: its transfer in flight
        EXPECT_EQ(r2, 0u);
        EXPECT_EQ(st->fs.busy, 1u);
        const std::uint32_t queued0 = st->queued;
        EXPECT_TRUE(ios.complete_one());  // the stats: the job's delete queues behind the open
        EXPECT_EQ(st->queued, queued0 + 1);
        EXPECT_EQ(st->queue_count, 1u);
        ios.drain();
        bool opened = false;
        for (const FakeIos::Delivery& d : ios.delivered) {
            if (d.cb == 0x80001088u) {
                opened = true;
                EXPECT_TRUE(d.result >= static_cast<std::int32_t>(RTFS_FD_BASE));
                args[0] = static_cast<std::uintptr_t>(d.result);
                EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
            }
        }
        EXPECT_TRUE(opened);
        EXPECT_EQ(ios.delivered.back().cb, 0x80001000u);
        EXPECT_EQ(ios.delivered.back().result, RTFAT_EIO);
        EXPECT_EQ(st->job.active, 0u);
        EXPECT_EQ(st->imports, 7u);
        EXPECT_EQ(st->import_jobs, 3u);
        EXPECT_EQ(st->import_failures, 3u);
        EXPECT_FALSE(nand.open);
        EXPECT_TRUE(nand.path == "/tmp/big2.bin");
        EXPECT_FALSE(card_has("big2.bin"));
        EXPECT_EQ(st->fs.busy, 0u);
        EXPECT_EQ(st->queue_count, 0u);
        nand.read_error_after = -1;
    }

    // Without the game's async originals: on a thread the synchronous
    // import at the call, its 0 deferred through a null round trip to
    // the game's callback; from an IPC callback a refusal with -102.
    st->read_async = 0;
    rt_host_fs_in_thread = 1;
    NandFill(nand, "/tmp/sync.bin", 500, 21);
    const std::vector<std::uint8_t> syncbin = nand.bytes;
    rename_args("/tmp/sync.bin", prefix + "/sync.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->imports, 8u);
    EXPECT_EQ(st->import_jobs, 3u);
    EXPECT_TRUE(nand.path.empty());  // done at the call
    EXPECT_EQ(ios.queue.size(), std::size_t(1));  // the deferred delivery
    ios.drain();
    EXPECT_EQ(ios.delivered.back().result, 0);
    check_card_file("sync.bin", syncbin, 400);
    rt_host_fs_in_thread = 0;
    NandFill(nand, "/tmp/again.bin", 50, 3);
    rename_args("/tmp/again.bin", prefix + "/again.bin");
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(st->import_refused, 4u);
    EXPECT_EQ(st->imports, 8u);
    ios.drain();
    EXPECT_EQ(ios.delivered.back().result, RTFAT_EACCESS);
    EXPECT_FALSE(card_has("again.bin"));
    EXPECT_TRUE(nand.path == "/tmp/again.bin");
    st->read_async = 0x80100000u;
    rt_host_fs_in_thread = 1;

    // An async request arriving from an IPC callback while a synchronous
    // import holds the engine (injected during one of its card
    // transfers): it queues, and the import's thread-side completions
    // start it, so it runs and its callback is delivered; nothing waits
    // out a timeout.
    {
        static rt_context* s_ctx;
        static std::uint8_t* s_path;
        s_ctx = &ctx;
        s_path = path + 2 * RTFS_PATH_BYTES;
        FsCopyPath(s_path, prefix + "/rksys.dat");
        g_on_transfer = [] {
            std::uintptr_t a[8] = {FsAddr(s_path), 1, 0x80001077u, 0x80002077u, 0, 0, 0, 0};
            std::uint32_t r = 0xDEADu;
            EXPECT_EQ(rt_on_ipc(s_ctx, RT_IPC_ASYNC(1), a, &r), 1);
            EXPECT_EQ(r, 0u);
        };
        NandFill(nand, "/tmp/two.bin", 3000, 17);
        const std::vector<std::uint8_t> two = nand.bytes;
        rename_args("/tmp/two.bin", prefix + "/two.bin");
        const std::uint32_t waits0 = st->waits, timeouts0 = st->wait_timeouts, queued0 = st->queued;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
        EXPECT_EQ(result, 0u);
        EXPECT_EQ(g_on_transfer, nullptr);
        EXPECT_EQ(st->queued, queued0 + 1);
        EXPECT_EQ(st->wait_timeouts, timeouts0);
        EXPECT_TRUE(st->waits >= waits0);
        ios.drain();
        bool opened = false;
        for (const FakeIos::Delivery& d : ios.delivered) {
            if (d.cb == 0x80001077u) {
                opened = true;
                EXPECT_TRUE(d.result >= static_cast<std::int32_t>(RTFS_FD_BASE));
                args[0] = static_cast<std::uintptr_t>(d.result);
                EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
            }
        }
        EXPECT_TRUE(opened);
        EXPECT_EQ(ios.delivered.back().cb, 0x80001077u);  // the open's; the sync rename answered at the call
        EXPECT_EQ(st->imports, 9u);
        check_card_file("two.bin", two, 2900);
        EXPECT_EQ(st->fs.busy, 0u);
        EXPECT_EQ(st->queue_count, 0u);
    }

    rt_host_fs_open_async = nullptr;
    rt_host_fs_close_async = nullptr;
    rt_host_fs_read_async = nullptr;
    rt_host_fs_ioctl_async = nullptr;
    rt_host_game_callback = nullptr;
    rt_host_fs_issue = nullptr;
    rt_host_fs_defer = nullptr;
    rt_host_fs_wait = nullptr;
    rt_host_fs_open_sync = nullptr;
    rt_host_fs_close_sync = nullptr;
    rt_host_fs_read_sync = nullptr;
    rt_host_fs_ioctl_sync = nullptr;
    rt_host_fs_transfer = nullptr;
    g_cb_log = nullptr;
    g_fs_card = nullptr;
    g_ios = nullptr;
    g_nand = nullptr;
}


// ---- <savegame clone> (slice 6) ------------------------------------------------

// Kirby's Epic Yarn's save creation as the card sees it: a card of one
// sector per cluster, thirty-two asynchronous renames from /tmp (FLF.bin
// 43456, thirty 131072-byte thumbnails, banner.bin 61600: the directory
// grows into a third cluster), every file's size and bytes right
// afterwards.
static void TestFsJobKirby() {
    FsMemory mem;
    if (!mem.ok) {
        std::cerr << "note: no 32-bit addressable buffer on this host, skipping the FS Kirby drive" << std::endl;
        g_skipped = true;
        return;
    }
    FsCard card(1, 9000);
    fatimg::Bytes content;
    rtfat_volume volume;
    FsFillCard(card, content, volume, 5);
    rt_fs_state* st = mem.st;
    std::uint8_t* path = mem.path;
    std::uint8_t* data = mem.data;
    std::uint32_t* out = mem.out;
    const std::string prefix = "/title/00010000/524b3545/data";
    EXPECT_EQ(rtfs_init(&st->fs, &volume, prefix.c_str(), -1), RTFAT_OK);
    st->open_sync = st->close_sync = st->read_sync = st->ioctl_sync = st->ioctlv_sync = 0x80100000u;
    st->open_async = st->close_async = st->read_async = 0x80100000u;
    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.flags = RT_FLAG_FS;
    ctx.fs_state = FsAddr(st);
    ctx.di_read_entry = 0x80100000u;
    g_fs_card = &card;
    rt_host_fs_transfer = FsTransfer;
    rt_host_fs_open_sync = NandOpenSync;
    rt_host_fs_close_sync = NandCloseSync;
    rt_host_fs_read_sync = NandReadSync;
    rt_host_fs_ioctl_sync = NandIoctlSync;
    FakeIos ios;
    ios.card = &card;
    ios.ctx = &ctx;
    g_ios = &ios;
    rt_host_fs_issue = IosIssue;
    rt_host_fs_defer = IosDefer;
    rt_host_fs_wait = IosWait;
    rt_host_fs_open_async = IosOpenAsync;
    rt_host_fs_close_async = IosCloseAsync;
    rt_host_fs_read_async = IosReadAsync;
    rt_host_fs_ioctl_async = IosIoctlAsync;
    rt_host_game_callback = GameCb;
    FakeNand nand;
    g_nand = &nand;
    rt_host_fs_in_thread = 0;

    std::uintptr_t args[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::uint32_t result = 0xDEADu;
    std::vector<std::pair<std::string, std::size_t>> files;
    files.push_back({"FLF.bin", 43456});
    for (int i = 0; i < 30; ++i) {
        char n[16];
        std::snprintf(n, sizeof n, "GF_%d_%02d.jpg", i / 10, i % 10);
        files.push_back({n, 131072});
    }
    files.push_back({"banner.bin", 61600});
    std::vector<std::vector<std::uint8_t>> bytes;
    for (std::size_t i = 0; i < files.size(); ++i) {
        // As the game does it: open (-106), GetAttr (-106), the rename.
        FsCopyPath(path, prefix + "/" + files[i].first);
        args[0] = FsAddr(path); args[1] = 1; args[2] = 0x80001000u; args[3] = 0x80002000u;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
        ios.drain();
        EXPECT_EQ(ios.delivered.back().result, RTFAT_ENOENT);
        NandFill(nand, "/tmp/" + files[i].first, files[i].second, static_cast<std::uint8_t>(3 * i + 7));
        bytes.push_back(nand.bytes);
        FsCopyPath(path, "/tmp/" + files[i].first);
        FsCopyPath(path + RTFS_PATH_BYTES, prefix + "/" + files[i].first);
        args[0] = 9; args[1] = RTFS_IOCTL_RENAME; args[2] = FsAddr(path); args[3] = 2 * RTFS_PATH_BYTES; args[4] = 0; args[5] = 0;
        args[6] = 0x80001000u; args[7] = 0x80002000u;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
        EXPECT_EQ(result, 0u);
        ios.drain();
        EXPECT_EQ(ios.delivered.back().result, 0);
        EXPECT_TRUE(nand.path.empty());
        // Then the file is opened, its stats asked and it is closed.
        FsCopyPath(path, prefix + "/" + files[i].first);
        args[0] = FsAddr(path); args[1] = 1; args[2] = 0x80001000u; args[3] = 0x80002000u;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 1);
        ios.drain();
        const std::int32_t fd = ios.delivered.back().result;
        EXPECT_TRUE(fd >= static_cast<std::int32_t>(RTFS_FD_BASE));
        args[0] = static_cast<std::uintptr_t>(fd); args[1] = RTFS_IOCTL_GETFILESTATS; args[2] = 0; args[3] = 0; args[4] = FsAddr(out); args[5] = 8;
        args[6] = 0x80001000u; args[7] = 0x80002000u;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(6), args, &result), 1);
        ios.drain();
        EXPECT_EQ(ios.delivered.back().result, 0);
        EXPECT_EQ(out[0], static_cast<std::uint32_t>(files[i].second));
        args[0] = static_cast<std::uintptr_t>(fd); args[1] = 0x80001000u; args[2] = 0x80002000u;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(2), args, &result), 1);
        ios.drain();
    }
    EXPECT_EQ(st->imports, 32u);
    EXPECT_EQ(st->import_jobs, 32u);
    EXPECT_EQ(st->import_failures, 0u);
    ExpectNoStage(card);
    // Every file: its size from a fresh lookup, and its last bytes.
    for (std::size_t i = 0; i < files.size(); ++i) {
        FsCopyPath(path, prefix + "/" + files[i].first);
        args[0] = FsAddr(path); args[1] = 1;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
        const std::uint32_t fd = result;
        args[0] = fd; args[1] = RTFS_IOCTL_GETFILESTATS; args[2] = 0; args[3] = 0; args[4] = FsAddr(out); args[5] = 8;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
        EXPECT_EQ(out[0], static_cast<std::uint32_t>(files[i].second));
        const std::uint32_t at = static_cast<std::uint32_t>(files[i].second) - 40;
        args[0] = fd; args[1] = at; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        args[0] = fd; args[1] = FsAddr(data); args[2] = 40;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
        EXPECT_EQ(result, 40u);
        EXPECT_TRUE(std::memcmp(data, bytes[i].data() + at, 40) == 0);
        args[0] = fd;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
    }

    rt_host_fs_in_thread = 1;
    rt_host_fs_open_async = nullptr;
    rt_host_fs_close_async = nullptr;
    rt_host_fs_read_async = nullptr;
    rt_host_fs_ioctl_async = nullptr;
    rt_host_game_callback = nullptr;
    rt_host_fs_issue = nullptr;
    rt_host_fs_defer = nullptr;
    rt_host_fs_wait = nullptr;
    rt_host_fs_open_sync = nullptr;
    rt_host_fs_close_sync = nullptr;
    rt_host_fs_read_sync = nullptr;
    rt_host_fs_ioctl_sync = nullptr;
    rt_host_fs_transfer = nullptr;
    g_fs_card = nullptr;
    g_ios = nullptr;
    g_nand = nullptr;
}

static void TestFsClone() {
    FsMemory mem(true, true);
    if (!mem.ok) {
        std::cerr << "note: no 32-bit addressable buffer on this host, skipping the FS clone drive" << std::endl;
        g_skipped = true;
        return;
    }
    FsCard card;
    fatimg::Bytes content;
    rtfat_volume volume;
    FsFillCard(card, content, volume, 11, true);
    rt_fs_state* st = mem.st;
    std::uint8_t* path = mem.path;
    std::uint8_t* data = mem.data;
    std::uint32_t* out = mem.out;
    const std::string prefix = "/title/00010000/524b3545/data";
    EXPECT_EQ(rtfs_init(&st->fs, &volume, prefix.c_str(), -1), RTFAT_OK);
    st->open_sync = st->close_sync = st->read_sync = st->ioctl_sync = st->ioctlv_sync = 0x80100000u;

    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.flags = RT_FLAG_FS;
    ctx.fs_state = FsAddr(st);
    g_fs_card = &card;
    rt_host_fs_transfer = FsTransfer;
    rt_host_fs_open_sync = NandOpenSync;
    rt_host_fs_close_sync = NandCloseSync;
    rt_host_fs_read_sync = NandReadSync;
    rt_host_fs_ioctl_sync = NandIoctlSync;
    rt_host_fs_ioctlv_sync = NandIoctlvSync;
    FakeNand nand;
    g_nand = &nand;
    nand.dir_prefix = prefix;
    std::vector<std::uint8_t> flf(2 * RT_FS_IMPORT_BYTES + 77), gf(1061);
    for (std::size_t i = 0; i < flf.size(); ++i) flf[i] = static_cast<std::uint8_t>(i * 7 + 1);
    for (std::size_t i = 0; i < gf.size(); ++i) gf[i] = static_cast<std::uint8_t>(i * 3 + 9);
    nand.dir.push_back({"FLF.bin", flf});
    nand.dir.push_back({"sub", {}});  // a subdirectory: its open fails, it is skipped
    nand.dir.push_back({"GF_0_00.jpg", gf});

    std::uintptr_t args[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::uint32_t result = 0xDEADu;
    const auto check_card_file = [&](const std::string& name, const std::vector<std::uint8_t>& expect, std::uint32_t at) {
        FsCopyPath(path, prefix + "/" + name);
        args[0] = FsAddr(path); args[1] = 1;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
        EXPECT_TRUE(static_cast<std::int32_t>(result) >= static_cast<std::int32_t>(RTFS_FD_BASE));
        const std::uint32_t fd = result;
        args[0] = fd; args[1] = RTFS_IOCTL_GETFILESTATS; args[2] = 0; args[3] = 0; args[4] = FsAddr(out); args[5] = 8;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(6), args, &result), 1);
        EXPECT_EQ(result, 0u);
        EXPECT_EQ(out[0], static_cast<std::uint32_t>(expect.size()));
        args[0] = fd; args[1] = at; args[2] = 0;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(5), args, &result), 1);
        const std::uint32_t n = std::min<std::uint32_t>(64, static_cast<std::uint32_t>(expect.size()) - at);
        std::memset(data, 0xEE, 64);
        args[0] = fd; args[1] = FsAddr(data); args[2] = n;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(3), args, &result), 1);
        EXPECT_EQ(result, n);
        EXPECT_TRUE(std::memcmp(data, expect.data() + at, n) == 0);
        args[0] = fd;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
        // Leave args as the replayed open of another device the clone
        // steps below issue, never the closed fd read as a path.
        FsCopyPath(path, "/dev/stm/immediate");
        args[0] = FsAddr(path); args[1] = 0; args[2] = 0x80001000u; args[3] = 0x80002000u;
    };

    // From an IPC callback the clone waits (the synchronous functions
    // cannot run there); the request itself is answered as usual.
    st->clone_pending = 1;
    rt_host_fs_in_thread = 0;
    FsCopyPath(path, "/dev/stm/immediate");
    args[0] = FsAddr(path); args[1] = 0; args[2] = 0x80001000u; args[3] = 0x80002000u;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 0);
    EXPECT_EQ(st->clone_pending, 1u);
    EXPECT_EQ(st->clones, 0u);
    rt_host_fs_in_thread = 1;
    // The marker: the second entry of the folder, hidden.
    const std::size_t marker_at = std::size_t(volume.data_lba + volume.sectors_per_cluster) * 512 + 32;
    EXPECT_EQ(card.image.bytes[marker_at], std::uint8_t('R'));
    EXPECT_EQ(card.image.bytes[marker_at + 11], std::uint8_t(0x22));

    // The game's first call on a thread (a sync open of another device,
    // replayed): the NAND directory is listed and copied in first. The
    // subdirectory entry is skipped and counted; nothing on NAND is
    // deleted; the clone's own /dev/fs fd is closed and not learned.
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    EXPECT_EQ(st->clone_pending, 0u);
    EXPECT_EQ(st->clones, 1u);
    EXPECT_EQ(st->clone_files, 2u);
    EXPECT_EQ(st->clone_failures, 1u);
    EXPECT_EQ(nand.readdirs, 2u);
    EXPECT_EQ(nand.opens, 2u);
    EXPECT_EQ(nand.closes, 2u);
    EXPECT_EQ(nand.fs_opens, 1u);
    EXPECT_EQ(nand.fs_closes, 1u);
    EXPECT_TRUE(nand.deleted.empty());
    EXPECT_EQ(st->fs.fs_fd, -1);
    EXPECT_EQ(st->fs.busy, 0u);
    // The clone ran to its end: the marker is deleted (0xE5).
    EXPECT_EQ(st->clone_marker, 1u);
    EXPECT_EQ(card.image.bytes[marker_at], std::uint8_t(0xE5));
    check_card_file("FLF.bin", flf, 0);
    check_card_file("FLF.bin", flf, 2 * RT_FS_IMPORT_BYTES + 77 - 40);
    check_card_file("GF_0_00.jpg", gf, 1000);
    ExpectNoStage(card);
    EXPECT_EQ(st->imports, 0u);

    // Once only.
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    EXPECT_EQ(st->clones, 1u);
    EXPECT_EQ(nand.readdirs, 2u);

    // A NAND directory that does not exist: nothing to copy, not a failure.
    st->clone_pending = 1;
    nand.dir_prefix = "/title/00010000/00000000/data";
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    EXPECT_EQ(st->clones, 2u);
    EXPECT_EQ(st->clone_failures, 1u);
    EXPECT_EQ(st->clone_files, 2u);
    EXPECT_EQ(st->clone_marker, 1u);

    // An existing but empty directory also completes, without issuing a
    // names transfer or disturbing the live import buffer.
    st->clone_pending = 1;
    nand.dir_prefix = prefix;
    nand.dir.clear();
    const auto empty_reads = nand.readdirs;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    EXPECT_EQ(st->clones, 3u);
    EXPECT_EQ(st->clone_failures, 1u);
    EXPECT_EQ(nand.readdirs, empty_reads + 1);

    // Exercise the complete 512-name allocation and then an overflowing
    // listing. The first 512 names run in both cases; extras count as failures.
    nand.dir.push_back({"A.bin", {1, 2, 3}});
    nand.dir.push_back({"B.bin", {4, 5, 6, 7}});
    for (std::uint32_t i = 2; i < RT_FS_CLONE_MAX; ++i) nand.dir.push_back({"sub", {}});
    st->clone_pending = 1;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    EXPECT_EQ(st->clones, 4u);
    EXPECT_EQ(st->clone_files, 4u);
    EXPECT_EQ(st->clone_failures, RT_FS_CLONE_MAX - 1u);
    check_card_file("B.bin", {4, 5, 6, 7}, 0);

    nand.dir.push_back({"sub", {}});
    nand.dir.push_back({"sub", {}});
    st->clone_pending = 1;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    EXPECT_EQ(st->clones, 5u);
    EXPECT_EQ(st->clone_files, 6u);
    EXPECT_EQ(st->clone_failures, 2u * RT_FS_CLONE_MAX - 1u);

    // Without the game's synchronous ioctlv the listing is impossible:
    // the clone is given up, counted, and never retried.
    st->clone_pending = 1;
    st->ioctlv_sync = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 0);
    EXPECT_EQ(st->clone_pending, 0u);
    EXPECT_EQ(st->clones, 5u);
    EXPECT_EQ(st->clone_failures, 2u * RT_FS_CLONE_MAX);

    rt_host_fs_open_sync = nullptr;
    rt_host_fs_close_sync = nullptr;
    rt_host_fs_read_sync = nullptr;
    rt_host_fs_ioctl_sync = nullptr;
    rt_host_fs_ioctlv_sync = nullptr;
    rt_host_fs_transfer = nullptr;
    g_fs_card = nullptr;
    g_nand = nullptr;
}

static void TestResidentHandler() {
    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    std::uint32_t di_cmd[8] = {0x71000000, 0x8000, 0x12345, 0, 0, 0, 0, 0};
    std::uintptr_t args[8] = {5, 0x71, reinterpret_cast<std::uintptr_t>(di_cmd), 0x20, 0x80400000, 0x8000, 0x80005000, 0};
    std::uint32_t result = 0;
    EXPECT_TRUE(rt_is_di_read(0x71, di_cmd, 0x20));
    EXPECT_FALSE(rt_is_di_read(0x70, di_cmd, 0x20));
    EXPECT_FALSE(rt_is_di_read(0x71, di_cmd, 0x1C));
    EXPECT_FALSE(rt_is_di_read(0x71, nullptr, 0x20));
    di_cmd[0] = 0x70000000;
    EXPECT_FALSE(rt_is_di_read(0x71, di_cmd, 0x20));
    di_cmd[0] = 0x71000000;

    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC(1), args, &result), 0);
    EXPECT_EQ(ctx.ioctl_async_calls, 0u);
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC_IOCTL, args, &result), 0);
    EXPECT_EQ(ctx.ioctl_async_calls, 1u);
    EXPECT_EQ(ctx.di_reads, 1u);
    EXPECT_EQ(ctx.di_read_bytes_lo, 0x8000u);
    EXPECT_EQ(ctx.di_fd, 5u);
    EXPECT_EQ(ctx.last_di_word_offset, 0x12345u);
    EXPECT_EQ(ctx.last_di_length, 0x8000u);
    EXPECT_EQ(args[6], 0x80005000u);  // no table: untouched

    args[1] = 0x8A;  // a non-read ioctl counts as a call only
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    EXPECT_EQ(ctx.ioctl_async_calls, 2u);
    EXPECT_EQ(ctx.di_reads, 1u);

    // Byte counter carries into the high word.
    args[1] = 0x71;
    ctx.di_read_bytes_lo = 0xFFFFF000u;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    EXPECT_EQ(ctx.di_read_bytes_lo, 0x7000u);
    EXPECT_EQ(ctx.di_read_bytes_hi, 1u);

    // The Gecko path is a no-op on the host but must not fail.
    ctx.flags = RT_FLAG_GECKO;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    EXPECT_EQ(ctx.gecko_failures, 0u);
    EXPECT_TRUE(sizeof(rt_context) <= riftwii::kResidentContextBytes);  // the slot rt_entry.S reserves
    EXPECT_EQ(sizeof(rt_entry), 24u);
    EXPECT_EQ(sizeof(rt_compact_entry), 16u);  // RT_VERSION 3 on every target
    EXPECT_EQ(rt_checksum(reinterpret_cast<const std::uint8_t*>("ab"), 2), 97u * 31u + 98u);
}

// ---- SD-backed runs: the completion entry chains CMD18 requests ---------

namespace {

riftwii::PayloadPieces Pieces(std::vector<riftwii::MemReplacement> mem, std::vector<riftwii::SdReplacement> sd,
                              std::vector<riftwii::DiscReplacement> disc) {
    riftwii::PayloadPieces p;
    p.mem = std::move(mem);
    p.sd = std::move(sd);
    p.disc = std::move(disc);
    return p;
}

// The fake card: 128 sectors whose byte k of sector s is (s * 7 + k) & 0xFF.
std::uint8_t g_card[128 * 512];
std::vector<std::uint32_t> g_sd_sectors_requested;  // (sector, count) pairs

// Inspect a request to a made-up console address without dereferencing it.
static std::uint32_t g_usb_target;
static std::uint32_t g_usb_sectors;
std::int32_t InspectUsbChunk(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t in_count, std::uint32_t out_count,
                            rt_ioctlv* vec, std::uint32_t callback, rt_pending*) {
    EXPECT_EQ(fd, 11u);
    EXPECT_EQ(ioctl, static_cast<std::uint32_t>(RT_UMS_READ_SECTORS));
    EXPECT_EQ(in_count, 2u);
    EXPECT_EQ(out_count, 1u);
    EXPECT_EQ(callback, 0x935D0100u);
    g_usb_target = vec[2].data;
    g_usb_sectors = *reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[1].data));
    EXPECT_EQ(vec[2].len, g_usb_sectors * 512u);
    return 0;
}

std::int32_t FakeIoctlvAsync(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t in_count, std::uint32_t out_count,
                             rt_ioctlv* vec, std::uint32_t callback, rt_pending* record) {
    EXPECT_EQ(fd, ioctl == RT_UMS_READ_SECTORS ? 11u : 9u);  // the USB drive's fd, else the card's
    EXPECT_EQ(in_count, 2u);
    EXPECT_EQ(out_count, 1u);
    EXPECT_EQ(callback, 0x935D0100u);
    if (ioctl == RT_SDHC_READ || ioctl == RT_UMS_READ_SECTORS) {
        // d2x's /dev/sdio/sdhc and /dev/usb2: sector and count as 4-byte
        // inputs, the data out (the fake drive holds the card's bytes).
        EXPECT_EQ(vec[0].len, 4u);
        EXPECT_EQ(vec[1].len, 4u);
        const std::uint32_t sector = *reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[0].data));
        const std::uint32_t count = *reinterpret_cast<const std::uint32_t*>(static_cast<std::uintptr_t>(vec[1].data));
        EXPECT_TRUE(vec[2].data == record->bounce || (record->direct && vec[2].data % 32u == 0));
        EXPECT_EQ(vec[2].len, count * 512u);
        g_sd_sectors_requested.push_back(sector);
        g_sd_sectors_requested.push_back(count);
        if (sector + count > 128) return -4;
        std::memcpy(reinterpret_cast<void*>(static_cast<std::uintptr_t>(vec[2].data)), g_card + sector * 512,
                    count * 512);
        return 0;
    }
    EXPECT_EQ(ioctl, 7u);
    const auto* rq = reinterpret_cast<const rt_sdio_request*>(static_cast<std::uintptr_t>(vec[0].data));
    EXPECT_EQ(vec[0].len, 36u);
    EXPECT_EQ(rq->cmd, 0x12u);
    EXPECT_EQ(rq->cmd_type, 3u);
    EXPECT_EQ(rq->rsp_type, 1u);
    EXPECT_EQ(rq->blk_size, 512u);
    EXPECT_EQ(rq->isdma, 1u);
    EXPECT_TRUE(rq->dma_addr == record->bounce || (record->direct && rq->dma_addr % 32u == 0));
    EXPECT_EQ(vec[1].data, rq->dma_addr);
    EXPECT_EQ(vec[1].len, rq->blk_cnt * 512u);
    EXPECT_EQ(vec[2].len, 16u);
    const std::uint32_t sector = rq->arg;  // sdhc: sector number
    g_sd_sectors_requested.push_back(sector);
    g_sd_sectors_requested.push_back(rq->blk_cnt);
    if (sector + rq->blk_cnt > 128) return -4;  // past the card: refused
    std::memcpy(reinterpret_cast<void*>(static_cast<std::uintptr_t>(rq->dma_addr)), g_card + sector * 512,
                rq->blk_cnt * 512);
    return 0;  // the reply is delivered by the test, like the IPC dispatcher would
}

// The fake drive: partition byte n reads as (n * 3) & 0xFF.
std::vector<std::uint32_t> g_disc_requests;  // (word offset, length) pairs

std::int32_t FakeIoctlAsync(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t* in, std::uint32_t in_len,
                            std::uint32_t out, std::uint32_t out_len, std::uint32_t callback, rt_pending* record) {
    EXPECT_EQ(fd, 3u);  // the fd the game used
    EXPECT_EQ(ioctl, 0x71u);
    EXPECT_EQ(in_len, 0x20u);
    EXPECT_EQ(callback, 0x935D0100u);
    EXPECT_EQ(in, record->di_command);
    EXPECT_EQ(in[0], 0x71000000u);
    EXPECT_EQ(in[1], out_len);
    EXPECT_EQ(out, record->bounce);
    EXPECT_EQ(out_len % 32, 0u);
    g_disc_requests.push_back(in[2]);
    g_disc_requests.push_back(in[1]);
    std::uint8_t* dst = reinterpret_cast<std::uint8_t*>(static_cast<std::uintptr_t>(out));
    for (std::uint32_t k = 0; k < out_len; ++k) dst[k] = static_cast<std::uint8_t>(((in[2] << 2) + k) * 3);
    return 0;  // accepted; the reply is delivered by the test
}

// The game's own read issued again (a retry): into its buffer, as it asked.
std::vector<std::uint32_t> g_game_reads;  // (buffer, word offset, length) triples

// The null round trip that starts a read the drive need not see:
// /dev/sdio/slot0's GETSTATUS on the card's fd.
unsigned g_null_trips = 0;
rt_pending* g_null_record = nullptr;
std::int32_t NullTripAsync(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t* in, std::uint32_t in_len,
                           std::uint32_t out, std::uint32_t out_len, std::uint32_t callback, rt_pending* record) {
    EXPECT_EQ(fd, 9u);
    EXPECT_EQ(ioctl, static_cast<std::uint32_t>(RT_SDIO_GETSTATUS));
    EXPECT_TRUE(in == nullptr && in_len == 0u);
    EXPECT_TRUE(out != 0u && out_len == 4u);
    EXPECT_EQ(callback, 0x935D0100u);
    ++g_null_trips;
    g_null_record = record;
    return 0;
}

std::int32_t FakeGameReadAsync(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t* in, std::uint32_t in_len,
                               std::uint32_t out, std::uint32_t out_len, std::uint32_t callback, rt_pending* record) {
    EXPECT_EQ(fd, 3u);
    EXPECT_EQ(ioctl, 0x71u);
    EXPECT_EQ(in_len, 0x20u);
    EXPECT_EQ(callback, 0x935D0100u);
    EXPECT_EQ(in, record->di_command);
    EXPECT_EQ(in[0], 0x71000000u);
    EXPECT_EQ(in[1], out_len);
    EXPECT_EQ(out, record->out);
    g_game_reads.push_back(out);
    g_game_reads.push_back(in[2]);
    g_game_reads.push_back(out_len);
    return 0;
}

}  // namespace

// The null round trips a disc read waits in for the card (GETSTATUS on
// the card's fd), counted.
static std::uint32_t g_wait_trips = 0;
static std::int32_t CountWaitTrip(std::uint32_t fd, std::uint32_t ioctl, std::uint32_t*, std::uint32_t,
                                  std::uint32_t, std::uint32_t, std::uint32_t, rt_pending*) {
    EXPECT_EQ(fd, 9u);
    EXPECT_EQ(ioctl, static_cast<std::uint32_t>(RT_SDIO_GETSTATUS));
    ++g_wait_trips;
    return 0;
}

static void TestSdChain(std::uint8_t* low_table, std::uint8_t* low_out) {
    for (std::size_t s = 0; s < 128; ++s) {
        for (std::size_t k = 0; k < 512; ++k) g_card[s * 512 + k] = static_cast<std::uint8_t>(s * 7 + k);
    }
    // A 2000-byte file starting 100 bytes into sector 10, in two fragments:
    // sectors 10-11 (1024 - 100 = 924 usable bytes... the placer decides),
    // then sectors 40-42.
    std::vector<riftwii::Fragment> frags = {{10, 2}, {40, 3}};
    std::vector<riftwii::PlacedRun> runs;
    std::string error;
    EXPECT_TRUE(riftwii::place_on_fragments(frags, 100, 2000, runs, error));
    EXPECT_EQ(runs.size(), 2u);
    EXPECT_EQ(runs[0].source, 10ull);
    EXPECT_EQ(runs[0].skip, 100u);
    EXPECT_EQ(runs[0].length, 924ull);
    EXPECT_EQ(runs[1].source, 40ull);
    EXPECT_EQ(runs[1].length, 1076ull);
    // The bytes the game must see, from the fake card.
    std::vector<std::uint8_t> expected;
    expected.insert(expected.end(), g_card + 10 * 512 + 100, g_card + 12 * 512);
    expected.insert(expected.end(), g_card + 40 * 512, g_card + 40 * 512 + 1076);
    EXPECT_EQ(expected.size(), 2000u);

    riftwii::SdReplacement sdr;
    sdr.virtual_offset = 0x20000;
    sdr.runs = runs;
    riftwii::MemReplacement m;
    m.virtual_offset = 0x20000 + 2000;  // right after: 16 bytes from memory
    m.bytes.assign(16, 0x5A);
    std::vector<std::uint8_t> payload;
    const std::uint32_t table_address = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(low_table));
    EXPECT_TRUE(riftwii::build_payload(Pieces({m}, {sdr}, {}), table_address, 0, 9, payload, error));
    const auto* header = reinterpret_cast<const rt_header*>(payload.data());
    EXPECT_EQ(header->entry_count, 3u);
    EXPECT_EQ(header->sdio_fd, 9u);
    EXPECT_EQ(rt_read_entry(header, 0).kind, static_cast<std::uint32_t>(RT_KIND_SD));
    EXPECT_EQ(rt_read_entry(header, 0).skip, 100ull);
    EXPECT_EQ(rt_read_entry(header, 1).vstart, 0x20000ull + 924);
    EXPECT_EQ(rt_read_entry(header, 2).kind, static_cast<std::uint32_t>(RT_KIND_MEM));
    std::memcpy(low_table, payload.data(), payload.size());

    // The records hand IOS 32-bit addresses of their own request, vector
    // and response blocks, so the context itself must sit below 4 GiB.
    rt_context& ctx = *reinterpret_cast<rt_context*>(low_table + 0x400);
    std::memset(&ctx, 0, sizeof(rt_context));
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.flags = RT_FLAG_GECKO;
    ctx.table = table_address;
    ctx.complete_entry = 0x935D0100;
    ctx.sdio_fd = 9;
    ctx.sdio_sdhc = 1;
    ctx.ioctlv_async = 0x8019445C;
    // The bounce buffer must be 32-bit addressable too: carve it from the low buffer.
    std::uint8_t* bounce = low_out + 0x1000;
    for (auto& p : ctx.pending) p.bounce = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(bounce));
    rt_host_ioctlv_async = &FakeIoctlvAsync;

    // A 2048-byte read at 0x20000 - 16: 16 bytes of disc, the SD file, the 16 MEM bytes, 16 bytes of disc.
    std::uint8_t* out = low_out;
    std::memset(out, 0xEE, 0x800);
    std::uint32_t di_cmd[8] = {0x71000000, 0x800, (0x20000 - 16) >> 2, 0, 0, 0, 0, 0};
    std::uintptr_t args[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(di_cmd), 0x20,
                              reinterpret_cast<std::uintptr_t>(out), 0x800, 0x80005000, 0x80006000};
    std::uint32_t result = 0;
    g_sd_sectors_requested.clear();
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    auto* rec = reinterpret_cast<rt_pending*>(args[7]);
    EXPECT_EQ(rec->run_count, 5u);
    // Disc reply: MEM applied, first SD chunk issued, game not yet called.
    std::uintptr_t cb = 0xFFFF, ud = 0;
    std::int32_t di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    EXPECT_EQ(rec->phase, RT_PHASE_SD);
    EXPECT_EQ(out[16 + 2000], 0x5A);
    EXPECT_EQ(g_sd_sectors_requested.size(), 2u);
    EXPECT_EQ(g_sd_sectors_requested[0], 10u);  // sector 10, 2 sectors (924 bytes from byte 100)
    EXPECT_EQ(g_sd_sectors_requested[1], 2u);
    EXPECT_EQ(rec->chunk_skip, 100u);
    EXPECT_EQ(rec->chunk_bytes, 924u);
    // SD reply 1: copied, second run issued.
    std::int32_t sd_result = 0;
    rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    EXPECT_EQ(g_sd_sectors_requested.size(), 4u);
    EXPECT_EQ(g_sd_sectors_requested[2], 40u);
    EXPECT_EQ(g_sd_sectors_requested[3], 3u);
    EXPECT_EQ(rec->chunk_skip, 0u);
    EXPECT_EQ(rec->chunk_bytes, 1076u);
    // SD reply 2: done, the game's callback with the disc result.
    sd_result = 0;
    rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(ud, 0x80006000u);
    EXPECT_EQ(sd_result, 1);
    EXPECT_EQ(rec->in_use, 0u);
    EXPECT_EQ(ctx.sd_requests, 2u);
    EXPECT_EQ(ctx.sd_failures, 0u);
    EXPECT_EQ(std::memcmp(out + 16, expected.data(), 2000), 0);
    EXPECT_EQ(out[15], 0xEE);
    EXPECT_EQ(out[16 + 2000 + 16], 0xEE);
    std::vector<std::uint8_t> ours(expected);
    ours.insert(ours.end(), m.bytes.begin(), m.bytes.end());
    EXPECT_EQ(ctx.last_checksum, rt_checksum(ours.data(), static_cast<std::uint32_t>(ours.size())));

    // The virtual SD blob beside the runtime has a write the card is still
    // programming (BUG-05): the read's first chunk waits in a null round
    // trip instead of going out, and goes once the blob has seen the card
    // idle. Without savegame state of its own the runtime still waits.
    {
        // The blob's word, 32-bit addressable like everything the runtime reads.
        ctx.vsd_writing = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(low_out + 0x3000));
        std::uint32_t* writing = reinterpret_cast<std::uint32_t*>(static_cast<std::uintptr_t>(ctx.vsd_writing));
        *writing = 1;
        rt_host_ioctl_async = &CountWaitTrip;
        g_wait_trips = 0;
        g_sd_sectors_requested.clear();
        std::memset(out, 0xEE, 0x800);
        args[6] = 0x80005000;
        args[7] = 0x80006000;
        EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
        auto* waiting = reinterpret_cast<rt_pending*>(args[7]);
        di_result = 1;
        rt_on_di_complete(&ctx, &di_result, waiting, &cb, &ud);
        EXPECT_EQ(cb, 0u);
        EXPECT_EQ(waiting->phase, RT_PHASE_SD_WAIT);
        EXPECT_EQ(g_wait_trips, 1u);
        EXPECT_TRUE(g_sd_sectors_requested.empty());
        *writing = 0;
        std::int32_t trip = 0;
        rt_on_di_complete(&ctx, &trip, waiting, &cb, &ud);
        EXPECT_EQ(g_wait_trips, 1u);
        EXPECT_EQ(g_sd_sectors_requested.size(), 2u);
        if (g_sd_sectors_requested.size() == 2) EXPECT_EQ(g_sd_sectors_requested[0], 10u);
        sd_result = 0;
        rt_on_di_complete(&ctx, &sd_result, waiting, &cb, &ud);
        sd_result = 0;
        rt_on_di_complete(&ctx, &sd_result, waiting, &cb, &ud);
        EXPECT_EQ(cb, 0x80005000u);
        EXPECT_EQ(std::memcmp(out + 16, expected.data(), 2000), 0);
        ctx.vsd_writing = 0;
        rt_host_ioctl_async = nullptr;
    }

    // The same read into a buffer half its length is left to IOS: nothing
    // claimed, the game's callback kept, nothing written past the buffer.
    {
        const std::uint32_t redirected = ctx.redirected_reads;
        std::memset(out, 0xEE, 0x800);
        args[5] = 0x400;
        args[6] = 0x80005000;
        args[7] = 0x80006000;
        EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
        EXPECT_EQ(args[6], 0x80005000u);
        EXPECT_EQ(args[7], 0x80006000u);
        EXPECT_EQ(ctx.redirected_reads, redirected);
        for (const auto& p : ctx.pending) EXPECT_EQ(p.in_use, 0u);
        EXPECT_EQ(out[0x400], 0xEE);
        args[5] = 0x800;
    }

    // A long run whose sectors land 32-byte aligned in the game's buffer
    // is read straight there in one request; only the last partial sector
    // goes through the bounce buffer. Misaligned by 16 bytes, the same run
    // is fetched in RT_BOUNCE_BYTES chunks and copied, as before.
    std::vector<riftwii::Fragment> big = {{0, 100}};  // 51200 bytes
    riftwii::SdReplacement sdb;
    sdb.virtual_offset = 0x40000;
    EXPECT_TRUE(riftwii::place_on_fragments(big, 0, 40000, sdb.runs, error));
    EXPECT_TRUE(riftwii::build_payload(Pieces({}, {sdb}, {}), table_address, 0, 9, payload, error));
    std::memcpy(low_table, payload.data(), payload.size());
    struct LongRead {
        std::uint32_t misalign;
        int replies;
        std::vector<std::uint32_t> requests;  // (first sector, count) pairs
    };
    const LongRead long_reads[] = {
        {0, 2, {0, 78, 78, 1}},                    // 39936 bytes direct + 64 bytes bounced
        {16, 3, {0, 32, 32, 32, 64, 15}},          // 16384 + 16384 + 7232 bytes
    };
    for (const LongRead& lr : long_reads) {
        std::uint8_t* big_out = low_out + 0x1000 + RT_BOUNCE_BYTES + 0x100 + lr.misalign;  // 40000 bytes
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(low_out) % 32u, 0u);
        std::memset(big_out, 0xEE, 40000 + 32);
        di_cmd[1] = 40000;
        di_cmd[2] = 0x40000 >> 2;
        args[4] = reinterpret_cast<std::uintptr_t>(big_out);
        args[5] = 40000;
        args[6] = 0x80005000;
        args[7] = 0x80006000;
        g_sd_sectors_requested.clear();
        EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
        rec = reinterpret_cast<rt_pending*>(args[7]);
        di_result = 1;
        rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
        int replies = 0;
        while (cb == 0 && replies < 10) {
            sd_result = 0;
            rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
            ++replies;
        }
        EXPECT_EQ(replies, lr.replies);
        EXPECT_TRUE(g_sd_sectors_requested == lr.requests);
        EXPECT_EQ(std::memcmp(big_out, g_card, 40000), 0);
        for (int k = 0; k < 32; ++k) EXPECT_EQ(big_out[40000 + k], 0xEE);  // nothing written past the read
        EXPECT_EQ(cb, 0x80005000u);
    }

    // USB can only DMA into MEM2, in at most 64 sectors. Inspect just the
    // first chunk: these console addresses have no backing memory here.
    EXPECT_TRUE(riftwii::place_on_fragments(big, 0, 40000, sdb.runs, error, RT_KIND_USB));
    EXPECT_TRUE(riftwii::build_payload(Pieces({}, {sdb}, {}), table_address, 0, 9, payload, error));
    std::memcpy(low_table, payload.data(), payload.size());
    ctx.usb_fd = 11;
    rt_host_ioctlv_async = InspectUsbChunk;
    struct UsbTarget {
        std::uint32_t address;
        bool direct;
        std::uint32_t direct_sectors;  // when direct
    };
    const UsbTarget usb_targets[] = {
        {0x80010000u, false, 0},   // MEM1, cached
        {0xC0010000u, false, 0},   // MEM1, uncached
        {0x10010000u, true, 64},   // MEM2, physical
        {0x90010000u, true, 64},   // MEM2, cached
        {0xD0010000u, true, 64},   // MEM2, uncached
        {0x94000000u, false, 0},   // past MEM2
        {0x90010010u, false, 0},   // MEM2, unaligned
        {0x933DF000u, true, 8},    // 4 KiB below IOS's MEM2: only what fits
        {0x933DFE00u, true, 1},    // the last whole sector below IOS
        {0x933DFF00u, false, 0},   // less than a sector left below IOS
        {0x933E0000u, false, 0},   // IOS's MEM2 (d2x's IPC buffer)
        {0x93FFFE00u, false, 0},   // the top of MEM2, IOS's too
    };
    for (const UsbTarget& usb : usb_targets) {
        di_cmd[1] = 40000;
        di_cmd[2] = 0x40000 >> 2;
        args[4] = usb.address;
        args[5] = 40000;
        args[6] = 0x80005000;
        args[7] = 0x80006000;
        g_usb_target = 0;
        g_usb_sectors = 0;
        EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
        rec = reinterpret_cast<rt_pending*>(args[7]);
        di_result = 1;
        rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
        EXPECT_EQ(cb, 0u);
        EXPECT_EQ(rec->direct, usb.direct ? 1u : 0u);
        EXPECT_EQ(g_usb_target, usb.direct ? usb.address : rec->bounce);
        EXPECT_EQ(g_usb_sectors, usb.direct ? usb.direct_sectors : RT_BOUNCE_BYTES / RT_SECTOR_BYTES);
        EXPECT_EQ(rec->chunk_bytes, g_usb_sectors * RT_SECTOR_BYTES);
        rec->in_use = 0;  // no reply copies to the made-up destination
    }
    rt_host_ioctlv_async = FakeIoctlvAsync;

    // A refused request ends the read with a DI error for the game.
    ctx.ioctlv_async = 0;  // "unknown": every request is refused
    std::memset(out, 0xEE, 0x800);
    di_cmd[1] = 0x800;
    di_cmd[2] = (0x20000 - 16) >> 2;
    args[4] = reinterpret_cast<std::uintptr_t>(out);
    args[5] = 0x800;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_TRUE(riftwii::build_payload(Pieces({m}, {sdr}, {}), table_address, 0, 9, payload, error));
    std::memcpy(low_table, payload.data(), payload.size());
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(di_result, RT_DI_ERROR);
    EXPECT_EQ(ctx.sd_failures, 1u);
    EXPECT_EQ(rec->in_use, 0u);

    // A failed reply is asked for again, the same chunk, RT_READ_RETRIES
    // times; then the read ends with a DI error.
    ctx.ioctlv_async = 0x8019445C;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    g_sd_sectors_requested.clear();
    for (std::uint32_t k = 0; k < RT_READ_RETRIES; ++k) {
        sd_result = -5;
        rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
        EXPECT_EQ(cb, 0u);
    }
    EXPECT_EQ(g_sd_sectors_requested.size(), 2u * RT_READ_RETRIES);
    if (g_sd_sectors_requested.size() == 2u * RT_READ_RETRIES) {
        EXPECT_EQ(g_sd_sectors_requested[0], 10u);
        EXPECT_EQ(g_sd_sectors_requested[2 * RT_READ_RETRIES - 2], 10u);
    }
    sd_result = -5;
    rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(sd_result, RT_DI_ERROR);
    EXPECT_EQ(ctx.sd_failures, 2u + RT_READ_RETRIES);
    EXPECT_EQ(ctx.read_retries, RT_READ_RETRIES);
    EXPECT_EQ(rec->in_use, 0u);

    // A retry that is answered completes the read as if nothing happened.
    std::memset(out, 0xEE, 0x800);
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    sd_result = -5;
    rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    int replies = 0;
    while (cb == 0 && replies < 10) {
        sd_result = 0;
        rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
        ++replies;
    }
    EXPECT_EQ(sd_result, 1);
    EXPECT_EQ(std::memcmp(out + 16, expected.data(), 2000), 0);
    EXPECT_EQ(ctx.read_retries, RT_READ_RETRIES + 1u);

    // A failed disc read issues nothing.
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 2;
    g_sd_sectors_requested.clear();
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(di_result, 2);
    EXPECT_EQ(g_sd_sectors_requested.size(), 0u);

    // With the unhooked entry known, the game's failed read is issued again
    // as it asked (its offset and length, into its buffer); once answered,
    // the card's bytes are laid over it as usual.
    ctx.di_read_entry = 0x935D00AC;
    rt_host_ioctl_async = &FakeGameReadAsync;
    std::memset(out, 0xEE, 0x800);
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    const std::uint32_t retries_before_game = ctx.read_retries;
    g_game_reads.clear();
    di_result = 2;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    EXPECT_EQ(g_game_reads.size(), 3u);
    if (g_game_reads.size() == 3u) {
        EXPECT_EQ(g_game_reads[0], static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(out)));
        EXPECT_EQ(g_game_reads[1], (0x20000u - 16) >> 2);
        EXPECT_EQ(g_game_reads[2], 0x800u);
    }
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    replies = 0;
    while (cb == 0 && replies < 10) {
        sd_result = 0;
        rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
        ++replies;
    }
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(sd_result, 1);
    EXPECT_EQ(std::memcmp(out + 16, expected.data(), 2000), 0);
    EXPECT_EQ(ctx.read_retries, retries_before_game + 1u);

    // A drive that keeps failing: RT_READ_RETRIES more tries, then the
    // game gets the drive's own error and nothing is fetched from the card.
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    g_game_reads.clear();
    g_sd_sectors_requested.clear();
    for (std::uint32_t k = 0; k < RT_READ_RETRIES; ++k) {
        di_result = 2;
        rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
        EXPECT_EQ(cb, 0u);
    }
    di_result = 2;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(di_result, 2);
    EXPECT_EQ(g_game_reads.size(), 3u * RT_READ_RETRIES);
    EXPECT_EQ(g_sd_sectors_requested.size(), 0u);
    EXPECT_EQ(rec->in_use, 0u);
    ctx.di_read_entry = 0;
    rt_host_ioctl_async = nullptr;

    // The game on the SD card: the same read through d2x's /dev/sdio/sdhc
    // (sector numbers, READ ioctlv) gives the same bytes.
    ctx.sdio_sdhc = RT_SD_D2X;
    std::memset(out, 0xEE, 0x800);
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    g_sd_sectors_requested.clear();
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    replies = 0;
    while (cb == 0 && replies < 10) {
        sd_result = 0;
        rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
        ++replies;
    }
    EXPECT_EQ(replies, 2);
    EXPECT_EQ(g_sd_sectors_requested.size(), 4u);
    if (g_sd_sectors_requested.size() == 4u) {
        EXPECT_EQ(g_sd_sectors_requested[0], 10u);
        EXPECT_EQ(g_sd_sectors_requested[1], 2u);
        EXPECT_EQ(g_sd_sectors_requested[2], 40u);
        EXPECT_EQ(g_sd_sectors_requested[3], 3u);
    }
    EXPECT_EQ(sd_result, 1);
    EXPECT_EQ(std::memcmp(out + 16, expected.data(), 2000), 0);
    EXPECT_EQ(out[16 + 2000], 0x5A);
    ctx.sdio_sdhc = 1;

    // The same file on the USB drive: USB runs go to d2x's /dev/usb2
    // (usb_fd, the UMS read ioctl) whatever the card's mode is.
    std::vector<riftwii::PlacedRun> usb_runs;
    EXPECT_TRUE(riftwii::place_on_fragments(frags, 100, 2000, usb_runs, error, RT_KIND_USB));
    EXPECT_EQ(usb_runs.size(), 2u);
    riftwii::SdReplacement usbr;
    usbr.virtual_offset = 0x20000;
    usbr.runs = usb_runs;
    std::vector<std::uint8_t> usb_payload;
    riftwii::PayloadPieces usb_pieces = Pieces({m}, {usbr}, {});
    EXPECT_TRUE(usb_pieces.needs_usb());
    EXPECT_TRUE(riftwii::build_payload(usb_pieces, table_address, 0, 9, usb_payload, error));
    EXPECT_EQ(rt_read_entry(reinterpret_cast<const rt_header*>(usb_payload.data()), 0).kind,
              static_cast<std::uint32_t>(RT_KIND_USB));
    EXPECT_EQ(rt_read_entry(reinterpret_cast<const rt_header*>(usb_payload.data()), 0).skip, 100ull);
    std::memcpy(low_table, usb_payload.data(), usb_payload.size());
    ctx.usb_fd = 11;
    const std::uint32_t requests_before = ctx.sd_requests;
    std::memset(out, 0xEE, 0x800);
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    g_sd_sectors_requested.clear();
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    replies = 0;
    while (cb == 0 && replies < 10) {
        sd_result = 0;
        rt_on_di_complete(&ctx, &sd_result, rec, &cb, &ud);
        ++replies;
    }
    EXPECT_EQ(replies, 2);
    EXPECT_EQ(g_sd_sectors_requested.size(), 4u);
    if (g_sd_sectors_requested.size() == 4u) {
        EXPECT_EQ(g_sd_sectors_requested[0], 10u);
        EXPECT_EQ(g_sd_sectors_requested[2], 40u);
    }
    EXPECT_EQ(sd_result, 1);
    EXPECT_EQ(ctx.sd_requests, requests_before + 2);
    EXPECT_EQ(std::memcmp(out + 16, expected.data(), 2000), 0);
    EXPECT_EQ(out[16 + 2000], 0x5A);
    // No USB device handed over: the read fails instead of asking the card.
    ctx.usb_fd = 0xFFFFFFFFu;
    const std::uint32_t failures_before = ctx.sd_failures;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    g_sd_sectors_requested.clear();
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_TRUE(ctx.sd_failures > failures_before);
    EXPECT_EQ(g_sd_sectors_requested.size(), 0u);
    EXPECT_EQ(rec->in_use, 0u);
    std::memcpy(low_table, payload.data(), payload.size());
    rt_host_ioctlv_async = nullptr;

    // DISC runs: a 100-byte range at partition byte 0x7005 relocated to
    // 0x60000, in a read of 0x80 bytes at 0x60000 (so 100 disc bytes then
    // a 28-byte gap). The runtime issues a DVDLowRead of the 32-byte
    // aligned span [0x7000, 0x7080) into the bounce buffer through the
    // unhooked entry, on the game's DI fd.
    riftwii::DiscReplacement dr;
    dr.virtual_offset = 0x60000;
    dr.disc_offset = 0x7005;
    dr.length = 100;
    EXPECT_TRUE(riftwii::build_payload(Pieces({}, {}, {dr}), table_address, 0, 9, payload, error));
    std::memcpy(low_table, payload.data(), payload.size());
    ctx.di_read_entry = 0x935D00AC;
    rt_host_ioctl_async = &FakeIoctlAsync;
    g_disc_requests.clear();
    std::memset(out, 0xEE, 0x800);
    di_cmd[1] = 0x80;
    di_cmd[2] = 0x60000 >> 2;
    args[4] = reinterpret_cast<std::uintptr_t>(out);
    args[5] = 0x80;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    EXPECT_EQ(ctx.di_fd, 3u);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    EXPECT_EQ(rec->phase, RT_PHASE_DISC_RUN);
    EXPECT_EQ(g_disc_requests.size(), 2u);
    EXPECT_EQ(g_disc_requests[0], 0x7000u >> 2);  // word offset of the aligned start
    EXPECT_EQ(g_disc_requests[1], 0x80u);         // 5 + 100 = 105 bytes, rounded to 32
    EXPECT_EQ(rec->chunk_skip, 5u);
    EXPECT_EQ(rec->chunk_bytes, 100u);
    di_result = 1;  // the drive's reply
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(di_result, 1);
    for (std::uint32_t k = 0; k < 100; ++k) {
        if (out[k] != static_cast<std::uint8_t>((0x7005 + k) * 3)) {
            EXPECT_TRUE(false);
            break;
        }
    }
    EXPECT_EQ(out[100], 0xEE);  // beyond the DISC run: untouched (not a virtual read)
    EXPECT_EQ(ctx.disc_requests, 1u);
    EXPECT_EQ(ctx.disc_failures, 0u);

    // DISC sources retain their full 64-bit partition byte offset until the
    // /dev/di command is encoded in words. This address is above 4 GiB but
    // below the 16 GiB (32-bit word) command limit.
    constexpr std::uint64_t kHighDiscSource = 0x100007005ull;
    constexpr std::uint32_t kHighDiscWord = 0x40001C00u;
    dr.disc_offset = kHighDiscSource;
    EXPECT_TRUE(riftwii::build_payload(Pieces({}, {}, {dr}), table_address, 0, 9, payload, error));
    std::memcpy(low_table, payload.data(), payload.size());
    g_disc_requests.clear();
    std::memset(out, 0xEE, 0x800);
    di_cmd[1] = 0x80;
    di_cmd[2] = 0x60000 >> 2;
    args[4] = reinterpret_cast<std::uintptr_t>(out);
    args[5] = 0x80;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    EXPECT_EQ(rec->phase, RT_PHASE_DISC_RUN);
    EXPECT_EQ(g_disc_requests.size(), 2u);
    EXPECT_EQ(g_disc_requests[0], kHighDiscWord);
    EXPECT_EQ(g_disc_requests[1], 0x80u);
    EXPECT_EQ(rec->chunk_skip, 5u);
    EXPECT_EQ(rec->chunk_bytes, 100u);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(di_result, 1);
    for (std::uint32_t k = 0; k < 100; ++k) {
        if (out[k] != static_cast<std::uint8_t>(((kHighDiscWord << 2) + 5u + k) * 3u)) {
            EXPECT_TRUE(false);
            break;
        }
    }

    // An entry that would cross the 16 GiB byte boundary cannot be encoded
    // in the DI word field. It completes with the normal DI error rather
    // than issuing a wrapped read.
    dr.disc_offset = (std::uint64_t(1) << 34) - 16;
    dr.length = 32;
    EXPECT_TRUE(riftwii::build_payload(Pieces({}, {}, {dr}), table_address, 0, 9, payload, error));
    std::memcpy(low_table, payload.data(), payload.size());
    g_disc_requests.clear();
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    const std::uint32_t failures_before_range = ctx.disc_failures;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(di_result, RT_DI_ERROR);
    EXPECT_EQ(g_disc_requests.size(), std::size_t(0));
    EXPECT_EQ(ctx.disc_failures, failures_before_range + 1u);
    EXPECT_EQ(rec->in_use, 0u);

    // The drive's error is passed to the game as it is.
    dr.disc_offset = 0x7005;
    dr.length = 100;
    EXPECT_TRUE(riftwii::build_payload(Pieces({}, {}, {dr}), table_address, 0, 9, payload, error));
    std::memcpy(low_table, payload.data(), payload.size());
    const std::uint32_t failures_before_drive = ctx.disc_failures;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0u);
    for (std::uint32_t k = 0; k < RT_READ_RETRIES; ++k) {
        di_result = 4;  // e.g. a timeout: asked for again
        rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
        EXPECT_EQ(cb, 0u);
    }
    di_result = 4;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(di_result, 4);
    EXPECT_EQ(ctx.disc_failures, failures_before_drive + 1u + RT_READ_RETRIES);
    EXPECT_EQ(rec->in_use, 0u);
    rt_host_ioctl_async = nullptr;
}

static void TestPayloadTableFormats() {
    riftwii::PayloadPieces pieces;
    riftwii::MemReplacement memory;
    memory.virtual_offset = 1;
    memory.bytes = {1, 2, 3, 4};
    pieces.mem.push_back(memory);
    rt_entry ready{};
    ready.vstart = 0x100000001ull;
    ready.source = UINT32_MAX;
    ready.kind = RT_KIND_USB;
    ready.length = 10;
    ready.skip = 511;
    pieces.entries.push_back(ready);
    std::vector<std::uint8_t> payload;
    std::string error;
    EXPECT_TRUE(riftwii::build_payload(pieces, 0x90000000, 42, 9, payload, error));
    const auto* table = reinterpret_cast<const rt_header*>(payload.data());
    EXPECT_EQ(table->entry_bytes, RT_ENTRY_COMPACT);
    EXPECT_EQ(rt_validate(table, payload.size()), RT_OK);
    const std::size_t compact_bytes = rt_table_bytes(2, RT_ENTRY_COMPACT);
    EXPECT_EQ(payload.size(), compact_bytes + 32);
    EXPECT_EQ(rt_read_entry(table, 0).source, 0x90000000ull + compact_bytes);
    EXPECT_EQ(rt_read_entry(table, 1).vstart, ready.vstart);
    EXPECT_EQ(rt_read_entry(table, 1).source, ready.source);

    // A single wide source switches the table's stride before owned bytes
    // are assigned addresses. Rebase the same payload as the installer does.
    pieces.entries[0].source = 0x100000000ull;
    pieces.entries[0].kind = RT_KIND_DISC;
    pieces.entries[0].skip = 0;
    std::size_t planned_bytes = 0;
    for (std::uint32_t address : {0u, 0x90000000u}) {
        EXPECT_TRUE(riftwii::build_payload(pieces, address, 42, 9, payload, error));
        table = reinterpret_cast<const rt_header*>(payload.data());
        EXPECT_EQ(table->entry_bytes, RT_ENTRY_WIDE);
        EXPECT_EQ(rt_validate(table, payload.size()), RT_OK);
        const std::size_t wide_bytes = (rt_table_bytes(2, RT_ENTRY_WIDE) + 31) & ~std::size_t(31);
        EXPECT_EQ(rt_read_entry(table, 0).source, std::uint64_t(address) + wide_bytes);
        EXPECT_EQ(rt_read_entry(table, 1).source, 0x100000000ull);
        EXPECT_EQ(payload[wide_bytes], 1u);
        if (address == 0) planned_bytes = payload.size();
        EXPECT_EQ(payload.size(), planned_bytes);
    }
    pieces.entries[0].source = 100;
    pieces.entries[0].vstart = 0x400000000ull;
    EXPECT_TRUE(riftwii::build_payload(pieces, 0x90000000, 0, 0, payload, error));
    table = reinterpret_cast<const rt_header*>(payload.data());
    EXPECT_EQ(table->entry_bytes, RT_ENTRY_WIDE);
    EXPECT_EQ(rt_read_entry(table, 1).vstart, 0x400000000ull);
    EXPECT_EQ(rt_validate(table, payload.size()), RT_OK);

    // Byte-length additions must fail before wrapping a virtual address.
    pieces.entries[0].vstart = UINT64_MAX - 4;
    EXPECT_FALSE(riftwii::build_payload(pieces, 0, 0, 0, payload, error));
    riftwii::SdReplacement sectors;
    sectors.virtual_offset = UINT64_MAX - 4;
    sectors.runs = {{RT_KIND_SD, 10, 20, 0}};
    pieces = {};
    pieces.sd.push_back(sectors);
    EXPECT_FALSE(riftwii::build_payload(pieces, 0, 0, 0, payload, error));

    // Even an artificial payload above the Wii address window preserves
    // the full source instead of truncating its high word.
    EXPECT_TRUE(riftwii::build_mem_payload({memory}, UINT32_MAX - 15, 0, payload, error));
    table = reinterpret_cast<const rt_header*>(payload.data());
    EXPECT_EQ(table->entry_bytes, RT_ENTRY_WIDE);
    EXPECT_EQ(rt_read_entry(table, 0).source, std::uint64_t(UINT32_MAX - 15) + 64);
    EXPECT_EQ(rt_validate(table, payload.size()), RT_OK);
}

static void TestPayloadAndRedirect() {
    // Two replacements, given out of order; the table must come out sorted.
    riftwii::MemReplacement a, b;
    a.virtual_offset = 0x5F0FDBF0;  // like /hbm/home.csv
    a.bytes.assign(3610, 0x41);
    b.virtual_offset = 0x1000;
    b.bytes = {1, 2, 3, 4, 5};
    std::vector<std::uint8_t> payload;
    std::string error;
    EXPECT_TRUE(riftwii::build_mem_payload({a, b}, 0x935D2000, 7, payload, error));
    const auto* header = reinterpret_cast<const rt_header*>(payload.data());
    EXPECT_EQ(header->entry_count, 2u);
    EXPECT_EQ(header->tag, 7ull);
    EXPECT_EQ(rt_validate(header, payload.size()), RT_OK);
    const rt_entry entries[] = {rt_read_entry(header, 0), rt_read_entry(header, 1)};
    EXPECT_EQ(entries[0].vstart, 0x1000ull);
    EXPECT_EQ(entries[0].length, 5ull);
    EXPECT_EQ(entries[0].kind, static_cast<std::uint32_t>(RT_KIND_MEM));
    EXPECT_EQ(entries[1].vstart, 0x5F0FDBF0ull);
    EXPECT_EQ(entries[1].length, 3610ull);
    // Sources point into the payload at 32-byte aligned data.
    const std::size_t table_bytes = (rt_table_bytes(2, RT_ENTRY_COMPACT) + 31) & ~std::size_t(31);
    EXPECT_EQ(entries[0].source, 0x935D2000ull + table_bytes);
    EXPECT_EQ(entries[1].source, 0x935D2000ull + table_bytes + 32);
    EXPECT_EQ(payload[table_bytes], 1);
    EXPECT_EQ(payload[table_bytes + 32], 0x41);
    EXPECT_EQ(payload.size(), table_bytes + 32 + 3616);

    // A replacement already in memory (the FST) points there and takes no
    // room in the payload.
    riftwii::MemReplacement fst = a;
    fst.in_place = 0x817CC740;
    EXPECT_TRUE(riftwii::build_mem_payload({fst, b}, 0x935D2000, 7, payload, error));
    header = reinterpret_cast<const rt_header*>(payload.data());
    EXPECT_EQ(rt_validate(header, payload.size()), RT_OK);
    EXPECT_EQ(rt_read_entry(header, 0).source, 0x935D2000ull + table_bytes);
    EXPECT_EQ(rt_read_entry(header, 1).source, 0x817CC740ull);
    EXPECT_EQ(rt_read_entry(header, 1).length, 3610ull);
    EXPECT_EQ(payload.size(), table_bytes + 32);

    // Ready-made entries (the XML compiler's output) merge with the rest;
    // a MEM entry there has no bytes and is refused.
    riftwii::PayloadPieces mixed;
    mixed.mem = {b};
    rt_entry ready{};
    ready.vstart = 0x3000;
    ready.length = 0x100;
    ready.source = 0x2000;
    ready.kind = RT_KIND_DISC;
    mixed.entries.push_back(ready);
    ready.vstart = 0x2000;
    ready.length = 0x40;
    ready.source = 77;
    ready.skip = 5;
    ready.kind = RT_KIND_SD;
    mixed.entries.push_back(ready);
    EXPECT_TRUE(mixed.needs_sd());
    EXPECT_TRUE(riftwii::build_payload(mixed, 0x935D2000, 1, 4, payload, error));
    header = reinterpret_cast<const rt_header*>(payload.data());
    EXPECT_EQ(header->entry_count, 3u);
    EXPECT_EQ(header->sdio_fd, 4u);
    EXPECT_EQ(rt_read_entry(header, 0).kind, static_cast<std::uint32_t>(RT_KIND_MEM));
    EXPECT_EQ(rt_read_entry(header, 1).kind, static_cast<std::uint32_t>(RT_KIND_SD));
    EXPECT_EQ(rt_read_entry(header, 1).skip, 5ull);
    EXPECT_EQ(rt_read_entry(header, 2).kind, static_cast<std::uint32_t>(RT_KIND_DISC));
    ready.kind = RT_KIND_MEM;
    mixed.entries.push_back(ready);
    EXPECT_FALSE(riftwii::build_payload(mixed, 0x935D2000, 1, 4, payload, error));

    // Rejections.
    riftwii::MemReplacement empty;
    empty.virtual_offset = 0x9000;
    EXPECT_FALSE(riftwii::build_mem_payload({empty}, 0x935D2000, 0, payload, error));
    EXPECT_FALSE(riftwii::build_mem_payload({}, 0x935D2000, 0, payload, error));
    riftwii::MemReplacement c = b;
    c.virtual_offset = 0x1002;  // overlaps b
    EXPECT_FALSE(riftwii::build_mem_payload({b, c}, 0x935D2000, 0, payload, error));

    // Now drive the runtime against a copy of the payload placed below
    // 4 GiB (the runtime dereferences 32-bit MEM sources and table pointer).
    std::uint8_t* low = LowBuffer(0x30000);
    if (!low) {
        std::cerr << "note: no 32-bit addressable buffer on this host, skipping the redirect drive" << std::endl;
        g_skipped = true;
        return;
    }
    std::uint8_t* out = low;                 // the game's 0x20-byte destination
    std::uint8_t* table_copy = low + 0x1000;  // payload with real MEM sources
    const std::uint32_t table_address = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(table_copy));
    EXPECT_TRUE(riftwii::build_mem_payload({b}, table_address, 0, payload, error));
    std::memcpy(table_copy, payload.data(), payload.size());
    EXPECT_EQ(rt_validate(reinterpret_cast<const rt_header*>(table_copy), payload.size()), RT_OK);

    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.table = table_address;
    ctx.complete_entry = 0x935D0100;

    // A read of 0x20 bytes at 0xFF0 (word 0x3FC) covers [0xFF0, 0x1010): a
    // passthrough gap, the 5 replaced bytes, then a gap.
    std::memset(out, 0xEE, 0x20);
    std::uint32_t di_cmd[8] = {0x71000000, 0x20, 0x3FC, 0, 0, 0, 0, 0};
    std::uintptr_t args[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(di_cmd), 0x20,
                              reinterpret_cast<std::uintptr_t>(out), 0x20, 0x80005000, 0x80006000};
    std::uint32_t result = 0;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    EXPECT_EQ(ctx.redirected_reads, 1u);
    EXPECT_EQ(args[6], 0x935D0100u);  // our completion entry replaced the callback
    auto* rec = reinterpret_cast<rt_pending*>(args[7]);
    EXPECT_TRUE(rec == &ctx.pending[0]);
    EXPECT_EQ(rec->in_use, 1u);
    EXPECT_EQ(rec->callback, 0x80005000u);
    EXPECT_EQ(rec->user_data, 0x80006000u);
    EXPECT_EQ(rec->length, 0x20u);
    EXPECT_EQ(rec->word_offset, 0x3FCu);

    // The "disc" read completed: the runtime rewrites the replaced run only.
    std::uintptr_t cb = 0, ud = 0;
    std::int32_t di_result = 1;
    ctx.flags = RT_FLAG_GECKO;  // the checksum diagnostics run only when reporting is on
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(di_result, 1);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(ud, 0x80006000u);
    EXPECT_EQ(rec->in_use, 0u);
    EXPECT_EQ(out[0x0F], 0xEE);
    EXPECT_EQ(out[0x10], 1);
    EXPECT_EQ(out[0x14], 5);
    EXPECT_EQ(out[0x15], 0xEE);
    EXPECT_EQ(ctx.last_checksum, rt_checksum(b.bytes.data(), 5));
    EXPECT_EQ(ctx.completions, 1u);

    // A failed disc read is passed on untouched.
    std::memset(out, 0xEE, 0x20);
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = -4;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(di_result, -4);
    EXPECT_EQ(out[0x10], 0xEE);
    EXPECT_EQ(rec->in_use, 0u);

    // A read that misses the table is not redirected.
    di_cmd[2] = 0x2000 >> 2;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    EXPECT_EQ(args[6], 0x80005000u);
    EXPECT_EQ(ctx.redirected_reads, 2u);

    // With every record busy the read passes through and is counted.
    for (auto& p : ctx.pending) p.in_use = 1;
    di_cmd[2] = 0x3FC;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    EXPECT_EQ(args[6], 0x80005000u);
    EXPECT_EQ(ctx.pending_overflow, 1u);
    for (auto& p : ctx.pending) p.in_use = 0;

    // Virtual window: a read at word 0x80000000 of 0x40 bytes over a table
    // that covers only the first 5 bytes there. The command block's offset
    // is rewritten to 0 before the disc sees it; on completion the MEM run
    // is copied and the rest of the buffer zeroed rather than left as the
    // disc's bytes.
    riftwii::MemReplacement v;
    v.virtual_offset = riftwii::kVirtualWindowStart;
    v.bytes = {9, 8, 7, 6, 5};
    std::uint8_t* vtable = low + 0x4000;
    const std::uint32_t vtable_address = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(vtable));
    EXPECT_TRUE(riftwii::build_mem_payload({v}, vtable_address, 0, payload, error));
    std::memcpy(vtable, payload.data(), payload.size());
    ctx.table = vtable_address;
    ctx.virtual_start_words = 0x80000000u;
    std::uint8_t* vout = low + 0x100;
    std::memset(vout, 0xEE, 0x40);
    std::uint32_t vcmd[8] = {0x71000000, 0x40, 0x80000000u, 0, 0, 0, 0, 0};
    std::uintptr_t vargs[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(vcmd), 0x20,
                               reinterpret_cast<std::uintptr_t>(vout), 0x40, 0x80005000, 0x80006000};
    EXPECT_EQ(rt_on_ioctl_async(&ctx, vargs, &result), 0);
    EXPECT_EQ(vcmd[2], 0u);  // the drive is asked for the partition start
    EXPECT_EQ(ctx.virtual_reads, 1u);
    rec = reinterpret_cast<rt_pending*>(vargs[7]);
    EXPECT_EQ(rec->is_virtual, 1u);
    EXPECT_EQ(rec->word_offset, 0x80000000u);  // the record keeps the virtual offset for the lookup
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(vout[0], 9);
    EXPECT_EQ(vout[4], 5);
    EXPECT_EQ(vout[5], 0);     // virtual gap: zero, not the disc's 0xEE
    EXPECT_EQ(vout[0x3F], 0);
    EXPECT_EQ(cb, 0x80005000u);

    // The stand-in read at the partition start failing changes nothing:
    // every byte comes from the table, so the game gets success.
    std::memset(vout, 0xEE, 0x40);
    vcmd[2] = 0x80000000u;
    vargs[6] = 0x80005000;
    vargs[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, vargs, &result), 0);
    rec = reinterpret_cast<rt_pending*>(vargs[7]);
    EXPECT_EQ(rec->is_virtual, 1u);
    di_result = 2;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(di_result, 1);
    EXPECT_EQ(vout[0], 9);
    EXPECT_EQ(vout[5], 0);

    // DVDLowSeek has no data callback to redirect, but games can seek to a
    // resized/created virtual file before they read it.  Keep that async IOS
    // request intact while directing the impossible virtual address at word
    // zero.  A physical dual-layer address below the virtual window remains
    // a real drive seek.
    std::uint32_t seek_cmd[8] = {0xAB000000, 0, 0x80000010u, 0, 0, 0, 0, 0};
    std::uintptr_t seek_args[8] = {3, 0xAB, reinterpret_cast<std::uintptr_t>(seek_cmd), 0x20,
                                   0, 0, 0x80005000, 0x80006000};
    // Through the dispatcher the trampoline calls: a seek must reach the
    // DI hook, not the savegame path.
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC_IOCTL, seek_args, &result), 0);
    EXPECT_EQ(seek_cmd[2], 0u);
    seek_cmd[2] = 0x80000010u;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, seek_args, &result), 0);
    EXPECT_EQ(seek_cmd[2], 0u);
    EXPECT_EQ(seek_args[6], 0x80005000u);  // the hook did not call or replace it
    EXPECT_EQ(seek_args[7], 0x80006000u);

    seek_cmd[2] = 0x7ED37FFFu;  // nominal physical dual-layer range, below virtual_start_words
    EXPECT_EQ(rt_on_ioctl_async(&ctx, seek_args, &result), 0);
    EXPECT_EQ(seek_cmd[2], 0x7ED37FFFu);

    seek_cmd[0] = 0xAC000000;  // malformed command block: leave it alone
    seek_cmd[2] = 0x80000010u;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, seek_args, &result), 0);
    EXPECT_EQ(seek_cmd[2], 0x80000010u);
    seek_cmd[0] = 0xAB000000;
    seek_args[3] = 0x1C;       // malformed command size: leave it alone
    EXPECT_EQ(rt_on_ioctl_async(&ctx, seek_args, &result), 0);
    EXPECT_EQ(seek_cmd[2], 0x80000010u);
    seek_args[1] = 0xAC;       // another DI request carrying seek-shaped input is not a seek
    seek_args[3] = 0x20;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, seek_args, &result), 0);
    EXPECT_EQ(seek_cmd[2], 0x80000010u);

    // Below the window a gap still means "the disc's bytes".
    std::memset(vout, 0xEE, 0x40);
    vcmd[2] = 0x3FC;
    vargs[6] = 0x80005000;
    vargs[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, vargs, &result), 0);
    EXPECT_EQ(vcmd[2], 0x3FCu);
    EXPECT_EQ(vargs[6], 0x80005000u);  // nothing of the table there: passed through

    // With the card's device there, a read the table serves whole never
    // reaches the drive (a disc with the mod's files on it would not seek
    // at all): a null round trip on the card's device starts it instead.
    rt_host_ioctl_async = &NullTripAsync;
    ctx.sdio_fd = 9;
    ctx.sdio_sdhc = 1;
    g_null_trips = 0;
    std::memset(vout, 0xEE, 0x40);
    vcmd[2] = 0x80000000u;
    vargs[6] = 0x80005000;
    vargs[7] = 0x80006000;
    result = 0xFFFF;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, vargs, &result), 1);  // answered: the drive never sees it
    EXPECT_EQ(result, 0u);
    EXPECT_EQ(vcmd[2], 0x80000000u);  // the game's command is left alone
    EXPECT_EQ(vargs[6], 0x80005000u);
    EXPECT_EQ(g_null_trips, 1u);
    rec = g_null_record;
    EXPECT_TRUE(rec != nullptr);
    if (rec != nullptr) {
        EXPECT_EQ(rec->phase, static_cast<std::uint32_t>(RT_PHASE_NO_DRIVE));
        di_result = 0;  // GETSTATUS's answer
        rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
        EXPECT_EQ(cb, 0x80005000u);
        EXPECT_EQ(ud, 0x80006000u);
        EXPECT_EQ(di_result, 1);
        EXPECT_EQ(vout[0], 9);
        EXPECT_EQ(vout[4], 5);
        EXPECT_EQ(vout[5], 0);
        EXPECT_EQ(rec->in_use, 0u);
    }
    // Below the window, a read inside the replaced bytes: whole, no drive.
    ctx.table = table_address;
    std::memset(out, 0xEE, 0x20);
    di_cmd[1] = 4;
    di_cmd[2] = 0x1000 >> 2;
    args[5] = 4;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 1);
    EXPECT_EQ(g_null_trips, 2u);
    rec = g_null_record;
    if (rec != nullptr) {
        di_result = 0;
        rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
        EXPECT_EQ(di_result, 1);
        EXPECT_EQ(cb, 0x80005000u);
        EXPECT_EQ(out[0], 1);
        EXPECT_EQ(out[3], 4);
        EXPECT_EQ(out[4], 0xEE);  // past the read
    }
    // A read that needs the disc's own bytes too still goes to the drive.
    di_cmd[1] = 0x20;
    di_cmd[2] = 0x3FC;
    args[5] = 0x20;
    args[6] = 0x80005000;
    args[7] = 0x80006000;
    EXPECT_EQ(rt_on_ioctl_async(&ctx, args, &result), 0);
    EXPECT_EQ(args[6], 0x935D0100u);
    EXPECT_EQ(g_null_trips, 2u);
    rec = reinterpret_cast<rt_pending*>(args[7]);
    di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(di_result, 1);
    rt_host_ioctl_async = nullptr;
    ctx.sdio_fd = 0;
    ctx.sdio_sdhc = 0;

    TestSdChain(low + 0x8000, low + 0x9000);
}

static void TestVirtualWindow() {
    // A tiny Wii FST: root, dir "hbm", files "home.csv" (3610 bytes at 0x1000)
    // and "config.txt" (35 bytes at 0x2000).
    Bytes image;
    auto put_entry = [&](std::uint8_t flags, std::uint32_t name_off, std::uint32_t a, std::uint32_t b) {
        const std::size_t at = image.size();
        image.resize(at + 12);
        image[at] = flags;
        image[at + 1] = static_cast<std::uint8_t>(name_off >> 16);
        image[at + 2] = static_cast<std::uint8_t>(name_off >> 8);
        image[at + 3] = static_cast<std::uint8_t>(name_off);
        Put32(image, at + 4, a);
        Put32(image, at + 8, b);
    };
    put_entry(1, 0, 0, 4);         // root: 4 entries
    put_entry(1, 0, 0, 4);         // hbm/: parent 0, next 4
    put_entry(0, 4, 0x1000 >> 2, 3610);   // home.csv
    put_entry(0, 13, 0x2000 >> 2, 35);    // config.txt
    const char names[] = "hbm\0home.csv\0config.txt\0";
    image.insert(image.end(), names, names + sizeof(names) - 1);

    riftwii::Fst fst;
    std::string error;
    EXPECT_TRUE(riftwii::Fst::parse(image.data(), image.size(), true, fst, error));

    riftwii::VirtualFile grown;
    grown.disc_path = "/hbm/home.csv";
    grown.bytes.assign(5000, 0x42);
    riftwii::VirtualFile tiny;
    tiny.disc_path = "/hbm/config.txt";
    tiny.bytes = {1, 2, 3};
    riftwii::VirtualFile on_card;  // config.txt again would collide; use home.csv's neighbour
    std::vector<riftwii::MemReplacement> reps;
    std::vector<riftwii::SdReplacement> sd_reps;
    std::vector<riftwii::DiscReplacement> disc_reps;
    std::uint64_t end = riftwii::kVirtualWindowStart;
    EXPECT_TRUE(riftwii::plan_virtual_window(fst, {grown, tiny}, reps, sd_reps, disc_reps, end, error));
    EXPECT_EQ(reps.size(), 2u);
    EXPECT_EQ(sd_reps.size(), 0u);
    EXPECT_EQ(reps[0].virtual_offset, riftwii::kVirtualWindowStart);
    EXPECT_EQ(reps[0].bytes.size(), 5024u);  // padded to 32
    EXPECT_EQ(reps[0].bytes[4999], 0x42);
    EXPECT_EQ(reps[0].bytes[5000], 0);
    EXPECT_EQ(reps[1].virtual_offset, riftwii::kVirtualWindowStart + 5024);
    EXPECT_EQ(reps[1].bytes.size(), 32u);
    EXPECT_EQ(end, riftwii::kVirtualWindowStart + 5056);
    const std::uint32_t h = fst.find("/hbm/home.csv");
    EXPECT_EQ(fst.entries()[h].offset, riftwii::kVirtualWindowStart);
    EXPECT_EQ(fst.entries()[h].size, 5000u);
    const std::uint32_t c = fst.find("/hbm/config.txt");
    EXPECT_EQ(fst.entries()[c].size, 3u);

    // The rewritten table serialises with the >> 2 encoding of an 8 GiB offset.
    Bytes out;
    EXPECT_TRUE(fst.serialize(out, error));
    EXPECT_EQ(out.size(), image.size());
    EXPECT_EQ(out[2 * 12 + 4], 0x80);  // word 0x80000000
    EXPECT_EQ(out[2 * 12 + 5], 0x00);

    // Unknown path / directory are refused; the table is left as it was.
    riftwii::VirtualFile bad;
    bad.disc_path = "/nope";
    bad.bytes = {1};
    EXPECT_FALSE(riftwii::plan_virtual_window(fst, {bad}, reps, sd_reps, disc_reps, end, error));
    bad.disc_path = "/hbm";
    EXPECT_FALSE(riftwii::plan_virtual_window(fst, {bad}, reps, sd_reps, disc_reps, end, error));
    // A 0-byte file is an entry of size 0 with nothing to serve, and takes
    // no room in the window.
    bad.disc_path = "/hbm/config.txt";
    bad.bytes.clear();
    {
        const std::size_t before = reps.size();
        const std::uint64_t at = end;
        EXPECT_TRUE(riftwii::plan_virtual_window(fst, {bad}, reps, sd_reps, disc_reps, end, error));
        EXPECT_EQ(reps.size(), before);
        EXPECT_EQ(end, at);
        EXPECT_EQ(fst.entries()[fst.find("/hbm/config.txt")].size, 0u);
    }

    // An SD-backed file takes a slot the same way; its size is the runs' total.
    riftwii::VirtualFile card;
    card.disc_path = "/hbm/config.txt";
    std::vector<riftwii::Fragment> frags = {{100, 3}};
    EXPECT_TRUE(riftwii::place_on_fragments(frags, 0, 1300, card.sd_runs, error));
    EXPECT_EQ(card.size(), 1300ull);
    riftwii::Fst fst2;
    EXPECT_TRUE(riftwii::Fst::parse(image.data(), image.size(), true, fst2, error));
    reps.clear();
    end = riftwii::kVirtualWindowStart;
    EXPECT_TRUE(riftwii::plan_virtual_window(fst2, {grown, card}, reps, sd_reps, disc_reps, end, error));
    EXPECT_EQ(reps.size(), 1u);
    EXPECT_EQ(sd_reps.size(), 1u);
    EXPECT_EQ(sd_reps[0].virtual_offset, riftwii::kVirtualWindowStart + 5024);
    EXPECT_EQ(sd_reps[0].runs[0].source, 100ull);
    EXPECT_EQ(fst2.entries()[c].size, 1300u);
    EXPECT_EQ(fst2.entries()[c].offset, riftwii::kVirtualWindowStart + 5024);
    EXPECT_EQ(end, riftwii::kVirtualWindowStart + 5024 + 1312);


    // The payload builder accepts window offsets and the walker resolves them.
    std::vector<std::uint8_t> payload;
    EXPECT_TRUE(riftwii::build_payload(Pieces(reps, sd_reps, disc_reps), 0x935C0000, 0, 4, payload, error));
    const auto* header = reinterpret_cast<const rt_header*>(payload.data());
    EXPECT_EQ(rt_validate(header, payload.size()), RT_OK);
    rt_run runs[4];
    std::uint32_t n = 0;
    EXPECT_EQ(rt_lookup(header, riftwii::kVirtualWindowStart + 5000, 64, runs, 4, &n), RT_OK);
    EXPECT_EQ(n, 2u);  // 24 bytes of padding from the MEM entry, then 40 of the SD file
    EXPECT_EQ(runs[0].kind, static_cast<std::uint32_t>(RT_KIND_MEM));
    EXPECT_EQ(runs[0].length, 24ull);
    EXPECT_EQ(runs[1].kind, static_cast<std::uint32_t>(RT_KIND_SD));
    EXPECT_EQ(runs[1].length, 40ull);
    EXPECT_EQ(runs[1].source, 100ull);
    // Past the SD file's end the window is a gap the runtime zero-fills.
    EXPECT_EQ(rt_lookup(header, riftwii::kVirtualWindowStart + 5024 + 1280, 64, runs, 4, &n), RT_OK);
    EXPECT_EQ(n, 2u);
    EXPECT_EQ(runs[0].length, 20ull);
    EXPECT_EQ(runs[1].kind, static_cast<std::uint32_t>(RT_KIND_PASSTHROUGH));
    EXPECT_EQ(runs[1].length, 44ull);

    // A file relocated as it is becomes a DISC replacement of its old bytes.
    riftwii::VirtualFile kept;
    kept.disc_path = "/hbm/home.csv";
    kept.original = true;
    riftwii::Fst fst3;
    EXPECT_TRUE(riftwii::Fst::parse(image.data(), image.size(), true, fst3, error));
    reps.clear();
    sd_reps.clear();
    end = 0;  // a cursor outside the window is refused
    EXPECT_FALSE(riftwii::plan_virtual_window(fst3, {kept}, reps, sd_reps, disc_reps, end, error));
    end = riftwii::kVirtualWindowStart + 0x100;  // and slots continue from where a caller left off
    EXPECT_TRUE(riftwii::plan_virtual_window(fst3, {kept}, reps, sd_reps, disc_reps, end, error));
    EXPECT_EQ(disc_reps.size(), 1u);
    EXPECT_EQ(disc_reps[0].virtual_offset, riftwii::kVirtualWindowStart + 0x100);
    EXPECT_EQ(disc_reps[0].disc_offset, 0x1000ull);
    EXPECT_EQ(disc_reps[0].length, 3610ull);
    EXPECT_EQ(fst3.entries()[h].offset, riftwii::kVirtualWindowStart + 0x100);
    EXPECT_EQ(end, riftwii::kVirtualWindowStart + 0x100 + 3616);
    EXPECT_EQ(fst3.entries()[h].size, 3610u);
    disc_reps.clear();
}

// A read over more pieces than one record holds (RT_MAX_RUNS) is served
// window by window, never passed through with the mod half missing.
static void TestWindowedRead() {
    std::uint8_t* low = LowBuffer(0x10000);
    if (!low) {
        std::cerr << "note: no 32-bit addressable buffer on this host, skipping the windowed read" << std::endl;
        g_skipped = true;
        return;
    }
    // 12 replacements of 4 bytes, 8 bytes apart from 0x1000: 23 runs.
    std::vector<riftwii::MemReplacement> reps;
    for (std::uint8_t i = 0; i < 12; ++i) {
        riftwii::MemReplacement m;
        m.virtual_offset = 0x1000 + i * 8u;
        m.bytes.assign(4, static_cast<std::uint8_t>(i + 1));
        reps.push_back(m);
    }
    std::uint8_t* out = low;
    std::uint8_t* table_copy = low + 0x1000;
    const std::uint32_t table_address = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(table_copy));
    std::vector<std::uint8_t> payload;
    std::string error;
    EXPECT_TRUE(riftwii::build_mem_payload(reps, table_address, 0, payload, error));
    std::memcpy(table_copy, payload.data(), payload.size());

    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.table = table_address;
    ctx.complete_entry = 0x935D0100;
    std::memset(out, 0xEE, 0x80);
    std::uint32_t di_cmd[8] = {0x71000000, 0x60, 0x1000 >> 2, 0, 0, 0, 0, 0};
    std::uintptr_t args[8] = {3, 0x71, reinterpret_cast<std::uintptr_t>(di_cmd), 0x20,
                              reinterpret_cast<std::uintptr_t>(out), 0x60, 0x80005000, 0x80006000};
    std::uint32_t result = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC_IOCTL, args, &result), 0);
    EXPECT_EQ(args[6], 0x935D0100u);  // redirected, not passed through
    EXPECT_EQ(ctx.run_overflow, 1u);
    auto* rec = reinterpret_cast<rt_pending*>(args[7]);
    EXPECT_EQ(rec->run_count, RT_MAX_RUNS);
    EXPECT_TRUE(rec->covered < rec->length);

    std::uintptr_t cb = 0, ud = 0;
    std::int32_t di_result = 1;
    rt_on_di_complete(&ctx, &di_result, rec, &cb, &ud);
    EXPECT_EQ(di_result, 1);
    EXPECT_EQ(cb, 0x80005000u);
    EXPECT_EQ(ud, 0x80006000u);
    EXPECT_EQ(rec->in_use, 0u);
    for (std::uint32_t i = 0; i < 12; ++i) {
        EXPECT_EQ(out[i * 8], i + 1);
        EXPECT_EQ(out[i * 8 + 3], i + 1);
        EXPECT_EQ(out[i * 8 + 4], 0xEE);  // the gaps keep the disc's bytes
    }
    EXPECT_EQ(out[0x5F], 0xEE);
    EXPECT_EQ(out[0x60], 0xEE);  // nothing written past the request
}

// RT_FLAG_BCA: DVDLowReadDiskBca gets a retail Wii BCA in the game's
// buffer, while IOS's own answer is sent to the context's sink; other
// ioctls, and the BCA read without the flag, are left alone.
void TestRetailBca() {
    // The context wants 32-byte alignment, which a std::vector<uint8_t>
    // does not give (UBSan: misaligned reference).
    alignas(rt_context) std::uint8_t storage[sizeof(rt_context) + 64];
    rt_context& ctx = *reinterpret_cast<rt_context*>(storage);
    std::memset(&ctx, 0, sizeof(rt_context));
    ctx.magic = RT_CONTEXT_MAGIC;
    std::uint8_t out[0x40];
    std::memset(out, 0xEE, sizeof(out));
    std::uint32_t cmd[8] = {0xDA000000, 0, 0, 0, 0, 0, 0, 0};
    std::uintptr_t args[8] = {3, 0xDA, reinterpret_cast<std::uintptr_t>(cmd), 0x20,
                              reinterpret_cast<std::uintptr_t>(out), sizeof(out), 0x80005000, 0x80006000};
    std::uint32_t result = 0;

    // Without the flag (a disc from the drive): untouched.
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC_IOCTL, args, &result), 0);
    EXPECT_EQ(args[4], reinterpret_cast<std::uintptr_t>(out));
    EXPECT_EQ(out[0], 0xEE);
    EXPECT_EQ(ctx.bca_answers, 0u);

    ctx.flags = RT_FLAG_BCA;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC_IOCTL, args, &result), 0);  // IOS still runs it
    for (std::uint32_t i = 0; i < 0x40; ++i) EXPECT_EQ(out[i], i == 0x33 ? 1 : 0);
    const std::uintptr_t sink = args[4];
    EXPECT_TRUE(sink != reinterpret_cast<std::uintptr_t>(out));
    EXPECT_EQ(sink & 31u, 0u);
    EXPECT_TRUE(sink >= reinterpret_cast<std::uintptr_t>(ctx.bca_sink));
    EXPECT_TRUE(sink + RT_BCA_BYTES <= reinterpret_cast<std::uintptr_t>(ctx.bca_sink) + sizeof(ctx.bca_sink));
    EXPECT_EQ(args[5], static_cast<std::uintptr_t>(RT_BCA_BYTES));
    EXPECT_EQ(args[6], static_cast<std::uintptr_t>(0x80005000));  // the game's callback, as it was
    EXPECT_EQ(args[7], static_cast<std::uintptr_t>(0x80006000));
    EXPECT_EQ(ctx.bca_answers, 1u);

    // Another ioctl, and a BCA read with a malformed block: untouched.
    std::uint8_t other[0x40];
    std::memset(other, 0xEE, sizeof(other));
    std::uint32_t id_cmd[8] = {0x70000000, 0, 0, 0, 0, 0, 0, 0};
    std::uintptr_t id_args[8] = {3, 0x70, reinterpret_cast<std::uintptr_t>(id_cmd), 0x20,
                                 reinterpret_cast<std::uintptr_t>(other), 0x20, 0x80005000, 0x80006000};
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC_IOCTL, id_args, &result), 0);
    EXPECT_EQ(id_args[4], reinterpret_cast<std::uintptr_t>(other));
    std::uint32_t bad_cmd[8] = {0x71000000, 0, 0, 0, 0, 0, 0, 0};
    std::uintptr_t bad_args[8] = {3, 0xDA, reinterpret_cast<std::uintptr_t>(bad_cmd), 0x20,
                                  reinterpret_cast<std::uintptr_t>(other), sizeof(other), 0x80005000, 0x80006000};
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_ASYNC_IOCTL, bad_args, &result), 0);
    EXPECT_EQ(bad_args[4], reinterpret_cast<std::uintptr_t>(other));
    EXPECT_EQ(other[0x33], 0xEE);
    EXPECT_EQ(ctx.bca_answers, 1u);
}

// ---- the game's own Reset (rt_reset_on_os_restart) -------------------------

namespace {

struct RestartCall {
    int32_t fd;
    std::uint32_t ioctl, in_count, out_count;
    bool armed_sector;   // the vector's data was the block's armed sector
    bool idle_sector;
    bool cardlog_sector;  // or the card log's sector (written when the game leaves)
    std::uint32_t arg, blocks, cmd;
    std::uint32_t vec_len[3];
};
std::vector<RestartCall> g_restart_calls;
rt_restart_block* g_restart_block = nullptr;
void* g_restart_cardlog = nullptr;  // the card log's sector a Reset writes
int32_t g_restart_write_result = 0;
int32_t g_restart_launch_result = -1;  // IOS refuses; success never returns
int32_t g_restart_open_result = 9;
unsigned g_restart_es_handles = 2;  // leave one of ES's three contexts free
// Open, armed Write, Launch, Close and Idle write, in the order IOS sees them.
std::string g_restart_events;

int32_t RestartOpenSync(const char* path, std::uint32_t mode) {
    g_restart_events += 'O';
    EXPECT_TRUE(std::strcmp(path, "/dev/es") == 0);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(path) & 31u, 0u);
    EXPECT_EQ(mode, 0u);
    if (g_restart_es_handles == 3) return -1016;
    if (g_restart_open_result < 0) return g_restart_open_result;
    ++g_restart_es_handles;
    return g_restart_open_result;
}

int32_t RestartCloseSync(int32_t fd) {
    g_restart_events += 'C';
    EXPECT_EQ(fd, g_restart_open_result);
    EXPECT_EQ(g_restart_es_handles, 3u);
    --g_restart_es_handles;
    return 0;
}

int32_t RestartIoctlvSync(int32_t fd, std::uint32_t request, std::uint32_t in_count, std::uint32_t out_count,
                          rt_ioctlv* vec) {
    RestartCall c{};
    c.fd = fd;
    c.ioctl = request;
    c.in_count = in_count;
    c.out_count = out_count;
    for (int i = 0; i < 3; ++i) c.vec_len[i] = vec[i].len;
    // Truncated host pointers compare as truncated: the same on both sides.
    const std::uint32_t armed = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(g_restart_block->armed));
    const std::uint32_t idle = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(g_restart_block->idle));
    c.armed_sector = vec[1].data == armed || vec[2].data == armed;
    c.idle_sector = vec[1].data == idle || vec[2].data == idle;
    const std::uint32_t log = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(g_restart_cardlog));
    c.cardlog_sector = g_restart_cardlog != nullptr && (vec[1].data == log || vec[2].data == log);
    c.arg = g_restart_block->request.arg;
    c.blocks = g_restart_block->request.blk_cnt;
    c.cmd = g_restart_block->request.cmd;
    g_restart_calls.push_back(c);
    if (request == 8u) {
        g_restart_events += 'L';
        EXPECT_EQ(g_restart_es_handles, 3u);
        return g_restart_launch_result;
    }
    g_restart_events += c.armed_sector ? 'W' : c.idle_sector ? 'I' : c.cardlog_sector ? 'L' : '?';
    return g_restart_write_result;
}

// A context ready to take the Reset: the card at sector `lba`, the channel
// launched through /dev/es (fd 9), opened only at Reset.
void RestartContext(rt_context& ctx, rt_restart_block& block, std::uint32_t sdhc, std::uint32_t lba) {
    std::memset(&ctx, 0, sizeof(ctx));
    std::memset(&block, 0, sizeof(block));
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.sdio_fd = 5;
    ctx.sdio_sdhc = sdhc;
    ctx.restart.block = 0x90001000u;  // any non-zero: the host test points rt_host_restart_block at the block
    ctx.restart.lba = lba;
    ctx.restart.open_sync = 0x80100100u;
    ctx.restart.close_sync = 0x80100200u;
    ctx.restart.ioctlv_sync = 0x80100000u;
    std::memcpy(block.armed, "--launch\ngame=SMNP03\n", 21);
    std::memcpy(block.idle, "--idle--\ngame=SMNP03\n", 21);
    block.title[7] = 0x44;
    std::memcpy(block.es_path, "/dev/es", sizeof("/dev/es"));
    g_restart_block = &block;
    rt_host_restart_block = &block;
    rt_host_fs_ioctlv_sync = RestartIoctlvSync;
    rt_host_fs_open_sync = RestartOpenSync;
    rt_host_fs_close_sync = RestartCloseSync;
    g_restart_calls.clear();
    g_restart_write_result = 0;
    g_restart_launch_result = -1;
    g_restart_open_result = 9;
    g_restart_es_handles = 2;
    g_restart_events.clear();
    g_restart_cardlog = nullptr;
}

void RestartDone() {
    rt_host_restart_block = nullptr;
    rt_host_fs_ioctlv_sync = nullptr;
    rt_host_fs_open_sync = nullptr;
    rt_host_fs_close_sync = nullptr;
    g_restart_block = nullptr;
}

}  // namespace

static void TestRestart() {
    static rt_context ctx;
    alignas(32) static rt_restart_block block;

    // SDSC card: a CMD25 of one block at byte 512 * lba with the armed
    // sector, then the title launch; IOS refuses the launch, so the idle
    // sector goes back and the game's own restart goes on.
    RestartContext(ctx, block, 0, 4000);
    // Preparing Reset leaves the remaining ES context available to a
    // mod's authentication code, which can open, use and close it first.
    EXPECT_TRUE(g_restart_events.empty());
    const int32_t auth_fd = RestartOpenSync(block.es_path, 0);
    EXPECT_EQ(auth_fd, 9);
    EXPECT_EQ(RestartCloseSync(auth_fd), 0);
    g_restart_events.clear();
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_events, std::string("OWLCI"));
    EXPECT_EQ(g_restart_es_handles, 2u);
    EXPECT_EQ(g_restart_calls.size(), 3u);
    if (g_restart_calls.size() == 3) {
        const RestartCall& write = g_restart_calls[0];
        EXPECT_EQ(write.fd, 5);
        EXPECT_EQ(write.ioctl, 7u);  // SENDCMD
        EXPECT_EQ(write.in_count, 2u);
        EXPECT_EQ(write.out_count, 1u);
        EXPECT_EQ(write.cmd, 0x19u);  // CMD25
        EXPECT_EQ(write.arg, 4000u * 512u);
        EXPECT_EQ(write.blocks, 1u);
        EXPECT_EQ(write.vec_len[1], 512u);
        EXPECT_TRUE(write.armed_sector && !write.idle_sector);
        const RestartCall& launch = g_restart_calls[1];
        EXPECT_EQ(launch.fd, 9);
        EXPECT_EQ(launch.ioctl, 8u);  // ES_LaunchTitle
        EXPECT_EQ(launch.in_count, 2u);
        EXPECT_EQ(launch.out_count, 0u);
        EXPECT_EQ(launch.vec_len[0], 8u);     // the title ID
        EXPECT_EQ(launch.vec_len[1], 0xD8u);  // its ticket view
        const RestartCall& undo = g_restart_calls[2];
        EXPECT_EQ(undo.ioctl, 7u);
        EXPECT_EQ(undo.arg, 4000u * 512u);
        EXPECT_TRUE(undo.idle_sector && !undo.armed_sector);
    }
    EXPECT_EQ(ctx.restart.asked, 1u);
    EXPECT_EQ(ctx.restart.written, 1u);
    EXPECT_EQ(ctx.restart.refused, 1u);
    EXPECT_EQ(ctx.restart.last_result, 0xFFFFFFFFu);
    // A launch IOS refused is not tried again on the next call.
    g_restart_calls.clear();
    g_restart_events.clear();
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 0u);
    EXPECT_EQ(ctx.restart.asked, 2u);
    EXPECT_TRUE(g_restart_events.empty());

    // The test switch (debug_reset_keep): the refused launch leaves the
    // request armed, with no write of the idle sector after it.
    RestartContext(ctx, block, 0, 4000);
    ctx.restart.keep = 1;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 2u);
    EXPECT_EQ(ctx.restart.refused, 1u);
    EXPECT_EQ(g_restart_events, std::string("OWLC"));
    EXPECT_EQ(g_restart_es_handles, 2u);

    // SDHC: the sector number itself. d2x's /dev/sdio/sdhc: sector and count
    // as ioctlv inputs, the data as the third vector.
    RestartContext(ctx, block, 1, 4000);
    rt_reset_on_os_restart(&ctx);
    EXPECT_TRUE(!g_restart_calls.empty() && g_restart_calls[0].arg == 4000u);
    RestartContext(ctx, block, RT_SD_D2X, 4000);
    rt_reset_on_os_restart(&ctx);
    EXPECT_TRUE(g_restart_calls.size() == 3u);
    if (g_restart_calls.size() == 3) {
        EXPECT_EQ(g_restart_calls[0].ioctl, static_cast<std::uint32_t>(RT_SDHC_WRITE));
        EXPECT_EQ(g_restart_calls[0].in_count, 3u);
        EXPECT_EQ(g_restart_calls[0].out_count, 0u);
        EXPECT_EQ(g_restart_calls[0].cmd, 4000u);  // d2x's request word 0 is the sector
        EXPECT_EQ(g_restart_calls[0].vec_len[2], 512u);
        EXPECT_TRUE(g_restart_calls[0].armed_sector);
    }

    // The write refused: no launch is made, the idle sector goes back (part
    // of it may have landed), and the game's own restart goes on.
    RestartContext(ctx, block, 0, 4000);
    g_restart_write_result = -1;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 2u);
    for (const RestartCall& c : g_restart_calls) EXPECT_EQ(c.ioctl, 7u);
    EXPECT_TRUE(g_restart_calls.size() == 2u && g_restart_calls[1].idle_sector);
    EXPECT_EQ(ctx.restart.written, 0u);
    EXPECT_EQ(ctx.restart.refused, 1u);
    EXPECT_EQ(g_restart_events, std::string("OWIC"));
    EXPECT_EQ(g_restart_es_handles, 2u);

    // If ES is already full at Reset, leave the request idle and let the
    // game's own restart proceed. Never close a handle that did not open.
    RestartContext(ctx, block, 0, 4000);
    g_restart_es_handles = 3;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_events, std::string("O"));
    EXPECT_TRUE(g_restart_calls.empty());
    EXPECT_EQ(g_restart_es_handles, 3u);
    EXPECT_EQ(ctx.restart.written, 0u);
    EXPECT_EQ(ctx.restart.refused, 1u);
    EXPECT_EQ(ctx.restart.last_result, static_cast<std::uint32_t>(-1016));

    // Descriptor zero is valid too, and a different open failure also
    // leaves the sector untouched.
    RestartContext(ctx, block, 0, 4000);
    g_restart_open_result = 0;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_events, std::string("OWLCI"));
    EXPECT_TRUE(g_restart_calls.size() == 3u && g_restart_calls[1].fd == 0);
    EXPECT_EQ(g_restart_es_handles, 2u);
    RestartContext(ctx, block, 0, 4000);
    g_restart_open_result = -6;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_events, std::string("O"));
    EXPECT_TRUE(g_restart_calls.empty());
    EXPECT_EQ(g_restart_es_handles, 2u);
    EXPECT_EQ(ctx.restart.last_result, static_cast<std::uint32_t>(-6));

    // Return to RiftWii patched in: the armed sector is written and the game
    // leaves through its own OSReturnToMenu (rt_entry.S jumps to what comes
    // back), which shuts its devices down before __OSLaunchMenu starts the
    // channel. ES is neither opened nor asked to launch here.
    RestartContext(ctx, block, 0, 4000);
    ctx.restart.return_to_menu = 0x8027ff00u;
    EXPECT_EQ(rt_reset_on_os_restart(&ctx), 0x8027ff00u);
    EXPECT_EQ(g_restart_events, std::string("W"));
    EXPECT_EQ(g_restart_es_handles, 2u);
    EXPECT_TRUE(g_restart_calls.size() == 1u && g_restart_calls[0].armed_sector && g_restart_calls[0].ioctl == 7u);
    EXPECT_EQ(ctx.restart.written, 1u);
    EXPECT_EQ(ctx.restart.refused, 0u);
    // What the card answered for a pack's DLC is written to the card log's
    // sector first, even with no trouble: the menu's problem report then
    // says whether the card answered.
    {
        // Below 4 GiB, as every state block the engine addresses is.
        std::uint8_t* low = LowBuffer(sizeof(rt_fs_state));
        if (low == nullptr) {
            std::cerr << "note: no 32-bit addressable buffer on this host, skipping the DLC card log drive" << std::endl;
            g_skipped = true;
        } else {
            rt_fs_state* fs = reinterpret_cast<rt_fs_state*>(low);
            std::memset(fs, 0, sizeof(rt_fs_state));
            fs->cardlog_lba = 3900;
            fs->dlc.requests = 4;
            fs->dlc.learned = 1;
            fs->dlc.card_opens = 2;
            RestartContext(ctx, block, 0, 4000);
            ctx.restart.return_to_menu = 0x8027ff00u;
            ctx.flags |= RT_FLAG_FS;
            ctx.fs_state = FsAddr(fs);
            g_restart_cardlog = &fs->cardlog;
            EXPECT_EQ(rt_reset_on_os_restart(&ctx), 0x8027ff00u);
            EXPECT_EQ(g_restart_events, std::string("LW"));
            EXPECT_TRUE(g_restart_calls.size() == 2u);
            if (g_restart_calls.size() == 2) {
                const RestartCall& log = g_restart_calls[0];
                EXPECT_TRUE(log.cardlog_sector && !log.armed_sector && !log.idle_sector);
                EXPECT_EQ(log.ioctl, 7u);  // SENDCMD
                EXPECT_EQ(log.arg, 3900u * 512u);
                EXPECT_EQ(log.vec_len[1], 512u);
                EXPECT_TRUE(g_restart_calls[1].armed_sector);
            }
            EXPECT_EQ(fs->cardlog.magic, RT_CARDLOG_MAGIC);
            EXPECT_EQ(fs->cardlog.version, RT_CARDLOG_VERSION);
            EXPECT_EQ(fs->cardlog.es_requests, 4u);
            EXPECT_EQ(fs->cardlog.es_learned, 1u);
            EXPECT_EQ(fs->cardlog.es_card_opens, 2u);
            EXPECT_EQ(fs->cardlog_dirty, 0u);
        }
    }
    // Its write refused: the idle sector goes back and the game's own
    // restart goes on (0), as on the direct way.
    RestartContext(ctx, block, 0, 4000);
    ctx.restart.return_to_menu = 0x8027ff00u;
    g_restart_write_result = -1;
    EXPECT_EQ(rt_reset_on_os_restart(&ctx), 0u);
    EXPECT_EQ(g_restart_events, std::string("WI"));
    EXPECT_EQ(ctx.restart.written, 0u);
    EXPECT_EQ(ctx.restart.refused, 1u);
    // An interrupt handler's call is still left alone.
    RestartContext(ctx, block, 0, 4000);
    ctx.restart.return_to_menu = 0x8027ff00u;
    rt_host_fs_in_thread = 0;
    EXPECT_EQ(rt_reset_on_os_restart(&ctx), 0u);
    rt_host_fs_in_thread = 1;
    EXPECT_TRUE(g_restart_events.empty());
    // The direct way hands back 0 too: the launch either never returns or
    // was refused.
    RestartContext(ctx, block, 0, 4000);
    EXPECT_EQ(rt_reset_on_os_restart(&ctx), 0u);
    EXPECT_EQ(g_restart_events, std::string("OWLCI"));

    // Left alone: no block (the loader found no channel, card or OSRestart
    // to go with it), no sector, missing synchronous IOS calls, or a
    // caller that cannot wait for IOS (an interrupt handler).
    RestartContext(ctx, block, 0, 4000);
    ctx.restart.block = 0;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 0u);
    EXPECT_EQ(ctx.restart.written, 0u);
    RestartContext(ctx, block, 0, 0);
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 0u);
    EXPECT_EQ(ctx.restart.written, 0u);
    RestartContext(ctx, block, 0, 4000);
    ctx.restart.open_sync = 0;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 0u);
    EXPECT_EQ(ctx.restart.written, 0u);
    EXPECT_TRUE(g_restart_events.empty());
    RestartContext(ctx, block, 0, 4000);
    ctx.restart.close_sync = 0;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 0u);
    EXPECT_TRUE(g_restart_events.empty());
    RestartContext(ctx, block, 0, 4000);
    ctx.restart.ioctlv_sync = 0;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 0u);
    EXPECT_EQ(ctx.restart.written, 0u);
    RestartContext(ctx, block, 0, 4000);
    ctx.sdio_fd = RT_RESTART_NONE;
    rt_reset_on_os_restart(&ctx);
    EXPECT_EQ(g_restart_calls.size(), 0u);
    EXPECT_EQ(ctx.restart.written, 0u);
    RestartContext(ctx, block, 0, 4000);
    rt_host_fs_in_thread = 0;
    rt_reset_on_os_restart(&ctx);
    rt_host_fs_in_thread = 1;
    EXPECT_EQ(g_restart_calls.size(), 0u);
    EXPECT_EQ(ctx.restart.written, 0u);
    RestartDone();
}

// ---- the card's downloadable content over /dev/es -------------------------

static std::int32_t g_dlc_next_fd = 5;
static std::int32_t DlcOpenSync(const char* path, std::uint32_t mode) {
    (void)path;
    (void)mode;
    return g_dlc_next_fd++;
}
// Both of the /dev/es descriptors this test has the game open close.
static std::int32_t DlcCloseSync(std::int32_t fd) { return (fd == 5 || fd == 6) ? 0 : -1; }

static void TestDlcEsCard(bool app_named) {
    FsMemory mem(false, false);
    if (!mem.ok) {
        g_skipped = true;
        return;
    }
    FsCard card;
    fatimg::Bytes content;
    rtfat_volume volume;
    FsFillCard(card, content, volume, 7);
    volume.root_cluster = 2;
    // The pack's DLC folder as the loader lists it: private/wii/data/sZJE
    // holds index 223 (23 bytes) and 224.bin (9 bytes), the two contents
    // of one song. The first is tested under both naming conventions;
    // its .app ID is deliberately different from its index.
    fatimg::Bytes first(23, 0);
    for (std::size_t i = 0; i < first.size(); ++i) first[i] = static_cast<std::uint8_t>(0x40 + i);
    fatimg::Bytes second(9, 0x7E);
    {
        fatimg::Bytes root = fatimg::short_entry("SAVE       ", 0x10, 3, 0);
        fatimg::Bytes priv = fatimg::short_entry("PRIVATE    ", 0x10, 4, 0);
        root.insert(root.end(), priv.begin(), priv.end());
        EXPECT_TRUE(card.image.write_dir({2}, root));
    }
    EXPECT_TRUE(card.image.write_dir({4}, fatimg::short_entry("WII        ", 0x10, 6, 0)));
    EXPECT_TRUE(card.image.write_dir({6}, fatimg::short_entry("DATA       ", 0x10, 8, 0)));
    EXPECT_TRUE(card.image.write_dir({8}, fatimg::short_entry("SZJE       ", 0x10, 10, 0)));
    {
        const char* first_name = app_named ? "000001DFAPP" : "223     BIN";
        fatimg::Bytes files = fatimg::short_entry(first_name, 0x20, 12, 23);
        fatimg::Bytes other = fatimg::short_entry("224     BIN", 0x20, 13, 9);
        files.insert(files.end(), other.begin(), other.end());
        EXPECT_TRUE(card.image.write_dir({10}, files));
    }
    card.image.write_data({12}, first);
    card.image.write_data({13}, second);

    // The title's TMD, shaped like Rock Band 3's own: RSA-2048 signed, its
    // title ID at 0x18C, 501 content records at 0x1E4 (0x4858 bytes in all),
    // the pack's two contents at indices 223 and 224. The bytes are made up
    // here, not the pack's: a content's ID does not follow its index.
    const std::uint32_t listed = 501;
    fatimg::Bytes tmd(0x1E4 + listed * 36, 0);
    auto tmd16 = [&](std::size_t at, std::uint32_t v) {
        tmd[at] = static_cast<std::uint8_t>(v >> 8);
        tmd[at + 1] = static_cast<std::uint8_t>(v);
    };
    auto tmd32 = [&](std::size_t at, std::uint32_t v) {
        tmd[at] = static_cast<std::uint8_t>(v >> 24);
        tmd[at + 1] = static_cast<std::uint8_t>(v >> 16);
        tmd[at + 2] = static_cast<std::uint8_t>(v >> 8);
        tmd[at + 3] = static_cast<std::uint8_t>(v);
    };
    tmd32(0, 0x00010001u);      // RSA-2048 signed
    tmd32(0x18C, 0x00010005u);  // its title...
    tmd32(0x190, 0x735A4A45u);  // ...sZJE
    tmd16(0x1DE, listed);
    for (std::uint32_t i = 0; i < listed; ++i) {
        const std::size_t at = 0x1E4 + i * 36;
        tmd32(at, 0x100u + i);   // its content ID, not its index
        tmd16(at + 4, i);        // the index it is opened by
        tmd16(at + 6, i == 0 ? 0x0001u : 0x4001u);
        tmd32(at + 8, 0);        // its size, a 64-bit field
        tmd32(at + 12, i == 223 ? 23u : i == 224 ? 9u : 0x1000u);
    }

    // The card's contents' own TMD, as the loader makes it: the pack's
    // header (its signature zeroed) and the records of the two files.
    fatimg::Bytes card_tmd(tmd.begin(), tmd.begin() + 0x1E4);
    std::memset(card_tmd.data() + 4, 0, 0x140);
    const auto append_record = [&](std::size_t at) {
        card_tmd.insert(card_tmd.end(), tmd.begin() + at, tmd.begin() + at + 36);
    };
    append_record(0x1E4 + 223 * 36);
    append_record(0x1E4 + 224 * 36);
    card_tmd[0x1DE] = 0;
    card_tmd[0x1DF] = 2;

    // What the loader stages: the pack's TMD, the card's, then one actual
    // filename per card record. These private names must not leak into
    // the metadata the game reads.
    fatimg::Bytes staged;
    staged.insert(staged.end(), tmd.begin(), tmd.end());
    const std::uint32_t card_offset = static_cast<std::uint32_t>(staged.size());
    staged.insert(staged.end(), card_tmd.begin(), card_tmd.end());
    const std::size_t names_at = staged.size();
    staged.resize(names_at + 2 * RTDLC_CONTENT_NAME_BYTES, 0);
    const char* first_name = app_named ? "000001dF.ApP" : "223.bin";
    std::memcpy(staged.data() + names_at, first_name, std::strlen(first_name));
    std::memcpy(staged.data() + names_at + RTDLC_CONTENT_NAME_BYTES, "224.bin", 7);

    rtdlc_title table[1];
    std::memset(table, 0, sizeof(table));
    table[0].title = 0x735A4A45u;
    table[0].count = 2;
    table[0].tmd_size = static_cast<std::uint32_t>(tmd.size());
    table[0].card_size = static_cast<std::uint32_t>(card_tmd.size());
    table[0].tmd_offset = 0;
    table[0].card_offset = card_offset;

    rt_fs_state* st = mem.st;
    std::uint8_t* low = mem.path;
    EXPECT_EQ(rtfs_init(&st->fs, &volume, "", -1), RTFAT_OK);
    // The loader refuses a DLC pack whose "file" device is off, so a pack
    // that runs has the card's root served.
    EXPECT_EQ(rtfs_enable_file_device(&st->fs), RTFAT_OK);
    rtdlc_init(&st->dlc, "/", table, 1, staged.data());
    EXPECT_FALSE(st->dlc.known);

    rt_context ctx{};
    ctx.magic = RT_CONTEXT_MAGIC;
    ctx.flags = RT_FLAG_FS;
    ctx.fs_state = FsAddr(st);
    g_fs_card = &card;
    g_dlc_next_fd = 5;
    rt_host_fs_transfer = FsTransfer;
    rt_host_fs_open_sync = DlcOpenSync;
    rt_host_fs_close_sync = DlcCloseSync;

    // The game opens /dev/es: the runtime answers for it and remembers
    // the fd, so what it reads through it comes from the card.
    FsCopyPath(low, "/dev/es");
    std::uintptr_t args[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    std::uint32_t result = 0xDEADu;
    args[0] = FsAddr(low);
    args[1] = 1;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), 5);
    EXPECT_EQ(st->dlc.known, 1u);
    EXPECT_EQ(st->dlc.es_fds[0], 5);

    // ES ioctlvs, made as libogc's es.c makes them: every argument is a
    // vector of its own, and some answers come back in the call's result.
    // Their vectors are below 4 GiB (the engine addresses them through
    // 32-bit fields).
    const std::uint32_t vectors = FsAddr(low + 0x1000);
    const std::uint32_t out_at = FsAddr(low + 0x2000);
    struct rtfs_iovec vec[4];
    std::uintptr_t es_fd_in = 5;
    auto frame = [&](const std::vector<fatimg::Bytes>& ins, std::uint32_t out_len) {
        std::memset(low + 0x2000, 0, 0x400);
        std::size_t i;
        for (i = 0; i < ins.size(); ++i) {
            std::memset(low + 0x800 + i * 0x100, 0, 0x100);
            std::memcpy(low + 0x800 + i * 0x100, ins[i].data(), ins[i].size());
            vec[i].data = FsAddr(low + 0x800 + i * 0x100);
            vec[i].len = static_cast<std::uint32_t>(ins[i].size());
        }
        if (out_len != 0) {
            vec[ins.size()].data = out_at;
            vec[ins.size()].len = out_len;
        }
        std::memcpy(low + 0x1000, vec, (ins.size() + (out_len != 0 ? 1 : 0)) * sizeof(vec[0]));
        args[0] = es_fd_in;
        args[2] = static_cast<std::uintptr_t>(ins.size());
        args[3] = out_len != 0 ? 1 : 0;
        args[4] = vectors;
        result = 0xDEADu;
    };
    auto es = [&](std::uint32_t request, const std::vector<fatimg::Bytes>& ins, std::uint32_t out_len) {
        frame(ins, out_len);
        args[1] = request;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(7), args, &result), 1);
        return result;
    };
    auto be16 = [&](std::uint32_t at) {
        const std::uint8_t* o = low + 0x2000 + at;
        return (std::uint32_t(o[0]) << 8) | std::uint32_t(o[1]);
    };
    auto be32 = [&](std::uint32_t at) {
        const std::uint8_t* o = low + 0x2000 + at;
        return (std::uint32_t(o[0]) << 24) | (std::uint32_t(o[1]) << 16) | (std::uint32_t(o[2]) << 8) |
               std::uint32_t(o[3]);
    };
    const fatimg::Bytes title = {0x00, 0x01, 0x00, 0x05, 0x73, 0x5A, 0x4A, 0x45};

    // 0x10: the title's contents on the card (one in vector, one out):
    // the two the folder holds, not the 501 its TMD lists, since a record
    // without its <NNN>.bin file has no song to play.
    es(0x10u, {title}, 4);
    EXPECT_EQ(be32(0), 2u);
    // 0x11: their IDs from the TMD, 0x1DF and 0x1E0 (index 223's record
    // has the content ID 0x100 + 223, not its index), two in, one out.
    es(0x11u, {title, {0x00, 0x00, 0x00, 0x02}}, 8);
    EXPECT_EQ(be32(0), 0x1DFu);
    EXPECT_EQ(be32(4), 0x1E0u);
    // 0x12 and 0x13: one view, the title's own.
    es(0x12u, {title}, 4);
    EXPECT_EQ(be32(0), 1u);
    // The view is laid out as libogc's tikview: the title ID at 0x10,
    // after the view, the ticket's ID and the device type, then the access
    // mask at 0x18 and the 64-byte content mask at 0x56, both all ones as
    // the real ticket has them, or the game reads no content through it.
    es(0x13u, {title, {0x00, 0x00, 0x00, 0x01}}, 0xD8u);
    EXPECT_EQ(be32(0x10), 0x00010005u);
    EXPECT_EQ(be32(0x14), 0x735A4A45u);
    EXPECT_EQ(be16(0x18), 0xFFFFu);
    for (std::uint32_t at = 0x56; at < 0x56 + 0x40; ++at) EXPECT_EQ(low[0x2000 + at], 0xFFu);
    // 0x34 and 0x35: the TMD, 501 records and all 0x4858 bytes of it, served
    // as the pack ships it.
    es(0x34u, {title}, 4);
    EXPECT_EQ(be32(0), 0x4858u);
    es(0x35u, {title, {0x00, 0x00, 0x48, 0x58}}, 0x4858u);
    // RSA-2048 signed (0x00010001), so the title ID sits at 0x18C, the
    // number of contents at 0x1DE and the records at 0x1E4, as libogc's
    // tmd places them.
    EXPECT_EQ(be32(0x0), 0x00010001u);
    EXPECT_EQ(be32(0x18C), 0x00010005u);
    EXPECT_EQ(be32(0x190), 0x735A4A45u);
    EXPECT_EQ(be16(0x1DE), listed);
    EXPECT_EQ(be32(0x1E4), 0x100u);   // the first record's ID
    EXPECT_EQ(be16(0x1E8), 0u);
    EXPECT_EQ(be16(0x1EA), 0x0001u); // the first content's type, not 0x4001
    // Index 223': its record's ID, index, type and size (0x1E4 + 223 * 36).
    EXPECT_EQ(be32(0x2140), 0x1DFu);
    EXPECT_EQ(be16(0x2144), 223u);
    EXPECT_EQ(be16(0x2146), 0x4001u);
    EXPECT_EQ(be32(0x214C), 23u);

    // 0x24: a content the folder lacks (index 222, no 222.bin) is not the
    // card's to open, so the request goes to IOS as it would without the
    // pack, which answers it its own way.
    fatimg::Bytes view(0xD8, 0);
    frame({title, view, {0x00, 0x00, 0x00, 0xDE}}, 0);
    args[1] = 0x24u;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(7), args, &result), 0);
    EXPECT_EQ(st->dlc.refused, 0u);
    EXPECT_EQ(st->dlc.card_opens, 0u);
    // 0x24: open content 223 (three in vectors, no out one). The handle is
    // the call's result, the runtime's own.
    const fatimg::Bytes content_index = {0x00, 0x00, 0x00, 0xDF};
    const std::uint32_t handle = es(0x24u, {title, view, content_index}, 0);
    // The card opens the content its TMD describes and answers the
    // runtime's own handle.
    EXPECT_EQ(st->dlc.card_opens, 1u);
    EXPECT_EQ(st->dlc.refused, 0u);
    EXPECT_EQ(handle, RTDLC_HANDLE_BASE);
    const fatimg::Bytes fd = {0x50, 0x00, 0x00, 0x00};

    // 0x0A: read the content through that handle. The bytes read are the
    // call's result, and the data lands in the out vector.
    EXPECT_EQ(es(0x0Au, {fd}, 0x400), 23u);
    EXPECT_EQ(std::memcmp(low + 0x2000, first.data(), first.size()), 0);
    EXPECT_EQ(low[0x2000], 0x40);
    EXPECT_EQ(low[0x2016], 0x56);
    // The file ends there, so the answer is short because of the
    // file's end, not a short read: the engine fills a request until
    // then (runtime/rtfat.c stops at the file's size).
    EXPECT_EQ(st->dlc.short_reads, 0u);

    // 0x23: seek to 9. The new position is the call's result.
    EXPECT_EQ(es(0x23u, {fd, {0x00, 0x00, 0x00, 0x09}, {0x00, 0x00, 0x00, 0x00}}, 0), 9u);
    // The rest of the file, 14 bytes, and again not a short read.
    EXPECT_EQ(es(0x0Au, {fd}, 0x400), 14u);
    EXPECT_EQ(low[0x2000], 0x49);
    EXPECT_EQ(st->dlc.short_reads, 0u);

    // A file longer than its TMD record (a tool kept the decryption's
    // padding) is the record's size to the game, as IOS serves it: the
    // read stops there and SEEK_END counts from there. Here the record
    // says 20 bytes of the 23 on the card.
    st->dlc.files[0].size = 20u;
    EXPECT_EQ(es(0x23u, {fd, {0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x00, 0x00}}, 0), 0u);
    EXPECT_EQ(es(0x0Au, {fd}, 0x400), 20u);
    EXPECT_EQ(low[0x2013], 0x53);
    // At the record's end a read gives nothing, without asking the card.
    EXPECT_EQ(es(0x0Au, {fd}, 0x400), 0u);
    EXPECT_EQ(es(0x23u, {fd, {0xFF, 0xFF, 0xFF, 0xFC}, {0x00, 0x00, 0x00, 0x02}}, 0), 16u);
    EXPECT_EQ(es(0x0Au, {fd}, 0x400), 4u);
    EXPECT_EQ(st->dlc.short_reads, 0u);
    // A seek past the record's end is refused from every origin, as IOS
    // refuses one past a NAND file's end (-101), though the card's file
    // is longer; the position stays where it was (20).
    const std::uint32_t refused = static_cast<std::uint32_t>(-101);
    EXPECT_EQ(es(0x23u, {fd, {0x00, 0x00, 0x00, 0x01}, {0x00, 0x00, 0x00, 0x02}}, 0), refused);
    EXPECT_EQ(es(0x23u, {fd, {0x00, 0x00, 0x00, 0x15}, {0x00, 0x00, 0x00, 0x00}}, 0), refused);
    EXPECT_EQ(es(0x23u, {fd, {0x00, 0x00, 0x00, 0x01}, {0x00, 0x00, 0x00, 0x01}}, 0), refused);
    EXPECT_EQ(es(0x23u, {fd, {0xFF, 0xFF, 0xFF, 0xEB}, {0x00, 0x00, 0x00, 0x01}}, 0), refused);
    EXPECT_EQ(es(0x23u, {fd, {0xFF, 0xFF, 0xFF, 0xFC}, {0x00, 0x00, 0x00, 0x01}}, 0), 16u);
    st->dlc.files[0].size = 23u;

    // 0x0B: close the handle (one in vector, no out one).
    EXPECT_EQ(es(0x0Bu, {fd}, 0), 0u);

    // The second record keeps its own filename and bytes when the first
    // uses .app. This also checks the slot order beside the card TMD.
    const fatimg::Bytes second_index = {0x00, 0x00, 0x00, 0xE0};
    EXPECT_EQ(es(0x24u, {title, view, second_index}, 0), RTDLC_HANDLE_BASE);
    EXPECT_EQ(es(0x0Au, {fd}, 0x400), second.size());
    EXPECT_EQ(std::memcmp(low + 0x2000, second.data(), second.size()), 0);
    EXPECT_EQ(es(0x0Bu, {fd}, 0), 0u);

    // Another title, and another device: IOS's own answers.
    {
        const fatimg::Bytes other = {0x00, 0x01, 0x00, 0x05, 0x53, 0x5A, 0x4A, 0x45};
        frame({other}, 4);
        args[1] = 0x10u;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(7), args, &result), 0);
        frame({title}, 4);
        args[0] = 7;
        args[1] = 0x10u;
        EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(7), args, &result), 0);
    }
    EXPECT_EQ(st->dlc.requests, 24u);  // includes the longer-file checks and the second content

    // A game can hold two /dev/es descriptors: the second is
    // remembered too, and what it asks comes from the card.
    FsCopyPath(low, "/dev/es");
    args[0] = FsAddr(low);
    args[1] = 1;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(1), args, &result), 1);
    EXPECT_EQ(static_cast<std::int32_t>(result), 6);
    EXPECT_EQ(st->dlc.known, 2u);
    es_fd_in = 6;
    es(0x10u, {title}, 4);
    EXPECT_EQ(be32(0), 2u);
    es_fd_in = 5;

    // Closing one of the two keeps the content handles, so a game
    // that closes one descriptor still reads through the other.
    EXPECT_EQ(es(0x24u, {title, view, content_index}, 0), RTDLC_HANDLE_BASE);
    args[0] = 5;
    args[1] = 0;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
    EXPECT_EQ(st->dlc.known, 1u);
    EXPECT_TRUE(st->dlc.files[0].in_use);

    // The last one: the fd is forgotten and the handles go with it.
    args[0] = 6;
    EXPECT_EQ(rt_on_ipc(&ctx, RT_IPC_SYNC(2), args, &result), 1);
    EXPECT_EQ(st->dlc.known, 0u);
    EXPECT_FALSE(st->dlc.files[0].in_use);

    rt_host_fs_transfer = nullptr;
    rt_host_fs_open_sync = nullptr;
    rt_host_fs_close_sync = nullptr;
    g_fs_card = nullptr;
}
int main() {
    TestRestart();
    TestBlob();
    TestJumpAndDisplace();
    TestResidentRelocs();
    TestPlacement();
    TestSymbolSearch();
    TestIpcApiSearch();
    TestIpcApiSearchUnoptimized();
    TestReturnToMenuSearch();
    TestFsIpcTranslation();
    TestFsSyncIntercept();
    TestFsFileOnlyAllocation();
    TestFsAsyncIntercept();
    TestFsRenameImport();
    TestFsJobKirby();
    TestFsClone();
    TestDlcEsCard(false);
    TestDlcEsCard(true);
    TestResidentHandler();
    TestRetailBca();
    TestPayloadTableFormats();
    TestPayloadAndRedirect();
    TestVirtualWindow();
    TestWindowedRead();
    if (g_failures) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    if (g_skipped) {
        std::cout << "hook tests passed, some drives skipped" << std::endl;
        return 77;
    }
    std::cout << "hook tests passed" << std::endl;
    return 0;
}

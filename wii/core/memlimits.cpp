// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "memlimits.hpp"

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <ogc/system.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <new>
#include <string>
#include <reent.h>
#include <unistd.h>

#include "ios_reload.hpp"
#include "i18n.hpp"
#include "log.hpp"
#include "restart.hpp"
#include "skin.hpp"
#include "stash.hpp"

namespace riftwii::wii::mem {
namespace {

u32 g_mem1_floor = 0;      // the end of the loader's image: arena 1's low end at start
u32 g_mem2_libogc_lo = 0;  // arena 2's low end as libogc left it (the reload area's start)
u32 g_mem2_top = 0;        // arena 2's high end at start: IOS above
volatile u32 g_refused = 0;     // heap growth refused for lack of room
volatile u32 g_largest_refused_growth = 0;  // bytes, not the caller's malloc size
volatile u32 g_violations = 0;  // heap growth outside the limits, rolled back
bool g_dolphin = false;

u32 Address(const void* p) { return reinterpret_cast<u32>(p); }

u32 Kib(u32 bytes) { return bytes / 1024; }

}  // namespace

namespace {
u64 g_run_started = 0;  // Init's time: the restart loop's window starts there
}  // namespace

void Init() {
    g_run_started = gettime();
    // Checked allocations tell the failing thread's own OutOfMemoryScope
    // (riftwii/checkedalloc.hpp): an LWP thread is known by its handle.
    set_thread_identity([]() -> std::uintptr_t { return static_cast<std::uintptr_t>(LWP_GetSelf()); });
    g_mem1_floor = Address(SYS_GetArena1Lo());
    g_mem2_libogc_lo = Address(SYS_GetArena2Lo());
    g_mem2_top = Address(SYS_GetArena2Hi());
    if (Address(SYS_GetArena1Hi()) > kMem1Ceiling) SYS_SetArena1Hi(reinterpret_cast<void*>(kMem1Ceiling));
    // Arena 2 starts above the restart area and the start-up stash's copy.
    const u32 mem2_lo = stash::ReservedEnd();
    if (Address(SYS_GetArena2Lo()) < mem2_lo) SYS_SetArena2Lo(reinterpret_cast<void*>(mem2_lo));
    // Do not probe IOS before the log can open. A stuck IPC request here
    // used to leave neither a screen nor a line naming the call.
}

void* TryMem2Alloc(std::size_t& bytes) {
    if (g_mem1_floor == 0 || bytes == 0 || bytes > kMaxCheckedBytes) return nullptr;
    // On malloc's free list afterwards, so other heap users can reuse the
    // block even if menu art has since grown above it.
    const std::size_t mem1_bytes = kMem1Ceiling > g_mem1_floor ? kMem1Ceiling - g_mem1_floor : 0;
    bytes = std::max(bytes, mem1_bytes + 32);
    // malloc/memalign return null when _sbrk_r refuses growth. Only
    // operator new calls the menu's restart handler, so no trial/new pair.
    void* block = memalign(32, bytes);
    // Also refuse any unexpected MEM1 free chunk left by work done before
    // Init recorded the heap's floor.
    if (block != nullptr && Address(block) < kMem2Floor) {
        std::free(block);
        return nullptr;
    }
    return block;
}

namespace {
unsigned g_ballast_kib = 0;
unsigned g_game_mem1_kib = 0, g_game_mem2_kib = 0, g_game_mem2_top_kib = 0;
bool g_wii_mem2_top = false;
bool g_console_type_as_wii = false;
bool g_wii_u_card_slots = false;
bool g_wii_u_picture = false;
u32 g_jelly_cut_after = 0;

// All of MEM2: the most either arena test setting can sensibly ask for.
// Larger values wrap when turned into bytes (4194304 KiB is 0), and
// strtoul's answer to a number too large is the "not set" value below.
constexpr unsigned kMaxArenaTestKib = 64 * 1024;
constexpr bool ArenaTestValueAllowed(unsigned kib) { return kib <= kMaxArenaTestKib; }
static_assert(ArenaTestValueAllowed(65536), "all of MEM2 can be asked for");
static_assert(!ArenaTestValueAllowed(65537), "more than MEM2 is refused");
static_assert(!ArenaTestValueAllowed(4194304), "a value that wraps to 0 bytes is refused");
static_assert(!ArenaTestValueAllowed(0xFFFFFFFFu), "strtoul's overflow value is refused");

#ifdef RIFTWII_TEST_LIMITS
unsigned g_arena_left_kib = ~0u, g_heap_grow_kib = 0;
// A refused value, for LogLimits (no log is open when the file is read); 0: none.
unsigned g_refused_arena_left_kib = 0, g_refused_heap_grow_kib = 0;
// The arena is filled once a run; how that went.
enum class ArenaFill { NotTried, Applied, NotApplied };
ArenaFill g_arena_fill = ArenaFill::NotTried;
void* g_pieces[64];

const char* SkipSpaces(const char* text) {
    while (*text == ' ' || *text == '\t') ++text;
    return text;
}

// A "<key> = <number>" line: true with the number in `value`. Read by hand,
// not with sscanf, so a test build's program is laid out like a release
// one's (docs/MEMORY.md, "Linked out").
bool ReadSetting(const char* line, const char* key, unsigned& value) {
    const char* text = SkipSpaces(line);
    const std::size_t key_length = std::strlen(key);
    if (std::strncmp(text, key, key_length) != 0) return false;
    text = SkipSpaces(text + key_length);
    if (*text != '=') return false;
    text = SkipSpaces(text + 1);
    if (*text < '0' || *text > '9') return false;
    value = static_cast<unsigned>(std::strtoul(text, nullptr, 10));
    return true;
}
#endif
}  // namespace

void TestBallast() {
#ifdef RIFTWII_TEST_LIMITS
    FILE* f = std::fopen("sd:/riftwii/test_limits.txt", "r");
    if (!f) return;
    unsigned ballast = 0, chunk = 256, pieces = 0;
    char line[96];
    while (std::fgets(line, sizeof(line), f)) {
        unsigned v = 0;
        if (ReadSetting(line, "ballast_kib", v)) ballast = v;
        else if (ReadSetting(line, "chunk_kib", v) && v > 0) chunk = v;
        else if (ReadSetting(line, "heap_pieces", v)) pieces = v;
        else if (ReadSetting(line, "game_mem1_kib", v)) g_game_mem1_kib = v;
        else if (ReadSetting(line, "game_mem2_kib", v)) g_game_mem2_kib = v;
        else if (ReadSetting(line, "game_mem2_top_kib", v)) g_game_mem2_top_kib = v;
        else if (ReadSetting(line, "wii_mem2_top", v)) g_wii_mem2_top = v != 0;
        else if (ReadSetting(line, "console_type_as_wii", v)) g_console_type_as_wii = v != 0;
        else if (ReadSetting(line, "wii_u_card_slots", v)) g_wii_u_card_slots = v != 0;
        else if (ReadSetting(line, "mem2_arena_left_kib", v)) {
            if (ArenaTestValueAllowed(v)) g_arena_left_kib = v;
            else g_refused_arena_left_kib = v;
        } else if (ReadSetting(line, "heap_grow_kib", v)) {
            if (ArenaTestValueAllowed(v)) g_heap_grow_kib = v;
            else g_refused_heap_grow_kib = v;
        }
        else if (ReadSetting(line, "wii_u_picture", v)) g_wii_u_picture = v != 0;
        else if (ReadSetting(line, "jelly_cut_after", v)) g_jelly_cut_after = v;
    }
    std::fclose(f);
    // One bad value and the arena is not touched at all.
    if (g_refused_arena_left_kib || g_refused_heap_grow_kib) g_arena_left_kib = ~0u;
    // Never freed: the run (menu and launch) has that much less.
    for (unsigned held = 0; held < ballast; held += chunk) {
        void* p = std::malloc(std::size_t(chunk) << 10);
        if (!p) break;
        std::memset(p, 0xBA, std::size_t(chunk) << 10);
        g_ballast_kib += chunk;
    }
    // "heap_pieces = N": the heap in N pieces, as the menu's covers leave it
    // (each takes MEM2 with skin::Mem2Alloc between two growths of the
    // heap), with every other block freed so the free lists run across them.
    if (pieces > sizeof(g_pieces) / sizeof(g_pieces[0])) pieces = sizeof(g_pieces) / sizeof(g_pieces[0]);
    for (unsigned i = 0; i < pieces; ++i) {
        g_pieces[i] = std::malloc(256 << 10);
        skin::Mem2Alloc(64, skin::Mem2Part::TestBuild);
    }
    for (unsigned i = 0; i < pieces; i += 2) {
        std::free(g_pieces[i]);
        g_pieces[i] = nullptr;
    }
#endif
}

bool TestFillArena(bool required) {
#ifdef RIFTWII_TEST_LIMITS
    if (g_arena_fill == ArenaFill::Applied) {
        if (required) logf("Memory: TEST BUILD: the MEM2 arena was already filled earlier in this run.\n");
        return true;
    }
    if (g_arena_fill == ArenaFill::NotApplied) {
        logf("Memory: TEST BUILD: the MEM2 arena limit was not applied earlier in this run, so it is not tried again.\n");
        return false;
    }
    if (g_refused_arena_left_kib || g_refused_heap_grow_kib) {
        logf("Memory: TEST BUILD: the MEM2 arena was not filled, because test_limits.txt asks for more than MEM2 "
             "holds (%s = %u).\n",
             g_refused_arena_left_kib ? "mem2_arena_left_kib" : "heap_grow_kib",
             g_refused_arena_left_kib ? g_refused_arena_left_kib : g_refused_heap_grow_kib);
        return false;
    }
    if (g_arena_left_kib == ~0u) {
        // Most scripts don't use the setting: only "fillarena" asks for it.
        if (required) {
            logf("Memory: TEST BUILD: the MEM2 arena was not filled, because sd:/riftwii/test_limits.txt has no "
                 "\"mem2_arena_left_kib = <number>\" line (missing, misspelt or not a number).\n");
        }
        return !required;
    }
    // "mem2_arena_left_kib = N" (with "heap_grow_kib = H"): the MEM2 arena
    // as a large library's menu leaves it (a tester's: 7 KiB left, the
    // heap 10 MiB free). The heap grows by H KiB first, the arena is then
    // taken down to N KiB, and the heap's block is freed after it (the
    // heap keeps it: its top no longer meets the arena's start, so malloc
    // cannot give it back; the log line says if the arena moved anyway).
    const unsigned asked_kib = g_arena_left_kib;
    void* grown = nullptr;
    if (g_heap_grow_kib) grown = std::malloc(std::size_t(g_heap_grow_kib) << 10);
    const bool grow_failed = g_heap_grow_kib != 0 && grown == nullptr;
    const u32 grown_at = Address(grown);
    const u32 keep = asked_kib << 10;
    const u32 lo = Address(SYS_GetArena2Lo()), hi = Address(SYS_GetArena2Hi());
    if (!grow_failed && hi > lo + keep + 32) skin::Mem2Alloc(hi - lo - keep - 32, skin::Mem2Part::TestBuild);
    const u32 filled_lo = Address(SYS_GetArena2Lo());
    std::free(grown);
    const u32 after_lo = Address(SYS_GetArena2Lo()), after_hi = Address(SYS_GetArena2Hi());
    // What is left says whether the limit holds, not what was tried: the
    // arena may have been smaller already, or Mem2Alloc may have failed or
    // used a gap inside the menu's own blocks.
    const bool sane = after_lo >= kMem2Floor && after_lo <= after_hi && after_hi <= g_mem2_top;
    const u32 left_bytes = sane ? after_hi - after_lo : 0;
    const u32 off_by = left_bytes > keep ? left_bytes - keep : keep - left_bytes;
    constexpr u32 kRoundingBytes = 1024;  // Mem2Alloc's header and 32-byte rounding
    const bool moved_back = after_lo < filled_lo;
    if (grow_failed || moved_back || !sane || off_by > kRoundingBytes) {
        const char* why = grow_failed  ? "the heap could not grow by heap_grow_kib"
                          : !sane      ? "the arena's ends make no sense"
                          : moved_back ? "freeing the heap's block moved the arena back"
                                       : "the arena could not be brought to that size";
        logf("Memory: TEST BUILD: the MEM2 arena limit was NOT applied: %u KiB left was asked for and %u KiB is left, "
             "because %s. This test is void.\n",
             asked_kib, static_cast<unsigned>(left_bytes >> 10), why);
        g_arena_fill = ArenaFill::NotApplied;
        return false;
    }
    g_arena_fill = ArenaFill::Applied;
    logf("Memory: TEST BUILD: MEM2 arena filled, %u KiB left (test_limits.txt); heap grown %u KiB at 0x%08x%s\n",
         static_cast<unsigned>(left_bytes >> 10), g_heap_grow_kib, static_cast<unsigned>(grown_at),
         grown_at != 0 && grown_at < kMem2Floor ? " (in MEM1: raise heap_grow_kib past MEM1's heap)" : "");
    return true;
#else
#ifdef RIFTWII_TEST_BUILD
    if (required) {
        logf("Memory: TEST BUILD: the MEM2 arena was not filled, because this build has no test limits (build with "
             "WII_DEFINES=-DRIFTWII_TEST_LIMITS).\n");
    }
#endif
    return !required;
#endif
}

void TestGameSqueeze(u32& mem1_kib, u32& mem2_kib, u32& mem2_top_kib) {
    mem1_kib = g_game_mem1_kib;
    mem2_kib = g_game_mem2_kib;
    mem2_top_kib = g_game_mem2_top_kib;
}

bool TestWiiMem2Top() { return g_wii_mem2_top; }
bool TestConsoleTypeAsWii() { return g_console_type_as_wii; }
bool TestWiiUCardSlots() { return g_wii_u_card_slots; }
bool TestWiiUPicture() { return g_wii_u_picture; }
u32 TestJellyCutAfter() { return g_jelly_cut_after; }

void DetectDolphin() {
    // Asked while IOS is up: PoisonReloadArea runs mid-reload. Once is
    // enough, so the probe after LogOpen costs nothing a second time.
    static bool asked = false;
    if (asked) return;
    asked = true;
    g_dolphin = running_in_dolphin();
}

void LogLimits() {
    DetectDolphin();
    const u32 mem1_size = *reinterpret_cast<volatile u32*>(0x80000028);
    const u32 mem2_size = *reinterpret_cast<volatile u32*>(0x80003118);
    logf("Memory: MEM1 %u MiB, MEM2 %u MiB%s\n", mem1_size >> 20, mem2_size >> 20,
         mem1_size == 24u << 20 && mem2_size == 64u << 20 ? "" : " (not a Wii's 24 and 64: an emulator override)");
    logf("Memory: limits MEM1 0x%08x-0x%08x, MEM2 0x%08x-0x%08x (below 0x%08x: IOS reloads%s)\n", g_mem1_floor,
         kMem1Ceiling, kMem2Floor, g_mem2_top, kMem2Floor, g_dolphin ? ", poisoned in Dolphin" : "");
    stash::Log();
    if (g_ballast_kib) logf("Memory: TEST BUILD: %u KiB of the heap held back (test_limits.txt)\n", g_ballast_kib);
#ifdef RIFTWII_TEST_LIMITS
    const auto refused = [](const char* setting, unsigned value) {
        if (value == 0) return;
        logf("Memory: TEST BUILD: %s = %u is more than MEM2's %u KiB, so the arena test will not run.\n", setting,
             value, kMaxArenaTestKib);
    };
    refused("mem2_arena_left_kib", g_refused_arena_left_kib);
    refused("heap_grow_kib", g_refused_heap_grow_kib);
#endif
}

// libogc's kernel heap (lwp_wkspace.c), 64 KiB: thread stacks without a
// stack of their own, and the Bluetooth stack's Wii Remote state.
extern "C" u32 __lwp_wkspace_heapfree(void);

// The heap's walk is not locked, and the Bluetooth stack allocates from it
// in interrupts and its own thread, so it is read with interrupts off.
u32 KernelHeapFree() {
    u32 level;
    _CPU_ISR_Disable(level);
    const u32 free_bytes = __lwp_wkspace_heapfree();
    _CPU_ISR_Restore(level);
    return free_bytes;
}

namespace {
// The heap's bytes past MEM2's floor, kept by _sbrk_r's wrapper (below).
volatile u32 g_heap_bytes_in_mem2 = 0;
// The MEM2 by part line, written in place: LogUsage also runs when the
// heap is out of memory. A second LogUsage at once could mix two lines.
char g_parts_line[1024];
}  // namespace

void LogUsage(const char* when) {
    // Every sample first, with interrupts off, then the lines: writing one
    // can wait on the SD card while another thread takes MEM2, and the
    // parts must add up to the MEM2 taken they are set against.
    u32 level;
    _CPU_ISR_Disable(level);
    const u32 mem1_lo = Address(SYS_GetArena1Lo());
    const u32 mem1_hi = Address(SYS_GetArena1Hi());
    const u32 mem2_lo = Address(SYS_GetArena2Lo());
    const u32 mem2_hi = Address(SYS_GetArena2Hi());
    const u32 reusable = skin::Mem2ReusableBytes();
    const u32 heap_in_mem2 = g_heap_bytes_in_mem2;
    const Mem2PartBytes parts = skin::Mem2Parts();
    _CPU_ISR_Restore(level);
    // Count menu gaps as free, but distinguish them from room for malloc.
    const u32 reserved = mem2_lo > kMem2Floor ? mem2_lo - kMem2Floor : 0;
    const u32 shared = mem2_hi > mem2_lo ? mem2_hi - mem2_lo : 0;
    logf("Memory (%s): MEM1 %u KiB taken, %u KiB free; MEM2 %u KiB taken, %u KiB free\n", when,
         Kib(mem1_lo - g_mem1_floor), Kib(mem1_hi > mem1_lo ? mem1_hi - mem1_lo : 0),
         Kib(reserved - std::min(reserved, reusable)), Kib(shared + reusable));
    if (reusable) {
        logf("Memory (%s): %u KiB of free MEM2 is in gaps only the menu can reuse.\n", when, Kib(reusable));
    }
    // Who holds MEM2: the heap's pieces there, each part's Mem2Alloc blocks,
    // and the rest (IOS's and libogc's own, the menu blocks' 32-byte labels)
    // as not named. The menu's free gaps are not taken. Untagged blocks are
    // in the ledger too; the summary adds them to the rest, so they are
    // taken off here like every other part.
    const u32 mem2_taken = reserved - std::min(reserved, reusable);
    u32 accounted = heap_in_mem2;
    for (const u32 part_bytes : parts) accounted += part_bytes;
    const u32 outside_ledger = mem2_taken > accounted ? mem2_taken - accounted : 0;
    mem2_parts_summary(parts, heap_in_mem2, outside_ledger, g_parts_line, sizeof(g_parts_line));
    logf("Memory (%s): MEM2 by part: %s\n", when, g_parts_line);
    logf("Memory (%s): kernel heap %u KiB free of 64\n", when, Kib(KernelHeapFree()));
    if (mem1_hi > kMem1Ceiling || mem2_lo < kMem2Floor) {
        logf("Memory: LIMITS BROKEN: arena 1 ends at 0x%08x, arena 2 starts at 0x%08x\n", mem1_hi, mem2_lo);
    }
    if (g_refused != 0 || g_violations != 0) {
        logf("Memory (%s): %u heap growth request(s) refused for lack of room, %u outside the limits. "
             "The largest refused heap growth was %u bytes.\n", when,
             static_cast<unsigned>(g_refused), static_cast<unsigned>(g_violations),
             static_cast<unsigned>(g_largest_refused_growth));
    }
}

namespace {

// The heap's pieces as _sbrk_r handed them out (below): MEM1's, then
// MEM2's once MEM1 is full.
struct Segment {
    u32 start, end;
};
// The menu's covers and textures take MEM2 between the heap's growths, so
// every cover can start a new piece (25 covers on a tester's Wii U). Past
// the table's end the walk falls back to the heap's limits: 2.7.0 RC3's 8
// pieces made links into the 9th look like damage and refused a launch.
Segment g_segments[64];
volatile u32 g_segment_count = 0;
volatile bool g_segments_lost = false;

// The bytes of [low, high) past MEM2's floor.
u32 BytesInMem2(u32 low, u32 high) {
    const u32 from = std::max(low, kMem2Floor);
    return high > from ? high - from : 0;
}

void NoteGrowth(u32 start, s32 incr) {
    // Counted apart from the table, so growth past its 64 pieces (the
    // covers taking MEM2 between growths) still shows as the heap's.
    if (incr > 0) {
        g_heap_bytes_in_mem2 += BytesInMem2(start, start + static_cast<u32>(incr));
    } else if (incr < 0) {
        const u32 shrunk = BytesInMem2(start - static_cast<u32>(-incr), start);
        const u32 counted = g_heap_bytes_in_mem2;
        g_heap_bytes_in_mem2 = counted - std::min(counted, shrunk);
    }
    const u32 n = g_segment_count;
    if (n > 0 && g_segments[n - 1].end == start) {
        g_segments[n - 1].end = start + static_cast<u32>(incr);
    } else if (incr > 0 && n < sizeof(g_segments) / sizeof(g_segments[0])) {
        g_segments[n] = Segment{start, start + static_cast<u32>(incr)};
        g_segment_count = n + 1;
    } else if (incr > 0) {
        g_segments_lost = true;
    }
}

bool InHeap(u32 address) {
    for (u32 i = 0; i < g_segment_count; ++i)
        if (address >= g_segments[i].start && address < g_segments[i].end) return true;
    if (g_segments_lost)  // a piece past the table: anywhere the heap may grow
        return (address >= g_mem1_floor && address < kMem1Ceiling) || (address >= kMem2Floor && address < g_mem2_top);
    return false;
}

}  // namespace

std::vector<std::pair<u32, u32>> HeapPieces() {
    std::vector<std::pair<u32, u32>> out;
    if (g_segments_lost) {
        out.emplace_back(g_mem1_floor, kMem1Ceiling);
        out.emplace_back(kMem2Floor, g_mem2_top);
        return out;
    }
    for (u32 i = 0; i < g_segment_count; ++i) out.emplace_back(g_segments[i].start, g_segments[i].end);
    return out;
}

namespace {

// 96 bytes around a place in the heap, copied while malloc's lock is held
// (Snap) and logged as hex and text after it is let go (LogSnap): an
// overrun shows what wrote it, and the bytes are the ones the walk saw.
struct HeapSnap {
    u32 from = 0;      // 0: nothing copied
    u8 bytes[96] = {};
    bool in_heap[96] = {};
};

void Snap(HeapSnap& snap, u32 at) {
    snap.from = (at - 48) & ~15u;
    for (u32 i = 0; i < 96; ++i) {
        const u32 address = snap.from + i;
        snap.in_heap[i] = InHeap(address);
        snap.bytes[i] = snap.in_heap[i] ? *reinterpret_cast<const u8*>(address) : 0;
    }
}

void LogSnap(const HeapSnap& snap) {
    if (!snap.from) return;
    for (u32 line = 0; line < 96; line += 16) {
        if (!snap.in_heap[line] && !snap.in_heap[line + 15]) continue;
        char hex[3 * 16 + 1], text[17];
        for (u32 i = 0; i < 16; ++i) {
            const u8 b = snap.bytes[line + i];
            static const char kDigits[] = "0123456789abcdef";
            hex[3 * i] = kDigits[b >> 4];
            hex[3 * i + 1] = kDigits[b & 15];
            hex[3 * i + 2] = ' ';
            text[i] = b >= 0x20 && b < 0x7F ? static_cast<char>(b) : '.';
        }
        hex[3 * 16] = 0;
        text[16] = 0;
        logf("  %08x  %s %s\n", snap.from + line, hex, text);
    }
}

}  // namespace

// newlib's malloc (dlmalloc 2.6): each chunk is prev_size, size (low bit:
// the one before is in use), then for a free chunk its bin links; the top
// chunk is __malloc_av_[2], the bins' headers sit in __malloc_av_ itself.
extern "C" void* __malloc_av_[];
extern "C" void __malloc_lock(struct _reent*);
extern "C" void __malloc_unlock(struct _reent*);

namespace {
// What a walk of the heap found, filled in while malloc's lock is held and
// logged after it is let go (CheckHeap).
struct HeapWalk {
    char problem[160] = {};
    // The bytes round the damaged chunk, round the chunk after it (an
    // overrun from the damaged one shows there) and round a free list's bad
    // link, each copied under the lock; `after` is that next chunk, or 0.
    HeapSnap bad, next, link;
    u32 after = 0;
    u32 chunks = 0;
    u32 free_bytes = 0;
};
bool WalkHeap(HeapWalk& walk, bool with_total);
}

bool CheckHeap(const char* when) {
    logf("Heap check (%s)\n", when);
    // Other threads (the GUI's) allocate too: none while the walk runs. The
    // walk only reads and fills `walk`; nothing is logged until the lock is
    // let go, because logging writes to the SD card and the thread holding
    // the card's lock may be waiting for malloc's: logging under malloc's
    // lock hung the menu at start (Dolphin, a theme with a large music.ogg,
    // the menu stopped on "Reading the SD card...").
    HeapWalk walk;
    __malloc_lock(_REENT);
    const bool ok = WalkHeap(walk, true);
    __malloc_unlock(_REENT);
    if (!ok) {
        logf("Heap check (%s): BROKEN: %s\n", when, walk.problem);
        LogSnap(walk.bad);
        if (walk.after) {
            logf("  the chunk after it, at 0x%08x:\n", walk.after);
            LogSnap(walk.next);
        }
        LogSnap(walk.link);
        return false;
    }
    logf("Heap check (%s): OK, %u chunks in %u piece(s)%s, %u KiB free in the heap\n", when,
         static_cast<unsigned>(walk.chunks), static_cast<unsigned>(g_segment_count), g_segments_lost ? " and more" : "",
         Kib(walk.free_bytes));
    return true;
}

namespace {
bool WalkHeap(HeapWalk& walk, bool with_total) {
    const u32 top = Address(__malloc_av_[2]);
    const u32 bins_lo = Address(__malloc_av_) - 8, bins_hi = Address(__malloc_av_) + 258 * 4;
    const auto link_ok = [&](u32 p) { return InHeap(p) || (p >= bins_lo && p < bins_hi); };
    u32 chunks = 0;
    for (u32 s = 0; s < g_segment_count; ++s) {
        const u32 end = g_segments[s].end;
        u32 p = (g_segments[s].start + 7) & ~7u, before = 0;
        while (p + 8 <= end && p != top) {
            const u32 word = *reinterpret_cast<const u32*>(p + 4);
            const u32 size = word & ~3u;
            if (size == 4) break;  // a fencepost: the segment's end as malloc sees it
            const char* why = nullptr;
            if (size < 16 || (size & 7) != 0 || p + size > end) why = "a size that does not fit";
            else if (p + size != top && p + size + 8 <= end) {
                const u32 next_word = *reinterpret_cast<const u32*>(p + size + 4);
                if ((next_word & 1) == 0) {  // this chunk is free
                    const u32 fd = *reinterpret_cast<const u32*>(p + 8), bk = *reinterpret_cast<const u32*>(p + 12);
                    if (!link_ok(fd) || !link_ok(bk)) why = "a free chunk whose links leave the heap";
                    else if (*reinterpret_cast<const u32*>(p + size) != size) why = "a free chunk whose end disagrees";
                }
            }
            if (why) {
                std::snprintf(walk.problem, sizeof(walk.problem),
                              "%s at 0x%08x (size word 0x%08x, %u chunks in; the one before at 0x%08x)", why, p, word,
                              static_cast<unsigned>(chunks), before);
                Snap(walk.bad, p);
                // A chunk counts as free by the next one's header: an
                // overrun from this chunk's data shows there.
                if (size >= 16 && p + size + 8 <= end) {
                    walk.after = p + size;
                    Snap(walk.next, walk.after);
                }
                return false;
            }
            before = p;
            p += size;
            ++chunks;
        }
    }
    walk.chunks = chunks;
    // The free lists, as mallinfo walks them (each bin's back links until
    // they come round to the bin): a link into memory that is not a chunk
    // made mallinfo itself fault (a tester's Wii U, after an IOS249
    // reload), so they are followed here first, each step checked.
    for (u32 bin = bins_lo + 16; bin + 16 <= bins_hi; bin += 8) {
        u32 p = *reinterpret_cast<const u32*>(bin + 12), steps = 0;
        while (p != bin) {
            const char* why = nullptr;
            if (!InHeap(p) || (p & 7) != 0) why = "a free list that leaves the heap";
            else if (++steps > (g_segments_lost ? 1u << 22 : chunks + 1)) why = "a free list longer than the heap";
            if (why) {
                std::snprintf(walk.problem, sizeof(walk.problem), "%s: bin 0x%08x, link 0x%08x after %u step(s)", why,
                              bin, p, static_cast<unsigned>(steps));
                if (InHeap(p)) Snap(walk.link, p);
                return false;
            }
            p = *reinterpret_cast<const u32*>(p + 12);
        }
    }
    if (with_total) {
        const struct mallinfo info = mallinfo();
        walk.free_bytes = static_cast<u32>(info.fordblks);
    }
    return true;
}
}  // namespace

bool HeapIntact(std::string& problem) {
    HeapWalk walk;
    __malloc_lock(_REENT);
    const bool ok = WalkHeap(walk, false);
    __malloc_unlock(_REENT);
    if (!ok) problem = walk.problem;
    return ok;
}

bool WatchHeap(const char* when) {
    static bool reported = false;
    std::string problem;
    if (HeapIntact(problem)) return true;
    if (!reported) {
        reported = true;
        CheckHeap(when);  // logs it, with the bytes around
    }
    return false;
}

void PoisonReloadArea() {
    if (!g_dolphin || g_mem2_libogc_lo >= kMem2Floor) return;
    u32* p = reinterpret_cast<u32*>(g_mem2_libogc_lo);
    u32* const end = reinterpret_cast<u32*>(kMem2Floor);
    while (p < end) *p++ = 0xDEADBEEF;
    DCFlushRange(reinterpret_cast<void*>(g_mem2_libogc_lo), kMem2Floor - g_mem2_libogc_lo);
}

void FlushMem2Cache() {
    if (g_mem2_top <= g_mem2_libogc_lo) return;  // before Init
    DCFlushRange(reinterpret_cast<void*>(g_mem2_libogc_lo), g_mem2_top - g_mem2_libogc_lo);
}

const char* const kLaunchOutOfMemory =
    "RiftWii ran out of memory while starting the game. Turn off menu music and try again, or send a problem report.";

std::string LaunchOutOfMemoryMessage() { return tr(kLaunchOutOfMemory); }

namespace {

// Held while a launch runs and freed first when it runs out, so the log
// line and the restart after it have room. Small, so that holding it does
// not itself make a big pack fail.
constexpr std::size_t kLaunchSpareBytes = 16 * 1024;
void* g_launch_spare = nullptr;
int g_launch_guards = 0;
std::new_handler g_handler_before_launch = nullptr;

// operator new calls this when malloc fails during a launch. It never
// returns: there is no caller to hand std::bad_alloc to without exceptions.
// What follows is what the menu does with a failed launch (main.cpp), short
// of waiting for A, as the launch's state cannot be trusted any more.
[[noreturn]] void LaunchOutOfMemory() {
    // Anything that fails from here on is not retried here.
    std::set_new_handler(nullptr);
    std::free(g_launch_spare);
    g_launch_spare = nullptr;
    if (reload_terminal_failure()) halt_after_terminal_reload();
    const std::string message = LaunchOutOfMemoryMessage();
    logf("FAILED: %s\n", message.c_str());
    // Neither way out goes back to the launch, whose own clean-up then never runs.
    RunLaunchUndo();
    if (CanRestart()) WarmRestart(RestartKind::LaunchFailed, std::string("The launch failed: ") + message);
    logf("RiftWii cannot restart itself; leaving to the Homebrew Channel.\n");
    std::exit(0);
}

}  // namespace

void LogLaunchOutOfMemory(const std::string& step_error) {
    logf("Launch: out of memory (%s)\n", step_error.empty() ? "no step said more" : step_error.c_str());
}

LaunchMemoryGuard::LaunchMemoryGuard() {
    if (g_launch_guards++ > 0) return;
    g_launch_spare = std::malloc(kLaunchSpareBytes);
    g_handler_before_launch = std::set_new_handler(LaunchOutOfMemory);
}

LaunchMemoryGuard::~LaunchMemoryGuard() {
    if (--g_launch_guards > 0) return;
    std::set_new_handler(g_handler_before_launch);
    std::free(g_launch_spare);
    g_launch_spare = nullptr;
}

namespace {

// Enough for the request that failed to have a chance on its second try
// (a cover's or a list's), small enough not to cost the menu much: MEM1's
// heap has about a megabyte free once the menu runs.
constexpr std::size_t kMenuSpareBytes = 128 * 1024;
// A run that runs out this soon after the restart for it would only do it
// again: it leaves for the Homebrew Channel instead.
constexpr u64 kMenuOutOfMemoryLoopSeconds = 60;
void* g_menu_spare = nullptr;
volatile bool g_menu_out_of_memory = false;
lwp_t g_menu_thread = LWP_THREAD_NULL;
std::string g_menu_restart_notice;
// The restart under way and the thread running it. The handler stays in
// place until the end: with none, a request that fails in another thread
// meanwhile throws std::bad_alloc, which ends RiftWii (a Dolphin test,
// back on the Wii Menu with no line logged).
volatile bool g_menu_restarting = false;
volatile lwp_t g_menu_restarter = LWP_THREAD_NULL;

[[noreturn]] void LeaveAfterMenuOutOfMemory() {
    logf("RiftWii cannot restart itself from here; leaving to the Homebrew Channel.\n");
    LogClose();
    std::exit(0);
}

// A thread with nothing left to run on: it waits for the restart, which
// stops it with every other.
[[noreturn]] void StopForRestart() {
    for (;;) usleep(100000);
}

// operator new calls this when malloc fails while the menu runs. Nothing
// here may allocate: the log line is formatted into the log's own buffer.
void MenuOutOfMemory() {
    // Taken in one step, with the restart noted in the same one: two
    // threads that run out at once must not both free it, and the menu's
    // close (EndMenuMemoryGuard) must not see the spare gone but no restart.
    u32 level;
    _CPU_ISR_Disable(level);
    void* const spare = g_menu_spare;
    g_menu_spare = nullptr;
    if (spare != nullptr) g_menu_out_of_memory = true;
    _CPU_ISR_Restore(level);
    if (spare != nullptr) {
        std::free(spare);
        logf("Memory: the menu ran out (a request the heap could not meet, %u heap growth request(s) refused for lack of "
             "room so far). The largest refused heap growth was %u bytes. Its spare %u KiB was let go so it goes on, "
             "and RiftWii restarts at the menu's next turn.\n", static_cast<unsigned>(g_refused),
             static_cast<unsigned>(g_largest_refused_growth), static_cast<unsigned>(kMenuSpareBytes / 1024));
        LogUsage("out of memory");
        return;  // operator new tries again
    }
    if (g_menu_restarting && LWP_GetSelf() == g_menu_restarter) {
        logf("Memory: the restart itself ran out\n");
        LeaveAfterMenuOutOfMemory();
    }
    // The request was bigger than the spare (a Dolphin test with the heap
    // kept from growing: the very next one). Restarted from whichever
    // thread asked, or this one waits for the restart another runs.
    logf("Memory: the menu ran out again, with no spare left (%s)\n",
         LWP_GetSelf() == g_menu_thread ? "on the menu's thread" : "on another of its threads");
    RestartAfterMenuOutOfMemory();
}

}  // namespace

void GuardMenuMemory(const std::string& restart_notice) {
    g_menu_restart_notice = restart_notice;
    g_menu_thread = LWP_GetSelf();
    if (g_menu_spare == nullptr) g_menu_spare = std::malloc(kMenuSpareBytes);
    std::set_new_handler(MenuOutOfMemory);
}

void EndMenuMemoryGuard() {
    // A shortage after the menu's last turn (the wait for the network's
    // job) still restarts. The handler goes first, so no shortage can come
    // after the check; the spare and the flag are then read in one step,
    // the one MenuOutOfMemory takes the spare and sets the flag in. A
    // request that fails after the handler is gone fails as it did before
    // the menu, and the launch puts its own handler in (LaunchMemoryGuard).
    std::set_new_handler(nullptr);
    u32 level;
    _CPU_ISR_Disable(level);
    void* const spare = g_menu_spare;
    g_menu_spare = nullptr;
    const bool ran_out = g_menu_out_of_memory;
    _CPU_ISR_Restore(level);
    if (ran_out) RestartAfterMenuOutOfMemory();
    // The launch gets the spare back.
    std::free(spare);
}

bool MenuOutOfMemoryRestartDue() { return g_menu_out_of_memory; }


void RestartAfterMenuOutOfMemory() {
    // One restart: a thread that gets here while another runs it waits.
    u32 level;
    _CPU_ISR_Disable(level);
    const bool first = !g_menu_restarting;
    if (first) {
        g_menu_restarting = true;
        g_menu_restarter = LWP_GetSelf();
    }
    _CPU_ISR_Restore(level);
    if (!first) StopForRestart();
    const bool again_at_once = CurrentRestartNote().kind == RestartKind::OutOfMemory &&
                               ticks_to_secs(gettime() - g_run_started) < kMenuOutOfMemoryLoopSeconds;
    if (again_at_once) {
        logf("Memory: the menu ran out again right after restarting for it\n");
        LeaveAfterMenuOutOfMemory();
    }
    if (CanRestart()) WarmRestart(RestartKind::OutOfMemory, g_menu_restart_notice);
    LeaveAfterMenuOutOfMemory();
}

}  // namespace riftwii::wii::mem

// Every heap growth goes through libogc's _sbrk_r (Makefile.wii links
// with --wrap=_sbrk_r). It already stays inside the arenas Init() set;
// this refuses, rather than hands out, anything that would not, so a
// broken limit shows as an allocation failure and a log line instead of
// memory an IOS reload or the apploader later overwrites.
extern "C" void* __real__sbrk_r(struct _reent* r, ptrdiff_t incr);
extern "C" void* __wrap__sbrk_r(struct _reent* r, ptrdiff_t incr) {
    using namespace riftwii::wii::mem;
    u32 level;
    _CPU_ISR_Disable(level);
    void* p = __real__sbrk_r(r, incr);
    if (p == reinterpret_cast<void*>(-1)) {
        if (incr > 0) {
            g_refused = g_refused + 1;
            const u32 growth = static_cast<u32>(incr);
            if (growth > g_largest_refused_growth) g_largest_refused_growth = growth;
        }
    } else if (incr > 0) {
        const u32 start = reinterpret_cast<u32>(p);
        const u32 end = start + static_cast<u32>(incr);
        const bool in_mem1 = start >= g_mem1_floor && end <= kMem1Ceiling;
        const bool in_mem2 = start >= kMem2Floor && end <= g_mem2_top;
        if (!in_mem1 && !in_mem2) {
            __real__sbrk_r(r, -incr);
            g_violations = g_violations + 1;
            const u32 growth = static_cast<u32>(incr);
            if (growth > g_largest_refused_growth) g_largest_refused_growth = growth;
            p = reinterpret_cast<void*>(-1);
        } else {
            NoteGrowth(start, static_cast<s32>(incr));
        }
    } else if (incr < 0) {
        NoteGrowth(reinterpret_cast<u32>(p), static_cast<s32>(incr));
    }
    _CPU_ISR_Restore(level);
    return p;
}

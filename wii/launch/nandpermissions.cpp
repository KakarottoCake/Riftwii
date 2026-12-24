// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nandpermissions.hpp"

#include <gccore.h>
#include <ogc/cache.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <ogc/mutex.h>

#include <cstdio>

#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/nandcheck.hpp"

namespace riftwii::wii {
namespace {

NandPermissionNote* note() {
    return reinterpret_cast<NandPermissionNote*>(mem::kNandPermissionNote);
}

mutex_t g_lock = LWP_MUTEX_NULL;

struct Locked {
    Locked() : acquired(g_lock != LWP_MUTEX_NULL && LWP_MutexLock(g_lock) == 0) {}
    ~Locked() {
        if (acquired) LWP_MutexUnlock(g_lock);
    }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;

    bool acquired;
};

// Format while state is locked, then write to the SD log after unlocking.
// An operation produces at most a search line and one result line.
struct PermissionLog {
    ~PermissionLog() {
        for (unsigned line = 0; line < count; ++line) logf("%s", lines[line]);
    }

    template <typename... Args>
    void Add(const char* format, Args... args) {
        if (count == 2) return;
        std::snprintf(lines[count], sizeof(lines[count]), format, args...);
        ++count;
    }

    char lines[2][512]{};
    unsigned count = 0;
};

unsigned g_users = 0;
int g_open_ios = 0;
int g_open_revision = 0;
// A nested user may outlive the caller that supplied the opening label.
char g_open_who[128] = {};

struct CheckAddress {
    int ios = 0;
    int revision = 0;
    u32 match = 0;
    u32 before = 0;
    // A whole wait (WaitForEffect) ran out under this IOS.
    bool no_effect = false;
};
CheckAddress g_check;
// Whether the note was made since this start. One from before is checked
// against IOS's code (nand_check_at) before anything is written.
bool g_note_is_new = false;
const char* g_recovery = nullptr;
u32 g_recovery_word = 0;

void FlushNote() { DCFlushRange(note(), sizeof(NandPermissionNote)); }

// MEM_PROT keeps IOS's code from the PowerPC: while it is on (bit 0 set,
// 0x0001 on a vWii), reads there give a fill pattern (0x9abcdef0,
// 0x12345678) and writes are dropped. Writing 2 turns it off, and the
// register then reads back with bit 0 clear (0x0000). The change counts
// only once the register reads back that way, so it is read before IOS's
// code is touched. On a console (3 Nov) the close read the word on the
// next instruction, got the fill pattern and left IOS58's check open (the
// opening only worked because its search ran first); with one read of the
// register in between, IOS's code read right at once. If protection never
// reads as off, IOS's code is left alone (protection back as it was)
// rather than read as the fill pattern, which would look like a closed or
// missing check.
constexpr u32 kMemProt = 0x0D8B420A;

bool UnprotectIosCode(u16& was) {
    was = read16(kMemProt);
    write16(kMemProt, 2);
    for (int tries = 0; tries < 1000; ++tries) {
        if ((read16(kMemProt) & 1) == 0) return true;
    }
    write16(kMemProt, was);
    return false;
}

// IOS's code, from 0xD3400000 (MEM2's uncached mirror, where the patch is
// written) to 0xD4000000.
constexpr u32 kIosCodeFrom = 0xD3400000, kIosCodeTo = 0xD4000000;

// Looks for the check in IOS's code through MEM2's cached mirror (the same
// memory at 0x93400000). Through the uncached one every byte the search
// reads is a trip to memory of its own: up to IOS58's check, about 6 MB in,
// that took 0.59 s at every start on a vWii (13 Dec 2026). Cached, each
// 32-byte line comes in one burst. Each piece's lines leave the cache
// before it is read, so nothing cached earlier is read (a line from while
// protection was on would hold the fill pattern), and again afterwards, so
// no stale copy of IOS's code stays behind for a later read. How they
// leave depends on whose memory it is (riftwii/nandcheck.hpp,
// split_for_cache): IOS's lines are invalidated, never written back over
// its code; under an IOS that leaves the PowerPC MEM2 up to 0x935E0000, the
// range's start is RiftWii's own memory, whose lines are flushed so that
// none of its writes is lost. It goes a piece at a time, so only what it
// reads leaves the cache: the search stops at the check, about halfway
// through. `at` is the offset from kIosCodeFrom, the same in either mirror.
bool FindNandCheckCached(std::size_t& at) {
    constexpr u32 kPiece = 64 * 1024;  // even, so the 2-byte steps stay on Thumb code
    constexpr u32 size = kIosCodeTo - kIosCodeFrom;
#if defined(GEKKO)
    constexpr u32 kUncachedToCached = 0x40000000;
    constexpr u32 kIpcBufferEndField = 0x80003134;
    const u32 ios_from = ios_memory_from(read32(kIpcBufferEndField));
    const u32 cached_from = kIosCodeFrom - kUncachedToCached;
    auto* code = reinterpret_cast<u8*>(cached_from);
    const auto leave_cache = [cached_from, ios_from](std::size_t start, std::size_t length) {
        const CacheSplit split = split_for_cache(cached_from + static_cast<u32>(start), static_cast<u32>(length), ios_from);
        if (split.flush_length) DCFlushRange(reinterpret_cast<void*>(split.flush_from), split.flush_length);
        if (split.invalidate_length) {
            DCInvalidateRange(reinterpret_cast<void*>(split.invalidate_from), split.invalidate_length);
        }
    };
#else
    // The host tests map IOS's code once, at its uncached address, with no
    // cache to manage.
    auto* code = reinterpret_cast<u8*>(kIosCodeFrom);
    const auto leave_cache = [](std::size_t, std::size_t) {};
#endif
    return find_nand_check_in_pieces(code, size, kPiece, at, leave_cache);
}

// The opening's store reads back at once, yet IOS may go on refusing files
// (-102) for a while, and then let them through with nothing written again.
// Most likely IOS's own processor still has the old branch in its
// instruction cache, from ES reading files before the opening; the PowerPC
// can't empty that cache. So the opening asks for a file only ES may read
// (every Wii has the Wii Menu's TMD) until IOS stops refusing it, with ES
// calls between the tries to give IOS other code to run: four requests in a
// row without any were all refused. On a vWii (21 Dec 2026) 13 of 18
// openings were let through at the first try, one open and one close; the
// other 5 took 1 to 13 more tries, 3 to 37 ms. If IOS still refuses after
// kEffectMs, the check stays open as before and the callers log what is
// refused; later openings under that IOS then ask once and don't wait, so a
// console the patch does nothing for loses that time only once.
constexpr u32 kEffectMs = 200;
constexpr u64 kWiiMenuTitle = 0x0000000100000002ull;

struct Effect {
    unsigned refusals = 0;
    unsigned ms = 0;
    bool reached = false;  // IOS stopped refusing: the file opened, or
    int error = 0;         // this error, which isn't the check's
};

Effect WaitForEffect(u32 longest_ms) {
    static const char path[64] ATTRIBUTE_ALIGN(32) = "/title/00000001/00000002/content/title.tmd";
    Effect effect;
    const u64 from = gettime();
    for (;;) {
        const s32 fd = IOS_Open(path, ISFS_OPEN_READ);
        if (fd >= 0) IOS_Close(fd);
        effect.ms = static_cast<unsigned>(ticks_to_millisecs(gettime() - from));
        // Any other error is not this check's, so there is nothing to wait for.
        if (fd != -102) {
            effect.reached = true;
            if (fd < 0) effect.error = static_cast<int>(fd);
            return effect;
        }
        ++effect.refusals;
        if (longest_ms == 0 || effect.ms >= longest_ms) return effect;
        u32 ignored = 0;
        ES_GetStoredTMDSize(kWiiMenuTitle, &ignored);
        ES_GetNumTitles(&ignored);
    }
}

enum class CloseResult {
    closed,       // the check is back as it was
    left,         // the word isn't ours to close, or the close didn't take
    unreachable,  // protection didn't turn off: nothing was read, the note stays
};

// After a confirmed opening, only the patched halfword is ours, as in the
// channel installer (#379): IOS may change the other halfword of the same
// word, which must neither block the close nor be undone, and the close
// counts only if it left that other halfword as it found it. The word is
// still read and written whole: smaller uncached stores have hung
// consoles. An opening that never read back whole (failed, or cut off
// before its check) may have damaged either halfword itself, so while the
// patched halfword is the opening's or the original's, it is undone as
// the opening's rollback does, with the whole original word, and counts
// only once that word is back. So does a word still exactly as RiftWii's
// last failed store left it (the note's `left`), whatever that store did
// to the patched halfword. A patched halfword holding anything else
// (IOS reloaded) is left alone and the note dropped. A confirmed close
// that doesn't take (its store damaged either halfword, or didn't land)
// leaves a note for exactly the word it meant to write, the other
// halfword as IOS had it then: that note counts as unconfirmed, so a later
// close or start puts that whole word back, and neither undoes IOS's own
// change nor mistakes the damage for one. `found` is what the word held
// when the close looked, for the log.
CloseResult Restore(u32& found) {
    const NandPermissionNote saved = *note();
    u16 protection = 0;
    found = 0;
    if (!UnprotectIosCode(protection)) return CloseResult::unreachable;
    found = read32(saved.word);
    if (!g_note_is_new) {
        const u32 neighbour = nand_check_neighbour(saved.word, saved.shift);
        if (neighbour == 0 || !nand_check_at(saved.before, read32(neighbour), saved.shift)) {
            write16(kMemProt, protection);
            note()->magic = 0;
            FlushNote();
            return CloseResult::left;
        }
    }
    const unsigned other = saved.shift ^ 16;
    const u16 patched = nand_check_half(found, saved.shift);
    u32 target = saved.before;
    bool ours = false;
    if (saved.opened) {
        ours = nand_check_closed(found, saved.before, saved.shift, target);
    } else {
        ours = patched == 0xE001 || patched == nand_check_half(saved.before, saved.shift) || found == saved.left;
    }
    if (ours) write32(saved.word, target);
    const u32 now = read32(saved.word);
    const bool restored = ours && saved.opened
                              ? nand_check_half(now, saved.shift) == nand_check_half(saved.before, saved.shift) &&
                                    nand_check_half(now, other) == nand_check_half(found, other)
                              : now == saved.before;
    write16(kMemProt, protection);
    if (restored || !ours) {
        note()->magic = 0;
    } else {
        if (saved.opened) {
            note()->before = target;
            note()->after = nand_check_opened(target, saved.shift);
            note()->opened = 0;
        }
        note()->left = now;
        note()->checksum = nand_permission_checksum(*note());
    }
    FlushNote();
    return restored ? CloseResult::closed : CloseResult::left;
}

}  // namespace

void InitNandPermissionLock() {
    // main calls this after memory setup and before starting any readers.
    if (g_lock == LWP_MUTEX_NULL) LWP_MutexInit(&g_lock, false);
}

void RecoverNandPermissions() {
    // Startup only, before the mutex or any reader threads exist.
    g_users = 0;
    g_check = {};
    g_note_is_new = false;
    g_open_ios = IOS_GetVersion();
    g_open_revision = IOS_GetRevision();
    std::snprintf(g_open_who, sizeof(g_open_who), "%s", "Start-up recovery");
    // No IOS requests, allocation or logging before the SD card is mounted.
    // Random game memory must never become a pointer to write through.
    if (!nand_permission_note_valid(*note())) return;
    g_recovery_word = note()->word;
    if (note()->ios != static_cast<u32>(IOS_GetVersion())) {
        note()->magic = 0;
        FlushNote();
        g_recovery = "the saved IOS patch belongs to another IOS and was discarded";
    } else if (read32(0x0D800064) != 0xFFFFFFFF) {
        g_recovery = "the saved IOS patch could not be checked without hardware access";
    } else {
        u32 found = 0;
        switch (Restore(found)) {
        case CloseResult::closed:
            g_recovery = "the NAND permission check left by an interrupted run was closed";
            break;
        case CloseResult::left:
            g_recovery = "the saved NAND permission patch no longer matches, or could not be closed";
            break;
        case CloseResult::unreachable:
            g_recovery = "the saved NAND permission patch could not be checked: memory protection did not turn off";
            break;
        }
    }
}

void LogNandPermissionRecovery() {
    if (!g_recovery) return;
    logf("Start-up recovery: %s (word 0x%08x).\n", g_recovery, g_recovery_word);
    g_recovery = nullptr;
}

namespace {

bool OpenPermissions(const char* who, PermissionLog& messages) {
    const int ios = IOS_GetVersion();
    const int revision = IOS_GetRevision();
    if (g_users && g_open_ios == ios && g_open_revision == revision) {
        ++g_users;
        return true;
    }
    // Reloads through RiftWii clear this explicitly, including same-IOS
    // reloads. Also discard a cache whose IOS identity changed elsewhere.
    const bool ios_changed = g_open_ios != ios || g_open_revision != revision;
    if (g_users || (ios_changed && nand_permission_note_valid(*note()))) {
        // A known revision change is a reload too. Do not let the old
        // live note authorize a restore into the new revision's code.
        note()->magic = 0;
        FlushNote();
    }
    g_users = 0;
    if (g_check.ios != ios || g_check.revision != revision) g_check = {};
    if (read32(0x0D800064) != 0xFFFFFFFF) {
        messages.Add("%s: no hardware access; IOS%d is left as it is.\n", who, IOS_GetVersion());
        return false;
    }
    // A failed restore retains the note, and must not be overwritten by a
    // second patch. Retry it while the same IOS is still running. A retry
    // that drops the note (the word is no longer the patch's: IOS reloaded)
    // leaves nothing in the way, so the opening goes on.
    u32 found = 0;
    if (nand_permission_note_valid(*note()) && note()->ios == static_cast<u32>(IOS_GetVersion())) {
        const CloseResult earlier = Restore(found);
        if (earlier != CloseResult::closed && nand_permission_note_valid(*note())) {
            messages.Add("%s: the earlier NAND permission patch could not be closed%s; no new patch was made.\n", who,
                         earlier == CloseResult::unreachable ? " (memory protection did not turn off)" : "");
            return false;
        }
    }
    u16 protection = 0;
    if (!UnprotectIosCode(protection)) {
        messages.Add("%s: IOS%d's memory protection did not turn off; IOS is left as it is.\n", who, IOS_GetVersion());
        return false;
    }
    if (g_check.match) {
        const NandCheckStore cached = nand_check_store(g_check.match);
        if (read32(cached.word) != g_check.before) g_check = {};
    }
    if (!g_check.match) {
        messages.Add("%s: checking IOS%d's NAND permission code before opening it.\n", who, ios);
        std::size_t at = 0;
        if (!FindNandCheckCached(at)) {
            write16(kMemProt, protection);
            messages.Add("%s: IOS%d's NAND permission check was not found.\n", who, ios);
            return false;
        }
        const u32 match = kIosCodeFrom + static_cast<u32>(at);
        const NandCheckStore store = nand_check_store(match);
        const u32 before = read32(store.word);
        // The search and store are separate reads. Never patch a branch
        // that stopped being the original check in between them.
        if (nand_check_half(before, store.shift) != 0xD001) {
            write16(kMemProt, protection);
            messages.Add("%s: IOS%d's NAND permission code changed before it could be opened.\n", who, ios);
            return false;
        }
        g_check = {ios, revision, match, before};
    }
    const u32 match = g_check.match;
    const NandCheckStore store = nand_check_store(match);
    const u32 before = read32(store.word);
    if (before != g_check.before) {
        g_check = {};
        write16(kMemProt, protection);
        messages.Add("%s: IOS%d's NAND permission code changed before it could be opened.\n", who, ios);
        return false;
    }
    const u32 after = nand_check_opened(before, store.shift);
    NandPermissionNote saved;
    saved.magic = 0x52574E50;
    saved.ios = IOS_GetVersion();
    saved.word = store.word;
    saved.before = before;
    saved.after = after;
    saved.shift = store.shift;
    saved.left = before;
    saved.checksum = nand_permission_checksum(saved);
    g_open_ios = ios;
    g_open_revision = revision;
    std::snprintf(g_open_who, sizeof(g_open_who), "%s", who);
    *note() = saved;
    g_note_is_new = true;
    FlushNote();
    // One aligned 32-bit store: smaller uncached stores have hung consoles.
    write32(store.word, after);
    const u32 read_back = read32(store.word);
    // A failed own write may be partial, the other halfword included:
    // rollback writes the whole original word, and the note goes only once
    // that whole word is back (unlike Restore, where the other halfword is
    // IOS's to change while the check is open). It is read back before
    // protection returns, which would hide it behind the fill pattern.
    u32 rolled = read_back;
    if (read_back != after) {
        write32(store.word, before);
        rolled = read32(store.word);
    }
    write16(kMemProt, protection);
    if (read_back != after) {
        if (rolled == before) {
            note()->magic = 0;
        } else {
            note()->left = rolled;
            note()->checksum = nand_permission_checksum(*note());
        }
        FlushNote();
        messages.Add("%s: IOS%d's NAND permission write at 0x%08x failed (read 0x%08x).\n",
                     who, IOS_GetVersion(), store.word, read_back);
        return false;
    }
    note()->opened = 1;
    note()->left = after;
    note()->checksum = nand_permission_checksum(*note());
    FlushNote();
    g_users = 1;
    const Effect effect = WaitForEffect(g_check.no_effect ? 0 : kEffectMs);
    g_check.no_effect = !effect.reached;
    if (effect.refusals == 0 && effect.error != 0) {
        messages.Add("%s: IOS%d's NAND permission check opened at 0x%08x; the file that tests it gave error %d.\n", who,
                     IOS_GetVersion(), match, effect.error);
    } else if (effect.refusals == 0) {
        messages.Add("%s: IOS%d's NAND permission check opened at 0x%08x.\n", who, IOS_GetVersion(), match);
    } else if (effect.error != 0) {
        messages.Add("%s: IOS%d's NAND permission check opened at 0x%08x; IOS refused files at first, then gave "
                     "error %d (%u refusal(s), %u ms).\n",
                     who, IOS_GetVersion(), match, effect.error, effect.refusals, effect.ms);
    } else {
        messages.Add("%s: IOS%d's NAND permission check opened at 0x%08x; IOS %s (%u refusal(s), %u ms).\n", who,
                     IOS_GetVersion(), match,
                     effect.reached ? "refused files at first, then let them through" : "still refuses files",
                     effect.refusals, effect.ms);
    }
    return true;
}

void ClosePermissions(const char* who, PermissionLog& messages, bool all = false) {
    if (all) {
        const bool had_users = g_users != 0;
        g_users = 0;
        // A failed close or opening rollback can leave cleanup with no users.
        if (!had_users && !nand_permission_note_valid(*note())) return;
    } else {
        if (g_users == 0) return;
        if (--g_users != 0) return;
    }
    // Attribute the one close to the batch that made the opening, even
    // if its last nested user is the one to release it.
    who = g_open_who;
    if (!nand_permission_note_valid(*note())) {
        messages.Add("%s: the NAND permission patch's saved state is damaged; IOS was left as it is.\n", who);
        return;
    }
    const NandPermissionNote saved = *note();
    const bool ios_changed = saved.ios != static_cast<u32>(IOS_GetVersion()) || g_open_revision != IOS_GetRevision();
    if (ios_changed || read32(0x0D800064) != 0xFFFFFFFF) {
        g_check = {};
        if (ios_changed) {
            note()->magic = 0;
            FlushNote();
        }
        messages.Add("%s: the NAND permission check cannot be restored under this IOS or without hardware access.\n", who);
        return;
    }
    u32 found = 0;
    switch (Restore(found)) {
    case CloseResult::closed:
        messages.Add("%s: IOS%d's NAND permission check closed (word 0x%08x, expected 0x%08x).\n",
                     who, IOS_GetVersion(), saved.word, saved.after);
        break;
    case CloseResult::left:
        messages.Add("%s: IOS%d's NAND permission check changed or could not be closed (word 0x%08x read 0x%08x, "
                     "original 0x%08x, opened 0x%08x).\n",
                     who, IOS_GetVersion(), saved.word, found, saved.before, saved.after);
        break;
    case CloseResult::unreachable:
        messages.Add("%s: IOS%d's memory protection did not turn off, so its NAND permission check (word 0x%08x) was "
                     "not read or closed; the next opening or start tries the close again.\n",
                     who, IOS_GetVersion(), saved.word);
        break;
    }
}

}  // namespace

bool open_nand_permissions(const char* who) {
    PermissionLog messages;
    Locked lock;
    if (!lock.acquired) return false;
    return OpenPermissions(who, messages);
}

void close_nand_permissions(const char* who) {
    PermissionLog messages;
    Locked lock;
    if (!lock.acquired) return;
    ClosePermissions(who, messages);
}

bool CloseAllNandPermissions(const char* who) {
    PermissionLog messages;
    Locked lock;
    if (!lock.acquired) return true;  // before the lock is made nothing has been opened
    ClosePermissions(who, messages, true);
    g_check = {};
    // A close that did not take keeps the note. One from before this start,
    // or one that can't be looked at without hardware access, says nothing
    // about this IOS.
    return !g_note_is_new || !nand_permission_note_valid(*note()) || read32(0x0D800064) != 0xFFFFFFFF;
}

}  // namespace riftwii::wii

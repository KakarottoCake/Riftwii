// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "nandpermissions.hpp"
#include "memlimits.hpp"
#include "riftwii/nandcheck.hpp"

#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <iostream>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

#if defined(_WIN32) || defined(__CYGWIN__)
#include <windows.h>
#elif defined(__linux__)
#include <sys/mman.h>
#endif

namespace {
constexpr u32 kCode = 0xD3400000;
constexpr u32 kWord = kCode + 0x100;
constexpr u32 kBefore = 0x428BD001;
u32 current = kBefore;
u32 after_word = 0x25660000;  // the check's last halfword, in the next word
u16 protection = 1;
int ios = 58;
int revision = 6176;
bool hardware = true;
bool fail_write = false;
bool fail_restore = false;
bool damage_other = false;  // the original word goes back with the other halfword damaged
bool damage_opening = false;  // the opening write lands with the other halfword damaged
bool damage_any = false;  // every write lands with the other halfword damaged
bool damage_patched = false;  // every write lands with the patched halfword damaged
// As on a console: a MEM_PROT write lands only once the register is read
// again, writing 2 reads back as 0x0000 (off), and while protection is on
// (bit 0), IOS's code reads as a fill pattern and drops writes.
bool posted_protection = false;
bool stuck_protection = false;  // turning protection off never lands
bool protection_pending = false;
u16 protection_next = 0;
unsigned writes = 0;
unsigned scans = 0;
unsigned openings = 0;
unsigned closings = 0;
// IOS's processor running the old branch from its instruction cache: an
// open is refused this many ES calls after the store.
unsigned stale_es_calls = 0;
s32 probe_error = 0;  // another error than the check's, when not 0
s32 late_error = 0;   // the same, but only once the check lets files through
unsigned probes = 0;
unsigned probe_closes = 0;
unsigned es_calls = 0;
u64 now_ms = 0;
std::mutex permission_mutex;
std::mutex log_mutex;
thread_local bool permission_locked = false;
unsigned mutex_initializations = 0;
std::atomic<unsigned> logs_while_locked{0};

void* map_at(u32 address, std::size_t size) {
#if defined(_WIN32) || defined(__CYGWIN__)
    return VirtualAlloc(reinterpret_cast<void*>(static_cast<std::uintptr_t>(address)), size,
                        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#elif defined(__linux__)
    void* result = mmap(reinterpret_cast<void*>(static_cast<std::uintptr_t>(address)), size,
                        PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    return result == MAP_FAILED ? nullptr : result;
#else
    (void)address;
    (void)size;
    return nullptr;
#endif
}
}  // namespace

s32 LWP_MutexInit(mutex_t* mutex, bool recursive) {
    if (recursive) return -1;
    ++mutex_initializations;
    *mutex = 1;
    return 0;
}
s32 LWP_MutexLock(mutex_t mutex) {
    if (mutex != 1) return -1;
    permission_mutex.lock();
    permission_locked = true;
    return 0;
}
s32 LWP_MutexUnlock(mutex_t mutex) {
    if (mutex != 1 || !permission_locked) return -1;
    permission_locked = false;
    permission_mutex.unlock();
    return 0;
}

u64 gettime() { return now_ms; }
u64 ticks_to_millisecs(u64 ticks) { return ticks; }
s32 IOS_Open(const char* path, u32) {
    ++probes;
    ++now_ms;
    if (std::strcmp(path, "/title/00000001/00000002/content/title.tmd") != 0) return -4;
    if (probe_error != 0) return probe_error;
    if ((current & 0xFFFFu) != 0xE001u || stale_es_calls != 0) return -102;
    return late_error != 0 ? late_error : 7;
}
s32 IOS_Close(s32 fd) {
    if (fd == 7) ++probe_closes;
    return 0;
}
s32 ES_GetStoredTMDSize(u64, u32*) {
    ++es_calls;
    if (stale_es_calls) --stale_es_calls;
    return 0;
}
s32 ES_GetNumTitles(u32*) {
    ++es_calls;
    if (stale_es_calls) --stale_es_calls;
    return 0;
}
int IOS_GetVersion() { return ios; }
int IOS_GetRevision() { return revision; }
u16 read16(u32) {
    if (protection_pending) {
        protection = protection_next;
        protection_pending = false;
    }
    return protection;
}
u32 read32(u32 address) {
    if (address == 0x0D800064) return hardware ? 0xFFFFFFFF : 0;
    if (address != kWord && address != kWord + 4) return 0;
    if ((protection & 1) != 0) return 0x9ABCDEF0u;
    return address == kWord ? current : after_word;
}
void write16(u32, u16 value) {
    if (stuck_protection && value == 2) return;
    const u16 reads_back = value == 2 ? 0 : value;
    if (posted_protection) {
        protection_next = reads_back;
        protection_pending = true;
    } else {
        protection = reads_back;
    }
}
void write32(u32 address, u32 value) {
    if (address != kWord || (protection & 1) != 0) return;
    ++writes;
    if (damage_patched) current = (value & 0xFFFF0000u) | 0xBEEFu;
    else if (damage_any) current = 0xDEAD0000u | (value & 0x0000FFFFu);
    else if (value == kBefore && damage_other) current = 0xDEAD0000u | (kBefore & 0x0000FFFFu);
    else if (value != kBefore && damage_opening) current = 0xDEAD0000u | (value & 0x0000FFFFu);
    else if (value != kBefore && fail_write) current = 0xDEADBEEF;
    else if (value != kBefore || !fail_restore) current = value;
}
namespace riftwii::wii {
std::string g_last_log;  // the last line logged, to check what recovery says
void logf(const char* format, ...) {
    if (permission_locked) ++logs_while_locked;
    std::lock_guard<std::mutex> lock(log_mutex);
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    g_last_log = line;
    if (g_last_log.find("checking IOS") != std::string::npos) ++scans;
    if (g_last_log.find("check opened at") != std::string::npos) ++openings;
    if (g_last_log.find("check closed (") != std::string::npos) ++closings;
}
}

int main() {
    using namespace riftwii;
    using namespace riftwii::wii;
    if (!map_at(kCode, 0xC00000) || !map_at(mem::kRestartArea, mem::kRestartBytes)) {
        std::cout << "No memory at the Wii's addresses\n";
        return 77;
    }
    auto* code = reinterpret_cast<u8*>(static_cast<std::uintptr_t>(kCode));
    std::memcpy(code + 0x100, kNandCheck, sizeof(kNandCheck));
    auto* saved = reinterpret_cast<NandPermissionNote*>(static_cast<std::uintptr_t>(mem::kNandPermissionNote));
    *saved = NandPermissionNote{};
    unsigned failures = 0;
    const auto check = [&](bool passed) {
        if (!passed) ++failures;
    };
    RecoverNandPermissions();
    InitNandPermissionLock();
    InitNandPermissionLock();
    check(mutex_initializations == 1);
    check(open_nand_permissions("test"));
    check(nand_permission_note_valid(*saved));
    check(protection == 1);
    // A reset between opening a protected file and the scope's cleanup.
    RecoverNandPermissions();
    check(current == kBefore && saved->magic == 0);
    check(open_nand_permissions("test"));
    close_nand_permissions("test");
    check(current == kBefore && saved->magic == 0);
    // IOS changed the other halfword while the patch was open: the close
    // puts back only the patched halfword and keeps IOS's change.
    check(open_nand_permissions("test"));
    current = (current & 0x0000FFFFu) | 0x12340000u;
    close_nand_permissions("test");
    check(current == 0x1234D001u && saved->magic == 0);
    current = kBefore;
    // Failed cleanup remains recoverable at the next start.
    check(open_nand_permissions("test"));
    fail_restore = true;
    close_nand_permissions("test");
    check(nand_permission_note_valid(*saved));
    fail_restore = false;
    RecoverNandPermissions();
    check(current == kBefore && saved->magic == 0);
    // Another IOS or changed code must never be restored from old bytes.
    check(open_nand_permissions("test"));
    const unsigned before_reload = writes;
    ios = 55;
    RecoverNandPermissions();
    check(writes == before_reload && saved->magic == 0);
    ios = 58;
    current = kBefore;
    check(open_nand_permissions("test"));
    current = 0x11223344;
    const unsigned before_changed = writes;
    RecoverNandPermissions();
    check(writes == before_changed && saved->magic == 0);
    current = kBefore;
    fail_write = true;
    check(!open_nand_permissions("test"));
    check(current == kBefore && saved->magic == 0 && protection == 1);
    // A failed opening whose rollback leaves the other halfword damaged
    // (the patched one back): the note stays, as the whole word isn't.
    damage_other = true;
    check(!open_nand_permissions("test"));
    check(current == 0xDEADD001u && nand_permission_note_valid(*saved));
    damage_other = false;
    // The next start's recovery: the opening was never confirmed, so the
    // damage is taken as its own and the whole original word goes back.
    RecoverNandPermissions();
    LogNandPermissionRecovery();
    check(saved->magic == 0 && current == kBefore);
    check(riftwii::wii::g_last_log.find("was closed") != std::string::npos);
    current = kBefore;
    fail_write = false;
    // A failed opening that left the patched halfword opened and the other
    // one damaged, with its rollback failing too: the next start puts the
    // whole original word back, not just the patched halfword, and keeps
    // the note until that word is back.
    damage_opening = true;
    fail_restore = true;
    check(!open_nand_permissions("test"));
    check(current == 0xDEADE001u && nand_permission_note_valid(*saved) && saved->opened == 0);
    damage_opening = false;
    RecoverNandPermissions();
    check(current == 0xDEADE001u && nand_permission_note_valid(*saved));
    fail_restore = false;
    RecoverNandPermissions();
    LogNandPermissionRecovery();
    check(current == kBefore && saved->magic == 0);
    check(riftwii::wii::g_last_log.find("was closed") != std::string::npos);
    check(open_nand_permissions("test"));
    check(saved->opened == 1 && nand_permission_note_valid(*saved));
    close_nand_permissions("test");
    check(current == kBefore && saved->magic == 0);
    // A close whose store damages the other halfword isn't reported as
    // closed: the note stays, for the word the close meant to write, and
    // the next start puts that whole word back.
    check(open_nand_permissions("test"));
    damage_other = true;
    close_nand_permissions("test");
    damage_other = false;
    check(current == 0xDEADD001u && nand_permission_note_valid(*saved));
    check(saved->opened == 0 && saved->before == kBefore);
    check(riftwii::wii::g_last_log.find("could not be closed") != std::string::npos);
    RecoverNandPermissions();
    LogNandPermissionRecovery();
    check(current == kBefore && saved->magic == 0);
    check(riftwii::wii::g_last_log.find("was closed") != std::string::npos);
    // The same after IOS changed the other halfword while the check was
    // open: the repair keeps IOS's change, not the original word.
    check(open_nand_permissions("test"));
    current = 0x1234E001u;
    damage_any = true;
    close_nand_permissions("test");
    damage_any = false;
    check(current == 0xDEADD001u && nand_permission_note_valid(*saved) && saved->before == 0x1234D001u);
    CloseAllNandPermissions("retry");
    check(current == 0x1234D001u && saved->magic == 0);
    // A note from before this start is acted on only where the check is.
    // Not when its word was never the check's:
    current = kBefore;
    check(open_nand_permissions("test"));
    saved->before = 0x1234D001u;
    saved->after = 0x1234E001u;
    current = saved->left = saved->after;
    saved->checksum = nand_permission_checksum(*saved);
    check(nand_permission_note_valid(*saved));
    const unsigned before_elsewhere = writes;
    RecoverNandPermissions();
    check(writes == before_elsewhere && current == 0x1234E001u && saved->magic == 0 && protection == 1);
    // nor when the code after that word is not the check's,
    current = kBefore;
    check(open_nand_permissions("test"));
    after_word = 0x25670000;
    const unsigned before_other_code = writes;
    RecoverNandPermissions();
    check(writes == before_other_code && current == 0x428BE001u && saved->magic == 0 && protection == 1);
    after_word = 0x25660000;
    // also when the start could not look, and a later opening does.
    current = kBefore;
    check(open_nand_permissions("test"));
    hardware = false;
    RecoverNandPermissions();
    check(nand_permission_note_valid(*saved));
    hardware = true;
    after_word = 0x25670000;
    const unsigned before_later = writes;
    check(!open_nand_permissions("test"));
    check(writes == before_later && current == 0x428BE001u && saved->magic == 0);
    after_word = 0x25660000;
    current = kBefore;
    // A close whose store damages the patched halfword itself: the note
    // stays, remembering the word as that store left it, and the next start
    // still knows that word as its own and puts the original back.
    check(open_nand_permissions("test"));
    damage_patched = true;
    close_nand_permissions("test");
    damage_patched = false;
    check(current == 0x428BBEEFu && nand_permission_note_valid(*saved) && saved->left == 0x428BBEEFu);
    RecoverNandPermissions();
    LogNandPermissionRecovery();
    check(current == kBefore && saved->magic == 0);
    check(riftwii::wii::g_last_log.find("was closed") != std::string::npos);
    // The same, but the word changed again before the next start (IOS
    // reloaded): not RiftWii's any more, so it is left alone.
    check(open_nand_permissions("test"));
    damage_patched = true;
    close_nand_permissions("test");
    damage_patched = false;
    current = 0x11223344u;
    const unsigned before_moved = writes;
    RecoverNandPermissions();
    check(writes == before_moved && current == 0x11223344u && saved->magic == 0);
    current = kBefore;
    // An opening whose store and rollback both damage the patched halfword:
    // the next start puts the original back.
    damage_patched = true;
    const unsigned before_failed_open = writes;
    check(!open_nand_permissions("test"));
    check(writes == before_failed_open + 2);  // the opening store and its rollback
    damage_patched = false;
    check(current == 0x428BBEEFu && nand_permission_note_valid(*saved) && saved->left == 0x428BBEEFu);
    RecoverNandPermissions();
    check(current == kBefore && saved->magic == 0);
    // MEM_PROT writes that land late (a console, 3 Nov): the opening and
    // the close wait until protection is off before touching IOS's code.
    posted_protection = true;
    check(open_nand_permissions("test"));
    check(current == 0x428BE001u);
    close_nand_permissions("test");
    check(current == kBefore && saved->magic == 0);
    posted_protection = false;
    read16(0x0D8B420A);  // the last restore of the register lands
    check(protection == 1);
    // Protection that never turns off: IOS's code is left alone, so an open
    // patch keeps its note (and blocks a new one) until a later close can
    // reach it, and an opening is refused without a write.
    check(open_nand_permissions("test"));
    stuck_protection = true;
    close_nand_permissions("test");
    check(current == 0x428BE001u && nand_permission_note_valid(*saved) && protection == 1);
    check(riftwii::wii::g_last_log.find("did not turn off") != std::string::npos);
    check(!open_nand_permissions("test"));
    // Start-up recovery can't reach it either, and changes nothing.
    RecoverNandPermissions();
    LogNandPermissionRecovery();
    check(current == 0x428BE001u && nand_permission_note_valid(*saved) && protection == 1);
    check(riftwii::wii::g_last_log.find("did not turn off") != std::string::npos);
    stuck_protection = false;
    RecoverNandPermissions();
    check(current == kBefore && saved->magic == 0);
    // A note left by a close that couldn't reach IOS, then an IOS reload:
    // the retry drops the note (the word is the original again), and the
    // opening goes on instead of being refused.
    check(open_nand_permissions("test"));
    stuck_protection = true;
    close_nand_permissions("test");
    stuck_protection = false;
    check(nand_permission_note_valid(*saved));
    current = 0x5678D001u;  // the reloaded IOS's word: unpatched, not the note's original
    check(open_nand_permissions("test"));
    check(current == 0x5678E001u && saved->opened == 1 && saved->before == 0x5678D001u);
    close_nand_permissions("test");
    check(current == 0x5678D001u && saved->magic == 0);
    current = kBefore;
    stuck_protection = true;
    const unsigned before_stuck = writes;
    check(!open_nand_permissions("test"));
    check(writes == before_stuck && saved->magic == 0 && protection == 1);
    stuck_protection = false;
    check(open_nand_permissions("test"));
    saved->word = 0x80000000;
    saved->checksum = nand_permission_checksum(*saved);
    const unsigned before_bad = writes;
    RecoverNandPermissions();
    check(writes == before_bad);

    current = kBefore;
    *saved = {};
    RecoverNandPermissions();
    const unsigned before_nested = writes;
    const unsigned openings_before_nested = openings;
    const unsigned closings_before_nested = closings;
    {
        NandPermissionSession batch("batch", false);
        check(writes == before_nested);
        check(batch.Open());
        check(batch.Open());  // one acquisition even when asked repeatedly
        {
            NandPermissionSession inner("inner");
            check(inner.IsOpen());
            check(writes == before_nested + 1);
        }
        check(current == 0x428BE001u && nand_permission_note_valid(*saved));
        check(closings == closings_before_nested);
    }
    check(writes == before_nested + 2 && current == kBefore && saved->magic == 0);
    check(openings == openings_before_nested + 1 && closings == closings_before_nested + 1);
    check(g_last_log.find("batch:") == 0);

    // The opening label belongs to the session state after the original
    // caller releases both its acquisition and its temporary string.
    {
        std::string label = "temporary opening label";
        check(open_nand_permissions(label.c_str()));
        check(open_nand_permissions("longer lived user"));
        close_nand_permissions(label.c_str());
        label.assign(label.size(), 'x');
    }
    close_nand_permissions("longer lived user");
    check(g_last_log.find("temporary opening label:") == 0);
    check(current == kBefore && saved->magic == 0);

    // IOS lets files through at once: one open, one close, no ES call.
    probes = probe_closes = es_calls = 0;
    check(open_nand_permissions("at once"));
    check(probes == 1 && probe_closes == 1 && es_calls == 0);
    check(g_last_log.find("opened at 0xd3400100.") != std::string::npos);
    // A nested opening does not ask again.
    check(open_nand_permissions("nested"));
    check(probes == 1);
    close_nand_permissions("nested");
    close_nand_permissions("at once");
    // IOS still runs the old branch: the opening returns only once a file
    // is let through, and says so.
    probes = probe_closes = es_calls = 0;
    stale_es_calls = 5;
    check(open_nand_permissions("stale"));
    check(stale_es_calls == 0 && probes == 4 && probe_closes == 1);
    check(g_last_log.find("then let them through (3 refusal(s), 4 ms)") != std::string::npos);
    close_nand_permissions("stale");
    check(current == kBefore && saved->magic == 0);
    // It never does: the wait ends, and the check is open as before, with a
    // close that still puts it back.
    probes = probe_closes = 0;
    stale_es_calls = 1000000;
    check(open_nand_permissions("always stale"));
    check(probes == 200 && probe_closes == 0 && current == 0x428BE001u);
    check(g_last_log.find("still refuses files (200 refusal(s), 200 ms)") != std::string::npos);
    close_nand_permissions("always stale");
    check(current == kBefore && saved->magic == 0);
    // The next opening under that IOS asks once and doesn't wait again.
    probes = es_calls = 0;
    check(open_nand_permissions("still stale"));
    check(probes == 1 && es_calls == 0 && current == 0x428BE001u);
    check(g_last_log.find("still refuses files (1 refusal(s)") != std::string::npos);
    close_nand_permissions("still stale");
    // After a handoff or a reload, or once a file was let through, an
    // opening waits again.
    CloseAllNandPermissions("handoff");
    probes = 0;
    stale_es_calls = 5;
    check(open_nand_permissions("after a handoff"));
    check(probes == 4);
    close_nand_permissions("after a handoff");
    stale_es_calls = 1000000;
    check(open_nand_permissions("stale again"));
    close_nand_permissions("stale again");
    stale_es_calls = 0;
    check(open_nand_permissions("let through"));
    close_nand_permissions("let through");
    // Refused, then another error: no more tries, and the log doesn't say
    // the file was let through.
    probes = probe_closes = 0;
    stale_es_calls = 5;
    late_error = -106;
    check(open_nand_permissions("late error"));
    check(probes == 4 && probe_closes == 0);
    check(g_last_log.find("then gave error -106 (3 refusal(s), 4 ms)") != std::string::npos);
    check(g_last_log.find("let them through") == std::string::npos);
    close_nand_permissions("late error");
    late_error = 0;
    probes = 0;
    stale_es_calls = 5;
    check(open_nand_permissions("waits again"));
    check(probes == 4);
    close_nand_permissions("waits again");
    check(current == kBefore && saved->magic == 0);
    // An error that isn't the check's is nothing to wait for.
    probes = es_calls = 0;
    probe_error = -106;
    check(open_nand_permissions("no such file"));
    check(probes == 1 && es_calls == 0);
    check(g_last_log.find("the file that tests it gave error -106") != std::string::npos);
    close_nand_permissions("no such file");
    probe_error = 0;
    // An opening that fails asks nothing of IOS.
    probes = 0;
    stuck_protection = true;
    check(!open_nand_permissions("not opened"));
    stuck_protection = false;
    check(probes == 0);

    // All readers acquire together and stay alive until every acquisition
    // finished: no reader may restore the check while the others hold it.
    const unsigned writes_before_threads = writes;
    const unsigned openings_before_threads = openings;
    const unsigned closings_before_threads = closings;
    std::atomic<unsigned> ready{0};
    std::atomic<unsigned> acquired{0};
    std::atomic<unsigned> open_failures{0};
    std::atomic<bool> start{false};
    std::atomic<bool> release{false};
    std::vector<std::thread> readers;
    constexpr unsigned kReaders = 8;
    for (unsigned reader = 0; reader < kReaders; ++reader) {
        readers.emplace_back([&] {
            ++ready;
            while (!start.load()) std::this_thread::yield();
            const bool opened = open_nand_permissions("concurrent reader");
            if (!opened) ++open_failures;
            ++acquired;
            while (!release.load()) std::this_thread::yield();
            if (opened) close_nand_permissions("concurrent reader");
        });
    }
    while (ready.load() != kReaders) std::this_thread::yield();
    start = true;
    while (acquired.load() != kReaders) std::this_thread::yield();
    check(open_failures == 0);
    check(writes == writes_before_threads + 1 && current == 0x428BE001u);
    release = true;
    for (std::thread& reader : readers) reader.join();
    check(writes == writes_before_threads + 2 && current == kBefore && saved->magic == 0);
    check(openings == openings_before_threads + 1 && closings == closings_before_threads + 1);
    check(logs_while_locked == 0 && mutex_initializations == 1);

    // Handoff retries cleanup even after the final user already left.
    check(open_nand_permissions("failed final close"));
    fail_restore = true;
    close_nand_permissions("failed final close");
    check(nand_permission_note_valid(*saved));
    check(!CloseAllNandPermissions("handoff still blocked"));
    check(nand_permission_note_valid(*saved) && current == 0x428BE001u);
    fail_restore = false;
    check(CloseAllNandPermissions("handoff retry"));
    check(current == kBefore && saved->magic == 0);
    check(g_last_log.find("failed final close:") == 0);

    check(CloseAllNandPermissions("nothing open"));

    check(open_nand_permissions("unreachable final close"));
    stuck_protection = true;
    close_nand_permissions("unreachable final close");
    check(!CloseAllNandPermissions("handoff still unreachable"));
    stuck_protection = false;
    CloseAllNandPermissions("handoff retry");
    check(current == kBefore && saved->magic == 0 && protection == 1);

    damage_patched = true;
    check(!open_nand_permissions("failed opening rollback"));
    damage_patched = false;
    CloseAllNandPermissions("handoff retry");
    check(current == kBefore && saved->magic == 0);

    // Retrying cleanup must still respect hardware access and IOS identity.
    check(open_nand_permissions("pending before reload"));
    fail_restore = true;
    close_nand_permissions("pending before reload");
    fail_restore = false;
    hardware = false;
    const unsigned writes_before_handoff = writes;
    check(CloseAllNandPermissions("no hardware access"));
    check(writes == writes_before_handoff && nand_permission_note_valid(*saved));
    hardware = true;
    ++revision;
    current = 0x1234E001u;
    check(CloseAllNandPermissions("new revision"));
    check(writes == writes_before_handoff && saved->magic == 0 && current == 0x1234E001u);
    current = kBefore;
    // Repopulate the cache invalidated at handoff for the cache tests below.
    check(open_nand_permissions("after handoff"));
    close_nand_permissions("after handoff");

    // With no signature left to find, a second batch must use the cached
    // address, but only while the original word and IOS identity match.
    std::memset(code + 0x100, 0, sizeof(kNandCheck));
    const unsigned scans_before_cache = scans;
    {
        NandPermissionSession cached("cached");
        check(cached.IsOpen());
    }
    check(scans == scans_before_cache && current == kBefore);
    current = 0x1234D001u;
    const unsigned writes_before_changed_cache = writes;
    check(!open_nand_permissions("changed cache"));
    check(writes == writes_before_changed_cache && scans == scans_before_cache + 1 && protection == 1);

    std::memcpy(code + 0x100, kNandCheck, sizeof(kNandCheck));
    current = kBefore;
    check(open_nand_permissions("test"));
    close_nand_permissions("test");
    std::memset(code + 0x100, 0, sizeof(kNandCheck));
    ++revision;
    check(!open_nand_permissions("new revision"));
    std::memcpy(code + 0x100, kNandCheck, sizeof(kNandCheck));
    check(open_nand_permissions("test"));
    close_nand_permissions("test");
    std::memset(code + 0x100, 0, sizeof(kNandCheck));
    ios = 55;
    check(!open_nand_permissions("new IOS"));

    std::memcpy(code + 0x100, kNandCheck, sizeof(kNandCheck));
    check(open_nand_permissions("test"));
    check(open_nand_permissions("nested raw use"));
    close_nand_permissions("nested raw use");
    check(current == 0x428BE001u);
    check(open_nand_permissions("another nested raw use"));
    CloseAllNandPermissions("IOS reload");
    check(current == kBefore && saved->magic == 0);
    std::memset(code + 0x100, 0, sizeof(kNandCheck));
    check(!open_nand_permissions("same IOS after reload"));
    const unsigned scans_before_failure = scans;
    {
        NandPermissionSession failed("failed batch", false);
        check(!failed.Open());
        check(!failed.Open());
    }
    check(scans == scans_before_failure + 1 && protection == 1 && saved->magic == 0);

    // A reload to another revision of the same IOS must not restore the
    // old live note into new code, at either a close or another opening.
    std::memcpy(code + 0x100, kNandCheck, sizeof(kNandCheck));
    check(open_nand_permissions("before revision reload"));
    ++revision;
    current = kBefore;
    const unsigned writes_before_revision_close = writes;
    close_nand_permissions("after revision reload");
    check(writes == writes_before_revision_close && saved->magic == 0);
    check(open_nand_permissions("before another reload"));
    ++revision;
    // A branch already open in the new IOS belongs to that IOS, not to
    // the old note. No restore or new patch is authorized by it.
    current = 0x1234E001u;
    const unsigned writes_before_revision_open = writes;
    check(!open_nand_permissions("after another reload"));
    check(writes == writes_before_revision_open && current == 0x1234E001u && saved->magic == 0);
    std::cout << failures << " NAND permission failures\n";
    return failures == 0 ? 0 : 1;
}

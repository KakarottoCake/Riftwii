// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "restart.hpp"

#include <fat.h>
#include <gccore.h>
#include <ogc/audio.h>
#include <ogc/cache.h>
#include <ogc/machine/processor.h>
#include <ogc/system.h>
#include <unistd.h>

#include <cstring>

#include "covers.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "memlimits.hpp"
#include "stash.hpp"
#include "startuptrace.hpp"

// crt0's pieces (libogc's linker script and tuxedo/common_crt0.S).
extern "C" {
extern char __CTOR_LIST__[];
extern char __sbss_start[];
// libbte's and libwiiuse's buffers, the code and the read-only data, in
// MEM2 (wii/core/mem2sections.ld).
extern char __riftwii_mem2bss_start[];
extern char __riftwii_mem2bss_end[];
extern unsigned __riftwii_mem2text_start[];
extern unsigned __riftwii_mem2text_end[];
extern unsigned __riftwii_mem2rodata_start[];
extern unsigned __riftwii_mem2rodata_end[];
extern char __bss_end[];
extern void __app_start();
void __real___CheckARGV();
void __wrap___CheckARGV();
}

namespace riftwii::wii {
namespace {

constexpr u32 kSnapshotMagic = 0x52575350;  // "RWSP"
constexpr u32 kHandoffMagic = 0x52574844;   // "RWHD"
constexpr u32 kSnapshotMax = 0x8000;
constexpr u32 kArgvMax = 512;
constexpr u32 kMessageMax = 1024;

struct Snapshot {
    u32 magic;
    u32 size;
    u8 data[kSnapshotMax];
};

struct Handoff {
    u32 magic;
    u32 kind;
    u32 image;  // the image's data size: a different build ignores the record
    u32 crash_restarts;
    u32 argv_length;
    char argv[kArgvMax];
    char message[kMessageMax];
};

static_assert(sizeof(Snapshot) + sizeof(Handoff) <= mem::kStartupTrace - mem::kRestartArea,
              "restart snapshot overlaps start-up breadcrumbs");

Snapshot* snapshot() { return reinterpret_cast<Snapshot*>(mem::kRestartArea); }
Handoff* handoff() { return reinterpret_cast<Handoff*>(mem::kRestartArea + sizeof(Snapshot)); }
u32 data_size() { return static_cast<u32>(__sbss_start - __CTOR_LIST__); }

RestartNote g_note;

}  // namespace
}  // namespace riftwii::wii

namespace {

// The code and the read-only data up to MEM2, from where the DOL loaded
// them just above .bss, in that order (tools/dol_stash.py), before anything
// runs or reads them: so no constants, no calls but libogc's (in MEM1),
// words copied by hand. Each one's first two words are a marker and its
// size; the MEM1 marker is erased after the copy, so a warm restart, which
// finds heap leftovers there, keeps the copies from the first start.
constexpr unsigned kCodeMarker = 0x52575458;      // "RWTX"
constexpr unsigned kReadOnlyMarker = 0x52575244;  // "RWRD"

// Copies one section to `to` from `from` when the marker is there.
// Returns where the next one loads.
// The loop must stay a loop: as a call to memcpy it would jump into MEM2
// code this very copy has yet to fill.
__attribute__((optimize("no-tree-loop-distribute-patterns")))
unsigned* take_section(unsigned* to, unsigned* to_end, unsigned* from, unsigned marker) {
    const unsigned words = static_cast<unsigned>(to_end - to);
    unsigned* next = reinterpret_cast<unsigned*>((reinterpret_cast<unsigned>(from + words) + 31) & ~31u);
    if (from[0] != marker || from[1] != words * 4) return next;
    for (unsigned i = 0; i < words; ++i) to[i] = from[i];
    from[0] = 0;
    // Out of the data cache: hardware reads some of the data by DMA
    // (textures, sounds), and the CPU fetches the code from memory.
    DCFlushRange(to, words * 4);
    return next;
}

void take_mem2_sections() {
    unsigned* mem1 = reinterpret_cast<unsigned*>((reinterpret_cast<unsigned>(__bss_end) + 31) & ~31u);
    mem1 = take_section(__riftwii_mem2text_start, __riftwii_mem2text_end, mem1, kCodeMarker);
    ICInvalidateRange(__riftwii_mem2text_start,
                      static_cast<unsigned>(__riftwii_mem2text_end - __riftwii_mem2text_start) * 4);
    take_section(__riftwii_mem2rodata_start, __riftwii_mem2rodata_end, mem1, kReadOnlyMarker);
}

}  // namespace

// Runs inside crt0, on the exception stack, before .bss is cleared and
// before libogc is up: fixed addresses and memcpy only.
extern "C" void __wrap___CheckARGV() {
    using namespace riftwii::wii;
    take_mem2_sections();
    startup::Begin();
    // Their .bss, which no loader clears, as crt0 clears the rest after this.
    std::memset(__riftwii_mem2bss_start, 0, static_cast<std::size_t>(__riftwii_mem2bss_end - __riftwii_mem2bss_start));
    // First: libogc's __CheckARGV moves the command line to the heap's
    // start, where the start-up stash still lies (stash.hpp).
    riftwii_take_stash();
    startup::Mark(startup::Step::Arguments);
    Snapshot* s = snapshot();
    const u32 size = data_size();
    if (size <= kSnapshotMax) {
        // On a restart the data was just put back from this very copy, so
        // taking it again changes nothing.
        std::memcpy(s->data, __CTOR_LIST__, size);
        s->size = size;
        s->magic = kSnapshotMagic;
    } else {
        s->magic = 0;
    }
    Handoff* h = handoff();
    // A freshly loaded DOL must use its new loader's arguments, never a
    // handoff left by a different run with the same writable-data size.
    // A warm restart has no fresh stash and owns the bounded inline copy.
    if (stash::FreshStart() || h->kind == 0 || h->kind > static_cast<u32>(RestartKind::LaunchCancelled) ||
        h->argv_length > kArgvMax ||
        (h->argv_length != 0 && h->argv[h->argv_length - 1] != '\0')) {
        h->magic = 0;
    }
    if (h->magic == kHandoffMagic && h->image == size) {
        // The old run's argv strings lived in its heap; give crt0 the copy.
        if (h->argv_length != 0) {
            __system_argv->argvMagic = ARGV_MAGIC;
            __system_argv->commandLine = h->argv;
            __system_argv->length = static_cast<int>(h->argv_length);
        } else {
            __system_argv->argvMagic = 0;
        }
    }
    __real___CheckARGV();
    startup::Mark(startup::Step::Libogc);
}

namespace riftwii::wii {

RestartNote TakeRestartNote() {
    Handoff* h = handoff();
    if (h->magic == kHandoffMagic && h->image == data_size()) {
        g_note.kind = static_cast<RestartKind>(h->kind);
        h->message[kMessageMax - 1] = '\0';
        g_note.message = h->message;
        g_note.crash_restarts = h->crash_restarts;
    }
    h->magic = 0;
    return g_note;
}

const RestartNote& CurrentRestartNote() { return g_note; }

namespace {
void (*g_launch_undo)() = nullptr;
}  // namespace

void SetLaunchUndo(void (*undo)()) { g_launch_undo = undo; }

void RunLaunchUndo() {
    void (*undo)() = g_launch_undo;
    g_launch_undo = nullptr;
    if (undo != nullptr) undo();
}

bool CanRestart() { return snapshot()->magic == kSnapshotMagic && snapshot()->size == data_size(); }

bool WarmRestart(RestartKind kind, const std::string& message, bool unmount) {
    if (!CanRestart()) return false;
    Handoff* h = handoff();
    h->kind = static_cast<u32>(kind);
    h->image = data_size();
    h->crash_restarts = kind == RestartKind::Crashed ? g_note.crash_restarts + 1 : 0;
    std::strncpy(h->message, message.c_str(), kMessageMax - 1);
    h->message[kMessageMax - 1] = '\0';
    h->argv_length = 0;
    if (__system_argv->argvMagic == ARGV_MAGIC && __system_argv->commandLine != nullptr &&
        __system_argv->length > 0 && static_cast<u32>(__system_argv->length) <= kArgvMax) {
        std::memcpy(h->argv, __system_argv->commandLine, __system_argv->length);
        h->argv_length = static_cast<u32>(__system_argv->length);
    }
    h->magic = kHandoffMagic;

    NetCancelBackground();  // a theme download: fetched again after the restart
    // After the menu ran out of memory any of its threads may be stuck (one
    // stopped for this restart, or one waiting on it): the network's job (a
    // cover being written to the card) is waited for a while only, the
    // cover loader (it only reads; the card's lock covers a read in
    // progress) not at all. A Dolphin test hung in one of these waits.
    if (kind != RestartKind::OutOfMemory) {
        NetWaitForBackground();
        CoverLoaderHold();
    } else {
        // Long enough for a cover's write to the card (a fraction of a
        // second); a download cut short leaves only its .part file. In the
        // Dolphin test the job was itself stuck, and the wait ran out.
        constexpr int kJobWaitSteps = 30;  // of 100 ms
        for (int step = 0; step < kJobWaitSteps && NetBackgroundBusy(); ++step) usleep(100000);
        if (NetBackgroundBusy()) logf("Restart: the network's job did not end; restarting anyway\n");
    }
    logf("Restarting RiftWii\n");
    LogClose();
    if (unmount) fatUnmount("sd:");
    AUDIO_StopDMA();
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    u32 level;
    _CPU_ISR_Disable(level);
    (void)level;
    const Snapshot* s = snapshot();
    std::memcpy(__CTOR_LIST__, s->data, s->size);
    DCFlushRange(__CTOR_LIST__, s->size);
    ICInvalidateRange(__CTOR_LIST__, s->size);
    __app_start();
    return false;  // not reached
}

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2014 Alex Chadwick (Brainslug) <https://github.com/Chadderz121/brainslug-wii>
// SPDX-FileCopyrightText: 2020 Florian Bach (Brainslug)
// SPDX-FileCopyrightText: USB Loader GX contributors <https://github.com/wiidev/usbloadergx>
// SPDX-FileCopyrightText: WiiFlow contributors <https://github.com/Fledge68/WiiFlow_Lite>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "boot.hpp"

#include "console.hpp"
#include "ctgpr.hpp"
#include "progress.hpp"

#include <fat.h>
#include <gccore.h>
#include <ogc/cache.h>
#include <ogc/conf.h>
#include <ogc/ios.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <ogc/system.h>
#include <ogc/video.h>
#include <sdcard/wiisd_io.h>
#include <sys/stat.h>
#include <wiiuse/wpad.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <malloc.h>
#include <utility>
#include <vector>

#include "d2xsd.hpp"
#include "d2xreturnto.hpp"
#include "channelidentity.hpp"
#include "di.hpp"
#include "ios_reload.hpp"
#include "playerassign.hpp"
#include "menuios.hpp"
#include "menumusic.hpp"
#include "log.hpp"
#include "plugins.hpp"
#include "disclight.hpp"
#include "memlimits.hpp"
#include "mem1tail.h"
#include "nandchannels.hpp"
#include "netpacks.hpp"
#include "padlayoutstore.hpp"
#include "stash.hpp"
#include "playtimemark.hpp"
#include "netsock.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/mempatch.hpp"
#include "gcadapter.hpp"
#include "hidpads.hpp"
#include "padhook.hpp"
#include "rtrestart.h"
#include "resident.hpp"
#include "faulthook.hpp"
#include "shothook.hpp"
#include "wiinethook.hpp"
#include "netwire.hpp"
#include "vsdhook.hpp"
#include "rtwlog.h"
#include "wpadhook.hpp"
#include "sdfile.hpp"
#include "sdio.hpp"
#include "tvshape.hpp"
#include "umsdev.hpp"
#include "usbcatalog.hpp"
#include "wfc.hpp"
#include "riftwii/ctgpfiles.hpp"
#include "codehandleronly_bin.h"
#include "codehandler_bin.h"
#include "codehandlerslota_bin.h"
#include "gecko.hpp"
#include "riftwii/cardlog.hpp"
#include "riftwii/cheats.hpp"
#include "riftwii/codehook.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/dlcfiles.hpp"
#include "riftwii/extrasbudget.hpp"
#include "riftwii/gamelang.hpp"
#include "riftwii/launch.hpp"
#include "riftwii/netsavekeep.hpp"
#include "rtwnet.h"
#include "rtfault.h"
#include "riftwii/gxpatches.hpp"
#include "riftwii/launchargs.hpp"
#include "riftwii/osrestart.hpp"
#include "riftwii/playhistory.hpp"
#include "riftwii/wfstitle.hpp"
#include "riftwii/returnto.hpp"
#include "d2xsave.hpp"
#include "netmiis.hpp"
#include "netsavepack.hpp"
#include "riftwii/miidb.hpp"
#include "riftwii/netplaysave.hpp"
#include "channel.hpp"
#include "loadersettings.hpp"
#include "restart.hpp"
#include "riftwii/sdhcdriver.hpp"
#include "riftwii/symsearch.hpp"
#include "riftwii/vsdparts.hpp"
#include "riftwii/wpadlog.hpp"
#include "dolboot.h"
#include "keepaccess.h"
#include "nanduse.hpp"
#include "nandpermissions.hpp"
#include "netplaylist.hpp"

#include "riftwii_state_bin.h"
#include "riftwii_stub_bin.h"
#include "riftwii/returnstub.hpp"
#include "riftwii/wiistate.hpp"
#include "riftwii/hbmsearch.hpp"
#include "hookmemory.hpp"
#include "rtstate.h"

namespace riftwii::wii {

u64 return_title();
u64 disc_d2x_return_title();

namespace {

using ApploaderReport = void (*)(const char* format, ...);
using ApploaderInit = void (*)(ApploaderReport report);
using ApploaderMain = int (*)(void** destination, int* length, int* word_offset);
using ApploaderClose = void (*(*)(void))(void);
using ApploaderEntry = void (*)(ApploaderInit* init, ApploaderMain* main, ApploaderClose* close);

constexpr std::uint32_t kApploaderLoadAddress = 0x81200000;
constexpr std::uint32_t kLoaderStart = 0x80A00000;  // Makefile.wii: --section-start,.init
constexpr std::uint32_t kGameStart = 0x80004000;    // where games' executables start
// Where a channel's program may start: right after the system's low memory
// (0x80003000-0x800033FF), as Bit.Trip Void's does, and as libogc's own
// link script allows for a program IOS starts (rvl.ld's stub at 0x3400).
constexpr std::uint32_t kChannelProgramStart = 0x80003400;
constexpr std::uint32_t kCodeVeneers = 0x80002300;  // past the code handler (0x800022B0), before 0x80003000
// Low-memory veneers for MEM2-top blobs (code builds and games that clear
// MEM1's top and run code from MEM2, such as Resident Evil 4):
//   0x80002300..0x800023F0  resident runtime (14 IPC + OSRestart = 15 * 16)
//                           or virtual SD card (8 * 16 = 128 bytes)
//   0x80002400..0x80002420  crash recorder (2 * 16 = 32 bytes)
//   0x80002420..0x80002440  screenshots (2 * 16 = 32 bytes)
//   0x80002440..0x80002470  Wii Remote log (print, unused exit, ioctlv = 3 * 16)
//   0x80002480..kWiinetVeneers ordinary cheat list with netplay in MEM2
//   kWiinetVeneers..kPadVeneers controller sync when MEM1's top is cleared
//   0x80002EE0..0x80002FE0  pad hook (16 * 16 = 256 bytes)
//   0x80002FE0..0x80003000  Return to RiftWii stub (32 bytes)
constexpr std::uint32_t kFaultVeneerCount = 2;
constexpr std::uint32_t kShotVeneerCount = 2;
constexpr std::uint32_t kWlogVeneerCount = 3;
constexpr std::uint32_t kFaultVeneers = 0x80002400;
// Keep the existing code-build layout after the SD veneers. A code build
// with the resident runtime still leaves crash recording off.
constexpr std::uint32_t kCodeBuildFaultVeneers = kCodeVeneers + VSD_ENTRIES * 16;
static_assert(kCodeBuildFaultVeneers + kFaultVeneerCount * 16 <= kFaultVeneers,
              "the code-build crash veneers must fit before the extra veneers");
constexpr std::uint32_t kShotVeneers = kFaultVeneers + kFaultVeneerCount * 16;
constexpr std::uint32_t kWlogVeneers = kShotVeneers + kShotVeneerCount * 16;
static_assert(kCodeVeneers + (RT_IPC_ENTRIES + 1) * 16 <= kFaultVeneers,
              "the crash blob's veneers must follow the runtime's");
static_assert(kCodeVeneers + VSD_ENTRIES * 16 <= kFaultVeneers,
              "the crash blob's veneers must follow the SD card's");
static_assert(kWlogVeneers + kWlogVeneerCount * 16 <= kLowCodeListStart,
              "every low veneer must end before the relocated ordinary code list");
// Return to RiftWii for code builds and games that clear MEM1's top:
// the end of the same room, far past every veneer. PMEX Remix's heaps
// overwrote an arena-top stub; RE4 clears past the arena's end outright.
constexpr std::uint32_t kCodeReturnStub = kLowReturnStub;
// The GameCube adapter's blob at MEM2's top (a code build, a game that
// clears MEM1's top): its veneers (one per hook site, riftwii/padplace.hpp's
// kPadHookSites), right below the stub.
constexpr std::uint32_t kPadVeneers = kCodeReturnStub - kPadHookSites * 16;
constexpr std::uint32_t kWiinetVeneers = kPadVeneers - kWiinetVeneerCount * 16;
static_assert(kLowCodeListStart < kWiinetVeneers, "the relocated code list must fit before the netplay veneers");
static_assert(kPadVeneers + kPadHookSites * 16 == kCodeReturnStub, "the pad veneers sit right below the return stub");
constexpr std::uint32_t kMem1Start = 0x80000000;
constexpr std::uint32_t kMem1End = 0x81800000;
constexpr std::uint32_t kMem2Start = 0x90000000;
constexpr std::uint32_t kMem2End = 0x94000000;
constexpr std::uint32_t kMaxFstBytes = 8 * 1024 * 1024;
constexpr std::uint64_t kWiiEpochOffset = 946684800;  // 2000-01-01 in Unix seconds

// The TMD the drive returns as a partition opens: 18.5 KiB, borrowed from
// the heap for the open and given back straight after, as the start's
// settings read is (the test build's .bss reached the pinned buffers at
// 0x80FFC000 with the pad code's MEM2 move on top of main).
constexpr std::size_t kTmdBytes = 0x4A00;

// Through logf: on screen with the log, held behind the game's box
// until it is asked for, and in boot.log either way.
void apploader_report(const char* format, ...) {
    char text[256];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    logf("  apploader: %s", text);
}

bool aligned32(const void* p) { return (reinterpret_cast<std::uintptr_t>(p) & 31) == 0; }

// What the menu adds to the launch (SetLaunchExtras).
LaunchExtras g_extras;
bool state_requested = false;
struct StateCard {
    rtstate_history history{};
    WiiStateFingerprint fingerprint;
    std::uint64_t ticks = 0;
    std::uint32_t sector = 0;  // the state file's first, 0 for none
    std::vector<rtstate_run> runs;  // all of the file's pieces, in file order
    std::string problem;            // why there is no sector, when it is known
    WiiStateFingerprint image;      // the game's image file, set anew by each try to open it
    bool existing = false;
};
StateCard state_card;
// Whether the card and boot.log are still up (see release_card_and_log).
bool g_card_live_for_log = false;
// A code build's virtual SD card (wii/hooks/vsdhook.hpp), found before the
// card is unmounted, served in-game when the image is usable.
VsdImage g_vsd;

// What this launch's language and TV-shape patches changed, for netplay's
// check that every console's game sees the host's (docs/WIINETPLAY.md,
// section 7). Set by apply_video and apply_game_preferences.
unsigned g_language_sites = 0;
unsigned g_aspect_sites = 0;
// The host's language and TV shape in a netplay launch: the host's own,
// or what a guest or watcher took from the host's pack list.
NetGameSettings g_netplay_settings;
// The game reads the host's Miis (use_shared_miis), not this console's.
bool g_netplay_miis = false;

bool allow_game_patch(GamePatchKind kind, const char* setting) {
    if (gx_patch_allowed(g_extras.game_id, kind)) return true;
    logf("%s: not applied: it checks its own code (MetaFortress)\n", setting);
    return false;
}

// The same preferences for discs, images and channels. Every one changes
// loaded bytes, including the country names that look like plain data.
unsigned apply_game_preferences(char region, const std::vector<CodeSpan>& spans, GxReport& report,
                                bool plain_code_build = false) {
    g_aspect_sites = 0;
    if (plain_code_build) {
        if (g_extras.region_video || g_extras.region_strings || g_extras.rumble_off ||
            g_extras.speaker_off || g_extras.aspect >= 0) {
            report.notes.push_back("the game page's preferences left out: a code build starts without RiftWii's extras");
        }
        return 0;
    }
    unsigned changed = 0;
    if (g_extras.region_video && allow_game_patch(GamePatchKind::RegionVideo, "Region video fix"))
        changed += gx_region_video_fix(region, spans, report);
    if (g_extras.region_strings && allow_game_patch(GamePatchKind::RegionStrings, "Region strings fix"))
        changed += gx_country_strings(CONF_GetRegion(), region, spans, report);
    if (g_extras.rumble_off && allow_game_patch(GamePatchKind::Rumble, "Wii Remote rumble"))
        changed += gx_rumble_off(spans, report);
    if (g_extras.speaker_off && allow_game_patch(GamePatchKind::Speaker, "Wii Remote speaker"))
        changed += gx_speaker_off(spans, report);
    if (g_extras.aspect >= 0 && allow_game_patch(GamePatchKind::Aspect, "Aspect ratio")) {
        g_aspect_sites = gx_force_aspect(g_extras.aspect == 1, spans, report);
        changed += g_aspect_sites;
    }
    return changed;
}

extern "C" const std::uint8_t riftwii_dolswitch_stub[];
extern "C" const std::uint8_t riftwii_dolswitch_stub_end[];
extern "C" const std::uint8_t riftwii_startfile_stub[];
extern "C" const std::uint8_t riftwii_startfile_stub_end[];

void store32(std::uint32_t address, std::uint32_t value) {
    *reinterpret_cast<volatile std::uint32_t*>(address) = value;
}

void patch_word(std::uint32_t address, std::uint32_t value) {
    store32(address, value);
    void* line = reinterpret_cast<void*>(address & ~31u);
    DCFlushRange(line, 32);
    ICInvalidateRange(line, 32);
}

void sync_regions(const std::vector<MemoryRegion>& loaded) {
    for (const MemoryRegion& region : loaded) {
        void* start = reinterpret_cast<void*>(region.address);
        DCFlushRange(start, region.length);
        ICInvalidateRange(start, region.length);
    }
}

// A game that starts another executable: wii/launch/dolswitch_stub.S hooks the
// code handler into it. Logged; the first executable's cheats work
// without it.
void install_dol_switch(const std::vector<CodeRange>& text, const std::uint32_t* pattern, std::uint32_t entry) {
    const std::vector<std::uint32_t> jumps = find_dol_jumps(text);
    if (jumps.empty()) return;
    const std::size_t size = static_cast<std::size_t>(riftwii_dolswitch_stub_end - riftwii_dolswitch_stub);
    if (size > kDolSwitchStubEnd - kDolSwitchStub) {
        logf("Codes: the next executable's hook is too big (%u bytes); its cheats stay off\n",
             static_cast<unsigned>(size));
        return;
    }
    std::uint8_t* stub = reinterpret_cast<std::uint8_t*>(kDolSwitchStub);
    std::memcpy(stub, riftwii_dolswitch_stub, size);
    std::uint32_t* words = reinterpret_cast<std::uint32_t*>(stub);
    words[1] = entry;
    for (int i = 0; i < 4; ++i) words[2 + i] = pattern[i];
    words[6] = 0x80004000;
    words[7] = kMem1End - 16;
    DCFlushRange(stub, size);
    ICInvalidateRange(stub, size);
    for (std::uint32_t at : jumps) {
        const std::uint32_t branch = encode_b(at, kDolSwitchStub);
        if (branch == 0) continue;
        patch_word(at, branch);
        logf("Codes: the jump to another executable at 0x%08x goes through 0x%08x, which hooks it too\n",
             static_cast<unsigned>(at), kDolSwitchStub);
    }
}

// An SD card over 2 GB passed through to a game (the virtual SD card then
// presents it as SDHC): whether the game's own SD card driver can take it,
// a later SDK driver by itself, the old one with riftwii/sdhcdriver.hpp's
// fix. `why` says what stops it otherwise.
bool sdhc_driver_fits(const DolHeader& dol, SdhcDriverPlan& plan, std::string& why) {
    const auto text = loaded_ranges(dol, DolRanges::Text);
    plan = plan_sdhc_driver(text);
    if (plan.kind != SdhcDriver::Unknown) return true;
    why = "it is an SDHC card (over 2 GB), and " + plan.why;
    return false;
}

// The old driver's fix, once the card is passed through.
void apply_sdhc_driver(const SdhcDriverPlan& plan) {
    if (plan.kind == SdhcDriver::HandlesSdhc) {
        logf("SD card for the game: an SDHC card, which the game's SD card driver reads by itself\n");
        return;
    }
    for (const SdhcWord& w : plan.words) {
        patch_word(w.address, w.replacement);
    }
    logf("SD card for the game: an SDHC card; the game's SD card driver, written for cards up to 2 GB, now addresses "
         "it in blocks (%u words changed, the capacity maths at 0x%08x)\n",
         static_cast<unsigned>(plan.words.size()), static_cast<unsigned>(plan.words.front().address));
}

// Which Gecko code handler a launch loads (vendor-gecko/README.md).
struct CodeHandler {
    const std::uint8_t* bytes;
    std::uint32_t size;
    std::uint32_t list;  // where its own code list starts
    bool debugger;
    const char* name;
};

// The plain handler, or with Settings > WiiRD debugger the one with the
// debugger for the slot a USB Gecko answers in: slot B first, as USB
// Loader GX prefers it. With none in either slot the plain handler: a
// debugger handler polls its slot every frame, which a memory card there
// would not expect. `low_veneers`: this launch's veneers are at
// kCodeVeneers, inside the debugger handler's longer body (it runs to
// 0x800028C0), so only the plain one fits. `mod_code`: so does the code of
// a mod, which only the plain one can move away from.
CodeHandler choose_code_handler(bool low_veneers, bool mod_code) {
    const CodeHandler plain{codehandleronly_bin, codehandleronly_bin_size, kCodeListAddress, false, "the code handler"};
    if (!g_extras.wiird_debugger) return plain;
    static_assert(kCodeHandlerAddress + codehandleronly_bin_size <= kCodeVeneers, "the plain handler must end before the veneers");
    static_assert(kCodeHandlerAddress + codehandler_bin_size > kCodeVeneers, "the debugger handler runs past them");
    if (low_veneers) {
        logf("WiiRD debugger: off for this game: RiftWii's hooks use the memory right after the code handler "
             "(0x%08x), where the debugger's handler would run on\n", kCodeVeneers);
        return plain;
    }
    if (mod_code) {
        logf("WiiRD debugger: off for this game: the mod's own code is where the debugger's handler goes\n");
        return plain;
    }
    if (GeckoInSlot(EXI_CHANNEL_1)) {
        return CodeHandler{codehandler_bin, codehandler_bin_size, kDebuggerCodeListAddress, true,
                           "the WiiRD debugger's code handler for slot B"};
    }
    if (GeckoInSlot(EXI_CHANNEL_0)) {
        return CodeHandler{codehandlerslota_bin, codehandlerslota_bin_size, kDebuggerCodeListAddress, true,
                           "the WiiRD debugger's code handler for slot A"};
    }
    logf("WiiRD debugger: no USB Gecko answers in slot B or slot A, so the game starts without the debugger\n");
    return plain;
}

// The codes the handler's run before the game leaves out (see
// run_codes_before_game), planned by install_cheats: that run comes after
// the resident's data has gone over this loader's MEM2, its heap
// included, so it reads and allocates nothing there. The table is the
// loader's own data, in MEM1: not the code list's room after the list,
// which a code build's codes use as their own memory (REX's wrote over
// such a table during the run, and 13 of its codes stayed switched off in
// the game). It also leaves out every code whose target the list can't
// tell (through the game's pointers, a Gecko register or its own
// instructions), as one could land on the loader too, its own data and
// this table included. Project+'s list has 138 + 31 such codes, REX's
// 189 + 22, PMEX's 168 + 24 and Project M 3.6's 457 + 155, which is why it
// holds kMaxLeftOutCodes (cheats.hpp), 1024; the entry
// is small, as the loader's data sits below Home's scan stack, which must
// still cover 0x81000000 (check_mem1_line.py): the code's line in the
// list, the goto's length and the code's first word as it is just before
// the run (set then, so a word written after the plan goes back too). Its
// second word stays: a goto never reads it.
struct LeftOutCode {
    std::uint16_t line = 0;   // 1 = the first after the header
    std::uint16_t lines = 0;  // the lines after it, for the goto over them
    std::uint32_t first = 0;
};
std::uint32_t g_left_out_list = 0;
LeftOutCode g_left_out[kMaxLeftOutCodes];
std::size_t g_left_out_count = 0;
// Whether the plan covers every code the check can place. When it can't
// (the list isn't whole, the check stopped, a jump can leave the list,
// more codes write there than the table holds, or one that does is too
// long for one goto), the code
// build's codes start with the game instead
// (codes_run_first): a run before the game would let those writes land on
// the loader.
bool g_left_out_whole = true;

// Plans a code build's run before the game for the list of `size` bytes
// just installed at `list`, saying in boot.log what it leaves out. A
// player's cheats need no plan: they only run before the game when none
// writes into the loader (gct_runs_before_start). It reads the list where
// it is, after gameconfig.txt's pokes, which may land on it (a base or a
// string's length), so the plan follows what the handler will read, with
// no copy to make.
void plan_codes_left_out(std::uint32_t list, std::size_t size) {
    g_left_out_list = list;
    g_left_out_count = 0;
    g_left_out_whole = true;
    if (size == 0 || g_extras.code_builds.empty() || debug_off("prerunkeep")) return;
    KeptOutScan scan;
    const std::vector<KeptOutCode> found = codes_writing_into(reinterpret_cast<const std::uint8_t*>(list), size,
                                                              kLoaderStart, kMem1End, &scan, kMaxLeftOutCodes,
                                                              true);
    bool lines_fit = true;  // every line fits the table's 16 bits
    for (const KeptOutCode& code : found) {
        if (code.line > 0xFFFF) lines_fit = false;
    }
    if (!scan.valid) {
        logf("Codes: the code list as installed isn't whole (a poke may have changed its end), so its writes "
             "into the loader can't be found; the codes start with the game\n");
        g_left_out_whole = false;
    } else if (scan.out_of_memory) {
        logf("Codes: no memory to check for writes into the loader; the codes start with the game\n");
        g_left_out_whole = false;
    } else if (scan.jump_out_line != 0) {
        logf("Codes: a goto or gosub at line %u of the code list can jump past its end, to codes the check for "
             "writes into the loader can't see (a poke may have put some there); the codes start with the game\n",
             static_cast<unsigned>(scan.jump_out_line));
        g_left_out_whole = false;
    } else if (!scan.complete) {
        logf("Codes: the check for writes into the loader stopped at line %u (code type %02X, whose size it "
             "can't tell); the codes start with the game\n",
             static_cast<unsigned>(scan.stopped_line), static_cast<unsigned>(scan.stopped_type));
        g_left_out_whole = false;
    } else if (scan.too_long != 0) {
        logf("Codes: %u code(s) write where RiftWii's loader still runs, or where the list can't tell, but are "
             "too long to leave out (over %u lines); the codes start with the game\n",
             static_cast<unsigned>(scan.too_long), static_cast<unsigned>(kMaxGotoLines));
        g_left_out_whole = false;
    } else if (scan.more || !lines_fit) {
        logf("Codes: more than %u codes write where RiftWii's loader still runs or where the list can't tell, "
             "or the list is too long to plan; the codes start with the game\n",
             static_cast<unsigned>(kMaxLeftOutCodes));
        g_left_out_whole = false;
    }
    if (!g_left_out_whole) return;
    for (const KeptOutCode& code : found) {
        g_left_out[g_left_out_count++] =
            LeftOutCode{static_cast<std::uint16_t>(code.line), static_cast<std::uint16_t>(code.lines), 0};
    }
    // The ones known to write there, and the first's address.
    std::size_t known = 0;
    std::uint32_t first_address = 0;
    for (const KeptOutCode& code : found) {
        if (code.unknown) continue;
        if (known == 0) first_address = code.address;
        ++known;
    }
    if (known != 0) {
        logf("Codes: %u code(s) left out of the run before the game: they write where RiftWii's loader still runs "
             "(0x%08x up; the first at 0x%08x); the game gets them from its first frame\n",
             static_cast<unsigned>(known), static_cast<unsigned>(kLoaderStart), static_cast<unsigned>(first_address));
    }
    if (scan.unknown != 0) {
        logf("Codes: %u %scode(s) left out of the run before the game: they write through the game's pointers, "
             "a Gecko register or their own instructions, so where can't be told before they run (it could be "
             "RiftWii's loader); the game gets them from its first frame\n",
             static_cast<unsigned>(scan.unknown), known != 0 ? "more " : "");
    }
}

// Where install_cheats put the handler's entry: elsewhere than usual next to
// a mod with code of its own there.
std::uint32_t g_code_handler_entry = kCodeHandlerEntry;

// gameconfig.txt's pokes: whole words in the game's memory below this
// loader ("<= limit - 4": address + 4 wraps to 0 for 0xFFFFFFFC), and a
// pokeifequal's check anywhere in MEM1.
constexpr PokeLimits kPokeLimits{kMem1Start, kLoaderStart - 4, kMem1End - 4};

// Whether a launch's codes that write to memory card slot B are switched
// off (install_cheats): on a Wii U, whose vWii has no card slots.
bool slot_b_codes_switched_off() { return (is_wii_u() || mem::TestWiiUCardSlots()) && !debug_off("slotb"); }

// The code list in memory for the game, once install_cheats put it there
// (none, 0 bytes, when it had no room), with gameconfig.txt's pokes in it.
// plan_game_extras forgets the one of a launch that failed before.
const std::uint8_t* g_installed_list = nullptr;
std::size_t g_installed_list_bytes = 0;

// The Gecko code handler and the cheats' GCT (vendor-gecko/), called at
// the end of the game's video retrace handler. Leaves the game untouched
// and says why when that cannot be done. With the WiiRD debugger and no
// cheats it is installed with an empty list, for the PC's own codes.
// `debugger_handler`, when given, says whether the handler installed is
// the WiiRD debugger's (with no USB Gecko answering it is the plain one).
// `game_zeroed`: the memory the game's program wants zeroed (its BSS). A moved
// code handler stays out of it; a code build's own list may be there on
// purpose (a Project+ build stops the game clearing it).
bool install_cheats(const std::vector<MemoryRegion>& loaded, const std::vector<MemoryPatch>& patches,
                    const std::vector<MemoryRegion>& keep_out, std::string& why,
                    std::uint32_t default_list_end = kCodeListEnd, bool low_veneers = false,
                    bool* debugger_handler = nullptr, const MemoryRegion& game_zeroed = MemoryRegion{}) {
    if (!gx_patch_allowed(g_extras.game_id, GamePatchKind::Cheats)) {
        why = "the game checks its own code (MetaFortress)";
        return false;
    }
    // A Wii U's vWii has no memory card slots: a code that writes to slot
    // B (a USB Gecko log, as in REX) waits there forever for an answer,
    // and the game stays on a black screen (grantendo/wiiu#37). Such codes
    // are switched off for every launch with codes on a Wii U: cheats and
    // code builds alike. A Wii keeps them (a USB Gecko may be plugged in).
    if (!g_extras.cheat_gct.empty() && slot_b_codes_switched_off()) {
        SlotBScan scan;
        const std::vector<SlotBCode> switched_off = switch_off_slot_b_codes(g_extras.cheat_gct, &scan);
        if (!scan.valid) {
            // Its slot B codes, if any, couldn't be found: left out
            // rather than risk a black screen.
            why = "the code list isn't whole (it has no end line), so it couldn't be checked for codes that write to "
                  "memory card slot B, which a Wii U doesn't have";
            return false;
        }
        if (!scan.complete) {
            logf("Codes: the check for memory card slot B codes stopped at line %u (code type %02X, whose size "
                 "it can't tell); the codes after it were left as they are\n",
                 static_cast<unsigned>(scan.stopped_line), static_cast<unsigned>(scan.stopped_type));
            if (scan.slot_b_after_stop) {
                logf("Codes: one of those codes seems to write to memory card slot B, which a Wii U doesn't "
                     "have: if the game stays on a black screen, that code is the likely cause\n");
            }
        }
        for (const SlotBCode& code : switched_off) {
            if (code.address != 0) {
                logf("Codes: a code at 0x%08x writes to memory card slot B, which a Wii U doesn't have (a USB "
                     "Gecko log); it is switched off, or the game would wait for an answer forever (%u lines)\n",
                     static_cast<unsigned>(code.address), static_cast<unsigned>(code.lines));
            } else {
                logf("Codes: a code that writes to memory card slot B, which a Wii U doesn't have, is switched off "
                     "(%u lines)\n", static_cast<unsigned>(code.lines));
            }
        }
        if (scan.unlisted != 0) {
            logf("Codes: %u more codes that write to memory card slot B are switched off too (no memory to list "
                 "them)\n", static_cast<unsigned>(scan.unlisted));
        }
    }
    // The header and the end code: a list with no codes.
    static const std::vector<std::uint8_t> kEmptyGct = {0x00, 0xD0, 0xC0, 0xDE, 0x00, 0xD0, 0xC0, 0xDE,
                                                        0xF0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    const std::vector<std::uint8_t>& gct = g_extras.cheat_gct.empty() ? kEmptyGct : g_extras.cheat_gct;
    // A code build's gameconfig.txt may move the list out of the handler's
    // own room, to memory the game leaves free. When low-memory veneers sit
    // at kCodeVeneers..kLowCodeListStart (a game that clears MEM1's top, such
    // as Resident Evil 4), an ordinary list is relocated past them in low
    // MEM1 so C2/C0 assembly codes can still branch into it.
    const bool moved = g_extras.code_list_start != 0;
    const auto overlap = [](std::uint32_t a, std::uint32_t a_end, std::uint32_t b, std::uint32_t b_end) {
        return a < b_end && b < a_end;
    };
    // The game's own part, with what a search patch may write past its end
    // (its match is inside the part).
    const std::uint32_t search_overrun = search_write_overrun(patches);
    const auto with_overrun = [search_overrun](const MemoryRegion& r) {
        return MemoryRegion{r.address, r.length + std::min(search_overrun, 0xFFFFFFFFu - r.address - r.length)};
    };
    // Whether a mod's memory patches use the handler's and the list's usual
    // room, and whether anything uses the next executable's hook's.
    bool mod_code = false;
    bool dol_switch_taken = false;
    for (const MemoryPatch& p : patches) {
        if (!p.has_offset || p.value.empty()) continue;
        // Where it is written: "0x1900" and "0xC0001900" are 0x80001900.
        const std::uint32_t at = memory_patch_target(p);
        const std::uint32_t length = static_cast<std::uint32_t>(p.value.size());
        if (overlap(at, at + length, kCodeHandlerAddress, kCodeListEnd)) mod_code = true;
        if (overlap(at, at + length, kDolSwitchStub, kDolSwitchStubEnd)) dol_switch_taken = true;
    }
    for (const MemoryRegion& r : loaded) {
        const MemoryRegion part = with_overrun(r);
        if (r.length != 0 && overlap(part.address, part.address + part.length, kDolSwitchStub, kDolSwitchStubEnd))
            dol_switch_taken = true;
    }
    if (game_zeroed.length != 0 && overlap(game_zeroed.address, game_zeroed.address + game_zeroed.length,
                                           kDolSwitchStub, kDolSwitchStubEnd)) {
        dol_switch_taken = true;
    }
    const CodeHandler chosen = choose_code_handler(low_veneers, mod_code);
    if (debugger_handler) *debugger_handler = chosen.debugger;
    std::uint32_t handler_address = kCodeHandlerAddress;
    const std::uint32_t ordinary_list = low_veneers ? kLowCodeListStart : chosen.list;
    std::uint32_t list = moved ? g_extras.code_list_start : ordinary_list;
    // A low-memory return stub owns the last 32 bytes of the ordinary
    // list's room (and pad veneers at kPadVeneers sit right below it). Keep
    // both the list and its clearing memset below them.
    std::uint32_t list_end = moved ? g_extras.code_list_end : default_list_end;
    if (mod_code) {
        // A code build's codes expect the handler at its usual place.
        if (moved || !g_extras.code_builds.empty()) {
            why = "a pack's memory patch uses the code handler's memory";
            return false;
        }
        std::vector<MemoryRegion> low_memory_taken;
        // Every patch, every region, the BSS and the veneers at most: nothing below grows it.
        if (!riftwii::try_reserve(low_memory_taken, patches.size() + loaded.size() + keep_out.size() + 2)) {
            why = "there is no memory left to look for the code handler's room";
            return false;
        }
        const auto take = [&](const MemoryRegion& r) {
            if (r.length != 0 && overlap(r.address, r.address + r.length, kCodeHandlerAddress, kCodeListEnd))
                low_memory_taken.push_back(r);
        };
        for (const MemoryPatch& p : patches) {
            if (p.has_offset) take(MemoryRegion{memory_patch_target(p), static_cast<std::uint32_t>(p.value.size())});
        }
        for (const MemoryRegion& r : loaded) {
            if (r.length != 0) take(with_overrun(r));
        }
        for (const MemoryRegion& r : keep_out) take(r);
        take(game_zeroed);
        if (low_veneers) take(MemoryRegion{kCodeVeneers, kLowCodeListStart - kCodeVeneers});
        const CodeHandlerRoom room = find_code_handler_room(std::move(low_memory_taken), chosen.size, list_end);
        if (room.handler == 0) {
            why = "the mod's own code leaves no room for the code handler in low memory";
            return false;
        }
        handler_address = room.handler;
        list = room.list;
        list_end = room.list_end;
        logf("Codes: the mod has its own code where the code handler usually goes, so the handler moves to 0x%08x "
             "and the list to 0x%08x-0x%08x\n", static_cast<unsigned>(handler_address), static_cast<unsigned>(list),
             static_cast<unsigned>(list_end));
    }
    const std::uint32_t handler_entry = handler_address + (kCodeHandlerEntry - kCodeHandlerAddress);
    if (!moved && list_end <= list) {
        why = "no room left in low memory for the code list after RiftWii's hooks";
        return false;
    }
    char where[96];
    std::snprintf(where, sizeof(where), "the code list (0x%08x-0x%08x)", static_cast<unsigned>(list),
                  static_cast<unsigned>(list_end));
    if (moved) {
        if (list < kCodeListEnd || list_end <= list || list_end > kLoaderStart) {
            why = std::string(where) + " is outside the memory a game can give it";
            return false;
        }
        for (const MemoryRegion& r : loaded) {
            if (overlap(list, list_end, r.address, r.address + r.length)) {
                why = std::string(where) + " is over the game's own code or data";
                return false;
            }
        }
        for (const MemoryRegion& r : keep_out) {
            if (r.length != 0 && overlap(list, list_end, r.address, r.address + r.length)) {
                why = std::string(where) + " is over RiftWii's own code for this launch";
                return false;
            }
        }
    }
    if (gct.size() > list_end - list) {
        const std::size_t lines = gct.size() >= 16 ? gct.size() / 8 - 2 : 0;
        const std::uint32_t room_bytes = list_end - list;
        const std::uint32_t room_lines = room_bytes >= 16 ? room_bytes / 8 - 2 : 0;
        why = "the cheat list is too long for the room left";
        if (mod_code) why += " beside the mod's own code";
        else if (low_veneers && !moved) why += " between RiftWii's jumps in low memory";
        why += " (" + std::to_string(lines) + " lines, room for " + std::to_string(room_lines) +
               "); pick fewer cheats";
        return false;
    }
    for (const MemoryPatch& p : patches) {
        if (!p.has_offset || !moved) continue;
        const std::uint32_t at = memory_patch_target(p);
        const std::uint32_t end = at + static_cast<std::uint32_t>(p.value.size());
        if (overlap(at, end, list, list_end)) {
            why = "a pack's memory patch uses " + std::string(where);
            return false;
        }
    }
    std::vector<CodeRange> text;
    for (const MemoryRegion& r : loaded) {
        text.push_back(CodeRange{r.address, reinterpret_cast<const std::uint8_t*>(r.address), r.length});
    }
    const bool audio = g_extras.code_hooktype == 7;
    const std::uint32_t hook = find_code_hook(text, audio ? CodeHook::AudioFrame : CodeHook::Retrace);
    const std::uint32_t branch = hook != 0 ? encode_b(hook, handler_entry) : 0;
    if (branch == 0) {
        why = audio ? "the game's AXNextFrame (gameconfig.txt's hook type 7) was not found, so there is nowhere to run them from"
                    : "the game's video retrace handler was not found, so there is nowhere to run them from";
        return false;
    }
    std::uint8_t* handler = reinterpret_cast<std::uint8_t*>(handler_address);
    std::memcpy(handler, chosen.bytes, chosen.size);
    const bool relocate = moved || list != chosen.list;
    const bool pointed = !relocate || (chosen.debugger ? relocate_debugger_code_list(handler, chosen.size, list)
                                                       : relocate_code_list(handler, chosen.size, list));
    if (!pointed) {
        why = std::string(chosen.name) + " cannot be pointed at " + where;
        return false;
    }
    if (handler_address != kCodeHandlerAddress && !relocate_code_handler(handler, chosen.size, handler_address)) {
        why = std::string(chosen.name) + " cannot be moved";
        return false;
    }
    g_code_handler_entry = handler_entry;
    std::memcpy(handler, g_extras.game_id.c_str(),
                std::min<std::size_t>(6, g_extras.game_id.size()));  // where cheat tools look for it
    // Held at the first frame until the PC on the USB Gecko lets it go.
    if (chosen.debugger && g_extras.wiird_pause) *reinterpret_cast<volatile std::uint32_t*>(kDebuggerPauseFlag) = 1;
    std::memset(reinterpret_cast<void*>(list), 0, list_end - list);
    std::memcpy(reinterpret_cast<void*>(list), gct.data(), gct.size());
    DCFlushRange(reinterpret_cast<void*>(kCodeHandlerAddress), kCodeListEnd - kCodeHandlerAddress);
    ICInvalidateRange(reinterpret_cast<void*>(kCodeHandlerAddress), kCodeListEnd - kCodeHandlerAddress);
    if (moved) {
        DCFlushRange(reinterpret_cast<void*>(list & ~31u), ((list_end + 31) & ~31u) - (list & ~31u));
        ICInvalidateRange(reinterpret_cast<void*>(list & ~31u), ((list_end + 31) & ~31u) - (list & ~31u));
    }
    patch_word(hook, branch);
    if (!g_extras.code_builds.empty() && g_extras.code_build_plain)
        logf("Codes: no hook on jumps to another executable: a code build starts without RiftWii's extras\n");
    else if (dol_switch_taken)
        logf("Codes: no hook on jumps to another executable: the game or the mod has its own code where it goes\n");
    else if (!debug_off("dolswitch")) install_dol_switch(text, code_hook_pattern(audio ? CodeHook::AudioFrame : CodeHook::Retrace), handler_entry);
    else
        logf("Codes: debug_off: no hook on jumps to another executable\n");
    logf("Codes: %u cheat(s)%s%s, %u bytes at 0x%08x, %s at 0x%08x called from %s 0x%08x\n",
         static_cast<unsigned>(g_extras.cheat_count), g_extras.code_builds.empty() ? "" : " and ",
         g_extras.code_builds.c_str(), static_cast<unsigned>(gct.size()), static_cast<unsigned>(list),
         chosen.name, static_cast<unsigned>(handler_address), audio ? "AXNextFrame" : "the retrace handler", hook);
    if (chosen.debugger) {
        logf("WiiRD debugger: on, %s\n", g_extras.wiird_pause
                                             ? "the game waits at its first frame until the PC lets it go"
                                             : "the game runs until the PC pauses it");
    }
    // gameconfig.txt's words, last: they may turn off what would undo the
    // codes (a Project+ build stops the game clearing the memory its list is in).
    for (const GamePoke& p : g_extras.pokes) {
        if (!poke_target_ok(p, kPokeLimits)) {
            logf("  poke 0x%08x skipped: outside the game's memory\n", static_cast<unsigned>(p.address));
            continue;
        }
        if (p.conditional) {
            if (!poke_check_ok(p, kPokeLimits) ||
                *reinterpret_cast<volatile std::uint32_t*>(p.check_address) != p.check_value) {
                continue;
            }
        }
        patch_word(p.address, p.value);
        logf("  poke 0x%08x = 0x%08x\n", static_cast<unsigned>(p.address), static_cast<unsigned>(p.value));
    }
    g_installed_list = reinterpret_cast<const std::uint8_t*>(list);
    g_installed_list_bytes = gct.size();
    plan_codes_left_out(list, gct.size());
    return true;
}

// Whether the codes install_cheats put in run once before the game starts,
// saying why not in boot.log. A code build's always do. A player's cheats
// do when the handler is the plain one (the WiiRD debugger's waits for
// the PC, with pause, and only ever started with the game), no start
// file's parts are still to be written (`start_file_pending`: a code run
// before them would patch a game that isn't all there yet), and every
// code is safe with nothing of the game set up.
bool codes_run_first(bool debugger_handler, bool start_file_pending) {
    bool first = false;
    if (!g_extras.code_builds.empty()) {
        // Unless its plan couldn't cover the list (said above).
        first = g_left_out_whole;
    } else if (debugger_handler) {
        logf("Codes: the WiiRD debugger's handler starts with the game, not before it\n");
    } else if (start_file_pending) {
        logf("Codes: the cheats start with the game, after its start file is in place\n");
    } else if (g_extras.cheat_gct.empty()) {
        // No cheats (the WiiRD setting on, no USB Gecko): nothing to run.
    } else if (!gct_runs_before_start(g_extras.cheat_gct, kLoaderStart, kMem1End)) {
        // Before the game nothing of it is set up: a code that runs
        // instructions or follows the game's pointers could fault, and this
        // loader (its code, data and stack, up to MEM1's end) still runs.
        logf("Codes: the cheats start with the game: one of them runs code, follows the game's pointers, "
             "searches memory or writes where RiftWii's loader still runs\n");
    } else {
        first = true;
    }
    if (first) logf("Codes: the handler runs once before the game starts\n");
    return first;
}

// Runs the code handler once, just before the jump to the game, and puts
// what it wrote where the game will fetch it. As Gecko loaders do: a code
// build's writes to the game's tables (Project+ resizes its heaps) are in
// place before the game reads them at start. The handler returns to its
// caller like the hooked function would.
//
// RiftWii's loader still runs from kLoaderStart to MEM1's end, memory
// the game only fills later. A code build's codes write there (Project+
// patches Brawl's modules, which load there once the game runs), and
// those writes landed on the loader's own code: on Project+ the pad hook
// lost its GameCube controllers when they hit code still to run. So for
// this run only, every code that writes there, or may (one whose target
// the list can't tell), is switched off by a goto
// of its own length, and put back before the game starts; the game gets
// it from its first frame, when the handler runs it again. The plan is
// install_cheats' (g_left_out), as nothing in the heap may be read here.
void run_codes_before_game() {
    for (std::size_t i = 0; i < g_left_out_count; ++i) {
        const std::uint32_t at = g_left_out_list + 8u * g_left_out[i].line;
        volatile std::uint32_t* const word = reinterpret_cast<volatile std::uint32_t*>(at);
        g_left_out[i].first = *word;
        *word = goto_over(g_left_out[i].lines);
    }
    reinterpret_cast<void (*)()>(g_code_handler_entry)();
    // The codes' own first lines back, where the goto is still there: a
    // line another code rewrote during the run keeps what that code wrote,
    // as it would have without this. The handler reads the list through
    // the data cache, so no flush is needed for it; the one below puts the
    // list in memory with the rest.
    for (std::size_t i = 0; i < g_left_out_count; ++i) {
        const std::uint32_t at = g_left_out_list + 8u * g_left_out[i].line;
        volatile std::uint32_t* const word = reinterpret_cast<volatile std::uint32_t*>(at);
        if (*word == goto_over(g_left_out[i].lines)) *word = g_left_out[i].first;
    }
    // Gecko's handler writes without flushing a cache. A code that
    // rewrites the game's instructions stayed in the data cache while the
    // game first ran the old ones from memory, and a function run every
    // frame then kept them in the instruction cache: Mario Kart Wii's
    // Classic Controller remaps (they patch __parse_cl_data) took effect
    // only once opening HOME pushed that function out (issue #216). So
    // what the codes wrote goes to memory, wherever in MEM1 it is (or in
    // MEM2, where a game may keep code too), and the game starts with an
    // empty instruction cache.
    DCStoreRange(reinterpret_cast<void*>(kMem1Start), kMem1End - kMem1Start);
    DCStoreRange(reinterpret_cast<void*>(kMem2Start), kMem2End - kMem2Start);
    ICFlashInvalidate();
}

// The render mode tables in what the apploader loaded: patched when the
// menu asks, and whether the game draws borders remembered for the menu
// (sd:/riftwii/choices/<ID>.video).
void apply_video(const std::vector<MemoryRegion>& loaded, bool may_mount, int language) {
    VideoPatchReport report;
    unsigned language_sites = 0;
    unsigned tv_format_sites = 0;
    VideoSettings video = g_extras.video;
    if (!gx_patch_allowed(g_extras.game_id, GamePatchKind::VideoModes)) {
        logf("Video: video modes left as the game has them: it checks its own code (MetaFortress)\n");
        if (video.width != VideoWidth::Game || video.deflicker != Deflicker::Game || video.remove_borders)
            logf("Video: width, deflicker and borders left as the game has them: it checks its own code (MetaFortress)\n");
        // A default VideoSettings only counts the tables and borders. In
        // particular its target is empty, so it writes no mode bytes.
        video = VideoSettings{};
    }
    if (language >= 0 && !gx_patch_allowed(g_extras.game_id, GamePatchKind::Language)) {
        logf("Language: not patched: it checks its own code (MetaFortress); the game follows the console's language\n");
        language = -1;
    }
    for (const MemoryRegion& r : loaded) {
        std::uint8_t* bytes = reinterpret_cast<std::uint8_t*>(r.address);
        patch_video_modes(bytes, r.length, video, report);
        tv_format_sites += patch_tv_format_answer(bytes, r.length, video.target.answer);
        language_sites += patch_game_language(bytes, r.length, language);
        if (video.any() || language >= 0) DCFlushRange(bytes, r.length);
    }
    g_language_sites = language >= 0 ? language_sites : 0;
    logf("Video: %s (mode %s, width %s, deflicker %s, borders %s)\n", report.describe().c_str(),
         to_string(video.mode), to_string(video.width), to_string(video.deflicker),
         !video.remove_borders ? "kept"
         : video.remove_top_bottom ? "all removed (experimental)" : "removed at the sides");
    if (video.target.answer >= 0) {
        logf("Video: the game is told its own region's TV format (%d), not the chosen one, in %u place(s)%s\n",
             video.target.answer, tv_format_sites,
             tv_format_sites == 0 ? " (it asks some other way: it sees the chosen one)" : "");
    }
    if (language >= 0) {
        logf("Language: %s, %u place(s) patched%s\n", game_language_name(language), language_sites,
             language_sites == 0 ? " (the game reads it some other way: it keeps the console's)" : "");
    }
    if (g_extras.game_id.empty() || report.modes == 0) return;
    // After an IOS reload the card is down; with nothing else driving the
    // slot it is mounted just for this note.
    const bool mounted_here = !g_card_live_for_log && may_mount && sd_interface()->startup() &&
                              fatMountSimple("sd", sd_interface());
    if (!g_card_live_for_log && !mounted_here) return;
    const std::string path = "sd:/riftwii/choices/" + g_extras.game_id + ".video";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fprintf(f, "side_borders = %s\ntop_borders = %s\n", report.side_borders ? "yes" : "no",
                     report.top_borders ? "yes" : "no");
        std::fclose(f);
    }
    if (mounted_here) {
        fatUnmount("sd:");
        sd_interface()->shutdown();
    }
}

// Wii netplay: the game opens RiftWii's file with the host's Miis instead
// of the console's own (use_shared_miis). A game without Miis has no such
// path.
void apply_shared_miis(const std::vector<MemoryRegion>& loaded) {
    unsigned places = 0;
    for (const MemoryRegion& r : loaded) {
        std::uint8_t* bytes = reinterpret_cast<std::uint8_t*>(r.address);
        const unsigned found = patch_mii_path(bytes, r.length);
        if (found != 0) DCFlushRange(bytes, r.length);
        places += found;
    }
    if (places != 0) logf("Netplay Miis: the game reads the host's Miis (%u place(s) patched)\n", places);
    else logf("Netplay Miis: the game's program names no Mii file, so it has none to share\n");
}

// Wii netplay: a console that never showed the Motion Plus video would
// leave the shared game for it (Wii Sports Resort), and the others wait.
void apply_motion_plus_video_seen(const std::vector<MemoryRegion>& loaded) {
    for (const MemoryRegion& r : loaded) {
        std::uint8_t* bytes = reinterpret_cast<std::uint8_t*>(r.address);
        if (patch_wiinet_motion_plus_video_seen(bytes, r.length) == 0) continue;
        DCFlushRange(bytes, r.length);
        ICInvalidateRange(bytes, r.length);
        logf("Wii netplay: the game takes the Motion Plus video as seen on every console\n");
    }
}

// A resident SD reader/writer must keep using an IOS under which this card
// has already mounted successfully. In particular, launch-era IOSes such
// as IOS9 cannot initialise modern SDHC/SDXC cards after an IOS reload.
bool needs_resident_sd(const BootOptions& options) {
    if (!options.savegame_dir.empty() || !options.dlc_dir.empty()) return true;
    for (const rt_entry& entry : options.table_entries) {
        if (entry.kind == RT_KIND_SD || entry.kind == RT_KIND_USB) return true;  // USB: d2x's /dev/usb2 is open here
    }
    return false;
}

// Low memory is written through the data cache, like the apploader's own
// stores and libogc's, and flushed once before the jump. libogc's write32
// bypasses the cache; mixing it with dirty cache lines would let the flush
// overwrite it with stale data (Dolphin has no cache, so it would not show
// there).
// When the running IOS is kept for the launch nothing forces the card off
// before the game starts, so libfat and boot.log stay live through the
// apploader and the table build, where a hardware hang is otherwise
// invisible. They go right before the runtime's raw SD handle opens (two
// drivers must not drive the slot at once) or, without one, before the jump.
void release_card_and_log() {
    if (!g_card_live_for_log) return;
#ifdef RIFTWII_TEST_BUILD
    LogRoomSetup();
#endif
    if (LaunchMusicPlaying()) logf("Menu music: plays on until the game starts\n");
    logf("Releasing the SD card (the log ends here; the rest is on screen)\n");
    LogClose();
    fatUnmount("sd:");
    sd_interface()->shutdown();
    g_card_live_for_log = false;
}

std::uint32_t load32(std::uint32_t address) { return *reinterpret_cast<volatile std::uint32_t*>(address); }

// The disc id lives at 0x80000000 from the moment the drive reports it:
// the SDK apploader looks at the Wii magic there to decide that the read
// offsets it hands back are in 4-byte words, and the game reads its own
// id from the same place.
void publish_disc_id(const std::uint8_t id[32]) {
    std::memcpy(reinterpret_cast<void*>(kMem1Start), id, 32);
    DCFlushRange(reinterpret_cast<void*>(kMem1Start), 32);
}

bool in_ram(std::uint32_t start, std::uint32_t length) {
    const std::uint64_t end = std::uint64_t(start) + length;
    return (start >= kMem1Start && end <= kMem1End) || (start >= kMem2Start && end <= kMem2End);
}

// This loader's code, data, stack and heap all sit between the link
// address and the top of arena 1; a game whose DOL reaches up there would
// overwrite us while the apploader is still running.
bool overlaps_loader(std::uint32_t start, std::uint32_t length) {
    const std::uint64_t end = std::uint64_t(start) + length;
    const std::uint32_t loader_end = reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi());
    return start < loader_end && end > kLoaderStart;
}

bool make_directories(const std::string& sd_path) {
    // Creates every directory component before the file name.
    std::string::size_type pos = sd_path.find(":/");
    if (pos == std::string::npos) return false;
    pos += 2;
    for (;;) {
        pos = sd_path.find('/', pos);
        if (pos == std::string::npos) return true;
        const std::string dir = sd_path.substr(0, pos);
        struct stat st;
        if (stat(dir.c_str(), &st) != 0 && mkdir(dir.c_str(), 0777) != 0) return false;
        ++pos;
    }
}

bool write_sd_file(const std::string& sd_path, const void* data, std::size_t length, std::string& error) {
    if (!make_directories(sd_path)) {
        error = "cannot create the directories for " + sd_path;
        return false;
    }
    FILE* f = std::fopen(sd_path.c_str(), "wb");
    if (!f) {
        error = "cannot create " + sd_path;
        return false;
    }
    const bool ok = std::fwrite(data, 1, length, f) == length;
    std::fclose(f);
    if (!ok) error = "short write to " + sd_path;
    return ok;
}

// `tmd_bytes`, when given, gets the TMD as the drive returned it.
bool open_game_partition(const PartitionEntry& partition, Tmd& tmd, std::int32_t& es_result, std::string& error,
                         std::vector<std::uint8_t>* tmd_bytes = nullptr) {
    if ((partition.offset >> 2) > 0xFFFFFFFFull) {
        error = "partition offset beyond the drive's range";
        return false;
    }
    std::uint8_t* const buffer = static_cast<std::uint8_t*>(memalign(32, kTmdBytes));
    if (buffer == nullptr) {
        error = "no memory for the partition's TMD (18.5 KiB)";
        return false;
    }
    std::memset(buffer, 0, kTmdBytes);
    bool ok = di::open_partition(static_cast<std::uint32_t>(partition.offset >> 2), buffer, kTmdBytes, es_result, error);
    if (ok && es_result < 0) {
        // The drive answered but ES refused the ticket/TMD: the partition
        // key is not set up and every read would return garbage.
        error = "ES refused the partition (ES result " + std::to_string(es_result) + ")";
        ok = false;
    }
    if (ok) ok = parse_tmd(buffer, di::kTmdBufferBytes, tmd, error);
    if (ok && tmd_bytes != nullptr) tmd_bytes->assign(buffer, buffer + di::kTmdBufferBytes);
    free(buffer);
    return ok;
}

// Region letter of the game id to the VI standard the game expects; -1
// means "use the console's own setting".
int region_video_standard(char region) {
    switch (region) {
    case 'E': case 'J': case 'K': case 'W': case 'T': return VI_NTSC;
    case 'P': case 'D': case 'F': case 'I': case 'S': case 'H':
    case 'U': case 'V': case 'X': case 'Y': case 'L': case 'M': case 'R': return VI_PAL;
    default: return -1;
    }
}

// The region letter the game's video follows: the disc's own region
// setting when it has one, else the game ID's fourth letter. The Toys "R"
// Us edition of The Smurfs Dance Party is SDUX41, a USA disc whose X read
// as Europe: PAL 50 on an NTSC CRT, black and white and rolling.
char video_region_letter(const DiscProbe& probe) {
    const char id_letter = probe.header.game_id.size() > 3 ? probe.header.game_id[3] : 'E';
    char disc_letter = 0;
    switch (probe.disc_region) {
    case 0: disc_letter = 'J'; break;
    case 1: disc_letter = 'E'; break;
    case 2: disc_letter = 'P'; break;
    case 4: disc_letter = 'K'; break;
    default: return id_letter;
    }
    if (region_video_standard(disc_letter) != region_video_standard(id_letter)) {
        logf("Video: the disc's region setting is %d; its video follows that, not the ID's '%c'\n",
             static_cast<int>(probe.disc_region), id_letter);
    }
    return disc_letter;
}

// What a chosen video mode means on this console, for a game of `region`.
// `progressive_ok`: 480p is on in the Wii's settings and a component
// cable is in; `component`: the cable alone.
VideoTarget resolve_video_target(VideoMode mode, char region, bool progressive_ok, bool component) {
    VideoTarget t;
    switch (mode) {
    case VideoMode::System:
        switch (CONF_GetVideo()) {
        case CONF_VIDEO_PAL: t.format = CONF_GetEuRGB60() > 0 ? kViEurgb60 : kViPal; break;
        case CONF_VIDEO_MPAL: t.format = kViMpal; break;
        default: t.format = kViNtsc; break;
        }
        t.progressive = progressive_ok && t.format != kViPal;
        break;
    case VideoMode::Ntsc: t.format = kViNtsc; break;
    case VideoMode::Pal60: t.format = kViEurgb60; break;
    case VideoMode::Pal50: t.format = kViPal; break;
    case VideoMode::Progressive:
        // 480p: EuRGB60's for PAL games (their 60 Hz mode), NTSC's otherwise.
        // Only through a component cable: on the AV cable a 480p signal is
        // a green or scrambled screen, so the same 60 Hz mode interlaced.
        t.format = region_video_standard(region) == VI_PAL ? kViEurgb60 : kViNtsc;
        t.progressive = component;
        break;
    case VideoMode::Line240:
        // 240p: at 60 Hz, EuRGB60 for PAL games and on a console set to
        // PAL, NTSC otherwise. Any cable carries it (a CRT on the AV cable
        // is the reason for it). The console's setting says what the TV
        // takes: on an RGB SCART cable NTSC's encoder gives a red picture
        // (a tester's US Wii set to PAL 60, a US game in 240p).
        t.format = region_video_standard(region) == VI_PAL || CONF_GetVideo() == CONF_VIDEO_PAL ? kViEurgb60 : kViNtsc;
        t.line240 = true;
        break;
    default: break;
    }
    const int standard = region_video_standard(region);
    if (standard >= 0) t.answer = told_tv_format(standard == VI_PAL, t.format);
    return t;
}

// Picks the VI mode the game will find configured and records it in the
// low-memory global the SDK reads (0x800000CC). A chosen video mode
// decides it, and becomes the target the game's tables are converted to.
// Returns the picked mode's TV mode.
std::uint32_t configure_video_for_game(char region) {
    const bool component = VIDEO_HaveComponentCable();
    const bool progressive_ok = CONF_GetProgressiveScan() > 0 && component;
    // Keep the same initial system video state as a launch with the
    // game's own settings; its protected tables cannot follow a forced mode.
    const VideoMode selected_mode = gx_patch_allowed(g_extras.game_id, GamePatchKind::VideoModes)
                                        ? g_extras.video.mode : VideoMode::Game;
    g_extras.video.target = resolve_video_target(selected_mode, region, progressive_ok, component);
    const VideoTarget& target = g_extras.video.target;
    if (selected_mode == VideoMode::Progressive && !component)
        logf("Video: 480p needs a component cable and none is in; 480i instead\n");
    if (target.format >= 0) {
        GXRModeObj* forced = &TVNtsc480IntDf;
        if (target.line240) forced = target.format == kViEurgb60 ? &TVEurgb60Hz240Ds : &TVNtsc240Ds;
        else if (target.progressive) forced = target.format == kViEurgb60 ? &TVEurgb60Hz480Prog : &TVNtsc480Prog;
        else if (target.format == kViEurgb60) forced = &TVEurgb60Hz480IntDf;
        else if (target.format == kViPal) forced = &TVPal528IntDf;
        else if (target.format == kViMpal) forced = &TVMpal480IntDf;
        logf("Video: forced to TV format %d%s\n", target.format,
             target.line240 ? ", 240p (every other line of whole 480-line pictures)" : target.progressive ? ", 480p" : "");
        store32(0x800000CC, static_cast<std::uint32_t>(target.format));
        DCFlushRange(reinterpret_cast<void*>(0x800000CC), 4);
        VIDEO_Configure(forced);
        VIDEO_SetBlack(true);
        VIDEO_Flush();
        VIDEO_WaitVSync();
        return forced->viTVMode;
    }
    const bool progressive = progressive_ok;
    const bool pal60 = CONF_GetEuRGB60() > 0;
    int standard = region_video_standard(region);
    if (standard < 0) {
        switch (CONF_GetVideo()) {
        case CONF_VIDEO_PAL: standard = VI_PAL; break;
        case CONF_VIDEO_MPAL: standard = VI_MPAL; break;
        default: standard = VI_NTSC; break;
        }
    }
    GXRModeObj* mode = nullptr;
    std::uint32_t reg = VI_NTSC;
    switch (standard) {
    case VI_PAL:
        reg = pal60 ? VI_EURGB60 : VI_PAL;
        mode = progressive ? &TVEurgb60Hz480Prog : (pal60 ? &TVEurgb60Hz480IntDf : &TVPal528IntDf);
        break;
    case VI_MPAL:
        reg = VI_MPAL;
        mode = progressive ? &TVEurgb60Hz480Prog : &TVMpal480IntDf;
        break;
    default:
        reg = VI_NTSC;
        mode = progressive ? &TVNtsc480Prog : &TVNtsc480IntDf;
        break;
    }
    store32(0x800000CC, reg);
    DCFlushRange(reinterpret_cast<void*>(0x800000CC), 4);
    VIDEO_Configure(mode);
    VIDEO_SetBlack(true);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    return mode->viTVMode;
}

}  // namespace

bool probe_disc(DiscProbe& out, std::string& error, const ProbeOptions& options) {
    if (!di::open(error)) return false;
    if (!options.virtual_source) {
        // Bounded wait, never the drive's blocking cover ioctl: with an
        // empty closed drive that call may never return, which used to
        // hang the loader on a black screen before video came up. Poll
        // for a few seconds (covers inserting a disc right now), then
        // report no disc; pressing DISC later probes again from scratch.
        bool inserted = false;
        if (!di::cover_status(inserted, error)) return false;
        for (int waited = 0; !inserted && waited < 20; ++waited) {
            if (waited == 0) logf("No disc: watching for one briefly...\n");
            usleep(250000);
            if (!di::cover_status(inserted, error)) return false;
        }
        if (!inserted) {
            error = "no disc in the drive";
            return false;
        }
        if (!di::reset(true, error)) return false;
    }
    if (options.virtual_source) {
        // d2x passes the inquiry on to the physical drive; on one tester's
        // Wii it hung 15 s and failed the launch. Its answer was only
        // logged, so an image launch doesn't send it.
        logf("Drive: not asked (a USB/SD image; d2x would pass the question to the disc drive, and its answer was only logged)\n");
    } else {
        std::uint8_t drive_info[32];
        if (!di::inquiry(drive_info, error)) return false;
        logf("Drive: rev %02x%02x dev %02x%02x fw %02x%02x%02x%02x\n", drive_info[0], drive_info[1], drive_info[2],
             drive_info[3], drive_info[4], drive_info[5], drive_info[6], drive_info[7]);
    }
    if (!di::read_disc_id(out.disc_id, error)) return false;
    publish_disc_id(out.disc_id);

    di::SystemAreaSource system_area;
    if (!read_disc_header(system_area, out.header, error)) return false;
    if (!out.header.wii_magic) {
        error = "not a Wii disc (magic missing)";
        return false;
    }
    logf("Disc: %s  \"%s\"  disc %u version %u\n", out.header.game_id.c_str(), out.header.title.c_str(),
         out.header.disc_number, out.header.version);
    std::vector<PartitionEntry> table;
    if (!read_partition_table(system_area, table, error)) return false;
    if (!find_game_partition(table, out.partition)) {
        error = "no game partition in the partition table";
        return false;
    }
    logf("Partitions: %u listed, game partition at 0x%08llx\n", static_cast<unsigned>(table.size()),
         static_cast<unsigned long long>(out.partition.offset));
    out.wfs_install_disc = is_wfs_install_disc(table);
    if (out.wfs_install_disc)
        logf("Partitions: a WFS installer partition: Dragon Quest X's disc, which installs the game onto its "
             "WFS USB drive\n");
    {
        std::uint8_t region[4] = {};
        if (system_area.read(0x4E000, region, sizeof(region))) {
            out.disc_region = static_cast<std::int32_t>(be32(region));
        }
    }
    if (options.header_only) {
        error.clear();
        return true;
    }
    // Opening the partition identifies the game in ES. With this IOS
    // kept for the launch, even the probe is too late after that point.
    prepare_d2x_return_to(disc_d2x_return_title());
    if (!open_game_partition(out.partition, out.tmd, out.es_result, error, &out.tmd_bytes)) return false;
    out.running_ios = IOS_GetVersion();
    logf("TMD: title %08x-%08x v%u, needs IOS%u (ES result %d); running IOS%d\n",
         static_cast<unsigned>(out.tmd.title_id >> 32), static_cast<unsigned>(out.tmd.title_id),
         out.tmd.title_version, out.tmd.required_ios(), out.es_result, out.running_ios);
    error.clear();
    return true;
}

bool read_partition_layout(OpenedPartition& out, std::string& error) {
    di::PartitionSource data;
    if (!read_partition_data_header(data, out.data_header, error)) return false;
    if (!read_apploader_header(data, out.apploader, error)) return false;
    logf("Data header: dol 0x%llx fst 0x%llx (%llu bytes, max %llu); apploader %s entry 0x%08x %u+%u bytes\n",
         static_cast<unsigned long long>(out.data_header.dol_offset),
         static_cast<unsigned long long>(out.data_header.fst_offset),
         static_cast<unsigned long long>(out.data_header.fst_size),
         static_cast<unsigned long long>(out.data_header.fst_max_size), out.apploader.date.c_str(),
         out.apploader.entry, out.apploader.size, out.apploader.trailer_size);
    const std::uint64_t fst_size = out.data_header.fst_size;
    if (fst_size == 0 || fst_size > kMaxFstBytes) {
        error = "FST size " + std::to_string(fst_size) + " is not plausible";
        return false;
    }
    if (!try_assign(out.fst_bytes, static_cast<std::size_t>(fst_size), std::uint8_t(0))) {
        error = "no memory for the FST (" + std::to_string(fst_size) + " bytes)";
        return false;
    }
    if (!data.read(out.data_header.fst_offset, out.fst_bytes.data(), out.fst_bytes.size())) {
        error = "cannot read the FST";
        return false;
    }
    if (!Fst::parse(out.fst_bytes.data(), out.fst_bytes.size(), true, out.fst, error)) return false;
    logf("FST: %u entries\n", out.fst.count());
    error.clear();
    return true;
}

// Streams `length` bytes of the open partition from `offset` into a file.
bool copy_partition_range(std::uint64_t offset, std::uint64_t length, const std::string& sd_path,
                          std::string& error, const char* disc_path = nullptr) {
    if (!make_directories(sd_path)) {
        error = "cannot create the directories for " + sd_path;
        return false;
    }
    FILE* f = std::fopen(sd_path.c_str(), "wb");
    if (!f) {
        error = "cannot create " + sd_path;
        return false;
    }
    if (disc_path) {
        logf("Dumping %s (%u bytes at 0x%llx) to %s\n", disc_path, static_cast<unsigned>(length),
             static_cast<unsigned long long>(offset), sd_path.c_str());
    }
    di::PartitionSource data;
    std::vector<std::uint8_t> chunk(64 * 1024);
    std::uint64_t done = 0;
    bool ok = true;
    while (done < length) {
        const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(chunk.size(), length - done));
        if (!data.read(offset + done, chunk.data(), n)) {
            error = "disc read failed at " + std::to_string(done);
            ok = false;
            break;
        }
        if (std::fwrite(chunk.data(), 1, n, f) != n) {
            error = "SD write failed at " + std::to_string(done);
            ok = false;
            break;
        }
        done += n;
        if ((done & 0xFFFFF) == 0) logf("  %llu MiB\n", static_cast<unsigned long long>(done >> 20));
    }
    std::fclose(f);
    if (ok) error.clear();
    return ok;
}

bool dump_file(const OpenedPartition& partition, const std::string& disc_path, const std::string& sd_path,
               std::string& error) {
    std::uint32_t index = partition.fst.find(disc_path, false);
    if (index == Fst::npos) index = partition.fst.find(disc_path, true);
    if (index == Fst::npos) {
        error = "no such disc file '" + disc_path + "'";
        return false;
    }
    const FstEntry& entry = partition.fst.entries()[index];
    if (entry.is_directory) {
        error = "'" + disc_path + "' is a directory";
        return false;
    }
    return copy_partition_range(entry.offset, entry.size, sd_path, error, disc_path.c_str());
}

bool dump_dol(const OpenedPartition& partition, const std::string& sd_path, std::string& error) {
    di::PartitionSource data;
    std::uint8_t header[kDolHeaderBytes];
    if (!data.read(partition.data_header.dol_offset, header, sizeof(header))) {
        error = "cannot read the DOL header";
        return false;
    }
    DolHeader dol;
    if (!parse_dol_header(header, sizeof(header), dol, error)) return false;
    logf("Dumping main.dol (%llu bytes at 0x%llx, entry 0x%08x) to %s\n",
         static_cast<unsigned long long>(dol.image_size()),
         static_cast<unsigned long long>(partition.data_header.dol_offset), dol.entry, sd_path.c_str());
    return copy_partition_range(partition.data_header.dol_offset, dol.image_size(), sd_path, error);
}

bool dump_metadata(const DiscProbe& probe, const OpenedPartition& partition, const std::string& sd_dir,
                   std::string& error) {
    di::SystemAreaSource system_area;
    std::vector<std::uint8_t> buffer(0x100);
    if (!system_area.read(0, buffer.data(), 0x80)) {
        error = "cannot read the disc header";
        return false;
    }
    if (!write_sd_file(sd_dir + "/header.bin", buffer.data(), 0x80, error)) return false;
    if (!system_area.read(kPartitionTableOffset, buffer.data(), 0x100)) {
        error = "cannot read the partition table";
        return false;
    }
    if (!write_sd_file(sd_dir + "/partitions.bin", buffer.data(), 0x100, error)) return false;
    if (!write_sd_file(sd_dir + "/tmd.bin", probe.tmd_bytes.data(), probe.tmd_bytes.size(), error)) return false;
    di::PartitionSource data;
    buffer.assign(static_cast<std::size_t>(kPartitionDataHeaderBytes), 0);
    if (!data.read(0, buffer.data(), buffer.size())) {
        error = "cannot read the partition data header";
        return false;
    }
    if (!write_sd_file(sd_dir + "/datahdr.bin", buffer.data(), buffer.size(), error)) return false;
    if (!write_sd_file(sd_dir + "/fst.bin", partition.fst_bytes.data(), partition.fst_bytes.size(), error)) return false;
    const std::uint64_t app_bytes = kApploaderHeaderBytes + partition.apploader.total_size();
    if (!try_assign(buffer, static_cast<std::size_t>(app_bytes), std::uint8_t(0))) {
        error = "no memory for the apploader";
        return false;
    }
    if (!data.read(kApploaderOffset, buffer.data(), buffer.size())) {
        error = "cannot read the apploader";
        return false;
    }
    if (!write_sd_file(sd_dir + "/apploader.bin", buffer.data(), buffer.size(), error)) return false;
    logf("Metadata written to %s\n", sd_dir.c_str());
    error.clear();
    return true;
}

// Return to RiftWii, below with the play log.
bool apply_return_to(const std::vector<MemoryRegion>& loaded, u64 title, std::uint32_t stub);

namespace {

// The extras a launch puts into the game, the same for a disc game and a
// channel game (boot_channel): the GameCube adapter, screenshots, the crash
// recorder and the Wii Remote log. Each is a small blob whose code goes
// below the MEM1 arena's top and whose state goes at the bottom of the
// MEM2 arena, one below the other in that order (docs/ARCHITECTURE.md,
// "Memory").

// Whether a launch may put the pad code in, for loading the pads plugin
// while the card is RiftWii's (PadsPluginForLaunch): Settings > GameCube
// adapter not Off, the game's GameCube controllers setting on (it works on
// a Wii's own ports with no adapter), or USB pads configured or plugged
// in, which settle_gc_adapter turns Off into Automatic for. The USB pads' list is
// read first if nothing has yet (a channel started straight from the card
// asks before settle_gc_adapter, whose own read then returns at once). It
// may load the plugin for a launch that ends up without it, never the
// other way.
// A GameCube controller in one of the Wii's own ports as the launch starts,
// with the combo on: the pad code goes in for the HOME Menu's combo even
// with no adapter (prepare_gc_pads), in a game that reads those ports itself.
// Decided once, by pads_may_be_wanted, which every launch asks first: the
// pads plugin is loaded for it then, and a launch never asks for pad code
// its plugin wasn't loaded for. A Wii U has no GameCube ports.
bool g_native_home = false;

// Whether a GameCube controller is plugged into one of the Wii's own ports.
// A launch with no menu before it (autorun, a channel started from the card)
// never started the ports: PAD_Init does it (and returns at once if the menu
// already did). Each port then answers a controller, none, or not yet (still
// being asked, a frame or so after PAD_Init): only "not yet" is worth another
// try, so a launch from the menu with no controller (most players) answers
// at once rather than after every try (JackW6809 on #709).
bool gc_port_in_use() {
    if (is_wii_u()) return false;
    PAD_Init();
    for (int tries = 0; tries < 6; ++tries) {
        PADStatus ports[PAD_CHANMAX];
        PAD_Read(ports);
        bool still_asking = false;
        for (const PADStatus& port : ports) {
            if (port.err == PAD_ERR_NONE) return true;
            if (port.err != PAD_ERR_NO_CONTROLLER) still_asking = true;
        }
        if (!still_asking) return false;
        usleep(16000);
    }
    return false;
}

// The ports' answer for this launch: -1 not asked yet, else 0 or 1. A
// launch can ask twice (a source whose storage goes asks before it goes,
// then boot_game asks again), and a controller plugged in between must not
// turn the pad code on once the storage its plugin is on has gone: the
// first answer stands until the next launch (CodeRabbit on #709).
int g_gc_port_answer = -1;

bool pads_may_be_wanted() {
    HidPadsPreload();
    if (g_gc_port_answer < 0) {
        g_gc_port_answer = gc_port_in_use() ? 1 : 0;
        if (g_gc_port_answer == 1 && Settings().leave_buttons != "off")
            logf("GameCube controller in the Wii's own port: the HOME Menu's combo may need the pad code\n");
    }
    g_native_home = g_gc_port_answer == 1 && Settings().leave_buttons != "off";
    return g_extras.gc_adapter != GcAdapterMode::Off || g_extras.gc_standin || g_native_home || HidPadsWanted() ||
           HidPadsConnected();
}

// Settings > GameCube adapter, against what the launch allows: Automatic
// turns it off where it broke launches on hardware, and only looks for an
// adapter when one may work; On tries anyway and says what it risks.
// `game_ios` is the IOS the game will run on. `d2x_device` is what d2x
// reads the game from while it runs (di::frag_device()'s numbers: 0
// nothing, 1 the USB drive, 2 the SD card), and `d2x_reads` names it for
// the log ("the game", "the emulated NAND"). `fresh_ios`: that IOS was
// started for the game, so libogc's USB holds nothing of the menu's.
// Leaves g_extras.gc_adapter On or Off (Demo stays Demo), and the
// adapter's USB handle open only when it is On.
void settle_gc_adapter(int game_ios, int d2x_device, const char* d2x_reads, bool fresh_ios) {
    HidPadsPreload();
    const bool usb_pads = HidPadsConnected();
    if (HidPadsWanted() && !usb_pads) {
        logf("USB controllers: none of the %u configured pads is plugged in; plug one in before starting a game.\n",
             static_cast<unsigned>(HidPadsCatalog().count));
    }
    // A connected mapped pad needs the shared hook. Config files alone do
    // not justify changing a game's code; the menu still allows hotplug.
    if (usb_pads && g_extras.gc_adapter == GcAdapterMode::Off) g_extras.gc_adapter = GcAdapterMode::Auto;
    if (g_extras.gc_adapter == GcAdapterMode::Auto || g_extras.gc_adapter == GcAdapterMode::On) {
        // Where the adapter broke the launch on hardware, it stays off and
        // USB is not touched for it: on a Wii U's d2x cIOS /dev/usb/hid
        // never answered; with the game read from the USB drive through
        // d2x, the game's disc reads failed. A Wii U's IOS 58 refused
        // RiftWii's handle only while the menu's USB held /dev/usb/hid;
        // the game's is opened after libogc's USB is shut down.
        // On a Wii U only IOS 58 and a d2x on base 58 reach the adapter
        // in every USB port (a tester's check of each cIOS).
        // The same on a Wii's d2x on base 56 or older (v4 USB) with the
        // game read from the SD card: after the launch's USB check (libogc's
        // USB shut down, the device list asked) every disc command failed
        // (a tester's New Super Mario Bros. Wii image on 249: BCA -4, then
        // "open partition failed: DI reply 128"), with or without asking
        // /dev/usb/hid anything.
        const int adapter_base = d2x_base(game_ios);
        std::string off;
        if (is_wii_u() && game_ios != 58 && game_ios != wii_u_adapter_slot()) {
            off = "on a Wii U it needs IOS 58 or a d2x cIOS on base 58";
        } else if (d2x_device == 1 && !(is_wii_u() && adapter_base == 58)) {
            // A Wii U's d2x on base 58 reads the USB drive and the adapter
            // together (a tester's Brawl from USB on IOS251); elsewhere a
            // USB game's reads failed.
            off = std::string(d2x_reads) + " is read from the USB drive, which the adapter breaks";
        } else if (d2x_device != 0 && adapter_base != 0 && adapter_base < 57) {
            off = std::string(d2x_reads) + " is read through d2x on base 56 or older, whose USB the adapter check breaks";
        }
        // On (not Automatic) tries anyway: an experiment the player chose.
        // Every /dev/usb/hid call at launch has a time limit, so a module
        // that never answers turns the adapter off rather than hang.
        g_extras.gc_adapter_forced = g_extras.gc_adapter == GcAdapterMode::On;  // the player's choice, not Automatic's
        if (!off.empty() && g_extras.gc_adapter_forced) {
            logf("GameCube adapter: on anyway (the setting is On), although %s\n", off.c_str());
        } else if (!off.empty()) {
            logf("GameCube adapter: off: %s\n", off.c_str());
            g_extras.gc_adapter = GcAdapterMode::Off;
        }
    }
    if (g_extras.gc_adapter == GcAdapterMode::Auto && !usb_pads && GcAdapterMenuSawNone()) {
        // The menu looked every 2 s until the launch and USB listed none:
        // USB is left alone, and the launch does not wait for our own
        // /dev/usb/hid (on a Wii's d2x 250 its v5 GetVersion never answered,
        // 1.5 s of every launch) or for the devices after the IOS reload.
        logf("GameCube adapter (auto): not plugged in (the menu's USB list had none)\n");
        g_extras.gc_adapter = GcAdapterMode::Off;
    }
    if (g_extras.gc_adapter == GcAdapterMode::Auto || g_extras.gc_adapter == GcAdapterMode::On) {
        // Auto: on only when an adapter is there now, so games that use
        // USB input of their own (and games with their own adapter code)
        // are left alone otherwise.
        std::string how;
        // libogc's USB lets go first: its handle 0 and the adapter the
        // menu's driver had through it. A disc game keeps the menu's IOS,
        // and its handle found the adapter still taken (a tester: SD and
        // RVZ games, after an IOS reload, worked; the disc did not).
        // Not for an image d2x reads (fragment list, SD or USB): those start
        // on a fresh cIOS, and on a Wii U's d2x (IOS251, Mario Kart Wii from
        // the SD card, adapter On) every disc command after this failed
        // (BCA -4, then the partition DI 128), from 2610-178, which added it,
        // to 2610-290; 2610-168 never called it and the adapter worked there.
        if (d2x_device == 0 && !fresh_ios) release_menu_usb_for_game();
        // A d2x on base 56 or older has v4's /dev/usb/hid (57's and 58's
        // are v5, as IOS 58's).
        const int base = d2x_base(game_ios);
        if (base != 0 && base < 57) {
            usb_hid_is_v4();
            logf("GameCube adapter: IOS%d is d2x on base %d, whose /dev/usb/hid is v4\n", game_ios, base);
        }
        // No probe of /dev/usb/hid and /dev/usb/ven here, not even with the
        // setting On: on a Wii's d2x 249 (a New Super Mario Bros. Wii image
        // on the SD card, no adapter), and on a Wii U's d2x v11 beta3 on
        // base 58 (Mario Kart Wii on the SD card, adapter On), every disc
        // command after it failed (BCA -4, then opening the partition).
        // The adapter is found in the USB device list instead.
        const AdapterSeen seen = look_for_gc_adapter(how);
        logf("USB controllers (%s): %s\n", g_extras.gc_adapter == GcAdapterMode::Auto ? "auto" : "on", how.c_str());
        if (usb_pads) {
            logf("USB controllers: keeping %u mappings for the game; the GameCube adapter setting is %s.\n",
                 static_cast<unsigned>(HidPadsCatalog().count), Settings().gc_adapter.c_str());
        }
        if (g_extras.gc_adapter == GcAdapterMode::Auto) {
            g_extras.gc_adapter = seen == AdapterSeen::Missing && !usb_pads ? GcAdapterMode::Off : GcAdapterMode::On;
        }
        // The handle the check opened is the game's only with the adapter on.
        if (g_extras.gc_adapter == GcAdapterMode::Off) close_adapter_session();
    }
}

// BI2's argument list: its offset from BI2 at BI2 + 8 (0: none), then a
// count and one BI2-relative offset per string. A list longer than this is
// not one a game made.
constexpr std::uint32_t kBi2ArgumentsField = 8;
constexpr std::uint32_t kMaxBi2Arguments = 64;

// Some games' start-up code turns BI2's argument list into argv and then
// sets the MEM1 arena end (0x34 and 0x3110) to that list, over the end
// written below the runtime and the other blobs. Just Dance (Ubisoft's
// LyN engine) keeps it near MEM1's top (0x817ff9a0 in Just Dance 4), so
// the game's heap took the runtime's code: from an RVZ, or with a pack,
// it crashed before its first picture (Dolphin, 2610-810). The count and
// offsets go just below `arena_end` instead (the strings stay in BI2, which
// no blob covers), so the end the game sets keeps everything above it.
void move_bi2_arguments_below(std::uint32_t arena_end) {
    const std::uint32_t bi2 = load32(0x800000F4);
    if (bi2 < kMem1Start || bi2 >= kMem1End) return;
    const std::uint32_t offset = load32(bi2 + kBi2ArgumentsField);
    if (offset == 0) return;
    const std::uint32_t list = bi2 + offset;
    if (list < arena_end || list >= kMem1End || (list & 3) != 0) return;
    const std::uint32_t count = load32(list);
    if (count == 0 || count > kMaxBi2Arguments) return;
    const std::uint32_t bytes = 4 + 4 * count;
    const std::uint32_t moved = (arena_end - bytes) & ~31u;
    std::memmove(reinterpret_cast<void*>(moved), reinterpret_cast<const void*>(list), bytes);
    DCFlushRange(reinterpret_cast<void*>(moved), bytes);
    store32(bi2 + kBi2ArgumentsField, moved - bi2);  // wraps below BI2, as the game adds it back
    DCFlushRange(reinterpret_cast<void*>(bi2 + kBi2ArgumentsField), 4);
    logf("BI2: the game's %u start-up argument(s) moved from 0x%08x to 0x%08x, below the MEM1 arena's end "
         "(the game sets that end to them)\n", count, list, moved);
}

// The last of the CTGP-R launch, after libogc's shutdown and the system call
// vector (ctgplaunch.hpp, ctgpmmu.hpp), with interrupts off until the game
// turns them on:
//   - CTGP's flags at 0x80000CC0-0CF0 sit in the system call slot past the
//     28-byte handler just written: libogc's own handler is cleared from
//     there (the other slots were cleared with the image).
//   - The locked cache: the game's start-up turns HID2[LCE] on and copies
//     into 0xE0000000, but no BAT maps it here (a crash-time readout showed
//     DBAT2 free): 128 KB at 0xE0000000, identity, cached.
//   - The channel's memory map: the page table was placed with the image;
//     the segment registers, SDR1, DBAT7 (the start-up map of low memory the
//     core swaps out) and DBAT0 (the 4 MB the channel keeps at 0x80C00000).
//     DBAT7 first: it maps MEM1 while DBAT0 shrinks, so this code and its
//     stack stay mapped.
void start_ctgp_memory_map(const CtgpLaunchPlan& plan) {
    std::memset(reinterpret_cast<void*>(0x80000C1C), 0, 0x100 - 0x1C);
    DCFlushRange(reinterpret_cast<void*>(0x80000C00), 0x100);
    ICInvalidateRange(reinterpret_cast<void*>(0x80000C00), 0x100);
    std::uint32_t level;
    _CPU_ISR_Disable(level);
    (void)level;
    mtspr(DBAT2U, 0xE0000003);
    mtspr(DBAT2L, 0xE0000002);
    __asm__ volatile("isync");
    const CtgpMmu& m = plan.mmu_regs;
    mtspr(DBAT7U, m.dbat7u);
    mtspr(DBAT7L, m.dbat7l);
    __asm__ volatile("isync");
    mtspr(DBAT0U, m.dbat0u);
    mtspr(DBAT0L, m.dbat0l);
    __asm__ volatile("isync");
    for (std::uint32_t i = 0; i < 16; ++i) __asm__ volatile("mtsrin %0,%1" : : "r"(m.sr[i]), "r"(i << 28));
    __asm__ volatile("sync");
    mtspr(SDR1, m.sdr1);
    for (std::uint32_t ea = 0; ea < 0x40000; ea += 0x1000) __asm__ volatile("tlbie %0" : : "r"(ea));
    __asm__ volatile("sync; isync");
}

// Why extras that need MEM1's top stay out of this game; nullptr: they do not.
const char* whole_mem1_reason(bool code_build, bool clears_mem1_top) {
    if (code_build) return "a code build uses all of the game's memory";
    if (clears_mem1_top) return "the game clears the memory they would use";
    return nullptr;
}

// A code build's launch: its code list and its codes (Project+ and its kind).
bool launch_is_code_build() { return g_extras.code_list_start != 0 && !g_extras.cheat_gct.empty(); }

// The GameCube controllers' stand-in (Controllers act as) is left out of a
// code build or a game that clears MEM1's top and cannot run code
// from MEM2 (none listed now; Ghostbusters was, until #734, made possible
// by #669's MEM2 set-up rewrite): its code would sit where the game wipes
// or needs it. A game
// that checks its own code (MetaFortress) gets no pad hook at all, so no
// stand-in either. The same holds for the other way
// round, Classic Controllers as GameCube controllers (#658), which is
// named as such. Said in boot.log, so a player who chose a form, or whose
// pack asks for one, can see why the controllers don't play that way in
// this game.
void log_standin_skipped(bool code_build, bool clears_mem1_top, bool runs_no_mem2_code, bool gx_protected) {
    if (!g_extras.gc_standin) return;
    const char* why = whole_mem1_reason(code_build, clears_mem1_top && runs_no_mem2_code);
    if (why == nullptr && gx_protected) why = "the game checks its own code (MetaFortress)";
    if (why == nullptr) return;
    logf("%s: off: %s\n",
         g_extras.gc_usb_classic        ? "USB controllers as Classic Controllers (Default; they play as GameCube "
                                          "controllers here)"
         : g_extras.gc_standin_gamecube ? "Classic Controllers as GameCube controllers"
                                        : "GameCube controllers as Wii controllers",
         why);
}

// While boot.log is open, on the game as loaded: the adapter's PAD search
// (false when it turns the adapter off; its USB handle is then let go,
// so the game's own USB gets it), and Settings > GameCube rumble Off.
// `patches` are the packs' <memory> patches, not applied yet: a PADRead
// one of them writes is found too, with `loaded` the regions they search
// (in their order); `program_from_pack`: a pack replaced the game's
// main.dol. `classic_without_usb`: the game's
// GameCube controllers as Classic Controllers setting wants the hook even
// with no adapter (the Wii's own ports).
bool prepare_gc_pads(const DolHeader& dol, bool gc_adapter, bool gx_protected, bool classic_without_usb,
                     bool home_without_usb, const std::vector<MemoryPatch>& patches,
                     const std::vector<MemoryRegion>& loaded, bool program_from_pack, PadHook& pad) {
    if (gx_protected && g_extras.gc_adapter != GcAdapterMode::Off)
        logf("GameCube adapter: off: the game checks its own code (MetaFortress)\n");
    // With no adapter the hook still goes in for the Wii's own ports, and
    // USB is left alone: for the stand-in, or for the HOME Menu's combo on
    // a GameCube controller plugged in there (find_pad_functions decides
    // whether the game has what each needs).
    const bool usb = gc_adapter;
    // Default's USB pads as Classic Controllers: with USB not in use there's
    // nothing for that stand-in to play (it never takes the Wii's own ports).
    if (g_extras.gc_usb_classic && !usb) classic_without_usb = false;
    if (!gc_adapter && (classic_without_usb || home_without_usb) && !gx_protected) gc_adapter = true;
    if (gc_adapter) {
        std::string why;
        // With the stand-in's form, which picks its pad build (fetch_pad_build),
        // and the stand-in only where this launch can take it (not a code
        // build, nor a game that clears MEM1's top: classic_without_usb), so
        // a game with no PADRead isn't taken on for a hook it can't get
        // (CodeRabbit on #609).
        if (!find_pad_functions(dol, g_extras.gc_adapter == GcAdapterMode::Demo, patches, loaded, program_from_pack,
                                classic_without_usb, g_extras.gc_standin_nunchuk, g_extras.gc_standin_sideways,
                                g_extras.gc_standin_pointing, g_extras.gc_standin_gamecube, usb, home_without_usb, pad,
                                why)) {
            // Default's USB pads as Classic Controllers where the game lacks
            // what the stand-in needs: the plain build, USB pads as GameCube
            // controllers, as before the rule: only for a refusal about the
            // game, before the adapter's handle was taken (an adapter that
            // won't open would refuse the plain build the same way).
            if (classic_without_usb && g_extras.gc_usb_classic && !pad.handle_tried && !pads_plugin_stopped_launch()) {
                logf("USB controllers as Classic Controllers: off: %s; they play as GameCube controllers\n",
                     why.c_str());
                classic_without_usb = false;
                why.clear();
                if (!find_pad_functions(dol, g_extras.gc_adapter == GcAdapterMode::Demo, patches, loaded,
                                        program_from_pack, false, false, false, false, false, usb, home_without_usb,
                                        pad, why)) {
                    logf("GameCube adapter: off: %s\n", why.c_str());
                    gc_adapter = false;
                }
            } else {
                logf("GameCube adapter: off: %s\n", why.c_str());
                gc_adapter = false;
            }
        }
        // Default's USB pads as Classic Controllers: the stand-in for USB
        // pads only, and only with USB in use (find_pad_functions may have
        // turned the stand-in off where the game lacks what it needs).
        pad.standin_usb_only = gc_adapter && usb && pad.standin && g_extras.gc_usb_classic;
    }
    // The adapter off: the menu's adapter session is let go, except after a
    // launch the pads plugin refused: the failure screen comes next and
    // needs the adapter (console, 24 Nov: with the session closed, the
    // screen's adapter answered -4 to everything). The Wii's own ports only
    // (pad.no_usb): the launch lets it go once the pad code is fetched, so a
    // refused copy leaves it for that screen too (CodeRabbit on #609).
    if (!gc_adapter && !pads_plugin_stopped_launch()) close_adapter_session();
    // Settings > GameCube rumble Off: the SDK's PADControlMotor returns at
    // once, for the Wii's own ports and the adapter alike (the adapter's
    // hook is not put on it then).
    if (g_extras.gc_rumble_off && allow_game_patch(GamePatchKind::Rumble, "GameCube rumble")) {
        // The stand-in's rumble (#658) reaches the adapter and the Wii's own
        // ports by other ways than PADControlMotor: told to stay off too.
        pad.gc_rumble_off = true;
        std::uint32_t motor = gc_adapter ? pad.motor : 0;
        // With a PADRead a pack's search patch adds, a PADControlMotor in a
        // pack's write isn't there yet, and the pack's searches may still
        // need the game's own one as it is (one may match its first bytes):
        // neither is touched now. Each returns at once after the patches and
        // cheats are in, where its first bytes are still the ones expected
        // (install_game_extras; CodeRabbit on #651).
        const bool late = motor != 0 && (pad.read_by_search || pad.motor_in_patch);
        if (late) {
            pad.motor_off_late[0].at = motor;
            if (pad.motor_in_patch)
                std::memcpy(pad.motor_off_late[0].expect, pad.motor_patch_start, sizeof(pad.motor_patch_start));
            else
                std::memcpy(pad.motor_off_late[0].expect, reinterpret_cast<const void*>(motor),
                            sizeof(pad.motor_off_late[0].expect));
            pad.motor = 0;
            motor = 0;
        }
        if (motor == 0) {
            const auto text = loaded_ranges(dol, DolRanges::Text);
            PadSymbols found;
            std::string error;
            if (find_pad_symbols(text, found, error)) motor = found.control_motor;
        }
        if (late) {
            // The game's own too, as it is now (a pack that writes over it
            // leaves it to the pack's: its bytes won't match then).
            if (motor != 0 && motor != pad.motor_off_late[0].at) {
                pad.motor_off_late[1].at = motor;
                std::memcpy(pad.motor_off_late[1].expect, reinterpret_cast<const void*>(motor),
                            sizeof(pad.motor_off_late[1].expect));
            }
            if (pad.motor_in_patch)
                logf("GameCube rumble: off once the patches are in (the pack's PADControlMotor at 0x%08x, the game's "
                     "at 0x%08x)\n",
                     pad.motor_off_late[0].at, pad.motor_off_late[1].at);
            else
                logf("GameCube rumble: off once the patches are in (the game's PADControlMotor at 0x%08x)\n",
                     pad.motor_off_late[0].at);
        } else if (motor != 0) {
            *reinterpret_cast<volatile std::uint32_t*>(motor) = 0x4E800020;  // blr
            DCFlushRange(reinterpret_cast<void*>(motor), 32);
            ICInvalidateRange(reinterpret_cast<void*>(motor), 32);
            pad.motor = 0;
            logf("GameCube rumble: off (PADControlMotor at 0x%08x returns at once)\n", motor);
        } else {
            logf("GameCube rumble: off, but this game's PADControlMotor was not found\n");
        }
    }
    return gc_adapter;
}

// What the extras' planning needs to know about the launch.
struct ExtrasContext {
    // The arena ends the blobs go below and above: the game's own, or
    // those the resident runtime and the virtual SD card left.
    std::uint32_t arena1_hi = 0;
    std::uint32_t arena2_lo = 0;
    std::uint32_t arena2_hi = 0;  // nonzero: below the virtual SD card's in-place state
    // The lowest MEM1 address a blob may take: above this loader and
    // whatever of the game's is above it.
    std::uint32_t mem1_floor = 0;
    const std::vector<MemoryPatch>* memory_patches = nullptr;
    // The regions those patches search, in the apploader's order (none for
    // a channel, which has no patches).
    const std::vector<MemoryRegion>* loaded = nullptr;
    // The game-time runtime, when it is installed: its unhooked IOS
    // functions are the ones the blobs chain to.
    const ResidentInstall* resident = nullptr;
    const WiinetSession* wiinet = nullptr;
    const Fst* wiinet_fst = nullptr;
    // Where the virtual SD card's data is built until the handover copies it
    // down (just below the runtime's stage), 0: none or built in place.
    std::uint32_t vsd_stage = 0;
    bool gc_adapter = false;  // prepare_gc_pads found the adapter's functions
    bool gx_protected = false;
    bool code_build = false;
    bool code_build_crash_logs = false;  // its Mods page's switch (#496)
    // Code mods switched on, small ones in the code handler's own space
    // included: their crash logs switch holds for them too.
    bool code_mods_on = false;
    bool clears_mem1_top = false;
    std::uint32_t state_top_floor = 0;  // nonzero: state stays at MEM2's top
    bool runs_no_mem2_code = false;  // game_runs_no_mem2_code (no game listed now)
    // Where the pad code goes (riftwii/padplace.hpp, choose_pad_place).
    PadPlace pad_place = PadPlace::Mem1;
    bool retail_bca = false;  // the BCA read is to be answered as a retail disc's
};

struct WiiMemory final : MemoryAccess {
    bool read(std::uint32_t address, std::uint8_t* out, std::size_t length) override {
        std::memcpy(out, reinterpret_cast<const void*>(address), length);
        return true;
    }
    bool write(std::uint32_t address, const std::uint8_t* bytes, std::size_t length) override {
        std::memcpy(reinterpret_cast<void*>(address), bytes, length);
        const std::uint32_t start = address & ~31u;
        const std::uint32_t end = (address + static_cast<std::uint32_t>(length) + 31) & ~31u;
        DCFlushRange(reinterpret_cast<void*>(start), end - start);
        ICInvalidateRange(reinterpret_cast<void*>(start), end - start);
        return true;
    }
};

// The game's code as the MEM2 set-up rewrites see it (riftwii/codeledger.hpp):
// each write flushed and the instruction cache dropped over it.
class GameCodeMemory final : public CodeMemory {
public:
    std::uint32_t read(std::uint32_t at) const override { return read32(at); }
    void write(std::uint32_t at, const std::uint32_t* words, unsigned count) override {
        for (unsigned i = 0; i < count; ++i) store32(at + 4 * i, words[i]);
        DCFlushRange(reinterpret_cast<void*>(at), count * 4);
        ICInvalidateRange(reinterpret_cast<void*>(at), count * 4);
    }
};

// The extras' blobs as planned, each below the one before.
struct GameExtras {
    std::string state_refusal;
    std::uint32_t state_sample_bytes = 0;
    std::uint32_t state_tables = 0;  // the extension encryption's lookup tables in the game, 0 for none
    std::uint32_t state_base = 0;
    std::uint32_t state_end = 0;
    std::uint32_t state_sites[5]{};
    std::uint32_t state_first[5]{};
    PadHook pad;
    ShotHook shot;
    FaultHook fault;
    WpadLogHook wlog;
    WiinetHook wiinet;
    Mem2CodeScan mem2_extra_code;
    // The launch rewrote the game's MEM2 set-ups for the resident runtime
    // at MEM2's top (Ghostbusters): their mappings stay needed after the
    // codes' run whatever the extras do.
    bool runtime_mem2_code = false;
    // Every branch the hooks above write into the game, and the MEM2 set-up
    // rewrites, for the clean-up after the codes' run (riftwii/codeledger.hpp).
    CodeLedger ledger;

    bool any() const {
        if (state_base) return true;
        return pad.active || shot.active || fault.active || wlog.active || wiinet.active;
    }
    // `with_wlog` false: all but the Wii Remote log's blob (a code build's
    // translator alone can come out after the codes' run, #710).
    bool has_mem2_extra_code(bool with_wlog = true) const {
        if (state_base) return true;
        return (shot.active && shot.veneer != 0) || (fault.active && fault.veneer != 0) ||
               (with_wlog && wlog.active && wlog.veneer != 0) || (wiinet.active && wiinet.veneer != 0);
    }
    // The MEM1 arena's top below the lowest blob planned so far; `none`
    // when there is none.
    std::uint32_t arena1_hi(std::uint32_t none) const {
        if (wiinet.active) return wiinet.new_arena1_hi;
        if (wlog.active) return wlog.new_arena1_hi;
        if (fault.active) return fault.new_arena1_hi;
        if (shot.active) return shot.new_arena1_hi;
        if (pad.active) return pad.new_arena1_hi;
        return none;
    }
    // The MEM2 arena's start above the highest blob's state; `none` when
    // there is none.
    std::uint32_t arena2_lo(std::uint32_t none) const {
        if (state_base) return state_end;
        if (wiinet.active) return wiinet.new_arena2_lo;
        if (wlog.active) return wlog.new_arena2_lo;
        if (fault.active) return fault.new_arena2_lo;
        if (shot.active) return shot.new_arena2_lo;
        if (pad.active) return pad.new_arena2_lo;
        return none;
    }
    // The MEM2 arena's end below the lowest MEM2-top blob planned so far;
    // `none` when none was placed at MEM2's top.
    std::uint32_t arena2_hi(std::uint32_t none) const {
        if (wiinet.active && wiinet.new_arena2_hi != 0) return wiinet.new_arena2_hi;
        if (wlog.active && wlog.new_arena2_hi != 0) return wlog.new_arena2_hi;
        if (fault.active && fault.new_arena2_hi != 0) return fault.new_arena2_hi;
        if (shot.active && shot.new_arena2_hi != 0) return shot.new_arena2_hi;
        if (pad.active && pad.new_arena2_hi != 0) return pad.new_arena2_hi;
        return none;
    }
    // The adapter's, the screenshots', the crash recorder's and the Wii
    // Remote log's code (and their state with `with_state`), for keeping
    // patches and codes off them.
    void add_ranges(std::vector<MemoryRegion>& out, bool with_state) const {
        if (state_base) {
            out.push_back({state_base, state_end - state_base});
            out.push_back({kPadVeneers, 80});
        }
        if (pad.active) {
            out.push_back(MemoryRegion{pad.code_base, pad.code_bytes});
            if (with_state) out.push_back(MemoryRegion{pad.state_base, pad.state_bytes});
            // Its veneers are code too: at the MEM1 arena's top in MEM2, in
            // low memory at MEM2's top (CodeRabbit on fork #28).
            if (pad.place == PadPlace::Mem2) out.push_back(MemoryRegion{pad.veneer, kPadVeneerRoom});
            if (pad.place == PadPlace::Mem2Top) out.push_back(MemoryRegion{pad.veneer, kPadVeneerBytes});
        }
        if (shot.active) {
            out.push_back(MemoryRegion{shot.code_base, shot.code_bytes});
            if (with_state) out.push_back(MemoryRegion{shot.state_base, shot.state_bytes});
            if (shot.veneer != 0) out.push_back(MemoryRegion{shot.veneer, kShotVeneerCount * 16});
        }
        if (fault.active) {
            out.push_back(MemoryRegion{fault.code_base, fault.code_bytes});
            if (with_state) out.push_back(MemoryRegion{fault.state_base, fault.state_bytes});
            if (fault.veneer != 0) out.push_back(MemoryRegion{fault.veneer, kFaultVeneerCount * 16});
        }
        if (wlog.active) {
            out.push_back(MemoryRegion{wlog.code_base, wlog.code_bytes});
            if (with_state) out.push_back(MemoryRegion{wlog.state_base, wlog.state_bytes});
            if (wlog.veneer != 0) out.push_back(MemoryRegion{wlog.veneer, kWlogVeneerCount * 16});
        }
        if (wiinet.active) {
            out.push_back(MemoryRegion{wiinet.code_base, wiinet.code_bytes});
            if (with_state) out.push_back(MemoryRegion{wiinet.state_base, wiinet.state_bytes});
            if (wiinet.veneer != 0) out.push_back(MemoryRegion{wiinet.veneer, kWiinetVeneerCount * 16});
        }
    }
};

// A code build gets the Pro Controller translator alone, at MEM2's top
// (#710); a game that clears MEM1's top keeps the whole log there instead.
// The early boot.log line and the plan both ask this.
bool wants_translator_alone(bool code_build, bool clears_mem1_top) { return code_build && !clears_mem1_top; }

// The Wii Remote log's name in boot.log: a code build's translator alone
// (no recording) is the Pro Controller translation.
const char* wlog_name(const WpadLogHook& wlog) {
    return wlog.record ? "Wii Remote log" : "Pro Controller translation";
}

// The game's MEM2 set-ups, scanned in the DOL's loaded text, for an extra
// at MEM2's top (riftwii/padplace.hpp): false with no room for the list.
bool scan_extras_mem2_code(const DolHeader& dol, Mem2CodeScan& scan) {
    std::vector<CodeRange> text;
    if (!try_reserve(text, kDolTextSections)) return false;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& section = dol.sections[i];
        if (section.used())
            text.push_back({section.address, reinterpret_cast<const std::uint8_t*>(section.address), section.size});
    }
    scan = scan_mem2_code(text);
    return true;
}

// The first cache line holds the marker and counters. Each 32-byte entry
// follows a veneer which has already put that entry's address in r12.
constexpr std::uint32_t kProbeBytes = 480;

// The SDK's SD card driver opens the slot by this name.
bool game_has_sd_driver(const DolHeader& dol) {
    static const char kSlot[] = "/dev/sdio/slot0";
    for (std::size_t i = 0; i < kDolSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (!s.used() || s.size < sizeof kSlot) continue;
        const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(s.address);
        if (std::search(p, p + s.size, kSlot, kSlot + sizeof kSlot - 1) != p + s.size) return true;
    }
    return false;
}

void plan_state_probe(const DolHeader& dol, const ExtrasContext& ctx, GameExtras& out, const StateHooks& hooks) {
    if (out.pad.veneer == kPadVeneers || !g_extras.cheat_gct.empty()) {
        logf("Wii states: the low jump area is in use.\n");
        return;
    }
    std::string why;
    if (!hooks.submit) return;
    // Also when the adapter's code is planned in MEM2 and brings its own
    // mappings: its hook can still fail to go in.
    if (!scan_extras_mem2_code(dol, out.mem2_extra_code) || !mem2_extra_code_known(out.mem2_extra_code, why)) {
        out.state_refusal = why;
        logf("Wii states: cannot run code in MEM2. %s\n", why.c_str());
        return;
    }
    // A state holds MEM2 up to where most IOS versions begin. Where the
    // game's part ends lower, loading one would write over the running IOS.
    if (read32(0x80003134) != 0x93600000u) {
        logf("Wii states: the game's memory ends at %08x with this IOS, and states need 93600000.\n", read32(0x80003134));
        return;
    }
    const auto base = align_up(out.arena2_lo(ctx.arena2_lo));
    const auto end = base + kProbeBytes + align_up(riftwii_state_bin_size) + RTSTATE_WORK_BYTES;
    // The code goes in while RiftWii still runs, so it stays below RiftWii's
    // own memory, also after a pack's large files at the bottom of MEM2.
    if (base < 0x90000000u || base >= 0x94000000u || end > mem::kMem2Floor || end > read32(0x80003128) ||
        end > out.arena2_hi(read32(0x80003128))) {
        logf("Wii states: no room at the bottom of MEM2 (%08x).\n", base);
        return;
    }
    for (const auto& patch : *ctx.memory_patches) {
        if (raw_overlap(patch, base, end - base) || raw_overlap(patch, kPadVeneers, 80)) {
            logf("Wii states: a pack uses the hook area.\n");
            return;
        }
    }
    out.state_sites[0] = hooks.idle;
    out.state_sites[1] = hooks.buttons;
    out.state_sites[2] = hooks.reply;
    out.state_sites[3] = hooks.submit;
    // Keep the SDK's own pointer in its queue. Substitute the private
    // address only at the indexed IPC register store after the reader.
    const auto writer = hooks.reply + 16;
    const auto text = loaded_ranges(dol, DolRanges::Text);
    if (!std::any_of(text.begin(), text.end(), [writer](const CodeRange& r) {
            return writer >= r.address && writer + 16 <= r.address + r.size;
        }) || read32(writer) != 0x5460103Au || read32(writer + 4) != 0x3C60CD00u ||
        read32(writer + 8) != 0x7C83012Eu || read32(writer + 12) != 0x4E800020u) {
        logf("Wii states: could not identify the IPC register writer.\n");
        return;
    }
    out.state_sites[4] = writer;
    out.state_sample_bytes = find_kpad_read(text).status_bytes;
    std::vector<CodeSpan> sections;
    for (const DolSection& section : dol.sections) {
        if (section.used())
            sections.push_back({reinterpret_cast<std::uint8_t*>(section.address), section.size, section.address});
    }
    out.state_tables = find_extension_tables(sections);
    out.state_first[4] = read32(writer);
    out.state_base = base;
    out.state_end = end;
}

// Check ownership before handing raw sectors to the game. A foreign file at
// this path must never become a target for raw sector writes.
// Keep the return code out of both the restored image and the SD buffers.
// On a console without the channel the empty stub asks IOS to restart.
void prepare_state_exit(std::uint32_t workspace) {
    auto* image = reinterpret_cast<void*>(workspace - RTSTATE_EXIT_OFFSET);
    static_assert(riftwii_stub_bin_size <= RTSTUB_LIMIT - RTSTUB_BASE);
    std::memset(image, 0, RTSTUB_LIMIT - RTSTUB_BASE);
    std::memcpy(image, riftwii_stub_bin, riftwii_stub_bin_size);
    const u64 title = ChannelTitle();
    static tikview view ATTRIBUTE_ALIGN(32);
    u32 count = 0;
    if (title && ES_GetNumTicketViews(title, &count) >= 0 && count &&
        ES_GetTicketViews(title, &view, 1) >= 0) {
        ReturnStubTitle target;
        target.title = title;
        std::memcpy(target.view.data(), &view, sizeof(view));
        std::string error;
        const auto filled = fill_return_stub(riftwii_stub_bin, riftwii_stub_bin_size, {target}, error);
        if (!filled.empty()) std::memcpy(image, filled.data(), filled.size());
    }
    DCFlushRange(image, RTSTUB_LIMIT - RTSTUB_BASE);
}

void report_state_actions(FILE* file, const rtstate_history& history) {
    if (history.magic != RTSTATE_MAGIC) return;
    for (const auto& entry : history.recent) {
        if (entry.action != RTSTATE_SAVE && entry.action != RTSTATE_LOAD) continue;
        const char* result = "failed";
        if (entry.result == RTSTATE_FINISHED) result = "finished";
        if (entry.result == RTSTATE_BUSY) result = "stopped because the game was busy";
        if (entry.result == RTSTATE_MISMATCH) result = "stopped because the state did not match";
        if (entry.result == RTSTATE_REPLACING) result = "started replacing memory and did not finish";
        if (entry.result == RTSTATE_LOST_DATA) result = "lost the state data during restore and left the game";
        if (entry.result == RTSTATE_REMOTE_CHANGED)
            result = "stopped because the Wii Remote connection or reporting mode changed";
        if (entry.result == RTSTATE_REMOTE_PLAYERS)
            result = "stopped because player assignments could not be verified after restarting";
        if (entry.result == RTSTATE_REMOTE_SETTINGS)
            result = "stopped because the Wii Remote accessory, lights, speaker or infrared status changed";
        if (entry.result == RTSTATE_REMOTE_RESTART)
            result = "stopped because the Nunchuk or other accessory could not be matched to the one at the save";
        if (entry.result == RTSTATE_FILES_CHANGED)
            result = "stopped because open files or their positions could not be matched";
        if (entry.result == RTSTATE_LAUNCH_CHANGED)
            result = "stopped because RiftWii's version, the pack, options, patches or game image changed";
        if (entry.result == RTSTATE_FILE_REPLACED)
            result = "stopped because an open file was replaced, got shorter or could not be verified";
        if (!file) {
            logf("Wii states: %s %s. It waited %u ms and ran for %u ms.\n",
                 entry.action == RTSTATE_SAVE ? "Saving" : "Loading", result, entry.wait_ms, entry.elapsed_ms);
            continue;
        }
        std::fprintf(file, "Wii states: %s %s. It waited %u ms and ran for %u ms.\n",
                     entry.action == RTSTATE_SAVE ? "Saving" : "Loading", result, entry.wait_ms, entry.elapsed_ms);
    }
}

std::uint32_t state_file_sector(bool& existing, std::uint32_t& oversized, rtstate_history& history) {
    const auto path = "sd:/riftwii/wii/states/" + g_extras.game_id + ".state";
    if (!make_directories(path)) return 0;
    std::vector<std::uint8_t> zero;
    if (!try_resize(zero, 32768)) return 0;
    std::uint32_t owner[4]{RTSTATE_MAGIC};
    std::memcpy(owner + 1, g_extras.game_id.data(), 6);
    struct stat info;
    existing = stat(path.c_str(), &info) == 0;
    if (existing) {
        if (!S_ISREG(info.st_mode) || info.st_size != RTSTATE_FILE_BYTES) return 0;
        FILE* prior = std::fopen(path.c_str(), "rb");
        if (!prior) return 0;
        std::uint32_t header[4]{};
        const bool read = std::fread(header, sizeof(header), 1, prior) == 1;
        // Blank until a save is complete: a new file, or one whose last save
        // was cut short. Then its owner sector tells whose it is.
        existing = read && header[0] != 0;
        bool ours = existing && header[0] == RTSTATE_MAGIC && std::memcmp(header + 2, g_extras.game_id.data(), 6) == 0;
        if (read && !existing) {
            std::uint32_t found[4]{};
            ours = std::fseek(prior, RTSTATE_OWNER_SECTOR * 512, SEEK_SET) == 0 &&
                   std::fread(found, sizeof(found), 1, prior) == 1 && std::memcmp(found, owner, sizeof(owner)) == 0;
        }
        if (!ours) {
            std::fclose(prior);
            return 0;
        }
        std::uint32_t note[2]{};
        if (std::fseek(prior, 4 * 512, SEEK_SET) == 0 &&
            std::fread(note, sizeof(note), 1, prior) == 1 && note[0] == RTSTATE_MAGIC)
            oversized = note[1];
        if (std::fseek(prior, RTSTATE_LOG_SECTOR * 512, SEEK_SET) ||
            std::fread(&history, sizeof(history), 1, prior) != 1 || history.magic != RTSTATE_MAGIC)
            history = {};
        std::fclose(prior);
    } else {
        if (errno != ENOENT) return 0;
        if (FILE* other = std::fopen(path.c_str(), "rb")) {
            std::fclose(other);
            return 0;
        }
        // Under another name until it is complete: a full card or a power
        // cut must not leave a short file that later launches refuse.
        const auto unfinished = path + ".new";
        std::remove(unfinished.c_str());
        FILE* file = std::fopen(unfinished.c_str(), "wb");
        if (!file) return 0;
        std::uint32_t left = RTSTATE_FILE_BYTES;
        while (left && std::fwrite(zero.data(), 1, zero.size(), file) == zero.size()) left -= zero.size();
        const bool marked = std::fseek(file, RTSTATE_OWNER_SECTOR * 512, SEEK_SET) == 0 &&
                            std::fwrite(owner, sizeof(owner), 1, file) == 1;
        if (std::fclose(file) != 0 || left || !marked || std::rename(unfinished.c_str(), path.c_str()) != 0) {
            std::remove(unfinished.c_str());
            return 0;
        }
    }
    forget_sd_layout();
    Fat32File layout;
    std::string why;
    if (!resolve_sd_file(path, layout, why)) return 0;
    if (layout.fragments.size() > RTSTATE_RUNS) {
        state_card.problem = "it is in " + std::to_string(layout.fragments.size()) + " pieces on the SD card and at most " +
                             std::to_string(RTSTATE_RUNS) + " work; free some space and delete it, and RiftWii makes it again";
        return 0;
    }
    auto& runs = state_card.runs;
    runs.clear();
    if (!try_reserve(runs, layout.fragments.size())) return 0;
    std::uint64_t sectors = 0;
    for (const auto& run : layout.fragments) {
        if (!run.sector || !run.sector_count || run.sector + run.sector_count > UINT32_MAX) return 0;
        runs.push_back({static_cast<std::uint32_t>(run.sector), static_cast<std::uint32_t>(run.sector_count)});
        sectors += run.sector_count;
    }
    return sectors < RTSTATE_FILE_BYTES / 512u ? 0 : runs.front().sector;
}

void hash_pad_layout(WiiStateFingerprint& hash) {
    const GcLayout& layout = g_extras.gc_layout;
    hash.field(layout.present);
    hash.field(layout.buttons);
    hash.field(layout.stick);
    hash.field(layout.shake_burst);
    hash.field(layout.shake_hz);
    hash.field(layout.shake_tenths);
    hash.field(g_extras.gc_layout_swap);
    for (const GcLaunchContext& context : g_extras.gc_layout_contexts) {
        hash.field(context.when);
        hash.field(context.pointer);
        hash.field(context.bytes);
        hash.field(context.address);
        hash.field(context.offset);
        hash.field(context.value);
        hash.field(context.table.buttons);
        hash.field(context.table.sticks_swapped);
    }
    for (const GcGesture& gesture : g_extras.gc_layout_gestures) {
        hash.field(gesture.device);
        hash.field(gesture.loop);
        hash.field(gesture.rate);
        hash.list(gesture.samples);
    }
}

// The table alone misses replacements made in place. Read through the
// same selected handle that the resident will use, before handing it over.
bool state_launch(const BootOptions& options, const PayloadPieces& pieces, const RvzResidentOptions& rvz,
                  const sdio::Card& card) {
    auto& hash = state_card.fingerprint;
    hash.field(state_card.image.sum);
    // A state holds the game's jumps into RiftWii's in-game code, and
    // another build may keep that code elsewhere.
    hash.list(std::string(RIFTWII_BUILD_STAMP));
    hash.field(g_extras.language);
    hash.field(g_extras.aspect);
    hash.field(g_extras.video.width);
    hash.field(g_extras.video.deflicker);
    hash.field(g_extras.video.remove_borders);
    hash.field(g_extras.video.remove_top_bottom);
    hash.field(g_extras.video.mode);
    hash.field(g_extras.region_video);
    hash.field(g_extras.region_strings);
    hash.field(g_extras.gc_standin);
    hash.field(g_extras.gc_standin_nunchuk);
    hash.field(g_extras.gc_standin_sideways);
    hash.field(g_extras.gc_standin_pointing);
    hash.field(g_extras.gc_standin_gamecube);
    hash.field(g_extras.gc_usb_classic);
    hash.field(g_extras.pad_calibrated);
    hash.field(g_extras.pad_calibration);
    hash_pad_layout(hash);
    hash.field(options.state_files);
    hash.field(g_extras.rumble_off);
    hash.field(g_extras.gc_rumble_off);
    hash.field(g_extras.speaker_off);
    hash.field(g_extras.screenshots);
    hash.field(g_extras.crash_logs);
    hash.field(g_extras.gc_adapter);
    hash.field(g_extras.return_to);
    hash.field(g_extras.return_to_menu);
    hash.field(options.install_resident);
    hash.field(options.savegame_clone);
    hash.field(options.file_device);
    hash.list(options.savegame_dir);
    hash.list(options.d2x_save_place);
    hash.list(options.main_dol);
    hash.list(g_extras.cheat_gct);
    hash.field(g_extras.wiird_debugger);
    hash.field(g_extras.code_hooktype);
    for (const auto& patch : options.memory_patches) {
        hash.field(patch.offset);
        hash.field(patch.has_offset);
        hash.field(patch.ocarina);
        hash.field(patch.search);
        hash.field(patch.align);
        // modplan reads valuefile into value while the volume is mounted.
        if (!patch.valuefile.empty() && patch.value.empty()) return false;
        hash.list(patch.value);
        hash.list(patch.original);
    }
    for (const auto& item : pieces.mem) {
        hash.field(item.virtual_offset);
        hash.field(item.in_place);
        hash.list(item.bytes);
    }
    hash.list(pieces.entries);
    hash.list(rvz.extents);
    hash.list(rvz.table_extents);
    if (rvz.on_net) return false;
    const bool usb_image = rvz.usb_fd >= 0;
    hash.field(usb_image);
    if ((usb_image || pieces.needs_usb()) && (ums::Fd() < 0 || ums::SectorBytes() != 512)) return false;
    // Bound extra card traffic even for thousands of small replacements.
    // The group table was already hashed before releasing its bytes.
    alignas(32) std::uint8_t buffer[512];
    const auto sample = [&](std::uint64_t sector, bool usb) {
        std::string why;
        if (sector > UINT32_MAX) return false;
        DCInvalidateRange(buffer, sizeof(buffer));
        if (usb) {
            // Copied here by the processor, so it may be in the cache only.
            if (!ums::Read(sector, 1, buffer)) return false;
        } else {
            if (!sdio::read_sectors(card, sector, 1, buffer, why)) return false;
            DCInvalidateRange(buffer, sizeof(buffer));
        }
        hash.bytes(buffer, sizeof(buffer));
        return true;
    };
    unsigned samples = 0;
    for (const auto& entry : pieces.entries) {
        const bool usb = entry.kind == RT_KIND_USB;
        if ((!usb && entry.kind != RT_KIND_SD) || !entry.length) continue;
        const auto count = (std::uint64_t(entry.length) + entry.skip + 511) / 512;
        if (count < 128 && samples >= 16) continue;
        if (!sample(entry.source, usb) || (count > 1 && !sample(entry.source + count - 1, usb))) return false;
        ++samples;
    }
    if (!rvz.extents.empty()) {
        const auto& last = rvz.extents.back();
        if (!last.count || !sample(rvz.extents.front().device_sector, usb_image) ||
            !sample(std::uint64_t(last.device_sector) + last.count - 1, usb_image)) return false;
    }
    return true;
}

// What the launch really put into the game. A setting left at Automatic can
// turn out differently at the next start, as with a Wii U Pro Controller
// that was connected in the menu: an older state's jumps would then lead to
// code that isn't there.
void hash_installed_code(const GameExtras& extras) {
    auto& hash = state_card.fingerprint;
    for (unsigned i = 0; i < extras.ledger.hook_count; ++i) {
        const LedgerHook& hook = extras.ledger.hooks[i];
        hash.field(hook.function);
        hash.field(hook.installed);
    }
    hash.field(extras.pad.active);
    hash.field(extras.shot.active);
    hash.field(extras.fault.active);
    // The Wii Remote log's own branches are not in the ledger.
    hash.field(extras.wlog.active);
    hash.field(extras.wlog.active && extras.wlog.record);
    hash.field(extras.wlog.active ? extras.wlog.code_base : 0u);
    hash.field(extras.arena1_hi(0));
}

// The game gets the memory back that was kept for a save state code which
// then could not go in. It lies above every other extra's.
void release_state_memory(GameExtras& extras) {
    if (!extras.state_base) return;
    // A pack's patch may have moved the limit for its own use since.
    if (read32(0x80003124) == extras.state_end) write32(0x80003124, extras.state_base);
    extras.state_base = 0;
}

bool install_state_probe(GameExtras& extras, sdio::Card& card, bool may_mount, const ResidentInstall& resident) {
    const auto base = extras.state_base;
    // The reader replaces MEM2 starting at state_end. Keep the whole
    // resident below even the probe, including code staged with its data.
    if (resident.data_bytes && (resident.data_base < 0x90000000u || resident.data_base > base ||
                                resident.data_bytes > base - resident.data_base)) {
        extras.state_refusal = "The resident file server overlaps the save state area.";
        return false;
    }
    // The planner looked before the packs' memory patches.
    if (read32(0x80003124) < extras.state_end || read32(0x80003128) < extras.state_end) {
        extras.state_refusal = "a pack gave the save state code's memory to the game";
        logf("Wii states: %s.\n", extras.state_refusal.c_str());
        return false;
    }
    auto& ledger = extras.ledger;
    std::uint32_t branches[5];
    std::string why;
    if (ledger.hook_count + 5 > CodeLedger::kMaxHooks) {
        extras.state_refusal = "The game already uses too many hooks.";
        return false;
    }
    for (unsigned i = 0; i < 5; ++i) {
        const auto at = extras.state_sites[i];
        const auto first = extras.state_first[i];
        if (read32(at) != first) {
            why = "The game instruction changed during launch.";
        } else if (i && !displaceable(first, 12, why)) {
            if (why.empty()) why = "The game instruction cannot be moved safely.";
        } else if (!encode_branch(at, kPadVeneers + i * 16, branches[i])) {
            why = "The game instruction is too far from the hook.";
        } else {
            continue;
        }
        char message[192];
        std::snprintf(message, sizeof(message), "Hook %u at %08x failed. %s", i, at, why.c_str());
        extras.state_refusal = message;
        logf("Wii states: cannot hook %08x. %s\n", at, extras.state_refusal.c_str());
        return false;
    }
    std::memset(reinterpret_cast<void*>(base), 0, kProbeBytes);
    std::memcpy(reinterpret_cast<void*>(base + kProbeBytes), riftwii_state_bin, riftwii_state_bin_size);
    store32(base, 0x52575034);
    for (unsigned i = 0; i < 5; ++i) {
        const auto at = extras.state_sites[i];
        if (i == 4) {
            const auto write = encode_absolute_jump(12, base + kProbeBytes + 28);
            store_words(kPadVeneers + i * 16, write.data(), 4);
            continue;
        }
        const auto first = extras.state_first[i];
        const auto entry = base + 32 * (i + 1);
        const auto jump = encode_absolute_jump(12, entry);
        store_words(kPadVeneers + i * 16, jump.data(), 4);
        const auto offset = (base + 4 * (i + 1) - entry) & 0xFFFFu;
        // lwz r11,counter(r12), addi r11,r11,1, stw r11,counter(r12).
        const std::uint32_t count[] = {0x816C0000u | offset, 0x396B0001u, 0x916C0000u | offset};
        store_words(entry, count, 3);
        {
            // Enter the observer after counting. Its return continues at
            // the displaced instruction, with the original link intact.
            std::uint32_t observe = 0;
            encode_branch(entry + 8, base + kProbeBytes + 12 + 4 * i, observe);
            store32(entry + 8, observe);
        }
        // The idle site calls the interrupt enable routine. Preserve the
        // link to its caller and tail-call the original destination.
        auto target = at + 4;
        if (!i) {
            branches[i] |= 1;
            const auto displacement = static_cast<std::int32_t>(first << 6) >> 6;
            target = at + (displacement & ~3);
        }
        store32(entry + 12, i ? first : 0x60000000u);
        const auto resume = encode_absolute_jump(12, target);
        store_words(entry + 16, resume.data(), 4);
    }
    sync_hook_code(base, kProbeBytes + align_up(riftwii_state_bin_size));
    sync_hook_code(kPadVeneers, 80);
    for (unsigned i = 0; i < 5; ++i) {
        const auto at = extras.state_sites[i];
        // Share the always-retained screenshot group. These probes are
        // never installed over cheats or a code build.
        ledger.add_hook(CodeOwner::Screenshots, at, extras.state_first[i], branches[i]);
        store32(at, branches[i]);
        sync_hook_code(at & ~31u, 32);
    }
    logf("Wii states: counters at %08x, code at %08x, arena starts at %08x, jumps at %08x.\n",
         base, base + kProbeBytes, extras.state_end, kPadVeneers);
    store32(base + 436, 0xFFFFFFFFu);
    store32(base + 444, extras.state_end - 4096u);
    auto* slots = reinterpret_cast<void*>(extras.state_end - 4096u - 131072u);
    // The three private requests and their reply queue share this area.
    std::memset(slots, 0, 8192);
    store32(extras.state_end - 4096u - 131072u + 7168u, extras.state_sample_bytes);
    store32(extras.state_end - 4096u - 131072u + RTSTATE_CIPHER_OFFSET, extras.state_tables);
    DCFlushRange(slots, 8192);
    const auto workspace = extras.state_end - 4096u;
    static_assert(sizeof(rtstate_tracker) <= RTSTATE_FILES_OFFSET - 131072u);
    static_assert(sizeof(rtstate_files) <= 5 * 512);
    auto* tracker = reinterpret_cast<void*>(workspace - RTSTATE_FILES_OFFSET);
    std::memset(tracker, 0, sizeof(rtstate_tracker));
    DCFlushRange(tracker, sizeof(rtstate_tracker));
    prepare_state_exit(workspace);
    auto& history = *reinterpret_cast<rtstate_history*>(workspace - RTSTATE_LOG_OFFSET);
    history = {};
    store32(workspace - 98304u, 0);
    store32(workspace - 98304u + 10240u, 0);
    auto& share = *reinterpret_cast<rtstate_share*>(workspace - RTSTATE_SHARE_OFFSET);
    share = {};
    hash_installed_code(extras);
    share.launch = state_card.fingerprint.sum;
    share.fingerprint_ms = ticks_to_millisecs(state_card.ticks);
    if (!may_mount) {
        const auto* context = reinterpret_cast<const rt_context*>(resident.context_now);
        share.context = resident.context_now;
        if (resident.code_base >= 0x90000000u) {
            share.context = resident.context_now - resident.stage_base + resident.data_base;
            share.first = resident.veneer_base;
            share.end = share.first + resident.veneer_bytes;
        } else {
            share.first = resident.code_base;
            share.end = share.first + resident.code_bytes;
        }
        history = state_card.history;
        store32(workspace - 98304u + 10240u, state_card.existing);
        store32(base + 472, state_card.sector);
        store32(base + 436, context->sdio_fd);
        store32(base + 440, context->sdio_sdhc);
    }
    // A disc launch may already have closed the log for an IOS reload.
    // As for the video report, never mount over the runtime's raw handle.
    // A USB image keeps its IOS and the existing log mount. Finish the
    // log before opening the physical slot for the state writer.
    if (may_mount && g_card_live_for_log) release_card_and_log();
    if (may_mount && sd_interface()->startup() && fatMountSimple("sd", sd_interface())) {
        bool existing = false;
        std::uint32_t oversized = 0;
        const auto sector = state_file_sector(existing, oversized, history);
        store32(workspace - 98304u + 10240u, existing);
        store32(base + 472, sector);
        if (FILE* f = std::fopen("sd:/riftwii/boot.log", "a")) {
            report_state_actions(f, history);
            if (oversized > RTSTATE_REPLY_BYTES)
                std::fprintf(f, "Wii states: loading stopped last time because a reply needed %u bytes. The limit is %u.\n",
                             oversized, RTSTATE_REPLY_BYTES);
            if (sector) {
                std::fprintf(f, "Wii states: the file is %s. Hold - and + with Up to load or Down to save.\n",
                             existing ? "ready to use again" : "ready");
            } else {
                std::fprintf(f, "Wii states: could not create or verify wii/states/%s.state%s%s. Existing files were left alone.\n",
                             g_extras.game_id.c_str(), state_card.problem.empty() ? "" : ": ",
                             state_card.problem.c_str());
            }
            std::fprintf(f, "The Wii state file starts at sector %u, in %u piece(s) (zero means unavailable).\n", sector,
                         static_cast<unsigned>(state_card.runs.size()));
            std::fprintf(f, "Wii states: counters at %08x, code at %08x, arena starts at %08x, jumps at %08x.\n",
                         base, base + kProbeBytes, extras.state_end, kPadVeneers);
            std::fclose(f);
        }
        fatUnmount("sd:");
        sd_interface()->shutdown();
        // Hand off the selected slot as the reset request does.
        if (sector && sdio::open_card(card, why)) {
            store32(base + 436, card.fd);
            // Even without a resident, an SD game uses d2x's sector vectors.
            store32(base + 440, card.d2x ? RT_SD_D2X : card.sdhc ? 1u : 0u);
        } else {
            sdio::close_card(card);
            card = sdio::Card{};
        }
    }
    static_assert(sizeof(share) <= RTSTATE_SHARE_OFFSET - RTSTATE_RUNS_OFFSET);
    static_assert(RTSTATE_RUNS * sizeof(rtstate_run) <= RTSTATE_RUNS_OFFSET - RTSTATE_FILES_OFFSET);
    share.runs = state_card.runs.size();
    std::copy(state_card.runs.begin(), state_card.runs.end(),
              reinterpret_cast<rtstate_run*>(workspace - RTSTATE_RUNS_OFFSET));
    DCFlushRange(&share, RTSTATE_SHARE_OFFSET - RTSTATE_FILES_OFFSET);
    DCFlushRange(&history, sizeof(history));
    DCFlushRange(reinterpret_cast<void*>(base + 416), 64);
    return true;
}

// A code build's translator alone (#710): a code that may write into its
// blob, its state or its jumps in low memory, by what the list alone says,
// keeps it out, as the adapter's plan keeps its own place clear
// (code_writes_into in padhook.cpp). The check after the codes' run
// (translator_stays_after_codes) catches the rest, but would leave a code
// build that always hits it with no translator and no reason given at
// planning. A list nothing can read (a poke lands on it, or no room for the
// scan) keeps it out too. True with `why` set when it must stay out.
bool translator_meets_codes(const PadHook& pad, const WpadLogHook& wlog, std::string& why) {
    if (pad.code_list == nullptr || pad.code_list_bytes == 0) {
        why = "where the code list writes can't be told (a poke changes the list), and nothing checks the "
              "translator's memory after the codes run";
        return true;
    }
    const std::uint32_t blob_start = std::min(wlog.code_base, wlog.state_base);
    const std::uint32_t blob_end = std::max(wlog.code_base + wlog.code_bytes, wlog.state_base + wlog.state_bytes);
    const std::uint32_t ranges[2][2] = {{blob_start, blob_end},
                                        {wlog.veneer, wlog.veneer + kWlogVeneerCount * 16}};
    for (const auto& range : ranges) {
        KeptOutScan scan;
        const std::vector<KeptOutCode> codes =
            codes_writing_into(pad.code_list, pad.code_list_bytes, range[0], range[1], &scan, 1, false);
        char text[160];
        // A scan that stopped early (a code type it can't follow, a goto
        // that may jump past the list's end) can't vouch for the rest of the
        // list, as plan_codes_left_out also takes it (CodeRabbit CLI).
        if (!scan.valid || scan.out_of_memory || !scan.complete || scan.jump_out_line != 0) {
            std::snprintf(text, sizeof(text), "the code list's writes into 0x%08x-0x%08x can't be checked",
                          static_cast<unsigned>(range[0]), static_cast<unsigned>(range[1]));
        } else if (!codes.empty()) {
            std::snprintf(text, sizeof(text), "line %u of the code list writes at 0x%08x, inside 0x%08x-0x%08x",
                          static_cast<unsigned>(codes.front().line), static_cast<unsigned>(codes.front().address),
                          static_cast<unsigned>(range[0]), static_cast<unsigned>(range[1]));
        } else if (scan.too_long != 0) {
            std::snprintf(text, sizeof(text), "a long string write in the code list lands in 0x%08x-0x%08x",
                          static_cast<unsigned>(range[0]), static_cast<unsigned>(range[1]));
        } else {
            continue;
        }
        why = text;
        return true;
    }
    return false;
}

// Before the <memory> patches, on the game as loaded: where each extra's
// blob goes, and whether it can go in at all. `out.pad` holds what
// prepare_gc_pads found. Says in boot.log what is off and why.
void plan_game_extras(const DolHeader& dol, const ExtrasContext& ctx, GameExtras& out) {
    g_installed_list = nullptr;
    g_installed_list_bytes = 0;
    const std::vector<MemoryPatch> no_patches;
    const std::vector<MemoryPatch>& patches = ctx.memory_patches != nullptr ? *ctx.memory_patches : no_patches;
    const ResidentInstall* resident = ctx.resident;
    const char* whole_mem1_why = whole_mem1_reason(ctx.code_build, ctx.clears_mem1_top);
    const bool whole_mem1 = whole_mem1_why != nullptr;
    // Games that clear MEM1's top and can run code from MEM2 (Resident Evil 4,
    // 007 Quantum of Solace, and Ghostbusters with its MEM2 set-ups
    // rewritten) keep every extra at MEM2's top, reached through
    // veneers in low memory, so MEM1's top and MEM2's bottom stay untouched.
    bool mem2_top_extras = !ctx.code_build && ctx.clears_mem1_top && !ctx.runs_no_mem2_code;
    std::string mem2_why;
    if (mem2_top_extras) {
        // The adapter may be absent or fail its own plan. Each other extra
        // still needs a known mapping and the rewrites at install time.
        scan_extras_mem2_code(dol, out.mem2_extra_code);
        mem2_top_extras = mem2_extra_code_known(out.mem2_extra_code, mem2_why);
        if (!mem2_top_extras) whole_mem1_why = mem2_why.c_str();
    }
    std::uint32_t resident_stage = resident != nullptr && resident->data_base != resident->stage_base
                                       ? resident->stage_base : 0;
    // A runtime at the top of MEM2 (Resident Evil 4 from an RVZ) lowers
    // the MEM2 arena's end only at the jump: every MEM2-top extra goes
    // below it (Dolphin: on top of it the game jumped to address 0).
    if (resident != nullptr && resident->new_arena2_hi != 0 &&
        (resident_stage == 0 || resident->new_arena2_hi < resident_stage)) {
        resident_stage = resident->new_arena2_hi;
    }
    // The virtual SD card's data is built just below the runtime's stage,
    // and copied down at the handover too: MEM2-top blobs stay below both,
    // wherever they go (CodeRabbit on #670).
    std::uint32_t mem2_top_end = blob_top_limit(read32(0x80003128), resident_stage, ctx.vsd_stage, ctx.arena2_hi);
    std::uint32_t mem2_top_floor = reinterpret_cast<std::uint32_t>(SYS_GetArena2Hi());
    if (std::uint32_t plugin_lo = 0, plugin_hi = 0; plugin::ArenaRange(plugin_lo, plugin_hi)) {
        const std::uint32_t loader_live_hi = reinterpret_cast<std::uint32_t>(SYS_GetArena2Lo()) + 0x40000u;
        plugin_arena_top_bounds(mem2_top_end, mem2_top_floor, loader_live_hi, plugin_lo, plugin_hi);
    }
    // Reserve each state below the preceding one, above the loader and the
    // game's private MEM2. Failed plans leave the previous limit intact.
    const auto reserve_top = [&](bool active, std::uint32_t end) {
        if (!active || end == 0) return;
        mem2_top_end = std::min(mem2_top_end, end);
        store32(0x80003128, mem2_top_end);
        DCFlushRange(reinterpret_cast<void*>(0x80003120), 32);
    };
    const auto hook_placement = [&](std::uint32_t veneer) {
        BlobHookPlacement placement;
        placement.state_top_floor = ctx.state_top_floor;
        placement.mem1_veneer = veneer;
        if (veneer != 0 || ctx.state_top_floor != 0) placement.arena2_hi = mem2_top_end;
        placement.loader_mem2_hi = mem2_top_floor;
        return placement;
    };
    // The GameCube adapter: below the runtime, or on its own.
    if (ctx.gc_adapter) {
        std::string why;
        const bool mem2_top = ctx.pad_place == PadPlace::Mem2Top;
        const std::uint32_t pad_veneers = mem2_top ? kPadVeneers : 0;
        out.pad.state_top_floor = ctx.state_top_floor;
        out.pad.place = ctx.pad_place;  // find_pad_functions started the hook afresh
        out.pad.code_build = ctx.code_build;
        out.pad.calibration = g_extras.pad_calibrated ? &g_extras.pad_calibration : nullptr;
        out.pad.layout = g_extras.gc_layout.present ? &g_extras.gc_layout : nullptr;
        out.pad.layout_swap = g_extras.gc_layout.present && g_extras.gc_layout_swap;
        out.pad.layout_contexts = g_extras.gc_layout.present ? &g_extras.gc_layout_contexts : nullptr;
        out.pad.layout_gestures = g_extras.gc_layout.present ? &g_extras.gc_layout_gestures : nullptr;
        // The stand-in and its form stay as prepare_gc_pads set them: its
        // pad build (fetch_pad_build) was picked from those, so the plan
        // must describe the same build.
        static const std::vector<MemoryRegion> kNoRegions;
        if (!plan_pad_hook(dol, ctx.arena1_hi, ctx.mem1_floor, ctx.arena2_lo,
                           resident != nullptr ? resident->ioctl_async_original : 0,
                           resident != nullptr ? resident->ioctlv_async_original : 0, patches,
                           ctx.loaded != nullptr ? *ctx.loaded : kNoRegions, out.pad, why, pad_veneers,
                           mem2_top_end)) {
            logf("GameCube adapter: off: %s\n", why.c_str());
        } else {
            // Saves on the SD card are written by the runtime's own card
            // driver, which the way back's submit hook doesn't read: it
            // watches the runtime's last save write instead, and whether
            // its savegame engine has a request in hand or queued.
            static_assert(offsetof(rt_fs_state, wrote) == offsetof(rt_fs_state, last_write) + 4,
                          "the pad blob reads last_write, then wrote");
            if (resident != nullptr && resident->fs_state != 0) {
                out.pad.resident_last_write = resident->fs_state + static_cast<std::uint32_t>(offsetof(rt_fs_state, last_write));
                out.pad.resident_busy = resident->fs_state + static_cast<std::uint32_t>(offsetof(rt_fs_state, fs.busy));
                out.pad.resident_queued = resident->fs_state + static_cast<std::uint32_t>(offsetof(rt_fs_state, queue_count));
            }
        }
        reserve_top(out.pad.active, out.pad.new_arena2_hi);
    }
    // In-game screenshots: below the adapter, the runtime, or alone.
    if (g_extras.screenshots && ctx.gx_protected)
        logf("Screenshots: off: the game checks its own code (MetaFortress)\n");
    if (g_extras.screenshots && whole_mem1 && !mem2_top_extras) logf("Screenshots: off: %s\n", whole_mem1_why);
    if (g_extras.screenshots && !ctx.gx_protected && (!whole_mem1 || mem2_top_extras)) {
        std::string why;
        ShotIpc known;
        if (resident != nullptr) {
            known.open_async = resident->originals[RT_IPC_ASYNC(1)];
            known.close_async = resident->originals[RT_IPC_ASYNC(2)];
            known.write_async = resident->originals[RT_IPC_ASYNC(4)];
            known.ioctl_async = resident->originals[RT_IPC_ASYNC(6)];
            known.ioctlv_async = resident->ioctlv_async;
        }
        // Never a frame copy: its 0.8 MB of MEM2 is more than games spare.
        // Newer Super Mario Bros. Wii crashed on its title screen, and
        // HAL's Kirby games (Return to Dream Land, Dream Collection)
        // without packs failed to make a heap and stayed black. Direct
        // shots read the frame buffer itself.
        if (!plan_shot_hook(dol, out.arena1_hi(ctx.arena1_hi), ctx.mem1_floor, out.arena2_lo(ctx.arena2_lo), known,
                            out.pad.read, out.pad.read_in_patch, patches,
                            out.shot, why, hook_placement(mem2_top_extras ? kShotVeneers : 0))) {
            logf("Screenshots: off: %s\n", why.c_str());
        }
    }
    reserve_top(out.shot.active, out.shot.new_arena2_hi);
    // A crash in the game is saved for the next start below all of the
    // above, unless the game's or a code build's switch turns it off.
    // The same blob answers an image's BCA read when nothing else does (a
    // game that checks it stops without). With crash logs off, keep it for
    // that read alone and leave the game's crash handler unhooked.
    const bool bca_needs_fault_hook = (!whole_mem1 || mem2_top_extras) && ctx.retail_bca && resident == nullptr && !debug_off("bca");
    const bool game_crash_logs_off = !g_extras.crash_logs;
    const bool crash_logs_off = game_crash_logs_off || (ctx.code_mods_on && !ctx.code_build_crash_logs);
    if (crash_logs_off && bca_needs_fault_hook && !ctx.gx_protected && !debug_off("fault")) {
        if (game_crash_logs_off) {
            logf("Game crashes: not recorded: crash logs are off for this game (the hook answers the image's BCA read only)\n");
        } else {
            logf("Game crashes: not recorded: crash logs are off for this code mod (the hook answers the image's BCA read only)\n");
        }
    }
    if (ctx.gx_protected) {
        logf("Game crashes: not recorded: the game checks its own code (MetaFortress); RiftWii's hooks stay out\n");
    } else if (debug_off("fault")) {
        logf("Game crashes: not recorded: debug_off (and the BCA read not answered)\n");
    } else if (crash_logs_off && !bca_needs_fault_hook) {
        if (game_crash_logs_off) {
            logf("Game crashes: not recorded: crash logs are off for this game (its page switches them back on)\n");
        } else {
            logf("Game crashes: not recorded: crash logs are off for this code build (its Mods page switches them on)\n");
        }
    } else if (mem2_top_extras) {
        std::string why;
        const bool answer_bca = ctx.retail_bca && resident == nullptr && !debug_off("bca");
        if (ctx.retail_bca && debug_off("bca")) logf("BCA: debug_off: not answered\n");
        if (!plan_fault_hook(dol, ctx.arena1_hi, ctx.mem1_floor, out.arena2_lo(ctx.arena2_lo), answer_bca, patches,
                             out.fault, why, !crash_logs_off, hook_placement(kFaultVeneers))) {
            logf("Game crashes: not recorded%s: %s\n", answer_bca ? " and the BCA read not answered" : "",
                 why.c_str());
        }
    } else if (whole_mem1 && ctx.code_build && resident != nullptr) {
        // The game-time runtime (a pack's files, saves or an RVZ) stages its
        // code and state at the top of the MEM2 arena in a code build.
        logf("Game crashes: not recorded: a code build with the game-time runtime (both need the same memory)\n");
    } else if (whole_mem1 && ctx.code_build && !ctx.clears_mem1_top && g_extras.code_list_start != 0) {
        // A code build uses all of MEM1: the blob at the MEM2 arena's top,
        // reached through a veneer past the code handler (a tester's
        // Project+ crash on opening the HOME menu left no record). The BCA
        // read stays unanswered, as before.
        std::string why;
        if (!plan_fault_hook(dol, ctx.arena1_hi, ctx.mem1_floor, ctx.arena2_lo, false, patches, out.fault, why,
                             true, hook_placement(kCodeBuildFaultVeneers))) {
            logf("Game crashes: not recorded: %s\n", why.c_str());
        }
    } else if (whole_mem1) {
        logf("Game crashes: not recorded: %s%s\n", whole_mem1_why,
             ctx.retail_bca && resident == nullptr ? " (and the BCA read not answered)" : "");
    } else if (out.pad.active && out.pad.gcwii_base != 0 && out.pad.place == PadPlace::Mem1 &&
               ctx.state_top_floor == 0 &&
               !(ctx.retail_bca && resident == nullptr && !debug_off("bca"))) {
        // The GameCube controllers' stand-in on the MEM1 fallback already
        // takes its share of the top of MEM1; the recorder's 2.5 KB more
        // there left New Super Mario Bros. Wii no room for its HOME Menu (on
        // a console from the SD card: the combo went back to RiftWii instead,
        // 29 Nov). Kept where it answers the image's BCA read, which a game
        // needs to start. With the stand-in in MEM2 the recorder is back.
        logf("Game crashes: not recorded: the GameCube controllers' stand-in uses that memory (its code is in MEM1 "
             "in this game)\n");
    } else {
        std::string why;
        const bool answer_bca = ctx.retail_bca && resident == nullptr && !debug_off("bca");
        const bool watch_freezes =
            ctx.wiinet != nullptr && ctx.wiinet->active && game_records_freezes(g_extras.game_id);
        if (ctx.retail_bca && debug_off("bca")) logf("BCA: debug_off: not answered\n");
        if (!plan_fault_hook(dol, out.arena1_hi(ctx.arena1_hi), ctx.mem1_floor, out.arena2_lo(ctx.arena2_lo),
                             answer_bca, patches, out.fault, why, !crash_logs_off, hook_placement(0),
                             watch_freezes)) {
            logf("Game crashes: not recorded%s: %s\n", answer_bca ? " and the BCA read not answered" : "",
                 why.c_str());
        }
    }
    reserve_top(out.fault.active, out.fault.new_arena2_hi);
    // The Wii Remote log and the Wii U Pro Controller translator: below all
    // of the above, when the menu saw a Pro Controller. A code build has no
    // room for the log (MEM1's top and MEM2's bottom are the mod's), so it
    // gets the translator alone, at MEM2's top like the adapter's code and
    // the crash recorder, through jumps in low memory (#710: a Pro worked
    // in Brawl but not in Super Smash Bros. REX).
    std::string why;
    const PadPairings pairings = ReadPadPairings();
    const bool translator_alone = wants_translator_alone(ctx.code_build, ctx.clears_mem1_top);
    const char* const what = translator_alone ? "Pro Controller translation" : "Wii Remote log";
    const bool wanted = translator_alone ? pro_translator_alone_wanted(pairings.pro.size(), why)
                                         : wpad_log_wanted(pairings.pro.size(), out.pad.active, why);
    if (!wanted) {
        // Said only when a setting turned it off or a Pro is paired: most
        // launches never want it.
        if (why == "wpad_log = off" || why == "pro_controller = off" || !pairings.pro.empty())
            logf("%s: off: %s\n", what, why.c_str());
    } else if (ctx.gx_protected) {
        logf("%s: off: the game checks its own code (MetaFortress)\n", what);
    } else if (whole_mem1 && !mem2_top_extras && !translator_alone) {
        logf("Wii Remote log: off: %s\n", whole_mem1_why);
    } else if (debug_off("wpadlog")) {
        logf("%s: off: debug_off\n", what);
    } else if (translator_alone) {
        logf("Pro Controller translation: on (%s): the translator alone, at MEM2's top (a code build has no room "
             "for the Wii Remote log)\n",
             why.c_str());
        // Its code runs from MEM2, which a game built with a 2009 or later
        // SDK maps for data only: the set-ups are scanned as for Resident
        // Evil 4, and rewritten at install (install_game_extras) when the
        // scan knows them; in a shape it doesn't know, the translator stays
        // out (CodeRabbit CLI).
        Mem2CodeScan scan;
        const std::uint32_t no_ios[4] = {0, 0, 0, 0};
        const std::uint32_t known_ioctlv = resident != nullptr ? resident->ioctlv_async : 0;
        if (!scan_extras_mem2_code(dol, scan)) {
            logf("Pro Controller translation: off: no room to scan the game's MEM2 set-ups\n");
        } else if (!mem2_extra_code_known(scan, why)) {
            logf("Pro Controller translation: off: %s\n", why.c_str());
        } else if (!plan_wpad_log(dol, out.arena1_hi(ctx.arena1_hi), ctx.mem1_floor, out.arena2_lo(ctx.arena2_lo),
                                  no_ios, known_ioctlv, pairings.pro, true, false, patches, out.wlog, why,
                                  hook_placement(kWlogVeneers))) {
            logf("Pro Controller translation: off: %s\n", why.c_str());
        } else if (translator_meets_codes(out.pad, out.wlog, why)) {
            logf("Pro Controller translation: off: %s\n", why.c_str());
            out.wlog = WpadLogHook{};
        } else {
            logf("Pro Controller translation: at 0x%08x-0x%08x (MEM2 arena end 0x%08x)\n",
                 static_cast<unsigned>(std::min(out.wlog.code_base, out.wlog.state_base)),
                 static_cast<unsigned>(std::max(out.wlog.code_base + out.wlog.code_bytes,
                                                out.wlog.state_base + out.wlog.state_bytes)),
                 static_cast<unsigned>(out.wlog.new_arena2_hi));
            if (out.mem2_extra_code.sites.empty()) out.mem2_extra_code = std::move(scan);
        }
    } else {
        logf("Wii Remote log: on (%s)\n", why.c_str());
        std::uint32_t known_ios[4] = {0, 0, 0, 0};
        if (resident != nullptr) {
            // Unhooked: the resident's own would send /shared2 to a
            // pack's save folder.
            known_ios[0] = resident->originals[RT_IPC_SYNC(kIpcOpen)];
            known_ios[1] = resident->originals[RT_IPC_SYNC(kIpcClose)];
            known_ios[2] = resident->originals[RT_IPC_SYNC(kIpcWrite)];
            known_ios[3] = resident->originals[RT_IPC_SYNC(kIpcIoctlCmd)];
        }
        // The function to hook: the resident's hook of it, chained.
        const std::uint32_t known_ioctlv = resident != nullptr ? resident->ioctlv_async : 0;
        if (!plan_wpad_log(dol, out.arena1_hi(ctx.arena1_hi), ctx.mem1_floor, out.arena2_lo(ctx.arena2_lo), known_ios,
                           known_ioctlv, pairings.pro, pro_translator_wanted(), true, patches, out.wlog, why,
                           hook_placement(mem2_top_extras ? kWlogVeneers : 0))) {
            logf("Wii Remote log: off: %s\n", why.c_str());
        }
    }
    reserve_top(out.wlog.active, out.wlog.new_arena2_hi);
    if (ctx.wiinet != nullptr && ctx.wiinet->active) {
        // Resident Evil 4 clears MEM1 below its file table. Only use the
        // low jumps when the game's MEM2 mapping can run the blob.
        if (ctx.clears_mem1_top && !mem2_top_extras) {
            logf("Wii netplay: controller sync can't use MEM1's top or run from MEM2.\n");
            return;
        }
        // Controller sync patches the game's code and needs room for its
        // own code, which these games don't allow. The launch is then refused
        // ("This game can't be played online"), and the same on every
        // console, since the room makes them all run the same game and mods.
        if (ctx.gx_protected) {
            logf("Wii netplay: off: the game checks its own code (MetaFortress)\n");
            return;
        }
        if (ctx.code_build) {
            logf("Wii netplay: off: %s\n", whole_mem1_reason(true, false));
            return;
        }
        std::string why;
        // The disc read hold goes in front of the runtime, at the function's
        // own entry (its first word is then the runtime's branch, which the
        // hook chains to): the runtime answers an RVZ game's reads and a
        // pack's replaced files itself, so behind it netplay never saw them,
        // and each console finished those loads at its own pace (testers,
        // New Super Mario Bros. Wii from RVZ files: the two games split at
        // the strap screen on real Wiis). Netplay sends its own packets
        // through IOS_IoctlvAsync, so nothing of its own comes back here.
        const std::uint32_t known_ioctl =
            resident != nullptr ? resident->entries[RT_IPC_ASYNC(kIpcIoctlCmd)] : 0;
        const std::uint32_t known_ioctlv = resident != nullptr ? resident->ioctlv_async : 0;
        // Like the Remote log, keep wait reports out of redirected saves.
        WiinetIos original;
        if (resident) {
            original.watch_open = resident->originals[RT_IPC_ASYNC(kIpcOpen)];
            original.watch_write = resident->originals[RT_IPC_ASYNC(kIpcWrite)];
            original.watch_close = resident->originals[RT_IPC_ASYNC(kIpcClose)];
            original.open = resident->originals[RT_IPC_SYNC(kIpcOpen)];
            original.close = resident->originals[RT_IPC_SYNC(kIpcClose)];
            original.write = resident->originals[RT_IPC_SYNC(kIpcWrite)];
            original.ioctlv = resident->originals[RT_IPC_SYNC(kIpcIoctlvCmd)];
            original.ioctl = resident->originals[RT_IPC_SYNC(kIpcIoctlCmd)];
        }
        BlobHookPlacement placement = hook_placement(mem2_top_extras ? kWiinetVeneers : 0);
        // Its 24 KB of code runs from MEM2 like the pad code's, where the
        // game's memory set-up is one RiftWii knows how to follow; MEM1 is
        // what games run out of. Not for Twilight Princess, which keeps
        // MEM2's bottom.
        Mem2CodePlan mem2;
        if (!mem2_top_extras && ctx.state_top_floor == 0) {
            std::string mem2_no;
            if (debug_off("netmem2")) {
                mem2_no = "debug_off";
            } else {
                static const std::vector<MemoryRegion> kNoRegions;
                mem2 = plan_mem2_code(dol, patches, ctx.loaded != nullptr ? *ctx.loaded : kNoRegions, true);
                if (mem2.reason[0] != '\0') mem2_no = mem2.reason;
                else mem2_extra_code_known(mem2.scan, mem2_no);
            }
            placement.code_in_mem2 = mem2_no.empty();
            if (!mem2_no.empty()) logf("Wii netplay: its code goes to MEM1: %s\n", mem2_no.c_str());
        }
        if (!plan_wiinet_hook(dol, out.arena1_hi(ctx.arena1_hi), ctx.mem1_floor, out.arena2_lo(ctx.arena2_lo),
                              *ctx.wiinet, known_ioctl, known_ioctlv, original, *ctx.wiinet_fst, patches,
                              g_extras.game_id, out.wiinet, why, placement)) {
            logf("Wii netplay: off: %s\n", why.c_str());
        } else if (out.wiinet.veneer != 0 && out.mem2_extra_code.sites.empty()) {
            out.mem2_extra_code = std::move(mem2.scan);
        }
    }
    reserve_top(out.wiinet.active, out.wiinet.new_arena2_hi);
}

// Wii U Pro Controller test (settings.txt "wpad_probe = valid", off
// otherwise): the Wii Remote library's firmware probe reads a valid
// address, as the Pro Controller hangs up on the real one
// (riftwii/wpadlog.hpp). Testers only, until it is known to help.
void apply_wpad_probe_test(const std::vector<MemoryRegion>& loaded, std::vector<CodeSpan>& spans,
                           bool gx_protected, bool plain_code_build, WpadLogHook& wlog) {
    const auto it = Settings().other.find("wpad_probe");
    if (it == Settings().other.end() || it->second != "valid" || plain_code_build) return;
    WpadProbePatch probe_patch;
    std::string why;
    if (gx_protected) {
        wlog.probe = RTWLOG_PROBE_PROTECTED;
        logf("Wii Remote probe: not changed: the game checks its own code (MetaFortress)\n");
    } else if (!find_wpad_probe(spans, probe_patch, why)) {
        wlog.probe = RTWLOG_PROBE_NOT_FOUND;
        logf("Wii Remote probe: not changed: %s\n", why.c_str());
    } else {
        wlog.probe = RTWLOG_PROBE_CHANGED;
        wlog.probe_at = probe_patch.probe;
        apply_wpad_probe(spans, probe_patch);
        sync_regions(loaded);
        logf("Wii Remote probe: reads 0x0016 instead of 0x1770 (0x%08x), its answer handled as a Wii Remote's "
             "(0x%08x), for the Wii U Pro Controller test\n",
             probe_patch.probe, probe_patch.result);
    }
}

// After the patches and the cheats: the adapter's, the screenshots' and
// the crash recorder's hooks go in (the Wii Remote log's comes last of
// all, install_wpad_log_last).
void install_game_extras(GameExtras& extras) {
    // Settings > GameCube rumble Off, with PADControlMotor in a pack's write
    // (prepare_gc_pads): the pack's and the game's own return at once now
    // the patches and cheats are in, each only where its first bytes are
    // still the ones expected (a cheat or a later write that put something
    // else there keeps it whole).
    for (PadHook::LateReturn& entry : extras.pad.motor_off_late) {
        const std::uint32_t motor = entry.at;
        entry.at = 0;
        if (motor == 0) continue;
        if (std::memcmp(reinterpret_cast<const void*>(motor), entry.expect, sizeof(entry.expect)) == 0) {
            *reinterpret_cast<volatile std::uint32_t*>(motor) = 0x4E800020;  // blr
            DCFlushRange(reinterpret_cast<void*>(motor), 32);
            ICInvalidateRange(reinterpret_cast<void*>(motor), 32);
            logf("GameCube rumble: PADControlMotor at 0x%08x returns at once\n", motor);
        } else {
            logf("GameCube rumble: what's at 0x%08x once the patches are in isn't the PADControlMotor expected "
                 "there, so it's left as it is\n",
                 motor);
        }
    }
    // Before the adapter's hook goes in on the same PADRead: one from the
    // packs' memory patches is checked again now they're all in.
    if (extras.shot.active && extras.shot.pad_read_in_patch && !pad_read_in_place(extras.shot.pad_read)) {
        logf("Screenshots: the pack's PADRead at 0x%08x isn't there once its memory patches are in; the GameCube "
             "controller's combo isn't watched\n",
             extras.shot.pad_read);
        extras.shot.pad_read = 0;
    }
    if (extras.pad.active) {
        std::string why;
        if (!install_pad_hook(extras.pad, extras.ledger, why)) logf("GameCube adapter: off: %s\n", why.c_str());
    }
    if (!extras.mem2_extra_code.sites.empty() && extras.has_mem2_extra_code()) {
        GameCodeMemory memory;
        std::string why;
        if (!install_mem2_extra_code(extras.mem2_extra_code, memory, extras.ledger, why)) {
            if (extras.shot.active) logf("Screenshots: off: %s\n", why.c_str());
            if (extras.fault.active) logf("Game crashes: not recorded: %s\n", why.c_str());
            if (extras.wlog.active) logf("%s: off: %s\n", wlog_name(extras.wlog), why.c_str());
            if (extras.wiinet.active && extras.wiinet.veneer != 0) {
                logf("Wii netplay: off: %s\n", why.c_str());
                extras.wiinet.active = false;
            }
            release_state_memory(extras);
            extras.shot.active = false;
            extras.fault.active = false;
            extras.wlog.active = false;
        } else {
            logf("In-game extras: the game's MEM2 mappings now allow their code, with or without the GameCube adapter.\n");
        }
    }
    if (extras.shot.active) {
        std::string why;
        if (!install_shot_hook(extras.shot, extras.ledger, why)) {
            logf("Screenshots: off: %s\n", why.c_str());
        } else if (extras.pad.active && connect_pad_screenshots(extras.pad, extras.shot.take_entry)) {
            // The stand-ins' ports are hidden from the game's PADRead, which
            // the blob's own hook reads.
            logf("Screenshots: the GameCube controllers standing in as Wii controllers take them too (L and R held, "
                 "then Down)\n");
        }
    }
    if (extras.fault.active) {
        std::string why;
        if (!install_fault_hook(extras.fault, extras.ledger, why)) logf("Game crashes: not recorded: %s\n", why.c_str());
    }
    if (extras.wiinet.active) {
        // A cheat's own hook over one of these two would take only that one
        // out, and a report could then be longer than the format the game was
        // told it has. The code ledger takes both out for codes that run
        // before the game, but some only start with it (codes_run_first). A
        // room's consoles have the same cheats, so they all leave the two out
        // (CodeRabbit on #893).
        WiinetHook& wiinet = extras.wiinet;
        if (wiinet.wpad_read != 0 &&
            (codes_write_over(g_installed_list, g_installed_list_bytes, wiinet.wpad_read) ||
             codes_write_over(g_installed_list, g_installed_list_bytes, wiinet.wpad_set_format))) {
            wiinet.wpad_read = wiinet.wpad_set_format = 0;
            logf("Wii netplay: a cheat changes, or may change, how the game reads its Wii Remotes (WPADRead), so what "
                 "the game reads that way isn't shared\n");
        }
        // One over a single clock read of the wait for the graphics chip would
        // leave the two on different clocks, and the game would take its chip
        // for hung: both stay as the game has them then (CodeRabbit on #898).
        // As above, only a write the list itself shows counts, not one by a
        // cheat's own instructions. A pack's memory patch over either refuses
        // the room instead (words_to_replace).
        if (wiinet.draw_wait != 0 &&
            (codes_write_over(g_installed_list, g_installed_list_bytes, wiinet.draw_wait) ||
             codes_write_over(g_installed_list, g_installed_list_bytes, wiinet.draw_wait + kDrawWaitSecondRead))) {
            wiinet.draw_wait_left = true;
            logf("Wii netplay: a cheat changes, or may change, the game's wait for the graphics chip, so it stays on "
                 "the shared clock\n");
        }
        // The beat in Poserobics takes two functions that only work together.
        // A cheat over part of either, maybe behind a condition that differs
        // between the consoles, would leave half of the change on one of
        // them, so all leave both functions alone (CodeRabbit on #974).
        if (wiinet.sequence_position != 0 &&
            (codes_write_over(g_installed_list, g_installed_list_bytes, wiinet.sequence_position,
                              sizeof(SequencePatch::position)) ||
             codes_write_over(g_installed_list, g_installed_list_bytes,
                              wiinet.sequence_position + kSequenceDetachOffset, sizeof(SequencePatch::detach)))) {
            wiinet.sequence_left = true;
            logf("Wii netplay: a cheat changes, or may change, the music code for Poserobics, so its beat follows each "
                 "console's own music and the game can split there. Turn that cheat off on every console to avoid it\n");
        }
        std::string why;
        if (!install_wiinet_hook(extras.wiinet, extras.ledger, why)) {
            logf("Wii netplay: off: %s\n", why.c_str());
        } else if (g_extras.watch_file_ready) {
            // The SD card is already gone. Record which hooks actually
            // went in, including failures after the last line of boot.log.
            const auto status = install_freeze_watch(extras.fault, wiinet, extras.ledger);
            alignas(32) std::uint32_t marker[8] = {RTFAULT_WATCH_MARK, status};
            const s32 fd = IOS_Open(RTFAULT_WATCH_PATH, 2);
            if (fd >= 0) {
                IOS_Write(fd, marker, sizeof(marker));
                IOS_Close(fd);
            }
        }
    }
}

// After Return to RiftWii: its exit hook takes the "li rZ,0" that
// patch_return_to looks for to find __OSLaunchMenu's first place, and
// placed before, it left the game going to the Wii Menu (2610-371).
void install_wpad_log_last(GameExtras& extras) {
    if (extras.wlog.active) {
        std::string why;
        if (!install_wpad_log(extras.wlog, why, &extras.ledger))
            logf("%s: off: %s\n", wlog_name(extras.wlog), why.c_str());
        else if (extras.pad.active && extras.wlog.record) log_pad_diagnostics(extras.pad.code_base, extras.wlog.print_entry);
    }
    // Keep shared mappings after the codes only if an extra actually went
    // in; installers can still decline their planned hooks.
    if (!extras.mem2_extra_code.sites.empty() || extras.runtime_mem2_code)
        extras.ledger.mappings_needed_by_extras = extras.runtime_mem2_code || extras.has_mem2_extra_code();
}

// Test switch: settings.txt "debug_crash = <hex address>", or "pad" for
// the game's PADRead (its main thread, every frame), puts a read from
// 0x28 there before the game starts (a tester's Project+ crash read
// there), so the crash blob can be tried on a game. Dolphin's JIT
// ignores a write once the code has run, and the Gecko codes rewrite
// the places they patch every frame.
void apply_debug_crash(const DolHeader& dol) {
    const auto it = Settings().other.find("debug_crash");
    if (it == Settings().other.end() || !allow_game_patch(GamePatchKind::Debug, "Debug crash")) return;
    std::uint32_t at = static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 16)) & ~3u;
    if (it->second == "pad") {
        const auto text = loaded_ranges(dol, DolRanges::Text);
        PadSymbols pad;
        std::string error;
        at = find_pad_symbols(text, pad, error) ? pad.read : 0;
    }
    if (at >= kCodeHandlerAddress && at < 0x81800000) {
        const std::uint32_t load_from_0x28 = 0x80000028;  // lwz r0, 0x28(0)
        patch_word(at, load_from_0x28);
        logf("debug_crash: a read from 0x28 at 0x%08x\n", at);
    }
}

// A Wii game's own Reset (the HOME Menu's, the console button's) starts the
// game again through RiftWii instead of letting the SDK reload it without
// the packs (riftwii/osrestart.hpp). Two halves: before the IOS reload,
// with the card mounted, sd:/riftwii/restart.txt is made, one sector of the
// request as "--idle--" (RiftWii's start skips it) and the sector's place on
// the card found; after it, the runtime is given the same request as
// "--launch", the channel's title with its ticket view, and OSRestart.
constexpr const char* kRestartFile = "sd:/riftwii/restart.txt";
constexpr std::size_t kRestartSector = 512;
// Test switch: settings.txt "debug_reset_keep = on" lets a Dolphin without
// the RiftWii channel show the request. The launch goes to a title it does
// not have (IOS refuses it), and the request stays armed, which is what the
// channel's start would find: boot RiftWii again and it starts the game.
constexpr u64 kRestartTestTitle = 0x0001000152494654ull;  // 00010001-RIFT
bool restart_test_keep() {
    const auto it = Settings().other.find("debug_reset_keep");
    return it != Settings().other.end() && it->second == "on";
}

// What the game's own Reset loses when RiftWii can't take it: its packs where
// the resident runtime would, the GameCube adapter and USB controllers where
// the pad hook would (#458, a launch with no runtime).
constexpr const char* kResetLosesPacks = "its packs";
constexpr const char* kResetLosesPads = "the GameCube adapter and USB controllers";

void log_reset_lost(const char* loses, const std::string& why) {
    logf("Reset: the game's own Reset restarts it without %s: %s\n", loses, why.c_str());
}

struct RestartRequest {
    std::uint32_t lba = 0;             // 0: the Reset is left alone
    std::vector<std::uint8_t> armed;   // the sector the Reset writes
    std::vector<std::uint8_t> idle;    // the sector as the file holds it
};
RestartRequest g_restart_request;

// Makes the file and finds its sector. Logs why the Reset cannot be taken
// whenever a request was made but cannot be kept; says nothing when none was.
void prepare_restart_request(const BootOptions& options) {
    g_restart_request = RestartRequest{};
    const char* loses = kResetLosesPacks;
    if (g_extras.restart_args.empty()) return;
    if (!options.install_resident) {
        // No runtime to take the Reset: the pad hook does, where the adapter
        // or USB controllers are in use and it can (#458). Else the game
        // restarts the way the console always does.
        PadResetLaunch launch;
        launch.reset_wanted = true;
        // GameCube controllers as Classic Controllers put the hook in even
        // with no adapter (the Wii's own ports).
        launch.pads_on = g_extras.gc_adapter != GcAdapterMode::Off || g_extras.gc_standin;
        launch.runtime_in = false;
        // The test that puts the pad blob in MEM2 (boot_after_unmount): a small code mod in the code
        // handler's own space leaves it in MEM1, where OSRestart can reach it.
        launch.code_build = launch_is_code_build();
        launch.hooks_allowed = gx_patch_allowed(g_extras.game_id, GamePatchKind::RuntimeHooks);
        launch.sd_card_free = !sd_held_by_d2x_fat();
        const char* blocked = nullptr;
        if (!pad_hook_takes_reset(launch, blocked)) {
            if (blocked != nullptr) {
                logf("Reset: the game's own Reset restarts it as it always does, without the GameCube adapter or USB "
                     "controllers: %s\n", blocked);
            } else {
                logf("Reset: the game's own Reset restarts it as it always does: no RiftWii runtime goes into this "
                     "game, and the runtime is what takes the Reset\n");
            }
            return;
        }
        loses = kResetLosesPads;
    }
    if (debug_off("reset")) {
        logf("Reset: debug_off: the game's own Reset is left to the game\n");
        return;
    }
    if (ChannelTitle() == 0 && !restart_test_keep()) {
        log_reset_lost(loses, "the RiftWii channel is not installed, and it is what starts RiftWii again");
        return;
    }
    // The restart starts without the menu, so the cIOS this launch runs on
    // is named in the request when the choice was RiftWii's (a Wii U's
    // GameCube adapter put IOS251 first only because the menu saw it).
    // Only a launch that keeps the running IOS runs on it: one that
    // reloads the game's IOS next leaves the cIOS to the restart (0 names
    // no slot), as it did before.
    RestartRequest request;
    std::string why;
    const int running_ios = IOS_GetVersion();
    const int launch_ios = options.preserve_current_ios ? running_ios : 0;
    RestartCios cios = RestartCios::Unchanged;
    if (!restart_request_sectors(g_extras.restart_args, launch_ios, kRestartSector, request.armed, request.idle, cios,
                                 why)) {
        log_reset_lost(loses, why);
        return;
    }
    if (cios == RestartCios::Pinned) {
        logf("Reset: the request names IOS%d, the cIOS this launch runs on, so the restart (which has no menu) "
             "chooses the same\n", running_ios);
    } else if (cios == RestartCios::DidNotFit) {
        logf("Reset: the request leaves the cIOS to the restart: naming IOS%d would not fit its sector, so the "
             "restart (which has no menu) may choose another\n", running_ios);
    }
    std::FILE* file = std::fopen(kRestartFile, "wb");
    bool written = file != nullptr && std::fwrite(request.idle.data(), 1, kRestartSector, file) == kRestartSector;
    // The close is what flushes the sector to the card, so a failed close is a failed write.
    if (file != nullptr) written = std::fclose(file) == 0 && written;
    if (!written) {
        log_reset_lost(loses, std::string(kRestartFile) + " could not be made");
        return;
    }
    forget_sd_layout();
    Fat32File placed;
    if (!resolve_sd_file(kRestartFile, placed, why) || placed.fragments.empty() ||
        placed.fragments.front().sector_count == 0 || placed.fragments.front().sector == 0 ||
        placed.fragments.front().sector > 0xFFFFFFFFu) {
        log_reset_lost(loses, std::string(kRestartFile) + " has no sector to write (" +
                                  (why.empty() ? "not on the card" : why) + ")");
        return;
    }
    request.lba = static_cast<std::uint32_t>(placed.fragments.front().sector);
    g_restart_request = std::move(request);
    // The rest is decided once the game's code is loaded, which, with an
    // IOS reload, is after this log has ended (the reload takes the card).
    if (!options.preserve_current_ios) {
        logf("Reset: the request is ready in sector %u of the card (%s); whether the game's own Reset can take it "
             "is decided after the IOS reload, on screen only\n", g_restart_request.lba, kRestartFile);
    }
}

// After the game's code is loaded, while boot.log is still open: the
// channel's ticket view, OSRestart, and the runtime's own
// conditions (install_resident's), into `out`. Every outcome is logged
// here, the hook included, because the log ends when the card goes to the
// runtime, before install_resident runs: on a Wii without a USB Gecko a
// line written after that is seen on screen only (#176's first Wii run
// had no Reset: line at all). `runtime_in_mem2`: the runtime's code goes
// to MEM2 (ro.mem1_veneers); `card_for_runtime`: the SD card is opened
// for it (the request is written there).
void plan_restart(const DolHeader& dol, bool game_checks_its_code, bool runtime_in_mem2, bool card_for_runtime,
                  RestartOptions& out) {
    out = RestartOptions{};
    if (g_restart_request.lba == 0) return;
    if (game_checks_its_code) {
        log_reset_lost(kResetLosesPacks, "the game checks its own code, and the hook on OSRestart would change it");
        return;
    }
    if (runtime_in_mem2) {
        log_reset_lost(kResetLosesPacks, "the runtime's code is in MEM2, out of a branch's reach from OSRestart");
        return;
    }
    if (!card_for_runtime) {
        log_reset_lost(kResetLosesPacks, "the runtime does not hold the SD card in this launch (nothing of the packs "
                                         "or saves is read from it), and the request is written there");
        return;
    }
    const auto text = loaded_ranges(dol, DolRanges::Text);
    const std::uint32_t os_restart = find_os_restart(text);
    if (os_restart == 0) {
        log_reset_lost(kResetLosesPacks, "its OSRestart was not found");
        return;
    }
    std::string why;
    if (!resident_can_hook_restart(dol, os_restart, why)) {
        log_reset_lost(kResetLosesPacks, why);
        return;
    }
    u64 title = ChannelTitle();
    static tikview view ATTRIBUTE_ALIGN(32);
    u32 views = 0;
    if (title == 0 && restart_test_keep()) {
        title = kRestartTestTitle;  // a title nothing has: IOS refuses the launch, the request stays
        std::memset(&view, 0, sizeof(view));
        logf("Reset: debug_reset_keep: the launch goes to %08x-%08x, which IOS refuses, and the request stays armed\n",
             static_cast<u32>(title >> 32), static_cast<u32>(title));
        out.keep = true;
    } else if (ES_GetNumTicketViews(title, &views) < 0 || views == 0 || ES_GetTicketViews(title, &view, 1) < 0) {
        log_reset_lost(kResetLosesPacks, "the RiftWii channel has no ticket");
        return;
    }
    out.os_restart = os_restart;
    out.request_lba = g_restart_request.lba;
    out.armed = g_restart_request.armed;
    out.idle = g_restart_request.idle;
    out.title = title;
    out.view.assign(reinterpret_cast<const std::uint8_t*>(&view),
                    reinterpret_cast<const std::uint8_t*>(&view) + sizeof(view));
    logf("Reset: the game's own Reset (OSRestart 0x%08x) starts it again through the RiftWii channel, with its "
         "packs and choices: the request is in sector %u of the card (%s)\n", os_restart, out.request_lba,
         kRestartFile);
    // The way to the channel: the game's own OSReturnToMenu when Return to
    // RiftWii is patched in (decided after the patch, in boot_after_unmount),
    // so the game shuts its devices down first; else a direct launch.
    const auto all = loaded_ranges(dol, DolRanges::All);
    std::string menu_error;
    if (find_os_return_to_menu(text, all, out.return_to_menu, menu_error)) {
        logf("Reset: it leaves through the game's OSReturnToMenu (0x%08x) when Return to RiftWii is patched in\n",
             out.return_to_menu);
    } else {
        out.return_to_menu = 0;
        logf("Reset: the channel is launched directly: %s\n", menu_error.c_str());
    }
}

// The game's own Reset taken by the pad hook (#458): what the loader found
// in the game's code, for plan_pad_restart.
struct PadRestart {
    std::uint32_t os_restart = 0;
    std::uint32_t return_to_menu = 0;
    std::uint32_t ioctlv = 0;  // the game's synchronous IOS_Ioctlv
};

// For a launch with no runtime where the adapter's hook is in the game, the
// request is prepared and `return_ok` says Return to RiftWii points the
// game's OSReturnToMenu at the channel: whether the Reset can be taken
// there. Every outcome is logged here, while boot.log is open.
bool plan_pad_restart(const DolHeader& dol, bool game_checks_its_code, bool return_ok, PadRestart& out) {
    out = PadRestart{};
    if (g_restart_request.lba == 0) return false;
    if (game_checks_its_code) {
        log_reset_lost(kResetLosesPads, "the game checks its own code, and the hook on OSRestart would change it");
        return false;
    }
    if (!return_ok) {
        log_reset_lost(kResetLosesPads, "it leaves through OSReturnToMenu, and Return to RiftWii does not point that "
                                        "at the RiftWii channel in this launch");
        return false;
    }
    const auto text = loaded_ranges(dol, DolRanges::Text);
    const auto all = loaded_ranges(dol, DolRanges::All);
    const std::uint32_t os_restart = find_os_restart(text);
    if (os_restart == 0) {
        log_reset_lost(kResetLosesPads, "its OSRestart was not found");
        return false;
    }
    std::string why;
    const std::uint32_t first = *reinterpret_cast<const volatile std::uint32_t*>(os_restart);
    if (!displaceable(first, 12, why)) {
        log_reset_lost(kResetLosesPads, "OSRestart cannot be hooked (its first word " + why + ")");
        return false;
    }
    std::string menu_error;
    std::uint32_t return_to_menu = 0;
    if (!find_os_return_to_menu(text, all, return_to_menu, menu_error)) {
        log_reset_lost(kResetLosesPads, menu_error);
        return false;
    }
    IpcSymbols symbols;
    IpcApi api;
    std::string search_error;
    if (!find_ipc_symbols(text, symbols, search_error) || !find_ipc_api(text, symbols, api, search_error) ||
        api.sync[kIpcIoctlvCmd] == 0) {
        log_reset_lost(kResetLosesPads, "the game's IOS_Ioctlv was not found");
        return false;
    }
    out.os_restart = os_restart;
    out.return_to_menu = return_to_menu;
    out.ioctlv = api.sync[kIpcIoctlvCmd];
    logf("Reset: the adapter's hook takes the game's own Reset (OSRestart 0x%08x): the request is in sector %u of "
         "the card (%s), and it leaves through OSReturnToMenu (0x%08x), which Return to RiftWii points at the "
         "channel; the SD card is held open for it\n", os_restart, g_restart_request.lba, kRestartFile,
         return_to_menu);
    return true;
}

// Test switch: settings.txt "debug_reset = <N>" makes the game restart
// itself, as the HOME Menu's Reset does (OSRestart(0)), N seconds after
// its main thread first sleeps (1 to 60), so the Reset can be tried in
// Dolphin without driving a controller (riftwii/osrestart.hpp). The stub
// sits at 0x80001200, between vectors the CPU never takes, after the
// cheats' next-executable stub (0x80001000). Never leave it in a
// tester's settings.
constexpr std::uint32_t kRestartTriggerStub = 0x80001200;
static_assert(kRestartTriggerStub + kRestartTriggerBytes <= kDolSwitchStubEnd, "the restart trigger must end before 0x80001300");

// What started RiftWii leaves in 0x80001800-0x80003000, the room between
// the last exception vector (0x80001700) and the OS globals (0x80003000 on,
// which the apploader, the channel boot below and RiftWii set): the Homebrew
// Channel's stub ("STUBHAXX" at 0x80001804) and its data, about 5 KB. The
// code handler, the veneers and the return stub, written there later, cover
// only part of it. Legacy TE's custom-controls code (REX, Project+) keeps a
// flag at 0x80002800: the stub's leftover there (0x39000000) sent Brawl to
// its controls screen at boot, where REX ran out of memory (grantendo/wiiu#37).
// Cleared as a start from the RiftWii channel or the System Menu leaves it,
// after saying what was there. Homebrew launches keep it: their way back to
// the Homebrew Channel is that stub.
//
// Cleared while one of these lives, and put back as it was when it goes: a
// launch that fails before the game starts returns to the failure screen,
// whose HOME then still goes back to the Homebrew Channel. A launch that
// works never returns (the game's entry point takes over), so nothing is put
// back over the game.
class StarterLeftovers {
public:
    StarterLeftovers() {
        const volatile u32* low = reinterpret_cast<const volatile u32*>(kRoomStart);
        std::uint32_t nonzero = 0;
        for (std::uint32_t i = 0; i < kWords; ++i) nonzero += low[i] != 0 ? 1 : 0;
        if (nonzero == 0) {
            logf("Low memory 0x%08x-0x%08x before the game: empty\n", static_cast<unsigned>(kRoomStart),
                 static_cast<unsigned>(kRoomEnd));
            return;
        }
        const bool stubhaxx = low[1] == 0x53545542 && low[2] == 0x48415858;  // "STUBHAXX"
        logf("Low memory 0x%08x-0x%08x before the game: %u of %u words not zero (%s); first words %08x %08x %08x "
             "%08x; 0x80002800 = %08x; cleared\n",
             static_cast<unsigned>(kRoomStart), static_cast<unsigned>(kRoomEnd), static_cast<unsigned>(nonzero),
             static_cast<unsigned>(kWords), stubhaxx ? "a loader's return stub, STUBHAXX" : "no STUBHAXX",
             static_cast<unsigned>(low[0]), static_cast<unsigned>(low[1]), static_cast<unsigned>(low[2]),
             static_cast<unsigned>(low[3]), static_cast<unsigned>(low[(0x80002800 - kRoomStart) / 4]));
        std::memcpy(g_saved, reinterpret_cast<const void*>(kRoomStart), kBytes);
        g_pending = true;
        std::memset(reinterpret_cast<void*>(kRoomStart), 0, kBytes);
        settle();
        // The out-of-memory and crash handlers leave without coming back
        // here, so they put the copy back through this (restart.hpp).
        SetLaunchUndo(put_back);
    }

    ~StarterLeftovers() {
        SetLaunchUndo(nullptr);
        if (!g_pending) return;
        put_back();
        logf("Low memory 0x%08x-0x%08x: put back as it was, the launch having failed\n",
             static_cast<unsigned>(kRoomStart), static_cast<unsigned>(kRoomEnd));
    }

    // The launch is past its point of no return (libogc shut down, the
    // game's last pieces about to go over this loader's memory, the copy
    // included): nothing is put back from here on.
    void game_takes_over() {
        SetLaunchUndo(nullptr);
        g_pending = false;
    }

    StarterLeftovers(const StarterLeftovers&) = delete;
    StarterLeftovers& operator=(const StarterLeftovers&) = delete;

private:
    static constexpr std::uint32_t kRoomStart = 0x80001800;
    static constexpr std::uint32_t kRoomEnd = 0x80003000;
    static constexpr std::uint32_t kBytes = kRoomEnd - kRoomStart;
    static constexpr std::uint32_t kWords = kBytes / 4;

    // The stub is code: the instruction cache must not keep the old copy.
    static void settle() {
        DCFlushRange(reinterpret_cast<void*>(kRoomStart), kBytes);
        ICInvalidateRange(reinterpret_cast<void*>(kRoomStart), kBytes);
    }

    // Writes no log: the crash handler runs it too, and a crash may hold
    // the card.
    static void put_back() {
        if (!g_pending) return;
        g_pending = false;
        std::memcpy(reinterpret_cast<void*>(kRoomStart), g_saved, kBytes);
        settle();
    }

    // One launch at a time, so one copy (6 KB, in the loader's own memory:
    // the pinned buffers past .bss, wii/core/mem1tail.h).
    static_assert(RIFTWII_STARTER_ROOM_BYTES == kBytes, "mem1tail.h sizes the low-memory copy");
    static constexpr std::uint8_t* g_saved = riftwii_starter_room;
    static bool g_pending;
};

bool StarterLeftovers::g_pending = false;

// `known_os_restart`: OSRestart as found before the runtime hooked it (0:
// not hooked), the address the switch calls then.
void apply_debug_reset(const DolHeader& dol, std::uint32_t known_os_restart) {
    const auto it = Settings().other.find("debug_reset");
    if (it == Settings().other.end() || !allow_game_patch(GamePatchKind::Debug, "Debug reset")) return;
    const std::uint32_t seconds = static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 10));
    const auto text = loaded_ranges(dol, DolRanges::Text);
    const std::uint32_t sleep_thread = find_os_sleep_thread(text);
    const std::uint32_t os_restart = known_os_restart != 0 ? known_os_restart : find_os_restart(text);
    // The stub compares 32-bit time base values, which wrap after 70 s.
    if (seconds == 0 || seconds > 60 || sleep_thread == 0 || os_restart == 0) {
        logf("debug_reset: not set up (%u s, OSSleepThread 0x%08x, OSRestart 0x%08x)\n", seconds, sleep_thread,
             os_restart);
        return;
    }
    const std::uint32_t displaced = load32(sleep_thread);
    const std::vector<std::uint32_t> stub = restart_trigger_stub(
        kRestartTriggerStub, sleep_thread, displaced, seconds * kTimeBaseTicksPerSecond, os_restart);
    if (stub.empty()) {
        logf("debug_reset: OSSleepThread's first instruction 0x%08x cannot be moved\n", displaced);
        return;
    }
    std::memcpy(reinterpret_cast<void*>(kRestartTriggerStub), stub.data(), stub.size() * 4);
    DCFlushRange(reinterpret_cast<void*>(kRestartTriggerStub), kRestartTriggerBytes);
    ICInvalidateRange(reinterpret_cast<void*>(kRestartTriggerStub), kRestartTriggerBytes);
    const std::uint32_t branch = encode_b(sleep_thread, kRestartTriggerStub);
    patch_word(sleep_thread, branch);
    logf("debug_reset: the game restarts itself (OSRestart 0x%08x) %u s after its main thread first sleeps "
         "(OSSleepThread 0x%08x); the stub's words are at 0x%08x\n",
         os_restart, seconds, sleep_thread, kRestartTriggerStub + kRestartTriggerDataOffset);
}

// The menu leaves the sound chip at 48 kHz. A game's sound start-up (the
// SDK's AIInit) wants 32 kHz, and to change over it times the chip's sample
// counter against the clock until the result is in range. In netplay the clock
// takes one fixed step per read before the first update, so the result never
// is, and the game stays on a black screen. libogc makes the same change with
// the real clock; the game then finds the chip at 32 kHz and skips its own.
void set_sound_rate_for_netplay() {
    AUDIO_SetDSPSampleRate(AI_SAMPLERATE_32KHZ);
}

// private_mem2_floor for this launch, as its memory stands now.
std::uint32_t state_floor_at_mem2_top() {
    std::uint32_t plugin_lo = 0;
    std::uint32_t plugin_hi = 0;
    if (!plugin::ArenaRange(plugin_lo, plugin_hi)) plugin_hi = 0;
    const std::uint32_t loader_live_end = reinterpret_cast<std::uint32_t>(SYS_GetArena2Lo()) + 0x40000u;
    const std::uint32_t loader_arena_end = reinterpret_cast<std::uint32_t>(SYS_GetArena2Hi());
    const std::uint32_t floor = private_mem2_floor(read32(0x80003128), loader_arena_end, loader_live_end, plugin_hi);
    // The state goes into what was the loader's arena, below a loaded plugin
    // too: the loader's heap stops below it from here on, so a big patch that
    // needs more memory ends the launch with a message instead of overwriting
    // the state.
    if (floor < loader_arena_end) {
        SYS_SetArena2Hi(reinterpret_cast<void*>(floor));
        logf("Memory: this game's MEM2 ends where RiftWii's does, so RiftWii's heap now ends at 0x%08x\n",
             static_cast<unsigned>(floor));
    }
    return floor;
}

// The part of the boot that can run without the mounted SD card or log.
// Returns only on failure.
bool boot_after_unmount(const DiscProbe& probe, BootOptions& options, const SavegameOptions& savegame,
                        const DlcOptions& dlc, const RvzResidentOptions& rvz, WiinetSession& wiinet,
                        std::uint32_t required, FileDeviceOffReason file_device_off, std::string& error) {
    // Before state_floor_at_mem2_top lowers it: a pack may still write to the
    // memory between, except where the launch keeps something.
    const std::uint32_t first_arena2_end = reinterpret_cast<std::uint32_t>(SYS_GetArena2Hi());
    bool force_ios_fields = options.preserve_current_ios;
    if (!options.preserve_current_ios) ProgressStage("Starting the game's IOS", 62);
    if (options.preserve_current_ios) {
        logf("Keeping IOS%d for the launch; reporting IOS%u to the game\n", IOS_GetVersion(), required);
    } else switch (reload_ios(static_cast<int>(required), error)) {
    case ReloadResult::Ok:
        logf("IOS%u loaded\n", required);
        break;
    case ReloadResult::AlreadyRunning:
        logf("IOS%u already running\n", required);
        break;
    case ReloadResult::NotInstalled:
        if (!options.allow_ios_fallback) return false;
        logf("Warning: %s; launching under IOS%d and reporting IOS%u to the game\n", error.c_str(),
             IOS_GetVersion(), required);
        force_ios_fields = true;
        break;
    case ReloadResult::Failed:
        return false;
    case ReloadResult::Terminal:
        return false;
    }

    if (!di::open(error)) return false;
    std::uint8_t disc_id[32];
    if (!di::read_disc_id(disc_id, error)) return false;
    publish_disc_id(disc_id);
    if (std::memcmp(disc_id, probe.disc_id, 6) != 0) {
        error = "the disc changed during the IOS reload";
        return false;
    }
    // A reloaded IOS lost the probe's setting. An unchanged IOS keeps it
    // without another request while ES still has the probed title.
    prepare_d2x_return_to(disc_d2x_return_title());
    Tmd tmd;
    std::int32_t es_result = 0;
    if (!open_game_partition(probe.partition, tmd, es_result, error)) return false;
    logf("Partition open again (ES result %d)\n", es_result);
    ProgressStage("Loading the game", 70);

    // The partition's layout again, from the reloaded IOS's drive: the
    // apploader header, the data header for the DOL, and the FST in case
    // it has to be rewritten.
    OpenedPartition layout;
    if (!read_partition_layout(layout, error)) return false;
    const ApploaderHeader& apploader = layout.apploader;
    // A game whose main.dol only starts another executable: that one is
    // loaded over the game after the apploader has run (with main.dol, as
    // on a disc: Madden NFL 08's apploader refuses a DOL past 0x80700000,
    // and the real one is bigger), and started instead, so RiftWii's hooks
    // and the RVZ runtime go into the code that runs. A pack's own main.dol
    // wins.
    std::uint64_t start_file_offset = 0;
    DolHeader start_dol;
    if (const std::uint32_t index = game_start_file(probe.header.game_id);
        index != 0 && options.main_dol.empty() && !debug_off("startfile")) {
        const FstEntry* e = index < layout.fst.count() ? &layout.fst.entries()[index] : nullptr;
        std::string name = e ? e->name : std::string();
        for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::uint8_t dol_header[kDolHeaderBytes];
        DolHeader& dol = start_dol;
        std::string why;
        if (!e || e->is_directory || name.size() < 4 || name.compare(name.size() - 4, 4, ".dol") != 0) {
            logf("Start file: FST entry %u is not a DOL here; main.dol starts\n", static_cast<unsigned>(index));
        } else if (!di::PartitionSource().read(e->offset, dol_header, sizeof(dol_header)) ||
                   !parse_dol_header(dol_header, sizeof(dol_header), dol, why)) {
            logf("Start file: %s (FST entry %u) has no readable DOL header%s%s; main.dol starts\n", e->name.c_str(),
                 static_cast<unsigned>(index), why.empty() ? "" : ": ", why.c_str());
        } else {
            logf("Start file: %s (FST entry %u, 0x%llx, %u bytes) started after the apploader, entry 0x%08x\n",
                 e->name.c_str(), static_cast<unsigned>(index), static_cast<unsigned long long>(e->offset),
                 static_cast<unsigned>(e->size), dol.entry);
            start_file_offset = e->offset;
        }
    }

    // E5: files with new sizes move into the virtual window. The FST the
    // apploader loads is patched from an override while it goes by, and
    // the same bytes are served from memory should the game read the FST
    // again. The pack's redirect entries serve the relocated files.
    // E6: created files add entries, so the table is rebuilt and grows in
    // place; the partition data header the apploader reads first (its FST
    // size field) is overridden the same way.
    // Moved, not copied: boot_game's options are this launch's own.
    const bool file_replacements = !options.replacements.empty();
    PayloadPieces pieces;
    pieces.mem = std::move(options.replacements);
    pieces.entries = std::move(options.table_entries);
    struct LoadOverride {
        std::uint64_t offset = 0;  // in the partition data
        std::vector<std::uint8_t> bytes;
        const char* what = "";
        // A pack's main.dol is served from the options' own copy, not a
        // fifth one (RiiMajor's is 5.9 MB): `length` bytes, zeros past it.
        const std::vector<std::uint8_t>* borrowed = nullptr;
        std::uint64_t length = 0;
        std::uint64_t size() const { return borrowed ? length : bytes.size(); }
        void copy(std::uint8_t* to, std::uint64_t from, std::size_t n) const {
            if (!borrowed) {
                std::memcpy(to, bytes.data() + from, n);
                return;
            }
            const std::uint64_t have = from < borrowed->size() ? borrowed->size() - from : 0;
            const std::size_t real = static_cast<std::size_t>(std::min<std::uint64_t>(n, have));
            if (real) std::memcpy(to, borrowed->data() + from, real);
            if (real < n) std::memset(to + real, 0, n - real);
        }
    };
    std::vector<LoadOverride> overrides;
    // The data header the apploader reads: the FST's size and the DOL's
    // offset may change below.
    PartitionDataHeader header = layout.data_header;
    bool header_changed = false;
    // CTGP-R's packages add and replace files in the game's table: their
    // offsets are the virtual handles of CTGP's open-file records, which its
    // own code in the game serves (no runtime).
    const bool ctgp_files = options.ctgpr && !options.ctgpr->files.empty();
    const bool runtime_relocates = !options.relocations.empty();
    const bool relocates = runtime_relocates || ctgp_files;
    if (relocates) {
        if (runtime_relocates && !options.install_resident) {
            error = "relocated files need the resident runtime";
            return false;
        }
        Fst fst = layout.fst;
        std::uint64_t window_cursor = kVirtualWindowStart;
        // Created files first, all in one rebuild of the table (a pack can
        // create thousands); the other relocations then find them too.
        std::vector<FstNewFile> new_files;
        for (const FstRelocation& r : options.relocations) {
            if (!r.create) continue;
            FstNewFile f;
            f.path = r.disc_path;
            f.offset = r.offset;
            f.size = r.size;
            new_files.push_back(std::move(f));
        }
        const unsigned created = static_cast<unsigned>(new_files.size());
        if (created != 0) {
            std::vector<std::uint32_t> indices;
            if (!fst.create_files(new_files, indices, error)) return false;
        }
        if (ctgp_files) {
            const std::uint32_t before = fst.count();
            if (!ctgp_merge_files(fst, options.ctgpr->files, error)) return false;
            logf("CTGP-R: %u package files in the game's table (%u -> %u entries)\n",
                 static_cast<unsigned>(options.ctgpr->files.size()), before, fst.count());
        }
        for (const FstRelocation& r : options.relocations) {
            if (!r.create) {
                std::uint32_t index = fst.find(r.disc_path, false);
                if (index == Fst::npos) index = fst.find(r.disc_path, true);
                if (index == Fst::npos || fst.entries()[index].is_directory) {
                    error = "relocation of '" + r.disc_path + "': not a disc file";
                    return false;
                }
                if (!fst.set_file_extent(index, r.offset, r.size, error)) return false;
            }
            const std::uint64_t end = r.offset + ((static_cast<std::uint64_t>(r.size) + 31) & ~std::uint64_t(31));
            if (end > window_cursor) window_cursor = end;
        }
        if (window_cursor < kVirtualWindowStart || (window_cursor & 31) != 0) {
            error = "virtual window cursor is not in the window";
            return false;
        }
        LoadOverride fst_override;
        fst_override.offset = layout.data_header.fst_offset;
        fst_override.what = "FST";
        if (created == 0 && !ctgp_files) {
            fst_override.bytes = layout.fst_bytes;
            if (!fst.patch_image(fst_override.bytes, error)) return false;
        } else {
            // The table is rebuilt, padded to 32 bytes like the disc's. It
            // stays at its offset when the bytes after the original table
            // are free (not the DOL, not a file the game still reads
            // there); on an image packed tight (a file right after the
            // table) it moves to the virtual window, past the disc's end,
            // with the data header pointing there.
            if (!fst.serialize(fst_override.bytes, error)) return false;
            fst_override.bytes.resize((fst_override.bytes.size() + 31) & ~std::size_t(31), 0);
            const std::uint64_t fst_start = layout.data_header.fst_offset;
            const std::uint64_t fst_end = fst_start + fst_override.bytes.size();
            std::uint8_t dol_header[kDolHeaderBytes];
            DolHeader dol;
            di::PartitionSource partition_data;
            if (!partition_data.read(layout.data_header.dol_offset, dol_header, sizeof(dol_header)) ||
                !parse_dol_header(dol_header, sizeof(dol_header), dol, error)) {
                error = "cannot read the DOL header: " + error;
                return false;
            }
            // A replaced DOL is placed after this, clear of the FST.
            std::string in_the_way;
            if (options.main_dol.empty() && layout.data_header.dol_offset < fst_end &&
                layout.data_header.dol_offset + dol.image_size() > fst_start) {
                in_the_way = "the DOL";
            }
            for (std::uint32_t i = 0; in_the_way.empty() && i < fst.count(); ++i) {
                const FstEntry& e = fst.entries()[i];
                if (e.is_directory || e.size == 0 || e.offset >= kVirtualWindowStart) continue;
                if (e.offset < fst_end && e.offset + e.size > fst_start) {
                    fst.path_of(i, in_the_way);
                    in_the_way = "'" + in_the_way + "'";
                }
            }
            if (!in_the_way.empty()) {
                const std::uint64_t moved = (window_cursor + 0x7FFF) & ~std::uint64_t(0x7FFF);
                if (((moved + fst_override.bytes.size()) >> 2) > 0xFFFFFFFFull) {
                    error = "the grown FST would overlap " + in_the_way + " and the virtual window is full";
                    return false;
                }
                fst_override.offset = moved;
                header.fst_offset = moved;
                window_cursor = moved + fst_override.bytes.size();
                logf("FST: the grown table would overlap %s; moved to 0x%llx\n", in_the_way.c_str(),
                     static_cast<unsigned long long>(moved));
            }
            header.fst_size = fst_override.bytes.size();
            if (header.fst_max_size < header.fst_size) header.fst_max_size = header.fst_size;
            header_changed = true;
            logf("FST: %u file(s) created, %u -> %u bytes (max %llu -> %llu)\n", created,
                 static_cast<unsigned>(layout.fst_bytes.size()), static_cast<unsigned>(fst_override.bytes.size()),
                 static_cast<unsigned long long>(layout.data_header.fst_max_size),
                 static_cast<unsigned long long>(header.fst_max_size));
        }
        overrides.push_back(std::move(fst_override));
        if (wiinet.active) layout.fst = std::move(fst);
        logf("Virtual window: %u file(s) at 0x%llx-0x%llx, FST rewritten\n",
             static_cast<unsigned>(options.relocations.size()),
             static_cast<unsigned long long>(kVirtualWindowStart), static_cast<unsigned long long>(window_cursor));
    }
    // A replaced executable is read only by the apploader, from memory: in
    // the disc DOL's place when it ends before the FST, otherwise right
    // after the FST with the data header pointing there. The game never
    // reads its DOL again, so the runtime does not serve it.
    std::size_t dol_override = SIZE_MAX;
    if (!options.main_dol.empty()) {
        // Padded 32 bytes past its 32-byte-rounded end: an apploader rounds a
        // section's length up to 32 bytes, so a last section ending at the
        // file's end is read up to 31 bytes past it. Those bytes came from
        // the disc, where after the FST a WBFS image may keep nothing: d2x
        // never answered (an older CT-code DOL, stuck at 93%).
        const std::uint64_t size = ((options.main_dol.size() + 31) & ~std::uint64_t(31)) + 32;
        const std::uint64_t fst_start = header.fst_offset;
        const std::uint64_t fst_end = fst_start + ((header.fst_size + 31) & ~std::uint64_t(31));
        const bool in_place = header.dol_offset + size <= fst_start || header.dol_offset >= fst_end;
        if (!in_place) {
            header.dol_offset = (fst_end + 0x7FFF) & ~std::uint64_t(0x7FFF);
            header_changed = true;
        }
        LoadOverride dol;
        dol.offset = header.dol_offset;
        dol.borrowed = &options.main_dol;
        dol.length = size;
        dol.what = "main.dol";
        logf("main.dol: the pack's executable (%u bytes) is loaded %s 0x%llx\n",
             static_cast<unsigned>(options.main_dol.size()), in_place ? "in place at" : "after the FST, at",
             static_cast<unsigned long long>(header.dol_offset));
        dol_override = overrides.size();
        overrides.push_back(std::move(dol));
    }
    if (header_changed) {
        LoadOverride fields;
        fields.offset = kPartitionDataFieldsOffset;
        fields.bytes.resize(kPartitionDataFieldsBytes);
        fields.what = "data header";
        if (!encode_partition_data_fields(header, fields.bytes.data(), error)) return false;
        overrides.push_back(std::move(fields));
    }
    if (runtime_relocates) {
        // Should the game read its FST or data header again, the runtime
        // serves the same bytes.
        for (std::size_t i = 0; i < overrides.size(); ++i) {
            if (i == dol_override) continue;
            MemReplacement copy;
            copy.virtual_offset = overrides[i].offset;
            copy.bytes = overrides[i].bytes;
            pieces.mem.push_back(std::move(copy));
        }
    }

    // A code build that keeps the game from clearing its own memory at
    // start (Project+'s poke over the clearing call, so its code list
    // survives) would leave the game whatever this memory held: clear it
    // as a fresh console would have it, before the game goes in.
    if (!g_extras.pokes.empty()) {
        std::memset(reinterpret_cast<void*>(kGameStart), 0, kLoaderStart - kGameStart);
        DCFlushRange(reinterpret_cast<void*>(kGameStart), kLoaderStart - kGameStart);
        logf("Code builds: game memory 0x%08x-0x%08x cleared\n", static_cast<unsigned>(kGameStart),
             static_cast<unsigned>(kLoaderStart));
    }
    // Put back if the launch fails: the Homebrew Channel's way back.
    StarterLeftovers starter_leftovers;
    mem::LogUsage("before loading the game");  // the headroom a big pack leaves
    // The memory sizes the System Menu leaves for the apploader, which
    // places the FST and bi2 below them. Super Mario Galaxy 2's (2009/12/11)
    // reads them, and after RiftWii had restarted itself into a cIOS they
    // were 0: its bi2 load went to 0x7ffd2240, 24 MiB below RAM.
    const std::uint32_t apploader_mem1_size = load32(0x80000028);
    const std::uint32_t apploader_simulated_size = load32(0x800000F0);
    if (apploader_mem1_size != 0x01800000 || apploader_simulated_size != 0x01800000)
        logf("Memory sizes for the apploader were 0x%08x and 0x%08x; set to 24 MiB as the System Menu leaves "
             "them\n",
             apploader_mem1_size, apploader_simulated_size);
    store32(0x80000028, 0x01800000);  // MEM1 size
    store32(0x800000F0, 0x01800000);  // simulated memory size
    di::PartitionSource data;
    const std::uint64_t app_bytes = apploader.total_size();
    std::uint8_t* app = reinterpret_cast<std::uint8_t*>(kApploaderLoadAddress);
    if (!data.read(apploader.code_offset, app, static_cast<std::size_t>(app_bytes))) {
        error = "cannot read the apploader";
        return false;
    }
    DCFlushRange(app, static_cast<u32>((app_bytes + 31) & ~std::uint64_t(31)));
    ICInvalidateRange(app, static_cast<u32>((app_bytes + 31) & ~std::uint64_t(31)));
    logf("Apploader %s at 0x%08x, entry 0x%08x\n", apploader.date.c_str(), kApploaderLoadAddress, apploader.entry);

    ApploaderInit init = nullptr;
    ApploaderMain main = nullptr;
    ApploaderClose close = nullptr;
    reinterpret_cast<ApploaderEntry>(apploader.entry)(&init, &main, &close);
    if (!init || !main || !close) {
        error = "the apploader returned no functions";
        return false;
    }
    init(apploader_report);
    std::vector<MemoryRegion> loaded;  // what the apploader filled, in load order
    // For the progress bar: the DOL (up to the FST, when it follows) and
    // the FST are most of what the apploader reads.
    const std::uint64_t dol_span = layout.data_header.fst_offset > layout.data_header.dol_offset &&
                                           layout.data_header.fst_offset - layout.data_header.dol_offset < 0x1800000
                                       ? layout.data_header.fst_offset - layout.data_header.dol_offset
                                       : 0x600000;
    const std::uint64_t expected = dol_span + layout.data_header.fst_size;
    std::uint64_t loaded_bytes = 0;
    // A pack's game is served from memory, three lines a load: on the card
    // together, except before a disc read (where d2x once never returned).
    for (LogBatch batch;;) {
        void* destination = nullptr;
        int length = 0;
        int word_offset = 0;
        if (main(&destination, &length, &word_offset) == 0) break;
        const std::uint32_t dest = reinterpret_cast<std::uint32_t>(destination);
        logf("  load 0x%08x <- %d bytes from word 0x%08x\n", dest, length, word_offset);
        if (length == 0) continue;  // some apploaders emit empty steps (Dolphin skips them too)
        if (length > 0) loaded_bytes += static_cast<std::uint32_t>(length);
        ProgressWithin(loaded_bytes, expected, 70, 97);
        // The word offset is unsigned: the virtual window starts at word 0x80000000.
        if (length < 0 || !in_ram(dest, static_cast<std::uint32_t>(length))) {
            error = "the apploader asked for a load outside RAM";
            return false;
        }
        const std::uint32_t len = static_cast<std::uint32_t>(length);
        const std::uint32_t woff = static_cast<std::uint32_t>(word_offset);
        if (overlaps_loader(dest, len)) {
            char where[96];
            std::snprintf(where, sizeof(where), "0x%08x-0x%08x overlaps the loader at 0x%08x-0x%08x", dest,
                          dest + len, kLoaderStart, reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi()));
            error = std::string("the game's DOL section ") + where + "; relocating the loader is not implemented";
            return false;
        }
        // Only the parts of the load no override covers are read from the
        // disc. A grown FST runs past the original table into space the
        // game never uses, which a WBFS image leaves out: d2x never
        // returned from that read on hardware.
        const std::uint64_t load_start = std::uint64_t(woff) << 2;
        const std::uint64_t load_end = load_start + len;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> covered;
        for (const LoadOverride& o : overrides) {
            const std::uint64_t from = std::max(load_start, o.offset);
            const std::uint64_t to = std::min(load_end, o.offset + o.size());
            if (from < to) covered.emplace_back(from, to);
        }
        std::sort(covered.begin(), covered.end());
        bool read_any = false;
        const auto read_disc = [&](std::uint64_t from, std::uint64_t to) {
            if (from >= to) return true;
            read_any = true;
            LogSync();
            std::uint8_t* at = static_cast<std::uint8_t*>(destination) + (from - load_start);
            const std::uint32_t n = static_cast<std::uint32_t>(to - from);
            if (aligned32(at) && (n & 31) == 0 && (from & 3) == 0) {
                return di::read(at, n, static_cast<std::uint32_t>(from >> 2), error);
            }
            if (!data.read(from, at, n)) {
                error = "unaligned apploader read failed";
                return false;
            }
            return true;
        };
        std::uint64_t cursor = load_start;
        for (const auto& c : covered) {
            if (!read_disc(cursor, c.first)) return false;
            cursor = std::max(cursor, c.second);
        }
        if (!read_disc(cursor, load_end)) return false;
        if (!read_any) {
            logf("  (served from memory, nothing read from the disc)\n");
        }
        for (const LoadOverride& o : overrides) {
            // Whatever part of an override this load covers comes from the
            // rewritten copy instead.
            const std::uint64_t o_end = o.offset + o.size();
            const std::uint64_t from = std::max(load_start, o.offset);
            const std::uint64_t to = std::min(load_end, o_end);
            if (from < to) {
                o.copy(static_cast<std::uint8_t*>(destination) + (from - load_start), from - o.offset,
                       static_cast<std::size_t>(to - from));
                logf("  %s bytes 0x%llx-0x%llx replaced with the rewritten copy\n", o.what,
                     static_cast<unsigned long long>(from - o.offset), static_cast<unsigned long long>(to - o.offset));
            }
        }
        DCFlushRange(destination, len);
        ICInvalidateRange(destination, len);
        // The game's own image, for search and ocarina patches: the DOL
        // sections, not the FST nor the apploader's buffers above the
        // arena.
        if ((std::uint64_t(woff) << 2) != header.fst_offset &&
            dest < reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi())) {
            loaded.push_back(MemoryRegion{dest, len});
        }
    }
    void (*game_entry)(void) = close();
    if (!game_entry) {
        error = "the apploader returned no entry point";
        return false;
    }
    logf("Game entry 0x%08x\n", reinterpret_cast<std::uint32_t>(game_entry));
    // Parts of the start file over this loader's own memory: written by
    // wii/launch/startfile_stub.S at the very end, after the loader's last work.
    struct LatePiece {
        std::uint32_t address = 0;
        std::vector<std::uint8_t> bytes;  // empty: `zeros` zero bytes
        std::uint32_t zeros = 0;
    };
    std::vector<LatePiece> late;
    if (start_file_offset != 0) {
        // The start file's sections over what main.dol put there; the
        // patches and hooks below go into these.
        const std::uint32_t loader_end = reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi());
        for (const DolSection& sec : start_dol.sections) {
            if (sec.used() && !in_ram(sec.address, sec.size)) {
                char where[96];
                std::snprintf(where, sizeof(where), "0x%08x-0x%08x", sec.address, sec.address + sec.size);
                error = std::string("the start file's section ") + where + " is not in RAM";
                return false;
            }
        }
        if (start_dol.bss_size != 0 && !in_ram(start_dol.bss_address, start_dol.bss_size)) {
            error = "the start file's BSS is not in RAM";
            return false;
        }
        // Its BSS first (data sections inside it keep their bytes); the
        // part over the loader is zeroed at the end.
        if (start_dol.bss_size != 0) {
            const std::uint32_t lo = start_dol.bss_address, hi = lo + start_dol.bss_size;
            const std::uint32_t mid_lo = std::max(lo, kLoaderStart), mid_hi = std::min(hi, loader_end);
            if (mid_lo < mid_hi) {
                if (lo < mid_lo) std::memset(reinterpret_cast<void*>(lo), 0, mid_lo - lo);
                if (mid_hi < hi) std::memset(reinterpret_cast<void*>(mid_hi), 0, hi - mid_hi);
                LatePiece zeros;
                zeros.address = mid_lo;
                zeros.zeros = mid_hi - mid_lo;
                late.push_back(std::move(zeros));
            } else {
                std::memset(reinterpret_cast<void*>(lo), 0, hi - lo);
            }
            DCFlushRange(reinterpret_cast<void*>(lo), hi - lo);
        }
        loaded.clear();
        for (const DolSection& sec : start_dol.sections) {
            if (!sec.used()) continue;
            if (overlaps_loader(sec.address, sec.size)) {
                // Read now, written last: no patch or hook goes into it.
                LatePiece piece;
                piece.address = sec.address;
                if (!try_resize(piece.bytes, sec.size)) {
                    error = "no memory for the start file's section over the loader";
                    return false;
                }
                if (!data.read(start_file_offset + sec.offset, piece.bytes.data(), sec.size)) {
                    error = "cannot read the start file's section over the loader";
                    return false;
                }
                logf("  start file: 0x%08x <- %u bytes from 0x%llx, at the very end (over this loader)\n", sec.address,
                     static_cast<unsigned>(sec.size), static_cast<unsigned long long>(start_file_offset + sec.offset));
                late.push_back(std::move(piece));
                continue;
            }
            std::uint8_t* at = reinterpret_cast<std::uint8_t*>(sec.address);
            if (!data.read(start_file_offset + sec.offset, at, sec.size)) {
                char where[32];
                std::snprintf(where, sizeof(where), "0x%08x", sec.address);
                error = std::string("cannot read the start file's section at ") + where;
                return false;
            }
            DCFlushRange(at, sec.size);
            ICInvalidateRange(at, sec.size);
            loaded.push_back(MemoryRegion{sec.address, sec.size});
            logf("  start file: 0x%08x <- %u bytes from 0x%llx\n", sec.address, static_cast<unsigned>(sec.size),
                 static_cast<unsigned long long>(start_file_offset + sec.offset));
        }
        game_entry = reinterpret_cast<void (*)(void)>(start_dol.entry);
        logf("Game entry 0x%08x (the start file's)\n", start_dol.entry);
        if (!late.empty() && start_dol.entry >= kLoaderStart && start_dol.entry < loader_end) {
            // The entry's own code would be among the late pieces: still
            // fine, the stub jumps there after writing them.
            logf("Start file: its entry is in a part written at the very end\n");
        }
    }
    // The apploader set the arena, FST and BI2 fields (0x34-0x3C, 0xF4)
    // through the cache; the runtime and the hooks read them uncached
    // (read32), which saw what was there before the apploader (0x34 at the
    // top of MEM1, so a hook went over the FST): to memory with them first.
    DCFlushRange(reinterpret_cast<void*>(kMem1Start), 0x100);
    logf("Apploader: arena top 0x%08x, FST 0x%08x (%u bytes), BI2 0x%08x\n", load32(0x80000034),
         load32(0x80000038), load32(0x8000003C), load32(0x800000F4));
    // MEM2 as the running IOS left it for the game, before any blob takes
    // some. A Wii U's IOSes are their own builds (IOS36 v3864, a Wii's is
    // v3608), and Dolphin only knows a Wii's: under IOS36 the arena ends at
    // 0x935e0000. REX starts with 256 KiB less in Dolphin but not with 1 MiB
    // less, and went black on a tester's Wii U (2610-412).
    logf("Memory for the game: MEM2 arena 0x%08x-0x%08x, MEM2 end 0x%08x, IPC buffer 0x%08x-0x%08x (IOS%d)\n",
         read32(0x80003124), read32(0x80003128), read32(0x80003120), read32(0x80003130), read32(0x80003134),
         IOS_GetVersion());


    // The DOL header for the runtime's search, read now: an RVZ game's
    // partition reads go through the SD card, which is handed on below.
    std::uint8_t dol_bytes[kDolHeaderBytes];
    // USB Loader GX's exclude_game list: games that check their own code
    // (MetaFortress). RiftWii's hooks and code patches stay out of them.
    const bool gx_protected = !gx_patch_allowed(probe.header.game_id, GamePatchKind::RuntimeHooks);
    // A code build that moved its code list (Project+, PMEX Remix) sizes
    // its heaps to all of MEM1 and finds its MEM2 data at fixed
    // addresses: RiftWii's blobs below the MEM1 arena's top were
    // overwritten, and their state at the bottom of the MEM2 arena moved
    // Brawl's MEM2 heap, so PMEX Remix's files from the SD card failed on a
    // console and its fallback crashed. Such a build gets none of them (no
    // crash recorder, GameCube adapter or screenshots), as under USB
    // Loader GX.
    const bool code_build = launch_is_code_build();
    // Picked at Start: a code build started as its own SD loader would
    // start it, with its codes, gameconfig.txt's words and the GameCube
    // adapter when one is plugged in, and none of RiftWii's other extras
    // (Return to RiftWii, video and game-page preferences, game fixes, WFC).
    // Mods differ: Project+ runs with them, REX went to a black screen on a
    // tester's Wii U (2610-412). The crash recorder goes by the build's own
    // crash logs switch instead, with extras or without (#496).
    const bool plain_code_build = code_build && g_extras.code_build_plain;
    if (mem::TestWiiMem2Top()) {
        // Test builds: MEM2's top as a Wii's IOS leaves it (the MEM2 end,
        // the arena's end and IOS's IPC buffer), before the blobs at the
        // top are planned. Dolphin's IOS ends 2 MiB higher, and lowering
        // only the arena's end left a layout no Wii has: Project+ went to a
        // black screen in it, while it runs on a Wii.
        store32(0x80003120, 0x93400000);
        if (load32(0x80003128) > 0x933E0000) store32(0x80003128, 0x933E0000);
        store32(0x80003130, 0x933E0000);
        store32(0x80003134, 0x93400000);
        DCFlushRange(reinterpret_cast<void*>(0x80003120), 32);
        logf("Memory: TEST BUILD: MEM2's top as on a Wii (arena end 0x%08x)\n", load32(0x80003128));
    }
    if (code_build)
        logf("Code build: started %s RiftWii's extras, crash logs %s\n", plain_code_build ? "without" : "with",
             g_extras.code_build_crash_logs ? "on" : "off");
    // Resident Evil 4 clears MEM1 up to its FST at its title screen: the
    // blobs there were wiped and the screenshot hook then wrote through a
    // null state (the crash at Start Game on a console; in Dolphin too).
    const bool clears_mem1_top = game_clears_mem1_top(probe.header.game_id);
    // A code build's Pro Controller translator is planned with the other
    // extras, after boot.log ends when a virtual SD card is on the SD card
    // (Super Smash Bros. REX in #710): whether it was wanted is said now,
    // while the log is open, and where it went with the extras (or on
    // screen).
    if (wants_translator_alone(code_build, clears_mem1_top)) {
        std::string why;
        if (pro_translator_alone_wanted(ReadPadPairings().pro.size(), why))
            logf("Pro Controller translation: wanted (%s); where it goes is planned with the extras below (on screen "
                 "if this log ends first)\n",
                 why.c_str());
    }
    // Twilight Princess keeps MEM2's bottom for itself whatever the arena
    // says: its working data goes to MEM2's top instead. MEM1 stays usable
    // for code, the controller stand-in and the return stub.
    const bool keeps_mem2_bottom = game_keeps_mem2_bottom(probe.header.game_id);
    const bool mem2_top_only = clears_mem1_top || keeps_mem2_bottom;
    const char* const whole_mem1_why = whole_mem1_reason(code_build, clears_mem1_top);
    bool gc_adapter = g_extras.gc_adapter != GcAdapterMode::Off && !gx_protected;
    // Where the pad code goes (riftwii/padplace.hpp). Ordinarily MEM2, its
    // jumps at the MEM1 arena's top. A code build gets it at MEM2's top,
    // reached through veneers in low memory (a Wii U has no GameCube ports,
    // so Project+ there has no other way to use GameCube controllers). So
    // does a game that clears MEM1's top, as its runtime does: Resident Evil
    // 4 wipes MEM1 up to its FST at New Game and leaves the MEM2 arena's top
    // and the low-memory veneers alone; so does Ghostbusters, its MEM2
    // set-ups rewritten for code (#669, #734). Not one that runs no code from MEM2
    // (none listed now): there it stays off, and in any other such game it
    // stays below the MEM1 arena's top, as before the move.
    PadPlaceInput place_input;
    place_input.code_build = code_build;
    place_input.clears_mem1_top = clears_mem1_top;
    place_input.keeps_mem2_bottom = keeps_mem2_bottom;
    place_input.runs_no_mem2_code = game_runs_no_mem2_code(probe.header.game_id);
    place_input.mem1_asked = debug_off("padmem2");
    const PadPlace pad_place = choose_pad_place(place_input);
    if (gc_adapter && pad_place == PadPlace::Off) {
        logf("GameCube adapter: off: %s (the Wii's own GameCube ports still work)\n", whole_mem1_why);
        gc_adapter = false;
    } else if (gc_adapter && keeps_mem2_bottom && !code_build && !clears_mem1_top) {
        logf("GameCube adapter: code in MEM1, state at MEM2's top: the game keeps MEM2's bottom for itself\n");
    } else if (gc_adapter && clears_mem1_top) {
        logf("GameCube adapter: at MEM2's top, reached through veneers in low memory: %s\n", whole_mem1_why);
    } else if (gc_adapter && pad_place == PadPlace::Mem1) {
        logf("GameCube adapter: its code below the MEM1 arena's top, as before: %s\n",
             place_input.mem1_asked ? "debug_off = padmem2" : "the game runs no code from MEM2");
    }
    if (gc_adapter && g_extras.gc_adapter != GcAdapterMode::Demo && (rvz.usb_fd >= 0 || pieces.needs_usb())) {
        // The runtime reads the USB drive through d2x while the game runs.
        // On (not Automatic) tries anyway: an experiment the player chose.
        const bool forced = g_extras.gc_adapter_forced;
        logf("GameCube adapter: %s: %s the USB drive, which the adapter broke on a Wii\n",
             forced ? "on anyway (the setting is On)" : "off", rvz.usb_fd >= 0 ? "the RVZ is read from" : "packs are read from");
        gc_adapter = forced;
    }
    DolHeader dol;
    {
        if (!options.main_dol.empty()) {
            std::memcpy(dol_bytes, options.main_dol.data(), sizeof(dol_bytes));  // the executable that ran
        } else if (!data.read(start_file_offset != 0 ? start_file_offset : layout.data_header.dol_offset, dol_bytes,
                              sizeof(dol_bytes))) {
            error = "cannot read the DOL header";
            return false;
        }
        if (!parse_dol_header(dol_bytes, sizeof(dol_bytes), dol, error)) return false;
    }
    // The adapter's PAD search while boot.log is open; the rest of its
    // setup comes after the runtime's, when the log has ended.
    GameExtras extras;
    const bool runs_no_mem2_code = game_runs_no_mem2_code(probe.header.game_id);
    const bool pad_slim = code_build;
    const bool pad_code_fits = !pad_slim && !(clears_mem1_top && runs_no_mem2_code);
    // Wii netplay shares Wii Remotes (with what is plugged into them), read
    // through the hooks already in the game. So a controller that plays as
    // one is shared like a real one: the stand-in feeds the read, and no
    // more. On its own it also told the game that a controller connected,
    // on the one console that has it (a Wii U has no GameCube ports), and
    // the two games split from the first screen (tester, NSMBW, 18 Dec: the
    // Wii's game stopped at the wrist strap screen). A controller that stays
    // a GameCube controller reaches one console's game only: off.
    const bool wii_netplay = wiinet.active;
    const bool shared_pads = wii_netplay && g_extras.gc_standin && !g_extras.gc_standin_gamecube && pad_code_fits;
    const bool pads_allowed = !wii_netplay || shared_pads;
    if (!pads_allowed && (gc_adapter || g_extras.gc_standin || g_native_home))
        logf("GameCube adapter: off: RiftPlay shares Wii Remotes only, and no controller plays as one here "
             "(the game's Controllers act as setting)\n");
    gc_adapter = prepare_gc_pads(dol, gc_adapter && pads_allowed, gx_protected,
                                 g_extras.gc_standin && pad_code_fits && pads_allowed,
                                 g_native_home && pad_code_fits && !wii_netplay, options.memory_patches, loaded,
                                 !options.main_dol.empty(), extras.pad);
    // Its code from the pads plugin while the card is still RiftWii's.
    // Refused before the adapter's handle was taken (pads_plugin_usable): the
    // launch stops here, the adapter left for the failure screen.
    if (pads_plugin_stopped_launch()) {
        error = pads_plugin_refusal();
        return false;
    }
    // A code build's codes, for the pad code's place to stay clear of where
    // they write (plan_pad_hook): as install_cheats will leave them, its
    // slot B codes switched off on a Wii U and gameconfig.txt's pokes in
    // (one can switch a code off). A pokeifequal into the list can't be
    // judged yet, nor a list the slot B check can't read (install_cheats
    // then leaves the codes out): then none of this, and the check after
    // the codes' run stays the only one, as before. The list is copied only
    // when something changes it, and that copy (up to kMaxGctBytes) is
    // checked: without room, the check after the codes' run is the only one
    // too. Unchanged, the list itself is read: install_cheats, the only one
    // that changes it, runs after the plan.
    static std::vector<std::uint8_t> poked_list;
    std::vector<std::uint8_t>().swap(poked_list);
    if (code_build) {
        const std::vector<std::uint8_t>& gct = g_extras.cheat_gct;
        const bool slot_b = slot_b_codes_switched_off();
        bool lands = false;
        bool known = poke_code_list(nullptr, gct.size(), g_extras.code_list_start, g_extras.pokes, kPokeLimits, &lands);
        if (known && !slot_b && !lands) {
            extras.pad.code_list = gct.data();
            extras.pad.code_list_bytes = gct.size();
        } else if (known && !try_assign_range(poked_list, gct.begin(), gct.end())) {
            logf("GameCube adapter: no room for a copy of the code list (%u bytes), so where its codes write is "
                 "checked only after their first run\n",
                 static_cast<unsigned>(gct.size()));
        } else if (known) {
            if (slot_b) {
                SlotBScan scan;
                switch_off_slot_b_codes(poked_list, &scan);
                known = scan.valid;
            }
            if (known) {
                poke_code_list(poked_list.data(), poked_list.size(), g_extras.code_list_start, g_extras.pokes,
                               kPokeLimits);
                extras.pad.code_list = poked_list.data();
                extras.pad.code_list_bytes = poked_list.size();
            }
        }
        if (!known) {
            std::vector<std::uint8_t>().swap(poked_list);
            logf("GameCube adapter: the code list as it will be installed can't be told yet (a pokeifequal in "
                 "gameconfig.txt changes it, or the slot B check can't read it), so where its codes write is checked "
                 "only after their first run\n");
        }
    }
    if (gc_adapter && !fetch_pad_build(extras.pad, pad_slim, error)) return false;
    extras.pad.standin_shared = shared_pads;
    // The game lacks what the stand-in needs, a pack brings its own
    // controller code, or no USB controller can be used after all: then the
    // hook would only give this console's game presses the others never get.
    if (shared_pads && gc_adapter && !extras.pad.standin) {
        logf("GameCube adapter: off: no controller can play as a Wii Remote in this game (an earlier line says why), "
             "and RiftPlay shares only those\n");
        drop_pad_hook(extras.pad);
        gc_adapter = false;
    }
    if (gc_adapter && extras.pad.no_usb) close_adapter_session();  // the Wii's own ports only (prepare_gc_pads)
    if (!gc_adapter) release_pads_plugin();

    // The game's own Reset where no runtime takes it (#458): the adapter's
    // hook does, which needs the SD card for the request and Return to
    // RiftWii for the way to the channel.
    PadRestart pad_restart;
    bool pad_reset = false;
    if (!options.install_resident && g_restart_request.lba != 0) {
        if (!gc_adapter) {
            log_reset_lost(kResetLosesPads, "the adapter's hook is not in this game");
        } else if (g_vsd.enabled) {
            log_reset_lost(kResetLosesPads, "a virtual SD card holds the card");
        } else if (pad_place == PadPlace::Mem2Top && pad_slim) {
            // As in a code build: the pad code there takes only what was
            // plugged in at the start (plan_pad_hook leaves the Reset out).
            log_reset_lost(kResetLosesPads, whole_mem1_why);
        } else {
            const bool return_ok = !debug_off("returnto") && !code_build &&
                                   gx_patch_allowed(probe.header.game_id, GamePatchKind::ReturnTo) &&
                                   return_title() != 0 && return_title() == ChannelTitle();
            pad_reset = plan_pad_restart(dol, gx_protected, return_ok, pad_restart);
        }
    }

    // E4: the SD card again, with our own fd this time, left open and
    // selected for the runtime.
    sdio::Card card;
    // Until the resident runtime owns this open, selected card, all error
    // exits must deselect and close it before libfat is mounted again.
    bool card_handed_to_runtime = false;
    struct CardCleanup {
        sdio::Card& card;
        bool& handed_to_runtime;
        ~CardCleanup() {
            if (!handed_to_runtime) sdio::close_card(card);
        }
    } card_cleanup{card, card_handed_to_runtime};
    if (g_vsd.enabled && !g_vsd.on_usb && !options.install_resident) {
        release_card_and_log();
        if (!sdio::open_card(card, error)) {
            error = "the virtual SD card needs the SD card: " + error;
            return false;
        }
    }
    const bool card_required = pieces.needs_sd() || savegame.enabled || dlc.enabled || rvz.enabled;
    if (pieces.needs_usb() && !options.install_resident) {
        error = "files on the USB drive need the resident runtime";
        return false;
    }
    bool file_device = savegame.file_device && options.install_resident;
    // A game that clears MEM1's top and keeps MEM2 for data only (a 2009 or
    // later SDK: Ghostbusters) runs the runtime's code from MEM2's top only
    // with its set-ups rewritten. The launch does that itself before the
    // game starts (install_mem2_extra_code, the extras' own rewrite), not
    // only when the pad code goes there too: with the adapter and the
    // stand-in off nothing else would (CodeRabbit on fork #36). Where they can't be rewritten (a pack's
    // patch on one, a shape RiftWii doesn't know, or patches that can't all
    // be followed), the runtime stays below the FST as before. That is
    // stricter than the pad code and the extras, which check the set-ups
    // again at install and may still rewrite them: the runtime can't move
    // once placed, so it doesn't count on that.
    Mem2CodeScan runtime_mem2;
    bool runtime_mem2_refused = false;
    if (options.install_resident && clears_mem1_top && !code_build &&
        !game_runs_no_mem2_code(probe.header.game_id)) {
        Mem2CodePlan mem2 = plan_mem2_code(dol, options.memory_patches, loaded, true);
        const RuntimeMem2 place = runtime_mem2_place(mem2.scan, mem2.reason[0] != '\0');
        if (place == RuntimeMem2::TopRewrite) {
            logf("Runtime: the game keeps MEM2 for data only (a 2009 or later SDK); its %u MEM2 mapping(s) will be "
                 "for code too, for the runtime at MEM2's top\n",
                 static_cast<unsigned>(mem2.scan.sites.size()));
            runtime_mem2 = std::move(mem2.scan);
        } else if (place == RuntimeMem2::Mem1) {
            logf("Runtime: in MEM1 below the FST, which the game may overwrite later: %s\n",
                 mem2.reason[0] != '\0' ? mem2.reason : "the game keeps MEM2 for data only");
            runtime_mem2_refused = true;
        }
    }
    // Where the runtime's code goes (set into ro.mem1_veneers below): a code
    // build that moved its code list sizes the game's heaps to all of MEM1,
    // and a game that clears MEM1's top (Resident Evil 4) would wipe it. A
    // game that keeps MEM2's bottom (Twilight Princess) instead keeps code
    // in MEM1 and only moves its data to MEM2's top.
    const bool runtime_code_in_mem2 =
        code_build ||
        (clears_mem1_top && !game_runs_no_mem2_code(probe.header.game_id) && !runtime_mem2_refused);
    // Twilight Princess: said now, while boot.log is open.
    if (keeps_mem2_bottom && !code_build) {
        logf("Game memory: MEM2 below 0x%08x stays the game's; RiftWii reserves from MEM2's top\n", kGameMem2BottomEnd);
        if (options.install_resident)
            logf("Runtime plan: code in MEM1, data at MEM2's top, outside the cheat list's room\n");
        logf("Screenshots, game crash records, Wii Remote logs and Controllers act as will be planned with their "
             "current settings\n");
    }
    // Brawl's match heap needs the MEM1 the runtime's code would take: the
    // code goes to MEM2 too, and only the small jumps into it (OSRestart's
    // among them, so the Reset still goes through the runtime) stay at the
    // MEM1 arena's top, where a pack's loader leaves them alone as it left
    // the code. Said now, while boot.log is open.
    bool runtime_jumps_at_arena_top = options.install_resident && !runtime_code_in_mem2 &&
                                      game_needs_runtime_code_in_mem2(probe.header.game_id) &&
                                      !game_runs_no_mem2_code(probe.header.game_id);
    // Netplay adds its own code and more to the game's memory, so the
    // runtime (80 KB with an RVZ) goes to MEM2 the same way, where the
    // game's MEM2 set-ups are known. Not where MEM2 is what runs short.
    if (wii_netplay && options.install_resident && !runtime_code_in_mem2 && !runtime_jumps_at_arena_top &&
        !clears_mem1_top && !keeps_mem2_bottom && !game_needs_most_of_mem2(probe.header.game_id) &&
        !debug_off("netmem2")) {
        Mem2CodePlan mem2 = plan_mem2_code(dol, options.memory_patches, loaded, true);
        std::string why;
        if (mem2.reason[0] != '\0') {
            logf("Runtime: its code stays in MEM1: %s\n", mem2.reason);
        } else if (!mem2_extra_code_known(mem2.scan, why)) {
            logf("Runtime: its code stays in MEM1: %s\n", why.c_str());
        } else {
            logf("Runtime: its code in MEM2 with its data, to leave the game more MEM1 in netplay\n");
            runtime_mem2 = std::move(mem2.scan);
            runtime_jumps_at_arena_top = true;
        }
    } else if (runtime_jumps_at_arena_top) {
        logf("Runtime: its code in MEM2 with its data, only its jumps into it at the MEM1 arena's top: the game's "
             "own heaps need that MEM1 (Brawl's match)\n");
    }
    // The game's own Reset, decided now: boot.log ends when the card goes
    // to the runtime, just below. ES is opened only when Reset is called:
    // holding an extra handle during play can exhaust the game's ES contexts.
    RestartOptions restart_plan;
    // (Without the runtime the adapter's hook takes the Reset, planned above.)
    if (options.install_resident) plan_restart(dol, gx_protected, runtime_code_in_mem2, card_required || file_device, restart_plan);
    if (card_required || file_device || (state_requested && options.install_resident)) {
        if (!options.install_resident) {
            error = "SD-backed replacements, savegame redirection and RVZ games need the resident runtime";
            return false;
        }
        release_card_and_log();
        if (!sdio::open_card(card, error)) {
            if (card_required) return false;
            // Only the file device wanted it: the game starts without.
            logf("Riivolution's \"file\" device is off: the SD card: %s\n", error.c_str());
            error.clear();
            file_device = false;
            file_device_off = FileDeviceOffReason::CardOpen;
            sdio::close_card(card);  // a half-opened card is not handed on
            card = sdio::Card{};
        }
    }
    if (pad_reset) {
        release_card_and_log();
        std::string open_error;
        if (!sdio::open_card(card, open_error)) {
            // Past the end of boot.log: on screen only.
            log_reset_lost(kResetLosesPads,
                           "the SD card, where the request is written, could not be opened (" + open_error + ")");
            sdio::close_card(card);  // a half-opened card is not handed on
            card = sdio::Card{};
            pad_reset = false;
        }
    }
    if (card.fd >= 0) {
        logf("SD card: fd %d, rca 0x%04x, %s\n", card.fd, card.rca,
             card.d2x ? "through d2x's /dev/sdio/sdhc (the game is on this card)" : card.sdhc ? "SDHC" : "SDSC");
    }

    // The loader still owns IOS and the raw card handle. The popup uses
    // the parked menu and controller input without mounting the card.
    const auto confirm_file_device = [&](FileDeviceOffReason resident_reason) {
        const FileDeviceOffReason reason = file_device_off == FileDeviceOffReason::None
                                               ? resident_reason : file_device_off;
        if (reason == FileDeviceOffReason::None || !options.confirm_file_device) return true;
        if (options.confirm_file_device(reason)) {
            logf("Mods: the player chose Play anyway without the pack's SD card access.\n");
            return true;
        }
        logf("Mods: the player cancelled because the pack cannot use the SD card.\n");
        error.clear();
        return false;
    };
    // E2: the DOL is in place, so the runtime can find and hook the game's
    // IPC entry points before anything runs them.
    ResidentInstall resident;
    bool resident_low_veneers = false;  // the runtime's veneers at kCodeVeneers
    std::uint32_t hooked_os_restart = 0;  // for the debug_reset switch
    // The runtime's code goes above this loader (which ends at arena 1's
    // top) and the apploader image, both still in use until the game starts.
    const std::uint32_t mem1_floor =
        std::max(reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi()),
                 static_cast<std::uint32_t>(kApploaderLoadAddress + ((app_bytes + 31) & ~31ull)));
    // The resident replaces the SDK entries that identify the submit routine.
    // Remember their original instructions so the installer still detects a conflict.
    StateHooks state_hooks;
    if (state_requested) {
        state_hooks = find_state_hooks(loaded_ranges(dol, DolRanges::Text), extras.state_refusal);
        if (state_hooks.submit) {
            extras.state_first[0] = read32(state_hooks.idle);
            extras.state_first[1] = read32(state_hooks.buttons);
            extras.state_first[2] = read32(state_hooks.reply);
            extras.state_first[3] = read32(state_hooks.submit);
        }
    }
    const auto state_start = state_requested ? gettime() : 0;
    // The disc's title data holds the hash of its content. A disc in the
    // drive has no file with a size and a date.
    if (state_requested) state_card.fingerprint.list(probe.tmd_bytes);
    if (state_requested && !state_launch(options, pieces, rvz, card)) {
        logf("Wii states: the game files could not be checked.\n");
        state_requested = false;
    }
    if (state_requested) state_card.ticks += gettime() - state_start;
    if (options.install_resident) {
        ResidentOptions ro;
        // Test switch: settings.txt "debug_gecko = on" has the runtime report
        // its reads over the USB Gecko in slot B on any launch (Dolphin's
        // emulated one: SlotB = 7, TCP port 55020).
        const auto gecko = Settings().other.find("debug_gecko");
        ro.gecko = options.resident_gecko || (gecko != Settings().other.end() && gecko->second == "on");
        ro.pieces = std::move(pieces);
        ro.virtual_start_words = relocates ? static_cast<std::uint32_t>(kVirtualWindowStart >> 2) : 0;
        ro.sdio_fd = card.fd;
        ro.sdio_sdhc = card.sdhc;
        ro.sdio_d2x = card.d2x;
        ro.sdio_rca = card.rca;
        if (ro.pieces.needs_usb()) {
            // Opened when the packs were compiled, under this same IOS.
            if (!ums::Open(error)) return false;
            ro.usb_fd = ums::Fd();
            logf("USB drive: d2x's /dev/usb2, fd %d, for the packs on it\n", ro.usb_fd);
        }
        ro.savegame = savegame;
        ro.savegame.volume.sort_names = wii_netplay ? 1 : 0;
        ro.savegame.file_device = file_device && card.fd >= 0;
        ro.dlc = dlc;
        ro.rvz = rvz;
        ro.retail_bca = options.retail_bca;
        ro.restart = restart_plan;
        hooked_os_restart = ro.restart.os_restart;
        ro.mem1_floor = mem1_floor;
        // A code build (Project+) sizes the game's heaps to all of MEM1;
        // its list is placed elsewhere, so the handler's own list room is
        // free for the veneers and the runtime's code goes to MEM2.
        if (code_build) ro.mem1_veneers = kCodeVeneers;
        // Resident Evil 4 clears MEM1 up to its FST and keeps its audio RAM
        // at the bottom of MEM2 (0x90004000): an RVZ of it, whose reads the
        // runtime serves, stayed black (the runtime's code and data both
        // overwritten). Both go to the top of MEM2 instead.
        // Not for a game that runs no code from MEM2 (game_runs_no_mem2_code,
        // none listed now), nor one that keeps MEM2 for data only with
        // set-ups that can't be rewritten (runtime_mem2_refused, said
        // above): there the runtime stays below the FST, which the game
        // may overwrite later.
        if (clears_mem1_top && game_runs_no_mem2_code(probe.header.game_id)) {
            logf("Runtime: in MEM1 below the FST: the game runs no code from MEM2, and may overwrite it later\n");
        } else if (clears_mem1_top && runtime_mem2_refused) {
            // Said where it was decided.
        } else if (mem2_top_only) {
            // Twilight Princess too: its MEM2 heap starts at 0x91100000
            // whatever the arena says, over the runtime's data.
            if (clears_mem1_top || code_build) ro.mem1_veneers = kCodeVeneers;
            ro.mem2_top = true;
            if (keeps_mem2_bottom) {
                ro.mem2_floor = state_floor_at_mem2_top();
            }
        } else if (runtime_jumps_at_arena_top) {
            ro.veneers_at_arena_top = true;
        }
        plugin::ArenaRange(ro.plugin_arena_lo, ro.plugin_arena_hi);
        // Its data is built below a loaded plugin, so nearer to this
        // program's own memory in MEM2, with room for that to grow.
        const std::uint32_t own_memory_end = reinterpret_cast<std::uint32_t>(SYS_GetArena2Lo()) + 0x40000u;
        if (ro.plugin_arena_lo != 0) ro.mem2_floor = std::max(ro.mem2_floor, own_memory_end);
        resident_low_veneers = ro.mem1_veneers == kCodeVeneers;
        if (!install_resident(dol, ro, resident, error, confirm_file_device)) return false;
        if (keeps_mem2_bottom && resident.new_arena2_hi != 0) {
            store32(0x80003128, resident.new_arena2_hi);
            DCFlushRange(reinterpret_cast<void*>(0x80003120), 32);
        }
        if (!resident.restart_hooked && restart_plan.os_restart != 0) {
            // Past the end of boot.log: only on screen (and the Gecko).
            logf("Reset: not hooked after all: the game's own Reset restarts it without its packs\n");
        }
    } else if (!confirm_file_device(FileDeviceOffReason::None)) {
        return false;
    }
    // The virtual SD card: in the resident runtime's place (never with it).
    VsdHook vsd;
    // Or, with the runtime holding the SD card (a pack's files, saves or
    // an RVZ on it), the same blob as the game's way to that card: its
    // image is the whole card, its device the runtime's open slot. The
    // game could not use a card the runtime holds open: Animal Crossing:
    // City Folk from the USB drive with a pack on the SD card found no
    // card for its letters and pictures. The game's commands go one at a
    // time beside the runtime's reads on the same handle.
    // A launch with no runtime that holds the card for the Reset's request
    // (#458) gives the game the same pass-through: it could not open a card
    // held open.
    bool game_uses_sd = false;
    SdhcDriverPlan sdhc_driver;  // a card over 2 GB: the game's driver for it, kept from packs' writes below
    if (!g_vsd.enabled && (options.install_resident || pad_reset) && card.fd >= 0) {
        std::string why;
        VsdImage whole;
        // The card's size, from its first sector (its file systems' end).
        const auto card_span = [&]() {
            alignas(32) static std::uint8_t sector0[512];
            DCInvalidateRange(sector0, sizeof sector0);
            if (!sdio::read_sectors(card, 0, 1, sector0, why)) return false;
            DCInvalidateRange(sector0, sizeof sector0);
            return sd_card_span(sector0, whole.sectors, why);
        };
        // Only for a game with the SDK's SD card driver, which opens the
        // slot by this name: one without never reaches for the card, and the
        // blob's 9 KB at the MEM1 arena's top is better left to the game
        // (Mario Kart Wii with a pack whose loader puts code just below the
        // runtime stopped with 2610-346). Brawl and City Folk have it.
        game_uses_sd = game_has_sd_driver(dol);
        if (gx_protected) {
            why = "the game checks its own code (MetaFortress)";
        } else if (whole_mem1_why != nullptr) {
            why = whole_mem1_why;
        } else if (debug_off("sdshare")) {
            why = "debug_off";
        } else if (!game_has_sd_driver(dol)) {
            why = "the game has no SD card driver";
        } else if (!card_span()) {
            // why says what the card's first sector lacked.
        } else if (whole.sectors > RTVSD_SDSC_MAX_SECTORS && !sdhc_driver_fits(dol, sdhc_driver, why)) {
            // An SDHC card (over 2 GB) takes block numbers where the SDK's
            // SD card drivers of 2006-08 send byte addresses, 512 times as
            // far: Brawl's Album copied a snapshot "fine" in Dolphin, its
            // folder entry landing at 512 times its place on a 4 GB card,
            // over whatever was there (2610-343 to 2610-355). That driver
            // is fixed for the card when found whole (sdhc_driver_fits);
            // a driver RiftWii does not know gets no card, as before.
        } else {
            whole.enabled = true;
            whole.path = "the SD card itself";
            whole.extents.push_back(rtvsd_extent{0, 0, whole.sectors});
            VsdDevice device;
            device.backend = card.d2x ? VSD_BACKEND_D2X_SD : VSD_BACKEND_SLOT0;
            device.fd = card.fd;
            device.sdhc = card.sdhc;
            device.rca = card.rca;
            // The runtime's hooks are in the functions already: their
            // addresses as it found them (the branches there are chained).
            std::uint32_t known[VSD_ENTRIES] = {};
            known[VSD_OPEN_ASYNC] = resident.entries[RT_IPC_ASYNC(kIpcOpen)];
            known[VSD_CLOSE_ASYNC] = resident.entries[RT_IPC_ASYNC(kIpcClose)];
            known[VSD_IOCTL_ASYNC] = resident.entries[RT_IPC_ASYNC(kIpcIoctlCmd)];
            known[VSD_IOCTLV_ASYNC] = resident.entries[RT_IPC_ASYNC(kIpcIoctlvCmd)];
            known[VSD_OPEN] = resident.entries[RT_IPC_SYNC(kIpcOpen)];
            known[VSD_CLOSE] = resident.entries[RT_IPC_SYNC(kIpcClose)];
            known[VSD_IOCTL] = resident.entries[RT_IPC_SYNC(kIpcIoctlCmd)];
            known[VSD_IOCTLV] = resident.entries[RT_IPC_SYNC(kIpcIoctlvCmd)];
            // With no runtime the blob finds the game's functions itself and
            // goes below the game's own arena ends.
            const bool with_runtime = options.install_resident;
            // A runtime already at MEM2's top has no data to copy down.
            // Keep the card's state below it rather than at the arena start.
            const bool above_runtime_data = with_runtime && resident.data_bytes != 0 &&
                                            (!keeps_mem2_bottom || resident.new_arena2_hi == 0);
            if (!plan_vsd_hook(dol, whole, device, with_runtime ? resident.new_arena1_hi : game_arena1_hi(),
                               mem1_floor, with_runtime ? resident.new_arena2_lo : read32(0x80003124), 0,
                               options.memory_patches, vsd, why, above_runtime_data,
                               with_runtime && resident.data_bytes != 0 ? resident.stage_base : 0,
                               with_runtime ? known : nullptr, keeps_mem2_bottom ? kGameMem2BottomEnd : 0)) {
                vsd = VsdHook{};
            } else if (with_runtime) {
                // The runtime's reads and saves and the game's own commands
                // go to the one card: each waits while the other's write is
                // still being programmed, where a mod read landing then
                // failed its tries and the game got a disc error (BUG-05).
                const std::uint32_t runtime_busy =
                    resident.fs_state != 0
                        ? resident.fs_state + static_cast<std::uint32_t>(offsetof(rt_fs_state, card_busy))
                        : 0;
                rt_context* runtime = reinterpret_cast<rt_context*>(resident.context_now);
                runtime->vsd_writing = link_vsd_with_runtime(vsd, runtime_busy);
                const std::uint32_t line =
                    static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&runtime->vsd_writing)) & ~31u;
                DCFlushRange(reinterpret_cast<void*>(line), 64);
            }
        }
        if (vsd.active && whole.sectors > RTVSD_SDSC_MAX_SECTORS) apply_sdhc_driver(sdhc_driver);
        if (!vsd.active) logf("SD card for the game: not passed through: %s\n", why.c_str());
        else logf("SD card for the game: passed through%s (%u sectors)\n",
                  options.install_resident ? " beside the runtime" : " beside the Reset's request", whole.sectors);
    }
    if (pad_reset && game_uses_sd && !vsd.active) {
        // The game reaches for its SD card (Album, stage builder), and the
        // card held for the Reset could not be shared: the game keeps its
        // card and its own Reset.
        log_reset_lost(kResetLosesPads, "the game uses its SD card, which could not be shared with the request's");
        sdio::close_card(card);
        card = sdio::Card{};
        pad_reset = false;
    }
    if (g_vsd.enabled && !options.install_resident) {
        std::string why;
        VsdDevice device;
        if (g_vsd.on_usb) {
            device.backend = VSD_BACKEND_USB;
            device.fd = ums::Fd();
        } else {
            device.backend = card.d2x ? VSD_BACKEND_D2X_SD : VSD_BACKEND_SLOT0;
            device.fd = card.fd;
            device.sdhc = card.sdhc;
            device.rca = card.rca;
        }
        const bool veneers = launch_is_code_build();
        if (!plan_vsd_hook(dol, g_vsd, device, game_arena1_hi(), mem1_floor, read32(0x80003124),
                           veneers ? kCodeVeneers : 0, options.memory_patches, vsd, why)) {
            // The build's files are only in the image: without it the game
            // would look for them on a card that does not have them.
            error = "the virtual SD card: " + why;
            return false;
        }
        // The arena's end comes down now, so what is planned after it (the
        // adapter's hook, a crash's blob) is built below the card's block.
        store32(0x80003128, vsd.new_arena2_hi);
        DCFlushRange(reinterpret_cast<void*>(0x80003120), 32);
    }
    // The extras' blobs below what the runtime and the virtual SD card
    // took, or below the game's own arena ends.
    ExtrasContext extras_context;
    extras_context.arena1_hi = vsd.active                 ? vsd.new_arena1_hi
                               : options.install_resident ? resident.new_arena1_hi
                                                          : game_arena1_hi();
    extras_context.arena2_lo = vsd.active                 ? vsd.new_arena2_lo
                               : options.install_resident ? resident.new_arena2_lo
                                                          : read32(0x80003124);
    extras_context.mem1_floor = mem1_floor;
    extras_context.memory_patches = &options.memory_patches;
    extras_context.loaded = &loaded;
    extras_context.resident = options.install_resident ? &resident : nullptr;
    extras_context.wiinet = wiinet.active ? &wiinet : nullptr;
    extras_context.wiinet_fst = &layout.fst;
    extras_context.vsd_stage = vsd.active && vsd.stage_base != vsd.data_base ? vsd.stage_base : 0;
    // In-place pass-through can reserve state at MEM2's top without a
    // stage. Its lowered arena end must still keep the extras below it.
    if (vsd.active && vsd.stage_base == vsd.data_base) extras_context.arena2_hi = vsd.new_arena2_hi;
    extras_context.gc_adapter = gc_adapter;
    extras_context.gx_protected = gx_protected;
    extras_context.code_build = code_build;
    extras_context.code_mods_on = !g_extras.code_builds.empty();
    extras_context.code_build_crash_logs = extras_context.code_mods_on && g_extras.code_build_crash_logs;
    extras_context.clears_mem1_top = clears_mem1_top;
    if (keeps_mem2_bottom) {
        extras_context.state_top_floor = state_floor_at_mem2_top();
    }
    extras_context.runs_no_mem2_code = runs_no_mem2_code;
    extras_context.pad_place = pad_place;
    extras_context.retail_bca = options.retail_bca;
    // An RVZ game whose adapter could not be planned (or later installed)
    // starts without it, as every other game does: plan_pad_hook writes
    // nothing before it fails, and its "GameCube adapter: off" line says why.
    if (pad_reset) {
        PadHook& pad = extras.pad;
        pad.restart_os = pad_restart.os_restart;
        pad.restart_ioctlv = pad_restart.ioctlv;
        pad.restart_lba = g_restart_request.lba;
        pad.restart_sdio_fd = card.fd;
        pad.restart_sdio_mode = card.d2x ? RTRESTART_SD_D2X : card.sdhc ? RTRESTART_SD_SDHC : RTRESTART_SD_BYTES;
        pad.restart_armed = g_restart_request.armed;
        pad.restart_idle = g_restart_request.idle;
    }
    if (options.ctgpr) {
        // CTGP-R's code sits at the top of MEM1 where these blobs would go,
        // and it installs its own crash handler.
        logf("CTGP-R: none of RiftWii's in-game extras (GameCube adapter, screenshots, crash recorder)\n");
    } else {
        plan_game_extras(dol, extras_context, extras);
    }
    if (state_requested && !options.ctgpr) {
        WiiStateOptions choice;
        choice.enabled = true;
        choice.riftplay = wiinet.active;
        choice.code_build = code_build || extras_context.code_mods_on;
        choice.cheats = !g_extras.cheat_gct.empty();
        choice.virtual_sd = g_vsd.enabled;
        // A game that reads the card itself: its commands would meet the
        // state's. With no resident runtime nobody even passes them on, and
        // the game can't open a card that is held open.
        choice.game_card = vsd.active || (!options.install_resident && game_has_sd_driver(dol));
        choice.card_busy = pad_reset || sd_held_by_d2x_fat() ||
                           (options.install_resident ? !state_card.sector || card.fd < 0 || resident.new_arena2_hi != 0
                                                     : card.fd >= 0);
        if (options.install_resident) {
            const auto started = gettime();
            auto& hash = state_card.fingerprint;
            hash.field(resident.code_base);
            hash.field(resident.code_bytes);
            hash.field(resident.data_base);
            hash.field(resident.data_bytes);
            hash.field(resident.fs_state);
            const auto* ctx = reinterpret_cast<const rt_context*>(resident.context_now);
            hash.field(ctx->sdio_sdhc);
            hash.field(ctx->flags);
            hash.field(ctx->virtual_start_words);
            if (resident.payload_bytes) {
                const auto table = resident.stage_base + (ctx->table - resident.data_base);
                hash.bytes(reinterpret_cast<const void*>(table), resident.payload_bytes);
            }
            hash.field(resident.hook_site_count);
            hash.bytes(resident.hook_sites.data(), resident.hook_site_count * sizeof(std::uint32_t));
            state_card.ticks += gettime() - started;
        }
        logf("Wii states: Checking the launch files took %u ms.\n",
             static_cast<unsigned>(ticks_to_millisecs(state_card.ticks)));
        if (const char* reason = wii_state_refusal(g_extras.game_id, choice)) {
            extras.state_refusal = reason;
            logf("Wii states: %s\n", reason);
        } else {
            plan_state_probe(dol, extras_context, extras, state_hooks);
        }
    }
    if (wiinet.active && !extras.wiinet.active) {
        error = "This game can't be played online.";
        return false;
    }
    if (pad_reset && (!extras.pad.active || extras.pad.restart_os == 0)) {
        log_reset_lost(kResetLosesPads, "the adapter's hook could not take it");
        pad_reset = false;
        // A game with no SD driver has no use for the card held for the request. One with a pass-through keeps
        // it: the pass-through is installed below and drives this handle.
        if (!vsd.active) {
            sdio::close_card(card);
            card = sdio::Card{};
        }
    }
    // Never left open for the game (it may keep this IOS).
    CloseAllNandPermissions("Launch");
    logf("Handing over\n");

    // Low-memory globals the SDK expects from the System Menu (wiibrew
    // memory map; Dolphin's Boot_BS2Emu and Brainslug write the same set).
    // The apploader has just stored the FST fields (0x38/0x3C) and the IOS
    // it expects (0x3188) through the cache; these go the same way.
    std::memcpy(reinterpret_cast<void*>(kMem1Start), probe.disc_id, 32);
    store32(0x80000020, 0x0D15EA5E);            // boot magic
    store32(0x80000024, 1);                     // version
    store32(0x80000028, 0x01800000);            // MEM1 size
    // Not for a code build started without the extras: left as the
    // apploader set it, as the mod's own loader leaves it.
    if ((!running_in_dolphin() || mem::TestConsoleTypeAsWii()) && !debug_off("consoletype") && !plain_code_build) {
        const u32 apploader_console_type = load32(0x8000002C);
        store32(0x8000002C, 1 + (read32(0xCC00302C) >> 28));  // console type
        logf("Console type: 0x%08x written (it was 0x%08x)\n", load32(0x8000002C), apploader_console_type);
    }
    store32(0x800000EC, 0x81800000);            // debug monitor location
    store32(0x800000F0, 0x01800000);            // simulated memory size
    store32(0x800000F8, 0x0E7BE2C0);            // bus clock
    store32(0x800000FC, 0x2B73A840);            // CPU clock
    // MEM1 arena end (0x34 from the apploader, 0x3110 as the System Menu
    // sets it): the FST, or the runtime's code just below it, or Return to
    // RiftWii's stub below all of that. The stub goes where nothing of the
    // game's can be: a pack's loader may put its code anywhere the game
    // doesn't use, and CTGP's writes its own over the SDK's spare room as
    // it runs.
    const std::uint32_t below_extras = vsd.active && !vsd.code_in_mem2 ? vsd.new_arena1_hi
                                       : options.install_resident      ? resident.new_arena1_hi
                                                                       : load32(0x80000038);
    // CTGP-R: the game's MEM1 arena ends where CTGP's image starts.
    const std::uint32_t arena1_top = options.ctgpr ? options.ctgpr->arena1_hi : extras.arena1_hi(below_extras);
    // Not into a game that checks its own code (MetaFortress): the patch
    // changes it, and The Smurfs: Dance Party stopped after its logos.
    const bool return_disabled = debug_off("returnto");
    const bool return_allowed = allow_game_patch(GamePatchKind::ReturnTo, "Return to RiftWii");
    const u64 return_to = !return_allowed || plain_code_build || return_disabled || options.ctgpr ? 0 : return_title();
    // Put into the game's code only after the save states' own hooks.
    if (state_requested) state_card.fingerprint.field(return_to);
    if (plain_code_build) logf("Return to: off: a code build starts without RiftWii's extras\n");
    // CTGP-R leaves through its own way back (its channel buttons start
    // RiftWii again, ctgplaunch.hpp), so the game's code is not patched.
    if (options.ctgpr) logf("Return to: off: CTGP-R comes back to RiftWii through its own channel button\n");
    const ReturnStubPlan return_plan = plan_return_stub(arena1_top, return_to != 0, code_build || clears_mem1_top);
    const std::uint32_t return_stub = return_plan.address;
    const std::uint32_t arena1_end = return_plan.arena1_hi;
    if (return_stub != 0 && clears_mem1_top) {
        logf("Return to RiftWii: the stub uses low memory at 0x%08x because the game clears MEM1 above its arena.\n",
             return_stub);
    }
    if (options.install_resident || vsd.active || extras.any() || return_stub != 0 || options.ctgpr)
        store32(0x80000034, arena1_end);
    store32(0x80003110, arena1_end);
    {
        // Test builds: less of MEM1 for the game (mem::TestGameSqueeze).
        u32 squeeze1 = 0, squeeze2 = 0, squeeze2_top = 0;
        mem::TestGameSqueeze(squeeze1, squeeze2, squeeze2_top);
        if (squeeze1 != 0) {
            const u32 mem1_end = (load32(0x80003110) - (squeeze1 << 10)) & ~31u;
            store32(0x80000034, mem1_end);
            store32(0x80003110, mem1_end);
        }
    }
    move_bi2_arguments_below(load32(0x80003110));
    std::memcpy(reinterpret_cast<void*>(0x80003180), probe.disc_id, 4);
    store32(0x80003184, 0x80000000);            // where the game id lives
    store32(0x80003194, probe.partition.type);
    store32(0x80003198, static_cast<u32>(probe.partition.offset >> 2));
    ProgressStage("Starting the game", 100);
    const char disc_region = video_region_letter(probe);
    // With the game's own setting, the Wii's settings and the cable decide.
    state_card.fingerprint.field(configure_video_for_game(disc_region));
    state_card.fingerprint.field(load32(0x800000CC));
    // A Japanese game: the VI configuration bit the System Menu sets on
    // Japanese consoles (USB Loader GX's gamepatches()). Hollywood's
    // registers need AHBPROT, as the Homebrew Channel leaves it.
    if (probe.header.game_id.size() > 3 && probe.header.game_id[3] == 'J' && !running_in_dolphin() &&
        read32(0x0D800064) == 0xFFFFFFFF) {
        write32(0xCD800018, read32(0xCD800018) | (1u << 17));
    }
    // libogc's exception stubs at 0x1000, 0x1100 and 0x1200 (vectors this
    // CPU never takes, which the game's OS leaves alone) were still there
    // for the game. After the System Menu, Riivolution or Dolphin that
    // memory is zero, and a pack's loader kept a pointer at 0x80001210:
    // Mario Kart Wii with a "hax" pack crashed writing through
    // 0x7D7A02A6, the stub's mfsrr0. Cleared before the packs' patches
    // and the multi-executable stub (kDolSwitchStub), which may use it.
    std::memset(reinterpret_cast<void*>(0x80001000), 0, 0x300);
    DCFlushRange(reinterpret_cast<void*>(kMem1Start), 0x3400);
    ICInvalidateRange(reinterpret_cast<void*>(0x80001000), 0x300);
    if (force_ios_fields) {
        // Claim to be the IOS the apploader asked for (0x3188), as Brainslug
        // does. Uncached and after the flush: 0x3140 is IOS's own field and
        // never goes through this CPU's cache.
        u32 pretended = read32(0x80003188);
        if ((pretended >> 16) != required) pretended = (required << 16) | (read32(0x80003140) & 0xFFFF);
        write32(0x80003140, pretended);
        write32(0x80003188, pretended);
    }
    if (extras.any()) {
        // Above the highest blob's state (the Wii Remote log's, else the
        // crash recorder's, the screenshots' or the adapter's), which are
        // above the runtime's. IOS's own field, like 0x3140: uncached,
        // after the flush.
        write32(0x80003124, extras.arena2_lo(0));
    } else if (vsd.active && vsd.new_arena2_hi == 0) {
        write32(0x80003124, vsd.new_arena2_lo);  // above the runtime's data
    } else if (options.install_resident && resident.new_arena2_lo != resident.old_arena2_lo) {
        write32(0x80003124, resident.new_arena2_lo);
    }
    // The virtual SD card's MEM2 block is the arena's top: its end comes
    // down instead, the start (and the game's heaps) staying put.
    if (options.install_resident && resident.new_arena2_hi != 0) write32(0x80003128, resident.new_arena2_hi);
    if (vsd.active && vsd.new_arena2_hi != 0) write32(0x80003128, vsd.new_arena2_hi);
    // MEM2-top extras (pad, screenshots, crash recorder, Wii Remote log),
    // below the runtime and virtual SD card.
    if (const std::uint32_t extras_arena2_hi = extras.arena2_hi(0); extras_arena2_hi != 0)
        write32(0x80003128, extras_arena2_hi);
    {
        // Test builds: less of MEM2 for the game (mem::TestGameSqueeze),
        // after every blob has set the arena's ends.
        u32 squeeze1 = 0, squeeze2 = 0, squeeze2_top = 0;
        mem::TestGameSqueeze(squeeze1, squeeze2, squeeze2_top);
        if (squeeze2 != 0) write32(0x80003124, (read32(0x80003124) + (squeeze2 << 10) + 31u) & ~31u);
        if (squeeze2_top != 0) write32(0x80003128, (read32(0x80003128) - (squeeze2_top << 10)) & ~31u);
    }

    // <memory> patches, last of all so they win over the globals above (as
    // in Dolphin, which writes low memory before its patches). Writes may
    // land anywhere in MEM1 except this loader, the runtime's code and its
    // hook stub, and in MEM2 outside the runtime's data and its staging
    // area (the staged bytes are copied down after these patches).
    if (!options.memory_patches.empty()) {
        WiiMemory wii_memory;
        const std::uint32_t loader_end = reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi());
        std::vector<MemoryRegion> writable;
        writable.push_back(MemoryRegion{kMem1Start, kLoaderStart - kMem1Start});
        if (options.install_resident && resident.code_base >= loader_end && resident.code_base < kMem1End) {
            writable.push_back(MemoryRegion{loader_end, resident.code_base - loader_end});
            const std::uint32_t code_end = resident.code_base + resident.code_bytes;
            writable.push_back(MemoryRegion{code_end, kMem1End - code_end});
        } else {
            writable.push_back(MemoryRegion{loader_end, kMem1End - loader_end});
        }
        std::vector<MemoryRegion> exclusions;
        // The jumps into a runtime whose code is in MEM2 (Brawl's).
        if (options.install_resident && resident.veneer_bytes != 0) {
            exclusions.push_back(MemoryRegion{resident.veneer_base, resident.veneer_bytes});
        }
        if (options.install_resident && resident.data_bytes != 0) {
            writable.push_back(MemoryRegion{kMem2Start, kMem2End - kMem2Start});
            exclusions.push_back(MemoryRegion{resident.data_base, resident.data_bytes});
            exclusions.push_back(MemoryRegion{resident.stage_base, kMem2End - resident.stage_base});
        } else {
            const std::uint32_t arena2_end =
                std::max(first_arena2_end, reinterpret_cast<std::uint32_t>(SYS_GetArena2Hi()));
            writable.push_back(MemoryRegion{kMem2Start, arena2_end > kMem2Start ? arena2_end - kMem2Start : 0});
        }
        if (return_stub != 0) exclusions.push_back(MemoryRegion{return_stub, 32});
        // The loader keeps running after the patches (and restores its
        // restart snapshot when the launch fails): its heap's pieces and the
        // snapshot are not the game's to patch, wherever in MEM2 they are.
        exclusions.push_back(MemoryRegion{mem::kRestartArea, mem::kRestartBytes});
        // The start-up stash's copy: a restart after a failed launch reads the menu's font from it.
        exclusions.push_back(MemoryRegion{mem::kStashArea, stash::ReservedEnd() - mem::kStashArea});
        for (const auto& piece : mem::HeapPieces()) {
            if (piece.second > piece.first) exclusions.push_back(MemoryRegion{piece.first, piece.second - piece.first});
        }
        // Keep pack memory patches out of an active launch plugin (wiinet).
        if (std::uint32_t plugin_lo = 0, plugin_hi = 0; plugin::ArenaRange(plugin_lo, plugin_hi)) {
            exclusions.push_back(MemoryRegion{plugin_lo, plugin_hi - plugin_lo});
        }
        if (vsd.active) {
            exclusions.push_back(MemoryRegion{vsd.code_base, vsd.code_bytes});
            exclusions.push_back(MemoryRegion{vsd.data_base, vsd.data_bytes});
            exclusions.push_back(MemoryRegion{vsd.stage_base, vsd.data_bytes});
            // A pack's word over the driver's changed ones would send the
            // card byte addresses again, which it would take as blocks.
            for (const SdhcWord& w : sdhc_driver.words) exclusions.push_back(MemoryRegion{w.address, 4});
        }
        extras.add_ranges(exclusions, true);
        if (options.install_resident) {
            exclusions.reserve(exclusions.size() + resident.hook_site_count);
            for (unsigned i = 0; i < resident.hook_site_count; ++i) {
                exclusions.push_back(MemoryRegion{resident.hook_sites[i], kHookStubBytes});
            }
        }
        writable = subtract_memory_regions(writable, exclusions);
        std::vector<std::string> notes;
        if (!apply_memory_patches(options.memory_patches, loaded, writable, wii_memory, notes, error)) return false;
        for (const std::string& n : notes) logf("  %s\n", n.c_str());
    }
    // USB Loader GX's fixes for particular games (riftwii/gxpatches.hpp),
    // over the game as loaded and patched, before the menu's extras.
    std::vector<CodeSpan> loaded_spans;
    for (const MemoryRegion& r : loaded) {
        loaded_spans.push_back(CodeSpan{reinterpret_cast<std::uint8_t*>(r.address), r.length, r.address});
    }
    if (options.ctgpr) {
        logf("Game fixes: none: CTGP-R patches Mario Kart Wii itself\n");
    } else {
        GxReport gx;
        const bool own_executable = !options.main_dol.empty();
        unsigned changed = gx_game_patches(probe.header.game_id, dol, loaded_spans, gx, own_executable);
        if (di::frag_device() == 2 && !own_executable && allow_game_patch(GamePatchKind::SdCard, "SD card game fix"))
            changed += gx_sd_card_patches(probe.header.game_id, loaded_spans, gx);
        // Wii netplay routes each player's Wii Remote speaker sound to that
        // player's own remote. When the game's speaker functions were not all
        // found, fall back to turning the speaker off on every console so no
        // remote plays another player's sounds.
        if (wiinet.active && !g_extras.speaker_off && !extras.wiinet.speaker_planned()) {
            g_extras.speaker_off = true;
            logf("Wii netplay: not all Wii Remote speaker functions were found, so the Wii Remote speaker is off for "
                 "this game.\n");
        }
        if (wiinet.active && g_extras.speaker_off) {
            extras.wiinet.clear_speaker_hooks();
        }
        if (probe.header.game_id.size() >= 4)
            changed += apply_game_preferences(probe.header.game_id[3], loaded_spans, gx, plain_code_build);
        for (const std::string& note : gx.notes) logf("Game fixes: %s\n", note.c_str());
        if (changed) sync_regions(loaded);
    }
    if (!options.ctgpr)
        apply_wpad_probe_test(loaded, loaded_spans, gx_protected, plain_code_build, extras.wlog);
    else
        logf("CTGP-R: RiftWii diagnostic hooks skipped (wpad_probe, debug_crash, debug_reset, debug_gecko)\n");
    if (game_keeps_picture_width(probe.header.game_id) &&
        (g_extras.video.width != VideoWidth::Game || g_extras.video.remove_borders)) {
        logf("Video: width and borders as the game has them: its picture breaks when they change\n");
        g_extras.video.width = VideoWidth::Game;
        g_extras.video.remove_borders = false;
        g_extras.video.remove_top_bottom = false;
    }
    if (game_keeps_picture_height(probe.header.game_id) && g_extras.video.remove_top_bottom) {
        logf("Video: top and bottom borders kept (the side ones removed): its picture breaks when its height changes\n");
        g_extras.video.remove_top_bottom = false;
    }
    if (plain_code_build && g_extras.video.any()) {
        logf("Video: as the game has it: a code build starts without RiftWii's extras\n");
        g_extras.video = VideoSettings{};
    }
    int language = g_extras.language;
    if (!options.ctgpr && !plain_code_build && language < 0) {
        const int console_language = CONF_GetLanguage();
        language = resolve_disc_language(language, console_language, disc_region);
        if (language >= 0) {
            logf("Language: the disc's region does not use the console's language (%s); trying %s instead.\n",
                 game_language_name(console_language), game_language_name(language));
        }
    }
    // The menu's extras, over the game as loaded and patched.
    apply_video(loaded, card.fd < 0, language);  // not while the runtime's card handle is open
    if (g_netplay_miis) {
        apply_shared_miis(loaded);
        apply_motion_plus_video_seen(loaded);
    }
    bool codes_first = false;  // run the codes once before the game starts
    if (!g_extras.cheat_gct.empty() || g_extras.wiird_debugger) {
        std::string why;
        std::vector<MemoryRegion> keep_out;
        if (options.install_resident) keep_out.push_back(MemoryRegion{resident.code_base, resident.code_bytes});
        if (vsd.active) {
            keep_out.push_back(MemoryRegion{vsd.code_base, vsd.code_bytes});
            keep_out.push_back(MemoryRegion{vsd.stage_base, vsd.data_bytes});
        }
        extras.add_ranges(keep_out, false);
        // Low-memory veneers at kCodeVeneers..kLowCodeListStart (runtime,
        // virtual SD card, screenshots, crash recorder, Wii Remote log): the
        // plain handler is used and an ordinary code list is relocated past
        // them to kLowCodeListStart.
        const bool low_veneers = resident_low_veneers || extras.shot.veneer != 0 || extras.fault.veneer != 0 ||
                                 extras.wlog.veneer != 0 || extras.wiinet.veneer == kWiinetVeneers ||
                                 g_extras.code_list_start != 0;
        // End the ordinary list before the first reserved jump slot.
        std::uint32_t list_end = return_plan.code_list_end;
        if (extras.pad.active && extras.pad.place == PadPlace::Mem2Top)
            list_end = std::min(list_end, kPadVeneers);
        if (extras.wiinet.active && extras.wiinet.veneer == kWiinetVeneers) list_end = std::min(list_end, kWiinetVeneers);
        bool debugger_handler = false;
        if (!install_cheats(loaded, options.memory_patches, keep_out, why, list_end, low_veneers, &debugger_handler,
                            MemoryRegion{dol.bss_address, dol.bss_size}))
            logf("Codes are off: %s\n", why.c_str());
        else
            codes_first = codes_run_first(debugger_handler, !late.empty());
    }
    if (!options.ctgpr && allow_game_patch(GamePatchKind::Fix480p, "480p fix")) {
        GxReport gx;
        if (debug_off("480p")) logf("Game fixes: debug_off: no 480p fix\n");
        else if (plain_code_build) logf("Game fixes: no 480p fix: a code build starts without RiftWii's extras\n");
        else if (gx_fix_480p(loaded_spans, gx)) sync_regions(loaded);
        for (const std::string& note : gx.notes) logf("Game fixes: %s\n", note.c_str());
    }
    if (vsd.active) {
        std::string why;
        if (!install_vsd_hook(vsd, why)) {
            if (options.install_resident || g_vsd.enabled) {
                error = "the virtual SD card: " + why;
                return false;
            }
            // With no runtime and no virtual card, the pass-through was only there for the Reset's request
            // (the Reset may already be off, when the adapter's hook could not be planned): the game starts
            // as it did before, and a Reset restarts it as it always does.
            if (pad_reset) {
                log_reset_lost(kResetLosesPads, "the SD card could not be shared with the game (" + why + ")");
            }
            pad_reset = false;
            // The pass-through is not in, so the game opens its own card again: this handle must not be
            // holding it.
            sdio::close_card(card);
            card = sdio::Card{};
        }
    }
    // The runtime at MEM2's top in a game that keeps MEM2 for data only:
    // its set-ups rewritten now the patches and the cheats' list are in,
    // before the pad code's hooks, which then find them done. The runtime
    // is already there and can't move, so a set-up changed since the plan
    // stops the launch rather than the game.
    if (!runtime_mem2.sites.empty()) {
        GameCodeMemory memory;
        std::string why;
        if (!install_mem2_extra_code(runtime_mem2, memory, extras.ledger, why)) {
            error = "RiftWii's runtime can't run from MEM2: " + why;
            return false;
        }
        unsigned rewritten = 0;
        for (const Mem2CodeSite& site : runtime_mem2.sites) rewritten += site.rewrites() ? 1u : 0u;
        logf("Runtime: the game's %u MEM2 mapping(s) now let code run there too\n", rewritten);
        extras.runtime_mem2_code = true;
        extras.pad.mem2_code_done = true;
    }
    install_game_extras(extras);
    const bool state_card_free = card.fd < 0 && !pad_reset && !options.install_resident;
    const bool state_installed = extras.state_base && install_state_probe(extras, card, state_card_free, resident);
    if (!state_installed) release_state_memory(extras);
    if (state_requested && !state_installed && !g_card_live_for_log && state_card_free &&
        !sd_held_by_d2x_fat() && !using_d2x_sd() && sd_interface()->startup() &&
        fatMountSimple("sd", sd_interface())) {
        if (FILE* file = std::fopen("sd:/riftwii/boot.log", "a")) {
            const char* reason = extras.state_refusal.empty()
                                     ? "This launch could not reserve the hooks and memory needed to save."
                                     : extras.state_refusal.c_str();
            std::fprintf(file, "Wii states: %s\n", reason);
            std::fclose(file);
        }
        fatUnmount("sd:");
        sd_interface()->shutdown();
    }
    if (wiinet.active && !extras.wiinet.active) {
        error = "This game can't be played online.";
        return false;
    }
    if (wiinet.active && extras.wiinet.active && !g_extras.speaker_off && !extras.wiinet.speaker_routed &&
        !options.ctgpr && !plain_code_build && allow_game_patch(GamePatchKind::Speaker, "Wii Remote speaker")) {
        GxReport gx;
        if (gx_speaker_off(loaded_spans, gx)) sync_regions(loaded);
        for (const std::string& note : gx.notes) logf("Game fixes: %s\n", note.c_str());
    }
    if (wiinet.active && extras.wiinet.active) {
        // Each console says whether its game sees the host's language and
        // TV shape: patched to them, or its own already matching.
        std::uint8_t policy = extras.wiinet.policy;
        const int seen_language = language >= 0 && g_language_sites > 0 ? language : CONF_GetLanguage();
        const int seen_aspect = g_extras.aspect >= 0 && g_aspect_sites > 0
                                    ? g_extras.aspect
                                    : (CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? 1 : 0);
        const NetGameSettings& host = g_netplay_settings;
        const bool language_ok = host.language == kNetSettingUnset || seen_language == host.language;
        const bool aspect_ok = host.aspect == kNetSettingUnset || seen_aspect == host.aspect;
        if (language_ok && aspect_ok) {
            policy |= kWiinetPolicySettings;
        } else {
            logf("Wii netplay: this game sees %s and %s, not the host's %s and %s.\n", game_language_name(seen_language),
                 seen_aspect == 1 ? "16:9" : "4:3",
                 host.language == kNetSettingUnset ? "language" : game_language_name(host.language),
                 host.aspect == kNetSettingUnset ? "TV shape" : host.aspect == 1 ? "16:9" : "4:3");
        }
        wiinet.stream_print = extras.wiinet.stream_print;
        if (!confirm_wiinet_policy(wiinet, policy, error)) return false;
        // Every call into the wiinet plugin is done; give its MEM2 arena back
        // before WFC, libogc shutdown and the handover copy-down.
        release_wiinet_plugin("Wii netplay is installed");
    }
    if (!options.ctgpr) {
        apply_debug_crash(dol);
        // OSRestart as the runtime or, with none, the adapter's hook took it: its first word is a branch now, which
        // the search for it would no longer match.
        apply_debug_reset(dol, resident.restart_hooked ? hooked_os_restart : extras.pad.restart_hooked ? extras.pad.restart_os : 0);
    }
    // Last, in gamepatches.c's order: Wiimmfi's Mario Kart Wii patch goes
    // below everything else in the MEM1 arena. Packs bring their own online
    // setup (and may have replaced the code these patches expect).
    if (options.ctgpr) {
        // Online play stays off for CTGP-R: no server swap, whatever Settings > Online says; the
        // plan stubs the game's network calls. CTGP-R's code goes in last of
        // all, over everything else that went into the game.
        logf("WFC: not patched: CTGP-R starts offline only\n");
        const CtgpMemoryState state = [&] {
            CtgpMemoryState st;
            st.loader_end = reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi());
            st.apploader_end = static_cast<std::uint32_t>(kApploaderLoadAddress + ((app_bytes + 31) & ~31ull));
            st.fst_address = load32(0x80000038);
            st.bi2_address = load32(0x800000F4);
            st.loaded = loaded;
            return st;
        }();
        if (!ctgp_check_layout(*options.ctgpr, state, error)) {
            error = "CTGP-R: " + error;
            return false;
        }
        WiiMemory ctgp_memory;
        if (!ctgp_place(*options.ctgpr, ctgp_memory, error)) {
            error = "CTGP-R: " + error;
            return false;
        }
        logf("CTGP-R: image placed at 0x%08x-0x%08x, %u game patches, arena top 0x%08x\n", kCtgpImageStart,
             options.ctgpr->image_end, static_cast<unsigned>(options.ctgpr->game_ops.size()),
             options.ctgpr->arena1_hi);
        leave_ctgpr_return_note();
    } else if (g_extras.server != WfcServer::Off) {
        const bool packs = !options.memory_patches.empty() || file_replacements;
        if (!allow_game_patch(GamePatchKind::Wfc, "Online server")) {
            // The reason was logged above.
        } else if (packs) logf("WFC: not patched; packs are on\n");
        else if (plain_code_build) logf("WFC: not patched: a code build starts without RiftWii's extras\n");
        else ApplyWfc(loaded, g_extras.server, g_extras.wfc_domain, g_extras.game_id, probe.header.version);
    }
    bool returns_to_channel = false;
    if (return_disabled) logf("Return to: debug_off: the game is not patched\n");
    else returns_to_channel = apply_return_to(loaded, return_to, return_stub);
    // The game's own Reset leaves through its OSReturnToMenu once that goes
    // to the channel the request is for (rt_reset_on_os_restart).
    if (resident.restart_hooked && restart_plan.return_to_menu != 0 && returns_to_channel &&
        return_to == restart_plan.title) {
        rt_context* runtime = reinterpret_cast<rt_context*>(resident.context_now);
        runtime->restart.return_to_menu = restart_plan.return_to_menu;
        const std::uint32_t line =
            static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&runtime->restart.return_to_menu)) & ~31u;
        DCFlushRange(reinterpret_cast<void*>(line), 64);
        logf("Reset: leaves through OSReturnToMenu (0x%08x), which now starts the RiftWii channel\n",
             restart_plan.return_to_menu);
    } else if (resident.restart_hooked) {
        logf("Reset: the RiftWii channel is launched directly (Return to RiftWii is not patched in for it)\n");
    }
    if (pad_reset) {
        // Past the end of boot.log: on screen only.
        const bool reset_enabled = returns_to_channel && return_to == ChannelTitle() &&
                                   enable_pad_reset(extras.pad, pad_restart.return_to_menu);
        if (reset_enabled) {
            logf("Reset: on: the game's own Reset leaves through OSReturnToMenu (0x%08x), which now starts the "
                 "RiftWii channel\n", pad_restart.return_to_menu);
        } else if (!extras.pad.restart_hooked) {
            logf("Reset: not hooked after all: the game's own Reset restarts it without the GameCube adapter or USB "
                 "controllers\n");
        } else {
            logf("Reset: not on: the game's own Reset restarts it without the GameCube adapter or USB controllers: "
                 "Return to RiftWii is not patched in for the channel\n");
        }
        // A Reset that stays off has no use for the card held for its request; a game with a pass-through
        // keeps it, as the pass-through drives this handle.
        if (!reset_enabled && !vsd.active) {
            sdio::close_card(card);
            card = sdio::Card{};
        }
    }
    install_wpad_log_last(extras);
    settime(secs_to_ticks(static_cast<u64>(std::time(nullptr)) - kWiiEpochOffset));

    // An RVZ on a network share: the loader's reads are done, and the
    // runtime reads over a connection of its own.
    close_share_reads();
    TvShapeLogNext();
    release_card_and_log();
    // The resident starts with the game; from here it needs the selected
    // raw-card fd for SD-backed reads and savegame writes.
    card_handed_to_runtime = true;
    wiinet.port_map.detach();
    wiinet.socket = -1;
    wiinet.spare_socket = -1;
    wiinet.net_fd = -1;
    wiinet.active = false;
    // libogc's shutdown clears the BI2 pointer (0x800000F4) with its own
    // exception fields. The apploader set it, and a game's start-up code
    // may read it: Other M Redux's finds the top of memory through it and
    // jumped to 0 - its payload's size without it.
    const std::uint32_t bi2 = load32(0x800000F4);
    // The adapter's spans and the ledger of RiftWii's writes into the game,
    // onto the stack before the resident's data goes over this loader's MEM2
    // (note_pad_before_codes and keep_pad_after_codes, around the codes' run).
    PadKeep pad_keep = pad_keep_of(extras.pad, extras.ledger);
    TranslatorKeep translator_keep = translator_keep_of(extras.wlog);
    CodeLedger code_ledger = extras.ledger;
    // The MEM2 mappings the extras keep without the translator, for when it
    // comes out after the codes: with no other blob there, they are left as
    // the codes made them, as they are when the adapter's code comes out.
    const bool mappings_without_translator =
        code_ledger.mappings_needed_by_extras && (extras.runtime_mem2_code || extras.has_mem2_extra_code(false));
    // The last moment for the menu's music: libogc shuts down next, and
    // the game then takes the DSP and the audio interrupt.
    LaunchMusicEnd("the game starts next");
    starter_leftovers.game_takes_over();
    TvShapeGameStarts();  // nothing can fail from here on
    LogCardGone();
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    if (extras.wiinet.active && !debug_off("netaudio")) set_sound_rate_for_netplay();
    store32(0x800000F4, bi2);
    if (options.install_resident && resident.data_bytes != 0 && resident.data_base != resident.stage_base) {
        // The runtime's data to the bottom of the MEM2 arena, over what was
        // this loader's own memory (nothing below needs it any more).
        std::memcpy(reinterpret_cast<void*>(resident.data_base), reinterpret_cast<const void*>(resident.stage_base),
                    resident.data_bytes);
        DCFlushRange(reinterpret_cast<void*>(resident.data_base), resident.data_bytes);
        ICInvalidateRange(reinterpret_cast<void*>(resident.data_base), resident.data_bytes);  // the code, when it is here
    }
    place_vsd_hook(vsd);  // to the bottom of the MEM2 arena, as the runtime's data above
    dolboot_system_call_vector();  // what the system software leaves for a game (channel/common/dolboot.h)
    if (options.ctgpr) start_ctgp_memory_map(*options.ctgpr);
    if (codes_first && !debug_off("prerun")) {
        note_pad_before_codes(pad_keep);
        note_translator_before_codes(translator_keep);
        run_codes_before_game();
        // The adapter's hooks need MEM2 mapped for code and their memory as
        // it was before the codes; out again where a code changed it. The
        // translator's hook likewise (#710).
        const bool translator_stays = translator_stays_after_codes(translator_keep);
        if (!translator_stays) {
            logf("Pro Controller translation: off: a code changed its memory, or gave it to the game's heap, in the "
                 "codes' run before the game; its hook is taken back out\n");
            code_ledger.mappings_needed_by_extras = mappings_without_translator;
        }
        const AfterCodes after_codes = keep_pad_after_codes(pad_keep, code_ledger, translator_stays);
        // Netplay's speaker hooks go in and out together (install_wiinet_hook).
        // If a code wrote over one, they are all out now and the game would
        // feed a guest's remote player 1's sounds again: the speaker goes off
        // instead, as when the hooks were never found. Where the code put
        // its own word over WPADControlSpeaker, that word stays; where it put
        // the game's first instruction back, the speaker goes off too.
        if (extras.wiinet.speaker_routed) {
            bool all_ours = true;
            for (const int index : extras.wiinet.speaker_ledger) {
                if (index >= 0 && !after_codes.settled.ours(index)) all_ours = false;
            }
            const int control_index = extras.wiinet.speaker_ledger[0];
            const bool control_rewritten =
                control_index >= 0 && (after_codes.settled.rewritten & (std::uint64_t{1} << control_index)) != 0;
            if (!all_ours) {
                extras.wiinet.speaker_routed = false;
                const std::uint32_t control = extras.wiinet.wpad_speaker_control;
                if (!control_rewritten || load32(control) == code_ledger.hooks[control_index].original) {
                    patch_word(control, 0x4E800020u);  // blr: WPADControlSpeaker returns at once
                }
                logf("Wii netplay: a code changed a Wii Remote speaker function before the game, so the speaker "
                     "is off for this game.\n");
            }
        }
    }
    if (!late.empty()) {
        // The start file's parts over this loader: the stub, its table and
        // their bytes go just below the game's arena top (the game's heap,
        // unused until it starts), and the stub writes them and starts the
        // game. Checked clear of the game's sections and of the loader.
        const std::uint32_t stub_bytes = static_cast<std::uint32_t>(riftwii_startfile_stub_end - riftwii_startfile_stub);
        std::uint32_t total = ((stub_bytes + 31) & ~31u) + ((8 + 12 * static_cast<std::uint32_t>(late.size()) + 31) & ~31u);
        for (const LatePiece& piece : late) total += (static_cast<std::uint32_t>(piece.bytes.size()) + 31) & ~31u;
        const std::uint32_t top = load32(0x80000034) & ~31u;
        const std::uint32_t base = (top - total) & ~31u;
        std::uint32_t game_end = 0;
        for (const DolSection& sec : start_dol.sections) {
            if (sec.used() && sec.address < kMem2Start) game_end = std::max(game_end, sec.address + sec.size);
        }
        if (start_dol.bss_size != 0) game_end = std::max(game_end, start_dol.bss_address + start_dol.bss_size);
        const std::uint32_t loader_end = reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi());
        if (top < kMem1Start || base < game_end || (base < loader_end && top > kLoaderStart)) {
            // Too late to say so on screen: the card is the runtime's.
            // The game would start incomplete, so stop here. The log first
            // when the game's box stood in for it, or the line goes nowhere.
            ConsoleRevealDeferred();
            std::printf("Start file: no room to finish the game's executable (0x%08x-0x%08x)\n", base, top);
            for (;;) VIDEO_WaitVSync();
        }
        std::uint8_t* stub = reinterpret_cast<std::uint8_t*>(base);
        std::memcpy(stub, riftwii_startfile_stub, stub_bytes);
        std::uint32_t* table = reinterpret_cast<std::uint32_t*>(base + ((stub_bytes + 31) & ~31u));
        std::uint32_t data_at = reinterpret_cast<std::uint32_t>(table) + ((8 + 12 * static_cast<std::uint32_t>(late.size()) + 31) & ~31u);
        table[0] = static_cast<std::uint32_t>(late.size());
        table[1] = start_dol.entry;
        for (std::size_t i = 0; i < late.size(); ++i) {
            const LatePiece& piece = late[i];
            table[2 + 3 * i] = piece.address;
            if (piece.bytes.empty()) {
                table[3 + 3 * i] = 0;
                table[4 + 3 * i] = piece.zeros;
            } else {
                std::memcpy(reinterpret_cast<void*>(data_at), piece.bytes.data(), piece.bytes.size());
                table[3 + 3 * i] = data_at;
                table[4 + 3 * i] = static_cast<std::uint32_t>(piece.bytes.size());
                data_at += (static_cast<std::uint32_t>(piece.bytes.size()) + 31) & ~31u;
            }
        }
        DCFlushRange(stub, total);
        ICInvalidateRange(stub, total);
        reinterpret_cast<void (*)(std::uint32_t*)>(stub)(table);
    }
    game_entry();
    // A game entry must never return, but release the card if it does.
    card_handed_to_runtime = false;
    sdio::close_card(card);
    error = "the game entry point returned";
    return false;
}

}  // namespace

bool LaunchMayTakePadCode(bool ctgpr_native) {
    // pads_may_be_wanted reads the USB pads' list (HidPadsPreload), which
    // only the pad code uses: not even asked for CTGP-R.
    if (ctgpr_native) g_native_home = false;
    return !ctgpr_native && pads_may_be_wanted();
}

void ForgetGcPortCheck() { g_gc_port_answer = -1; }

// Whether a pack's replacement executable has the SDK's IPC functions the
// resident runtime hooks (find_ipc_symbols over its text sections).
static bool executable_has_ipc(const std::vector<std::uint8_t>& bytes, std::string& why) {
    DolHeader dol;
    if (!parse_dol_header(bytes.data(), bytes.size(), dol, why)) return false;
    std::vector<CodeRange> text;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (!s.used()) continue;
        if (static_cast<std::uint64_t>(s.offset) + s.size > bytes.size()) {
            why = "a text section lies past the end of the file";
            return false;
        }
        text.push_back({s.address, bytes.data() + s.offset, s.size});
    }
    IpcSymbols symbols;
    return find_ipc_symbols(text, symbols, why);
}

// A blank card log for this game (the menu has reported the last one).
// Returns whether it was written: without it the game runs all the same,
// unlogged.
static bool write_blank_cardlog() {
    bool written = false;
    if (FILE* f = std::fopen(kCardLogPath, "wb")) {
        static const std::uint8_t blank[riftwii::kCardLogBytes] = {};
        written = std::fwrite(blank, 1, sizeof(blank), f) == sizeof(blank);
        written = std::fclose(f) == 0 && written;
    }
    return written;
}

// The card log's sector, through the card's own layout (below 4 GiB, as the
// engine's field takes it).
static void resolve_cardlog_sector(SavegameOptions& out) {
    forget_sd_layout();
    Fat32File file;
    std::string why;
    if (resolve_sd_file(kCardLogPath, file, why) && !file.fragments.empty() &&
        file.fragments.front().sector_count != 0 && file.fragments.front().sector <= 0xFFFFFFFFu) {
        out.cardlog_lba = static_cast<std::uint32_t>(file.fragments.front().sector);
    } else {
        logf("Card log: off (%s)\n", why.empty() ? "no sector" : why.c_str());
    }
}

// libfat writes back lazily, so the card is unmounted (which flushes) and
// mounted again before the raw reads, the log closed and reopened around it.
static bool remount_sd(const char* after, std::string& error) {
    LogClose();
    fatUnmount("sd:");
    const bool mounted = fatMountSimple("sd", sd_interface());
    LogReopen();
    if (!mounted) error = std::string("cannot mount the SD card again after ") + after;
    return mounted;
}

// A save folder as this launch finds it: whether it is there, holds the
// clone marker (a hidden file left until the runtime's copy of the Wii's
// save finishes), and so whether the runtime copies the Wii's save in. One
// decision for prepare_savegame and for Wii netplay's host, which sends the
// save the game is about to see.
struct SaveFolderState {
    bool existed = false;
    bool marked = false;
    bool clone = false;
    bool unread = false;  // the card didn't answer: none of this is known
};

static SaveFolderState save_folder_state(const std::string& dir, bool clone, bool clone_empty) {
    SaveFolderState state;
    struct stat st;
    const auto missing = [] { return errno == ENOENT || errno == ENOTDIR; };
    errno = 0;
    const bool found = stat(dir.c_str(), &st) == 0;
    state.unread = !found && !missing();
    state.existed = found && S_ISDIR(st.st_mode);
    if (state.existed) {
        errno = 0;
        const bool marker = stat((dir + "/riftwii.cln").c_str(), &st) == 0;
        state.unread = !marker && !missing();
        state.marked = marker && !S_ISDIR(st.st_mode);
    }
    // A new folder, or an empty one where that counts as no save (the shared
    // emulated NAND), or a copy cut short.
    bool contents_unread = false;
    const bool unsaved = !state.existed || (clone_empty && save_folder_empty(dir, &contents_unread));
    state.unread = state.unread || contents_unread;
    state.clone = clone && !state.unread && (unsaved || state.marked);
    return state;
}

bool prepare_savegame(const DiscProbe& probe, const BootOptions& options, SavegameOptions& out, std::string& error) {
    if (!options.install_resident) {
        error = "savegame redirection needs the resident runtime";
        return false;
    }
    // The data directory is named after the title id in the TMD, both
    // halves: disc titles are type 00010000, but one with a channel (Mario
    // Kart Wii, 00010004-524d4345) keeps its save under that type.
    if (probe.tmd.title_id == 0) {
        error = "savegame redirection: the TMD has no title id";
        return false;
    }
    const std::string prefix = save_title_dir(probe.tmd.title_id) + "/data";
    // RiftWii's own folder holds an emulated NAND (wii/storage/d2xsave.hpp): the
    // runtime serves its title/<type>/<id>/data, d2x the whole of it.
    std::string dir = options.savegame_dir;
    if (options.savegame_own) {
        dir = own_save_data_dir(options.savegame_dir, probe.tmd.title_id);
        if (!move_flat_saves(options.savegame_dir, dir, error)) return false;
    }
    SaveFolderState state = save_folder_state(dir, options.savegame_clone, options.savegame_clone_empty);
    if (state.unread) {
        error = "the save folder " + dir + " couldn't be read";
        return false;
    }
    // A copy cut short, by a full card for instance: finished here, or the
    // launch stops. The runtime would take the marker away even when some
    // files fail again.
    if (state.clone && state.marked) {
        bool must_stop = false;
        if (copy_wii_save(probe.tmd.title_id, dir, true, must_stop, error)) {
            state = save_folder_state(dir, false, false);
        } else {
            error = "Saves: " + error;
            return false;
        }
        if (state.unread) {
            error = "the save folder " + dir + " couldn't be read";
            return false;
        }
    }
    if (!state.existed && !make_directories(dir + "/.")) {
        error = "cannot create the save folder " + dir;
        return false;
    }
    // The clone marker: a hidden file inside the folder, created when a
    // clone is decided (a new folder, an empty one in the shared emulated
    // NAND, or a marker left by a clone that did not run to its end) and deleted by the runtime when the clone
    // is complete. The game never sees hidden entries (rtfat skips
    // them). Without clone, a stale marker goes.
    const std::string marker = dir + "/riftwii.cln";
    out.clone = state.clone;
    if (out.clone) {
        if (!state.marked) {
            FILE* f = std::fopen(marker.c_str(), "wb");
            if (f == nullptr) {
                error = "cannot create the clone marker " + marker;
                return false;
            }
            std::fclose(f);
        }
        // A previously-created marker may survive a failed FAT_setAttr.
        // Reassert and read it back every time a clone is pending: a visible
        // marker would otherwise leak into the game's save directory.
        if (FAT_setAttr(marker.c_str(), ATTR_HIDDEN | ATTR_ARCHIVE) != 0) {
            error = "cannot hide the clone marker " + marker;
            return false;
        }
        const int attributes = FAT_getAttr(marker.c_str());
        if (attributes < 0 ||
            (static_cast<unsigned>(attributes) & (ATTR_HIDDEN | ATTR_ARCHIVE)) != (ATTR_HIDDEN | ATTR_ARCHIVE)) {
            error = "cannot verify the hidden clone marker " + marker;
            return false;
        }
    } else if (!out.clone && state.marked && unlink(marker.c_str()) != 0) {
        error = "cannot remove the stale clone marker " + marker;
        return false;
    }
    const bool cardlog = write_blank_cardlog();
    if (!remount_sd("creating the save folder", error)) return false;
    if (!resolve_sd_directory(dir, out.volume, error)) return false;
    if (cardlog) resolve_cardlog_sector(out);
    out.prefix = prefix;
    out.enabled = true;
    logf("Savegame: %s served from %s%s\n", prefix.c_str(), dir.c_str(),
         out.clone ? (!state.existed ? " (new folder: the NAND save is cloned in)"
                      : state.marked  ? " (marked folder: the NAND save is cloned in again)"
                                      : " (empty folder: the NAND save is cloned in)")
                   : state.existed ? " (existing folder)" : " (new folder)");
    return true;
}

// <dlc>: the pack's downloadable content folder, listed for the runtime:
// its private/wii/data/<code> folders, each one's TMD and the
// <NNN>.bin or <content ID>.app contents that TMD lists. The runtime
// answers the game's /dev/es content requests from there, with each
// content's own ID, type and size from the TMD. A folder that is missing, holds no TMD or
// no content it lists stops the launch: a game started without the
// content its pack asked for is what this work exists to prevent. A
// folder too far into the card for the runtime's paths stops it too,
// rather than being served from the card's root instead.
// The runtime's path field holds RTFS_PATH_BYTES (64) bytes, and "file",
// "/private/wii/data" and "/<code>/<NNN>.bin" take 35 of them
// (rtdlc_init). The folder's card path must fit in the rest. An .app name
// needs five more bytes; each chosen file's path is checked below too.
constexpr std::size_t kDlcRootMaxBytes = 64 - 35;
// A title's TMD is read whole and staged for the runtime: 0x1E4 bytes of a
// signed one plus 36 for each content it lists, so a full Rock Band 3
// title's 501 contents come to 0x4858. Past this a file is not a TMD.
constexpr std::size_t kDlcTmdMaxBytes = 0x10000;

// A whole SD file, as libfat reads it for the loader (the pack's folder is
// on the card). `limit` keeps a stray file out of memory.
bool read_sd_whole(const std::string& path, std::size_t limit, std::vector<std::uint8_t>& out,
                   std::string& error) {
    out.clear();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) {
        error = path + " cannot be opened";
        return false;
    }
    std::uint8_t buffer[2048];
    for (;;) {
        const std::size_t got = std::fread(buffer, 1, sizeof(buffer), f);
        if (got == 0) break;
        if (out.size() + got > limit) {
            std::fclose(f);
            error = path + " is larger than " + std::to_string(limit) + " bytes";
            return false;
        }
        if (!try_append(out, buffer, buffer + got)) {
            std::fclose(f);
            error = path + " does not fit in memory";
            return false;
        }
    }
    const bool failed = std::ferror(f) != 0;
    std::fclose(f);
    if (failed) {
        error = path + " could not be read";
        return false;
    }
    return true;
}

// The first bytes of an SD file: false when it could not be opened or read
// (a short file is no error: `got` says how many bytes it has).
bool read_sd_head(const std::string& path, std::uint8_t* out, std::size_t length, std::size_t& got) {
    got = 0;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) return false;
    got = std::fread(out, 1, length, f);
    const bool failed = std::ferror(f) != 0;
    std::fclose(f);
    return !failed;
}

bool prepare_dlc(const BootOptions& options, DlcOptions& out, std::string& error) {
    if (options.dlc_dir.empty()) return true;
    if (!options.install_resident) {
        error = "the pack's downloadable content in " + options.dlc_dir + " needs RiftWii inside the game to "
                "answer the game's requests for it, and this launch starts the game without it";
        return false;
    }
    if (options.dlc_dir.compare(0, 3, "sd:") != 0) {
        error = "the pack's downloadable content folder " + options.dlc_dir + " is not on the SD card: RiftWii "
                "reads a pack's downloadable content from the SD card only, so put the pack and its folder on the SD "
                "card";
        return false;
    }
    DlcOptions dlc;
    // The runtime builds the folder's paths from the card's root, so its
    // root is the card path without "sd:" (empty for the root itself).
    dlc.root = options.dlc_dir.substr(3);
    while (dlc.root.size() > 1 && dlc.root.back() == '/') dlc.root.pop_back();
    if (dlc.root == "/") dlc.root.clear();
    if (dlc.root.size() > kDlcRootMaxBytes) {
        error = "the pack's downloadable content folder " + options.dlc_dir + " is too far into the card (" +
                std::to_string(dlc.root.size()) + " characters, " + std::to_string(kDlcRootMaxBytes) +
                " at most)";
        return false;
    }
    const std::string base = options.dlc_dir + (options.dlc_dir.back() == '/' ? "" : "/") + "private/wii/data";
    std::vector<Fat32Entry> folders;
    bool missing = false;
    if (!list_sd_directory(base, folders, missing, error)) {
        error = "the pack's downloadable content folder " + base + ": " + error;
        return false;
    }
    if (missing) {
        error = "the pack's downloadable content folder " + base + " is missing: RiftWii reads a pack's downloadable "
                "content from the SD card only, so copy the pack's private/wii/data folder there";
        return false;
    }
    // The card lists folders and files in whichever order it likes; Wiis
    // list them in number order, which the game may expect, so titles are
    // sorted here (by their code).
    std::sort(folders.begin(), folders.end(), [](const Fat32Entry& a, const Fat32Entry& b) {
        return a.name < b.name;
    });
    std::vector<rtdlc_title> titles;
    // Every title's TMD, one after another: its records are where the
    // contents' IDs, types and sizes come from, never the file names.
    std::vector<std::uint8_t> tmds;
    for (const Fat32Entry& folder : folders) {
        // A title's folder is the four-letter code the game asks for
        // (sZJE for Rock Band 3); anything else is not the game's.
        if (!folder.is_directory || folder.name.size() != 4) continue;
        // Only so many titles are served, so no more TMDs are read than
        // that: a card with many title folders must not fill the loader's
        // memory before the list is cut.
        if (titles.size() >= RTDLC_MAX_TITLES) {
            logf("DLC: more than %u titles in %s: %s and the rest are not served\n",
                 static_cast<unsigned>(RTDLC_MAX_TITLES), base.c_str(), folder.name.c_str());
            break;
        }
        const std::string dir = base + "/" + folder.name;
        std::vector<Fat32Entry> files;
        bool gone = false;
        if (!list_sd_directory(dir, files, gone, error)) {
            error = "the pack's downloadable content folder " + dir + ": " + error;
            return false;
        }
        if (gone) continue;
        const Fat32Entry* metadata = nullptr;
        std::string why;
        if (!choose_dlc_tmd(files, metadata, why)) {
            error = "the pack's downloadable content folder " + dir + " " + why;
            return false;
        }
        const std::string tmd_path = dir + "/" + metadata->name;
        const std::uint32_t code = be32(reinterpret_cast<const std::uint8_t*>(folder.name.data()));
        // The title's own TMD, as the pack ships it: its records say which
        // contents the game can open and what each one is. Real content IDs
        // do not follow their index (Rock Band 3's 223 is 0xE8), so they
        // cannot be made up from the file names.
        std::vector<std::uint8_t> tmd;
        if (!read_sd_whole(tmd_path, kDlcTmdMaxBytes, tmd, why)) {
            error = "the pack's title metadata " + tmd_path + " could not be read (" + why + ")";
            return false;
        }
        std::uint32_t header = 0;
        if (tmd.size() >= 4) {
            const std::uint32_t type = be32(tmd.data());
            if (type == RTDLC_TMD_RSA2048) header = RTDLC_TMD_SIG_2048;
            if (type == RTDLC_TMD_RSA4096) header = RTDLC_TMD_SIG_4096;
        }
        if (header == 0 || tmd.size() < static_cast<std::size_t>(header) + RTDLC_TMD_CONTENTS_IN) {
            error = "the pack's title metadata " + tmd_path +
                    " is not a TMD RiftWii reads: it is too short for its signature, or its signature "
                    "type is not RSA-2048 (0x00010001) or RSA-4096 (0x00010000)";
            return false;
        }
        const std::size_t count_at = static_cast<std::size_t>(header) + RTDLC_TMD_COUNT_IN;
        const std::size_t contents_at = static_cast<std::size_t>(header) + RTDLC_TMD_CONTENTS_IN;
        const std::uint32_t count = be16(tmd.data() + count_at);
        if (contents_at + static_cast<std::size_t>(count) * RTDLC_TMD_CONTENT_BYTES > tmd.size()) {
            error = "the pack's title metadata " + tmd_path + " lists " + std::to_string(count) +
                    " contents, more than its own bytes hold";
            return false;
        }
        const std::uint32_t listed_type = be32(tmd.data() + static_cast<std::size_t>(header) + RTDLC_TMD_TITLE_IN);
        const std::uint32_t listed_code = be32(tmd.data() + static_cast<std::size_t>(header) + RTDLC_TMD_TITLE_IN + 4);
        // The game's own spelling is sZJE, and a folder named in capitals
        // (SZJE) is served too (below), so the first letter's case is not
        // the title's: the rest of the code must match.
        const auto lower_first = [](std::uint32_t title_code) {
            const unsigned char first = static_cast<unsigned char>(title_code >> 24);
            if (first < 'A' || first > 'Z') return title_code;
            return (title_code & 0x00FFFFFFu) | (static_cast<std::uint32_t>('a' + (first - 'A')) << 24);
        };
        if (listed_type != RTDLC_TITLE_TYPE || lower_first(listed_code) != lower_first(code)) {
            char listed[32];
            std::snprintf(listed, sizeof(listed), "%08X%08X", listed_type, listed_code);
            error = "the pack's title metadata " + tmd_path + " is for title " + listed + ", not " +
                    folder.name + "'s: the title and the folder are the game's own";
            return false;
        }
        std::vector<DlcContentRecord> records;
        if (!try_reserve(records, count)) {
            error = "the pack's title metadata " + tmd_path + " lists more contents than fit in memory";
            return false;
        }
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t at = contents_at + static_cast<std::size_t>(i) * RTDLC_TMD_CONTENT_BYTES;
            records.push_back({be32(tmd.data() + at), be16(tmd.data() + at + RTDLC_TMD_INDEX_IN)});
        }
        // Both file forms hold plain content. The TMD connects an .app's
        // hexadecimal ID to the index that the game opens.
        for (const Fat32Entry& file : files) {
            const std::string& name = file.name;
            DlcContentName parsed;
            if (file.is_directory || !parse_dlc_content_name(name, parsed)) continue;
            const std::size_t record = dlc_content_record(parsed, records);
            if (record == kDlcNoRecord) {
                logf("DLC: %s/%s is not listed in %s: not served\n", dir.c_str(), name.c_str(),
                     metadata->name.c_str());
            }
            // An .app displaced by a .bin for the same record is never
            // served, so it is not read: a bad copy of it must not stop a
            // launch the .bin would serve.
            if (record != kDlcNoRecord && choose_dlc_content(files, records[record]).file != &file) continue;
            // The game keeps its own copies of these songs in this same
            // folder when the player chooses the SD card: the Wii's
            // encrypted backups, with a "Bk" header and a copy of the TMD
            // (the standard Wii export). Serving one as a content lists a
            // song that cannot play, so it stops the launch instead.
            std::uint8_t head[8] = {};
            std::size_t got = 0;
            if (!read_sd_head(dir + "/" + name, head, sizeof(head), got)) {
                // Listed, it would be a song the game shows and cannot play.
                error = "the pack's downloadable content " + dir + "/" + name + " could not be read from the SD card";
                return false;
            }
            if (got >= 6 && head[4] == 'B' && head[5] == 'k') {
                error = "the pack's downloadable content folder " + dir + " holds " + name +
                        ", one of the game's own encrypted SD card backups (its \"Bk\" header says so), not plain "
                        "content: copy the pack's files there, not the game's own backups";
                return false;
            }
            // Only the chosen file is served. An unknown ID must not get a
            // note saying it is.
            if (record == kDlcNoRecord) continue;
            // A plain song of these titles is a U8 archive; anything else
            // is served as the pack ships it, with a note, so a wrongly
            // exported song is visible in the log. Content 0 is not a song
            // (Rock Band 3's is a short text file), so its file gets no
            // note: a pack that is correct has one.
            if (records[record].index != 0 &&
                (got < 4 || head[0] != 0x55 || head[1] != 0xAA || head[2] != 0x38 || head[3] != 0x2D)) {
                logf("DLC: %s/%s does not start with a U8 archive's magic: served as the pack ships it\n", dir.c_str(),
                     name.c_str());
            }
        }
        // Reserve the original TMD, a full card TMD and one fixed filename
        // slot per record before adding any pack-sized buffers.
        const std::size_t staged_limit = tmds.size() + tmd.size() + contents_at +
            static_cast<std::size_t>(count) * (RTDLC_TMD_CONTENT_BYTES + RTDLC_CONTENT_NAME_BYTES);
        if (!try_reserve(tmds, staged_limit)) {
            error = "the pack's downloadable content metadata in " + dir + " does not fit in memory";
            return false;
        }
        // The pack's TMD as it ships it: every record and the signature,
        // which is what the game reads for the title's metadata (0x34/0x35),
        // as a console serves the installed title's own.
        const std::uint32_t tmd_offset = static_cast<std::uint32_t>(tmds.size());
        tmds.insert(tmds.end(), tmd.begin(), tmd.end());
        // The card's contents' own TMD: the pack's header (the signature is
        // none of the card's to make) and the records of the files the
        // folder holds. The game lists and opens the contents from this one
        // (0x10/0x11/0x24), so its count is what can be played.
        const std::uint32_t card_offset = static_cast<std::uint32_t>(tmds.size());
        const std::size_t card_at = tmds.size();
        tmds.insert(tmds.end(), tmd.begin(), tmd.begin() + contents_at);
        // The signature is none of the card's to make, and the records that
        // follow it are not the ones it signed.
        std::memset(tmds.data() + card_at + 4, 0, header - 4);
        std::uint32_t served = 0;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t at = contents_at + static_cast<std::size_t>(i) * RTDLC_TMD_CONTENT_BYTES;
            const DlcContentChoice choice = choose_dlc_content(files, records[i]);
            const Fat32Entry* entry = choice.file;
            if (entry == nullptr) continue;
            if (choice.alternate != nullptr) {
                logf("DLC: %s/%s and %s name the same content: using %s because its explicit index wins\n",
                     dir.c_str(), entry->name.c_str(), choice.alternate->name.c_str(), entry->name.c_str());
            }
            // The file device prefix, title folder, separators and null
            // take 28 bytes in addition to the root and filename.
            if (dlc.root.size() + 28 + entry->name.size() > RTFS_PATH_BYTES) {
                error = "the pack's downloadable content " + dir + "/" + entry->name +
                        " is too far into the card for the game's file paths: move the pack closer to the card's root";
                return false;
            }
            tmds.insert(tmds.end(), tmd.begin() + at, tmd.begin() + at + RTDLC_TMD_CONTENT_BYTES);
            ++served;
            const std::uint64_t size = be64(tmd.data() + at + RTDLC_TMD_SIZE_IN);
            // The game reads a content to the size its TMD gives, as IOS
            // serves it. A shorter file would end inside those reads, so it
            // stops the launch; a longer one (a tool that kept the
            // decryption's padding) is served up to the TMD's size only.
            if (entry->size < size) {
                char sizes[64];
                std::snprintf(sizes, sizeof(sizes), " is %u bytes and its TMD says %llu",
                              static_cast<unsigned>(entry->size), static_cast<unsigned long long>(size));
                error = "the pack's downloadable content " + dir + "/" + entry->name + sizes +
                        ": the file is cut short, so the game could not read all of it";
                return false;
            }
            if (entry->size > size) {
                logf("DLC: %s/%s is %u bytes and the title's TMD says %llu: the bytes past the TMD's size are "
                     "not served\n",
                     dir.c_str(), entry->name.c_str(), static_cast<unsigned>(entry->size),
                     static_cast<unsigned long long>(size));
            }
        }
        if (served == 0) {
            error = "the pack's downloadable content folder " + dir +
                    " holds no <NNN>.bin or <content ID>.app content its TMD lists";
            return false;
        }
        tmds[card_at + count_at] = static_cast<std::uint8_t>(served >> 8);
        tmds[card_at + count_at + 1] = static_cast<std::uint8_t>(served);
        if (served != count) {
            logf("DLC: %s lists %u contents, the folder holds %u of them: those are served\n", tmd_path.c_str(),
                 static_cast<unsigned>(count), static_cast<unsigned>(served));
        }
        rtdlc_title title{};
        title.title = code;
        title.count = served;
        title.tmd_size = static_cast<std::uint32_t>(tmd.size());
        title.card_size = static_cast<std::uint32_t>(tmds.size() - card_at);
        title.tmd_offset = tmd_offset;
        title.card_offset = card_offset;
        // The game sees only card_size bytes. Filenames follow that TMD
        // privately, in the same order as its served content records.
        for (const DlcContentRecord& record : records) {
            const DlcContentChoice choice = choose_dlc_content(files, record);
            if (choice.file == nullptr) continue;
            const std::size_t name_at = tmds.size();
            tmds.resize(name_at + RTDLC_CONTENT_NAME_BYTES, 0);
            std::memcpy(tmds.data() + name_at, choice.file->name.data(), choice.file->name.size());
        }
        titles.push_back(title);
        // The game names its DLC title with the disc code's first letter
        // lowercased (sZJE for Rock Band 3), so a folder named in capitals
        // (SZJE) is that folder too: both spellings are served.
        const std::uint32_t lower = lower_first(title.title);
        if (lower != title.title) {
            title.title = lower;
            titles.push_back(title);
        }
    }
    if (titles.empty()) {
        error = "the pack's downloadable content folder " + base +
                " holds no <NNN>.bin or <content ID>.app content its title's TMD lists";
        return false;
    }
    if (titles.size() > RTDLC_MAX_TITLES) {
        logf("DLC: more than %u titles in %s: the rest are not served\n",
             static_cast<unsigned>(RTDLC_MAX_TITLES), base.c_str());
        titles.resize(RTDLC_MAX_TITLES);
    }
    dlc.titles = std::move(titles);
    dlc.tmd_bytes = std::move(tmds);
    dlc.enabled = true;
    out = std::move(dlc);
    logf("DLC: %u title(s) and %u bytes of title metadata and filenames staged from %s\n",
         static_cast<unsigned>(out.titles.size()), static_cast<unsigned>(out.tmd_bytes.size()), base.c_str());
    return true;
}
void RecordStateImage(const std::string& path, std::uint64_t size, std::uint64_t modified,
                      std::uint32_t content) {
    auto& image = state_card.image;
    image = {};
    image.field(content);
    image.list(path);
    image.field(size);
    image.field(modified);
}

void RecordStateGroups(const std::vector<std::uint8_t>& groups) {
    if (!state_requested) return;
    const auto start = gettime();
    state_card.fingerprint.list(groups);
    state_card.ticks += gettime() - start;
}

void SetLaunchExtras(LaunchExtras extras) {
    // Refresh the menu's list before any launch IOS reload. Asking libogc
    // to start USB again under a storage cIOS can break its disc reads.
    HidPadsPreload(true);
    state_requested = extras.wii_save_states;
    state_card = {};
    g_extras = std::move(extras);
}

const LaunchExtras& CurrentLaunchExtras() { return g_extras; }

void SetLaunchCrashLogs(bool crash_logs) { g_extras.crash_logs = crash_logs; }

void ReloadNetworkPadLayout() {
    const std::string cache = std::string(kNetworkControlsCache) + "/";
    if (!g_extras.gc_standin || g_extras.gc_standin_gamecube ||
        g_extras.gc_layout_pack.compare(0, cache.size(), cache) != 0)
        return;
    logf("GameCube controller layout: reading it again after the network copy\n");
    g_extras.gc_layout = LoadPadLayout(g_extras.game_id, g_extras.gc_standin_shape(), g_extras.gc_layout_pack,
                                       g_extras.gc_layout_swap, g_extras.gc_layout_contexts,
                                       g_extras.gc_layout_gestures);
}

bool TakeGcAdapterForGameCube(bool game_on_usb, std::int32_t& fd, std::uint32_t& version, std::int32_t& known_dev,
                              std::int32_t& ven_fd) {
    fd = -1;
    version = 0;
    known_dev = -1;
    ven_fd = -1;
    // Demo's made-up presses are for Wii games' test runs: a GameCube
    // game takes the adapter as On.
    if (g_extras.gc_adapter == GcAdapterMode::Demo) g_extras.gc_adapter = GcAdapterMode::On;
    // A GameCube game keeps the IOS it starts on. From the SD card that is
    // the menu's, and the game reads the card itself (runtime/gc): a disc
    // game's rules, no d2x reads. From the USB drive it is the d2x cIOS
    // the launch reloaded into, which reads the drive as for a USB Wii game.
    settle_gc_adapter(IOS_GetVersion(), game_on_usb ? 1 : 0, "the game", false);
    if (g_extras.gc_adapter != GcAdapterMode::On) {
        if (Settings().gc_adapter == "off") logf("GameCube adapter: off (the setting is Off)\n");
        return false;
    }
    std::string why;
    if (!take_adapter_handle(fd, version, known_dev, why)) {
        logf("GameCube adapter: off: %s\n", why.c_str());
        return false;
    }
    if (version == 5) ven_fd = open_usb_ven_for_game();
    return true;
}

bool LaunchPackKeepsSaves() { return g_extras.pack_keeps_saves; }

std::vector<std::string> TakeCardLog(bool& trouble) {
    trouble = false;
    std::uint8_t bytes[riftwii::kCardLogBytes] = {};
    FILE* f = std::fopen(kCardLogPath, "rb");
    if (f == nullptr) return {};
    const bool read = std::fread(bytes, 1, sizeof(bytes), f) == sizeof(bytes);
    std::fclose(f);
    riftwii::CardLog log;
    if (!read || !riftwii::parse_card_log(bytes, sizeof(bytes), log)) return {};
    // A game with no trouble that served a pack's DLC noted no event: its
    // ES counters still say whether the card answered.
    const bool es = log.es_requests != 0 || log.es_refused != 0 || log.es_short_reads != 0 ||
                    log.es_card_opens != 0 || log.es_learned != 0;
    if (log.events == 0 && !es) return {};
    trouble = riftwii::card_log_trouble(log);
    if (FILE* blank = std::fopen(kCardLogPath, "wb")) {
        static const std::uint8_t zeros[riftwii::kCardLogBytes] = {};
        std::fwrite(zeros, 1, sizeof(zeros), blank);
        std::fclose(blank);
    }
    return riftwii::describe_card_log(log);
}

bool is_wii_u() {
    static int known = -1;
    if (known < 0) {
        u32 contents = 0;
        known = ES_GetTitleContentsCount(0x0000000100000200ULL, &contents) >= 0 && contents > 0;
    }
    return known == 1;
}

// Return to RiftWii (Settings): a game's HOME Menu "Wii Menu" starts the
// RiftWii channel, which starts RiftWii. Two ways, both tried: d2x's own
// "return to" (ES ioctl 0xA1, as PatchNewReturnTo asks it) for a game under
// d2x, and the game's __OSLaunchMenu patched to load the channel's title
// (src/patching/returnto.cpp) for one under any IOS.
u64 return_title() {
    if (g_extras.return_to_menu) return 0;
    if (g_extras.return_to == 0 && Settings().return_to != "riftwii") return 0;
    const u64 title = g_extras.return_to != 0 ? g_extras.return_to : ChannelTitle();
    if (title == 0) {
        logf("Return to RiftWii: the RiftWii channel is not installed; the Wii Menu stays\n");
        return 0;
    }
    if ((title >> 32) != 0x00010001) {
        logf("Return to %08x-%08x: only 00010001 titles can be patched in; the Wii Menu stays\n",
             static_cast<u32>(title >> 32), static_cast<u32>(title));
        return 0;
    }
    return title;
}

// What a disc game asks d2x to return to: none for a code build started
// without RiftWii's extras, as the game's own patch (boot_after_unmount).
u64 disc_d2x_return_title() {
    const bool plain_code_build =
        launch_is_code_build() && g_extras.code_build_plain;
    return debug_off("returnto") || plain_code_build ? 0 : return_title();
}

// `stub`: 32 reserved bytes, above the game's arena or in low memory.
// True when the game's __OSLaunchMenu now starts `title`.
bool apply_return_to(const std::vector<MemoryRegion>& loaded, u64 title, std::uint32_t stub) {
    if (title == 0) return false;
    // With d2x's NAND emulation on, the patched game would look for the
    // channel's ticket in the emulated NAND, where it is not, and fall back
    // to a hot reset: the console restarts into the Wii Menu and d2x's
    // return title is lost with it. Left unpatched, the game asks for the
    // Wii Menu and d2x starts the channel instead (Dolphin's d2x build:
    // Deca Sports 2 from the SD card with its saves in sd:/nands/01).
    if (d2x_return_to_accepted(title) && d2x_nand_emulation_on()) {
        logf("Return to %08x-%08x: d2x has it; the game is not patched, as it would look for the channel in the "
             "emulated NAND and restart the console instead\n",
             static_cast<u32>(title >> 32), static_cast<u32>(title));
        return false;
    }
    std::vector<CodeSpan> spans;
    for (const MemoryRegion& r : loaded) spans.push_back(CodeSpan{reinterpret_cast<std::uint8_t*>(r.address), r.length, r.address});
    const ReturnToReport report =
        patch_return_to(spans, static_cast<std::uint32_t>(title), reinterpret_cast<std::uint8_t*>(stub), stub);
    if (report.patched) {
        DCFlushRange(reinterpret_cast<void*>(stub), 32);
        ICInvalidateRange(reinterpret_cast<void*>(stub), 32);
        if (stub == kLowReturnStub) {
            const std::uint32_t* words = reinterpret_cast<const std::uint32_t*>(stub);
            logf("Return to: the 32 bytes at 0x%08x are %08x %08x %08x %08x %08x %08x %08x %08x.\n",
                 stub, words[0], words[1], words[2], words[3], words[4], words[5], words[6], words[7]);
        }
        sync_regions(loaded);
    }
    logf("Return to %08x-%08x: game %s\n", static_cast<u32>(title >> 32), static_cast<u32>(title),
         report.describe().c_str());
    return report.patched;
}

// Test switches for a game that only fails on a console: settings.txt
// "debug_off = bca, fault, dolswitch, 480p, returnto, consoletype, prerun,
// closepart, identify, padmem2, netmem2, netaudio, startfile, prerunkeep,
// wpadlog, sdshare, reset, slotb, musicresume"
// turns those extras off one by one (PMEX Remix's SD files fail under
// RiftWii on a Wii but not under USB Loader GX with the same cIOS).
// padmem2 puts the pad code back below the MEM1 arena's top, for a game
// that turns out not to run code from MEM2 (riftwii/padplace.hpp); netmem2
// does so for netplay's code and the resident runtime's in a netplay game. netaudio
// skips set_sound_rate_for_netplay.
bool debug_off(const char* what) {
    const auto it = Settings().other.find("debug_off");
    if (it == Settings().other.end()) return false;
    const std::string& list = it->second;
    const std::size_t n = std::strlen(what);
    for (std::size_t at = 0; (at = list.find(what, at)) != std::string::npos; at += n) {
        const bool start = at == 0 || list[at - 1] == ',' || list[at - 1] == ' ';
        const bool end = at + n == list.size() || list[at + n] == ',' || list[at + n] == ' ';
        if (start && end) return true;
    }
    return false;
}

// The patch itself is in channel/common/keepaccess.c, shared with the
// channel installer, which makes the same reloads on its way back here.
bool keep_hardware_access(const char* who, keepaccess_change* change) {
    const int patched = keepaccess_for_next_ios(change);
    if (patched == KEEPACCESS_NO_ACCESS) {
        logf("%s: no AHBPROT access, IOS%d's ES left as it is\n", who, IOS_GetVersion());
        return false;
    }
    if (patched == KEEPACCESS_PROTECTION_ON) {
        logf("%s: IOS%d's memory protection did not turn off, its ES left as it is\n", who, IOS_GetVersion());
        return false;
    }
    logf("%s: IOS%d's ES %s\n", who, IOS_GetVersion(),
         patched > 0 ? "keeps hardware access on for the next IOS" : "check for hardware access not found");
    return patched > 0;
}

// The Wii Menu's play log, so the Message Board shows the game and how
// long it was played, as it does for a disc started from the Wii Menu.
// Written under the IOS running now (the game's may lack the patch); a
// failure only costs the entry. message_board = off in settings.txt skips
// it.
s32 write_play_file(const u8* buffer, u32 bytes) {
    alignas(32) static const char kPath[] = "/title/00000001/00000002/data/play_rec.dat";
    s32 fd = ISFS_Open(kPath, ISFS_OPEN_WRITE);
    if (fd == -106) {  // not there yet
        const s32 made = ISFS_CreateFile(kPath, 0, 3, 3, 3);
        fd = made < 0 ? made : ISFS_Open(kPath, ISFS_OPEN_WRITE);
    }
    if (fd < 0) return fd;
    const s32 r = ISFS_Write(fd, buffer, bytes);
    ISFS_Close(fd);
    return r;
}

// The name the pack's own opening.bnr gives, in the Wii's language (the
// IMET order is the Wii's language numbering), else English; its two
// lines joined. Empty without one.
std::string pack_banner_name(const std::array<std::string, 10>& names) {
    const s32 lang = CONF_GetLanguage();
    std::string name = lang >= 0 && lang < 10 && !names[static_cast<std::size_t>(lang)].empty()
                           ? names[static_cast<std::size_t>(lang)]
                           : names[1];
    std::replace(name.begin(), name.end(), '\n', ' ');
    return name;
}

void write_play_log(const DiscProbe& probe, const std::array<std::string, 10>& banner_names) {
    const auto off = Settings().other.find("message_board");
    if (off != Settings().other.end() && off->second == "off") return;
    // A pack with its own banner (a mod's own name, as a patched disc's
    // opening.bnr gives it) names it; the game's own name otherwise.
    std::string name = pack_banner_name(banner_names);
    if (name.empty()) {
        name = GameDisplayName(probe.header.game_id, probe.header.title.empty() ? probe.header.game_id
                                                                                : probe.header.title);
    }
    const u64 ticks = secs_to_ticks(static_cast<u64>(std::time(nullptr)) - kWiiEpochOffset);
    const std::vector<std::uint8_t> record = play_log_record(name, probe.header.game_id, ticks);
    alignas(32) static u8 buffer[kPlayLogBytes];
    std::memcpy(buffer, record.data(), sizeof buffer);
    s32 r = NandOpen();
    if (r >= 0) {
        // As for the Menu font (wii/main.cpp): a marker on the card while
        // IOS is patched, so a console the patch stops is not stopped at
        // every launch. Found at the next launch, the entry is skipped.
        constexpr const char* kTry = "sd:/riftwii/message_board_try.txt";
        if (FILE* f = std::fopen(kTry, "rb")) {
            std::fclose(f);
            std::remove(kTry);
            logf("Message Board: stopped RiftWii last time (%s was left); not written this time\n", kTry);
        } else {
            if (FILE* m = std::fopen(kTry, "wb")) std::fclose(m);
            {
                NandPermissionSession permissions("Message Board");
                r = write_play_file(buffer, sizeof buffer);
                if (r == -102 && permissions.IsOpen()) {
                    logf("Message Board: play_rec.dat was still refused (-102) with the NAND permission check open.\n");
                }
            }
            std::remove(kTry);
        }
    }
    if (r == static_cast<s32>(sizeof buffer)) {
        logf("Message Board: play log written (%s)\n", name.c_str());
    } else {
        logf("Message Board: play log not written (error %d under IOS%d)\n", r, IOS_GetVersion());
    }
    NandCloseAll();  // not left open for the game's IOS reload
}

// Wii netplay shares the host's save (docs/WIINETPLAY.md, section 6): two
// consoles with different saves split at the game's first read of them.
// What stops it, the same on every console since their packs and game
// match: a message, or null when the save can be shared.
static const char* netplay_save_refusal(FileDeviceOffReason file_device_off) {
    if (g_extras.code_build_in_image)
        return "RiftPlay can't share the host's save with a code build inside a disc image.";
    if (file_device_off == FileDeviceOffReason::PackExecutable)
        return "This pack's program can't be given the host's save, so RiftPlay can't start it.";
    if (!gx_patch_allowed(g_extras.game_id, GamePatchKind::RuntimeHooks))
        return "The game checks its own code (MetaFortress), so RiftPlay can't share the host's save.";
    return nullptr;
}

// RiftWii's netplay folder for the game (NetplaySaveFolder), emptied and
// filled with `bundle`, and served by the resident runtime whatever the
// game page's Saves choice is. The console's own save, on the Wii or the
// SD card, isn't opened.
// `ask_after`: a console whose player plays on the copy (a guest, or
// anyone in a Fresh room; not a watcher) leaves a note beside it, so the
// first Home screen after the game asks whether to keep that save
// (riftwii/netsavekeep.hpp).
static bool play_on_netplay_folder(const DiscProbe& probe, BootOptions& effective, const std::string& folder,
                                   const std::vector<std::uint8_t>& bundle, bool ask_after, std::string& error) {
    std::string why;
    // The note of an earlier session: the player hasn't said yet whether to
    // keep that save, or keeping it failed, so it isn't replaced. One made by
    // a launch of this same run that failed is about a save nobody played.
    static std::string noted_now;
    const std::string ask = netplay_ask_path(probe.header.game_id);
    if (!ask.empty() && ask != noted_now) {
        struct stat note;
        errno = 0;
        if (stat(ask.c_str(), &note) == 0) {
            error = "RiftPlay save: the save from your last RiftPlay game of this is still waiting. "
                    "Start RiftWii again to keep or delete it.";
            return false;
        }
        if (errno != ENOENT && errno != ENOTDIR) {
            error = "RiftPlay save: the SD card couldn't be read (" + ask + ").";
            return false;
        }
    }
    if (!UnpackNetSave(bundle.data(), bundle.size(), folder, own_save_data_dir(folder, probe.tmd.title_id), why)) {
        error = "RiftPlay save: " + why;
        return false;
    }
    if (!effective.savegame_dir.empty())
        logf("Netplay save: not %s, this console's own save for the game\n", effective.savegame_dir.c_str());
    effective.savegame_dir = folder;
    effective.savegame_own = true;
    effective.savegame_clone = false;
    effective.savegame_clone_empty = false;
    if (!effective.install_resident) {
        effective.install_resident = true;
        logf("Netplay save: the resident runtime serves the shared save\n");
    }
    logf("Netplay: this console plays on a copy of the shared save in %s. Its own save isn't opened.\n",
         folder.c_str());
    if (ask_after && !ask.empty()) {
        noted_now = ask;
        const std::string text = netplay_ask_text(probe.tmd.title_id);
        FILE* f = std::fopen(ask.c_str(), "wb");
        bool written = f != nullptr && std::fwrite(text.data(), 1, text.size(), f) == text.size();
        if (f != nullptr && std::fclose(f) != 0) written = false;
        if (written)
            logf("Netplay save: after the game, the Home screen asks whether to keep this save\n");
        else {
            // Played on without it, the save would be replaced next time
            // without a question.
            error = "RiftPlay save: " + ask + " couldn't be written to the SD card.";
            return false;
        }
    }
    return true;
}

// The game's netplay folder, or empty with `error` when it can't have one.
static std::string netplay_folder_for(const DiscProbe& probe, std::string& error) {
    const std::string folder = NetplaySaveFolder(probe.header.game_id);
    if (!folder.empty() && probe.tmd.title_id != 0) return folder;
    error = "RiftPlay can't make a save folder for this game.";
    return std::string();
}

// The Miis every console's game sees: the host's, from its own list or as
// they came with the save. Miis differ on every Wii, and a game that lists
// them puts the players at different places on each one (Wii Sports and Wii
// Play split at "Select a Mii").
static bool use_shared_miis(const std::uint8_t* list, std::size_t size, std::string& error) {
    unsigned count = 0;
    std::string why;
    if (!WriteSharedMiis(list, size, count, why)) {
        error = "RiftPlay: the host's Miis couldn't be used (" + why + ").";
        return false;
    }
    g_netplay_miis = true;
    logf("Netplay Miis: every console's game sees the host's %u Mii(s); no console's own Miis are changed\n", count);
    return true;
}

// The save with this console's Miis in front, to every other console.
static bool send_host_shared(WiinetSession& wiinet, const std::vector<std::uint8_t>& save, HostSaveNote note,
                             std::string& error) {
    const std::vector<std::uint8_t> miis = ReadOwnMiis();
    // A console without Miis still gives a one-byte list; an empty one is a
    // failure, which the others would only find after taking the save.
    const std::vector<std::uint8_t> bundle =
        miis.empty() ? std::vector<std::uint8_t>{} : wiinet_shared_join(miis, save);
    if (bundle.empty()) {
        error = "RiftPlay: there's no room in memory to send the save.";
        return false;
    }
    return send_wiinet_save(wiinet, bundle, note, error) && use_shared_miis(miis.data(), miis.size(), error);
}

// A pack that keeps its own save still needs the shared Miis.
static bool share_miis_only(WiinetSession& wiinet, bool host, std::string& error) {
    const std::vector<std::uint8_t> save = wiinet_empty_save();
    if (host) return send_host_shared(wiinet, save, HostSaveNote::Fresh, error);
    std::vector<std::uint8_t> bundle;
    if (!receive_wiinet_save(wiinet, wiinet_shared_join(ReadSharedMiis(), save), bundle, error)) return false;
    const std::uint8_t *miis = nullptr, *part_save = nullptr;
    std::size_t miis_size = 0, part_save_size = 0;
    if (!wiinet_shared_split(bundle.data(), bundle.size(), miis, miis_size, part_save, part_save_size)) {
        error = "RiftPlay: the host's Mii list was damaged.";
        return false;
    }
    return use_shared_miis(miis, miis_size, error);
}

// The host's side: the save its own game is about to use, sent to the
// guest and the watchers. It keeps playing on that save itself. A pack
// that keeps its own save is left alone, on every console.
static bool send_netplay_host_save(const DiscProbe& probe, BootOptions& effective, bool fresh,
                                   WiinetSession& wiinet, std::string& error) {
    // The room's "Save: Fresh": everyone, this console too, starts from no
    // save, in the game's netplay folder.
    if (fresh) {
        const std::string folder = netplay_folder_for(probe, error);
        if (folder.empty()) return false;
        const std::vector<std::uint8_t> bundle = wiinet_empty_save();
        logf("Netplay save: everyone starts from a fresh save (the room's choice)\n");
        return send_host_shared(wiinet, bundle, HostSaveNote::Fresh, error) &&
               play_on_netplay_folder(probe, effective, folder, bundle, true, error);
    }
    // Every console plays on the game's SD save. A host whose Saves leave the
    // game's save on the Wii uses the game's "SD, from Wii save" folder
    // instead, as that choice would.
    if (effective.savegame_dir.empty()) {
        const SaveOverride sd = resolve_save_override("separate", "", probe.header.game_id);
        if (sd.dir.empty() || probe.tmd.title_id == 0) {
            error = "RiftPlay can't make a save folder for this game.";
            return false;
        }
        effective.savegame_dir = sd.dir;
        effective.savegame_own = true;
        effective.savegame_clone = sd.clone;
        effective.savegame_clone_empty = sd.clone_into_empty;
        if (!effective.install_resident) {
            effective.install_resident = true;
            logf("Netplay save: the resident runtime serves the game's SD save\n");
        }
        logf("Netplay save: the host plays on the game's SD save in %s, not on the Wii's own\n", sd.dir.c_str());
    }
    const std::string data =
        effective.savegame_own ? own_save_data_dir(effective.savegame_dir, probe.tmd.title_id) : effective.savegame_dir;
    if (effective.savegame_own && !move_flat_saves(effective.savegame_dir, data, error)) return false;
    // prepare_savegame's own decision: a folder with no save yet (or a copy
    // cut short) would get the Wii's save copied in by the runtime. Under
    // netplay that copy is made now, so the host's save is on the SD card
    // before it is sent.
    // A card that didn't answer isn't a folder with no save: the copy would
    // go over the save that is there.
    const SaveFolderState save_state =
        save_folder_state(data, effective.savegame_clone, effective.savegame_clone_empty);
    if (save_state.unread) {
        error = "RiftPlay: the save folder " + data + " couldn't be read.";
        return false;
    }
    const bool copy_from_wii = save_state.clone;
    std::vector<std::uint8_t> bundle;
    std::string why;
    HostSaveNote note = HostSaveNote::SdSave;
    if (copy_from_wii) {
        if (!PackNandSave(probe.tmd.title_id, bundle, why)) {
            error = "RiftPlay: your Wii save for this game couldn't be read (" + why + ").";
            return false;
        }
        // The clone marker goes in first and comes out only once the copy is
        // whole, as the runtime's own copy does: a copy cut short (a full
        // card, a pulled one) is made again at the next launch rather than
        // played on and sent as it stands.
        const std::string marker = data + "/riftwii.cln";
        if (save_state.marked && !set_aside_cut_copy(data, error)) return false;
        if (!make_directories(data + "/.")) {
            error = "RiftPlay: the save folder " + data + " couldn't be made on the SD card.";
            return false;
        }
        if (FILE* f = std::fopen(marker.c_str(), "wb")) {
            std::fclose(f);
        } else {
            // Empty and unmarked it would be taken for a save next time.
            if (!save_state.existed || save_state.marked) rmdir(data.c_str());
            error = "RiftPlay: the save folder " + data + " couldn't be written to.";
            return false;
        }
        FAT_setAttr(marker.c_str(), ATTR_HIDDEN | ATTR_ARCHIVE);
        if (!CopyNetSaveInto(bundle.data(), bundle.size(), data, why)) {
            error = "RiftPlay: your Wii save couldn't be copied to the SD card (" + why + ").";
            return false;
        }
        if (unlink(marker.c_str()) != 0) {
            error = "RiftPlay: the copy of your Wii save in " + data + " couldn't be marked as finished.";
            return false;
        }
        effective.savegame_clone = false;
        effective.savegame_clone_empty = false;
        // Sent as the folder now holds it: a copy cut short may have left
        // files the Wii's save doesn't have, and the host plays on those too.
        bundle.clear();
        if (!PackSdSave(data, bundle, why)) {
            error = "RiftPlay: your SD save for this game couldn't be read (" + why + ").";
            return false;
        }
        if (bundle.size() == kNetSaveHeaderBytes) {
            logf("Netplay save: the game has no save on the SD card or the Wii, so everyone starts a new one\n");
            note = HostSaveNote::NoSaveYet;
        } else {
            note = HostSaveNote::CopiedFromWii;
        }
    } else {
        if (!PackSdSave(data, bundle, why)) {
            error = "RiftPlay: your SD save for this game couldn't be read (" + why + ").";
            return false;
        }
        logf("Netplay save: the game already has an SD save in %s; the host plays on it as it is\n", data.c_str());
    }
    return send_host_shared(wiinet, bundle, note, error);
}

// The language and TV shape the host's game will see, sent to every
// console with the host's pack list (docs/WIINETPLAY.md, section 7): the
// game's own choices, or the console's settings where RiftWii won't patch
// them. The setup check confirms it once the patches are in.
static NetGameSettings netplay_host_settings(const DiscProbe& probe) {
    NetGameSettings out;
    const bool plain = launch_is_code_build() && g_extras.code_build_plain;
    const std::string& id = probe.header.game_id;
    const int console_language = CONF_GetLanguage();
    int language = g_extras.language;
    if (language < 0 && !plain) language = resolve_disc_language(language, console_language, video_region_letter(probe));
    if (language < 0 || !gx_patch_allowed(id, GamePatchKind::Language)) language = console_language;
    if (language >= 0 && language <= 9) out.language = static_cast<std::uint8_t>(language);
    const bool forced = g_extras.aspect >= 0 && !plain && gx_patch_allowed(id, GamePatchKind::Aspect);
    out.aspect = forced ? static_cast<std::uint8_t>(g_extras.aspect)
                        : (CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? 1 : 0);
    return out;
}

// A new file for the freeze watch. One that holds a report the next start
// still has to read stays as it is. Without a report (at most the 32-byte note
// that the watch was installed) it is left over from a launch that failed.
static bool make_watch_file() {
    const s32 old = ISFS_Open(RTFAULT_WATCH_PATH, ISFS_OPEN_READ);
    if (old >= 0) {
        static fstats stats ATTRIBUTE_ALIGN(32) = {};
        const bool has_report = ISFS_GetFileStats(old, &stats) < 0 || stats.file_length > 32;
        ISFS_Close(old);
        if (has_report || ISFS_Delete(RTFAULT_WATCH_PATH) < 0) return false;
    }
    return ISFS_CreateFile(RTFAULT_WATCH_PATH, 0, 3, 3, 3) == 0;
}

// A guest or watcher gives its game the host's language and TV shape,
// over its own choices, and says when the picture won't fit its TV.
static void take_netplay_host_settings(const NetGameSettings& host) {
    g_netplay_settings = host;
    if (host.language != kNetSettingUnset) {
        if (g_extras.language != host.language)
            logf("Wii netplay: the game gets the host's language, %s\n", game_language_name(host.language));
        g_extras.language = host.language;
    }
    if (host.aspect != kNetSettingUnset) {
        if (g_extras.aspect != host.aspect)
            logf("Wii netplay: the game gets the host's TV shape, %s\n", host.aspect == 1 ? "16:9" : "4:3");
        g_extras.aspect = host.aspect;
        const bool own_wide = CONF_GetAspectRatio() == CONF_ASPECT_16_9;
        if ((host.aspect == 1) != own_wide) note_host_tv_shape(host.aspect == 1);
    }
    if (!host.any()) logf("Wii netplay: the host sent no language or TV shape; the game keeps this console's\n");
}

// Every console in a Wii netplay game must show the same number of pictures
// a second. Each update waits for every console's controls, so one console
// at 50 Hz would hold the others to 50 updates a second, and each 60 Hz one
// would show every fifth picture twice: a steady stutter. 60 Hz is the rate
// every console's TV takes (a PAL TV takes PAL 60, an NTSC TV can't show
// 50 Hz), so a game that would run at 50 Hz here runs at PAL 60 instead. A
// European game always gets PAL 60, even on a console set to 60 Hz: some
// pick their own 50 Hz modes whatever the console says, and then consoles
// with different settings would still differ.
static void netplay_use_60hz(const DiscProbe& probe) {
    VideoMode& mode = g_extras.video.mode;
    const char region = video_region_letter(probe);
    const bool pal_console = CONF_GetVideo() == CONF_VIDEO_PAL;
    const bool console_60hz = !pal_console || CONF_GetEuRGB60() > 0;
    bool may_run_50hz = false;
    switch (mode) {
    case VideoMode::Pal50: may_run_50hz = true; break;
    case VideoMode::System: may_run_50hz = !console_60hz; break;
    case VideoMode::Game: {
        const int standard = region_video_standard(region);
        may_run_50hz = standard == VI_PAL || (standard < 0 && !console_60hz);
        break;
    }
    default: break;  // NTSC, PAL 60, 480p and 240p all run at 60 Hz
    }
    if (!may_run_50hz) return;
    if (!gx_patch_allowed(probe.header.game_id, GamePatchKind::VideoModes)) {
        logf("Wii netplay: this game checks its own code, so its picture can't be switched to 60 Hz; if another "
             "console runs it at a different rate, the game will stutter\n");
        return;
    }
    // 480p stays 480p: RiftWii's 480p is already 60 Hz (EuRGB60's for a
    // European game). Only through a component cable with 480p on.
    const bool progressive = CONF_GetProgressiveScan() > 0 && VIDEO_HaveComponentCable();
    const VideoMode was = mode;
    mode = progressive ? VideoMode::Progressive : VideoMode::Pal60;
    logf("Wii netplay: the game runs at 60 Hz on this console (video mode %s instead of %s), as on every console "
         "in the game, so no console waits for a slower picture\n",
         to_string(mode), to_string(was));
}

// A guest's (or watcher's) side: the host's save, received in the setup,
// in the game's netplay folder.
static bool use_netplay_guest_save(const DiscProbe& probe, BootOptions& effective,
                                   WiinetSession& wiinet, std::string& error) {
    const std::string folder = netplay_folder_for(probe, error);
    if (folder.empty()) return false;
    const std::string data = own_save_data_dir(folder, probe.tmd.title_id);
    // Last session's copy, which the game may have saved to since: when it
    // is still the host's save, nothing needs sending.
    std::vector<std::uint8_t> copy;
    std::string why;
    struct stat st = {};
    if (stat(data.c_str(), &st) == 0 && !PackSdSave(data, copy, why)) {
        logf("Netplay save: last session's copy couldn't be read (%s); getting the host's\n", why.c_str());
        copy.clear();
    }
    std::vector<std::uint8_t> bundle;
    if (!copy.empty()) copy = wiinet_shared_join(ReadSharedMiis(), copy);
    if (!receive_wiinet_save(wiinet, std::move(copy), bundle, error)) return false;
    const std::uint8_t *miis = nullptr, *part_save = nullptr;
    std::size_t miis_size = 0, part_save_size = 0;
    if (!wiinet_shared_split(bundle.data(), bundle.size(), miis, miis_size, part_save, part_save_size)) {
        error = "RiftPlay: the host's save was damaged.";
        return false;
    }
    if (!use_shared_miis(miis, miis_size, error)) return false;
    bundle.erase(bundle.begin(), bundle.begin() + (part_save - bundle.data()));
    return play_on_netplay_folder(probe, effective, folder, bundle, wiinet.role != WNET_ROLE_WATCH, error);
}

static void drop_sd_save(BootOptions& options) {
    options.savegame_dir.clear();
    options.savegame_clone = false;
    options.savegame_clone_empty = false;
    options.file_device = false;
}

bool boot_game(const DiscProbe& probe, BootOptions options, std::string& error) {
    DiscLightActivity discLight;
    if (options.ctgpr) {
        // The native CTGP-R launch takes nothing of RiftWii's into the game
        // but CTGP-R itself: CTGP-R hooks the IPC functions the runtime
        // would, serves its files and saves itself, and patches the game. No
        // online server (online play stays off), no codes, no video or game
        // preferences, no in-game extras, no Return to RiftWii.
        options.install_resident = false;
        options.resident_gecko = false;
        options.replacements.clear();
        options.table_entries.clear();
        options.relocations.clear();
        options.memory_patches.clear();
        options.main_dol.clear();
        drop_sd_save(options);
        options.savegame_own = false;
        options.confirm_file_device = {};
        g_extras.server = WfcServer::Off;
        g_extras.wfc_domain.clear();
        g_extras.cheat_gct.clear();
        g_extras.cheat_count = 0;
        g_extras.code_builds.clear();
        g_extras.code_build_in_image = false;
        g_extras.code_list_start = 0;
        g_extras.code_list_end = 0;
        g_extras.pokes.clear();
        g_extras.wiird_debugger = false;
        g_extras.wiird_pause = false;
        g_extras.gc_adapter = GcAdapterMode::Off;
        g_extras.screenshots = false;
        g_extras.video = VideoSettings{};
        g_extras.region_video = false;
        g_extras.aspect = -1;
        g_extras.rumble_off = false;
        g_extras.speaker_off = false;
        g_extras.gc_standin = false;
        g_extras.gc_usb_classic = false;
        g_extras.region_strings = false;
        g_extras.language = -1;
        g_extras.gc_rumble_off = false;
        g_extras.return_to = 0;
        g_extras.restart_args.clear();
        g_vsd = VsdImage{};
        logf("CTGP-R: offline only; RiftWii's own extras stay out of the game\n");
    }
    // Use the probed ID even for headless/autorun callers that did not set
    // menu extras. Refuse a partial pack before any of its bytes are loaded.
    g_extras.game_id = probe.header.game_id;
    const char* refused = nullptr;
    if (!options.memory_patches.empty() && !gx_patch_allowed(g_extras.game_id, GamePatchKind::PackMemory))
        refused = "this pack's memory patches";
    else if ((!options.main_dol.empty() || !options.table_entries.empty() || !options.relocations.empty() ||
              !options.replacements.empty()) &&
             !gx_patch_allowed(g_extras.game_id, GamePatchKind::PackFiles))
        refused = "this pack's file or program replacements";
    else if (!g_extras.code_builds.empty() && !gx_patch_allowed(g_extras.game_id, GamePatchKind::Cheats))
        refused = "this code mod";
    else if (g_extras.code_build_in_image && !gx_patch_allowed(g_extras.game_id, GamePatchKind::VirtualSd))
        refused = "this virtual SD card";
    else if (di::has_partition_resolver() && !gx_patch_allowed(g_extras.game_id, GamePatchKind::RuntimeHooks))
        refused = "this RVZ image (try an ISO, WBFS or the disc)";
    else if ((options.install_resident || !options.savegame_dir.empty()) &&
             !gx_patch_allowed(g_extras.game_id, GamePatchKind::RuntimeHooks))
        refused = "the runtime needed for these files or saves (try saves on the console)";
    if (refused != nullptr) {
        error = std::string("the game checks its own code (MetaFortress), so RiftWii cannot start it with ") + refused +
                ". Turn off these changes and try again.";
        logf("Launch refused: %s\n", error.c_str());
        return false;
    }
    const std::uint32_t required = probe.tmd.required_ios();
    if (required == 0) {
        error = "the TMD does not name an IOS";
        return false;
    }
    logf("Booting %s with IOS%u\n", probe.header.game_id.c_str(), required);
    write_play_log(probe, options.banner_names);
    // RiiFS files have been copied to the card by the compile. Even when
    // this launch keeps IOS, the game must start its own network connection.
    NetStopForLaunch();
    BootOptions& effective = options;  // the caller's, moved in: no second copy
    // A selected code build is expected to use the card through the game's
    // own driver. Its deliberate lack of the file device needs no question.
    if (!g_extras.code_builds.empty() || g_extras.code_build_in_image) effective.confirm_file_device = {};
    FileDeviceOffReason file_device_off = FileDeviceOffReason::None;
    const int running_ios = IOS_GetVersion();
    // A pack whose main.dol is another program, not the game: the CTGP-R
    // Channel's launcher (CTGP Revolution 1.03's Riivolution XML), which
    // loads Mario Kart Wii itself later. The resident runtime hooks the
    // SDK's IPC functions in the executable the apploader loads; this one
    // has none, and what it loads next would not carry the hooks anyway.
    // A save redirect (and the file device) is dropped for it and the
    // program starts; file replacements cannot be served, so those fail.
    if (effective.install_resident && !effective.main_dol.empty()) {
        std::string why;
        if (!executable_has_ipc(effective.main_dol, why)) {
            const bool files = !effective.table_entries.empty() || !effective.relocations.empty() ||
                               !effective.replacements.empty() || di::has_partition_resolver();
            if (files) {
                error = "this pack replaces main.dol with a program RiftWii can't hook (" + why +
                        "), so its file replacements can't be served" +
                        (di::has_partition_resolver() ? " (and an RVZ game needs them)" : "");
                return false;
            }
            logf("main.dol: the pack's executable is not a game RiftWii can hook (%s); it starts without the "
                 "resident runtime%s\n",
                 why.c_str(),
                 effective.savegame_dir.empty() ? ""
                                                : ", and the save stays on the console (NAND) instead of the SD card");
            effective.install_resident = false;
            effective.resident_gecko = false;
            drop_sd_save(effective);
            file_device_off = FileDeviceOffReason::PackExecutable;
            logf("Riivolution's \"file\" device is off: the pack's main.dol cannot be hooked\n");
        }
    }
    // Judged under the running IOS: with the adapter on, the game keeps it
    // (below). Not for CTGP-R: a plugged-in USB pad would switch the adapter
    // back on, keep the IOS for it and leave its handle open in a game that
    // has no pad hook to use it.
    if (!options.ctgpr) settle_gc_adapter(running_ios, di::frag_device(), "the game", false);
    // Games on IOS57 start under it even when the runtime needs the card:
    // Just Dance 2014 goes black under IOS58 (on a tester's Wii U, with a
    // save-only pack and with a files-only one) and runs under IOS57, which
    // reads the card too. Older IOSes keep the rule above (they may not
    // read SDHC cards). `sd_launch_ios` in settings.txt overrides it:
    // `game` reloads for every game, `menu` never does.
    const auto sd_ios = Settings().other.find("sd_launch_ios");
    const std::string sd_ios_setting = sd_ios != Settings().other.end() ? sd_ios->second : std::string();
    // A game that reads a USB keyboard (City Folk) gets the IOS it asks for
    // when that one has the keyboard driver, never IOS58, which has none
    // (Dolphin: City Folk under IOS58 found no /dev/usb/kbd, under IOS38 it
    // opened it). Kept off the three rules below that keep the running IOS.
    const bool keyboard_ios = !effective.preserve_current_ios && running_ios != static_cast<int>(required) &&
                              game_uses_usb_keyboard(probe.header.game_id) &&
                              ios_has_usb_keyboard(static_cast<int>(required)) &&
                              !ios_has_usb_keyboard(running_ios >= 200 ? d2x_base(running_ios) : running_ios) &&
                              sd_ios_setting != "menu";
    const bool reload_for_sd =
        sd_ios_setting == "game" || (sd_ios_setting != "menu" && required == 57) || keyboard_ios;
    if (keyboard_ios) {
        logf("Starting IOS%u for the game: it reads a USB keyboard, which IOS%d has no driver for\n", required,
             running_ios);
    } else if (!effective.preserve_current_ios && running_ios != static_cast<int>(required) &&
        needs_resident_sd(effective) && reload_for_sd) {
        logf("Starting IOS%u for the game although the runtime needs the SD card (%s)\n", required,
             sd_ios_setting == "game" ? "sd_launch_ios = game" : "IOS57 games run under it");
    } else if (!effective.preserve_current_ios && running_ios != static_cast<int>(required) &&
        needs_resident_sd(effective)) {
        // The selected packages/save mode were resolved through this very
        // card under the running IOS, so it is a proven-good SD driver for
        // the handoff. Keep it and report the title's requested IOS in low
        // memory, as the existing USB-image path already does.
        effective.preserve_current_ios = true;
        logf("Keeping IOS%d for resident SD access; reporting IOS%u to the game\n", running_ios, required);
    }
    // A code build starts the way the launcher Project+ and the mods built
    // on it ship (MinimaLauncher: REX's and P+EX Remix's SD loaders) starts
    // it: under IOS58, reporting the game's IOS to it (Dolphin's log: it
    // launches IOS58, then writes IOS36 at 0x3140 and 0x3188). Under IOS36,
    // as the disc asks, REX went to a black screen on a tester's Wii U
    // (2610-412). A cIOS the menu runs on is kept the same way.
    if (!effective.preserve_current_ios && running_ios != static_cast<int>(required) &&
        !keyboard_ios && !g_extras.code_builds.empty() && (running_ios == 58 || running_ios >= 200)) {
        effective.preserve_current_ios = true;
        logf("Keeping IOS%d for the code build, as its own launcher does; reporting IOS%u to the game\n",
             running_ios, required);
    }
    if (gx_patch_allowed(g_extras.game_id, GamePatchKind::RuntimeHooks) &&
        !effective.preserve_current_ios && running_ios != static_cast<int>(required) && !keyboard_ios &&
        g_extras.gc_adapter != GcAdapterMode::Off && usb_hid_present()) {
        // The adapter needs /dev/usb/hid, which the IOS a game asks for
        // often lacks (IOS36 has none); the running one has it.
        effective.preserve_current_ios = true;
        logf("Keeping IOS%d for the GameCube adapter; reporting IOS%u to the game\n", running_ios, required);
    }
    // A burned disc read through d2x (its DVD-ROM mode, bit 0): the burn
    // has no BCA either, and d2x answers the same way.
    std::uint32_t d2x_mode = 0;
    std::string no_d2x;
    const bool burned = di::frag_device() == 0 && !di::has_partition_resolver() && MenuCiosSlot() != 0 &&
                        di::probe_d2x(d2x_mode, no_d2x) && (d2x_mode & 1u) != 0;
    if (burned) logf("Disc: a burned disc, read through d2x's DVD-ROM mode\n");
    if (di::frag_device() != 0 || di::has_partition_resolver() || burned) {
        // An image has no drive to answer the BCA read; d2x answers from
        // its bytes 0x100-0x13F, usually zero in images made from a dump.
        // A game that checks it (New Super Mario Bros. Wii) stops minutes
        // into play, so the runtime answers as a retail disc does.
        std::uint8_t bca[RT_BCA_BYTES];
        std::string why;
        bool retail = di::read_bca(bca, why);
        // Only the start is fixed; the last bytes hold disc data.
        for (std::uint32_t i = 0; retail && i <= RT_BCA_MARK; ++i) {
            if (bca[i] != (i == RT_BCA_MARK ? 1u : 0u)) retail = false;
        }
        if (retail) {
            logf("BCA: the image has a retail one\n");
        } else {
            // Answered by the resident runtime when it goes in anyway,
            // else by the small crash blob (wii/hooks/faulthook.hpp): the
            // runtime alone takes some 100 KB of the game's memory, which
            // Super Smash Bros. Brawl does not have to spare.
            logf("BCA: %s; answered with a retail one\n", why.empty() ? "the image has none" : why.c_str());
            effective.retail_bca = true;
        }
    }
    RvzResidentOptions rvz;
    // A network RVZ's own connection and IOS network handle are the game's
    // only once the launch hands over (close_share_reads); every failure
    // return before that gives them back, or a retry from the menu would
    // open another of each.
    struct ShareStreamGuard {
        RvzResidentOptions& rvz;
        ~ShareStreamGuard() { release_share_stream(rvz); }
    } share_stream_guard{rvz};
    WiinetConfig wiinet_cfg;
    if (!read_wiinet_config(wiinet_cfg, error)) return false;
    WiinetSession wiinet;
    struct WiinetSessionGuard {
        WiinetSession& session;
        ~WiinetSessionGuard() {
            // Only a launch that failed gets here: a started game never returns.
            LogRoomTraffic();
            close_wiinet_session(session);
            release_wiinet_plugin("the Wii netplay launch stopped");
        }
    } wiinet_guard{wiinet};
    if (di::has_partition_resolver()) {
        // An RVZ game: the apploader's reads come from the card, which an
        // IOS reload would take away, and the game's from the runtime.
        if (!rvz_resident_options(rvz, error)) return false;
        if (!effective.install_resident) {
            effective.install_resident = true;
            logf("RVZ game: the resident runtime serves its reads\n");
        }
        if (!effective.preserve_current_ios) {
            effective.preserve_current_ios = true;
            logf("Keeping IOS%d for the RVZ on the SD card; reporting IOS%u to the game\n", running_ios, required);
        }
    }
    // A code build inside an image (rex_.raw) can't share the SD card with
    // the resident runtime yet (below). When the runtime is there only for
    // the save redirect (saves on the SD card that d2x's NAND emulation
    // didn't take), the redirect is dropped and the save stays on the
    // console, as for a main.dol RiftWii can't hook; a tester's REX failed
    // with no pack picked at all.
    if (g_extras.code_build_in_image && effective.install_resident && !effective.savegame_dir.empty()) {
        const bool pack_needs_runtime = !effective.table_entries.empty() || !effective.relocations.empty() ||
                                        !effective.replacements.empty() || effective.resident_gecko ||
                                        di::has_partition_resolver();
        if (!pack_needs_runtime) {
            logf("Saves: the save stays on the console (NAND), not in %s: the code build inside %s reads the SD "
                 "card itself, which RiftWii's save code can't share with it yet\n",
                 effective.savegame_dir.c_str(), g_extras.code_build_image.c_str());
            effective.install_resident = false;
            drop_sd_save(effective);
        }
    }
    DlcOptions dlc;
    if (!prepare_dlc(effective, dlc, error)) return false;
    if (wiinet_cfg.enabled) {
        if (options.ctgpr) {
            logf("Wii netplay: off: the native CTGP-R launch takes none of RiftWii's extras.\n");
            error = "This game can't be played online.";
            return false;
        }
        // What every console must apply alike: the packs and choices, the
        // patched files with the packs' memory patches and executable, the
        // codes (riftwii/netplaypacks.hpp), the served DLC layout, and the
        // game itself (disc ID and revision).
        std::uint32_t files = NetPackMemoryPrint(effective.memory_patches, effective.netplay_files);
        files = net_pack_hash(effective.main_dol.data(), effective.main_dol.size(), files);
        if (dlc.enabled) {
            files = net_pack_hash_word(0x444C4300u, files);
            files = net_pack_hash(dlc.root.data(), dlc.root.size(), files);
            files = net_pack_hash_word(static_cast<std::uint32_t>(dlc.tmd_bytes.size()), files);
            files = net_pack_hash(dlc.tmd_bytes.data(), dlc.tmd_bytes.size(), files);
        }
        NetPackList pack_list = LaunchNetPacks(effective.netplay_packs, files, g_extras);
        net_pack_add(pack_list, NetPackKind::Game, probe.header.game_id, probe.header.version);
        g_netplay_settings = NetGameSettings{};
        g_netplay_miis = false;
        if (wiinet_cfg.role == 1) {
            pack_list.settings = netplay_host_settings(probe);
            g_netplay_settings = pack_list.settings;
            logf("Wii netplay: every console's game gets this one's language (%s) and TV shape (%s)\n",
                 pack_list.settings.language == kNetSettingUnset ? "unknown"
                                                                 : game_language_name(pack_list.settings.language),
                 pack_list.settings.aspect == 1 ? "16:9" : "4:3");
        }
        const NetPackCheck packs(pack_list, wiinet_cfg.local_port);
        if (!open_wiinet_session(wiinet_cfg, packs, wiinet, error)) return false;
        wiinet.pack_files = std::move(effective.netplay_media);
        g_extras.watch_file_ready = false;
        // Leave only a single open/write/close for the game's exit hook.
        if (NandOpen() >= 0) {
            ISFS_CreateDir("/shared2/riftwii", 0, 3, 3, 3);
            ISFS_CreateFile(WNET_STATS_PATH, 0, 3, 3, 3);
            if (game_records_freezes(g_extras.game_id) && g_extras.crash_logs)
                g_extras.watch_file_ready = make_watch_file();
            NandClose();
        }
        if (wiinet_cfg.role != 1) take_netplay_host_settings(wiinet.host_settings);
        netplay_use_60hz(probe);
        if (!effective.preserve_current_ios) {
            effective.preserve_current_ios = true;
            logf("Keeping IOS%d for Wii netplay; reporting IOS%u to the game\n", running_ios, required);
        }
        if (!wiinet.seat_note.empty()) {
            const char* note_tr = wiinet.seat_note_tr.empty() ? wiinet.seat_note.c_str() : wiinet.seat_note_tr.c_str();
            ProgressNote(note_tr, wiinet.seat_note.c_str());
        }
        // Every console starts from the host's save (docs/WIINETPLAY.md,
        // section 6): the host sends it, and a guest or watcher plays on a
        // throwaway copy, never on its own; with the room's Save: Fresh,
        // everyone starts from none. Two different saves split the game at
        // its first read of them.
        const bool host = wiinet_cfg.role == 1;
        if (LaunchPackKeepsSaves()) {
            logf("Netplay save: the pack keeps its own save, so each console plays on its own and the game may not "
                 "stay in step\n");
            if (!share_miis_only(wiinet, host, error)) return false;
        } else if (const char* refusal = netplay_save_refusal(file_device_off)) {
            error = refusal;
            return false;
        } else if (host) {
            if (!send_netplay_host_save(probe, effective, wiinet_cfg.fresh_save, wiinet, error)) return false;
        } else if (!use_netplay_guest_save(probe, effective, wiinet, error)) {
            return false;
        }
    }
    SavegameOptions savegame;
    ProgressStage(effective.savegame_dir.empty() ? "Getting the game ready" : "Preparing the save", 60);
    if (!effective.savegame_dir.empty() && !prepare_savegame(probe, effective, savegame, error)) return false;
    savegame.clone_room = state_requested && effective.savegame_clone;
    if (effective.savegame_dir.empty() && effective.install_resident && dlc.enabled) {
        // A pack whose only redirect is its downloadable content has no save
        // folder, but the card log is still made: a tester's problem report
        // then says whether the card answered it.
        if (write_blank_cardlog()) {
            if (!remount_sd("creating the card log", error)) return false;
            resolve_cardlog_sector(savegame);
        }
    }
#ifdef RIFTWII_TEST_BUILD
    struct stat marker;
    if (effective.file_device && g_extras.code_builds.empty() &&
        stat("sd:/riftwii/test/filedevice_off", &marker) == 0 && S_ISREG(marker.st_mode) && marker.st_size == 0) {
        effective.file_device = false;
        file_device_off = FileDeviceOffReason::TestSwitch;
        logf("Riivolution's \"file\" device is off: a test switch\n");
    }
#endif
    if (effective.install_resident && effective.file_device && !g_extras.code_builds.empty()) {
        // A code build (Project+) reads the SD card itself, through the
        // game's own SD driver; the runtime holding the card open for the
        // file device (a Riivolution pack's) would stand in its way.
        logf("Riivolution's \"file\" device is off: %s reads the SD card itself\n", g_extras.code_builds.c_str());
        file_device_off = FileDeviceOffReason::CodeBuild;
    } else if (effective.install_resident && effective.file_device) {
        // The save redirect's volume carries the root too; without one,
        // the root's own.
        std::string why;
        if (savegame.enabled || resolve_sd_directory("sd:/", savegame.volume, why)) {
            savegame.file_device = true;
        } else {
            logf("Riivolution's \"file\" device is off: %s\n", why.c_str());
            file_device_off = FileDeviceOffReason::CardRoot;
        }
    }
    if (dlc.enabled && !savegame.file_device) {
        // In words a player can act on: a pack whose own code has the card
        // used to stop on the technical "file device" message.
        if (file_device_off == FileDeviceOffReason::CodeBuild) {
            error = "the pack's own code uses the SD card itself, so RiftWii can't serve the pack's downloadable "
                    "content at the same time: turn the pack's code off (or the choice that adds its downloadable "
                    "content) and start again";
        } else {
            error = "the pack's downloadable content needs RiftWii to keep the game connected to the SD card, and "
                    "this launch can't";
            if (file_device_off == FileDeviceOffReason::PackExecutable) {
                error += ": RiftWii couldn't connect the pack's program to the SD card";
            } else if (file_device_off == FileDeviceOffReason::CardRoot) {
                error += ": RiftWii couldn't find the SD card's main folder";
            } else if (file_device_off == FileDeviceOffReason::TestSwitch) {
                error += ": a test switch turned off SD card access for packs";
            }
        }
        return false;
    }
    // No resident runtime and no reason above: the packs change only memory
    // values (60 fps, widescreen) and have no files on the card, so they
    // never wanted the file device and are not asked (DeepSeek on #668).

    prepare_restart_request(effective);

    // Code builds inside the virtual SD card (sd.raw): the image served to
    // the game as its SD card by the virtual SD card blob, which needs the
    // card or d2x's USB device (and so the running IOS) at the handoff.
    // Not with packs yet: the resident runtime reads the same card (a save
    // redirect alone was dropped above).
    g_vsd = VsdImage{};
    if (g_extras.code_build_in_image) {
        std::string why;
        if (effective.install_resident) {
            error = "code builds inside " + g_extras.code_build_image + " don't work together with Riivolution packs yet";
            return false;
        }
        if (!find_vsd_image(g_extras.code_build_image, g_vsd, why)) {
            error = "the virtual SD card: " + why;
            return false;
        } else {
            logf("Virtual SD card: %s (%u sectors, %u piece(s)) for %s\n", g_vsd.path.c_str(), g_vsd.sectors,
                 static_cast<unsigned>(g_vsd.extents.size()), g_extras.code_builds.c_str());
            if (!effective.preserve_current_ios && running_ios != static_cast<int>(required)) {
                effective.preserve_current_ios = true;
                logf("Keeping IOS%d for the virtual SD card; reporting IOS%u to the game\n", running_ios, required);
            }
        }
    }

    // Some launches give up the card before the game code is available.
    // Explain known conflicts while the tester can still get a log.
    if (state_requested) {
        WiiStateOptions choice;
        choice.enabled = true;
        choice.riftplay = wiinet.active;
        choice.code_build = options.ctgpr || !g_extras.code_builds.empty();
        choice.cheats = !g_extras.cheat_gct.empty();
        choice.virtual_sd = g_vsd.enabled;
        choice.card_busy = sd_held_by_d2x_fat();
        if (const char* reason = wii_state_refusal(g_extras.game_id, choice)) {
            logf("Wii states: %s\n", reason);
            state_requested = false;
        }
    }
    if (state_requested && effective.install_resident && (dlc.enabled || rvz.on_net)) {
        logf("Wii states: open files from downloadable content or a network share cannot be checked.\n");
        state_requested = false;
    }
    if (state_requested && effective.install_resident) {
        std::uint32_t oversized = 0;
        state_card.sector = state_file_sector(state_card.existing, oversized, state_card.history);
        report_state_actions(nullptr, state_card.history);
        if (oversized > RTSTATE_REPLY_BYTES)
            logf("Wii states: the previous launch needed a larger reply buffer.\n");
        if (!state_card.sector) {
            logf("Wii states: the state file could not be prepared on the card%s%s.\n",
                 state_card.problem.empty() ? "" : ": ", state_card.problem.c_str());
            state_requested = false;
        } else {
            logf("Wii states: the shared file starts at sector %u, in %u piece(s).\n", state_card.sector,
                 static_cast<unsigned>(state_card.runs.size()));
        }
    }
    // The menu's music ends here, while the log is still open to say so,
    // when the game's IOS is loaded next: no audio across a reload. With
    // the running IOS kept it plays on while the game is loaded, until
    // RiftWii shuts down for it: the game's memory is below RiftWii and
    // above its heap (kLoaderStart, mem::kMem1Ceiling), the decoder's is
    // RiftWii's own, and nothing up to then masks the audio's interrupts.
    if (!effective.preserve_current_ios) LaunchMusicEnd("the game's IOS is loaded next");
    // Said now, while boot.log is open: a reload closes it below, before
    // boot_after_unmount gets to the GameCube controllers.
    log_standin_skipped(launch_is_code_build(), game_clears_mem1_top(probe.header.game_id),
                        game_runs_no_mem2_code(probe.header.game_id),
                        !gx_patch_allowed(probe.header.game_id, GamePatchKind::RuntimeHooks));
    // The pad code's plugin while the card is still RiftWii's: a reload
    // takes the card, and the build a game takes is known only once it is
    // loaded (fetch_pad_build). Not for CTGP-R: it takes no pad code
    // (plan_game_extras is skipped for it), and the plugin would only sit in
    // the arena through the handover.
    const PadsPluginForLaunch pads_plugin(LaunchMayTakePadCode(options.ctgpr != nullptr || wiinet.active));
    // Everything IOS holds for us dies with a reload: the Wii Remote stack
    // (which also saves its pairings to NAND on shutdown, so it must go
    // while IPC is still alive), the log, DI and the SD card. With the
    // running IOS kept, the card and the log stay (release_card_and_log).
    release_wii_remotes();
    SavePlayerOrderAfterShutdown();
    std::string ignored;
    di::close_partition(ignored);
    di::close();
    if (effective.preserve_current_ios) {
        g_card_live_for_log = true;
    } else {
        LogClose();
        fatUnmount("sd:");
        sd_interface()->shutdown();
    }

    boot_after_unmount(probe, effective, savegame, dlc, rvz, wiinet, required, file_device_off, error);
    if (reload_terminal_failure()) return false;
    if (g_card_live_for_log) {
        g_card_live_for_log = false;  // failed before the card was released: it and the log are still up
    } else if (effective.preserve_current_ios && sd_held_by_d2x_fat()) {
        // d2x's NAND emulation still has the card: the launch's session
        // has d2x let go of it first (TakeCardBackFromD2x).
    } else if (effective.preserve_current_ios) {
        // The preserved IOS may own a USB virtual disc. Reacquiring all
        // default devices could interfere with it, so recover only SD/log.
        if (fatMountSimple("sd", sd_interface())) {
            LogReopen();
        } else {
            error += "; additionally could not remount SD after USB boot failure";
        }
    } else {
        fatInitDefault();  // give the caller its card back so it can log this
    }
    if (!error.empty()) logf("Boot failed: %s\n", error.c_str());
    return false;
}

bool boot_channel(ChannelBootFiles files, std::string& error) {
    DiscLightActivity discLight;
    // Before anything can return: wii/main.cpp reads the refusal after a
    // failed channel launch, and an early return here (a section in the
    // loader's way) is never the pads plugin's (CodeRabbit on #593).
    pads_plugin_forget_refusal();
    g_extras.game_id = files.game_id;
    NetStopForLaunch();
    const DolHeader& dol = files.program.dol;
    const bool system_fallback = !files.emu_nand.empty() && !running_in_dolphin() && !debug_off("identify");
    bool loader_compatible = true;
    // Every section goes below this loader, in MEM1: it is copied while
    // RiftWii still runs from 0x80A00000 up, its heap above that. Nothing
    // RiftWii writes after the copy (low memory, the code handler, the way
    // back) lies at or above kChannelProgramStart.
    for (std::size_t i = 0; i < kDolSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (!s.used()) continue;
        const char* where = nullptr;
        if (s.address < kChannelProgramStart) where = "in the Wii's low memory";
        else if (s.address >= kMem2Start) where = "in MEM2, where RiftWii's loader does not load programs";
        // Its end too, not only its start: a channel on an emulated NAND
        // is a plain file on the card, and a section running past MEM1
        // faulted in the copy (BUG-14). Compared without adding.
        else if (s.address >= kMem1End || s.size > kMem1End - s.address) where = "running past the end of MEM1";
        else if (overlaps_loader(s.address, s.size)) where = "where RiftWii itself is";
        if (where == nullptr) continue;
        char text[160];
        std::snprintf(text, sizeof text, "its program (content %u, %s) loads at 0x%08x, %s",
                      static_cast<unsigned>(files.program.index), files.program.format.c_str(),
                      static_cast<unsigned>(s.address), where);
        error = text;
        if (!system_fallback) return false;
        logf("Wii channels: RiftWii's loader is skipped because %s; trying the Wii's own launch instead.\n", text);
        loader_compatible = false;
        error.clear();
        break;
    }
    const std::string code = files.game_id.substr(0, 4);
    std::string order;
    for (int ios : files.ios_order) order += (order.empty() ? "IOS" : ", IOS") + std::to_string(ios);
    logf("Wii channels: %s will try %s: content %u (%s)%s, entry 0x%08x; it asks for IOS%u and will try this IOS order: %s\n",
         files.game_id.c_str(), loader_compatible ? "RiftWii's loader first" : "the Wii's own launch",
         static_cast<unsigned>(files.program.index), files.program.format.c_str(),
         files.program.past_loader ? " (past its boot loader)" : "", dol.entry,
         static_cast<unsigned>(files.required_ios), order.empty() ? "the running one" : order.c_str());
    if (files.ios_order.empty()) files.ios_order.push_back(IOS_GetVersion());

    // Resolve the installed RiftWii channel before NAND emulation changes
    // which titles ES sees. The same target is used for the later patch.
    const u64 return_to = debug_off("returnto") || !allow_game_patch(GamePatchKind::ReturnTo, "Return to RiftWii")
                              ? 0 : return_title();
    // Under the emulation of the whole NAND, the way back (the game's "Wii
    // Menu", which d2x and the patched OSReturnToMenu turn into the return
    // title) starts that title from the emulated NAND. One made for a WAD
    // never had it: a vWii fell back to the Wii U's menu. It is copied in
    // from the Wii now, while the real NAND is still the one ES reads.
    if (return_to != 0 && !files.emu_nand.empty()) {
        const unsigned high = static_cast<unsigned>(return_to >> 32);
        const unsigned low = static_cast<unsigned>(return_to);
        std::string copy_error;
        if (files.emu_nand.compare(0, 4, "sd:/") != 0) {
            logf("Return to %08x-%08x: the emulated NAND %s is not on the SD card, so the channel is not copied "
                 "there; if it is missing, \"Wii Menu\" cannot return to it.\n",
                 high, low, files.emu_nand.c_str());
        } else if (copy_return_channel_to_emu_nand(files.emu_nand, return_to, copy_error)) {
            logf("Return to %08x-%08x: the channel is in %s, where the game will look for it.\n", high, low,
                 files.emu_nand.c_str());
        } else {
            logf("Return to %08x-%08x: the channel could not be copied to %s because %s; \"Wii Menu\" from the game "
                 "may not return to it.\n",
                 high, low, files.emu_nand.c_str(), copy_error.c_str());
        }
    }
    // Every launch from an emulated NAND, with or without a return copy: an
    // ownership list or a shared-content list a failed replacement left only
    // in its .riftwii-old copy is put back first. If one can't be, the game
    // waits: ES would give its saves to the wrong owner, or find none of the
    // shared contents its titles use.
    if (!files.emu_nand.empty()) {
        // Where the next start finds the game's play log (play time, #642); the card is d2x's after this.
        PlayTimeLaunchNand(files.emu_nand);
        struct SystemList {
            const char* path;
            const char* what;
        };
        const SystemList lists[] = {
            {"/sys/uid.sys", "title ownership list"},
            {"/shared1/content.map", "shared-content list"},
        };
        for (const SystemList& list : lists) {
            const std::string file = files.emu_nand + list.path;
            const std::string backup = file + ".riftwii-old";
            struct stat info;
            if (stat(file.c_str(), &info) == 0 || stat(backup.c_str(), &info) != 0) continue;
            if (std::rename(backup.c_str(), file.c_str()) == 0) {
                logf("Wii channels: %s was put back from its backup.\n", file.c_str());
            } else {
                error = std::string("the emulated NAND's ") + list.what + " (" + file +
                        ") could not be restored from its backup; check the SD card";
                return false;
            }
        }
    }

    // Said now, while boot.log is open: with d2x's NAND emulation the card
    // can stay d2x's after the reloads below, and the log with it. A
    // channel is never a code build.
    log_standin_skipped(false, game_clears_mem1_top(files.game_id), game_runs_no_mem2_code(files.game_id),
                        !gx_patch_allowed(files.game_id, GamePatchKind::RuntimeHooks));
    // As for a disc game: the Wii Remotes, the log and the card go before
    // each reload kills their handles; the card comes back after it, for
    // the log, until the jump.
    release_wii_remotes();
    SavePlayerOrderAfterShutdown();
    ProgressStage("Starting the game's IOS", 62);
    bool card = true;
    bool identified = false;
    // How many IOSes reached ES_Identify and were refused: the ES wording
    // of the error only when every one tried was.
    std::size_t identify_refusals = 0;
    D2xNandMountFailures mount_failures;
    // Whether the game runs in d2x's NAND emulation (not just asked for).
    bool emulated = false;
    // After d2x let go of the card: libfat and boot.log back on it, as
    // after an IOS reload (release_d2x_saves only clears the hold).
    const auto card_again = [&] {
        if (card || sd_held_by_d2x_fat()) return;
        card = fatMountSimple("sd", sd_interface());
        if (card) LogReopen();
        else logf("Wii channels: the SD card could not be mounted again after d2x let go of it (boot.log ends here)\n");
    };
    // The pad code's plugin while the card is still RiftWii's: each try
    // below reloads IOS, and d2x's NAND emulation may keep the card.
    ForgetGcPortCheck();  // a channel's start looks at the GameCube ports once, here
    const PadsPluginForLaunch pads_plugin(pads_may_be_wanted());
    std::string attempts;
    const auto note_attempt = [&attempts](const std::string& line) {
        if (!attempts.empty()) attempts += "; ";
        attempts += line;
    };
    // Try every IOS with extras first. Only after none started it does the
    // Wii's own launch get a fresh d2x mount on each usable IOS. Neither
    // stock IOS nor a view read from the real NAND can serve these titles.
    // The Wii's launch only needs the title ID; its loader is not subject
    // to the memory limits of a program copied while RiftWii still runs.
    const int first_pass = loader_compatible ? 0 : 1;
    for (int pass = first_pass; pass < (system_fallback ? 2 : 1) && !identified; ++pass) {
        const bool system_launch = pass == 1;
        if (system_launch) {
            logf("Wii channels: RiftWii's loader did not start the game on any IOS; trying the Wii's own launch under d2x's NAND emulation, without RiftWii's extras.\n");
            // Nor is it told the Aspect ratio picked for it.
            SetTvShapeForWiiGame(classify_channel(files.title_id).kind == ChannelKind::VirtualConsole);
        }
        for (int ios : files.ios_order) {
            if (ios >= 0 && ios < 256 && mount_failures.ios[ios]) {
                logf("Wii channels: IOS%d is skipped because d2x already failed to mount the SD card in this launch.\n", ios);
                continue;
            }
            LogClose();
            fatUnmount("sd:");
            fatUnmount("usb:");
            sd_interface()->shutdown();
            std::string why;
            const ReloadResult reload = reload_ios(ios, why, system_launch);
            if (reload == ReloadResult::Terminal) {
                error = why;
                return false;
            }
            // A reload that did not happen leaves the FAT module holding the card
            // when the emulation came on last time: libfat stays off it until a
            // release or a reload that works clears the hold.
            card = !sd_held_by_d2x_fat() && fatMountSimple("sd", sd_interface());
            if (card) LogReopen();
            if (reload == ReloadResult::NotInstalled || reload == ReloadResult::Failed) {
                logf("Wii channels: IOS%d could not be started: %s\n", ios, why.c_str());
                note_attempt("IOS" + std::to_string(ios) + " could not start (" + why + ")");
                continue;
            }
            // Only when the card came back: boot.log is on it.
            if (card) {
                logf("Wii channels: IOS%d rev %d runs now (%s); the SD card and boot.log are back%s\n", IOS_GetVersion(),
                     IOS_GetRevision(),
                     reload == ReloadResult::AlreadyRunning
                         ? "it was running already"
                         : ("reloaded for this try: " + last_reload_detail()).c_str(),
                     files.emu_nand.empty() ? "" : ", next d2x's NAND emulation");
            }
            // After this try's reload, before ES_Identify marks a title as
            // running, and while boot.log still has the card.
            prepare_d2x_return_to(return_to);
            // A channel of an emulated NAND runs in it: d2x serves the whole
            // NAND from the folder, as that NAND's own system menu would see it
            // (its shared contents and system files as well as the title's own
            // paths and saves). With the emulation on, the card is d2x's: libfat
            // and boot.log stay off it from here (the lines go on screen).
            bool emulating = false;
            if (!files.emu_nand.empty()) {
                std::string emu_error;
                bool card_back = card;
                emulating = enable_d2x_saves(files.emu_nand, emu_error, D2xNandScope::WholeNand, &card_back,
                                             &mount_failures);
                card = card_back;
                if (!emulating) {
                    logf("Wii channels: on IOS%d rev %d, no NAND emulation of %s: %s\n", IOS_GetVersion(),
                         IOS_GetRevision(), files.emu_nand.c_str(), emu_error.c_str());
                    note_attempt("IOS" + std::to_string(IOS_GetVersion()) + ": NAND emulation: " + emu_error);
                    // A refused emulation can still leave the FAT module holding
                    // the card. It lets go now (it writes out what it holds), as
                    // after an ES refusal, so the next IOS reload finds the
                    // card's FAT whole; a channel started without emulation needs
                    // the card back, and this IOS is passed over when it cannot.
                    const bool released = release_d2x_saves();
                    if (!debug_off("identify")) continue;
                    if (!released) {
                        note_attempt("IOS" + std::to_string(IOS_GetVersion()) + ": d2x kept the SD card");
                        continue;
                    }
                    card_again();
                    logf("Wii channels: debug_off: started without the NAND emulation\n");
                }
            }
            // ES runs the game as its own title, as when the system starts it:
            // its saves (/title/.../data) and its files are its own.
            if (system_launch) {
                // The loader either failed on all IOSes or cannot copy this
                // program. Keep the NAND mounted and get its ticket view now.
                // Reloading the title's stock IOS here would lose the copied NAND.
                NandCloseAll();
                std::string system_error;
                LaunchMusicEnd("the Wii starts the channel from the copied NAND");
                StopDiscLight();
                TvShapeLeave();
                launch_emulated_channel_with_system(files.title_id, system_error);
                discLight.Restart();  // a returned system launch failed; try the next IOS
                logf("Wii channels: on IOS%d, %s.\n", IOS_GetVersion(), system_error.c_str());
                note_attempt("IOS" + std::to_string(IOS_GetVersion()) + ": " + system_error);
                release_d2x_saves();
                continue;
            }
            std::string attempt;
            const s32 result = identify_channel(files.title_id, files.certs, files.tmd, files.ticket,
                                                files.ticket_synthetic, emulating, attempt);
            note_attempt(attempt);
            if (result >= 0) {
                identified = true;
                emulated = emulating;
                break;
            }
            ++identify_refusals;
            // The next try reloads IOS, which ends the FAT module with whatever
            // it still holds in its file system cache. It is told to unmount
            // first (0xF1), so it writes that out while it still runs and the
            // reload finds the card's FAT whole.
            // Also when the emulation was refused but the module kept the card
            // (release does nothing when d2x holds nothing).
            release_d2x_saves();
        }
    }
    if (!attempts.empty()) logf("Wii channels: the IOS tried, and what each said: %s\n", attempts.c_str());
    // Test switch (debug_off = identify): Dolphin's ES, like Nintendo's
    // IOSes, keeps ES_Identify to the Wii Menu, so the rest of the start
    // can only be tried there with the game running as RiftWii.
    if (!identified && debug_off("identify") && !sd_held_by_d2x_fat()) {
        card_again();
        logf("Wii channels: debug_off: started without ES running it as its own title (its saves may not open)\n");
        identified = true;
    }
    if (!identified) {
        // What each IOS said, so a NAND emulation that never came on is
        // not reported as ES refusing the title.
        const bool all_refused = !files.ios_order.empty() && identify_refusals == files.ios_order.size();
        error = all_refused ? "ES would not run it as its own title on any IOS tried"
                            : "it could not be started on any IOS tried";
        if (!attempts.empty()) error += " (" + attempts + ")";
        // The card back for the failure's log, unless d2x still has it.
        if (!card && !sd_held_by_d2x_fat() && fatMountSimple("sd", sd_interface())) LogReopen();
        return false;
    }

    // Read back ES's identity instead of inferring it from Identify's
    // return code. Use a fresh FS handle so its permissions are those of
    // the newly identified title, not a handle opened before Identify.
    alignas(32) u64 active_title = 0;
    const s32 title_result = ES_GetTitleID(&active_title);
    alignas(32) char data_dir[ISFS_MAXPATH] = {};
    const s32 data_result = ES_GetDataDir(files.title_id, data_dir);
    NandCloseAll();
    s32 data_read = data_result;
    u32 data_entries = 0;
    if (data_result >= 0) {
        data_read = NandOpen();
        if (data_read >= 0) data_read = ISFS_ReadDir(data_dir, nullptr, &data_entries);
        NandCloseAll();
    }
    logf("Wii channels: ES reports title %08x-%08x (result %d, %s); data directory lookup %d, read %d.\n",
         static_cast<unsigned>(active_title >> 32), static_cast<unsigned>(active_title), title_result,
         title_result >= 0 && active_title == files.title_id ? "matches the game" : "does not confirm the game",
         data_result, data_read);

    // The game reads its contents through ES by index (the N64 Virtual
    // Console its ROM as content 5), never by path: one ES can't open stops
    // it at that read, with nothing on screen. Each needed content is opened
    // and closed again here, so a problem report names the missing one (an
    // emulated NAND copied without it, a shared content the Wii lacks). Only
    // logged: the game is started either way.
    TmdContents tmd_contents;
    std::string tmd_error;
    if (title_result >= 0 && active_title == files.title_id &&
        parse_tmd_contents(files.tmd.data(), files.tmd.size(), tmd_contents, tmd_error)) {
        std::string unopened;
        for (std::uint16_t index : required_content_indexes(tmd_contents)) {
            const s32 content = ES_OpenContent(index);
            if (content >= 0) {
                ES_CloseContent(content);
                continue;
            }
            if (!unopened.empty()) unopened += ", ";
            unopened += std::to_string(index) + " (" + std::to_string(content) + ")";
        }
        if (unopened.empty()) {
            logf("Wii channels: ES opens all %u contents the game needs.\n",
                 static_cast<unsigned>(required_content_indexes(tmd_contents).size()));
        } else {
            logf("Wii channels: ES could not open content %s; the game is likely to stop when it reads it.\n",
                 unopened.c_str());
        }
    }

    // Settings > GameCube adapter, with the rules a disc game gets, judged
    // under the IOS the game now runs on (on a Wii U, IOS 58 or a d2x on
    // base 58). An emulated NAND is d2x's to read while the game runs;
    // a debug start without the emulation reads nothing through d2x.
    const int nand_device = !emulated ? 0 : files.emu_nand.compare(0, 4, "usb:") == 0 ? 1 : 2;
    settle_gc_adapter(IOS_GetVersion(), nand_device, "the emulated NAND", true);

    // Before the program, which may start at 0x80003400; put back if the
    // launch fails.
    StarterLeftovers starter_leftovers;
    // The program, section by section. Its BSS is cleared by the game's
    // own start-up code, as on a disc.
    ProgressStage("Loading the game", 70);
    std::vector<MemoryRegion> loaded;
    for (std::size_t i = 0; i < kDolSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (!s.used()) continue;
        void* to = reinterpret_cast<void*>(s.address);
        std::memcpy(to, files.dol.data() + s.offset, s.size);
        DCFlushRange(to, s.size);
        ICInvalidateRange(to, s.size);
        loaded.push_back(MemoryRegion{s.address, s.size});
    }
    files.dol.clear();
    files.dol.shrink_to_fit();
    logf("Memory for the game: MEM2 arena 0x%08x-0x%08x, MEM2 end 0x%08x, IPC buffer 0x%08x-0x%08x (IOS%d)\n",
         read32(0x80003124), read32(0x80003128), read32(0x80003120), read32(0x80003130), read32(0x80003134),
         IOS_GetVersion());

    // The extras a disc game gets (wii/hooks): the GameCube adapter,
    // screenshots, the crash recorder and the Wii Remote log, planned the
    // same way. A channel has no FST: its BI2 goes at the top of MEM1,
    // with the arena and blobs below it, above this loader and
    // any of the program that loads past it (channel_extras_floor). Their
    // state goes at the bottom of the MEM2 arena, as for a disc. Nothing
    // goes into low memory, where the program may start (0x80003400).
    // Code builds (Project+ and its kind) are disc games, so a channel is
    // never one.
    const bool gx_protected = !gx_patch_allowed(files.game_id, GamePatchKind::RuntimeHooks);
    const bool clears_mem1_top = game_clears_mem1_top(files.game_id);
    const std::uint32_t loader_end = reinterpret_cast<std::uint32_t>(SYS_GetArena1Hi());
    const std::uint32_t bi2_address = channel_bi2_address(dol, loader_end);
    const std::uint32_t channel_arena_top = bi2_address != 0 ? bi2_address : kMem1End;
    if (bi2_address != 0) {
        // The skipped NAND boot program normally supplies BI2. Keep this
        // replacement above the arena and every extra, outside the DOL,
        // BSS and this loader's live memory.
        std::memset(reinterpret_cast<void*>(bi2_address), 0, kChannelBi2Bytes);
        DCFlushRange(reinterpret_cast<void*>(bi2_address), kChannelBi2Bytes);
        logf("Wii channels: a zeroed BI2 is reserved at 0x%08x (%u bytes).\n", bi2_address, kChannelBi2Bytes);
    } else {
        logf("Wii channels: no room for BI2 above the program and loader; its pointer will be zero.\n");
    }
    GameExtras extras;
    const bool adapter_wanted = g_extras.gc_adapter != GcAdapterMode::Off && !gx_protected && !clears_mem1_top;
    ExtrasContext extras_context;
    extras_context.arena1_hi = channel_arena_top;
    extras_context.arena2_lo = read32(0x80003124);
    extras_context.mem1_floor = channel_extras_floor(dol, loader_end);
    extras_context.gc_adapter =
        prepare_gc_pads(dol, adapter_wanted, gx_protected, g_extras.gc_standin && !clears_mem1_top,
                        g_native_home && !clears_mem1_top, {}, {}, false, extras.pad);
    // Its code from the pads plugin while the card is still RiftWii's
    // (a channel is never a code build).
    // Refused before the adapter's handle was taken (pads_plugin_usable), or
    // by the copy itself.
    const bool refused_early = pads_plugin_stopped_launch();
    if (refused_early) error = pads_plugin_refusal();
    if (refused_early || (extras_context.gc_adapter && !fetch_pad_build(extras.pad, false, error))) {
        // d2x's NAND emulation holds the card for the game: it lets go now
        // (writing out what it holds), as after a refused start, and the
        // card comes back for the failure's log and the restart. If d2x
        // won't let go, RiftWii stays off the card until IOS is reloaded.
        if (emulated) release_d2x_saves();
        card_again();
        return false;
    }
    // The Wii's own ports only: the menu's adapter session goes now that the
    // pad code is fetched (prepare_gc_pads).
    if (extras_context.gc_adapter && extras.pad.no_usb) close_adapter_session();
    if (!extras_context.gc_adapter) release_pads_plugin();
    extras_context.gx_protected = gx_protected;
    extras_context.clears_mem1_top = clears_mem1_top;
    {
        // A channel is never a code build, and one that clears MEM1's top
        // takes no adapter (adapter_wanted).
        PadPlaceInput place_input;
        place_input.runs_no_mem2_code = game_runs_no_mem2_code(files.game_id);
        place_input.mem1_asked = debug_off("padmem2");
        extras_context.pad_place = choose_pad_place(place_input);
        if (extras_context.gc_adapter && extras_context.pad_place == PadPlace::Mem1)
            logf("GameCube adapter: its code below the MEM1 arena's top, as before: %s\n",
                 place_input.mem1_asked ? "debug_off = padmem2" : "the game runs no code from MEM2");
    }
    plan_game_extras(dol, extras_context, extras);
    const std::uint32_t arena1_top = extras.arena1_hi(channel_arena_top);
    const std::uint32_t arena2_low = extras.arena2_lo(extras_context.arena2_lo);
    logf("Wii channels: the game's MEM1 arena ends at 0x%08x, the extras taking %u KB above it (they may use "
         "0x%08x-0x%08x); its MEM2 arena starts at 0x%08x, the extras taking %u KB below it\n",
         arena1_top, whole_kb(channel_arena_top - arena1_top), extras_context.mem1_floor, channel_arena_top, arena2_low,
         whole_kb(arena2_low - extras_context.arena2_lo));

    // Low memory as the system leaves it for a game (as boot_after_unmount
    // writes it for a disc), with the title's ID in the place of a disc's
    // and no disc magic, partition or FST.
    std::memset(reinterpret_cast<void*>(kMem1Start), 0, 0x40);
    std::memcpy(reinterpret_cast<void*>(kMem1Start), files.game_id.data(), std::min<std::size_t>(files.game_id.size(), 6));
    store32(0x80000020, 0x0D15EA5E);  // boot magic
    store32(0x80000024, 1);           // version
    store32(0x80000028, 0x01800000);  // MEM1 size
    if (!running_in_dolphin() || mem::TestConsoleTypeAsWii()) store32(0x8000002C, 1 + (read32(0xCC00302C) >> 28));
    store32(0x800000EC, 0x81800000);  // debug monitor location
    store32(0x800000F0, 0x01800000);  // simulated memory size
    store32(0x800000F4, bi2_address);
    store32(0x800000F8, 0x0E7BE2C0);  // bus clock
    store32(0x800000FC, 0x2B73A840);  // CPU clock
    // The MEM1 arena ends below BI2 and the lowest of the extras' blobs.
    store32(0x80000034, arena1_top);
    store32(0x80003110, arena1_top);
    std::memcpy(reinterpret_cast<void*>(0x80003180), code.data(), std::min<std::size_t>(code.size(), 4));
    // The first byte is the SDK's application type: 0x81 for a channel.
    // The skipped channel boot program would supply this, not disc type 0x80.
    store32(0x80003184, 0x81000000);
    store32(0x8000318C, 0);  // ordinary NAND launch, no inherited launch code
    store32(0x80003194, 0);
    store32(0x80003198, 0);
    std::memset(reinterpret_cast<void*>(0x80001000), 0, 0x300);  // libogc's exception stubs, as for a disc
    DCFlushRange(reinterpret_cast<void*>(kMem1Start), 0x3400);
    ICInvalidateRange(reinterpret_cast<void*>(0x80001000), 0x300);
    // The IOS the channel asked for, as a disc game is told it (Error #002:
    // a game built with a newer SDK stops when the IOS it finds is not the
    // one it asked for, as a cIOS in another slot is; a tester's Liight
    // did so). Uncached and after the flush, as for a disc: 0x3140 is
    // IOS's own field.
    // IOS_GetVersion reads 0x3140 too: capture the actual slot before the
    // compatibility write, or the log falsely reports an IOS reload.
    const int channel_ios = IOS_GetVersion();
    const int channel_ios_revision = IOS_GetRevision();
    if (files.required_ios != 0) {
        const u32 pretended = (static_cast<u32>(files.required_ios) << 16) | (read32(0x80003140) & 0xFFFF);
        write32(0x80003140, pretended);
        write32(0x80003188, pretended);
        logf("Wii channels: keeping IOS%d rev %d; reporting IOS%u to the game, with channel application type 0x81.\n",
             channel_ios, channel_ios_revision, static_cast<unsigned>(files.required_ios));
    }
    // The MEM2 arena starts above the extras' state. IOS's own field, like
    // 0x3140: uncached, after the flush.
    if (extras.any()) write32(0x80003124, arena2_low);
    const char region = code.size() == 4 ? code[3] : 'E';
    configure_video_for_game(region);

    // The game page's extras, in the order a disc game gets them: the
    // picture and language, the game's settings, the cheats, the hooks,
    // the online server, the way back. The card stays up for the log and
    // the border note.
    g_card_live_for_log = card;
    apply_video(loaded, false, g_extras.language);
    std::vector<CodeSpan> spans;
    for (const MemoryRegion& r : loaded)
        spans.push_back(CodeSpan{reinterpret_cast<std::uint8_t*>(r.address), r.length, r.address});
    {
        GxReport gx;
        unsigned changed = apply_game_preferences(region, spans, gx);
        if (!allow_game_patch(GamePatchKind::Fix480p, "480p fix")) {
            // The reason was logged above.
        } else if (debug_off("480p")) logf("Game fixes: debug_off: no 480p fix\n");
        else if (gx_fix_480p(spans, gx)) ++changed;
        for (const std::string& note : gx.notes) logf("Game fixes: %s\n", note.c_str());
        if (changed) {
            sync_regions(loaded);
        }
    }
    apply_wpad_probe_test(loaded, spans, gx_protected, false, extras.wlog);
    // Channels use the low-memory stub. Leave the full cheat area available
    // when the return setting or debug switch leaves that stub unused.
    const ReturnStubPlan return_plan = plan_return_stub(arena1_top, return_to != 0, true);
    const std::string codes_refused = channel_codes_refusal(files.program);
    const bool wants_handler = !g_extras.cheat_gct.empty() || g_extras.wiird_debugger;
    bool codes_first = false;  // run the codes once before the channel starts
    if (wants_handler && !codes_refused.empty()) {
        logf("Codes are off: %s\n", codes_refused.c_str());
    } else if (wants_handler) {
        std::string why;
        std::vector<MemoryRegion> keep_out;
        extras.add_ranges(keep_out, false);
        bool debugger_handler = false;
        if (!install_cheats(loaded, {}, keep_out, why, return_plan.code_list_end, g_extras.code_list_start != 0,
                            &debugger_handler, MemoryRegion{dol.bss_address, dol.bss_size})) {
            logf("Codes are off: %s\n", why.c_str());
        } else {
            codes_first = codes_run_first(debugger_handler, false);
        }
    }
    install_game_extras(extras);
    apply_debug_crash(dol);
    if (g_extras.server != WfcServer::Off && allow_game_patch(GamePatchKind::Wfc, "Online server"))
        ApplyWfc(loaded, g_extras.server, g_extras.wfc_domain, g_extras.game_id, 0);

    // Back to RiftWii: the stub in the room a code build's uses (below
    // 0x80003000, past the code handler, which no game's OS touches).
    apply_return_to(loaded, return_to, return_plan.address);
    install_wpad_log_last(extras);

    ProgressStage("Starting the game", 100);
    logf("Wii channels: handing over to %s\n", files.game_id.c_str());
    TvShapeLogNext();
    release_card_and_log();
    settime(secs_to_ticks(static_cast<u64>(std::time(nullptr)) - kWiiEpochOffset));
    // The adapter's spans and the ledger of RiftWii's writes into the game,
    // onto the stack while the heap is still this loader's
    // (note_pad_before_codes and keep_pad_after_codes, around the codes' run).
    PadKeep pad_keep = pad_keep_of(extras.pad, extras.ledger);
    const CodeLedger code_ledger = extras.ledger;
    // The last moment for the menu's music, as for a disc game: libogc
    // shuts down next, and the game then takes the DSP.
    LaunchMusicEnd("the game starts next");
    starter_leftovers.game_takes_over();
    TvShapeGameStarts();  // nothing can fail from here on
    LogCardGone();
    SYS_ResetSystem(SYS_SHUTDOWN, 0, 0);
    // libogc clears this field during shutdown, as in the disc path.
    store32(0x800000F4, bi2_address);
    DCFlushRange(reinterpret_cast<void*>(0x800000E0), 32);
    dolboot_system_call_vector();
    if (codes_first && !debug_off("prerun")) {
        note_pad_before_codes(pad_keep);
        run_codes_before_game();
        // The adapter's hooks need MEM2 mapped for code and their memory as
        // it was before the codes; out again where a code changed it.
        keep_pad_after_codes(pad_keep, code_ledger);
    }
    reinterpret_cast<void (*)()>(dol.entry)();
    error = "the game's entry point returned";
    return false;
}

}  // namespace riftwii::wii

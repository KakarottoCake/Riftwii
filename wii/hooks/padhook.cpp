// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2017 Alex Chadwick (wup-028-bslug) <https://github.com/Chadderz121/wup-028-bslug>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "padhook.hpp"
#include "hidpads.hpp"

#include <gccore.h>
#include <malloc.h>
#include <ogc/cache.h>
#include <ogc/ipc.h>
#include <ogc/machine/processor.h>
#include <ogc/usb.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "boot.hpp"
#include "hidsession.hpp"
#include "i18n.hpp"
#include "ios_reload.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "memlimits.hpp"
#include "mem1tail.h"
#include "pad_hook.h"
#include "rtgcwii.h"
#include "pentablet.h"
#include "plugins.hpp"
#include "progress.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/cheats.hpp"
#include "riftwii/hbmsearch.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/mempatch.hpp"
#include "riftwii/osrestart.hpp"
#include "riftwii/padseg.hpp"
#include "riftwii/plugin_api.h"
#include "riftwii/plugin_pads.h"
#include "riftwii/symsearch.hpp"
#include "riftwii_pad_sizes.h"
#include "rtgcad.h"
#include "rtrestart.h"
#include "skin.hpp"

namespace riftwii::wii {
namespace {

constexpr std::uint32_t kMem2ArenaEndField = 0x80003128;
// The game's arena bounds in low memory, checked at install and after the
// codes' run (riftwii::pad_arenas_clear).
constexpr std::uint32_t kArena1HiField = 0x80000034;
constexpr std::uint32_t kOsArena1HiField = 0x80003110;
constexpr std::uint32_t kMem2ArenaStartField = 0x80003124;
// The top of MEM2 where a code build's pad code goes (under the game's MEM2
// end, 0x93400000 or 0x935e0000 by IOS, less RiftWii's other blocks: the
// runtime's and the virtual SD card's data and the pad code itself, a few
// hundred KB at most, far from the 4 MB below 0x93400000 this leaves): a
// code writing anywhere here is reason to copy the spare build.
constexpr std::uint32_t kMem2NearTop = 0x93000000;
constexpr std::uint32_t kMem2End = 0x94000000;
// A constant: boot.cpp writes the bus clock to 0x800000F8 only at the handover, after this is planned (read there,
// a launch from the RiftWii channel got 0, leaving the adapter's timeouts at a few microseconds and its ports empty).
constexpr std::uint32_t kBusClock = 0x0E7BE2C0;  // the time base runs at a quarter of it
constexpr unsigned kScratchRegister = 12;             // pad_entry.S's jump back
constexpr std::uint32_t kNop = 0x60000000;
// The way back (#224): the combo held as long as in GameCube games
// (runtime/gc's leave_hold), and the quiet a save needs before it goes.
// The quiet is over twice the longest gap between writes measured inside
// a save in Dolphin: 0.418 s in Super Smash Bros. Brawl's first save
// (28,874 calls over 11 s), 0.244 s in Mario Kart Wii's.
constexpr std::uint32_t kLeaveHoldMs = 2000;
constexpr std::uint32_t kSaveQuietMs = 1000;
// The HOME Menu (#224 part 1), from the same hold. HOME is held on the
// stand-in long enough for a Virtual Console game, which opens its menu on
// a HOME held half a second (Cruis'n USA, Bomberman Hero, Dr. Mario Online
// Rx in Dolphin, 25 Oct). The menu then gets two seconds to open (Brawl
// builds it for 20 frames first); after that the game has refused, mid-save
// or loading, showing its crossed-out HOME icon. It counts as closed once
// HBMCalc has not run for a while (it runs through the closing animation).
constexpr std::uint32_t kHomePressMs = 600;
// Before it presses HOME, the stand-in is there with nothing pressed for a
// moment: Naruto Shippuden: Clash of Ninja Revolution III takes no new
// press on the frame a controller appears, and so never opened its menu
// on a HOME held from the start (9 Nov, Dolphin).
constexpr std::uint32_t kHomeAnnounceMs = 200;
constexpr std::uint32_t kHomeWaitMs = 2000;
constexpr std::uint32_t kHomeLingerMs = 300;
// A GameCube controller as a Classic Controller (#587): how long its port
// may report nothing (a wireless pad's dropped reports) before the game
// hears the controller left.
constexpr std::uint32_t kGcwiiGraceMs = 500;
// The Wii Remote + Nunchuk form's pointer stays shown this long after the
// C-stick last moved it, then hides (games that hide the cursor when
// nothing points still do).
constexpr std::uint32_t kGcwiiPointerShowMs = 2000;
// A game that reads WPAD itself and hasn't read the stand-in since it was
// told of it hears "connected" again after this long (rtgcwii_retell).
constexpr std::uint32_t kGcwiiRetellMs = 1000;
// The stand-in's shake steps every this many ms: a half-swing of about
// 2.5 frames, as Dolphin's 15 Hz shake measures (rtgcwii.shake_flip).
constexpr std::uint32_t kGcwiiShakeFlipMs = 40;
// v5 serves 16 handles, picked by the open mode: libogc's USB takes 0 and
// fakemote (a cIOS module) 15. 0 is tried first (free once libogc's USB
// is shut down; a Wii U's IOS 58 answered nothing on 1), then 1. v4
// ignores it.
constexpr int kHidHandles[2] = {0, 1};
// A USB HID module that does not answer (a Wii U's d2x cIOS never
// returned from opening /dev/usb/hid with an adapter plugged in) turns
// the adapter off instead of hanging the launch.
constexpr unsigned kHidTimeoutMs = 1500;

char g_hid_path[] ATTRIBUTE_ALIGN(32) = "/dev/usb/hid";
// libogc's other v5 USB device: when /dev/usb/hid answers no version, it
// uses this one (the same v5 requests), and so does the adapter here. Two
// testers' Wii Us: /dev/usb/hid gave GetVersion -4 on IOS 58 and d2x 251,
// while the menu, on libogc's handles, had the adapter.
char g_ven_path[] ATTRIBUTE_ALIGN(32) = "/dev/usb/ven";
const char* g_usb_path_used = "/dev/usb/hid";
// The buffers of our own USB requests, in MEM2 as libogc's (its IPC heap):
// with them in MEM1 a Wii U's IOS answered -4 to every request that has
// one (GetVersion, the device list, on hid and ven alike), while the
// ones without a buffer went through, and libogc's own USB worked a
// moment later on the same IOS. Taken once (usb_buffers).
constexpr std::size_t kVersionBytes = 32;
constexpr std::size_t kOwnListBytes = 0x180;
std::uint32_t* g_version_out = nullptr;
std::uint32_t* g_own_list = nullptr;
volatile bool g_async_done = false;
volatile s32 g_async_result = 0;
bool g_hid_stuck = false;  // a request timed out: /dev/usb/hid is left alone from then on
bool g_hid_v4 = false;     // usb_hid_is_v4: v5's GetVersion is not asked

s32 on_async(s32 result, void*) {
    g_async_result = result;
    g_async_done = true;
    return 0;
}

// Waits for the reply of a request just submitted (`submitted` is what
// the submit returned). False on a timeout: the request stays with IOS.
bool await_async(s32 submitted, s32& result) {
    if (submitted < 0) {
        result = submitted;
        return true;
    }
    for (unsigned i = 0; i < kHidTimeoutMs && !g_async_done; ++i) usleep(1000);
    if (!g_async_done) {
        g_hid_stuck = true;
        return false;
    }
    result = g_async_result;
    return true;
}
std::uint32_t align_up(std::uint32_t v) { return (v + 31) & ~31u; }

// The launch's own /dev/usb/hid, opened before libogc's USB touches it:
// libogc's USB_Deinitialize sends v5 a Shutdown, after which a Wii U's
// IOS 58 and d2x 251 answered -4 to every handle opened (a tester's two
// reports: the menu, on libogc's handle, had the adapter; the game's
// open was refused). Kept open for the game (find_pad_functions).
// It belongs to the IOS that gave it out: forget_usb_hid_handle drops it
// before an IOS reload (hidsession.hpp).
OwnHidHandle g_own;
HidDeviceHandoff g_handoff_devices;
// The handle take_adapter_handle took from g_own for this launch, -1:
// none (it opened its own, or took nothing). A launch refused before the
// game starts gives that one back (give_back_or_close).
std::int32_t g_handed_fd = -1;

// For usb_open_matrix only: the same request with its buffer in MEM1.
std::uint32_t g_mem1_probe[8] ATTRIBUTE_ALIGN(32);

bool usb_buffers() {
    if (g_version_out) return true;
    u8* p = skin::Mem2Alloc(kVersionBytes + kOwnListBytes, skin::Mem2Part::Controllers);
    if (!p) return false;
    g_version_out = reinterpret_cast<std::uint32_t*>(p);
    g_own_list = reinterpret_cast<std::uint32_t*>(p + kVersionBytes);
    return true;
}

// v5's first device-change request on a handle answers at once with the
// devices there (its result is their number). True with the list.
bool own_list(std::int32_t fd, s32& count) {
    std::memset(g_own_list, 0, kOwnListBytes);
    DCFlushRange(g_own_list, kOwnListBytes);
    g_async_done = false;
    if (!await_async(IOS_IoctlAsync(fd, GCAD_V5_GET_DEVICE_CHANGE, nullptr, 0, g_own_list, kOwnListBytes,
                                    on_async, nullptr),
                     count))
        return false;
    DCInvalidateRange(g_own_list, kOwnListBytes);
    return count >= 0;
}

// Three builds of the same blob: the full one; one without the code for
// other USB pads (HID, Xbox 360, Switch Pro), used when the adapter is the
// only USB controller the game can use (PadHook::adapter_only); and, for a
// code build started with USB pads but no adapter, Switch Pro Controller
// or DualShock 3, one without those three's code (PadHook::pads_only, #496).
// Each also without the HOME Menu by the controller (#387; kBlobNoHome
// added): the blob as before it, with the smaller context, for code builds
// and with Settings > Leaving a game on HOME only (PadHook::home_blob).
// And the full and adapter-only HOME Menu builds again with the Wii
// controller stand-ins (#587, RT_PAD_STANDIN; kBlobClassic, plus one for
// adapter only), for a game whose GameCube controllers setting is on
// (PadHook::standin): every other game keeps the first six, unchanged.
// The same two again with the Wii Remote + Nunchuk form (kBlobNunchuk,
// RT_PAD_FORM_NUNCHUK), for a game set to that form
// (PadHook::standin_nunchuk), with the sideways Wii Remote form
// (kBlobSideways, RT_PAD_FORM_SIDEWAYS; PadHook::standin_sideways), and with
// the pointing Wii Remote form (kBlobPointing, RT_PAD_FORM_POINTING;
// PadHook::standin_pointing). And the other way round, Classic Controllers as
// GameCube controllers (kBlobGameCube, RT_PAD_FORM_GAMECUBE;
// PadHook::standin_gamecube, #658). Last, the lean code build: the full
// one without the HOME Menu and without the Switch Pro Controller's and
// DualShock 3's start-ups, for a code build started with the adapter and
// other USB pads but neither of those two (kBlobLean, GCAD_NO_SPECIAL;
// PadHook::no_special): about 3 KB less, which a large code build can need
// to load a match with the adapter and a DualSense or an Xbox 360 pad.
enum BlobKind {
    kBlobFull = 0,
    kBlobAdapter = 1,
    kBlobPads = 2,
    kBlobNoHome = 3,
    kBlobClassic = 6,
    kBlobNunchuk = 8,
    kBlobSideways = 10,
    kBlobPointing = 12,
    kBlobGameCube = 14,
    kBlobLean = 16,
    kBlobKinds = 17
};
int kind_of(bool adapter_only, bool pads_only, bool no_special, bool home, bool standin, bool nunchuk, bool sideways,
            bool pointing, bool gamecube) {
    if (home && standin)
        return (nunchuk     ? kBlobNunchuk
                : sideways ? kBlobSideways
                : pointing ? kBlobPointing
                : gamecube ? kBlobGameCube
                           : kBlobClassic) +
               (adapter_only ? 1 : 0);
    if (!home && no_special && !adapter_only && !pads_only) return kBlobLean;
    return (adapter_only ? kBlobAdapter : pads_only ? kBlobPads : kBlobFull) + (home ? 0 : kBlobNoHome);
}
int kind_of(const PadHook& hook) {
    return kind_of(hook.adapter_only, hook.pads_only, hook.no_special, hook.home_blob, hook.standin,
                   hook.standin_nunchuk, hook.standin_sideways, hook.standin_pointing, hook.standin_gamecube);
}
// A build without the HOME Menu (its smaller context and header).
bool no_home(int kind) { return (kind >= kBlobNoHome && kind < kBlobClassic) || kind == kBlobLean; }
// A build with the stand-ins (its own header after rt_pad_header).
bool standin_kind(int kind) { return kind >= kBlobClassic && kind < kBlobLean; }
const char* build_name(int kind) {
    static const char* const names[kBlobKinds] = {"full build",
                                                  "adapter's build",
                                                  "USB pads' build",
                                                  "full build without the HOME Menu",
                                                  "adapter's build without the HOME Menu",
                                                  "USB pads' build without the HOME Menu",
                                                  "full build with the stand-ins",
                                                  "adapter's build with the stand-ins",
                                                  "full build with the stand-ins as a Wii Remote + Nunchuk",
                                                  "adapter's build with the stand-ins as a Wii Remote + Nunchuk",
                                                  "full build with the stand-ins as a sideways Wii Remote",
                                                  "adapter's build with the stand-ins as a sideways Wii Remote",
                                                  "full build with the stand-ins as a pointing Wii Remote",
                                                  "adapter's build with the stand-ins as a pointing Wii Remote",
                                                  "full build with Classic Controllers as GameCube controllers",
                                                  "adapter's build with Classic Controllers as GameCube controllers",
                                                  "lean build (no Switch Pro or DualShock 3) without the HOME Menu"};
    return names[kind];
}
// The builds are the pads plugin's (plugins/pads, docs/PLUGINS.md "The
// pads plugin"), not the DOL's: the DOL knows their sizes, and
// fetch_pad_build copies the one a game takes into g_build while the card
// is still RiftWii's, before the plugin is shut down. Only that one is
// ever read (blob(kind) of another is a bug, and nullptr).
static_assert(kBlobKinds == RWP_PAD_BUILDS, "padhook.cpp's builds and the pads plugin's differ");
constexpr std::uint32_t kBuildBytes[kBlobKinds] = RIFTWII_PAD_BUILD_BYTES;
constexpr char kPadsPlugin[] = "pads";
std::uint8_t* g_build = nullptr;
int g_build_kind = -1;
// Once plan_pad_hook has closed g_build up (close_up_build): the segments
// it left out and the size left, 0 when that failed.
bool g_build_closed = false;
std::uint32_t g_build_dropped = 0;
std::uint32_t g_build_closed_bytes = 0;
// A second build, copied beside it only for a code build started with the
// adapter and other USB pads whose codes write near the top of MEM2: the
// adapter's own (the smallest with it), which plan_pad_hook takes when a
// code writes where the first would go (Project M EX Remix writes a table
// at 0x935ce558, inside the full build there; the check after the codes'
// first run would otherwise take every hook out, unlogged).
std::uint8_t* g_spare_build = nullptr;
int g_spare_kind = -1;
bool g_pads_refused = false;  // fetch_pad_build (or the check before the adapter's handle) stopped this launch
std::string g_pads_refusal;   // the sentence for the player when the check before the handle refused

// Whether the pads plugin can be used, asked before the adapter's handle is
// taken: refused here, the launch stops with the adapter left as the menu had
// it, so the failure screen can start it (console, 24 Nov: refused after the
// handle was taken and closed, the screen's adapter answered -4 to everything,
// and a player with GameCube controllers only couldn't leave it).
bool pads_plugin_usable() {
    std::string message;
    if (plugin::Use(kPadsPlugin, &message) != nullptr) return true;
    g_pads_refused = true;
    g_pads_refusal = !message.empty()
                         ? message
                         : tr("A part of RiftWii couldn't be used (the {1} add-on). Update RiftWii again.", {kPadsPlugin});
    return false;
}
void drop_spare_build() {
    std::free(g_spare_build);
    g_spare_build = nullptr;
    g_spare_kind = -1;
}
void forget_build() {
    std::free(g_build);
    g_build = nullptr;
    g_build_kind = -1;
    g_build_closed = false;
    g_build_dropped = 0;
    g_build_closed_bytes = 0;
    drop_spare_build();
}
// The spare build (g_spare_build) in place of the first, not yet closed up.
// False when there is none.
bool use_spare_build() {
    if (g_spare_build == nullptr) return false;
    std::free(g_build);
    g_build = g_spare_build;
    g_build_kind = g_spare_kind;
    g_spare_build = nullptr;
    g_spare_kind = -1;
    g_build_closed = false;
    g_build_dropped = 0;
    g_build_closed_bytes = 0;
    return true;
}
bool blob_whole(int kind, std::uint32_t dropped);
// The spare as the first copy is checked (fetch_pad_build): its header and
// segment table whole, read in g_build's place and put back.
bool spare_whole(int kind) {
    std::swap(g_build, g_spare_build);
    std::swap(g_build_kind, kind);
    const bool whole = blob_whole(g_build_kind, 0) && pad_close_up(g_build, kBuildBytes[g_build_kind], 0) != 0;
    std::swap(g_build_kind, kind);
    std::swap(g_build, g_spare_build);
    return whole;
}
// The first code of a code build's list (PadHook::code_list) that may
// write into [start, start + bytes), by what the list alone says
// (codes_writing_into: fixed addresses, the base address included, whether
// or not a condition before it lets it run); false when none may or there
// is no list. A string too long for codes_writing_into to name counts too,
// with no line or address (`found` then all 0). Without room for the scan
// nothing can be told: as with no list, false, and the log says the check
// after the codes' first run is the only one for this range.
bool code_writes_into(const PadHook& hook, std::uint32_t start, std::uint32_t bytes, KeptOutCode& found) {
    if (hook.code_list == nullptr || hook.code_list_bytes == 0 || bytes == 0) return false;
    KeptOutScan scan;
    const std::vector<KeptOutCode> codes =
        codes_writing_into(hook.code_list, hook.code_list_bytes, start, start + bytes, &scan, 1, false);
    if (scan.out_of_memory) {
        logf("GameCube adapter: no room to scan the code list for writes into 0x%08x-0x%08x, so they're checked only "
             "after the codes' first run\n",
             static_cast<unsigned>(start), static_cast<unsigned>(start + bytes));
        return false;
    }
    if (!codes.empty()) {
        found = codes.front();
        return true;
    }
    if (scan.too_long == 0) return false;
    found = KeptOutCode{};
    return true;
}
// Which code that was, for the log.
std::string code_named(const KeptOutCode& code) {
    char text[80];
    if (code.line == 0)
        std::snprintf(text, sizeof(text), "a long string write in the code list");
    else
        std::snprintf(text, sizeof(text), "line %u of the code list (at 0x%08x)", static_cast<unsigned>(code.line),
                      static_cast<unsigned>(code.address));
    return text;
}
const std::uint8_t* blob(int kind) { return kind == g_build_kind ? g_build : nullptr; }
std::uint32_t blob_size(int kind) { return kBuildBytes[kind]; }
const rt_pad_header& header(int kind) { return *reinterpret_cast<const rt_pad_header*>(blob(kind)); }
// The context's size in that blob.
std::uint32_t context_bytes(int kind) { return no_home(kind) ? RT_PAD_CONTEXT_BASE_BYTES : RT_PAD_CONTEXT_BYTES; }

// `dropped`: the segments close_up_build left out of the copy (their hooks
// are 0 then, where the build as fetched must have them).
bool blob_whole(int kind, std::uint32_t dropped = 0) {
    const rt_pad_header& h = header(kind);
    const std::uint32_t size = blob_size(kind);
    // The blob without the HOME Menu has a header that ends before its
    // hooks (rt_pad_header's last five, after SIProbe's), which are never
    // read from it. The stand-in builds' own header follows rt_pad_header,
    // so it counts as header too: its offsets are checked with the rest
    // below (CodeRabbit CLI on the stack's rebase onto #593).
    const std::uint32_t header_bytes =
        no_home(kind) ? offsetof(rt_pad_header, hook_kpad)
                      : sizeof(rt_pad_header) + (standin_kind(kind) ? sizeof(rt_pad_standin_header) : 0u);
    // The context's end checked by subtraction, so a huge offset can't wrap
    // round the sum and pass (CodeRabbit on #610); the build's own size must
    // hold its header too.
    if (size < header_bytes || h.magic != RT_PAD_MAGIC || h.version != RT_PAD_VERSION || h.size > size ||
        h.size < header_bytes || h.context_offset > h.size || context_bytes(kind) > h.size - h.context_offset ||
        // The context is read as an rt_pad_context: a damaged offset that
        // isn't aligned for it is the damaged-add-on error too (CodeRabbit
        // on #609).
        h.context_offset % alignof(rt_pad_context) != 0)
        return false;
    // The copy's context must be one too (plan_pad_hook reads the same
    // bytes): a damaged one is refused here, with the damaged-add-on
    // error, not left to turn the pads off later (CodeRabbit on #593).
    if (reinterpret_cast<const rt_pad_context*>(blob(kind) + h.context_offset)->magic != RT_PAD_CONTEXT_MAGIC)
        return false;
    // Every offset after the context's (the hooks, the replays and jumps
    // back the install writes 16 bytes at, the IPC callback) must name a
    // word inside the blob with room for those 16 bytes: a damaged one
    // would have the install write outside the blob's code (CodeRabbit on
    // #593). A hook a blob doesn't have is 0, which passes; any other must
    // be past the header, or the install would write over it (CodeRabbit
    // on #651), and clear of the context, which is set up before those
    // writes (CodeRabbit on #650).
    constexpr std::uint32_t kSiteBytes = 16;
    const std::uint32_t* words = reinterpret_cast<const std::uint32_t*>(&h);
    const std::size_t first_site = offsetof(rt_pad_header, hook_read) / sizeof(std::uint32_t);
    const std::uint64_t context_end = std::uint64_t(h.context_offset) + context_bytes(kind);
    for (std::size_t index = first_site; index < header_bytes / sizeof(std::uint32_t); ++index) {
        const std::uint32_t offset = words[index];
        if (offset % sizeof(std::uint32_t) != 0 || offset > h.size || h.size - offset < kSiteBytes ||
            (offset != 0 && offset < header_bytes) ||
            (offset != 0 && offset < context_end && h.context_offset < std::uint64_t(offset) + kSiteBytes))
            return false;
    }
    // The install writes 16 bytes at each replay and each way back: two that
    // overlap would have the second write over the first, so each must stay
    // clear of every other, and of every hook's entry and the IPC callback
    // (their first word, where the game's branch lands), which a write over
    // would leave the game branching into replaced code (CodeRabbit on #650).
    // A site's replay falls through into its own way back, so the way back
    // is the 16 bytes right after it: one paired with another site's would
    // have the game's call resume in the wrong function (CodeRabbit on #650).
    // And a site is whole (its hook, replay and way back) or absent: a hook
    // with no replay would have the install write at the blob's start. The
    // sites the install uses in every game (PADRead, PADControlMotor, the
    // IPC submit routine, OSSleepThread, OSSuspendThread, SIProbe) are in
    // every build, so one missing there is a damaged build (CodeRabbit on
    // #651); OSRestart's is optional, and the HOME Menu's and the
    // stand-in's are checked below.
    {
        std::uint32_t slots[2 * kPadHookSites];    // two for each of the sites a build may have
        std::uint32_t entries[kPadHookSites + 1];  // each site's hook, and the IPC callback
        std::size_t count = 0, entry_count = 0;
        bool whole = true;
        const auto add = [&](std::uint32_t hook, std::uint32_t replay, std::uint32_t resume, bool needed) {
            if (hook != 0) entries[entry_count++] = hook;
            if (replay != 0) slots[count++] = replay;
            if (resume != 0) slots[count++] = resume;
            const bool absent = hook == 0 && replay == 0 && resume == 0;
            if (absent ? needed : hook == 0 || replay == 0 || resume != std::uint64_t(replay) + kSiteBytes)
                whole = false;
        };
        add(h.hook_read, h.replay_read, h.continue_read, true);
        add(h.hook_motor, h.replay_motor, h.continue_motor, true);
        // The IPC callback has no replay of its own, and every build has it:
        // a zero one would have IOS call the blob's header (CodeRabbit on #651).
        if (h.complete == 0) return false;
        entries[entry_count++] = h.complete;
        add(h.hook_submit, h.replay_submit, h.continue_submit, true);
        add(h.hook_sleep, h.replay_sleep, h.continue_sleep, true);
        add(h.hook_suspend, h.replay_suspend, h.continue_suspend, true);
        add(h.hook_restart, h.replay_restart, h.continue_restart, false);
        add(h.hook_si_probe, h.replay_si_probe, h.continue_si_probe, true);
        if (!no_home(kind)) {
            add(h.hook_kpad, h.replay_kpad, h.continue_kpad, false);
            add(h.hook_probe, h.replay_probe, h.continue_probe, false);
            add(h.hook_menu, h.replay_menu, h.continue_menu, false);
            add(h.hook_select, h.replay_select, h.continue_select, false);
            add(h.hook_unified, h.replay_unified, h.continue_unified, false);
        }
        if (standin_kind(kind)) {
            const rt_pad_standin_header& own =
                *reinterpret_cast<const rt_pad_standin_header*>(blob(kind) + sizeof(rt_pad_header));
            add(own.hook_info, own.replay_info, own.continue_info, false);
            add(own.hook_wread, own.replay_wread, own.continue_wread, false);
            add(own.hook_format, own.replay_format, own.continue_format, false);
            add(own.hook_wmotor, own.replay_wmotor, own.continue_wmotor, false);
        }
        if (!whole) return false;
        // Each hook and the IPC callback has its own entry: two at one place
        // would have one game call run the other's code (CodeRabbit on #651).
        for (std::size_t e = 0; e < entry_count; ++e)
            for (std::size_t f = 0; f < e; ++f)
                if (entries[e] == entries[f]) return false;
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = 0; j < i; ++j)
                if (slots[i] < std::uint64_t(slots[j]) + kSiteBytes && slots[j] < std::uint64_t(slots[i]) + kSiteBytes)
                    return false;
            for (std::size_t e = 0; e < entry_count; ++e)
                if (entries[e] < std::uint64_t(slots[i]) + kSiteBytes && slots[i] < std::uint64_t(entries[e]) + 4)
                    return false;
        }
    }
    if (no_home(kind)) return true;
    // The HOME Menu's five sites, each with its replay and way back: one
    // without them would have the install write at the blob's start
    // (CodeRabbit on #616).
    const std::uint32_t home_sites[][3] = {{h.hook_kpad, h.replay_kpad, h.continue_kpad},
                                           {h.hook_probe, h.replay_probe, h.continue_probe},
                                           {h.hook_menu, h.replay_menu, h.continue_menu},
                                           {h.hook_select, h.replay_select, h.continue_select}};
    for (const auto& site : home_sites)
        if (site[0] == 0 || site[1] == 0 || site[2] == 0) return false;
    // KPADGetUnifiedWpadStatus's too, but in a stand-in build's copy that
    // left it out (the game has none found) all three are 0.
    if (standin_kind(kind) && (dropped & pad_segment_bit(kPadSegmentUnified)) != 0) {
        if (h.hook_unified != 0 || h.replay_unified != 0 || h.continue_unified != 0) return false;
    } else if (h.hook_unified == 0 || h.replay_unified == 0 || h.continue_unified == 0) {
        return false;
    }
    // Every stand-in build has WPADGetInfoAsync's site (the 2006 KPAD games
    // wait for its answer); a copy with none would have the install write at
    // the blob's start (CodeRabbit CLI). WPADRead's and WPADSetDataFormat's
    // are 0 in the Classic Controller's builds, so they stay optional.
    if (!standin_kind(kind)) return true;
    const rt_pad_standin_header& sh =
        *reinterpret_cast<const rt_pad_standin_header*>(blob(kind) + sizeof(rt_pad_header));
    if ((dropped & pad_segment_bit(kPadSegmentInfo)) != 0) {
        if (sh.hook_info != 0 || sh.replay_info != 0 || sh.continue_info != 0) return false;
    } else if (sh.hook_info == 0 || sh.replay_info == 0 || sh.continue_info == 0) {
        return false;
    }
    // WPADRead's and WPADSetDataFormat's: all three of each or none (the
    // Classic Controller's builds have none); a hook with no replay or way
    // back would have the install write at the blob's start (CodeRabbit on
    // #616).
    const auto whole_or_none = [](std::uint32_t hook, std::uint32_t replay, std::uint32_t resume) {
        return hook == 0 ? replay == 0 && resume == 0 : replay != 0 && resume != 0;
    };
    if (!whole_or_none(sh.hook_wread, sh.replay_wread, sh.continue_wread) ||
        !whole_or_none(sh.hook_format, sh.replay_format, sh.continue_format) ||
        !whole_or_none(sh.hook_wmotor, sh.replay_wmotor, sh.continue_wmotor))
        return false;
    // WPADControlMotor's (the stand-in's rumble, #658): in every stand-in
    // build but the GameCube controller choice's, whose game rumbles the
    // ports itself (PADControlMotor). A Wii controller build with none would
    // leave the stand-in without rumble; a GameCube one with it is damaged.
    if ((kind >= kBlobGameCube) != (sh.hook_wmotor == 0)) return false;
    // Every Wii Remote form's build has both (pad_entry.S): one with none
    // would leave a game that reads WPAD itself without the stand-in's
    // reports (CodeRabbit on #650). The GameCube controller choice's builds,
    // after them, hook both too (#658): WPADSetDataFormat for the Classic
    // Controller's data format (one with none would leave its sticks and
    // buttons out of a game that asks for a bare Wii Remote's), WPADRead so
    // a game that reads WPAD itself never gets a report larger than the
    // format it asked for (CodeRabbit on fork #27).
    // WPADRead's left out (the game has none found): its hook is 0 then.
    const bool wread_as_built = (dropped & pad_segment_bit(kPadSegmentWread)) != 0 ? sh.hook_wread == 0
                                                                                   : sh.hook_wread != 0;
    if (kind >= kBlobGameCube) return sh.hook_format != 0 && wread_as_built;
    return kind < kBlobNunchuk || (wread_as_built && sh.hook_format != 0);
}

// The segments of a stand-in build a launch leaves out (riftwii/padseg.hpp):
// code that doesn't run in it, which the game keeps as memory instead.
// WPADGetInfoAsync's hook where that function wasn't found (the install
// hooks it only where it was), WPADRead's and KPADGetUnifiedWpadStatus's
// likewise (the last is a later KPAD's: 4 of 47 games scanned have it, New
// Super Mario Bros. Wii not among them, 8 Dec), and the Wii's own
// ports' code where it can't run (`native` false: a Wii U, a game with its
// own PADRead, a pack that reads the ports). That last one's 2.8 KB more at
// the top of MEM1 left New Super Mario Bros. Wii no room for its HOME Menu
// on a console (29 Nov). The gesture player (#658 step 5, part 4) only
// where the stand-in gets gestures (`gestures` false: no layout, or one
// that names none, as every launch but a gesture pack's), in the Wii
// Remote forms' builds (the others' segment is empty): 1.5 to 1.6 KB. The
// other builds have none.
std::uint32_t segments_to_drop(int kind, const PadHook& hook, bool native, bool gestures) {
    if (!standin_kind(kind)) return 0;
    std::uint32_t drop = 0;
    if (hook.wpad_info == 0) drop |= pad_segment_bit(kPadSegmentInfo);
    if (hook.wpad_read == 0) drop |= pad_segment_bit(kPadSegmentWread);
    if (hook.kpad_unified == 0) drop |= pad_segment_bit(kPadSegmentUnified);
    if (!native) drop |= pad_segment_bit(kPadSegmentNative);
    if (!gestures && kind >= kBlobNunchuk && kind < kBlobGameCube) drop |= pad_segment_bit(kPadSegmentGesture);
    return drop;
}

// How many of the game's layout's gestures the stand-in gets (at most
// RTSHAPE_GESTURES): with the HOME Menu's blob (whose KPAD read and
// WPADProbe hooks the stand-in takes) and a Wii controller form only.
// The loader puts that many in its state (rtshape.gesture), and the
// gesture player's segment stays in the copy only for a launch with some:
// its code runs only where rtshape.gesture isn't 0 (runtime/rtshape.c).
// None where not one of them loaded (each that didn't keeps its place, so
// the others keep their numbers): the player's code would play nothing
// (GitHub CodeRabbit on fork #30).
std::size_t standin_gesture_count(const PadHook& out) {
    if (!out.standin || !out.home_blob || out.standin_gamecube || out.layout == nullptr ||
        out.layout_gestures == nullptr)
        return 0;
    const std::size_t n = std::min<std::size_t>(out.layout_gestures->size(), RTSHAPE_GESTURES);
    for (std::size_t k = 0; k < n; ++k) {
        const GcGesture& g = (*out.layout_gestures)[k];
        if (g.moments() >= 2 && g.rate != 0) return n;
    }
    return 0;
}

// Closes the fetched build up without those segments, once: the copy can't
// be put back, so a second plan of the same launch gets the first answer,
// and one asking for other segments is refused. Returns the build's size
// for the game, or 0 when its table is damaged or the closed copy fails
// blob_whole.
std::uint32_t close_up_build(int kind, std::uint32_t drop) {
    if (g_build_closed) return g_build_dropped == drop ? g_build_closed_bytes : 0;
    const std::uint32_t whole = header(kind).size;
    g_build_closed = true;
    g_build_dropped = drop;
    g_build_closed_bytes = pad_close_up(g_build, kBuildBytes[kind], drop);
    if (g_build_closed_bytes != 0 && !blob_whole(kind, drop)) g_build_closed_bytes = 0;
    if (g_build_closed_bytes != 0 && drop != 0) {
        const char* const names[kPadSegments] = {"WPADGetInfoAsync's hook", "WPADRead's hook",
                                                 "KPADGetUnifiedWpadStatus's hook", "the Wii's own ports' code",
                                                 "the gesture player"};
        std::string parts;
        for (unsigned i = 0; i < kPadSegments; ++i) {
            if ((drop & (1u << i)) == 0) continue;
            if (!parts.empty()) parts += ", ";
            parts += names[i];
        }
        logf("GameCube adapter: left out of the pad code, as this launch doesn't run it: %s (%u bytes)\n",
             parts.c_str(), static_cast<unsigned>(whole - g_build_closed_bytes));
    }
    return g_build_closed_bytes;
}

void store_words(std::uint32_t address, const std::uint32_t* words, std::size_t count) {
    volatile std::uint32_t* p = reinterpret_cast<volatile std::uint32_t*>(address);
    for (std::size_t i = 0; i < count; ++i) p[i] = words[i];
}

void sync_code(std::uint32_t address, std::uint32_t bytes) {
    DCFlushRange(reinterpret_cast<void*>(address), bytes);
    ICInvalidateRange(reinterpret_cast<void*>(address), bytes);
}

// Its address as the patcher takes it (0xC0..., 0x80... or a short one:
// memory_patch_target), so every spelling of one place is judged the same
// (CodeRabbit on fork #28). An ocarina patch writes nothing there: its
// address is its branch's target and its one write is a blr in the game's
// own code. A search patch writes where its pattern is found in the game's
// loaded image, so it's judged by how far its replacement can reach from
// there, not by its offset (CodeRabbit on #669 and its CLI).
bool overlaps(const MemoryPatch& p, std::uint32_t start, std::uint32_t bytes, const std::vector<MemoryRegion>& loaded) {
    if (p.search) return search_patch_may_write(p, loaded, start, bytes);
    if (!p.has_offset || p.value.empty() || p.ocarina) return false;
    const std::uint64_t at = memory_patch_target(p);
    return at < static_cast<std::uint64_t>(start) + bytes && at + p.value.size() > start;
}

// The pad code's memory as a plan or an install left it.
riftwii::PadSpans spans_of(const PadHook& hook) {
    riftwii::PadSpans spans;
    spans.place = hook.place;
    spans.state_at_mem2_top = hook.state_top_floor != 0;
    spans.code_base = hook.code_base;
    spans.code_bytes = hook.code_bytes;
    spans.state_base = hook.state_base;
    spans.state_bytes = hook.state_bytes;
    spans.veneer = hook.veneer;
    spans.veneer_bytes = hook.veneer == 0                       ? 0u
                         : hook.place == PadPlace::Mem2Top     ? kPadVeneerBytes
                                                               : kPadVeneerRoom;
    return spans;
}

// A checksum (FNV-1a) of the pad code's memory: its code and state, and
// with `veneers` the veneers too (written only at install). Its writers are
// RiftWii's own steps, so any other change is a pack's patch or a code.
std::uint32_t pad_memory_sum(const riftwii::PadSpans& pad, bool veneers) {
    std::uint32_t sum = 2166136261u;
    const auto add = [&sum](std::uint32_t base, std::uint32_t bytes) {
        const auto* p = reinterpret_cast<const std::uint8_t*>(base);
        for (std::uint32_t i = 0; i < bytes; ++i) sum = (sum ^ p[i]) * 16777619u;
    };
    add(pad.code_base, pad.code_bytes);
    add(pad.state_base, pad.state_bytes);
    if (veneers && pad.veneer != 0) add(pad.veneer, pad.veneer_bytes);
    return sum;
}

// The game's arena bounds as the words in low memory hold them now: MEM1's
// top twice, MEM2's start and end.
void read_arena_bounds(std::uint32_t (&bounds)[4]) {
    bounds[0] = read32(kArena1HiField);
    bounds[1] = read32(kOsArena1HiField);
    bounds[2] = read32(kMem2ArenaStartField);
    bounds[3] = read32(kMem2ArenaEndField);
}

bool arenas_clear(const riftwii::PadSpans& pad, const std::uint32_t (&bounds)[4]) {
    return riftwii::pad_arenas_clear(pad, bounds[0], bounds[1], bounds[2], bounds[3]);
}

bool arenas_clear_now(const riftwii::PadSpans& pad) {
    std::uint32_t bounds[4];
    read_arena_bounds(bounds);
    return arenas_clear(pad, bounds);
}

}  // namespace

// v4's GetVersion answers 0x40001 itself, v5's writes 0x50001 into its
// output; v5 is asked first, as libogc does (v4's number is v5's
// AttachFinish). Every call is asynchronous with a timeout.
bool open_usb_hid(std::int32_t& fd, std::uint32_t& version, std::string& why) {
    fd = -1;
    g_usb_path_used = "/dev/usb/hid";
    if (!usb_buffers()) {
        why = "no MEM2 for the USB requests";
        return false;
    }
    if (g_hid_stuck) {
        why = "/dev/usb/hid did not answer earlier; left alone";
        return false;
    }
    std::string tried;
    for (const int handle : kHidHandles) {
        s32 ret = 0;
        g_async_done = false;
        if (!await_async(IOS_OpenAsync(g_hid_path, handle, on_async, nullptr), ret)) {
            why = "/dev/usb/hid did not answer when opened (handle " + std::to_string(handle) + ", " +
                  std::to_string(kHidTimeoutMs) + " ms)";
            return false;
        }
        if (ret < 0) {
            tried += (tried.empty() ? "" : "; ") + std::string("handle ") + std::to_string(handle) + ": open " +
                     std::to_string(ret);
            continue;
        }
        fd = ret;
        // v5's GetVersion first, as libogc asks: v4's (request 6) is v5's
        // AttachFinish, and after it a Wii U's IOS 58 and d2x 251 answered
        // -4 to GetVersion and to everything else (every tester's report:
        // "v4 GetVersion 0", AttachFinish done; Dolphin does not mind).
        // On v4, request 0 is GetDeviceChange, which answers at once the
        // first time; the handle is then opened again for v4's question.
        // Not the first time, though: on a Wii's d2x 249 (base 56) it never
        // answered at launch, and the game's disc reads failed after it.
        s32 v5 = 0;  // not asked on v4
        if (!g_hid_v4) {
            std::memset(g_version_out, 0, kVersionBytes);
            DCFlushRange(g_version_out, kVersionBytes);
            g_async_done = false;
            if (!await_async(IOS_IoctlAsync(fd, GCAD_V5_GET_VERSION, nullptr, 0, g_version_out, kVersionBytes,
                                            on_async, nullptr),
                             v5)) {
                why = "/dev/usb/hid did not answer its v5 GetVersion";
                fd = -1;  // left open: closing it could wait too
                return false;
            }
            DCInvalidateRange(g_version_out, kVersionBytes);
            if (v5 == 0 && g_version_out[0] == GCAD_V5_VERSION) {
                version = 5;
                return true;
            }
        }
        IOS_Close(fd);
        fd = -1;
        s32 v4 = 0;
        g_async_done = false;
        if (!await_async(IOS_OpenAsync(g_hid_path, handle, on_async, nullptr), ret)) {
            why = "/dev/usb/hid did not answer when opened again for v4";
            return false;
        }
        if (ret >= 0) {
            fd = ret;
            g_async_done = false;
            if (!await_async(IOS_IoctlAsync(fd, GCAD_V4_GET_VERSION, nullptr, 0, nullptr, 0, on_async, nullptr), v4)) {
                why = "/dev/usb/hid did not answer its v4 GetVersion";
                fd = -1;
                return false;
            }
            if (v4 == static_cast<s32>(GCAD_V4_VERSION)) {
                version = 4;
                return true;
            }
            IOS_Close(fd);
            fd = -1;
        } else {
            v4 = ret;
        }
        char buf[96];
        std::snprintf(buf, sizeof(buf), "handle %d: v5 GetVersion %d (%08x), v4 GetVersion %d", handle,
                      static_cast<int>(v5), static_cast<unsigned>(g_version_out[0]), static_cast<int>(v4));
        tried += (tried.empty() ? "" : "; ") + std::string(buf);
    }
    // libogc's way when /dev/usb/hid has no version: /dev/usb/ven, v5 only.
    {
        s32 ret = 0;
        g_async_done = false;
        if (!await_async(IOS_OpenAsync(g_ven_path, 0, on_async, nullptr), ret)) {
            why = "/dev/usb/hid answers neither as v4 nor as v5 (" + tried + "); /dev/usb/ven did not answer when opened";
            return false;
        }
        if (ret >= 0) {
            fd = ret;
            std::memset(g_version_out, 0, kVersionBytes);
            DCFlushRange(g_version_out, kVersionBytes);
            s32 v5 = 0;
            g_async_done = false;
            if (!await_async(IOS_IoctlAsync(fd, GCAD_V5_GET_VERSION, nullptr, 0, g_version_out, kVersionBytes,
                                            on_async, nullptr),
                             v5)) {
                why = "/dev/usb/ven did not answer its v5 GetVersion";
                fd = -1;
                return false;
            }
            DCInvalidateRange(g_version_out, kVersionBytes);
            if (v5 == 0 && g_version_out[0] == GCAD_V5_VERSION) {
                version = 5;
                g_usb_path_used = "/dev/usb/ven";
                logf("GameCube adapter: /dev/usb/hid has no version here (%s); /dev/usb/ven v5 instead\n", tried.c_str());
                return true;
            }
            IOS_Close(fd);
            fd = -1;
            char buf[64];
            std::snprintf(buf, sizeof(buf), "/dev/usb/ven: v5 GetVersion %d (%08x)", static_cast<int>(v5),
                          static_cast<unsigned>(g_version_out[0]));
            tried += "; " + std::string(buf);
        } else {
            tried += "; /dev/usb/ven: open " + std::to_string(ret);
        }
    }
    why = "/dev/usb/hid answers neither as v4 nor as v5 (" + tried + ")";
    return false;
}

std::string usb_open_matrix() {
    char head[160], since[40] = "not reloaded this run";
    const unsigned ms = ms_since_ios_reload();
    if (ms != 0xFFFFFFFFu) std::snprintf(since, sizeof(since), "%u ms after its reload", ms);
    std::snprintf(head, sizeof(head), "IOS%d rev %d, %s, MEM2 buffer 0x%08x, MEM1 buffer 0x%08x;", IOS_GetVersion(),
                  IOS_GetRevision(), since,
                  usb_buffers() ? static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(g_version_out)) : 0u,
                  static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(g_mem1_probe)));
    std::string out = head;
    if (!usb_buffers()) return out + " no MEM2";
    if (g_hid_stuck) return out + " /dev/usb/hid stuck earlier, not tried";
    struct Try {
        char* path;
        const char* name;
        int mode;
        bool mem2;
    };
    const Try tries[] = {{g_hid_path, "hid", 0, true}, {g_hid_path, "hid", 0, false}, {g_hid_path, "hid", 1, true},
                         {g_hid_path, "hid", 2, true}, {g_ven_path, "ven", 0, true}, {g_ven_path, "ven", 0, false},
                         {g_ven_path, "ven", 1, true}};
    for (const Try& t : tries) {
        char one[96];
        s32 fd = 0;
        g_async_done = false;
        if (!await_async(IOS_OpenAsync(t.path, t.mode, on_async, nullptr), fd)) {
            std::snprintf(one, sizeof(one), " %s/%d: open did not answer; stopped", t.name, t.mode);
            out += one;
            break;
        }
        if (fd < 0) {
            std::snprintf(one, sizeof(one), " %s/%d: open %d;", t.name, t.mode, static_cast<int>(fd));
            out += one;
            continue;
        }
        std::uint32_t* buf = t.mem2 ? g_version_out : g_mem1_probe;
        std::memset(buf, 0, kVersionBytes);
        DCFlushRange(buf, kVersionBytes);
        s32 v5 = 0;
        g_async_done = false;
        if (!await_async(IOS_IoctlAsync(fd, GCAD_V5_GET_VERSION, nullptr, 0, buf, kVersionBytes, on_async, nullptr),
                         v5)) {
            std::snprintf(one, sizeof(one), " %s/%d %s: GetVersion did not answer; stopped", t.name, t.mode,
                          t.mem2 ? "MEM2" : "MEM1");
            out += one;
            break;
        }
        DCInvalidateRange(buf, kVersionBytes);
        std::snprintf(one, sizeof(one), " %s/%d %s: fd %d, GetVersion %d %08x;", t.name, t.mode,
                      t.mem2 ? "MEM2" : "MEM1", static_cast<int>(fd), static_cast<int>(v5),
                      static_cast<unsigned>(buf[0]));
        out += one;
        IOS_Close(fd);
    }
    return out;
}

// The adapter in libogc's HID list, which it keeps from IOS's device
// changes when /dev/usb/hid is v5 (its device ids are v5's); on v4,
// /dev/usb/oh0's list, with no ids, which leaves /dev/usb/hid's first
// device list to the game. `devices` lists every VID:PID, or the error
// when there is no list.
AdapterSeen ogc_adapter(std::int32_t& dev_id, std::string& devices) {
    static usb_device_entry list[32] ATTRIBUTE_ALIGN(32);
    u8 count = 0;
    dev_id = -1;
    devices.clear();
    s32 ret = USB_GetDeviceListUnfiltered(list, 32, USB_CLASS_HID, &count);
    if (ret < 0 && USB_Initialize() >= 0) {
        // libogc's USB was not started (it is on the menu's paths):
        // started now, its list comes in its first device-change reply.
        for (int i = 0; i < 30; ++i) {
            ret = USB_GetDeviceListUnfiltered(list, 32, USB_CLASS_HID, &count);
            if (ret < 0 || count > 0) break;
            usleep(10000);
        }
    }
    // A live USB manager can still have an empty list just after reload.
    // Allow its first enumeration to arrive before reporting absence.
    while (ret >= 0 && count == 0 && ms_since_ios_reload() < 2500) {
        usleep(100000);
        ret = USB_GetDeviceListUnfiltered(list, 32, USB_CLASS_HID, &count);
    }
    if (ret < 0) {
        devices = "no list: error " + std::to_string(ret);
        return AdapterSeen::Unknown;
    }
    rthid_device hid_devices[RTHID_DEVICE_MAX];
    for (unsigned i = 0; i < count && i < RTHID_DEVICE_MAX; ++i) {
        hid_devices[i] = {list[i].device_id, (static_cast<std::uint32_t>(list[i].vid) << 16) | list[i].pid};
    }
    const unsigned listed = g_handoff_devices.restore_if_empty(hid_devices, count);
    if (listed != count) {
        logf("USB controllers: using the device list read before USB shutdown; the game will verify each interface.\n");
    }
    count = static_cast<u8>(listed);
    HidPadsRemember(hid_devices, count);
    // And /dev/usb/ven's list (every device that is not HID), for wired
    // Xbox 360 pads, which need no config.
    {
        static usb_device_entry ven[32] ATTRIBUTE_ALIGN(32);
        u8 ven_count = 0;
        rthid_device ven_devices[RTHID_DEVICE_MAX];
        // Only a list with devices in it is news here. libogc's USB is
        // shut down and started again on the way to a game, and its first
        // list after that came back empty in Dolphin with the pad plugged
        // in: taken as an unplug, the game got no Xbox handle. The launch's
        // own refresh (HidPadsPreload) still notices a real unplug.
        const bool listed = USB_GetDeviceListUnfiltered(ven, 32, 0xFF, &ven_count) >= 0;
        if (listed && ven_count != 0) {
            for (unsigned i = 0; i < ven_count && i < RTHID_DEVICE_MAX; ++i) {
                ven_devices[i] = {ven[i].device_id, (static_cast<std::uint32_t>(ven[i].vid) << 16) | ven[i].pid};
            }
            HidPadsRememberVen(ven_devices, ven_count < RTHID_DEVICE_MAX ? ven_count : RTHID_DEVICE_MAX);
        }
    }
    const std::uint32_t xbox = HidPadsXboxPlugged();
    bool found = false;
    bool hid_found = xbox != 0;
    for (unsigned i = 0; i < count && i < 32; ++i) {
        char one[16];
        const auto id = hid_devices[i].vid_pid;
        std::snprintf(one, sizeof(one), "%s%04x:%04x", i ? ", " : "",
                      static_cast<unsigned>(id >> 16), static_cast<unsigned>(id & 65535u));
        devices += one;
        hid_found = hid_found || HidPadsConfigured(hid_devices[i].vid_pid);
        if (id == GCAD_VID_PID && !found) {
            found = true;
            if (hid_devices[i].id != 0) dev_id = hid_devices[i].id;
        }
    }
    if (devices.empty()) devices = "no devices";
    if (xbox != 0) {
        char one[48];
        std::snprintf(one, sizeof(one), "; Xbox 360 pad %04x:%04x on /dev/usb/ven", static_cast<unsigned>(xbox >> 16),
                      static_cast<unsigned>(xbox & 65535u));
        devices += one;
    }
    return found || hid_found ? AdapterSeen::Found : AdapterSeen::Missing;
}

void forget_usb_hid_stuck() { g_hid_stuck = false; }

void usb_hid_is_v4() { g_hid_v4 = true; }

bool usb_hid_present() {
    if (g_own.fd >= 0) return true;
    std::int32_t fd = -1;
    std::uint32_t version = 0;
    std::string why;
    if (!open_usb_hid(fd, version, why)) return false;
    IOS_Close(fd);
    return true;
}

void close_adapter_session() {
    // Always closed, stuck or not, as before: own_adapter_list relies on the
    // close answering to tell a live module from a dead one. No Shutdown
    // (see g_own).
    g_own.close(false);
}

void forget_usb_hid_handle() {
    // Called by reload_ios while the old IOS still answers. A stuck module
    // keeps its stuck state: nothing says the new IOS answers better, and
    // forget_usb_hid_stuck is for whoever has tested it.
    g_own.forget_for_reload(g_hid_stuck);
    g_handoff_devices.clear();
}

void release_menu_usb_for_game() {
    const auto& catalog = HidPadsCatalog();
    g_handoff_devices.remember(catalog.known, catalog.known_count);
    USB_Deinitialize();
}

// v5 through our own handle: the list from a fresh handle, once more
// after the devices of a fresh IOS have had 2.5 s to show up.
AdapterSeen own_adapter_list(std::string& how) {
    std::string why;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (g_own.fd < 0 && !open_usb_hid(g_own.fd, g_own.version, why)) {
            how = "unknown, taken as plugged in (" + why + ")";
            logf("GameCube adapter: our own USB handle failed: %s\n", why.c_str());
            g_own.fd = -1;
            return AdapterSeen::Unknown;
        }
        if (g_own.version != 5) return AdapterSeen::Unknown;  // v4: libogc's oh0 list (the caller)
        s32 count = 0;
        if (!own_list(g_own.fd, count)) {
            // No answer (Dolphin with nothing plugged in) or an error: the
            // handle goes, with the request still in flight, so no reply can
            // reach the game; the caller takes libogc's list instead.
            const bool timed_out = g_hid_stuck;
            close_adapter_session();
            if (timed_out) forget_usb_hid_stuck();  // the close answered: the module is alive
            logf("GameCube adapter: our own /dev/usb/hid v5 gave no device list (%s); libogc's instead\n",
                 timed_out ? "no answer" : std::to_string(count).c_str());
            return AdapterSeen::Unknown;
        }
        std::string devices;
        const auto* list = reinterpret_cast<const std::uint8_t*>(g_own_list);
        for (s32 i = 0; i < count && i < 32; ++i) {
            char one[16];
            std::snprintf(one, sizeof(one), "%s%04x:%04x", i ? ", " : "",
                          static_cast<unsigned>(gcad_get32(list + i * 12 + 4) >> 16),
                          static_cast<unsigned>(gcad_get32(list + i * 12 + 4) & 0xFFFF));
            devices += one;
        }
        rthid_device hid_devices[RTHID_DEVICE_MAX];
        bool hid_found = false;
        for (s32 i = 0; i < count && i < static_cast<s32>(RTHID_DEVICE_MAX); ++i) {
            hid_devices[i] = {static_cast<std::int32_t>(gcad_get32(list + i * 12)), gcad_get32(list + i * 12 + 4)};
        }
        const unsigned restored = g_handoff_devices.restore_if_empty(hid_devices, static_cast<unsigned>(count));
        if (restored != static_cast<unsigned>(count)) {
            count = static_cast<s32>(restored);
            devices.clear();
            for (s32 i = 0; i < count; ++i) {
                const auto id = hid_devices[i].vid_pid;
                char one[16];
                std::snprintf(one, sizeof(one), "%s%04x:%04x", i ? ", " : "",
                              static_cast<unsigned>(id >> 16), static_cast<unsigned>(id & 65535u));
                devices += one;
            }
            logf("USB controllers: using the device list read before USB shutdown; the game will verify each interface.\n");
        }
        HidPadsRemember(hid_devices, count);
        for (s32 i = 0; i < count && i < static_cast<s32>(RTHID_DEVICE_MAX); ++i) {
            hid_found = hid_found || HidPadsConfigured(hid_devices[i].vid_pid);
        }
        g_own.device = -1;
        for (s32 i = 0; i < count; ++i) {
            if (hid_devices[i].vid_pid == GCAD_VID_PID) {
                g_own.device = hid_devices[i].id;
                break;
            }
        }
        // As libogc does after each device change.
        s32 finish = 0;
        g_async_done = false;
        await_async(IOS_IoctlAsync(g_own.fd, GCAD_V5_ATTACH_FINISH, nullptr, 0, nullptr, 0, on_async, nullptr), finish);
        if (g_own.device >= 0 || hid_found || attempt == 1 || ms_since_ios_reload() >= 2500) {
            const char* status = "no mapped USB controller or GameCube adapter plugged in";
            if (g_own.device >= 0) status = "GameCube adapter plugged in";
            else if (hid_found) status = "GameCube adapter not plugged in; mapped USB controller(s) found";
            how = std::string(status) + " (our own " + g_usb_path_used + " v5 lists " +
                  (devices.empty() ? std::string("no devices") : devices) + ")";
            return (g_own.device >= 0 || hid_found) ? AdapterSeen::Found : AdapterSeen::Missing;
        }
        // Just after an IOS reload: a fresh handle once more, later.
        close_adapter_session();
        while (ms_since_ios_reload() < 2500) usleep(100000);
    }
    return AdapterSeen::Unknown;
}

AdapterSeen look_for_gc_adapter(std::string& how) {
    if (!g_hid_stuck) {
        const AdapterSeen seen = own_adapter_list(how);
        if (g_own.version == 5) return seen;
        close_adapter_session();  // v4 (or none): libogc's list as before
    }
    // The USB device list only: /dev/usb/hid is opened later, once, with
    // a timeout (a Wii U's d2x cIOS never answered the open).
    // v5 lists devices once per change, to whoever asks first: the menu's
    // USB (libogc) had the list and keeps it. v4 is asked through oh0.
    // Just after an IOS reload the devices are still being found: up to
    // 2.5 s after it, look again.
    std::int32_t dev_id = -1;
    std::string devices;
    AdapterSeen seen = ogc_adapter(dev_id, devices);
    unsigned waited = 0;
    while (seen == AdapterSeen::Missing && ms_since_ios_reload() < 2500) {
        usleep(100000);
        waited += 100;
        seen = ogc_adapter(dev_id, devices);
    }
    char extra[64] = "";
    if (waited) std::snprintf(extra, sizeof(extra), ", after %u ms more", waited);
    const char* status = "unknown, taken as plugged in";
    if (seen == AdapterSeen::Missing) status = "not plugged in";
    else if (seen == AdapterSeen::Found) {
        status = dev_id >= 0 ? "GameCube adapter plugged in" : "GameCube adapter not plugged in; mapped USB controller(s) found";
    }
    how = std::string(status) +
          " (USB lists " + devices + extra + ")";
    return seen;
}

namespace {

// The way back's three functions: OSReturnToMenu, OSSleepThread (the main
// thread's, every frame) and the SDK's IPC submit routine (save activity).
// Any missing: the adapter works without it, and boot.log says why.
void find_way_back(const DolHeader& dol, const std::vector<CodeRange>& text, PadHook& out) {
    std::vector<CodeRange> all;
    for (std::size_t i = 0; i < kDolSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (s.used()) all.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    std::string error;
    std::uint32_t menu = 0;
    if (!find_os_return_to_menu(text, all, menu, error)) {
        logf("GameCube adapter: no way back to RiftWii by the controller: %s\n", error.c_str());
        return;
    }
    const std::uint32_t sleep = find_os_sleep_thread(text);
    if (sleep == 0) {
        logf("GameCube adapter: no way back to RiftWii by the controller: OSSleepThread was not found\n");
        return;
    }
    IpcSymbols ipc;
    IpcApi api;
    if (!find_ipc_symbols(text, ipc, error) || !find_ipc_api(text, ipc, api, error)) {
        logf("GameCube adapter: no way back to RiftWii by the controller: the IPC submit routine was not found (%s)\n",
             error.c_str());
        return;
    }
    out.return_to_menu = menu;
    out.sleep_thread = sleep;
    out.ipc_submit = api.submit;
    // Optional: without it, a thread that suspends itself to wait (N64
    // Virtual Console's pad thread) can't leave, and every other way still can.
    out.suspend_thread = find_os_suspend_thread(text);
    logf("GameCube adapter: the way back (L, R, Z and Start held %u seconds): OSReturnToMenu at 0x%08x, "
         "OSSleepThread at 0x%08x, the IPC submit routine at 0x%08x, OSSuspendThread %s0x%08x\n",
         static_cast<unsigned>(kLeaveHoldMs / 1000), menu, sleep, api.submit,
         out.suspend_thread != 0 ? "at " : "not found, ", out.suspend_thread);
}

// The HOME Menu's four functions (riftwii/hbmsearch.hpp): the KPAD read,
// WPADProbe, HBMCalc and HBMGetSelectBtnNum. Any missing: the combo stays
// the way back. HBMGetSelectBtnNum is what tells the Operations Guide from
// Close: without it, the stand-in would end when the guide opens and leave
// it without a controller.
void find_home_menu(const DolHeader& dol, const std::vector<CodeRange>& text, const std::vector<CodeRange>& patched,
                    PadHook& out) {
    std::vector<CodeRange> all;
    for (std::size_t i = 0; i < kDolSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (s.used()) all.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    const KpadRead kpad = find_kpad_read(text);
    const std::uint32_t probe = find_wpad_probe(text);
    const std::uint32_t small_data = find_small_data_base(all, dol.entry);
    HbmFunctions hbm = find_hbm_functions(text, all, small_data);
    // HBMCalc giving the button itself (no HBMGetSelectBtnNum) counts only
    // in a stand-in launch: only the stand-in builds' HBMCalc hook passes
    // its answer on (pad_hook_menu), so with "Controllers act as" on
    // Default and no pack, those games keep the combo as the way back, as
    // before (JackW6809 on #651).
    if (!out.standin) hbm.calc_selects = false;
    // The 2006 KPAD's 136-byte status lays its last fields out apart from
    // the later ones', and only the stand-in builds write it that way: the
    // pad builds without a stand-in never get its read. Nor does the
    // Classic Controller stand-in: that KPAD knows no Classic Controller,
    // so only the Wii Remote forms take it.
    const bool old_kpad = kpad.status_bytes == 136;
    const bool takes_old_kpad = out.standin_nunchuk || out.standin_sideways || out.standin_pointing;
    const char* missing_read = kpad.address == 0                ? "the KPAD read"
                               : old_kpad && !out.standin       ? "a KPAD read for the HOME Menu (the 2006 KPAD's)"
                               : old_kpad && !takes_old_kpad    ? "a KPAD read for Classic Controllers (the 2006 KPAD's)"
                               : probe == 0                     ? "WPADProbe"
                                                                : nullptr;
    const char* missing_menu = hbm.calc == 0                          ? "HBMCalc"
                               : hbm.select == 0 && !hbm.calc_selects ? "HBMGetSelectBtnNum"
                                                                      : nullptr;
    // GameCube controllers as Classic Controllers need only the KPAD read
    // and WPADProbe: without the HOME Menu's functions (Donkey Kong Country
    // Returns' HBMCalc isn't found) they still go in, and the combo stays
    // the way back.
    if (missing_read != nullptr || (missing_menu != nullptr && !out.standin)) {
        logf("GameCube adapter: no HOME Menu by the controller (the combo is the way back): %s was not found\n",
             missing_read != nullptr ? missing_read : missing_menu);
        return;
    }
    out.kpad_read = kpad.address;
    out.kpad_status_bytes = kpad.status_bytes;
    out.kpad_takes_error = kpad.takes_error;
    out.wpad_probe = probe;
    // WPADGetInfoAsync for every stand-in launch: a 2006 KPAD game waits on
    // its answer (the stand-in gives one); a later game's blocking
    // WPADGetInfo would sleep for a real Wii Remote's reply (Mario Strikers
    // Charged after its title), so there it's busy and returns at once.
    // The 2006 WPAD's by its marks; a later one's through its blocking
    // caller, which loads WPAD's control-block table (the 2006 marks also
    // fit another function there: Mario Strikers Charged).
    // A later WPAD whose blocking WPADGetInfo has the request built in (no
    // WPADGetInfoAsync to answer: Scarface: The World Is Yours, whose open
    // world checks the battery every 20 to 60 s) sleeps even with no Wii
    // Remote there; that function is hooked instead, busy before it runs.
    // One scan of the later WPAD's connect table serves all its uses (here
    // and the callback slot below; CodeRabbit on #616).
    WpadConnect2006 later_connect;
    if (out.standin && !old_kpad) later_connect = find_wpad_connect_later(text);
    const std::uint32_t later_table = later_connect.table;
    out.wpad_info = !out.standin ? 0 : old_kpad ? find_wpad_get_info(text) : find_wpad_get_info_later(text, later_table);
    out.info_answers = old_kpad ? RTGCWII_INFO_ANSWER : RTGCWII_INFO_BUSY;
    if (out.standin && !old_kpad && out.wpad_info == 0) {
        out.wpad_info = find_wpad_get_info_blocking(text, later_table);
        if (out.wpad_info != 0) out.info_answers = RTGCWII_INFO_BLOCKING;
    }
    // A later WPAD's WPADGetInfoAsync that no blocking WPADGetInfo calls:
    // the game asks it itself and waits for the callback (Ghostbusters: The
    // Video Game, whose "Communications with the Wii Remote have been
    // interrupted" never cleared). Nothing sleeps on it, so it's answered as
    // in a 2006 KPAD game.
    if (out.standin && !old_kpad && out.wpad_info == 0) {
        out.wpad_info = find_wpad_get_info_async_later(text, later_table);
        if (out.wpad_info != 0) out.info_answers = RTGCWII_INFO_ANSWER;
    }
    if (out.standin) {
        if (out.info_answers == RTGCWII_INFO_BLOCKING)
            logf("GameCube adapter: WPADGetInfo at 0x%08x, its request built in (busy on the stand-in's channel "
                 "before it runs, so it doesn't sleep)\n",
                 out.wpad_info);
        else if (out.wpad_info != 0)
            logf("GameCube adapter: WPADGetInfoAsync at 0x%08x (%s)\n", out.wpad_info,
                 out.info_answers != RTGCWII_INFO_ANSWER
                     ? "busy on the stand-in's channel, so a blocking WPADGetInfo doesn't sleep"
                 : old_kpad ? "the 2006 KPAD game waits on its answer; the stand-in gives one"
                            : "the game asks it itself and waits on its answer; the stand-in gives one");
        else
            logf("GameCube adapter: WPADGetInfoAsync not found: %s\n",
                 old_kpad ? "a 2006 KPAD game may not take the stand-in"
                          : "a game that waits on a Wii Remote's info may stop there");
    }
    if (old_kpad) {
        const WpadConnect2006 connect06 = find_wpad_connect_2006(text);
        out.wpad_connect_table = connect06.table;
        out.wpad_connect_offset = connect06.offset;
        if (connect06.table != 0)
            logf("GameCube adapter: the 2006 WPAD's connect callbacks (blocks from the table at 0x%08x, the callback "
                 "at +%u): the stand-in is reported connected to the game's callback\n",
                 connect06.table, connect06.offset);
    }
    if (missing_menu != nullptr) {
        logf("GameCube adapter: no HOME Menu by the controller (the combo is the way back): %s was not found; the "
             "KPAD read at 0x%08x (%u-byte statuses%s) and WPADProbe at 0x%08x go in for the GameCube "
             "controllers' stand-in\n",
             missing_menu, kpad.address, kpad.status_bytes, kpad.takes_error ? ", with the error's address" : "",
             probe);
    } else {
        out.hbm_calc = hbm.calc;
        out.hbm_select = hbm.select;
        out.hbm_calc_selects = hbm.calc_selects;
        logf("GameCube adapter: the HOME Menu by the controller: the KPAD read at 0x%08x (%u-byte statuses%s), "
             "WPADProbe at 0x%08x, HBMCalc at 0x%08x, HBMGetSelectBtnNum at 0x%08x\n",
             kpad.address, kpad.status_bytes, kpad.takes_error ? ", with the error's address" : "", probe, hbm.calc,
             hbm.select);
        if (hbm.calc_selects)
            logf("GameCube adapter: no HBMGetSelectBtnNum in this game: HBMCalc returns the button the HOME Menu "
                 "ended on itself, so its hook takes it there\n");
    }
    // Optional, for the Wii Remote + Nunchuk form: KPAD's camera switch,
    // which a game turns on for its pointer menus, shows the stand-in's
    // pointer while it's on.
    // In the code as the packs' patches leave it (CodeRabbit on #610): a
    // pack that moves or changes the switch isn't read at its old place.
    std::vector<CodeRange> dpd_view;
    const bool have_view = code_with_patches(text, patched, dpd_view);
    if (have_view) out.kpad_dpd = find_kpad_enable_dpd(dpd_view);
    if (out.kpad_dpd.enable != 0) {
        logf("GameCube adapter: KPADEnableDPD at 0x%08x (its switch at 0x%08x + channel * %u + 0x%x: with GameCube "
             "controllers as Wii Remotes + Nunchuks, the pointer shows while the game has it on)\n",
             out.kpad_dpd.enable, out.kpad_dpd.base, out.kpad_dpd.stride, out.kpad_dpd.offset);
    } else if (have_view) {
        // A game that never links KPADEnableDPD keeps the camera as KPAD
        // set it at its start (Super Mario Galaxy 2: on): the same switch,
        // found where KPAD reads it.
        out.kpad_dpd = find_kpad_dpd_switch(dpd_view);
        if (out.kpad_dpd.enable != 0)
            logf("GameCube adapter: KPAD's camera switch at 0x%08x + channel * %u + 0x%x (read at 0x%08x; the game "
                 "has no KPADEnableDPD): the pointer shows while it's on\n",
                 out.kpad_dpd.base, out.kpad_dpd.stride, out.kpad_dpd.offset, out.kpad_dpd.enable);
    }
    if (out.kpad_dpd.enable == 0)
        logf("GameCube adapter: no KPAD camera switch (the 2006 KPAD has none): the pointing and Nunchuk forms keep "
             "the pointer on, the sideways form tilts\n");
    // Optional: where the game has it (Mario Kart Wii), it reads a Classic
    // Controller's buttons from there, and the stand-in fills it too.
    const KpadUnified unified = find_kpad_unified(text);
    out.kpad_unified = unified.address;
    out.kpad_unified_bytes = unified.status_bytes;
    if (unified.address != 0)
        logf("GameCube adapter: KPADGetUnifiedWpadStatus at 0x%08x (%u-byte statuses): the stand-in's raw status "
             "goes there too\n",
             unified.address, unified.status_bytes);
    // Optional too: the game's own connect callbacks, told as the stand-in
    // comes and goes (GoldenEye 007 reads only the channels they heard of).
    const KpadConnect connect = find_kpad_connect(text, kpad.address);
    if (connect.address != 0 && connect.stride <= 0xFFFFu) {
        out.kpad_connect = connect.block + connect.offset;
        out.kpad_connect_stride = connect.stride;
        logf("GameCube adapter: KPADSetConnectCallback at 0x%08x (callbacks at 0x%08x, every %u bytes): the stand-in "
             "is reported connected to the game's callback\n",
             connect.address, out.kpad_connect, connect.stride);
    }
    // The stand-in below KPAD, for a game that reads WPAD itself and hears
    // of its controllers through WPAD's own connect callback (Punch-Out!!):
    // WPADRead gives the stand-in's report and WPADSetDataFormat is answered
    // for it (in the Wii Remote forms' builds only: the form is picked after
    // this, and install_pad_hook leaves them out of the others), and WPAD's
    // callback is told where KPAD has none of its own.
    if (out.standin) {
        out.wpad_read = find_wpad_read(text, &out.wpad_read_unusable);
        out.wpad_set_format = find_wpad_set_format(text);
        logf("GameCube adapter: WPADRead %s0x%08x, WPADSetDataFormat %s0x%08x (with GameCube controllers as Wii "
             "Remotes, a game that reads WPAD itself gets the stand-in's reports)\n",
             out.wpad_read != 0 ? "at " : "not found, ", out.wpad_read,
             out.wpad_set_format != 0 ? "at " : "not found, ", out.wpad_set_format);
        // The game's Wii Remote rumble, passed to the stand-in's GameCube
        // controller (#658), and the console's rumble setting, which WPAD
        // checks only for a Wii Remote that is there (the stand-in's isn't).
        // Without the setting's address (no r13 found) the hook stays out:
        // the stand-in mustn't rumble while the console's rumble is off
        // (CodeRabbit, #29).
        const WpadMotor motor = find_wpad_control_motor(text);
        const bool routed = motor.address != 0 && small_data != 0;
        out.wpad_motor = routed ? motor.address : 0u;
        out.rumble_setting = routed ? small_data + static_cast<std::uint32_t>(motor.rumble_setting) : 0u;
        out.wpad_motor_load = routed ? motor.setting_load : 0u;
        out.wpad_motor_load_word = routed ? motor.setting_load_word : 0u;
        if (routed)
            logf("GameCube adapter: WPADControlMotor at 0x%08x, the rumble setting at 0x%08x: the game's Wii Remote "
                 "rumble reaches the stand-in's GameCube controller\n",
                 motor.address, out.rumble_setting);
        else if (motor.address != 0)
            logf("GameCube adapter: WPADControlMotor at 0x%08x, but the console's rumble setting can't be found "
                 "(no small-data base): no rumble through the stand-in\n",
                 motor.address);
        else
            logf("GameCube adapter: WPADControlMotor not found: no rumble through the stand-in\n");
        // WPAD's connect callback slot: the 2006 one (find_home_menu), else
        // the later one, which is told only where KPAD has no callback of
        // its own; the extension callback's sits beside it either way.
        WpadConnect2006 slot;
        slot.table = out.wpad_connect_table;
        slot.offset = out.wpad_connect_offset;
        if (slot.table == 0) slot = old_kpad ? find_wpad_connect_later(text) : later_connect;
        if (out.kpad_connect == 0 && out.wpad_connect_table == 0) {
            out.wpad_connect_table = slot.table;
            out.wpad_connect_offset = slot.offset;
            out.wpad_connect_later = slot.table != 0;
            if (slot.table != 0)
                logf("GameCube adapter: WPAD's connect callbacks (blocks from the table at 0x%08x, the callback at "
                     "+%u): the stand-in is reported connected to the game's callback\n",
                     slot.table, slot.offset);
        }
        // The game's WPAD extension callback, told the stand-in's attachment
        // after each "connected" (Super Mario Galaxy 2 asks for a Nunchuk
        // until it hears).
        const WpadConnect2006 ext = find_wpad_extension(text, slot);
        out.wpad_ext_table = ext.table;
        out.wpad_ext_offset = ext.offset;
        if (ext.table != 0)
            logf("GameCube adapter: WPAD's extension callbacks (blocks from the table at 0x%08x, the callback at "
                 "+%u): the game hears of the stand-in's attachment\n",
                 ext.table, ext.offset);
        else
            logf("GameCube adapter: WPAD's extension callbacks not found\n");
    }
}

// The game as loaded, read in place (nothing here writes to it).
class LoadedGame final : public MemoryAccess {
public:
    bool read(std::uint32_t address, std::uint8_t* out, std::size_t length) override {
        std::memcpy(out, reinterpret_cast<const void*>(address), length);
        return true;
    }
    bool write(std::uint32_t, const std::uint8_t*, std::size_t) override { return false; }
};

}  // namespace

bool pad_read_in_place(std::uint32_t address) {
    // As far as the search took an error store to belong to a function
    // (function_start walks back 0x1000 bytes), plus the store's own five
    // words; it stops at the end of its RAM.
    constexpr std::uint32_t kWindow = 0x1000 + 5 * 4;
    const std::uint32_t ram_end = address < 0x90000000u ? 0x81800000u : 0x94000000u;
    if (address >= ram_end || (address & 3u) != 0) return false;
    const std::uint32_t bytes = std::min(kWindow, ram_end - address);
    const std::vector<CodeRange> code = {{address, reinterpret_cast<const std::uint8_t*>(address), bytes}};
    return is_pad_read(code, address);
}

// What the patcher will write, as apply_memory_patches goes: in document
// order, a plain patch with an `original` guard only where the guard
// matches the game as loaded with the earlier writes over it, and a search
// patch wherever its `original` is found in the game's program (`image`,
// its DOL's sections) with the earlier writes over it, at every match. An
// ocarina patch's value is the pattern it looks for (it writes only a
// branch), so it writes nothing here. `applies`: one flag per patch (a
// search with no match writes nothing); `writes`: each write in order.
struct PackWrite {
    std::uint32_t at;
    std::size_t patch;
};
struct PackWrites {
    std::vector<bool> applies;
    std::vector<PackWrite> writes;
    bool incomplete = false;  // more writes than the planning follows (plan_pack_writes)
    std::vector<CodeRange> program;  // the game's program as loaded (the regions the patcher searches)
    // Where file patches that apply go (their bytes aren't read yet here),
    // and which patch each is (document order: a later write over its bytes
    // decides them).
    struct File {
        std::uint32_t at;
        std::size_t patch;
    };
    std::vector<File> files;
};

PackWrites plan_pack_writes(const std::vector<MemoryPatch>& patches, const std::vector<CodeRange>& image) {
    // Past these the planning would hold the launch up (each byte it checks
    // looks through the earlier writes): the plan is then incomplete, and
    // the checks can't vouch for the pack (as PatchedCode gives up past
    // kMaxPreviewedPatches).
    constexpr std::size_t kMaxMatches = 1024;  // per search patch
    constexpr std::size_t kMaxWrites = PatchedCode::kMaxPreviewedPatches;
    PackWrites out;
    // Sized by the pack: asked for without throwing, and a plan the memory
    // can't hold is one the checks can't vouch for (AGENTS.md's rule;
    // CodeRabbit on #651).
    if (!try_assign(out.applies, patches.size(), false)) {
        out.incomplete = true;
        return out;
    }
    // (A copy sized by the disc's loads: AGENTS.md's rule; CodeRabbit on #650.)
    if (!try_assign_range(out.program, image.begin(), image.end())) {
        out.incomplete = true;
        return out;
    }
    // Each byte read where an earlier write may reach looks through every
    // earlier write, which the search budget below doesn't count (it counts
    // the places searched): those looks have a budget of their own, a few
    // tenths of a second's work. Past it the plan is incomplete, and the
    // stand-in steps aside (CodeRabbit on #651).
    constexpr std::uint64_t kMaxWriteLooks = std::uint64_t(1) << 24;
    std::uint64_t write_looks = 0;
    bool overworked = false;
    // The low-memory globals the handover writes (boot.cpp) go in after this
    // plan and before the patches: the fixed ones read as the handover leaves
    // them, both for a disc and a channel; the rest (console type, arenas,
    // BI2, the launch's place and code) can't be judged here, so a guard
    // that reads one leaves the plan incomplete (CodeRabbit on #651).
    struct HandoverWord {
        std::uint32_t at, value;
    };
    static constexpr HandoverWord kHandoverFixed[] = {{0x80000020, 0x0D15EA5E}, {0x80000024, 1},
                                                      {0x80000028, 0x01800000}, {0x800000EC, 0x81800000},
                                                      {0x800000F0, 0x01800000}, {0x800000F8, 0x0E7BE2C0},
                                                      {0x800000FC, 0x2B73A840}};
    static constexpr std::uint32_t kHandoverUnknown[][2] = {{0x8000002C, 0x80000030}, {0x80000034, 0x80000038},
                                                            {0x800000F4, 0x800000F8}, {0x80003110, 0x80003114},
                                                            {0x80003124, 0x8000312C}, {0x80003140, 0x80003144},
                                                            {0x80003180, 0x8000319C}};
    bool unjudged = false;
    // No game's program is loaded over those words: one that is would have
    // its searches read them as they are before the handover, so its plan
    // can't be judged (CodeRabbit CLI).
    for (const CodeRange& r : image) {
        const std::uint64_t lo = r.address, hi = lo + r.size;
        if ((lo < 0x80000100u && hi > 0x80000000u) || (lo < 0x800031A0u && hi > 0x80003100u)) {
            out.incomplete = true;
            return out;
        }
    }
    const auto byte_at = [&](std::uint32_t address, std::uint8_t& value) {
        const std::uint32_t ram_end = address < 0x90000000u ? 0x81800000u : 0x94000000u;
        if (address < 0x80000000u || address >= ram_end) return false;
        write_looks += out.writes.size();
        if (write_looks > kMaxWriteLooks) {
            overworked = true;
            return false;
        }
        // libogc's exception stubs at 0x80001000-0x800012ff are cleared
        // before the patches go in (boot.cpp), so a guard there reads 0.
        value = address - 0x80001000u < 0x300u ? 0 : *reinterpret_cast<const volatile std::uint8_t*>(address);
        for (const HandoverWord& h : kHandoverFixed) {
            if (address - h.at < 4u) value = static_cast<std::uint8_t>(h.value >> (8 * (3 - (address - h.at))));
        }
        bool unknown = false;
        for (const auto& range : kHandoverUnknown) {
            if (address >= range[0] && address < range[1]) unknown = true;
        }
        // The pack's writes go in after the handover, so an earlier one over
        // it settles the byte (CodeRabbit CLI).
        for (const PackWrite& w : out.writes) {  // the latest write over it wins
            const std::vector<std::uint8_t>& bytes = patches[w.patch].value;
            if (address >= w.at && address - w.at < bytes.size()) {
                value = bytes[address - w.at];
                unknown = false;
            }
        }
        if (unknown) {
            unjudged = true;
            return false;
        }
        return true;
    };
    const auto matches_at = [&](std::uint32_t at, const std::vector<std::uint8_t>& pattern) {
        for (std::size_t k = 0; k < pattern.size(); ++k) {
            std::uint8_t now = 0;
            if (!byte_at(at + static_cast<std::uint32_t>(k), now) || now != pattern[k]) return false;
        }
        return true;
    };
    // Where an earlier file patch that applies may have written: its bytes
    // aren't read yet here, nor its length (up to the largest a file may
    // be), so a guard or a search that reads there can't be judged.
    const auto in_files = [&](std::uint64_t from, std::uint64_t to) {  // [from, to)
        if (from >= to) return false;  // a guard that reads nothing (an unconditional patch)
        for (const PackWrites::File& f : out.files) {
            if (from < std::uint64_t(f.at) + kMaxMemoryValueBytes && f.at < to) return true;
        }
        return false;
    };
    const auto program_in_files = [&]() {
        for (const CodeRange& r : image) {
            if (in_files(r.address, std::uint64_t(r.address) + r.size)) return true;
        }
        return false;
    };
    // What the searches below may read, together: the patcher's own
    // launch-wide budget (kMaxSearchBytes), so a pack of many searches that
    // match nothing can't keep the preview going longer than the patching
    // would. Past it the plan is incomplete, and the stand-in steps aside
    // (CodeRabbit on #650).
    std::uint64_t search_budget = kMaxSearchBytes;
    const auto charge = [&search_budget](std::uint64_t from, std::uint64_t last, std::size_t n) {
        if (from > last) return true;  // nothing of this section is searched
        const std::uint64_t want = last - from + n;
        if (want > search_budget) return false;
        search_budget -= want;
        return true;
    };
    for (std::size_t i = 0; i < patches.size(); ++i) {
        // (A search cut short by the looks' budget may have missed a match.)
        if (overworked) {
            out.incomplete = true;
            return out;
        }
        const MemoryPatch& patch = patches[i];
        // A file patch: its guard judged like any other's, its place noted.
        // A file-backed search can't be planned (its bytes aren't read yet
        // and its places are wherever its pattern matches): the checks
        // can't vouch for such a pack.
        if (patch.search && !patch.ocarina && !patch.original.empty() && program_in_files()) {
            out.incomplete = true;
            return out;
        }
        if (!patch.valuefile.empty() && patch.value.empty() && patch.search) {
            // ...when its pattern is there: one that matches nowhere
            // writes nothing.
            // Only the program image, as the search itself reads only the
            // loaded sections: the game's own bytes (a plain compare), or,
            // where an earlier write reaches, the writes over them.
            const std::uint64_t align = search_stride(patch.align);  // as the patcher takes it
            const std::size_t n = patch.original.size();
            // Starts whose pattern reaches into an earlier write are checked
            // with the writes over them: a pattern an earlier patch replaced
            // isn't there when this search runs (CodeRabbit, fork #25).
            std::vector<std::pair<std::uint64_t, std::uint64_t>> near;
            if (!try_reserve(near, out.writes.size())) {
                out.incomplete = true;
                return out;
            }
            for (const PackWrite& w : out.writes) {
                const std::uint64_t lo = w.at >= n ? w.at - n + 1 : 0;
                near.push_back({lo, std::uint64_t(w.at) + patches[w.patch].value.size()});
            }
            std::sort(near.begin(), near.end());
            bool found = false;
            for (const CodeRange& r : image) {
                if (found || n == 0 || r.size < n) continue;
                std::size_t next = 0;  // sections aren't in address order
                std::uint64_t pos = r.address;
                if (pos % align != 0) pos += align - pos % align;
                const std::uint64_t last = std::uint64_t(r.address) + r.size - n;
                if (!charge(pos, last, n)) {
                    out.incomplete = true;
                    return out;
                }
                for (; pos <= last && !found; pos += align) {
                    while (next < near.size() && near[next].second <= pos) ++next;
                    bool overlaid = false;
                    for (std::size_t k = next; !overlaid && k < near.size() && near[k].first <= pos; ++k)
                        overlaid = pos < near[k].second;
                    const std::uint8_t* raw = r.bytes + (pos - r.address);
                    found = overlaid ? matches_at(static_cast<std::uint32_t>(pos), patch.original)
                                     : raw[0] == patch.original[0] && std::memcmp(raw, patch.original.data(), n) == 0;
                }
            }
            if (found) {
                out.incomplete = true;
                return out;
            }
            continue;
        }
        if (!patch.valuefile.empty() && patch.value.empty()) {
            if (patch.has_offset && !patch.search && !patch.ocarina &&
                in_files(memory_patch_target(patch), std::uint64_t(memory_patch_target(patch)) + patch.original.size())) {
                out.incomplete = true;
                return out;
            }
            if (patch.has_offset && !patch.search && !patch.ocarina &&
                matches_at(memory_patch_target(patch), patch.original)) {
                out.applies[i] = true;
                if (!try_push_back(out.files, PackWrites::File{memory_patch_target(patch), i})) {
                    out.incomplete = true;
                    return out;
                }
            }
            continue;
        }
        if (patch.ocarina || patch.value.empty()) continue;
        if (patch.search) {
            if (patch.original.empty()) continue;
            const std::uint64_t align = search_stride(patch.align);  // as the patcher takes it
            const std::size_t step = std::max(patch.original.size(), patch.value.size());
            // Starts whose pattern reaches into an earlier write: the bytes
            // there may be the write's, not the game's, so those are checked
            // whatever the game's byte (as disjoint ranges, in order).
            std::vector<std::pair<std::uint64_t, std::uint64_t>> near;
            if (!try_reserve(near, out.writes.size())) {
                out.incomplete = true;
                return out;
            }
            for (const PackWrite& w : out.writes) {
                const std::uint64_t lo = w.at >= patch.original.size() ? w.at - patch.original.size() + 1 : 0;
                near.push_back({lo, std::uint64_t(w.at) + patches[w.patch].value.size()});
            }
            std::sort(near.begin(), near.end());
            std::size_t next = 0;
            const auto near_write = [&](std::uint64_t pos) {
                while (next < near.size() && near[next].second <= pos) ++next;
                for (std::size_t n = next; n < near.size() && near[n].first <= pos; ++n) {
                    if (pos < near[n].second) return true;
                }
                return false;
            };
            std::size_t found = 0;
            // One cursor for all the sections, in the loader's order, as
            // apply_search keeps it: after a match in a higher section, a
            // lower one is searched only past it.
            std::uint64_t from = 0;
            for (const CodeRange& r : image) {
                if (r.size < patch.original.size()) continue;
                next = 0;  // sections aren't in address order
                std::uint64_t pos = std::max<std::uint64_t>(r.address, from);
                if (pos % align != 0) pos += align - pos % align;
                const std::uint64_t last = std::uint64_t(r.address) + r.size - patch.original.size();
                if (!charge(pos, last, patch.original.size())) {
                    out.incomplete = true;
                    return out;
                }
                while (pos <= last) {
                    // Where no earlier write reaches, the game's own bytes
                    // decide (a plain compare); near one, the pattern is
                    // checked with the earlier writes over it.
                    const std::uint8_t* raw = r.bytes + (pos - r.address);
                    const bool overlaid = near_write(pos);
                    if (overlaid ? matches_at(static_cast<std::uint32_t>(pos), patch.original)
                                 : raw[0] == patch.original[0] &&
                                       std::memcmp(raw, patch.original.data(), patch.original.size()) == 0) {
                        // One more write than the planning follows: incomplete
                        // (a plan with exactly the limit is complete).
                        if (found >= kMaxMatches || out.writes.size() >= kMaxWrites) {
                            out.incomplete = true;
                            return out;
                        }
                        if (!try_push_back(out.writes, PackWrite{static_cast<std::uint32_t>(pos), i})) {
                            out.incomplete = true;
                            return out;
                        }
                        out.applies[i] = true;
                        ++found;
                        pos += step;
                        from = pos;
                        if (pos % align != 0) pos += align - pos % align;
                        continue;
                    }
                    pos += align;
                }
            }
            continue;
        }
        if (!patch.has_offset) continue;
        const std::uint32_t at = memory_patch_target(patch);
        if (in_files(at, std::uint64_t(at) + patch.original.size())) {
            out.incomplete = true;
            return out;
        }
        if (!matches_at(at, patch.original)) continue;
        if (out.writes.size() >= kMaxWrites) {
            out.incomplete = true;
            return out;
        }
        out.applies[i] = true;
        if (!try_push_back(out.writes, PackWrite{at, i})) {
            out.incomplete = true;
            return out;
        }
    }
    out.incomplete = out.incomplete || overworked || unjudged;
    return out;
}

// The pack's writes as they end up, joined: writes whose words touch or
// overlap make one span, widened to whole words (the searches read
// instructions at word steps from a range's start: a one-byte write just
// before a PADRead would otherwise shift every instruction after it,
// CodeRabbit CLI, fork #16), so a PADRead or a port read split across two
// writes is still one (fork #16; CodeRabbit, fork #25). Each byte is the
// last planned write's over it, plain or search, else the game's (only in a
// word a write touches: no game instruction is taken in whole). Each span
// is built once from the writes over it, so the copies are no bigger than
// the memory written; past kMaxSpanBytes in all, false (the write limit
// doesn't bound what many large matches of one place copy: a plan the
// checks can't follow, CodeRabbit, fork #25).
using SearchSpans = std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>>;
constexpr std::uint64_t kMaxSpanBytes = std::uint64_t(2) << 20;
bool pack_spans(const std::vector<MemoryPatch>& patches, const PackWrites& plan, SearchSpans& spans) {
    spans.clear();
    std::vector<std::pair<std::uint64_t, std::uint64_t>> words;  // [from, to), whole words
    // The copies below are sized by the pack: asked for without throwing,
    // and spans that don't fit in memory are spans the checks can't follow
    // (AGENTS.md's rule; CodeRabbit on #651).
    if (!try_reserve(words, plan.writes.size())) return false;
    for (const PackWrite& w : plan.writes) {
        const std::uint64_t from = w.at & ~std::uint64_t(3);
        const std::uint64_t to = (std::uint64_t(w.at) + patches[w.patch].value.size() + 3) & ~std::uint64_t(3);
        words.push_back({from, to});
    }
    std::sort(words.begin(), words.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> joined;
    if (!try_reserve(joined, words.size())) return false;
    for (const auto& r : words) {
        if (!joined.empty() && r.first <= joined.back().second) {
            joined.back().second = std::max(joined.back().second, r.second);
            continue;
        }
        joined.push_back(r);
    }
    std::uint64_t total = 0;
    for (const auto& r : joined) {
        // Only game RAM is read below (MEM1, or MEM2 to its end, as
        // byte_at's guards): a write reaching past it is one the checks
        // can't follow (CodeRabbit, fork #25).
        const bool mem1 = r.first >= 0x80000000u && r.second <= 0x81800000u;
        const bool mem2 = r.first >= 0x90000000u && r.second <= 0x94000000u;
        if (!mem1 && !mem2) return false;
        total += r.second - r.first;
    }
    if (total > kMaxSpanBytes) return false;
    // Which patch last wrote each byte (kNone: none, the game's).
    constexpr std::size_t kNone = ~std::size_t(0);
    std::vector<std::vector<std::size_t>> last;
    if (!try_reserve(spans, joined.size()) || !try_reserve(last, joined.size())) return false;
    for (const auto& r : joined) {
        const std::size_t n = static_cast<std::size_t>(r.second - r.first);
        std::vector<std::uint8_t> bytes;
        std::vector<std::size_t> by;
        if (!try_assign(bytes, n, std::uint8_t(0)) || !try_assign(by, n, kNone)) return false;
        spans.push_back({static_cast<std::uint32_t>(r.first), std::move(bytes)});
        last.push_back(std::move(by));
    }
    // Every write, in order, over the spans it reaches (a later one wins).
    for (const PackWrite& w : plan.writes) {
        const std::vector<std::uint8_t>& value = patches[w.patch].value;
        const std::uint64_t at = w.at, end = at + value.size();
        std::size_t k = static_cast<std::size_t>(
            std::upper_bound(joined.begin(), joined.end(), at,
                             [](std::uint64_t x, const std::pair<std::uint64_t, std::uint64_t>& r) { return x < r.first; }) -
            joined.begin());
        if (k != 0) --k;
        for (; k < joined.size() && joined[k].first < end; ++k) {
            const std::uint64_t lo = std::max(at, joined[k].first), hi = std::min(end, joined[k].second);
            for (std::uint64_t x = lo; x < hi; ++x) {
                spans[k].second[x - joined[k].first] = value[x - at];
                last[k][x - joined[k].first] = w.patch;
            }
        }
    }
    // The game's own bytes in the rest of the words a write touches.
    for (std::size_t k = 0; k < spans.size(); ++k) {
        for (std::size_t x = 0; x < spans[k].second.size(); ++x) {
            if (last[k][x] != kNone) continue;
            const std::uint32_t address = spans[k].first + static_cast<std::uint32_t>(x);
            // libogc's exception stubs are cleared before the patches go
            // in (boot.cpp), as byte_at reads them.
            spans[k].second[x] =
                address - 0x80001000u < 0x300u ? 0 : *reinterpret_cast<const volatile std::uint8_t*>(address);
        }
    }
    // A word a later file patch may still write over (its bytes aren't
    // read yet here, up to the largest a file may be) where no write after
    // it decides every byte is cut out, and the span split there: the
    // launch may leave other bytes there, and a file's own bytes aren't
    // looked at either; the words around it stay (CodeRabbit CLI, fork #25).
    if (!plan.files.empty()) {
        SearchSpans kept;
        for (std::size_t k = 0; k < spans.size(); ++k) {
            const std::uint64_t lo = joined[k].first;
            std::vector<bool> open;
            if (!try_assign(open, spans[k].second.size(), false)) return false;
            for (const PackWrites::File& f : plan.files) {
                const std::uint64_t from = std::max<std::uint64_t>(lo, f.at);
                const std::uint64_t to = std::min<std::uint64_t>(joined[k].second, std::uint64_t(f.at) + kMaxMemoryValueBytes);
                for (std::uint64_t x = from; x < to; ++x) {
                    const std::size_t by = last[k][x - lo];
                    if (by == kNone || by < f.patch) open[(x - lo) & ~std::uint64_t(3)] = true;  // its word
                }
            }
            std::size_t run = 0;  // the start of the words kept so far
            for (std::size_t w = 0; w <= spans[k].second.size(); w += 4) {
                if (w < spans[k].second.size() && !open[w]) continue;
                if (w > run) {
                    std::vector<std::uint8_t> piece;
                    if (!try_assign_range(piece, spans[k].second.begin() + static_cast<std::ptrdiff_t>(run),
                                          spans[k].second.begin() + static_cast<std::ptrdiff_t>(w)) ||
                        !try_push_back(kept, std::make_pair(spans[k].first + static_cast<std::uint32_t>(run),
                                                            std::move(piece))))
                        return false;
                }
                run = w + 4;
            }
        }
        spans = std::move(kept);
    }
    return true;
}

// Whether a pack's own bytes (what its memory patches write, joined where
// they touch: pack_spans; not the game code around them: a game's SI
// library reads the same registers) read the GameCube controller ports
// straight from the hardware (reads_gc_ports). A value kept in a file isn't
// loaded yet here, so isn't looked at.
bool pack_reads_gc_ports(const SearchSpans& spans) {
    for (const auto& span : spans) {
        if (reads_gc_ports(span.second.data(), span.second.size())) return true;
    }
    return false;
}

// Whether a pack's memory patches take over the game's Wii controller
// reads: a write that turns a `bl` (as loaded, before the patches) to
// WPADProbe or to the KPAD read (or the short KPADRead just before it, which
// hands its call on) into a `bl` into the pack's own code (a write of its,
// or anywhere in a program file it brings), as our own full packs reroute
// them (Kamen Rider: Dragon Knight's); or any write over the first words of
// WPADProbe or the KPAD read, where the stand-in's hooks would go and so
// can't (quatric's Kirby's Return to Dream Land patch hooks both there),
// or over WPADRead's (`wpad_read`, 0 for a form that doesn't hook it), which
// the Wii Remote forms' stand-in hooks too (CodeRabbit, fork #25).
// `spans`: the plan's writes joined (pack_spans; called only where they fit).
bool pack_wraps_wii_reads(const std::vector<MemoryPatch>& patches, const PackWrites& plan, const SearchSpans& spans,
                          std::uint32_t kpad_read, std::uint32_t wpad_probe, std::uint32_t wpad_read,
                          bool program_from_pack) {
    constexpr std::uint32_t kReadEntry = 0x20;  // KPADRead's few words ahead of the read itself
    const auto is_bl = [](std::uint32_t w) { return (w & 0xFC000003u) == 0x48000001u; };
    const auto bl_target = [](std::uint32_t at, std::uint32_t w) {
        std::uint32_t offset = w & 0x03FFFFFCu;
        if (offset & 0x02000000u) offset |= 0xFC000000u;  // a call back: sign-extended
        return at + offset;
    };
    // The word at `address` once every write is done, in order (a later
    // write over an earlier one wins), and whether any wrote a byte of it.
    const auto final_word = [&](std::uint32_t address, bool& written) {
        std::uint32_t word = *reinterpret_cast<const volatile std::uint32_t*>(address);
        written = false;
        for (const PackWrite& w : plan.writes) {
            const std::vector<std::uint8_t>& bytes = patches[w.patch].value;
            for (std::uint32_t b = 0; b < 4; ++b) {
                const std::uint32_t where = address + b;
                if (where < w.at || where - w.at >= bytes.size()) continue;
                const unsigned shift = 8u * (3u - b);
                word = (word & ~(0xFFu << shift)) | (std::uint32_t(bytes[where - w.at]) << shift);
                written = true;
            }
        }
        return word;
    };
    // The pack's own code: bytes one of its writes put there, in a program
    // file it brings (its loaded sections), or where a patch whose value is
    // in a file goes (not loaded yet here, so up to the largest such file:
    // our LEGO Star Wars III pack's code blob).
    const auto pack_code = [&](std::uint32_t address) {
        if (program_from_pack) {
            for (const CodeRange& r : plan.program) {
                if (address >= r.address && address - r.address < r.size) return true;
            }
        }
        // (Only file patches that apply, as planned; a file's length isn't
        // known until it's read, so the largest a file may be stands in.)
        for (const PackWrites::File& f : plan.files) {
            if (address >= f.at && address - f.at < kMaxMemoryValueBytes) return true;
        }
        for (const PackWrite& w : plan.writes) {
            if (address >= w.at && address - w.at < patches[w.patch].value.size()) return true;
        }
        return false;
    };
    // Over the function's first few words, changed: the pack's hook is there,
    // at the entry or just past it (a hook that keeps the `stwu` and
    // branches from the next word still runs beside the stand-in's); a
    // write putting the same words back hooks nothing.
    constexpr std::uint32_t kEntryWords = 4;
    // Whether a byte of the word at `address` may end up a file patch's
    // (its bytes not read yet here, up to the largest a file may be): one
    // in a file patch's reach that no later write of known bytes covers
    // (a later write decides that byte, as final_word reads it).
    const auto file_left = [&](std::uint32_t address) {
        for (const PackWrites::File& f : plan.files) {
            for (std::uint32_t b = 0; b < 4; ++b) {
                const std::uint32_t byte = address + b;
                if (byte < f.at || byte - f.at >= kMaxMemoryValueBytes) continue;
                bool decided = false;
                for (const PackWrite& w : plan.writes) {
                    if (w.patch > f.patch && byte >= w.at && byte - w.at < patches[w.patch].value.size()) {
                        decided = true;
                        break;
                    }
                }
                if (!decided) return true;
            }
        }
        return false;
    };
    for (const std::uint32_t entry : {wpad_probe, kpad_read, wpad_read}) {
        if (entry == 0 || entry >= 0x81800000u - 4 * kEntryWords) continue;
        for (std::uint32_t w = 0; w < kEntryWords; ++w) {
            if (file_left(entry + 4 * w)) return true;
        }
        for (std::uint32_t w = 0; w < kEntryWords; ++w) {
            const std::uint32_t at = entry + 4 * w;
            bool written = false;
            const std::uint32_t final = final_word(at, written);
            if (written && final != *reinterpret_cast<const volatile std::uint32_t*>(at)) return true;
        }
    }
    // A call to either in the game's program where a file patch may write
    // (any byte of the call's word), unless later known writes decide it.
    for (const PackWrites::File& file : plan.files) {
        for (const CodeRange& r : plan.program) {
            const std::uint64_t from = std::max<std::uint64_t>(file.at, r.address) & ~std::uint64_t(3);
            const std::uint64_t to = std::min<std::uint64_t>(std::uint64_t(file.at) + kMaxMemoryValueBytes,
                                                             std::uint64_t(r.address) + r.size);
            for (std::uint64_t at = from; at < to && at + 4 <= std::uint64_t(r.address) + r.size; at += 4) {
                const std::uint32_t old = *reinterpret_cast<const volatile std::uint32_t*>(static_cast<std::uint32_t>(at));
                if (!is_bl(old) || !file_left(static_cast<std::uint32_t>(at))) continue;
                const std::uint32_t target = bl_target(static_cast<std::uint32_t>(at), old);
                // WPADRead too where the stand-in's form hooks it (CodeRabbit
                // on #650).
                if ((wpad_probe != 0 && target == wpad_probe) || (wpad_read != 0 && target == wpad_read) ||
                    (kpad_read != 0 && target <= kpad_read && kpad_read - target <= kReadEntry))
                    return true;
            }
        }
    }
    // Every word a write touches (a call rerouted inside a longer write
    // counts as much as a 4-byte one), as it ends up after all the writes:
    // the spans (pack_spans) hold exactly those words, each built once, so
    // each is checked once however many writes repeat over it (CodeRabbit
    // on #650).
    for (const auto& span : spans) {
        const std::vector<std::uint8_t>& bytes = span.second;
        for (std::size_t x = 0; x + 4 <= bytes.size(); x += 4) {
            const std::uint32_t at = span.first + static_cast<std::uint32_t>(x);
            // Only a word that called either can be rerouted.
            const std::uint32_t old = *reinterpret_cast<const volatile std::uint32_t*>(at);
            if (!is_bl(old)) continue;
            const std::uint32_t target = bl_target(at, old);
            if (!((wpad_probe != 0 && target == wpad_probe) || (wpad_read != 0 && target == wpad_read) ||
                  (kpad_read != 0 && target <= kpad_read && kpad_read - target <= kReadEntry)))
                continue;
            const std::uint32_t now = (std::uint32_t(bytes[x]) << 24) | (std::uint32_t(bytes[x + 1]) << 16) |
                                      (std::uint32_t(bytes[x + 2]) << 8) | bytes[x + 3];
            // A call the pack sends into its own code: the same call written
            // back, or one moved to other game code, reroutes nothing.
            if (!is_bl(now) || bl_target(at, now) == target) continue;
            if (pack_code(bl_target(at, now))) return true;
        }
    }
    return false;
}

// Whether a pack's writes, in the plan's order, leave a PADRead (or one the
// search can't be sure of): a search patch's writes, or a plain patch let
// through by one, aren't in PatchedCode's view (plain patches alone), so
// they're searched here (`spans`: the writes joined, pack_spans). `found`:
// what was found (its `read` 0 when unsure of it). Two PADControlMotor candidates there leave a single
// PADRead found, as find_pad_symbols_with_patches takes a plain patch's
// (CodeRabbit, fork #25).
bool search_writes_pad_read(const SearchSpans& spans, PadSymbols& found) {
    found = PadSymbols{};
    if (spans.empty()) return false;
    // Sized by the pack (AGENTS.md's rule; CodeRabbit on #650): where it
    // can't be held, the search can't be sure, which counts as a PADRead it
    // can't rule out (the stand-in steps aside, as for a plan too big).
    std::vector<CodeRange> ranges;
    if (!try_reserve(ranges, spans.size())) return true;
    for (const auto& span : spans) ranges.push_back({span.first, span.second.data(), span.second.size()});
    std::string error;
    const bool sure = find_pad_symbols(ranges, found, error);
    const bool read_unsure = !sure && error.find("PADRead") != std::string::npos;
    if (read_unsure) found.read = 0;
    if (!sure) found.control_motor = 0;
    return found.read != 0 || read_unsure;
}

void read_patched_code(const std::vector<MemoryPatch>& patches, PatchedCode& out) {
    LoadedGame game;
    std::string error;
    if (!out.build(patches, game, error))
        logf("GameCube adapter: a PADRead in the packs' memory patches isn't looked for: %s\n", error.c_str());
}

// What classic_route needs from the search (classicroute.hpp).
static ClassicRouteFacts classic_route_facts(const PadHook& out) {
    ClassicRouteFacts facts;
    facts.gamecube_form = out.standin_gamecube;
    facts.remote_form = out.standin_nunchuk || out.standin_sideways || out.standin_pointing;
    facts.wpad_read = out.wpad_read;
    facts.wpad_set_format = out.wpad_set_format;
    facts.kpad_read = out.kpad_read;
    facts.kpad_status_bytes = out.kpad_status_bytes;
    facts.wpad_read_unusable = out.wpad_read_unusable;
    return facts;
}

// Classic Controllers need no adapter, as GameCube controllers or as Wii
// Remotes, wherever the pad code reads them: a Wii U with no adapter, or an
// adapter whose handle can't be taken, still has them (CodeRabbit on #670).
static bool classic_without_adapter(const PadHook& out) { return out.classic.route != ClassicRoute::Off; }

bool find_pad_functions(const DolHeader& dol, bool demo, const std::vector<MemoryPatch>& patches,
                        const std::vector<MemoryRegion>& loaded, bool program_from_pack, bool standin, bool nunchuk,
                        bool sideways, bool pointing, bool gamecube, bool usb, bool native_home, PadHook& out,
                        std::string& why) {
    out = PadHook{};
    out.demo = demo;
    out.standin = standin;
    out.standin_nunchuk = standin && nunchuk;
    out.standin_sideways = standin && sideways;
    out.standin_pointing = standin && pointing;
    out.standin_gamecube = standin && gamecube;
    std::vector<CodeRange> text;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (s.used()) text.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    // A pack's PADRead in its <memory> patches is searched where it will
    // be written; the hooks go in after the patches, so they find it there.
    PatchedCode patched_code;
    read_patched_code(patches, patched_code);
    const std::vector<CodeRange>& patched = patched_code.ranges();
    PadSymbols pad;
    bool from_patch = false;
    std::string error;
    if (!find_pad_symbols_with_patches(text, patched, pad, from_patch, error)) {
        // Only the rumble routine unsure, in a game with no PADRead: the
        // stand-in needs no rumble hook, so it goes in without one; an
        // unsure PADRead, or one found beside it, still stops the launch's
        // hook (CodeRabbit on #651).
        const bool motor_only = error.find("PADRead") == std::string::npos;
        if (!(standin && motor_only && pad.read == 0)) {
            why = "the PAD search is unsure: " + error;
            return false;
        }
        logf("GameCube adapter: %s and no PADRead: the stand-in goes in without GameCube rumble\n", error.c_str());
        pad.control_motor = 0;
    }
    if (pad.read == 0 && !standin) {
        why = "this game has no GameCube controller support (no PADRead)";
        return false;
    }
    // (With no PADRead the pad code reads the Wii's own GameCube ports
    // itself, unless a pack's search patch adds one: decided below, once the
    // pack's writes are planned; CodeRabbit, fork #25.)
    if (pad.read == 0) {
        // GameCube controllers as Classic Controllers: the hook reads the
        // adapter itself from the game's KPAD reads (#587's question 4).
        // The screen stays lit through the Wii Remotes' dimming reset,
        // which GameCube presses never reach (there's no ports' one to use).
        // In the code as the packs' patches leave it, so a pack that
        // changes the reset (or the call to it) isn't missed: not found
        // there, none is used (CodeRabbit on #609).
        std::vector<CodeRange> view;
        pad.idle_reset =
            code_with_patches(text, patched, view) ? find_wii_remote_idle_reset(view, find_wpad_probe(view)) : 0;
        if (!out.standin_gamecube)
            logf("GameCube adapter: no PADRead in this game; the hook reads the GameCube controllers itself for "
                 "their stand-in, on the adapter and on the Wii's own ports\n");
    }
    out.read = pad.read;
    out.read_in_patch = from_patch;
    // A pack or the setting, never both, on the controller's input (#587).
    // A pack handles the controller itself (our full packs: their own
    // layout and their own stand-in code), so the setting stays off for
    // this launch, when it has its own PADRead in its memory patches, when
    // it reroutes the game's calls to its Wii controller reads into its own
    // code (Kamen Rider: Dragon Knight's), or when it replaced the game's
    // program file with one that has a PADRead (our LEGO Star Wars and
    // Batman: The Brave and the Bold packs: a PADRead added to their own
    // main.dol, already loaded here; their code beside it is in a file
    // that isn't). A pack whose patches read the GameCube ports themselves
    // counts only where no USB controller is wanted (the Wii's own ports
    // only), with its program file or over the game's own (quatric's),
    // though the game links a PADRead it never calls (Kirby's Return to
    // Dream Land).
    // What the packs' memory patches will write, with search patches found
    // in the game's program as loaded: the regions the patcher searches, in
    // the order it searches them (the apploader's loads), as a search's match
    // decides where its next one may be (CodeRabbit on #650). A launch with
    // no such list (a channel's, which has no packs) takes the DOL's
    // sections, its code and data.
    // (Sized by the disc's loads: asked for through checkedalloc, and a list
    // that can't be held is a plan the checks can't vouch for, so the
    // stand-in steps aside; AGENTS.md's rule, CodeRabbit on #650.)
    std::vector<CodeRange> image;
    const bool image_held = !standin || try_reserve(image, loaded.empty() ? std::size_t(kDolSections) : loaded.size());
    for (std::size_t i = 0; standin && image_held && i < loaded.size(); ++i)
        image.push_back({loaded[i].address, reinterpret_cast<const std::uint8_t*>(loaded[i].address), loaded[i].length});
    for (std::size_t i = 0; standin && image_held && loaded.empty() && i < kDolSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (s.used()) image.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    PackWrites plan;
    if (standin && image_held) plan = plan_pack_writes(patches, image);
    else if (standin) plan.incomplete = true;
    // The pack's writes as they end up, in order, joined (pack_spans): where
    // a PADRead they write is looked for, and its port reads and SIProbe.
    // Past their byte limit the checks can't follow the plan (as with too
    // many writes).
    SearchSpans all_spans;
    const bool spans_fit = standin && !plan.incomplete && pack_spans(patches, plan, all_spans);
    // Its PADRead in a plain patch (found above), or in what its writes leave
    // as the plan orders them: a search patch's, and a plain patch whose
    // guard only matches once an earlier search wrote it, which the plain
    // patches' preview alone misses (CodeRabbit, fork #25).
    PadSymbols searched;
    const bool pack_reads_pad = standin && (from_patch || (spans_fit && search_writes_pad_read(all_spans, searched)));
    // The pack's writes as ranges, for the SIProbe search when the hooked
    // PADRead is one a search patch adds: the game's code read as all the
    // writes leave it, plain ones too (CodeRabbit CLI, fork #16; fork #25).
    std::vector<CodeRange> written;
    bool written_held = true;  // the lists for the SIProbe search, below
    // A PADRead found there is the one hooked for the adapter, as a plain
    // patch's would be: over none of the game's, or
    // over the game's own (a copy the pack doesn't call: CodeRabbit, fork
    // #25). Its place is checked again once the patches are in
    // (pad_read_in_place: CodeRabbit CLI, fork #16).
    if (searched.read != 0) {
        pad.read = searched.read;
        pad.read_sites = searched.read_sites;
        // Its PADControlMotor beside it where the search found just one (the
        // game's own otherwise), so rumble reaches the adapter as with a
        // plain patch's (CodeRabbit on #650). Its first bytes as the writes
        // leave them are kept, so rumble Off can tell it's still there once
        // the patches and cheats are in (boot.cpp; CodeRabbit on #651).
        if (searched.control_motor != 0) {
            const std::uint32_t motor = searched.control_motor;
            for (const auto& span : all_spans) {
                const std::size_t want = sizeof(out.motor_patch_start);
                if (motor < span.first || motor - span.first > span.second.size() ||
                    span.second.size() - (motor - span.first) < want)
                    continue;
                std::memcpy(out.motor_patch_start, span.second.data() + (motor - span.first), want);
                pad.control_motor = motor;
                out.motor_in_patch = true;
                break;
            }
        }
        out.read = pad.read;
        out.read_in_patch = true;
        out.read_by_search = true;
        // Sized by the pack (AGENTS.md's rule; CodeRabbit on #650): where it
        // can't be held, SIProbe isn't looked for (below).
        written_held = try_reserve(written, all_spans.size());
        if (written_held)
            for (const auto& span : all_spans) written.push_back({span.first, span.second.data(), span.second.size()});
    }
    // Classic Controllers as GameCube controllers feed the game's PADRead,
    // its own or one a pack's search patch adds (found just above, so a
    // pack's still gets USB controllers and the adapter; CodeRabbit CLI):
    // with neither there is nothing for them to feed (#658).
    if (out.standin_gamecube && pad.read == 0) {
        why = "this game has no GameCube controller support (no PADRead)";
        return false;
    }
    // The screen-dimming reset, as all the pack's writes leave it
    // (CodeRabbit on #651). A ports' reset is checked with the 16 bytes
    // before it, whose flag find_idle_reset reads too.
    constexpr std::uint64_t kResetBytes = 5 * 4;  // the longest one-store reset
    constexpr std::uint64_t kFlagBytes = 16;
    // Whether a file patch may write over [lo, hi): its bytes aren't read
    // yet, so that code can't be vouched for.
    const auto file_over = [&](std::uint64_t lo, std::uint64_t hi) {
        for (const PackWrites::File& f : plan.files) {
            if (f.at < hi && std::uint64_t(f.at) + kMaxMemoryValueBytes > lo) return true;
        }
        return false;
    };
    if (searched.read != 0) {
        // A PADRead a search patch adds: the reset it calls, in the game's
        // code as the writes leave it (a call to the game's own reset
        // included), as a plain patch's PADRead gets in
        // find_pad_symbols_with_patches. None found there, none is used.
        PadSymbols final_pad;
        bool final_from_patch = false;
        std::string final_error;
        const bool final_found = written_held &&
                                 find_pad_symbols_with_patches(text, written, final_pad, final_from_patch, final_error) &&
                                 final_pad.read == searched.read;
        pad.idle_reset = final_found ? final_pad.idle_reset : 0;
        // A file patch over it, as below (CodeRabbit CLI).
        if (pad.idle_reset != 0 &&
            file_over(pad.idle_reset >= kFlagBytes ? pad.idle_reset - kFlagBytes : 0,
                      std::uint64_t(pad.idle_reset) + kResetBytes)) {
            logf("GameCube adapter: a pack's file patch may write over the screen-dimming reset at 0x%08x, so none is "
                 "used\n",
                 pad.idle_reset);
            pad.idle_reset = 0;
        }
    } else if (pad.idle_reset != 0 && standin) {
        // The one found above stays where its bytes are still the ones it
        // was found in: the plain patches' view (a pack's PADRead, or no
        // PADRead), or the game's own code. A write that changes them (a
        // search patch's, or a plain one an earlier search let through)
        // means it isn't that reset any more; so does a file patch over it
        // or a plan the checks can't follow.
        const bool ports_reset = pad.read != 0;
        const std::uint64_t lo = ports_reset && pad.idle_reset >= kFlagBytes ? pad.idle_reset - kFlagBytes
                                                                             : pad.idle_reset;
        // A file patch anywhere over the longest reset counts (its bytes
        // aren't known yet).
        bool written_over = plan.incomplete || (!plan.writes.empty() && !spans_fit) ||
                            file_over(lo, std::uint64_t(pad.idle_reset) + kResetBytes);
        std::vector<CodeRange> seen_view;   // where it was found
        std::vector<CodeRange> final_view;  // the game's code as all the writes leave it
        std::vector<CodeRange> span_ranges;
        if (!written_over) {
            const bool seen_patched = from_patch || pad.read == 0;
            const bool seen_held = seen_patched ? code_with_patches(text, patched, seen_view)
                                                : try_reserve(seen_view, text.size());
            if (seen_held && !seen_patched) seen_view.insert(seen_view.end(), text.begin(), text.end());
            const bool spans_held = try_reserve(span_ranges, all_spans.size());
            if (spans_held)
                for (const auto& span : all_spans)
                    span_ranges.push_back({span.first, span.second.data(), span.second.size()});
            written_over = !seen_held || !spans_held || !code_with_patches(text, span_ranges, final_view);
        }
        const auto byte_in = [](const std::vector<CodeRange>& view, std::uint64_t at, std::uint8_t& byte) {
            for (const CodeRange& r : view) {
                if (at >= r.address && at - r.address < r.size) {
                    byte = r.bytes[at - r.address];
                    return true;
                }
            }
            return false;
        };
        // The writes compared over the reset's own words only, so a write
        // to the code just after it doesn't count: a ports' reset is four
        // words (find_idle_reset), a Wii Remotes' one four or five, by where
        // its blr is in the bytes it was found in (seen_view: a plain patch
        // may have put a four-word one over a five-word one; CodeRabbit on
        // #651).
        std::uint8_t blr[4] = {};
        bool blr_seen = !written_over;
        for (std::uint32_t k = 0; k < 4 && blr_seen; ++k)
            blr_seen = byte_in(seen_view, std::uint64_t(pad.idle_reset) + 12 + k, blr[k]);
        const bool four_words =
            ports_reset || (blr_seen && blr[0] == 0x4E && blr[1] == 0x80 && blr[2] == 0x00 && blr[3] == 0x20);
        const std::uint64_t hi = std::uint64_t(pad.idle_reset) + (four_words ? 16u : kResetBytes);
        for (std::uint64_t at = lo; at < hi && !written_over; ++at) {
            std::uint8_t was = 0;
            std::uint8_t now = 0;
            const bool had = byte_in(seen_view, at, was);
            const bool has = byte_in(final_view, at, now);
            written_over = had != has || was != now;
        }
        if (written_over) {
            logf("GameCube adapter: a pack writes over the screen-dimming reset at 0x%08x, so none is used\n",
                 pad.idle_reset);
            pad.idle_reset = 0;
        }
    }
    const bool program_pad = standin && !pack_reads_pad && program_from_pack && pad.read != 0;
    // (Below: a pack with more memory writes than the checks follow counts
    // as bringing its own controller code: they can't vouch that it doesn't.)
    const bool too_many = standin && !pack_reads_pad && !program_pad && (plan.incomplete || !spans_fit);
    // WPADRead's entry counts where the stand-in's form hooks it, or reads
    // the Classic Controllers through it (the GameCube controller choice:
    // a pack's WPADRead would hand the pad code its reports, not WPAD's;
    // CodeRabbit CLI).
    const std::uint32_t wpad_read_hooked =
        standin && (nunchuk || sideways || pointing || gamecube) ? find_wpad_read(text) : 0u;
    const bool pack_wraps = standin && !pack_reads_pad && !program_pad && !too_many &&
                            pack_wraps_wii_reads(patches, plan, all_spans, find_kpad_read(text).address, find_wpad_probe(text),
                                                 wpad_read_hooked, program_from_pack);
    const bool pack_ports =
        standin && !pack_reads_pad && !program_pad && !too_many && !pack_wraps && pack_reads_gc_ports(all_spans);
    // A pack that reads the Wii's own ports itself has them: the pad code
    // doesn't read them too, or one press would count twice (CodeRabbit CLI).
    out.pack_reads_ports = pack_ports;
    // With no USB controller wanted (the Wii's own ports only), a pack that
    // reads the ports itself has its GameCube controllers already, so the
    // stand-in steps aside then too (CodeRabbit on #650). With the adapter
    // or a mapped USB pad (an Xbox 360 one too), or the setting On (one may
    // be plugged in during the game), it keeps the controls, below: the pack
    // reads only the Wii's ports, so the stand-in is their only way in. The
    // same where it brings a program file: the port reads looked at are its
    // memory patches' either way, and its program has no PADRead (that's
    // program_pad) (CodeRabbit on #650).
    const bool pack_ports_own = pack_ports && !usb;
    if (pack_reads_pad || program_pad || too_many || pack_wraps || pack_ports_own) {
        // (Its own code wins over the game's setting and over a pack's
        // riftwii-controllers request alike: one input, never both.)
        if (too_many)
            logf("GameCube adapter: a pack's memory patches write more than the checks follow, so they can't vouch "
                 "that it brings no controller code; the GameCube controllers' stand-in stays off for this launch\n");
        else
            logf("GameCube adapter: a pack brings its own controller code (%s), so the GameCube controllers' "
                 "stand-in stays off for this launch\n",
                 pack_reads_pad ? "its PADRead is in its memory patches"
                 : program_pad  ? "the program file it brings has a PADRead"
                 : pack_wraps   ? "it hooks or reroutes the game's Wii controller reads"
                                : "it reads the Wii's own GameCube ports itself");
        // The menu can't know this before the game's code is in memory:
        // said on the launch screen too, apart for a pack the checks can't
        // follow, which may bring none (CodeRabbit on #650).
        // (Written out twice: tools/lang_source.py finds tr's literals.)
        if (too_many)
            ProgressNote(tr("Pack not checked: 'Controllers act as' is off."),
                         "Pack not checked: 'Controllers act as' is off.");
        else
            ProgressNote(tr("Controls from a pack: 'Controllers act as' is off."),
                         "Controls from a pack: 'Controllers act as' is off.");
        standin = false;
        out.standin = out.standin_nunchuk = out.standin_sideways = out.standin_pointing = out.standin_gamecube = false;
    } else if (pack_ports) {
        // A pack that reads the GameCube ports straight from the hardware
        // over the game's own program (quatric's GameCube controller patches)
        // gets nothing there from the adapter, which isn't a port: until
        // RiftWii routes the adapter into such a pack, the stand-in keeps
        // the controls (the pack's code then has no pad to read). Once it
        // does, the stand-in becomes "connected only" (standin_inputless).
        // quatric's Excite Truck patch also takes its input inside KPAD's
        // handling of a Wii Remote's reports, which a connection alone
        // doesn't start.
        logf("GameCube adapter: a pack reads the GameCube controller ports itself, which the adapter and USB pads "
             "don't answer; the GameCube controllers' stand-in keeps the controls for this launch\n");
    }
    // With no PADRead (the game's, or one a pack's patch adds) the pad code
    // reads the Wii's own ports itself (rtnative.h), so the stand-in goes in
    // with no adapter too: a real Wii's GameCube controllers play every game
    // the stand-in can (Grant, console 28 Nov).
    // No PADRead and the stand-in off for the pack: nothing to hook, so no
    // adapter handle is taken (the caller starts the game without one).
    if (pad.read == 0 && !standin) {
        why = "a pack brings its own controller code, and this game has no PADRead for the GameCube controllers";
        return false;
    }
    out.read_sites = pad.read_sites;
    out.motor = pad.control_motor;
    out.idle_reset = pad.idle_reset;
    // A screen-dimming reset of 0 means none was found: with the Wii's
    // burn-in reduction on, adapter-only play may then dim the screen.
    if (out.read != 0) {
        logf("GameCube adapter: PADRead at 0x%08x (%u error stores%s), PADControlMotor at 0x%08x, screen-dimming reset "
             "at 0x%08x\n",
             out.read, out.read_sites, out.read_in_patch ? ", in a pack's memory patch" : "", out.motor,
             out.idle_reset);
    } else {
        logf("GameCube adapter: the Wii Remotes' screen-dimming reset at 0x%08x (0: none found; with the Wii's burn-in "
             "reduction on, play on GameCube controllers alone may dim the screen)\n",
             out.idle_reset);
    }
    // Settings > Leaving a game, HOME only: the combo leaves nothing, so
    // its hooks are not put in at all (HOME opens the game's HOME Menu).
    if (Settings().leave_buttons == "off") {
        logf("GameCube adapter: no way back to RiftWii by the controller: Settings > Leaving a game is HOME only\n");
        // GameCube controllers as Classic Controllers use the HOME Menu's
        // KPAD hooks; its stand-in stays off.
        if (standin) {
            find_home_menu(dol, text, patched, out);
            out.home_combo_off = true;
        }
    } else {
        find_way_back(dol, text, out);
        find_home_menu(dol, text, patched, out);
    }
    // The stand-in also starts from the game's sleeps (a game that reads
    // nothing until its connect callback hears of a controller: Donkey
    // Kong Country Returns), so OSSleepThread is hooked for it even where
    // the way back isn't (HOME only, or its other pieces not found).
    if (standin && out.sleep_thread == 0) {
        out.sleep_thread = find_os_sleep_thread(text);
        if (out.sleep_thread != 0)
            logf("GameCube adapter: OSSleepThread at 0x%08x, for the GameCube controllers' stand-in (the "
                 "game's sleeps start them)\n",
                 out.sleep_thread);
        else
            logf("GameCube adapter: OSSleepThread not found: a game that reads nothing until its connect callback "
                 "hears of a controller won't start the GameCube controllers' stand-in\n");
    }
    // SIProbe is told by PADRead's own calls, so with a pack's PADRead it
    // is searched in the game's code as the patches will leave it, and in
    // the pack's writes outside it too (a wrapper it adds beside its
    // PADRead: CodeRabbit CLI, fork #25).
    // (The lists sized by the pack: where they can't be held, SIProbe isn't
    // looked for; AGENTS.md's rule, CodeRabbit on #650.)
    std::vector<CodeRange> text_and_written;
    if (written_held && !written.empty())
        written_held = try_reserve(text_and_written, text.size() + written.size());
    if (written_held && !written.empty()) {
        text_and_written.insert(text_and_written.end(), text.begin(), text.end());
        text_and_written.insert(text_and_written.end(), written.begin(), written.end());
    }
    if (!written_held)
        logf("GameCube adapter: the pack's writes can't be held in memory to look for SIProbe beside its PADRead\n");
    out.si_probe = !written_held      ? 0u
                   : !written.empty() ? find_gc_si_probe_with_patches(text_and_written, written, out.read)
                   : from_patch       ? find_gc_si_probe_with_patches(text, patched, out.read)
                                      : find_gc_si_probe(text, out.read);
    // The real Classic Controllers: whether the pad code reads them, and
    // how, decided once here (classicroute.hpp).
    {
        const ClassicRouteFacts facts = classic_route_facts(out);
        out.classic = classic_route(facts);
        if ((facts.gamecube_form || facts.remote_form) && out.classic.route == ClassicRoute::Off)
            logf("GameCube adapter: Classic Controllers stay the game's own: %s\n", out.classic.why);
    }
    // Where SIProbe is missing the adapter still plays: only a game that
    // asks it before reading a port misses the adapter's ports (#510).
    if (out.si_probe != 0)
        logf("GameCube adapter: SIProbe at 0x%08x: a port the adapter plays on answers as a GameCube controller\n",
             out.si_probe);
    else
        logf("GameCube adapter: SIProbe not found: a game that asks it which ports have a controller sees none there\n");

    if (!usb) {
        // A pack that brings its own controller code turned the stand-in off:
        // with no adapter there's nothing left for the hook to do.
        // Unless it's there for the combo alone: a GameCube controller was in
        // the Wii's own port as the launch started (native_home), in a game
        // that reads those ports itself (PADRead), with the combo on (not
        // Settings > Leaving a game: HOME only). Every pad build honours
        // RT_PAD_FLAG_NO_USB.
        const bool home_found = out.kpad_read != 0 && out.wpad_probe != 0 && out.hbm_calc != 0 &&
                                (out.hbm_select != 0 || out.hbm_calc_selects);
        const bool home_combo = native_home && !out.standin && out.read != 0 && Settings().leave_buttons != "off";
        if (!out.standin && !home_combo) {
            why = native_home ? "no adapter, and the game doesn't read the Wii's own GameCube ports itself, so "
                                "there's nothing for the hook to do"
                              : "no adapter, and a pack brings its own controller code (the stand-in is off), so "
                                "there's nothing for the hook to do";
            return false;
        }
        // No adapter: the stand-in needs the game's KPAD read and WPADProbe
        // (plan_pad_hook's wants_home_build). The combo opens the HOME Menu
        // where it was found, else goes back to RiftWii as through the
        // adapter, so it needs one of the two. Without them the hook would
        // do nothing, so no hook, and no pads plugin to fail the launch over
        // (CodeRabbit on #616).
        if (out.standin && (out.kpad_read == 0 || out.wpad_probe == 0)) {
            why = "no adapter, and the game's KPAD read or WPADProbe that the GameCube controllers' stand-in needs "
                  "wasn't found";
            return false;
        }
        if (home_combo && !home_found && out.return_to_menu == 0) {
            why = "no adapter, and neither the game's HOME Menu nor its way back, which the combo on the Wii's own "
                  "GameCube ports would use, was found";
            return false;
        }
        // A Wii U has no GameCube ports of its own: with no adapter nothing
        // would ever reach the hook, so no hook, no memory taken and the
        // crash recorder stays (JackW6809 on #651). Classic Controllers need
        // no adapter, as GameCube controllers or as Wii Remotes
        // (classic_without_adapter).
        if (is_wii_u() && !classic_without_adapter(out)) {
            why = "no adapter, and a Wii U has no GameCube ports of its own";
            return false;
        }
        // The Wii's own ports only (or the Classic Controllers), and USB is
        // never asked anything (on some d2x a USB check broke the game's disc
        // reads, settle_gc_adapter).
        if (out.standin_gamecube)
            logf("GameCube adapter: none in use; the hook goes in for Classic Controllers as GameCube controllers\n");
        else if (out.standin && is_wii_u())
            logf("GameCube adapter: none in use; the hook goes in for Classic Controllers as Wii Remotes\n");
        else if (out.standin)
            logf("GameCube adapter: none in use; the hook goes in for the GameCube controllers' stand-in (the "
                 "Wii's own GameCube ports)\n");
        else
            logf("GameCube adapter: none in use; the hook goes in for the combo (L + R + Z + Start held) on the "
                 "Wii's own GameCube ports, which %s\n",
                 home_found ? "opens the game's HOME Menu" : "goes back to RiftWii (the game's HOME Menu wasn't found)");
        out.fd = -1;
        out.version = 5;
        out.no_usb = true;
        out.ven_fd = -1;
        return true;
    }
    // A game with no PADRead is hooked only for the stand-in, which needs
    // the KPAD read and WPADProbe: without them there is nothing to hook,
    // so the launch goes on without the pad code, as it did before the
    // stand-in, instead of stopping over the pads plugin (CodeRabbit on
    // #609).
    if (out.read == 0 && (out.kpad_read == 0 || out.wpad_probe == 0)) {
        why = "no PADRead, and the game's KPAD read or WPADProbe that the GameCube controllers' stand-in needs "
              "wasn't found";
        return false;
    }
    // The pad code's plugin first: a launch it can't serve stops before the
    // adapter's handle is taken (pads_plugin_usable).
    if (!pads_plugin_usable()) {
        why = "the pads plugin can't be used (its own line above says why); the launch stops before the adapter's "
              "handle is taken";
        return false;
    }
    out.handle_tried = true;
    if (!take_adapter_handle(out.fd, out.version, out.known_dev, why, &out.devices_unknown)) {
        // Classic Controllers need no adapter: with the functions they need,
        // the hook goes in without one, as with no adapter in use (above;
        // CodeRabbit CLI on #658's first piece), in the Wii Remote choices
        // too (CodeRabbit on #670).
        if (classic_without_adapter(out) && out.kpad_read != 0 && out.wpad_probe != 0) {
            logf(out.standin_gamecube
                     ? "GameCube adapter: %s; Classic Controllers as GameCube controllers go on without it\n"
                     : "GameCube adapter: %s; Classic Controllers as Wii Remotes go on without it\n",
                 why.c_str());
            out.fd = -1;
            out.version = 5;
            out.no_usb = true;
            out.ven_fd = -1;
            return true;
        }
        if (!demo) return false;
        logf("GameCube adapter: %s; demo mode goes on without it\n", why.c_str());
        out.fd = -1;
        out.version = 5;
    }
    out.ven_fd = out.fd >= 0 && out.version == 5 ? open_usb_ven_for_game() : -1;
    return true;
}

bool take_adapter_handle(std::int32_t& fd, std::uint32_t& version, std::int32_t& known_dev, std::string& why,
                         bool* list_unknown) {
    HidPadsPreload();
    // The adapter's device, with the IOS the game will run. The menu's
    // USB storage left libogc's device-change requests pending: v5 takes
    // one at a time (Dolphin refuses a second), and their answers would
    // reach the game. libogc cancels its own; the Shutdown on ours clears
    // one it re-armed while going.
    fd = -1;
    version = 0;
    known_dev = -1;
    g_handed_fd = -1;
    if (list_unknown != nullptr) *list_unknown = false;
    if (g_own.fd >= 0 && g_own.version == 5) {
        // The launch's own handle (look_for_gc_adapter), never shut down.
        fd = g_own.fd;
        version = 5;
        known_dev = g_own.device;
        g_own.hand_over();  // the game's now
        g_handed_fd = fd;
        logf("GameCube adapter: %s v5 fd %d (opened before libogc's USB), adapter device %d\n", g_usb_path_used,
             static_cast<int>(fd), static_cast<int>(known_dev));
        return true;
    }
    std::string devices;
    const AdapterSeen seen = ogc_adapter(known_dev, devices);  // v5's list goes with libogc's USB
    if (list_unknown != nullptr) *list_unknown = seen == AdapterSeen::Unknown;
    logf("GameCube adapter: libogc lists %s (adapter device %d)\n", devices.c_str(), static_cast<int>(known_dev));
    USB_Deinitialize();
    usleep(50000);
    // No usb_open_matrix() when this fails: its probes broke the disc's
    // emulation on d2x (wii/launch/boot.cpp), and the game still reads its disc.
    if (!open_usb_hid(fd, version, why)) {
        fd = -1;
        return false;
    }
    // No v5 Shutdown on the game's handle: after one, a Wii U's IOS
    // answered -4 to everything on it (libogc's USB closed before this).
    logf("GameCube adapter: %s v%u fd %d, adapter device %d\n", g_usb_path_used, version, static_cast<int>(fd),
         static_cast<int>(known_dev));
    return true;
}

std::int32_t open_usb_ven_for_game() {
    // Pads plugged in when the game starts, as for the HID pads: no
    // handle, and nothing more in the game, without one.
    const std::uint32_t xbox = HidPadsXboxPlugged();
    if (xbox == 0) return -1;
    if (std::strcmp(g_usb_path_used, "/dev/usb/ven") == 0) {
        logf("USB controllers: no Xbox 360 pads in this game: /dev/usb/ven already serves the GameCube adapter.\n");
        return -1;
    }
    if (!usb_buffers() || g_hid_stuck) return -1;
    s32 fd = 0;
    g_async_done = false;
    if (!await_async(IOS_OpenAsync(g_ven_path, 0, on_async, nullptr), fd) || fd < 0) {
        logf("USB controllers: /dev/usb/ven could not be opened (%d); no Xbox 360 pads in this game.\n",
             static_cast<int>(fd));
        return -1;
    }
    std::memset(g_version_out, 0, kVersionBytes);
    DCFlushRange(g_version_out, kVersionBytes);
    s32 v5 = 0;
    g_async_done = false;
    if (!await_async(IOS_IoctlAsync(fd, GCAD_V5_GET_VERSION, nullptr, 0, g_version_out, kVersionBytes, on_async,
                                    nullptr),
                     v5)) {
        logf("USB controllers: /dev/usb/ven did not answer its GetVersion; no Xbox 360 pads in this game.\n");
        return -1;  // left open: closing it could wait too
    }
    DCInvalidateRange(g_version_out, kVersionBytes);
    if (v5 != 0 || g_version_out[0] != GCAD_V5_VERSION) {
        logf("USB controllers: /dev/usb/ven is not v5 (%d, %08x); no Xbox 360 pads in this game.\n",
             static_cast<int>(v5), static_cast<unsigned>(g_version_out[0]));
        IOS_Close(fd);
        return -1;
    }
    logf("USB controllers: /dev/usb/ven v5 fd %d for Xbox 360 pads (%04x:%04x plugged in).\n", static_cast<int>(fd),
         static_cast<unsigned>(xbox >> 16), static_cast<unsigned>(xbox & 65535u));
    return fd;
}

namespace {

// A plan that fails after find_pad_functions gives both USB handles back:
// the launch goes on without the hook, and nothing else would close them.
void close_pad_handles(PadHook& out) {
    if (out.fd >= 0) IOS_Close(out.fd);
    if (out.ven_fd >= 0) IOS_Close(out.ven_fd);
    out.fd = -1;
    out.ven_fd = -1;
}

// A launch the pads plugin refused after the adapter's handle was taken:
// a handle that was the menu's session (take_adapter_handle) goes back to
// it, still open, for the failure screen (players with only GameCube
// controllers read it with them); any other handle is closed.
void give_back_or_close(PadHook& out) {
    if (out.fd >= 0 && out.fd == g_handed_fd) {
        g_own.take_back(out.fd, out.version, out.known_dev);
        logf("GameCube adapter: the launch stopped; fd %d goes back to the menu's adapter session\n",
             static_cast<int>(out.fd));
        out.fd = -1;
    }
    g_handed_fd = -1;
    close_pad_handles(out);
}

}  // namespace

void drop_pad_hook(PadHook& hook) {
    close_pad_handles(hook);
    hook = PadHook{};
}

namespace {

// Which USB controllers the game's state makes room for, and so which
// build of the pad code it takes: from the menu's catalog of USB pads and
// the handles find_pad_functions opened. fetch_pad_build takes the
// catalog (`snapshot`), and plan_pad_hook decides again from that same
// copy, so the two always pick the same build. The kept catalog
// (g_pad_kept) is what plan_pad_hook copies into the game.
rthid_catalog& g_pad_catalog = riftwii_pad_catalog;
rthid_catalog& g_pad_kept = riftwii_pad_kept;
void decide_pad_inputs(PadHook& out, bool code_build, bool snapshot) {
    rthid_catalog& catalog = g_pad_catalog;
    if (snapshot) {
        // These buffers need no initial contents, so they can follow the
        // pinned scan stack instead of crowding the test DOL's .bss.
        HidPadsCopyCatalog(catalog);
        std::memset(&g_pad_kept, 0, sizeof(g_pad_kept));
    }
    // A code build (its blob goes to MEM2's top, through veneers) takes the
    // USB controllers plugged in when it starts and no others: room for
    // those, their mappings, and the blob without what none of them needs
    // (#496). Code builds use all of the game's memory; other games keep
    // room for any pad the menu has seen, which can be plugged in mid-game.
    // A device list that could not be read at the launch is no sign the
    // adapter is out: planned for then, as it may be plugged in.
    bool adapter_in = catalog.adapter_disabled == 0 && (out.known_dev >= 0 || out.devices_unknown);
    for (unsigned i = 0; i < catalog.known_count && i < RTHID_KNOWN_MAX; ++i) {
        if (catalog.adapter_disabled == 0 && catalog.known[i].vid_pid == GCAD_VID_PID) adapter_in = true;
    }
    rthid_catalog& kept = g_pad_kept;
    std::memcpy(&kept, &catalog, offsetof(rthid_catalog, layouts));
    kept.count = 0;
    kept.layout_bytes = 0;
    unsigned hid_pads = 0, xbox_pads = 0;
    bool special_pad = false;  // a Switch Pro Controller or DualShock 3: their start-ups are in the full blob
    for (unsigned i = 0; i < catalog.known_count && i < RTHID_KNOWN_MAX; ++i) {
        const std::uint32_t id = catalog.known[i].vid_pid;
        const rthid_layout* m = id == GCAD_VID_PID ? nullptr : rthid_find(&catalog, id);
        if (m == nullptr) continue;
        ++hid_pads;
        if (id == GCAD_SWITCH_VID_PID || id == GCAD_PS3_VID_PID) special_pad = true;
        bool have = false;
        have = rthid_find(&kept, id) != nullptr;
        if (!have) rthid_catalog_add(&kept, m);
    }
    if (out.ven_fd >= 0) {
        for (unsigned i = 0; i < catalog.ven_known_count && i < RTHID_VEN_KNOWN_MAX; ++i) {
            if (gcad_xbox_vendor(catalog.ven_known[i].vid_pid >> 16)) ++xbox_pads;
        }
    }
    if (code_build) {
        // Only what is plugged in now; an adapter plugged in later is not looked for.
        out.adapter_in = adapter_in;
        // The USB pads left out (plan_pad_hook, a code writing where their
        // build would go): the adapter's build, as if none were plugged in.
        if (out.usb_left_out && adapter_in) {
            hid_pads = 0;
            xbox_pads = 0;
            special_pad = false;
            kept.count = 0;
            kept.layout_bytes = 0;
        }
        out.adapter_only = adapter_in && hid_pads == 0 && out.ven_fd < 0;
        out.pads_only = !adapter_in && !special_pad;
        out.no_special = adapter_in && !special_pad;
        out.hid_dormant = !adapter_in && hid_pads == 0 && out.ven_fd >= 0;
        const unsigned links = hid_pads + xbox_pads;
        out.link_count = links == 0 ? 1u : links < GCAD_HID_PADS ? links : GCAD_HID_PADS;
        out.map_count = kept.count;
        out.map_bytes = kept.layout_bytes;
        if (!adapter_in) kept.adapter_disabled = 1;
    } else {
        // As before (#494): the adapter alone when no other USB pad could be
        // used; otherwise every mapping the menu loaded, and links for the
        // pads plugged in, the models seen but not plugged in now, and one
        // spare (gcad_links_for_launch). `kept` holds the plugged-in models'.
        out.adapter_only = catalog.count == 0 && out.ven_fd < 0 && catalog.adapter_disabled == 0;
        out.no_special = false;  // the lean build is a code build's: here a Switch Pro may be plugged in mid-game
        unsigned models_away = 0;
        for (unsigned i = 0; i < catalog.count; ++i) {
            const rthid_layout* m = rthid_layout_at(&catalog, i);
            if (m == nullptr) continue;
            const std::uint32_t id = (static_cast<std::uint32_t>(m->vid) << 16) | m->pid;
            if (rthid_find(&kept, id) == nullptr) ++models_away;
        }
        // /dev/usb/ven opens only with an Xbox 360 pad plugged in at the
        // launch (open_usb_ven_for_game); one its list left out still gets
        // a link.
        if (out.ven_fd >= 0 && xbox_pads == 0) ++models_away;
        out.link_count = gcad_links_for_launch(hid_pads + xbox_pads, models_away);
        out.map_count = catalog.count;
        out.map_bytes = catalog.layout_bytes;
        std::memcpy(&kept, &catalog, sizeof(kept));
    }
    // With no USB (the Wii's own ports only) the driver is never asked
    // anything: the smallest layout, without room for other USB pads.
    if (out.no_usb) out.adapter_only = true;
    if (out.adapter_only) {
        out.link_count = 0;
        out.map_count = 0;
        out.map_bytes = 0;
        out.pads_only = false;
        out.no_special = false;
        out.hid_dormant = false;
    }
    if (out.adapter_only && out.known_dev < 0) {
        // The hub would find the adapter in the menu's device list
        // (gcad_links_init); alone, the driver is told it directly.
        for (unsigned i = 0; i < catalog.known_count && i < RTHID_KNOWN_MAX; ++i) {
            if (catalog.known[i].vid_pid == GCAD_VID_PID) out.known_dev = catalog.known[i].id;
        }
    }
}

// The HOME Menu by the controller (#387) only in ordinary Wii games,
// and only where its functions were found: a code build needs every
// byte, and with Settings > Leaving a game on HOME only none were
// looked for. Else the build without it, as before it.
// The build with the HOME Menu's hooks: for the HOME Menu (all four of its
// functions) or for GameCube controllers as Classic Controllers (the KPAD
// read and WPADProbe, which are among them).
bool wants_home_build(const PadHook& out, bool code_build) {
    return !code_build && out.kpad_read != 0 && out.wpad_probe != 0 &&
           ((out.hbm_calc != 0 && (out.hbm_select != 0 || out.hbm_calc_selects)) || out.standin);
}

}  // namespace

PadsPluginForLaunch::PadsPluginForLaunch(bool wanted) {
    // Every launch starts with no refusal: one that never asks for the pad
    // code (fetch_pad_build) can't carry an earlier launch's over to the
    // channel fallback (CodeRabbit CLI, #609).
    g_pads_refused = false;
    g_pads_refusal.clear();
    if (!wanted) return;
    // A refusal is logged by the loader; fetch_pad_build asks again and
    // stops the launch with the loader's sentence if the game needs it.
    if (plugin::Use(kPadsPlugin) != nullptr)
        logf("GameCube adapter and USB controllers: the %s plugin loaded while the card is RiftWii's, for the pad code "
             "later in the launch\n",
             kPadsPlugin);
}

// Only a launch that failed and came back gets here (a started game never
// returns): the copy goes with the plugin. Its own alone, here and below: a
// RiftPlay launch still needs the wiinet plugin.
PadsPluginForLaunch::~PadsPluginForLaunch() {
    plugin::Shutdown(kPadsPlugin, "the launch no longer needs it");
    forget_build();
}

bool pads_plugin_stopped_launch() { return g_pads_refused; }

void pads_plugin_forget_refusal() {
    g_pads_refused = false;
    g_pads_refusal.clear();
}

std::string pads_plugin_refusal() { return g_pads_refusal; }

void release_pads_plugin() {
    plugin::Shutdown(kPadsPlugin, "this game takes no pad code");
    forget_build();
}

bool fetch_pad_build(PadHook& hook, bool code_build, std::string& message) {
    forget_build();
    g_pads_refused = false;
    hook.slim_build = code_build;
    decide_pad_inputs(hook, code_build, true);
    // Default's USB pads as Classic Controllers, but no USB pad can be used
    // now (no mapping the menu loaded, and no Xbox 360 list: its handle
    // didn't open; with the adapter Off too, CodeRabbit): the adapter's
    // stand-in build would make the adapter's own controllers Classic
    // Controllers (it has no USB-only filter). The plain build instead, the
    // adapter's controllers as GameCube ones.
    // Nor where the game's KPAD read or WPADProbe wasn't found (it has a
    // PADRead, so the search passed): the plain build, said here while the
    // log is still on the card.
    const bool no_usb_pad = hook.standin_usb_only && (hook.adapter_only || (hook.map_count == 0 && hook.ven_fd < 0));
    if (hook.standin_usb_only && (no_usb_pad || !wants_home_build(hook, code_build))) {
        logf(no_usb_pad ? "USB controllers as Classic Controllers: off: no USB controller other than the adapter can be "
                          "used at the start; the adapter's controllers play as GameCube controllers\n"
                        : "USB controllers as Classic Controllers: off: the game's KPAD read or WPADProbe wasn't "
                          "found; they play as GameCube controllers\n");
        hook.standin = false;
        hook.standin_usb_only = false;
        hook.standin_nunchuk = hook.standin_sideways = hook.standin_pointing = hook.standin_gamecube = false;
    }
    const int kind =
        kind_of(hook.adapter_only, hook.pads_only, hook.no_special, wants_home_build(hook, code_build), hook.standin,
                hook.standin_nunchuk, hook.standin_sideways, hook.standin_pointing, hook.standin_gamecube);
    const std::uint32_t bytes = kBuildBytes[kind];
    g_build = static_cast<std::uint8_t*>(memalign(32, (bytes + 31u) & ~31u));
    if (g_build == nullptr) {
        logf("GameCube adapter and USB controllers: no memory for the pad code's copy (%u bytes)\n",
             static_cast<unsigned>(bytes));
        message = tr("There was not enough memory for the {1} add-on. Restart RiftWii and try again.", {kPadsPlugin});
        give_back_or_close(hook);
        g_pads_refused = true;
        return false;
    }
    rwp_pads_request request{};
    request.size = sizeof(request);
    request.build = static_cast<std::uint32_t>(kind);
    request.out = g_build;
    request.capacity = bytes;
    // Only what this launch's loader says reaches the player: an earlier
    // value of the caller's string never does (CodeRabbit on #616).
    message.clear();
    const std::int32_t result = plugin::Launch(kPadsPlugin, &request, sizeof(request), message);
    // A code build started with the adapter and other USB pads, whose codes
    // write near the top of MEM2, where its pad code goes: the adapter's own
    // build as well, while the plugin is here, for plan_pad_hook to take if
    // one of those writes lands where this build would go. Without it the
    // launch goes on as before.
    // The adapter's build without the HOME Menu: a code build never takes
    // the HOME Menu's (wants_home_build).
    KeptOutCode near_top;
    const int spare_kind = kBlobAdapter + kBlobNoHome;
    if (result == RWP_PADS_COPIED && code_build && hook.adapter_in && !hook.adapter_only && kind != spare_kind &&
        code_writes_into(hook, kMem2NearTop, kMem2End - kMem2NearTop, near_top)) {
        const std::uint32_t spare_bytes = kBuildBytes[spare_kind];
        g_spare_build = static_cast<std::uint8_t*>(memalign(32, (spare_bytes + 31u) & ~31u));
        rwp_pads_request spare{};
        spare.size = sizeof(spare);
        spare.build = static_cast<std::uint32_t>(spare_kind);
        spare.out = g_spare_build;
        spare.capacity = spare_bytes;
        std::string spare_message;
        if (g_spare_build != nullptr &&
            plugin::Launch(kPadsPlugin, &spare, sizeof(spare), spare_message) == RWP_PADS_COPIED &&
            spare.written == spare_bytes && spare_whole(spare_kind)) {
            g_spare_kind = spare_kind;
        } else {
            std::free(g_spare_build);
            g_spare_build = nullptr;
            logf("GameCube adapter and USB controllers: the adapter's own build couldn't be copied as a spare (%s may "
                 "write near the top of MEM2); the launch goes on without one\n",
                 code_named(near_top).c_str());
        }
    }
    // The copy needs none of the plugin's code: its arena goes back to the
    // heap before anything else of the launch is placed (in RiftPlay it stays
    // for the wiinet plugin, until that has set up the game).
    plugin::Shutdown(kPadsPlugin, "the pad code is copied");
    const auto fail = [&](const std::string& why, bool damaged) {
        logf("GameCube adapter and USB controllers: the game can't start without the pad code from RiftWii's %s "
             "plugin in %s: %s\n",
             kPadsPlugin, plugin::Directory().c_str(), why.c_str());
        if (damaged) message = tr("A part of RiftWii is damaged (the {1} add-on). Update RiftWii again.", {kPadsPlugin});
        give_back_or_close(hook);
        forget_build();
        g_pads_refused = true;
        return false;
    };
    if (result == -1) {
        // plugin::Launch gives its own sentence for the player with -1 (a
        // missing plugin: "A part of RiftWii is missing ..."): kept, with a
        // general one only where it gave none (console, 24 Nov: the general
        // one had replaced "missing").
        if (message.empty())
            message = tr("A part of RiftWii couldn't be used (the {1} add-on). Update RiftWii again.", {kPadsPlugin});
        return fail("the plugin could not be used (its own line above says why)", false);
    }
    if (result != RWP_PADS_COPIED) {
        // The plugin unpacks the builds' shared dictionary into its arena
        // first: no room there is memory, not a damaged plugin.
        const bool no_room = result == RWP_LAUNCH_NO_MEMORY;
        if (no_room)
            message = tr("There was not enough memory for the {1} add-on. Restart RiftWii and try again.", {kPadsPlugin});
        return fail("build " + std::to_string(kind) + " was not copied: " +
                        (request.error[0] != '\0' ? std::string(request.error) : std::string("no reason given")),
                    !no_room);
    }
    g_build_kind = kind;
    // Its segment table too (riftwii/padseg.hpp), checked whole now: the
    // plan closes the copy up with it later, after the plugin is gone.
    if (request.written != bytes || !blob_whole(kind) || pad_close_up(g_build, bytes, 0) == 0)
        return fail("build " + std::to_string(kind) + " is not the one this RiftWii was built with (" +
                        std::to_string(request.written) + " bytes, " + std::to_string(bytes) + " expected)",
                    true);
    logf("GameCube adapter and USB controllers: the pad code's %s (%u bytes) copied from the %s plugin\n", build_name(kind),
         static_cast<unsigned>(header(kind).size), kPadsPlugin);
    if (g_spare_build != nullptr)
        logf("GameCube adapter and USB controllers: the %s (%u bytes) copied too, as a spare: %s may write near the "
             "top of MEM2, and where that is in the pad code's memory the game gets the spare instead, with the "
             "adapter but without the USB controllers (said on screen)\n",
             build_name(g_spare_kind), static_cast<unsigned>(kBuildBytes[g_spare_kind]), code_named(near_top).c_str());
    return true;
}

namespace {

}  // namespace

Mem2CodePlan plan_mem2_code(const DolHeader& dol, const std::vector<MemoryPatch>& patches,
                            const std::vector<MemoryRegion>& loaded, bool incomplete_is_reason) {
    Mem2CodePlan out;
    std::vector<CodeRange> text;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (s.used()) text.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    out.scan = scan_mem2_code(text);
    Mem2CodeScan& scan = out.scan;
    char (&reason)[sizeof(out.reason)] = out.reason;
    // A pack's patch on a set-up (one that maps MEM2 for code already
    // too: it could turn that off; CodeRabbit CLI), in either place: at
    // MEM2's top too, where a game whose set-ups can't be vouched for
    // gets no adapter (CodeRabbit on fork #28).
    out.check_sites = scan.verdict == Mem2Code::DataOnly || scan.verdict == Mem2Code::Runs;
    const bool check_sites = out.check_sites;
    if (check_sites && scan.sites.size() > riftwii::CodeLedger::kMaxMappings) {
        // More than the ledger keeps for after the codes' run.
        std::snprintf(reason, sizeof(reason), "the game has %u MEM2 mappings, more than RiftWii follows (%u)",
                      static_cast<unsigned>(scan.sites.size()), riftwii::CodeLedger::kMaxMappings);
    } else if (check_sites && !patches.empty()) {
        // Where the pack's patches will write, as the patcher goes
        // (plan_pack_writes): a plain patch only where its guard
        // matches, in the address form it's written in, and a search
        // patch wherever its pattern is found (CodeRabbit on fork #28).
        // The program as loaded: the regions the patcher searches, in
        // its order (a search's cursor carries from one to the next;
        // CodeRabbit CLI), or the DOL's sections without that list, as
        // find_pad_functions takes them.
        std::vector<CodeRange> image;
        const bool held = try_reserve(image, loaded.empty() ? std::size_t(kDolSections) : loaded.size());
        for (std::size_t i = 0; held && i < loaded.size(); ++i)
            image.push_back({loaded[i].address, reinterpret_cast<const std::uint8_t*>(loaded[i].address),
                             loaded[i].length});
        for (std::size_t i = 0; held && loaded.empty() && i < kDolSections; ++i) {
            const DolSection& s = dol.sections[i];
            if (s.used()) image.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
        }
        PackWrites plan;
        if (held) plan = plan_pack_writes(patches, image);
        constexpr std::uint64_t kWindowBytes = Mem2CodeSite::kWindowWords * 4;
        const auto on_site = [&](std::uint32_t at, std::uint64_t bytes) -> const Mem2CodeSite* {
            for (const Mem2CodeSite& site : scan.sites) {
                if (at < site.window_at + kWindowBytes && at + bytes > site.window_at) return &site;
            }
            return nullptr;
        };
        if (!held || plan.incomplete) {
            // Where there's a MEM1 place to go back to, a reason; else
            // the set-ups are checked at install as always.
            if (incomplete_is_reason)
                std::snprintf(reason, sizeof(reason),
                              "the pack's memory patches can't all be followed here, and they may change the "
                              "game's MEM2 set-up");
        } else {
            for (const PackWrite& w : plan.writes) {
                const Mem2CodeSite* site = on_site(w.at, patches[w.patch].value.size());
                if (reason[0] == '\0' && site != nullptr)
                    std::snprintf(reason, sizeof(reason),
                                  "a pack's memory patch (0x%08x) is on the game's MEM2 set-up at 0x%08x",
                                  static_cast<unsigned>(w.at), static_cast<unsigned>(site->window_at));
            }
            // A file patch's bytes aren't read yet: as long as a file may be.
            for (const PackWrites::File& f : plan.files) {
                const Mem2CodeSite* site = on_site(f.at, kMaxMemoryValueBytes);
                if (reason[0] == '\0' && site != nullptr)
                    std::snprintf(reason, sizeof(reason),
                                  "a pack's file patch (0x%08x) may be on the game's MEM2 set-up at 0x%08x",
                                  static_cast<unsigned>(f.at), static_cast<unsigned>(site->window_at));
            }
        }
    } else if (scan.verdict == Mem2Code::Unknown && scan.no_memory) {
        std::snprintf(reason, sizeof(reason), "no memory to list the game's MEM2 set-ups");
    } else if (scan.verdict == Mem2Code::Unknown && scan.mixed) {
        std::snprintf(reason, sizeof(reason),
                      "the game has MEM2 set-ups of both SDKs' shapes, so MEM2 can't be counted on for its code");
    } else if (scan.verdict == Mem2Code::Unknown && scan.odd_at != 0 && scan.data_only_seen) {
        std::snprintf(reason, sizeof(reason),
                      "the game keeps MEM2 for data only, and its MEM2 set-up at 0x%08x isn't in a shape RiftWii "
                      "knows, so it can't be mapped for code",
                      static_cast<unsigned>(scan.odd_at));
    } else if (scan.verdict == Mem2Code::Unknown && scan.odd_at != 0) {
        std::snprintf(reason, sizeof(reason),
                      "the game's MEM2 set-up at 0x%08x isn't in a shape RiftWii knows, so it may keep MEM2 "
                      "for data only",
                      static_cast<unsigned>(scan.odd_at));
    } else if (scan.verdict == Mem2Code::Unknown) {
        std::snprintf(reason, sizeof(reason), "the game's MEM2 set-up wasn't found");
    }
    return out;
}

bool plan_pad_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor, std::uint32_t arena2_lo,
                   std::uint32_t ioctl_async, std::uint32_t ioctlv_async,
                   const std::vector<MemoryPatch>& patches, const std::vector<MemoryRegion>& loaded,
                   PadHook& out, std::string& why, std::uint32_t mem1_veneer, std::uint32_t stage_base) {
    // The spare build (fetch_pad_build) goes with this plan, whatever its
    // answer: taken, it is the build by then; otherwise it isn't needed.
    struct DropSpare {
        ~DropSpare() { drop_spare_build(); }
    } drop_spare;
    const bool demo = out.demo;
    // Without PADRead only GameCube controllers as Classic Controllers can
    // go on (checked again once their KPAD hooks are known, below).
    if (out.read == 0 && !out.standin) {
        why = "PADRead was not found";
        return false;
    }

    // 1. The game's IOS calls.
    std::vector<CodeRange> text;
    for (std::size_t i = 0; i < kDolTextSections; ++i) {
        const DolSection& s = dol.sections[i];
        if (s.used()) text.push_back({s.address, reinterpret_cast<const std::uint8_t*>(s.address), s.size});
    }
    std::string error;
    if (ioctl_async == 0) {
        IpcSymbols ipc;
        // With no USB (the Wii's own ports only) the blob makes no IOS
        // calls of its own, so the game's aren't needed: a failed search
        // leaves them at zero.
        const bool found = find_ipc_symbols(text, ipc, error);
        if (!found && !out.no_usb) {
            why = "the game's IOS_IoctlAsync was not found: " + error;
            close_pad_handles(out);
            return false;
        }
        if (found) {
            ioctl_async = ipc.ioctl_async;
            ioctlv_async = ipc.ioctlv_async;
            if (ioctlv_async == 0) {
                IpcApi api;
                if (find_ipc_api(text, ipc, api, error)) ioctlv_async = api.async[kIpcIoctlvCmd];
            }
        }
    }

    // 2. /dev/usb/hid, opened by find_pad_functions.
    if (out.version == 5 && ioctlv_async == 0 && !out.no_usb) {
        why = "/dev/usb/hid v5 needs the game's IOS_IoctlvAsync, which was not found";
        close_pad_handles(out);
        return false;
    }

    // 2b. Whether the game runs code from MEM2 (riftwii/padplace.hpp). A
    //     2009+ SDK keeps MEM2 for data only: its set-ups are rewritten at
    //     install to map it for code too, as the older SDKs do. A set-up of
    //     another shape, or a pack's patch on one, keeps the blob in MEM1 as
    //     before the move (at MEM2's top, where MEM1 is the game's, the
    //     adapter goes off instead).
    out.mem2_code_sites.clear();
    if (out.place == PadPlace::Mem2 || out.place == PadPlace::Mem2Top) {
        Mem2CodePlan m2 = plan_mem2_code(dol, patches, loaded, out.place == PadPlace::Mem2);
        Mem2CodeScan& scan = m2.scan;
        const char* const reason = m2.reason;
        const bool check_sites = m2.check_sites;
        if (reason[0] == '\0') {
            if (scan.verdict == Mem2Code::DataOnly)
                logf("GameCube adapter: the game keeps MEM2 for data only (a 2009 or later SDK); its %u MEM2 "
                     "mapping(s) will be for code too, as older games' are\n",
                     static_cast<unsigned>(scan.sites.size()));
            if (check_sites) out.mem2_code_sites = std::move(scan.sites);  // no second copy
        } else if (out.place == PadPlace::Mem2) {
            logf("GameCube adapter: its code in MEM1 below the arena's top, as before: %s\n", reason);
            out.place = PadPlace::Mem1;
        } else if (scan.verdict == Mem2Code::DataOnly) {
            why = std::string("no room for its code: the game keeps MEM2 for data only, and ") + reason;
            close_pad_handles(out);
            return false;
        } else if (check_sites || scan.no_memory || scan.mixed || scan.data_only_seen) {
            // At MEM2's top, where there's no MEM1 to fall back to: a pack's
            // patch on a set-up that maps MEM2 for code (CodeRabbit on fork
            // #28), set-ups that might need rewriting but weren't kept
            // (CodeRabbit CLI), both SDKs' shapes in one game, or a data-only
            // set-up beside one in neither shape (CodeRabbit on #669).
            why = std::string("no room for its code: ") + reason;
            close_pad_handles(out);
            return false;
        } else if (out.code_build) {
            // A code build at MEM2's top as always: its codes have always
            // run from MEM2, whatever the scan made of the game's set-up.
            logf("GameCube adapter: at MEM2's top as before, although %s\n", reason);
        } else {
            // A game sent to MEM2's top for clearing MEM1's top: only when
            // its scan shows MEM2 runs its code (Resident Evil 4 does, in
            // Dolphin on 2 Dec). Not knowing, MEM1 would be wiped and MEM2
            // might not run the adapter's code: no place is safe.
            why = std::string("no room for its code: the game clears the top of MEM1, and ") + reason;
            close_pad_handles(out);
            return false;
        }
    }

    // 3. Memory (riftwii/padplace.hpp): the blob and then its state at the
    //    bottom of the MEM2 arena, reached through veneers just below the
    //    MEM1 arena's top; on the MEM1 fallback the blob below the MEM1
    //    arena's top instead. For a code build or a game that clears MEM1's
    //    top both at the top of the MEM2 arena, the arena's start (and the
    //    build's fixed addresses) left alone, the veneers in low memory. A
    //    pack's patch there turns it off.
    // Only the adapter's own state when no other USB pad could be used in
    // the game: a pad's mapping is loaded in the menu when it is plugged
    // in there, and an Xbox 360 pad needs /dev/usb/ven opened before the
    // launch (open_usb_ven_for_game). Without either, the pad links,
    // the catalog and the ven list are about 26 KB the game never uses
    // (Project+ with the adapter had 512 bytes to spare).
    const std::uint32_t version = out.version == 4 ? 4u : 5u;
    // A code build or a game that clears MEM1's top: the game's heaps take
    // all of MEM1, and the pad code takes what was plugged in at the start.
    if (out.place == PadPlace::Mem2Top && mem1_veneer == 0) {
        why = "no veneers for the pad code at MEM2's top";
        close_pad_handles(out);
        return false;
    }
    const bool code_build = out.slim_build;
    decide_pad_inputs(out, code_build, false);  // the catalog fetch_pad_build took
    const rthid_catalog& kept = g_pad_kept;
    gcad_layout layout{};
    gcad_layout_for(&layout, out.hid_dormant ? GCAD_DORMANT_BYTES : GCAD_OWNER_BYTES(version), out.link_count,
                    out.ven_fd >= 0, out.map_bytes);
    // The HOME Menu by the controller (#387) only in ordinary Wii games,
    // and only where its functions were found: a code build needs every
    // byte, and with Settings > Leaving a game on HOME only none were
    // looked for. Else the blob without it, as before it.
    out.home_blob = wants_home_build(out, code_build);
    // With no adapter the stand-in needs the HOME Menu's hooks. The combo
    // on the Wii's own ports alone can take the build without them (every
    // build leaves USB alone with RT_PAD_FLAG_NO_USB): its way back.
    if (out.no_usb && out.standin && !out.home_blob) {
        why = "GameCube controllers as Wii controllers need the game's KPAD read, WPADProbe and HOME Menu, which "
              "weren't found";
        close_pad_handles(out);
        return false;
    }
    if (out.read == 0 && !out.home_blob) {
        why = "the game has no PADRead, and the KPAD read, WPADProbe or HOME Menu that GameCube controllers as "
              "Classic Controllers would use instead wasn't found";
        close_pad_handles(out);
        return false;
    }
    if (!out.home_blob) {
        if (code_build && out.kpad_read != 0)
            logf("GameCube adapter: no HOME Menu by the controller in a code build (the combo is the way back)\n");
        out.kpad_read = out.wpad_probe = out.hbm_calc = out.hbm_select = 0;
        out.kpad_unified = out.kpad_connect = 0;
    }
    const int kind = kind_of(out);
    if (kind != g_build_kind) {
        why = "the pad code copied at the launch is another build (" + std::to_string(g_build_kind) + ", this game takes " +
              std::to_string(kind) + ")";
        close_pad_handles(out);
        return false;
    }
    const rt_pad_header& h = header(kind);
    // No PADRead to read the Wii's own ports: the pad code does, on a Wii (a
    // Wii U has no GameCube ports, so its serial interface is left alone),
    // unless a pack reads them itself. Where it doesn't, that code is left
    // out of the copy, with the hooks the game has no function for
    // (segments_to_drop).
    const bool native = out.standin && out.read == 0 && !out.pack_reads_ports && !is_wii_u();
    // The layout's gestures (part 4) in the stand-in's units, each through
    // checked memory (a file's size: checkedalloc.hpp; GitHub CodeRabbit on
    // #837), before the close-up decides whether the gesture player stays:
    // with no room for them the layout plays without its gestures.
    std::vector<std::vector<std::int16_t>> gesture_counts;
    {
        const std::size_t n = standin_gesture_count(out);
        bool room = try_reserve(gesture_counts, n);
        for (std::size_t k = 0; room && k < n; ++k)
            room = try_push_back(gesture_counts, std::vector<std::int16_t>()) &&
                   gc_gesture_counts((*out.layout_gestures)[k], gesture_counts.back());
        if (!room) {
            logf("GameCube controller layout: no memory for its gestures: the layout plays without them\n");
            gesture_counts.clear();
            out.layout_gestures = nullptr;
        }
    }
    const std::uint32_t copied =
        close_up_build(kind, segments_to_drop(kind, out, native, standin_gesture_count(out) != 0));
    if (copied == 0) {
        // fetch_pad_build checked the table: only a bug gets here.
        why = "the pad code's build couldn't be closed up without the parts this launch doesn't run";
        close_pad_handles(out);
        return false;
    }
    out.code_bytes = align_up(copied);
    out.state_bytes = align_up(out.adapter_only ? GCAD_OWNER_BYTES(version) : layout.bytes);
    // The game's own Reset (#458): its block follows the driver's state, in
    // MEM2 (a code build or a game that clears MEM1's top never has one:
    // the Reset there goes without the adapter, boot.cpp).
    // GameCube controllers as Classic Controllers keep their state after
    // all of it (below); only with the HOME Menu's blob, whose KPAD read and
    // WPADProbe hooks it takes.
    const bool gcwii = out.standin && out.home_blob;
    // The game's own layout's contexts (#658 step 5) after the stand-in's
    // state, only for a layout that has some (rtshape.context): every other
    // launch spends nothing on them.
    std::size_t layout_context_count = 0;
    if (gcwii && out.layout != nullptr && out.layout_contexts != nullptr && !out.standin_gamecube)
        layout_context_count = std::min<std::size_t>(out.layout_contexts->size(), RTSHAPE_CONTEXTS);
    // Its gestures (part 4) after them: a table, then each one's samples in
    // the stand-in's units, only for a layout that names some.
    // (standin_gesture_count, as for the segments above: the gesture
    // player's code is in the copy exactly when these are.)
    // (gesture_counts, above: asked for before the close-up.)
    std::uint32_t gesture_bytes = gesture_counts.empty() ? 0u : align_up(gesture_counts.size() * sizeof(rtshape_gesture));
    for (const std::vector<std::int16_t>& c : gesture_counts)
        gesture_bytes += align_up(static_cast<std::uint32_t>(c.size() * sizeof(std::int16_t)));
    const std::uint32_t gcwii_bytes =
        gcwii ? align_up(sizeof(rtgcwii)) + align_up(static_cast<std::uint32_t>(layout_context_count * sizeof(rtshape_context))) +
                    gesture_bytes
              : 0;
    std::uint32_t restart_block_at = 0;
    if (out.restart_os != 0 && !code_build && out.restart_armed.size() == RTRESTART_SECTOR &&
        out.restart_idle.size() == RTRESTART_SECTOR && h.hook_restart != 0) {
        const std::uint32_t block_bytes = align_up(sizeof(rtrestart_block));
        const std::uint32_t calibration_bytes = out.calibration != nullptr ? align_up(sizeof(rtpadcal_table)) : 0;
        const std::uint32_t mem2_start = align_up(arena2_lo);
        const std::uint32_t mem2_end = read32(kMem2ArenaEndField);
        // The block is the Reset's alone: where it is the bytes that would
        // not let the controllers' own state fit (the stand-in's included),
        // the controllers win and the game's Reset stays its own. The blob
        // isn't counted here: it may fall back to MEM1 while the state and
        // the block stay in MEM2, and the layout's retry below drops the
        // block where that keeps the blob in MEM2 (CodeRabbit on #669).
        if (mem2_end >= mem2_start &&
            mem2_end - mem2_start >= out.state_bytes + block_bytes + calibration_bytes + gcwii_bytes) {
            restart_block_at = out.state_bytes;
            out.restart_block_bytes = block_bytes;
            out.state_bytes += out.restart_block_bytes;
        } else {
            logf("Reset: the game's own Reset restarts it without the adapter or USB controllers: no room in MEM2 for "
                 "its request block (the controllers still work)\n");
            out.restart_os = 0;
        }
    } else {
        out.restart_os = 0;
    }
    // The controllers' calibrations after the driver's state, which the
    // driver never zeroes past its own end; only when one is stored, as a
    // code build may have no room to spare.
    std::uint32_t calibration_at = out.calibration != nullptr ? out.state_bytes : 0;
    if (out.calibration != nullptr) out.state_bytes += align_up(sizeof(rtpadcal_table));
    // GameCube controllers as Classic Controllers, after them.
    std::uint32_t gcwii_at = gcwii ? out.state_bytes : 0;
    out.state_bytes += gcwii_bytes;
    if (gcwii)
        logf("GameCube adapter: GameCube controllers as Wii controllers (the game's setting): %u bytes of MEM2 "
             "for their state\n",
             static_cast<unsigned>(gcwii_bytes));
    // The reason, as it is: a code build never takes the stand-in's build
    // (it needs every byte, wants_home_build), whatever was found.
    if (out.standin && !out.home_blob)
        logf(code_build ? "GameCube adapter: GameCube controllers don't stand in for Wii controllers here: a code "
                          "build has no room for the stand-in (the setting applies to ordinary launches)\n"
                        : "GameCube adapter: GameCube controllers don't stand in for Wii controllers here: the game's "
                          "KPAD read or WPADProbe wasn't found\n");
    // The build by its own name, as the fetch logs it (CodeRabbit on #616).
    logf("USB controllers: the %s's driver (%u bytes), room for %u other USB pad(s) and %u layout(s) (%u bytes)%s, state %u bytes%s\n",
         build_name(kind),
         static_cast<unsigned>(h.size), static_cast<unsigned>(out.link_count), static_cast<unsigned>(out.map_count),
         static_cast<unsigned>(out.map_bytes),
         out.ven_fd >= 0 ? " and the Xbox 360 list" : "", static_cast<unsigned>(out.state_bytes),
         code_build ? " (a code build: what was plugged in at the start)" : "");
    // The resident runtime's data (and the virtual SD card's) is built at the
    // MEM2 arena's top and stays there until the handover copies it down,
    // after this blob is written: keep below it in either MEM2 place. Where
    // the blob doesn't fit below it, the layout falls back to MEM1 (in a
    // tight MEM2 arena the blob ran up over the staged data; CodeRabbit on
    // #670).
    const std::uint32_t arena2_end = stage_base != 0 ? std::min(read32(kMem2ArenaEndField), stage_base)
                                                     : read32(kMem2ArenaEndField);
    PadLayoutInput where;
    where.place = out.place;
    where.arena1_hi = arena1_hi;
    where.mem1_floor = mem1_floor;
    where.arena2_lo = arena2_lo;
    where.arena2_end = arena2_end;
    // This loader's own MEM2 (wii/core/memlimits.hpp): from kMem2Floor up
    // to its arena's end. Written before the jump, the blob stays out of it.
    where.loader_mem2_lo = mem::kMem2Floor;
    where.loader_mem2_hi = reinterpret_cast<std::uint32_t>(SYS_GetArena2Hi());
    where.state_top_floor = out.state_top_floor;
    where.low_veneers = mem1_veneer;
    where.code_bytes = out.code_bytes;
    where.state_bytes = out.state_bytes;
    // A pack's patch on what it needs: its code, its state and its veneers
    // (in MEM2 their room at the MEM1 arena's top, at MEM2's top the 15 in
    // low memory; CodeRabbit on fork #28). The patcher keeps every patch out
    // of them (add_ranges), so this picks a layout the pack's patches can go
    // in beside; what a patch or a code does to the game's arena bounds is
    // checked as it is, at install and after the codes' run (CodeRabbit on
    // #669).
    const auto patch_on = [&](const PadLayout& at, std::uint32_t state_bytes) -> const MemoryPatch* {
        const std::uint32_t veneer_room = at.place == PadPlace::Mem2      ? kPadVeneerRoom
                                          : at.place == PadPlace::Mem2Top ? kPadVeneerBytes
                                                                          : 0u;
        for (const MemoryPatch& p : patches) {
            if (overlaps(p, at.code_base, out.code_bytes, loaded) || overlaps(p, at.state_base, state_bytes, loaded) ||
                (veneer_room != 0 && overlaps(p, at.veneer, veneer_room, loaded)))
                return &p;
        }
        return nullptr;
    };
    // The patch in the log: a search patch's offset isn't where it writes,
    // so it's named by what it is (CodeRabbit on #669).
    const auto clash_reason = [](const MemoryPatch& p, const char* what) {
        char buf[128];
        if (p.search)
            std::snprintf(buf, sizeof(buf), "a pack's search patch may write %s", what);
        else
            std::snprintf(buf, sizeof(buf), "a pack's memory patch at 0x%08x writes %s",
                          static_cast<unsigned>(memory_patch_target(p)), what);
        return std::string(buf);
    };
    // The layouts it can take, best first: with the Reset's request block,
    // then without it (the game's Reset then stays its own), and for code in
    // MEM2 the same two with the code in MEM1, as before the move. The first
    // that fits and that no pack patch is on wins, so a patch where the code
    // would go in MEM2 sends it to MEM1 as a lack of room does, and the Reset
    // keeps its block where any layout has room for it (CodeRabbit on fork
    // #28 and on #669).
    struct Choice {
        PadLayoutInput in;
        bool with_block;
    };
    Choice choices[4];
    unsigned choice_count = 0;
    const bool has_block = out.restart_block_bytes != 0;
    PadLayoutInput without = where;
    without.state_bytes -= out.restart_block_bytes;
    choices[choice_count++] = Choice{where, true};
    if (has_block) choices[choice_count++] = Choice{without, false};
    if (where.place == PadPlace::Mem2) {
        PadLayoutInput in_mem1 = where;
        in_mem1.place = PadPlace::Mem1;
        choices[choice_count++] = Choice{in_mem1, true};
        if (has_block) {
            in_mem1.state_bytes = without.state_bytes;
            choices[choice_count++] = Choice{in_mem1, false};
        }
    }
    PadLayout placed;
    int chosen = -1;
    std::string first_why;               // the best layout's own refusal
    std::string mem2_why;                // why the code isn't in MEM2, where it was meant to go
    std::string block_why;               // why the Reset's block isn't kept
    const MemoryPatch* first_clash = nullptr;
    for (unsigned i = 0; i < choice_count && chosen < 0; ++i) {
        const Choice& c = choices[i];
        PadLayout at;
        std::string at_why, at_mem2_why;
        if (!lay_out_pad(c.in, at, at_why, &at_mem2_why)) {
            if (first_why.empty()) first_why = at_why;
            if (c.with_block) block_why = "no room in MEM2 for its request block beside this loader's memory";
            continue;
        }
        // Meant for MEM2 but only fits in MEM1: the MEM1 choices below
        // weigh that layout, after the lighter one in MEM2.
        if (c.in.place == PadPlace::Mem2 && at.place != PadPlace::Mem2) {
            if (mem2_why.empty()) mem2_why = at_mem2_why;
            if (c.with_block) block_why = "no room in MEM2 for its request block beside this loader's memory";
            continue;
        }
        if (const MemoryPatch* clash = patch_on(at, c.in.state_bytes)) {
            if (first_clash == nullptr) first_clash = clash;
            const std::string reason = clash_reason(*clash, "where it would go");
            if (c.in.place == PadPlace::Mem2 && mem2_why.empty()) mem2_why = reason;
            if (c.with_block) block_why = reason;
            continue;
        }
        placed = at;
        chosen = static_cast<int>(i);
    }
    if (chosen < 0) {
        why = first_clash != nullptr ? clash_reason(*first_clash, "the memory it needs") : first_why;
        close_pad_handles(out);
        return false;
    }
    if (!choices[chosen].with_block && has_block) {
        // The Reset's block goes: the calibrations and the stand-in's state
        // after it move down.
        logf("Reset: the game's own Reset restarts it without the adapter or USB controllers: %s (the controllers "
             "still work)\n",
             block_why.c_str());
        if (out.calibration != nullptr) calibration_at -= out.restart_block_bytes;
        if (gcwii) gcwii_at -= out.restart_block_bytes;
        out.state_bytes = without.state_bytes;
        out.restart_block_bytes = 0;
        out.restart_os = 0;
    }
    if (where.place == PadPlace::Mem2 && placed.place == PadPlace::Mem1)
        logf("GameCube adapter: its code in MEM1 below the arena's top, as before: %s\n", mem2_why.c_str());
    out.place = placed.place;
    // In MEM1 the game's MEM2 set-ups don't matter: left as they are, and
    // not checked at install (CodeRabbit CLI).
    if (out.place == PadPlace::Mem1) out.mem2_code_sites.clear();
    out.code_base = placed.code_base;
    out.state_base = placed.state_base;
    out.veneer = placed.veneer;
    out.new_arena2_hi = placed.new_arena2_hi;
    // With state at MEM2's top, only the MEM1 code lowers MEM1's arena;
    // the MEM2 arena's start stays as it was.
    if (out.restart_os != 0) out.restart_block = out.state_base + restart_block_at;
    out.new_arena1_hi = placed.new_arena1_hi;
    out.new_arena2_lo = placed.new_arena2_lo;

    // A code build's codes that may write into the pad code's memory: run
    // before the game, a write there changes it, and the check after that
    // run (keep_pad_after_codes) then takes every hook out, after the log
    // has ended; run later, in the game, nothing checks it at all. With the
    // adapter plugged in, its own build is taken instead where it is smaller
    // and clear of them, the USB pads left out (a large code build's table
    // at MEM2's top, as Project M EX Remix's at 0x935ce558). The list alone
    // can't say whether a condition lets such a code run, so nothing is
    // refused here: what still may write there is said, and the check after
    // the codes' run decides, as before.
    if (code_build) {
        KeptOutCode clash;
        const bool on_code = code_writes_into(out, out.code_base, out.code_bytes, clash);
        if (on_code || code_writes_into(out, out.state_base, out.state_bytes, clash)) {
            if (!out.usb_left_out && use_spare_build()) {
                logf("GameCube adapter: %s may write into the pad code's %s; the adapter's own build instead, "
                     "without the USB controllers\n",
                     code_named(clash).c_str(), on_code ? "code" : "state");
                out.usb_left_out = true;
                if (out.ven_fd >= 0) IOS_Close(out.ven_fd);
                out.ven_fd = -1;
                return plan_pad_hook(dol, arena1_hi, mem1_floor, arena2_lo, ioctl_async, ioctlv_async, patches,
                                     loaded, out, why, mem1_veneer, stage_base);
            }
            logf("GameCube adapter: %s may write into the pad code's %s%s; if it does before the game, the pad "
                 "code is taken out then\n",
                 code_named(clash).c_str(), on_code ? "code" : "state",
                 out.usb_left_out ? ", even in the adapter's own build" : "");
        }
        if (code_writes_into(out, out.veneer, kPadVeneerBytes, clash))
            logf("GameCube adapter: %s may write into the pad code's veneers; if it does before the game, the pad "
                 "code is taken out then\n",
                 code_named(clash).c_str());
    }

    // 4. The blob and its context; the hooks come after the patches.
    std::memset(reinterpret_cast<void*>(out.code_base), 0, out.code_bytes);
    std::memcpy(reinterpret_cast<void*>(out.code_base), blob(kind), copied);
    rt_pad_context* ctx = reinterpret_cast<rt_pad_context*>(out.code_base + h.context_offset);
    if (ctx->magic != RT_PAD_CONTEXT_MAGIC) {
        why = "the pad blob's context is not where its header says";
        close_pad_handles(out);
        return false;
    }
    if (!out.adapter_only) {
        auto* game_catalog = reinterpret_cast<rthid_catalog*>(out.state_base + layout.catalog);
        std::memcpy(game_catalog, &kept, offsetof(rthid_catalog, layouts) + kept.layout_bytes);
        for (unsigned i = 0; i < kept.count; ++i) {
            const rthid_layout* mapping = rthid_layout_at(&kept, i);
            if (mapping == nullptr) break;
            logf("USB controller %04x:%04x: layout sent to the Wii game's pad hook (%u report bytes, %u bytes).\n",
                 static_cast<unsigned>(mapping->vid), static_cast<unsigned>(mapping->pid),
                 static_cast<unsigned>(mapping->report_bytes), static_cast<unsigned>(mapping->size));
        }
    }
    out.calibration_base = 0;
    if (out.calibration != nullptr) {
        out.calibration_base = out.state_base + calibration_at;
        std::memcpy(reinterpret_cast<void*>(out.calibration_base), out.calibration, sizeof(rtpadcal_table));
        logf("GameCube controllers: calibrations at 0x%08x (%u bytes)\n", out.calibration_base,
             static_cast<unsigned>(sizeof(rtpadcal_table)));
    }
    out.gcwii_base = 0;
    if (gcwii) {
        out.gcwii_base = out.state_base + gcwii_at;
        auto* state = reinterpret_cast<rtgcwii*>(out.gcwii_base);
        std::memset(state, 0, sizeof(rtgcwii));
        // The contexts' area right after it (gcwii_bytes counted it).
        auto* layout_contexts = reinterpret_cast<rtshape_context*>(out.gcwii_base + align_up(sizeof(rtgcwii)));
        state->slot.grace = kGcwiiGraceMs * (kBusClock / 4000u);
        state->shape.pointer_show = kGcwiiPointerShowMs * (kBusClock / 4000u);
        state->shape.shake_flip = kGcwiiShakeFlipMs * (kBusClock / 4000u);
        state->kpad_dpd = out.kpad_dpd.base;
        state->kpad_dpd_stride = out.kpad_dpd.stride;
        state->kpad_dpd_offset = out.kpad_dpd.offset;
        // In RiftPlay the pad code tells the game nothing of its own (0
        // here, in wpad_ext_table and in the context's kpad_connect): only
        // this console's game would hear that a controller connected, and
        // New Super Mario Bros. Wii split at its first screen from that.
        state->shared = out.standin_shared ? 1u : 0u;
        state->wpad_connect_table = out.standin_shared ? 0u : out.wpad_connect_table;
        state->wpad_connect_offset = out.wpad_connect_offset;
        state->wpad_connect_later = out.wpad_connect_later ? 1u : 0u;
        state->slot.inputless = out.standin_inputless ? 1u : 0u;
        // The game's own layout (#658 step 5), in the Wii controller forms;
        // the GameCube controller choice has no layout.
        if (out.layout != nullptr && !out.standin_gamecube) {
            static_assert(RTSHAPE_LAYOUT_BUTTONS == kGcLayoutButtons, "a layout's table: one word per GameCube button");
            static_assert(RTSHAPE_LAYOUT_SHAKE == kGcLayoutShake, "a layout's shake bit");
            for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) state->shape.layout[k] = out.layout->buttons[k];
            state->shape.layout_sticks = out.layout_swap ? RTSHAPE_STICKS_SWAP : 0u;
            // Its contexts (layouts by situation, chords), each with its condition and whole table.
            static_assert(RTSHAPE_CONTEXTS == kGcLayoutContexts, "as many contexts as the layout file keeps");
            static_assert(RTSHAPE_WHEN_HELD == static_cast<unsigned>(GcWhen::Held) &&
                              RTSHAPE_WHEN_EQUAL == static_cast<unsigned>(GcWhen::Equal) &&
                              RTSHAPE_WHEN_NOT_EQUAL == static_cast<unsigned>(GcWhen::NotEqual) &&
                              RTSHAPE_WHEN_ANY_BITS == static_cast<unsigned>(GcWhen::AnyBits),
                          "the same condition numbers on both sides");
            static_assert(RTSHAPE_HELD_STICK_LEFT == kGcHeldStickLeft && RTSHAPE_HELD_STICK_DOWN == kGcHeldStickDown,
                          "the same held-stick bits on both sides");
            unsigned n = 0;
            if (layout_context_count != 0) {
                for (const GcLaunchContext& c : *out.layout_contexts) {
                    if (n == layout_context_count) break;
                    rtshape_context& rc = layout_contexts[n++];
                    rc.when = static_cast<std::uint32_t>(c.when) | (c.pointer ? RTSHAPE_WHEN_POINTER : 0u);
                    rc.bytes = c.bytes;
                    rc.address = c.address;
                    rc.offset = c.offset;
                    rc.value = c.value;
                    for (unsigned k = 0; k < RTSHAPE_LAYOUT_BUTTONS; ++k) rc.layout[k] = c.table.buttons[k];
                    rc.sticks = c.table.sticks_swapped ? RTSHAPE_STICKS_SWAP : 0u;
                }
            }
            state->shape.contexts = n;
            state->shape.context = n != 0 ? layout_contexts : nullptr;
            // Its gestures (part 4): the table after the contexts' area, each
            // one's samples after it (gcwii_bytes counted them all).
            static_assert(RTSHAPE_GESTURES == kGcLayoutGestures, "as many gestures as a layout keeps");
            static_assert(RTSHAPE_LAYOUT_GESTURE == kGcLayoutGestureMask &&
                              RTSHAPE_LAYOUT_GESTURE_SHIFT == kGcLayoutGestureShift,
                          "a button's gesture bits");
            static_assert(RTSHAPE_GESTURE_REMOTE == kGcGestureRemote && RTSHAPE_GESTURE_NUNCHUK == kGcGestureNunchuk,
                          "the same device bits on both sides");
            if (!gesture_counts.empty()) {
                const std::uint32_t table_at = out.gcwii_base + align_up(sizeof(rtgcwii)) +
                                               align_up(static_cast<std::uint32_t>(layout_context_count * sizeof(rtshape_context)));
                auto* table = reinterpret_cast<rtshape_gesture*>(table_at);
                std::uint32_t samples_at = table_at + align_up(gesture_counts.size() * sizeof(rtshape_gesture));
                for (std::size_t k = 0; k < gesture_counts.size(); ++k) {
                    const GcGesture& g = (*out.layout_gestures)[k];
                    rtshape_gesture& rg = table[k];
                    std::memset(&rg, 0, sizeof(rg));
                    const std::uint32_t bytes = static_cast<std::uint32_t>(gesture_counts[k].size() * sizeof(std::int16_t));
                    if (g.moments() >= 2 && g.rate != 0) {
                        std::memcpy(reinterpret_cast<void*>(samples_at), gesture_counts[k].data(), bytes);
                        rg.moments = g.moments();
                        rg.ticks = (kBusClock / 4u) / g.rate;
                        rg.flags = g.device | (g.loop ? RTSHAPE_GESTURE_LOOP : 0u);
                        rg.samples = reinterpret_cast<const std::int16_t*>(samples_at);
                    }
                    samples_at += align_up(bytes);
                }
                state->shape.gestures = static_cast<std::uint32_t>(gesture_counts.size());
                state->shape.gesture = table;
                logf("GameCube controller layout: %u gesture%s at 0x%08x (%u bytes)\n",
                     static_cast<unsigned>(gesture_counts.size()), gesture_counts.size() == 1 ? "" : "s", table_at,
                     static_cast<unsigned>(gesture_bytes));
            }
            // The layout's shake (part 3): a burst per press, its peak, and
            // its rhythm through shake_flip (RTSHAPE_SHAKE_FLIP counts a flip,
            // RTSHAPE_SHAKE_PERIOD counts a whole swing).
            state->shape.shake_burst = out.layout->shake_burst;
            state->shape.shake_peak = out.layout->shake_tenths != 0 ? out.layout->shake_tenths * 256u / 10u : 0u;
            if (out.layout->shake_hz != 0)
                state->shape.shake_flip =
                    RTSHAPE_SHAKE_FLIP * ((kBusClock / 4u) / (out.layout->shake_hz * RTSHAPE_SHAKE_PERIOD));
            state->shape.layout_on = 1u;
        }
        state->wpad_ext_table = out.standin_shared ? 0u : out.wpad_ext_table;
        state->wpad_ext_offset = out.wpad_ext_offset;
        state->info_answers = out.info_answers;
        // The Wii's own ports read by the pad code (`native`, above).
        state->native.on = native ? 1u : 0u;
        // The real Classic Controllers (#658), as classic_route decided:
        // the game's WPADSetDataFormat, which the pad code calls for a
        // Classic Controller reporting in a bare Wii Remote's format
        // (rtslot_reconcile), and how it reads them, through WPADRead's
        // replay or the game's own KPAD read (pad_classic_kpad_poll). All 0
        // where it doesn't: they stay the game's own (pad_classic_on).
        const bool classic_on = out.classic.route != ClassicRoute::Off;
        state->classic_set_format = classic_on ? out.wpad_set_format : 0u;
        state->classic_wpad_read = out.classic.route == ClassicRoute::WpadRead ? out.wpad_read : 0u;
        state->classic_kpad = out.classic.route == ClassicRoute::KpadRead ? 1u : 0u;
        // The stand-in's rumble (#658): the console's rumble setting, and
        // the game's PADControlMotor for the Wii's own ports (called at its
        // entry, hooked or not; a game with none has the pad code's own
        // polling carry the motor, rtnative.motor).
        state->rumble_setting = out.rumble_setting;
        state->pad_control_motor = out.motor;
        state->ports_motor_off = out.gc_rumble_off ? 1u : 0u;
        // Default's USB pads as Classic Controllers: the stand-in leaves the
        // other ports to the game (rtgcwii.usb_only).
        state->usb_only = out.standin_usb_only ? 1u : 0u;
        // A game whose PADRead was found but not its PADControlMotor: the
        // Wii's own ports are the game's to read (no pad code polling there),
        // so nothing can tell their motors; only the adapter's rumble.
        if (out.wpad_motor != 0 && out.read != 0 && out.motor == 0 && !out.gc_rumble_off && !is_wii_u())
            logf("GameCube adapter: PADControlMotor not found: the Wii's own GameCube ports don't rumble through the "
                 "stand-in (the adapter's controllers still do)\n");
    }
    DCFlushRange(reinterpret_cast<void*>(out.state_base), out.state_bytes);
    ctx->state = out.state_base;
    ctx->cal = out.calibration_base;
    ctx->ioctl_async = ioctl_async;
    ctx->ioctlv_async = ioctlv_async;
    ctx->complete_entry = out.code_base + h.complete;
    ctx->fd = out.fd;
    ctx->version = out.version;
    ctx->ticks_per_ms = kBusClock / 4000u;
    ctx->inited = 0;
    ctx->flags = (demo ? RT_PAD_FLAG_DEMO : 0u) | (out.adapter_only ? RT_PAD_FLAG_ADAPTER_ONLY : 0u) |
                 (out.hid_dormant ? RT_PAD_FLAG_HID_DORMANT : 0u) | (out.no_usb ? RT_PAD_FLAG_NO_USB : 0u);
    ctx->known_dev = out.version == 5 ? out.known_dev : -1;
    ctx->ven_fd = out.ven_fd;
    ctx->link_count = out.link_count;
    ctx->ven_at = layout.ven;
    ctx->xbox_at = layout.xbox;
    ctx->links_at = layout.links;
    ctx->catalog_at = layout.catalog;

    ctx->idle_reset = out.idle_reset;
    if (out.restart_os != 0) {
        // Everything but the words that turn it on (enable_pad_reset).
        auto* block = reinterpret_cast<rtrestart_block*>(out.restart_block);
        std::memset(block, 0, sizeof(*block));
        std::memcpy(block->armed, out.restart_armed.data(), RTRESTART_SECTOR);
        std::memcpy(block->idle, out.restart_idle.data(), RTRESTART_SECTOR);
        block->state.lba = out.restart_lba;
        block->state.sdio_fd = static_cast<std::uint32_t>(out.restart_sdio_fd);
        block->state.sdio_mode = out.restart_sdio_mode;
        block->state.ioctlv = out.restart_ioctlv;
        DCFlushRange(block, sizeof(*block));
        ctx->restart = out.restart_block;
    }
    // Its memory as placed, for install_pad_hook to find unchanged.
    out.planned_sum = pad_memory_sum(spans_of(out), false);
    out.active = true;
    char reached[96] = "";
    if (out.veneer != 0)
        std::snprintf(reached, sizeof(reached), "; in %s, through veneers at 0x%08x", pad_place_name(out.place),
                      out.veneer);
    logf("GameCube adapter: blob %u bytes at 0x%08x, state %u bytes at 0x%08x%s%s%s\n", h.size, out.code_base,
         out.state_bytes, out.state_base, out.adapter_only ? " (the adapter alone: no other USB pad)" : "",
         demo ? " (demo)" : "", reached);
    return true;
}

void log_pad_diagnostics(std::uint32_t code_base, std::uint32_t print_entry) {
    // The header of the blob as installed (either build).
    const auto* installed = reinterpret_cast<const rt_pad_header*>(code_base);
    auto* ctx = reinterpret_cast<rt_pad_context*>(code_base + installed->context_offset);
    std::strcpy(ctx->diagnostic_format, "RiftWii USB controller diagnostic");
    ctx->diagnostic_print = print_entry;
    DCFlushRange(ctx, RT_PAD_CONTEXT_BASE_BYTES);  // its words are in either blob's context
}

bool connect_pad_screenshots(const PadHook& hook, std::uint32_t take_entry) {
    // shot_take is in the context's HOME Menu part, which only the builds
    // with stand-ins have whole. The GameCube form's ports stay in the
    // game's PADRead, where the blob's own hook sees them.
    if (!hook.active || !hook.standin || hook.standin_gamecube || take_entry == 0 || no_home(kind_of(hook)))
        return false;
    const auto* installed = reinterpret_cast<const rt_pad_header*>(hook.code_base);
    auto* ctx = reinterpret_cast<rt_pad_context*>(hook.code_base + installed->context_offset);
    ctx->shot_take = take_entry;
    DCFlushRange(ctx, RT_PAD_CONTEXT_BYTES);
    return true;
}

PadKeep pad_keep_of(const PadHook& hook, const riftwii::CodeLedger& ledger) {
    PadKeep keep;
    if (!hook.active) return keep;
    keep.active = true;
    keep.spans = spans_of(hook);
    // The Classic route reads through WPADSetDataFormat's hook (and, on the
    // WPADRead route, WPADRead's), and rides on the stand-in's reads, the KPAD
    // read's and WPADProbe's, as install puts it in only with them (ctx->gcwii):
    // the KPAD read's hides the Classic Controller's statuses from the game,
    // which would otherwise get it twice, as itself and through its stand-in
    // (CodeRabbit on #670).
    // KPADGetUnifiedWpadStatus's hook hides them from a game that reads
    // that too (Mario Kart Wii), and in the GameCube controller choice they
    // reach the game through PADRead's: a code over either takes the route
    // out as well (CodeRabbit on #670). A hook that never went in is skipped.
    if (hook.classic.route != ClassicRoute::Off && hook.gcwii_base != 0) {
        const std::uint32_t wpad_read = hook.classic.route == ClassicRoute::WpadRead ? hook.wpad_read : 0u;
        const std::uint32_t pad_read = hook.standin_gamecube ? hook.read : 0u;
        keep.features.add(riftwii::PadFeature::ClassicRoute, ledger,
                          {hook.wpad_set_format, wpad_read, hook.kpad_read, hook.wpad_probe, hook.kpad_unified,
                           pad_read});
        keep.classic_state = hook.gcwii_base;
    }
    if (hook.code_base == 0) return keep;
    const auto* installed = reinterpret_cast<const rt_pad_header*>(hook.code_base);
    const auto* ctx = reinterpret_cast<const rt_pad_context*>(hook.code_base + installed->context_offset);
    keep.context = reinterpret_cast<std::uint32_t>(ctx);
    // The way back, in either blob's context, where install turned it on: it
    // learns of saves through the IPC submit routine's hook.
    if (ctx->return_to_menu != 0) keep.features.add(riftwii::PadFeature::WayBack, ledger, {hook.ipc_submit});
    // The HOME Menu by the controller and the stand-in, where install turned
    // them on: only the HOME Menu's blob has home_on and gcwii in its
    // context (no_home).
    if (hook.home_blob) {
        if (ctx->home_on != 0)
            keep.features.add(riftwii::PadFeature::HomeByController, ledger,
                              {hook.kpad_read, hook.wpad_probe, hook.hbm_calc, hook.hbm_select});
        if (ctx->gcwii != 0)
            keep.features.add(riftwii::PadFeature::StandIn, ledger, {hook.kpad_read, hook.wpad_probe});
    }
    return keep;
}

void note_pad_before_codes(PadKeep& keep) {
    if (!keep.active) return;
    keep.sum = pad_memory_sum(keep.spans, true);
    read_arena_bounds(keep.bounds);
}

namespace {

// The Wii's memory for the ledger's walk: words stored, then made code.
class WiiCodeMemory final : public riftwii::CodeMemory {
public:
    std::uint32_t read(std::uint32_t at) const override { return *reinterpret_cast<const std::uint32_t*>(at); }
    void write(std::uint32_t at, const std::uint32_t* words, unsigned count) override {
        store_words(at, words, count);
        sync_code(at & ~31u, ((at & 31u) + count * 4 + 31u) & ~31u);
    }
};

}  // namespace

AfterCodes keep_pad_after_codes(const PadKeep& keep, const riftwii::CodeLedger& ledger, bool translator_stays) {
    // Whether the pad's hooks stay, judged against the memory and the bounds
    // just before the codes: a bound only where a code changed it and it now
    // gives the pad code's memory to the game's heap. Decided before anything
    // is written back: what the hooks need from the game's MEM2 set-ups is
    // put back only if they stay (CodeRabbit on #670).
    bool pad_stays = true;
    if (keep.active) {
        std::uint32_t bounds[4];
        read_arena_bounds(bounds);
        const bool bounds_kept = (bounds[0] == keep.bounds[0] && bounds[1] == keep.bounds[1] &&
                                  bounds[2] == keep.bounds[2] && bounds[3] == keep.bounds[3]) ||
                                 arenas_clear(keep.spans, bounds);
        pad_stays = pad_memory_sum(keep.spans, true) == keep.sum && bounds_kept;
    }
    // The screenshots and the crash recorder stay: nothing after the codes
    // judges their memory. The walk does the rest (riftwii/codeledger.hpp).
    // With no pad code at all, the pad owns nothing: the MEM2 set-ups an
    // extra recorded are put back only while an installed extra needs them
    // (ledger.mappings_needed_by_extras), not for a pad that isn't there,
    // or a code's own start-up write there would be undone (CodeRabbit on #753).
    const bool stays[riftwii::kCodeOwners] = {keep.active && pad_stays, true, true, translator_stays};
    WiiCodeMemory memory;
    AfterCodes result;
    result.pad_stays = pad_stays;
    result.settled = riftwii::settle_after_codes(ledger, memory, stays);
    // Each part that lost one of its hooks to a code (one written over, or
    // one that came out) is switched off as install leaves it without them,
    // the code's word left as it is (riftwii/padfeatures.hpp). With the
    // pad's hooks all out, nothing reads any of their switches.
    if (pad_stays && keep.features.lost(riftwii::PadFeature::ClassicRoute, result.settled)) {
        // The Classic Controllers stay the game's own (classic_route_installed's Off).
        auto* state = reinterpret_cast<rtgcwii*>(keep.classic_state);
        state->classic_set_format = 0;
        state->classic_wpad_read = state->classic_kpad = 0;
        DCFlushRange(state, sizeof(*state));
    }
    if (pad_stays && keep.features.lost(riftwii::PadFeature::HomeByController, result.settled)) {
        // A HOME press would start a stand-in that can't follow the menu:
        // off, leaving the combo the way back where that's hooked.
        auto* ctx = reinterpret_cast<rt_pad_context*>(keep.context);
        ctx->home_on = 0;
        ctx->home_calc_selects = 0;
        DCFlushRange(ctx, RT_PAD_CONTEXT_BYTES);
    }
    if (pad_stays && keep.features.lost(riftwii::PadFeature::StandIn, result.settled)) {
        // Without its reads the game would hear of a Wii controller (from
        // PADRead or its sleeps, through its connect callback) whose reports
        // never come: the stand-in off, as install leaves it, GameCube
        // controllers still the game's through PADRead (CodeRabbit on #680).
        auto* ctx = reinterpret_cast<rt_pad_context*>(keep.context);
        ctx->gcwii = 0;
        ctx->kpad_connect = 0;
        DCFlushRange(ctx, RT_PAD_CONTEXT_BYTES);
    }
    if (pad_stays && keep.features.lost(riftwii::PadFeature::WayBack, result.settled)) {
        // With the IPC submit routine's hook gone, the way back can't tell a
        // save is under way and could leave in the middle of one: off, as
        // install leaves it without that hook (CodeRabbit on #670).
        auto* ctx = reinterpret_cast<rt_pad_context*>(keep.context);
        ctx->return_to_menu = 0;
        DCFlushRange(&ctx->return_to_menu, sizeof(ctx->return_to_menu));
    }
    return result;
}

bool install_pad_hook(PadHook& hook, riftwii::CodeLedger& ledger, std::string& why) {
    if (!hook.active) return false;
    // Its memory as plan_pad_hook left it, and the game's arena bounds still
    // clear of it, now the patches and the cheats' list are in. The patcher
    // keeps patches out of that memory, but not out of the bounds, which a
    // pack may write; checking what is there, rather than foreseeing every
    // kind of patch at planning, leaves the adapter off where anything
    // changed (CodeRabbit on #669).
    {
        const riftwii::PadSpans spans = spans_of(hook);
        const char* changed = nullptr;
        if (pad_memory_sum(spans, false) != hook.planned_sum)
            changed = "its memory changed after it was placed (a pack's patch?)";
        else if (!arenas_clear_now(spans))
            changed = "the game's arena bounds, as the patches left them, give its memory to the game's heap";
        if (changed != nullptr) {
            why = changed;
            hook.active = false;
            close_pad_handles(hook);
            return false;
        }
    }
    // A PADRead from the packs' memory patches was chosen from a preview
    // that doesn't run search patches: checked again now they're all in,
    // before anything is hooked.
    if (hook.read_in_patch && !pad_read_in_place(hook.read)) {
        char buf[96];
        std::snprintf(buf, sizeof(buf), "the pack's PADRead at 0x%08x isn't there once its memory patches are in",
                      hook.read);
        why = buf;
        hook.active = false;
        close_pad_handles(hook);  // the plan's USB handles back (CodeRabbit on #609)
        return false;
    }
    // MEM2 mapped for code in a game whose SDK keeps it for data only
    // (plan_pad_hook found the set-ups): checked again now the patches and
    // the cheats' list are in (the codes run later, at the handover), then
    // rewritten, before anything branches into MEM2. A
    // set-up changed since can't be trusted, and the blob is already placed
    // in MEM2, so the adapter stays off rather than crash the game.
    // Not when the launch did all this for the runtime already (mem2_code_done).
    for (const riftwii::Mem2CodeSite& site : hook.mem2_code_sites) {
        if (hook.mem2_code_done) break;
        // The whole piece, its IBAT writes and what feeds them.
        const auto* now = reinterpret_cast<const std::uint32_t*>(site.window_at);
        bool same = true;
        for (unsigned i = 0; i < riftwii::Mem2CodeSite::kWindowWords; ++i) same = same && now[i] == site.window[i];
        if (!same) {
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "the game's MEM2 set-up at 0x%08x changed after the patches went in, so MEM2 can't be "
                          "mapped for its code",
                          static_cast<unsigned>(site.window_at));
            why = buf;
            hook.active = false;
            close_pad_handles(hook);
            return false;
        }
    }
    const int kind = kind_of(hook);
    const rt_pad_header& h = header(kind);
    // The screen-dimming reset, checked again in place now the patches and
    // cheats are in: the plan doesn't follow a pack's ocarina patches (each
    // writes a branch wherever its pattern is found), and one that lands on
    // the reset would have the pad code call the pack's code instead
    // (CodeRabbit on #651). Not the reset any more: none is used.
    if (hook.idle_reset != 0) {
        const std::uint32_t at = hook.idle_reset;
        const std::uint32_t ram_end = at < 0x90000000u ? 0x81800000u : 0x94000000u;
        bool there = false;
        if (at >= 0x80000000u + 16 && (at & 3u) == 0 && at < ram_end && ram_end - at >= 5 * 4) {
            const std::vector<CodeRange> code = {{at - 16, reinterpret_cast<const std::uint8_t*>(at - 16), 16 + 5 * 4}};
            there = is_idle_reset(code, at, hook.read != 0);
        }
        if (!there) {
            logf("GameCube adapter: the screen-dimming reset at 0x%08x isn't there once the patches are in, so none is "
                 "used\n",
                 at);
            hook.idle_reset = 0;
            rt_pad_context* const ctx = reinterpret_cast<rt_pad_context*>(hook.code_base + h.context_offset);
            ctx->idle_reset = 0;
            DCFlushRange(&ctx->idle_reset, sizeof(ctx->idle_reset));
        }
    }
    // The HOME Menu's hooks, read only from the blob that has them.
    static const rt_pad_header none{};
    const rt_pad_header& hh = hook.home_blob ? h : none;
    // The stand-in builds' own header, after rt_pad_header (the others have none).
    const rt_pad_standin_header sh =
        standin_kind(kind) ? *reinterpret_cast<const rt_pad_standin_header*>(blob(kind) + sizeof(rt_pad_header))
                           : rt_pad_standin_header{};
    struct Site {
        std::uint32_t function, hook, replay, resume;
        const char* name;
    } sites[kPadHookSites] = {{hook.read, h.hook_read, h.replay_read, h.continue_read, "PADRead"},
                              {hook.motor, h.hook_motor, h.replay_motor, h.continue_motor, "PADControlMotor"},
                              {hook.ipc_submit, h.hook_submit, h.replay_submit, h.continue_submit, "the IPC submit routine"},
                              {hook.sleep_thread, h.hook_sleep, h.replay_sleep, h.continue_sleep, "OSSleepThread"},
                              {hook.suspend_thread, h.hook_suspend, h.replay_suspend, h.continue_suspend,
                               "OSSuspendThread"},
                              {hook.restart_os, h.hook_restart, h.replay_restart, h.continue_restart,
                               "OSRestart"},
                              {hook.kpad_read, hh.hook_kpad, hh.replay_kpad, hh.continue_kpad, "the KPAD read"},
                              {hook.wpad_probe, hh.hook_probe, hh.replay_probe, hh.continue_probe, "WPADProbe"},
                              {hook.hbm_calc, hh.hook_menu, hh.replay_menu, hh.continue_menu, "HBMCalc"},
                              {hook.hbm_select, hh.hook_select, hh.replay_select, hh.continue_select,
                               "HBMGetSelectBtnNum"},
                              // 0 in a stand-in copy that left it out (close_up_build).
                              {hh.hook_unified != 0 ? hook.kpad_unified : 0u, hh.hook_unified, hh.replay_unified,
                               hh.continue_unified, "KPADGetUnifiedWpadStatus"},
                              {hook.si_probe, h.hook_si_probe, h.replay_si_probe, h.continue_si_probe, "SIProbe"},
                              // The stand-in builds' own, through veneers too when the
                              // blob is in MEM2 (riftwii/padplace.hpp counts them).
                              // 0 in a copy that left WPADGetInfoAsync's hook out (close_up_build).
                              {standin_kind(kind) && sh.hook_info != 0 ? hook.wpad_info : 0u, sh.hook_info,
                               sh.replay_info, sh.continue_info, "WPADGetInfoAsync"},
                              // The stand-in below KPAD: only the Wii Remote forms' builds have them.
                              {standin_kind(kind) && sh.hook_wread != 0 ? hook.wpad_read : 0u,
                               sh.hook_wread, sh.replay_wread, sh.continue_wread, "WPADRead"},
                              {standin_kind(kind) && sh.hook_format != 0 ? hook.wpad_set_format : 0u,
                               sh.hook_format, sh.replay_format, sh.continue_format, "WPADSetDataFormat"},
                              // The stand-in's rumble (#658): not the GameCube controller choice's.
                              {standin_kind(kind) && sh.hook_wmotor != 0 ? hook.wpad_motor : 0u,
                               sh.hook_wmotor, sh.replay_wmotor, sh.continue_wmotor, "WPADControlMotor"}};
    static_assert(sizeof(sites) / sizeof(sites[0]) == kPadHookSites, "one veneer for each hook site");
    Site& read_site = sites[0];
    Site& motor_site = sites[1];
    Site& submit_site = sites[2];
    Site& sleep_site = sites[3];
    Site& suspend_site = sites[4];
    Site& restart_site = sites[5];
    Site* const home_sites[4] = {&sites[6], &sites[7], &sites[8], &sites[9]};
    // Optional for the HOME Menu (a game without it reads the KPAD status
    // only): missing or not hooked, the rest works as before.
    Site& unified_site = sites[10];
    // In either blob (#510).
    Site& probe_site = sites[11];
    // The stand-in builds', for a 2006 KPAD game.
    Site& info_site = sites[12];
    // The stand-in below KPAD's, in the Wii Remote forms.
    Site& wread_site = sites[13];
    Site& format_site = sites[14];
    // The stand-in's rumble's, in its Wii controller forms.
    Site& wmotor_site = sites[15];
    // Whether a site's branch reaches what it branches to: the blob in MEM1,
    // or in MEM2 the veneers' room in MEM1 (each veneer is within it).
    const auto reaches = [&](const Site& s) {
        std::uint32_t branch = 0;
        if (hook.veneer != 0)
            return encode_branch(s.function, hook.veneer, branch) &&
                   encode_branch(s.function, hook.veneer + kPadVeneerBytes - 16, branch);
        return encode_branch(s.function, hook.code_base + s.hook, branch);
    };
    const auto is_wpad_site = [&](const Site& s) { return &s == &wread_site || &s == &format_site; };
    const auto is_home_site = [&](const Site& s) {
        for (const Site* home_site : home_sites)
            if (&s == home_site) return true;
        return false;
    };
    // The HOME Menu needs all four of its hooks: without one, none goes in
    // and the combo stays the way back (find_home_menu says why
    // HBMGetSelectBtnNum is one of them).
    bool home = hook.kpad_read != 0 && hook.wpad_probe != 0 && hook.hbm_calc != 0 &&
                (hook.hbm_select != 0 || hook.hbm_calc_selects);
    // GameCube controllers as Classic Controllers: the KPAD read's and
    // WPADProbe's hooks alone, with or without the HOME Menu's.
    bool standin_reads = hook.standin && hook.kpad_read != 0 && hook.wpad_probe != 0;
    std::string reads_off;  // which of those two can't go in, and why
    const auto reads_site = [&](const Site& s) { return &s == home_sites[0] || &s == home_sites[1]; };
    const auto home_off = [&](const char* name, const std::string& reason) {
        if (!home) return;
        logf("GameCube adapter: no HOME Menu by the controller (the combo is the way back): %s %s\n", name,
             reason.c_str());
        home = false;
    };
    // WPADGetInfoAsync's hook (or the blocking WPADGetInfo's, its request
    // built in) not going in, a pack's write over it or a branch out of
    // reach: a blocking WPADGetInfo on the stand-in's channel would then
    // sleep for a reply the stand-in never sends (Scarface: The World Is
    // Yours; in a later game, Mario Strikers Charged's after its title,
    // with WPADGetInfoAsync not busy), so that game launches without the
    // stand-in, and without the HOME Menu's (which sets the stand-in's state
    // too; the combo is then the way back; CodeRabbit on #650 and #651). A
    // 2006 KPAD game may not take the stand-in without it either.
    // The GameCube controller choice has no stand-in Wii Remote but the HOME
    // Menu's, so there only that goes: the Classic Controllers keep their
    // reads and fill GameCube ports as before (CodeRabbit on #680).
    const auto info_missing = [&](const std::string& reason) {
        if (hook.info_answers != RTGCWII_INFO_ANSWER) {
            const char* const name =
                hook.info_answers == RTGCWII_INFO_BLOCKING ? "WPADGetInfo" : "WPADGetInfoAsync";
            if (hook.standin_gamecube) {
                home_off(name, reason);
                return;
            }
            if (standin_reads)
                logf("GameCube adapter: %s %s; no stand-in this time (the game would wait forever asking "
                     "the stand-in's Wii Remote for its info)\n",
                     name, reason.c_str());
            home_off(name, reason);
            standin_reads = false;
            // The stand-in's own WPAD hooks stay out with it, its rumble's too.
            wread_site.function = 0;
            format_site.function = 0;
            wmotor_site.function = 0;
            return;
        }
        logf("GameCube adapter: WPADGetInfoAsync %s; the 2006 KPAD game may not take the stand-in\n", reason.c_str());
    };
    // The way back needs both of its hooks: without either it stays off
    // (the one that went in is harmless alone).
    const auto way_back_off = [&](const char* name, const std::string& reason) {
        if (hook.return_to_menu == 0) return;
        logf("GameCube adapter: no way back to RiftWii by the controller: %s %s\n", name, reason.c_str());
        hook.return_to_menu = 0;
    };
    if (hook.return_to_menu == 0) {
        submit_site.function = 0;
        // Kept for the stand-in, which its sleeps start (pad_on_sleep);
        // the way back's part of it does nothing without the way back.
        if (!hook.standin) sleep_site.function = 0;
        suspend_site.function = 0;
    }
    // The console's rumble setting as WPADControlMotor reads it, checked
    // after the packs' patches too: a pack that changed that load would
    // leave the stand-in reading a word the game no longer does (CodeRabbit
    // on #29).
    if (wmotor_site.function != 0 && hook.wpad_motor_load != 0 &&
        *reinterpret_cast<const std::uint32_t*>(hook.wpad_motor_load) != hook.wpad_motor_load_word) {
        logf("GameCube adapter: WPADControlMotor's read of the console's rumble setting was changed (by a pack); no "
             "rumble through the stand-in\n");
        wmotor_site.function = 0;
    }
    // Checked now, after the packs' patches: an instruction a pack
    // replaced with a branch of its own cannot be moved.
    for (Site& s : sites) {
        if (s.function == 0) continue;
        const std::uint32_t first = *reinterpret_cast<const std::uint32_t*>(s.function);
        std::string reason;
        if (!displaceable(first, kScratchRegister, reason)) {
            if (&s == &read_site) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "PADRead's first instruction (0x%08x)", first);
                why = std::string(buf) + " cannot be moved: " + reason + "; a pack or code has hooked it";
                hook.active = false;
                close_pad_handles(hook);  // the plan's USB handles back (CodeRabbit on #609)
                return false;
            }
            if (&s == &motor_site) {
                logf("GameCube adapter: PADControlMotor cannot be hooked (%s); no rumble\n", reason.c_str());
            } else if (is_home_site(s)) {
                home_off(s.name, "cannot be hooked (" + reason + ")");
                if (reads_site(s) && standin_reads) {
                    // Said here: with the HOME Menu already off (a game
                    // without HBMCalc), home_off says nothing, and a tester's
                    // Super Mario Galaxy lost the stand-in with no line on
                    // which hook or what was in its place.
                    char buf[96];
                    std::snprintf(buf, sizeof(buf), "%s's first instruction (0x%08x at 0x%08x)", s.name, first,
                                  s.function);
                    reads_off = std::string(buf) + " cannot be moved: " + reason;
                    standin_reads = false;
                }
            } else if (&s == &unified_site) {
                logf("GameCube adapter: KPADGetUnifiedWpadStatus cannot be hooked (%s); the stand-in's raw status "
                     "isn't given\n",
                     reason.c_str());
            } else if (&s == &suspend_site) {
                logf("GameCube adapter: OSSuspendThread cannot be hooked (%s); the way back leaves only from sleeps\n",
                     reason.c_str());
            } else if (&s == &restart_site) {
                logf("Reset: the game's own Reset restarts it without the adapter or USB controllers: OSRestart "
                     "cannot be hooked (%s)\n", reason.c_str());
            } else if (&s == &probe_site) {
                logf("GameCube adapter: SIProbe cannot be hooked (%s); a game that asks it sees no controller there\n",
                     reason.c_str());
            } else if (&s == &info_site) {
                info_missing("cannot be hooked (" + reason + ")");
            } else if (is_wpad_site(s)) {
                logf("GameCube adapter: %s cannot be hooked (%s); a game that reads WPAD itself may not take the "
                     "stand-in\n",
                     s.name, reason.c_str());
            } else if (&s == &wmotor_site) {
                // Wii Remote rumble Off for this game returns from it at once
                // (gx_rumble_off): the stand-in doesn't rumble either.
                if (first == 0x4E800020u)
                    logf("GameCube adapter: WPADControlMotor returns at once (Wii Remote rumble is off for this "
                         "game); no rumble through the stand-in\n");
                else
                    logf("GameCube adapter: WPADControlMotor cannot be hooked (%s); no rumble through the stand-in\n",
                         reason.c_str());
            } else {
                way_back_off(s.name, "cannot be hooked (" + reason + ")");
            }
            s.function = 0;
            continue;
        }
        const std::uint32_t replay[4] = {first, kNop, kNop, kNop};
        store_words(hook.code_base + s.replay, replay, 4);
        const auto resume = encode_absolute_jump(kScratchRegister, s.function + 4);
        store_words(hook.code_base + s.resume, resume.data(), 4);
    }
    // WPADGetInfo's reach, checked before anything is hooked: out of it, a
    // later game's turns the stand-in off here (info_missing), so the
    // stand-in's hooks are left out below rather than half in.
    if (info_site.function != 0 && !reaches(info_site)) {
        info_missing("is out of a branch's reach");
        info_site.function = 0;
    }
    // A game with a PADRead keeps the adapter without the stand-in's reads.
    if (!reads_off.empty() && hook.read != 0)
        logf("GameCube adapter: %s; no stand-in this time\n", reads_off.c_str());
    if (!home && !standin_reads) {
        for (Site* s : home_sites) s->function = 0;
        unified_site.function = 0;
    } else if (!home) {
        // The stand-in's reads without the HOME Menu: its own two stay out
        // (each would return at once anyway, home_on being 0).
        home_sites[2]->function = 0;
        home_sites[3]->function = 0;
    }
    // A game with no PADRead (GameCube controllers as Classic Controllers):
    // the KPAD read's and WPADProbe's hooks are its only way in (the HOME
    // Menu's own two are optional, as for any game), so one of those that
    // can't go in turns the adapter off here, before anything is hooked.
    // Their reach is checked now too (to the veneers when the blob is in MEM2).
    if (hook.read == 0) {
        bool reachable = standin_reads;
        for (Site* s : home_sites) {
            if (reachable && reads_site(*s) && s->function != 0 && !reaches(*s)) {
                why = std::string(s->name) + " is out of a branch's reach";
                reachable = false;
            }
        }
        if (!reachable) {
            if (why.empty() && !reads_off.empty())
                why = reads_off + "; with no PADRead in this game, it and WPADProbe's are the only way in";
            else if (why.empty())
                why = "the KPAD read's and WPADProbe's hooks, the only way in for a game with no PADRead, can't go in";
            hook.active = false;
            close_pad_handles(hook);  // the plan's USB handles back (CodeRabbit on #609)
            return false;
        }
    }
    // WPADRead's hook goes in only with WPADSetDataFormat's (CodeRabbit on
    // #650): with WPADRead's in, a game that reads WPAD itself is told of the
    // stand-in again until it reads it, and only WPADSetDataFormat's hook
    // answers the format the game then asks for on the stand-in's channel.
    // So where WPADSetDataFormat's can't go in, WPADRead's stays out too,
    // before either is hooked; the KPAD read's hooks don't depend on them,
    // and WPADSetDataFormat's alone still answers a KPAD game's format.
    if (wread_site.function != 0) {
        const bool format_in = format_site.function != 0 && reaches(format_site);
        if (!format_in) {
            logf("GameCube adapter: WPADRead isn't hooked, as WPADSetDataFormat %s; a game that reads WPAD itself may "
                 "not take the stand-in\n",
                 format_site.function == 0 ? "isn't" : "is out of a branch's reach");
            wread_site.function = 0;
        }
    }
    sync_code(hook.code_base, hook.code_bytes);
    // The game's MEM2 set-ups rewritten (checked unchanged above) only now
    // that nothing above can turn the adapter off, and before any branch
    // into MEM2 goes in (CodeRabbit on fork #28). PADRead's reach, the one
    // refusal the loop below has, is checked first.
    if (read_site.function != 0 && !reaches(read_site)) {
        why = "PADRead is out of a branch's reach";
        hook.active = false;
        close_pad_handles(hook);  // the plan's USB handles back (CodeRabbit on #609)
        return false;
    }
    unsigned rewritten = 0;
    for (const riftwii::Mem2CodeSite& site : hook.mem2_code_sites) {
        if (hook.mem2_code_done) break;  // rewritten, and in the ledger, for the runtime
        // Every mapping, rewritten or not, kept as installed while the pad
        // stays after the codes' run (plan_pad_hook keeps them within room).
        ledger.add_mapping(site);
        if (!site.rewrites()) continue;
        store_words(site.at, site.patched, site.words);
        sync_code(site.at, site.words * 4);
        ++rewritten;
    }
    if (rewritten != 0)
        logf("GameCube adapter: the game's %u MEM2 mapping(s) now let code run there too\n", rewritten);
    unsigned veneers = 0;
    bool unified = false, wpad_read_in = false, wpad_format_in = false;
    std::uint32_t restart_branch_to = 0;  // where OSRestart's branch goes: the blob, or its veneer in MEM2
    int site_record[kPadHookSites];       // each site's hook in the ledger, -1: not hooked
    for (int& record : site_record) record = -1;
    for (const Site& s : sites) {
        if (s.function == 0) continue;
        // The GameCube controller choice: where the game's WPADRead was found
        // but its hook didn't go in (WPADRead's site comes first), the
        // Classic Controller's data format is never asked for either, so a
        // game that reads WPAD itself never gets its larger report there
        // (CodeRabbit on fork #27); the Classic Controllers stay the game's
        // own (no WPADSetDataFormat hook: none of them read, below).
        if (&s == &format_site && hook.standin_gamecube && hook.classic.route == ClassicRoute::WpadRead &&
            !wpad_read_in) {
            logf("GameCube adapter: WPADSetDataFormat isn't hooked, as the game's WPADRead isn't; Classic Controllers "
                 "stay the game's own\n");
            continue;
        }
        std::uint32_t target = hook.code_base + s.hook;
        if (hook.veneer != 0) {
            // The blob is in MEM2, out of a branch's reach: the function
            // branches to an absolute jump in low MEM1, which goes there.
            const std::uint32_t at = hook.veneer + veneers * 16;
            ++veneers;
            const auto jump = encode_absolute_jump(kScratchRegister, target);
            store_words(at, jump.data(), 4);
            sync_code(at, 16);
            target = at;
        }
        std::uint32_t branch = 0;
        if (!encode_branch(s.function, target, branch)) {
            why = std::string(s.name) + " is out of a branch's reach";
            if (&s == &read_site) {
                hook.active = false;
                close_pad_handles(hook);  // the plan's USB handles back (CodeRabbit on #609)
                return false;
            }
            if (&s == &submit_site || &s == &sleep_site) way_back_off(s.name, "is out of a branch's reach");
            // Another of the four may already be in: harmless alone, as each
            // returns at once while home_on is 0.
            if (is_home_site(s)) home_off(s.name, "is out of a branch's reach");
            if (reads_site(s)) standin_reads = false;
            if (&s == &unified_site)
                logf("GameCube adapter: KPADGetUnifiedWpadStatus is out of a branch's reach; the stand-in's raw "
                     "status isn't given\n");
            if (&s == &suspend_site)
                logf("GameCube adapter: OSSuspendThread is out of a branch's reach; the way back leaves only from sleeps\n");
            if (&s == &restart_site)
                logf("Reset: the game's own Reset restarts it without the adapter or USB controllers: OSRestart is "
                     "out of a branch's reach\n");
            if (&s == &probe_site)
                logf("GameCube adapter: SIProbe is out of a branch's reach; a game that asks it sees no controller there\n");
            if (&s == &info_site) info_missing("is out of a branch's reach");
            if (is_wpad_site(s))
                logf("GameCube adapter: %s is out of a branch's reach; a game that reads WPAD itself may not take the "
                     "stand-in\n",
                     s.name);
            if (&s == &wmotor_site)
                logf("GameCube adapter: WPADControlMotor is out of a branch's reach; no rumble through the stand-in\n");
            continue;
        }
        // Into the ledger of RiftWii's writes, with the instruction it
        // replaces, before it goes in (the ledger is sized for every site).
        const int recorded = ledger.add_hook(riftwii::CodeOwner::Pad, s.function,
                                             *reinterpret_cast<const std::uint32_t*>(s.function), branch);
        if (recorded < 0) {
            logf("GameCube adapter: %s not hooked: no room to record it\n", s.name);
            if (&s == &read_site) {
                why = "no room to record PADRead's hook";
                hook.active = false;
                close_pad_handles(hook);
                return false;
            }
            continue;
        }
        site_record[&s - sites] = recorded;
        store_words(s.function, &branch, 1);
        sync_code(s.function & ~31u, 32);
        if (&s == &unified_site) unified = true;
        if (&s == &wread_site) wpad_read_in = true;
        if (&s == &format_site) wpad_format_in = true;
        if (&s == &restart_site) restart_branch_to = target;
    }
    // Which hooks are no use without which, as decided above, for the
    // clean-up after the codes' run: one a code puts its own hook over takes
    // these with it (riftwii/codeledger.hpp).
    const auto record_of = [&](const Site& s) { return site_record[&s - sites]; };
    // The KPAD read's and WPADProbe's go in together (the stand-in's reads
    // and the HOME Menu both take the pair; CodeRabbit CLI).
    ledger.require(record_of(*home_sites[0]), record_of(*home_sites[1]));
    ledger.require(record_of(*home_sites[1]), record_of(*home_sites[0]));
    // WPADRead's goes in only with WPADSetDataFormat's (CodeRabbit on #650).
    ledger.require(record_of(wread_site), record_of(format_site));
    // The HOME Menu's four go in together; its own two need the reads'.
    if (home) {
        for (const Site* own : {home_sites[2], home_sites[3]})
            for (const Site* other : home_sites)
                if (own != other) ledger.require(record_of(*own), record_of(*other));
    }
    // Without WPADGetInfoAsync's (where the stand-in has to answer it), the
    // stand-in's reads and the HOME Menu's stay out (info_missing); in the
    // GameCube controller choice only the HOME Menu's own two, the Classic
    // Controllers' reads staying (CodeRabbit on #680).
    if (hook.info_answers != RTGCWII_INFO_ANSWER && hook.standin_gamecube) {
        for (const Site* own : {home_sites[2], home_sites[3]}) ledger.require(record_of(*own), record_of(info_site));
    } else if (hook.info_answers != RTGCWII_INFO_ANSWER) {
        for (const Site* reader : {home_sites[0], home_sites[1], home_sites[2], home_sites[3], &unified_site,
                                   &wread_site, &format_site})
            ledger.require(record_of(*reader), record_of(info_site));
    }
    // WPADControlMotor's hook mirrors the function's read of the console's
    // rumble setting: a code that changes that read takes this hook out on
    // its own, as a pack's change keeps it out above (CodeRabbit on #29).
    ledger.guard(record_of(wmotor_site), hook.wpad_motor_load, hook.wpad_motor_load_word);
    // And it goes in only with the stand-in's reads (the KPAD read's and
    // WPADProbe's): they tell real Wii Remotes from the stand-in's, so
    // without them a real Wii Remote's rumble could go to a GameCube
    // controller. Where the reads need WPADGetInfo's, so does this, through
    // them.
    ledger.require(record_of(wmotor_site), record_of(*home_sites[0]));
    ledger.require(record_of(wmotor_site), record_of(*home_sites[1]));
    // The loop above stored a branch on OSRestart's first word when it hooked
    // it: to the blob, or with the blob in MEM2 to the veneer that jumps
    // there (CodeRabbit CLI: compared with the blob alone, the Reset never
    // went on in MEM2).
    if (hook.restart_os != 0 && restart_site.function != 0 && restart_branch_to != 0) {
        const std::uint32_t word = *reinterpret_cast<const std::uint32_t*>(hook.restart_os);
        std::uint32_t offset = word & 0x03FFFFFCu;
        if (offset & 0x02000000u) offset |= 0xFC000000u;
        hook.restart_hooked = (word >> 26) == 18 && hook.restart_os + offset == restart_branch_to;
    }
    // The way back's words in the context, last: return_to_menu, which
    // turns it on, only once both its hooks are in.
    rt_pad_context* ctx = reinterpret_cast<rt_pad_context*>(hook.code_base + h.context_offset);
    ctx->leave.hold = kLeaveHoldMs * ctx->ticks_per_ms;
    ctx->leave.quiet = kSaveQuietMs * ctx->ticks_per_ms;
    ctx->resident_last_write = hook.resident_last_write;
    ctx->resident_busy = hook.resident_busy;
    ctx->resident_queued = hook.resident_queued;
    ctx->return_to_menu = hook.return_to_menu;
    // The HOME Menu's words, home_on (which turns it on) last; the blob
    // without it has no room for them.
    if (!hook.home_blob) {
        DCFlushRange(ctx, context_bytes(kind));
        logf("GameCube adapter: hooked%s\n", motor_site.function == 0 ? " (PADRead only)" : "");
        if (hook.return_to_menu != 0)
            logf("GameCube adapter: the way back is on: the combo held %u ms (%u time base ticks), %u ms after a save\n",
                 static_cast<unsigned>(kLeaveHoldMs), static_cast<unsigned>(ctx->leave.hold),
                 static_cast<unsigned>(kSaveQuietMs));
        return true;
    }
    ctx->kpad_status_bytes = hook.kpad_status_bytes;
    ctx->kpad_takes_error = hook.kpad_takes_error ? 1u : 0u;
    ctx->pad_read = hook.read;
    ctx->kpad_unified_bytes = unified ? hook.kpad_unified_bytes : 0u;
    ctx->kpad_connect = (home || standin_reads) && !hook.standin_shared ? hook.kpad_connect : 0u;
    ctx->kpad_connect_info = hook.kpad_connect_stride & 0xFFFFu;
    ctx->home.hold = kLeaveHoldMs * ctx->ticks_per_ms;
    ctx->home.press = kHomePressMs * ctx->ticks_per_ms;
    ctx->home.announce = kHomeAnnounceMs * ctx->ticks_per_ms;
    ctx->home.wait = kHomeWaitMs * ctx->ticks_per_ms;
    ctx->home.linger = kHomeLingerMs * ctx->ticks_per_ms;
    // 1/256 of a frame (1/60 s) in whole ticks (3,955 on the console, a
    // shade under the 3,955.08 there are, so the pointer runs 0.002% fast):
    // the HOME Menu's pointer moves by time, a frame's move for each frame's
    // worth of it, however the samples come.
    ctx->home.slice = ctx->ticks_per_ms * 1000u / (60u * 256u);
    ctx->home.channel = RTHOME_NO_CHANNEL;
    // The permanent stand-in needs the KPAD read's and WPADProbe's hooks,
    // in with the HOME Menu's or, without its functions, alone.
    ctx->gcwii = home || standin_reads ? hook.gcwii_base : 0u;
    if (ctx->gcwii != 0 && wpad_read_in && !hook.standin_gamecube) {
        // A game that reads WPAD itself is told of the stand-in again until
        // it reads it (rtgcwii_retell); every other game is told once. (The
        // GameCube controller choice has no Wii stand-in to tell of.)
        auto* state = reinterpret_cast<rtgcwii*>(ctx->gcwii);
        state->slot.retell_ticks = kGcwiiRetellMs * ctx->ticks_per_ms;
        DCFlushRange(state, sizeof(*state));
    }
    if (ctx->gcwii != 0) {
        // The Classic Controllers read only through hooks that went in
        // (classic_route_installed): their format is asked of
        // WPADSetDataFormat's replay, and WPAD is read through WPADRead's.
        // With classic_set_format 0 the pad code leaves them alone (no
        // format asks, no reads of its own, the game's KPAD statuses as they
        // are: pad_classic_on).
        auto* state = reinterpret_cast<rtgcwii*>(ctx->gcwii);
        ClassicRouteChoice installed = classic_route_installed(hook.classic, wpad_format_in, wpad_read_in);
        // A game that also reads WPAD through KPADGetUnifiedWpadStatus
        // (Mario Kart Wii) gets the Classic Controller there too unless that
        // hook hides it: without it the game would get the same presses
        // twice, as a Classic Controller and through RiftWii (CodeRabbit on
        // #670).
        if (installed.route != ClassicRoute::Off && hook.kpad_unified != 0 && !unified) {
            installed.route = ClassicRoute::Off;
            installed.why = "KPADGetUnifiedWpadStatus's hook isn't in, so the game would get them there too";
        }
        if (installed.route == ClassicRoute::Off && hook.classic.route != ClassicRoute::Off)
            logf("GameCube adapter: Classic Controllers stay the game's own: %s\n", installed.why);
        hook.classic = installed;
        if (installed.route == ClassicRoute::Off) {
            state->classic_set_format = 0;
            state->classic_wpad_read = state->classic_kpad = 0;
        }
        DCFlushRange(state, sizeof(*state));
    }
    // Settings > Leaving a game, HOME only: no combo. Where Classic
    // Controllers play, the HOME Menu by the controller stays in all the
    // same, as a Classic Controller's HOME opens the game's HOME Menu through
    // its stand-in, with no combo at all, so GameCube controllers open
    // nothing (CodeRabbit; rthome.h's RTHOME_NO_COMBO, which those builds
    // check before any hold time). In the GameCube controller choice its Wii
    // Remote is hidden only with it (pad_classic_hidden). In the Wii Remote
    // choices, without it, its HOME would be the Wii Remote's own and the
    // game's HOME Menu would take the stand-in's pointer, not the left stick
    // (CodeRabbit on #670; pad_classic_extras). The way back's hooks aren't
    // in then (find_way_back).
    const bool classic_as_remote = (hook.standin_nunchuk || hook.standin_sideways || hook.standin_pointing) &&
                                   ctx->gcwii != 0 && hook.classic.route != ClassicRoute::Off;
    const bool home_for_classic = home && hook.home_combo_off && (hook.standin_gamecube || classic_as_remote);
    ctx->home_on = home && (!hook.home_combo_off || home_for_classic) ? 1u : 0u;
    constexpr std::uint32_t kHomeNoCombo = 0xFFFFFFFFu;  // RTHOME_NO_COMBO
    if (home_for_classic) ctx->home.hold = kHomeNoCombo;
    // The 2007 C++ HOME Menu: HBMCalc's own answer is the button.
    ctx->home_calc_selects = home && hook.hbm_calc_selects ? 1u : 0u;
    DCFlushRange(ctx, context_bytes(kind));
    logf("GameCube adapter: hooked%s\n", motor_site.function == 0 ? " (PADRead only)" : "");
    if (ctx->gcwii != 0 && hook.standin_gamecube) {
        const auto* state = reinterpret_cast<const rtgcwii*>(ctx->gcwii);
        // classic_set_format is set only with a way to read them (WPADRead's
        // replay or the KPAD read: classic_route), so one that plays is
        // always read by one of the two.
        if (state->classic_set_format == 0) {
            logf("GameCube adapter: Classic Controllers don't play as GameCube controllers in this game: they stay "
                 "the game's own (an earlier line says why)\n");
        } else {
            logf("GameCube adapter: Classic Controllers are GameCube controllers in this game (each plays in the "
                 "first free port, kept for the session, where no GameCube controller is; %s, %s; state at "
                 "0x%08x)\n",
                 ctx->home_on
                     ? "the game doesn't see their Wii Remotes, and a Classic Controller's HOME opens the HOME Menu"
                     : "the game sees their Wii Remotes with nothing attached, whose own HOME opens the HOME Menu",
                 state->classic_wpad_read != 0 ? "read through WPADRead" : "read through the KPAD read", ctx->gcwii);
        }
    } else if (ctx->gcwii != 0) {
        logf("GameCube adapter: GameCube controllers are %s in this game (%s; state at 0x%08x)%s\n",
             hook.standin_nunchuk    ? "Wii Remotes + Nunchuks"
             : hook.standin_sideways ? "sideways Wii Remotes"
             : hook.standin_pointing ? "pointing Wii Remotes"
                                     : "Classic Controllers",
             hook.standin_shared ? "RiftPlay: the first one plays as this console's first Wii Remote, whatever its "
                                   "port, and the game hears of it from RiftPlay alone"
                                 : "port 1 plays as Wii Remote 1 and so on",
             ctx->gcwii, ctx->kpad_connect != 0 ? "; the game's connect callback hears of each" : "");
    } else if (hook.standin && hook.gcwii_base != 0) {
        logf(hook.standin_gamecube
                 ? "GameCube adapter: Classic Controllers don't play as GameCube controllers here: the KPAD read's or "
                   "WPADProbe's hook didn't go in\n"
                 : "GameCube adapter: GameCube controllers don't stand in for Wii controllers here: the KPAD read's or "
                   "WPADProbe's hook didn't go in\n");
    }
    // What the combo does as the context has it (ctx->home_on), not which
    // hooks went in: the KPAD read and WPADProbe also go in for Classic
    // Controllers alone, with the HOME Menu off (CodeRabbit on #609).
    if (home_for_classic) {
        logf("GameCube adapter: the HOME Menu by the controller is on for Classic Controllers' HOME only (Settings > "
             "Leaving a game is HOME only: no combo)\n");
    } else if (ctx->home_on) {
        logf("GameCube adapter: the HOME Menu by the controller is on: the combo held %u ms opens the game's own "
             "HOME Menu (a Classic Controller on a free channel, HOME held %u ms)%s\n",
             static_cast<unsigned>(kLeaveHoldMs), static_cast<unsigned>(kHomePressMs),
             hook.return_to_menu != 0 ? "; in a game that never reads it, the combo is the way back" : "");
    } else if (hook.return_to_menu != 0) {
        logf("GameCube adapter: the way back is on: the combo held %u ms (%u time base ticks), %u ms after a save\n",
             static_cast<unsigned>(kLeaveHoldMs), static_cast<unsigned>(ctx->leave.hold),
             static_cast<unsigned>(kSaveQuietMs));
    }
    return true;
}

bool enable_pad_reset(PadHook& hook, std::uint32_t os_return_to_menu) {
    if (!hook.active || !hook.restart_hooked || hook.restart_block == 0 || os_return_to_menu == 0) return false;
    auto* block = reinterpret_cast<rtrestart_block*>(hook.restart_block);
    block->state.return_to_menu = os_return_to_menu;
    DCFlushRange(block, sizeof(block->state));
    return true;
}

}  // namespace riftwii::wii

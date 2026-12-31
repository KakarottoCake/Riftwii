// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "homescan.hpp"

#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <utility>

#include "log.hpp"
#include "mem1tail.h"
#include "sdwritecheck.hpp"
#include "memlimits.hpp"
#include "movedchannels.hpp"
#include "netpacks.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "sharednandfind.hpp"
#include "wadfolder.hpp"

namespace riftwii::wii {
namespace {

mutex_t g_lock = LWP_MUTEX_NULL;
lwp_t g_thread = LWP_THREAD_NULL;
constexpr unsigned char kStackFill = 0xa5;

// Written by the scan thread, read by the menu's, under g_lock.
std::string g_status;
DriveScanPart g_sd, g_usb;
bool g_sdReady = false, g_usbReady = false;  // done and not taken yet
bool g_done = true;
bool g_prioritizePlay = false;
bool g_usbWanted = false;  // PrioritizeDriveScanForPlay
// Only the menu thread requests and starts scans. Readers on other threads
// use g_done under the lock, which is false while a request waits too.
bool g_pending = false;
// The look asked for: written by RequestDriveScan while no worker runs,
// then the worker's.
DriveScanRequest g_request;
bool (*g_wait)() = nullptr;  // SetDriveScanWait
// Only the scan uses it: this start's clean-up below has been tried.
bool g_copiesCleaned = false;

struct Lock {
    Lock() { LWP_MutexLock(g_lock); }
    ~Lock() { LWP_MutexUnlock(g_lock); }
};

void SetStatus(const char* line) {
    Lock lock;
    g_status = line;
}

bool DeferLibraryListing() {
    Lock lock;
    return g_prioritizePlay;
}

bool LeaveUsbSearch() {
    Lock lock;
    return g_prioritizePlay && !g_usbWanted;
}

// The SD card's listing is only left when Home has all of it already.
bool LeaveSdListing() { return g_request.stoppable && DeferLibraryListing(); }

ChannelLook LookAtChannels(bool (*stop)(), DriveScanPart& part) {
    ChannelLook look;
    look.unread = &part.place_unread;
    look.known = g_request.channels_known ? &g_request.channels : nullptr;
    look.stop = stop;
    return look;
}

#ifdef RIFTWII_TEST_BUILD
void SlowLibraryForTest() {
    struct stat marker {};
    if (::stat("sd:/riftwii/test_slow_usb_scan", &marker) != 0) return;
    // Reproduce a long but interruptible listing in Dolphin without USB passthrough.
    logf("Home: simulating a slow USB library scan for this test.\n");
    for (int tick = 0; tick < 160 && !DeferLibraryListing(); ++tick) usleep(50000);
}
#endif

// The packs and code builds on the drives as they are mounted now (Home's
// Mods view and the tiles' mod badges). `earlier`: the catalog read for the
// SD card's part of this look, so the USB drive's part does not read and
// parse the card's packs a second time.
PackIndex ReadPackIndex(PackageCatalog& catalog, const PackageCatalog* earlier = nullptr) {
    PackIndex packs;
    catalog = ReadPackageCatalog(&packs, earlier);
    logf("Home: %u pack(s) indexed\n", static_cast<unsigned>(packs.size()));
    return packs;
}

// Games copied to the Wii from the SD card for the last session go again,
// so they take no room on the Wii past the game they were for. Checking the
// card's copies first takes seconds (2.3 s for a Nintendo 64 game), which
// held up the menu while main() did it. Once a start: what could not be
// removed waits for the next one.
//
// It comes before the Wii's channels are listed, since a game whose copies
// are still there looks installed on the Wii: its banner would be read from
// files that are about to go. Every launch waits for the scan, so no game
// is copied to the Wii, and no IOS reloaded, while this runs; the hold makes
// the power button and the other ways out wait too. When one of them came
// first, the copies stay for the next start.
void RemoveLastSessionsCopies() {
    if (g_copiesCleaned) return;
    g_copiesCleaned = true;
    const CardWriteHold hold;
    if (CardWritesClosed()) return;
    UnstageMovedChannels();
}

// The channels on the Wii, in the emulated NAND on the card that WADs go
// into, and the card's WADs.
void ListCardChannels(DriveScanPart& part) {
    const ChannelLook look = LookAtChannels(LeaveSdListing, part);
    std::string channelStatus;
    if (!list_nand_channels(part.channels, channelStatus, true, look)) {
        logf("Wii channels: %s They are looked for again at the next start.\n", channelStatus.c_str());
        part.place_unread = true;
    }
    if (look.stopped()) return;
    // The emulated NAND: USB Loader GX's channel folder when it is on the
    // card, else sd:/nands/01 (one on the USB drive can't be played from,
    // and Install WAD files and the wiiware folders put their games in
    // sd:/nands/01 then).
    const SharedNandLookup emu = look_up_channel_nand();
    const std::string emu_folder = wad_nand_folder(emu);
    if (!emu_folder.empty()) {
        list_emu_channels(emu_folder, part.channels, channelStatus, true, look);
    } else {
        logf("Wii channels: the emulated NAND's channels were left out because %s couldn't be read (%s).\n",
             emu.from.c_str(), emu.error.c_str());
        part.place_unread = true;
    }
    if (look.stopped()) return;
    part.unreadable_wads = list_wad_channels(false, part.channels, look, &part.hidden_channels);
    // The emulated NAND's copies and the WADs have taken their places by now.
    // Home must not get the rest: its tiles go by a channel's place in the
    // list, and are only made again when what they show has changed.
    part.channels.erase(std::remove_if(part.channels.begin(), part.channels.end(),
                                       [](const NandChannel& channel) { return channel.deleted; }),
                        part.channels.end());
}

void ReadSdCard(DriveScanPart& part) {
    SetStatus("Reading the SD card...");
    part.look = g_request.look;
    part.packs_read = !g_request.resume;
    // The packs before the games: a look that is left still has them, and a
    // game's page needs them.
    if (part.packs_read) {
        RemoveLastSessionsCopies();
        part.packs = ReadPackIndex(part.package_catalog);
        mem::CheckHeap("after the pack index");
    }
    if (part.look != DriveLook::Everything) {
        part.catalog = std::move(g_request.saved_sd);
        part.ok = open_saved_sd_games(part.catalog, part.error);
        part.extras_listed = false;
        return;
    }
    part.ok = scan_sd_games(part.catalog, part.error, LeaveSdListing);
    mem::CheckHeap("after the SD scan");
    if (!LeaveSdListing()) ListCardChannels(part);
    part.library_deferred = LeaveSdListing();
    if (part.library_deferred) {
        part.catalog = ImageCatalog{};
        part.channels.clear();
        part.hidden_channels.clear();
        logf("Home: the check of the SD card was left, as something was opened; it goes on later.\n");
    }
}

// The scan's last part when the saved list is kept: `card_packs` is null
// for a look with no SD part. Never deferred, as it lists no games.
void ReadUsbForSavedList(DriveScanPart& part, const PackageCatalog* card_packs) {
    part.look = g_request.look;
    part.catalog = std::move(g_request.saved_usb);
    part.catalog.device = ImageDevice::Usb;
    if (part.look == DriveLook::SavedList) {
        logf("Home: the USB drive is left alone until something needs it (Settings: Look for games at start is off)\n");
        check_saved_usb_cios(part.catalog);
        part.ok = true;
    } else {
        SetStatus("Reading the USB drive... (a big drive takes a moment)");
        part.ok = open_saved_usb_games(part.catalog, part.error);
    }
    if (!(part.look == DriveLook::SavedList && g_request.usb_waits)) {
        part.network_note = RefreshNetworkPacks([](const char* line) { SetStatus(line); },
                                                card_packs ? &card_packs->network_xmls : nullptr);
        if (!part.network_note.empty()) logf("%s\n", part.network_note.c_str());
    }
    part.extras_listed = false;
    mem::CheckHeap("after the USB drive was opened");
    part.packs = ReadPackIndex(part.package_catalog, card_packs);
    mem::CheckHeap("after the pack index");
}

// `card_packs` is null for a look that goes on with one that was left.
void ReadUsbDrive(DriveScanPart& part, const PackageCatalog* card_packs) {
    const bool drive_open = g_request.resume && g_request.usb_open;
    if (g_request.refresh == FileRefresh::Card) {
        // Keep the published USB games. Packs and channels can still have
        // files on both drives, so finish the rest of the scan as usual.
        part.keep_usb_catalog = true;
        part.ok = true;
    } else {
        SetStatus("Reading the USB drive... (a big drive takes a moment)");
#ifdef RIFTWII_TEST_BUILD
        SlowLibraryForTest();
#endif
        UsbScanMode mode = drive_open ? UsbScanMode::KeepOpen : UsbScanMode::Detect;
        if (g_request.refresh == FileRefresh::CardAndUsb) mode = UsbScanMode::RefreshMounted;
        SetUsbSearchStop(g_request.no_usb_expected ? LeaveUsbSearch : nullptr);
        part.ok = scan_usb_games(part.catalog, part.error, DeferLibraryListing, mode, &part.keep_usb_catalog);
        SetUsbSearchStop(nullptr);
        part.usb_search_left = !part.keep_usb_catalog && mode == UsbScanMode::Detect && usb_search_stopped();
    }
    // Gone on with: read before, unless the drive has only been found now.
    part.packs_read = !g_request.resume || (!drive_open && part.ok);
    if (part.packs_read) {
        // A custom pack folder may be on USB, including XMLs naming a network
        // server. Mount the drive before reading those server settings. The
        // card's folders were read whole for its part a moment ago: only their
        // XMLs that named a server are read again.
        part.network_note = RefreshNetworkPacks([](const char* line) { SetStatus(line); },
                                                card_packs ? &card_packs->network_xmls : nullptr);
        if (!part.network_note.empty()) logf("%s\n", part.network_note.c_str());
    }
    if (!DeferLibraryListing())
        part.unreadable_wads =
            list_wad_channels(true, part.channels, LookAtChannels(DeferLibraryListing, part), &part.hidden_channels);
    // Both drives are now available, including ROM folders on the other
    // drive from the emulator. Publish this only with the final scan part.
    if (!DeferLibraryListing()) ScanEmulators(part.emulators, DeferLibraryListing);
    part.place_unread = part.place_unread || part.emulators.unread;
    mem::CheckHeap("after the USB scan");
    part.library_deferred = DeferLibraryListing();
    if (part.library_deferred) {
        part.catalog = ImageCatalog{};
        part.channels.clear();
        part.hidden_channels.clear();
        part.emulators = EmulatorCatalog{};
        logf("Home: the remaining library scan was deferred, as something was opened.\n");
    }
    // After the USB scan: packs on the drive count too.
    if (part.packs_read) {
        part.packs = ReadPackIndex(part.package_catalog, card_packs);
        mem::CheckHeap("after the pack index");
    }
}

// The SD card's part, handed over as soon as it is done. Its pack catalog
// comes back for the USB drive's part.
PackageCatalog ReadSdPart() {
    // The probe finishes before the scan can reload IOS.
    // The menu waits for the scan before unmounting.
    if (!g_request.resume) {
        struct stat st;
        ProbeSdWrite(::stat("sd:/", &st) == 0);
    }
    DriveScanPart sd;
    ReadSdCard(sd);
    // The card's pack catalog stays here until the USB drive's part, which
    // lists every pack again and takes the card's from it instead of
    // reading and parsing them twice at every start. Home needs only the
    // index (sd.packs) meanwhile: its early game page does not load or
    // change choices until the complete pack catalog is ready.
    PackageCatalog card_packs = std::move(sd.package_catalog);
    sd.package_catalog = PackageCatalog{};
    Lock lock;
    g_sd = std::move(sd);
    g_sdReady = true;
    return card_packs;
}

void* ScanMain(void* stack) {
    const bool has_sd_part = g_request.look != DriveLook::OpenUsb;
    PackageCatalog card_packs;
    if (has_sd_part) card_packs = ReadSdPart();
    DriveScanPart usb;
    if (g_request.look == DriveLook::Everything) ReadUsbDrive(usb, g_request.resume ? nullptr : &card_packs);
    else ReadUsbForSavedList(usb, has_sd_part ? &card_packs : nullptr);
    // Its texts (up to 2 MiB) go before the part is handed over, and so does
    // Home's list of channels.
    card_packs = PackageCatalog{};
    std::vector<NandChannel>().swap(g_request.channels);
    if (stack) {
        // PowerPC stacks grow down. Check before publishing completion:
        // Home may not join the worker until the player leaves the menu.
        constexpr unsigned capacity = sizeof(riftwii_home_scan_stack);
        const volatile unsigned char* bytes = riftwii_home_scan_stack;
        unsigned untouched = 0;
        while (untouched < capacity && bytes[untouched] == kStackFill) ++untouched;
        logf("Home scan: its thread used %u KiB of its %u KiB stack\n",
             (capacity - untouched + 1023) / 1024, capacity / 1024);
    }
    {
        Lock lock;
        g_usb = std::move(usb);
        g_usbReady = true;
        g_done = true;
    }
    return nullptr;
}

}  // namespace

void RequestDriveScan(DriveScanRequest request) {
    WaitDriveScan();
    g_request = std::move(request);
    if (g_lock == LWP_MUTEX_NULL) LWP_MutexInit(&g_lock, false);
    {
        Lock lock;
        g_sdReady = false;
        g_usbReady = false;
        g_done = false;
        g_prioritizePlay = false;
        g_usbWanted = false;
        g_status = g_request.look == DriveLook::OpenUsb ? "Reading the USB drive... (a big drive takes a moment)"
                                                        : "Reading the SD card...";
    }
    g_pending = true;
    if (NetBackgroundBusy())
        logf("Home: waiting for a background download to finish before reading the drives again\n");
}

void PrioritizeDriveScanForPlay(bool usb_wanted) {
    if (g_lock == LWP_MUTEX_NULL) return;
    Lock lock;
    if (g_done || g_request.look != DriveLook::Everything) return;
    g_prioritizePlay = true;
    g_usbWanted = g_usbWanted || usb_wanted;
}

void SetDriveScanWait(bool (*ready)()) { g_wait = ready; }

void StartDriveScan() {
    if (!g_pending || NetBackgroundBusy()) return;
    if (g_wait && !g_wait()) return;
    // An emulator cover job may read either drive. Join only once it has
    // finished, before the scan can reset the volumes; Home keeps running.
    NetWaitForBackground();
    g_pending = false;
    if (g_request.refresh == FileRefresh::Card)
        logf("Home: refreshing files after FTP and keeping the USB game list.\n");
    else if (g_request.refresh == FileRefresh::CardAndUsb)
        logf("Home: refreshing files after FTP on the mounted drives.\n");
    else if (g_request.look == DriveLook::Everything && g_request.stoppable)
        logf("Home: %s the library against the SD card, then the USB drive, while the menu runs\n",
             g_request.resume ? "going on checking" : "checking");
    else if (g_request.look == DriveLook::Everything)
        logf("Home: looking for games on the SD card, then the USB drive, while the menu runs\n");
    else if (g_request.look == DriveLook::OpenUsb)
        logf("Home: opening the USB drive while the menu runs\n");
    else
        logf("Home: keeping the library of the last look; reading only the packs while the menu runs\n");
    // Below the GUI thread (70) and the menu's, as the cover loader is: the
    // scan mostly waits on the drives, and the menu answers meanwhile.
    auto* stack = riftwii_home_scan_stack;
    std::memset(stack, kStackFill, sizeof(riftwii_home_scan_stack));
    if (LWP_CreateThread(&g_thread, ScanMain, stack, stack, sizeof(riftwii_home_scan_stack), 40) < 0) {
        g_thread = LWP_THREAD_NULL;
        logf("Home: no thread for the scan; the drives are read before the menu answers\n");
        ScanMain(nullptr);
    }
}

std::string DriveScanStatus() {
    if (g_lock == LWP_MUTEX_NULL) return "";
    Lock lock;
    return g_status;
}

static bool TakeScan(DriveScanPart& part, bool& ready, DriveScanPart& out) {
    if (g_lock == LWP_MUTEX_NULL) return false;
    Lock lock;
    if (!ready) return false;
    out = std::move(part);
    part = DriveScanPart{};
    ready = false;
    return true;
}

bool TakeSdScan(DriveScanPart& out) { return TakeScan(g_sd, g_sdReady, out); }

bool TakeUsbScan(DriveScanPart& out) { return TakeScan(g_usb, g_usbReady, out); }

bool DriveScanDone() {
    if (g_lock == LWP_MUTEX_NULL) return true;
    Lock lock;
    return g_done;
}

bool DriveScanFinished() {
    return g_lock != LWP_MUTEX_NULL && DriveScanDone();
}

void WaitDriveScan() {
    // Settings or a menu exit may take over before Home starts the worker.
    // A pending request must finish too, before the caller uses the drives.
    while (g_pending) {
        StartDriveScan();
        if (g_pending) usleep(50000);
    }
    if (g_thread == LWP_THREAD_NULL) return;
    LWP_JoinThread(g_thread, nullptr);
    g_thread = LWP_THREAD_NULL;
}

}  // namespace riftwii::wii

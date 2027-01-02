// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "homescan.hpp"
#include "memlimits.hpp"
#include "movedchannels.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "sharednandfind.hpp"
#include "usbscanlimit.hpp"

#include <ogc/lwp.h>
#include <ogc/mutex.h>

#include <functional>
#include <iostream>

namespace {

int failures = 0;
bool network_busy = false;
int busy_polls_left = 0;
int network_joins = 0;
int worker_starts = 0;
int worker_joins = 0;
int sd_reads = 0;
int usb_reads = 0;
int reused_catalogs = 0;
int mounted_reads = 0;
// Counts calls into ProbeSdWrite, not actual probe I/O runs: the real helper
// guard prevents repeat I/O, but this mock still counts every scan call.
int probe_entries_into_probe = 0;
// The pack catalogs asked for: one for the SD card's part (no earlier
// one), then one for the USB drive's part, given the card's.
int pack_catalogs_read = 0;
int pack_catalogs_given_earlier = 0;
bool earlier_catalog_was_the_cards = true;
bool fail_worker = false;
bool worker_finished = false;
bool play_during_usb_scan = false;
bool adapter_looked = false;  // the menu's wait (SetDriveScanWait)
int usb_limit_depth = 0;
std::uint64_t listing_milliseconds = 0;
// A start that keeps the saved list: no folder is read, and the USB drive
// is opened only by the looks that say so.
int saved_sd_opens = 0;
int saved_usb_opens = 0;
int saved_usb_cios = 0;
bool saved_usb_fails = false;
bool saved_look = false;     // this look keeps the list
bool expect_no_card = false;  // it has no SD part, so no card packs either
int network_refreshes = 0;
int wads_listed = 0;
int emulators_listed = 0;
// The clean-up of the last session's copies, and the hold it runs under.
int cleanups = 0;
int channel_lists = 0;
int write_holds = 0;
// The menu is on its way out (the power button) before the clean-up.
bool leaving = false;
void* (*worker_entry)(void*) = nullptr;
void* worker_argument = nullptr;

#define EXPECT(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

void FinishWorker() {
    EXPECT(worker_entry != nullptr);
    if (!worker_entry || worker_finished) return;
    worker_entry(worker_argument);
    worker_finished = true;
}

}  // namespace

s32 LWP_MutexInit(mutex_t* mutex, bool) {
    *mutex = 1;
    return 0;
}

s32 LWP_MutexLock(mutex_t) { return 0; }
s32 LWP_MutexUnlock(mutex_t) { return 0; }

s32 LWP_CreateThread(lwp_t* thread, void* (*entry)(void*), void* argument,
                     void*, u32, u8) {
    ++worker_starts;
    EXPECT(!network_busy);
    EXPECT(network_joins == worker_starts);
    if (fail_worker) return -1;
    *thread = 1;
    worker_entry = entry;
    worker_argument = argument;
    worker_finished = false;
    return 0;
}

s32 LWP_JoinThread(lwp_t, void**) {
    ++worker_joins;
    FinishWorker();
    worker_entry = nullptr;
    return 0;
}

namespace riftwii::wii {

// Home must leave the request adapter inactive outside mounting. The real
// adapter's timing and pass-through behavior are tested in usbscanlimit_tests.
UsbScanLimit::UsbScanLimit(std::uint32_t) {
    ++usb_limit_depth;
}
UsbScanLimit::~UsbScanLimit() { --usb_limit_depth; }
bool UsbScanLimit::expired() const { return listing_milliseconds >= 30000; }

bool NetBackgroundBusy() {
    if (busy_polls_left > 0) {
        --busy_polls_left;
        network_busy = busy_polls_left > 0;
    }
    return network_busy;
}

void NetWaitForBackground() {
    // A blocking network join here would reproduce the frozen Home.
    EXPECT(!network_busy);
    ++network_joins;
}

void logf(const char*, ...) {}

void ProbeSdWrite(bool) {
    EXPECT(!network_busy);
    EXPECT(!DriveScanDone());
    ++probe_entries_into_probe;
}

// What the listings are asked to go by, and where a look is stopped.
void (*during_sd_games)() = nullptr;
void (*during_usb_search)() = nullptr;
bool usb_keep_open = false;
bool ftp_using_usb = false;
bool usb_drive_there = true;
bool (*usb_search_stop)() = nullptr;
bool usb_search_was_stopped = false;
std::size_t known_channels_seen = 0;
bool channels_were_known = false;
int emu_lists = 0, card_wad_lists = 0;
bool wii_titles_fail = false, emulator_folder_fails = false;

void SetUsbSearchStop(bool (*stop)()) { usb_search_stop = stop; }
bool usb_search_stopped() { return usb_search_was_stopped; }

bool scan_sd_games(ImageCatalog& out, std::string&, bool (*stop)()) {
    EXPECT(!network_busy);
    EXPECT(!DriveScanDone());
    ++sd_reads;
    EXPECT(stop && !stop());
    if (during_sd_games) during_sd_games();
    out.games.resize(1);
    out.status = "new SD result";
    return true;
}

bool scan_usb_games(ImageCatalog& out, std::string& error, bool (*defer_listing)(), UsbScanMode mode,
                    bool* keep_catalog) {
    EXPECT(!DriveScanDone());
    if (ftp_using_usb && keep_catalog) {
        *keep_catalog = true;
        ++reused_catalogs;
        return true;
    }
    ++usb_reads;
    usb_keep_open = mode != UsbScanMode::Detect;
    if (mode == UsbScanMode::RefreshMounted) ++mounted_reads;
    usb_search_was_stopped = false;
    if (during_usb_search) during_usb_search();
    if (!usb_drive_there) {
        usb_search_was_stopped = usb_search_stop && usb_search_stop();
        error = "no drive";
        return false;
    }
    if (defer_listing()) return true;
    if (play_during_usb_scan) {
        DriveScanPart card;
        EXPECT(TakeSdScan(card));
        EXPECT(card.catalog.status == "new SD result");
        EXPECT(!TakeUsbScan(card));
        PrioritizeDriveScanForPlay();
        EXPECT(defer_listing());
    }
    // Model ensure_usb's readiness scope ending before listing starts.
    {
        UsbScanLimit readiness(10000);
        EXPECT(usb_limit_depth == 1);
    }
    EXPECT(usb_limit_depth == 0);
    out.status = "new USB result";
    return true;
}

bool open_saved_sd_games(ImageCatalog& catalog, std::string&) {
    EXPECT(!DriveScanDone());
    EXPECT(saved_look && !expect_no_card);
    ++saved_sd_opens;
    catalog.status = "saved SD games";
    return true;
}

bool open_saved_usb_games(ImageCatalog& catalog, std::string& error) {
    EXPECT(!DriveScanDone());
    EXPECT(saved_look);
    ++saved_usb_opens;
    catalog.status = "saved USB games";
    if (saved_usb_fails) error = "no drive";
    return !saved_usb_fails;
}

void check_saved_usb_cios(ImageCatalog&) { ++saved_usb_cios; }

CardWriteHold::CardWriteHold() { ++write_holds; }
CardWriteHold::~CardWriteHold() { --write_holds; }
bool CardWritesClosed() {
    // Asked under the hold: asked before it, an exit could come in between.
    EXPECT(write_holds == 1);
    return leaving;
}

void UnstageMovedChannels() {
    EXPECT(!network_busy);
    // On the scan, where a launch waits for it, and with exits held back.
    EXPECT(!DriveScanDone());
    EXPECT(write_holds == 1);
    EXPECT(!leaving);
    // Before the first channel list, which would take the copies for games
    // installed on the Wii.
    EXPECT(channel_lists == 0);
    ++cleanups;
}

bool wii_has_deleted_channel = false;
bool list_nand_channels(std::vector<NandChannel>& out, std::string&, bool, const ChannelLook& look) {
    channels_were_known = look.known != nullptr;
    known_channels_seen = look.known ? look.known->size() : 0;
    out.resize(1);
    EXPECT(cleanups == (leaving ? 0 : 1));
    EXPECT(write_holds == 0);
    ++channel_lists;
    if (wii_has_deleted_channel) {
        NandChannel gone;
        gone.code = "AAAA";
        gone.deleted = true;
        out.insert(out.begin(), gone);
    }
    return !wii_titles_fail;
}
bool list_emu_channels(const std::string&, std::vector<NandChannel>&, std::string&, bool, const ChannelLook&) {
    ++emu_lists;
    return true;
}
SharedNandLookup look_up_channel_nand() { return {}; }
PackageCatalog ReadPackageCatalog(PackIndex*, const PackageCatalog* earlier) {
    EXPECT(usb_limit_depth == 0);
    ++pack_catalogs_read;
    PackageCatalog catalog;
    catalog.ready = true;
    if (earlier) {
        // The USB drive's part: the card's catalog, read just before.
        ++pack_catalogs_given_earlier;
        earlier_catalog_was_the_cards = earlier_catalog_was_the_cards && earlier->ready &&
                                        earlier->files.size() == 1 && earlier->files[0].file == "card.xml";
        catalog.files.push_back({"card.xml", "sd:/riivolution/card.xml", "", false});
        catalog.files.push_back({"drive.xml @ USB", "usb:/riivolution/drive.xml", "", false});
    } else {
        catalog.files.push_back({"card.xml", "sd:/riivolution/card.xml", "", false});
    }
    return catalog;
}
void ScanEmulators(EmulatorCatalog& out, bool (*stop)()) {
    out.unread = emulator_folder_fails;
    EXPECT(!saved_look && stop && !stop());
    EXPECT(usb_limit_depth == 0);
    ++emulators_listed;
}
unsigned list_wad_channels(bool usb, std::vector<NandChannel>&, const ChannelLook& look, std::vector<NandChannel>* hidden) {
    EXPECT(hidden != nullptr);
    EXPECT(!saved_look && !look.stopped());
    if (!usb) ++card_wad_lists;
    if (usb) {
        EXPECT(usb_limit_depth == 0);
        // A legitimate listing can take longer than the removed 30 s cap.
        listing_milliseconds += 45000;
        ++wads_listed;
    }
    return 0;
}
std::string wad_nand_folder(const SharedNandLookup&) { return "sd:/nands/01"; }

std::string RefreshNetworkPacks(const std::function<void(const char*)>&,
                                const std::vector<NetworkXmlFolder>* known) {
    // The SD part is published while the USB part is still being read.
    EXPECT(!DriveScanDone());
    EXPECT(!DriveScanFinished());
    // The card's pack folders, read whole for its part, are not read again.
    EXPECT((known == nullptr) == expect_no_card);
    ++network_refreshes;
    if (saved_look) return {};
    if (!usb_drive_there) return {};
    // A server's XML may live in the custom USB pack folder. The drive
    // must already be mounted when its network settings are read.
    EXPECT(usb_reads + reused_catalogs >= sd_reads);
    return {};
}

namespace mem {
bool CheckHeap(const char*) { return true; }
}  // namespace mem

}  // namespace riftwii::wii

int main(int argc, char** argv) {
    using namespace riftwii::wii;
    DriveScanPart part;
    if (argc > 1 && std::string(argv[1]) == "leaving") {
        // The power button came first: no clean-up starts during the exit's
        // fade, the copies stay for the next start, and the scan still ends.
        leaving = true;
        RequestDriveScan();
        WaitDriveScan();
        EXPECT(DriveScanFinished());
        EXPECT(channel_lists == 1);
        EXPECT(cleanups == 0);
        EXPECT(write_holds == 0);
        return failures == 0 ? 0 : 1;
    }
    EXPECT(DriveScanDone());
    EXPECT(!DriveScanFinished());
    EXPECT(!TakeSdScan(part));
    EXPECT(!TakeUsbScan(part));

    network_busy = true;
    RequestDriveScan();
    EXPECT(!DriveScanDone());
    EXPECT(!DriveScanFinished());
    for (int frame = 0; frame < 3; ++frame) {
        StartDriveScan();
        EXPECT(!TakeSdScan(part));
        EXPECT(!TakeUsbScan(part));
    }
    EXPECT(network_joins == 0);
    EXPECT(worker_starts == 0);
    EXPECT(sd_reads == 0);
    EXPECT(probe_entries_into_probe == 0);
    EXPECT(cleanups == 0);

    network_busy = false;
    StartDriveScan();
    StartDriveScan();
    EXPECT(worker_starts == 1);
    EXPECT(network_joins == 1);
    EXPECT(!DriveScanDone());
    FinishWorker();
    EXPECT(DriveScanDone());
    EXPECT(DriveScanFinished());
    EXPECT(cleanups == 1);
    EXPECT(TakeSdScan(part));
    EXPECT(part.catalog.status == "new SD result");
    // The card's pack catalog stays with the scan for the USB drive's part
    // (its packs are read once a look): Home is handed one that is not
    // ready, and the whole catalog with the drive's part.
    EXPECT(!part.package_catalog.ready);
    EXPECT(part.package_catalog.files.empty());
    EXPECT(!TakeSdScan(part));
    EXPECT(TakeUsbScan(part));
    EXPECT(part.catalog.status == "new USB result");
    EXPECT(part.package_catalog.ready);
    EXPECT(part.package_catalog.files.size() == 2);
    EXPECT(pack_catalogs_read == 2);
    EXPECT(pack_catalogs_given_earlier == 1);
    EXPECT(earlier_catalog_was_the_cards);
    EXPECT(!TakeUsbScan(part));
    WaitDriveScan();
    EXPECT(worker_joins == 1);

    RequestDriveScan();
    StartDriveScan();
    FinishWorker();
    // Leave both results untaken, as when Settings is open. A new request
    // must hide them immediately, even while the next network job finishes.
    network_busy = true;
    RequestDriveScan();
    EXPECT(worker_joins == 2);
    EXPECT(!DriveScanDone());
    EXPECT(!DriveScanFinished());
    EXPECT(!TakeSdScan(part));
    EXPECT(!TakeUsbScan(part));
    EXPECT(worker_starts == 2);

    // Leaving Home can wait before its loop ever starts the worker.
    busy_polls_left = 2;
    WaitDriveScan();
    EXPECT(worker_starts == 3);
    EXPECT(worker_joins == 3);
    EXPECT(DriveScanDone());
    EXPECT(TakeSdScan(part));
    EXPECT(TakeUsbScan(part));

    // Preserve the existing synchronous fallback when no worker can be made.
    fail_worker = true;
    RequestDriveScan();
    StartDriveScan();
    EXPECT(DriveScanDone());
    EXPECT(TakeSdScan(part));
    EXPECT(TakeUsbScan(part));
    WaitDriveScan();
    EXPECT(worker_starts == 4);
    EXPECT(worker_joins == 3);
    EXPECT(sd_reads == 4);
    EXPECT(usb_reads == 4);
    // Every look: the card's packs once, then all of them given the card's.
    EXPECT(pack_catalogs_read == 8);
    EXPECT(pack_catalogs_given_earlier == 4);
    EXPECT(earlier_catalog_was_the_cards);
    EXPECT(probe_entries_into_probe == 4);

    // Play skips the library work, not USB mounting or pack discovery.
    fail_worker = false;
    play_during_usb_scan = true;
    RequestDriveScan();
    StartDriveScan();
    WaitDriveScan();
    EXPECT(DriveScanDone());
    EXPECT(TakeUsbScan(part));
    EXPECT(part.library_deferred);
    EXPECT(part.catalog.games.empty());
    EXPECT(part.package_catalog.ready);
    EXPECT(part.package_catalog.files.size() == 2);
    EXPECT(wads_listed == 4);
    EXPECT(emulators_listed == 4);

    // A return to Home can ask for the normal, complete library again.
    play_during_usb_scan = false;
    RequestDriveScan();
    WaitDriveScan();
    EXPECT(TakeSdScan(part));
    EXPECT(TakeUsbScan(part));
    EXPECT(!part.library_deferred);
    EXPECT(wads_listed == 5);
    EXPECT(emulators_listed == 5);
    EXPECT(listing_milliseconds > 30000);
    EXPECT(part.ok);
    EXPECT(part.catalog.status == "new USB result");
    EXPECT(part.package_catalog.ready);
    EXPECT(part.package_catalog.files.size() == 2);
    EXPECT(usb_limit_depth == 0);

    // The menu's wait (the adapter's first look, with no USB drive to
    // read) holds the worker as a background download does, and only the
    // worker: the request has already hidden the old parts.
    const int starts_before_wait = worker_starts;
    SetDriveScanWait([] { return adapter_looked; });
    RequestDriveScan();
    for (int frame = 0; frame < 3; ++frame) StartDriveScan();
    EXPECT(worker_starts == starts_before_wait);
    EXPECT(!DriveScanDone());
    EXPECT(!TakeSdScan(part));
    adapter_looked = true;
    StartDriveScan();
    EXPECT(worker_starts == starts_before_wait + 1);
    WaitDriveScan();
    EXPECT(TakeSdScan(part));
    EXPECT(TakeUsbScan(part));
    // Cleared, a scan starts at once again.
    adapter_looked = false;
    SetDriveScanWait(nullptr);
    RequestDriveScan();
    StartDriveScan();
    EXPECT(worker_starts == starts_before_wait + 2);
    WaitDriveScan();
    EXPECT(TakeSdScan(part));
    EXPECT(TakeUsbScan(part));
    // Settings > Drives > Look for games at start off. The saved list's games
    // come back as the parts' own, no game folder is read, and the USB drive
    // is left alone, with what needs both drives (the packs' servers).
    const int sd_reads_before = sd_reads, usb_reads_before = usb_reads;
    const int wads_before = wads_listed, emulators_before = emulators_listed;
    const int servers_before = network_refreshes;
    const int channel_lists_before = channel_lists, card_wads_before = card_wad_lists;
    const auto saved = [](DriveLook look) {
        DriveScanRequest request;
        request.look = look;
        if (look != DriveLook::OpenUsb) request.saved_sd.games.resize(2);
        request.saved_usb.games.resize(3);
        return request;
    };
    saved_look = true;
    DriveScanRequest waits = saved(DriveLook::SavedList);
    waits.usb_waits = true;
    RequestDriveScan(std::move(waits));
    // Play has no listing to skip in such a look.
    PrioritizeDriveScanForPlay();
    WaitDriveScan();
    EXPECT(TakeSdScan(part));
    EXPECT(part.ok && part.look == DriveLook::SavedList);
    EXPECT(part.catalog.games.size() == 2 && part.catalog.status == "saved SD games");
    // #862: the SD card's WADs and channels were still read here.
    EXPECT(!part.extras_listed && part.channels.empty() && part.packs_read);
    EXPECT(TakeUsbScan(part));
    EXPECT(part.ok && part.look == DriveLook::SavedList && !part.library_deferred);
    EXPECT(part.catalog.games.size() == 3 && !part.extras_listed);
    EXPECT(part.package_catalog.ready);
    EXPECT(channel_lists == channel_lists_before && card_wad_lists == card_wads_before);
    EXPECT(saved_sd_opens == 1 && saved_usb_opens == 0 && saved_usb_cios == 1);
    EXPECT(network_refreshes == servers_before);
    EXPECT(wads_listed == wads_before);
    EXPECT(emulators_listed == emulators_before);

    // A game needs the drive: only it is opened, with no SD part, and
    // Home's emulator games stay.
    expect_no_card = true;
    RequestDriveScan(saved(DriveLook::OpenUsb));
    WaitDriveScan();
    EXPECT(!TakeSdScan(part));
    EXPECT(TakeUsbScan(part));
    EXPECT(part.ok && part.look == DriveLook::OpenUsb && !part.extras_listed);
    EXPECT(part.catalog.games.size() == 3 && part.catalog.status == "saved USB games");
    EXPECT(part.package_catalog.ready);
    EXPECT(saved_sd_opens == 1 && saved_usb_opens == 1);
    EXPECT(network_refreshes == servers_before + 1);
    EXPECT(wads_listed == wads_before && emulators_listed == emulators_before);

    // It does not answer: its games stay listed, and the part says why.
    saved_usb_fails = true;
    RequestDriveScan(saved(DriveLook::OpenUsb));
    WaitDriveScan();
    EXPECT(TakeUsbScan(part));
    EXPECT(!part.ok && part.error == "no drive" && part.catalog.games.size() == 3);
    saved_usb_fails = false;

    // The start itself needs the drive (the music).
    expect_no_card = false;
    RequestDriveScan(saved(DriveLook::SavedListAndUsb));
    WaitDriveScan();
    EXPECT(TakeSdScan(part));
    EXPECT(TakeUsbScan(part));
    EXPECT(part.ok && !part.extras_listed && part.catalog.games.size() == 3);
    EXPECT(saved_sd_opens == 2 && saved_usb_opens == 3);
    EXPECT(wads_listed == wads_before && emulators_listed == emulators_before);
    EXPECT(sd_reads == sd_reads_before && usb_reads == usb_reads_before);

    // Look for games again reads everything, whatever came before.
    saved_look = false;
    RequestDriveScan();
    WaitDriveScan();
    EXPECT(sd_reads == sd_reads_before + 1 && usb_reads == usb_reads_before + 1);
    EXPECT(TakeSdScan(part));
    EXPECT(part.look == DriveLook::Everything && part.catalog.games.size() == 1);
    EXPECT(TakeUsbScan(part));
    EXPECT(part.catalog.games.empty() && part.extras_listed);
    // Later looks list the channels again, but clean up nothing more.
    EXPECT(channel_lists == sd_reads);
    EXPECT(cleanups == 1);
    EXPECT(write_holds == 0);

    // Home has the whole library: the look only checks it.
    const auto check = [](bool resume, bool usb_open) {
        DriveScanRequest request;
        request.stoppable = true;
        request.resume = resume;
        request.usb_open = usb_open;
        request.channels.resize(4);
        request.channels_known = true;
        return request;
    };
    int packs = pack_catalogs_read, probes = probe_entries_into_probe, lists = channel_lists, wads = card_wad_lists;
    RequestDriveScan(check(false, false));
    WaitDriveScan();
    EXPECT(channels_were_known && known_channels_seen == 4);
    EXPECT(TakeSdScan(part));
    EXPECT(!part.library_deferred && part.packs_read && part.catalog.games.size() == 1 && part.channels.size() == 1);
    EXPECT(TakeUsbScan(part));
    EXPECT(!part.library_deferred && part.packs_read && part.extras_listed && !usb_keep_open);
    EXPECT(pack_catalogs_read == packs + 2 && probe_entries_into_probe == probes + 1);
    EXPECT(channel_lists == lists + 1 && card_wad_lists == wads + 1);

    // A game is picked while the SD card is checked: nothing more is listed,
    // but the USB drive is opened and every pack is read.
    during_sd_games = [] { PrioritizeDriveScanForPlay(); };
    packs = pack_catalogs_read;
    lists = channel_lists;
    int drive_wads = wads_listed, emulators = emulators_listed;
    RequestDriveScan(check(false, false));
    WaitDriveScan();
    during_sd_games = nullptr;
    EXPECT(TakeSdScan(part));
    EXPECT(part.ok && part.library_deferred && part.packs_read && part.catalog.games.empty() && part.channels.empty());
    EXPECT(TakeUsbScan(part));
    EXPECT(part.ok && part.library_deferred && part.packs_read && part.package_catalog.ready);
    EXPECT(pack_catalogs_read == packs + 2 && channel_lists == lists);
    EXPECT(wads_listed == drive_wads && emulators_listed == emulators);

    // It goes on: the drive stays open, the packs stand, the rest is listed.
    packs = pack_catalogs_read;
    probes = probe_entries_into_probe;
    int servers = network_refreshes;
    RequestDriveScan(check(true, true));
    WaitDriveScan();
    EXPECT(TakeSdScan(part));
    EXPECT(!part.library_deferred && !part.packs_read && part.catalog.games.size() == 1 && part.channels.size() == 1);
    EXPECT(TakeUsbScan(part));
    EXPECT(!part.library_deferred && !part.packs_read && part.extras_listed && usb_keep_open);
    EXPECT(pack_catalogs_read == packs && probe_entries_into_probe == probes && network_refreshes == servers);
    EXPECT(channel_lists == lists + 1 && wads_listed == drive_wads + 1 && emulators_listed == emulators + 1);

    // No USB drive the last time: the search for one is left too, and the
    // look that goes on searches again. Found then, its packs are read.
    usb_drive_there = false;
    during_usb_search = [] { PrioritizeDriveScanForPlay(); };
    DriveScanRequest none = check(false, false);
    none.no_usb_expected = true;
    RequestDriveScan(std::move(none));
    WaitDriveScan();
    EXPECT(TakeSdScan(part) && !part.library_deferred);
    EXPECT(TakeUsbScan(part));
    EXPECT(!part.ok && part.usb_search_left && part.library_deferred && part.package_catalog.ready);
    EXPECT(usb_search_stop == nullptr);
    // A page about the USB drive wants it found.
    during_usb_search = [] { PrioritizeDriveScanForPlay(true); };
    none = check(false, false);
    none.no_usb_expected = true;
    RequestDriveScan(std::move(none));
    WaitDriveScan();
    EXPECT(TakeSdScan(part) && TakeUsbScan(part));
    EXPECT(!part.usb_search_left && part.library_deferred);
    during_usb_search = nullptr;
    usb_drive_there = true;
    packs = pack_catalogs_read;
    expect_no_card = true;  // the SD card's packs were read before
    RequestDriveScan(check(true, false));
    WaitDriveScan();
    EXPECT(TakeSdScan(part) && !part.packs_read);
    EXPECT(TakeUsbScan(part));
    EXPECT(part.ok && part.packs_read && !usb_keep_open && pack_catalogs_read == packs + 1);
    expect_no_card = false;

    // Without the whole library on screen, the SD card is read to its end.
    during_sd_games = [] { PrioritizeDriveScanForPlay(); };
    RequestDriveScan();
    WaitDriveScan();
    during_sd_games = nullptr;
    EXPECT(!channels_were_known);
    EXPECT(TakeSdScan(part) && !part.library_deferred && part.catalog.games.size() == 1);
    EXPECT(TakeUsbScan(part) && part.library_deferred);

    // A place that could not be read is told apart from an empty one, so
    // that Home does not keep a list without its games for good.
    RequestDriveScan();
    WaitDriveScan();
    EXPECT(TakeSdScan(part) && !part.place_unread);
    EXPECT(TakeUsbScan(part) && !part.place_unread);
    wii_titles_fail = true;
    RequestDriveScan();
    WaitDriveScan();
    wii_titles_fail = false;
    EXPECT(TakeSdScan(part) && part.place_unread && part.ok);
    EXPECT(TakeUsbScan(part) && !part.place_unread);
    emulator_folder_fails = true;
    RequestDriveScan();
    WaitDriveScan();
    emulator_folder_fails = false;
    EXPECT(TakeSdScan(part) && !part.place_unread);
    EXPECT(TakeUsbScan(part) && part.place_unread);
    // Home gets no channel deleted on the Wii Menu: its tiles go by a
    // channel's place in the list, so an extra one would open the wrong game.
    wii_has_deleted_channel = true;
    RequestDriveScan();
    WaitDriveScan();
    wii_has_deleted_channel = false;
    EXPECT(TakeSdScan(part) && part.channels.size() == 1 && !part.channels[0].deleted);
    EXPECT(TakeUsbScan(part));

    // An SD upload cannot restart the USB driver. Keep the previously
    // published USB games while updating mods and the card library.
    const int previous_reads = usb_reads;
    EXPECT(mounted_reads == 0);
    ++reused_catalogs;
    DriveScanRequest changed;
    changed.refresh = FileRefresh::Card;
    RequestDriveScan(changed);
    WaitDriveScan();
    EXPECT(TakeSdScan(part) && part.ok);
    EXPECT(TakeUsbScan(part) && part.ok && part.keep_usb_catalog);
    EXPECT(usb_reads == previous_reads);
    EXPECT(part.package_catalog.ready && part.package_catalog.files.size() == 2);

    // Press Play during the card refresh. Deferring the rest of the
    // library must still preserve Home's previously published USB list.
    ++reused_catalogs;
    during_sd_games = [] { PrioritizeDriveScanForPlay(); };
    RequestDriveScan(changed);
    WaitDriveScan();
    during_sd_games = nullptr;
    EXPECT(TakeSdScan(part));
    EXPECT(TakeUsbScan(part) && part.library_deferred && part.keep_usb_catalog);
    EXPECT(usb_reads == previous_reads);

    // USB writes require fresh file views but no device discovery.
    changed.refresh = FileRefresh::CardAndUsb;
    RequestDriveScan(changed);
    WaitDriveScan();
    EXPECT(TakeSdScan(part) && part.ok);
    EXPECT(TakeUsbScan(part) && part.ok && !part.keep_usb_catalog);
    EXPECT(mounted_reads == 1 && usb_reads == previous_reads + 1);
    EXPECT(part.catalog.status == "new USB result");

    // A transfer began while Home read the card. This scan must return
    // without waiting for the transfer or publishing an empty USB list.
    ftp_using_usb = true;
    RequestDriveScan();
    WaitDriveScan();
    EXPECT(TakeSdScan(part) && part.ok);
    EXPECT(TakeUsbScan(part) && part.ok && part.keep_usb_catalog && !part.usb_search_left);
    EXPECT(usb_reads == previous_reads + 1);
    ftp_using_usb = false;

    // A manual scan still probes the drives.
    RequestDriveScan();
    WaitDriveScan();
    EXPECT(TakeSdScan(part) && TakeUsbScan(part));
    EXPECT(!part.keep_usb_catalog && mounted_reads == 1 && usb_reads == previous_reads + 2);
    return failures == 0 ? 0 : 1;
}

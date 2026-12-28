// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

#include "nandchannels.hpp"
#include "emulators.hpp"
#include "packcatalog.hpp"
#include "riftwii/launch.hpp"
#include "usbcatalog.hpp"

// Home's look for games, on a thread of its own: a big USB drive takes
// seconds to list, and the menu used to answer no press until it had. The
// SD card is read first and handed over as soon as it is done, so Home
// shows its games (and the Wii's channels) while the USB drive is read;
// the drive's games follow. A start's first scan also removes the copies an
// SD card channel game left on the Wii (UnstageMovedChannels), before it
// lists the Wii's channels.
//
// The scan owns the drives' state in usbcatalog.cpp (the mounted volumes,
// the title list) and the network while it runs: until DriveScanDone, the
// menu reads no game image and starts no download.
//
// Once Home has a whole library to show (riftwii/homelist.hpp), a look only
// checks it: DriveScanRequest::stoppable. The player never waits for that
// one. Picking a game stops it at the next file, and it goes on from there
// (DriveScanRequest::resume) once Home is back.
namespace riftwii::wii {

// How much a look reads.
enum class DriveLook {
    Everything,
    // Settings > Drives > Look for games at start off. The saved list is
    // Home's library, so no game, WAD or channel is looked for: only the
    // SD card's packs are read.
    SavedList,
    // The same, and the USB drive is opened too: the menu's music is on it,
    // or a page in Settings needs it.
    SavedListAndUsb,
    // Later, once something needs the USB drive a SavedList look left
    // alone: only that drive is opened. There is no SD part.
    OpenUsb,
};

// A transfer changed files on drives Home has already opened.
enum class FileRefresh { None, Card, CardAndUsb };

struct DriveScanRequest {
    FileRefresh refresh = FileRefresh::None;
    DriveLook look = DriveLook::Everything;
    // What the parts hand back as their catalogs (not for Everything).
    ImageCatalog saved_sd, saved_usb;
    // SavedList: a USB drive is left for later, so what needs both drives
    // (the packs' servers) waits for it.
    bool usb_waits = false;
    // Everything: Home shows the whole library already, so the SD card's
    // listing can be left too (PrioritizeDriveScanForPlay).
    bool stoppable = false;
    // Everything: goes on with a look that was left. The SD card is mounted
    // and its packs were read; with `usb_open`, the USB drive's too.
    bool resume = false;
    bool usb_open = false;
    // Everything: the last look found no USB drive, so the search for one
    // can be left as well.
    bool no_usb_expected = false;
    // Everything: the channels Home shows and the hidden ones, with
    // `channels_known`. The ones that did not change are not read again.
    std::vector<NandChannel> channels;
    bool channels_known = false;
};

struct DriveScanPart {
    bool keep_usb_catalog = false;  // Only files on the card changed.
    DriveLook look = DriveLook::Everything;
    bool ok = false;       // the drive was read
    // The channels, WADs and emulator games are in this part: false when
    // the look left the ones Home has as they are.
    bool extras_listed = true;
    // `packs` and `package_catalog` are this part's: false when the look
    // that this one goes on with has read them.
    bool packs_read = true;
    // Left before its end: what was to be listed is not in this part. In the
    // USB part the pack snapshot is whole all the same.
    bool library_deferred = false;
    // The search for a USB drive was left (no_usb_expected): `ok` says
    // nothing of a drive then.
    bool usb_search_left = false;
    std::string error;     // why not, when it was not
    ImageCatalog catalog;
    EmulatorCatalog emulators;
    // Every pack and code build found so far: the SD card's after its part,
    // the USB drive's with them after the drive's.
    PackIndex packs;
    PackageCatalog package_catalog;
    // The SD part carries installed channels and SD WADs; USB carries USB
    // WADs to merge by title. The network note is empty without a problem.
    std::vector<NandChannel> channels;
    std::vector<NandChannel> hidden_channels;  // list_wad_channels
    unsigned unreadable_wads = 0;
    // A place that may hold channels, WADs or emulator games could not be
    // read: what was listed is not the whole library, so the next start
    // looks at everything again.
    bool place_unread = false;
    std::string network_note;
};

// Requests a look at the drives and clears the previous scan's parts at
// once. A scan still running is waited for first. Menu thread only.
void RequestDriveScan(DriveScanRequest request = DriveScanRequest{});
// Something a requested scan waits for before its thread starts, as it
// waits for the network's background job (null: nothing). The menu sets
// it when the GameCube adapter may start before the scan: its start then
// never meets the scan's first card reads. It must turn true by itself in
// time (the menu's has a time limit): WaitDriveScan waits for it. Menu
// thread only.
void SetDriveScanWait(bool (*ready)());
// Starts the requested scan once the network's background job is done
// and the wait above is over; otherwise returns at once. Called from Home's loop and scan waits, on
// the menu thread only, so the GUI keeps answering while a job finishes.
void StartDriveScan();
// Finish mounting and checking all pack sources, but defer the rest of the
// library listing: the USB drive's, and in a stoppable look the SD card's
// too. Menu thread only. Nothing for a look that keeps the saved list: it
// has no such listing.
// `usb_wanted`: a drive that was not expected is still searched for, as
// what waits for the look is a page about the USB drive.
void PrioritizeDriveScanForPlay(bool usb_wanted = false);
// What the scan is doing now, for Home's status line.
std::string DriveScanStatus();
// The SD card's part, then the USB drive's, each once, when it is done.
bool TakeSdScan(DriveScanPart& out);
bool TakeUsbScan(DriveScanPart& out);
// Both parts done (taken or not): the drives are the menu's again. False
// from the request, including while it waits for a background job.
bool DriveScanDone();
// A scan has run to its end since RiftWii started (DriveScanDone is
// also true before the first one starts).
bool DriveScanFinished();
// Starts a pending request, waiting for the background job if needed,
// then blocks until the scan thread has finished. Menu thread only. Only
// library listing can be deferred; mounts and writes finish before joining.
void WaitDriveScan();

}  // namespace riftwii::wii

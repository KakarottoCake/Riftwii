// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

#include <ogc/disc_io.h>

// d2x's SD device, /dev/sdio/sdhc (d2x cIOS sdhc-module). It is used only
// when a game image on the SD card is booted: d2x reads the game through
// this device. The card must then have exactly one driver: this device
// sets the card up once and selects it around each transfer, and another
// driver on /dev/sdio/slot0 (libogc's, or the runtime's raw one) resets and
// selects it on its own, after which d2x read the wrong sectors ("disc
// header has an invalid game id" on hardware). So from the reload into the
// cIOS on, the loader's libfat, its raw reads and the resident runtime all
// go through this device too, on one handle that stays open for the whole
// launch: closing a handle shuts the device's card state down under d2x as
// well. d2x's NAND emulation (d2xnandemu.hpp) never switches a launch onto
// this device: while the emulation has the card, RiftWii stays off it.
namespace riftwii::wii {

// Opens the device (once per IOS) and initialises the card through it.
bool d2x_sd_open(std::string& error);
// Right after the reload into the cIOS: as d2x_sd_open, but while the
// device is not there yet (IOS_Open answers -6) it tries again every 10 ms
// for up to timeout_ms. waited_ms says how long it took in all, the open and
// the card's start included.
bool d2x_sd_open_waiting(std::string& error, int timeout_ms, int& waited_ms);
// Before an IOS reload, while the old IOS still runs: closes the handle
// and goes back to libogc's driver, so the next d2x_sd_open really opens
// and starts the new IOS's device. reload_ios calls it; libfat must not
// be mounted on the device by then. The hold below is left as it is.
void d2x_sd_forget();
// Why the last d2x_sd_open failed ("" after one that worked).
const std::string& d2x_sd_last_error();
// The shared handle, or -1 before d2x_sd_open.
std::int32_t d2x_sd_fd();
// Sector transfers through the shared handle; any buffer alignment.
bool d2x_sd_read(std::uint32_t sector, std::uint32_t count, void* buffer);
bool d2x_sd_write(std::uint32_t sector, std::uint32_t count, const void* buffer);

// Which SD driver the loader uses from now on: d2x's while an SD image
// game is being launched, else libogc's __io_wiisd. Chosen after the
// reload into the game's cIOS; d2x_sd_forget turns it off again before
// the next reload.
void use_d2x_sd(bool on);
bool using_d2x_sd();
// Each call goes through one lock, so threads never use the card at once.
// While d2x's FAT module holds the card (below), an interface that refuses
// every start, read and write instead.
const DISC_INTERFACE* sd_interface();

// d2x's FAT module has the card for its NAND emulation (d2xnandemu.hpp),
// with its own file system cache: a second FAT writer (libfat, the
// runtime, a game's own SD driver passed the card) could allocate the same
// clusters as the save d2x writes, and a second driver could reset the
// card under it. While held, sd_interface, d2x_sd_read/write and
// sdio::open_card refuse, as do the libogc_sd_* calls below. It ends with
// release_d2x_saves or an IOS reload that took place (reload_ios ends it
// once the old IOS is gone; a reload refused before that keeps it, as the
// old IOS and its module still run).
void hold_sd_for_d2x_fat(bool held);
bool sd_held_by_d2x_fat();
#ifdef RIFTWII_TEST_BUILD
// The same refusals while RiftWii's own piece in a copy of an IOS has the card
// (wii/launch/iosmemory.cpp). An IOS reload that took place ends this one too.
void hold_sd_for_ios_piece(bool held);
bool sd_held_by_ios_piece();
// While that hold is on: the piece answers on /dev/sdio/sdhc as d2x does, but only
// reads. `sd_interface`, d2x_sd_read and sdio::open_card then use that device;
// writes are refused here too, and the interface says so, so that libfat keeps no
// change back for later. The end of the hold ends it. Libfat must not be mounted on
// the device by then, and d2x_sd_forget comes first.
// With `writes`, writes go to the piece too: only for the write test
// (wii/launch/piecewrite.cpp), after the piece was told where they may go.
void share_sd_with_ios_piece(bool shared, bool writes = false);
// RiftWii crashed: no write goes to the piece from here on, whoever asks and whatever
// `writes` says later; the interface libfat has fails them. One already past the check
// still ends. Takes no lock and waits for nothing.
void stop_ios_piece_writes();
// Writes were let through to the piece, and nobody has found yet that all of them went well
// (or found that they did not). Only that finding ends it, not an IOS reload.
bool ios_piece_writes_in_doubt();
void ios_piece_writes_went_well();
// Writes that RiftWii asked the piece for and that failed, were refused or came too late,
// since RiftWii's start: the first one also is the last one, as it does what keep_sd_unwritten
// does before anybody hears of it. libfat drops an error of its last writes as it is
// unmounted, so they count here.
std::uint32_t failed_ios_piece_writes();
// The write test's own question, for a write that the piece must refuse: whether it did, with
// that answer and no other. Then nothing changed and writes go on. Any other answer, "done"
// above all, ends them as a failed write does. At most 64 sectors.
bool ios_piece_refuses_write(std::uint32_t sector, std::uint32_t count, const void* buffer);
// A write failed, or nobody knows: from here on RiftWii writes nothing at all to
// the card, through any driver, until it is started anew. Reading goes on.
void keep_sd_unwritten();
// Whether any write that libfat asked for has failed since RiftWii's start, through any driver:
// libfat drops the error of one that an unmount makes.
bool sd_write_failed();
// While on, the first of those also does what keep_sd_unwritten does, before the next write,
// from whatever thread, gets to the card.
void first_failed_sd_write_ends_all(bool on);
// For a test in Dolphin, whose card never fails: the next write fails, and never gets to the card.
void fail_next_sd_write();
// libogc's driver without its write, for a card that must stay as it is until the player has
// answered; whoever mounts it with sd_interface() again ends that.
const DISC_INTERFACE* sd_interface_only_read();
bool sd_kept_unwritten();
// While on, every driver refuses writes just as after keep_sd_unwritten, but no write failed, so
// nothing is in doubt: for a card that Home leaves alone, until it is taken out.
void leave_sd_alone(bool on);
bool sd_shared_by_ios_piece();
#endif

// libogc's own SD driver, for code that starts and stops it itself (around
// IOS reloads, at RiftWii's start, the menu's card scan): false and
// nothing done while d2x's FAT module holds the card. Start is libogc's
// startup and then the card inserted.
bool libogc_sd_start();
void libogc_sd_stop();
bool libogc_sd_inserted();

}  // namespace riftwii::wii

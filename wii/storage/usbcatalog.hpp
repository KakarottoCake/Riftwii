// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "riftwii/bnr.hpp"
#include "riftwii/d2xversion.hpp"
#include "riftwii/fat32.hpp"
#include "riftwii/netshare.hpp"
#include "riftwii/redirect.hpp"
#include "riftwii/rvz.hpp"
#include "riftwii/titles.hpp"
#include "riftwii/usbgame.hpp"
#include "riftwii/usbscan.hpp"
#include "resident.hpp"
#include "usbnand.hpp"

namespace riftwii::wii {

enum class ImageDevice { Usb, Sd };

struct ImageGame {
    ImageDevice device = ImageDevice::Usb;
    std::string path;               // primary sd:/, usb:/ or numbered USB partition path
    std::string id;
    std::string title;              // the disc header's internal name
    std::string display;            // what the list shows (see riftwii/titles.hpp)
    std::uint8_t revision = 0;
    std::uint8_t disc_number = 0;
    // The IOS its TMD asks for, read when it is opened (0: not known).
    std::uint32_t required_ios = 0;
    // Its title ID and the TMD itself, read then too (wii/storage/d2xsave.hpp: the
    // emulated NAND's title.tmd). 0 and empty when not known (RVZ).
    std::uint64_t title_id = 0;
    std::vector<std::uint8_t> tmd;
    UsbImageFormat format = UsbImageFormat::Iso;
    // A disc of a USB drive formatted as WBFS (riftwii/wbfspart.hpp): its
    // slot there. -1 for image files.
    int wbfs_slot = -1;
    std::uint64_t wbfs_partition_lba = 0;
    D2xFragmentList fragments;
    // Header read and fragment list built. An image whose name carries its
    // ID is listed without being opened (a drive can hold hundreds);
    // check_image_game opens it when it is picked.
    bool checked = false;
    // Listed from sd:/riftwii/imagecache.txt as a Wii image, without being
    // opened at this scan: the GameCube scan need not open it either. Not
    // `checked`: picking it still reads its header.
    bool cached_wii = false;
    // A GameCube ISO listed from sd:/riftwii/imagecache.txt, without being
    // opened at this scan. Picking it reads its header again
    // (check_image_game) before its choices or memory card are chosen.
    bool cached_gamecube = false;
    // Listed from sd:/riftwii/homelist.txt at a start that didn't look for
    // games (Settings: Look for games at start off). The file may have gone
    // since: check_image_game opens it and clears this.
    bool from_saved_list = false;
    // An RVZ image: whether RiftWii plays it (riftwii/rvz.hpp's check_rvz),
    // filled when it is opened. Unsupported ones are listed, and picking
    // one says why it cannot play.
    RvzSupport rvz_support = RvzSupport::Supported;
    std::vector<std::string> rvz_reasons;
    std::uint64_t rvz_disc_bytes = 0;
    std::uint32_t rvz_chunk_bytes = 0;  // its block size (Dolphin's word), filled then too
    // A GameCube image, loose or in a game's folder: started by RiftWii's
    // own loader (wii/launch/gclaunch.hpp), not d2x.
    bool gamecube = false;
    // A patch-only mod listed as the game it makes (wii/launch/gcpatch.hpp):
    // `path` is the patch, this the original it is made from.
    std::string gc_patch_source;
    // An RVZ on a network share (docs/NETSHARES.md): read over the network
    // instead of from a drive. `device` is Sd, where its stub and group
    // table go, and `path` names the share's file for the log.
    std::shared_ptr<const netshare::Game> share;
};

// The name Home shows, including while it waits for the scan.
inline std::string ImageGameName(const ImageGame& game) {
    if (!game.display.empty()) return game.display;
    return game.title.empty() ? game.id : game.title;
}

struct ImageCatalog {
    ImageDevice device = ImageDevice::Usb;
    std::vector<ImageGame> games;
    std::string status;
    // Whether at least one candidate cIOS slot holds a ticket. Presence only:
    // identity is proven by the launch-time d2x probe, not here.
    CiosReadiness cios = CiosReadiness::Unknown;
    // .ciso files the scan passed over (RiftWii does not play them): Home
    // says so once per start (riftwii/usbgame.hpp).
    CisoFinds ciso;
    std::vector<ImagePartitionFailure> partition_failures;
};

struct LaunchSource {
    enum class Kind { Disc, Usb, Sd } kind = Kind::Disc;
    ImageGame game;
    int cios_slot = 0;  // 0 selects 249, then 250, then 251
    std::string cios_note{};  // where cios_slot comes from, for the launch's log (cios_choice_note)
};

// Starts libogc USB storage, mounts usb: read-only from RiftWii's point of
// view, and scans usb:/wbfs (flat and one nested game folder) and usb:/games,
// or lists the slots of a drive formatted as WBFS.
// Entries that cannot be proven to be Wii images are skipped with their first
// failure retained in status. The USB volume must expose 512-byte sectors.
// Mounts USB even if Home defers the game listing to start an SD game.
// `keep_open`: a drive that is open already is listed as it is, not looked
// for and mounted again.
bool scan_usb_games(ImageCatalog& out, std::string& error, bool (*defer_listing)() = nullptr, bool keep_open = false);
// While no USB drive has been listed yet, the search for one (up to 10 s)
// also ends when this says so. Null: only when its time is up.
void SetUsbSearchStop(bool (*stop)());
// The last search ended that way, so nothing is known of a drive.
bool usb_search_stopped();
// Waits up to `seconds` for USB to list a drive. A launch started at once
// by another loader (a WiiFlow plugin) looks before the drive it just let
// go of is listed again under the new IOS; the menu reads drives later.
bool wait_for_usb_drive(int seconds);
// Mount the menu's USB file view without scanning games. A USB-started
// app needs font.ttf before its first screen can be drawn.
bool mount_usb_files(std::string& error);
// The top folders that pick the legacy usb:/ partition: the user's
// game_folders, then wbfs, games and riivolution. Other partitions are
// scanned too, under numbered USB paths.
std::vector<std::string> usb_wanted_folders();
// `stop`: asked between games; true ends the listing, whose catalog is then
// not the whole one. The card is mounted either way.
bool scan_sd_games(ImageCatalog& out, std::string& error, bool (*stop)() = nullptr);
// For a start that keeps the saved list (ImageGame::from_saved_list): the
// drive is made ready to open its games, and no game folder is read. The
// catalog keeps its games, whether the drive answers or not.
bool open_saved_sd_games(ImageCatalog& catalog, std::string& error);
bool open_saved_usb_games(ImageCatalog& catalog, std::string& error);
// Which partition a saved game on a WBFS drive is in, once the drive is open.
void place_saved_wbfs_games(ImageCatalog& catalog);
// A saved game's format and WBFS slot, from its path.
void prepare_saved_game(ImageGame& game);
// Whether a cIOS that can start the USB drive's games is installed, for a
// catalog whose drive was not opened. Nothing is asked of the drive.
void check_saved_usb_cios(ImageCatalog& catalog);
// The last look found a Wii disc in a USB DVD drive, not a drive of files.
bool usb_is_raw_disc();
void unmount_usb_games();
// Unmounts and stops libogc's USB driver when it was started in this IOS
// (before an IOS reload, and before d2x's own USB device takes the drive).
void release_usb_driver();
#ifdef RIFTWII_TEST_BUILD
// The open drive's 512-byte sectors as they are, for a comparison with what
// RiftWii's piece in IOS reads (wii/launch/iosmemory.cpp). False too for a drive
// with other sectors. `out` is 32-byte aligned.
bool read_usb_sectors(std::uint32_t sector, std::uint32_t count, std::uint8_t* out);
#endif
// The drive the menu listed the games from when several are plugged in:
// its sector size and a hash of its sector 0 (partition table or volume
// header, which carry the drive's own serial numbers). False when the
// menu did not have to choose. The launch's d2x drive is matched to it
// (umsdev.cpp), so both read the same drive.
bool usb_picked_drive(std::uint32_t& sector_bytes, std::uint64_t& sector0_hash);
// The last USB scan found only a Wii U's own drive (riftwii/imagevolume.hpp,
// classify_drive_block0): the menu says so once and leaves the drive alone
// instead of reporting a broken drive at every start.
bool usb_only_wiiu_drive();
// IDs of devices that were listed but could not be read in the last scan.
// Empty for an absent drive or a successful scan. Read after the scan ends.
const std::string& usb_unreadable_devices();
using riftwii::UsbReadFailure;
UsbReadFailure usb_read_failure();
std::uint64_t usb_sector0_hash(const std::uint8_t* sector, std::size_t bytes);
// Opens a listed game that is not checked yet: its pieces, disc header and
// d2x fragment list, filling title, revision and disc number (and the ID
// from the header). Needs the catalog's drive still mounted.
bool check_image_game(ImageGame& game, std::string& error);
// A separate header file supplies partition slot 1 to channel updaters.
// Changes only this launch's fragment list, never the player's image.
// `no_fat32`, if given, is set when it failed only because the image's USB
// drive has no FAT32 partition to hold that header (an NTFS-only drive).
bool prepare_channel_partition_layout(ImageGame& game, std::string& error, bool* no_fat32 = nullptr);
// A file from the game's partition ("/opening.bnr"): an RVZ's as stored,
// an ISO's or WBFS's decrypted with the console's own key (wii/menu/otpkey.hpp).
bool read_image_disc_file(const ImageGame& game, const std::string& disc_path, std::vector<std::uint8_t>& out,
                          std::string& error);
// The same, handing the file to `sink` 64 KiB at a time (riftwii/bnr.hpp).
bool read_image_disc_file(const ImageGame& game, const std::string& disc_path, const PartitionFileSink& sink,
                          std::uint32_t* size, std::string& error);
// For an RVZ game that plays at the player's own risk, or that RiftWii cannot
// play well from an RVZ: the warning to show before it starts. Empty
// otherwise.
std::string rvz_warning(const ImageGame& game);
// Code builds for `game_id` left on the USB drive (FAT32 or NTFS): a
// <game ID>.gct in a top folder or its codes folder. A code build reads
// the SD card itself while the game runs, so the menu will not start the
// game while one is there. The folders to move, like "usb:/Project+";
// empty with no drive.
std::vector<std::string> usb_mod_folders(const std::string& game_id);
// Pack XMLs on the USB drive (FAT32 or NTFS), for the menu: the .xml
// names directly in `folder` ("/riivolution"), sorted, hidden ones left
// out; and a whole text file by "usb:/..." or "usb2:/..." path (any USB
// partition the menu sees; at most `cap` bytes, 1 MiB unless given).
// Nothing with no drive mounted.
std::vector<std::string> usb_xml_names(const std::string& folder);
// The same for any extension (".raw"): file names directly in `folder`.
std::vector<std::string> usb_file_names(const std::string& folder, const char* ext);
bool read_usb_text(const std::string& usb_path, std::string& out, std::size_t cap = 1u << 20);
// Bytes of a file on the USB drive (the menu's view), by "usb:/..." path;
// `size` gets the file's size. False past its end or when there is no
// such file.
bool read_usb_range(const std::string& usb_path, std::uint64_t offset, std::uint8_t* out, std::size_t length,
                    std::uint64_t& size);
// The one lock every use of the USB drive takes (usbcatalog.cpp), made
// once at start, before any thread but the main one runs.
void InitUsbLock();
// Whether the menu's view of the USB drive is up (no drive is started for it).
bool usb_volume_ready();
// Whether libfat has a FAT32 partition of the USB drive mounted as usb:/,
// the only kind the menu writes to. An NTFS drive is read but not mounted.
bool usb_fat32_mounted();
// Removes checked image paths from their exact FAT32 partition, including
// numbered partitions. Never falls back to another mounted partition.
bool delete_usb_image_files(const std::vector<std::string>& paths, const std::string& empty_folder,
                            std::string& error, std::vector<std::string>* remaining = nullptr);
// Which mount of the USB drive this is: another after each unmount.
std::uint64_t usb_mount_generation();
// Mounted USB partition roots, with the legacy usb:/ first.
std::vector<std::string> usb_volume_roots();
// The legacy usb:/ volume's start, retained across the launch's IOS reload.
bool usb_preferred_volume_lba(std::uint64_t& lba);
// The entries of a folder on the USB drive ("usb:/games"), sorted, without
// "." and "..": false when no drive is up or there is no such folder
// (`error`, when given, says why: the file system's own words).
bool list_usb_folder(const std::string& usb_path, std::vector<VolumeEntry>& out, std::string* error = nullptr);
// The image cache (sd:/riftwii/imagecache.txt, riftwii/imagecache.hpp) for
// the GameCube scans, which run inside a drive's scan. A GameCube ISO opened
// at an earlier start whose path, size and last-written stamp still match,
// as the scan would list it; false when there is no such entry.
bool cached_gamecube_image(const std::string& path, std::uint64_t size, std::uint64_t modified, ImageGame& game);
// Verify a cached listing before it can hide a copy or choose a game.
// The caller writes any changes at scan end or after selection.
bool refresh_cached_gamecube(ImageGame& game);
// A headless scan only visits GameCube folders, so save without pruning Wii entries.
void flush_image_cache();
// Outside a scan, persist the removal immediately.
void forget_cached_gamecube(const std::string& path);
std::string GameCubeRescanMessage();
// What opening a GameCube image (ISO or RVZ) found, for the next start. An
// RVZ's entry only spares the Wii scan from opening it: the GameCube scan
// still opens an RVZ for its playability verdict.
void remember_gamecube_image(const ImageGame& game, std::uint64_t size, std::uint64_t modified);
bool usb_file_writable(const std::string& path);
// Replace through a temporary file and backup on this exact FAT32
// partition, then refresh the readers so they see its new allocation.
// `written` (when given) says whether the new bytes reached the drive, so
// a false return after them means only the refresh failed.
bool replace_usb_file(const std::string& path, const void* data, std::size_t size, std::string& error,
                      bool* written = nullptr);
// Overwrite existing FAT32 file sectors only; never changes its size or allocation.
bool write_usb_file_range(const std::string& path, std::uint64_t offset, const std::uint8_t* data,
                          std::size_t length);

// A file on the USB drive as the menu's view finds it, whole (its entry,
// its pieces, and the bytes an NTFS drive keeps in its file table for a
// file of a few hundred bytes).
bool usb_file_lookup(const std::string& usb_path, VolumeFile& out, std::string& error);
// A file on the USB drive as the menu's view finds it: its size and its
// pieces in the drive's 512-byte sectors, in the order of its bytes.
bool usb_file_pieces(const std::string& usb_path, std::uint64_t& size, std::vector<Fragment>& out,
                     std::string& error);
// Development aid for Dolphin, which has no d2x: partition reads of the
// disc Dolphin boots (the RVZ's stub, made by tools/rvz) are answered from
// the RVZ at `sd_path` instead.
bool serve_disc_from_rvz(const std::string& sd_path, std::string& error);
// A Wii RVZ on a network share as an image game: connects, reads its
// headers and what check_rvz says, as a scan does for one on a drive.
// The first step of a Play from a share, so what an earlier Play needed of
// its connections (signing, #751) is forgotten here and nowhere later.
bool open_share_game(const netshare::Game& share_game, ImageGame& out, std::string& error);
// Just before the game starts: closes the loader's own connection to the
// share of an RVZ read over the network (the runtime keeps its own), which
// marks the runtime's connection as the game's.
void close_share_reads();
// A launch that failed before that: closes the runtime's connection and its
// handle to IOS's network device in `rvz`, so a retry does not leave them
// open. Nothing once close_share_reads has handed them to the game.
void release_share_stream(RvzResidentOptions& rvz);
// The RVZ game about to start (its game partition opened through the
// loader's partition reads): what the in-game runtime needs, with the
// group table written to sd:/riftwii/rvz/<ID>.groups. Needs the card
// mounted.
bool rvz_resident_options(RvzResidentOptions& out, std::string& error);
// A file on the SD card as a fresh view of the card sees it (what libfat
// wrote is there once it has flushed): its size and its pieces as
// absolute sectors of the card. Needs the card mounted.
bool sd_file_pieces(const std::string& sd_path, std::uint64_t& size, std::vector<Fragment>& out, std::string& error);
// How many pieces a new file of `file_bytes` would lie in on the SD card
// now (riftwii/fat32.hpp's Fat32Volume::free_pieces, read-only), with the
// files in `replaced` (SD paths that will be deleted first) counted as free.
// `max_pieces` is the most the caller can use. The read of the card's FAT is
// bounded (about 32 MiB, a few seconds): past that the verdict is
// Unchecked. Needs the card mounted.
bool sd_free_pieces(std::uint64_t file_bytes, std::uint64_t max_pieces, const std::vector<std::string>& replaced,
                    FreeSpaceReport& out, std::string& error);
// A game's name from the title list (GameTDB, in the menu's language),
// else `internal`, the disc header's.
std::string GameDisplayName(const std::string& id, const std::string& internal);
// GameTDB's title list, when one is on the card (downloaded or kept): false
// without a list. With one, `title` gets the name for `id` (6 characters or
// a 4-character WiiWare or Virtual Console code), empty when it has none.
bool GameTitleListed(const std::string& id, std::string& title);
// `id`'s name from the title list already on the card (the menu's
// language, else English, else another loader's list), read for this
// one name and let go: no download and nothing kept, for a start that
// must not wait on the network. Empty when no list has it.
std::string GameTitleOnCard(const std::string& id);
// Reads the title list again (after a language change or a download).
void ReloadTitles();
// The title list the last scan read, without reading or downloading it
// now; null when there is none yet.
const TitleTable* LoadedTitles();
// Names (and sorts) a scanned catalog's games again from the title list.
void RenameGames(ImageCatalog& catalog);
// Whether a cIOS slot holds a launchable (non-stub) title.
bool slot_has_ticket(int slot);

// The cIOS slots to try for an image game, in order. `chosen` (the
// game's or the global setting) alone when set; on automatic, USB Loader
// GX's choice first (riftwii/gxpatches.hpp's gx_pick_cios: the d2x slot
// whose base is the IOS the game asks for), then 249, 250 and 251.
// After the adapter and keyboard preferences below, append the remaining
// installed d2x slots with readable bases (append_d2x_fallbacks): nearest
// to the requested IOS, then by slot number. Unknown bases add nothing.
//
// A Wii U with the GameCube adapter in use (seen in the menu, or the
// setting On) gets a d2x slot on base 58 first: a tester's Wii U showed
// that only base 58 reaches the adapter in a front USB port (IOS 58 and
// d2x 251 base 58 did; 248, 249 base 56 and 250 base 57 did not).
//
// `uses_sd`: the launch reads the SD card while the game runs (mod packs
// or saves there) though the game itself is on the USB drive: GX's rule
// for the SD card applies as for a game on it (d2x bases 56-60 only; a
// tester's Retro Rewind on base 38 failed the card's reset at the start).
//
// `riftwii_adapter`: false when RiftWii's own adapter code stays out of the
// game (CTGP-R started natively drives the adapter itself), so the adapter
// does not move a base-58 slot first (#716).
std::vector<int> image_cios_order(const ImageGame& game, int chosen, bool uses_sd = false,
                                  bool riftwii_adapter = true);

// Automatic channel choices, with SD-capable bases first for a copied NAND
// on SD. The caller adds any explicit player choice before these slots.
std::vector<int> channel_cios_order(const ImageGame& game, const std::string& emu_nand);

// The base IOS of the d2x cIOS in `slot` (its information block), 0 when
// it is not a d2x that could be read, or one older than d2x v11 beta3.
int d2x_base(int slot);

// What `slot`'s information block says: a d2x RiftWii runs games on (v11 or
// newer), something else, or nothing, when it could not be read (or there
// is no cIOS in the slot). d2x_base leaves the unread ones out with the
// rest; the disc copy tells them apart, and tries an unread one.
enum class D2xCheck { D2x, NotD2x, Unread };
D2xCheck slot_d2x_check(int slot);

// Whether the cIOS in `slot` has an information block that was read and
// shows a cIOS that is not d2x (any d2x version is what the channel
// installer tries). False when it could not be read.
bool slot_known_not_d2x(int slot);

// Whether games from the SD card or a USB drive may start on `slot`: false,
// with `why` saying what to install, when its information block shows a
// cIOS that is not d2x or a d2x older than v11 (riftwii/d2xversion.hpp).
// True when the block could not be read.
bool d2x_slot_allowed(int slot, std::string& why);

// The cIOS check for starting `game` (its cIOS `chosen`, 0 automatic), in
// the menu before it closes: the slot the launch will take, or why every
// slot was turned down. Out of date or incomplete when the four slots the
// guide fills (riftwii/d2xversion.hpp, kD2xSetupSlots), and the slot the
// launch takes, are not all on d2x v11 beta3: the game still starts, after
// a reminder that lists `behind`. Always Ok in Dolphin.
struct CiosCheck {
    enum class Verdict { Ok, OutOfDate, Incomplete, Refused };
    Verdict verdict = Verdict::Ok;
    int slot = 0;
    std::vector<D2xSlotStatus> behind;  // when out of date or incomplete
    std::string why;                    // when refused
};
// `riftwii_adapter` as for image_cios_order, so the check looks at the slot
// the launch will take.
CiosCheck image_cios_check(const ImageGame& game, int chosen, bool uses_sd = false, bool riftwii_adapter = true);

// On a Wii U, the d2x slot that reaches the GameCube adapter in any USB
// port, 0 when none is known: the one on base 58; when no slot's base
// can be read (a tester's console, its d2x at revision 65535), a slot
// that sd:/riftwii/usbcheck.txt (Check each cIOS) saw the adapter with;
// else 251, where the vWii d2x installer puts base 58. `why` says which.
int wii_u_adapter_slot(std::string* why = nullptr);

// On a Wii U, whether `game` started with `cios_slot` (0: the launch's
// own order) reaches the GameCube adapter in a front USB port: only a d2x
// whose base was read as 58 and that has a ticket to start it does. A game
// that reads a USB keyboard starts on another slot first, so never.
bool cios_reaches_front_ports(const ImageGame& game, int cios_slot);

// What a launch of `game` reads from its drive before the IOS reload. Called
// once, before the first cIOS slot is tried: a slot that fails has closed the
// menu's USB driver, so the drive could not be read again for the next slot
// (a tester's RVZ on a Wii U failed on IOS249 and never got to IOS251).
// An RVZ's headers go on the SD card, and `rvz_map` gets the disc map that
// places them for d2x; other images carry their own map and leave it empty.
bool prepare_image_launch(const ImageGame& game, D2xFragmentList& rvz_map, std::string& error);
#ifdef RIFTWII_TEST_BUILD
// The same for a game that RiftWii's piece in IOS plays from the card (iosmemory.hpp).
// Nothing can be written there once the piece has it, so this also writes an RVZ's
// group table, which rvz_resident_options then finds as it wants it.
bool prepare_piece_image(const ImageGame& game, D2xFragmentList& rvz_map, std::string& error);
// Once the piece has the card: an RVZ's partitions are read from it from now on. It
// must still be the file that was prepared. Nothing for another image.
bool open_piece_image(const ImageGame& game, std::string& error);
// After a launch that came back, before the card changes hands.
void close_piece_image();
// All of the card that a game's files have, the unused end of their last clusters too:
// an ISO, a WBFS with its .wbf1 and so on, or an RVZ with its headers and group table
// (after prepare_piece_image). Read anew from the card. For the write test.
bool piece_game_files(const ImageGame& game, std::vector<Fragment>& out, std::string& error);
#endif
// The transition after the GUI has stopped. It leaves d2x owning the selected
// image device and remounts SD, so XML and redirect files remain available.
// `rvz_map` is prepare_image_launch's. `storage` is caller-owned memory that
// must outlive d2x configuration and the game boot.
// `block_ios_reload`: d2x keeps its cIOS (and so the virtual disc) when the
// program started next reloads IOS itself (see di::set_ios_reload_block).
bool activate_image_game(const ImageGame& game, const D2xFragmentList& rvz_map, int cios_slot, void*& storage,
                         std::size_t& storage_bytes, const char* log_path, std::string& error,
                         bool block_ios_reload = false);
// For a disc whose packs are on the USB drive while the menu runs a non-d2x
// IOS: reloads the cIOS (`cios_slot`, or 249, then 250, then 251) with the
// same teardown as activate_image_game, and brings the SD card and the log
// back. The game then runs under it (d2x's USB device is read in game).
// `purpose` names what the reload is for in the log.
bool activate_disc_cios(int cios_slot, const char* log_path, std::string& error,
                        const char* purpose = "the packs on the USB drive");
// A GameCube game on the USB drive (wii/launch/gclaunch.hpp): the reload
// into d2x cIOS `cios_slot`, with the same teardown as activate_image_game,
// the SD card and the log back, and d2x's /dev/usb2 opened (ums::Fd), which
// the game's loader reads the image through. The sector at `first_sector`
// must start with `first_bytes` (32 bytes the menu read there), so d2x is
// reading the drive the game was listed from. `log_path` null: the log
// open before the reload is opened again. False with the reason.
bool activate_gamecube_usb(const std::uint8_t* first_bytes, std::uint64_t first_sector, int cios_slot,
                           const char* log_path, std::string& error);
// Whether the last activate_image_game or activate_gamecube_usb failed
// because d2x could not read the game's USB drive (no drive in its port,
// or another drive). The launch tries the next cIOS slot (another d2x
// base can reach another port) and says this failure once at the end,
// naming the slots (riftwii/usbgame.hpp's d2x_usb_slots_summary).
bool d2x_usb_drive_failed();

}  // namespace riftwii::wii

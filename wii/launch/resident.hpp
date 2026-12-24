// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "filedevice.hpp"
#include "riftwii/dol.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/netshare_client.hpp"
#include "riftwii/rvz.hpp"
#include "rt_hook.h"
#include "rtfat.h"

// E2: installs the resident runtime (runtime/resident, embedded as
// riftwii_rt_bin): its code at the top of the MEM1 arena, its data at the
// bottom of the MEM2 arena (built at a staging area at the top and copied
// down by the loader at the jump; riftwii/hook.hpp), after the apploader
// has loaded the DOL and before the jump; the game never sees either
// reservation because the arena fields (0x80000034/0x80003110 lowered,
// 0x80003124 raised) exclude them. Every SDK IPC API function the structural search finds
// (riftwii/symsearch.hpp: the 14 async and sync forms of open, close,
// read, write, seek, ioctl, ioctlv) is diverted to its trampoline;
// IOS_IoctlAsync must be, the rest are skipped with a log line when
// their first instructions cannot be displaced. Those the game does not
// link are absent and need no hook.
namespace riftwii::wii {

// <savegame>: the title's data directory served from a folder of the
// card by the runtime's FAT engine (docs/CONDUCTOR_REVIEW_2.md section
// 24). Needs the card open (sdio_fd) and every present IPC API function
// hooked, or the game could reach NAND behind the redirect.
struct SavegameOptions {
    bool enabled = false;
    bool clone = false;      // the runtime copies the NAND save into the folder before the game's first request
    std::string prefix;      // "/title/<type>/<game id in hex>/data" from the TMD's title id, no trailing slash
    rtfat_volume volume{};   // the card's geometry and the folder's first cluster (wii/storage/sdfile.hpp)
    // Riivolution's "file" device (runtime/rtfs.h), served from the card's
    // root (volume.root_cluster) by the same engine, with or without the
    // save redirect (`volume` is then the root's). Needs what the save
    // redirect needs; when something is missing it is left off with a log
    // line, never failing the launch.
    bool file_device = false;
    // The folders that device only reads: RiftWii's own (rtfs_context).
    std::uint32_t own_folders[RTFS_OWN_FOLDERS] = {};
    // The card log's sector (sd:/riftwii/cardlog.bin, riftwii/cardlog.hpp):
    // where the runtime notes the card's failures. 0: none.
    std::uint32_t cardlog_lba = 0;
};

// <dlc>: the game's downloadable content (Rock Band 3's songs and the
// like) read from a folder of the card. The runtime answers the game's
// /dev/es content requests with that folder's
// private/wii/data/<code>/<NNN>.bin files (runtime/resident/rt_hook.c's
// rtdlc code). Needs Riivolution's "file" device, which serves those
// paths from the card's root, and the card open (sdio_fd).
struct DlcOptions {
    bool enabled = false;
    std::string root;                 // the folder's card path, "" for the card's root (no "sd:")
    std::vector<rtdlc_title> titles;  // the card's titles, as the loader found them
    // Their own TMDs and the card's contents' ones, one after another:
    // each title's TMD is served as the pack ships it, and its card TMD
    // lists only the contents whose files the folder holds.
    std::vector<std::uint8_t> tmd_bytes;
};

// An RVZ game (docs/RVZ.md): the RVZ blob (riftwii_rt_rvz_bin) is
// installed instead and serves every read of the game partition from the
// RVZ on the card. Needs the card open (sdio_fd) and the game's
// IOS_IoctlvAsync.
struct RvzResidentOptions {
    bool enabled = false;
    RvzRuntimeTable table;                     // its entries are in the groups file, not here
    std::vector<rt_rvz_extent> extents;        // the RVZ file on the card
    std::vector<rt_rvz_extent> table_extents;  // the groups file (sd:/riftwii/rvz/<ID>.groups)
    // The RVZ is on the USB drive: d2x's /dev/usb2 handle (wii/storage/umsdev.hpp)
    // and `extents` are its sectors. -1: on the card.
    std::int32_t usb_fd = -1;
    // The RVZ is on a network share (docs/NETSHARES.md): no `extents`; the
    // runtime reads it over the connection in `net`, through its own
    // handle to IOS's /dev/net/ip/top.
    bool on_net = false;
    std::int32_t net_fd = -1;
    netshare::StreamHandle net;
};

// The game's own Reset (riftwii/osrestart.hpp): the runtime takes OSRestart,
// writes the launch request to its sector of the card and starts the
// RiftWii channel. The loader fills everything in; the runtime hooks the
// function only when all of it is there.
struct RestartOptions {
    std::uint32_t os_restart = 0;     // the game's OSRestart (find_os_restart); 0: the Reset is left alone
    std::uint32_t request_lba = 0;    // the card's sector of sd:/riftwii/restart.txt
    std::vector<std::uint8_t> armed;  // that sector as the Reset leaves it: the request, "--launch" first
    std::vector<std::uint8_t> idle;   // as the loader made it, "--idle--" first; put back when the launch is refused
    std::uint64_t title = 0;          // the RiftWii channel
    std::vector<std::uint8_t> view;   // its ticket view (0xD8 bytes)
    bool keep = false;                // test switch: a launch IOS refused leaves the request armed
    // The game's OSReturnToMenu (0: not found). The runtime leaves through
    // it only once Return to RiftWii is patched in (boot.cpp sets that after
    // apply_return_to); until then the channel is launched directly.
    std::uint32_t return_to_menu = 0;
};

struct ResidentOptions {
    bool gecko = false;  // report each DI read over the USB Gecko in slot B
    // The redirect table's content (riftwii/hook.hpp). The table and the
    // MEM bytes are laid out after the blob inside the reservation; SD
    // runs need `sdio_fd`, a /dev/sdio/slot0 fd the loader opened after
    // the IOS reload with the card selected (wii/storage/sdio.hpp), and the game's
    // IOS_IoctlvAsync; DISC runs need the game's IOS_IoctlAsync (always
    // found, it is the hooked one).
    PayloadPieces pieces;
    std::uint64_t table_tag = 0;
    std::int32_t sdio_fd = -1;
    bool sdio_sdhc = false;
    bool sdio_d2x = false;  // sdio_fd is d2x's /dev/sdio/sdhc (d2xsd.hpp)
    std::uint16_t sdio_rca = 0;  // slot0's card address: the savegame engine waits out each write with CMD13
    // USB runs (packs on the USB drive) need d2x's /dev/usb2, opened and
    // started by the loader (umsdev.hpp).
    std::int32_t usb_fd = -1;
    // E5: first word offset of the virtual window, 0 = none. Reads at or
    // above it never reach the drive with their offset.
    std::uint32_t virtual_start_words = 0;
    // The lowest MEM1 address the code may take: above this loader and the
    // apploader image, which the game reclaims only after it starts.
    std::uint32_t mem1_floor = 0;
    // Non-zero: the code goes to MEM2 with the data and each hooked function
    // jumps there through a 16-byte veneer written from this MEM1 address
    // (RT_IPC_ENTRIES of them at most), so the MEM1 arena stays whole.
    std::uint32_t mem1_veneers = 0;
    // Data at MEM2's top, its end lowered; code stays in MEM1 unless
    // mem1_veneers or veneers_at_arena_top moves it to MEM2 as well
    // (riftwii/hook.hpp plan_resident_placement mem2_top).
    bool mem2_top = false;
    // A game may own memory below this address regardless of its arena start.
    std::uint32_t mem2_floor = 0;
    // Active plugin arena [lo, hi) in MEM2 (wiinet during a Wii netplay launch):
    // staged resident data stays clear of it.
    std::uint32_t plugin_arena_lo = 0;
    std::uint32_t plugin_arena_hi = 0;
    // Instead of mem1_veneers: the code goes to MEM2 with the data and its
    // veneers to the MEM1 arena's top, where the code would have been
    // (kResidentArenaTopVeneerBytes; game_needs_runtime_code_in_mem2). The
    // code handler's list room stays the cheats', and OSRestart gets a
    // veneer of its own after the IPC functions', so the Reset still goes
    // through the runtime.
    bool veneers_at_arena_top = false;
    SavegameOptions savegame;
    DlcOptions dlc;
    RvzResidentOptions rvz;
    // The game is an image without a retail BCA: the runtime answers
    // DVDLowReadDiskBca with one (RT_FLAG_BCA).
    bool retail_bca = false;
    RestartOptions restart;
};

// The veneers' room at the MEM1 arena's top (veneers_at_arena_top): one per
// IPC function the runtime can hook, then OSRestart's.
constexpr std::uint32_t kResidentArenaTopVeneerBytes = (RT_IPC_ENTRIES + 1) * 16;

struct ResidentInstall {
    std::uint32_t code_base = 0;        // the blob, at the top of the MEM1 arena (or in MEM2 with veneers)
    std::uint32_t code_bytes = 0;
    std::uint32_t veneer_base = 0;      // veneers_at_arena_top: their room in MEM1, 0 when none
    std::uint32_t veneer_bytes = 0;
    std::uint32_t old_arena1_hi = 0;    // the MEM1 arena end as the apploader left it (below the BI2 and FST)
    std::uint32_t new_arena1_hi = 0;    // to be stored at 0x80000034 and 0x80003110 (== code_base)
    std::uint32_t data_base = 0;        // payload and buffers at the bottom of the MEM2 arena, 0 when none
    std::uint32_t data_bytes = 0;
    std::uint32_t stage_base = 0;       // where they are built; copied to data_base last of all
    std::uint32_t old_arena2_lo = 0;
    std::uint32_t new_arena2_lo = 0;    // to be written to 0x80003124 after the low-memory flush
    std::uint32_t new_arena2_hi = 0;    // to be written to 0x80003128, 0 when it stays (mem2_top)
    std::uint32_t ioctl_async = 0;    // hooked function
    std::uint32_t ioctlv_async = 0;   // found, not hooked (0 if unknown)
    // What calls into the game's IOS without passing the runtime: the
    // replay slot of a hooked function, else the function (0 if absent).
    std::uint32_t ioctl_async_original = 0;
    std::uint32_t ioctlv_async_original = 0;
    // The same for every SDK entry (RT_IPC_ASYNC / RT_IPC_SYNC order).
    std::array<std::uint32_t, RT_IPC_ENTRIES> originals{};
    // The SDK entries themselves as found (0: not found), same order:
    // once hooked, a later search no longer recognises them.
    std::array<std::uint32_t, RT_IPC_ENTRIES> entries{};
    std::uint32_t table = 0;          // redirect table address, 0 when there are no replacements
    std::uint32_t payload_bytes = 0;
    std::uint32_t bounce_bytes = 0;   // SD bounce buffers after the payload, 0 without SD replacements
    unsigned hooked = 0;              // SDK IPC API functions diverted (1 = only IOS_IoctlAsync)
    // Exactly the SDK entry addresses overwritten with 16-byte trampolines.
    // Entries after `hook_site_count` are zero.
    std::array<std::uint32_t, RT_IPC_ENTRIES> hook_sites{};
    unsigned hook_site_count = 0;
    std::uint32_t fs_state = 0;       // the savegame state block, 0 when not redirected
    std::uint32_t context_now = 0;    // the blob's rt_context where it is built now (staged or in place)
    std::uint32_t rvz_state = 0;      // struct rt_rvz_state, 0 when not an RVZ game
    bool restart_hooked = false;      // OSRestart goes to the runtime, which starts the game again through RiftWii
};

// The MEM1 arena end the game's OSInit will take (0x34, else the FST
// address), below the BI2 when the apploader put it there.
std::uint32_t game_arena1_hi();

// Whether install_resident will be able to hook `os_restart` for the
// game's own Reset: the checks it makes on the game's code (IOS_Ioctlv
// found and hookable, OSRestart's first word movable), made earlier, while
// boot.log is still open, so the log can say what the Reset will do.
// `why` says what is missing when it cannot.
bool resident_can_hook_restart(const DolHeader& dol, std::uint32_t os_restart, std::string& why);

// `dol` describes the sections the apploader has already loaded; the text
// sections are searched in place. Report the file device check to the caller
// before writing the blob or changing the game's code, so it can ask and cancel.
bool install_resident(const DolHeader& dol, const ResidentOptions& options, ResidentInstall& out,
                      std::string& error, const FileDeviceConfirmation& confirm_file_device);

}  // namespace riftwii::wii

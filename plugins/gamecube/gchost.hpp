// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <gctypes.h>

#include <cstddef>
#include <cstdint>
#include <array>
#include <memory>
#include <string>
#include <vector>

#include "riftwii/fat32.hpp"
#include "riftwii/gcoverlay.hpp"
#include "riftwii/patch.hpp"
#include "riftwii/plugin_api.h"
#include "riftwii/rvz.hpp"
#include "rwpruntime.hpp"

// What the GameCube loader (gcnative.cpp) had from the DOL before it moved
// into the gamecube plugin, now from the request (gcentry.cpp) and
// RiftWii's table (gchost.cpp). The helpers keep the names and C++
// signatures the moved code calls, so the move changes as few of its
// lines as it can; each is RiftWii's own function behind the table.
namespace riftwii::wii {

// The game, as the DOL's GcImage (wii/launch/gclaunch.hpp) described it.
struct GcImage {
    std::string path;  // sd:/games/.../game.iso, or game.rvz; usb:/games/... on the USB drive
    std::string id;    // ID6 from its header
    bool rvz = false;  // the image is an RVZ
    // d2x's /dev/usb2 the launch opened (-1: nothing is read from the USB
    // drive), and, for an image on the drive, the file's pieces in the
    // drive's sectors with its size (none: the image is on the SD card;
    // its packs may still be on the drive).
    std::int32_t usb_fd = -1;
    std::vector<Fragment> usb_fragments;
    std::uint64_t usb_bytes = 0;
    bool real_card = false;
    bool real_card_b = false;  // slot B's physical card beside the emulated one in slot A
    bool real_card_b_as_a = false;  // slot B's physical card as the game's slot A (gc_card.h's real_slot_b)
    std::array<std::uint8_t, 12> real_card_flash_id{};
    bool card_on_usb = false;
    std::string external_card_path;
    const std::uint8_t* external_card = nullptr;
    std::uint32_t external_card_bytes = 0;
    const rwp_fragment* card_fragments = nullptr;  // borrowed from the launch request
    std::uint32_t card_fragment_count = 0;
    bool shared_card = false;
    std::string card_path{};  // the emulated card's file (own, shared or named; the request's card_path), "" by the ID
    bool drive_timing = true;
    bool progressive = false;
    bool line240 = false;  // 240p (rwp_gc_launch's line240)
    bool widescreen = false;
    int language = -1;
    bool sharp = false;
    bool sixty_hz = false;
    std::uint32_t tv_signal = 0;  // RWP_TV_NTSC, RWP_TV_PAL or RWP_TV_EURGB60 (rwp_gc_launch's tv_signal)
    std::uint32_t vi_width = 0;
    bool screen_offset_set = false;  // the game is told screen_offset as the console's screen position
    int screen_offset = 0;
    std::uint32_t volume_boost_db = 0;  // Volume boost: 0, 3 or 6 dB (runtime/gc/gc_volume.h)
    // A switch to another program on the disc (rwp_gc_launch's exec).
    bool exec = false;
    std::uint32_t exec_dol = 0;
    std::uint32_t exec_restart = 0;
    std::vector<std::string> exec_args;
    // A game packed in a TGC image on the disc (rwp_gc_launch's tgc_offset).
    std::uint32_t tgc_offset = 0;
    // A two-disc game's second disc (rwp_gc_launch's disc2_*): its path,
    // empty for one disc, and on the USB drive its pieces and size.
    std::string disc2_path;
    std::vector<Fragment> disc2_usb_fragments;
    std::uint64_t disc2_usb_bytes = 0;
};

// What the launch read from the settings, the launch's extras, the crash
// screen and the way back in the DOL (riftwii/plugin_gamecube.h).
struct GcLaunchExtras {
    bool rumble_off = false;
    bool leave_home_only = false;  // Settings > Leaving a game: HOME only, the button combo leaves nothing
    bool in_dolphin = false;
    std::vector<std::uint8_t> cheat_gct;
    std::size_t cheat_count = 0;
    // The packs' <memory> patches (rwp_gc_launch's pack_memory).
    std::vector<MemoryPatch> pack_memory;
    bool code_build_codes = false;
    const std::uint8_t* code_handler = nullptr;
    std::size_t code_handler_bytes = 0;
    const std::uint8_t* crash_screen = nullptr;
    std::size_t crash_screen_bytes = 0;
    bool crash_screen_way_back = false;
    // The GameCube adapter's handle (-1: none), HID version, v5 device id.
    std::int32_t adapter_fd = -1;
    std::uint32_t adapter_version = 0;
    std::int32_t adapter_dev = -1;
    std::int32_t ven_fd = -1;  // /dev/usb/ven for Xbox 360 pads, -1: none
    bool adapter_rumble = false;
    const void* hid_catalog = nullptr;
    // The controllers' calibrations (runtime/rtpadcal.h's rtpadcal_table),
    // nullptr: none stored.
    const void* pad_calibration = nullptr;
    u64 way_back_title = 0;  // 0: none
    const void* way_back_view = nullptr;
    std::size_t way_back_view_bytes = 0;
    // Broadband Adapter LAN transport (runtime/gc/gc_bbanet.h).
    std::int32_t bba_socket = -1;
    std::int32_t bba_net_fd = -1;
    std::uint32_t bba_ip = 0;
    std::uint32_t bba_broadcast_ip = 0;
    std::array<std::uint8_t, 6> bba_mac{0x00, 0x09, 0xBF, 0x52, 0x57, 0x01};
    bool bba_mac_set = false;
    bool bba_active = false;
    std::uint32_t bba_peer_port = 0;  // 0: RiftWii's LAN port
    std::uint32_t netplay_role = 0, netplay_delay = 0, netplay_jitter = 0;
    std::uint32_t (*sync_card)(std::uint8_t*, std::uint32_t, const std::uint8_t*, std::uint32_t*) = nullptr;
    std::uint32_t bba_mode = 0;       // RWP_GC_LAN_*
    std::uint32_t bba_host_ip = 0;
    std::uint32_t bba_local_port = 0;
    std::uint32_t bba_netmask = 0;    // LAN mode; 0: any source
    std::array<std::uint8_t, 8> bba_proof_key{};
};

// Starts the game (gcnative.cpp). Returns only on failure.
// `error_code`, when given, is set to an RWP_GC_ERROR_* value for the
// failures the DOL acts on (plugin_gamecube.h).
bool LaunchGcNative(const GcImage& image, const GcOverlayPlan* pack, const GcLaunchExtras& extras,
                    std::string& error, std::uint32_t* error_code = nullptr);

// ---- RiftWii's functions the loader calls, on the table ----

// A line in boot.log, as the DOL's logf writes it.
void logf(const char* format, ...) __attribute__((format(printf, 1, 2)));
// Ends the log file (before the SD card is handed over).
void LogClose();
// An SD file's sectors (wii/storage/sdfile.hpp).
bool resolve_sd_file(const std::string& sd_path, Fat32File& out, std::string& error,
                     std::uint32_t max_pieces = UINT32_MAX);
// After a file was written through the mount (sdfile.hpp).
void forget_sd_layout();
// The SD card let go by the file system and opened for the game.
bool hand_over_sd_card(rwp_sd_card& card, std::string& error);
// Data written for a DMA out to memory, and code written made runnable
// (libogc's DCFlushRange and ICInvalidateRange; the latter flushes too).
inline void DCFlushRange(void* start, u32 bytes) { plugin::host().flush_range(start, bytes); }
inline void ICInvalidateRange(void* start, u32 bytes) { plugin::host().sync_code(start, bytes); }
// The time base, as libogc's gettime reads it (its header would bring all
// of libogc's inline functions, which call into libogc): the upper half
// read again until it did not change between the two reads.
inline u64 gettime() {
    u32 upper = 0;
    u32 lower = 0;
    u32 again = 0;
    do {
        asm volatile("mftbu %0" : "=r"(upper));
        asm volatile("mftb %0" : "=r"(lower));
        asm volatile("mftbu %0" : "=r"(again));
    } while (upper != again);
    return (static_cast<u64>(upper) << 32) | lower;
}

// The game's disc, as the DOL's OpenGcDisc opened it: the file itself
// (from the SD card, or from the USB drive through the host's usb_read),
// or for an RVZ the disc it holds, then also in `rvz_disc` (the plugin has
// no RTTI to tell the two apart afterwards).
bool open_gc_disc(const GcImage& image, std::unique_ptr<ByteSource>& out, const RvzDiscSource*& rvz_disc,
                  std::string& error);

// False, with `error`, when the plugin's own code lies within one arena's
// size of [start, end): a launch that writes there would overwrite the
// code doing it (docs/PLUGINS.md, "Stage (b)").
bool plugin_clear_of(std::uint32_t start, std::uint32_t end, std::string& error);

}  // namespace riftwii::wii

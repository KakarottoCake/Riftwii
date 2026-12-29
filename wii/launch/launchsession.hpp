// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "boot.hpp"
#include "modplan.hpp"
#include "riftwii/launch.hpp"
#include "usbcatalog.hpp"

namespace riftwii::wii {

class PadsPluginForLaunch;

// After a launch with d2x's IOS reload block failed: without clearing it,
// every later IOS reload (the menu's own) would land in the cIOS instead.
void ClearIosReloadBlock(std::string& error);

// After a launch that left the SD card to d2x's FAT module (the emulation
// on, or a module that would not let go) came back failed: the module lets
// go and libfat and boot.log have the card again (release_d2x_saves), so
// the failure reaches boot.log and the menu gets its card. The USB drive's
// emulation (#487) is let go the same way. Nothing when neither is held.
void TakeCardBackFromD2x();

// A compile's warnings and notes for the log.
void LogCompileNotes(const CompiledMod& mod);

// Shared state for one session: the probe and, lazily, the layout.
struct Session {
    LaunchSource source;
    DiscProbe probe;
    bool probed = false;
    OpenedPartition partition;
    bool laid_out = false;
    void* frag_storage = nullptr;
    std::size_t frag_storage_bytes = 0;
    const char* log_path = nullptr;
    // A pack is on the USB drive: d2x's USB device is opened before the
    // probe opens the game partition, after which d2x refuses to open it.
    bool usb_packs = false;
    // The disc's launch moved to a d2x cIOS for those packs: keep it.
    bool on_cios = false;
    // A game image is kept as the disc for a program that reloads IOS
    // itself (a Homebrew app stand-in): d2x blocks those reloads.
    bool block_ios_reload = false;
#ifdef RIFTWII_TEST_BUILD
    // The game is played from the card by RiftWii's piece in IOS
    // (iosmemory.hpp), without a cIOS.
    bool from_ios_piece = false;
    // Sets that for a game on the card once iosmemory's piece runs. False, with the
    // reason, when that can't play it. Before ensure_probe.
    bool use_ios_piece(std::string& error);
#endif

    // Set when the session hands a Homebrew Channel app the d2x setup and
    // its reload block, which must outlive this session.
    bool keep_reload_block = false;

    explicit Session(const LaunchSource& launch_source = LaunchSource(), const char* active_log = nullptr)
        : source(launch_source), log_path(active_log) {
        ForgetGcPortCheck();  // each launch looks at the GameCube ports once
    }

    // A launch that comes back failed: d2x's IOS reload block (set for
    // every USB/SD game) would send the menu's later IOS reloads, and the
    // next game's, into this cIOS.
    ~Session();

    // Saves on the game's page (RiftWii's own folder, not a pack's): the
    // folder, whether the Wii's save is copied in, and whether d2x's NAND
    // emulation keeps them (set by ensure_probe).
    std::string own_saves_dir;
    bool own_saves_clone = false;
    bool own_saves_clone_empty = false;
    bool d2x_saves = false;
    // The shared emulated NAND kept whole, the Wii's settings and Miis too
    // (Settings > Games > Emulated NAND keeps, #487): d2x's full mode.
    bool own_saves_whole = false;
    // The folder is on the USB drive (#487): only d2x's NAND emulation can
    // keep it, at this partition of the drive (usb_d2x_nand_partition).
    bool own_saves_on_usb = false;
    std::int32_t own_saves_usb_partition = -1;
    // The pads plugin, loaded before d2x's NAND emulation takes the SD card
    // (ensure_probe), so boot_game's own load finds it already in memory.
    // Shut down with the session when the launch comes back.
    std::shared_ptr<PadsPluginForLaunch> pads_plugin;
    // CTGP-R started natively: no pads plugin at all. CTGP-R takes none of
    // RiftWii's in-game extras, and the ctgpr plugin, loaded after the
    // probe, needs the plugin arena (a Wii's launch stopped with both in it).
    bool ctgpr_native = false;
    // The game reads the SD card as it runs (packs, saves): the cIOS
    // choice keeps to the bases that reach it (image_cios_order).
    bool sd_in_use = false;
    // RiftWii itself still needs the SD card after the probe, while the
    // game would be loading and running: packs on the card (compiled after
    // the probe, read by the runtime in the game) or a code build. d2x's
    // NAND emulation then stays off and RiftWii's own save code keeps the
    // save, so the card never has two file systems writing to it.
    bool sd_after_probe = false;

    // Opens the game image (or the disc) and probes it; false with `error`.
    bool ensure_probe(std::string& error);
    // The probe, then the partition's file table.
    bool ensure_layout(std::string& error);
    void open_usb_for_packs();
    // Reads the game's image as the disc it stands in for, and checks that it is the picked game.
    bool probe_image(std::string& error);
};

}  // namespace riftwii::wii

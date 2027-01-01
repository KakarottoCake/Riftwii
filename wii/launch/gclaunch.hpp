// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "riftwii/launch.hpp"
#include "riftwii/netplaypacks.hpp"
#include "riftwii/patch.hpp"
#include "usbcatalog.hpp"

// GameCube games on the SD card or a USB drive, started in Wii mode by
// RiftWii's own loader (gcplugin.hpp, the gamecube plugin). One on the
// USB drive runs under a d2x cIOS, whose USB device the game's loader
// reads it through; its memory cards stay on the SD card. Patch-only mods (gcpatch.hpp) are listed as the
// game they make. Packs are applied without touching the image: their
// files are served from a window past its end (riftwii/gcoverlay.hpp).
namespace riftwii::wii {

struct GcImage {
    std::string path;  // an ISO, GCM or RVZ on sd:/ or usb:/; loose or in a game folder
    std::string id;    // ID6 from its header
    std::string patch_source;  // set: `path` is a patch (gcpatch.hpp) to make the game from this original
    bool real_card = false;
    bool real_card_b = false;  // this game's own card in slot A, the real card in slot B passed through
    bool real_card_b_as_a = false;  // the real card in slot B as the game's slot A (gc_card.h's real_slot_b)
    std::string external_card_path{};
    std::vector<std::uint8_t> external_card{};
    std::vector<Fragment> card_fragments{};
    bool shared_card = false;  // the memory card is the shared one, not the game's own (the Memory card option)
    // The emulated card's file in slot A when RiftWii keeps it (the game's
    // own, the shared one or a named one: riftwii/gccard.hpp's
    // gc_card_file); "" for the real cards and other loaders' cards.
    std::string card_path{};
    bool drive_timing = true;  // reads take a GameCube drive's time (the game's Loading speed option)
    bool progressive = false;  // 480p (the game's 480p picture option)
    bool line240 = false;      // 240p (that option's 240p, or Settings' Video mode on Default)
    bool widescreen = false;   // 3D drawn for 16:9 (its Widescreen option)
    int language = -1;         // the SRAM language the game reads (its Game language option); -1: the console's
    bool sharp = false;        // every line copied without the game's blur (its Sharper picture option)
    bool sixty_hz = false;     // a European game told the TV takes 60 Hz (its Game speed option)
    std::uint32_t tv_signal = 0;  // RWP_TV_NTSC, RWP_TV_PAL or RWP_TV_EURGB60 (riftwii/launch.hpp's gc_tv_signal)
    std::uint32_t vi_width = 0;  // its Picture width, as the blob takes it (riftwii/gcvideo.hpp); 0: the game's own
    bool screen_offset_set = false;  // the game is told the Wii's screen position
    int screen_offset = 0;           // that position, -32 to 32 (the Wii's IPL.DH)
    std::uint32_t volume_boost_db = 0;  // its Volume boost: 0, 3 or 6 dB louder
    bool save_states = false;           // its Save states: L, R, Z and Up or Down in the game
    std::string lan_mode = "off";       // "off", "lan", "host" or "join" (the game's LAN play option)
    std::string lan_host{};             // host IPv4 or host name (optional :port), or a room code, for "join"
    std::uint8_t disc_rev = 0;          // the header's revision byte, once the launch has read it
    // On the USB drive: the d2x slot picked for the game (0: RiftWii's
    // choice), and, once the launch has found them, the file's pieces in
    // the drive's sectors with its size (the request's usb_fragments).
    int cios_slot = 0;
    std::string cios_note{};  // where cios_slot comes from, for the log (cios_choice_note)
    std::vector<Fragment> usb_fragments{};
    std::uint64_t usb_bytes = 0;
    // The launch reloaded into d2x and opened its USB device: for an image
    // or a pack on the USB drive (the request's usb_fd).
    bool usb_in_use = false;
    // A switch to another program on the disc, which the game asked for
    // last time (headless.cpp's exec.txt): that program's offset on the
    // disc (0: the disc's own), the restart code and the arguments it gets.
    bool exec = false;
    std::uint32_t exec_dol = 0;
    std::uint32_t exec_restart = 0;
    std::vector<std::string> exec_args{};
    // A game packed in a TGC image on the disc, which a bonus disc's menu
    // started last time (headless.cpp's exec.txt, gc_tgc=): the TGC file's
    // offset on the disc; 0: the disc's own program.
    std::uint32_t tgc_offset = 0;
    // A two-disc game's second disc, found beside `path` at the launch
    // (same game ID, disc number 1): its path, empty for a game of one
    // disc, and on the USB drive its pieces and size (found with the
    // image's own before the reload into d2x).
    std::string disc2_path{};
    // The packs' <memory> patches, their valuefiles read (plan_gc_packs):
    // the plugin writes them into the game just before it starts.
    std::vector<MemoryPatch> pack_memory{};
    // For netplay's pack check (riftwii/netplaypacks.hpp): the packs and
    // choices this launch applies, each with its XML's fingerprint.
    NetPackList netplay_packs{};
    // And the patched files' paths and sizes (plan_gc_packs).
    std::uint32_t netplay_files = 2166136261u;
    std::vector<Fragment> disc2_usb_fragments{};
    std::uint64_t disc2_usb_bytes = 0;
};

// Whether the image at `path` is on the USB drive ("usb:/...").
bool GcImageOnUsb(const std::string& path);

// A GameCube image whose ID starts with `game`, or the image at `path`
// when given. The same folders and duplicate rules as the menu scan.
bool FindGcImage(const std::string& game, const std::string& path, GcImage& out);

// GameCube images in sd:/games and sd:/wbfs, loose or one folder down,
// plus custom game_folders and any other top folder whose game folders
// hold a Nintendont-named image (game1/<game>/game.iso), for the game
// list: opened (header read), never needing d2x. A folder copy takes
// precedence over a loose duplicate.
// An RVZ carries
// check_rvz's verdict (refused ones are listed, and say why at Start).
// The .ciso files beside them, which RiftWii does not play, are noted in
// `ciso` when given (the same walk, so the card is not read twice).
// `card`: the SD scan's view of the card (scan_sd_games), whose folder
// listings it reuses when it is the same volume.
void ScanGcImages(std::vector<ImageGame>& out, CisoFinds* ciso = nullptr, const ImageVolume* card = nullptr,
                  bool (*stop)() = nullptr);

// The same on the USB drive, through the menu's
// view of the drive (usbcatalog.hpp): listed beside its Wii games.
void ScanUsbGcImages(std::vector<ImageGame>& out, CisoFinds* ciso = nullptr, bool (*stop)() = nullptr);
// Whether the image at `path` is an RVZ (by its name, as the scan lists it).
bool GcImageIsRvz(const std::string& path);
// A disc or patch header of at least 0x60 bytes. An unsafe ID leaves the game unchanged.
bool DecodeGcImageHeader(const std::uint8_t* head, ImageGame& game);
// The ID, revision, disc number and title in the header of the GameCube
// image at `path` (sd:/ or usb:/), into `game`, and for an RVZ whether it
// plays. False when it cannot be read or is not a GameCube image.
bool ReadGcImageHeader(const std::string& path, ImageGame& game);

// The disc of the GameCube image at `path` as its bytes: the file itself,
// or for an RVZ the disc it holds (riftwii/rvz.hpp's RvzDiscSource).
bool OpenGcDisc(const std::string& path, std::unique_ptr<ByteSource>& out, std::string& error);

// What a GameCube game's "global" options follow now: Settings' aspect
// and game language, and the Wii's own TV, 480p and language settings.
GcConsoleSettings GcConsoleNow();

// Starts the game (prepared from its patch first, when it is one) with
// the packs, in order, each with the choices picked over its defaults
// (none: the game as it is). Savegame patches stop the launch.
// Returns only on failure.
bool LaunchGcGame(const GcImage& image, const std::vector<PackageChoices>& packages, std::string& error);

}  // namespace riftwii::wii

/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef RIFTWII_PLUGIN_GAMECUBE_H
#define RIFTWII_PLUGIN_GAMECUBE_H

/* What RiftWii hands the gamecube plugin's launch (docs/PLUGINS.md,
 * "Stage (b)"): one GameCube game to start, with everything the launch
 * used to read from the menu's C++ (Settings, the launch's extras, the
 * crash screen, the way back) already looked up, as plain C. The DOL
 * fills it (wii/launch/gcplugin.cpp), the plugin reads it
 * (plugins/gamecube/gcentry.cpp); riftwii/gcrequest.hpp packs and unpacks
 * the packs' plan. Every pointer stays valid until launch returns. */

#include <stdint.h>

#include "riftwii/plugin_api.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One piece of the packs' window (riftwii/gcoverlay.hpp's
 * GcOverlayPlan::Entry): kind is RWP_GC_PIECE_*. */
typedef struct rwp_gc_pack_entry {
    uint64_t vstart;
    uint64_t length;
    uint64_t source; /* image: a byte offset in the image; device: a 512-byte sector */
    uint32_t kind;
    uint32_t skip;   /* device: bytes into sector `source` */
} rwp_gc_pack_entry;

/* rwp_gc_launch's real_card. A: slot A is the physical card, with no
 * emulated card. B: the emulated card in slot A, and slot B's physical
 * card, which the loader never takes over, with its ID in SRAM. B_AS_A:
 * slot B's physical card is the game's slot A (runtime/gc/gc_card.h's
 * real_slot_b), its ID in SRAM's slot A, and slot B looks empty. */
#define RWP_GC_REAL_CARD_NONE 0u
#define RWP_GC_REAL_CARD_A 1u
#define RWP_GC_REAL_CARD_B 2u
#define RWP_GC_REAL_CARD_B_AS_A 3u

#define RWP_GC_PIECE_IMAGE 0u
#define RWP_GC_PIECE_DEVICE 1u
#define RWP_GC_PIECE_ZERO 2u
#define RWP_GC_PIECE_USB 3u    /* `source` is a 512-byte sector of the USB drive */

/* The way back (wii/launch/gcplugin.hpp's GcWayBack): kind. */
#define RWP_GC_WAY_BACK_NONE 0u
#define RWP_GC_WAY_BACK_CHANNEL 1u
#define RWP_GC_WAY_BACK_WII_MENU 2u
#define RWP_GC_WAY_BACK_HBC 3u

typedef struct rwp_gc_launch {
    uint32_t size; /* sizeof(rwp_gc_launch) as the DOL built it */

    /* The game (wii/launch/gclaunch.hpp's GcImage). */
    const char* path;      /* sd:/games/.../game.iso, or .rvz */
    const char* id;        /* its ID6 */
    uint32_t is_rvz;       /* the image is an RVZ (by its name, as the list says) */
    uint32_t real_card;    /* RWP_GC_REAL_CARD_*: which slot's physical card the game uses */
    uint8_t real_card_flash_id[12]; /* that card's verified header ID, never an SD image's */
    const uint8_t* external_card;
    uint32_t external_card_bytes;
    uint32_t card_on_usb;
    const rwp_fragment* card_fragments;
    uint32_t card_fragment_count;
    uint32_t shared_card;  /* the shared memory card, not the game's own */
    const char* card_path; /* the emulated card's file (own, shared or named card); NULL: by the ID and shared_card */
    uint32_t drive_timing; /* reads take a GameCube drive's time */
    uint32_t progressive;  /* 480p */
    uint32_t line240;      /* 240p: every other line of whole 480-line pictures, progressive (never with 480p) */
    uint32_t widescreen;   /* 3D drawn for 16:9 */
    uint32_t sharp;        /* the sharper picture */
    uint32_t sixty_hz;     /* a European game told the TV takes 60 Hz */
    int32_t language;      /* the SRAM language the game is told; -1 the console's */
    uint32_t vi_width;     /* the picture width (riftwii/gcvideo.hpp); 0 the game's own */
    uint32_t screen_offset_set; /* the game is told screen_offset as the console's screen position */
    int32_t screen_offset;      /* the Wii's screen position (-32 to 32), as the SRAM's byte 0x10 */
    uint32_t volume_boost_db;   /* 0, 3 or 6: the game's sound made that much louder (runtime/gc/gc_volume.h) */
    /* An image on the USB drive (path "usb:/..."): d2x's /dev/usb2, open
     * under the d2x cIOS the launch reloaded into (-1: the image is on
     * the SD card), and the image file's pieces in the drive's 512-byte
     * sectors, in the order of its bytes, with its size. */
    int32_t usb_fd;
    const rwp_fragment* usb_fragments;
    uint32_t usb_fragment_count;
    uint64_t usb_file_bytes;

    /* The packs' plan (riftwii/gcoverlay.hpp's GcOverlayPlan); pack_fst
     * NULL when the game has no packs. */
    const uint8_t* pack_fst;
    uint32_t pack_fst_bytes;
    const uint8_t* pack_header; /* disc header bytes 0x420-0x440 */
    uint32_t pack_header_bytes;
    uint64_t pack_fst_offset;
    const rwp_gc_pack_entry* pack_entries;
    uint32_t pack_entry_count;
    /* The packs' <memory> patches, valuefiles already read, as
     * riftwii/gcrequest.hpp's gc_memory_to_bytes lays them out: written
     * into the game just before it starts. NULL: none. */
    const uint8_t* pack_memory;
    uint32_t pack_memory_bytes;
    uint32_t pack_memory_count;

    /* What the launch reads from the settings and the launch's extras
     * (wii/launch/boot.hpp's LaunchExtras), as they are now. */
    uint32_t rumble_off;       /* Wii Remote rumble off */
    uint32_t leave_home_only;  /* only HOME leaves the game: L, R, Z and Start held do not */
    uint32_t in_dolphin;       /* running in Dolphin, not on a Wii */
    const uint8_t* cheat_gct;  /* the code list; NULL: no cheats */
    uint32_t cheat_gct_bytes;
    uint32_t cheat_count;
    uint32_t code_build_codes; /* a code build's own codes were picked (not for GameCube games) */
    const uint8_t* code_handler; /* the Gecko code handler (codehandleronly.bin) */
    uint32_t code_handler_bytes;

    /* The crash screen the menu made (gc_crash.h's layout); NULL: none. */
    const uint8_t* crash_screen;
    uint32_t crash_screen_bytes;
    uint32_t crash_screen_way_back; /* its hint promises HOME or A goes back */

    /* The GameCube adapter for Wii U (runtime/gc/gc_gcad.h): the
     * /dev/usb/hid handle the menu opened for the game (-1: no adapter),
     * its HID version (4 or 5), the adapter's v5 device id from the USB
     * list (-1: none), and whether the game's rumble reaches it. */
    int32_t adapter_fd;
    uint32_t adapter_version;
    int32_t adapter_dev;
    uint32_t adapter_rumble;
    const void* hid_catalog; /* fixed-size loader-compiled controller mappings */
    uint32_t hid_catalog_bytes;
    int32_t ven_fd;          /* /dev/usb/ven for wired Xbox 360 pads, -1: none */

    /* What holding HOME goes to: the title and its first ticket view
     * (libogc's tikview, 32-byte aligned), or kind NONE. */
    uint64_t way_back_title;
    uint32_t way_back_kind;
    const void* way_back_view;
    uint32_t way_back_view_bytes;

    /* A switch to another program on the disc, carried out by starting
     * the image again (runtime/gc's gc_on_boot_dol, exec.txt): exec set,
     * the program's offset on the disc (0: the disc's own), the restart
     * code the game passed, and its arguments, exec_arg_count strings one
     * after another, each ending in a NUL. */
    uint32_t exec;
    uint32_t exec_dol;
    uint32_t exec_restart;
    const char* exec_args;
    uint32_t exec_args_bytes;
    uint32_t exec_arg_count;

    /* A game packed in a TGC image on the disc, which a bonus disc's menu
     * started (runtime/gc's gc_on_tgc_read, exec.txt's gc_tgc): the TGC
     * file's offset on the disc; 0: the disc's own program. */
    uint32_t tgc_offset;

    /* A two-disc game's second disc (runtime/gc/gc_disc.h), found beside
     * `path` with the same game ID: its path, NULL for a game of one disc;
     * on the USB drive, its pieces and size as for the image above. The
     * plugin checks its header again and goes on without it when it does
     * not fit, so the game still starts. */
    const char* disc2_path;
    const rwp_fragment* disc2_usb_fragments;
    uint32_t disc2_usb_fragment_count;
    uint64_t disc2_usb_file_bytes;

    /* The GameCube controllers' calibrations (Settings > Controllers >
     * Calibrate a GameCube controller): runtime/rtpadcal.h's
     * rtpadcal_table, which the loader puts in MEM2 for the game's pad
     * hooks. NULL and 0: none stored, and the game changes nothing. */
    const void* pad_calibration;
    uint32_t pad_calibration_bytes;

    /* The colour signal the video encoder is handed over in, RWP_TV_NTSC,
     * RWP_TV_PAL or RWP_TV_EURGB60 (riftwii/launch.hpp's gc_tv_signal).
     * 480p turns NTSC into RWP_TV_NTSC_480P in the plugin. */
    uint32_t tv_signal;

    /* GameCube Broadband Adapter LAN transport (runtime/gc/gc_bbanet.h,
     * docs/GCNET.md stages 3-4). bba_socket and bba_net_fd are -1 when no
     * LAN socket was opened (adapter off, or network setup failed so
     * stage 2 drops frames). */
    int32_t bba_socket;
    int32_t bba_net_fd;
    uint32_t bba_ip;
    uint32_t bba_broadcast_ip;
    uint8_t bba_mac[6];
    uint8_t bba_mac_set; /* 1 when bba_mac was filled by the DOL */
    uint8_t bba_active;  /* 1 when Broadband Adapter should be attached */
    /* The UDP port frames are sent to (0: RiftWii's LAN port). Only a test
     * build's switch file changes it, or Join's host :port. */
    uint32_t bba_peer_port;
    /* Exchange the staged netplay card before the SD handoff. */
    uint32_t netplay_role, netplay_delay, netplay_jitter;
    uint32_t (*sync_card)(uint8_t* card, uint32_t bytes, const uint8_t* disc, uint32_t* options);
    uint32_t bba_mode;       /* RWP_GC_LAN_* */
    uint32_t bba_host_ip;    /* resolved host IPv4 when joining over internet */
    uint32_t bba_local_port; /* bound local UDP port (53780 or 0) */
    /* The home network's netmask, which LAN mode takes packets from; 0 when
     * it couldn't be read or a test build names its own peer (any source). */
    uint32_t bba_netmask;
    /* Random for every launch: the internet host makes its joiners' proofs
     * with it (runtime/gc/gc_bbanet.h, Check). */
    uint8_t bba_proof_key[8];

    /* Out: the reason when launch returns RWP_LAUNCH_FAILED. */
    char* error;
    uint32_t error_bytes;
    /* Out: why the launch failed, as a code the DOL can act on (the
     * RWP_GC_ERROR_* values) where `error`'s text is only for logs;
     * RWP_GC_ERROR_NONE for the rest. Written through a pointer, as `error`
     * is, because the request is const to the plugin. NULL: not wanted. */
    uint32_t* error_code;
} rwp_gc_launch;


#define RWP_GC_LAN_OFF 0u
#define RWP_GC_LAN_LOCAL 1u
#define RWP_GC_LAN_HOST 2u
#define RWP_GC_LAN_JOIN 3u

#define RWP_GC_ERROR_EXTERNAL_CARD 2u
#define RWP_GC_ERROR_CARD_MEMORY 3u
#define RWP_GC_ERROR_LAN_HOOKS 4u /* LAN play chosen, but the adapter couldn't be connected to this game */
#define RWP_GC_ERROR_NONE 0u
#define RWP_GC_ERROR_REAL_CARD_SRAM 1u /* the real card's ID could not be written to SRAM */

#ifdef __cplusplus
}
#endif

#endif /* RIFTWII_PLUGIN_GAMECUBE_H */

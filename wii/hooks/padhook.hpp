// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2017 Alex Chadwick (wup-028-bslug) <https://github.com/Chadderz121/wup-028-bslug>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/classicroute.hpp"
#include "riftwii/codeledger.hpp"
#include "riftwii/dol.hpp"
#include "riftwii/hbmsearch.hpp"
#include "riftwii/mempatch.hpp"
#include "riftwii/padfeatures.hpp"
#include "riftwii/padlayout.hpp"
#include "riftwii/padplace.hpp"
#include "riftwii/patch.hpp"
#include "riftwii/symsearch.hpp"
#include "rtpadcal.h"

// The GameCube controller adapter for Wii U in games that support the
// GameCube controller: the game's PADRead and PADControlMotor are hooked
// (riftwii/symsearch.hpp finds them) and the adapter's controllers fill
// the ports that have none plugged in, rumble included. The blob
// (runtime/pad, from the pads plugin) and its driver state (runtime/rtgcad.h,
// buffers IOS reaches) go at the MEM2 arena's bottom, above the resident's
// data, the blob first; its hooks reach it through veneers (kPadHookSites,
// 16 bytes each) just below the MEM1 arena's top, below the resident runtime
// when there is one: MEM2 is out of a relative branch's reach. Only those
// 256 bytes come out of the game's MEM1 (riftwii/padplace.hpp). The driver
// zeroes its state at the game's first PADRead. /dev/usb/hid is opened
// here, after the last IOS reload, and handed to the game.
//
// A game that can't run code from MEM2 (game_runs_no_mem2_code), or a
// launch with settings.txt debug_off = padmem2, or one with no room in MEM2,
// keeps the blob below the MEM1 arena's top instead, as before the move.
// A game built with a 2009 or later SDK maps MEM2 for data only (its
// start-up clears the IBATs it maps MEM2 with: BAT4, and in a Wii's layout
// BAT6 and BAT7, which map MEM2's top): those are rewritten to map MEM2 for
// code too, as the older SDKs do (riftwii/padplace.hpp, scan_mem2_code). Found
// while planning, a set-up in a shape this doesn't know, or a pack's patch
// on one, keeps the blob in MEM1 (at MEM2's top, which has no MEM1 to fall
// back to, the adapter goes off instead where it would need the rewrite).
// Found changed at install, once the patches and the cheats' list are in
// (before the codes run, at the handover), a set-up turns the adapter off:
// the blob is in MEM2 by then.
//
// A code build (Project+, PMEX Remix) sizes Brawl's heaps to all of MEM1
// and reads its MEM2 data at fixed addresses from the arena's start, and a
// game that clears MEM1's top (Resident Evil 4) wipes what is there, so
// there the blob and its state go together at the top of the MEM2 arena,
// whose end comes down (as the virtual SD card and the crash recorder do),
// and the veneers are in low MEM1.
//
// The way back (#224): with OSReturnToMenu, OSSleepThread and the SDK's
// IPC submit routine found and hooked, L, R, Z and Start held on a
// GameCube controller leave the game through its own OSReturnToMenu (the
// HOME Menu's Wii Menu button, which Return to RiftWii already points at
// the channel), once no save has been written for a moment. Missing any
// of them, the adapter works as before, without the way back.
// OSSuspendThread, hooked too where it is found, lets a thread that
// suspends itself to wait leave as a sleeping one would (N64 Virtual
// Console's pad-reading thread); without it only sleeps leave.
//
// The HOME Menu (#224 part 1): with the KPAD read, WPADProbe, HBMCalc and
// HBMGetSelectBtnNum found and hooked (riftwii/hbmsearch.hpp), the same combo opens the game's
// own HOME Menu instead, on a Classic Controller the blob stands in on a
// free channel until the menu closes (runtime/rthome.h); the stand-in's
// Wii Remote carries the same presses and a pointer, for games that look
// only at the Remote (Bomberman Blast). Missing any of the four, in a game
// that never reads the stand-in's channel, or in one that reads it but
// opens no menu twice in a row (Mario Kart Wii), the combo is the way back
// as before.
//
// SIProbe, hooked where it is found (#510), in either blob: a game that
// asks it which device is in a port before it reads the port hears a
// GameCube controller where the adapter or a USB pad plays, as RiftWii's
// GameCube loader answers it (runtime/rtsiprobe.h). Without it the
// adapter works as before in every game that just reads its ports.
//
// Anything that stands in the way turns the adapter off with a reason
// for the log, never fails the launch: no PADRead in the game, a pack's
// memory patch on the memory it would take, or (after the patches) a
// first instruction of PADRead that can no longer be moved (a pack or
// code hooked it). A Gecko code that later writes over the hook simply
// wins: its own branch replaces ours and the adapter goes quiet.
namespace riftwii::wii {
// Connects the shared pad driver's events to the game's saved controller log.
void log_pad_diagnostics(std::uint32_t code_base, std::uint32_t print_entry);

// The blob's hooks, one veneer each in MEM2: riftwii/padplace.hpp.
using riftwii::kPadHookSites;
using riftwii::PadPlace;

struct PadHook {
    bool active = false;             // planned; install_pad_hook hooks it
    bool demo = false;               // no adapter: the first empty port presses A (Dolphin tests)
    std::uint32_t read = 0;          // PADRead
    bool read_in_patch = false;      // found in the packs' memory patches (checked again once they're in)
    bool read_by_search = false;     // ... where a search patch writes it (not before the patches are in)
    unsigned read_sites = 0;         // its error stores
    std::uint32_t motor = 0;         // PADControlMotor, 0: no rumble
    bool motor_in_patch = false;     // found beside a PADRead in the packs' memory patches (there once they're in)
    std::uint8_t motor_patch_start[16] = {};  // that motor's first bytes, as the patches leave them
    // Rumble Off with a pack's PADControlMotor: the pack's [0] and the game's
    // own [1] return at once once the patches are in, each where its first
    // bytes are still `expect` (at 0: none).
    struct LateReturn {
        std::uint32_t at = 0;
        std::uint8_t expect[16] = {};
    };
    LateReturn motor_off_late[2];
    std::uint32_t idle_reset = 0;    // the screen-dimming reset PADRead calls, 0: adapter pads don't keep the screen lit
    std::uint32_t si_probe = 0;      // SIProbe, 0: not found (a game that asks it which ports have a controller sees none, #510)
    // Where the blob goes: the launch's choice (choose_pad_place) going in,
    // where plan_pad_hook put it coming out (for MEM2 the IPC buffer first,
    // with try_ipc_buffer; MEM2 falls back to MEM1 without room there).
    PadPlace place = PadPlace::Mem1;
    bool try_ipc_buffer = false;
    std::uint32_t state_top_floor = 0;  // reserve state at MEM2's top when nonzero
    // A code build (Project+ and the like), as the launch decided. At MEM2's
    // top it tells a code build, which has always run its code from MEM2,
    // from a game sent there for clearing MEM1's top (Resident Evil 4).
    bool code_build = false;
    // The slim pad build (no stand-in, no HOME Menu by controller, no Reset
    // block, only what was plugged in at launch): true only for code builds.
    // RE4/007/Ghostbusters run the full build at MEM2's top; Twilight
    // Princess keeps it in MEM1. Set by fetch_pad_build so plan_pad_hook picks the same build.
    bool slim_build = false;
    // In MEM2, a game whose SDK keeps MEM2 for data only (2009 on): its MEM2
    // set-ups, each rewritten by install_pad_hook to map MEM2 for code too
    // (riftwii/padplace.hpp, scan_mem2_code). Empty: nothing to change.
    std::vector<riftwii::Mem2CodeSite> mem2_code_sites;
    // The launch already checked and rewrote those same set-ups for the
    // resident runtime at MEM2's top (install_mem2_extra_code), and they're in the
    // ledger: install_pad_hook neither checks nor rewrites them again.
    bool mem2_code_done = false;
    std::uint32_t code_base = 0;     // the blob (MEM2, or MEM1 on the fallback)
    std::uint32_t code_bytes = 0;
    std::uint32_t state_base = 0;    // the driver state (MEM2)
    std::uint32_t state_bytes = 0;
    bool adapter_only = false;       // the state is the adapter's alone (no other USB pad could be used)
    bool pads_only = false;          // the USB pads blob: no adapter, Switch Pro or DualShock 3 code (a code build)
    bool no_special = false;         // the lean blob: the adapter and USB pads, no Switch Pro or DualShock 3 code
    bool home_blob = false;          // the blob with the HOME Menu by the controller (#387); else the one without
    std::uint32_t link_count = 0;    // pad links in the state (gcad_links_for_launch, or a code build's pads plugged in at the launch)
    std::uint32_t map_count = 0;     // the catalog's layouts the game keeps
    std::uint32_t map_bytes = 0;     // and their bytes (packed, #506)
    bool hid_dormant = false;        // a code build with only Xbox 360 pads: the /dev/usb/hid list owner lies dormant
    bool adapter_in = false;         // a code build: the adapter was plugged in at the start (decide_pad_inputs)
    // A code build's list of codes, as read for the launch (not yet installed
    // or poked): plan_pad_hook keeps the pad code's memory out of the fixed
    // addresses its codes write (Project M EX Remix writes a table into
    // MEM2's top). nullptr: none.
    const std::uint8_t* code_list = nullptr;
    std::size_t code_list_bytes = 0;
    // The USB pads left out of a code build for that (the adapter's build
    // instead, which is smaller): plan_pad_hook sets it, decide_pad_inputs
    // follows it.
    bool usb_left_out = false;
    std::uint32_t new_arena1_hi = 0; // the veneers in MEM2, code_base in MEM1 (unchanged at MEM2's top)
    std::uint32_t new_arena2_lo = 0; // the end of the state (unchanged at MEM2's top)
    std::uint32_t veneer = 0;        // the first veneer: below the MEM1 arena's top (MEM2), in low MEM1 (MEM2's top), 0 in MEM1
    std::uint32_t new_arena2_hi = 0; // MEM2's new end: code_base for Mem2Top, state_base for top state, else 0
    // With the code in the IPC buffer, that buffer's end (0x80003134) as the
    // plan found it and as lower_ipc_buffer_for_pad leaves it, else 0.
    std::uint32_t old_ipc_hi = 0;
    std::uint32_t new_ipc_hi = 0;
    std::int32_t fd = -1;            // /dev/usb/hid
    std::uint32_t version = 0;       // 4 or 5
    std::int32_t known_dev = -1;     // the adapter's v5 device id from libogc's list, -1: none
    bool devices_unknown = false;    // libogc's device list could not be read at the launch
    std::int32_t ven_fd = -1;        // /dev/usb/ven for Xbox 360 pads, -1: none
    // The way back; return_to_menu 0: off (missing, or a hook failed).
    std::uint32_t return_to_menu = 0;  // OSReturnToMenu
    std::uint32_t sleep_thread = 0;    // OSSleepThread
    std::uint32_t suspend_thread = 0;  // OSSuspendThread, 0: only sleeps leave (N64 VC's pad thread suspends itself)
    std::uint32_t ipc_submit = 0;      // the SDK's IPC submit routine
    std::uint32_t resident_last_write = 0;  // the resident's save-write time (SD saves), 0: none
    std::uint32_t resident_busy = 0;        // its savegame engine's busy word (with the above)
    std::uint32_t resident_queued = 0;      // and its queue count
    // The game's own Reset (#458), in a launch with no resident runtime to
    // take it: the caller fills these after find_pad_functions and before
    // plan_pad_hook. restart_os 0: left alone (a code build never has it).
    std::uint32_t restart_os = 0;           // OSRestart
    std::uint32_t restart_ioctlv = 0;       // the game's synchronous IOS_Ioctlv
    std::uint32_t restart_lba = 0;          // the request's sector on the card
    std::int32_t restart_sdio_fd = -1;      // the card, held open for the game since the launch
    std::uint32_t restart_sdio_mode = 0;    // RTRESTART_SD_*
    std::vector<std::uint8_t> restart_armed;  // the sector the Reset writes
    std::vector<std::uint8_t> restart_idle;   // the sector as the file holds it
    std::uint32_t restart_block = 0;        // planned: the block in MEM2, at the end of the state
    std::uint32_t restart_block_bytes = 0;  // and its bytes (part of state_bytes)
    bool restart_hooked = false;            // install_pad_hook put the hook on OSRestart
    // Its memory as plan_pad_hook left it (a checksum of the code and the
    // state), which install_pad_hook checks unchanged before it hooks
    // anything (CodeRabbit on #669).
    std::uint32_t planned_sum = 0;
    // The GameCube controllers' calibrations (Settings > Controllers), put
    // after the driver's state in MEM2; nullptr: none stored, none placed.
    const rtpadcal_table* calibration = nullptr;
    std::uint32_t calibration_base = 0;     // where the table went, 0: none
    // GameCube controllers as Classic Controllers (#587): the game's own
    // setting (off by default). Its state goes after the calibrations in
    // MEM2, only with the HOME Menu's blob, whose KPAD read and WPADProbe
    // hooks it shares (runtime/rtgcwii.h).
    bool standin = false;
    // Which form (#587): a Classic Controller, or with this a Wii Remote +
    // Nunchuk (the pad builds with RT_PAD_FORM_NUNCHUK).
    bool standin_nunchuk = false;
    // ...or a sideways Wii Remote (RT_PAD_FORM_SIDEWAYS).
    bool standin_sideways = false;
    // "Connected only" (#587): a pack does the controls, so the stand-in
    // tells the game a Wii Remote is there and answers its questions, but
    // gives no input of its own. For a pack that reads the GameCube ports
    // itself, once RiftWii routes the adapter into it (not yet: until then
    // the stand-in keeps the controls, find_pad_functions).
    bool standin_inputless = false;
    bool pack_reads_ports = false;  // a pack reads the Wii's own GameCube ports itself: the pad code leaves them to it
    // ...or a pointing Wii Remote (RT_PAD_FORM_POINTING).
    bool standin_pointing = false;
    // ...or the other way round (#658, RT_PAD_FORM_GAMECUBE): real Classic
    // Controllers as GameCube controllers, through the game's PADRead; the
    // GameCube controllers stay as they are.
    bool standin_gamecube = false;
    // "Controllers act as" on Default with a USB pad seen in the menu: the
    // Classic Controller stand-in for USB pads only (rtgcwii.usb_only); the
    // adapter's and the Wii's own GameCube controllers stay as they are.
    bool standin_usb_only = false;
    // RiftPlay (Wii netplay): the stand-in feeds this console's shared Wii
    // Remotes and the game hears of it from netplay alone (rtgcwii.shared).
    bool standin_shared = false;
    // find_pad_functions got as far as taking the adapter's handle (its
    // refusals before that are about the game, not the adapter).
    bool handle_tried = false;
    // The game's own layout for the stand-in's form (#658 step 5,
    // riftwii/padlayout.hpp), copied into the shapes' state; nullptr: the
    // form's built-in layout. layout_swap: the sticks trade jobs.
    const GcLayout* layout = nullptr;
    bool layout_swap = false;
    const std::vector<GcLaunchContext>* layout_contexts = nullptr;  // its contexts, nullptr for none
    // Its gestures (part 4), by number - 1 (one with no moments: its file
    // couldn't be used, its buttons play none); nullptr for none.
    const std::vector<GcGesture>* layout_gestures = nullptr;
    // WPADGetInfoAsync, for a 2006 KPAD game with the stand-in (it waits on
    // the info's answer before it uses a Wii Remote), 0: not hooked.
    std::uint32_t wpad_info = 0;
    // rtgcwii.info_answers: RTGCWII_INFO_ANSWER (a 2006 KPAD game's
    // WPADGetInfoAsync answered), RTGCWII_INFO_BUSY (a later game's: busy),
    // RTGCWII_INFO_BLOCKING (wpad_info is a blocking WPADGetInfo with the
    // request built in: busy before it runs).
    std::uint32_t info_answers = 0;
    // WPAD's own connect callbacks (find_wpad_connect_2006, or for a later
    // WPAD with no KPAD-level callback found, find_wpad_connect_later), 0: none.
    std::uint32_t wpad_connect_table = 0, wpad_connect_offset = 0;
    bool wpad_connect_later = false;  // the later WPAD's (its sleeps don't read the pads)
    // The game's WPAD extension callbacks (find_wpad_extension, beside the
    // connect callback's slot), told the stand-in's attachment, 0: none.
    std::uint32_t wpad_ext_table = 0, wpad_ext_offset = 0;
    // The stand-in below KPAD, in the Wii Remote forms: WPADRead and
    // WPADSetDataFormat, for a game that reads WPAD itself (Punch-Out!!),
    // 0: not hooked.
    std::uint32_t wpad_read = 0, wpad_set_format = 0;
    // The stand-in's rumble (#658): WPADControlMotor (find_wpad_control_motor),
    // 0: not hooked; and the console's rumble setting it reads (the small-data
    // base plus its offset). Both 0 unless both were found: without the
    // setting the hook stays out (find_home_menu).
    std::uint32_t wpad_motor = 0, rumble_setting = 0;
    // WPADControlMotor's `lwz` of that setting and its word, checked again
    // after the packs' patches (install_pad_hook) and, as the hook's guard in
    // the ledger, after the codes' run: a pack or a code that changed it
    // leaves the rumble hook out.
    std::uint32_t wpad_motor_load = 0, wpad_motor_load_word = 0;
    // Settings > GameCube rumble Off (prepare_gc_pads): the stand-in's rumble
    // doesn't reach the GameCube controllers either.
    bool gc_rumble_off = false;
    // The game has WPADRead but it can't be hooked (two match, or its entry
    // is earlier: find_wpad_read): Classic Controllers then stay the game's
    // own (no format change, no KPAD route; CodeRabbit on #670).
    bool wpad_read_unusable = false;
    // Whether the pad code reads the real Classic Controllers, and how
    // (classic_route): decided once the search is done, and read by the
    // no-adapter checks, the install and the launch log alike.
    ClassicRouteChoice classic;
    std::uint32_t gcwii_base = 0;           // where the state went, 0: none
    // For it with no adapter (a Wii's own ports): the hook goes in, USB
    // untouched (RT_PAD_FLAG_NO_USB).
    bool no_usb = false;
    // Settings > Leaving a game, HOME only: its hooks were found for it,
    // but the HOME Menu's stand-in stays off (the combo leaves nothing).
    bool home_combo_off = false;
    // The HOME Menu; any of the four required (kpad_read, wpad_probe,
    // hbm_calc, hbm_select) 0: off, but hbm_select may be 0 where
    // hbm_calc_selects says HBMCalc gives the button itself.
    std::uint32_t kpad_read = 0;          // the KPAD read (KPADReadEx in newer SDKs)
    std::uint32_t kpad_status_bytes = 0;  // its status's size
    bool kpad_takes_error = false;        // its fourth argument is the error's address
    std::uint32_t wpad_probe = 0;         // WPADProbe
    std::uint32_t hbm_calc = 0;           // HBMCalc
    std::uint32_t hbm_select = 0;         // HBMGetSelectBtnNum, which tells the Operations Guide from Close (required, unless hbm_calc_selects)
    bool hbm_calc_selects = false;        // no HBMGetSelectBtnNum: HBMCalc returns the button itself (its hook takes it)
    std::uint32_t kpad_unified = 0;       // KPADGetUnifiedWpadStatus (optional: Mario Kart Wii reads a Classic there)
    KpadDpd kpad_dpd;                     // KPAD's camera switch (optional: the Wii Remote + Nunchuk form's pointer shows while it's on)
    std::uint32_t kpad_unified_bytes = 0; // its statuses' size
    KpadRepeat kpad_repeat;               // KPADSetBtnRepeat (optional: a game without it never has held buttons repeated)
    std::uint32_t kpad_connect = 0;       // the game's connect callbacks in KPAD's block (optional, GoldenEye 007): channel 0's
    std::uint32_t kpad_connect_stride = 0;  // and the block's size per channel
};

// Opens /dev/usb/hid on RiftWii's own handle and tells v4 from v5.
bool open_usb_hid(std::int32_t& fd, std::uint32_t& version, std::string& why);
// After an IOS reload: a /dev/usb/hid request that timed out went with
// the old IOS, so the new one may be asked again.
void forget_usb_hid_stuck();
// Before an IOS reload (reload_ios), while the old IOS still answers: the
// launch's own /dev/usb/hid handle is closed and forgotten, so the next use
// opens a fresh one on the new IOS. A handle whose request never came back
// is dropped without a close (the close would wait behind it), and the stuck
// state stays. Does nothing when no handle is held.
void forget_usb_hid_handle();
// Keep this IOS's live device list before libogc drops its cache. Cleared
// by forget_usb_hid_handle on an actual IOS reload.
void release_menu_usb_for_game();
// The running IOS's /dev/usb/hid is v4 (a d2x cIOS on base 56 or older):
// it is asked only v4's GetVersion. v5's (request 0) is v4's
// GetDeviceChange, which waits for the next plug or unplug.
void usb_hid_is_v4();

// Whether the running IOS has /dev/usb/hid (IOS36, which many games
// ask for, has none: with the adapter on, the running IOS is kept).
bool usb_hid_present();

// Whether an adapter (VID/PID 057E:0337, which third-party ones show in
// their Wii U mode) is plugged in, for the Auto setting: `how` says what
// was listed. Unknown when this IOS cannot tell (v5), taken as plugged in.
enum class AdapterSeen { Found, Missing, Unknown };
AdapterSeen look_for_gc_adapter(std::string& how);
// Closes the handle look_for_gc_adapter opened (without v5's Shutdown),
// when no game takes it.
void close_adapter_session();
// One look at libogc's USB device list (starting libogc's USB if need
// be): the adapter's v5 device id when it has one, and every VID:PID.
AdapterSeen ogc_adapter(std::int32_t& dev_id, std::string& devices);

// While boot.log is still open: PADRead and PADControlMotor in the
// loaded game, into a fresh `out`, then /dev/usb/hid opened for the game
// (libogc's USB is shut down for it). A PADRead in a pack's plain
// <memory> patches (`patches`, not applied yet) is found too, and wins
// over the game's own. `program_from_pack`: a pack replaced the game's
// main.dol with its own (its code is then in `dol`, not in `patches`).
// `standin`: the game's GameCube controllers
// setting is on, as Classic Controllers or as a Wii Remote + Nunchuk (its
// KPAD hooks are looked for even with Leaving a game on HOME only);
// `nunchuk`, `sideways` and `pointing` its form, as a Wii Remote +
// Nunchuk, a sideways or a pointing Wii Remote (PadHook::standin_nunchuk,
// standin_sideways, standin_pointing; only a Wii Remote form takes a 2006
// KPAD game, whose KPAD knows no Classic Controller); `gamecube`: the other
// way round, Classic Controllers as GameCube controllers (#658,
// PadHook::standin_gamecube; the game needs a PADRead); `usb` false: no adapter is wanted and /dev/usb/hid is never
// opened (the Wii's own ports only). `native_home`: with no adapter, a
// GameCube controller was in the Wii's own port as the launch started, so
// the hook may go in for the combo alone. False (with a reason) turns the
// adapter off.
// `loaded`: the regions the <memory> patches search, in the order they
// search them (empty: the DOL's sections).
bool find_pad_functions(const DolHeader& dol, bool demo, const std::vector<MemoryPatch>& patches,
                        const std::vector<MemoryRegion>& loaded, bool program_from_pack, bool standin, bool nunchuk,
                        bool sideways, bool pointing, bool gamecube, bool usb, bool native_home, PadHook& out,
                        std::string& why);

// Before the <memory> patches, on the game as loaded: what their plain
// writes will leave (PatchedCode), for a PADRead search. Without memory
// for it, says so in boot.log and leaves `out` empty (the game's own
// PADRead is still searched).
void read_patched_code(const std::vector<MemoryPatch>& patches, PatchedCode& out);

// After the <memory> patches, before any hook: whether `address` is still
// a PADRead (one taken from a preview of the patches, which doesn't run
// their search patches).
bool pad_read_in_place(std::uint32_t address);

// After find_pad_functions: the build of the pad code this game takes (by
// the USB controllers the menu knows and whether the HOME Menu's functions
// were found) copied from the pads plugin (docs/PLUGINS.md, "The pads
// plugin"), and the plugin shut down. It needs no card: PadsPluginForLaunch
// loads the plugin before the launch hands the storage over (an IOS reload,
// d2x's NAND emulation), and the copy comes from that loaded plugin.
// `code_build` as plan_pad_hook will be told (a nonzero mem1_veneer).
// False when the plugin can't give it: `message` is the sentence for the
// player, and the launch stops (a player whose only controllers are
// GameCube or USB ones could not play, nor leave, without it).
bool fetch_pad_build(PadHook& hook, bool code_build, std::string& message);

// Whether the last launch stopped because fetch_pad_build could not give
// the pad code: a channel's caller then comes back to RiftWii instead of
// letting the system start it without RiftWii's extras (wii/main.cpp).
bool pads_plugin_stopped_launch();

// No refusal from an earlier launch: for a launch path that can stop before
// PadsPluginForLaunch clears it (boot_channel's loader checks).
void pads_plugin_forget_refusal();

// The sentence for the player when the launch stopped before the adapter's
// handle was taken (the pads plugin couldn't be used), else empty.
std::string pads_plugin_refusal();

// A launch whose game takes no pad code after all (prepare_gc_pads turned
// the adapter off): the plugin shut down now, before the resident runtime
// and the extras are placed, rather than when the launch is over.
void release_pads_plugin();
// A hook find_pad_functions found that the launch then goes without: its USB
// handles are closed.
void drop_pad_hook(PadHook& hook);

// The pads plugin loaded before a launch lets go of the card (an IOS
// reload unmounts it; d2x's NAND emulation takes it for a channel), so
// fetch_pad_build needs no card; it stays loaded through the reload, in
// RiftWii's own MEM2. Lives for the launch: going out of scope (a launch
// that failed and came back, or one whose game takes no pad code) shuts
// the plugin down if fetch_pad_build has not. `wanted`: whether the launch
// may take pad code (boot.cpp's pads_may_be_wanted).
class PadsPluginForLaunch {
public:
    explicit PadsPluginForLaunch(bool wanted);
    ~PadsPluginForLaunch();
    PadsPluginForLaunch(const PadsPluginForLaunch&) = delete;
    PadsPluginForLaunch& operator=(const PadsPluginForLaunch&) = delete;
};

// The adapter's /dev/usb/hid handle for the game, with its HID version and
// the adapter's v5 device id from the USB list (-1: none): the one
// look_for_gc_adapter opened, else a fresh one once libogc's USB has let
// go. False, with `why`, when /dev/usb/hid could not be opened.
// `list_unknown` (optional): set when libogc's USB device list could not be
// read, so whether the adapter is plugged in is not known.
bool take_adapter_handle(std::int32_t& fd, std::uint32_t& version, std::int32_t& known_dev, std::string& why,
                         bool* list_unknown = nullptr);

// After take_adapter_handle (v5): /dev/usb/ven for the game's wired Xbox
// 360 pads, on a handle of its own, or -1 when none was plugged in at the
// launch (HidPadsXboxPlugged) or the handle failed (logged).
std::int32_t open_usb_ven_for_game();


// Before the <memory> patches, on what find_pad_functions filled in.
// `arena1_hi` and `arena2_lo` are the arena ends left by the resident
// runtime (or the game's own without it); the IOS entries are the
// resident's unhooked ones, 0 to search the game. `out.place` says where:
// PadPlace::Mem2Top (a code build, a game that clears MEM1's top) puts the
// blob at the top of MEM2 with its veneers at `mem1_veneer` in low memory
// (kPadHookSites * 16 bytes); the caller then lowers the MEM2 arena's end
// to `new_arena2_hi`. PadPlace::Mem2 with `out.try_ipc_buffer` tries the end
// of the IPC buffer first, and then lower_ipc_buffer_for_pad lowers
// that buffer's end to `new_ipc_hi`. A nonzero `stage_base` keeps the blob, in either MEM2
// place, below the data built at the MEM2 arena's top (the runtime's and the
// virtual SD card's) until the handover copies it down.
// `loaded`: the regions the patches search, in their order, as for
// find_pad_functions (empty: the DOL's sections).
bool plan_pad_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor, std::uint32_t arena2_lo,
                   std::uint32_t ioctl_async, std::uint32_t ioctlv_async,
                   const std::vector<MemoryPatch>& patches, const std::vector<MemoryRegion>& loaded,
                   PadHook& out, std::string& why,
                   std::uint32_t mem1_veneer = 0, std::uint32_t stage_base = 0);

// Whether the game, as the packs' memory patches will leave it, runs code
// from MEM2 (riftwii/padplace.hpp): its set-ups scanned in the DOL's loaded
// text, and a pack's patch on one of them, as the patcher goes
// (plan_pack_writes), named in `reason`. The pad code's place and the
// resident runtime's both go by it. `incomplete_is_reason`: patches that
// can't all be followed are a reason too (where something has a MEM1 place
// to go back to); otherwise they're left to install_mem2_extra_code's check.
struct Mem2CodePlan {
    riftwii::Mem2CodeScan scan;
    bool check_sites = false;  // Runs or DataOnly: scan.sites are every piece of the game's set-ups
    char reason[160] = "";     // why MEM2 can't be counted on for code, "" none
};
Mem2CodePlan plan_mem2_code(const DolHeader& dol, const std::vector<MemoryPatch>& patches,
                            const std::vector<MemoryRegion>& loaded, bool incomplete_is_reason);

// After the patches and the cheats, just before the handover. Each branch it
// writes into the game, which hooks need which (install's own rules), and
// the MEM2 set-up rewrites go into `ledger` (riftwii/codeledger.hpp).
bool install_pad_hook(PadHook& hook, riftwii::CodeLedger& ledger, std::string& why);

// The installed screenshot blob's shot_take, for a pad build with stand-ins:
// the ports they play are hidden from the game's PADRead (and a game may have
// none), so the pad code watches the GameCube controller combo on them and
// calls it. Returns false, changing nothing, for a build without stand-ins.
bool connect_pad_screenshots(const PadHook& hook, std::uint32_t take_entry);

// After the codes' run before the game starts (run_codes_before_game), which
// comes after install_pad_hook's checks. A code that changed the pad code's
// memory (its code, state or veneers) or the game's arena bounds so its heap
// takes that memory has the pad's hooks taken out again (CodeRabbit on
// #669); every other owner's stay. settle_after_codes then walks the ledger
// of RiftWii's writes into the game: the hooks taken out where their branch
// still is, another owner's hook chained over one of them carried on into
// the game's function, a staying hook that lost one it needs taken out too,
// and, while the pad stays, the MEM2 set-ups it relies on put back as
// installed. Libogc is shut down by then, so nothing is logged. The pad's
// spans are copied out (pad_keep_of, onto the stack, with the ledger) before
// the resident's data goes over this loader's MEM2, where the hook's lists
// may have been allocated (CodeRabbit CLI); note_pad_before_codes takes the
// memory's checksum and the arena bounds just before the codes run, so only
// the codes are judged (libogc's shutdown and the steps after it are
// RiftWii's). keep_pad_after_codes says whether the pad's hooks stayed, and
// the walk's report: which recorded hooks a code wrote over or that came
// out (`settled.ours(index)`, the index add_hook gave or ledger.find finds).
struct PadKeep {
    bool active = false;
    riftwii::PadSpans spans;
    std::uint32_t sum = 0;        // the pad code's memory just before the codes, veneers included
    // and the arena bounds then (MEM1's top twice, MEM2's start and end, the
    // IPC buffer's end)
    std::uint32_t bounds[5] = {};
    std::uint32_t old_ipc_hi = 0;  // the IPC buffer's end before it was lowered, 0: it wasn't
    // The parts that ride on hooks of their own, each with the ledger's
    // indices of its hooks as installed (riftwii/padfeatures.hpp), and where
    // each is switched off after the codes when it lost one: the Classic
    // route in its state, the way back, the HOME Menu by the controller and
    // the stand-in in the context.
    riftwii::PadFeatureHooks features;
    std::uint32_t classic_state = 0;  // the rtgcwii state, 0: the route was off
    std::uint32_t context = 0;        // the blob's rt_pad_context (home_on and gcwii only in the HOME Menu's blob)
};
PadKeep pad_keep_of(const PadHook& hook, const riftwii::CodeLedger& ledger);
// The pad code at the end of the IPC buffer: that buffer's end lowered to it,
// so the SDK's heaps stop below. Called once nothing can stop the launch any
// more, and before pad_keep_of: a launch that fails, or that starts without
// the pad code, leaves the buffer as IOS set it (CodeRabbit on #912).
void lower_ipc_buffer_for_pad(PadHook& hook);
void note_pad_before_codes(PadKeep& keep);
struct AfterCodes {
    // The pad's memory and the arena bounds as they were: its hooks as a whole
    // weren't taken out. One hook a code wrote over can still be gone; ask
    // `settled.ours(index)` for a single hook (CodeRabbit CLI).
    bool pad_stays = true;
    riftwii::CodeSettled settled;
};
// `translator_stays`: a code build's Pro Controller translator alone kept its
// memory through the codes (translator_stays_after_codes); its hook comes
// out with the rest of the walk if not.
AfterCodes keep_pad_after_codes(const PadKeep& keep, const riftwii::CodeLedger& ledger, bool translator_stays = true);

// After Return to RiftWii has been patched in for the channel (the Reset
// leaves through the game's OSReturnToMenu, which starts it): turns the
// Reset on, in the words install_pad_hook left off. False when the hook
// is not on OSRestart.
bool enable_pad_reset(PadHook& hook, std::uint32_t os_return_to_menu);

}  // namespace riftwii::wii

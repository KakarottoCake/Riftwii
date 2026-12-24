// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "filedevice.hpp"
#include "nandchannels.hpp"
#include "riftwii/ctgplaunch.hpp"
#include "riftwii/disc.hpp"
#include "riftwii/dol.hpp"
#include "riftwii/fst.hpp"
#include "riftwii/gameconfig.hpp"
#include "riftwii/hook.hpp"
#include "riftwii/netplaypacks.hpp"
#include "riftwii/padlayout.hpp"
#include "riftwii/patch.hpp"
#include "riftwii/videopatch.hpp"
#include "riftwii/wfcpatch.hpp"
#include "riftwii/wiinetsearch.hpp"
#include "rtpadcal.h"

// E1: boot an unmodified disc the way the System Menu would, from a
// homebrew loader. The sequence (drive reset, disc id, partition table,
// open partition for the TMD, reload the title's IOS, run the apploader
// with our own read callback, fill the low-memory globals, jump) follows
// the public description of the Wii boot process and Brainslug's MIT
// loader (see NOTICE.md); every disc structure is parsed by the
// host-tested code in riftwii/disc.hpp and riftwii/fst.hpp.
namespace riftwii::wii {

struct DiscProbe {
    std::uint8_t disc_id[32] = {};      // the raw 0x20 bytes at disc offset 0
    DiscHeader header;
    PartitionEntry partition;           // the game partition
    Tmd tmd;                            // from the drive's open-partition reply
    std::vector<std::uint8_t> tmd_bytes;  // the raw reply, for dumps
    std::int32_t es_result = 0;         // ES verification result reported by DI
    int running_ios = 0;                // IOS at probe time
    // The disc's region setting (disc offset 0x4E000): 0 Japan, 1 USA,
    // 2 Europe, 4 Korea; -1 when it could not be read.
    std::int32_t disc_region = -1;
    // Dragon Quest X's disc (riftwii/wfstitle.hpp): its game partition is
    // a launcher that installs the game onto the WFS USB drive with IOS59.
    bool wfs_install_disc = false;
};

// The card log (riftwii/cardlog.hpp): created blank before a game with
// the savegame redirect, filled by the resident runtime during it.
inline constexpr const char* kCardLogPath = "sd:/riftwii/cardlog.bin";
// The last game's card log as text lines (a summary, then one line per
// kept event), empty when it noted nothing (or there is none): trouble
// with the card, or a pack's DLC the card answered. `trouble` says which
// the summary names, and the menu warns the player then. The log is
// blanked once read, so each is reported once. Needs the card mounted.
std::vector<std::string> TakeCardLog(bool& trouble);

struct ProbeOptions {
    // d2x FRAG mode exposes a virtual disc and must not receive the normal
    // cover wait/reset sequence, which would clear its configured image.
    bool virtual_source = false;
    // Only the header and the partition table: the game partition stays
    // shut. Under d2x an opened partition counts as a running title, and
    // until the next IOS reload d2x then refuses to open its USB and SD
    // devices (its stealth mode), which libogc's USB driver needs too.
    bool header_only = false;
};

// Brings the drive up and identifies the disc, its game partition and the
// IOS the title wants. Leaves /dev/di open with the partition open.
bool probe_disc(DiscProbe& out, std::string& error, const ProbeOptions& options = ProbeOptions());

struct OpenedPartition {
    PartitionDataHeader data_header;
    ApploaderHeader apploader;
    Fst fst;
    std::vector<std::uint8_t> fst_bytes;
};

// Reads the partition data header, the FST and the apploader header of
// the (already open) game partition.
bool read_partition_layout(OpenedPartition& out, std::string& error);

// Copies a disc file (absolute FST path) to an SD path through DI.
bool dump_file(const OpenedPartition& partition, const std::string& disc_path,
               const std::string& sd_path, std::string& error);
// Writes the raw structures used above to `sd_dir` (header.bin,
// partitions.bin, tmd.bin, datahdr.bin, fst.bin, apploader.bin).
bool dump_metadata(const DiscProbe& probe, const OpenedPartition& partition, const std::string& sd_dir,
                   std::string& error);
// Copies the partition's main.dol (header plus every section) to `sd_path`.
bool dump_dol(const OpenedPartition& partition, const std::string& sd_path, std::string& error);

// A file whose FST entry must point elsewhere (the virtual window) with a
// new size, applied to the FST the apploader loads. With `create` the
// entry does not exist yet: it (and any missing directory on its path) is
// added, the table is rebuilt and the partition data header's FST size
// follows (E6).
struct FstRelocation {
    std::string disc_path;
    std::uint64_t offset = 0;
    std::uint32_t size = 0;
    bool create = false;
};

struct BootOptions {
    // When the title's IOS cannot be loaded, launch under the current one
    // and report the expected version to the game (Brainslug does this).
    bool allow_ios_fallback = true;
    // Retain the currently loaded IOS. USB FRAG images require this so a
    // reload does not discard the virtual DI backend. boot_game also turns
    // it on automatically when the resident runtime needs the SD card that
    // was successfully mounted under the current IOS. The game still sees
    // its TMD-requested IOS in low memory.
    bool preserve_current_ios = false;
    // E2: install the resident runtime and hook the game's IOS_IoctlAsync
    // (wii/launch/resident.hpp); `resident_gecko` makes it report DI reads over
    // the USB Gecko.
    bool install_resident = false;
    bool resident_gecko = false;
    // The game is an image (d2x or RVZ) whose BCA is not a retail one:
    // the runtime answers the BCA read (installed for it when nothing
    // else needs it). Set by boot_game.
    bool retail_bca = false;
    // E3: same-size replacements the runtime serves from memory (requires
    // install_resident). Built by the caller from the FST while the SD card
    // is still mounted.
    std::vector<MemReplacement> replacements;
    // E5: files the game sees with new content of any size. Their FST
    // entries are moved into the virtual window (riftwii/hook.hpp) in the
    // FST the apploader loads, and the runtime serves them from memory or
    // from SD sectors (requires install_resident).
    std::vector<VirtualFile> virtual_files;
    // E4: same-size replacements served from SD sectors (requires
    // install_resident). Resolved by the caller with wii/storage/sdfile.hpp while
    // the card is mounted; the loader brings the card up again after the
    // IOS reload and hands the runtime the fd. With `verify_sd` the loader
    // first reads every SD run itself and logs a checksum of the bytes.
    std::vector<SdReplacement> sd_replacements;
    bool verify_sd = false;
    // Compiled packages (wii/launch/modplan.hpp): ready-made table entries and
    // the FST relocations they need (requires install_resident).
    std::vector<rt_entry> table_entries;
    std::vector<FstRelocation> relocations;
    // <memory> patches (riftwii/mempatch.hpp), applied once the apploader
    // has loaded the game and before the runtime is installed; `value`
    // must already hold the bytes.
    std::vector<MemoryPatch> memory_patches;
    // A replaced executable (CompiledMod::main_dol): the apploader loads
    // it from memory; the disc's DOL is not read.
    std::vector<std::uint8_t> main_dol;
    // The pack's own banner names (CompiledMod::banner_names): the
    // Message Board's play log shows the mod's name rather than the game's.
    std::array<std::string, 10> banner_names;
    // <savegame>: the sd:/ folder the title's data directory is served
    // from by the runtime (requires install_resident and the card; the
    // folder is created when missing). Empty: the save stays on NAND.
    std::string savegame_dir;
    // <savegame clone>: when the folder is created at this launch (or a
    // hidden marker in it says an earlier clone did not run to its end),
    // the runtime copies the title's NAND save into it before the game's
    // first request. Any other existing folder is used as it is.
    bool savegame_clone = false;
    // And when the folder exists but holds no save (only for the shared
    // emulated NAND, whose other loader makes the game's folder up front).
    bool savegame_clone_empty = false;
    // The folder is RiftWii's own (Saves on the game's page, not a pack's
    // <savegame>): an emulated NAND (wii/storage/d2xsave.hpp) whose
    // title/<type>/<id>/data is served; flat files from before move in.
    bool savegame_own = false;
    // <dlc>: the sd:/ folder the game's downloadable content comes from (the
    // folder holding its private/wii/data/<code>), served by the runtime
    // from the card (requires install_resident and Riivolution's "file"
    // device). Empty: the game keeps its own. A folder that cannot be read
    // or holds no content stops the launch with a reason.
    std::string dlc_dir;
    // Only these private/wii/data/<code> folders of dlc_dir are served
    // (every one when empty): the game's own titles that Install WAD files
    // put on the card (wii/storage/dlcinstall.hpp), served with no pack.
    std::vector<std::string> dlc_titles;
    // dlc_dir is that installed content, not a pack's. Installed content
    // never stops a launch: anything that would is logged and the game
    // starts without it (a pack's <dlc> still stops the launch).
    bool dlc_installed = false;
    // The resident runtime is there only for that installed content, so it
    // goes too when the content is dropped.
    bool resident_for_installed_dlc_only = false;
    // Riivolution's "file" device for the game (Pulsar's settings and
    // ghosts on the card): served by the resident runtime from the card's
    // root whenever the runtime is installed and the card is up after the
    // IOS reload; otherwise left off with a log line.
    bool file_device = true;
    // Set by the game page when it launches selected Riivolution packs.
    FileDeviceConfirmation confirm_file_device;
    // The native CTGP-R launch (wii/launch/ctgpr.hpp): the plan the loader
    // places right before the jump. Set, the launch carries nothing else of
    // RiftWii's into the game (no runtime, packs, codes, online server,
    // in-game extras or Return to RiftWii): CTGP-R hooks the same places.
    std::shared_ptr<const CtgpLaunchPlan> ctgpr;
    // For netplay's pack check (riftwii/netplaypacks.hpp): the packs and
    // choices compiled (net_pack_add) and the patched files' fingerprint
    // (CompiledMod::files_print). boot_game adds the codes and the memory
    // patches.
    NetPackList netplay_packs;
    std::uint32_t netplay_files = 2166136261u;
    std::vector<WiinetPackFile> netplay_media;
};

// The GameCube controller adapter for Wii U. Auto: on when one is plugged
// in at launch (boot_game settles it to On or Off). Demo: no adapter
// needed, the first empty port presses A (Dolphin tests).
enum class GcAdapterMode { Off, On, Auto, Demo };

// What the menu adds to the next launch, whichever way it boots: video
// mode patches and cheats (a GCT for the Gecko code handler,
// riftwii/cheats.hpp). Applied after the apploader has loaded the game
// and after the packs' memory patches.

struct LaunchExtras {
    std::string game_id;
    bool gc_card_fallback = false;  // this launch uses the game's SD card instead of the missing real card
    // The memory card the game's page settled on ("own", "shared", "named",
    // "real", ...; gc_card_effective) and a named card's name. A Home tile
    // keeps its choices in a file of its own, which the launch does not
    // read, so the page's card comes this way; empty: the launch reads the
    // game's choices file as before.
    std::string gc_card;
    std::string gc_card_name;
    // The page's LAN play choice and host, for the same reason as the card:
    // a profile keeps its own, and the launch would read the game's file
    // (CodeRabbit on #797). Empty: the launch reads the game's file.
    std::string gc_lan;
    std::string gc_lan_host;
    GcAdapterMode gc_adapter = GcAdapterMode::Off;
    bool gc_adapter_forced = false;     // the setting is On: the adapter is tried where Automatic leaves it off
    VideoSettings video;  // its target is set at boot, from its mode
    int language = -1;    // riftwii/gamelang.hpp code; -1: the console's
    WfcServer server = WfcServer::Off;  // online play (wii/launch/wfc.hpp)
    std::string wfc_domain;             // the server's domain; empty for WiiLink and NoSSL
    std::vector<std::uint8_t> cheat_gct;  // empty: no codes (a code build's, then the cheats)
    std::size_t cheat_count = 0;
    // Code builds (wii/launch/codebuilds.hpp), from their gameconfig.txt: where the
    // code list goes (0: the handler's own room), what runs the handler
    // (7: the audio frame, else the video retrace) and the words written
    // before the game starts.
    std::string code_builds;
    bool code_build_in_image = false;  // the builds are inside a .raw image: served as the game's SD card
    std::string code_build_image;      // its name: "pm.raw"
    std::uint32_t code_list_start = 0;
    std::uint32_t code_list_end = 0;
    int code_hooktype = 0;
    std::vector<GamePoke> pokes;
    // Settings > WiiRD debugger (vendor-gecko/README.md): the code handler
    // with the debugger for a PC on a USB Gecko, and whether the game waits
    // at its first frame until the PC lets it go.
    bool wiird_debugger = false;
    bool wiird_pause = false;
    // Picked at Start: the code build starts with its codes, gameconfig.txt
    // and a plugged-in GameCube adapter only, none of RiftWii's other extras.
    bool code_build_plain = false;
    // The code build's crash logs (its Mods page, #496): the crash recorder
    // goes in only with them on, with extras or without.
    bool code_build_crash_logs = false;
    // What a game's Wii Menu button starts, for a headless launch
    // (wii/launch/headless.hpp): a title, or the Wii Menu itself; neither
    // leaves it to the Wii Menu button setting.
    std::uint64_t return_to = 0;
    bool return_to_menu = false;
    // In-game screenshots (wii/hooks/shothook.hpp); demo also shoots by itself.
    bool gc_rumble_off = false;  // Settings > GameCube rumble Off: PADControlMotor does nothing
    // Settings > Controllers > Calibrate a GameCube controller: the
    // stretch for each calibrated controller, for the pad hooks (a Wii
    // game's with USB controllers on, a GameCube game's always).
    bool pad_calibrated = false;
    rtpadcal_table pad_calibration{};
    bool screenshots = false;
    bool screenshots_demo = false;
    bool region_video = false;  // the Region video fix (riftwii/gxpatches.hpp)
    int aspect = -1;              // -1 the game's own, 0 4:3, 1 16:9 (gx_force_aspect)
    bool rumble_off = false;      // gx_rumble_off
    bool speaker_off = false;     // gx_speaker_off
    bool crash_logs = true;       // the game page's switch, also for channels
    bool gc_standin = false;   // GameCube controllers as Wii controllers (#587, runtime/rtgcwii.h)
    bool gc_standin_nunchuk = false;  // ...as a Wii Remote + Nunchuk, else as Classic Controllers
    bool gc_standin_sideways = false;  // ...as a sideways Wii Remote
    bool gc_standin_pointing = false;  // ...as a pointing Wii Remote
    bool gc_standin_gamecube = false;  // ...the other way round: Classic Controllers as GameCube controllers (#658)
    // "Controllers act as" on Default with a USB pad seen in the menu: USB
    // pads as Classic Controllers (gc_standin with the Classic Controller
    // form), the adapter's and the Wii's own GameCube controllers as they are.
    bool gc_usb_classic = false;
    // The game's own layout for the stand-in's form (#658 step 5: a stand-in
    // pack's layout file, the player's sd:/riftwii/layouts/<game ID>.txt over
    // it; riftwii/padlayout.hpp), read while the card is RiftWii's; present
    // false: the form's built-in layout. gc_layout_swap: its sticks trade jobs.
    GcLayout gc_layout;
    bool gc_layout_swap = false;
    std::vector<GcLaunchContext> gc_layout_contexts;  // its contexts for the form (layouts by situation, chords)
    std::vector<GcGesture> gc_layout_gestures;        // its gestures, by number - 1 (part 4)
    // The pack's layout file those came from ("" for none), so a network
    // pack's can be read again once the launch has copied it down
    // (ReloadNetworkPadLayout).
    std::string gc_layout_pack;
    // The stand-in's form, from the flags above.
    GcShape gc_standin_shape() const {
        return gc_standin_nunchuk    ? GcShape::Nunchuk
               : gc_standin_sideways ? GcShape::Sideways
               : gc_standin_pointing ? GcShape::Pointing
                                     : GcShape::Classic;
    }
    bool region_strings = false;  // the Region strings fix (gx_country_strings)
    bool pack_keeps_saves = false;  // a pack's <savegame> decides where the saves go
    // The launch that starts this game again after its own Reset (the HOME
    // Menu's), as headless_launch_arguments (riftwii/launchargs.hpp) writes
    // it: same game, same packs, choices and settings. Empty: the Reset is
    // left to the game, which restarts without its packs.
    std::vector<std::string> restart_args;
};
void SetLaunchExtras(LaunchExtras extras);
// What SetLaunchExtras set, for a launch that does not go through
// boot_game (a GameCube game's: wii/launch/gcplugin.cpp hands its cheats to
// the gamecube plugin).
const LaunchExtras& CurrentLaunchExtras();
// Only the game's crash-log switch, for the test build's raw boot commands:
// unlike SetLaunchExtras it leaves USB alone, since those commands may
// already run under the image's cIOS.
void SetLaunchCrashLogs(bool crash_logs);
// A network (RiiFS) pack's layout file and its gestures reach the card with
// the launch's network copy (SyncNetworkPackages), after PrepareLaunchExtras
// first looked for them: read them again from the copy, before the game's
// extras are planned. Nothing for any other pack's layout.
void ReloadNetworkPadLayout();
// The GameCube adapter for a GameCube game (runtime/gc/gc_gcad.h), by
// Settings > GameCube adapter and the rules Wii games follow on the IOS
// the game keeps (`game_on_usb`: d2x reads the USB drive for it): true
// with the /dev/usb/hid handle the game takes over, its HID version and
// the adapter's v5 device id (-1: none); false when the adapter stays off
// (the reason is in the log).
// `ven_fd`: /dev/usb/ven for wired Xbox 360 pads, -1: none.
bool TakeGcAdapterForGameCube(bool game_on_usb, std::int32_t& fd, std::uint32_t& version, std::int32_t& known_dev,
                              std::int32_t& ven_fd);

// The menu's word on the next launch: a pack keeps its own saves.
bool LaunchPackKeepsSaves();

// A Wii U: its Wii mode has the BC-NAND title (00000001-00000200), a Wii
// has none. Asked once.
bool is_wii_u();

// With AHBPROT off (the Homebrew Channel's way), opens the running IOS's
// NAND permission check until the last matching close, so the Wii Menu's and the
// cIOSes' own files can be read and written. `who` names the caller in
// the log. False without AHBPROT access or when the check was not found.
bool open_nand_permissions(const char* who);
// Puts it back, when the IOS patched is still the one running. Every
// successful open_nand_permissions is followed by this once its files are read.
void close_nand_permissions(const char* who);

// With AHBPROT off, makes the running IOS's ES leave hardware access on
// for the next IOS it starts (as USB Loader GX and WiiFlow do before their
// cIOS reloads), so a Homebrew Channel app that asks for it still has it
// under the cIOS. Until the running IOS's next reload. `who` names the
// caller in the log. False without AHBPROT access or when ES's check was
// not found.
bool keep_hardware_access(const char* who);
// Test switches from settings.txt (debug_off = a, b, ...; docs/DEVELOPING.md).
bool debug_off(const char* what);

// Reloads IOS, runs the apploader and jumps to the game. Only returns on
// failure. The caller must have shut down its own GUI, audio and pads;
// the SD card is unmounted here because the IOS reload kills its fd.
// `options` by value: callers move theirs in (a pack's main.dol and
// replacements can be megabytes, and the launch needs them only once).
bool boot_game(const DiscProbe& probe, BootOptions options, std::string& error);

// Whether a launch may put the pad code in (Settings > GameCube adapter not
// Off, or USB pads configured or plugged in), so the pads plugin is loaded
// while the SD card is still RiftWii's (PadsPluginForLaunch). Never for
// CTGP-R started natively (`ctgpr_native`, launch_preloads_pads): CTGP-R
// takes none of RiftWii's in-game extras, and its own plugin needs the arena.
bool LaunchMayTakePadCode(bool ctgpr_native);

// A new launch: the next LaunchMayTakePadCode looks at the Wii's own
// GameCube ports again. Within one launch the first look's answer stands,
// so a controller plugged in midway can't ask for the pads plugin after
// the storage it is on has gone.
void ForgetGcPortCheck();

// Starts a WiiWare or Virtual Console game installed on the Wii with
// RiftWii's own loader, so the game gets Back to RiftWii: reloads the IOS
// its TMD asks for, has ES run it as its own title (ES_Identify, so its
// saves are its own), copies its program into memory and jumps to it.
// Returns only when it did not start, with `error` saying why; the caller
// then lets the system start the title as the Wii Menu does. Check
// reload_terminal_failure() first: after that, nothing more may be tried.
bool boot_channel(ChannelBootFiles files, std::string& error);

}  // namespace riftwii::wii

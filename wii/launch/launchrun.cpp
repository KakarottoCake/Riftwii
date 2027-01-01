// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "launchrun.hpp"
#include "launchsession.hpp"
#include "d2xsave.hpp"
#include "d2xsd.hpp"
#include "netplayarm.hpp"
#include "wiinethook.hpp"
#include "progress.hpp"
#include "playtimemark.hpp"
#include "riftwii/ctgpconfig.hpp"
#include "riftwii/textlines.hpp"
#include "riftwii/wfstitle.hpp"
#include "riftwii/imagevolume.hpp"

#include <fat.h>
#include <gccore.h>
#include <ogc/machine/processor.h>
#include <ogc/system.h>
#include <strings.h>
#include <sys/stat.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

#include "boot.hpp"
#include "padhook.hpp"
#include "channel.hpp"
#include "ctgpr.hpp"
#include "ctgpupdatenet.hpp"
#include "di.hpp"
#include "frontend.hpp"
#include "gameextras.hpp"
#include "gclaunch.hpp"
#include "i18n.hpp"
#include "ios_reload.hpp"
#ifdef RIFTWII_TEST_BUILD
#include "iosmemory.hpp"
#include "piecewrite.hpp"
#endif
#include "log.hpp"
#include "plugins.hpp"
#include "disclight.hpp"
#include "memlimits.hpp"
#include "menuios.hpp"
#include "menumusic.hpp"
#include "modplan.hpp"
#include "netpacks.hpp"
#include "sdfile.hpp"
#include "loadersettings.hpp"
#include "riftwii/sharednand.hpp"
#include "sharednandfind.hpp"
#include "textfile.hpp"
#include "tvshape.hpp"
#include "umsdev.hpp"
#include "usbprobe.hpp"
#include "wfsdrive.hpp"

namespace riftwii::wii {

// A Wii netplay launch (sd:/riftwii/netplay.txt): every console plays on
// the host's save (boot.cpp's netplay save steps), which the host reads and
// a guest's folder gets during the setup, after d2x's NAND emulation would
// have started. So d2x keeps no save for netplay, and only a host sharing
// its own save reads this console's.
struct NetplaySaveUse {
    std::uint8_t role = 0;  // 1 host, 2 guest, 3 watcher; 0 for no netplay
    bool fresh = false;     // the room's Save: Fresh (no console's save)
    bool any() const { return role != 0; }
    bool reads_own() const { return role == 1 && !fresh; }
};

// Reading the file uses up the room's arm (netplayarm.hpp), so it is armed
// again for boot_game's own read; a launch the room didn't arm is no netplay.
// Also loads the wiinet plugin early, while the SD card / USB drive is still
// mounted and before any IOS reload; a missing or wrong-version plugin stops
// the launch immediately with the loader's refusal text.
static bool NetplaySaves(NetplaySaveUse& use, std::string& error) {
    use = NetplaySaveUse{};
    if (!NetplayArmed()) return true;
    WiinetConfig cfg;
    const bool read = read_wiinet_config(cfg, error);
    ArmNetplay();
    if (!read) return false;
    if (cfg.enabled) {
        use.role = cfg.role;
        use.fresh = cfg.fresh_save;
    }
    return true;
}

namespace {

std::string basename_of(const std::string& disc_path);

bool g_force_ctgpr_native = false;  // autorun's "ctgpnative" (test builds)

// The CTGP-R pack starts CTGP-R's own channel app, with d2x serving a USB or
// SD image as the disc, as its way of starting. A file ctgpnative.txt in the
// running boot.dol's folder opts out: the native launch is used instead when
// its files are on the card.
std::string ctgpr_native_file() {
    std::string folder = plugin::Directory();
    const std::string plugins = "plugins/";
    if (folder.size() >= plugins.size() &&
        folder.compare(folder.size() - plugins.size(), plugins.size(), plugins) == 0)
        folder.erase(folder.size() - plugins.size());
    if (!folder.empty() && folder.back() != '/') folder.push_back('/');
    return folder + "ctgpnative.txt";
}

bool ctgpr_native_opted() {
    if (g_force_ctgpr_native) return true;
    return FileExists(ctgpr_native_file());
}

// The native CTGP-R launch, only when opted into (ctgpnative.txt).
bool ctgpr_native_chosen(const std::string& game_id, const std::string& app) {
    if (!ctgpr_native_opted()) return false;
    return ctgpr_native_wanted() && ctgp_is_native_stand_in(game_id, app);
}

// Whether one of the chosen packs is CTGP-R's own XML (ctgpr.xml): with
// the channel's boot.dol missing, homebrew_app_stand_in does not see the
// swap at all, and the channel launch must stop rather than patch the game.
bool ctgpr_pack_chosen(const std::vector<PackageChoices>& packages) {
    for (const PackageChoices& p : packages) {
        const std::string name = basename_of(p.xml_sd_path);
        if (strcasecmp(name.c_str(), "ctgpr.xml") == 0) return true;
    }
    return false;
}

std::string basename_of(const std::string& disc_path) {
    const auto slash = disc_path.find_last_of('/');
    return slash == std::string::npos ? disc_path : disc_path.substr(slash + 1);
}

// CTGP Revolution's channel, started under a d2x cIOS: its own IOS exploit
// can wait forever there for hardware access, so sd:/ctgpr/config.ini gets
// "disable_ios_exploit = yes" in [exploit] unless the player set that key.
// On d2x's virtual disc (a USB or SD image) that key is set to yes whatever
// it was, and so are "[sd] compatible_mode" and "[exploit] disable_patches": the
// channel then reloads into the d2x cIOS before the game, and d2x carries
// its fragment list across that reload (it saves it to the NAND when a
// disc game's program reloads IOS, and the reloaded cIOS reads it back).
// Before any IOS reload, while libfat has the card. Returns false, with
// `error` set, when a virtual disc's changed file
// cannot be written: the channel would then run its own IOS exploit, which
// can hang under d2x.
bool SetCtgpDefaults(const std::string& given_app, bool virtual_disc, std::string& error) {
    const std::string folder = "sd:/apps/ctgpr/";
    // Compared as the card resolves it: "sd:/apps/ctgpr/./boot.dol" or a
    // doubled slash is still the channel, and must not skip the check of
    // an interrupted update below.
    const std::string app = ctgp_canonical_app_path(given_app);
    if (app.size() <= folder.size() || strncasecmp(app.c_str(), folder.c_str(), folder.size()) != 0 ||
        app.find('/', folder.size()) != std::string::npos)
        return true;
    struct stat st;
    errno = 0;
    if (stat("sd:/ctgpr", &st) != 0) {
        // No CTGP-R folder: nothing to set up or recover. A card that can't
        // say is not "no folder": the channel must not start on a pack an
        // interrupted update may have left half-written.
        if (errno == ENOENT || errno == ENOTDIR) return true;
        logf("CTGP-R: the SD card could not say whether sd:/ctgpr is there (%s), so CTGP-R was not started\n",
             strerror(errno));
        error = tr("the SD card could not be read; try again");
        return false;
    }
    if (!S_ISDIR(st.st_mode)) return true;
    // An update RiftWii was installing was cut off and could not be undone:
    // CTGP-R must not start on a half-written blob.bin.
    if (!CtgpPackReady(error)) return false;
    const char* path = "sd:/ctgpr/config.ini";
    // No file yet: the defaults go into an empty one.
    std::string text;
    ReadWholeFile(path, text);
    // Each key: [section] key, the value it had ("" = not set), whether
    // RiftWii changed it. On a virtual disc every key is set to yes; on a
    // real disc only disable_ios_exploit is added when missing.
    struct Key {
        const char* section;
        const char* name;
        std::string old_value;
        bool changed;
    };
    // Without compatible_mode the channel retries its reload into IOS36.
    // d2x redirects only the first try, so the retry loses the virtual disc.
    // Disable the channel's short pattern patches across MEM2: they can hit
    // d2x modules, and d2x already grants the access the patches seek.
    Key keys[3] = {{"exploit", "disable_ios_exploit", "", false},
                   {"sd", "compatible_mode", "", false},
                   {"exploit", "disable_patches", "", false}};
    if (virtual_disc) {
        for (Key& k : keys) k.changed = riftwii::ini_set(text, k.section, k.name, "yes", &k.old_value);
    } else {
        std::string probe = text;  // only to read the old value
        riftwii::ini_set(probe, keys[0].section, keys[0].name, "yes", &keys[0].old_value);
        keys[0].changed = riftwii::ctgp_config_defaults(text);
    }
    const int count = virtual_disc ? 3 : 1;
    bool any = false;
    for (int i = 0; i < count; ++i) any = any || keys[i].changed;
    bool written = !any;
    if (any) {
        written = WriteWholeFile(path, text.data(), text.size());
        if (!written) logf("CTGP: could not write %s\n", path);
        else forget_sd_layout();
    }
    for (int i = 0; i < count; ++i) {
        const Key& k = keys[i];
        const char* was = k.old_value.empty() ? "not set" : k.old_value.c_str();
        if (!k.changed)
            logf("CTGP: config.ini [%s] %s = %s, left as it is\n", k.section, k.name, was);
        else
            logf("CTGP: config.ini [%s] %s = yes (was %s)%s\n", k.section, k.name, was,
                 written ? "" : ", NOT written");
    }
    if (!written && virtual_disc) {
        error = tr("CTGP-R's settings file (sd:/ctgpr/config.ini) could not be written, so nothing was started. Check that the SD card is not locked or full.");
        return false;
    }
    return true;
}

// Before the compile, from the packs' own places (d2xnandemu.hpp): the
// compile's table can only be checked after the probe that turns d2x's
// emulation on.
bool packages_need_sd(const std::vector<PackageChoices>& packages) {
    std::vector<std::string> xml_paths;
    for (const PackageChoices& p : packages) xml_paths.push_back(p.xml_sd_path);
    return packs_need_sd(xml_paths);
}

bool any_on_usb(const std::vector<PackageChoices>& packages) {
    for (const PackageChoices& p : packages) {
        if (riftwii::is_usb_path(p.xml_sd_path)) return true;
    }
    return false;
}


}  // namespace

void TakeCardBackFromD2x() {
    if (usb_held_by_d2x_fat()) release_d2x_saves();
    if (!sd_held_by_d2x_fat()) return;
    if (!release_d2x_saves()) return;
    if (fatMountSimple("sd", sd_interface())) LogReopen();
}

// every later IOS reload (the menu's own) would land in the cIOS instead.
void ClearIosReloadBlock(std::string& error) {
    if (!di::ios_reload_block_active()) return;
    std::string why;
    if (di::set_ios_reload_block(false, 0, why)) {
        logf("d2x: IOS reload block cleared\n");
        return;
    }
    logf("d2x: IOS reload block could not be cleared (%s)\n", why.c_str());
    error += "; restart the console before starting another game";
}

Session::~Session() {
#ifdef RIFTWII_TEST_BUILD
    if (from_ios_piece) {
        close_piece_image();
        EndIosPieceGame();  // first: until then it has the card or the drive
    }
#endif
    release_wiinet_plugin("the Wii netplay launch ended");
    TakeCardBackFromD2x();  // nothing unless d2x's FAT module still holds the card
    if (keep_reload_block) return;
    std::string ignored;
    ClearIosReloadBlock(ignored);
}

bool Session::ensure_probe(std::string& error) {
    if (probed) return true;
#ifdef RIFTWII_TEST_BUILD
    error = IosPieceHeldProblem();
    if (!error.empty()) return false;
#endif
    ProgressStage(source.kind == LaunchSource::Kind::Disc ? "Reading the disc" : "Opening the game image", 3);
    // Load the wiinet plugin first when netplay is armed, while the SD card
    // and USB drive are still mounted and before any IOS reload. Wii netplay
    // never uses the pads plugin (boot.cpp turns off adapter/stand-in/home),
    // so skip pads when netplay is armed.
    NetplaySaveUse netplay;
    if (!NetplaySaves(netplay, error)) return false;
    // A RiftPlay guest or watcher gets the host's TV shape (boot.cpp's
    // take_netplay_host_settings), which arrives too late for this:
    // a Wii U keeps its own shape, not this console's choice for the game.
    if (netplay.role >= 2) SetTvShape(TvShape::Console);
    // The pads plugin is read from where RiftWii runs (the USB drive or the
    // SD card, wii/core/plugins.cpp), so it is loaded before anything takes
    // that storage away: an image's activation and a disc's cIOS reload for
    // packs on the USB drive close the drive and bring back only the SD
    // card, and d2x's NAND emulation then takes the card for the game's
    // saves. A launch that turns out to take no pad code lets it go
    // (release_pads_plugin); one that needs it and can't have it stops
    // with the loader's reason (fetch_pad_build).
    // A disc launch can lose the USB drive too: with the GameCube adapter
    // on, settle_gc_adapter gives the menu's USB back before the pad code
    // is fetched (release_menu_usb_for_game), so a RiftWii run from the
    // drive loads its plugin here, while the drive is still mounted
    // (CodeRabbit CLI on #593).
    const bool plugins_off_sd = plugin::Directory().rfind("sd:", 0) != 0;
    const bool storage_goes =
        source.kind != LaunchSource::Kind::Disc || (usb_packs && MenuCiosSlot() == 0) || plugins_off_sd;
    if (storage_goes && !pads_plugin && !netplay.any())
        pads_plugin = std::make_shared<PadsPluginForLaunch>(LaunchMayTakePadCode(ctgpr_native));
#ifdef RIFTWII_TEST_BUILD
    if (from_ios_piece) {
        if (netplay.any()) {
            error = "RiftWii's piece in IOS does not work with RiftPlay yet";
            return false;
        }
        D2xFragmentList rvz_map;
        if (!prepare_piece_image(source.game, rvz_map, error)) return false;
        const D2xFragmentList& map = source.game.format == UsbImageFormat::Rvz ? rvz_map : source.game.fragments;
        if (!StartIosPieceGame(source.game, map, error) || !open_piece_image(source.game, error))
            return false;
        open_usb_for_packs();
        if (!probe_image(error)) return false;
        probed = true;
        return true;
    }
#endif
    if (source.kind != LaunchSource::Kind::Disc) {
        bool active = false;
        // Saves on the SD card kept by d2x (wii/storage/d2xsave.hpp): the
        // folders and the Wii's save first, under the menu's IOS. Not
        // for an RVZ on the card (RiftWii reads it from the card while
        // the game runs) or a game whose title ID is not known.
        bool d2x_ready = false;
        bool must_stop = false;
        if (netplay.any() && !own_saves_dir.empty()) {
            // A guest's or watcher's own save, and a Fresh host's, isn't
            // used; a host sharing its save must be able to read it.
            if (netplay.reads_own() && own_saves_on_usb) {
                error = "Saves: RiftPlay can't share a save kept on the USB drive. Pick another Saves choice for the "
                        "game.";
                return false;
            }
            logf("Saves: RiftWii's own save code, not d2x's NAND emulation: %s\n",
                 netplay.reads_own() ? "netplay shares this save during its setup, after d2x would have started"
                                     : "netplay plays on a throwaway save on the SD card, not this console's");
        } else if (own_saves_on_usb && running_in_dolphin()) {
            // Dolphin's own IOS has no d2x to keep a folder on the USB drive.
            error = "Saves: the emulated NAND on the USB drive needs d2x's NAND emulation, which Dolphin does not have";
            return false;
        } else if (!own_saves_dir.empty() && !running_in_dolphin()) {
            std::string why;
            if (source.game.title_id == 0) why = "the game's title ID is not known";
            // On the USB drive (#487) the SD card stays RiftWii's: packs,
            // code builds and an RVZ's tables on it are no trouble.
            else if (own_saves_on_usb && !usb_d2x_nand_partition(own_saves_dir, own_saves_usb_partition, why)) {}
            else if (own_saves_on_usb) d2x_ready = prepare_d2x_saves(source.game, own_saves_dir, own_saves_clone,
                                                                     own_saves_clone_empty, why, &own_saves_whole, must_stop);
            else if (sd_after_probe)
                why = "RiftWii reads the SD card while the game loads and runs (packs or a code build on it), and "
                      "d2x's FAT module must have the card to itself";
            // An RVZ on any drive: its group table and stub are files on the
            // SD card (sd:/riftwii/rvz), read and written at the launch, and
            // the runtime holds the card for the game's reads.
            else if (source.game.format == UsbImageFormat::Rvz)
                why = "an RVZ game (RiftWii keeps its group table on the SD card and reads the card as it runs)";
            else d2x_ready = prepare_d2x_saves(source.game, own_saves_dir, own_saves_clone,
                                                    own_saves_clone_empty, why, &own_saves_whole, must_stop);
            // RiftWii's own save code would start on a copy that isn't whole.
            if (!d2x_ready && must_stop) {
                error = "Saves: " + why;
                return false;
            }
            // RiftWii's own save code keeps saves on the SD card only: a
            // USB folder d2x cannot keep stops the launch rather than
            // saving somewhere the player did not choose.
            if (!d2x_ready && own_saves_on_usb) {
                error = "Saves: the emulated NAND on the USB drive can't be used: " + why;
                return false;
            }
            if (!d2x_ready) logf("Saves: RiftWii's own save code, not d2x's NAND emulation (%s)\n", why.c_str());
        }
        // When every slot fails, the first one's reason is the one to
        // show (249: "not a d2x cIOS", not "251 is not installed").
        // A drive d2x cannot read is said after every slot, each reason
        // once with the slots that gave it: another slot's d2x base may
        // reach the port (a Wii U's d2x often sees one rear port only).
        std::string first_error;
        std::vector<D2xSlotFailure> usb_failures;
        int used_slot = 0;
        // A tester's Newer took IOS249 with IOS251 chosen in Settings, and
        // nothing in the log said why.
        if (!source.cios_note.empty()) logf("cIOS: %s\n", source.cios_note.c_str());
        // CTGP-R started natively takes none of RiftWii's adapter code, so
        // the adapter doesn't pick its cIOS (#716).
        const std::vector<int> cios_order =
            image_cios_order(source.game, source.cios_slot, sd_in_use, !ctgpr_native);
        std::string slots;
        for (int slot : cios_order) slots += (slots.empty() ? "IOS" : ", IOS") + std::to_string(slot);
        logf("%s: %s will try cIOS slots in this order: %s\n",
             source.kind == LaunchSource::Kind::Usb ? "USB" : "SD", source.game.id.c_str(), slots.c_str());
        D2xFragmentList rvz_map;
        if (!prepare_image_launch(source.game, rvz_map, error)) return false;
        for (int slot : cios_order) {
            if (activate_image_game(source.game, rvz_map, slot, frag_storage, frag_storage_bytes, log_path, error,
                                    block_ios_reload)) { active=true; used_slot=slot; break; }
            if (reload_terminal_failure()) return false;
            if (d2x_usb_drive_failed()) {
                usb_failures.push_back({slot, error});
            } else if (first_error.empty()) {
                first_error = error;
            }
            // A call d2x never answered can't be cancelled, and another IOS
            // reload with it outstanding may hang: no further slot.
            if (ums::Stuck()) break;
        }
        if (!active) {
            if (!usb_failures.empty()) error = d2x_usb_slots_summary(usb_failures, first_error);
            else if (!first_error.empty()) error = first_error;
            return false;
        }
        // Before the partition is opened: d2x turns its NAND
        // emulation on only while no title runs. A game on the SD card
        // itself only with d2x on base 56 or 57 (USB Loader GX's rule:
        // the others cannot read the game and keep the save on one card).
        // (The pads plugin was loaded at the start, while the card was
        // RiftWii's.)
        if (d2x_ready) {
            const int base = d2x_base(used_slot);
            std::string why;
            const D2xNandScope scope = own_saves_whole ? D2xNandScope::WholeNand : D2xNandScope::GamePaths;
            const bool sd_game_wrong_base =
                !own_saves_on_usb && source.game.device == ImageDevice::Sd && base != 56 && base != 57;
            if (sd_game_wrong_base) {
                logf("Saves: RiftWii's own save code, not d2x's NAND emulation (a game on the SD card with d2x "
                     "base %d; d2x keeps both on one card on base 56 or 57)\n", base);
            } else {
                // The play log's place for the next start (#642), noted while the
                // card is still RiftWii's. Only whole-NAND emulation redirects the
                // Wii Menu's play_rec.dat; with game paths only, the record stays
                // on the Wii's own NAND, so the note says so.
                PlayTimeLaunchNand(scope == D2xNandScope::WholeNand ? own_saves_dir : std::string());
                d2x_saves = enable_d2x_saves(own_saves_dir, why, scope, nullptr, nullptr, own_saves_usb_partition);
                if (!d2x_saves) {
                    // Emulation did not come on: the game writes to the Wii's own NAND.
                    if (!own_saves_on_usb && !sd_held_by_d2x_fat()) PlayTimeLaunchNand("");
                    if (own_saves_on_usb) {
                        error = "Saves: " + why;
                        return false;
                    }
                    // d2x's FAT module would not let go of the card: RiftWii's
                    // own save code could not reach it, so the launch stops
                    // here (the session gives the card back if it can).
                    if (sd_held_by_d2x_fat()) {
                        error = "Saves: " + why;
                        return false;
                    }
                    logf("Saves: RiftWii's own save code, not d2x's NAND emulation (%s)\n", why.c_str());
                }
            }
        }
        open_usb_for_packs();
        if (!probe_image(error)) return false;
    } else {
        // A disc's saves go through RiftWii's own save code, which keeps
        // them on the SD card only (#487).
        if (own_saves_on_usb && (!netplay.any() || netplay.reads_own())) {
            error = "Saves: the emulated NAND on the USB drive is for games started from the SD card or the USB drive; "
                    "choose another save location on this disc's page";
            return false;
        }
        // Cover status cannot identify a swap that happened between menu
        // polls. Keep the launch's full probe independent of the page cache.
        di::disc_cache().begin_launch();
        if (usb_packs && MenuCiosSlot() == 0) {
            if (!activate_disc_cios(source.cios_slot, log_path, error)) return false;
            on_cios = true;
            // A heap damaged across the reload (a tester's Wii U) would
            // only fail later, somewhere else: stop here, with the reason.
            if (!mem::CheckHeap("after the cIOS reload")) {
                error = "RiftWii's memory was damaged during the reload into IOS" +
                        std::to_string(IOS_GetVersion()) + " (the details are in boot.log)";
                return false;
            }
            // The menu's music again (debug_off = musicresume keeps it quiet).
            if (!debug_off("musicresume")) LaunchMusicResumeAfterReload();
        }
        open_usb_for_packs();
        if (!probe_disc(probe, error)) return false;
        mem::CheckHeap("after the disc probe");
    }
    probed = true;
    return true;
}

#ifdef RIFTWII_TEST_BUILD
bool Session::use_ios_piece(std::string& error) {
    if (!IosPieceStarted() || source.kind == LaunchSource::Kind::Disc) return true;
    error = IosPieceGameProblem(source);
    from_ios_piece = error.empty();
    return from_ios_piece;
}
#endif

bool Session::probe_image(std::string& error) {
    logf("%s: virtual-disc probe\n", source.kind == LaunchSource::Kind::Usb ? "USB" : "SD");
    ProbeOptions virtual_disc;
    virtual_disc.virtual_source = true;
    if (!probe_disc(probe, error, virtual_disc)) return false;
    mem::CheckHeap("after the disc probe");
    if (probe.header.game_id != source.game.id || probe.header.version != source.game.revision ||
        probe.header.disc_number != source.game.disc_number) {
        error="d2x virtual disc identity does not match the selected image";
        return false;
    }
    // Dragon Quest X's disc only installs the game, with IOS59's WFS
    // drivers, which no cIOS has; from an image it cannot.
    if (probe.wfs_install_disc) {
        error = "Dragon Quest X's disc installs the game onto its own USB drive with the Wii's IOS59, which "
                "cannot read a disc image";
        if (const std::uint64_t installed = WfsTitleForDisc(probe.header.game_id))
            error += "; the installed game (" + wfs_title_text(installed) + ") starts from Wii channels";
        else
            error += "; install it from the disc with the Wii Menu, then start it from Wii channels";
        return false;
    }
    return true;
}

// A failure is only logged here: the pack that needs the drive says
// why when it is read.
void Session::open_usb_for_packs() {
    if (!usb_packs) return;
    std::string why;
    if (ums::OpenWaiting(why, 20)) logf("USB: d2x's /dev/usb2 opened for the packs, before the game partition\n");
    else logf("USB: d2x's /dev/usb2 for the packs: %s\n", why.c_str());
    mem::CheckHeap("after d2x's USB device");
}

bool Session::ensure_layout(std::string& error) {
    if (!ensure_probe(error)) return false;
    if (laid_out) return true;
    if (!read_partition_layout(partition, error)) return false;
    mem::CheckHeap("after the file table");
    laid_out = true;
    return true;
}

// A GameCube game as its launch takes it: on the card or the USB drive,
// with the d2x slot picked for it (used on the USB drive).
static GcImage gc_image_of(const LaunchSource& source) {
    GcImage image;
    image.path = source.game.path;
    image.id = source.game.id;
    image.patch_source = source.game.gc_patch_source;
    image.cios_slot = source.cios_slot;
    image.cios_note = source.cios_note;
    return image;
}

bool RunBoot(bool allow_ios_fallback, std::string& error, const LaunchSource& source) {
    DiscLightActivity discLight;
    if (source.game.gamecube) return LaunchGcGame(gc_image_of(source), {}, error);
    SetTvShapeForWiiGame();
    Session s(source, "sd:/riftwii/boot.log");
#ifdef RIFTWII_TEST_BUILD
    if (!s.use_ios_piece(error)) return false;
    if (s.from_ios_piece) {
        PieceSaves asked;
        asked.allowed = PieceSavesAllowed();
        asked.game_on_usb = source.kind == LaunchSource::Kind::Usb;
        error = piece_saves_problem(asked);
        if (!error.empty()) {
            s.from_ios_piece = false;
            return false;
        }
        const std::string user = LaunchCardUser();
        if (!user.empty()) {
            s.from_ios_piece = false;
            error = source.kind == LaunchSource::Kind::Usb
                        ? "a game RiftWii's piece reads from the USB drive can't have this yet: " + user
                        : "the card is the game's alone with RiftWii's piece, and this launch has " + user;
            return false;
        }
    }
#endif
    if (!s.ensure_probe(error)) return false;
    BootOptions options;
    options.allow_ios_fallback = allow_ios_fallback;
    options.preserve_current_ios = source.kind != LaunchSource::Kind::Disc || MenuCiosSlot() != 0;
#ifdef RIFTWII_TEST_BUILD
    // An RVZ has RiftWii's code beside it, which can write the request of the game's own Reset.
    if (s.from_ios_piece && PieceSavesAllowed() && s.source.game.format == UsbImageFormat::Rvz &&
        !FindPieceWritePlaces(s.source.game, {}, options.piece_writes, error))
        return false;
#endif
    return boot_game(s.probe, std::move(options), error);
}

bool ProbeInserted(std::string& game_id, std::string& title, std::string& error,
                   std::uint8_t* revision, std::uint8_t* disc_number) {
    if (!di::open(error)) return false;
    bool inserted = false;
    if (!di::cover_status(inserted, error)) return false;
    if (!inserted) {
        error = "no disc in the drive";
        return false;
    }
    // The menu only needs the header; an opened partition would leave a
    // d2x Menu IOS refusing USB for the rest of the session.
    DiscProbe probe;
    ProbeOptions options;
    options.header_only = true;
    if (!probe_disc(probe, error, options)) return false;
    game_id = probe.header.game_id;
    title = probe.header.title;
    if (revision) *revision = probe.header.version;
    if (disc_number) *disc_number = probe.header.disc_number;
    return true;
}

// A compile's warnings and notes for the log. A big mod has a note per
// file and every log line is a card write, so past kMaxNoteLines only the
// skipped files and the names several disc files have are listed, up to that
// many of each, and the rest counted.
void LogCompileNotes(const CompiledMod& mod) {
    constexpr std::size_t kMaxNoteLines = 60;
    LogBatch batch;
    for (const MissingModInput& input : mod.missing_inputs) {
        if (input.kind == MissingModInputKind::Folder) {
            logf("Mods: %s is missing the folder %s; the files it would bring will be left out.\n",
                 input.pack.c_str(), input.external.c_str());
            continue;
        }
        logf("Mods: %s is missing %s; its %s changes will be left out.\n", input.pack.c_str(),
             input.external.c_str(), input.kind == MissingModInputKind::Memory ? "memory patch" : "file");
    }
    for (const std::string& w : mod.warnings) logf("  warning: %s\n", w.c_str());
    if (mod.notes.size() <= kMaxNoteLines) {
        for (const std::string& n : mod.notes) logf("  %s\n", n.c_str());
        return;
    }
    std::size_t skipped = 0, several = 0, hidden = 0;
    for (const std::string& n : mod.notes) {
        bool show = false;
        if (is_multiple_matches_note(n))
            show = ++several <= kMaxNoteLines;
        else if (n.find("skipped") != std::string::npos)
            show = ++skipped <= kMaxNoteLines;
        if (show)
            logf("  %s\n", n.c_str());
        else
            ++hidden;
    }
    if (hidden == 0) return;
    logf("  (%u more note(s): files placed, relocated or created, or past %u of a kind)\n",
         static_cast<unsigned>(hidden), static_cast<unsigned>(kMaxNoteLines));
}

bool CompileSelection(const std::vector<PackageChoices>& packages, CompiledMod& out, std::string& error, const LaunchSource& source) {
    DiscLightActivity discLight;
    Session s(source, "sd:/riftwii/boot.log");
    s.usb_packs = any_on_usb(packages);
    if (!s.ensure_layout(error)) return false;
    CompiledMod mod;
    if (!compile_packages(packages, s.probe, s.partition, mod, error)) return false;
    mod.source_identity = s.probe.header.identity();
    mod.has_source_identity = true;
    LogCompileNotes(mod);
    logf("%u package(s): %u table entries, %u relocation(s), %u memory patch(es)\n",
         static_cast<unsigned>(packages.size()), static_cast<unsigned>(mod.entries.size()),
         static_cast<unsigned>(mod.relocations.size()), static_cast<unsigned>(mod.memory.size()));
    out = std::move(mod);
    return true;
}

// The folder of the Saves choice "SD, emulated NAND" (empty for the other
// choices). False when it cannot be used: the launch stops with the reason
// rather than keep the save somewhere the player did not choose.
bool FindSharedSaves(const std::string& save_mode, const std::string& game_id, std::string& shared,
                     std::string& error) {
    shared.clear();
    if (save_mode != "emunand" || game_id.empty() || LaunchPackKeepsSaves()) return true;
    std::string why;
    if (find_shared_nand(game_id, shared, why)) return true;
    error = "Saves: " + why;
    return false;
}

// The game page's Saves for a launch (a pack's own <savegame> wins: then
// none). Headless runs pass "nand".
void SetOwnSaves(Session& s, const std::string& save_mode, const std::string& game_id,
                 const std::string& shared_nand) {
    if (LaunchPackKeepsSaves()) return;
    const SaveOverride own = resolve_save_override(save_mode, "", game_id, shared_nand);
    s.own_saves_dir = own.dir;
    s.own_saves_clone = own.clone;
    s.own_saves_clone_empty = own.clone_into_empty;
    s.own_saves_on_usb = shared_nand_on_usb(own.dir);
    // Only the shared emulated NAND can be a whole one; RiftWii's own save
    // folders hold one game's save.
    s.own_saves_whole = !shared_nand.empty() && own.dir == shared_nand && Settings().emunand_keeps == "all";
}

// Riivolution's "file" device is there for a pack's code: Pulsar's loader
// and the like, put in by memory patches, or a pack's own main.dol.
static bool PacksCarryCode(const CompiledMod& mod) {
    return !mod.memory.empty() || !mod.main_dol.empty();
}

// d2x keeps the save (the runtime leaves it alone), else the runtime
// serves the folder's title/<type>/<id>/data. A pack's <savegame> as
// before.
void KeepOwnSaves(const Session& s, bool xml_saves, BootOptions& options) {
    if (xml_saves || options.savegame_dir.empty()) return;
    if (s.d2x_saves) {
        logf("Saves: kept by d2x's NAND emulation in %s\n", options.savegame_dir.c_str());
        options.savegame_dir.clear();
        options.savegame_clone = false;
        options.savegame_clone_empty = false;
        // A pack's <dlc> still needs the runtime to answer the game's
        // requests for its contents (d2x's saves on the USB drive leave the
        // SD card, where the DLC folder is, to RiftWii).
        options.install_resident = !options.table_entries.empty() || !options.replacements.empty() ||
                                   !options.relocations.empty() || !options.dlc_dir.empty();
        return;
    }
    options.savegame_own = true;
}

static void set_mod_options(BootOptions& options, CompiledMod& mod, const SaveOverride& saves,
                            const std::string& dir, bool xml_saves, const FileDeviceConfirmation& confirm_file_device) {
    options.install_resident = !mod.entries.empty() || !mod.mem.empty() || !mod.relocations.empty() ||
                               !dir.empty() || !mod.dlc_dir.empty();
    // Only a pack's own code (memory patches, a replaced main.dol) opens the
    // "file" device, so a pack of tracks or textures alone needs no question.
    if (PacksCarryCode(mod)) options.confirm_file_device = confirm_file_device;
    // Move the compiled mod: main.dol and replacements can be megabytes.
    options.table_entries = std::move(mod.entries);
    options.replacements = std::move(mod.mem);
    options.relocations = std::move(mod.relocations);
    options.memory_patches = std::move(mod.memory);
    options.main_dol = std::move(mod.main_dol);
    options.banner_names = mod.banner_names;
    options.savegame_dir = dir;
    options.savegame_clone = xml_saves ? mod.savegame_clone : saves.clone;
    options.savegame_clone_empty = !xml_saves && saves.clone_into_empty;
    options.dlc_dir = mod.dlc_dir;
    options.netplay_packs = std::move(mod.netplay_packs);
    options.netplay_files = mod.files_print;
    options.netplay_media = std::move(mod.netplay_media);
    if (!xml_saves && !saves.note.empty()) logf("Saves: %s\n", saves.note.c_str());
}

bool BootCompiled(CompiledMod&& mod, std::string& error, const LaunchSource& source,
                  const std::string& save_mode, const std::string& game_id,
                  const FileDeviceConfirmation& confirm_file_device) {
    DiscLightActivity discLight;
    SetTvShapeForWiiGame();
    Session s(source, "sd:/riftwii/boot.log");
    std::string shared_nand;
    if (!FindSharedSaves(save_mode, game_id, shared_nand, error)) return false;
    SetOwnSaves(s, save_mode, game_id, shared_nand);
    s.sd_in_use = !mod.entries.empty() || !mod.savegame_dir.empty() || !mod.dlc_dir.empty() ||
                  (!s.own_saves_dir.empty() && !s.own_saves_on_usb);
    // A <dlc> folder is always read from the SD card, at the launch and by
    // the runtime while the game runs.
    s.sd_after_probe = packs_need_sd(mod.xml_paths) || entries_need_sd(mod.entries) || !mod.dlc_dir.empty() ||
                       !CurrentLaunchExtras().code_builds.empty();
    if (!s.ensure_probe(error)) return false;
    if (mod.has_source_identity && !same_disc_identity(mod.source_identity, s.probe.header.identity())) {
        error = "disc changed since preflight; recompile the selected packages";
        return false;
    }
    // The UI's save separation applies only when no <savegame external>
    // patch claimed a folder (XML wins); headless runs pass "nand".
    const SaveOverride saves = resolve_save_override(save_mode, mod.savegame_dir, game_id, shared_nand);
    const bool xml_saves = !mod.savegame_dir.empty();
    const std::string dir = xml_saves ? mod.savegame_dir : saves.dir;
    BootOptions options;
    options.allow_ios_fallback = true;
    options.preserve_current_ios = source.kind != LaunchSource::Kind::Disc || MenuCiosSlot() != 0;
    set_mod_options(options, mod, saves, dir, xml_saves, confirm_file_device);
    KeepOwnSaves(s, xml_saves, options);
    return boot_game(s.probe, std::move(options), error);
}

// Asked on every redraw by the menu's notes, so worked out once and kept;
// CtgprNativeForget makes the next ask look at the card again (after the packs
// are scanned).
static bool g_native_opted_known = false;
static bool g_native_opted_in = false;

bool CtgprNativeOptedIn() {
    if (!g_native_opted_known) {
        g_native_opted_in = ctgpr_native_opted() && ctgpr_native_wanted();
        g_native_opted_known = true;
    }
    return g_native_opted_in;
}

void CtgprNativeForget() { g_native_opted_known = false; }

bool CtgprPackGoesThroughRunLaunch(const std::vector<PackageChoices>& packages, const std::string& game_id) {
    // An RMC game with CTGP-R's pack chosen goes through RunLaunch even when
    // the channel's boot.dol is missing (homebrew_app_stand_in does not see
    // the swap then), so RunLaunch can refuse instead of the game being patched.
    if (game_id.compare(0, 3, "RMC") == 0 && ctgpr_pack_chosen(packages)) return true;
    std::string app, dropped;
    return homebrew_app_stand_in(packages, game_id, app, dropped) && ctgp_is_native_stand_in(game_id, app);
}

#ifdef RIFTWII_TEST_BUILD
void ForceCtgprNativeLaunch(bool on) {
    g_force_ctgpr_native = on;
}
#endif

bool RunLaunch(const std::vector<PackageChoices>& packages, std::string& error, const LaunchSource& source,
               const std::string& save_mode, const std::string& game_id,
               const MissingModConfirmation& confirm_missing, const FileDeviceConfirmation& confirm_file_device) {
    DiscLightActivity discLight;
    // A GameCube game: RiftWii's own loader, its packs served past the image.
    if (source.game.gamecube) return LaunchGcGame(gc_image_of(source), packages, error);
    {
        // A pack that only swaps the game's executable for a Homebrew
        // Channel app (CTGP Revolution 1.03's channel): the app is started
        // the way the Homebrew Channel starts it, not loaded as the game. It
        // reads the game from the disc drive itself. For a disc, before a
        // probe or an IOS reload would take its IOS and hardware access
        // away; for a game on the USB drive or the SD card, after d2x was
        // set up to serve that game as the disc (the reload into the cIOS
        // ends the hardware access; the app runs under the cIOS).
        std::string app, dropped;
        bool stand_in = homebrew_app_stand_in(packages, game_id, app, dropped);
        if (!stand_in && game_id.compare(0, 3, "RMC") == 0 && ctgpr_pack_chosen(packages)) {
            // With the channel's boot.dol missing homebrew_app_stand_in does
            // not see CTGP-R's swap at all. The native launch does not read
            // that file, so it goes on when opted into with its files ready;
            // otherwise the launch stops here rather than patch the game.
            struct stat st;
            if (stat("sd:/apps/ctgpr/boot.dol", &st) != 0 || !S_ISREG(st.st_mode)) {
                if (ctgpr_native_opted() && ctgpr_native_wanted()) {
                    app = "sd:/apps/ctgpr/boot.dol";
                    stand_in = true;
                } else {
                    error = tr("CTGP-R's channel (sd:/apps/ctgpr/boot.dol) is missing, so nothing was started. Put CTGP-R's apps/ctgpr folder on the SD card.");
                    logf("%s\n", error.c_str());
                    return false;
                }
            }
        }
#ifdef RIFTWII_TEST_BUILD
        if (stand_in && IosPieceStarted()) {
            error = "the packs start another app, which does not check for RiftWii's piece";
            return false;
        }
#endif
        if (stand_in) {
            // The app or CTGP-R sets its own shape, from the console's.
            SetTvShape(TvShape::Console);
            logf("Mods: the packs only replace the game's executable with %s, a Homebrew Channel app: started as "
                 "the Homebrew Channel starts it, not loaded as the game%s\n",
                 app.c_str(), dropped.empty() ? "" : ("; " + dropped + " does not apply to it").c_str());
            // CTGP-R's own channel app (not another app that stands in for the game).
            const bool ctgpr_channel = ctgp_is_native_stand_in(game_id, app);
            // Mario Kart Wii on the SD card: d2x would read it through its
            // own SD driver while CTGP-R resets the same card for its files,
            // and d2x then reads the wrong sectors (ctgplaunch.hpp says
            // more). Stops before config.ini is touched or IOS is reloaded.
            if (ctgp_sd_image_blocked(game_id, app, source.kind == LaunchSource::Kind::Sd)) {
                logf("CTGP-R: the game's image is on the SD card, which CTGP-R also reads for its own files; d2x "
                     "cannot share the card with it, so nothing was started\n");
                error = tr("CTGP-R can't start Mario Kart Wii from the SD card, because CTGP-R uses the SD card for its own files. Put Mario Kart Wii on a USB drive, or use the disc.");
                return false;
            }
            if (ctgpr_channel && !ctgpr_native_chosen(game_id, app))
                logf("CTGP-R channel: launch chosen: CTGP-R's own channel app %s is started (%s)\n", app.c_str(),
                     ctgpr_native_opted() ? "the native launch is opted into but its files are not set up"
                                          : "the native launch is not opted into");
            if (ctgpr_native_chosen(game_id, app)) {
                // The native launch: RiftWii loads the game itself and places
                // CTGP-R's code in it (docs/CTGPR.md), in place of the
                // channel. Offline only. Narrowed to CTGP-R's own channel swap
                // on Mario Kart Wii: another pack that swaps main.dol for some
                // other homebrew app is started below as an ordinary app, with
                // none of CTGP-R's Mario Kart Wii hooks.
                logf("CTGP-R: native launch (the CTGP-R Channel app is not started)\n");
                // CTGP-R's own code keeps the save in sd:/riivolution/save/RMC?/ and
                // shows "Continue without saving" without it. The pack's
                // <savegame clone> cannot run here (its XML is not applied), so
                // the Wii's save is copied in once, now, under the menu's IOS
                // (before the probe can reload it). A failure never stops the
                // launch: the card is left as it was and the game says so itself.
                {
                    std::string why;
                    if (!SeedCtgprSdSave(game_id, why))
                        logf("CTGP-R save: not copied (%s); the save will not be kept on the card, and the game may "
                             "start without saving\n", why.c_str());
                }
                Session s(source, "sd:/riftwii/boot.log");
                s.ctgpr_native = true;
                // CTGP's files are read from the card after the probe, and
                // CTGP's own code reads the card in the game.
                s.sd_in_use = true;
                s.sd_after_probe = true;
                if (!s.ensure_layout(error)) return false;
                BootOptions options;
                options.allow_ios_fallback = true;
                options.preserve_current_ios =
                    source.kind != LaunchSource::Kind::Disc || MenuCiosSlot() != 0 || s.on_cios;
                // The error is already in the player's words and names CTGP-R.
                if (!prepare_ctgpr_launch(s.probe.header.game_id, options.ctgpr, error)) return false;
                return boot_game(s.probe, std::move(options), error);
            }
            if (source.kind != LaunchSource::Kind::Disc) {
                // The app reloads IOS itself (CTGP asks for IOS37), which
                // would drop d2x and the game with it: d2x blocks that.
                Session s(source, "sd:/riftwii/boot.log");
                bool no_fat32 = false;
                if (ctgpr_channel && !prepare_channel_partition_layout(s.source.game, error, &no_fat32)) {
                    logf("CTGP-R channel: the virtual disc's partition layout could not be prepared (%s)\n", error.c_str());
                    // The common case (an NTFS-only drive) gets its fix on
                    // screen; boot.log keeps the detail for the rest.
                    error = no_fat32
                        ? tr("CTGP-R's channel needs a FAT32 partition on this USB drive, and RiftWii found none it can use. On a computer, shrink a partition on the drive and add a small FAT32 one (64 MB is enough); your games stay where they are.")
                        : tr("CTGP-R's game image could not be prepared. The reason is in sd:/riftwii/boot.log.");
                    return false;
                }
                if (!SetCtgpDefaults(app, true, error)) return false;
                s.block_ios_reload = true;
                const bool probed = s.ensure_probe(error);
                if (ctgpr_channel)
                    logf("CTGP-R channel: d2x virtual disc from %s: %s\n",
                         source.kind == LaunchSource::Kind::Usb ? "USB" : "SD",
                         probed ? ("set up, the disc reads as " + s.probe.header.game_id).c_str()
                                : ("FAILED: " + error).c_str());
                std::string ignored;
                // closepart: the partition stays open, so ES still names the
                // disc's title when the app reloads IOS (d2x keeps its
                // virtual disc across a reload only for a disc game).
                if (debug_off("closepart")) logf("Homebrew app: debug_off: the disc's partition stays open\n");
                else di::close_partition(ignored);
                if (!probed) {
                    ClearIosReloadBlock(error);
                    return false;
                }
                di::close();
                s.keep_reload_block = true;
                logf("Homebrew app: d2x serves %s as the disc for it\n", source.game.id.c_str());
            } else if (!SetCtgpDefaults(app, false, error)) {
                return false;
            }
            logf("Homebrew app: IOS%d, hardware access %s\n", IOS_GetVersion(),
                 *reinterpret_cast<volatile u32*>(0xCD800064) == 0xFFFFFFFFu ? "on" : "off");
            // CTGP-R's channel app is started without the libogc argument
            // block, exactly as the Homebrew Channel and the apploader leave
            // it: its start-up memory check hashes that block (0x80004008 in
            // the channel's first segment), and a filled one made the check
            // fail when d2x served the virtual disc (the block's 12 bytes were
            // the whole difference: crc 0xf07e20fc vs the normal 0xa9399ae0).
            if (ctgpr_channel) logf("CTGP-R channel: starting %s\n", app.c_str());
            // The channel turns MEM2 protection on (MEM_PROT 0x0d8b420a = 1)
            // and then clears MEM2 below its start, which IOS leaves at
            // 0x13620000; d2x's plugins live in 0x13400000-0x1361ffff, so the
            // clear wipes them and the channel's first IOS reload loses the
            // virtual disc ("insert disc"). The start moved down to
            // 0x13400000 (above the IPC buffer at 0x133e0000-0x133fffff,
            // which the channel uses too) makes the channel's own switch
            // protect them. Done right before the start, with hardware access
            // and only under a cIOS: StartHomebrewApp reloads IOS only on
            // the menu's IOS58 (a fresh one for the app), and any IOS reload
            // puts the start back, so here it stays until the app runs. If
            // the start fails, the old value goes back.
            bool moved = false;
            u16 protection_before = 0;
            if (ctgpr_channel && source.kind != LaunchSource::Kind::Disc && IOS_GetVersion() != 58 &&
                *reinterpret_cast<volatile u32*>(0xCD800064) == 0xFFFFFFFFu) {
                protection_before = read16(0xCD8B420C);
                write16(0xCD8B420C, 0x3400);
                const u16 now = read16(0xCD8B420C);
                moved = true;
                logf("CTGP-R channel: MEM2 protection start moved from 0x%04x to 0x%04x (0x13400000) so the "
                     "channel's clear keeps d2x's plugins\n",
                     protection_before, now);
                if (now != 0x3400) logf("CTGP-R channel: the readback is not 0x3400, the move did not take\n");
            }
            release_wiinet_plugin("another app starts");  // it never comes back here
            if (StartHomebrewApp(app, error, !ctgpr_channel)) return true;
            if (moved) {
                write16(0xCD8B420C, protection_before);
                logf("CTGP-R channel: MEM2 protection start put back to 0x%04x\n", protection_before);
            }
            if (ctgpr_channel) logf("CTGP-R channel: it did not start: %s\n", error.c_str());
            ClearIosReloadBlock(error);
            return false;
        }
    }
    SetTvShapeForWiiGame();
    // Keep one session across activation, DI probing, package compilation and
    // boot. In particular, a USB fragment list must survive the cIOS reload.
    Session s(source, "sd:/riftwii/boot.log");
    s.usb_packs = any_on_usb(packages);
    std::string shared_nand;
    if (!FindSharedSaves(save_mode, game_id, shared_nand, error)) return false;
    SetOwnSaves(s, save_mode, game_id, shared_nand);
    s.sd_in_use = !packages.empty() || (!s.own_saves_dir.empty() && !s.own_saves_on_usb);
    s.sd_after_probe = packages_need_sd(packages) || !CurrentLaunchExtras().code_builds.empty();
#ifdef RIFTWII_TEST_BUILD
    if (IosPieceStarted() && source.kind != LaunchSource::Kind::Disc) {
        // What is known before anything is changed; the rest once the packs are compiled.
        const std::string user = LaunchCardUser();
        PieceSaves asked;
        asked.allowed = PieceSavesAllowed();
        asked.game_on_usb = source.kind == LaunchSource::Kind::Usb;
        asked.folder = !s.own_saves_dir.empty();
        asked.folder_on_usb = s.own_saves_on_usb;
        asked.whole_nand = s.own_saves_whole;
        error = piece_saves_problem(asked);
        if (s.usb_packs && source.kind != LaunchSource::Kind::Usb)
            error = "RiftWii's piece reads packs on the USB drive only beside a game on that drive";
        else if (!error.empty()) {}
        else if (!user.empty())
            error = "this launch has " + user + ", which was never tried with a game that RiftWii's piece plays";
        else s.use_ios_piece(error);
        if (!s.from_ios_piece) return false;
    }
#endif
    if (!s.ensure_layout(error)) return false;
    CompiledMod mod;
    if (!compile_packages(packages, s.probe, s.partition, mod, error)) return false;
    LogCompileNotes(mod);
#ifdef RIFTWII_TEST_BUILD
    if (s.from_ios_piece) {
        const bool usb = std::any_of(mod.entries.begin(), mod.entries.end(),
                                     [](const rt_entry& entry) { return entry.kind == RT_KIND_USB; });
        PieceSaves asked;
        asked.allowed = PieceSavesAllowed();
        asked.game_on_usb = IosPieceHasDrive();
        asked.savegame = !mod.savegame_dir.empty();
        asked.dlc = !mod.dlc_dir.empty();
        error = piece_saves_problem(asked);
        if (error.empty() && usb && !IosPieceHasDrive())
            error = "a pack has files on the USB drive, which RiftWii's piece can't do yet with this game";
        if (!error.empty()) {
            return false;
        }
    }
#endif
    if (!mod.missing_inputs.empty()) {
        if (confirm_missing) {
            if (!confirm_missing(mod.missing_inputs)) {
                logf("Mods: the player went back because selected mod files are missing.\n");
                error.clear();  // a cancellation, not a failed launch
                return false;
            }
            logf("Mods: the player chose Play anyway with missing mod files.\n");
        } else {
            logf("Mods: selected files are missing; this unattended launch continues without a question.\n");
        }
    }
    // A pack on the USB drive whose files turned out to be on the SD card:
    // the runtime would read the card that d2x's emulation holds, and the
    // emulation cannot be turned off once the game's partition is open.
    // The launch stops (the session gives d2x's card back) rather than put
    // two drivers on the card. Saves d2x keeps on the USB drive leave the
    // card to RiftWii (#487), so only saves on the card stop the launch.
    const bool d2x_has_the_card = s.d2x_saves && !s.own_saves_on_usb;
    if (d2x_has_the_card && entries_need_sd(mod.entries)) {
        error = "a pack on the USB drive has files on the SD card, which d2x's NAND emulation keeps to itself while "
                "the game runs: move the pack's files to the USB drive, or pick another Saves choice for the game";
        return false;
    }
    // The same for a pack's <dlc>: its folder is read from the SD card only,
    // which is only known once the packs are compiled.
    if (d2x_has_the_card && !mod.dlc_dir.empty()) {
        error = "a pack on the USB drive has downloadable content, which RiftWii reads from the SD card while the "
                "game runs, and d2x's NAND emulation keeps the card to itself: pick another Saves choice for the game";
        return false;
    }
    logf("%u package(s): %u table entries, %u relocation(s), %u memory patch(es)\n",
         static_cast<unsigned>(packages.size()), static_cast<unsigned>(mod.entries.size()),
         static_cast<unsigned>(mod.relocations.size()), static_cast<unsigned>(mod.memory.size()));
    const SaveOverride saves = resolve_save_override(save_mode, mod.savegame_dir, game_id, shared_nand);
    const bool xml_saves = !mod.savegame_dir.empty();
    const std::string dir = xml_saves ? mod.savegame_dir : saves.dir;
    BootOptions options; options.allow_ios_fallback=true;
    options.preserve_current_ios = source.kind != LaunchSource::Kind::Disc || MenuCiosSlot() != 0 || s.on_cios;
    set_mod_options(options, mod, saves, dir, xml_saves, confirm_file_device);
    KeepOwnSaves(s, xml_saves, options);
#ifdef RIFTWII_TEST_BUILD
    // Saves, the "file" device, which writes where a pack's code tells it to, and the request
    // of the game's own Reset: all of it is the work of RiftWii's code beside the game.
    if (s.from_ios_piece && PieceSavesAllowed() &&
        (options.install_resident || s.source.game.format == UsbImageFormat::Rvz) &&
        !FindPieceWritePlaces(s.source.game, options.table_entries, options.piece_writes, error))
        return false;
#endif
    return boot_game(s.probe, std::move(options), error);
}

}  // namespace riftwii::wii

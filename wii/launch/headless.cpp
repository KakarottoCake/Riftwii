// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "headless.hpp"
#include "riitagsend.hpp"

#include <gccore.h>

#include <cstdio>
#include <strings.h>

#include "riftwii/checkedalloc.hpp"
#include "riftwii/gcexecpacks.hpp"
#include "riftwii/parental.hpp"
#include "riftwii/settingsfile.hpp"
#include "textfile.hpp"

#include "launchrun.hpp"
#include "frontend.hpp"
#include "gameextras.hpp"
#include "gameinfo.hpp"
#include "gclaunch.hpp"
#include "ios_reload.hpp"
#include "loadersettings.hpp"
#include "playtimemark.hpp"
#include "riftwii/playtime.hpp"
#include "log.hpp"
#include "memlimits.hpp"
#include "menuios.hpp"
#include "netpacks.hpp"
#include "riftwii/imagevolume.hpp"
#ifdef RIFTWII_TEST_BUILD
#include "iosmemory.hpp"
#include "pieceagain.hpp"
#include "piecewrite.hpp"
#endif

namespace riftwii::wii {
namespace {

constexpr const char* kLogPath = "sd:/riftwii/boot.log";
constexpr const char* kLaunchFile = "sd:/riftwii/launch.txt";
// A GameCube game's switch to another program (runtime/gc's gc_on_boot_dol):
// the GameCube loader makes it at every launch, "--idle--" and the image,
// and the blob turns it into a launch when the game switches. One sector,
// written by the blob as raw bytes: NULs after the text.
constexpr const char* kGcExecFile = "sd:/riftwii/gc/exec.txt";
// A Wii game's own Reset (runtime/resident's rt_reset_on_os_restart): the
// loader makes it at every launch that can take the Reset, "--idle--" and the
// launch that starts the game again, one sector; the runtime writes the
// sector back with "--launch" for its first line when the game's Reset
// runs, and leaves for the RiftWii channel. Read like the GameCube's.
constexpr const char* kRestartFile = "sd:/riftwii/restart.txt";

HeadlessImageMatch wanted(const HeadlessLaunch& request, ImageGame& game, std::string& error) {
    std::string why;
    const auto match = headless_image_match(request, game.path, game.id, game.cached_gamecube, [&] {
        return check_image_game(game, why);
    });
    if (match == HeadlessImageMatch::Unreadable) error = why;
    return match;
}

// Waits for the USB drive and mounts it, listing its games in `catalog`.
// Started straight from another loader, the drive it used may not be
// listed again yet (a tester's WiiFlow plugin: "checking for a device",
// then nothing, 5 ms in). A loader that mounted the drive and handed over
// without letting go of it (libfat's fatInitDefault, then only sd:
// unmounted) leaves IOS's USB stack showing no drive at all: a fresh IOS
// lets go of it.
bool ready_usb_drive(ImageCatalog& catalog, std::string& error) {
    if (!wait_for_usb_drive(4)) {
        logf("USB: reloading the IOS, which lets go of a drive the program before left open\n");
        USB_Deinitialize();
        StartMenuIos(true, true);
        wait_for_usb_drive(10);
    }
    return scan_usb_games(catalog, error);
}

// Finds the game on the drive `from` names, else on the USB drive, the SD
// card and the disc, in that order.
bool select_game(const HeadlessLaunch& h, FrontendState& state, std::string& error) {
    const std::string what = h.path.empty() ? h.game : h.path;
    std::string usb_error;
    // Settings > Drives > Games on a USB drive set to Don't look: no wait of
    // up to 14 s (and an IOS reload) for a drive that isn't meant to be there.
    const bool usb_looked = Settings().usb_games != "off";
    if (!usb_looked && h.from == "usb") {
        error = what + " is on the USB drive, and Settings > Drives > Games on a USB drive is set to Don't look";
        return false;
    }
    if (usb_looked && (h.from.empty() || h.from == "usb")) {
        if (ready_usb_drive(state.usb_catalog, usb_error)) {
            for (std::size_t i = 0; i < state.usb_catalog.games.size(); ++i) {
                const auto match = wanted(h, state.usb_catalog.games[i], error);
                if (match == HeadlessImageMatch::Unreadable) return false;
                if (match == HeadlessImageMatch::Match) return SelectUsbGame(state, i, error);
            }
        }
        if (h.from == "usb") {
            error = what + " is not on the USB drive" + (usb_error.empty() ? "" : " (" + usb_error + ")");
            return false;
        }
    }
    if (h.from.empty() || h.from == "sd") {
        std::string scan_error;
        if (scan_sd_games(state.sd_catalog, scan_error)) {
            for (std::size_t i = 0; i < state.sd_catalog.games.size(); ++i) {
                const auto match = wanted(h, state.sd_catalog.games[i], error);
                if (match == HeadlessImageMatch::Unreadable) return false;
                if (match == HeadlessImageMatch::Match) return SelectSdGame(state, i, error);
            }
        }
        if (h.from == "sd") {
            error = what + " is not on the SD card" + (scan_error.empty() ? "" : " (" + scan_error + ")");
            return false;
        }
    }
    IdentifyDisc(state);
    if (state.game_id.empty() || state.game_id.compare(0, h.game.size(), h.game) != 0) {
        error = h.game.empty() ? std::string("there is no game in the disc drive")
                               : h.game + " was not found on the USB drive" +
                                     (usb_error.empty() ? std::string() : " (" + usb_error + ")") +
                                     ", the SD card or in the disc drive";
        return false;
    }
    return true;
}

// A pack named by its file name alone (sd:/riivolution/ctgp.xml for
// "ctgp.xml"), in any folder the packs were found in.
bool same_pack(const std::string& path, const std::string& xml) {
    if (xml.find_first_of(":/") != std::string::npos) return same_launch_path(path, xml);
    const std::size_t slash = path.find_last_of('/');
    return same_launch_path(slash == std::string::npos ? path : path.substr(slash + 1), xml);
}

// The other loader's picks over RiftWii's saved ones: the packs it named
// on and every other one off, its settings where it gave one.
bool apply_choices(const HeadlessLaunch& h, FrontendState& state, std::string& error) {
    LaunchModel& model = state.model;
    if (h.packs_given) {
        // xml=all: each pack for this game that can be used.
        for (std::size_t i = 0; i < model.packages.size(); ++i) model.set_enabled(i, h.all_packs);
        for (const std::string& xml : h.xmls) {
            bool found = false;
            for (std::size_t i = 0; i < model.packages.size() && !found; ++i) {
                if (!same_pack(model.packages[i].path, xml)) continue;
                found = true;
                if (!model.set_enabled(i, true)) {
                    const LaunchPackage& p = model.packages[i];
                    error = xml + ": " + (!p.valid ? p.detail : "this pack is not for " + state.game_id);
                    return false;
                }
            }
            if (!found) {
                error = xml + " was not found in the pack folders; choose a folder in Settings > Drives";
                return false;
            }
        }
        // A code build by its folder (its path, or its name), its code file,
        // or the name RiftWii keeps it by ("pm.raw/Project+/RSBE01.gct" for
        // one inside an SD image).
        for (const std::string& build : h.code_builds) {
            bool found = false;
            for (std::size_t i = 0; i < model.packages.size() && !found; ++i) {
                const LaunchPackage& p = model.packages[i];
                if (!p.code_build()) continue;
                const std::size_t slash = p.path.find_last_of('/');
                const std::string name = slash == std::string::npos ? p.path : p.path.substr(slash + 1);
                if (!same_launch_path(p.path, build) && !same_launch_path(p.gct_path, build) &&
                    !same_launch_path(name, build) && !same_launch_path(p.file, build))
                    continue;
                found = true;
                if (!model.set_enabled(i, true)) {
                    error = build + ": this code build is not for " + state.game_id;
                    return false;
                }
            }
            if (!found) {
                error = build + " was not found among " + state.game_id + "'s code builds on the SD card";
                return false;
            }
        }
    }
    const GameSettings& g = h.settings;
    GameSettings& to = model.game;
    if (g.video_mode != "global") to.video_mode = g.video_mode;
    if (g.video_width != "global") to.video_width = g.video_width;
    if (g.deflicker != "global") to.deflicker = g.deflicker;
    if (g.borders != "global") to.borders = g.borders;
    if (g.language != "global") to.language = g.language;
    if (g.cios != "global") to.cios = g.cios;
    if (g.server != "global") to.server = g.server;
    return true;
}

// A launch file: the arguments one per line, "--launch" first. Only the
// first kMaxLaunchFileBytes are read (a longer file is not a launch: its cut
// end could be a shortened path), and a file written a sector at a time
// ends in NULs (kGcExecFile, kRestartFile).
bool read_launch_lines(const std::string& path, std::vector<std::string>& args) {
    args.clear();
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    std::string text(kMaxLaunchFileBytes, '\0');
    text.resize(std::fread(&text[0], 1, text.size(), file));
    const bool longer = text.size() == kMaxLaunchFileBytes && std::fgetc(file) != EOF;
    std::fclose(file);
    if (longer) return false;
    return launch_lines_from_text(text, args);
}

// Parental controls (riftwii/parental.hpp) for a start the menu never saw:
// another loader's, or sd:/riftwii/launch.txt, which a pack's zip could
// carry. Nobody is at the menu to type the PIN, so a game they restrict is
// refused, and so is one whose rating cannot be read, as Start does. A
// game's own Reset and a GameCube program switch carry on a game that
// already started, so they are not asked again, but only when they come
// from the files the runtime writes for them (HeadlessSource::Continuation):
// reset=1 or gc_dol= in a request is asked like any other start. (Whoever
// can edit the card can still delete the PIN's line in settings.txt, which
// is how a parent who forgot it gets back in.)
bool parental_allows(const std::string& game_id, std::string& error) {
    const ParentalRules rules = parental_rules(Settings());
    if (!rules.active) return true;
    GameInfo info;
    std::string read_error;
    const GameInfoResult read = FindGameInfo(game_id, {}, info, read_error);
    if (read != GameInfoResult::Found && read != GameInfoResult::NotListed) {
        error = "parental controls are on, and the age rating of " + game_id + " could not be read (" + read_error +
                "); start it from RiftWii's menu with the PIN";
        return false;
    }
    const int minimum_age = read == GameInfoResult::Found ? rating_minimum_age(info.rating_system, info.rating) : -1;
    if (parental_verdict(rules, minimum_age) == ParentalVerdict::Allowed) return true;
    error = "parental controls restrict " + game_id + "; start it from RiftWii's menu with the PIN";
    return false;
}

bool launch(const std::vector<std::string>& args, HeadlessSource request_source, std::string& error) {
    HeadlessLaunch h;
#ifdef RIFTWII_TEST_BUILD
    // Only a game that played through RiftWii's piece in IOS leaves a request that is asked
    // about. The console's own IOS runs again now, so the piece is started anew, or nothing
    // is. A line for the piece from anywhere else is still in `args`, which refuses it.
    std::string piece_game;
    const bool piece = TakePieceAgain(piece_game) && request_source == HeadlessSource::Continuation;
#endif
    if (!parse_headless_launch(args, h, error)) return false;
    const bool continuation = request_source == HeadlessSource::Continuation;
#ifdef RIFTWII_TEST_BUILD
    if (piece) {
        if (!h.reset || h.from != "sd") {
            error = "a request for RiftWii's piece that is not of a game on the SD card that reset itself";
            return false;
        }
        logf("The game played through RiftWii's piece in IOS, with writes to the card allowed, and the question whether "
             "to do that again was answered with yes%s: the piece is started again first\n",
             PieceAgainAnsweredByTestCard() ? " (by the test card's file " RIFTWII_PIECE_AGAIN_FILE ", not by a player)" : "");
        if (!StartIosFromMemory(58, IosPiece::Count, false, error)) {
            if (reload_terminal_failure()) halt_after_terminal_reload();
            return false;
        }
        if (!IosPieceStarted() || !IosPieceHasDisc()) {
            error = "RiftWii's piece is not in IOS58";
            return false;
        }
    }
#endif
    // Settings > Drives > Games on a USB drive set to Don't look: nothing on
    // a USB drive is used, so no wait for one (select_game says so for a
    // game asked for on USB).
    const bool usb_looked = Settings().usb_games != "off";
    bool needs_usb_packs = is_usb_path(Settings().pack_folder);
    for (const std::string& xml : h.xmls) needs_usb_packs = needs_usb_packs || is_usb_path(xml);
    if (usb_looked && needs_usb_packs && !usb_volume_ready()) {
        ImageCatalog catalog;
        std::string why;
        if (!ready_usb_drive(catalog, why)) logf("The USB pack folder could not be read: %s\n", why.c_str());
    }
    // A GameCube game on the SD card goes to RiftWii's own loader. So does
    // one on the USB drive switching to another program on its disc
    // (exec.txt, which names the image's usb: path): the drive is mounted
    // first so the image can be read.
    const bool gc_switch = h.gc_exec || h.gc_tgc != 0;
    bool gc_on_usb = false;
    if (usb_looked && gc_switch && h.from == "usb") {
        ImageCatalog usb_catalog;
        std::string usb_error;
        gc_on_usb = ready_usb_drive(usb_catalog, usb_error);
        if (!gc_on_usb) logf("GameCube: the USB drive with the game could not be mounted (%s)\n", usb_error.c_str());
    }
    GcImage gc;
    if ((h.from.empty() || h.from == "sd" || gc_on_usb) && (!h.game.empty() || !h.path.empty()) &&
        FindGcImage(h.game, h.path, gc)) {
        if (!(continuation && gc_switch) && !parental_allows(gc.id, error)) return false;
        if (h.all_packs || !h.code_builds.empty()) {
            error = "xml=all and code builds are not supported for GameCube games yet";
            return false;
        }
        if (h.gc_exec) {
            gc.exec = true;
            gc.exec_dol = h.gc_dol;
            gc.exec_restart = h.gc_restart;
            gc.exec_args = h.gc_args;
            logf("GameCube: the game switches to the program at disc offset 0x%08x (restart code 0x%08x, %u "
                 "argument(s)): the image starts again with it\n",
                 static_cast<unsigned>(h.gc_dol), static_cast<unsigned>(h.gc_restart),
                 static_cast<unsigned>(h.gc_args.size()));
        }
        if (h.gc_tgc != 0) {
            gc.tgc_offset = h.gc_tgc;
            gc.exec_args = h.gc_args;  // the menu's arguments for that game
            if (h.gc_tgc_args_dropped)
                logf("GameCube: the menu's arguments for that game were left out (longer than RiftWii carries, or not "
                     "all in the game's memory): it starts with its own defaults\n");
            logf("GameCube: exec.txt names the game packed in a TGC image at disc offset 0x%08x (the disc's menu "
                 "started it): the image starts again with that game once the disc shows a TGC there\n",
                 static_cast<unsigned>(h.gc_tgc));
        }
        std::vector<PackageChoices> packs;
        bool limited = false;
        const auto available = h.xmls.empty() ? std::vector<PackFile>() : ListPackFiles(256, limited);
        for (const std::string& x : h.xmls) {
            PackageChoices p;
            p.xml_sd_path = x;
            if (x.find_first_of(":/") == std::string::npos) {
                p.xml_sd_path.clear();
                // A bare name meant sd:/riivolution before a pack folder
                // could be chosen, and still does: a launch file saved then
                // (or a Reset of a pack from there) keeps its pack, even if
                // the chosen folder has one of the same name. Elsewhere only
                // when sd:/riivolution has none.
                const std::string usual = std::string(kPackageDir) + "/" + x;
                for (const PackFile& pack : available) {
                    if (strcasecmp(pack.path.c_str(), usual.c_str()) == 0) {
                        p.xml_sd_path = pack.path;
                        break;
                    }
                }
                for (const PackFile& pack : available) {
                    if (!p.xml_sd_path.empty()) break;
                    if (same_pack(pack.path, x)) {
                        p.xml_sd_path = pack.path;
                        break;
                    }
                }
                if (p.xml_sd_path.empty()) {
                    error = x + " was not found in the pack folders";
                    return false;
                }
            }
            packs.push_back(p);
        }
        // A switch to another program keeps the packs the game started
        // with, and their choices (riftwii/gcexecpacks.hpp), so the program
        // gets the same files and memory patches. Not a game from a TGC
        // image: the packs were for the disc it came from.
        if (h.gc_exec && h.gc_tgc == 0 && h.xmls.empty()) {
            std::string kept;
            if (ReadTextFile(kGcExecPacksFile, kept, kMaxGcExecPacksBytes)) {
                // exec.txt names the image as the launch wrote it.
                const std::string& image_path = h.path.empty() ? gc.path : h.path;
                if (gc_exec_packs_parse(kept, gc.id, image_path, packs)) {
                    logf("GameCube: the program starts with the %u pack(s) the game started with (%s)\n",
                         static_cast<unsigned>(packs.size()), kGcExecPacksFile);
                } else {
                    logf("GameCube: %s is for another game or image, or not whole: the program starts without packs\n",
                         kGcExecPacksFile);
                }
            }
        }
        // The menu hands these over before every launch. Here nothing did,
        // so a game that switches to another program on its disc, or one
        // another loader starts, lost the controllers on the adapter.
        PrepareGcPadSettings();
        return LaunchGcGame(gc, packs, error);
    }
    if (h.gc_exec || h.gc_tgc != 0) {
        error = "a GameCube program switch for an image that is not a GameCube game on the SD card or the USB drive";
        return false;
    }
    FrontendState state;
    InitializeFrontend(state);
    if (!select_game(h, state, error)) return false;
    if (!(continuation && h.reset) && !parental_allows(state.game_id, error)) return false;
    if (h.reset) {
        logf("The game's own Reset: %s starts again, with the packs and choices it had\n", state.game_id.c_str());
    }
    // The pack choices the menu launched the game with (a profile's file,
    // say); the game's own where the launch does not name one.
    if (!h.choices.empty()) state.choices_path = std::string(kChoicesDir) + "/" + h.choices;
    logf("  %s\n", state.disc_status.c_str());
    // A scan that ran out of memory stops part-way and keeps only the packs
    // read so far; launching with those would drop the player's mods
    // without saying so.
    riftwii::OutOfMemoryScope out_of_memory;
    const std::string scan = ScanPackages(state);
    logf("  %s\n", scan.c_str());
    if (out_of_memory.failed()) {
        error = "out of memory reading the packs' folders";
        return false;
    }
    if (!apply_choices(h, state, error)) return false;
    for (const LaunchPackage& p : state.model.packages) {
        if (p.enabled) logf("  pack on: %s\n", p.path.c_str());
    }
    if (const std::string problem = ModPlaceProblem(state); !problem.empty()) {
        error = problem;
        return false;
    }
    if (!CheckCodeBuilds(state, error)) return false;
    PrepareLaunchExtras(state, &h);
    // The previous launch's play time first: RecordPlay replaces its note, so a
    // run of headless launches would otherwise never collect the sessions between (#642).
    // A Reset continuation collects too, and before boot_game replaces play_rec.dat with a
    // record stamped at this launch; it re-arms the note without RecordPlay (no new play).
    // The re-armed note keeps the original note's key (a mod tile's key, not
    // only the game's ID) and its emulated NAND, but only for a Reset
    // continuation of that same game: an outside request naming another game
    // with reset=1 gets its own key, or its session would be judged another
    // game's and lost. With the Message Board off nothing rewrites
    // play_rec.dat, so nothing is counted, as at any launch.
    std::string reset_key = state.game_id, reset_nand;
    if (h.reset && continuation) {
        std::string note_text;
        PlayMarker note;
        if (ReadTextFile(kPlayMarkerPath, note_text, 512) && parse_play_marker(note_text, note) &&
            !note.key.empty() && tile_game_id(note.key) == state.game_id) {
            reset_key = note.key;
            reset_nand = note.emu_nand;
        }
    }
    CollectPlayTime();
    if (h.reset) {
        PlayTimeLaunch(reset_key);
        if (!reset_nand.empty()) PlayTimeLaunchNand(reset_nand);  // the original launch's emulated NAND
    } else {
        RecordPlay(state.game_id);
        TagGame(state.game_id, false);  // before the cIOS reload takes the network
    }
    const LaunchSource source = SelectedSource(state);
    const std::vector<PackageChoices> selections = state.model.selections();
    const auto start = [&] {
        return mem::GuardLaunchMemory(error, [&] {
            return needs_launch_pipeline(!selections.empty(), EffectiveSaveMode(state))
                       ? RunLaunch(selections, error, source, EffectiveSaveMode(state), state.game_id)
                       : RunBoot(true, error, source);
        });
    };
#ifdef RIFTWII_TEST_BUILD
    if (piece && (state.game_id != piece_game || source.game.id != piece_game)) {
        error = "the request is for " + piece_game + ", and the game on the card is another one";
        return false;
    }
    if (piece && !(error = IosPieceGameProblem(source)).empty()) return false;
    const bool booted = LaunchWithPieceSaves(piece, error, start);
#else
    const bool booted = start();
#endif
    if (reload_terminal_failure()) halt_after_terminal_reload();
    LogOpen(kLogPath, true);  // the boot closed it and remounted the card
    return booted;
}

}  // namespace

bool HeadlessArguments(std::vector<std::string>& args, HeadlessSource& source) {
    args.clear();
    source = HeadlessSource::Request;
    if (__system_argv != nullptr && __system_argv->argvMagic == ARGV_MAGIC && __system_argv->argv != nullptr) {
        // Started the way a loader starts Friivolution: argv[1] is its
        // binary FRIIV_CFG (NUL bytes and all), read from the argument
        // buffer itself.
        if (__system_argv->argc >= 2 && __system_argv->argv[1] != nullptr && __system_argv->commandLine != nullptr) {
            const char* start = __system_argv->commandLine;
            const char* cfg = __system_argv->argv[1];
            const std::ptrdiff_t at = cfg - start;
            if (at > 0 && at < __system_argv->length &&
                friiv_launch_args(reinterpret_cast<const std::uint8_t*>(cfg),
                                  static_cast<std::size_t>(__system_argv->length - at), args))
                return true;
            args.clear();
        }
        for (int i = 1; i < __system_argv->argc; ++i) {
            if (__system_argv->argv[i] != nullptr) args.emplace_back(__system_argv->argv[i]);
        }
    }
    if (is_headless_launch(args)) return true;
    // One argument naming a launch file on the SD card: a WiiFlow plugin
    // passes the file picked in its list (sd:/riftmods/Project+.txt). The
    // file is only read, so it starts the same game every time.
    if (args.size() == 1 && args[0].compare(0, 4, "sd:/") == 0) {
        const std::string path = args[0];
        if (read_launch_lines(path, args)) return true;
    }
    // A loader that cannot pass arguments (and Dolphin, which starts a DOL
    // without any) writes them to a file instead, one per line. It is
    // read once: deleted before the launch, so a failed one never repeats.
    if (read_launch_lines(kLaunchFile, args)) {
        std::remove(kLaunchFile);
        return true;
    }
    // A GameCube game's switch to another program, taken up once: the file
    // goes, and the loader makes it again for the next game.
    if (read_launch_lines(kGcExecFile, args)) {
        std::remove(kGcExecFile);
        source = HeadlessSource::Continuation;
        return true;
    }
    // A Wii game's own Reset, taken up once the same way.
    if (!read_launch_lines(kRestartFile, args)) return false;
    std::remove(kRestartFile);
    source = HeadlessSource::Continuation;
    return true;
}

void RunHeadless(const std::vector<std::string>& args, HeadlessSource source) {
    LogOpen(kLogPath);
    std::string line;
    for (const std::string& a : args) line += " " + a;
    logf("RiftWii %s: headless launch:%s\n", RIFTWII_VERSION, line.c_str());
    logf("Running IOS%d rev %d\n", IOS_GetVersion(), IOS_GetRevision());
    std::string error;
    if (!launch(args, source, error)) logf("FAILED: %s\n", error.c_str());
    LogClose();
}

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2009 Tantric (libwiigui template) <https://github.com/dborth/libwiigui>
// SPDX-License-Identifier: GPL-3.0-or-later
#include <fat.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/system.h>
#include <sdcard/wiisd_io.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <vector>

#include "boot.hpp"
#include "tvshape.hpp"
#include "startuptrace.hpp"
#include "nandpermissions.hpp"
#include "homebrew.hpp"
#include "movedchannels.hpp"
#include "nandchannels.hpp"
#include "wfsdrive.hpp"
#include "disccopy.hpp"
#include "gameextras.hpp"
#include "menumusic.hpp"
#include "menusounds.hpp"
#include "screenshot.hpp"
#include "FreeTypeGX.h"
#include "audio.h"
#include "input.h"
#include "menu.h"
#include "video.h"

#include "launchrun.hpp"
#ifdef RIFTWII_TEST_BUILD
#include "autorun.hpp"
#include "netplayarm.hpp"
#endif
#include "headless.hpp"
#include "console.hpp"
#include <cstdio>
#include <ogc/machine/processor.h>

#include "crash.hpp"
#include "gecko.hpp"
#include "gcadapter.hpp"
#include "usbinput.hpp"
#include "startupinput.hpp"
#include "gcrealcard.hpp"
#include "guiscript.hpp"
#include "i18n.hpp"
#include "ios_reload.hpp"
#include "playerassign.hpp"
#include "padhook.hpp"
#include "loadersettings.hpp"
#include "d2xsd.hpp"
#include "di.hpp"
#include "covers.hpp"
#include "entropy.hpp"
#include "fullfont.hpp"
#include "log.hpp"
#include "disclight.hpp"
#include "memlimits.hpp"
#include "menuios.hpp"
#include "usbcatalog.hpp"
#include "usbprobe.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "progress.hpp"
#ifdef RIFTWII_TEST_BUILD
#include "pieceagain.hpp"
#endif
#include <ogc/wiilaunch.h>

#include "reportsend.hpp"
#include "restart.hpp"
#include "wiifont.hpp"
#include "channel.hpp"
#include "ctgpr.hpp"
#include "skin.hpp"
#include "stash.hpp"
#include "plugins.hpp"

// Where the player leaves to (the HOME Menu, wii/menu/rift_menu.cpp): 1 back
// to the loader that started RiftWii (the Homebrew Channel), 2 the Wii
// Menu, 3 Priiloader, 4 power off, 5 the power button, 6 a restart (in
// Priiloader's place where it is not installed).
volatile int ExitRequested = 0;

namespace {

// The drives finish their writes before RiftWii leaves. The log closes
// first: it is a file on the SD card, and every unmount logs a line (the
// menu font's hold, covers.cpp), which after the SD card's own unmount
// would go to a drive that is gone (a restart with a USB drive plugged in
// crashed on a Wii U). Lines after this stay in memory.
void UnmountDrives() {
    riftwii::wii::LogClose();
    fatUnmount("sd:");
    fatUnmount("usb:");
}

// The Homebrew Channel as a title (channel.hpp's HomebrewChannelTitle).
// None installed, or one that will not start, the caller goes on to exit
// (std::exit goes back through the Homebrew Channel's stub when it started
// RiftWii, else to the Wii Menu).
void StartHomebrewChannelTitle() {
    const u64 title = riftwii::wii::HomebrewChannelTitle();
    UnmountDrives();
    if (title == 0 || WII_Initialize() < 0) return;
    WII_LaunchTitle(title);  // returns only when it could not
}

// A game the Wii Menu moved to the SD card gets its contents copied back
// to the Wii first, as the Wii Menu does to start one: the game opens them
// through ES while it runs (movedchannels.hpp). Nothing for any other.
bool StageMovedChannel(u64 title, std::string& error) {
    if (!riftwii::wii::ChannelToStartNand().empty()) return true;
    riftwii::wii::ProgressStage("Copying the game from the SD card to the Wii", 32);
    riftwii::wii::logf("Wii channels: checking whether SD card contents need staging before the game starts.\n");
    riftwii::wii::LogSync();
    return riftwii::wii::mem::GuardLaunchMemory(error, [&] {
        return riftwii::wii::stage_moved_channel(title, [](double done) {
            riftwii::wii::ProgressWithin(static_cast<unsigned long long>(done * 1000), 1000, 32, 45);
        }, error);
    });
}

[[noreturn]] void RestartOrExit(const std::string& message) {
    if (riftwii::wii::CanRestart())
        riftwii::wii::WarmRestart(riftwii::wii::RestartKind::LaunchFailed, message);
    std::exit(0);
}

// The game could not be copied from the SD card: neither RiftWii's loader
// nor the system can start it, so back to RiftWii, which says why.
void StagingFailed(const std::string& error) {
    riftwii::wii::StopDiscLight();
    riftwii::wii::logf("Wii channels: the game could not be copied from the SD card: %s\n", error.c_str());
    RestartOrExit("The game could not be copied from the SD card: " + error);
}

// The system starts the title, as the Wii Menu does; this returns only to
// the Wii Menu. Music kept for the launch is faded out and the audio shut
// down first: left playing, the DSP repeated its last buffer for a second
// or so while the system started the channel (a tester's Everybody Votes
// Channel, which RiftWii's loader hands to the system).
void HandToSystem(u64 title) {
    riftwii::wii::LaunchMusicEnd("the system starts the game");
    riftwii::wii::release_wii_remotes();
    riftwii::wii::SavePlayerOrderAfterShutdown();
    UnmountDrives();
    riftwii::wii::StopDiscLight();
    riftwii::wii::TvShapeLeave();
    if (WII_Initialize() >= 0) WII_LaunchTitle(title);
    // It did not start: the Wii Menu gets the console's own shape.
    riftwii::wii::SetTvShape(riftwii::TvShape::Console);
    riftwii::wii::TvShapeLeave();
    SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
}

// Dragon Quest X (a WFS title, wfsdrive.hpp): its boot program on the Wii
// opens the game on the WFS USB drive through IOS59's WFS drivers, which no
// other IOS has, and IOS59 starts nothing ES_Identify sets up, so only the
// system starts it, as the Wii Menu does. A drive the last USB scan read
// without the game on it goes back to RiftWii, which says why.
void StartWfsTitle(u64 title) {
    std::string detail;
    const riftwii::wii::WfsInstall install = riftwii::wii::WfsInstallOf(title, detail);
    riftwii::wii::logf("Wii channels: a WFS title (Dragon Quest X): %s\n", detail.c_str());
    if (install == riftwii::wii::WfsInstall::Missing) {
        riftwii::wii::StopDiscLight();
        RestartOrExit("Dragon Quest X cannot start: " + detail +
                      ". Install it from its disc with the Wii Menu first.");
    }
    riftwii::wii::logf("Wii channels: the system starts it with IOS59, which reads the WFS drive, as the Wii Menu "
                       "does, with none of RiftWii's loader\n");
    // Its boot program, when the Wii Menu moved it to the SD card, goes
    // back to the Wii first, as for any channel the system starts.
    if (std::string error; !StageMovedChannel(title, error)) StagingFailed(error);
    HandToSystem(title);
}

// A WiiWare or Virtual Console game, on the launch screen (boot.log open):
// RiftWii's own loader starts it with the extras a disc game gets
// (boot_channel). When the loader cannot, a game installed on the Wii is
// started by the system as the Wii Menu starts it, without them;
// WII_LaunchTitle returns only when it could not, and the Wii Menu is then
// the way out. A game of an emulated NAND goes back to RiftWii instead.
void StartChannel(u64 title) {
    riftwii::wii::DiscLightActivity discLight;
    // This also covers channels handed straight to the system, including
    // WFS titles, which never enter RiftWii's channel loader.
    riftwii::wii::NetStopForLaunch();
    // A Virtual Console game draws for 4:3 without being told.
    const bool virtual_console = riftwii::classify_channel(title).kind == riftwii::ChannelKind::VirtualConsole;
    riftwii::wii::SetTvShapeForWiiGame(
        !(riftwii::wii::ChannelToStartWfs() || riftwii::wii::ChannelToStartDirect()) || virtual_console);
    riftwii::wii::logf("Wii channels: starting %08x-%08x\n", static_cast<unsigned>(title >> 32),
                       static_cast<unsigned>(title));
    if (riftwii::wii::ChannelToStartWfs()) {
        StartWfsTitle(title);
        return;
    }
    if (riftwii::wii::ChannelToStartDirect()) {
        riftwii::wii::logf("Wii channels: the system starts it as the Wii Menu does, with none of RiftWii's loader\n");
        if (std::string error; !StageMovedChannel(title, error)) StagingFailed(error);
        HandToSystem(title);
        return;
    }
    riftwii::wii::ProgressStage("Getting the game ready", 30);
    std::string error;
    riftwii::wii::ChannelBootFiles files;
    const std::string emu_nand = riftwii::wii::ChannelToStartNand();
    const bool read = riftwii::wii::mem::GuardLaunchMemory(error, [&] {
        return riftwii::wii::read_channel_boot(title, emu_nand, files, error, riftwii::wii::ChannelToStartIos());
    });
    // Before either way of starting it: the system's needs the contents too.
    if (std::string staging_error; !StageMovedChannel(title, staging_error)) StagingFailed(staging_error);
    if (read) {
        riftwii::wii::boot_channel(std::move(files), error);  // returns only when it did not start
        if (riftwii::wii::reload_terminal_failure()) {
            // The Wii stops here for good: the log shows why.
            riftwii::wii::ConsoleRevealDeferred();
            riftwii::wii::halt_after_terminal_reload();
        }
    }
    // Only a channel that was tried (boot_channel, which starts each launch
    // with no refusal): one whose files couldn't be read can't have been
    // stopped by the pad code, whatever an earlier launch left (CodeRabbit
    // CLI, #593).
    if (read && riftwii::wii::pads_plugin_stopped_launch()) {
        // Without the pad code the system's own start would leave a player
        // whose only controllers are GameCube or USB ones with none: back
        // to RiftWii, which says why.
        riftwii::wii::StopDiscLight();
        riftwii::wii::logf("Wii channels: it did not start: %s\n", error.c_str());
        // d2x's FAT module still holding the SD card (it wouldn't let go of
        // it, boot_channel): RiftWii restarts in place, with no IOS reload,
        // and would mount the card under it. An IOS reload ends the module
        // first, so the restarted RiftWii has the card to itself.
        if (riftwii::wii::sd_held_by_d2x_fat()) {
            std::string reload_error;
            riftwii::wii::release_wii_remotes();
            if (riftwii::wii::reload_ios(IOS_GetVersion(), reload_error, true) ==
                riftwii::wii::ReloadResult::Terminal)
                riftwii::wii::halt_after_terminal_reload();
        }
        // A reload refused before the old IOS went (an ES error) leaves the
        // module running and the card held: no restart onto it (it would
        // mount it as its own). Leaving RiftWii brings the next program up
        // on its own IOS, which ends the module.
        if (riftwii::wii::sd_held_by_d2x_fat()) {
            riftwii::wii::logf("Wii channels: d2x still holds the SD card; leaving RiftWii, not restarting it\n");
            std::exit(0);
        }
        RestartOrExit(riftwii::wii::tr("The game did not start: {1}", {error}));
    }
    if (!emu_nand.empty()) {
        riftwii::wii::StopDiscLight();
        // The Wii does not have it: back to RiftWii, which says why.
        riftwii::wii::logf("Wii channels: it did not start from %s: %s\n", emu_nand.c_str(), error.c_str());
        RestartOrExit("The game did not start: " + error);
    }
    riftwii::wii::logf("Wii channels: RiftWii's loader did not start it (%s); the system starts it as the Wii Menu "
                       "does, without RiftWii's extras (screenshots, the crash recorder, the GameCube adapter, the "
                       "Wii Remote log, cheats, Return to RiftWii)\n",
                       error.c_str());
    // Nor is it told the Aspect ratio picked for it.
    riftwii::wii::SetTvShapeForWiiGame(virtual_console);
    HandToSystem(title);
}

// Anywhere but the loader that started RiftWii, which std::exit returns to.
void LeaveTo(int where) {
    // The next program finds the console's own shape, not the menu's.
    riftwii::wii::SetTvShape(riftwii::TvShape::Console);
    riftwii::wii::TvShapeLeave();
    if (where == 1) {
        // Started by the Homebrew Channel, std::exit goes back through its
        // stub; the drives finish their writes first all the same.
        if (riftwii::wii::StartedByHomebrewChannel()) UnmountDrives();
        else StartHomebrewChannelTitle();
    } else if (where == 4 || where == 5) {
        // Power off and the power button: finish writes, then standby
        // or off as the Wii's own setting says, as the Wii Menu's power
        // button does (a tester's Wii, set to standby, went fully off).
        // SYS_POWEROFF_STANDBY would always mean off, with the red light.
        // The disc drive's motor stops first, while the log can still reach
        // the card, or a disc keeps spinning in standby.
        riftwii::di::stop_motor_for_power_off();
        UnmountDrives();
        SYS_ResetSystem(SYS_POWEROFF, 0, 0);
    } else if (where == 6) {
        // A restart, as the console's own: on a Wii U it is the way back
        // from the Wii side (the vWii's "Wii U Menu" channel restarts too),
        // to the Wii U Menu or whatever starts at boot (Aroma). The drives
        // finish their writes first. Should STM refuse, the Wii Menu exit
        // below still leaves RiftWii.
        UnmountDrives();
        STM_RebootSystem();
        SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
    } else if (where == 2 || where == 3) {
        if (where == 3) {
            // Priiloader looks for "Daco" at 0x8132FFFB when the Wii Menu
            // is loaded and opens its own menu. Without Priiloader the
            // word is ignored and the Wii Menu starts.
            volatile u8* magic = reinterpret_cast<volatile u8*>(0x8132FFFB);
            magic[0] = 'D';
            magic[1] = 'a';
            magic[2] = 'c';
            magic[3] = 'o';
            DCFlushRange(reinterpret_cast<void*>(0x8132FFE0), 0x40);
        }
        SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
    }
}

}  // namespace

void ExitApp() {
    // A background network job (the start's update check) ends first; a
    // theme download is stopped (the next start fetches it again).
    riftwii::wii::NetCancelBackground();
    riftwii::wii::NetWaitForBackground();
    // The cover loader finishes the file it is on before the card goes.
    riftwii::wii::CoverLoaderHold();
    riftwii::wii::MenuMusicStop();
    riftwii::wii::ScreenshotsStop();
    riftwii::wii::GcAdapterMenuEnd();
    riftwii::wii::UsbInputMenuEnd();
    ShutoffRumble();
    ShutdownAudio();
    StopGX();
    riftwii::wii::plugin::ShutdownAll("RiftWii is closing");
    LeaveTo(ExitRequested);
    std::exit(0);
}

namespace {

// A game launch with Settings > Launch screen on Game's box: the box
// stays on the card (ShowLaunchFrame drew it) and the log is held back
// until a button or a failure asks for it (console.hpp).
bool g_log_behind_box = false;

// The launch screen of a continuation (see its call in main). The game's
// name comes from the names list on the card, read for this and let go
// at once so the launch keeps that memory, and never downloaded here: a
// download would hold the black screen up to its timeout. The game's ID
// when the list doesn't have it.
void ShowContinuationScreen(const std::vector<std::string>& args) {
    void* xfb = nullptr;
    int fb_width = 0, fb_height = 0;
    if (!riftwii::wii::ConsoleFramebuffer(xfb, fb_width, fb_height)) return;
    // The progress line looks at the GameCube ports for a button that
    // shows the log (progress.cpp, ShowLogOnButton): nothing started them
    // on this path, and PAD_ScanPads without PAD_Init jumps to nowhere.
    // The Wii Remotes are left off: not every launch path lets go of
    // Bluetooth before handing over (a GameCube one), so the hint names
    // a GameCube controller, and a failure shows the log anyway.
    PAD_Init();
    // Only a GameCube controller in the Wii's own ports can show the log
    // here (the USB adapter isn't started on this path, and a Wii U has no
    // ports): without one plugged in, the log shows from the start, as it
    // did before this screen. The ports answer after SI's first polls.
    bool gamecube_pad = false;
    for (int frame = 0; frame < 4 && !gamecube_pad; ++frame) {
        VIDEO_WaitVSync();
        gamecube_pad = PAD_ScanPads() != 0;
    }
    // The lines logged behind the card are kept, so a button or a failure
    // can show them (as the menu's launch does). Off the screen already for
    // the names list's line, which would flash on the black console.
    riftwii::wii::LogKeepScreen();
    riftwii::wii::LogEchoToScreen(false);
    // The screen's words in the player's language (only the menu loads it
    // otherwise); one the console font can't write shows them in English.
    riftwii::wii::SetMenuLanguage(riftwii::wii::MenuLanguage());
    // And in the player's theme's colours, as the menu's launch screen is.
    riftwii::wii::skin::LoadThemeColors();
    std::string id;
    bool packed_game = false;
    for (const std::string& arg : args) {
        if (arg.compare(0, 5, "game=") == 0) id = arg.substr(5);
        // A bonus disc's menu starting a game packed on it (gc_tgc=):
        // game= is the disc's own ID, not the game's, so no name is shown.
        if (arg.compare(0, 7, "gc_tgc=") == 0) packed_game = true;
    }
    if (packed_game) id.clear();
    std::string title = riftwii::wii::GameTitleOnCard(id);
    if (title.empty()) title = id;
    riftwii::wii::ProgressLaunchScreen(xfb, fb_width, fb_height, riftwii::wii::tr("Starting"), "Starting", title.c_str(),
                                       id.c_str(),
                                       riftwii::wii::tr("Press a button on a GameCube controller to see what RiftWii is doing."),
                                       "Press a button on a GameCube controller to see what RiftWii is doing.",
                                       riftwii::wii::Settings().launch_log == "on" || !gamecube_pad);
}

// Leaves the libwiigui renderer for the disc phase (the GUI thread is
// already halted by MainMenu): its last frame, the launch screen, stays
// up and the log prints into the themed card on it. Music kept for the
// launch plays on, and LaunchMusicEnd shuts the audio down later.
void EnterConsolePhase(bool music_kept) {
    ShutoffRumble();
    if (!music_kept) ShutdownAudio();
    StopGXKeepPicture();
    // The card's inside (menu units 48,176 to 592,384, and the bar's row at
    // 388; wider by PopupExtra on each side on a widescreen menu, as the
    // card is) as frame-buffer pixels: a widescreen menu or a smaller
    // screen size draws the card narrower or smaller than 640x480 would.
    const int extra = PopupExtra();
    int left, top, right, bottom, barTop;
    Menu_MenuToXfb(48 - extra, 176, &left, &top);
    Menu_MenuToXfb(592 + extra, 384, &right, &bottom);
    Menu_MenuToXfb(48 - extra, 388, &left, &barTop);
    left = (left + 1) & ~1;
    const int width = (right - left) & ~7, height = (bottom - top) & ~15;  // whole 8x16 cells
    if (g_log_behind_box)
        riftwii::wii::ConsoleDeferInFrame(Menu_CurrentXfb(), Menu_XfbWidth(), Menu_XfbHeight(), left, top, width, height);
    else {
        riftwii::wii::ConsoleStartInFrame(Menu_CurrentXfb(), Menu_XfbWidth(), Menu_XfbHeight(), left, top, width, height);
        // The launch's lines so far, shown or held behind the box (a
        // launch back from the missing-files question): on screen again.
        // None at the first call.
        riftwii::wii::LogPrintHeld();
    }
    riftwii::wii::CrashSetPhase(riftwii::wii::CrashPhase::Console);
    // Under the log, still on the themed card: the stage and the bar.
    riftwii::wii::ProgressAttach(Menu_CurrentXfb(), Menu_XfbWidth(), Menu_XfbHeight(), left, barTop, width);
}

// After a launch that failed: back to Home (a fresh start, see
// wii/core/restart.hpp; also after two minutes untouched) or out to the
// Homebrew Channel.
void OfferRestart(const std::string& error) {
    // The log says what went wrong: on screen now, over the game's box.
    riftwii::wii::ConsoleRevealDeferred();
    // The failure is the news now: no music under it or the choice below.
    riftwii::wii::LaunchMusicEnd("the launch failed");
    // Players asking for help seldom know where the logs are: say it here,
    // where the failure is, in words a first-time user can follow.
    riftwii::wii::logf("\nTo get help, press A: RiftWii offers to send a problem report\n"
                       "(you don't need to take out your SD card).\n");
    if (!riftwii::wii::CanRestart()) return;
    riftwii::wii::logf("\nA: back to RiftWii   HOME: leave to the Homebrew Channel\n");
    if (riftwii::wii::WaitForChoice(120) != riftwii::wii::ExitChoice::Restart) std::exit(0);
    riftwii::wii::WarmRestart(riftwii::wii::RestartKind::LaunchFailed,
                              "The launch failed: " + error);
}

[[noreturn]] void WaitAndExit() {
    riftwii::wii::logf("Press HOME, Start or RESET to exit.\n");
    riftwii::wii::WaitForExit();
    std::exit(0);
}

void LaunchFailed(const std::string& error) {
    if (riftwii::wii::reload_terminal_failure()) {
        // The Wii stops here for good: the log shows why. The
        // console only writes to the frame, with no IOS call.
        riftwii::wii::ConsoleRevealDeferred();
        riftwii::wii::halt_after_terminal_reload();
    }
    riftwii::wii::LogOpen("sd:/riftwii/boot.log", true);  // boot_game closed it and remounted the card
    riftwii::wii::logf("FAILED: %s\n", error.c_str());
    OfferRestart(error);
}

// libfat's default initializer probes USB as well as SD. Mount only the SD
// card here so autorun and the SD-backed package paths work; USB starts when
// Home reads the drives (wii/storage/usbcatalog.cpp), after the menu IOS is up.
// A few tries: some cards are slow to answer right after the Homebrew
// Channel lets go of them.
#ifdef RIFTWII_TEST_BUILD
bool MountStartupSd(const DISC_INTERFACE* card) {
#else
bool MountStartupSd() {
#endif
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (attempt > 0) {
            riftwii::wii::startup::Mark(riftwii::wii::startup::Step::SdStop);
            riftwii::wii::libogc_sd_stop();
            usleep(250000);
        }
        riftwii::wii::startup::Mark(riftwii::wii::startup::Step::SdStart);
        if (!riftwii::wii::libogc_sd_start()) continue;
        riftwii::wii::startup::Mark(riftwii::wii::startup::Step::SdMount);
#ifdef RIFTWII_TEST_BUILD
        if (fatMountSimple("sd", card)) return true;
#else
        if (fatMountSimple("sd", riftwii::wii::sd_interface())) return true;
#endif
    }
    return false;
}

#ifdef RIFTWII_TEST_BUILD
// The answer was to write nothing, or the card can't be trusted (pieceagain.hpp).
[[noreturn]] void LeaveAfterPieceQuestion() {
    const auto say = riftwii::wii::SayPieceQuestionLeaves;
    if (riftwii::wii::StartedByHomebrewChannel()) {
        say("the Homebrew Channel that started it");
        LeaveTo(1);
        std::exit(0);
    }
    if (riftwii::wii::HomebrewChannelTitle() != 0) {
        say("the Homebrew Channel");
        LeaveTo(1);  // returns when that did not start
    }
    say("the Wii Menu");
    UnmountDrives();
    LeaveTo(2);
    SYS_ResetSystem(SYS_POWEROFF, 0, 0);
    for (;;) VIDEO_WaitVSync();
}

// Mounts the card, and asks first when a game left a request for RiftWii's piece in IOS on it.
// `again` is whether the player wants that game, whose launch is `args`.
bool MountStartupSdAndAsk(std::vector<std::string>& args, bool& again) {
    using riftwii::PieceAgain;
    const PieceAgain result = riftwii::wii::MountAndAskPieceAgain(MountStartupSd, args);
    if (result == PieceAgain::Leave || result == PieceAgain::Failed) LeaveAfterPieceQuestion();
    again = result == PieceAgain::Start;
    return result != PieceAgain::NoCard;
}

// As the headless start in main(), but the question is on the console already.
[[noreturn]] void StartPieceAgain(const std::vector<std::string>& args) {
    riftwii::wii::mem::DetectDolphin();
    if (riftwii::wii::Settings().usb_gecko_log == "on") riftwii::wii::GeckoStart();
    ShowContinuationScreen(args);
    riftwii::wii::CrashSetPhase(riftwii::wii::CrashPhase::Console);
    riftwii::wii::RunHeadless(args, riftwii::wii::HeadlessSource::Continuation);
    riftwii::wii::logf("Press HOME, Start or RESET to exit.\n");
    riftwii::wii::ProgressLogShown();
    riftwii::wii::WaitForExit();
    std::exit(0);
}
#endif

// Started with a path (argv[0]): the Homebrew Channel and the RiftWii
// channel pass the DOL's path; CTGP-R's way back to its channel does not.
bool StartedWithPath() {
    return riftwii::wii::ReadArgv0() != nullptr;
}

// Whether the loader gave a path, as it was before AdoptCtgprReturnPath:
// CTGP-R's way back starts RiftWii under the game's IOS with none.
bool g_started_without_path = false;
// The path CTGP-R's way back left (take_ctgpr_return_note), taken as argv[0]
// when the start gave none; it stays for the whole run, as crt0's would.
bool g_path_from_ctgpr_note = false;
char g_note_command_line[256];
char* g_note_argv[2];

// At the first mount of the card, and again if the card only mounts after the
// restart's fresh IOS.
void AdoptCtgprReturnPath(bool sd_mounted) {
    static bool asked = false;
    if (!asked) g_started_without_path = !StartedWithPath();
    asked = true;
    if (!sd_mounted || g_path_from_ctgpr_note) return;
    // Taken (and deleted) at every start, so a note from a launch that went
    // another way never names the folder of a later start.
    const std::string path = riftwii::wii::take_ctgpr_return_note();
    if (!g_started_without_path || path.empty() || path.size() >= sizeof(g_note_command_line) ||
        __system_argv == nullptr)
        return;
    std::memcpy(g_note_command_line, path.c_str(), path.size() + 1);
    g_note_argv[0] = g_note_command_line;
    g_note_argv[1] = nullptr;
    __system_argv->argvMagic = ARGV_MAGIC;
    __system_argv->commandLine = g_note_command_line;
    __system_argv->length = static_cast<int>(path.size() + 1);
    __system_argv->argc = 1;
    __system_argv->argv = g_note_argv;
    __system_argv->endARGV = g_note_argv + 1;
    g_path_from_ctgpr_note = true;
}

// The Homebrew Channel passes the DOL's path, "usb:/apps/..." when it
// started RiftWii from a USB drive.
bool StartedFromUsb() {
    const char* path = riftwii::wii::ReadArgv0();
    return path && std::strncmp(path, "usb:", 4) == 0;
}

// The menu phase's log: every scan, probe and failure from startup until a
// launch opens boot.log. Each line is synced to the card, so after a hang
// its last line names the step that never finished.
void OpenSessionLog(bool sd_mounted) {
    if (!sd_mounted) {
        riftwii::wii::EntropyStart();  // the console and the clock, at least
        riftwii::wii::TvShapeForMenu();
        return;
    }
    riftwii::wii::startup::Mark(riftwii::wii::startup::Step::LogDirectory);
    mkdir("sd:/riftwii", 0777);
    riftwii::wii::startup::Mark(riftwii::wii::startup::Step::LogRotate);
    const bool rotated = riftwii::wii::RotateSessionLog();
    riftwii::wii::startup::Mark(riftwii::wii::startup::Step::LogOpen);
    riftwii::wii::LogOpen("sd:/riftwii/session.log", !rotated);
    // Settings > USB Gecko log: every line from the session's
    // first (settings.txt is on the card just mounted) goes to the PC too.
    if (riftwii::wii::Settings().usb_gecko_log == "on") {
        if (riftwii::wii::GeckoStart())
            riftwii::wii::logf("USB Gecko log: on, this log also goes to the USB Gecko in slot B\n");
        else
            riftwii::wii::logf("USB Gecko log: on in Settings, but no USB Gecko answers in slot B\n");
    }
    if (!rotated)
        riftwii::wii::logf("The previous session could not be archived; this session is appended to preserve it.\n");
    riftwii::wii::logf("RiftWii %s on %s, IOS%d rev %d\n", RIFTWII_VERSION,
                       riftwii::wii::running_in_dolphin() ? "Dolphin" : "Wii", IOS_GetVersion(), IOS_GetRevision());
    // Who started it: the Homebrew Channel and the RiftWii channel both
    // pass the DOL's path.
    const char* launch_path = riftwii::wii::ReadArgv0();
    riftwii::wii::logf("Started from %s%s\n", launch_path ? launch_path : "(no path given)",
                       g_path_from_ctgpr_note ? " (the path CTGP-R's way back left on the card; the loader gave none)" : "");
    // AHBPROT off (the Homebrew Channel, the channel since version 9): what
    // needs the hardware (IOS patches, the GameCube adapter) can work.
    riftwii::wii::logf("Hardware access: %s\n", read32(0x0D800064) == 0xFFFFFFFF ? "yes" : "no (AHBPROT on)");
    riftwii::wii::TvShapeForMenu();
#ifndef RIFTWII_TEST_BUILD
    // The test driver is left out of release builds (docs/DEVELOPING.md): a
    // card that still has its script from a test run starts the menu.
    struct stat autorun_stat;
    if (stat("sd:/riftwii/autorun.txt", &autorun_stat) == 0 && S_ISREG(autorun_stat.st_mode))
        riftwii::wii::logf("sd:/riftwii/autorun.txt ignored: this build has no test driver (only make -f Makefile.wii TEST=1 builds do)\n");
#endif
    riftwii::wii::EntropyStart();
    // Which title the system is running: the RiftWii channel or the
    // Homebrew Channel (both pass the same path), and the channel installed.
    {
        u64 title = 0;
        std::string who = "unknown";
        if (ES_GetTitleID(&title) >= 0) {
            char id[5] = {};
            for (int i = 0; i < 4; ++i) {
                const char c = static_cast<char>(title >> (24 - 8 * i));
                id[i] = c >= 0x20 && c < 0x7F ? c : '?';
            }
            char text[64];
            std::snprintf(text, sizeof(text), "%08X-%08X (%s)", static_cast<unsigned>(title >> 32),
                          static_cast<unsigned>(title), id);
            who = text;
            if (title == riftwii::wii::ChannelTitle()) who += ", the RiftWii channel";
        }
        unsigned version = 0;
        const bool channel = riftwii::wii::ChannelInstalled(version);
        riftwii::wii::logf("Running title: %s; RiftWii channel %s\n", who.c_str(),
                           channel ? ("version " + std::to_string(version) + " installed").c_str() : "not installed");
    }
    riftwii::wii::EnsureMetaAhbAccess();
    riftwii::wii::mem::LogLimits();
    riftwii::wii::mem::LogUsage("start");
}

}  // namespace

int main() {
    using riftwii::wii::startup::Step;
    riftwii::wii::startup::Mark(Step::NandRecovery);
    riftwii::wii::RecoverNandPermissions();
    riftwii::wii::startup::Mark(Step::Memory);
    // Keeps the loader out of the memory the game's apploader and IOS
    // reloads overwrite (wii/core/memlimits.hpp).
    riftwii::wii::mem::Init();
    riftwii::wii::ReloadCheckInit();
    riftwii::wii::InitNandPermissionLock();
    // Before any thread reads the USB drive (the drive scan, the covers).
    riftwii::wii::InitUsbLock();
    riftwii::wii::startup::Mark(Step::Cards);
    riftwii::wii::InitGcRealCards();
    riftwii::wii::startup::Mark(Step::Restart);
    const riftwii::wii::RestartNote restart = riftwii::wii::TakeRestartNote();
    riftwii::wii::startup::Mark(Step::Crash);
    riftwii::wii::CrashInstall();
    // Looked up now, on the console's own NAND, and remembered: a launch's
    // d2x NAND emulation hides it later (channel.cpp, ChannelTitle).
    riftwii::wii::ChannelTitle();
#ifdef RIFTWII_TEST_BUILD
    std::vector<std::string> piece_args;
    bool piece_again = false;
    bool sd_mounted = MountStartupSdAndAsk(piece_args, piece_again);
#else
    bool sd_mounted = MountStartupSd();
#endif
    AdoptCtgprReturnPath(sd_mounted);
    riftwii::wii::startup::Mark(Step::TestLimits);
    riftwii::wii::mem::TestBallast();  // test builds only
#ifdef RIFTWII_TEST_BUILD
    if (piece_again) StartPieceAgain(piece_args);
#endif

    // Another loader (USB Loader GX) starting a game through RiftWii:
    // no menu (docs/HEADLESS.md).
    riftwii::wii::startup::Mark(Step::ArgumentsRead);
    std::vector<std::string> headless_args;
    riftwii::wii::HeadlessSource headless_source = riftwii::wii::HeadlessSource::Request;
    if (riftwii::wii::HeadlessArguments(headless_args, headless_source)) {
        // A headless start has no log before its first IOS reload, so it
        // asks here; the menu and autorun ask once their logs are open.
        riftwii::wii::mem::DetectDolphin();
        // Settings > USB Gecko log applies here too; no session log opens
        // on this path, so it is asked for directly, before the console:
        // the console then leaves the USB Gecko to the log, instead of
        // mirroring every line to it a second time.
        if (sd_mounted && riftwii::wii::Settings().usb_gecko_log == "on") riftwii::wii::GeckoStart();
        riftwii::wii::ConsoleStart(false);
        // A game carrying on (a GameCube program switch, a Wii game's own
        // Reset) looks like the launch the player saw start: a launch
        // screen with the game's name and a progress bar, the log behind
        // it. Another loader's start keeps its plain log (docs/HEADLESS.md).
        if (headless_source == riftwii::wii::HeadlessSource::Continuation) ShowContinuationScreen(headless_args);
        riftwii::wii::CrashSetPhase(riftwii::wii::CrashPhase::Console);
        riftwii::wii::RunHeadless(headless_args, headless_source);
        riftwii::wii::logf("Press HOME, Start or RESET to exit.\n");
        riftwii::wii::ProgressLogShown();
        riftwii::wii::WaitForExit();
        std::exit(0);
    }

#ifdef RIFTWII_TEST_BUILD
    // The Dolphin harness's test driver (make -f Makefile.wii TEST=1).
    riftwii::wii::startup::Mark(Step::Autorun);
    if (riftwii::wii::AutorunPresent()) {
        // Offline test cards need only autorun.txt. A room launch still requires its settings.
        struct stat settings;
        if (stat("sd:/riftwii/netplay.txt", &settings) == 0) riftwii::wii::ArmNetplay();
        // As the menu does at start: copies a `channelboot` staged last
        // time go before the driver runs again.
        if (sd_mounted) riftwii::wii::UnstageMovedChannels();
        riftwii::wii::ConsoleStart(false);
        riftwii::wii::CrashSetPhase(riftwii::wii::CrashPhase::Console);
        riftwii::wii::RunAutorun();
        if (riftwii::wii::reload_terminal_failure()) riftwii::wii::halt_after_terminal_reload();
        riftwii::wii::WaitForExit();
        std::exit(0);
    }
#endif

    // Home is on screen before the drives are read (a big USB drive takes a
    // while); the disc is only probed when its tile is picked.
    OpenSessionLog(sd_mounted);
    // Before StartMenuIos can reload IOS. With a card the log line above
    // has already asked; without one this is the first question.
    riftwii::wii::mem::DetectDolphin();
    // A chosen cIOS (fakemote's USB pads) must be running before the pads
    // and the drives are brought up.
    if (restart.kind == riftwii::wii::RestartKind::LaunchCancelled) {
        riftwii::wii::logf("Restarted after the player cancelled the launch.\n");
    } else if (restart.kind != riftwii::wii::RestartKind::None) {
        riftwii::wii::logf("Restarted: %s\n", restart.message.c_str());
    }
    int session_slot = 0;
    const char* session_why = "to read a burned disc";
    if (restart.kind == riftwii::wii::RestartKind::BurnedDisc) {
        session_slot = riftwii::wii::BurnedDiscSlot();
    } else if (restart.kind == riftwii::wii::RestartKind::DiscCopy) {
        session_slot = riftwii::wii::DiscCopySlot();
        session_why = "to copy a game disc";
    }
    // Started with no path under an IOS other than the menu's: CTGP-R leaving
    // for its channel (its Mario Kart Channel and Rankings buttons, or its
    // crash handler) loads sd:/apps/riftwii/boot.dol itself and jumps to it,
    // under the game's IOS (a cIOS for a USB game). The menu would stay there
    // and see no USB drive, so it reloads its IOS as after its own restarts.
    const bool started_under_game_ios = g_started_without_path && IOS_GetVersion() != 58;
    if (started_under_game_ios)
        riftwii::wii::logf("Started under IOS%d with no path (CTGP-R's channel button?): reloading the menu's IOS\n",
                           IOS_GetVersion());
#ifdef RIFTWII_TEST_BUILD
    // Starting the session's cIOS mounts the card. One that is not mounted yet is asked about
    // first, below, under a fresh IOS58, and that cIOS comes after it.
    riftwii::wii::StartMenuIos(sd_mounted, restart.kind != riftwii::wii::RestartKind::None || started_under_game_ios,
                               sd_mounted ? session_slot : 0, session_why);
#else
    riftwii::wii::StartMenuIos(sd_mounted, restart.kind != riftwii::wii::RestartKind::None || started_under_game_ios,
                               session_slot, session_why);
#endif
    // A restart mounts the card before the fresh IOS above, under whatever
    // the last run left (a tester got "RiftWii needs an SD card" right
    // after a game failed to start, with the card in). The fresh IOS has
    // let go of it, so once more before saying there is no card.
    if (!sd_mounted && restart.kind != riftwii::wii::RestartKind::None) {
#ifdef RIFTWII_TEST_BUILD
        sd_mounted = MountStartupSdAndAsk(piece_args, piece_again);
#else
        sd_mounted = MountStartupSd();
#endif
        if (sd_mounted) {
            AdoptCtgprReturnPath(true);
#ifdef RIFTWII_TEST_BUILD
            if (piece_again) StartPieceAgain(piece_args);
#endif
            OpenSessionLog(true);
            if (!restart.message.empty()) riftwii::wii::logf("Restarted: %s\n", restart.message.c_str());
            riftwii::wii::logf("SD card: read only after the restart's fresh IOS%d\n", IOS_GetVersion());
            // The menu's saved cIOS (menu_ios.txt) could not be read before.
#ifdef RIFTWII_TEST_BUILD
            riftwii::wii::StartMenuIos(true, false, session_slot, session_why);
#else
            riftwii::wii::StartMenuIos(true);
#endif
        }
    }
    if (sd_mounted) riftwii::wii::ChannelInstallerUpdateState();
    if (sd_mounted) riftwii::wii::NoteUpdatePacks();
    const bool selected_wii_font = riftwii::wii::Settings().menu_font == "wii";
    const bool own_font_tried = !selected_wii_font;
    bool font_ready = own_font_tried && riftwii::wii::fullfont::Load();
    const bool need_wii_font = !font_ready;
    // A marker on the card while the Wii Menu's font is read: reading it
    // may open IOS's NAND permission check, which hung consoles before
    // 3.3.3. Found at the next start, the font is skipped, so a console it
    // stops is not stopped at every start.
    constexpr const char* kFontTry = "sd:/riftwii/menu_font_try.txt";
    bool font_tried_before = false;
    if (need_wii_font && sd_mounted) {
        if (FILE* f = std::fopen(kFontTry, "rb")) {
            std::fclose(f);
            font_tried_before = true;
        }
    }
    u8* font = nullptr;
    std::size_t font_size = 0;
    std::string font_why;
    bool font_read = false;
    const auto read_wii_font = [&] {
        if (sd_mounted) {
            if (FILE* f = std::fopen(kFontTry, "wb")) {
                std::fputs("RiftWii is reading the Wii Menu's font\n", f);
                std::fclose(f);
            }
        }
        font = riftwii::wii::LoadWiiMenuFont(font_size, font_why);
        if (sd_mounted) std::remove(kFontTry);
        font_read = true;
    };
    // The Wii Menu's font is behind IOS's NAND permission check, which
    // RiftWii can only open with hardware access (open_nand_permissions).
    // Without it (an older Homebrew Channel, the RiftWii channel before
    // version 9, or a restart's fresh IOS58, which takes it away) the menu
    // moves onto a d2x cIOS for a moment, as it does for a burned disc (d2x
    // leaves the check out), reads the font, which copies it to the SD card,
    // and goes back to IOS58: a d2x on another base cannot read USB drives
    // in the menu (a tester's drive went missing). Later starts read the
    // copy. Asked after the IOS above is up, since a restart's reload
    // changes what the menu has. Not when a menu IOS is chosen in Settings.
    if (sd_mounted && need_wii_font && !font_tried_before &&
        read32(0x0D800064) != 0xFFFFFFFF && !riftwii::wii::running_in_dolphin() &&
        riftwii::wii::MenuCiosSlot() == 0 && riftwii::wii::LoadMenuIos() == 0 && !riftwii::wii::WiiMenuFontCached()) {
        const int slot = riftwii::wii::BurnedDiscSlot();
        if (slot != 0 && riftwii::wii::StartMenuIos(sd_mounted, false, slot,
                                                    "to copy the Wii Menu's font to the SD card (no hardware access)")) {
            read_wii_font();
            riftwii::wii::LeaveSessionCios(sd_mounted, "the font is read");
        }
    }
    {
        // After a crash the note's second line holds the registers: logged
        // (a crash that could not save crash.txt still reaches a report),
        // its first line shown on Home.
        std::string notice = restart.message;
        if (restart.kind == riftwii::wii::RestartKind::Crashed) {
            riftwii::wii::logf("Restarted after a crash: %s\n", notice.c_str());
            notice = notice.substr(0, notice.find('\n'));
        }
        SetHomeNotice(notice);
    }
    // Settings > Check the GameCube adapter > Check each cIOS.
    if (restart.kind == riftwii::wii::RestartKind::UsbCheck) SetHomeNotice(riftwii::wii::RunUsbCheck(sd_mounted));
    if (sd_mounted) riftwii::wii::ImportGameCrash();
    if (sd_mounted) riftwii::wii::ImportNetplayWaits();
    if (sd_mounted) riftwii::wii::ImportWpadLog();
    FrontendState state;
    // Where the start's time goes (the log's own clock does the rest).
    u64 step = gettime();
    const auto timed = [&step](const char* what) {
        const u64 now = gettime();
        riftwii::wii::logf("Startup: %s in %u ms\n", what, static_cast<unsigned>(diff_msec(step, now)));
        step = now;
    };
    riftwii::wii::InitializeFrontend(state);
    riftwii::wii::SetMenuLanguage(riftwii::wii::MenuLanguage());
    timed("settings and language");
    // Play time (#642): the log the game left in the NAND, once.
    if (sd_mounted) riftwii::wii::CollectPlayTime();

    InitVideo();
    // Logged either side: with four Wii Remotes connected the menu froze on a
    // Wii (#138), and the last line of the log names how far it got.
    // Before WPAD_Init: off, the uDraw's wrappers in wiiuse stay out of
    // the way from the first Remote on.
    riftwii::wii::UsbInputSetEnabled(riftwii::wii::Settings().usb_input != "off");
    riftwii::wii::logf("Pads: starting libogc's Wii Remote stack (WPAD_Init, then each channel's data format)\n");
    SetupPads();
    if (riftwii::wii::Settings().start_last_game) riftwii::wii::BeginStartupInput();
    riftwii::wii::logf("Pads: started\n");
    InitAudio();
    riftwii::wii::DecodeMenuSounds();
    timed("video, pads and audio");
    // The Wii Menu face also rescues an install with a missing card font.
    if (need_wii_font && font_tried_before) {
        riftwii::wii::logf("Menu font: the Wii Menu's stopped RiftWii last time (%s was left); RiftWii's instead\n",
                           kFontTry);
        std::remove(kFontTry);
        SetHomeNotice(riftwii::wii::tr("RiftWii stopped while reading the Wii Menu's font last time, so it uses its own. Send a problem report so this can be fixed."));
    } else if (need_wii_font) {
        if (!font_read) read_wii_font();
        std::string& why = font_why;
        if (font != nullptr && !InitFreeType(font, font_size, riftwii::wii::kWiiMenuFontFace)) {
            DeinitFreeType();
            why = "FreeType could not read it";
            font = nullptr;
        }
        font_ready = font != nullptr;
        if (!font_ready) SetBitmapGlyphSource(nullptr);  // RiftWii's font alone
        if (font_ready) {
            riftwii::wii::logf("Menu font: the Wii Menu's (%u bytes)\n", static_cast<unsigned>(font_size));
        } else {
            riftwii::wii::logf("Menu font: the Wii Menu's could not be used (%s); RiftWii's instead\n", why.c_str());
            SetHomeNotice(read32(0x0D800064) != 0xFFFFFFFF
                ? riftwii::wii::tr("The Wii Menu's font needs hardware access or a d2x cIOS, and neither worked this time, so RiftWii's font is used. Start RiftWii from an up to date Homebrew Channel or the RiftWii channel (version 9).")
                : riftwii::wii::tr("The Wii Menu's font could not be read, so RiftWii's is used."));
        }
        timed("Wii Menu font read");
    }
    if (!font_ready && !own_font_tried) {
        font_ready = riftwii::wii::fullfont::Load();
        timed("card font read");
    }
    if (!font_ready) {
        // libogc's built-in console remains readable without either menu
        // font. Keep this recovery message in English: its font is ASCII.
        SetBitmapGlyphSource(nullptr);
        riftwii::wii::ConsoleStart(true);
        riftwii::wii::logf("RiftWii could not read either menu font.\n"
                           "Copy apps/riftwii/font.ttf from the RiftWii zip\n"
                           "to the SD card, then start RiftWii again.\n"
                           "Press HOME, Start or RESET to exit.\n");
        riftwii::wii::WaitForExit();
        ExitApp();
        return 0;
    }
    if (!riftwii::wii::MenuLanguageDrawable(riftwii::wii::MenuLanguage())) {
        riftwii::wii::SetMenuLanguage("en");
        riftwii::wii::logf("Language: %s cannot be drawn with this font; English instead\n",
                           riftwii::wii::MenuLanguage().c_str());
        SetHomeNotice(riftwii::wii::tr(riftwii::wii::kKoreanNeedsFont));
    }
    InitGUIThreads();
    timed("FreeType and the GUI thread");
    riftwii::wii::ScreenshotsStart();
    riftwii::wii::mem::LogUsage("threads started");
    riftwii::wii::CrashSetPhase(riftwii::wii::CrashPhase::Menu);
    riftwii::wii::mem::GuardMenuMemory(riftwii::wii::tr("RiftWii ran out of memory and restarted."));
    // The plugin test switch (docs/DEVELOPING.md): only with
    // sd:/riftwii/plugin_test.txt on the card; nothing loads at a plain
    // start. Here, with the menu's crash screen ready, so a plugin that
    // crashes shows it as a player would see it.
    if (std::string refused; sd_mounted && riftwii::wii::plugin::RunTestSwitch(refused)) {
        if (!refused.empty()) SetHomeNotice(refused);
        timed("plugin test");
        riftwii::wii::mem::LogUsage("plugin test");
    }
    if (!sd_mounted) SetNoSdCard(StartedFromUsb());
    const int action = MainMenu(sd_mounted ? MENU_SOURCE : MENU_NEEDS_SD, state);
    MenuWatchdogStop();
    // The card goes to the launch from here: the full font's file is let go
    // and stays closed (the glyphs drawn so far stay cached).
    riftwii::wii::fullfont::EndMenu();
    // The start's update check or a cover download may still be running on
    // the network's thread, and it writes to the card and the log: every way
    // out of the menu (a USB launch unmounts the card and reloads IOS before
    // boot_game) waits for it here first. A USB launch seconds after start had its heap damaged.
    if (riftwii::wii::NetBackgroundBusy()) {
        riftwii::wii::logf("Menu closed: waiting for the network's background job (update check or cover) to finish\n");
        riftwii::wii::NetCancelBackground();  // a theme download stops; the next start fetches it again
        riftwii::wii::NetWaitForBackground();
        riftwii::wii::logf("Menu closed: the background job is done\n");
        // The launch frame said it was waiting; it is not any more.
        if (action == MENU_LAUNCH || action == MENU_BOOT || action == MENU_CHANNEL ||
            action == MENU_PLAY_CHANNEL || action == MENU_HOMEBREW)
            ShowLaunchFrame(state, action);
    }
    riftwii::wii::ForgetUpdatePacks();
    // The menu's background work is over: the launch gets its spare back.
    riftwii::wii::mem::EndMenuMemoryGuard();
    // Before the adapter stops: what the player had plugged in, for the
    // launch's log.
    const std::string controllers = riftwii::wii::DescribeControllers();
    // Only an explicit "Keep playing" choice carries music into a launch.
    // The default already faded it as the launch frame appeared; other
    // ways out of the menu stop it here too.
    const bool game_launch = action == MENU_LAUNCH || action == MENU_BOOT || action == MENU_PLAY_CHANNEL;
    const bool music_kept = game_launch && riftwii::wii::MenuMusicKeepForLaunch();
    if (!music_kept) riftwii::wii::MenuMusicFadeOut();  // also stops it for a launch that keeps none
    riftwii::wii::ScreenshotsStop();
    // Before anything is launched: nothing of the menu's adapter may be
    // left in flight for the game (or the next IOS) to answer.
    riftwii::wii::GcAdapterMenuEnd();
    riftwii::wii::UsbInputMenuEnd();
    // Stage (a)'s plugins have nothing to do in a launch: shut down before
    // it, their arena given back to the heap (docs/PLUGINS.md, "Loading").
    riftwii::wii::plugin::ShutdownAll("the menu closed");
    riftwii::wii::mem::LogUsage("menu closed");
    const bool heap_whole = riftwii::wii::mem::CheckHeap("menu closed");
    const riftwii::wii::LaunchSource source = riftwii::wii::SelectedSource(state);

    g_log_behind_box = game_launch && riftwii::wii::Settings().launch_log != "on";
    riftwii::wii::LogKeepScreen();
    EnterConsolePhase(music_kept);
    // A tester's heap broke between "menu closed" and the first reload
    // (once; the same launch worked when tried again): checked at the steps
    // between too (the cIOS search checks after itself), to name the one.
    riftwii::wii::mem::CheckHeap("console phase");
    std::string error;
    if (!heap_whole && game_launch) {
        // Damaged while the menu ran: a launch would only fail later, at
        // the cIOS reload, blaming that step (a tester's Wii U tried three
        // slots this way). A fresh start of RiftWii has a whole heap.
        riftwii::wii::LogOpen("sd:/riftwii/boot.log");
        riftwii::wii::logf("RiftWii %s: %s %s\n", RIFTWII_VERSION, action == MENU_BOOT ? "boot" : "launch",
                           state.game_id.c_str());
        error = "RiftWii's memory was damaged while the menu was open (the details are in session.log); "
                "start the game again once RiftWii has restarted";
        riftwii::wii::logf("FAILED: %s\n", error.c_str());
        OfferRestart(error);
    } else if (action == MENU_LAUNCH) {
        riftwii::wii::LogOpen("sd:/riftwii/boot.log");
        riftwii::wii::logf("RiftWii %s: launch %s with packages\n", RIFTWII_VERSION, state.game_id.c_str());
        riftwii::wii::logf("Controllers: %s\n", controllers.c_str());
        riftwii::wii::LogDeclinedUpdate();
        if (riftwii::wii::GuiScriptFailLaunch()) error = "a test failure the guiscript asked for";
        bool launch_cancelled = false;
        const auto ask_during_launch = [&](const auto& question) {
            // The renderer is parked, but the art and font are still in
            // memory. Use controller input without touching launch storage.
            riftwii::wii::LogEchoToScreen(false);
            riftwii::wii::release_wii_remotes();
            SetupPads();
            const bool launch_music_playing = riftwii::wii::LaunchMusicPlaying();
            if (!launch_music_playing) InitAudio();
            const bool play = question();
            ShutoffRumble();
            WPAD_Shutdown();  // release_wii_remotes already remembers this state
            // The question was drawn over the box: the log from here on,
            // with what was held behind the box before it.
            g_log_behind_box = false;
            EnterConsolePhase(launch_music_playing);
            launch_cancelled = !play;
            return play;
        };
        const auto confirm_missing = [&](const std::vector<riftwii::MissingModInput>& missing) {
            return ask_during_launch([&] { return ConfirmLaunchMissingModInputs(state, missing); });
        };
        const auto confirm_file_device = [&](riftwii::wii::FileDeviceOffReason reason) {
            return ask_during_launch([&] { return ConfirmLaunchFileDeviceOff(state, reason); });
        };
        const bool booted = !error.empty() ? false : riftwii::wii::mem::GuardLaunchMemory(error, [&] {
            // The CTGP-R pack (its channel app, or the native launch) goes through
            // RunLaunch, not the packs compiled in the menu.
            const auto selections = state.model.selections();
            const auto save_mode = riftwii::wii::EffectiveSaveMode(state);
            if (source.kind == riftwii::wii::LaunchSource::Kind::Disc && state.has_compiled &&
                !riftwii::wii::CtgprPackGoesThroughRunLaunch(selections, state.game_id)) {
                return riftwii::wii::BootCompiled(std::move(state.compiled), error, source,
                                                 save_mode, state.game_id, confirm_file_device);
            }
            return riftwii::wii::RunLaunch(selections, error, source, save_mode, state.game_id,
                                          confirm_missing, confirm_file_device);
        });
        if (launch_cancelled) {
            // The launch session has released its disc and any save
            // emulation. Cancellation starts a clean menu.
            riftwii::wii::WarmRestart(riftwii::wii::RestartKind::LaunchCancelled, "");
            std::exit(0);
        }
        if (!booted) {
            LaunchFailed(error);
        }
    } else if (action == MENU_BOOT) {
        riftwii::wii::LogOpen("sd:/riftwii/boot.log");
        riftwii::wii::logf("RiftWii %s: boot %s\n", RIFTWII_VERSION, source.kind == riftwii::wii::LaunchSource::Kind::Usb ? "USB" : source.kind == riftwii::wii::LaunchSource::Kind::Sd ? "SD" : "disc");
        riftwii::wii::logf("Controllers: %s\n", controllers.c_str());
        riftwii::wii::LogDeclinedUpdate();
        if (riftwii::wii::GuiScriptFailLaunch()) error = "a test failure the guiscript asked for";
        if (!error.empty() || !riftwii::wii::mem::GuardLaunchMemory(error, [&] { return riftwii::wii::RunBoot(true, error, source); })) {
            LaunchFailed(error);
        }
    } else if (action == MENU_PLAY_CHANNEL) {
        // A WiiWare or Virtual Console game, on the same launch screen as a
        // disc game. StartChannel returns only by leaving RiftWii.
        riftwii::wii::LogOpen("sd:/riftwii/boot.log");
        riftwii::wii::logf("RiftWii %s: launch %s (Wii channel)\n", RIFTWII_VERSION, state.game_id.c_str());
        riftwii::wii::logf("Controllers: %s\n", controllers.c_str());
        riftwii::wii::LogDeclinedUpdate();
        StartChannel(riftwii::wii::ChannelToStart());
    } else if (action == MENU_HOMEBREW) {
        const riftwii::wii::HomebrewApp app = riftwii::wii::HomebrewToStart();
        riftwii::wii::LogOpen("sd:/riftwii/boot.log");
        riftwii::wii::logf("RiftWii %s: start homebrew %s (%s)\n", RIFTWII_VERSION, app.name.c_str(), app.program.c_str());
        riftwii::wii::LogDeclinedUpdate();
        std::string error;
        riftwii::wii::StartHomebrew(app, error);
        riftwii::wii::WarmRestart(riftwii::wii::RestartKind::LaunchFailed, "The app did not start: " + error);
        WaitAndExit();
    } else if (action == MENU_CHANNEL) {
        // The channel installer app (wii/launch/channel.hpp). Only comes back if
        // it cannot start; a fresh start then says why on Home.
        std::string error;
        riftwii::wii::StartChannelInstaller(error, state.channel_allow_unmarked, state.channel_update_now);
        riftwii::wii::WarmRestart(riftwii::wii::RestartKind::ChannelDone, error);
        WaitAndExit();
    }
    riftwii::wii::LaunchMusicEnd("the launch ended");
    riftwii::wii::LogClose();
    WaitAndExit();
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "tvshape.hpp"

#include <gccore.h>
#include <ogc/machine/processor.h>

#include <cstdlib>

#include "boot.hpp"
#include "ios_reload.hpp"
#include "keepaccess.h"
#include "loadersettings.hpp"
#include "log.hpp"
#include "memlimits.hpp"
#include "riftwii/gxpatches.hpp"

namespace riftwii::wii {
namespace {

// The DMCU, the small processor that runs a Wii U's display while its Wii
// side is on: a message word, and a register whose bit 1 sends it. The
// addresses and the messages are the ones the Homebrew Channel and
// Nintendont use (NOTICE.md).
constexpr u32 kDmcuMessage = 0x0D8006A0;
constexpr u32 kDmcuSend = 0x0D8006A8;
constexpr u32 kMessageWide = 0x30000004;
constexpr u32 kMessageFourThree = 0x30000002;

// All ones while this program may use the console's hardware.
constexpr u32 kHardwareAccess = 0x0D800064;
// The bits IOS itself clears to end that access (its system call 0x54).
// The others stay: with the whole register 0, a game never started on a Wii U.
constexpr u32 kProgramAccessBits = 0x80000DFE;

// The shape the TV was last given, not one that could not be set; Console
// until then.
TvShape g_shape = TvShape::Console;
// A GameCube game's launch: its loader goes by the hardware access it finds
// (gcnative.cpp's clocks), so none is kept for it.
bool g_gamecube = false;
// The shape for what starts next has been set: before that, the menu runs.
bool g_starting = false;
// A reload kept the hardware access for the picture (TvShapeAccessKept).
bool g_kept_access = false;
// What TvShapeKeepAccessForLaunch changed in the running IOS's ES.
keepaccess_change g_es_change{};

bool ConsoleWide() { return CONF_GetAspectRatio() == CONF_ASPECT_16_9; }

// The shape this program sent last: 1 16:9, 0 4:3, -1 none yet. The message
// register is no guide to it: it needn't read back as written, or say what
// the picture is now.
int g_sent = -1;

bool Send(bool wide, const char* why) {
    if (read32(kHardwareAccess) != 0xFFFFFFFF) {
        logf("Wii U picture: %s wanted (%s), but there is no hardware access; it stays as it is\n",
             wide ? "16:9" : "4:3", why);
        return false;
    }
    const u32 message = wide ? kMessageWide : kMessageFourThree;
    const u32 before = read32(kDmcuMessage);
    write32(kDmcuMessage, message);
    mask32(kDmcuSend, 0, 2);
    g_sent = wide ? 1 : 0;
    logf("Wii U picture: set to %s (%s; 0x%08x before, 0x%08x now)\n",
         wide ? "16:9, the whole screen" : "4:3, with bars at the sides", why, static_cast<unsigned>(before),
         static_cast<unsigned>(read32(kDmcuMessage)));
    return true;
}

// The console's own setting, unless it can't be read.
bool SendConsoleSetting() {
    const s32 aspect = CONF_GetAspectRatio();
    if (aspect == CONF_ASPECT_16_9 || aspect == CONF_ASPECT_4_3)
        return Send(aspect == CONF_ASPECT_16_9, "the console's TV setting");
    logf("Wii U picture: the console's TV setting could not be read (%d); it stays as it is\n",
         static_cast<int>(aspect));
    return false;
}

// Every way out through std::exit (back to the Homebrew Channel, a launch
// that failed) leaves the console's own shape. No log here: the card is gone.
void RestoreAtExit() {
    const s32 aspect = CONF_GetAspectRatio();
    if (g_shape == TvShape::Console || (aspect != CONF_ASPECT_16_9 && aspect != CONF_ASPECT_4_3) ||
        read32(kHardwareAccess) != 0xFFFFFFFF) return;
    write32(kDmcuMessage, aspect == CONF_ASPECT_16_9 ? kMessageWide : kMessageFourThree);
    mask32(kDmcuSend, 0, 2);
}

// Before the first change, the menu's or a game's: a start without the menu
// (docs/HEADLESS.md) only has the game's.
void RegisterRestoreAtExit() {
    static const bool registered = std::atexit(RestoreAtExit) == 0;
    (void)registered;
}

}  // namespace

// Not in Dolphin, unless a test asks for it.
bool TvShapeSwitchable() { return mem::TestWiiUPicture() || (is_wii_u() && !running_in_dolphin()); }

void TvShapeForMenu() {
    if (!TvShapeSwitchable()) return;
    g_starting = false;
    g_gamecube = false;  // a GameCube launch that came back
    RegisterRestoreAtExit();
    const bool wide = MenuWidescreen();
    if (g_sent == (wide ? 1 : 0)) return;  // called again for another menu setting
    if (wide == ConsoleWide()) {
        if (SendConsoleSetting()) g_shape = TvShape::Console;
    } else if (Send(wide, "Widescreen menu in Settings")) {
        g_shape = wide ? TvShape::Wide : TvShape::FourThree;
    }
}

void SetTvShape(TvShape shape) {
    if (!TvShapeSwitchable()) return;
    g_starting = true;
    RegisterRestoreAtExit();
    // The menu's launch screen sent it already, or the game's shape is the
    // menu's: not again, as a later step may have no hardware access.
    const bool sent = g_sent == (TvShapeIsWide(shape) ? 1 : 0) ||
                      (shape == TvShape::Console ? SendConsoleSetting() : Send(shape == TvShape::Wide, "for this game"));
    if (sent) g_shape = shape;
}

void SetTvShapeForGcGame(TvShape shape) {
    g_gamecube = true;
    SetTvShape(shape);
}

TvShape TvShapeOfWiiGame(bool told) {
    const LaunchExtras& extras = CurrentLaunchExtras();
    // A game that won't be told the choice draws for the console's setting,
    // and 4:3 would only squash it: a code build started without RiftWii's
    // extras, or a game that checks its own code (boot.cpp's
    // apply_game_preferences leaves both alone).
    told = told && !(extras.code_build_plain && !extras.code_builds.empty()) &&
           gx_patch_allowed(extras.game_id, GamePatchKind::Aspect);
    return told ? wii_tv_shape(extras.aspect) : TvShape::Console;
}

void SetTvShapeForWiiGame(bool told) {
    g_gamecube = false;
    SetTvShape(TvShapeOfWiiGame(told));
}

bool TvShapeWantsAccess() {
    if (g_gamecube || !TvShapeSwitchable()) return false;
    // Nothing to put back: the game and the menu both have the console's own.
    // Until something starts its shape isn't known, and a menu reloading into
    // a cIOS (menuios.cpp) sends it from there.
    if (g_starting && TvShowsWide() == ConsoleWide() && MenuWidescreen() == ConsoleWide()) return false;
    return read32(kHardwareAccess) == 0xFFFFFFFF;
}

void TvShapeAccessKept() { g_kept_access = true; }

void TvShapeKeepAccessForLaunch() {
    g_es_change = keepaccess_change{};  // the last IOS's, gone with it
    if (g_starting) keep_hardware_access("Wii U picture", &g_es_change);
}

void TvShapePutIosBack() {
    if (g_es_change.count == 0) return;
    const bool undone = keepaccess_undo(&g_es_change) != 0;
    g_es_change = keepaccess_change{};
    // Without its number: the game's own may stand there by now.
    logf("Wii U picture: the running IOS's ES %s\n",
         undone ? "is as it was" : "could not be put back as it was");
}

void TvShapeEndAccess() {
    if (!g_kept_access) return;
    g_kept_access = false;
    if (read32(kHardwareAccess) != 0xFFFFFFFF) return;
    TvShapePutIosBack();
    write32(kHardwareAccess, read32(kHardwareAccess) & ~kProgramAccessBits);
    logf("Wii U picture: hardware access ended for the game (0x%08x)\n",
         static_cast<unsigned>(read32(kHardwareAccess)));
}

bool TvShapeIsWide(TvShape shape) { return shape == TvShape::Console ? ConsoleWide() : shape == TvShape::Wide; }

bool TvShowsWide() { return TvShapeIsWide(g_shape); }

bool TvShapeCanChange() { return TvShapeSwitchable() && read32(kHardwareAccess) == 0xFFFFFFFF; }

}  // namespace riftwii::wii

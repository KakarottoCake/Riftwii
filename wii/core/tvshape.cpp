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

// The shape the TV was last given, not one that could not be set; Console
// until then.
TvShape g_shape = TvShape::Console;
// A GameCube game's launch: its loader goes by the hardware access it finds
// (gcnative.cpp's clocks), so none is kept for it.
bool g_gamecube = false;
// TvShapeKeepAccess kept the hardware access over a reload.
bool g_kept_access = false;
// TvShapeKeepAccess changed the running IOS for the reload being tried, and
// what g_kept_access was before.
bool g_asked = false;
bool g_kept_before = false;
// What became of it, for the log once that is open again.
std::string g_access_note;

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
    RegisterRestoreAtExit();
    const bool sent = shape == TvShape::Console ? SendConsoleSetting() : Send(shape == TvShape::Wide, "for this game");
    if (sent) g_shape = shape;
}

void SetTvShapeForGcGame(TvShape shape) {
    g_gamecube = true;
    SetTvShape(shape);
}

void SetTvShapeForWiiGame(bool told) {
    const LaunchExtras& extras = CurrentLaunchExtras();
    g_gamecube = false;
    // A game that won't be told the choice draws for the console's setting,
    // and 4:3 would only squash it: a code build started without RiftWii's
    // extras, or a game that checks its own code (boot.cpp's
    // apply_game_preferences leaves both alone).
    told = told && !(extras.code_build_plain && !extras.code_builds.empty()) &&
           gx_patch_allowed(extras.game_id, GamePatchKind::Aspect);
    SetTvShape(told ? wii_tv_shape(extras.aspect) : TvShape::Console);
}

void TvShapeKeepAccess() {
    g_access_note.clear();
    g_asked = false;
    if (g_gamecube || !TvShapeSwitchable()) return;
    // Nothing to put back: the game and the menu both have the console's own.
    if (TvShowsWide() == ConsoleWide() && MenuWidescreen() == ConsoleWide()) return;
    if (read32(kHardwareAccess) != 0xFFFFFFFF) return;
    g_asked = keep_hardware_access("Wii U picture");
    g_kept_before = g_kept_access;
    g_kept_access = g_asked || g_kept_access;
    g_access_note = g_asked ? "asked to keep it" : "could not ask to keep it";
}

void TvShapeReloadRefused() {
    if (!g_asked) return;
    // No IOS number in these lines: reload_ios has cleared the version word.
    g_asked = false;
    if (keepaccess_undo() == 0) {
        // Still counted as kept, so TvShapeEndAccess ends it for the game.
        logf("Wii U picture: the reload was refused, and the running IOS's ES could not be put back as it was\n");
        return;
    }
    g_kept_access = g_kept_before;
    logf("Wii U picture: the reload was refused; the running IOS's ES is as it was\n");
}

std::string TvShapeAccessNote() {
    if (g_access_note.empty()) return std::string();
    return "; hardware access for the Wii U's picture: " + g_access_note +
           (read32(kHardwareAccess) == 0xFFFFFFFF ? ", kept" : ", lost");
}

void TvShapeEndAccess() {
    if (!g_kept_access) return;
    g_kept_access = false;
    if (read32(kHardwareAccess) != 0xFFFFFFFF) return;
    write32(kHardwareAccess, 0);
    logf("Wii U picture: hardware access ended for the game (0x%08x)\n", static_cast<unsigned>(read32(kHardwareAccess)));
}

bool TvShowsWide() { return g_shape == TvShape::Console ? ConsoleWide() : g_shape == TvShape::Wide; }

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "filedevice.hpp"
#include "frontend.hpp"

using riftwii::wii::FrontendState;

void InitGUIThreads();
// The menu has closed (a launch, or leaving): the stuck-menu way out
// (rift_menu.cpp's watchdog) stops.
void MenuWatchdogStop();

// Returns MENU_LAUNCH, MENU_BOOT, MENU_DUMP or MENU_CHANNEL with the GUI
// torn down; exits on MENU_EXIT. With MENU_LAUNCH the model holds the
// selection.
int MainMenu(int menuitem, FrontendState& state);
// Draws the launch frame again, once the update check has finished and its
// "waiting" footer is no longer true (main, after the wait).
void RefreshLaunchFrame(const FrontendState& state, int action);
// GUI halted on entry and return. False means Back, before the game starts.
bool ConfirmMissingModInputs(const std::vector<riftwii::MissingModInput>& missing);
bool ConfirmLaunchMissingModInputs(const FrontendState& state,
    const std::vector<riftwii::MissingModInput>& missing);
bool ConfirmLaunchFileDeviceOff(const FrontendState& state, riftwii::wii::FileDeviceOffReason reason);

// Stops the GUI thread drawing, for the crash screen (wii/core/crash.cpp).
void MenuHaltForCrash();

// A line Home shows in its status bar until a game is picked: why
// RiftWii restarted (wii/core/restart.hpp). Empty for none.
void SetHomeNotice(const std::string& text);
// How much wider than on a 4:3 menu a popup and the launch screen's card
// are on each side (menu units; 0 on a 4:3 menu).
int PopupExtra();

// No SD card could be read at start: MainMenu(MENU_NEEDS_SD) says so,
// and whether RiftWii was started from a USB drive.
void SetNoSdCard(bool fromUsb);

enum
{
	MENU_EXIT = -1,
	MENU_NONE,
	MENU_HOME,     // the picked game: its mod packs, saves and Start
	MENU_OPTIONS,  // settings: menu IOS, rescan, exit
	MENU_LAUNCH,   // leave the GUI and boot with the selection
	MENU_BOOT,     // leave the GUI and boot the game unmodified
	MENU_DUMP,     // leave the GUI and dump test files from the disc
	MENU_SOURCE,   // home: every game as tiles
	MENU_CHANNEL,  // leave the GUI and start the RiftWii channel installer
	MENU_NEEDS_SD, // no SD card: says why RiftWii can't run, then exits
	MENU_PLAY_CHANNEL,
	MENU_HOMEBREW
};

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include "rthid.h"

struct _usb_device_entry;

namespace riftwii::wii {

// File access runs on the menu/loader thread, never an IPC callback.
void HidPadsRemember(const rthid_device* devices, unsigned count);
const rthid_catalog& HidPadsCatalog();
bool HidPadsWanted();
// Launches need a mapped pad in the latest device list, not just config
// files, or a wired Xbox 360 pad (built in, no config) in the ven list.
bool HidPadsConnected();
// Whether the last USB list shows the GameCube adapter or a controller
// RiftWii plays, and nothing else that could be a game's own accessory (a
// portal, an instrument, a keyboard). False when in doubt: no list, an
// empty one, or one too long to know all of it.
bool HidPadsOnlyControllersListed();
// /dev/usb/ven's list from libogc (it lists every device that is not
// HID): the Xbox 360 makers' devices in it count as pads plugged in.
void HidPadsRememberVen(const rthid_device* devices, unsigned count);
// Convert a libogc list for the appropriate controller catalogue.
void HidPadsRememberList(const _usb_device_entry* list, unsigned count, bool ven);
// Reads libogc's ven list again and keeps it, empty or not (the menu's
// look for pads every 2 s); a failed read leaves the last list.
void HidPadsRefreshVen();
// The VID:PID of an Xbox 360 maker's device in the last ven list, 0: none.
std::uint32_t HidPadsXboxPlugged();

void HidPadsCopyCatalog(rthid_catalog& out);
// Remembers connected devices first, then fills unused slots for in-game hotplug.
// A launch refreshes the list even when the menu already loaded the configs.
void HidPadsPreload(bool refresh_devices = false);
bool HidPadsConfigured(std::uint32_t vid_pid);

}  // namespace riftwii::wii

// Used by the existing keyboard/tablet device-list filter. No file access.
extern "C" int riftwii_hid_pad_configured(std::uint16_t vid, std::uint16_t pid);

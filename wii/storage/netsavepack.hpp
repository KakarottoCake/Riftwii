// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The save a Wii netplay host sends to its guests, packed into one bundle
// (riftwii/netplaysave.hpp): the one its own game is about to use. Run in
// the launcher under the menu's IOS, before the game starts.
namespace riftwii::wii {

// A save folder on the SD card: the data folder the resident runtime will
// serve to the game (a pack's <savegame> folder, or RiftWii's own
// title/<type>/<id>/data). Hidden entries are left out, as the runtime
// hides them from the game (the clone marker is one). A folder that isn't
// there is no save: an empty bundle.
bool PackSdSave(const std::string& data_dir, std::vector<std::uint8_t>& bundle, std::string& why);

// The Wii's own save for `title_id` (/title/<type>/<id>/data on the NAND).
// No save on the Wii is an empty bundle.
bool PackNandSave(std::uint64_t title_id, std::vector<std::uint8_t>& bundle, std::string& why);

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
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

// A guest's side. The folder a netplay guest plays its game's save in:
// sd:/riftwii/netplay/save/<ID>, laid out like RiftWii's own save folders
// (title/<type>/<id>/data inside). Empty for a game ID that isn't six
// letters and digits, so nothing outside that folder can ever be emptied.
std::string NetplaySaveFolder(const std::string& game_id);

// Empties `folder` (NetplaySaveFolder's: last session's copy and anything
// the game wrote to it), then writes the bundle's folders and files into
// `data_dir` inside it. The bundle is checked whole first (net_save_check),
// so nothing is written from a damaged one. The NAND tells upper and lower
// case apart and the SD card doesn't, so two names the card takes for one
// stop it with a message rather than one overwriting the other.
bool UnpackNetSave(const std::uint8_t* bundle, std::size_t size, const std::string& folder,
                   const std::string& data_dir, std::string& why);

// Removes a game's netplay copy (NetplaySaveFolder's folder, nothing
// else): the Home screen's "Delete" after the game. False when it's still
// there.
bool DeleteNetplaySave(const std::string& folder);

// A host's side, for a game with no SD save yet: the Wii's save (packed by
// PackNandSave) written into the game's SD save folder, so the host plays
// on it as the guests play on their copies. Refused, with the room it would
// need, when the SD card is short of it. The folder holds no save yet (a
// copy cut short was set aside); names the card can't keep apart stop it.
bool CopyNetSaveInto(const std::uint8_t* bundle, std::size_t size, const std::string& data_dir, std::string& why);

}  // namespace riftwii::wii

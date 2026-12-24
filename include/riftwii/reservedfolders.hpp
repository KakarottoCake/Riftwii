// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <string>

// The folders at the SD card's root that already belong to something: the
// Wii, RiftWii, CTGP-R, and the ones games and other loaders keep their
// files in. One list for everything that puts files on the card at a place
// an app list, a mod list or a pack names: the store's data folders
// (applist.hpp's app_data_folder_ok) and a pack's save folder, as its XML
// names it and as a launch moves it (patch.hpp's savegame_folder_allowed).
// tools/app_list.py's RESERVED is the same list; tests/app_list_tests.py
// compares the two.
namespace riftwii {

// The list itself, in lower case.
const char* const* reserved_root_folders(std::size_t& count);

// Where the running RiftWii is: its boot.dol ("sd:/apps/riftwii/boot.dol",
// or "/apps/..." as older loaders write it) and the folder it reads its
// plugins from ("sd:/apps/riftwii/plugins/"). Either may be null. The top
// folder each is in is reserved too. The text is not copied: it must stay.
void set_running_folders(const char* dol_path, const char* plugins_folder);

// `name` as the card compares it: lower case, without the dots and spaces
// at its end, which FAT drops.
std::string card_name_key(const std::string& name);

// Whether `name`, one folder at the card's root, is on the list or holds
// the running RiftWii, however it is written: any case, dots or spaces at
// its end, or the short name FAT gives a folder ("CONTRO~1").
bool reserved_root_folder(const std::string& name);

// Whether sd:/apps/<id> holds the running RiftWii.
bool running_app_folder(const std::string& id);

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// A game's downloadable content (Rock Band's songs: a 00010005 title with
// no program) from a .wad file, installed where RiftWii serves it from
// instead of into a NAND: the SD card's private/wii/data/<code> folder,
// unencrypted, in the layout a pack's <dlc external="/"> reads
// (riftwii/dlcfiles.hpp). A launch of the game then serves it with the same
// runtime code, from the disc or a USB drive alike, with no d2x NAND
// emulation needed. Nothing is added to Home.
namespace riftwii::wii {

// Installs the downloadable-content WAD at `path` (sd:/ or a USB drive)
// into kInstalledDlcRoot/<code>. Every content is decrypted and checked
// against its TMD hash before the folder exists under its own name: the
// files go to <code>.riftwii-stage first, which is renamed only once whole,
// and an install that replaces an earlier one keeps that one until then.
// A folder there that RiftWii did not install (the game's own backups, a
// pack's files) is never written over. `code` is the title's code once
// known. A null common_key uses this Wii's keys (read_console_wad_install_key);
// `free_bytes` answers the card's free space (statvfs when empty), for
// tests.
bool install_dlc_wad(const std::string& path, const std::uint8_t common_key[16],
                     const std::function<void(double)>& progress, std::string& code, std::string& error,
                     const std::function<bool(std::uint64_t&)>& free_bytes = {});

// Whether the WAD at `path` is downloadable content (read from its small
// metadata only). False for a channel and for a file that can't be read,
// which the channel installer then refuses with its reason.
bool wad_file_is_dlc(const std::string& path);

// The folders of kInstalledDlcRoot that a launch of `game_id` serves:
// whole installs (their marker and title.tmd present) of the game's own
// titles (dlc_title_for_game). Empty when there are none.
std::vector<std::string> find_installed_dlc(const std::string& game_id);

}  // namespace riftwii::wii

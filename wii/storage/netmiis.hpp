// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Wii netplay: every console's game sees the host's Miis
// (docs/WIINETPLAY.md, section 7). A console's own Mii file is only read,
// on the host; the shared ones go in a file of RiftWii's own on the NAND
// (kSharedMiiPath), and the game is pointed at that one.
namespace riftwii::wii {

// This console's own Miis, as the list the host sends (mii_list_pack). No
// Miis, with a log line, when there are none or they can't be read.
std::vector<std::uint8_t> ReadOwnMiis();
// The list last session left in RiftWii's file; empty when there is none.
std::vector<std::uint8_t> ReadSharedMiis();
// Writes the shared Miis for the game to read. A file that already holds
// them is left alone. `count` is how many there are.
bool WriteSharedMiis(const std::uint8_t* list, std::size_t size, unsigned& count, std::string& error);

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 quatric
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/symsearch.hpp"  // CodeRange

// The SD card driver Nintendo's SDK linked into games from 2006 to 2008
// (Excite Truck, Endless Ocean, Super Smash Bros. Brawl, Animal Crossing:
// City Folk outside Korea, My Pokemon Ranch) was written for cards of up to
// 2 GB. A bigger (SDHC) card takes block numbers where that driver sends
// byte offsets, and describes its size in a second CSD layout the driver
// does not read. Later SDK drivers (Endless Ocean: Blue World, City Folk's
// Korean release) read both themselves.
//
// RiftWii hands such a game the SD card through the virtual SD card
// (runtime/rtvsd), which then presents the card as SDHC. For an old driver
// the fix is twelve words at seven places, the same in every game that has
// the driver:
//  - its capacity: (C_SIZE + 1) * 1024 sectors from the CSD's second layout;
//  - ISD_{Read,Write}MultiBlockAsync: a block number passes the check that
//    an offset is a whole number of sectors;
//  - pfd_sddrv_physical_{read,write}: the sector number is the address, and
//    the loop steps it by one block rather than one sector's bytes.
// The words are only written when the card is SDHC, so the driver needs no
// flag to tell the two kinds apart. The places and the maths follow Bero's
// "SDHC Extension" as quatric's patches apply it to those five games
// (NOTICE.md); the sites here are found by the code around them, so every
// region and revision of a game with the driver is covered.
namespace riftwii {

// One instruction to replace: `original` must be at `address`.
struct SdhcWord {
    std::uint32_t address = 0;
    std::uint32_t original = 0;
    std::uint32_t replacement = 0;
};

enum class SdhcDriver {
    Unknown,      // no SD card driver RiftWii knows, or parts of one
    HandlesSdhc,  // a later driver that reads SDHC cards itself
    Patchable,    // the old driver, every site found once: `words` fix it
};

struct SdhcDriverPlan {
    SdhcDriver kind = SdhcDriver::Unknown;
    std::vector<SdhcWord> words;  // Patchable only
    std::string why;              // Unknown: what was missing, for the log
};

// Looks for the driver in the game's text sections.
SdhcDriverPlan plan_sdhc_driver(const std::vector<CodeRange>& text);

}  // namespace riftwii

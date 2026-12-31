// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace riftwii {

// The information block d2x puts at the start of a cIOS slot's first
// content (wiidev/d2x-cios, data/ciosmaps.xml): the magic 0x1ee7c105,
// version 1, the major version ("v11"), the base IOS in the fourth word,
// "d2x" at 0x10 and the release ("beta3") at 0x20, 16 bytes each.
// A cIOS that is not d2x (Waninkoko's, Hermes') has no such block.
struct D2xInfo {
    bool d2x = false;    // the block is there and names d2x
    int major = 0;       // 11 for d2x-v11-beta3
    int base = 0;        // the base IOS: 56 for a slot 249 made from IOS56
    std::string release; // "beta3"
};

// The block from the content's first bytes (at least 0x30 of them).
D2xInfo parse_d2x_info(const std::uint8_t* data, std::size_t size);

// The d2x RiftWii wants for SD and USB games: d2x-v11-beta3 (2025-03-22,
// the latest at https://github.com/wiidev/d2x-cios/releases). v11's
// earlier betas still run them, after a reminder to update; d2x older than
// v11 and cIOSes that are not d2x do not.
constexpr int kD2xMajorWanted = 11;
constexpr int kD2xBetaWanted = 3;
constexpr const char* kD2xWantedName = "d2x v11 beta3";

// Whether `info` is d2x v11 beta3 or newer: a later major version, or v11
// with beta 3 or later (a release that is not a beta or an alpha, such as
// a final one, counts as newer than every beta).
bool d2x_current(const D2xInfo& info);

// Whether games may start on it at all: d2x v11 or newer, any release.
bool d2x_allowed(const D2xInfo& info);

// "d2x v10 beta52", "d2x v11" (no release given).
std::string d2x_name(const D2xInfo& info);

// The cIOS slots wii.hacks.guide/cios fills, each with d2x v11 beta3 on
// its own base IOS: 248 (38), 249 (56), 250 (57) and 251 (58). Games pick
// different bases (Brawl's mods need 56, a Wii U's GameCube adapter 58),
// so RiftWii asks for all four. A tester's Wii had the latest d2x in 248
// and 250 and a years-old one in 249 and 251, and nothing had told them.
constexpr int kD2xSetupSlots[] = {248, 249, 250, 251};

// What one cIOS slot holds, as far as RiftWii could read it.
enum class D2xSlotState { Current, OutOfDate, NotD2x, Empty, Unread };
struct D2xSlotStatus {
    int slot = 0;
    D2xSlotState state = D2xSlotState::Unread;
    std::string name;  // d2x_name for a d2x slot ("d2x v6"), else empty
};

// A slot's status: `installed` false when the slot has no title at all,
// `info` null when its information block could not be read.
D2xSlotStatus d2x_slot_status(int slot, bool installed, const D2xInfo* info);

// Whether a set of slots is all on the latest d2x. Complete when nothing
// needs an update, or when none of the slots holds anything at all (the
// launch itself says then that d2x is missing). OutOfDate when no slot is
// on the latest; Incomplete when some are and others are not (out of date,
// not d2x, or empty). Slots that could not be read count neither way.
// `behind` gets the slots that need d2x v11 beta3, in the order given.
enum class D2xSetup { Complete, OutOfDate, Incomplete };
D2xSetup d2x_setup_verdict(const std::vector<D2xSlotStatus>& slots, std::vector<D2xSlotStatus>& behind);

}  // namespace riftwii

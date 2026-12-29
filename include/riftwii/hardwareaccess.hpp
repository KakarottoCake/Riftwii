// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace riftwii {

// Hollywood's AHBPROT register: all ones while programs on the PPC may use
// the console's hardware directly, as the Homebrew Channel leaves it and as
// RiftWii's menu needs it.
constexpr std::uint32_t kHardwareAccessRegister = 0x0D800064;
constexpr std::uint32_t kHardwareAccessOn = 0xFFFFFFFF;
// The bits IOS itself clears to end a program's access (its system call
// 0x54). The others are IOS's own: with the whole register 0 it lost its
// devices, and a game never started on a Wii U.
constexpr std::uint32_t kHardwareAccessProgramBits = 0x80000DFE;
// The register as a game's start leaves it.
constexpr std::uint32_t hardware_access_ended(std::uint32_t register_value) {
    return register_value & ~kHardwareAccessProgramBits;
}

// What a disc game's start does with that access (wii/launch/boot.cpp). A
// game the System Menu starts has none. One that starts under the menu's own
// IOS, with no IOS reload to end it, would still have RiftWii's.
enum class GameHardwareAccess {
    AlreadyOff,  // nothing to do
    TurnedOff,
    Kept,
};

// `register_value` as read before the start. The native CTGP-R launch keeps
// the access: its memory map gives CTGP-R these registers
// (src/ctgpr/ctgpmmu.cpp). Not when an IOS reload kept it only for a Wii U's
// picture: TvShapeGameStarts (wii/core/tvshape.cpp) ends that as any Wii game
// or channel starts, CTGP-R included. GameCube games and homebrew apps have
// starts of their own, which leave it as it is, as a channel's otherwise does.
constexpr GameHardwareAccess game_hardware_access(std::uint32_t register_value, bool ctgpr_native) {
    if (register_value != kHardwareAccessOn) return GameHardwareAccess::AlreadyOff;
    return ctgpr_native ? GameHardwareAccess::Kept : GameHardwareAccess::TurnedOff;
}

}  // namespace riftwii

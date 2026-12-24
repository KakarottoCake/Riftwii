// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <vector>

#include "boot.hpp"
#include "riftwii/netplaypacks.hpp"
#include "riftwii/patch.hpp"

// What a netplay launch tells the other consoles it is about to apply
// (riftwii/netplaypacks.hpp), for the GameCube setup (gcplugin.cpp) and
// the Wii one (wii/hooks/wiinethook.cpp) alike.
namespace riftwii::wii {

// `packs`, one entry per Riivolution pack (riftwii::net_pack_add), then
// the code builds and Gecko codes in `extras`, then `files`, the patched
// files' fingerprint, when a pack is on.
NetPackList LaunchNetPacks(NetPackList packs, std::uint32_t files, const LaunchExtras& extras);

// Folds the packs' memory patches (where and what) into `hash`.
std::uint32_t NetPackMemoryPrint(const std::vector<MemoryPatch>& memory, std::uint32_t hash);

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "fault_hook.h"
#include "pad_hook.h"
#include "shot_hook.h"
#include "vsd_hook.h"

// Only sizes are read by EstimateExtras. Native headers avoid depending
// on the host's byte order; synthetic Zstandard headers give known sizes.
template <typename Header>
Header budget_blob(std::uint32_t size) {
    Header header{};
    header.size = size;
    return header;
}

inline const auto budget_fault = budget_blob<rt_fault_header>(2816);
inline const auto budget_shot = budget_blob<rt_shot_header>(4096);
inline const auto budget_vsd = budget_blob<vsd_header>(9216);
inline const auto* riftwii_fault_bin = reinterpret_cast<const std::uint8_t*>(&budget_fault);
inline const auto* riftwii_shot_bin = reinterpret_cast<const std::uint8_t*>(&budget_shot);
inline const auto* riftwii_vsd_bin = reinterpret_cast<const std::uint8_t*>(&budget_vsd);

// The pad builds' sizes (Makefile.runtime's riftwii_pad_sizes.h): the full
// one first, budget_pad's size.
inline const auto budget_pad = budget_blob<rt_pad_header>(8192);
// Each build its own size (multiples of 32, so aligning keeps them), so a
// wrong build index shows in the figures (CodeRabbit on #610): the full
// Classic Controller, Wii Remote + Nunchuk, sideways and pointing stand-ins
// are the seventh, ninth, eleventh and thirteenth, Classic Controllers as
// GameCube controllers (#658) the fifteenth.
#define RIFTWII_PAD_GAME_BYTES {8192u, 7168u, 6144u, 7680u, 6656u, 5632u, 8448u, 7424u, 8704u, 7936u, 8960u, 8000u, 9216u, 8064u, 9472u, 8128u, 7552u}
// The files are bigger by their segments' table, which the game never gets
// (tools/pad_segments.py): the budget counting one shows here.
#define RIFTWII_PAD_BUILD_BYTES {8448u, 7424u, 6400u, 7936u, 6912u, 5888u, 8704u, 7680u, 8960u, 8192u, 9216u, 8256u, 9472u, 8320u, 9728u, 8384u, 7808u}
inline constexpr std::uint32_t kBudgetClassicFull = 8448u, kBudgetNunchukFull = 8704u, kBudgetSidewaysFull = 8960u,
                                 kBudgetPointingFull = 9216u, kBudgetGameCubeFull = 9472u;

// Single-segment frames with four-byte content sizes: 96 KiB and 160 KiB.
inline const std::uint8_t riftwii_rt_zst[] = {0x28, 0xB5, 0x2F, 0xFD, 0xA0, 0, 0x80, 1, 0};
inline const std::uint8_t riftwii_rt_rvz_zst[] = {0x28, 0xB5, 0x2F, 0xFD, 0xA0, 0, 0x80, 2, 0};
inline const auto riftwii_rt_zst_size = sizeof(riftwii_rt_zst);
inline const auto riftwii_rt_rvz_zst_size = sizeof(riftwii_rt_rvz_zst);

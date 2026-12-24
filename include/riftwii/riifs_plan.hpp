// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/patch.hpp"
#include "riftwii/riifs_sync.hpp"

namespace riftwii::riifs {

// What a launch with one network pack asks its PC for.
struct PackCopy {
    std::vector<SyncItem> items;     // in the pack's order: files, folders, value files, save folders
    std::vector<std::string> saves;  // its save folders as the card has them
    // Paths left out of `items` because {$__ngid} put this Wii's own number
    // in them: the PC is never asked for those. The launch uses what the card
    // has under that name, and a save folder still gets its place in `saves`.
    std::uint32_t with_console_id = 0;
};

// Plans `package` with its chosen options for `disc` and adds what it needs
// to `out`. False when the pack can't be planned (plan_package's reason).
bool plan_pack_copy(const Package& package, const DiscIdentity& disc, PackCopy& out, std::string& error);

}  // namespace riftwii::riifs

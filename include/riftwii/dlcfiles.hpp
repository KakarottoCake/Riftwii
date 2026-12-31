// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/fat32.hpp"

namespace riftwii {

struct DlcContentRecord {
    std::uint32_t id;
    std::uint16_t index;
};

struct DlcContentName {
    bool by_id = false;
    std::uint32_t number = 0;
};

constexpr std::size_t kDlcNoRecord = static_cast<std::size_t>(-1);

// Only a three-digit decimal index or an eight-digit hexadecimal ID is a
// content name. ASCII case is ignored, as it is on the SD card.
bool parse_dlc_content_name(const std::string& name, DlcContentName& out);
std::size_t dlc_content_record(const DlcContentName& name, const std::vector<DlcContentRecord>& records);

struct DlcContentChoice {
    const Fat32Entry* file = nullptr;
    const Fat32Entry* alternate = nullptr; // an .app displaced by an explicit .bin
};

DlcContentChoice choose_dlc_content(const std::vector<Fat32Entry>& files, const DlcContentRecord& record);

// title.tmd wins. Otherwise exactly one .tmd file must be present. The
// returned entry belongs to files; directories never qualify.
bool choose_dlc_tmd(const std::vector<Fat32Entry>& files, const Fat32Entry*& out, std::string& error);

}  // namespace riftwii

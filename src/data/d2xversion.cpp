// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/d2xversion.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/textlines.hpp"

#include <cctype>
#include <string_view>

namespace riftwii {
namespace {

// A 16-byte field up to its first zero, printable characters only.
std::string field(const std::uint8_t* p) {
    std::string out;
    for (int i = 0; i < 16 && p[i] != 0; ++i)
        if (p[i] >= 0x20 && p[i] < 0x7F) out += static_cast<char>(p[i]);
    return out;
}

bool starts_with(std::string_view text, std::string_view prefix) {
    return same_no_case(text.substr(0, prefix.size()), prefix);
}

// The number after a prefix ("beta3" -> 3), -1 when there is none.
int number_after(const std::string& text, std::size_t from) {
    int value = -1;
    for (std::size_t i = from; i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])); ++i) {
        value = (value < 0 ? 0 : value) * 10 + (text[i] - '0');
        if (value > 100000) break;
    }
    return value;
}

}  // namespace

D2xInfo parse_d2x_info(const std::uint8_t* data, std::size_t size) {
    D2xInfo info;
    if (data == nullptr || size < 0x30) return info;
    if (be32(data) != 0x1ee7c105u || be32(data + 4) != 1) return info;
    if (!starts_with(field(data + 0x10), "d2x")) return info;
    info.d2x = true;
    const std::uint32_t major = be32(data + 8);
    info.major = major > 999 ? 999 : static_cast<int>(major);
    info.base = data[0x0F];
    info.release = field(data + 0x20);
    return info;
}

bool d2x_current(const D2xInfo& info) {
    if (!info.d2x) return false;
    if (info.major != kD2xMajorWanted) return info.major > kD2xMajorWanted;
    if (starts_with(info.release, "beta")) return number_after(info.release, 4) >= kD2xBetaWanted;
    if (starts_with(info.release, "alpha")) return false;
    return true;
}

bool d2x_allowed(const D2xInfo& info) { return info.d2x && info.major >= kD2xMajorWanted; }

std::string d2x_name(const D2xInfo& info) {
    std::string name = "d2x v" + std::to_string(info.major);
    if (!info.release.empty()) name += " " + info.release;
    return name;
}

D2xSlotStatus d2x_slot_status(int slot, bool installed, const D2xInfo* info) {
    D2xSlotStatus status;
    status.slot = slot;
    if (!installed) {
        status.state = D2xSlotState::Empty;
    } else if (info == nullptr) {
        status.state = D2xSlotState::Unread;
    } else if (!info->d2x) {
        status.state = D2xSlotState::NotD2x;
    } else {
        status.state = d2x_current(*info) ? D2xSlotState::Current : D2xSlotState::OutOfDate;
        status.name = d2x_name(*info);
    }
    return status;
}

D2xSetup d2x_setup_verdict(const std::vector<D2xSlotStatus>& slots, std::vector<D2xSlotStatus>& behind) {
    behind.clear();
    bool any_current = false;
    bool any_installed = false;
    for (const D2xSlotStatus& status : slots) {
        if (status.state == D2xSlotState::Current) any_current = true;
        if (status.state == D2xSlotState::OutOfDate || status.state == D2xSlotState::NotD2x) any_installed = true;
        const bool needs_update = status.state == D2xSlotState::OutOfDate ||
                                  status.state == D2xSlotState::NotD2x || status.state == D2xSlotState::Empty;
        if (needs_update) behind.push_back(status);
    }
    if (behind.empty()) return D2xSetup::Complete;
    if (any_current) return D2xSetup::Incomplete;
    if (!any_installed) {
        // Nothing in any of the slots: no reminder, the launch says it.
        behind.clear();
        return D2xSetup::Complete;
    }
    return D2xSetup::OutOfDate;
}

}  // namespace riftwii

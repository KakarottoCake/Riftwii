// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <iosfwd>
#include <string>

namespace riftwii {

struct WiinetConfig {
    bool enabled = false;
    std::uint8_t role = 1;           // 1=host, 2=guest
    std::uint16_t local_port = 53800;
    std::uint32_t peer_ip = 0x7F000001u;
    std::uint16_t peer_port = 53801;
    std::uint8_t total_players = 2;
    std::uint8_t local_count = 1;
    std::uint8_t delay = 9;          // 0 = auto from RTT
    std::uint8_t slack = 0;
    std::uint8_t max_batch = 8;
    bool low_bw = true;
    bool clock_sync = true;
    bool di_hold = true;
    std::uint32_t rng_addrs[4] = {};
    std::uint32_t fault_type = 0;
    std::uint32_t fault_frame = 0;
    std::uint32_t loss_mod = 0;
    std::uint32_t outage_frame = 0;
    std::uint32_t outage_frames = 0;
};

bool parse_wiinet_config(std::istream& in, WiinetConfig& out, std::string& error);
std::uint8_t wiinet_delay(const WiinetConfig& config, std::uint32_t rtt_ms);
bool wiinet_seats_match(const WiinetConfig& config, std::uint8_t peer_count, std::uint8_t peer_total);

}  // namespace riftwii

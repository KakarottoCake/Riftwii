// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/blobstate.hpp"
#include "riftwii/codeledger.hpp"
#include "riftwii/dol.hpp"
#include "riftwii/patch.hpp"

namespace riftwii::wii {

struct WiinetConfig {
    bool enabled = false;
    std::uint8_t role = 1;           // 1=host, 2=guest
    std::uint16_t local_port = 53800;
    std::uint32_t peer_ip = 0x7F000001u;
    std::uint16_t peer_port = 53801;
    std::uint8_t total_players = 2;
    std::uint8_t local_count = 1;
    std::uint8_t delay = 9;          // 0 = auto from RTT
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

struct WiinetSession {
    bool active = false;
    std::int32_t socket = -1;
    std::int32_t net_fd = -1;
    std::uint8_t role = 1;
    std::uint8_t total_players = 2;
    std::uint8_t local_count = 1;
    std::uint8_t local_start = 0;
    std::uint8_t delay = 9;
    std::uint8_t max_batch = 8;
    bool low_bw = true;
    bool clock_sync = true;
    bool di_hold = true;
    std::uint32_t peer_ip = 0;
    std::uint16_t peer_port = 0;
    std::uint32_t clock_seed_hi = 0;
    std::uint32_t clock_seed_lo = 0;
    std::uint32_t rtt_ms = 0;
    std::uint32_t rng_addrs[4] = {};
    std::uint32_t fault_type = 0;
    std::uint32_t fault_frame = 0;
    std::uint32_t loss_mod = 0;
    std::uint32_t outage_frame = 0;
    std::uint32_t outage_frames = 0;
    std::string seat_note;
};

struct WiinetHook {
    bool active = false;
    std::uint32_t kpad_read = 0;
    std::uint32_t kpad_status_bytes = 0;
    bool kpad_takes_error = false;
    std::uint32_t wpad_probe = 0;
    std::uint32_t kpad_unified = 0;
    std::uint32_t ioctl_async = 0;
    std::uint32_t ioctlv_async = 0;
    std::uint32_t os_get_time = 0;
    std::uint32_t os_get_tick = 0;
    std::uint32_t os_get_system_time = 0;
    std::uint32_t retrace_count_addr = 0;

    std::uint32_t code_base = 0;
    std::uint32_t code_bytes = 0;
    std::uint32_t state_base = 0;
    std::uint32_t state_bytes = 0;
    std::uint32_t new_arena1_hi = 0;
    std::uint32_t new_arena2_lo = 0;
    std::uint32_t veneer = 0;
    std::uint32_t new_arena2_hi = 0;
};

constexpr std::uint32_t kWiinetVeneerCount = 7;

// Reads sd:/riftwii/netplay.txt. Missing file sets config.enabled = false and
// returns true; malformed file returns false with an explanation in `error`.
bool read_wiinet_config(WiinetConfig& out, std::string& error);

// Starts network, opens UDP socket + /dev/net/ip/top, performs WNS1 handshake
// and RTT probe with the peer, and fills `session.seat_note`.
bool open_wiinet_session(const WiinetConfig& cfg, WiinetSession& out, std::string& error);
void close_wiinet_session(WiinetSession& session);

// Plans placement and resolves game hooks for the loaded DOL.
bool plan_wiinet_hook(const DolHeader& dol, std::uint32_t arena1_hi, std::uint32_t mem1_floor,
                      std::uint32_t arena2_lo, const WiinetSession& session, std::uint32_t known_ioctl_async,
                      std::uint32_t known_ioctlv_async, const std::vector<MemoryPatch>& patches,
                      WiinetHook& out, std::string& why, const BlobHookPlacement& placement = {});

bool install_wiinet_hook(WiinetHook& hook, CodeLedger& ledger, std::string& why);

}  // namespace riftwii::wii

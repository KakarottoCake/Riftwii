// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

namespace riftwii {

// A Wii room has the host plus up to three guests; each guest lists only
// the host, and the host lists one peer line per guest.
constexpr unsigned kMaxWiinetPeers = 3;

struct WiinetTrips {
    std::uint16_t samples[120]{};
    unsigned count = 0;

    void add(unsigned milliseconds);
};

struct WiinetConfig {
    bool enabled = false;
    std::uint8_t role = 1;           // 1=host, 2=guest, 3=watch
    std::uint16_t local_port = 53800;
    // First peer, kept for the single-peer setup path; peer_ips/peer_ports
    // hold every configured peer (a host lists one per guest).
    std::uint32_t peer_ip = 0x7F000001u;
    std::uint16_t peer_port = 53801;
    std::uint8_t peer_count = 1;
    std::uint32_t peer_ips[kMaxWiinetPeers] = {0x7F000001u, 0u, 0u};
    std::uint16_t peer_ports[kMaxWiinetPeers] = {53801, 0, 0};
    std::uint8_t total_players = 2;
    std::uint8_t local_count = 1;
    std::uint8_t local_start = 0;
    std::uint8_t watcher_count = 0;  // 0..2 expected watcher addresses (host only)
    std::uint32_t watcher_ips[2] = {};
    std::uint8_t delay = 0;          // 0 = the trip one way plus `slack`; else exactly this (a test switch)
    std::uint8_t slack = 0;          // 0 = 4, the room's Normal; Short writes 2, Long 8
    std::uint8_t max_batch = 8;
    bool low_bw = true;
    bool clock_sync = true;
    bool di_hold = true;
    // "save fresh": everyone, the host too, starts from no save instead of
    // the host's ("save host", the default).
    bool fresh_save = false;
    std::uint32_t rng_addrs[4] = {};
    std::uint32_t fault_type = 0;
    std::uint32_t fault_frame = 0;
};

struct WiinetWatcherSlot {
    bool active = false;
    bool packs_ok = false;
    bool phase2 = false;
    std::uint32_t ip = 0;
    std::uint16_t port = 0;
};

// `text` is the whole of sd:/riftwii/netplay.txt. Read as plain text, not
// through C++ streams: those would pull about 400 KB of the C++ library
// into the menu's program, under the MEM1 line where room is scarce.
bool parse_wiinet_config(const std::string& text, WiinetConfig& out, std::string& error);
// The agreed controller delay in updates: `delay` when netplay.txt sets one,
// otherwise the trip one way (half the measured round trip, at least one
// update) plus the room's slack, as GameCube netplay does, at most
// WNET_MAX_DELAY.
std::uint8_t wiinet_delay(const WiinetConfig& config, std::uint32_t rtt_ms);
// The host picks the delay from its longest guest round trip: the host's
// star relays every guest's inputs, so a guest's input travels to the host
// and on to each other guest.
std::uint8_t wiinet_delay_peers(const WiinetConfig& config, const std::uint32_t* rtt_ms, unsigned count);
std::uint8_t wiinet_sampled_delay(const WiinetConfig& config, const WiinetTrips* trips);
// In the game: how many updates both ends together must have to spare before
// the delay drops below that (rt_wnet_state's lead_goal). 0: it never does,
// for a delay netplay.txt sets.
std::uint8_t wiinet_lead_goal(const WiinetConfig& config);
// Whether this console relays other players' inputs through the host (a
// host with more than one guest): the return trip through the host is two
// one-way trips instead of one.
bool wiinet_relays(const WiinetConfig& config);
// Where the shared clock starts, once another console reported its own
// clock (`reported`, 0 from a build that sends none) in a setup answer the
// host received at `host_now`. The shared clock must not run ahead of any
// console's real clock: Wii Sports sets its Bluetooth timer from a shared
// read and the OS fires it by the real clock, so on a console whose clock
// was behind the host's the timer waited out the difference (an hour on a
// tester's pair) and the game never drew a frame. So the start moves back
// to the earliest console's clock, `margin` ticks more; `start` is the
// value so far and `host_seed` the host's own clock when the setup began.
std::uint64_t wiinet_clock_start(std::uint64_t start, std::uint64_t host_seed, std::uint64_t host_now,
                                 std::uint64_t reported, std::uint64_t margin);
// How many updates without a button change may go in one packet, at most
// `wanted`: the oldest waits up to a third of the frames the delay has to
// spare after the trip there, so two thirds stay free for Wi-Fi hiccups.
// With `relay` the trip there includes the second guest's leg through the host.
std::uint8_t wiinet_batch(std::uint8_t wanted, std::uint8_t delay, std::uint32_t rtt_ms, bool relay = false);
// Whether the delay and batch in a host's final setup message are ones the
// in-game part uses as they are (1 to WNET_MAX_DELAY and WNET_MAX_BATCH): it
// would cut a bigger one down in one place and not in another.
bool wiinet_timing_ok(std::uint8_t delay, std::uint8_t batch);
bool wiinet_seats_match(const WiinetConfig& config, std::uint8_t peer_count, std::uint8_t peer_total);
bool wiinet_needs_port_map(const WiinetConfig& config, std::uint32_t local_ip, std::uint32_t netmask);
int wiinet_match_watcher_slot(const WiinetConfig& config, WiinetWatcherSlot slots[2],
                              std::uint32_t ip, std::uint16_t port);
void wiinet_free_watcher_slot(WiinetWatcherSlot& slot);
unsigned wiinet_count_watchers_ready(const WiinetWatcherSlot slots[2]);
bool wiinet_host_ready_to_start(const WiinetConfig& config, const WiinetWatcherSlot slots[2],
                                bool guest_ready, std::uint32_t now_tb,
                                std::uint32_t guest_ready_tb, std::uint32_t ticks_per_sec);
unsigned wiinet_missing_watcher_ips(const WiinetConfig& config, const WiinetWatcherSlot slots[2],
                                    std::uint32_t out_ips[2]);

}  // namespace riftwii

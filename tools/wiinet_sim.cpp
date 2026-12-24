// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/wiinetconfig.hpp"
#include "wiinet/wnet_hook.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <queue>
#include <random>
#include <vector>

namespace {
constexpr double kPeriod = 1000.0 / 60;
constexpr double kWork = 9;  // Milliseconds from returning input to finishing the picture.

struct Link {
    std::mt19937 random;
    unsigned base;
    unsigned burst = 0;
    bool poor = false;  // a crowded or weak Wi-Fi: 5% lost, 15% late, a dropout every few seconds

    double travel() {
        const double roll = std::generate_canonical<double, 32>(random);
        const auto range = [&](double low, double high) {
            return std::uniform_real_distribution<double>(low, high)(random);
        };
        if (poor) {
            if (burst) {
                --burst;
                return -1;
            }
            if (roll > .996) burst = static_cast<unsigned>(range(4, 13));
            if (roll < .05) return -1;
            if (roll < .20) return base + range(15, 90);
            return base + range(0, 15);
        }
        if (roll < (base ? .005 : .01)) return -1;
        if (roll > .999) burst = 3;
        if (burst) {
            --burst;
            return base + range(20, 50);
        }
        if (base == 0) {
            if (roll < .03) return range(80, 150);
            if (roll < .13) return range(20, 60);
            return range(1, 4);
        }
        if (roll < .015) return base + range(60, 120);
        if (roll < .065) return base + range(20, 50);
        return base + range(0, 8);
    }
};

struct Packet {
    double arrival;
    unsigned peer;
    unsigned sequence;
    std::vector<uint8_t> bytes;
    bool operator<(const Packet& other) const { return arrival > other.arrival; }
};

struct Console {
    rt_wnet_state state{};
    std::priority_queue<Packet> inbox;
    unsigned sent[WNET_MAX_PEERS]{};
    unsigned received[WNET_MAX_PEERS]{};
    double period = kPeriod;
    double next = 0;
    double entered = 0;
    double retry = 0;
    double released = 0;  // when the last update was let through
    bool waiting = false;
    unsigned small = 0;
    unsigned missed = 0;
    unsigned retraces = 0;
};

void require(bool ok) {
    if (!ok) {
        std::fprintf(stderr, "Netplay stopped or delivered different inputs.\n");
        std::exit(1);
    }
}

void simulate(unsigned count, unsigned base, unsigned slack, unsigned minutes, bool change = false,
              bool busy = false, bool poor = false, bool loads = false) {
    riftwii::WiinetConfig config;
    config.peer_count = count - 1;
    config.slack = slack;
    const unsigned rtt = base ? base * 2 : 4;
    riftwii::WiinetTrips samples[WNET_MAX_PEERS];
    for (unsigned peer = 0; peer < config.peer_count; ++peer) {
        Link outbound{std::mt19937(102 + peer), base, 0, poor};
        Link inbound{std::mt19937(503 + peer), base, 0, poor};
        for (unsigned probe = 0; probe < 120; ++probe) {
            const double sent = outbound.travel();
            const double reply = inbound.travel();
            if (sent >= 0 && reply >= 0) samples[peer].add(sent + reply);
        }
    }
    const unsigned delay = riftwii::wiinet_sampled_delay(config, samples);
    const unsigned batch = riftwii::wiinet_batch(8, delay, rtt, count > 2);
    std::vector<Console> room(count);
    std::vector<Link> paths;
    uint8_t masks[WNET_MAX_PEERS]{};
    for (unsigned index = 0; index < count; ++index) {
        Console& machine = room[index];
        machine.period *= 1.0 + (2.0 * index / (count - 1) - 1.0) * .0001;
        machine.next = index * 2.0;
        wnet_seat_map map{};
        require(wnet_seat_map_init(&map, index ? WNET_ROLE_GUEST : WNET_ROLE_HOST, count, 1, index));
        wnet_sync_init(&machine.state.sync, &map, delay, batch, WNET_FLAG_LOW_BW);
        machine.state.base_delay = delay;
        machine.state.lead = WNET_LEAD_MOST;
        machine.state.lower_after = WNET_LOWER_AFTER;
        machine.state.lead_goal = riftwii::wiinet_lead_goal(config);
        if (index) masks[index - 1] = 1u << index;
        for (unsigned peer = 0; peer < WNET_MAX_PEERS; ++peer)
            paths.push_back({std::mt19937(6789 + index * WNET_MAX_PEERS + peer), base, 0, poor});
    }
    require(wnet_sync_set_peers(&room[0].state.sync, masks, count - 1));
    const unsigned frames = minutes * 3600;
    std::vector<std::array<uint32_t, WNET_MAX_SEATS>> history(frames);
    std::vector<unsigned> visits(frames);
    std::vector<unsigned> delays(frames);
    unsigned dropped_votes = 0;
    unsigned finished = 0;
    while (finished < count * frames) {
        auto first = std::min_element(room.begin(), room.end(), [](const Console& left, const Console& right) {
            return left.next < right.next;
        });
        Console& machine = *first;
        const unsigned index = first - room.begin();
        auto& state = machine.state;
        auto& sync = state.sync;
        const unsigned frame = state.cur_frame;
        const double now = machine.next;
        const bool checkpoint = frame && frame % RT_WNET_CKPT_INTERVAL == 0;
        const unsigned due = wnet_check_due(frame, false);
        const auto send = [&]() {
            for (unsigned peer = 0; peer < sync.peer_count; ++peer) {
                uint8_t bytes[WNET_MAX_PACKET_BYTES];
                const auto size = wnet_encode_packet_peer(&sync, peer, bytes, sizeof(bytes),
                    state.last_local_ckpt.frame ? &state.last_local_ckpt : nullptr, 0);
                if (!size) continue;
                auto& path = paths[index * WNET_MAX_PEERS + peer];
                // The connection gets worse for a while, then recovers.
                if (change) path.base = frame >= 240 && frame < 1800 ? base + 80 : base;
                const double trip = path.travel();
                ++machine.sent[peer];
                // Lose every copy of the initial announcement to one guest
                // through the switch, forcing it to wait for a retry.
                if (change && !index && !peer && state.last_local_ckpt.change && dropped_votes < 25) {
                    ++dropped_votes;
                    continue;
                }
                if (trip < 0) continue;
                Console& target = room[index ? 0 : peer + 1];
                target.inbox.push({now + trip, index ? index - 1 : 0, machine.sent[peer], {bytes, bytes + size}});
                if (target.waiting) target.next = std::min(target.next, now + trip);
            }
            machine.retry = now + RT_WNET_RESEND_FRAMES * machine.period;
        };
        while (!machine.inbox.empty() && machine.inbox.top().arrival <= now) {
            const auto& packet = machine.inbox.top();
            auto& sequence = machine.received[packet.peer];
            // The live transport rejects an older datagram after a newer one.
            if (packet.sequence > sequence) {
                sequence = packet.sequence;
                wnet_rx_info info{};
                if (wnet_decode_packet_peer(&sync, packet.peer, packet.bytes.data(), packet.bytes.size(), &info) &&
                    info.ckpt_valid) wnet_receive_checkpoint(&state, packet.peer, &info.ckpt);
            }
            machine.inbox.pop();
        }
        if (!machine.waiting) {
            machine.entered = now;
            wnet_note_pause(&state, static_cast<uint32_t>((now - machine.released) * 1000),
                            static_cast<uint32_t>(machine.period * 1000));
            machine.retry = now + RT_WNET_RESEND_FRAMES * machine.period;
            wnet_seat_input input[WNET_MAX_SEATS]{};
            input[0].hold = (frame / 13 + index) & 15;
            const unsigned target = frame + sync.delay;
            if (wnet_input_due(&sync, target)) {
                require(wnet_sync_record_local(&sync, target, input, frame / 20));
                if (wnet_sync_should_send(&sync, target, false)) send();
            }
        }
        if (!machine.waiting) wnet_note_lead(&state);
        const bool ready = wnet_sync_frame_ready(&sync, frame);
        const double wait = now - machine.entered;
        require(wait < 15000);
        if (!ready || (due && !wnet_checkpoints_ready(&state, due))) {
            if (now >= machine.retry) send();
            machine.waiting = true;
            machine.next = machine.retry;
            if (!machine.inbox.empty()) machine.next = std::min(machine.next, machine.inbox.top().arrival);
            continue;
        }
        if (wait > machine.period / 4) ++state.stats.quarter;
        if (checkpoint) {
            state.last_local_ckpt.frame = frame;
            wnet_vote_delay(&state);
        }
        if (due) {
            state.last_ckpt_frame = due;
            wnet_apply_delay(&state, due);
            require(!state.stopped);
        }
        if (frame < frames) {
            if (visits[frame]) require(delays[frame] == sync.delay);
            delays[frame] = sync.delay;
        }
        const auto* slot = wnet_sync_get_slot(&sync, frame);
        for (unsigned seat = 0; frame < frames && seat < count; ++seat) {
            if (visits[frame]) require(history[frame][seat] == slot->seats[seat].hold);
            history[frame][seat] = slot->seats[seat].hold;
        }
        // A faster console still needs to send while the last one catches up.
        if (frame < frames) {
            ++visits[frame];
            ++finished;
        }
        ++state.cur_frame;
        machine.released = now;
        machine.waiting = false;
        machine.next = machine.entered + machine.period;
        // One console draws a heavy scene at two thirds speed for 20 seconds.
        if (busy && index == 1 && frame >= 600 && frame < 1800) machine.next += machine.period / 2;
        if (wait + kWork > machine.period) ++machine.missed;
        else if (wait > 0) ++machine.small;
        // The game loads on its other threads: every console stops at the same
        // update, each for as long as its own drive takes. The numbers are a
        // tester's Wii Sports Resort (78 pauses in 30,094 updates, 134 ms on
        // average, 1,117 at most).
        if (loads && std::mt19937(frame / 385)() % 385 == frame % 385) {
            std::mt19937 drive(frame * 8 + index);
            const double part = std::generate_canonical<double, 32>(drive);
            machine.next += part > .97 ? 1100 : 20 + 170 * part;
        }
        // And the last console misses a refresh in 4 of 100 updates, which the
        // others wait for (the host's 1,270 waits in the same game).
        if (loads && index + 1 == count && std::mt19937(frame)() % 100 < 4) machine.next += machine.period;
        while (machine.next < now + kWork) {
            ++machine.retraces;
            machine.next += machine.period;
        }
    }
    double small = 0, missed = 0, retraces = 0;
    for (const auto& machine : room) {
        small += machine.small;
        missed += machine.missed;
        retraces += machine.retraces;
    }
    const double scale = 60000.0 / (count * std::max_element(room.begin(), room.end(),
        [](const Console& left, const Console& right) { return left.next < right.next; })->next);
    const unsigned highest = *std::max_element(delays.begin(), delays.end());
    if (change) {
        require(dropped_votes == 25 && highest > delay);
        // Down a frame every two quiet minutes.
        if (minutes >= 5) require(delays.back() < highest);
    }
    // More delay can't help a console that is only slow.
    if (busy) require(highest <= delay + 1);
    const char* profile = loads && change ? "both" : loads ? "loads" : poor ? "poor" : busy ? "slow" : change ? "shift" : base == 0 ? "wifi" : base == 99 ? "ocean" : "country";
    double mean = 0;
    for (const unsigned used : delays) mean += used;
    std::printf("%s %u %s %u->%u->%u (%.1f ms on average) %.2f %.2f %.2f\n", profile,
                count, slack == 2 ? "Quick" : slack == 4 ? "Normal" : "Smooth", delay, highest, delays.back(),
                mean / frames * kPeriod,
                small * scale, missed * scale, retraces * scale);
}
}  // namespace

int main(int argc, char** argv) {
    const int minutes = argc > 1 ? std::atoi(argv[1]) : 5;
    if (minutes < 1 || minutes > 60) return 2;
    std::puts("link consoles preset delay absorbed/min hitched/min retraces/min");
    for (unsigned base : {0u, 32u, 99u})
        for (unsigned count : {2u, 3u, 4u})
            for (unsigned slack : {2u, 4u, 8u}) simulate(count, base, slack, minutes);
    for (unsigned base : {5u, 40u})
        for (unsigned count : {2u, 3u, 4u}) simulate(count, base, 4, minutes, false, false, true);
    for (unsigned base : {5u, 40u, 94u})
        for (unsigned count : {2u, 3u, 4u}) simulate(count, base, 4, minutes, false, false, false, true);
    for (unsigned count : {2u, 3u, 4u}) simulate(count, 0, 2, 5, true);
    // Both at once: a rough half minute in a game that loads. The delay has
    // to come back down between the loads.
    for (unsigned base : {5u, 40u, 60u}) simulate(2, base, 4, 9, true, false, false, true);
    for (unsigned count : {2u, 3u, 4u}) simulate(count, 0, 4, 1, false, true);
}

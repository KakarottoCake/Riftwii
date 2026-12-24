// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/wiinetconfig.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>

#include "rtwnet.h"

namespace riftwii {
namespace {

// A whole number from 0 to `limit`, decimal digits only; false leaves `out` alone.
bool parse_number(const std::string& text, std::uint32_t limit, std::uint32_t& out) {
    if (text.empty()) return false;
    std::uint64_t number = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return false;
        number = number * 10u + static_cast<std::uint64_t>(ch - '0');
        if (number > limit) return false;
    }
    out = static_cast<std::uint32_t>(number);
    return true;
}

// Unsigned decimal prefix (stops at first non-digit), matching strtoul(..., 10).
bool parse_bool_flag(const std::string& text) {
    std::size_t at = 0;
    while (at < text.size() && (text[at] == ' ' || (text[at] >= '\t' && text[at] <= '\r'))) ++at;
    if (at < text.size() && (text[at] == '+' || text[at] == '-')) ++at;
    bool nonzero = false;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
        if (text[at] != '0') nonzero = true;
        ++at;
    }
    return nonzero;
}

// Hexadecimal word with optional 0x prefix, matching strtoul(..., 16).
std::uint32_t parse_hex_u32(const std::string& text) {
    std::size_t at = 0;
    while (at < text.size() && (text[at] == ' ' || (text[at] >= '\t' && text[at] <= '\r'))) ++at;
    if (at + 1 < text.size() && text[at] == '0' && (text[at + 1] == 'x' || text[at + 1] == 'X')) at += 2;
    std::uint64_t value = 0;
    for (; at < text.size(); ++at) {
        const char ch = text[at];
        unsigned digit = 0;
        if (ch >= '0' && ch <= '9') digit = static_cast<unsigned>(ch - '0');
        else if (ch >= 'a' && ch <= 'f') digit = static_cast<unsigned>(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') digit = static_cast<unsigned>(ch - 'A' + 10);
        else break;
        value = (value << 4) | digit;
        if (value > 0xFFFFFFFFull) value = 0xFFFFFFFFull;
    }
    return static_cast<std::uint32_t>(value);
}

bool parse_ipv4(const std::string& text, std::uint32_t& out_ip, std::uint16_t& out_port, bool has_default_port) {
    std::string host = text;
    const std::size_t colon = text.find(':');
    if (colon != std::string::npos) {
        host = text.substr(0, colon);
        std::uint32_t pv = 0;
        if (!parse_number(text.substr(colon + 1), 65535u, pv) || pv == 0) return false;
        out_port = static_cast<std::uint16_t>(pv);
    } else if (!has_default_port) {
        return false;
    }
    std::uint32_t octets[4] = {};
    std::size_t at = 0;
    for (unsigned part = 0; part < 4; ++part) {
        const std::size_t dot = host.find('.', at);
        if (part < 3 && dot == std::string::npos) return false;
        if (part == 3 && dot != std::string::npos) return false;
        const std::string piece = part < 3 ? host.substr(at, dot - at) : host.substr(at);
        if (!parse_number(piece, 255u, octets[part])) return false;
        at = dot + 1;
    }
    out_ip = (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
    return true;
}

std::string lower_ascii(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

// The next word of `line` from `at` on (spaces and tabs between words);
// empty at the end of the line.
std::string next_word(const std::string& line, std::size_t& at) {
    const char* const blanks = " \t\r";
    const std::size_t start = line.find_first_not_of(blanks, at);
    if (start == std::string::npos) {
        at = line.size();
        return std::string();
    }
    std::size_t end = line.find_first_of(blanks, start);
    if (end == std::string::npos) end = line.size();
    at = end;
    return line.substr(start, end - start);
}

}  // namespace

bool parse_wiinet_config(const std::string& text, WiinetConfig& out, std::string& error) {
    out = WiinetConfig{};
    error.clear();
    bool role_set = false;
    bool players_set = false;
    bool shared_seats = false;
    bool port_set = false;
    bool peer_port_set = false;
    unsigned peers_seen = 0;
    int line_no = 0;
    std::size_t line_start = 0;
    while (line_start < text.size()) {
        std::size_t line_end = text.find('\n', line_start);
        if (line_end == std::string::npos) line_end = text.size();
        std::string line = text.substr(line_start, line_end - line_start);
        line_start = line_end + 1;
        ++line_no;
        const std::size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        for (char& ch : line) {
            if (ch == '=') ch = ' ';
        }
        std::size_t word_at = 0;
        std::string key = next_word(line, word_at);
        if (key.empty()) continue;
        key = lower_ascii(key);
        const std::string val = next_word(line, word_at);
        if (val.empty()) {
            error = "sd:/riftwii/netplay.txt line " + std::to_string(line_no) + " is missing a value for " + key;
            return false;
        }
        if (key == "role") {
            const std::string v = lower_ascii(val);
            if (v == "host") out.role = WNET_ROLE_HOST;
            else if (v == "guest") out.role = WNET_ROLE_GUEST;
            else if (v == "watch") out.role = WNET_ROLE_WATCH;
            else {
                error = "sd:/riftwii/netplay.txt: role must be host, guest, or watch";
                return false;
            }
            role_set = true;
            if (!port_set)
                out.local_port = (out.role == WNET_ROLE_HOST) ? 53800 : (out.role == WNET_ROLE_WATCH ? 53802 : 53801);
            if (!peer_port_set) out.peer_port = (out.role == WNET_ROLE_HOST) ? 53801 : 53800;
        } else if (key == "port") {
            std::uint32_t port = 0;
            if (!parse_number(val, 65535u, port) || port == 0) {
                error = "sd:/riftwii/netplay.txt: invalid local port";
                return false;
            }
            out.local_port = static_cast<std::uint16_t>(port);
            port_set = true;
        } else if (key == "peer") {
            if (peers_seen >= kMaxWiinetPeers) {
                error = "sd:/riftwii/netplay.txt: at most 3 peer addresses";
                return false;
            }
            std::uint32_t pip = 0;
            std::uint16_t pp = out.peer_port;
            if (!parse_ipv4(val, pip, pp, true)) {
                error = "sd:/riftwii/netplay.txt: invalid peer address " + val;
                return false;
            }
            out.peer_ips[peers_seen] = pip;
            out.peer_ports[peers_seen] = pp;
            out.peer_ip = pip;
            out.peer_port = pp;
            peer_port_set = true;
            ++peers_seen;
        } else if (key == "players" || key == "local" || key == "local_seats" || key == "seats" ||
                   key == "delay" || key == "slack" || key == "start") {
            const bool timing = key == "delay" || key == "slack";
            const unsigned limit = timing ? WNET_MAX_DELAY
                                          : (key == "start" ? WNET_MAX_SEATS - 1u : WNET_MAX_SEATS);
            std::uint32_t number = 0;
            if (!parse_number(val, limit, number)) {
                error = "sd:/riftwii/netplay.txt: invalid value for " + key;
                return false;
            }
            const auto value = static_cast<std::uint8_t>(number);
            if (key == "players") {
                out.total_players = value;
                players_set = true;
            } else if (key == "delay") {
                out.delay = value;
            } else if (key == "slack") {
                out.slack = value;
            } else if (key == "start") {
                out.local_start = value;
            } else {
                out.local_count = value;
                shared_seats = key == "seats";
            }
        } else if (key == "watcher") {
            if (out.watcher_count >= WNET_MAX_WATCHERS) {
                error = "sd:/riftwii/netplay.txt: at most 2 watcher addresses";
                return false;
            }
            std::uint32_t wip = 0;
            std::uint16_t unused_port = 0;
            if (val.find(':') != std::string::npos || !parse_ipv4(val, wip, unused_port, true)) {
                error = "sd:/riftwii/netplay.txt: invalid watcher address " + val;
                return false;
            }
            out.watcher_ips[out.watcher_count++] = wip;
        } else if (key == "save") {
            const std::string v = lower_ascii(val);
            if (v == "fresh") out.fresh_save = true;
            else if (v == "host") out.fresh_save = false;
            else {
                error = "sd:/riftwii/netplay.txt: save must be host or fresh";
                return false;
            }
        } else if (key == "batch") {
            std::uint32_t batch = 0;
            if (!parse_number(val, 255u, batch)) {
                error = "sd:/riftwii/netplay.txt: invalid value for " + key;
                return false;
            }
            out.max_batch = static_cast<std::uint8_t>(batch);
        } else if (key == "low_bw") {
            out.low_bw = parse_bool_flag(val);
        } else if (key == "clock") {
            out.clock_sync = parse_bool_flag(val);
        } else if (key == "di_hold") {
            out.di_hold = parse_bool_flag(val);
        } else if (key == "fault") {
            // A test switch: a bad value must stop the run, or it passes
            // without the fault it was meant to have. It takes two numbers;
            // a lone 0 is off. The Wii runtime has fault 1 only
            // (wnet_hook.c).
            std::uint32_t first = 0, second = 0;
            bool good = parse_number(val, 1u, first);
            if (good) {
                const std::string more = next_word(line, word_at);
                good = more.empty() ? first == 0 : parse_number(more, 0xFFFFFFFFu, second);
            }
            if (!good) {
                error = "sd:/riftwii/netplay.txt: invalid value for " + key;
                return false;
            }
            out.fault_type = first;
            out.fault_frame = second;
        } else if (key == "rng") {
            out.rng_addrs[0] = parse_hex_u32(val);
            for (int r = 1; r < 4; ++r) {
                const std::string extra = next_word(line, word_at);
                if (!extra.empty()) out.rng_addrs[r] = parse_hex_u32(extra);
            }
        }
    }

    if (!role_set) {
        error = "sd:/riftwii/netplay.txt: missing role (host, guest, or watch)";
        return false;
    }
    // The room lists no peer when the host plays alone for its watchers.
    const bool only_watchers = out.role == WNET_ROLE_HOST && peers_seen == 0 && shared_seats && out.watcher_count > 0;
    if (only_watchers) {
        out.peer_count = 0;
        out.peer_ip = 0;
        out.peer_port = 0;
    } else if (peers_seen == 0) {
        out.peer_ips[0] = out.peer_ip;
        out.peer_ports[0] = out.peer_port;
        out.peer_count = 1;
    } else {
        out.peer_count = static_cast<std::uint8_t>(peers_seen);
    }
    if (out.role != WNET_ROLE_HOST && peers_seen > 1) {
        error = "sd:/riftwii/netplay.txt: only the host can list more than one peer";
        return false;
    }
    if (out.role == WNET_ROLE_WATCH) {
        out.local_count = 0;
        out.local_start = 0;
        out.total_players = 0;
    }
    if (out.role != WNET_ROLE_HOST) {
        out.watcher_count = 0;
        out.watcher_ips[0] = 0;
        out.watcher_ips[1] = 0;
    }
    if (out.role != WNET_ROLE_WATCH) {
        // The shared setup screen knows only this console's seat count.
        const bool infer_total = shared_seats && !players_set;
        if (out.local_count < 1 || out.local_count >= WNET_MAX_SEATS + (only_watchers ? 1u : 0u) ||
            (!infer_total && out.local_count >= out.total_players)) {
            error = "sd:/riftwii/netplay.txt: players must be 2..4 and local 1..players-1";
            return false;
        }
        if (infer_total) out.total_players = 0;
        if (out.total_players && out.local_start + out.local_count > out.total_players) {
            error = "sd:/riftwii/netplay.txt: local seat range does not fit in players";
            return false;
        }
    }
    out.enabled = true;
    return true;
}

bool wiinet_timing_ok(std::uint8_t delay, std::uint8_t batch) {
    return delay >= 1 && delay <= WNET_MAX_DELAY && batch >= 1 && batch <= WNET_MAX_BATCH;
}

bool wiinet_seats_match(const WiinetConfig& config, std::uint8_t peer_count, std::uint8_t peer_total) {
    const unsigned total = config.local_count + peer_count;
    return peer_count > 0 && total <= WNET_MAX_SEATS &&
           (!config.total_players || config.total_players == total) && (!peer_total || peer_total == total);
}

bool wiinet_relays(const WiinetConfig& config) {
    return config.role == WNET_ROLE_HOST && config.peer_count > 1;
}

void WiinetTrips::add(unsigned milliseconds) {
    // Queued replies after a long loader pause are not gameplay samples.
    if (milliseconds > 1000 || count == 120) return;
    unsigned position = count++;
    while (position && samples[position - 1] > milliseconds) {
        samples[position] = samples[position - 1];
        --position;
    }
    samples[position] = milliseconds;
}

std::uint8_t wiinet_sampled_delay(const WiinetConfig& config, const WiinetTrips* trips) {
    if (config.delay) return wiinet_delay(config, 0);
    const bool quick = config.slack == 2;
    const bool smooth = config.slack == 8;
    const unsigned percentile = quick ? 90 : smooth ? 98 : 95;
    unsigned travel = 0;
    unsigned spread = 0;
    for (unsigned peer = 0; peer < config.peer_count && peer < kMaxWiinetPeers; ++peer) {
        const auto& link = trips[peer];
        if (link.count < 12) return WNET_MAX_DELAY;
        const unsigned floor = link.samples[link.count / 10];
        const unsigned tail = link.samples[link.count * percentile / 100];
        travel = std::max(travel, floor);
        spread = std::max(spread, tail - floor);
    }
    const bool relay = wiinet_relays(config);
    const unsigned flight = (travel * (relay ? 60 : 30) + 999) / 1000;
    // Inputs ride again with every following packet. Cover the typical burst,
    // not the full length of a single outlier that will be overtaken anyway.
    const unsigned margin = (quick ? 1 : smooth ? 4 : 2) + std::min(2u, (spread + 15) / 16);
    return std::min(WNET_MAX_DELAY, flight + margin + (relay ? 2u : 0u));
}

std::uint8_t wiinet_lead_goal(const WiinetConfig& config) {
    if (config.delay != 0) return 0;
    return config.slack == 2 ? 2 : config.slack == 8 ? 4 : 3;
}

std::uint8_t wiinet_delay(const WiinetConfig& config, std::uint32_t rtt_ms) {
    if (config.delay != 0) return static_cast<std::uint8_t>(std::min<unsigned>(WNET_MAX_DELAY, config.delay));
    // A fixed 9 (WNET_DEFAULT_DELAY) was chosen to batch idle updates eight
    // at a time; on a home network it held every press back 150 ms, which
    // testers on two real Wiis noticed. wiinet_batch now keeps the batches
    // small enough for any delay, so the delay follows the trip.
    // Half the round trip, rounded up like the frames below. The host's star
    // relays a guest's input to every other guest, so that path is two
    // one-way trips.
    const unsigned one_way_ms = (rtt_ms + 1u) / 2u;
    unsigned one_way = std::max(1u, one_way_ms / 16u + (one_way_ms % 16u != 0));
    if (wiinet_relays(config)) one_way *= 2u;
    const unsigned slack = config.slack != 0 ? config.slack : 4u;
    return static_cast<std::uint8_t>(std::min(WNET_MAX_DELAY, one_way + slack));
}

std::uint8_t wiinet_delay_peers(const WiinetConfig& config, const std::uint32_t* rtt_ms, unsigned count) {
    std::uint32_t longest = 0;
    for (unsigned index = 0; index < count; ++index) {
        if (rtt_ms != nullptr && rtt_ms[index] > longest) longest = rtt_ms[index];
    }
    return wiinet_delay(config, longest);
}

std::uint64_t wiinet_clock_start(std::uint64_t start, std::uint64_t host_seed, std::uint64_t host_now,
                                 std::uint64_t reported, std::uint64_t margin) {
    if (reported == 0 || reported >= host_now) return start;
    // How far the other console's clock is behind this one's. The answer's
    // trip only adds to it, which keeps the start on the safe side.
    const std::uint64_t behind = host_now - reported;
    if (behind + margin >= host_seed) return start;
    const std::uint64_t candidate = host_seed - behind - margin;
    return candidate < start ? candidate : start;
}

std::uint8_t wiinet_batch(std::uint8_t wanted, std::uint8_t delay, std::uint32_t rtt_ms, bool relay) {
    // One way is half the round trip, in whole updates of about 16 ms.
    const unsigned one_way_ms = (rtt_ms + 1u) / 2u;
    unsigned one_way_frames = one_way_ms / 16u + (one_way_ms % 16u != 0);
    if (relay) one_way_frames *= 2u;
    const unsigned spare = delay > one_way_frames ? delay - one_way_frames : 0u;
    // A batch of n lets the oldest update wait n - 1 updates before sending.
    // Eight let a packet through as late as a frame or two before it was
    // needed (delay 9), so any Wi-Fi hiccup paused both games. Every packet
    // carries all the input the peer hasn't confirmed, so the packets after a
    // late one stand in for it, and the more of them go out before an input
    // is needed, the less a held-up packet matters. With a batch of 2 and 4
    // spare frames (Normal over the internet: the US-Europe testers' 198 ms,
    // delay 11, 2612-978) the players saw the picture stutter; a model of
    // that path with Wi-Fi-like hold-ups of 100-250 ms on 3% of packets
    // hitched 114 frames in half an hour with batches of 2, and 0-3 with
    // every frame sent. So idle frames only wait when 6 or more are spare
    // (Long on a home network); otherwise every frame goes out, about
    // 5 KB/s instead of 2.5.
    const unsigned limit = 1u + spare / 6u;
    const unsigned asked = wanted ? wanted : 1u;
    return static_cast<std::uint8_t>(std::min(asked, limit));
}

namespace {

bool is_outside_lan(std::uint32_t remote_ip, std::uint32_t local_ip, std::uint32_t netmask) {
    if (remote_ip == 0u || (remote_ip >> 24) == 127u) return false;
    if (netmask != 0u && ((remote_ip ^ local_ip) & netmask) == 0u) return false;
    return true;
}

}  // namespace

bool wiinet_needs_port_map(const WiinetConfig& config, std::uint32_t local_ip, std::uint32_t netmask) {
    if (config.role != WNET_ROLE_HOST) return false;
    if (config.peer_count > 1) {
        for (std::uint8_t i = 0; i < config.peer_count && i < kMaxWiinetPeers; ++i) {
            if (is_outside_lan(config.peer_ips[i], local_ip, netmask)) return true;
        }
    } else if (is_outside_lan(config.peer_ip, local_ip, netmask)) {
        return true;
    }
    for (std::uint8_t i = 0; i < config.watcher_count && i < WNET_MAX_WATCHERS; ++i) {
        if (is_outside_lan(config.watcher_ips[i], local_ip, netmask)) return true;
    }
    return false;
}

int wiinet_match_watcher_slot(const WiinetConfig& config, WiinetWatcherSlot slots[2],
                              std::uint32_t ip, std::uint16_t port) {
    unsigned allowed = 0;
    for (unsigned i = 0; i < config.watcher_count && i < WNET_MAX_WATCHERS; ++i) {
        if (config.watcher_ips[i] == ip) ++allowed;
    }
    if (allowed == 0) return -1;

    unsigned active_same_ip = 0;
    for (unsigned i = 0; i < WNET_MAX_WATCHERS; ++i) {
        if (!slots[i].active || slots[i].ip != ip) continue;
        ++active_same_ip;
        if (slots[i].port == port || slots[i].port == 0 || port == 0) {
            if (slots[i].port == 0 && port != 0) slots[i].port = port;
            return static_cast<int>(i);
        }
    }
    if (active_same_ip >= allowed) return -1;

    for (unsigned i = 0; i < WNET_MAX_WATCHERS; ++i) {
        if (!slots[i].active) {
            slots[i] = WiinetWatcherSlot{};
            slots[i].active = true;
            slots[i].ip = ip;
            slots[i].port = port;
            return static_cast<int>(i);
        }
    }
    return -1;
}

void wiinet_free_watcher_slot(WiinetWatcherSlot& slot) { slot = WiinetWatcherSlot{}; }

unsigned wiinet_count_watchers_ready(const WiinetWatcherSlot slots[2]) {
    unsigned n = 0;
    for (unsigned i = 0; i < WNET_MAX_WATCHERS; ++i) {
        if (slots[i].active && slots[i].packs_ok && slots[i].phase2 && slots[i].port != 0) ++n;
    }
    return n;
}

bool wiinet_host_ready_to_start(const WiinetConfig& config, const WiinetWatcherSlot slots[2],
                                bool guest_ready, std::uint32_t now_tb,
                                std::uint32_t guest_ready_tb, std::uint32_t ticks_per_sec) {
    if (!guest_ready) return false;
    if (wiinet_count_watchers_ready(slots) >= config.watcher_count) return true;
    return static_cast<std::uint32_t>(now_tb - guest_ready_tb) >= 5u * ticks_per_sec;
}

unsigned wiinet_missing_watcher_ips(const WiinetConfig& config, const WiinetWatcherSlot slots[2],
                                    std::uint32_t out_ips[2]) {
    bool matched[WNET_MAX_WATCHERS] = {};
    unsigned missing = 0;
    for (unsigned i = 0; i < config.watcher_count && i < WNET_MAX_WATCHERS; ++i) {
        bool found = false;
        for (unsigned s = 0; s < WNET_MAX_WATCHERS; ++s) {
            if (!matched[s] && slots[s].active && slots[s].packs_ok && slots[s].phase2 && slots[s].port != 0 &&
                slots[s].ip == config.watcher_ips[i]) {
                matched[s] = true;
                found = true;
                break;
            }
        }
        if (!found) out_ips[missing++] = config.watcher_ips[i];
    }
    return missing;
}

}  // namespace riftwii

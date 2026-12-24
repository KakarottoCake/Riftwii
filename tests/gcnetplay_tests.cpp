// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gc_netplay.h"
#include "riftwii/gcnetsearch.hpp"
#include <initializer_list>
#include <memory>
#include <vector>
#include <cstdio>
#include <cstring>

#define CHECK(condition) do { if (!(condition)) return std::printf("Failed at %d\n", __LINE__); } while (0)

// The state carries the read staging buffer (512 KiB), too big for the
// stack, so each test state is a zeroed heap copy kept until the end.
static gc_netplay& fresh() {
    static std::vector<std::unique_ptr<gc_netplay>> states;
    states.push_back(std::make_unique<gc_netplay>());
    return *states.back();
}

static int session(std::initializer_list<unsigned> allocation) {
    gc_netplay* consoles[4]{};
    unsigned total = 0, count = 0;
    for (unsigned seats : allocation) {
        auto& console = fresh();
        consoles[count] = &console;
        console.role = count ? GC_NET_GUEST : GC_NET_HOST;
        console.delay = gc_net_delay(1, GC_NET_SLACK_DEFAULT);
        console.latency = 1;
        console.first = total;
        console.seats = seats;
        console.links = count ? 1 : allocation.size() - 1;
        if (count) {
            auto& peer = consoles[0]->peers[count - 1];
            peer.first = total;
            peer.seats = seats;
            peer.session = console.peers[0].session = 100 + count;
        }
        total += seats;
        ++count;
    }
    for (unsigned index = 0; index < count; ++index) {
        auto& console = *consoles[index];
        console.total = total;
        if (index) console.peers[0].seats = total - console.seats;
    }
    uint8_t packet[GC_NET_BYTES];
    auto& hub = *consoles[0];
    for (unsigned frame = 1; frame <= 240; ++frame) {
        for (unsigned index = 0; index < count; ++index) {
            auto& console = *consoles[index];
            uint8_t pads[48]{};
            for (unsigned port = 0; port < 4; ++port) {
                pads[12 * port] = port < console.seats ? console.first + port + 1 : 99;
                pads[12 * port + 9] = frame;
            }
            gc_net_capture(&console, pads);
            CHECK(gc_net_sample_input(&console));
        }
        for (unsigned index = 1; index < count; ++index) {
            unsigned size = gc_net_encode(consoles[index], packet);
            if (frame == 1) {
                const auto session_id = hub.peers[index - 1].session;
                CHECK(gc_net_input_header(packet, size, session_id, GC_NET_GUEST, hub.delay));
                CHECK(!gc_net_input_header(packet, size, session_id + 1, GC_NET_GUEST, hub.delay));
                CHECK(!gc_net_input_header(packet, size, session_id, GC_NET_HOST, hub.delay));
                CHECK(!gc_net_input_header(packet, size, session_id, GC_NET_GUEST, hub.delay + 1));
                CHECK(!gc_net_input_header(packet, size - 1, session_id, GC_NET_GUEST, hub.delay));
            }
            CHECK(gc_net_receive_from(&hub, index - 1, packet, size));
            CHECK(gc_net_receive_from(&hub, index - 1, packet, size));
            if (index + 1 < count) CHECK(hub.received < hub.sampled);
        }
        for (unsigned index = 1; index < count; ++index) {
            unsigned size = gc_net_encode_for(&hub, index - 1, packet);
            CHECK(size <= sizeof(packet));
            CHECK(gc_net_receive(consoles[index], packet, size));
        }
        for (unsigned index = 0; index < count; ++index) {
            auto& console = *consoles[index];
            CHECK(gc_net_ready(&console));
            console.frame = frame;
            uint8_t pads[48];
            gc_net_pads(&console, pads);
            for (unsigned port = 0; port < 4; ++port) {
                CHECK(pads[port * 12 + 10] == (port < total ? 0 : 255));
                if (frame > console.delay && port < total) {
                    CHECK(pads[port * 12] == port + 1);
                    CHECK(pads[port * 12 + 9] == frame - console.delay);
                }
            }
            gc_net_record(&console, pads);
            CHECK(console.input_hash == hub.input_hash);
            if (frame % GC_NET_INTERVAL == 0) gc_net_checkpoint(&console, console.input_hash);
            CHECK(!console.mismatch);
        }
    }
    CHECK(hub.comparisons == 3);
    return 0;
}

static int delayed_checks() {
    // Direct checks on gc_net_check_blocks around the lag boundary.
    {
        auto& play = fresh();
        play.frame = 100;
        CHECK(!gc_net_check_blocks(&play));  // no checkpoint captured yet
        play.hash_frame = 60;
        play.frame = 60;
        CHECK(!gc_net_check_blocks(&play));
        play.frame = 60 + GC_NET_CHECK_LAG - 1;
        CHECK(!gc_net_check_blocks(&play));
        play.frame = 60 + GC_NET_CHECK_LAG;
        CHECK(gc_net_check_blocks(&play));
        play.verdict = 60;
        CHECK(gc_net_check_blocks(&play));
        play.verdict = 0;
        play.peer_verdict = 60;
        CHECK(gc_net_check_blocks(&play));
        play.verdict = 60;
        CHECK(!gc_net_check_blocks(&play));
    }

    struct DelayedPacket {
        unsigned deliver_tick;
        unsigned receiver;
        unsigned link;
        std::vector<uint8_t> bytes;
    };

    struct SimConfig {
        unsigned consoles = 2;
        unsigned travel = 12;
        unsigned delay = 12;
        unsigned latency = 12;
        unsigned target_frame = 240;
        unsigned max_ticks = 600;
        unsigned fault_frame = 0;
        unsigned fault_console = 1;
        unsigned drop_checkpoint_60_mask = 0;     // bitmask of 0-based console ids to drop first checkpoint-60 send
        unsigned drop_first_verdict_from = 0;     // 1-based console id
        unsigned drop_every = 0;
    };

    struct SimResult {
        gc_netplay* consoles[4]{};
        unsigned count = 0;
        unsigned waited_at_60[4]{};
        unsigned waited_at_84[4]{};
        unsigned total_check_waits[4]{};
        bool reached_61_without_60_verdict[4]{};
    };

    auto run_sim = [](const SimConfig& cfg, SimResult& out) -> int {
        out = {};
        out.count = cfg.consoles;
        for (unsigned i = 0; i < cfg.consoles; ++i) {
            auto& c = fresh();
            out.consoles[i] = &c;
            c.role = i ? GC_NET_GUEST : GC_NET_HOST;
            c.delay = cfg.delay;
            c.latency = cfg.latency;
            c.first = i;
            c.seats = 1;
            c.total = cfg.consoles;
            c.links = i ? 1u : cfg.consoles - 1u;
            if (i) {
                auto& peer = out.consoles[0]->peers[i - 1];
                peer.first = i;
                peer.seats = 1;
                peer.session = c.peers[0].session = 200u + i;
                c.peers[0].seats = cfg.consoles - 1u;
            }
        }

        std::vector<DelayedPacket> in_flight;
        unsigned last_send[4]{};
        bool sampled[4]{};
        bool blocked_at_check[4]{};
        unsigned dropped_checkpoint_mask = 0;
        bool dropped_verdict = false;
        unsigned send_seq = 0;

        auto send_due = [&](unsigned tick) {
            for (unsigned i = 0; i < cfg.consoles; ++i) {
                auto& c = *out.consoles[i];
                const uint32_t elapsed = (tick - last_send[i]) * 1012500u;
                if (!gc_net_due(&c, elapsed)) continue;
                c.urgent = 0;
                last_send[i] = tick;
                const unsigned links = c.links ? c.links : 1u;
                for (unsigned link = 0; link < links; ++link) {
                    uint8_t packet[GC_NET_BYTES];
                    const uint32_t size = gc_net_encode_for(&c, link, packet);
                    c.advertised = c.ack + (packet[30] & 31u);
                    const unsigned receiver = i == 0 ? link + 1u : 0u;
                    const unsigned recv_link = i == 0 ? 0u : i - 1u;
                    const uint32_t checkpoint = gc_net_word(packet + 20);
                    const unsigned status = packet[31] & 3u;
                    ++send_seq;
                    bool drop = false;
                    if (cfg.drop_every && send_seq % cfg.drop_every == 0) drop = true;
                    if ((cfg.drop_checkpoint_60_mask & (1u << i)) && !(dropped_checkpoint_mask & (1u << i)) &&
                        checkpoint == 60u) {
                        dropped_checkpoint_mask |= (1u << i);
                        drop = true;
                    }
                    if (cfg.drop_first_verdict_from == i + 1u && !dropped_verdict && status != 0u) {
                        dropped_verdict = true;
                        drop = true;
                    }
                    if (!drop) {
                        in_flight.push_back({tick + cfg.travel, receiver, recv_link,
                                             std::vector<uint8_t>(packet, packet + size)});
                    }
                }
                c.verdict = c.compared;
            }
        };

        for (unsigned tick = 0; tick < cfg.max_ticks; ++tick) {
            // Deliver packets arriving on this tick.
            std::vector<DelayedPacket> remaining;
            for (auto& pkt : in_flight) {
                if (pkt.deliver_tick == tick) {
                    CHECK(gc_net_receive_from(out.consoles[pkt.receiver], pkt.link, pkt.bytes.data(),
                                              static_cast<uint32_t>(pkt.bytes.size())));
                } else {
                    remaining.push_back(std::move(pkt));
                }
            }
            in_flight.swap(remaining);

            // Sample before sending, matching gc_net_advance's order (sample ->
            // network step -> admit -> checkpoint).
            for (unsigned i = 0; i < cfg.consoles; ++i) {
                auto& c = *out.consoles[i];
                if (c.stopped || c.mismatch || blocked_at_check[i] || sampled[i]) continue;
                uint8_t pads[48]{};
                pads[0] = static_cast<uint8_t>(i + 1u);
                pads[9] = static_cast<uint8_t>(c.frame + 1u);
                gc_net_capture(&c, pads);
                sampled[i] = gc_net_sample_input(&c) != 0;
            }

            // Send samples and any urgent verdict triggered by receive.
            send_due(tick);

            for (unsigned i = 0; i < cfg.consoles; ++i) {
                auto& c = *out.consoles[i];
                if (c.stopped) continue;
                if (c.mismatch) {
                    if (c.verdict == c.mismatch) {
                        c.stopped = 1;
                        c.report.frame = c.mismatch;
                    }
                    continue;
                }
                if (blocked_at_check[i]) {
                    if (!gc_net_check_blocks(&c)) {
                        blocked_at_check[i] = false;
                    } else {
                        ++out.total_check_waits[i];
                        if (c.frame == 60u) ++out.waited_at_60[i];
                        if (c.frame == 60u + GC_NET_CHECK_LAG) ++out.waited_at_84[i];
                        continue;
                    }
                }
                if (sampled[i] && gc_net_ready(&c)) {
                    ++c.frame;
                    sampled[i] = false;
                    uint8_t pads[48]{};
                    gc_net_pads(&c, pads);
                    gc_net_record(&c, pads);
                    if (c.frame == 61u && c.peer_verdict < 60u) out.reached_61_without_60_verdict[i] = true;
                    if (c.frame % GC_NET_INTERVAL == 0u) {
                        c.report.own.inputs = c.input_hash;
                        c.report.own.reads = c.read_hash;
                        c.report.own.count = c.recorded;
                        c.report.own.logic = c.frame;
                        c.report.own.history = c.history;
                        uint32_t hash = c.input_hash ^ c.read_hash;
                        if (cfg.fault_frame && c.frame == cfg.fault_frame && i == cfg.fault_console) {
                            c.report.own.random[0] ^= 1u;
                            hash ^= 1u;
                        }
                        gc_net_checkpoint(&c, hash);
                    }
                    if (c.mismatch) {
                        if (c.verdict == c.mismatch) {
                            c.stopped = 1;
                            c.report.frame = c.mismatch;
                        }
                    } else if (gc_net_check_blocks(&c)) {
                        blocked_at_check[i] = true;
                        ++out.total_check_waits[i];
                        if (c.frame == 60u) ++out.waited_at_60[i];
                        if (c.frame == 60u + GC_NET_CHECK_LAG) ++out.waited_at_84[i];
                    }
                }
            }

            // Send samples and newly captured checkpoints.
            send_due(tick);

            bool all_done = true;
            for (unsigned i = 0; i < cfg.consoles; ++i) {
                auto& c = *out.consoles[i];
                if (cfg.fault_frame) {
                    if (!c.stopped) all_done = false;
                } else {
                    if (c.frame < cfg.target_frame) all_done = false;
                }
            }
            if (all_done) break;
        }
        return 0;
    };

    // 1. Two consoles, 12-update one-way trip, matching checks: neither waits
    // at update 60 or update 84, both advance past 60 before the verdict
    // returns, and all checks complete with no mismatch.
    {
        SimConfig cfg;
        SimResult res;
        CHECK(run_sim(cfg, res) == 0);
        for (unsigned i = 0; i < 2; ++i) {
            CHECK(res.consoles[i]->frame >= 240u);
            CHECK(res.reached_61_without_60_verdict[i]);
            CHECK(res.waited_at_60[i] == 0u);
            CHECK(res.waited_at_84[i] == 0u);
            CHECK(res.total_check_waits[i] == 0u);
            CHECK(res.consoles[i]->comparisons >= 3u);
            CHECK(!res.consoles[i]->mismatch);
        }
    }

    // 2. Two consoles, 12-update one-way trip, checkpoint-60 packet lost once
    // on both sides so the verdict arrives after update 84: neither waits at
    // 60, both wait at 84 until the verdict arrives, then pass.
    {
        SimConfig cfg;
        cfg.drop_checkpoint_60_mask = 3u;
        SimResult res;
        CHECK(run_sim(cfg, res) == 0);
        for (unsigned i = 0; i < 2; ++i) {
            CHECK(res.consoles[i]->frame >= 240u);
            CHECK(res.reached_61_without_60_verdict[i]);
            CHECK(res.waited_at_60[i] == 0u);
            CHECK(res.waited_at_84[i] > 0u);
            CHECK(res.consoles[i]->comparisons >= 3u);
            CHECK(!res.consoles[i]->mismatch);
        }
    }

    // 3. Two consoles, 12-update one-way trip, mismatch at update 60:
    // both move past 60, then stop and name update 60.
    {
        SimConfig cfg;
        cfg.fault_frame = 60;
        cfg.fault_console = 1;
        SimResult res;
        CHECK(run_sim(cfg, res) == 0);
        for (unsigned i = 0; i < 2; ++i) {
            CHECK(res.consoles[i]->stopped);
            CHECK(res.consoles[i]->mismatch == 60u);
            CHECK(res.consoles[i]->report.frame == 60u);
            CHECK(res.consoles[i]->frame > 60u);
            CHECK(res.consoles[i]->frame <= 60u + GC_NET_CHECK_LAG);
        }
        CHECK(res.consoles[0]->report.differences == 1u);
    }

    // 4. Two consoles, 12-update one-way trip, lost checkpoint & verdict packets
    // still recover (both for matching checks and for a lost host stop verdict).
    {
        SimConfig cfg;
        cfg.drop_checkpoint_60_mask = 2u;
        cfg.drop_first_verdict_from = 1;
        cfg.drop_every = 11;
        SimResult res;
        CHECK(run_sim(cfg, res) == 0);
        for (unsigned i = 0; i < 2; ++i) {
            CHECK(res.consoles[i]->frame >= 240u);
            CHECK(res.waited_at_60[i] == 0u);
            CHECK(res.consoles[i]->comparisons >= 3u);
            CHECK(!res.consoles[i]->mismatch);
        }
    }
    {
        SimConfig cfg;
        cfg.fault_frame = 60;
        cfg.fault_console = 1;
        cfg.drop_first_verdict_from = 1;  // drop host's first stop verdict (status 2)
        SimResult res;
        CHECK(run_sim(cfg, res) == 0);
        for (unsigned i = 0; i < 2; ++i) {
            CHECK(res.consoles[i]->stopped);
            CHECK(res.consoles[i]->mismatch == 60u);
            CHECK(res.consoles[i]->report.frame == 60u);
            CHECK(res.consoles[i]->frame <= 60u + GC_NET_CHECK_LAG);
        }
    }

    // 5. Three consoles: matching checks with 12-update guest-to-guest trip
    // (6 updates each hop) pass 60 and 84 without waiting; delayed verdicts
    // wait at 84; a mismatch on guest 2 stops all three (including guest 1
    // after it matched host and moved on) and names 60; lost packets recover.
    {
        SimConfig cfg;
        cfg.consoles = 3;
        cfg.travel = 6;
        SimResult res;
        CHECK(run_sim(cfg, res) == 0);
        for (unsigned i = 0; i < 3; ++i) {
            CHECK(res.consoles[i]->frame >= 240u);
            CHECK(res.reached_61_without_60_verdict[i]);
            CHECK(res.waited_at_60[i] == 0u);
            CHECK(res.waited_at_84[i] == 0u);
            CHECK(res.total_check_waits[i] == 0u);
            CHECK(res.consoles[i]->comparisons >= 3u);
            CHECK(!res.consoles[i]->mismatch);
        }
    }
    {
        // Three consoles at update 84 with all inputs ready: Host must still
        // wait at 84 if only Guest 1's verdict has arrived, and unblock as
        // soon as Guest 2's verdict arrives.
        auto& host = fresh();
        auto& guest1 = fresh();
        auto& guest2 = fresh();
        gc_netplay* all[3] = {&host, &guest1, &guest2};
        for (unsigned i = 0; i < 3; ++i) {
            auto& c = *all[i];
            c.role = i ? GC_NET_GUEST : GC_NET_HOST;
            c.delay = 12;
            c.latency = 6;
            c.first = i;
            c.seats = 1;
            c.total = 3;
            c.links = i ? 1u : 2u;
            if (i) {
                host.peers[i - 1].first = i;
                host.peers[i - 1].seats = 1;
                host.peers[i - 1].session = c.peers[0].session = 300u + i;
                c.peers[0].seats = 2;
            }
        }
        uint8_t pkt[GC_NET_BYTES];
        for (unsigned i = 0; i < 3; ++i) {
            all[i]->frame = 60;
            gc_net_checkpoint(all[i], 0x12345678u);
            CHECK(!gc_net_check_blocks(all[i]));
        }
        // Exchange checkpoint digests (status 0) between host and both guests.
        for (unsigned i = 1; i < 3; ++i) {
            uint32_t sz = gc_net_encode(all[i], pkt);
            CHECK(gc_net_receive_from(&host, i - 1, pkt, sz));
            sz = gc_net_encode_for(&host, i - 1, pkt);
            CHECK(gc_net_receive(all[i], pkt, sz));
        }
        host.verdict = host.compared;  // host compared and sent its verdict
        CHECK(host.compared == 60u && guest1.compared == 60u && guest2.compared == 60u);
        // Only guest 1 sends its verdict back to host; guest 2's has not arrived yet.
        {
            uint32_t sz = gc_net_encode(&guest1, pkt);
            CHECK(gc_net_receive_from(&host, 0, pkt, sz));
            guest1.verdict = guest1.compared;
        }
        host.frame = 60u + GC_NET_CHECK_LAG - 1u;
        CHECK(!gc_net_check_blocks(&host));
        host.frame = 60u + GC_NET_CHECK_LAG;
        CHECK(host.peers[0].verdict == 60u && host.peers[1].verdict == 0u);
        CHECK(gc_net_check_blocks(&host));  // waits at 84 until guest 2's verdict arrives
        {
            uint32_t sz = gc_net_encode(&guest2, pkt);
            CHECK(gc_net_receive_from(&host, 1, pkt, sz));
            guest2.verdict = guest2.compared;
        }
        CHECK(host.peer_verdict == 60u);
        CHECK(!gc_net_check_blocks(&host));  // unblocks once every guest's verdict is in
    }
    {
        SimConfig cfg;
        cfg.consoles = 3;
        cfg.travel = 12;
        cfg.fault_frame = 60;
        cfg.fault_console = 2;  // guest 2 differs; host and guest 1 match
        cfg.drop_first_verdict_from = 1;  // drop host's first stop verdict too
        SimResult res;
        CHECK(run_sim(cfg, res) == 0);
        for (unsigned i = 0; i < 3; ++i) {
            CHECK(res.consoles[i]->stopped);
            CHECK(res.consoles[i]->mismatch == 60u);
            CHECK(res.consoles[i]->report.frame == 60u);
            CHECK(res.consoles[i]->frame >= 60u);
            CHECK(res.consoles[i]->frame <= 60u + GC_NET_CHECK_LAG);
        }
        // Host and Guest 1 matched locally and moved past 60 before Host's
        // stop verdict (verdict 2, retried after a drop) halted Guest 1 too.
        CHECK(res.consoles[0]->frame > 60u && res.consoles[1]->frame > 60u);
        CHECK(res.consoles[0]->report.differences == 1u);
    }
    {
        SimConfig cfg;
        cfg.consoles = 3;
        cfg.travel = 12;
        cfg.drop_checkpoint_60_mask = 4u;
        cfg.drop_first_verdict_from = 1;
        cfg.drop_every = 13;
        cfg.max_ticks = 900;
        SimResult res;
        CHECK(run_sim(cfg, res) == 0);
        for (unsigned i = 0; i < 3; ++i) {
            CHECK(res.consoles[i]->frame >= 240u);
            CHECK(res.waited_at_60[i] == 0u);
            CHECK(res.consoles[i]->comparisons >= 3u);
            CHECK(!res.consoles[i]->mismatch);
        }
    }
    return 0;
}

static int music_lane() {
    auto& console = fresh();
    console.dvd_queue = 0x80309e90;
    const uint32_t wake[8] = {0x7c0802a6, 0x386d9e90, 0x90010004, 0x9421fff8, 0x4bffcbc5};
    CHECK(gc_net_join_callback(wake, 0x80310000, console.dvd_queue));
    CHECK(!gc_net_join_callback(wake, 0x80310000, console.dvd_queue + 4));
    const uint32_t unrelated[8] = {0x4e800020, 0x386d9e90};
    CHECK(!gc_net_join_callback(unrelated, 0x80310000, console.dvd_queue));
    console.pending_read = 1;
    console.sampled = console.received = 1;
    console.local[1].reads = 1;
    CHECK(!gc_net_release_read(&console));
    console.remote[1].reads = 1;
    CHECK(gc_net_release_read(&console));

    // A seek into a media file can precede any read of its header.
    std::uint8_t fst[40] = {1};
    fst[11] = 2;
    fst[18] = 1;
    fst[22] = 2;
    for (const char* name : {"music.PDT", "track.adx", "sound.SsM", "sound.HPS",
                             "sound.ast", "sound.str", "song.idsp", "sound.dsp", "intro.H4M", "intro.thp"}) {
        std::memcpy(fst + 24, name, 10);
        CHECK(gc_net_media_file(fst, sizeof(fst), 352, 32, 0));
        CHECK(!gc_net_media_file(fst, sizeof(fst), 255, 32, 0));
        CHECK(!gc_net_media_file(fst, sizeof(fst), 768, 32, 0));
        CHECK(!gc_net_media_file(fst, sizeof(fst), 736, 64, 0));
        CHECK(!gc_net_media_file(fst, 33, 352, 32, 0));
    }
    fst[15] = 17;
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, 0));
    fst[15] = 0;
    fst[11] = 255;
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, 0));
    fst[11] = 2;
    std::memcpy(fst + 24, "level.arc", 10);
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, 0));
    /* .dat and .afs are shared unless the game is on the per-game list,
     * each for its own kind only. */
    std::memcpy(fst + 24, "level.DAT", 10);
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, 0));
    CHECK(gc_net_media_file(fst, sizeof(fst), 352, 32, GC_NET_LOCAL_DAT));
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, GC_NET_LOCAL_AFS));
    std::memcpy(fst + 24, "movie.AFS", 10);
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, 0));
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, GC_NET_LOCAL_DAT));
    CHECK(gc_net_media_file(fst, sizeof(fst), 352, 32, GC_NET_LOCAL_AFS));
    std::memcpy(fst + 24, "stage.bin", 10);
    gc_net_note_waiter(&console, 352, 32);
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, 0));
    CHECK(gc_net_take_waiter(&console, 352, 32));
    CHECK(!gc_net_take_waiter(&console, 352, 32));
    CHECK(!gc_net_media_file(fst, sizeof(fst), 352, 32, 0));
    return 0;
}

// Mario Party 6: a background load finishes on each console in its own
// time; it is released only on an update whose samples show it on both.
static int load_lane() {
    // The two counts in a read word are kept apart.
    const uint32_t word = gc_net_read_word(0x123456u, 7);
    CHECK(gc_net_reads_of(word) == 0x123456u && gc_net_loads_of(word) == 7);
    CHECK(gc_net_reads_of(gc_net_min_word(gc_net_read_word(5, 1), gc_net_read_word(9, 0))) == 5);
    CHECK(gc_net_loads_of(gc_net_min_word(gc_net_read_word(5, 1), gc_net_read_word(9, 0))) == 0);
    // The load count wraps: 0 is one past 255.
    CHECK(gc_net_loads_behind(255, 0) && !gc_net_loads_behind(0, 255));
    CHECK(gc_net_loads_of(gc_net_min_word(gc_net_read_word(1, 255), gc_net_read_word(1, 0))) == 255);

    auto& console = fresh();
    console.delay = 2;
    console.load_word = 0x80428888u;
    // Nothing finished yet.
    CHECK(gc_net_sample_input(&console));
    console.frame = 1;
    console.remote[1].reads = gc_net_read_word(0, 0);
    CHECK(!gc_net_release_load(&console));
    // This console finished; the other has not.
    console.loads_seen = 1;
    CHECK(gc_net_sample_input(&console));
    console.frame = console.sampled;
    console.remote[console.frame % GC_NET_WINDOW].reads = gc_net_read_word(0, 0);
    CHECK(!gc_net_release_load(&console));
    // Both finished at this update: release once.
    console.remote[console.frame % GC_NET_WINDOW].reads = gc_net_read_word(0, 1);
    CHECK(gc_net_release_load(&console));
    console.loads_released = 1;
    CHECK(!gc_net_release_load(&console));
    // Without a load word nothing is released.
    console.load_word = 0;
    console.loads_released = 0;
    CHECK(!gc_net_release_load(&console));
    return 0;
}

static int agreed_history() {
    auto& host = fresh();
    auto& guest = fresh();
    std::uint8_t pads[48] = {};
    gc_net_complete_read(&host, 1024, 32, 1);
    host.frame = guest.frame = 1;
    host.local[1].reads = guest.remote[1].reads = 1;
    gc_net_record(&host, pads);
    gc_net_record(&guest, pads);
    CHECK(host.recorded == 0 && host.history == guest.history);
    gc_net_complete_read(&guest, 1024, 32, 1);
    for (auto* play : {&host, &guest}) {
        gc_net_complete_read(play, 1056, 32768, 1);
        play->frame = 2;
        play->local[2].reads = play->remote[2].reads = gc_net_read_word(2, 1);
        gc_net_record(play, pads);
        CHECK(play->recorded == 2 && play->report.disc[0].frame == 2);
        CHECK(play->report.disc[1].offset == 1056);
    }
    CHECK(host.history == guest.history && host.read_hash == guest.read_hash);
    return 0;
}

static int queued_results() {
    auto& host = fresh();
    auto& guest = fresh();
    std::uint8_t pads[48] = {};
    const unsigned capacity = sizeof(host.results) / sizeof(host.results[0]);
    for (auto* play : {&host, &guest}) {
        for (unsigned index = 0; index < capacity; ++index)
            gc_net_complete_read(play, index * 32, 32, 1);
        play->frame = 1;
        play->local[1].reads = capacity;
        play->remote[1].reads = capacity - 1;
        gc_net_record(play, pads);
        CHECK(play->recorded == capacity - 1);
        gc_net_complete_read(play, capacity * 32, 32, play == &host ? 1 : 2);
        CHECK(!play->report.timeout);
        play->frame = 2;
        play->local[2].reads = play->remote[2].reads = capacity + 1;
        gc_net_record(play, pads);
        CHECK(play->recorded == capacity + 1);
        CHECK(play->report.disc[31].offset == (capacity - 1) * 32);
        CHECK(play->report.disc[0].offset == capacity * 32);
    }
    CHECK(host.history != guest.history && host.read_hash != guest.read_hash);

    // A full queue must stop the session instead of replacing an unchecked read.
    auto& full = fresh();
    for (unsigned index = 0; index <= capacity; ++index)
        gc_net_complete_read(&full, index * 32, 32, 1);
    CHECK(full.report.timeout == GC_NET_SOMEONE);
    CHECK(full.completed == capacity && full.results[0].offset == 0);
    return 0;
}

static int periodic_queue() {
    for (unsigned combined : {0u, 1u}) {
        auto& drained = fresh();
        auto& waiting = fresh();
        waiting.periodic_pushed = 1;
        for (auto* console : {&drained, &waiting}) {
            console->periodic_paced = 1;
            console->periodic_combined = combined;
            console->pending_read = 1;
            console->sampled = 2;
            console->received = 2;
        }

        // The sleeping game thread cannot drain the queue before the
        // second agreed sample releases the disc read.
        for (unsigned frame = 1; frame <= 2; ++frame) {
            for (auto* console : {&drained, &waiting}) {
                CHECK(gc_net_periodic_can_advance(console));
                console->local[frame].reads = frame - 1;
                console->remote[frame].reads = frame - 1;
                CHECK(gc_net_release_read(console) == (frame == 2));
                ++console->frame;
                gc_net_periodic_admit(console);
                if (!combined && console->periodic_ok) console->periodic_pushed = 1;
            }
            std::printf("Frame %u: drained %u, waiting %u\n", frame, drained.periodic_ok, waiting.periodic_ok);
            CHECK(drained.periodic_ok == 1 && waiting.periodic_ok == 1);
        }
        waiting.pending_read = 0;
        CHECK(!gc_net_periodic_can_advance(&waiting));
        waiting.periodic_pushed = 0;
        CHECK(gc_net_periodic_can_advance(&waiting));
    }
    return 0;
}

// Soulcalibur II's main loop stirs rand() until a retrace callback moves a flag.
static int random_stir() {
    constexpr uint32_t base = 0x80010000u;
    std::vector<uint8_t> text;
    auto put = [&](uint32_t word) {
        const uint32_t address = base + static_cast<uint32_t>(text.size());
        for (int shift = 24; shift >= 0; shift -= 8) text.push_back(static_cast<uint8_t>(word >> shift));
        return address;
    };
    auto call = [](uint32_t from, uint32_t to) { return 0x48000001u | ((to - from) & 0x03FFFFFCu); };
    auto find = [&]() { return riftwii::find_gc_random_stir({{base, text.data(), text.size()}}); };
    // rand(): lis r3,0x41c6; lwz r4,-0x7ab8(r13); addi r0,r3,0x4e6d; mullw r3,r4,r0;
    // addi r0,r3,0x3039; stw r0,-0x7ab8(r13); blr
    const uint32_t rand_fn = put(0x3C6041C6);
    for (uint32_t word : {0x808D8548u, 0x38034E6Du, 0x7C6401D6u, 0x38033039u, 0x900D8548u, 0x4E800020u}) put(word);
    const uint32_t stir = put(0x7C0802A6);  // mflr r0
    put(call(stir + 4, rand_fn));
    put(0x4E800020);
    const uint32_t other = put(0x4E800020);  // a function that draws nothing
    // A helper that returns at once, right before a function that does draw:
    // that call is the next function's, not the helper's.
    const uint32_t helper = put(0x4E800020);
    put(call(helper + 4, rand_fn));
    put(0x4E800020);
    // A helper whose draw an unconditional branch skips, and a stir that
    // reaches its draw through a conditional one, past an early return.
    const uint32_t skips = put(0x48000008);  // b +8
    put(call(skips + 4, rand_fn));
    put(0x4E800020);
    const uint32_t late = put(0x41820008);  // beq +8
    put(0x4E800020);
    put(call(late + 8, rand_fn));
    put(0x4E800020);
    // A draw behind a branch that only goes round: the scan must end.
    const uint32_t round = put(0x48000000);  // b .
    put(call(round + 4, rand_fn));
    put(0x4E800020);
    const std::size_t helpers_end = text.size();
    auto add_loop = [&](uint32_t callee) {
        put(0x881D0711);  // lbz r0,0x711(r29)
        put(0x7C190774);  // extsb r25,r0
        const uint32_t site = base + static_cast<uint32_t>(text.size());
        put(call(site, callee));
        for (uint32_t word : {0x881D0711u, 0x98010008u, 0x88010008u, 0x7C000774u, 0x7C00C800u}) put(word);
        put(0x4182FFE8);  // beq site
        return site;
    };
    const uint32_t late_site = add_loop(late);
    riftwii::GcRandomStir found = find();
    CHECK(found.branch == late_site + 24 && found.rand_word == 0xFFFF8548u);
    text.resize(helpers_end);
    const uint32_t site = add_loop(stir);
    found = find();
    CHECK(found.branch == site + 24 && found.wait == site + 4 && found.rand_word == 0xFFFF8548u);
    add_loop(other);  // a wait that stirs nothing is left alone
    found = find();
    CHECK(found.branch == site + 24);
    add_loop(helper);  // nor one whose helper only sits before a function that draws
    found = find();
    CHECK(found.branch == site + 24);
    add_loop(skips);  // nor one whose helper branches past its draw
    found = find();
    CHECK(found.branch == site + 24);
    add_loop(round);
    found = find();
    CHECK(found.branch == site + 24);
    add_loop(stir);  // two stirring loops: not unique
    CHECK(find().branch == 0);
    return 0;
}

// The memory card's results come at an update, or once the game has stood
// still for the card itself.
int card_results() {
    gc_netplay play{};
    CHECK(gc_net_card_due(&play, 0, 1, 0));  // before the first update
    play.thread = 0x80001000u;
    gc_net_card_done(&play, 0xFFFFFF00u);
    CHECK(!gc_net_card_due(&play, 0xFFFFFF00u, 1, 0) && !gc_net_card_due(&play, 0x100u, 1, 0));
    CHECK(!gc_net_card_due(&play, 0xFFFFFF00u + GC_NET_CARD_WAIT - 1u, 1, 0));
    CHECK(gc_net_card_due(&play, 0xFFFFFF00u + GC_NET_CARD_WAIT, 1, 0));
    CHECK(!gc_net_card_due(&play, 0xFFFFFF00u + GC_NET_CARD_WAIT, 0, 0));  // busy, not waiting
    CHECK(gc_net_card_due(&play, 0xFFFFFF00u + GC_NET_SECOND, 0, 0));
    CHECK(!gc_net_card_due(&play, 0xFFFFFF00u + 2 * GC_NET_SECOND, 1, 1));  // the drive reads
    play.card_wanted = 1;  // the next update waits for it
    CHECK(gc_net_card_due(&play, 0x100u, 1, 0));
    gc_net_card_done(&play, 0x200u);
    CHECK(!gc_net_card_due(&play, 0x300u, 1, 0));
    play.stopped = 1;
    CHECK(gc_net_card_due(&play, 0x300u, 1, 0));
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "periodic-queue") == 0) return periodic_queue();
    CHECK(card_results() == 0);
    CHECK(random_stir() == 0);
    CHECK(agreed_history() == 0);
    CHECK(queued_results() == 0);
    CHECK(music_lane() == 0);
    CHECK(load_lane() == 0);
    CHECK(session({1, 0}) == 0);
    CHECK(session({2, 2}) == 0);
    CHECK(session({1, 1, 1, 1}) == 0);
    CHECK(session({0, 2, 0, 2}) == 0);
    CHECK(delayed_checks() == 0);
    static_assert(GC_NET_INPUT != GC_NET_HELLO && GC_NET_INPUT != GC_NET_ETHERNET);
    static_assert(GC_NET_INPUT == 3 && GC_NET_SETUP != GC_NET_INPUT);
    CHECK(gc_net_latency(500000, 1500000) == 2);
    // A reply 0.4 seconds late still gives a delay the host accepts.
    CHECK(gc_net_latency(1500000, 24300000) == GC_NET_DELAY_MAX);
    for (unsigned latency = 1; latency <= 12; ++latency) {
        gc_netplay& sender = fresh();
        sender.latency = latency;
        sender.delay = gc_net_delay(latency, GC_NET_SLACK_DEFAULT);
        const unsigned period = gc_net_period(sender.delay, latency);
        const unsigned spare = sender.delay > latency ? sender.delay - latency : 0;
        CHECK(period == 1 + spare / 3);
        /* Two thirds of the spare frames stay free for a late packet. */
        CHECK(3 * (period - 1) <= spare);
        unsigned packets = 0;
        for (unsigned frame = 1; frame <= 121; ++frame) {
            CHECK(gc_net_sample_input(&sender));
            if (gc_net_due(&sender, 0)) {
                ++packets;
                sender.advertised = sender.ack = sender.sampled;
            }
            CHECK(sender.sampled - sender.advertised <= period - 1);
        }
        CHECK(packets == 1 + 120 / period);
        sender.live.data[0] = 1;
        CHECK(gc_net_sample_input(&sender));
        /* A changed button goes at once when no spare frame is left to wait in. */
        if (period == 1 || sender.delay <= latency + 1) CHECK(gc_net_due(&sender, 0));
    }
    for (unsigned previous : {4u, 5u}) {
        unsigned next = previous + 1;
        for (unsigned sample = 1; sample <= 100; ++sample) {
            unsigned first;
            const auto count = gc_net_targets(sample, 50, previous, 9 - previous, &first);
            CHECK(first == next);
            if (sample == 50) CHECK(count == (previous == 4 ? 2 : 0));
            next += count;
        }
        CHECK(next == 101 + 9 - previous);
    }
    for (unsigned players = 2; players <= 4; ++players) {
        gc_net_judge judge{};
        judge.frame = 60;
        gc_net_digest digest{};
        CHECK(!gc_net_vote(&judge, players, 1, 120, &digest));
        for (unsigned player = 1; player <= players; ++player) {
            if (player == players) digest.random[2] = 1;
            CHECK(gc_net_vote(&judge, players, player, 60, &digest) == (player == players));
            CHECK(!gc_net_vote(&judge, players, player, 60, &digest));
        }
        CHECK(judge.differences == 4);
    }
    gc_netplay& stalled = fresh();
    stalled.role = GC_NET_HOST;
    CHECK(!gc_net_wait(&stalled, GC_NET_SECOND / 2) && stalled.report.waiting == 2);
    CHECK(!gc_net_wait(&stalled, 3 * GC_NET_SECOND));
    CHECK(gc_net_wait(&stalled, GC_NET_TIMEOUT) && stalled.report.timeout == 2);
    // With three guests, the stall names the console whose input is
    // missing: its first seat as a player number, not always player 2.
    gc_netplay& group = fresh();
    group.role = GC_NET_HOST;
    group.links = 3;
    group.frame = 40;
    group.peers[0].first = 1;
    group.peers[0].seats = 1;
    group.peers[0].received = 41;
    group.peers[1].first = 2;
    group.peers[1].seats = 2;
    group.peers[1].received = 40;
    group.peers[2].seats = 0;
    group.peers[2].received = 40;
    CHECK(gc_net_missing_player(&group) == 3);
    CHECK(!gc_net_wait(&group, GC_NET_SECOND / 2) && group.report.waiting == 3);
    CHECK(gc_net_wait(&group, GC_NET_TIMEOUT) && group.report.timeout == 3);
    // A watching console has no player number to give.
    group.peers[1].received = 41;
    CHECK(gc_net_missing_player(&group) == GC_NET_SOMEONE);
    // Every input in: the wait is for a check, so nobody is named.
    group.peers[2].received = 41;
    CHECK(gc_net_missing_player(&group) == GC_NET_SOMEONE);
    gc_netplay& late = fresh();
    late.role = GC_NET_GUEST;
    late.delay = 2;
    late.frame = 17;
    late.received = late.sampled = 21;
    // Consecutive chunks have a fixed deadline even if storage on one
    // console takes longer. Never release the same chunk a second time.
    late.issued = 512;
    late.direct_stream = 1;
    late.finished = 511;
    late.trace[511] = {16, 1024, 4096, 16, 17};
    late.trace[0] = {17, 5120, 4064, UINT32_MAX, UINT32_MAX};
    CHECK(!gc_net_ready(&late) && !gc_net_release_read(&late));
    late.direct_stream = 0;
    CHECK(gc_net_ready(&late) && !gc_net_release_read(&late));
    late.direct_stream = 1;
    late.trace[0].offset = 5152;
    CHECK(gc_net_ready(&late) && !gc_net_release_read(&late));
    late.trace[0].offset = 5120;
    late.finished = late.issued;
    late.pending_read = 1;
    CHECK(gc_net_ready(&late) && gc_net_release_read(&late));
    late.trace[0].delivery = 17;
    late.pending_read = 0;
    CHECK(gc_net_ready(&late) && !gc_net_release_read(&late));

    // A completion is given to the game at update 18 only once both
    // consoles' inputs for 18 count it as finished.
    late.local[18].reads = 1;
    CHECK(gc_net_ready(&late) && !gc_net_release_read(&late));
    late.remote[18].reads = 1;
    CHECK(gc_net_release_read(&late));
    late.held_frame = 18;
    CHECK(!gc_net_release_read(&late) && gc_net_ready(&late));
    late.held_frame = 0;
    late.completed = 1;
    CHECK(!gc_net_release_read(&late));
    late.completed = 0;
    late.received = 17;
    CHECK(!gc_net_ready(&late) && !gc_net_release_read(&late));
    late.received = 21;
    // Two consoles finishing reads at different times, in either order,
    // release the same completions on the same updates, never before
    // both counted them, and one at a time in issue order.
    for (unsigned order = 0; order < 2; ++order) {
        gc_netplay& left = fresh();
        gc_netplay& right = fresh();
        unsigned fast = 0, slow = 0, released_at[64] = {};
        for (unsigned update = 1; update < GC_NET_WINDOW && left.completed < 40; ++update) {
            if (update % 2 == 0) ++fast;
            if (update % 7 == 0) slow += 3;
            if (slow > fast) slow = fast;
            const unsigned left_count = order ? slow : fast;
            const unsigned right_count = order ? fast : slow;
            left.local[update].reads = right.remote[update].reads = left_count;
            left.remote[update].reads = right.local[update].reads = right_count;
            left.received = left.sampled = right.received = right.sampled = update;
            const int left_release = gc_net_release_read(&left);
            const int right_release = gc_net_release_read(&right);
            CHECK(left_release == right_release);
            if (left_release) {
                CHECK(left.completed < left_count && left.completed < right_count);
                released_at[left.completed % 64] = update;
                ++left.completed;
                ++right.completed;
            }
            left.frame = right.frame = update;
        }
        CHECK(left.completed >= 10);
        for (unsigned index = 1; index < left.completed && index < 64; ++index)
            CHECK(released_at[index] > released_at[index - 1]);
    }
    gc_netplay& on_time = fresh();
    on_time.frame = 17;
    gc_net_read(&on_time, 1024, 512, 1);
    late.frame = 18;  // the same read given to the game one update later
    gc_net_read(&late, 1024, 512, 1);
    CHECK(late.read_hash != on_time.read_hash && late.history != on_time.history);
    // The same read at the same update, finished on one console and
    // failed on the other: the games got different data.
    gc_netplay& worked = fresh();
    gc_netplay& failed = fresh();
    worked.frame = failed.frame = 17;
    gc_net_read(&worked, 1024, 512, 1);
    gc_net_read(&failed, 1024, 512, 2);
    CHECK(worked.read_hash != failed.read_hash && worked.history != failed.history);
    gc_netplay& host = fresh();
    gc_netplay& guest = fresh();
    host.role = GC_NET_HOST;
    guest.role = GC_NET_GUEST;
    host.delay = guest.delay = 4;
    uint8_t packet[GC_NET_BYTES];
    CHECK(gc_net_sample_input(&host));
    CHECK(!gc_net_ready(&host));
    CHECK(!gc_net_release_read(&host));
    CHECK(gc_net_encode(&host, packet) == 33);
    for (unsigned size = 0; size < 33; ++size) CHECK(!gc_net_receive(&guest, packet, size));
    for (unsigned field : {0u, 4u, 5u, 7u, 8u, 12u, 16u, 20u, 28u, 29u, 30u, 31u, 32u}) {
        packet[field] ^= 0xff;
        CHECK(!gc_net_receive(&guest, packet, 33));
        packet[field] ^= 0xff;
    }
    CHECK(!guest.received);
    host.available = 1;
    host.live.data[1] = 8;
    guest.live.data[2] = 84;
    CHECK(gc_net_sample_input(&guest));
    for (unsigned frame = 1; frame <= 600; ++frame) {
        if (frame > 1) {
            CHECK(gc_net_sample_input(&host));
            CHECK(gc_net_sample_input(&guest));
        }
        if (gc_net_due(&host, 0) || !gc_net_ready(&guest)) {
            unsigned size = gc_net_encode(&host, packet);
            CHECK((packet[30] & 31) == host.sampled - host.ack);
            // Drop one batch and retry on the worker's timeout.
            if (frame == 5) {
                host.advertised = host.sampled;
                CHECK(guest.received < host.sampled);  // the dropped samples are missing
                CHECK(gc_net_due(&host, (gc_net_period(host.delay, host.latency) + 3) * 1012500u));  // the repeat timer
                size = gc_net_encode(&host, packet);
            }
            CHECK(gc_net_receive(&guest, packet, size));
            CHECK(gc_net_receive(&guest, packet, size));
            host.advertised = host.sampled;
            size = gc_net_encode(&guest, packet);
            CHECK(gc_net_receive(&host, packet, size));
        }
        if (frame == 2) {
            // A read finished on the host alone is not given to either game.
            guest.pending_read = 1;
            CHECK(!gc_net_release_read(&guest) && !gc_net_release_read(&host));
            guest.pending_read = 0;
        }
        CHECK(gc_net_ready(&host) && gc_net_ready(&guest));
        host.frame = guest.frame = frame;
        uint8_t left[48], right[48];
        gc_net_pads(&host, left);
        gc_net_pads(&guest, right);
        CHECK(std::memcmp(left, right, 48) == 0);
        if (frame >= 6) CHECK(left[1] == 8 && left[14] == 84);
        if (frame % 60 == 0) {
            gc_net_checkpoint(&host, frame);
            gc_net_checkpoint(&guest, frame == 120 ? 0 : frame);
        }
    }
    CHECK(host.mismatch == 120 && guest.mismatch == 120 && host.comparisons == 9);
    CHECK(gc_net_due(&host, 0));
    CHECK(gc_net_due(&host, 20250000));
    CHECK(gc_net_encode(&host, packet) == 64);
    gc_netplay& full = fresh();
    gc_netplay& receiver = fresh();
    full.role = GC_NET_HOST;
    receiver.role = GC_NET_GUEST;
    full.delay = receiver.delay = 1;
    for (unsigned index = 1; index < GC_NET_WINDOW - 1; ++index) {
        std::memset(full.live.data, index, 10);
        full.available = index;
        CHECK(gc_net_sample_input(&full));
    }
    CHECK(!gc_net_sample_input(&full));
    const unsigned size = gc_net_encode(&full, packet);
    CHECK(size < GC_NET_BYTES && packet[30] == GC_NET_BATCH);
    for (unsigned length = 32; length < size; ++length) {
        packet[6] = (length - 8) >> 8;
        packet[7] = length - 8;
        CHECK(!gc_net_receive(&receiver, packet, length));
        CHECK(!receiver.received);
    }
    CHECK(gc_net_receive(&receiver, packet, gc_net_encode(&full, packet)));
    CHECK(receiver.received == GC_NET_BATCH);
    CHECK(receiver.remote[15].reads == 14 && receiver.remote[15].pad.data[9] == 14);

    // Pure word resolution: small-data displacements resolve via r13, while
    // already-resolved RAM addresses (such as mt[0]) pass through unchanged.
    CHECK(gc_net_resolve_word(0, 0x80335000u) == 0);
    CHECK(gc_net_resolve_word(static_cast<uint32_t>(-0x5fe8), 0x80335000u) == 0x8032f018u);
    CHECK(gc_net_resolve_word(0x0100u, 0x80335000u) == 0x80335100u);
    CHECK(gc_net_resolve_word(0x0101u, 0x80335000u) == 0);
    CHECK(gc_net_resolve_word(static_cast<uint32_t>(-0x5fe8), 0x80004000u) == 0);
    CHECK(gc_net_resolve_word(0x8032f700u, 0x80335000u) == 0x8032f700u);
    CHECK(gc_net_resolve_word(0x81800000u, 0x80335000u) == 0);

    // Gate admission: callback paths gated at VIWaitForRetrace bind to the
    // game thread and stay closed to interrupts and secondary threads.
    {
        gc_netplay& gate = fresh();
        gate.retrace_gate = 1;
        CHECK(!gc_net_frame_gate(&gate, 0x00008000u, 0x80400000u, 0));
        CHECK(!gc_net_frame_gate(&gate, 0x00000000u, 0x80400000u, 1));
        CHECK(!gc_net_frame_gate(&gate, 0x00008000u, 0u, 1));
        CHECK(gc_net_frame_gate(&gate, 0x00008000u, 0x80400000u, 1));
        gate.thread = 0x80400000u;
        CHECK(gc_net_frame_gate(&gate, 0x00008000u, 0x80400000u, 1));
        CHECK(!gc_net_frame_gate(&gate, 0x00008000u, 0x80500000u, 1));

        gc_netplay& sdk = fresh();
        sdk.sdk_input = 1;
        CHECK(gc_net_frame_gate(&sdk, 0x00008000u, 0x80400000u, 0));
        CHECK(!gc_net_frame_gate(&sdk, 0x00008000u, 0x80400000u, 1));
        // Interrupt PADRead switches sdk_input to wait at VIWaitForRetrace instead.
        CHECK(!gc_net_frame_gate(&sdk, 0x00000000u, 0x80400000u, 0));
        CHECK(sdk.interrupt_sampler == 1);
        CHECK(!gc_net_frame_gate(&sdk, 0x00008000u, 0x80400000u, 0));
        CHECK(gc_net_frame_gate(&sdk, 0x00008000u, 0x80400000u, 1));
        sdk.thread = 0x80400000u;
        CHECK(!gc_net_frame_gate(&sdk, 0x00008000u, 0x80500000u, 1));

        gc_netplay& direct = fresh();
        CHECK(!gc_net_frame_gate(&direct, 0x00008000u, 0x80400000u, 0));
        CHECK(gc_net_frame_gate(&direct, 0x00008000u, 0x80400000u, 1));
    }

    // PowerPC finder tests on synthetic big-endian code sections.
    {
        auto push_be32 = [](std::vector<uint8_t>& out, uint32_t w) {
            out.push_back(static_cast<uint8_t>(w >> 24));
            out.push_back(static_cast<uint8_t>(w >> 16));
            out.push_back(static_cast<uint8_t>(w >> 8));
            out.push_back(static_cast<uint8_t>(w));
        };
        auto branch_insn = [](uint32_t from, uint32_t to, bool link) -> uint32_t {
            return 0x48000000u | ((to - from) & 0x03FFFFFCu) | (link ? 1u : 0u);
        };
        constexpr uint32_t kBase = 0x80004000u;
        std::vector<uint8_t> code;
        auto emit = [&](uint32_t w) {
            uint32_t addr = kBase + static_cast<uint32_t>(code.size());
            push_be32(code, w);
            return addr;
        };

        // 0x80004000: OSDisableInterrupts, OSRestoreInterrupts, OSSleepThread, PADRead
        const uint32_t fn_disable = emit(0x4E800020u);
        const uint32_t fn_restore = emit(0x4E800020u);
        const uint32_t fn_sleep = emit(0x4E800020u);
        const uint32_t fn_pad_read = emit(0x4E800020u);

        // VIWaitForRetrace: bl disable; bl sleep; bl restore; blr
        const uint32_t fn_vi_wait = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_sleep, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x4E800020u);

        // DVDRead (Strikers SDK shape): cmplwi r3,10; cmplwi r3,3; addi r3,r13,-0x4a40; bl sleep; b loop; bl restore
        const uint32_t loop_top = emit(0x2C03000Au);
        emit(0x2C030003u);
        emit(0x386DB5C0u);  // addi r3, r13, -0x4a40
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_sleep, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), loop_top, false));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x4E800020u);

        // VISetPostRetraceCallback: mr r30,r3; lwz r31,-0x4820(r13); bl disable; stw r30,-0x4820(r13); bl restore; mr r3,r31; blr
        const uint32_t fn_set_post = emit(0x7C7E1B78u);
        emit(0x83EDB7E0u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(0x93CDB7E0u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x7FE3FB78u);
        emit(0x4E800020u);

        // Unrelated VI callback (does not call PADRead)
        const uint32_t fn_other_cb = emit(0x4E800020u);
        // Helper called by pad callback
        const uint32_t fn_pad_helper = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_pad_read, true));
        emit(0x4E800020u);
        // Retrace pad callback -> calls fn_pad_helper
        const uint32_t fn_pad_cb = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_pad_helper, true));
        emit(0x4E800020u);

        // Caller registering both fn_other_cb and fn_pad_cb via VISetPostRetraceCallback
        emit(0x3C600000u | ((fn_other_cb + 0x8000u) >> 16));
        emit(0x38630000u | (fn_other_cb & 0xFFFFu));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_set_post, true));
        emit(0x3C600000u | ((fn_pad_cb + 0x8000u) >> 16));
        const uint32_t reg_site = emit(0x38630000u | (fn_pad_cb & 0xFFFFu));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_set_post, true));
        emit(0x4E800020u);

        // Mersenne Twister init_genrand (1812433253 = 0x6C078965, mt[0] = 0x8032F700, mti = -0x5fe8(r13))
        emit(0x3CA08033u);  // lis r5, 0x8033
        emit(0x38800001u);  // li r4, 1
        emit(0x38E5F700u);  // addi r7, r5, -0x900 -> 0x8032F700
        emit(0x3CC06C08u);  // lis r6, 0x6c08
        emit(0x90670000u);  // stw r3, 0(r7)
        emit(0x38068965u);  // addi r0, r6, -0x769b -> 0x6c078965
        emit(0x908DA018u);  // stw r4, -0x5fe8(r13)
        emit(0x4E800020u);

        const std::vector<riftwii::CodeRange> ranges{riftwii::CodeRange{kBase, code.data(), code.size()}};
        CHECK(riftwii::find_gc_os_restore_interrupts(ranges, fn_vi_wait) == fn_restore);
        CHECK(riftwii::find_gc_dvd_queue_fallback(ranges, fn_sleep, fn_restore) == static_cast<uint32_t>(-0x4a40));
        const riftwii::GcNetCallbackMatch cb_match =
            riftwii::find_gc_pad_callback(ranges, fn_pad_read, fn_disable, fn_restore, 0);
        CHECK(cb_match.callback == fn_pad_cb);
        CHECK(cb_match.setter == fn_set_post);
        CHECK(cb_match.registrations.size() == 1 && cb_match.registrations[0] == reg_site);
        // Branch straight to the return, skipping the helper call.
        code[fn_pad_cb - kBase] = 0x48;
        code[fn_pad_cb - kBase + 1] = 0;
        code[fn_pad_cb - kBase + 2] = 0;
        code[fn_pad_cb - kBase + 3] = 8;
        CHECK(!riftwii::find_gc_pad_callback(ranges, fn_pad_read, fn_disable, fn_restore, 0).callback);
        const riftwii::GcMersenneTwister mt = riftwii::find_gc_mersenne_twister(ranges);
        CHECK(mt.mti == static_cast<uint32_t>(-0x5fe8));
        CHECK(mt.mt == 0x8032F700u);
    }
    {
        // The callback load is consumed by the game's own store before the
        // setter call: rejecting the registration keeps that store's value.
        auto push_be32 = [](std::vector<uint8_t>& out, uint32_t w) {
            out.push_back(static_cast<uint8_t>(w >> 24));
            out.push_back(static_cast<uint8_t>(w >> 16));
            out.push_back(static_cast<uint8_t>(w >> 8));
            out.push_back(static_cast<uint8_t>(w));
        };
        auto branch_insn = [](uint32_t from, uint32_t to, bool link) -> uint32_t {
            return 0x48000000u | ((to - from) & 0x03FFFFFCu) | (link ? 1u : 0u);
        };
        constexpr uint32_t kBase = 0x80018000u;
        std::vector<uint8_t> code;
        auto emit = [&](uint32_t w) {
            const uint32_t addr = kBase + static_cast<uint32_t>(code.size());
            push_be32(code, w);
            return addr;
        };
        const uint32_t fn_disable = emit(0x4E800020u);
        const uint32_t fn_restore = emit(0x4E800020u);
        const uint32_t fn_pad_read = emit(0x4E800020u);
        // VISetPostRetraceCallback setter shape.
        const uint32_t fn_set = emit(0x7C7E1B78u);  // mr r30,r3
        emit(0x83EDB7E0u);                          // lwz r31,-0x4820(r13)
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(0x93CDB7E0u);                          // stw r30,-0x4820(r13)
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x7FE3FB78u);                          // mr r3,r31
        emit(0x4E800020u);
        const uint32_t fn_pad_cb = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_pad_read, true));
        emit(0x4E800020u);
        // Load the callback into r3, save it through r13, then call the setter.
        emit(0x3C600000u | ((fn_pad_cb + 0x8000u) >> 16));
        emit(0x38630000u | (fn_pad_cb & 0xFFFFu));
        emit(0x906D1234u);  // stw r3, 0x1234(r13): another consumer of r3
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_set, true));
        emit(0x4E800020u);
        const std::vector<riftwii::CodeRange> ranges{riftwii::CodeRange{kBase, code.data(), code.size()}};
        const riftwii::GcNetCallbackMatch rejected =
            riftwii::find_gc_pad_callback(ranges, fn_pad_read, fn_disable, fn_restore, 0);
        CHECK(rejected.callback == 0);
        CHECK(rejected.registrations.empty());
    }

    {
        // A retrace wait, a getter for its counter, and a game loop with
        // its own saved copy. Only the last of the three may be changed.
        constexpr uint32_t base = 0x80010000;
        std::vector<uint8_t> text(44);
        auto put = [&](unsigned offset, uint32_t word) {
            for (unsigned byte = 0; byte < 4; ++byte)
                text[offset + byte] = static_cast<uint8_t>(word >> (24 - byte * 8));
        };
        put(24, 0x83CD8120);
        put(40, 0x800D8120);
        text.resize(52);
        put(44, 0x806D8120);
        put(48, 0x4E800020);
        auto add_loop = [&]() {
            const auto offset = static_cast<unsigned>(text.size());
            text.resize(offset + 36);
            put(offset, 0x48000001 | ((44 - offset) & 0x03FFFFFC));
            put(offset + 4, 0x800D9010);
            put(offset + 8, 0x7C7D1B78);
            put(offset + 12, 0x7C030000);
            put(offset + 16, 0x40A2000C);
            put(offset + 20, 0x48000001 | ((0u - offset - 20) & 0x03FFFFFC));
            put(offset + 24, 0x3BBD0001);
            put(offset + 28, 0x7FE3FB78);
            put(offset + 32, 0x93AD9010);
        };
        auto find_update = [&]() {
            return riftwii::find_gc_retrace_update({{base, text.data(), text.size()}}, base);
        };
        add_loop();
        CHECK(find_update() == base + 52);
        put(44, 0x806D8124);
        CHECK(find_update() == 0);
        put(44, 0x806D8120);
        put(84, 0x93AD9014);
        CHECK(find_update() == 0);
        put(84, 0x93AD9010);
        add_loop();
        CHECK(find_update() == 0);
    }

    // PADSetSamplingCallback + genrand_int32 (0x9908B0DF) test.
    {
        auto push_be32 = [](std::vector<uint8_t>& out, uint32_t w) {
            out.push_back(static_cast<uint8_t>(w >> 24));
            out.push_back(static_cast<uint8_t>(w >> 16));
            out.push_back(static_cast<uint8_t>(w >> 8));
            out.push_back(static_cast<uint8_t>(w));
        };
        auto branch_insn = [](uint32_t from, uint32_t to, bool link) -> uint32_t {
            return 0x48000000u | ((to - from) & 0x03FFFFFCu) | (link ? 1u : 0u);
        };
        constexpr uint32_t kBase = 0x80010000u;
        std::vector<uint8_t> code;
        auto emit = [&](uint32_t w) {
            uint32_t addr = kBase + static_cast<uint32_t>(code.size());
            push_be32(code, w);
            return addr;
        };
        const uint32_t fn_unreg = emit(0x4E800020u);
        const uint32_t fn_reg = emit(0x4E800020u);
        const uint32_t fn_pad_read = emit(0x4E800020u);
        const uint32_t fn_sampling = emit(0x4E800020u);

        // PADSetSamplingCallback(cb): lwz r31,-0x4860(r13); stw r3,-0x4860(r13); lis/addi SamplingHandler; bl unreg/reg; mr r3,r31; blr
        const uint32_t fn_set_samp = emit(0x83EDB7A0u);
        emit(0x906DB7A0u);
        emit(0x3C600000u | ((fn_sampling + 0x8000u) >> 16));
        emit(0x38630000u | (fn_sampling & 0xFFFFu));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_unreg, true));
        emit(0x3C600000u | ((fn_sampling + 0x8000u) >> 16));
        emit(0x38630000u | (fn_sampling & 0xFFFFu));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_reg, true));
        emit(0x7FE3FB78u);
        emit(0x4E800020u);

        const uint32_t fn_vblank_pad = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_pad_read, true));
        emit(0x4E800020u);

        emit(0x3C600000u | ((fn_vblank_pad + 0x8000u) >> 16));
        const uint32_t samp_reg_site = emit(0x38630000u | (fn_vblank_pad & 0xFFFFu));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_set_samp, true));
        emit(0x4E800020u);

        // genrand_int32 with 0x9908B0DF, 624, mti at -0x5fe0(r13)
        emit(0x800DA020u);  // lwz r0, -0x5fe0(r13)
        emit(0x2C000270u);  // cmpwi r0, 624
        emit(0x3C809909u);  // lis r4, -0x66f7 (0x9909)
        emit(0x3884B0DFu);  // addi r4, r4, -0x4f21 (0xb0df) -> 0x9908b0df
        emit(0x4E800020u);

        const std::vector<riftwii::CodeRange> ranges{riftwii::CodeRange{kBase, code.data(), code.size()}};
        const riftwii::GcNetCallbackMatch cb_match =
            riftwii::find_gc_pad_callback(ranges, fn_pad_read, 0, 0, fn_sampling);
        CHECK(cb_match.callback == fn_vblank_pad);
        CHECK(cb_match.setter == fn_set_samp);
        CHECK(cb_match.registrations.size() == 1 && cb_match.registrations[0] == samp_reg_site);
        const riftwii::GcMersenneTwister mt = riftwii::find_gc_mersenne_twister(ranges);
        CHECK(mt.mti == static_cast<uint32_t>(-0x5fe0));
    }
    {
        // SDK linked before game code (Mario Kart: Double Dash!! layout):
        // game callers after the SDK must see the shared clock, not local mftb.
        const uint32_t set_alarm = 0x800e667cu;
        const uint32_t text_end = 0x80315fb0u;
        const std::vector<uint32_t> mkdd_anchors = {
            0x800aac5cu,  // DVDLowRead (before set_alarm)
            0x800ec33cu,  // OSGetTime
            0x800ed930u,  // PADRead
            0x800eff3cu,  // SIProbe
        };
        const uint32_t sdk_end = riftwii::compute_gc_net_sdk_end(set_alarm, text_end, mkdd_anchors);
        CHECK(sdk_end == 0x800eff3cu + 0x2000u);
        CHECK(sdk_end < 0x8013d484u);  // SceneTitle::demo
        CHECK(sdk_end < 0x80151760u);  // SequenceInfo::setRandomSeed

        // SDK linked near the end of .text (Mario Party 6 / Strikers layouts):
        const uint32_t mp6_end = riftwii::compute_gc_net_sdk_end(
            0x800984f0u, 0x80213974u, {0x800a065cu, 0x800aae60u, 0x800bf494u, 0x800c2b70u});
        CHECK(mp6_end == 0x800c2b70u + 0x2000u);
        CHECK(mp6_end < 0x800ca864u);

        // Clamping to text_end and ignoring runtime/blob addresses above text_end:
        const uint32_t clamped = riftwii::compute_gc_net_sdk_end(
            0x800b4fa0u, 0x800d8000u, {0x800d7298u, 0x817fe1a0u});
        CHECK(clamped == 0x800d8000u);
        CHECK(riftwii::compute_gc_net_sdk_end(0, text_end, mkdd_anchors) == text_end);
        CHECK(riftwii::compute_gc_net_sdk_end(set_alarm, set_alarm, mkdd_anchors) == set_alarm);
    }
    {
        // PADReset signature finder: picks PADReset over PADRecalibrate and PADInit.
        auto push_be32 = [](std::vector<uint8_t>& out, uint32_t w) {
            out.push_back(static_cast<uint8_t>(w >> 24));
            out.push_back(static_cast<uint8_t>(w >> 16));
            out.push_back(static_cast<uint8_t>(w >> 8));
            out.push_back(static_cast<uint8_t>(w));
        };
        auto branch_insn = [](uint32_t from, uint32_t to, bool link) -> uint32_t {
            return 0x48000000u | ((to - from) & 0x03FFFFFCu) | (link ? 1u : 0u);
        };
        constexpr uint32_t kBase = 0x8001c000u;
        constexpr int32_t kEnabledDisp = -0x7a44;  // 0x85bc
        const uint16_t disp = static_cast<uint16_t>(kEnabledDisp & 0xFFFF);
        std::vector<uint8_t> code;
        auto emit = [&](uint32_t w) {
            const uint32_t addr = kBase + static_cast<uint32_t>(code.size());
            push_be32(code, w);
            return addr;
        };
        const uint32_t fn_disable = emit(0x4E800020u);
        const uint32_t fn_restore = emit(0x4E800020u);
        const uint32_t fn_si_disable = emit(0x4E800020u);
        const uint32_t fn_os_ver = emit(0x4E800020u);

        // PADReset(u32 mask): OSDisableInterrupts, lwz/andc/stw EnabledBits, cmplwi r0,4,
        // SIDisablePolling, cmpwi r0,32, OSRestoreInterrupts, li r3,1, blr.
        const uint32_t fn_pad_reset = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(0x80AD0000u | disp);  // lwz r5, disp(r13)
        emit(0x7CA4F078u);         // andc r4, r5, r30
        emit(0x28000004u);         // cmplwi r0, 4
        emit(0x908D0000u | disp);  // stw r4, disp(r13)
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_si_disable, true));
        emit(0x2C000020u);         // cmpwi r0, 32
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x38600001u);         // li r3, 1
        emit(0x4E800020u);

        // PADRecalibrate(u32 mask): same shape, except reads 0x800030E3 instead of Spec == 4.
        emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(0x880430E3u);         // lbz r0, 0x30e3(r4)
        emit(0x80AD0000u | disp);
        emit(0x7CA4F078u);
        emit(0x908D0000u | disp);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_si_disable, true));
        emit(0x2C000020u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x38600001u);
        emit(0x4E800020u);

        // PADInit(): calls OSRegisterVersion before an inlined PADReset.
        emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_os_ver, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(0x80AD0000u | disp);
        emit(0x7CA4F078u);
        emit(0x28000004u);
        emit(0x908D0000u | disp);
        emit(0x2C000020u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x38600001u);
        emit(0x4E800020u);

        const uint32_t fn_pad_read = emit(0x4E800020u);

        const std::vector<riftwii::CodeRange> ranges{riftwii::CodeRange{kBase, code.data(), code.size()}};
        CHECK(riftwii::find_gc_pad_reset(ranges, fn_pad_read, kEnabledDisp, fn_disable, fn_restore) == fn_pad_reset);
        CHECK(riftwii::find_gc_pad_reset(ranges, fn_pad_read, 0, fn_disable, fn_restore) == 0);
        CHECK(riftwii::find_gc_pad_reset(ranges, fn_pad_read, kEnabledDisp, 0, fn_restore) == 0);
    }
    {
        // One-shot local PADReset mask: waits while resetting, fires once on NO_CONTROLLER,
        // and never fires for ports already enabled in EnabledBits.
        auto& console = fresh();
        console.seats = 1;
        console.pad_reset = 0x8001cb64u;
        uint8_t status[48]{};
        status[10] = 0xfe;  // PAD_ERR_NOT_READY (PADInit reset in flight)
        CHECK(gc_net_pad_reset_mask(&console, 0, status) == 0);
        status[10] = 0xff;  // PAD_ERR_NO_CONTROLLER
        CHECK(gc_net_pad_reset_mask(&console, 0, status) == 0x80000000u);
        // Second call does not repeat the reset.
        CHECK(gc_net_pad_reset_mask(&console, 0, status) == 0);

        // Two local seats: port 0 already enabled, only port 1 needs a reset.
        auto& two = fresh();
        two.seats = 2;
        two.pad_reset = 0x8001cb64u;
        uint8_t status2[48]{};
        status2[10] = 0;
        status2[22] = 0xff;
        CHECK(gc_net_pad_reset_mask(&two, 0x80000000u, status2) == 0x40000000u);
        CHECK(gc_net_pad_reset_mask(&two, 0x80000000u, status2) == 0);
    }
    {
        // OSSetPeriodicAlarm finder and the periodic-alarm controller gate:
        // the handler's pad-read call and the raw-queue push it skips.
        auto push_be32 = [](std::vector<uint8_t>& out, uint32_t w) {
            out.push_back(static_cast<uint8_t>(w >> 24));
            out.push_back(static_cast<uint8_t>(w >> 16));
            out.push_back(static_cast<uint8_t>(w >> 8));
            out.push_back(static_cast<uint8_t>(w));
        };
        auto branch_insn = [](uint32_t from, uint32_t to, bool link) -> uint32_t {
            return 0x48000000u | ((to - from) & 0x03FFFFFCu) | (link ? 1u : 0u);
        };
        auto stb_insn = [](unsigned reg, uint32_t disp, unsigned base) -> uint32_t {
            return 0x98000000u | (reg << 21) | (base << 16) | (disp & 0xFFFFu);
        };
        const uint32_t divw_insn = 0x7C000000u | (7u << 21) | (8u << 16) | (9u << 11) | (491u << 1);
        constexpr uint32_t kBase = 0x803d3000u;
        std::vector<uint8_t> code;
        auto emit = [&](uint32_t w) {
            const uint32_t addr = kBase + static_cast<uint32_t>(code.size());
            push_be32(code, w);
            return addr;
        };
        const uint32_t fn_disable = emit(0x4E800020u);
        const uint32_t fn_restore = emit(0x4E800020u);
        const uint32_t fn_sys_time = emit(0x4E800020u);
        const uint32_t fn_to_sys_time = emit(0x4E800020u);
        const uint32_t fn_insert = emit(0x4E800020u);
        const uint32_t fn_pad_read = emit(0x4E800020u);

        // OSSetAlarm: OSDisableInterrupts, stores 0 to 0x18/0x1c, __OSGetSystemTime, InsertAlarm, OSRestoreInterrupts.
        const uint32_t fn_set_alarm = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(0x901B001Cu);  // stw r0, 0x1c(r27)
        emit(0x901B0018u);  // stw r0, 0x18(r27)
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_sys_time, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_insert, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x4E800020u);

        // OSSetPeriodicAlarm: OSDisableInterrupts, stores period (0x18/0x1c), __OSTimeToSystemTime,
        // stores start (0x20/0x24), InsertAlarm, OSRestoreInterrupts.
        const uint32_t fn_periodic = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(0x93FA001Cu);  // stw r31, 0x1c(r26)
        emit(0x93BA0018u);  // stw r29, 0x18(r26)
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_to_sys_time, true));
        emit(0x909A0024u);  // stw r4, 0x24(r26)
        emit(0x907A0020u);  // stw r3, 0x20(r26)
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_insert, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x4E800020u);

        // OSCancelAlarm decoy: no InsertAlarm, no 0x18..0x24 stores.
        emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_disable, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_restore, true));
        emit(0x4E800020u);

        // Raw pad queue writer: qread/qwrite/qcount stores and the index divide.
        const uint32_t fn_push_core = emit(0x7C0802A6u);
        emit(stb_insn(5, 1, 4));
        emit(stb_insn(5, 2, 4));
        emit(stb_insn(5, 3, 4));
        emit(divw_insn);
        emit(0x4E800020u);
        // Wrapper the handler calls that pushes through fn_push_core.
        const uint32_t fn_push_wrapper = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_push_core, true));
        emit(0x4E800020u);
        // Helper called by the periodic handler -> PADRead.
        const uint32_t fn_pad_helper = emit(0x7C0802A6u);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_pad_read, true));
        emit(0x4E800020u);
        // A handler-side call that stores bytes 1..3 without the index divide is not a push.
        const uint32_t fn_not_push = emit(0x7C0802A6u);
        emit(stb_insn(5, 1, 4));
        emit(stb_insn(5, 2, 4));
        emit(stb_insn(5, 3, 4));
        emit(0x4E800020u);

        // Split controller handler: PADRead helper, then a separate queue push.
        const uint32_t fn_pad_handler = emit(0x7C0802A6u);
        const uint32_t read_site =
            emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_pad_helper, true));
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_not_push, true));
        const uint32_t push_site =
            emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_push_wrapper, true));
        emit(0x4E800020u);

        // Unrelated periodic alarm handler (does not reach PADRead).
        const uint32_t fn_other_handler = emit(0x4E800020u);

        // Caller registering the controller periodic alarm (r9 = fn_pad_handler).
        const uint32_t hi_pad = (fn_pad_handler + 0x8000u) >> 16;
        const uint32_t lo_pad = fn_pad_handler & 0xFFFFu;
        emit(0x3C600000u | hi_pad);  // lis r3, fn_pad_handler@ha
        emit(0x39230000u | lo_pad);  // addi r9, r3, fn_pad_handler@l
        emit(0x91210008u);           // stw r9, 8(r1): the hook changes the call, not this value
        emit(0x7FA3EB78u);           // mr r3, r29
        const uint32_t pad_call_site =
            emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_periodic, true));
        emit(0x4E800020u);

        // Caller registering the unrelated periodic alarm (r9 = fn_other_handler).
        const uint32_t hi_other = (fn_other_handler + 0x8000u) >> 16;
        const uint32_t lo_other = fn_other_handler & 0xFFFFu;
        emit(0x3D200000u | hi_other);  // lis r9, fn_other_handler@ha
        emit(0x39290000u | lo_other);  // addi r9, r9, fn_other_handler@l
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_periodic, true));
        emit(0x4E800020u);

        const std::vector<riftwii::CodeRange> ranges{riftwii::CodeRange{kBase, code.data(), code.size()}};
        const uint32_t found_periodic =
            riftwii::find_gc_os_set_periodic_alarm(ranges, fn_set_alarm, fn_disable, fn_restore);
        CHECK(found_periodic == fn_periodic);
        CHECK(riftwii::find_gc_os_set_periodic_alarm(ranges, 0, fn_disable, fn_restore) == 0);

        const riftwii::GcPeriodicPadMatch split =
            riftwii::find_gc_periodic_pad(ranges, fn_pad_read, found_periodic);
        CHECK(split.callback == fn_pad_handler);
        CHECK(split.registration == pad_call_site);
        CHECK(!split.combined);
        CHECK(split.read_fn == fn_pad_helper);
        CHECK(split.read_site == read_site);
        CHECK(split.push_fn == fn_push_wrapper);
        CHECK(split.push_site == push_site);
        auto direct_code = code;
        const uint32_t direct_call = branch_insn(read_site, fn_pad_read, true);
        for (unsigned byte = 0; byte < 4; ++byte)
            direct_code[read_site - kBase + byte] = static_cast<uint8_t>(direct_call >> (24 - 8 * byte));
        const auto direct = riftwii::find_gc_periodic_pad({{kBase, direct_code.data(), direct_code.size()}},
                                                          fn_pad_read, found_periodic);
        CHECK(direct.read_site == read_site && direct.read_fn == fn_pad_read && direct.push_site == push_site);

        // HSD_PadGetRawQueueCount shape: disable, one lbz from offset 3, restore, return it.
        std::vector<uint8_t> queue_code;
        auto emit_queue = [&](uint32_t w) {
            const uint32_t addr = kBase + static_cast<uint32_t>(queue_code.size());
            push_be32(queue_code, w);
            return addr;
        };
        const uint32_t q_get = emit_queue(0x7C0802A6u);
        emit_queue(branch_insn(kBase + static_cast<uint32_t>(queue_code.size()), fn_disable, true));
        emit_queue(0x8BE40003u);  // lbz r31, 3(r4)
        emit_queue(branch_insn(kBase + static_cast<uint32_t>(queue_code.size()), fn_restore, true));
        emit_queue(0x7FE3FB78u);  // mr r3, r31
        emit_queue(0x4E800020u);
        const uint32_t q_other = emit_queue(0x7C0802A6u);
        emit_queue(branch_insn(kBase + static_cast<uint32_t>(queue_code.size()), fn_disable, true));
        emit_queue(0x8BE4000Bu);  // lbz r31, 0xb(r4)
        emit_queue(branch_insn(kBase + static_cast<uint32_t>(queue_code.size()), fn_restore, true));
        emit_queue(0x7FE3FB78u);
        emit_queue(0x4E800020u);
        (void)q_other;
        const std::vector<riftwii::CodeRange> queue_ranges{
            riftwii::CodeRange{kBase, queue_code.data(), queue_code.size()}};
        CHECK(riftwii::find_gc_pad_queue_count(queue_ranges, fn_disable, fn_restore) == q_get);

        // The loaded byte must survive OSRestoreInterrupts and reach the
        // return: a later overwrite or a volatile r3 clobbered by the call
        // is not HSD_PadGetRawQueueCount.
        auto bad_queue = [&](bool load_into_r3) {
            std::vector<uint8_t> bad;
            auto put = [&](uint32_t w) {
                bad.push_back(static_cast<uint8_t>(w >> 24));
                bad.push_back(static_cast<uint8_t>(w >> 16));
                bad.push_back(static_cast<uint8_t>(w >> 8));
                bad.push_back(static_cast<uint8_t>(w));
            };
            put(0x9421FFE0u);  // stwu r1,-0x20(r1)
            put(branch_insn(kBase + static_cast<uint32_t>(bad.size()), fn_disable, true));
            put(load_into_r3 ? 0x88640003u : 0x8BE40003u);  // lbz r3/r31,3(r4)
            put(branch_insn(kBase + static_cast<uint32_t>(bad.size()), fn_restore, true));
            if (!load_into_r3) put(0x7FE3FB78u);  // mr r3,r31
            put(0x38600001u);                     // li r3,1: overwrites the count
            put(0x4E800020u);
            const std::vector<riftwii::CodeRange> ranges{
                riftwii::CodeRange{kBase, bad.data(), bad.size()}};
            return riftwii::find_gc_pad_queue_count(ranges, fn_disable, fn_restore) == 0;
        };
        CHECK(bad_queue(false));
        CHECK(bad_queue(true));

        // Combined shape (one function reads the pads and pushes the queue).
        std::vector<uint8_t> combined_code;
        auto emit_combined = [&](uint32_t w) {
            const uint32_t addr = kBase + static_cast<uint32_t>(combined_code.size());
            push_be32(combined_code, w);
            return addr;
        };
        const uint32_t c_disable = emit_combined(0x4E800020u);
        const uint32_t c_restore = emit_combined(0x4E800020u);
        const uint32_t c_sys_time = emit_combined(0x4E800020u);
        const uint32_t c_to_sys_time = emit_combined(0x4E800020u);
        const uint32_t c_insert = emit_combined(0x4E800020u);
        const uint32_t c_pad_read = emit_combined(0x4E800020u);
        const uint32_t c_set_alarm = emit_combined(0x7C0802A6u);
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_disable, true));
        emit_combined(0x901B001Cu);
        emit_combined(0x901B0018u);
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_sys_time, true));
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_insert, true));
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_restore, true));
        emit_combined(0x4E800020u);
        const uint32_t c_periodic = emit_combined(0x7C0802A6u);
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_disable, true));
        emit_combined(0x93FA001Cu);
        emit_combined(0x93BA0018u);
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_to_sys_time, true));
        emit_combined(0x909A0024u);
        emit_combined(0x907A0020u);
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_insert, true));
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_restore, true));
        emit_combined(0x4E800020u);
        const uint32_t c_combined = emit_combined(0x7C0802A6u);
        emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_pad_read, true));
        emit_combined(divw_insn);
        emit_combined(stb_insn(5, 1, 4));
        emit_combined(stb_insn(5, 2, 4));
        emit_combined(stb_insn(5, 3, 4));
        emit_combined(0x4E800020u);
        const uint32_t c_handler = emit_combined(0x7C0802A6u);
        const uint32_t c_read_site =
            emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_combined, true));
        emit_combined(0x4E800020u);
        const uint32_t c_hi = (c_handler + 0x8000u) >> 16;
        const uint32_t c_lo = c_handler & 0xFFFFu;
        emit_combined(0x3C600000u | c_hi);
        emit_combined(0x39230000u | c_lo);
        const uint32_t c_call_site =
            emit_combined(branch_insn(kBase + static_cast<uint32_t>(combined_code.size()), c_periodic, true));
        emit_combined(0x4E800020u);
        const std::vector<riftwii::CodeRange> combined_ranges{
            riftwii::CodeRange{kBase, combined_code.data(), combined_code.size()}};
        const uint32_t c_found_periodic =
            riftwii::find_gc_os_set_periodic_alarm(combined_ranges, c_set_alarm, c_disable, c_restore);
        CHECK(c_found_periodic == c_periodic);
        const riftwii::GcPeriodicPadMatch combined =
            riftwii::find_gc_periodic_pad(combined_ranges, c_pad_read, c_found_periodic);
        CHECK(combined.callback == c_handler);
        CHECK(combined.registration == c_call_site);
        CHECK(combined.combined);
        CHECK(combined.read_fn == c_combined);
        CHECK(combined.read_site == c_read_site);
        CHECK(combined.push_site == 0);

        // A second qualifying call site makes the match non-unique and returns empty.
        emit(0x3C600000u | hi_pad);
        emit(0x39230000u | lo_pad);
        emit(branch_insn(kBase + static_cast<uint32_t>(code.size()), fn_periodic, true));
        emit(0x4E800020u);
        const std::vector<riftwii::CodeRange> dup_ranges{riftwii::CodeRange{kBase, code.data(), code.size()}};
        const riftwii::GcPeriodicPadMatch dup =
            riftwii::find_gc_periodic_pad(dup_ranges, fn_pad_read, found_periodic);
        CHECK(dup.callback == 0);
        CHECK(dup.registration == 0);
    }

    {
        // The game's own VI retrace callbacks run once per agreed update.
        struct gc_netplay play{};
        CHECK(gc_net_retrace_due(&play, 0) == 1);
        play.sdk_input = 1;
        play.frame = 3;
        CHECK(gc_net_retrace_due(&play, 0) == 1);
        CHECK(gc_net_retrace_due(&play, 0) == 0);
        CHECK(gc_net_retrace_due(&play, 1) == 1);
        CHECK(gc_net_retrace_due(&play, 1) == 0);
        CHECK(play.retrace_done == 3);
        play.frame = 4;
        CHECK(play.retrace_done == 3);  // update 4's callbacks haven't run yet
        CHECK(gc_net_retrace_due(&play, 0) == 1);
        CHECK(play.retrace_done == 4);
        CHECK(gc_net_retrace_due(&play, 0) == 0);
        CHECK(gc_net_retrace_due(&play, 2) == 0);
    }

    {
        // The VI interrupt handler advances the cached field word and calls
        // the game's pre and post retrace callbacks. Find those two call
        // sites and their small-data slots, and reject near misses.
        constexpr std::uint32_t base = 0x80020000;
        constexpr std::uint32_t field = 0x8564u, post = 0x8574u, pre = 0x8578u;
        std::vector<std::uint8_t> text(0x200);
        auto put = [&](unsigned offset, std::uint32_t word) {
            for (unsigned byte = 0; byte < 4; ++byte)
                text[offset + byte] = static_cast<std::uint8_t>(word >> (24 - byte * 8));
        };
        // VIWaitForRetrace: lwz r30, field(r13) ... lwz r0, field(r13)
        put(0x18, 0x83CD0000u | field);
        put(0x28, 0x800D0000u | field);
        // Handler from its prologue (0xF0) to the next function's (0x1C0):
        // lwz r4, field(r13); addi r0, r4, 1; stw r0, field(r13)
        put(0xF0, 0x9421FFE0u);
        put(0x1C0, 0x9421FFF0u);
        put(0x100, 0x808D0000u | field);
        put(0x104, 0x60000000u);
        put(0x108, 0x38040001u);
        put(0x10c, 0x900D0000u | field);
        // Callback sites: lwz r12, slot(r13); lwz r3, field(r13); mtlr r12; blrl
        put(0x118, 0x818D0000u | post);
        put(0x120, 0x806D0000u | field);
        put(0x124, 0x7D8803A6u);
        put(0x128, 0x4E800021u);
        put(0x158, 0x818D0000u | pre);
        put(0x160, 0x806D0000u | field);
        put(0x164, 0x7D8803A6u);
        put(0x168, 0x4E800021u);
        auto find = [&]() {
            return riftwii::find_gc_retrace_callbacks({{base, text.data(), text.size()}}, base);
        };
        riftwii::GcRetraceCallbacks found = find();
        CHECK(found.count == 2);
        CHECK(found.site[0] == base + 0x124);
        CHECK(found.site[1] == base + 0x164);
        CHECK((found.slot[0] & 0xFFFFu) == post);
        CHECK((found.slot[1] & 0xFFFFu) == pre);
        CHECK(static_cast<std::int32_t>(static_cast<std::int16_t>(found.slot[0] & 0xFFFFu)) == -0x7A8C);
        // A slot equal to the field word is not a callback; the other site still is.
        put(0x158, 0x818D0000u | field);
        CHECK(find().count == 1);
        CHECK(find().site[0] == base + 0x124);
        put(0x158, 0x818D0000u | pre);
        // Without lwz r3, field(r13) at the call it is not the VI callback call.
        put(0x160, 0x60000000u);
        CHECK(find().count == 1);
        CHECK(find().site[0] == base + 0x124);
        put(0x160, 0x806D0000u | field);
        CHECK(find().count == 2);
        // The same call shape just before the handler's prologue is another
        // function's and does not count.
        put(0xD0, 0x818D0000u | post);
        put(0xD8, 0x806D0000u | field);
        put(0xDC, 0x7D8803A6u);
        put(0xE0, 0x4E800021u);
        CHECK(find().count == 2);
        CHECK(find().site[0] == base + 0x124);
        // A third call site in the handler: not the SDK's shape, none patched.
        put(0x198, 0x818D0000u | pre);
        put(0x1A0, 0x806D0000u | field);
        put(0x1A4, 0x7D8803A6u);
        put(0x1A8, 0x4E800021u);
        CHECK(find().count == 0);
        put(0x198, 0x60000000u);
        CHECK(find().count == 2);
        // r12 replaced after the slot's load (mr r12, r11): the call runs
        // something else, so that site is skipped.
        put(0x15C, 0x7D6C5B78u);
        CHECK(find().count == 1);
        CHECK(find().site[0] == base + 0x124);
        // Only reading r12 (cmplwi r12, 0; beq past the call) keeps the site.
        put(0x15C, 0x280C0000u);
        CHECK(find().count == 2);
        put(0x15C, 0x41820010u); /* beq +16 */
        CHECK(find().count == 2);
        // Without the handler's prologue nearby nothing is patched.
        put(0xF0, 0x60000000u);
        CHECK(find().count == 0);
    }
    return 0;
}

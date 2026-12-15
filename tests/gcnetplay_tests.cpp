// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gc_netplay.h"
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

int main() {
    static_assert(GC_NET_INPUT != GC_NET_HELLO && GC_NET_INPUT != GC_NET_ETHERNET);
    static_assert(GC_NET_INPUT == 3 && GC_NET_SETUP != GC_NET_INPUT);
    CHECK(gc_net_latency(500000, 1500000) == 2);
    for (unsigned latency = 1; latency <= 12; ++latency) {
        gc_netplay& sender = fresh();
        sender.latency = latency;
        sender.delay = gc_net_delay(latency);
        const unsigned period = gc_net_period(sender.delay, latency);
        CHECK(period == (latency == 12 ? 1 : 2));
        unsigned packets = 0;
        for (unsigned frame = 1; frame <= 121; ++frame) {
            CHECK(gc_net_sample_input(&sender));
            if (gc_net_due(&sender, 0)) {
                ++packets;
                sender.advertised = sender.ack = sender.sampled;
            }
            CHECK(sender.sampled - sender.advertised <= sender.delay - latency);
        }
        CHECK(packets == 1 + 120 / period);
        sender.live.data[0] = 1;
        CHECK(gc_net_sample_input(&sender) && gc_net_due(&sender, 0));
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
    gc_netplay& late = fresh();
    late.role = GC_NET_GUEST;
    late.delay = 2;
    late.frame = 17;
    late.received = late.sampled = 21;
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
    gc_net_read(&on_time, 1024, 512);
    late.frame = 18;  // the same read given to the game one update later
    gc_net_read(&late, 1024, 512);
    CHECK(late.read_hash != on_time.read_hash && late.history != on_time.history);
    gc_netplay& host = fresh();
    gc_netplay& guest = fresh();
    host.role = GC_NET_HOST;
    guest.role = GC_NET_GUEST;
    host.delay = guest.delay = 4;
    uint8_t packet[GC_NET_BYTES];
    CHECK(gc_net_sample_input(&host));
    CHECK(!gc_net_ready(&host));
    CHECK(!gc_net_release_read(&host));
    CHECK(gc_net_encode(&host, packet) == 65);
    for (unsigned size = 0; size < 65; ++size) CHECK(!gc_net_receive(&guest, packet, size));
    for (unsigned field : {0u, 4u, 5u, 7u, 8u, 12u, 16u, 20u, 28u, 29u, 30u, 31u, 64u}) {
        packet[field] ^= 0xff;
        CHECK(!gc_net_receive(&guest, packet, 65));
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
            CHECK(packet[30] == host.sampled - host.ack);
            // Drop one batch and retry on the worker's timeout.
            if (frame == 5) {
                host.advertised = host.sampled;
                CHECK(!gc_net_ready(&guest));
                CHECK(gc_net_due(&host, 4050000));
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
        std::memset(full.live.data, index, sizeof(full.live.data));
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
    return 0;
}

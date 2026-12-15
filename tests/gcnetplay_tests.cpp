// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gc_netplay.h"
#include <initializer_list>
#include <cstdio>
#include <cstring>

#define CHECK(condition) do { if (!(condition)) return std::printf("Failed at %d\n", __LINE__); } while (0)

int main() {
    gc_netplay host{}, guest{};
    host.role = GC_NET_HOST;
    guest.role = GC_NET_GUEST;
    host.delay = guest.delay = 4;
    uint8_t packet[GC_NET_BYTES];
    CHECK(gc_net_sample_input(&host));
    CHECK(!gc_net_ready(&host));
    CHECK(gc_net_encode(&host, packet) == 33);
    for (unsigned size = 0; size < 33; ++size) CHECK(!gc_net_receive(&guest, packet, size));
    for (unsigned field : {0u, 4u, 5u, 7u, 8u, 12u, 16u, 20u, 28u, 29u, 30u, 31u, 32u}) {
        packet[field] ^= 0xff;
        CHECK(!gc_net_receive(&guest, packet, 33));
        packet[field] ^= 0xff;
    }
    CHECK(!guest.received);
    host.completed = 1;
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
            guest.pending_read = 1;
            CHECK(!gc_net_ready(&guest));
            CHECK(gc_net_release_read(&guest));
            guest.completed = 1;
            CHECK(!gc_net_release_read(&guest));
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
    CHECK(!gc_net_due(&host, 0));
    CHECK(gc_net_due(&host, 20250000));
    CHECK(gc_net_encode(&host, packet) == 32);
    gc_netplay full{}, receiver{};
    full.role = GC_NET_HOST;
    receiver.role = GC_NET_GUEST;
    full.delay = receiver.delay = 1;
    for (unsigned index = 1; index < GC_NET_WINDOW - 1; ++index) {
        std::memset(full.live.data, index, sizeof(full.live.data));
        full.completed = index;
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

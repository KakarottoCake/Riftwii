// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "phonenet.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>

namespace {
using Bytes = std::vector<uint8_t>;

void check(bool passed, int line) {
    if (passed) return;
    std::fprintf(stderr, "phonenet check failed at line %d\n", line);
    std::abort();
}
#define CHECK(condition) check((condition), __LINE__)

void put(Bytes &bytes, unsigned offset, unsigned value) {
    for (unsigned pos = 0; pos < 4; ++pos) bytes.at(offset + pos) = value >> (8 * pos);
}

const Bytes address{2, 0, 0, 0, 0, 2};

struct Cable {
    std::vector<uint64_t> storage = std::vector<uint64_t>((phone_size() + 7) / 8);
    void *memory = storage.data();
    Bytes reply;
    std::deque<Bytes> incoming;
    std::vector<Bytes> sent;
    int delay = 0;
    int notice = -1;
    unsigned interrupts = 0;
    unsigned keepalives = 0;
    unsigned requests = 0;
    bool lost = false;
    bool filter = false;

    void command(const uint8_t *data, unsigned length) {
        CHECK(length >= 12 && data[4] == length);
        reply.assign(16, 0);
        put(reply, 0, 0x80000000u | data[0]);
        std::copy_n(data + 8, 4, reply.begin() + 8);
        switch (data[0]) {
        case 2:
            CHECK(length == 24 && data[21] == 16);
            reply.resize(52);
            put(reply, 36, 4096);
            break;
        case 3:
            CHECK(length == 12);
            reply.clear();
            return;
        case 4:
            CHECK(length == 28);
            reply.resize(24);
            put(reply, 20, 16);
            if (data[12] == 2) reply.insert(reply.end(), address.begin(), address.end());
            else {
                CHECK(data[12] == 6 || data[12] == 0x14);
                reply.resize(28);
                if (data[12] == 6) put(reply, 24, 1500);
            }
            put(reply, 16, reply.size() - 24);
            break;
        case 5:
            CHECK(length == 32 && data[12] == 14 && data[28] == 13);
            filter = true;
            break;
        case 8:
            ++keepalives;
            break;
        default: CHECK(false);
        }
        put(reply, 4, reply.size());
    }

    static int usb(void *user, unsigned endpoint, unsigned kind, unsigned request, unsigned value,
                   unsigned index, uint8_t *data, unsigned length) {
        auto &cable = *static_cast<Cable *>(user);
        if (cable.lost) return -1;
        if (endpoint == 3) {
            cable.sent.emplace_back(data, data + length);
            return length;
        }
        Bytes answer;
        if (endpoint == 0x82) {
            if (cable.incoming.empty()) return 0;
            answer = cable.incoming.front();
            cable.incoming.pop_front();
        } else if (endpoint == 0x81) {
            ++cable.interrupts;
            if (cable.delay > 0) {
                --cable.delay;
                return 0;
            }
            if (cable.notice >= 0) {
                answer = {0xa1, 0, static_cast<uint8_t>(cable.notice), 0, 0, 0, 0, 0};
                cable.notice = -1;
            } else if (!cable.reply.empty()) answer = {1, 0, 0, 0, 0, 0, 0, 0};
            else return 0;
        } else if (kind == 0x21 && !request) {
            cable.command(data, length);
            return length;
        } else if (kind == 0xa1 && request == 1) {
            answer.swap(cable.reply);
        } else if (kind == 0x80 && request == 6 && value == 0x303) {
            answer = {26, 3};
            for (char digit : std::string("020000000002")) {
                answer.push_back(digit);
                answer.push_back(0);
            }
        } else if (kind == 0xa1 && request == 0x80) {
            answer = {28,0,1,0,0,16,0,0,4,0,0,0,4,0,0,0,0,16,0,0,4,0,0,0,4,0,32,0};
        } else if (kind == 0x21 && request == 0x43 && value == 14) cable.filter = true;
        else if (kind == 1 && request == 11 && index == 1 && value == 1) cable.notice = 1;
        else if (kind == 0x21 && request == 0x86 && length == 4 && data[1] == 16) return 4;
        else if (!(kind == 0 && request == 9) && !(kind == 0x21 && request == 0x84)) return -1;
        CHECK(answer.size() <= length);
        std::copy(answer.begin(), answer.end(), data);
        return static_cast<int>(answer.size());
    }

    void write(unsigned request, unsigned value = 0, unsigned index = 0, Bytes data = {}, unsigned kind = 0x40) {
        ++requests;
        CHECK(phone_control(memory, kind, request, value, index, data.data(), data.size()) == static_cast<int>(data.size()));
    }

    void read(unsigned request, Bytes expected, unsigned value = 0, unsigned index = 0, unsigned kind = 0xc0) {
        ++requests;
        Bytes data(expected.size(), 0xcc);
        CHECK(phone_control(memory, kind, request, value, index, data.data(), data.size()) == static_cast<int>(data.size()));
        CHECK(data == expected);
    }

    void status(bool up) {
        Bytes data(8);
        CHECK(phone_status(memory, data.data(), 8) == 8);
        const Bytes expected{0xa1, 1, static_cast<uint8_t>(up), 0, 0, 0, 0, 0};
        CHECK(data == expected);
    }

    void replay() {
        const Bytes device{18,1,0,2,255,255,0,64,0x95,11,0x20,0x77,1,0,0,0,0,1};
        const Bytes config{9,2,39,0,1,1,0,0xa0,125,9,4,0,0,3,255,255,0,0,
                           7,5,0x81,3,8,0,11,7,5,0x82,2,0,2,0,7,5,3,2,0,2,0};
        read(6, device, 0x100, 0, 0x80);
        write(5, 1, 0, {}, 0);
        read(6, device, 0x100, 0, 0x80);
        for (int pass = 0; pass < 3; ++pass) {
            read(6, device, 0x100, 0, 0x80);
            read(6, Bytes(config.begin(), config.begin() + 9), 0x200, 0, 0x80);
            read(6, config, 0x200, 0, 0x80);
            if (!pass) write(9, 1, 0, {}, 0);
        }
        for (int pass = 0; pass < 2; ++pass) {
            for (unsigned word = 0; word < 22; ++word) {
                Bytes expected{255, 255};
                if (word == 4) expected = {2, 0};
                if (word == 5) expected = {0, 0};
                if (word == 6) expected = {0, 2};
                read(11, expected, word);
            }
            read(0x19, {0, 16});
            write(0x22, 1);
            for (unsigned reset : {64, 0, 40, 8, 40}) write(0x20, reset);
            write(0x10);
            write(6);
            read(9, {1});
            read(7, {0x3b, 0}, 16, 2);
            read(7, {0, 0x31}, 16);
            write(8, 16, 4, {0xe1, 5});
            write(8, 16, 0, {0, 0x33});
            read(0x1c, {static_cast<uint8_t>(2 * pass)});
            write(0x1d, 2);
            write(0x1b, 0x336);
            write(0x12, 0xc15, 14);
            write(0x14, 0, 0, address);
            read(7, {0, 0x31}, 16);
            read(7, {0x2d, 0x78}, 16, 1);
            read(7, {0xe1, 5}, 16, 4);
            write(10);
            read(9, {0});
            write(0x10, 0x398);
        }
        read(15, {0x98, 3});
        write(0x16, 0, 0, Bytes(8));
        for (int report = 0; report < 3; ++report) status(true);
        read(0x13, address);
        read(0x13, address);
        read(15, {0x98, 3});
        write(0x16, 0, 0, Bytes(8, 5));
        CHECK(requests == 113);
        read(0x15, Bytes(8, 5));
        read(0x1a, {0x36, 3});
        read(0x11, {0x15, 12, 14});
    }
};

Bytes adapter(unsigned size, uint8_t fill) {
    Bytes data(size + 4, fill);
    put(data, 0, size | (~size << 16));
    return data;
}

void detection() {
    Bytes config{
        9,2,53,0,2,1,0,128,50, 9,4,3,0,1,224,1,3,0,
        5,36,6,3,4, 7,5,0x85,3,8,0,8,
        9,4,4,0,2,10,0,0,0, 7,5,6,2,0,2,0, 7,5,0x87,2,0,2,0
    };
    phone_interface layout{};
    CHECK(phone_detect(config.data(), config.size(), &layout));
    CHECK(layout.protocol == PHONE_RNDIS && layout.control == 3 && layout.data == 4);
    CHECK(layout.interrupt_in == 0x85 && layout.bulk_out == 6 && layout.bulk_in == 0x87);
    for (unsigned length = 0; length < config.size(); ++length) {
        CHECK(!phone_detect(config.data(), length, &layout));
    }
    for (unsigned offset : {9, 14, 22, 23, 25, 32, 35, 39, 41, 48}) {
        Bytes bad = config;
        bad[offset] = 0;
        CHECK(!phone_detect(bad.data(), bad.size(), &layout));
    }
    config[14] = 2;
    config[15] = 13;
    config[16] = 0;
    config[33] = 1;
    config.insert(config.begin() + 30, {9,4,4,0,0,10,0,1,0});
    config[2] = config.size();
    CHECK(!phone_detect(config.data(), config.size(), &layout));
    config.insert(config.begin() + 18, {13,36,15,7,0,0,0,0,0xea,5,0,0,0});
    config[2] = config.size();
    CHECK(phone_detect(config.data(), config.size(), &layout));
    CHECK(layout.protocol == PHONE_NCM && layout.mac_string == 7);
    config[15] = 6;
    CHECK(phone_detect(config.data(), config.size(), &layout) && layout.protocol == PHONE_ECM);
}

void leases(unsigned protocol) {
    Cable cable;
    CHECK(phone_start(cable.memory, protocol, Cable::usb, &cable) == 0);
    uint8_t assigned[4]{};
    constexpr unsigned transaction = 0x12345678;
    CHECK(phone_lease(cable.memory, transaction, assigned) == 0);
    CHECK(cable.sent.size() == 1);
    Bytes offer = cable.sent.front();
    const unsigned header = offer.size() - 342;
    const unsigned boot = header + 42;
    CHECK(offer.size() == boot + 300 && offer[boot + 242] == 1);
    std::swap(offer[boot - 7], offer[boot - 5]);
    offer[boot] = 2;
    put(offer, boot + 16, 0x0200000a);
    offer[boot + 242] = 2;
    offer[boot + 243] = 54;
    offer[boot + 244] = 4;
    put(offer, boot + 245, 0x0100000a);
    offer[boot + 249] = 255;
    Bytes ack = offer;
    ack[boot + 242] = 5;
    ack[boot + 249] = 6;
    ack[boot + 250] = 4;
    put(ack, boot + 251, 0x0100000a);
    ack[boot + 255] = 255;
    for (unsigned offset : {4, 28, 236, 241, 244, 249}) {
        Bytes bad = offer;
        bad[boot + offset] ^= 0xff;
        cable.incoming.push_back(bad);
    }
    Bytes truncated = offer;
    truncated[boot - 3] = 0;
    cable.incoming.push_back(truncated);
    cable.incoming.push_back(offer);
    Bytes stale = ack;
    stale[boot + 245] ^= 1;
    cable.incoming.push_back(stale);
    Bytes bad_dns = ack;
    bad_dns[boot + 250] = 255;
    cable.incoming.push_back(bad_dns);
    cable.incoming.push_back(ack);
    CHECK(phone_lease(cable.memory, transaction, assigned) == 1);
    CHECK(cable.incoming.empty() && cable.sent.size() == 3);
    CHECK(cable.sent.back()[boot + 242] == 3 && assigned[0] == 10 && assigned[3] == 2);
    Bytes query(512);
    query[0] = 17;
    CHECK(phone_dns(cable.memory, query.data(), 11, query.size()) < 0);
    CHECK(phone_dns(cable.memory, query.data(), 29, query.size()) == 0);
    Bytes response = cable.sent.back();
    CHECK(response.size() == boot + 29 && response[boot - 5] == 53);
    // Swapping the IPv4 addresses preserves the header checksum.
    std::swap_ranges(response.begin() + boot - 16, response.begin() + boot - 12, response.begin() + boot - 12);
    std::swap_ranges(response.begin() + boot - 8, response.begin() + boot - 6, response.begin() + boot - 6);
    response[boot + 2] = 128;
    Bytes wrong = response;
    wrong[boot] ^= 1;
    cable.incoming.push_back(wrong);
    wrong = response;
    wrong[boot - 1] = 1;
    cable.incoming.push_back(wrong);
    Bytes arp = response;
    const Bytes request{8,6,0,1,8,0,6,4,0,1};
    std::copy(request.begin(), request.end(), arp.begin() + header + 12);
    put(arp, header + 38, 0x0200000a);
    cable.incoming.push_back(arp);
    cable.incoming.push_back(response);
    CHECK(phone_dns(cable.memory, query.data(), 29, query.size()) == 29);
    CHECK(query[2] == 128 && cable.incoming.empty());
    CHECK(cable.sent.back().size() == header + 60 && cable.sent.back()[header + 21] == 2);
    cable.lost = true;
    CHECK(phone_lease(cable.memory, transaction, assigned) < 0 && !assigned[0]);
    CHECK(phone_dns(cable.memory, query.data(), 29, query.size()) < 0);
    cable.lost = false;
    CHECK(phone_lease(cable.memory, transaction, assigned) < 0);
    CHECK(phone_start(cable.memory, protocol, Cable::usb, &cable) == 0);
    cable.incoming.push_back(offer);
    CHECK(phone_lease(cable.memory, transaction, assigned) == 0 && !assigned[0]);
    phone_stop(cable.memory);
    CHECK(phone_poll(cable.memory, 0) < 0);
}

void late_carrier() {
    Cable cable;
    cable.delay = 1;
    CHECK(phone_start(cable.memory, PHONE_NCM, Cable::usb, &cable) == 0);
    uint8_t assigned[4]{};
    CHECK(phone_lease(cable.memory, 42, assigned) == 0);
    CHECK(cable.interrupts == 2 && cable.sent.size() == 1);
    cable.notice = 0;
    CHECK(phone_poll(cable.memory, 1) == 0);
    CHECK(phone_lease(cable.memory, 43, assigned) < 0);
    CHECK(cable.interrupts == 6 && cable.sent.size() == 1);
    cable.notice = 1;
    CHECK(phone_lease(cable.memory, 44, assigned) == 0);
    CHECK(cable.sent.size() == 2);
}

void exercise(unsigned protocol) {
    Cable cable;
    void *memory = cable.memory;
    if (protocol == PHONE_RNDIS) cable.delay = 7;
    CHECK(phone_start(memory, protocol, Cable::usb, &cable) == 0 && cable.filter);
    cable.replay();
    Bytes first = adapter(60, 0x41);
    Bytes second = adapter(61, 0x42);
    Bytes both = first;
    both.insert(both.end(), second.begin(), second.end());
    CHECK(phone_send(memory, both.data(), 2) == 2);
    CHECK(phone_send(memory, both.data() + 2, 13) == 13);
    CHECK(phone_send(memory, both.data() + 15, both.size() - 15) == 114);
    CHECK(cable.sent.size() == 2);
    Bytes wire = cable.sent[0];
    if (protocol == PHONE_NCM) {
        CHECK(wire.size() == 88 && wire[20] == 28 && wire[22] == 60);
        // Grow the pointer table by one entry and move both payloads behind it.
        wire.insert(wire.begin() + 24, {92, 0, 61, 0});
        wire[16] = 20;
        wire[20] = 32;
        wire[8] = 153;
        wire.insert(wire.end(), cable.sent[1].begin() + 28, cable.sent[1].end());
    } else {
        CHECK(wire.size() == 104 && wire[8] == 36 && wire[12] == 60);
        wire.insert(wire.end(), cable.sent[1].begin(), cable.sent[1].end());
    }
    cable.incoming.emplace_back(wire.begin(), wire.begin() + 3);
    cable.incoming.emplace_back(wire.begin() + 3, wire.begin() + 53);
    cable.incoming.emplace_back(wire.begin() + 53, wire.end());
    CHECK(phone_poll(memory, 0) == 0);
    CHECK(phone_poll(memory, 0) == 0);
    CHECK(phone_poll(memory, 0) == 130);
    Bytes result(130);
    CHECK(phone_read(memory, result.data(), 7) == 7);
    CHECK(phone_read(memory, result.data() + 7, 123) == 123);
    both.push_back(0);
    CHECK(result == both);
    first[2] ^= 1;
    CHECK(phone_send(memory, first.data(), first.size()) < 0);
    Bytes broken = wire;
    put(broken, protocol == PHONE_NCM ? 8 : 4, 0xffffffffu);
    cable.incoming.push_back(broken);
    CHECK(phone_poll(memory, 0) < 0);
    broken = wire;
    put(broken, protocol == PHONE_NCM ? 20 : 8, 0xfffffffcu);
    cable.incoming.push_back(broken);
    CHECK(phone_poll(memory, 0) < 0);
    if (protocol == PHONE_NCM) {
        wire[18] = 12;
        cable.incoming.push_back(wire);
        CHECK(phone_poll(memory, 0) < 0);
    }
    for (int up : {0, 1}) {
        if (protocol == PHONE_NCM) cable.notice = up;
        else {
            cable.reply.assign(20, 0);
            put(cable.reply, 0, 7);
            put(cable.reply, 4, 20);
            put(cable.reply, 8, up ? 0x4001000b : 0x4001000c);
        }
        CHECK(phone_poll(memory, 0) == 0);
        cable.status(up);
        cable.read(7, {static_cast<uint8_t>(up ? 0x2d : 9), 0x78}, 16, 1);
    }
    CHECK(phone_poll(memory, 1000) == 0);
    CHECK(cable.keepalives == (protocol == PHONE_RNDIS ? 1u : 0u));
    cable.lost = true;
    CHECK(phone_poll(memory, 1) < 0);
    cable.status(false);
    CHECK(phone_send(memory, second.data(), second.size()) < 0);
}
// An ECM frame whose queue entry fills a whole 512-byte packet ends with
// the zero-length entry, as RNDIS and NCM transfers do.
void ecm_full_packet() {
    Cable cable;
    CHECK(phone_start(cable.memory, PHONE_ECM, Cable::usb, &cable) == 0);
    cable.replay();
    cable.incoming.emplace_back(508, 0x43);
    CHECK(phone_poll(cable.memory, 0) == 516);
    Bytes result(516);
    CHECK(phone_read(cable.memory, result.data(), result.size()) == 516);
    const Bytes header{0xfc, 1, 3, 0xfe};
    const Bytes marker{0, 0, 0xff, 0xff};
    CHECK(Bytes(result.begin(), result.begin() + 4) == header);
    CHECK(Bytes(result.begin() + 512, result.end()) == marker);
}
} // namespace

int main() {
    detection();
    late_carrier();
    leases(PHONE_RNDIS);
    leases(PHONE_NCM);
    leases(PHONE_ECM);
    exercise(PHONE_RNDIS);
    exercise(PHONE_NCM);
    ecm_full_packet();
    Cable silent;
    silent.delay = 100;
    CHECK(phone_start(silent.memory, PHONE_RNDIS, Cable::usb, &silent) < 0);
    CHECK(silent.interrupts == 8);
    Cable truncated;
    CHECK(phone_start(truncated.memory, PHONE_RNDIS, Cable::usb, &truncated) == 0);
    truncated.reply.resize(16);
    put(truncated.reply, 0, 7);
    put(truncated.reply, 4, 16);
    CHECK(phone_poll(truncated.memory, 0) < 0);
    return 0;
}

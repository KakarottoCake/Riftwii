// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "riftwii/netlobby.hpp"
#include "riftwii/plugin_netplay.h"
#include "rwpruntime.hpp"
#include "netcrypt.h"

namespace riftwii::lobby {

using plugin::host;
inline const char* tr(const char* text) { return host().translate(text); }

struct Endpoint {
    uint32_t ip = 0;
    uint16_t port = 0;
};

struct RoomCodeService {
    bool publish(Endpoint, std::string&) { return false; }
    bool resolve(const char*, Endpoint&) { return false; }
};

struct Nearby {
    Endpoint endpoint;
    std::string label;
    uint32_t seen = 0;
};

enum class Page { Hub, Join, Connecting, Room, Starting, Ready };

struct Session {
#ifdef RT_TEST_BUILD
    uint16_t test_port = 0;
#endif
    rwp_net_crypto crypto{};
    uint8_t secret[32]{};
    struct Channel {
        Endpoint endpoint;
        net_link link{};
        Packet welcome;
    } channels[max_room_links];
    Channel* channel(Endpoint target);
    void prune();
    Page page = Page::Hub;
    Room room;
    Packet identity;
    RoomCodeService codes;
    std::string published;
    Nearby nearby[3];
    Endpoint server;
    uint16_t port = 0;
    int socket = -1, discovery = -1;
    bool hosting = false, mapped = false, online = false, downloads_off = false;
    uint32_t map_ticket = 0;
    // Each logged once per room (session.cpp): a refused announcement and
    // the first announcement heard while looking for rooms.
    bool announce_failed = false, heard_room = false;
    char external[32]{};
    // Internet play when the router didn't open the port itself
    // (session.cpp): `forwarded` once the host says the port is forwarded
    // by hand, then the public address comes from an address lookup when
    // the router gave none; `rechecked` after "Check again".
    bool forwarded = false, rechecked = false, looked_up = false;
    uint32_t last_send = 0, last_host = 0, started = 0, attempt = 0;
    // A guest's request for another number of controllers: how many (0: no
    // request open) and when it was made. Repeated with each roster that
    // doesn't show it yet, in case the packet was lost.
    unsigned wanted_seats = 0;
    uint32_t wanted_since = 0;
    const char* error = nullptr;   // shown, then the room closes
    const char* notice = nullptr;  // shown, and the room stays

    void init(const rwp_netplay_request& request);
    bool open(bool create, bool watch);
    void connect(Endpoint endpoint);
    void pump(uint32_t now);
    void start(uint32_t now);
    // This console plays with one more controller, back to 1 after the most
    // that fit.
    void next_seats(uint32_t now);
    void ask_seats();
    void call_off(uint32_t now, const char* why);
    void leave(bool launch);
    bool save();
    void send(Packet packet, Type type, Endpoint target);
    void receive(Packet& packet, Endpoint sender, uint32_t now);
    void wait();
    void recheck();
    void forward();
};

int run(rwp_netplay_request& request);

}  // namespace riftwii::lobby

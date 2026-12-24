// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <optional>

#include "riftwii/meet.hpp"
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

// Room codes: this console's talk with the meeting server
// (riftwii/meet.hpp), which hands out the code and tells the two sides
// each other's address so their routers let them through to each other. It
// all goes through the room's own socket, because that opens the way for
// that socket's port only. The server never carries the room or the game.
class RoomCode final : public meet::Sink {
public:
    // Finds the server's address. Blocks: the network thread only.
    void look_up();
    // Forgets a look-up that failed, so the next one can start. Only while
    // none runs.
    void look_again() { looked_up_ = server_found_.load(); lookup_seen_ = false; }
    // Counts from the first call after the look-up failed.
    bool lookup_failed_for(uint32_t now, uint32_t milliseconds);
    bool looked_up() const { return looked_up_; }
    bool server_found() const { return server_found_; }

    // Asks for a room (code nullptr) or joins one. `pick` makes the
    // attempt's number, so a late answer to an earlier one is dropped.
    void begin(int socket, const meet::RoomRequest& request, const meet::Code* code, const rwp_net_crypto& pick,
               uint32_t now);
    // True when the datagram is the meeting service's (or claims to be),
    // so the room must not read it. The client checks who sent it.
    bool receive(const uint8_t* data, unsigned size, Endpoint sender, uint32_t now);
    void tick(uint32_t now);
    void leave();
    const meet::Client* client() const { return client_ ? &*client_ : nullptr; }
    // How long ago the server refused, stopped answering or closed the room.
    bool ended_for(uint32_t now, uint32_t milliseconds) const { return ended_ && now - ended_at_ >= milliseconds; }
    // A friend could not be reached directly in the last 20 seconds.
    bool missed_friend(uint32_t now) const { return missed_ && now - missed_at_ < 20000; }
    // Since this room opened, however long ago.
    bool missed_any_friend() const { return missed_; }

    void send(const meet::Addr& to, const meet::Datagram& datagram) override;

private:
    int socket_ = -1;
    meet::Addr server_{};
    // Written by the network thread, server_ first.
    std::atomic<bool> looked_up_{false}, server_found_{false};
    bool ended_ = false, missed_ = false, logged_room_ = false, lookup_seen_ = false;
    uint32_t ended_at_ = 0, missed_at_ = 0, lookup_seen_at_ = 0;
#ifdef RT_TEST_BUILD
    bool told_ = false;
    uint32_t told_at_ = 0;
#endif
    std::optional<meet::Client> client_;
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
    // A host's half of the next guest's key, whose other half is `secret`.
    // Made when the room opens and after each guest that got in, never for
    // one that didn't: making a key writes the SD card's random seed.
    uint8_t next_key[32]{};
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
    RoomCode codes;
    // Joining by code: Connecting first waits for the way to the host.
    meet::Code wanted{};
    bool joining = false;
    // For leave(): the router job is still at the router, and the session
    // is going, so that job must not start on the server's name.
    volatile bool mapping = false, leaving = false;
    std::string error_text;  // `error` when it isn't a fixed line
    // Off only for a scripted test pair that joins by address: those runs
    // leave the live server alone.
    bool use_codes = true;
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
    uint32_t not_starting = 0;  // when a pump last began anywhere but in the wait for the start
    // A guest's request for another number of controllers: how many (0: no
    // request open) and when it was made. Repeated with each roster that
    // doesn't show it yet, in case the packet was lost.
    unsigned wanted_seats = 0;
    uint32_t wanted_since = 0;
    const char* error = nullptr;   // shown, then the room closes
    const char* notice = nullptr;  // shown, and the room stays

    void init(const rwp_netplay_request& request);
    bool open(bool create, bool watch);
    // `now` is the caller's frame time: the same pump() compares with it.
    void connect(Endpoint endpoint, uint32_t now);
    void join_by_code(const meet::Code& code, uint32_t now);
    void start_mapping();
    void fail(std::string why);
    void pump_code(uint32_t now);
    // The room's code, or why there is none; `is_code` tells which.
    std::string code_text(bool& is_code) const;
    void pump(uint32_t now);
    void start(uint32_t now);
    // A guest whose host never gives the word may leave the wait. A host does
    // so, or calls the start off, within timeout_ms: a guest that has waited
    // well past that agrees to no further attempt, and leaves only when its
    // last one is as old, so it can't go while the others start with it.
    bool waited_long(uint32_t now) const { return now - not_starting >= timeout_ms + 3000; }
    bool stuck(uint32_t now) const {
        return page == Page::Starting && !hosting && waited_long(now) && now - started >= timeout_ms + 3000;
    }
    // This console plays with one more controller, back to 1 after the most
    // that fit.
    void next_seats(uint32_t now);
    void ask_seats();
    // The host takes a player out, who hears it and can't come back while
    // this room is open. Named by its address: the list may have moved up
    // since the host chose.
    void remove_player(Endpoint guest, uint32_t now);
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

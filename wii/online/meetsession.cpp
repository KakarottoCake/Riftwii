// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The meeting server on the Wii's sockets (meetsession.hpp). The protocol
// and its checks are platform-free in src/net/meet.cpp; this file only
// moves datagrams, keeps time and turns the outcome into words.
#include "meetsession.hpp"

#include <fcntl.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include <cstring>

#include "i18n.hpp"
#include "log.hpp"
#include "netsock.hpp"

namespace riftwii::wii {
namespace {

std::uint32_t now_ms() {
    return static_cast<std::uint32_t>(ticks_to_millisecs(gettime()));
}

class SocketSink final : public meet::Sink {
public:
    explicit SocketSink(std::int32_t sock) : sock_(sock) {}
    void send(const meet::Addr& to, const meet::Datagram& d) override {
        sockaddr_in addr{};
        addr.sin_len = sizeof(addr);
        addr.sin_family = AF_INET;
        addr.sin_port = htons(to.port);
        addr.sin_addr.s_addr = htonl(to.ip);
        // A send that fails is like a lost datagram: the client retries.
        (void)net_sendto(sock_, d.bytes.data(), static_cast<s32>(d.size), 0, reinterpret_cast<sockaddr*>(&addr),
                         sizeof(addr));
    }

private:
    std::int32_t sock_;
};

// Everything waiting on the (nonblocking) socket, then the client's timers.
// One byte more than the largest datagram is asked for, so one too long
// shows as that and is dropped rather than read cut short.
void pump_socket(std::int32_t sock, meet::Client& client) {
    SocketSink sink(sock);
    std::uint8_t buf[meet::kMaxDatagram + 1];
    for (int i = 0; i < 32; ++i) {
        sockaddr_in from{};
        socklen_t from_len = sizeof(from);
        const s32 got = net_recvfrom(sock, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (got <= 0) break;
        if (static_cast<std::size_t>(got) > meet::kMaxDatagram) continue;
        const meet::Addr source{ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)};
        client.receive(buf, static_cast<std::size_t>(got), source, now_ms(), sink);
    }
    client.tick(now_ms(), sink);
}

// Not a secret (the pair secret is what proves a Punch): only something
// this console's replies can be told apart by.
std::array<std::uint8_t, 8> make_nonce(std::int32_t sock) {
    const std::uint64_t t = gettime() ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(sock)) << 40);
    std::array<std::uint8_t, 8> nonce{};
    for (std::size_t i = 0; i < nonce.size(); ++i) nonce[i] = static_cast<std::uint8_t>(t >> (8 * i));
    return nonce;
}

bool find_server(meet::Addr& server) {
    NetServer resolved;
    std::string error;
    if (!ResolveServer(meet::kServerHost, meet::kServerPort, resolved, error)) {
        logf("Meeting server: %s could not be found (%s).\n", meet::kServerHost, error.c_str());
        return false;
    }
    server = meet::Addr{resolved.ip, resolved.port};
    return true;
}

std::string port_forward_hint(const std::string& lan_ip_text) {
    return tr("Forward UDP port 53780 on your router to {1}. Give friends your public IP address (search \"what is my IP\" on a phone to find it).",
              {lan_ip_text});
}

// What a joiner is told when the server refuses the room.
std::string join_refused_text(std::uint8_t reason) {
    switch (reason) {
        case meet::kErrNoSuchRoom:
            return tr("No room has that code. Check it with the host. A room closes when its host starts the game.");
        case meet::kErrRoomFull:
            return tr("That room is full.");
        case meet::kErrGameMismatch:
        case meet::kErrRevisionMismatch:
            return tr("That room is for another game or another version of this game.");
        case meet::kErrRateLimited:
        case meet::kErrServerBusy:
            return tr("The meeting server is busy. Wait a moment and try again.");
        default:
            return tr("The meeting server could not put this Wii in that room (error {1}).", {std::to_string(reason)});
    }
}

}  // namespace

meet::RoomRequest MeetGcLanRequest(const std::string& game_id, std::uint8_t disc_rev, std::uint32_t lan_ip,
                                   std::uint16_t lan_port) {
    meet::RoomRequest request;
    request.mode = meet::kModeLan;
    for (std::size_t i = 0; i < request.game.size(); ++i) request.game[i] = i < game_id.size() ? game_id[i] : '0';
    request.disc_rev = disc_rev;
    request.max_players = 8;  // the Broadband Adapter games' LAN mode tops out at 8 consoles
    request.pack_hash = 0;
    request.local = meet::Addr{lan_ip, lan_port};
    return request;
}

bool MeetJoinRoom(std::int32_t sock, const meet::Code& code, const meet::RoomRequest& request, meet::Addr& host,
                  std::string& player_error) {
    meet::Addr server;
    if (!find_server(server)) {
        player_error = tr("Could not reach the meeting server. Check your internet connection, or join with the host's IP address instead.");
        return false;
    }
    meet::Client client(server, request, make_nonce(sock));
    SocketSink sink(sock);
    const std::uint32_t started = now_ms();
    client.join(code, started, sink);

    // The server's part takes at most kRequestGiveUpMs, the Punch at most
    // kPunchForMs; after the path opens, Punch is still answered for 2 s so
    // a host whose own reply was lost hears back (PROTOCOL.md).
    constexpr std::uint32_t kGraceMs = 2000;
    constexpr std::uint32_t kGiveUpMs = 15000;
    bool joined_logged = false;
    std::uint32_t opened_at = 0;
    bool opened = false;
    for (;;) {
        usleep(10000);
        pump_socket(sock, client);
        const std::uint32_t now = now_ms();
        const meet::Client::State state = client.state();
        if (state == meet::Client::State::failed) {
            if (client.failure() == meet::Client::Failure::no_answer) {
                logf("Meeting server: no answer from the server at %s.\n", meet::log_ip(server.ip).c_str());
                player_error = tr("Could not reach the meeting server. Check your internet connection, or join with the host's IP address instead.");
            } else {
                logf("Meeting server: the server refused to join the room (error %u).\n",
                     static_cast<unsigned>(client.error_reason()));
                player_error = join_refused_text(client.error_reason());
            }
            return false;
        }
        if (state == meet::Client::State::closed) {
            logf("Meeting server: the room closed while joining (reason %u).\n",
                 static_cast<unsigned>(client.closed_reason()));
            player_error = join_refused_text(meet::kErrNoSuchRoom);
            return false;
        }
        if (state == meet::Client::State::in_room) {
            if (!joined_logged) {
                joined_logged = true;
                logf("Meeting server: joined a room as member %u (this router's outside address %s).\n",
                     static_cast<unsigned>(client.member_id()), meet::log_ip(client.public_addr().ip).c_str());
            }
            const meet::Member* room_host = client.find(0);
            if (room_host != nullptr && room_host->open && !opened) {
                opened = true;
                opened_at = now;
                host = room_host->path;
                logf("Meeting server: a direct path to the host is open, at %s%s.\n", meet::log_ip(host.ip).c_str(),
                     meet::is_private_ipv4(host.ip) ? " (same home network)" : "");
            }
            if (opened && now - opened_at >= kGraceMs) break;
            if (!opened && (room_host == nullptr || room_host->gave_up)) {
                logf("Meeting server: the host %s.\n",
                     room_host == nullptr ? "is not in the room" : "did not answer the hole punch for 5 seconds");
                client.leave(sink);
                player_error = tr("Could not connect to the host directly. The host can forward UDP port 53780 on their router, then you can join with their IP address.");
                return false;
            }
        }
        if (now - started >= kGiveUpMs) {
            logf("Meeting server: joining took too long.\n");
            client.leave(sink);
            player_error = tr("Could not reach the meeting server. Check your internet connection, or join with the host's IP address instead.");
            return false;
        }
    }
    // From here the socket is the game's.
    client.leave(sink);
    return true;
}

bool MeetHostRoom::Open(const meet::RoomRequest& request, const std::string& lan_ip_text) {
    Close();
    lan_ip_text_ = lan_ip_text;
    open_failed_ = true;
    meet::Addr server;
    if (!find_server(server)) return false;
    const s32 sock = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        logf("Meeting server: the host's UDP socket could not be opened (%d).\n", static_cast<int>(sock));
        return false;
    }
    sockaddr_in bind_addr{};
    bind_addr.sin_len = sizeof(bind_addr);
    bind_addr.sin_family = AF_INET;
    bind_addr.sin_port = htons(request.local.port);
    bind_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    // IOS /dev/net/ip/top uses bit 4 for nonblocking (netsock.cpp).
    constexpr u32 kIosNonBlock = 4u;
    const s32 flags = net_bind(sock, reinterpret_cast<sockaddr*>(&bind_addr), sizeof(bind_addr)) < 0
                          ? -1
                          : net_fcntl(sock, F_GETFL, 0);
    if (flags < 0 || net_fcntl(sock, F_SETFL, static_cast<u32>(flags) | kIosNonBlock) < 0) {
        logf("Meeting server: the host's socket could not use UDP port %u.\n", static_cast<unsigned>(request.local.port));
        net_close(sock);
        return false;
    }
    sock_ = sock;
    open_failed_ = false;
    client_.emplace(server, request, make_nonce(sock));
    SocketSink sink(sock_);
    client_->create(now_ms(), sink);
    logf("Meeting server: asking %s for a room.\n", meet::log_ip(server.ip).c_str());
    return true;
}

void MeetHostRoom::Pump() {
    if (sock_ < 0 || !client_) return;
    pump_socket(sock_, *client_);
    const meet::Client& c = *client_;
    if (c.state() != logged_state_) {
        logged_state_ = c.state();
        if (c.state() == meet::Client::State::in_room) {
            logf("Meeting server: room ready for %u players (this router's outside address %s).\n",
                 static_cast<unsigned>(8), meet::log_ip(c.public_addr().ip).c_str());
        } else if (c.state() == meet::Client::State::failed) {
            logf("Meeting server: no room (%s %u).\n",
                 c.failure() == meet::Client::Failure::no_answer ? "no answer" : "refused, error",
                 static_cast<unsigned>(c.error_reason()));
        } else if (c.state() == meet::Client::State::closed) {
            logf("Meeting server: the server closed the room (reason %u).\n",
                 static_cast<unsigned>(c.closed_reason()));
        }
    }
    if (c.connected_count() != logged_connected_ || c.unreachable_count() != logged_unreachable_) {
        logged_connected_ = c.connected_count();
        logged_unreachable_ = c.unreachable_count();
        logf("Meeting server: %u friend(s) connected directly, %u could not be reached.\n",
             static_cast<unsigned>(logged_connected_), static_cast<unsigned>(logged_unreachable_));
    }
}

std::string MeetHostRoom::Status() const {
    if (open_failed_ || !client_ || client_->state() == meet::Client::State::failed) {
        return std::string(tr("Could not get a room code from the meeting server.")) + "\n" +
               port_forward_hint(lan_ip_text_);
    }
    const meet::Client& c = *client_;
    if (c.state() == meet::Client::State::asking || c.state() == meet::Client::State::idle)
        return tr("Getting a room code...");
    if (c.state() == meet::Client::State::closed) {
        return std::string(tr("The meeting server closed the room.")) + "\n" + port_forward_hint(lan_ip_text_);
    }
    std::string text = tr("Room code: {1}\nFriends choose Join over the internet and enter this code. Press Start once everyone has connected. Connected: {2}",
                          {meet::format_room_code(c.code()), std::to_string(c.connected_count())});
    if (c.unreachable_count() > 0)
        text += std::string("\n") + tr("A friend could not connect directly.") + "\n" + port_forward_hint(lan_ip_text_);
    return text;
}

bool MeetHostRoom::TakeChanged() {
    std::string now = Status();
    if (now == shown_) return false;
    shown_ = std::move(now);
    return true;
}

void MeetHostRoom::Close() {
    if (sock_ >= 0) {
        if (client_) {
            SocketSink sink(sock_);
            client_->leave(sink);
        }
        net_close(sock_);
        sock_ = -1;
    }
    client_.reset();
}

}  // namespace riftwii::wii

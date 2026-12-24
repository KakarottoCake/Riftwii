// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The meeting server on the Wii's sockets (meetsession.hpp). The protocol
// and its checks are platform-free in src/net/meet.cpp; this file only
// moves datagrams, keeps time and turns the outcome into words.
#include "meetsession.hpp"

#include <fcntl.h>
#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <wiiuse/wpad.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "i18n.hpp"
#include "log.hpp"
#include "ios_reload.hpp"
#include "netsock.hpp"
#include "progress.hpp"
#include "skin.hpp"

namespace riftwii::wii {
namespace {

std::uint32_t now_ms() {
    return static_cast<std::uint32_t>(ticks_to_millisecs(gettime()));
}

// A real Wii's network stack takes 8-byte addresses (length, family, port,
// IPv4) and refuses a send labelled with sockaddr_in's 16 bytes (error -22).
// libogc passes the size here straight through (net_bind and net_connect fix
// it), and Dolphin doesn't check, so this only failed on real consoles.
constexpr socklen_t kIosAddressSize = 8;

class SocketSink final : public meet::Sink {
public:
    explicit SocketSink(std::int32_t sock) : sock_(sock) {}
    void send(const meet::Addr& to, const meet::Datagram& d) override {
        sockaddr_in addr{};
        addr.sin_len = kIosAddressSize;
        addr.sin_family = AF_INET;
        addr.sin_port = htons(to.port);
        addr.sin_addr.s_addr = htonl(to.ip);
        // A send that fails is like a lost datagram: the client retries. Say
        // so in the log, or a hardware-only send failure looks like silence.
        const s32 sent = net_sendto(sock_, d.bytes.data(), static_cast<s32>(d.size), 0,
                                    reinterpret_cast<sockaddr*>(&addr), kIosAddressSize);
        if (sent != static_cast<s32>(d.size)) {
            logf("Meeting server: sending %u bytes to %s (UDP port %u) failed (result %d).\n",
                 static_cast<unsigned>(d.size), meet::log_ip(to.ip).c_str(), static_cast<unsigned>(to.port),
                 static_cast<int>(sent));
        }
    }

private:
    std::int32_t sock_;
};

// Everything waiting on the (nonblocking) socket, then the client's timers.
// One byte more than the largest datagram is asked for, so one too long
// shows as that and is dropped rather than read cut short. `datagrams` and
// `bytes` count everything that reached the socket, decoded or not.
void pump_socket(std::int32_t sock, meet::Client& client, MeetReceiveStats& received) {
    SocketSink sink(sock);
    std::uint8_t buf[meet::kMaxDatagram + 1];
    for (int i = 0; i < 32; ++i) {
        sockaddr_in from{};
        socklen_t from_len = kIosAddressSize;
        const s32 got = net_recvfrom(sock, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &from_len);
        if (got < 0) {
            // An empty queue is normal. Report a persistent error only once per attempt.
            if (got != -EAGAIN && got != -EWOULDBLOCK && !received.logged_error) {
                logf("Meeting server: receiving failed (result %d).\n", static_cast<int>(got));
                received.logged_error = true;
            }
            break;
        }
        ++received.datagrams;
        received.bytes += static_cast<unsigned>(got);
        if (static_cast<std::size_t>(got) > meet::kMaxDatagram) continue;
        const meet::Addr source{ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)};
        client.receive(buf, static_cast<std::size_t>(got), source, now_ms(), sink);
    }
    client.tick(now_ms(), sink);
}

// Not a secret (the server's cookie and the pair secret are what prove a
// request and a Punch): only something this attempt's replies can be told
// apart by, the Created for its Create and the replies to its Punches. New
// for every attempt, as the clock moves on.
std::array<std::uint8_t, 8> make_nonce(std::int32_t sock) {
    // A count of calls in the top bytes too, so two attempts differ even if
    // the clock read the same.
    static std::uint32_t calls = 0;
    ++calls;
    const std::uint64_t t = gettime() ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(sock)) << 40) ^
                            (static_cast<std::uint64_t>(calls) << 48);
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

// The short port-forward way, for the host's box (its six lines also
// hold the code).
std::string port_forward_hint(const std::string& lan_ip_text) {
    return tr("Or forward UDP port 53780 on your router to {1} and give friends your public IP address.", {lan_ip_text});
}

// Whether B can stop the join: a GameCube controller in a Wii's own port,
// or a Wii Remote while their stack still runs (the launch shuts it down
// before an IOS reload). A USB GameCube adapter is already stopped by
// then, so with only that the note leaves B out and the join ends by
// itself (15 s at most).
bool can_cancel() {
    if ((PAD_ScanPads() & 0xFu) != 0) return true;
    if (wii_remotes_released()) return false;
    for (int i = 0; i < 4; ++i) {
        u32 type = 0;
        if (WPAD_Probe(i, &type) == WPAD_ERR_NONE) return true;
    }
    return false;
}

// B held on either of those. Held, not pressed: the launch screen's own
// look at the pads takes the presses.
bool cancel_held() {
    PAD_ScanPads();
    for (int i = 0; i < 4; ++i) {
        if ((PAD_ButtonsHeld(i) & PAD_BUTTON_B) != 0) return true;
    }
    if (wii_remotes_released()) return false;
    WPAD_ScanPads();
    for (int i = 0; i < 4; ++i) {
        if ((WPAD_ButtonsHeld(i) & (WPAD_BUTTON_B | WPAD_CLASSIC_BUTTON_B)) != 0) return true;
    }
    return false;
}

// A host room's table of paths, one slot per member id (meet::PathSlot):
// 1536 bytes of MEM2, so every friend that ever connected is reached again
// at the launch, however many came and went.
constexpr std::size_t kPathTableBytes = meet::kPathSlots * sizeof(meet::PathSlot);

meet::PathSlot* take_path_table() {
    u8* block = skin::Mem2Alloc(kPathTableBytes, skin::Mem2Part::MeetingRoom);
    if (block == nullptr) {
        logf("Meeting server: no MEM2 for the room's path table (%u bytes), so no room is asked for.\n",
             static_cast<unsigned>(kPathTableBytes));
        return nullptr;
    }
    std::memset(block, 0, kPathTableBytes);
    return reinterpret_cast<meet::PathSlot*>(block);
}

void give_back(meet::PathSlot*& table) {
    if (table == nullptr) return;
    skin::Mem2Release(reinterpret_cast<u8*>(table), kPathTableBytes);
    table = nullptr;
}

// The paths a host's room opened, for that host's launch to send to once
// more from the game's socket (MeetHostReopenPaths). Only the addresses:
// the joiner's game drops what comes, so the datagram only has to leave
// through the host's router. The room's MEM2 table moves here at Finish
// (a room never opens without one). 24 bytes of .bss. The table is given back at the next room (or Cancel), never during
// a launch, whose MEM2 is the game's next.
struct HostPaths {
    std::uint32_t attempt = 0;  // the room (MeetHostRoom::Open) they came from
    meet::Code code{};
    meet::PathSlot* table = nullptr;
    std::size_t count = 0;
    bool everyone = false;  // each friend who tried the code came in (Client::everyone_came_in)
};
HostPaths g_host_paths;

// The meeting server's address as the menu found it before a code join
// (MeetWarmUp), so the launch never waits on a name lookup of its own.
meet::Addr g_warm_server{};
std::uint32_t g_warm_ms = 0;

void forget_host_paths() {
    give_back(g_host_paths.table);
    g_host_paths = HostPaths{};
}
// Counts host rooms: only the paths of the latest one are ever used, so a
// launch never sends to an earlier room's friends.
std::uint32_t g_host_attempt = 0;

std::string room_refused_text(std::uint8_t reason) {
    if (reason == meet::kErrRateLimited || reason == meet::kErrServerBusy)
        return tr("The meeting server is busy. Wait a moment and try again.");
    return tr("The meeting server could not put this Wii in that room (error {1}).", {std::to_string(reason)});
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
        default:
            return room_refused_text(reason);
    }
}

}  // namespace

meet::RoomRequest MeetGcLanRequest(const std::string& game_id, std::uint8_t disc_rev, std::uint32_t lan_ip,
                                   std::uint16_t lan_port, bool listed) {
    meet::RoomRequest request;
    request.mode = meet::kModeLan;
    for (std::size_t i = 0; i < request.game.size(); ++i) request.game[i] = i < game_id.size() ? game_id[i] : '0';
    request.disc_rev = disc_rev;
    request.max_players = 8;  // the Broadband Adapter games' LAN mode tops out at 8 consoles
    request.pack_hash = 0;
    request.local = meet::Addr{lan_ip, lan_port};
    request.is_public = listed;
    return request;
}

bool MeetJoinRoom(std::int32_t sock, const meet::Code& code, const meet::RoomRequest& request, meet::Addr& host,
                  std::string& player_error) {
    ProgressStage(tr("Joining the LAN play room"), "Joining the LAN play room", 0);
    if (can_cancel())
        ProgressNote(tr("Joining the room... Hold B to stop."), "Joining the room... Hold B to stop.");
    else
        ProgressNote(tr("Joining the room..."), "Joining the room...");
    // Only the address the menu found: a lookup here could take longer than
    // the whole join is allowed to.
    const meet::Addr server = g_warm_server;
    if (server.ip == 0 || now_ms() - g_warm_ms > 10u * 60u * 1000u) {
        logf("Meeting server: no address from the menu's lookup, so the room is not joined.\n");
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
    MeetReceiveStats received;
    std::uint32_t opened_at = 0;
    bool opened = false;
    // After Closed, the host's PunchReply may still be on its way (it can
    // come after the server's Closed): taken for a moment more.
    constexpr std::uint32_t kLateReplyMs = 1000;
    std::uint32_t closed_at = 0;
    bool closed_seen = false;
    for (;;) {
        usleep(10000);
        pump_socket(sock, client, received);
        const std::uint32_t now = now_ms();
        const meet::Client::State state = client.state();
        if (cancel_held()) {
            logf("Meeting server: the player stopped joining the room.\n");
            client.leave(sink);
            player_error = tr("Joining the room was stopped.");
            return false;
        }
        if (state == meet::Client::State::failed) {
            if (client.failure() == meet::Client::Failure::no_answer) {
                logf("Meeting server: no answer from the server at %s.\n", meet::log_ip(server.ip).c_str());
                player_error = tr("Could not reach the meeting server. Check your internet connection, or join with the host's IP address instead.");
            } else {
                logf("Meeting server: the server refused to join the room (error %u).\n",
                     static_cast<unsigned>(client.error_reason()));
                player_error = join_refused_text(client.error_reason());
            }
            logf("Meeting server: %u datagram(s), %u bytes, arrived during the join attempt.\n",
                 received.datagrams, received.bytes);
            return false;
        }
        // The host closes the room as it starts its game. A path that is
        // already open stays open: that is a success, not a failure.
        if (state == meet::Client::State::closed) {
            // The host's Punch may have come in the same batch as Closed,
            // before the check below saw the path open: it is kept.
            if (!closed_seen) {
                closed_seen = true;
                closed_at = now;
            }
            if (!opened) {
                if (const std::optional<meet::Addr> kept = client.opened_path_of(0)) {
                    opened = true;
                    host = *kept;
                    logf("Meeting server: a direct path to the host is open, at %s%s.\n", meet::log_ip(host.ip).c_str(),
                         meet::is_private_ipv4(host.ip) ? " (same home network)" : "");
                }
            }
            // Never past the join's own limit.
            if (!opened && now - closed_at < kLateReplyMs && now - started < kGiveUpMs) continue;
            logf("Meeting server: the room closed while joining (reason %u)%s.\n",
                 static_cast<unsigned>(client.closed_reason()), opened ? ", after the path to the host opened" : "");
            if (opened) return true;
            player_error = tr("The host has already started the game, so the room is closed. Ask the host for a new room.");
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
        // An open path gets its whole kGraceMs, even past the limit.
        if (!opened && now - started >= kGiveUpMs) {
            logf("Meeting server: joining took too long.\n");
            logf("Meeting server: %u datagram(s), %u bytes, arrived during the join attempt.\n",
                 received.datagrams, received.bytes);
            client.leave(sink);
            player_error =
                joined_logged
                    ? tr("Could not connect to the host directly. The host can forward UDP port 53780 on their router, then you can join with their IP address.")
                    : tr("Could not reach the meeting server. Check your internet connection, or join with the host's IP address instead.");
            return false;
        }
    }
    // From here the socket is the game's.
    client.leave(sink);
    return true;
}

bool MeetHostRoom::Open(const meet::RoomRequest& request, const std::string& lan_ip_text) {
    Close();
    attempt_ = ++g_host_attempt;
    forget_host_paths();
    lan_ip_text_ = lan_ip_text;
    listed_ = request.is_public;
    open_failed_ = true;
    no_memory_ = false;
    // Every friend's path, for the launch: without it, no room (the box
    // shows the port-forward way).
    table_ = take_path_table();
    if (table_ == nullptr) {
        no_memory_ = true;
        return false;
    }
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
    received_ = {};
    logged_state_ = meet::Client::State::idle;
    logged_connected_ = 0;
    logged_unreachable_ = 0;
    client_.emplace(server, request, make_nonce(sock));
    client_->attach_path_table(table_);
    server_ip_ = server.ip;
    // A late reply to an earlier attempt (same port) can still come: the
    // client takes only the Created that echoes this attempt's nonce and
    // public flag (protocol version 2), so it is sent at once.
    SocketSink sink(sock_);
    client_->create(now_ms(), sink);
    logf("Meeting server: asking %s for a room.\n", meet::log_ip(server_ip_).c_str());
    return true;
}

void MeetHostRoom::Pump() {
    if (sock_ < 0 || !client_) return;
    pump_socket(sock_, *client_, received_);
    const meet::Client& c = *client_;
    if (c.state() != logged_state_) {
        logged_state_ = c.state();
        if (c.state() == meet::Client::State::in_room) {
            logf("Meeting server: %s room ready for %u players (this router's outside address %s).\n",
                 listed_ ? "public" : "unlisted", static_cast<unsigned>(c.max_players()),
                 meet::log_ip(c.public_addr().ip).c_str());
        } else if (c.state() == meet::Client::State::failed) {
            logf("Meeting server: no room (%s %u; %u room replies not for this request).\n",
                 c.failure() == meet::Client::Failure::no_answer ? "no answer" : "refused, error",
                 static_cast<unsigned>(c.error_reason()), static_cast<unsigned>(c.dropped_created()));
            logf("Meeting server: %u datagram(s), %u bytes, arrived at the host's socket.\n",
                 received_.datagrams, received_.bytes);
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

// At most six lines of the box at 16 points (PopupBox::kBodyLines), in
// every language: the code on a line of its own, then one short sentence.
std::string MeetHostRoom::Status() const {
    if (!open_failed_ && !client_) return tr("Getting a room code...");  // before Open
    if (no_memory_)
        return std::string(tr("No room code: not enough memory.")) + "\n" + port_forward_hint(lan_ip_text_);
    if (client_ && client_->failure() == meet::Client::Failure::refused)
        return room_refused_text(client_->error_reason()) + "\n" + port_forward_hint(lan_ip_text_);
    if (open_failed_ || !client_ || client_->state() == meet::Client::State::failed) {
        return std::string(tr("No room code: the meeting server could not be reached.")) + "\n" +
               port_forward_hint(lan_ip_text_);
    }
    const meet::Client& c = *client_;
    if (c.state() == meet::Client::State::asking || c.state() == meet::Client::State::idle)
        return tr("Getting a room code...");
    if (c.state() == meet::Client::State::closed) {
        return std::string(tr("The meeting server closed the room.")) + "\n" + port_forward_hint(lan_ip_text_);
    }
    // The code's own line says which kind of room this is (the Room setting),
    // so a host who forgot it sees it before pressing Start.
    const std::string shown_code = meet::format_room_code(c.code());
    std::string text = (listed_ ? tr("Public room code: {1}", {shown_code}) : tr("Unlisted room code: {1}", {shown_code})) + "\n";
    if (c.unreachable_count() > 0) {
        text += std::string(tr("A friend could not connect directly.")) + "\n" + port_forward_hint(lan_ip_text_);
    } else {
        // A public room is for strangers too: say so rather than the friends' line.
        text += std::string(listed_ ? tr("The code is on riftwii.com/rooms, so anyone can join.")
                                    : tr("Friends choose Join over the internet and enter this code.")) + "\n" +
                tr("Nobody can join after you press Start.");
    }
    text += "\n" + tr("Friends ready: {1}", {std::to_string(c.connected_count())});
    return text;
}

bool MeetHostRoom::TakeChanged() {
    std::string now = Status();
    if (now == shown_) return false;
    shown_ = std::move(now);
    return true;
}

void MeetHostRoom::Finish() {
    if (sock_ >= 0 && client_ && client_->state() == meet::Client::State::in_room) {
        // A friend whose path opened a moment ago may still be waiting for
        // this Wii's answer to its Punch (PROTOCOL.md: 2 s).
        const std::uint32_t started = now_ms();
        while (client_->opened_within(now_ms(), 2000) && now_ms() - started < 2000) {
            usleep(10000);
            pump_socket(sock_, *client_, received_);
        }
        forget_host_paths();
        g_host_paths.attempt = attempt_;
        g_host_paths.code = client_->code();
        g_host_paths.count = client_->opened_path_count();
        // Asked now, after the wait above: the server may have closed the
        // room during it.
        g_host_paths.everyone = client_->everyone_came_in(now_ms());
        g_host_paths.table = table_;  // the launch's now
        table_ = nullptr;
    }
    Leave();
    attempt_ = 0;  // done: the paths are the launch's now, not this room's to forget
}

void MeetHostRoom::Close() {
    // Backed out: this room's paths are never sent to.
    if (attempt_ != 0 && g_host_paths.attempt == attempt_) forget_host_paths();
    Leave();
}

void MeetHostRoom::Leave() {
    if (sock_ >= 0) {
        if (client_) {
            SocketSink sink(sock_);
            client_->leave(sink);
        }
        net_close(sock_);
        sock_ = -1;
    }
    client_.reset();
    give_back(table_);  // still this room's (Finish hands it on)
}

bool MeetHostNeedsPort() {
    return g_host_paths.attempt != g_host_attempt || !g_host_paths.everyone;
}

void MeetHostReopenPaths(std::int32_t sock) {
    // Used once: the table itself is given back at the next room.
    const HostPaths& saved = g_host_paths;
    const std::size_t count = saved.count;
    // Only the latest room's (Cancel forgets a room's paths, Open starts a
    // new attempt). No age limit: a long wait in the launch doesn't close
    // them, the joiners' games keep their own routers' ways open with a
    // Hello every second, and this send opens the host's again.
    const bool fresh = saved.attempt == g_host_attempt;
    g_host_paths.count = 0;
    g_host_paths.attempt = 0;
    if (count == 0 || !fresh || saved.table == nullptr) return;
    SocketSink sink(sock);
    const std::array<std::uint8_t, 8> no_nonce{};
    meet::Datagram d;
    meet::encode_punch(saved.code, 0, true, meet::Secret{}, no_nonce, d);
    for (int round = 0; round < 3; ++round) {
        for (std::size_t i = 0; i < meet::kPathSlots; ++i) {
            meet::Addr path;
            if (meet::read_path_slot(saved.table[i], path)) sink.send(path, d);
        }
    }
    logf("Meeting server: the game's socket tried to reopen paths to %u friend(s).\n",
         static_cast<unsigned>(count));
}

bool MeetWarmUp() {
    g_warm_server = meet::Addr{};
    std::string error;
    if (!NetStart(error, true)) {
        logf("Meeting server: the network did not start before the launch (%s).\n", error.c_str());
        return false;
    }
    meet::Addr server;
    if (!find_server(server)) return false;
    g_warm_server = server;
    g_warm_ms = now_ms();
    return true;
}

}  // namespace riftwii::wii

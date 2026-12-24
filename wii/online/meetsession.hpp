// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "riftwii/meet.hpp"

// The meeting server (riftwii/meet.hpp) on the Wii's sockets: room codes
// for playing over the internet without forwarding a port on the router.
// GameCube LAN play uses it now (issue #794); netplay rooms can use the
// same calls with their own mode and pack hash.
namespace riftwii::wii {

// The request for a GameCube LAN play room: mode 1, the disc's ID and
// revision, 8 players, and this Wii's LAN address and port as the hint for
// a friend behind the same router. `listed` puts a host's room on
// riftwii.com/rooms (the server fixes that when the room is created; a
// joiner's request ignores it). Unlisted by default.
meet::RoomRequest MeetGcLanRequest(const std::string& game_id, std::uint8_t disc_rev, std::uint32_t lan_ip,
                                   std::uint16_t lan_port, bool listed = false);

// Joins the room `code` from `sock` (a bound, nonblocking UDP socket the
// game keeps afterwards) and opens a direct path to its host. On success
// `host` is the host's address as that path reaches it, and this Wii has
// left the room (the server's part is over). Takes up to about 15
// seconds. On failure `player_error` says what happened, in the menu's
// language, and suggests joining with the host's address where that helps.
bool MeetJoinRoom(std::int32_t sock, const meet::Code& code, const meet::RoomRequest& request, meet::Addr& host,
                  std::string& player_error);

// The host's launch, on the game's socket once it is bound: sends to each
// friend whose path the room opened, so the host's router lets their
// traffic in again after the gap of the launch. The joiner's game drops
// these (RWBA kind 0x1B) without a reply. Nothing unless the last room was finished for this launch.
void MeetHostReopenPaths(std::int32_t sock);

// Whether the host's launch still needs a port on the router: not when the
// room just finished brought every friend in by its code and was still open
// on a server that answers. A room the server closed, or a server gone
// silent, needs one, as friends may then try the host's address. Ask before
// MeetHostReopenPaths, which is done with the room.
bool MeetHostNeedsPort();

// Before a launch that joins by room code, from the menu (with a box up):
// starts the network and looks up the meeting server, which MeetJoinRoom
// then uses (for ten minutes). False when it can't be found: the launch
// would fail at once, so the menu says so instead.
bool MeetWarmUp();

struct MeetReceiveStats {
    unsigned datagrams = 0;
    unsigned bytes = 0;
    bool logged_error = false;
};

// A host's room, while its pre-launch screen waits for friends: its own
// socket on the port the game will use, so the router keeps the same
// outside port for the game. Nothing here blocks except Open's name lookup.
class MeetHostRoom {
public:
    MeetHostRoom() = default;
    MeetHostRoom(const MeetHostRoom&) = delete;
    MeetHostRoom& operator=(const MeetHostRoom&) = delete;
    ~MeetHostRoom() { Close(); }

    // Opens the socket on `request.local.port` and asks for a room. False
    // (and Status shows the port-forward way) when that can't start.
    // `lan_ip_text` is this Wii's home address, for the port-forward hint.
    bool Open(const meet::RoomRequest& request, const std::string& lan_ip_text);
    // Reads what came in and sends what is due. Call it every frame or so.
    void Pump();
    // The text for the host's screen: the code and how many friends have
    // connected, or the port-forward way when there is no room or a
    // friend could not connect directly.
    std::string Status() const;
    // Whether Status changed since the last call.
    bool TakeChanged();
    // Right before the launch is committed (after every other question):
    // answers Punch a moment longer if a path has just opened, keeps the
    // opened paths for MeetHostReopenPaths, then leaves the room.
    void Finish();
    // Backing out: leaves the room (which closes it), frees the port and
    // forgets this room's paths, so no launch sends to them.
    void Close();

private:
    void Leave();

    std::int32_t sock_ = -1;
    std::uint32_t server_ip_ = 0;
    std::uint32_t attempt_ = 0;  // which room this is (g_host_attempt)
    meet::PathSlot* table_ = nullptr;  // MEM2, every opened path by member id
    std::optional<meet::Client> client_;
    std::string lan_ip_text_;
    bool open_failed_ = false;
    bool listed_ = false;  // the room is on riftwii.com/rooms (the request's public flag)
    bool no_memory_ = false;  // no MEM2 for the path table: no room
    MeetReceiveStats received_;
    std::string shown_;
    // What was last logged, so each change is logged once.
    meet::Client::State logged_state_ = meet::Client::State::idle;
    std::size_t logged_connected_ = 0;
    std::size_t logged_unreachable_ = 0;
};

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The meeting server's public room list (GET /v1/rooms, RiftWii/riftwii-meet
// docs/PROTOCOL.md "Room list"), for joining a GameCube LAN room without
// typing its code. The answer is untrusted: it is bounded, and every field
// of every room is checked here, whatever the server was asked to filter.

#include <cstddef>
#include <cstdint>
#include <string>

namespace riftwii {

constexpr std::size_t kRoomListMaxBytes = 64u << 10;
constexpr std::size_t kRoomListMaxEntries = 200;

// Fixed-size records: the list never grows with network input.
struct RoomListing {
    char code[10]{};  // as format_room_code writes it: "KART-42QX"
    std::uint8_t players = 0;
    std::uint8_t max = 0;
};

// The list's address for one game; empty for an ID that is not six capital
// letters or digits (nothing else goes into a URL).
std::string room_list_url(const std::string& game_id);

// The rooms of `game_id`, revision `revision`, that have a free seat. At
// most kRoomListMaxEntries entries are read. A bad or unwanted entry is
// left out and counted in `skipped`; an answer that is not the list's JSON
// fails closed with nothing listed.
bool parse_room_list(const char* text, std::size_t bytes, const std::string& game_id, std::uint8_t revision,
                     RoomListing* out, std::size_t capacity, std::size_t& count, std::size_t& skipped,
                     std::string& error);

}  // namespace riftwii

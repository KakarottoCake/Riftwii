// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/roomlist.hpp"

#include <algorithm>
#include <cstring>

#include "riftwii/jsonreader.hpp"
#include "riftwii/meet.hpp"

namespace riftwii {
namespace {

// What one entry said; `valid` drops to false for a field of the wrong kind.
struct RoomFields {
    std::string code, game, mode;
    std::uint64_t revision = 0, players = 0, max = 0;
    unsigned seen = 0;  // one bit per known field
    bool valid = true;
};

constexpr unsigned kSeenCode = 1, kSeenGame = 2, kSeenMode = 4, kSeenRevision = 8, kSeenPlayers = 16, kSeenMax = 32;
constexpr unsigned kSeenAll = 63;

// False only for broken JSON.
bool read_text_field(JsonReader& reader, std::string& field, bool& valid) {
    if (reader.peek() != '"') {
        valid = false;
        return reader.skip_value(2);
    }
    if (!reader.string(field)) return false;
    if (reader.last_overlong()) valid = false;
    return true;
}

bool read_number_field(JsonReader& reader, std::uint64_t& field, bool& valid) {
    const char next = reader.peek();
    if (next != '-' && (next < '0' || next > '9')) {
        valid = false;
        return reader.skip_value(2);
    }
    bool whole = false;
    if (!reader.number(field, whole)) return false;
    if (!whole) valid = false;
    return true;
}

bool read_room(JsonReader& reader, RoomFields& room) {
    if (!reader.take('{')) return false;
    if (reader.take('}')) return true;
    for (;;) {
        std::string key;
        if (!reader.string(key) || !reader.take(':')) return false;
        unsigned field = 0;
        if (key == "code") field = kSeenCode;
        else if (key == "game") field = kSeenGame;
        else if (key == "mode") field = kSeenMode;
        else if (key == "rev") field = kSeenRevision;
        else if (key == "players") field = kSeenPlayers;
        else if (key == "max") field = kSeenMax;
        // Two answers for one field: neither is believed.
        if (room.seen & field) room.valid = false;
        room.seen |= field;
        bool read;
        if (field == kSeenCode) read = read_text_field(reader, room.code, room.valid);
        else if (field == kSeenGame) read = read_text_field(reader, room.game, room.valid);
        else if (field == kSeenMode) read = read_text_field(reader, room.mode, room.valid);
        else if (field == kSeenRevision) read = read_number_field(reader, room.revision, room.valid);
        else if (field == kSeenPlayers) read = read_number_field(reader, room.players, room.valid);
        else if (field == kSeenMax) read = read_number_field(reader, room.max, room.valid);
        else read = reader.skip_value(2);
        if (!read) return false;
        if (reader.take(',')) continue;
        return reader.take('}');
    }
}

// The room as a listing, when it is one this game can join.
bool wanted_room(const RoomFields& room, const std::string& game_id, std::uint8_t revision, RoomListing& listing) {
    if (!room.valid || room.seen != kSeenAll) return false;
    if (room.mode != "lan" || room.game != game_id || room.revision != revision) return false;
    // A room of one, or of more than the protocol holds, is not one of ours;
    // a full one has no seat to offer.
    if (room.max < 2 || room.max > meet::kMaxPeers + 1) return false;
    if (room.players < 1 || room.players >= room.max) return false;
    meet::Code code;
    if (!meet::parse_room_code(room.code, code)) return false;
    // Written out again from the parsed code: the server's own text is
    // never shown or saved.
    const std::string shown = meet::format_room_code(code);
    if (shown.size() >= sizeof(listing.code)) return false;
    std::memcpy(listing.code, shown.c_str(), shown.size() + 1);
    listing.players = static_cast<std::uint8_t>(room.players);
    listing.max = static_cast<std::uint8_t>(room.max);
    return true;
}

}  // namespace

std::string room_list_url(const std::string& game_id) {
    if (game_id.size() != meet::kGameIdLen) return {};
    for (const char c : game_id) {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return {};
    }
    return "https://rooms.riftwii.com/v1/rooms?game=" + game_id;
}

bool parse_room_list(const char* text, std::size_t bytes, const std::string& game_id, std::uint8_t revision,
                     RoomListing* out, std::size_t capacity, std::size_t& count, std::size_t& skipped,
                     std::string& error) {
    count = 0;
    skipped = 0;
    error.clear();
    const auto bad = [&] {
        count = 0;  // a partial list is never shown after a later error
        error = "the room list is not in a form this RiftWii reads";
        return false;
    };
    if (!text || bytes > kRoomListMaxBytes || (!out && capacity != 0)) return bad();
    capacity = std::min(capacity, kRoomListMaxEntries);
    JsonReader reader(text, bytes);
    if (!reader.take('{')) return bad();
    bool listed = false;
    if (!reader.take('}')) {
        for (;;) {
            std::string key;
            if (!reader.string(key) || !reader.take(':')) return bad();
            if (key == "rooms") {
                if (listed || !reader.take('[')) return bad();
                listed = true;
                std::size_t seen = 0;
                if (!reader.take(']')) {
                    for (;;) {
                        // Past the cap, and anything that is not an object,
                        // is read over (still checked for being JSON).
                        if (++seen > kRoomListMaxEntries || reader.peek() != '{') {
                            if (!reader.skip_value(2)) return bad();
                            ++skipped;
                        } else {
                            RoomFields room;
                            if (!read_room(reader, room)) return bad();
                            RoomListing listing;
                            bool wanted = wanted_room(room, game_id, revision, listing);
                            for (std::size_t i = 0; wanted && i < count; ++i) {
                                if (std::strcmp(out[i].code, listing.code) == 0) wanted = false;
                            }
                            if (wanted && count < capacity) out[count++] = listing;
                            else ++skipped;
                        }
                        if (reader.take(',')) continue;
                        if (!reader.take(']')) return bad();
                        break;
                    }
                }
            } else if (!reader.skip_value(1)) {
                return bad();
            }
            if (reader.take(',')) continue;
            if (!reader.take('}')) return bad();
            break;
        }
    }
    if (!listed || !reader.at_end()) return bad();
    return true;
}

}  // namespace riftwii

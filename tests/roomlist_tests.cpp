// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The public room list's parser, with made-up answers only.

#include <array>
#include <cstdio>
#include <string>

#include "riftwii/roomlist.hpp"

using namespace riftwii;

namespace {

int failures = 0;

#define CHECK(x)                                                        \
    do {                                                                \
        if (!(x)) {                                                     \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

struct Parsed {
    bool ok = false;
    std::size_t count = 0, skipped = 0;
    std::array<RoomListing, kRoomListMaxEntries> rooms{};
    std::string error;
};

Parsed parse(const std::string& text) {
    Parsed p;
    p.ok = parse_room_list(text.data(), text.size(), "GTEE01", 0, p.rooms.data(), p.rooms.size(), p.count, p.skipped,
                           p.error);
    return p;
}

// One entry with each field's JSON text given.
std::string room(const std::string& code = "\"ABCD-2345\"", const std::string& game = "\"GTEE01\"",
                 const std::string& rev = "0", const std::string& mode = "\"lan\"", const std::string& players = "2",
                 const std::string& max = "4") {
    return "{\"code\":" + code + ",\"game\":" + game + ",\"rev\":" + rev + ",\"mode\":" + mode +
           ",\"players\":" + players + ",\"max\":" + max + ",\"open_seconds\":93}";
}

std::string list(const std::string& entries) { return "{\"rooms\":[" + entries + "]}"; }

// The entry alone is left out, and the list still reads.
void left_out(const std::string& entry) {
    const Parsed p = parse(list(entry));
    CHECK(p.ok);
    CHECK(p.count == 0);
    CHECK(p.skipped == 1);
}

void fails(const std::string& text) {
    const Parsed p = parse(text);
    CHECK(!p.ok);
    CHECK(p.count == 0);
    CHECK(!p.error.empty());
}

// A distinct code for every number below 32^2.
std::string numbered_code(unsigned n) {
    const char* letters = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::string code = "\"KART-22";
    code += letters[(n / 32) % 32];
    code += letters[n % 32];
    return code + "\"";
}

void valid_lists() {
    Parsed p = parse(list(""));
    CHECK(p.ok && p.count == 0 && p.skipped == 0);

    p = parse(list(room() + "," + room("\"wxyz 6789\"", "\"GTEE01\"", "0", "\"lan\"", "7", "8")));
    CHECK(p.ok);
    CHECK(p.count == 2);
    CHECK(std::string(p.rooms[0].code) == "ABCD-2345");
    CHECK(p.rooms[0].players == 2 && p.rooms[0].max == 4);
    // Shown from the parsed code, not the server's text.
    CHECK(std::string(p.rooms[1].code) == "WXYZ-6789");
    CHECK(p.rooms[1].players == 7 && p.rooms[1].max == 8);

    // Unknown fields are ignored, at the top and in a room.
    p = parse("{\"later\":{\"a\":[1,true,null]},\"rooms\":[{\"code\":\"ABCD2345\",\"game\":\"GTEE01\",\"rev\":0,"
              "\"mode\":\"lan\",\"players\":1,\"max\":2,\"name\":\"x\",\"tags\":[\"y\"]}],\"more\":1}\n");
    CHECK(p.ok && p.count == 1);
}

void unwanted_rooms() {
    left_out(room("\"ABCD-2345\"", "\"GALE01\""));
    left_out(room("\"ABCD-2345\"", "\"gtee01\""));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\\u0000\""));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "1"));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "256"));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"netplay\""));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"LAN\""));
    // Full, empty, and sizes no room has.
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"lan\"", "4", "4"));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"lan\"", "5", "4"));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"lan\"", "0", "4"));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"lan\"", "1", "1"));
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"lan\"", "1", "9"));
}

void bad_codes() {
    left_out(room("\"\""));
    left_out(room("\"ABCD-234\""));
    left_out(room("\"ABCD-23456\""));
    left_out(room("\"ABCD-234I\""));  // I, O, 0 and 1 are not in codes
    left_out(room("\"ABCD-2340\""));
    left_out(room("\"example.com\""));
    left_out(room("\"ABCD\\n2345\""));
    left_out(room("\"ABCD-2345\\u0000\""));
    left_out(room("\"" + std::string(5000, 'A') + "\""));
    left_out(room("12345678"));
    left_out(room("null"));
}

void hostile_values() {
    for (const char* bad : {"-1", "1.5", "2e9", "4294967296", "99999999999999999999999999", "\"2\"", "true", "null",
                            "[2]", "{\"n\":2}"}) {
        left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"lan\"", bad));
        left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"lan\"", "2", bad));
        left_out(room("\"ABCD-2345\"", "\"GTEE01\"", bad));
    }
    // Values that would wrap into range in 8 bits.
    left_out(room("\"ABCD-2345\"", "\"GTEE01\"", "0", "\"lan\"", "258", "260"));
    // A missing field, and a field given twice.
    left_out("{}");
    left_out("{\"code\":\"ABCD-2345\",\"game\":\"GTEE01\",\"mode\":\"lan\",\"players\":1,\"max\":4}");
    left_out("{\"code\":\"ABCD-2345\",\"code\":\"ABCD-2346\",\"game\":\"GTEE01\",\"rev\":0,\"mode\":\"lan\","
             "\"players\":1,\"max\":4}");
    // Not an object at all.
    left_out("7");
    left_out("\"ABCD-2345\"");
    left_out("[]");
}

void duplicates_and_caps() {
    // The same code written two ways is one room.
    Parsed p = parse(list(room() + "," + room("\"abcd2345\"")));
    CHECK(p.ok && p.count == 1 && p.skipped == 1);

    std::string entries;
    for (unsigned i = 0; i < kRoomListMaxEntries + 50; ++i) entries += (i ? "," : "") + room(numbered_code(i));
    p = parse(list(entries));
    CHECK(p.ok);
    CHECK(p.count == kRoomListMaxEntries);
    CHECK(p.skipped == 50);

    // Only the first 200 entries are read, wanted or not.
    entries.clear();
    for (unsigned i = 0; i < kRoomListMaxEntries; ++i) entries += "0,";
    p = parse(list(entries + room()));
    CHECK(p.ok && p.count == 0 && p.skipped == kRoomListMaxEntries + 1);

    // A smaller array than the list.
    RoomListing one;
    std::size_t count = 0, skipped = 0;
    std::string error;
    const std::string two = list(room() + "," + room("\"ABCD-2346\""));
    CHECK(parse_room_list(two.data(), two.size(), "GTEE01", 0, &one, 1, count, skipped, error));
    CHECK(count == 1 && skipped == 1);
}

void broken_answers() {
    fails("");
    fails("[]");
    fails("{}");
    fails("<html>502 Bad Gateway</html>");
    fails("{\"rooms\":{}}");
    fails("{\"rooms\":[],\"rooms\":[]}");
    fails(list(room()) + "x");
    fails(list(room() + ",") );
    // Not JSON's way to write a number, in a field that is read or not.
    for (const char* bad : {"00", "01", "-", "-01", "1.", ".5", "1.e5", "1e", "1e+", "1.2.3", "1x", "+1"}) {
        fails(list(room("\"ABCD-2345\"", "\"GTEE01\"", bad)));
        fails("{\"rooms\":[" + room() + "],\"later\":" + bad + "}");
    }
    // Any number JSON has, in a field that is not read.
    for (const char* good : {"0", "-0", "10", "-1.5", "0.25", "1e9", "1E+9", "2.5e-3", "99999999999999999999"}) {
        const Parsed p = parse("{\"rooms\":[" + room() + "],\"later\":" + good + "}");
        CHECK(p.ok && p.count == 1);
    }
    // Cut anywhere, a list with a room in it is refused whole.
    const std::string whole = list(room());
    for (std::size_t length = 0; length < whole.size(); ++length) fails(whole.substr(0, length));
    // Cut after a good room, that room is not shown.
    fails("{\"rooms\":[" + room() + ",{\"code\":\"AB");
    // Too deep, and too big.
    fails("{\"x\":" + std::string(100, '[') + std::string(100, ']') + ",\"rooms\":[]}");
    fails(list("") + std::string(kRoomListMaxBytes, ' '));
}

void urls() {
    CHECK(room_list_url("GTEE01") == "https://rooms.riftwii.com/v1/rooms?game=GTEE01");
    CHECK(room_list_url("GTEE0").empty());
    CHECK(room_list_url("GTEE012").empty());
    CHECK(room_list_url("GT&=01").empty());
    CHECK(room_list_url("gtee01").empty());
}

}  // namespace

int main() {
    valid_lists();
    unwanted_rooms();
    bad_codes();
    hostile_values();
    duplicates_and_caps();
    broken_answers();
    urls();
    if (failures) {
        std::printf("roomlist: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("roomlist: all passed\n");
    return 0;
}

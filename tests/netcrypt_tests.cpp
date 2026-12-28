// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <bearssl.h>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>
#include "gc_netplay.h"
#include "riftwii/meet.hpp"
#include "riftwii/netkeys.hpp"
#include "riftwii/netlobby.hpp"
#include "rtwnet.h"
#include "session.hpp"
#include "wiinet/wnet_hook.h"

extern "C" {
void net_stream(const uint8_t*, const uint8_t*, uint32_t, uint8_t*, uint32_t);
void net_mac(const uint8_t*, const uint8_t*, uint32_t, uint8_t*);
void net_tag(const uint8_t*, const uint8_t*, const uint8_t*, uint32_t, const uint8_t*, uint32_t, uint8_t*);
}

using namespace riftwii;
using Bytes = std::vector<uint8_t>;

// Exercise the plugin's actual wire path, including IOS omitting the
// sender port, a lost Welcome and a corrupted Start.
static rwp_host services{};
const rwp_host& riftwii::plugin::host() { return services; }
static std::deque<Bytes> inbox[lobby::max_room_links + 1];
static void quiet_log(const char*, ...) {}

static unsigned keys_made;

static void prepare_room(lobby::Session* consoles, unsigned count) {
    using namespace riftwii::lobby;
    for (auto& queue : inbox) queue.clear();
    services.log = quiet_log;
    services.translate = [](const char* text) { return text; };
    services.background_running = []() -> uint32_t { return 0; };
    services.background_cancel = [] {};
    services.udp_close = [](int32_t) {};
    services.milliseconds = []() -> uint32_t { return 1000; };
    services.udp_send = [](int32_t, uint32_t, uint16_t port, const void* data, uint32_t size) -> int32_t {
        assert(port >= 53790 && port <= 53790 + max_room_links);
        const auto* bytes = static_cast<const uint8_t*>(data);
        inbox[port - 53790].emplace_back(bytes, bytes + size);
        return size;
    };
    services.udp_receive = [](int32_t socket, uint32_t* ip, uint16_t* port, void* data, uint32_t capacity) -> int32_t {
        if (inbox[socket].empty()) return 0;
        const auto& bytes = inbox[socket].front();
        const auto size = bytes.size();
        assert(size <= capacity);
        // All guests share one address, as in a local Dolphin run.
        *ip = socket ? 0x0a000001 : 0x0a000002;
        *port = 0;
        std::memcpy(data, bytes.data(), size);
        inbox[socket].pop_front();
        return size;
    };
    services.udp_broadcast = [](int32_t, uint16_t, const void*, uint32_t) -> int32_t { return 0; };
    services.stream_open = [](const char*, const char*) -> void* { return &services; };
    services.stream_close = [](void*) -> int32_t { return 0; };
    services.stream_write = [](void*, const void*, uint32_t size) { return size; };
    for (unsigned index = 0; index < count; ++index) {
        auto* console = &consoles[index];
        console->crypto = {[](uint8_t* secret, uint8_t* public_key) {
            static uint8_t seed = 1;
            ++keys_made;
            std::memset(secret, seed++, 32);
            NetPublic(secret, public_key);
        }, NetDerive, net_seal, net_open, nullptr};
        console->socket = index;
        console->use_codes = false;
        console->port = 53790 + console->socket;
        auto& identity = console->identity;
        std::strcpy(identity.game, "ABCD01");
        std::strcpy(identity.build, "test");
        std::strcpy(identity.title, "Example");
        auto& self = identity.members[0];
        std::strcpy(self.name, "Player");
        self.ip.set(index ? 0x0a000002 : 0x0a000001);
        self.port.set(console->port);
        self.token.set(42 + console->socket);
    }
    auto& server = consoles[0];
    server.hosting = true;
    server.page = Page::Room;
    server.room.roster = server.identity;
    server.room.roster.session.set(42);
    server.room.roster.type = Type::Roster;
    server.crypto.generate(server.secret, server.next_key);
}

static void paired_room() {
    using namespace riftwii::lobby;
    Session consoles[2];
    prepare_room(consoles, 2);
    auto& server = consoles[0];
    auto& client = consoles[1];
    client.connect({0x0a000001, server.port}, 1000);
    client.pump(1000);
    server.pump(1000);
    assert(inbox[1].size() == 3);
    inbox[1].clear();
    client.pump(1400);
    server.pump(1400);
    client.pump(1400);
    assert(client.page == Page::Room);
    assert(!std::memcmp(server.channels[0].link.key, client.channels[0].link.key, 32));
    server.start(1500);
    server.pump(1500);
    assert(inbox[1].front().size() == sizeof(Packet) + NET_OVERHEAD);
    inbox[1].front()[8] ^= 1;
    client.pump(1500);
    assert(client.page == Page::Room && client.channels[0].link.rejected == 1);
    server.pump(1620);
    client.pump(1620);
    server.pump(1620);
    assert(server.page == Page::Ready);
    server.pump(1621);
    client.pump(1621);
    assert(client.page == Page::Ready);
}

// A key pair costs the host an SD write, so one is made only for a guest that
// got in: whatever else says Hello leaves nothing behind.
static void only_guests_leave_a_trace() {
    using namespace riftwii::lobby;
    Session consoles[2];
    prepare_room(consoles, 2);
    auto& server = consoles[0];
    auto& client = consoles[1];
    Packet hello = client.identity;
    NetPublic(client.secret, hello.public_key);
    const auto offer = [&](const Packet& packet) {
        inbox[1].clear();
        keys_made = 0;
        client.send(packet, Type::Hello, {0x0a000001, server.port});
        server.pump(1000);
    };
    const Bytes key(server.next_key, server.next_key + 32);
    Packet other = hello;
    other.mods.set(5);
    offer(other);
    assert(server.room.roster.count == 1 && !keys_made && inbox[1].size() == 1);
    // One whose key gives no shared secret.
    other = hello;
    std::memset(other.public_key, 0, sizeof(other.public_key));
    offer(other);
    assert(server.room.roster.count == 1 && !keys_made && inbox[1].empty());
    assert(!server.channels[0].endpoint.ip);
    assert(!std::memcmp(server.next_key, key.data(), 32));
    // The next guest gets that key, and the one after it another.
    client.connect({0x0a000001, server.port}, 1000);
    keys_made = 0;
    client.pump(1000);
    server.pump(1000);
    client.pump(1000);
    assert(client.page == Page::Room && keys_made == 1);
    assert(!std::memcmp(server.channels[0].welcome.public_key, key.data(), 32));
    assert(std::memcmp(server.next_key, key.data(), 32));
}

// A console's token in the room comes from its random keys, not the clock.
static void random_tokens() {
    using namespace riftwii::lobby;
    Session consoles[1];
    prepare_room(consoles, 1);
    services.net_ready = [](char*, uint32_t) -> int32_t { return 1; };
    services.net_local_ip = []() -> uint32_t { return 0x0a000001; };
    services.background_start = [](void (*job)(void*), void* arg) -> int32_t {
        // The network check runs at once; the router is asked for nothing.
        auto* session = static_cast<Session*>(arg);
        if (session->mapping) return -1;
        job(arg);
        return 0;
    };
    services.udp_open = [](uint16_t) -> int32_t { return 0; };
    services.remove_path = [](const char*) -> int32_t { return 0; };
    uint32_t last = 0;
    for (unsigned round = 0; round < 6; ++round) {
        const bool create = round & 1;
        assert(consoles[0].open(create, false));
        const auto& key = consoles[0].next_key;
        const uint32_t token = consoles[0].identity.members[0].token.get();
        const uint32_t start = static_cast<uint32_t>(key[0]) << 24 | key[1] << 16 | key[2] << 8 | key[3];
        assert(token == (start | 1u) && token != last);
        assert(!create || consoles[0].room.roster.session.get() == token);
        last = token;
        consoles[0].leave(false);
    }
}

// The host takes a guest out: the guest hears why, at once, and the host
// answers the same when it tries again.
static void host_removes_a_guest() {
    using namespace riftwii::lobby;
    Session consoles[3];
    prepare_room(consoles, 3);
    auto& server = consoles[0];
    for (unsigned index = 1; index < 3; ++index) {
        consoles[index].connect({0x0a000001, server.port}, 1000);
        consoles[index].pump(1000);
        server.pump(1000);
        consoles[index].pump(1000);
        assert(consoles[index].page == Page::Room);
    }
    assert(server.room.roster.count == 3);
    const Endpoint gone{0x0a000002, consoles[1].port};
    server.remove_player({0x0a000001, server.port}, 1100);  // itself
    server.remove_player({0x0a000002, 1}, 1100);            // nobody
    consoles[2].remove_player(gone, 1100);                  // not the host
    assert(server.room.roster.count == 3 && consoles[2].room.roster.count == 3);
    server.remove_player(gone, 1100);
    assert(server.room.roster.count == 2 && server.room.find(gone.ip, gone.port) < 0);
    assert(!server.channels[0].endpoint.ip && server.channels[1].endpoint.ip);
    consoles[1].pump(1100);
    assert(consoles[1].error && !std::strcmp(consoles[1].error, "The host removed you from this room."));
    server.pump(1100);
    consoles[2].pump(1100);
    assert(!consoles[2].error && consoles[2].page == Page::Room && consoles[2].room.roster.count == 2);
    consoles[1].error = nullptr;
    inbox[1].clear();
    consoles[1].connect({0x0a000001, server.port}, 1200);
    keys_made = 0;
    consoles[1].pump(1200);
    server.pump(1200);
    consoles[1].pump(1200);
    assert(consoles[1].error && !std::strcmp(consoles[1].error, "The host removed you from this room."));
    assert(server.room.roster.count == 2 && !keys_made);
    // Closing the room is no removal: the one still in it gets the usual line.
    inbox[2].clear();
    server.leave(false);
    consoles[2].pump(1300);
    assert(consoles[2].error && !std::strcmp(consoles[2].error, "Could not reach the host."));
}

static void full_wii_room() {
    using namespace riftwii::lobby;
    Session consoles[6];
    prepare_room(consoles, 6);
    auto& server = consoles[0];
    for (unsigned index = 1; index < 6; ++index) {
        auto& client = consoles[index];
        client.identity.members[0].seats = index == 2 || index == 4 ? 0 : 1;
        client.connect({0x0a000001, server.port}, 1000);
        client.pump(1000);
    }
    server.pump(1000);
    assert(server.room.roster.count == 6);
    for (unsigned index = 1; index < 6; ++index) {
        consoles[index].pump(1000);
        assert(consoles[index].page == Page::Room);
        // Let in one after another, each has a key of its own that the host
        // has too.
        const auto& own = consoles[index].channels[0].link;
        assert(!std::memcmp(own.key, server.channels[index - 1].link.key, sizeof(own.key)));
        for (unsigned other = 0; other < index - 1; ++other) {
            assert(std::memcmp(own.key, server.channels[other].link.key, sizeof(own.key)));
            assert(std::memcmp(server.channels[index - 1].welcome.public_key,
                               server.channels[other].welcome.public_key, 32));
        }
    }
    server.pump(1100);
    server.start(1500);
    server.pump(1500);
    for (unsigned index = 1; index < 5; ++index) consoles[index].pump(1500);
    server.pump(1510);
    assert(server.page == Page::Starting);
    consoles[5].pump(1520);
    server.pump(1530);
    assert(server.page == Page::Ready);
    server.pump(1540);
    for (unsigned index = 1; index < 6; ++index) {
        consoles[index].pump(1540);
        assert(consoles[index].page == Page::Ready);
    }
    static unsigned installed;
    server.crypto.install = [](unsigned slot, uint32_t ip, uint16_t port, const net_link* link) {
        assert(slot < 5 && ip == 0x0a000002 && port == 53791 + slot && link->received);
        installed |= 1u << slot;
    };
    server.leave(true);
    assert(installed == 0x1f);
}

// The meeting service and two homes' routers around the plugin's own
// session code. A console sends from its local address; its router gives it
// an outside port of its own (never the local one here) and lets in only
// addresses that console has sent to. The server speaks just enough of
// riftwii-meet's docs/PROTOCOL.md.
namespace internet {
using lobby::Endpoint;
constexpr Endpoint server{0xc6336407, meet::kServerPort};  // 198.51.100.7
struct Home {
    Endpoint local, outside;
    std::vector<Endpoint> sent_to;
    std::deque<std::pair<Endpoint, Bytes>> inbox;
};
static Home homes[2];
static uint32_t clock_ms;
static bool resolves, answers, symmetric, hides_ports, one_home, loops_back;
static uint8_t refuse, refuse_host;
static unsigned lookups;
static unsigned created, joined, left;
static uint32_t registered_pack;
static uint8_t registered_max;

static bool same(Endpoint a, Endpoint b) { return a.ip == b.ip && a.port == b.port; }

static void deliver(Endpoint from, Endpoint to, const Bytes& bytes) {
    for (auto& home : homes) {
        if (!same(home.outside, to) || (one_home && !loops_back && from.ip == to.ip)) continue;
        for (const auto& known : home.sent_to) {
            if (same(known, from)) {
                home.inbox.emplace_back(from, bytes);
                return;
            }
        }
    }
}

static Bytes message(uint8_t kind, Bytes payload) {
    Bytes out{'R', 'W', 'B', 'A', 1, kind, 0, static_cast<uint8_t>(payload.size())};
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}
static void put(Bytes& out, const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    out.insert(out.end(), bytes, bytes + size);
}
static void put(Bytes& out, Endpoint at) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(at.ip >> shift);
    out.push_back(at.port >> 8);
    out.push_back(at.port);
}
static void put_peer(Bytes& out, uint8_t id, Endpoint outside) {
    out.push_back(id);
    out.push_back((id ? 0 : meet::kPeerHost) | (one_home ? meet::kPeerSameNat : 0));
    put(out, outside);
    put(out, one_home ? homes[id].local : Endpoint{});  // none from another network
    out.insert(out.end(), 8, 0x5a);
}

static void serve(Endpoint from, const Bytes& in) {
    const char code[] = "KART42QX";
    if (!answers) return;
    const uint8_t kind = in[5];
    const Bytes nothing(16);
    if (kind == meet::kLeave) ++left;
    if (kind != meet::kCreate && kind != meet::kJoin) return;
    if (!std::memcmp(&in[8], nothing.data(), 16)) {
        deliver(server, from, message(meet::kChallenge, Bytes(16, 0x33)));
        return;
    }
    const uint8_t error = kind == meet::kCreate ? refuse_host : refuse;
    if (error) {
        deliver(server, from, message(meet::kError, {kind, error}));
        return;
    }
    Bytes out;
    put(out, code, 8);
    out.insert(out.end(), 16, 0x44);
    if (kind == meet::kCreate) {
        ++created;
        assert(in.size() == 52 && in[24] == meet::kModeNetplay && !std::memcmp(&in[25], "ABCD01", 6) && in[31] == 3);
        registered_max = in[32];
        registered_pack = in[33] << 24 | in[34] << 16 | in[35] << 8 | in[36];
        assert(in[43] == 0);  // unlisted
        const Bytes tail{0, in[32], 0, 30, 0, 10};
        put(out, tail.data(), tail.size());
        put(out, from);
        put(out, &in[44], 8);
        out.push_back(0);
        deliver(server, from, message(meet::kCreated, out));
        return;
    }
    ++joined;
    assert(!std::memcmp(&in[24], code, 8) && in[32] == meet::kModeNetplay);
    const Bytes tail{1, 0, 30, 0, 10};
    put(out, tail.data(), tail.size());
    put(out, from);
    out.insert(out.end(), {0, 1, 1});
    put_peer(out, 0, homes[0].outside);
    deliver(server, from, message(meet::kJoined, out));
    Bytes peer;
    put(peer, code, 8);
    peer.insert(peer.end(), {0, 1});
    put_peer(peer, 1, from);
    deliver(server, homes[0].outside, message(meet::kPeer, peer));
}

static void set_up(lobby::Session* consoles) {
    using namespace riftwii::lobby;
    prepare_room(consoles, 2);
    resolves = answers = true;
    symmetric = hides_ports = one_home = false;
    refuse = refuse_host = 0;
    lookups = created = joined = left = 0;
    clock_ms = 1000;
    homes[0] = {{0xc0a80114, 53790}, {0xcb007101, 40001}, {}, {}};  // 203.0.113.1
    homes[1] = {{0xc0a80114, 53791}, {0xcb007202, 50777}, {}, {}};  // 203.0.114.2, the same address at home
    services.size = sizeof(services);
    // As on a Wii, time passes within a frame: a stamp taken in pump() is
    // later than the time pump() was given.
    services.milliseconds = []() -> uint32_t { return clock_ms += 2; };
    services.remove_path = [](const char*) -> int32_t { return 0; };
    services.background_start = [](void (*job)(void*), void* arg) -> int32_t {
        job(arg);
        return 0;
    };
    services.net_resolve = [](const char* name, uint32_t* ip) -> int32_t {
        assert(!std::strcmp(name, "meet.riftwii.com"));
        ++lookups;
        if (resolves) *ip = server.ip;
        return resolves;
    };
    services.udp_send = [](int32_t socket, uint32_t ip, uint16_t port, const void* data, uint32_t size) -> int32_t {
        Home& home = homes[socket];
        const Endpoint to{ip, port};
        bool known = false;
        for (const auto& item : home.sent_to) known = known || same(item, to);
        if (!known) home.sent_to.push_back(to);
        const auto* bytes = static_cast<const uint8_t*>(data);
        const Bytes copy(bytes, bytes + size);
        if (same(to, server)) {
            serve(home.outside, copy);
            return size;
        }
        if (one_home) {
            for (auto& other : homes) {
                if (same(other.local, to)) other.inbox.emplace_back(home.local, copy);
            }
        }
        // A symmetric router shows every destination another port.
        Endpoint from = home.outside;
        if (symmetric) from.port += 100;
        deliver(from, to, copy);
        return size;
    };
    services.udp_receive = [](int32_t socket, uint32_t* ip, uint16_t* port, void* data, uint32_t capacity) -> int32_t {
        auto& inbox = homes[socket].inbox;
        if (inbox.empty()) return 0;
        const auto [from, bytes] = inbox.front();
        inbox.pop_front();
        assert(bytes.size() <= capacity);
        *ip = from.ip;
        *port = hides_ports ? 0 : from.port;
        std::memcpy(data, bytes.data(), bytes.size());
        return bytes.size();
    };
    for (int index = 0; index < 2; ++index) {
        consoles[index].use_codes = true;
        consoles[index].identity.revision = 3;
        consoles[index].identity.mods.set(0x01020304);
        consoles[index].identity.members[0].ip.set(homes[index].local.ip);
        consoles[index].room.roster.revision = 3;
        consoles[index].room.roster.mods.set(0x01020304);
    }
}

static void run(lobby::Session* consoles, unsigned milliseconds) {
    for (const uint32_t start = clock_ms; clock_ms - start < milliseconds; clock_ms += 16) {
        for (int index = 0; index < 2; ++index) {
            if (!consoles[index].error) consoles[index].pump(clock_ms);
        }
    }
}

static meet::Code host_code(lobby::Session* consoles) {
    run(consoles, 100);
    bool is_code;
    meet::Code code;
    const std::string shown = consoles[0].code_text(is_code);
    assert(is_code && shown == "KART-42QX" && meet::parse_room_code(shown, code));
    return code;
}

static std::string saved;

static void room_by_code(bool ports_hidden) {
    using namespace riftwii::lobby;
    Session consoles[2];
    set_up(consoles);
    hides_ports = ports_hidden;
    const auto code = host_code(consoles);
    assert(created == 1 && registered_max == 6 && registered_pack == 0x01020304);
    consoles[1].join_by_code(code, clock_ms);
    run(consoles, 1000);
    assert(!consoles[1].error && consoles[1].page == Page::Room && consoles[0].room.roster.count == 2);
    // The host holds the guest at its outside port, and the guest gave its
    // seat at the server back while the host's room stays.
    assert(same(consoles[0].channels[0].endpoint, homes[1].outside));
    assert(same(consoles[1].server, homes[0].outside));
    assert(joined == 1 && left == 1 && !consoles[1].codes.client() && consoles[0].codes.client());
    // Datagrams that only look like the server's or a Punch change nothing.
    homes[0].inbox.push_back({homes[1].outside, message(meet::kClosed, Bytes(9, 'K'))});
    homes[0].inbox.push_back({{0x01020304, 9}, message(meet::kPunch, Bytes(26, 'K'))});
    homes[0].inbox.push_back({server, message(0x7f, Bytes(200, 1))});
    run(consoles, 6000);
    bool is_code;
    assert(consoles[0].code_text(is_code) == "KART-42QX" && is_code && consoles[0].room.roster.count == 2);

    services.stream_write = [](void*, const void* data, uint32_t size) {
        saved.append(static_cast<const char*>(data), size);
        return size;
    };
    saved.clear();
    consoles[0].start(clock_ms);
    run(consoles, 1000);
    assert(consoles[0].page == Page::Ready && consoles[1].page == Page::Ready);
    // What the game opens and sends to: the same local ports, the other
    // console's outside address.
    assert(saved.find("port 53790\npeer 203.0.114.2:50777\n") != std::string::npos);
    assert(saved.find("port 53791\npeer 203.0.113.1:40001\n") != std::string::npos);
    static Endpoint installed;
    for (int index = 0; index < 2; ++index) {
        consoles[index].crypto.install = [](unsigned slot, uint32_t ip, uint16_t port, const net_link* link) {
            if (!slot && link->received) installed = {ip, port};
        };
        installed = {};
        consoles[index].leave(true);
        assert(same(installed, homes[1 - index].outside));
    }
    assert(left == 2);  // the host's leave closes the room at the server
}

static void refusals() {
    using namespace riftwii::lobby;
    const struct {
        uint8_t reason;
        const char* text;
    } cases[] = {
        {meet::kErrNoSuchRoom, "No room has that code. Check it with the host. A room closes when its host starts the game."},
        {meet::kErrGameMismatch, "That room is for another game or another version of this game."},
        {meet::kErrRevisionMismatch, "That room is for another game or another version of this game."},
        {meet::kErrPackMismatch, "Your mods or cheats differ from the host's."},
        {meet::kErrModeMismatch, "That code is for a LAN play room, not a RiftPlay room."},
        {meet::kErrServerBusy, "The meeting server is busy. Wait a moment and try again."},
        {meet::kErrBadRequest, "The meeting server could not put this Wii in that room (error 1)."},
        {meet::kErrHostWithGuests, "The meeting server could not put this Wii in that room (error 12)."},
    };
    for (const auto& item : cases) {
        Session consoles[2];
        set_up(consoles);
        const auto code = host_code(consoles);
        refuse = item.reason;
        consoles[1].join_by_code(code, clock_ms);
        run(consoles, 500);
        assert(consoles[1].error && !std::strcmp(consoles[1].error, item.text));
        assert(consoles[0].room.roster.count == 1);
        consoles[1].leave(false);
        assert(!consoles[1].codes.client());
    }
    Session consoles[2];
    set_up(consoles);
    refuse_host = meet::kErrAddressRooms;
    run(consoles, 100);
    bool is_code;
    assert(consoles[0].code_text(is_code) == "The meeting server could not open a room (error 9)." && !is_code);
    assert(consoles[0].page == Page::Room && !consoles[0].error);
}

// The server closes the room while the guest is still looking for the way.
static void closed_while_joining() {
    using namespace riftwii::lobby;
    for (const uint8_t reason : {1, 3}) {
        Session consoles[2];
        set_up(consoles);
        const auto code = host_code(consoles);
        symmetric = true;
        consoles[1].join_by_code(code, clock_ms);
        run(consoles, 200);
        assert(consoles[1].joining && !consoles[1].error);
        Bytes closed;
        put(closed, "KART42QX", 8);
        closed.push_back(reason);
        deliver(server, homes[1].outside, message(meet::kClosed, closed));
        // The client asks an older server for kCloseConfirmMs whether the room
        // is really gone; then the session waits a second for a late Punch.
        run(consoles, meet::kCloseConfirmMs);
        assert(!consoles[1].error);
        run(consoles, 1200);
        assert(consoles[1].error && !std::strcmp(consoles[1].error, reason == 1
            ? "The room is closed: its host left or started the game. Ask the host for a new room."
            : "The meeting server closed the room."));
    }
}

// Two consoles behind one router, on an IOS that hides ports. When the
// router loops its public address back, the host sees the guest at its
// outside port, else at its own.
static void one_router(bool loops) {
    using namespace riftwii::lobby;
    Session consoles[2];
    set_up(consoles);
    one_home = hides_ports = true;
    loops_back = loops;
    homes[1].local.ip = 0xc0a80115;
    homes[1].outside.ip = homes[0].outside.ip;
    consoles[1].identity.members[0].ip.set(homes[1].local.ip);
    const auto code = host_code(consoles);
    consoles[1].join_by_code(code, clock_ms);
    run(consoles, 1000);
    assert(!consoles[1].error && consoles[1].page == Page::Room);
    assert(same(consoles[0].channels[0].endpoint, loops ? homes[1].outside : homes[1].local));
}

// The network thread, one job at a time, that ends when the test says so.
static void (*job)(void*);
static void* job_arg;
static unsigned cancels, closes;
static void finish_job() {
    if (auto* const run_it = job) {
        run_it(job_arg);
        job = nullptr;
    }
}

static void leaving_does_not_wait() {
    using namespace riftwii::lobby;
    const auto threads = [] {
        job = nullptr;
        cancels = closes = 0;
        services.background_start = [](void (*start)(void*), void* arg) -> int32_t {
            assert(!job);
            job = start;
            job_arg = arg;
            return 0;
        };
        services.background_running = []() -> uint32_t { return job != nullptr; };
        services.background_cancel = [] {
            ++cancels;
            resolves = false;
            finish_job();
        };
        services.port_open_upnp = [](uint16_t, char*, uint32_t) -> uint32_t { return 7; };
        services.port_close_upnp = [](uint32_t ticket, uint32_t) { closes += ticket == 7; };
        services.screen_frame = [](const rwp_draw*, uint32_t, rwp_input*) -> int32_t {
            finish_job();
            return 0;
        };
    };
    {
        // A guest who leaves while the name is looked up: the look-up is
        // told to stop and is over before the session goes.
        Session consoles[2];
        set_up(consoles);
        threads();
        consoles[1].join_by_code(meet::Code{'K', 'A', 'R', 'T', '4', '2', 'Q', 'X'}, clock_ms);
        consoles[1].pump(clock_ms);
        assert(job && !consoles[1].error);
        consoles[1].leave(false);
        assert(cancels == 1 && !job && lookups == 1);
    }
    {
        // A host who leaves while the router is asked: that request ends by
        // itself, its rule is given back, and no look-up follows it.
        Session consoles[2];
        set_up(consoles);
        threads();
        consoles[0].recheck();
        assert(job && consoles[0].mapping);
        consoles[0].leave(false);
        assert(!cancels && !job && !lookups && closes == 1);
    }
}

// The name of the server can't be looked up at first: the host tries again
// by itself.
static void look_up_again() {
    using namespace riftwii::lobby;
    Session consoles[2];
    set_up(consoles);
    resolves = false;
    run(consoles, 20000);
    bool is_code;
    assert(lookups == 1 && !consoles[0].codes.server_found());
    assert(consoles[0].code_text(is_code) == "No room code: the meeting server could not be reached.");
    resolves = true;
    run(consoles, 11000);
    assert(lookups == 2 && consoles[0].code_text(is_code) == "KART-42QX" && is_code);
}

static void no_way_through() {
    using namespace riftwii::lobby;
    Session consoles[2];
    set_up(consoles);
    const auto code = host_code(consoles);
    symmetric = true;
    consoles[1].join_by_code(code, clock_ms);
    run(consoles, 7000);
    assert(consoles[1].error && !std::strncmp(consoles[1].error, "Could not connect to the host directly.", 39));
    assert(consoles[0].page == Page::Room && !consoles[0].error);
    assert(consoles[0].codes.missed_friend(clock_ms));
}

static void server_away() {
    using namespace riftwii::lobby;
    for (const bool found : {false, true}) {
        Session consoles[2];
        set_up(consoles);
        resolves = found;
        answers = false;
        consoles[1].join_by_code(meet::Code{'K', 'A', 'R', 'T', '4', '2', 'Q', 'X'}, clock_ms);
        run(consoles, 8000);
        assert(consoles[1].error && !std::strncmp(consoles[1].error, "Could not reach the meeting server.", 35));
        bool is_code;
        assert(consoles[0].code_text(is_code) == "No room code: the meeting server could not be reached." && !is_code);
        // The room itself goes on, by address as before.
        assert(consoles[0].page == Page::Room && !consoles[0].error);
        consoles[1].error = nullptr;
        consoles[1].leave(false);
        consoles[1].socket = 1;
        homes[0].sent_to.push_back(homes[1].outside);  // the host's port is forwarded
        consoles[1].connect(homes[0].outside, clock_ms);
        run(consoles, 1000);
        assert(consoles[1].page == Page::Room);
        if (!found) continue;
        // A host asks again by itself once the server is back.
        answers = true;
        run(consoles, 32000);
        assert(consoles[0].code_text(is_code) == "KART-42QX" && is_code && created == 1);
    }
}

// The milliseconds follow the Wii's clock and start over every 49.7 days. In
// the upper half of their range (January 6 to 31, 2027, say) a host sent its
// room to nobody, and every guest left after five seconds.
static void room_on_any_date() {
    using namespace riftwii::lobby;
    // The last one starts over during the test.
    for (const uint32_t start : {1000u, 0x7ffff000u, 0x80000000u, 0xb45a4a00u, 0xffff0000u, 0xffffe000u}) {
        Session consoles[2];
        set_up(consoles);
        clock_ms = start;
        // The timer open() sets is left at 0 here, which has to work too, except
        // in the last minute: there 0 really is only moments ahead.
        if (start == 0xffffe000u) consoles[0].last_send = start - 1000;
        homes[0].sent_to.push_back(homes[1].outside);  // the host's port is forwarded
        consoles[1].connect(homes[0].outside, clock_ms);
        run(consoles, 12000);
        for (const Session& console : consoles) {
            assert(!console.error && console.page == Page::Room);
            assert(console.room.roster.count == 2);
        }
    }
}
}  // namespace internet

static Bytes hex(const char* text) {
    Bytes result;
    while (*text) {
        unsigned byte;
        assert(std::sscanf(text, "%2x", &byte) == 1);
        result.push_back(byte);
        text += 2;
    }
    return result;
}

static void vectors() {
    // RFC 8439 sections 2.3.2, 2.5.2 and 2.8.2.
    auto key = hex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    auto nonce = hex("000000090000004a00000000");
    Bytes block(64), tag(16);
    net_stream(key.data(), nonce.data(), 1, block.data(), block.size());
    assert(block == hex("10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4e"
                        "d2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e"));
    key = hex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b");
    const uint8_t message[] = "Cryptographic Forum Research Group";
    net_mac(key.data(), message, sizeof(message) - 1, tag.data());
    assert(tag == hex("a8061dc1305136c6c22b8baf0c0127a9"));
    key = hex("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f");
    nonce = hex("070000004041424344454647");
    const auto aad = hex("50515253c0c1c2c3c4c5c6c7");
    const uint8_t plain[] = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    Bytes data(plain, plain + sizeof(plain) - 1);
    net_stream(key.data(), nonce.data(), 1, data.data(), data.size());
    assert(data == hex("d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d6"
                       "3dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b36"
                       "92ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc"
                       "3ff4def08e4b7a9de576d26586cec64b6116"));
    net_tag(key.data(), nonce.data(), aad.data(), aad.size(), data.data(), data.size(), tag.data());
    assert(tag == hex("1ae10b594f09e26a7e902ecbd0600691"));
}

static void agreement() {
    // RFC 7748 section 6.1, Alice and Bob.
    auto alice = hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a");
    auto bob = hex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb");
    lobby::Packet hello, welcome;
    welcome.type = lobby::Type::Welcome;
    NetPublic(alice.data(), hello.public_key);
    NetPublic(bob.data(), welcome.public_key);
    assert(!std::memcmp(hello.public_key, hex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a").data(), 32));
    assert(!std::memcmp(welcome.public_key, hex("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f").data(), 32));
    Bytes shared(welcome.public_key, welcome.public_key + 32);
    assert(br_ec_c25519_m31.mul(shared.data(), 32, alice.data(), 32, BR_EC_curve25519));
    assert(shared == hex("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742"));
    net_link host{}, guest{}, other{};
    assert(NetDerive(&host, bob.data(), &hello, &welcome, true));
    assert(NetDerive(&guest, alice.data(), &hello, &welcome, false));
    assert(!std::memcmp(host.key, guest.key, 32));
    welcome.echo.set(1);
    assert(NetDerive(&other, bob.data(), &hello, &welcome, true));
    assert(std::memcmp(host.key, other.key, 32));
    welcome.echo.set(0);
    bob[3] ^= 1;
    NetPublic(bob.data(), welcome.public_key);
    assert(NetDerive(&other, bob.data(), &hello, &welcome, true));
    assert(std::memcmp(host.key, other.key, 32));
    std::memset(hello.public_key, 0, 32);
    assert(!NetDerive(&other, bob.data(), &hello, &welcome, true));
}

static void setup_packets() {
    // Compare every possible setup length (including partial blocks) to
    // the vendored implementation, independent of our round-trip tests.
    net_link sender{}, receiver{};
    sender.direction = NET_SETUP;
    receiver.direction = NET_SETUP + 1;
    for (unsigned index = 0; index < 32; ++index) sender.key[index] = receiver.key[index] = index;
    for (unsigned size = 1; size <= 1400; ++size) {
        Bytes wire(size + NET_OVERHEAD);
        for (unsigned index = 0; index < size; ++index) wire[index] = index + size;
        const auto plain = wire;
        assert(!net_seal(&sender, wire.data(), size, wire.size() - 1));
        assert(net_seal(&sender, wire.data(), size, wire.size()) == wire.size());
        uint8_t nonce[12] = {NET_SETUP};
        std::memcpy(nonce + 8, wire.data() + size, 4);
        Bytes expected = plain;
        br_poly1305_ctmul32_run(sender.key, nonce, expected.data(), size, nullptr, 0,
                                expected.data() + size + 4, br_chacha20_ct_run, 1);
        assert(!std::memcmp(expected.data(), wire.data(), size));
        assert(!std::memcmp(expected.data() + size + 4, wire.data() + size + 4, 16));
        assert(net_open(&receiver, wire.data(), wire.size()) == size);
        assert(!std::memcmp(plain.data(), wire.data(), size));
    }
}

static void round_trip(const uint8_t* packet, unsigned size) {
    assert(size);
    net_link sender{}, receiver{};
    sender.direction = NET_GAME;
    receiver.direction = NET_GAME + 1;
    Bytes wire(packet, packet + size);
    const uint32_t magic = gc_net_word(packet);
    wire.resize(size + NET_GAME_OVERHEAD);
    assert(net_seal(&sender, wire.data(), size, wire.size()) == wire.size());
    for (unsigned offset : {0u, 4u, size / 2, size, size + 15}) {
        auto damaged = wire;
        damaged[offset] ^= 1;
        const auto before = damaged;
        assert(!net_game_open(&receiver, damaged.data(), damaged.size(), magic));
        assert(before == damaged && !receiver.received);
    }
    assert(receiver.rejected == 5);
    auto other = receiver;
    other.key[2] = 1;
    assert(!net_game_open(&other, wire.data(), wire.size(), magic));
    assert(!net_game_open(&sender, wire.data(), wire.size(), magic));
    auto replay = wire;
    assert(net_game_open(&receiver, wire.data(), wire.size(), magic) == size);
    assert(!std::memcmp(wire.data(), packet, size));
    assert(!net_game_open(&receiver, replay.data(), replay.size(), magic));
    assert(net_seal(&sender, wire.data(), size, wire.size()) == wire.size());
    assert(wire != replay);
    sender.sent = UINT32_MAX;
    assert(!net_seal(&sender, wire.data(), size, wire.size()));
}

// Both consoles send before receiving, so each carries one frame of
// unacknowledged history. Change one button every frame and lose nothing.
static void traffic(bool cube) {
    auto consoles = std::make_unique<gc_netplay[]>(2);
    wnet_sync remotes[2]{};
    net_link links[2]{};
    unsigned totals[2]{};
    for (unsigned side = 0; side < 2; ++side) {
        links[side].direction = NET_GAME + side;
        auto& console = consoles[side];
        console.role = side ? GC_NET_GUEST : GC_NET_HOST;
        console.delay = 4;
        console.links = 1;
        console.seats = 1;
        console.total = 2;
        console.first = side;
        console.peers[0].first = 1 - side;
        console.peers[0].seats = 1;
        console.peers[0].session = 42;
        wnet_seat_map mapping{};
        assert(wnet_seat_map_init(&mapping, side ? WNET_ROLE_GUEST : WNET_ROLE_HOST, 2, 1, side));
        wnet_sync_init(&remotes[side], &mapping, 4, 1, 0);
    }
    for (unsigned frame = 1; frame <= 60; ++frame) {
        uint8_t wire[2][GC_NET_BYTES + NET_GAME_OVERHEAD]{};
        unsigned sizes[2];
        for (unsigned side = 0; side < 2; ++side) {
            unsigned size;
            if (cube) {
                uint8_t pads[48]{};
                pads[0] = frame & 1;
                gc_net_capture(&consoles[side], pads);
                assert(gc_net_sample_input(&consoles[side]));
                size = gc_net_encode_for(&consoles[side], 0, wire[side]);
            } else {
                wnet_seat_input input[WNET_MAX_SEATS]{};
                input[0].dev_type = WNET_DEV_CORE;
                input[0].hold = frame & 1;
                assert(wnet_sync_record_local(&remotes[side], frame + 3, input, 0));
                size = wnet_encode_packet(&remotes[side], wire[side], WNET_MAX_PACKET_BYTES, nullptr, 0);
            }
            totals[side] += size;
            sizes[side] = net_seal(&links[side], wire[side], size, sizeof(wire[side]));
            assert(sizes[side] == size + NET_GAME_OVERHEAD);
        }
        for (unsigned side = 0; side < 2; ++side) {
            const auto peer = 1 - side;
            const auto magic = cube ? GC_NET_MAGIC : WNET_MAGIC_INPUT;
            const auto size = net_game_open(&links[side], wire[peer], sizes[peer], magic);
            assert(size);
            if (cube) {
                assert(gc_net_receive_from(&consoles[side], 0, wire[peer], size));
                consoles[side].frame = frame;
            } else {
                wnet_rx_info info{};
                assert(wnet_decode_packet(&remotes[side], wire[peer], size, &info));
            }
        }
    }
    for (unsigned side = 0; side < 2; ++side) {
        std::printf("%s %s, 60 sends: %u -> %u bytes\n", cube ? "GameCube" : "Wii", side ? "guest" : "host",
                    totals[side], totals[side] + 60 * NET_GAME_OVERHEAD);
    }
}

static void packets() {
    uint8_t packet[GC_NET_BYTES]{};
    wnet_sync host{}, guest{}, watch{};
    wnet_seat_map mapping{};
    assert(wnet_seat_map_init(&mapping, WNET_ROLE_HOST, 2, 1, 0));
    wnet_sync_init(&host, &mapping, 8, 1, 0);
    assert(wnet_seat_map_init(&mapping, WNET_ROLE_GUEST, 2, 1, 1));
    wnet_sync_init(&guest, &mapping, 8, 1, 0);
    assert(wnet_seat_map_init(&mapping, WNET_ROLE_WATCH, 2, 0, 0));
    wnet_sync_init(&watch, &mapping, 8, 1, 0);
    wnet_seat_input input[WNET_MAX_SEATS]{};
    input[0].dev_type = WNET_DEV_CORE;
    input[0].hold = 8;
    wnet_rx_info info{};
    for (auto* player : {&host, &guest}) {
        assert(wnet_sync_record_local(player, 8, input, 0));
        auto size = wnet_encode_packet(player, packet, WNET_MAX_PACKET_BYTES, nullptr, 0);
        std::printf("Wii %s: %u bytes\n", player == &host ? "host" : "guest", unsigned(size));
        round_trip(packet, size);
        assert(wnet_decode_packet(player == &host ? &guest : &host, packet, size, &info));
    }
    wnet_watch_peer observer{};
    wnet_watch_peer_init(&observer, 1, 53802, 8);
    auto size = wnet_encode_watch_packet(&host, &observer, 8, packet, WNET_MAX_PACKET_BYTES, nullptr, 0);
    round_trip(packet, size);
    assert(wnet_decode_watch_packet(&watch, packet, size, &info));
    round_trip(packet, wnet_encode_watch_ack(&watch, 53802, packet, sizeof(packet)));
    round_trip(packet, wnet_encode_packet(&host, packet, WNET_MAX_PACKET_BYTES, nullptr, 1));
    for (unsigned role : {GC_NET_HOST, GC_NET_GUEST}) {
        auto play = std::make_unique<gc_netplay>();
        play->role = role;
        play->links = play->seats = play->peers[0].seats = 1;
        play->total = 2;
        play->first = role == GC_NET_GUEST;
        play->peers[0].first = 1 - play->first;
        play->delay = 4;
        uint8_t pads[48] = {1};
        gc_net_capture(play.get(), pads);
        assert(gc_net_sample_input(play.get()));
        size = gc_net_encode_for(play.get(), 0, packet);
        std::printf("GameCube %s: %u bytes\n", role == GC_NET_HOST ? "host" : "guest", unsigned(size));
        round_trip(packet, size);
    }
}

// A tester's Wii U on a phone hotspot got another outside port after 19 minutes
// of play. The other console ignored everything from it and went on sending to
// the old one, so both gave up 15 seconds later. A host with three guests: the
// second one's packets start to come from elsewhere.
template <typename Open, typename Address>
static void moved_console(uint32_t magic, net_link* const (&links)[3], const Open& open, const Address& address) {
    constexpr uint32_t kHome = 0x0A000002u, kPhone = 0x0A000003u, kStranger = 0x0A000063u;
    constexpr unsigned kNobody = 3;
    net_link guests[3]{};
    for (unsigned index = 0; index < 3; ++index) {
        links[index]->direction = NET_GAME;
        guests[index].direction = NET_GAME + 1;
        links[index]->key[0] = guests[index].key[0] = index + 1;
    }
    const auto packet = [&](unsigned guest) {
        Bytes wire(48 + NET_GAME_OVERHEAD, uint8_t(guest));
        for (unsigned index = 0; index < 4; ++index) wire[index] = magic >> (24 - 8 * index);
        assert(net_seal(&guests[guest], wire.data(), 48, wire.size()) == wire.size());
        return wire;
    };
    const auto at = [&](unsigned guest, uint32_t ip, uint32_t port) {
        return address(guest) == std::pair<uint32_t, uint32_t>(ip, port);
    };
    // Guests 0 and 1 share one outside address, as behind one router.
    assert(open(kHome, 5001, packet(0)) == 0 && open(kHome, 5002, packet(1)) == 1 && open(kPhone, 5003, packet(2)) == 2);
    const auto old = packet(1);
    assert(open(kHome, 5002, old) == 1 && at(1, kHome, 5002));
    // Another port, then another address too: only guest 1's link follows.
    assert(open(kHome, 6002, packet(1)) == 1 && at(1, kHome, 6002));
    assert(open(kPhone, 7002, packet(1)) == 1 && at(1, kPhone, 7002));
    // IOS can leave the port out: the link keeps the one it has.
    assert(open(kPhone, 0, packet(1)) == 1 && at(1, kPhone, 7002));
    // A stranger can't move a link: not with a packet of its own, a damaged
    // one, or one it sends again; nor does an old one pull a link back.
    auto damaged = packet(1);
    damaged[20] ^= 1;
    assert(open(kStranger, 9000, Bytes(64, 7)) == kNobody && open(kStranger, 9000, damaged) == kNobody);
    assert(open(kStranger, 9000, old) == kNobody && open(kHome, 5002, old) == kNobody);
    assert(at(0, kHome, 5001) && at(1, kPhone, 7002) && at(2, kPhone, 5003));
    assert(open(kPhone, 7002, packet(1)) == 1 && open(kHome, 5001, packet(0)) == 0);
}

static void moved_consoles() {
    wnet_endpoint endpoints[3]{};
    wnet_stats stats{};
    net_link* const wii[3] = {&endpoints[0].link, &endpoints[1].link, &endpoints[2].link};
    const uint32_t start[3][2] = {{0x0A000002u, 5001}, {0x0A000002u, 5002}, {0x0A000003u, 5003}};
    for (unsigned index = 0; index < 3; ++index) {
        endpoints[index].ip = start[index][0];
        endpoints[index].port = uint16_t(start[index][1]);
    }
    moved_console(WNET_MAGIC_INPUT, wii, [&](uint32_t ip, uint32_t port, Bytes wire) {
        uint32_t size = wire.size();
        const unsigned link = wnet_open_packet(endpoints, 3, ip, uint16_t(port), wire.data(), &size, &stats);
        assert(size == (link < 3 ? 48 : wire.size()));
        return link;
    }, [&](unsigned index) { return std::pair<uint32_t, uint32_t>(endpoints[index].ip, endpoints[index].port); });
    // For the report: two moves, four packets nobody's key opened and one
    // lost (the damaged one).
    assert(stats.moves == 2 && stats.other_words[2] == 4 && stats.skipped_packets == 1);

    const auto play = std::make_unique<gc_netplay>();
    play->links = 3;
    net_link* const cube[3] = {&play->peers[0].protection, &play->peers[1].protection, &play->peers[2].protection};
    for (unsigned index = 0; index < 3; ++index) {
        play->peers[index].ip = start[index][0];
        play->peers[index].port = start[index][1];
    }
    moved_console(GC_NET_MAGIC, cube, [&](uint32_t ip, uint32_t port, Bytes wire) {
        uint32_t size = wire.size();
        const unsigned link = gc_net_open(play.get(), ip, port, wire.data(), &size);
        assert(size == (link < 3 ? 48 : wire.size()));
        return link;
    }, [&](unsigned index) { return std::pair<uint32_t, uint32_t>(play->peers[index].ip, play->peers[index].port); });
}

int main() {
    vectors();
    agreement();
    setup_packets();
    paired_room();
    only_guests_leave_a_trace();
    random_tokens();
    host_removes_a_guest();
    full_wii_room();
    internet::room_by_code(false);
    internet::room_by_code(true);
    internet::refusals();
    internet::closed_while_joining();
    internet::one_router(false);
    internet::one_router(true);
    internet::leaving_does_not_wait();
    internet::look_up_again();
    internet::no_way_through();
    internet::server_away();
    internet::room_on_any_date();
    packets();
    moved_consoles();
    traffic(false);
    traffic(true);
}

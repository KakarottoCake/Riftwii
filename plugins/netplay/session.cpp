// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "session.hpp"

#include <cstdio>
#include <cstring>
#include <utility>

namespace riftwii::lobby {
namespace {

// docs/NETPLAY.md's default game port; the room uses it too, and closes it
// before the game opens it again. Rooms are announced on the last of ten.
constexpr uint16_t room_port = 53790, discovery_port = 53799;
constexpr char path[] = "sd:/riftwii/netplay.txt";
// The meeting server's datagrams are told apart from the room's by size
// and first bytes: the room's are always longer.
static_assert(sizeof(Packet) > meet::kMaxDatagram);
// Before a host without a code asks for one again.
constexpr uint32_t ask_again_ms = 30000;

// Time since `then`, 0 when it is after `now`: a stamp can be taken a little
// later than the frame it is compared in. Only a little: the milliseconds
// follow the Wii's clock over their whole range, so for half of all dates a
// timer still at 0 looks weeks ahead, and it is long due.
uint32_t since(uint32_t now, uint32_t then) {
    constexpr uint32_t most_ahead_ms = 60000;
    return then - now < most_ahead_ms ? 0 : now - then;
}

std::string with_number(const char* text, unsigned number) {
    std::string out = text;
    const auto place = out.find("{1}");
    if (place != std::string::npos) out.replace(place, 3, std::to_string(number));
    return out;
}

const char* refusal(Reason reason) {
    switch (reason) {
        case Reason::Build: return tr("Use the same version of RiftWii as the host.");
        case Reason::Game: return tr("Use the same game and revision as the host.");
        case Reason::Mods: return tr("Your mods or cheats differ from the host's.");
        case Reason::Full: return tr("The room is full.");
        case Reason::WatchersOff: return tr("The host turned off watching.");
        case Reason::Removed: return tr("The host removed you from this room.");
        default: return tr("Could not reach the host.");
    }
}

const char* no_server() {
    return tr("Could not reach the meeting server. Check your internet connection, or join with the host's IP address instead.");
}

// What a guest is told when the server refuses the code.
std::string code_refusal(uint8_t reason) {
    switch (reason) {
        case meet::kErrNoSuchRoom:
            return tr("No room has that code. Check it with the host. A room closes when its host starts the game.");
        case meet::kErrRoomFull:
        case meet::kErrAddressSeats: return tr("That room is full.");
        case meet::kErrGameMismatch:
        case meet::kErrRevisionMismatch: return tr("That room is for another game or another version of this game.");
        case meet::kErrModeMismatch: return tr("That code is for a LAN play room, not a RiftPlay room.");
        case meet::kErrPackMismatch: return refusal(Reason::Mods);
        case meet::kErrRateLimited:
        case meet::kErrServerBusy: return tr("The meeting server is busy. Wait a moment and try again.");
        default: return with_number(tr("The meeting server could not put this Wii in that room (error {1})."), reason);
    }
}

void network(void* arg) {
    auto& session = *static_cast<Session*>(arg);
    char message[160]{};
    session.online = host().net_ready(message, sizeof(message)) != 0;
    // RiftWii's own reason (wii/core/pluginhost.cpp NetReady): the
    // Downloads switch is off, which netplay is told apart from.
    // The plugin runtime has no strstr; NetReady's text starts with it.
    const char prefix[] = "downloads are off";
    bool starts = true;
    for (unsigned index = 0; prefix[index]; ++index) {
        if (message[index] != prefix[index]) {
            starts = false;
            break;
        }
    }
    session.downloads_off = !session.online && starts;
}

void look_up_server(void* arg) {
    static_cast<Session*>(arg)->codes.look_up();
}

// The server's address after the router's answer, not before: the host
// asks for its code once the port is as it will stay, so the address the
// server sees is the one friends reach.
void map_port(void* arg) {
    auto& session = *static_cast<Session*>(arg);
    session.map_ticket = host().port_open_upnp(session.port, session.external, sizeof(session.external));
    // Cleared before `leaving` is read, as leave() sets that before it
    // reads this: one of the two always stops the look-up.
    session.mapping = false;
    if (!session.leaving && !session.codes.server_found()) look_up_server(arg);
}

// This Wii's public address for a host whose router didn't give it (no
// UPnP, or one that won't say): two small sites that answer with the bare
// address, the second if the first fails. They only learn the address the
// request comes from. The answer is untrusted: the buffer takes the reply's
// headers too, and only a body of at most 64 bytes holding a dotted public
// address is kept (public_ipv4). One job runs at a time, so the buffer can
// be static rather than on the network thread's stack.
void look_up_address(void* arg) {
    auto& session = *static_cast<Session*>(arg);
    static const char* const sites[] = {"https://api4.ipify.org/", "https://ipv4.icanhazip.com/"};
    for (const char* site : sites) {
        static uint8_t answer[1024];
        uint32_t length = 0;
        char why[96] = {};
        uint32_t ip = 0;
        if (!host().http_get(site, answer, sizeof(answer), &length, why, sizeof(why))) {
            host().log("Netplay room: the address lookup at %s failed: %s", site, why);
            continue;
        }
        if (!public_ipv4(reinterpret_cast<const char*>(answer), length, ip)) {
            host().log("Netplay room: the address lookup at %s didn't answer with a public address.", site);
            continue;
        }
        std::snprintf(session.external, sizeof(session.external), "%s", address(ip).c_str());
        // Only the first two numbers of an address go in the log.
        host().log("Netplay room: the address lookup at %s says this network is %u.%u.x.x.", site, ip >> 24,
                   (ip >> 16) & 255);
        return;
    }
}

void unmap_port(void* arg) {
    auto& session = *static_cast<Session*>(arg);
    host().port_close_upnp(session.map_ticket, 0);
    session.map_ticket = 0;
}

}  // namespace

void RoomCode::look_up() {
    uint32_t ip = 0;
    if (RWP_HOST_HAS(&host(), net_resolve) && host().net_resolve(meet::kServerHost, &ip) && ip &&
        !meet::is_private_ipv4(ip)) {
        server_ = {ip, meet::kServerPort};
        server_found_ = true;
    } else {
        host().log("Meeting server: its address could not be found, so there are no room codes.");
    }
    looked_up_ = true;
}

void RoomCode::begin(int socket, const meet::RoomRequest& request, const meet::Code* code,
                     const rwp_net_crypto& pick, uint32_t now) {
    uint8_t secret[32], random[32];
    pick.generate(secret, random);
    std::array<uint8_t, meet::kNonceLen> nonce;
    std::memcpy(nonce.data(), random, nonce.size());
    socket_ = socket;
    ended_ = logged_room_ = false;
    client_.emplace(server_, request, nonce);
    host().log("Meeting server: asking %s to %s a room.", meet::log_ip(server_.ip).c_str(), code ? "join" : "open");
    if (code) client_->join(*code, now, *this);
    else client_->create(now, *this);
}

void RoomCode::send(const meet::Addr& to, const meet::Datagram& datagram) {
    // One that fails is like a lost one: the client sends again.
    host().udp_send(socket_, to.ip, to.port, datagram.bytes.data(), datagram.size);
}

bool RoomCode::lookup_failed_for(uint32_t now, uint32_t milliseconds) {
    if (!lookup_seen_) {
        lookup_seen_ = true;
        lookup_seen_at_ = now;
    }
    return since(now, lookup_seen_at_) >= milliseconds;
}

bool RoomCode::receive(const uint8_t* data, unsigned size, Endpoint sender, uint32_t now) {
    if (size > meet::kMaxDatagram || size < 4 || std::memcmp(data, "RWBA", 4)) return false;
    if (!client_) return true;
    if (sender.port) {
        client_->receive(data, size, {sender.ip, sender.port}, now, *this);
        return true;
    }
    // Some IOS builds omit the sender's port. Offer the datagram as from
    // each known address with this IP: the client takes a Punch only with
    // that member's own number and secret, so at most one of them fits.
    if (sender.ip == server_.ip) client_->receive(data, size, server_, now, *this);
    meet::Addr known[2 * meet::kMaxPeers];
    unsigned count = 0;
    for (unsigned index = 0; index < client_->member_count(); ++index) {
        const auto& entry = client_->member(index).entry;
        if (entry.pub.ip == sender.ip) known[count++] = entry.pub;
        if (entry.local.port && entry.local.ip == sender.ip) known[count++] = entry.local;
    }
    for (unsigned index = 0; index < count; ++index) client_->receive(data, size, known[index], now, *this);
    return true;
}

void RoomCode::tick(uint32_t now) {
    if (!client_) return;
    client_->tick(now, *this);
    if (client_->unreachable_count()) {
        if (!missed_) host().log("Meeting server: a friend could not connect directly.");
        missed_ = true;
        missed_at_ = now;
    }
    const auto state = client_->state();
    if (state == meet::Client::State::in_room && !logged_room_) {
        logged_room_ = true;
        host().log("Meeting server: in the room as member %u (this router's outside address %s).",
                   static_cast<unsigned>(client_->member_id()), meet::log_ip(client_->public_addr().ip).c_str());
    }
#ifdef RT_TEST_BUILD
    // For a scripted pair: the second console's script takes it from here.
    // Said again, as the last line can wait in Dolphin's SD image buffer.
    if (state == meet::Client::State::in_room && (!told_ || since(now, told_at_) >= 5000)) {
        told_ = true;
        told_at_ = now;
        host().log("Test build only, room code: %s.", meet::format_room_code(client_->code()).c_str());
    }
#endif
    if (ended_ || (state != meet::Client::State::failed && state != meet::Client::State::closed)) return;
    ended_ = true;
    ended_at_ = now;
    if (state == meet::Client::State::closed)
        host().log("Meeting server: it closed the room (reason %u).", static_cast<unsigned>(client_->closed_reason()));
    else if (client_->failure() == meet::Client::Failure::no_answer) host().log("Meeting server: no answer.");
    else host().log("Meeting server: it refused (error %u).", static_cast<unsigned>(client_->error_reason()));
}

void RoomCode::leave() {
    if (client_) client_->leave(*this);
    client_.reset();
    ended_ = missed_ = false;
    socket_ = -1;
}

// "Check again" in the room's guide: asks the router once more, after the
// player changed its settings (turned UPnP on, forwarded the port).
void Session::recheck() {
    if (!hosting || map_ticket != 0 || host().background_running()) return;
    rechecked = true;
    forwarded = false;
    external[0] = 0;
    start_mapping();
}

void Session::start_mapping() {
    mapping = true;
    mapped = host().background_start(map_port, this) == 0;
    if (!mapped) mapping = false;
}

// "I've forwarded it": the room offers internet play without the router's
// word. The public address is the router's when it gave one, else looked
// up once a room.
void Session::forward() {
    if (!hosting) return;
    forwarded = true;
    if (external[0] || looked_up || host().background_running()) return;
    // Spent only once the job really started, so a failed start can be
    // tried again with another press.
    looked_up = host().background_start(look_up_address, this) == 0;
}

void Session::wait() {
#ifdef RT_TEST_BUILD
    if (test_port) return;
#endif
    rwp_draw commands[2]{};
    commands[0].kind = RWP_DRAW_BACKGROUND;
    commands[0].alpha = 255;
    auto& label = commands[1];
    label.kind = RWP_DRAW_TEXT;
    label.text = tr("Checking the network...");
    label.x = 320;
    label.y = 220;
    label.size = 22;
    label.align = RWP_ALIGN_CENTER;
    label.color = RWP_COLOR_INK;
    label.alpha = 255;
    rwp_input input{};
    while (host().background_running()) host().screen_frame(commands, 2, &input);
}

void Session::init(const rwp_netplay_request& request) {
    crypto = request.crypto;
    identity.cube = request.cube;
    identity.revision = request.revision;
    identity.mods.set(request.mods);
    std::strcpy(identity.game, request.game);
    std::strcpy(identity.build, request.build);
    std::strcpy(identity.members[0].name, request.nickname);
    std::snprintf(identity.title, sizeof(identity.title), "%.64s", request.title[0] ? request.title : request.game);
    for (char& byte : identity.title) {
        if (byte && (byte < 32 || byte > 126)) byte = '?';
    }
}

bool Session::open(bool create, bool watch) {
    online = downloads_off = false;
    wait();
#ifdef RT_TEST_BUILD
    // Autorun has no screen to service a background job.
    if (test_port) network(this);
    else
#endif
    if (host().background_start(network, this) == 0) wait();
    if (downloads_off) {
        error = tr("RiftPlay needs the network. Turn on Settings > Online > Downloads.");
        return false;
    }
    if (!online || !host().net_local_ip()) {
        error = tr("Not connected to the network. Check the Wii's Internet settings.");
        return false;
    }
    hosting = create;
    for (auto& item : channels) item = {};
    announce_failed = heard_room = false;
    attempt = 0;
    joining = leaving = mapping = false;
    codes.look_again();
    // The host takes the room port and guests the ones after it. When a
    // port is taken (another room, another program on the same network
    // stack), the next one is used: the room shows its address with the
    // port, and rooms on the home network announce theirs.
    port = create ? room_port : room_port + 1;
    socket = -1;
#ifdef RT_TEST_BUILD
    if (test_port) {
        port = test_port;
        socket = host().udp_open(port);
        if (socket < 0) {
            error = "Could not open the requested room port.";
            return false;
        }
    } else
#endif
    for (; port < discovery_port; ++port) {
        socket = host().udp_open(port);
        if (socket >= 0) break;
    }
    if (socket < 0) {
        host().log("No UDP port from 53790 to 53798 could be opened, so no room can open.");
        error = tr("Every RiftPlay port (53790 to 53798) is in use. Close the other room and try again.");
        return false;
    }
    Member& self = identity.members[0];
    self.seats = watch ? 0 : 1;
    self.ip.set(host().net_local_ip());
    self.port.set(port);
    // The token is the start of a fresh public key, so it is random and
    // tells nothing, and a host's key is the one its first guest gets.
    // Never 0, which is no token (valid() in netlobby.cpp).
    crypto.generate(secret, next_key);
    std::memcpy(self.token.bytes, next_key, sizeof(self.token.bytes));
    self.token.bytes[3] |= 1u;
    last_send = host().milliseconds() - 1000;
    if (create) {
        room = Room{};
        room.roster = identity;
        room.roster.session = self.token;
        room.roster.type = Type::Roster;
        external[0] = 0;
        map_ticket = 0;
        forwarded = rechecked = looked_up = false;
#ifdef RT_TEST_BUILD
        // The local test pair does not need a router rule.
        if (!test_port)
#endif
            start_mapping();
        page = Page::Room;
    } else {
        discovery = host().udp_open(discovery_port);
        page = Page::Join;
    }
    // Only the first two numbers of an address go in the log.
    const uint32_t ip = self.ip.get();
    host().log("%s on UDP port %u, this Wii is %u.%u.x.x%s.", create ? "Hosting a room" : watch ? "Watching" : "Joining",
               static_cast<unsigned>(port), static_cast<unsigned>(ip >> 24), static_cast<unsigned>((ip >> 16) & 0xffu),
               create ? "" : discovery >= 0 ? ", looking for rooms on port 53799" : ", can't look for rooms (port 53799 is taken)");
    return true;
}

void Session::connect(Endpoint endpoint, uint32_t now) {
    host().log("Connecting to a room at %u.%u.x.x port %u.", static_cast<unsigned>(endpoint.ip >> 24),
               static_cast<unsigned>((endpoint.ip >> 16) & 0xffu), static_cast<unsigned>(endpoint.port));
    server = endpoint;
    crypto.generate(secret, identity.public_key);
    attempt = 0;
    wanted_seats = 0;
    page = Page::Connecting;
    last_host = now;
    last_send = now - 1000;
}

void Session::fail(std::string why) {
    error_text = std::move(why);
    error = error_text.c_str();
}

void Session::join_by_code(const meet::Code& code, uint32_t now) {
    wanted = code;
    joining = true;
    page = Page::Connecting;
    last_host = now;
}

// The meeting service's part of a frame. Nothing here waits.
void Session::pump_code(uint32_t now) {
    if (!use_codes) return;
    const bool wants_room = hosting && page == Page::Room &&
                            (!codes.client() || codes.ended_for(now, ask_again_ms));
    const bool wants_join = joining && !codes.client();
    // Read first: a job seen as ended has its answer in.
    const bool busy = host().background_running();
    if (!codes.server_found() && !busy && (wants_room || wants_join)) {
        // A host's look-up comes with the router's answer (map_port). Here
        // when that job could not start, for a guest, and once more every
        // ask_again_ms for a host whose look-up failed.
        if (!codes.looked_up() || (hosting && codes.lookup_failed_for(now, ask_again_ms))) {
            codes.look_again();
#ifdef RT_TEST_BUILD
            if (test_port) look_up_server(this);
            else
#endif
                if (host().background_start(look_up_server, this) != 0 && joining &&
                    since(now, last_host) >= timeout_ms) error = no_server();
        } else if (joining) {
            error = no_server();
        }
    }
    if ((wants_room || wants_join) && codes.server_found() && !busy) {
        meet::RoomRequest request;
        request.mode = meet::kModeNetplay;
        std::memcpy(request.game.data(), identity.game, request.game.size());
        request.disc_rev = identity.revision;
        // The room itself holds to its limits; guests give their seat at
        // the server back as soon as they are in.
        request.max_players = identity.cube ? 4 : max_players_wii + max_watchers_wii;
        request.pack_hash = identity.mods.get();
        request.local = {identity.members[0].ip.get(), port};
        codes.begin(socket, request, joining ? &wanted : nullptr, crypto, now);
    }
    codes.tick(now);
    if (!joining || !codes.client()) return;

    const meet::Client& client = *codes.client();
    if (const auto way = client.opened_path_of(0)) {
        // The port the host sees this console at, for a host whose IOS
        // doesn't say (receive()): this console's own when the host's local
        // address answered, else the router's outside one. Behind one
        // router too: one that loops its public address back shows the
        // host the outside port (tests/netcrypt_tests.cpp, one_router).
        const bool home = meet::is_private_ipv4(way->ip);
        identity.members[0].port.set(home ? port : client.public_addr().port);
        joining = false;
        connect({way->ip, way->port}, now);
        return;
    }
    if (client.state() == meet::Client::State::failed) {
        fail(client.failure() == meet::Client::Failure::refused ? code_refusal(client.error_reason()) : no_server());
    } else if (client.state() == meet::Client::State::closed) {
        // The host's answer can come just after the server's Closed.
        if (codes.ended_for(now, 1000))
            error = client.closed_reason() == 1
                        ? tr("The room is closed: its host left or started the game. Ask the host for a new room.")
                        : tr("The meeting server closed the room.");
    } else if (client.state() == meet::Client::State::in_room) {
        const auto* room_host = client.find(0);
        if (!room_host || room_host->gave_up) {
            host().log("Meeting server: the host %s.", room_host ? "could not be reached directly" : "is not in the room");
            error = tr("Could not connect to the host directly. Try joining with the host's address, shown in the host's room. The host may have to set up internet play first.");
        }
    }
}

std::string Session::code_text(bool& is_code) const {
    is_code = false;
    const auto* client = codes.client();
    if (client && client->state() == meet::Client::State::in_room) {
        is_code = true;
        return meet::format_room_code(client->code());
    }
    if (codes.looked_up() && !codes.server_found()) return tr("No room code: the meeting server could not be reached.");
    if (!client || client->state() == meet::Client::State::asking) return tr("Getting a room code...");
    if (client->state() == meet::Client::State::closed) return tr("The meeting server closed the room.");
    if (client->failure() != meet::Client::Failure::refused)
        return tr("No room code: the meeting server could not be reached.");
    const auto reason = client->error_reason();
    if (reason == meet::kErrRateLimited || reason == meet::kErrServerBusy)
        return tr("The meeting server is busy. Wait a moment and try again.");
    return with_number(tr("The meeting server could not open a room (error {1})."), reason);
}

Session::Channel* Session::channel(Endpoint target) {
    for (auto& item : channels) {
        if (item.endpoint.ip == target.ip && item.endpoint.port == target.port) return &item;
    }
    return nullptr;
}

void Session::prune() {
    for (auto& item : channels) {
        if (item.endpoint.ip && room.find(item.endpoint.ip, item.endpoint.port) < 0) item = {};
    }
}

void Session::send(Packet packet, Type type, Endpoint target) {
    packet.type = type;
    if (type <= Type::Refuse) {
        host().udp_send(socket, target.ip, target.port, &packet, sizeof(packet));
        return;
    }
    auto* peer = channel(target);
    if (!peer) return;
    uint8_t wire[sizeof(Packet) + NET_OVERHEAD];
    std::memcpy(wire, &packet, sizeof(packet));
    const auto bytes = crypto.seal(&peer->link, wire, sizeof(packet), sizeof(wire));
    if (bytes) host().udp_send(socket, target.ip, target.port, wire, bytes);
}

bool Session::save() {
    const auto settings = config(room.roster, port, server.ip, server.port);
    const auto text = FormatNetplayConfig(settings);
    if (text.empty()) return false;
    void* file = host().stream_open(path, "wb");
    if (!file) return false;
    const bool written = host().stream_write(file, text.data(), text.size()) == text.size();
    if (host().stream_close(file) != 0 || !written) {
        host().remove_path(path);
        return false;
    }
    host().log("Saved netplay.txt for %s with %u local seats on port %u.", identity.game, settings.seats, port);
    return true;
}

void Session::start(uint32_t now) {
    if (!playable(room.roster)) return;
    if (!save()) {
        error = tr("Could not save netplay.txt. Check that the SD card has room and can be written.");
        return;
    }
    // Every console saves first and answers Ack; the countdown waits for
    // the host's Go, sent only once all of them did, so no console starts
    // the game alone.
    for (bool& answered : room.acknowledged) answered = false;
    // Each start attempt has its own number, so a delayed packet from an
    // earlier one cannot acknowledge, cancel or begin this one.
    if (hosting) ++attempt;
    started = now;
    last_send = now - 1000;
    page = Page::Starting;
}

void Session::next_seats(uint32_t now) {
    Packet& roster = room.roster;
    const unsigned self = hosting ? 0 : roster.recipient;
    const unsigned limit = seat_limit(roster, self);
    if (!limit) return;
    // Presses made faster than the host answers count on from the last one.
    const unsigned seats = wanted_seats ? wanted_seats : roster.members[self].seats;
    const unsigned next = seats >= limit ? 1 : seats + 1;
    if (hosting) {
        roster.members[0].seats = static_cast<uint8_t>(next);
        return;
    }
    wanted_seats = next;
    wanted_since = now;
    ask_seats();
}

void Session::ask_seats() {
    // Someone else may have taken the seats since the button was pressed.
    if (wanted_seats > seat_limit(room.roster, room.roster.recipient)) {
        wanted_seats = 0;
        return;
    }
    Packet request = room.roster;
    request.members[request.recipient].seats = static_cast<uint8_t>(wanted_seats);
    send(request, Type::Seats, server);
}

void Session::remove_player(Endpoint guest, uint32_t now) {
    if (!hosting || page != Page::Room) return;
    const int index = room.find(guest.ip, guest.port);
    if (index <= 0) return;
    Packet message = room.roster;
    message.recipient = index;
    message.reason = Reason::Removed;
    send(message, Type::Leave, guest);
    host().log("The host removed a player from the room.");
    room.remove_for_good(index);
    prune();
    last_send = now - 1000;  // the others see it at once
}

void Session::call_off(uint32_t now, const char* why) {
    // Back to the room on every console: a guest still waiting on Go goes
    // back when the next roster comes, and the saved files go.
    host().remove_path(path);
    page = Page::Room;
    last_send = now - 1000;
    notice = why;
}

void Session::receive(Packet& packet, Endpoint sender, uint32_t now) {
    if (hosting) {
        if (packet.type == Type::Hello && (page == Page::Room || page == Page::Starting)) {
            // Never replace an admitted link on an unauthenticated Hello.
            // A retry needs the original transcript, not today's roster.
            if (auto* peer = channel(sender)) {
                send(peer->welcome, Type::Welcome, sender);
                return;
            }
            if (page == Page::Starting) return;
            const Reason reason = room.join(packet, sender.ip, sender.port, now);
            if (reason != Reason::Ok) {
                packet.reason = reason;
                send(packet, Type::Refuse, sender);
                return;
            }
            const int admitted = room.find(sender.ip, sender.port);
            for (auto& peer : channels) {
                if (peer.endpoint.ip) continue;
                peer.welcome = room.roster;
                peer.welcome.type = Type::Welcome;
                peer.welcome.recipient = admitted;
                std::memcpy(peer.welcome.public_key, next_key, sizeof(next_key));
                if (!crypto.derive(&peer.link, secret, &packet, &peer.welcome, true)) break;
                peer.endpoint = sender;
                send(peer.welcome, Type::Welcome, sender);
                // Used now: every guest gets a key of its own.
                crypto.generate(secret, next_key);
                return;
            }
            room.remove(admitted);
            return;
        }
        const int index = room.find(sender.ip, sender.port);
        if (index < 0 || packet.session.get() != room.roster.session.get() ||
            packet.members[packet.recipient].token.get() != room.roster.members[index].token.get()) return;
        if (packet.type == Type::Leave && (page == Page::Room || page == Page::Starting)) {
            room.remove(index);
            prune();
            // Every console already saved the old player list, so even a
            // room that is still playable starts over from the room.
            if (page == Page::Starting) call_off(now, tr("A player left, so the game did not start."));
        }
        if (packet.type == Type::Seats && page == Page::Room &&
            room.reseat(index, packet.members[packet.recipient].seats)) {
            // Show everyone at once.
            last_send = now - 1000;
        }
        if (packet.type == Type::Ack && page == Page::Starting) {
            room.seen[index] = now;
            if (packet.echo.get() == attempt) room.acknowledged[index] = true;
        }
        if (packet.type == Type::Pong && now - packet.echo.get() <= timeout_ms) {
            room.seen[index] = now;
            room.roster.members[index].ping.set(now - packet.echo.get());
        }
        return;
    }
    if (sender.ip != server.ip || sender.port != server.port ||
        packet.members[packet.recipient].token.get() != identity.members[0].token.get()) return;
    if (page == Page::Connecting && packet.type == Type::Refuse) {
        error = refusal(packet.reason);
        return;
    }
    if (!packet.recipient || !packet.session.get() || packet.mods.get() != identity.mods.get() ||
        std::strcmp(packet.game, identity.game) || std::strcmp(packet.build, identity.build) ||
        packet.revision != identity.revision || packet.cube != identity.cube ||
        !packet.members[packet.recipient].seats != !identity.members[0].seats) return;
    if (page == Page::Connecting) {
        if (packet.type != Type::Welcome) return;
        if (!crypto.derive(&channels[0].link, secret, &identity, &packet, false)) return;
        channels[0].endpoint = server;
        page = Page::Room;
        room.roster = packet;
        // The way is open both ways and the room's own messages keep it
        // open: the seat at the meeting server goes back.
        codes.leave();
    }
    if (packet.session.get() != room.roster.session.get()) return;
    last_host = now;
    if (packet.type == Type::Leave) error = refusal(packet.reason);
    if (packet.type == Type::Ping) send(packet, Type::Pong, server);
    if (packet.type == Type::Roster) {
        // A roster from this start attempt or a later one while waiting on
        // Go means the host called the start off; an older one is stale.
        if (packet.echo.get() < attempt) return;
        if (page == Page::Starting) {
            host().remove_path(path);
            page = Page::Room;
        }
        if (page == Page::Room) room.roster = packet;
        if (wanted_seats) {
            const bool given = packet.members[packet.recipient].seats == wanted_seats;
            if (given || now - wanted_since >= 3000) wanted_seats = 0;
            else ask_seats();
        }
    }
    if (packet.type == Type::Start && playable(packet)) {
        const uint32_t start_attempt = packet.echo.get();
        // A newer attempt while waiting on Go: the host called the last one
        // off, and the roster that said so was lost.
        if ((page == Page::Room || page == Page::Starting) && start_attempt > attempt && !waited_long(now)) {
            if (page == Page::Starting) {
                host().remove_path(path);
                page = Page::Room;
            }
            attempt = start_attempt;
            room.roster = packet;
            start(now);
        }
        if (page == Page::Starting && start_attempt == attempt) send(room.roster, Type::Ack, server);
    }
    if (packet.type == Type::Go && page == Page::Starting && packet.echo.get() == attempt) {
        page = Page::Ready;
        started = now;
    }
}

void Session::pump(uint32_t now) {
    if (page != Page::Starting) not_starting = now;
    if (socket < 0) return;
    const bool browse = page == Page::Join;
    const int source = browse ? discovery : socket;
    // A busy LAN must not starve input. One extra byte spots truncated packets.
    for (unsigned attempt = 0; source >= 0 && attempt < 12; ++attempt) {
        uint8_t buffer[sizeof(Packet) + NET_OVERHEAD + 1];
        Endpoint sender;
        const int size = host().udp_receive(source, &sender.ip, &sender.port, buffer, sizeof(buffer));
        if (size <= 0) break;
        if (!sender.ip) continue;
        if (!browse && codes.receive(buffer, size, sender, now)) continue;
        const bool protected_packet = size == sizeof(Packet) + NET_OVERHEAD;
        if (protected_packet) {
            bool verified = false;
            for (auto& peer : channels) {
                if (peer.endpoint.ip != sender.ip || (sender.port && peer.endpoint.port != sender.port)) continue;
                if (!crypto.open(&peer.link, buffer, size)) continue;
                sender = peer.endpoint;
                verified = true;
                break;
            }
            if (!verified) continue;
        } else if (size != sizeof(Packet)) continue;
        Packet packet;
        std::memcpy(&packet, buffer, sizeof(packet));
        if (!valid(packet, sizeof(packet)) || protected_packet != (packet.type > Type::Refuse)) continue;
        if (!protected_packet && !browse) {
            if (hosting && packet.type != Type::Hello) continue;
            if (!hosting && (page != Page::Connecting ||
                             (packet.type != Type::Welcome && packet.type != Type::Refuse))) continue;
        }
        // The room's own host is known by the address this guest dialled:
        // its packets only tell the port behind its router.
        if (!sender.port) sender.port = !hosting && !browse ? server.port : packet.members[hosting ? packet.recipient : 0].port.get();
        if (!browse) {
            receive(packet, sender, now);
        } else if (packet.type == Type::Announce && packet.count == 1) {
            if (!heard_room) {
                heard_room = true;
                host().log("Heard a room's announcement from %u.%u.x.x.", static_cast<unsigned>(sender.ip >> 24),
                           static_cast<unsigned>((sender.ip >> 16) & 0xffu));
            }
            for (auto& item : nearby) {
                if (item.endpoint.ip != sender.ip && item.endpoint.ip && now - item.seen < timeout_ms) continue;
                item = {sender, std::string(packet.members[0].name) + "  -  " + packet.title, now};
                break;
            }
        }
    }
    if (browse) return;
    pump_code(now);
    if (joining || error) return;
    if (page == Page::Ready) {
        // The host repeats Go through its countdown, so a guest that
        // missed one still counts down.
        if (hosting && since(now, last_send) >= 120) {
            last_send = now;
            Packet message = room.roster;
            message.echo.set(attempt);
            for (unsigned index = 1; index < message.count; ++index) {
                const auto& member = message.members[index];
                message.recipient = index;
                send(message, Type::Go, {member.ip.get(), static_cast<uint16_t>(member.port.get())});
            }
        }
        return;
    }
    if (!hosting) {
        if (since(now, last_host) >= timeout_ms) error = refusal(Reason::Ok);
        if (page == Page::Connecting && since(now, last_send) >= 400) {
            send(identity, Type::Hello, server);
            last_send = now;
        }
        return;
    }
    const bool starting = page == Page::Starting;
    if (!starting) {
        room.expire(now);
        prune();
    }
    if (starting && room.ready()) {
        page = Page::Ready;
        started = now;
        last_send = now - 1000;
        return;
    }
    if (starting && since(now, started) >= timeout_ms) {
        call_off(now, tr("A player did not answer, so the game did not start. Try again."));
        return;
    }
    if (since(now, last_send) < (starting ? 120u : 650u)) return;
    last_send = now;
    Packet message = room.roster;
    for (unsigned index = 1; index < message.count; ++index) {
        const auto& member = message.members[index];
        Endpoint target{member.ip.get(), static_cast<uint16_t>(member.port.get())};
        message.recipient = index;
        message.echo.set(attempt);
        send(message, starting ? Type::Start : Type::Roster, target);
        if (!starting) {
            message.echo.set(now);
            send(message, Type::Ping, target);
        }
    }
    if (!starting) {
        Packet notice = identity;
        notice.type = Type::Announce;
        notice.free = 4 - players(message);
        const int sent = host().udp_broadcast(socket, discovery_port, &notice, sizeof(notice));
        // Once per room: an announcement the network refuses means nobody
        // on the home network sees this room in their list.
        if (sent < 0 && !announce_failed) {
            announce_failed = true;
            host().log("The room's announcement to the home network failed (%d); others can still type this Wii's address.", sent);
        }
    }
}

void Session::leave(bool launch) {
    for (const auto& peer : channels) {
        if (peer.link.rejected) host().log("The room dropped %u packets that failed verification or arrived late.",
                                           static_cast<unsigned>(peer.link.rejected));
    }
    if (launch) {
        for (unsigned index = 0; index < max_room_links; ++index) {
            const auto& peer = channels[index];
            crypto.install(index, peer.endpoint.ip, peer.endpoint.port, &peer.link);
        }
    }
    if (!launch && socket >= 0) {
        if (hosting) {
            Packet message = room.roster;
            for (unsigned index = 1; index < message.count; ++index) {
                message.recipient = index;
                const auto& guest = message.members[index];
                send(message, Type::Leave, {guest.ip.get(), static_cast<uint16_t>(guest.port.get())});
            }
        } else if (page == Page::Room || page == Page::Starting) {
            // While the game is starting too: the host then calls it off.
            send(room.roster, Type::Leave, server);
        }
        host().remove_path(path);
    }
    // Before the socket goes: the server closes a host's room, and the game
    // opens the same port next, so the routers' ways in stay good.
    codes.leave();
    joining = false;
    if (socket >= 0) host().udp_close(socket);
    if (discovery >= 0) host().udp_close(discovery);
    socket = discovery = -1;
    // Any background job (the router request or the address lookup) writes
    // into this session, so it has to finish before the session goes away.
    // A look-up is told to stop, which takes a tenth of a second; a request
    // to the router ends by itself (a few seconds), as one cut short could
    // leave the port open with nobody to close it.
    leaving = true;
    if (!mapping) host().background_cancel();
    wait();
    if (mapped) {
        if (launch) {
            host().port_close_upnp(map_ticket, 1);
            map_ticket = 0;
        } else if (host().background_start(unmap_port, this) == 0) {
            wait();
        } else {
            // No background job could start: let the ticket go without
            // asking the router (that would stall the menu on its HTTP
            // requests), so the next room's mapping isn't refused. The
            // router's rule stays until it lapses or the next mapping.
            host().port_close_upnp(map_ticket, 1);
            map_ticket = 0;
        }
        mapped = false;
    }
    attempt = 0;
    page = Page::Hub;
}

}  // namespace riftwii::lobby

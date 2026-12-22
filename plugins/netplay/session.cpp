// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "session.hpp"

#include <cstdio>
#include <cstring>

namespace riftwii::lobby {
namespace {

// docs/NETPLAY.md's default game port; the room uses it too, and closes it
// before the game opens it again. Rooms are announced on the last of ten.
constexpr uint16_t room_port = 53790, discovery_port = 53799;
constexpr char path[] = "sd:/riftwii/netplay.txt";

const char* refusal(Reason reason) {
    switch (reason) {
        case Reason::Build: return tr("Use the same version of RiftWii as the host.");
        case Reason::Game: return tr("Use the same game and revision as the host.");
        case Reason::Mods: return tr("Your mods or cheats differ from the host's.");
        case Reason::Full: return tr("The room is full.");
        case Reason::WatchersOff: return tr("The host turned off watching.");
        default: return tr("Could not reach the host.");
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

void map_port(void* arg) {
    auto& session = *static_cast<Session*>(arg);
    session.map_ticket = host().port_open_upnp(session.port, session.external, sizeof(session.external));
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

// "Check again" in the room's guide: asks the router once more, after the
// player changed its settings (turned UPnP on, forwarded the port).
void Session::recheck() {
    if (!hosting || map_ticket != 0 || host().background_running()) return;
    rechecked = true;
    forwarded = false;
    external[0] = 0;
    mapped = host().background_start(map_port, this) == 0;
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
        error = tr("Netplay needs the network. Turn on Settings > Online > Downloads.");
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
        error = tr("Every netplay port (53790 to 53798) is in use. Close the other room and try again.");
        return false;
    }
    Member& self = identity.members[0];
    self.seats = watch ? 0 : 1;
    self.ip.set(host().net_local_ip());
    self.port.set(port);
    self.token.set((host().milliseconds() ^ self.ip.get() ^ port) | 1u);
    last_send = 0;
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
            mapped = host().background_start(map_port, this) == 0;
        published.clear();
        codes.publish({self.ip.get(), port}, published);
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

void Session::connect(Endpoint endpoint) {
    host().log("Connecting to a room at %u.%u.x.x port %u.", static_cast<unsigned>(endpoint.ip >> 24),
               static_cast<unsigned>((endpoint.ip >> 16) & 0xffu), static_cast<unsigned>(endpoint.port));
    server = endpoint;
    crypto.generate(secret, identity.public_key);
    attempt = 0;
    wanted_seats = 0;
    page = Page::Connecting;
    last_host = host().milliseconds();
    last_send = last_host - 1000;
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
                crypto.generate(secret, peer.welcome.public_key);
                if (!crypto.derive(&peer.link, secret, &packet, &peer.welcome, true)) break;
                peer.endpoint = sender;
                send(peer.welcome, Type::Welcome, sender);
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
    }
    if (packet.session.get() != room.roster.session.get()) return;
    last_host = now;
    if (packet.type == Type::Leave) error = refusal(Reason::Ok);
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
        if (page == Page::Room && start_attempt > attempt) {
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
        if (!sender.port) sender.port = packet.members[hosting ? packet.recipient : 0].port.get();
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
    if (page == Page::Ready) {
        // The host repeats Go through its countdown, so a guest that
        // missed one still counts down.
        if (hosting && now - last_send >= 120) {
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
        if (now - last_host >= timeout_ms) error = refusal(Reason::Ok);
        if (page == Page::Connecting && now - last_send >= 400) {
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
    if (starting && now - started >= timeout_ms) {
        call_off(now, tr("A player did not answer, so the game did not start. Try again."));
        return;
    }
    if (now - last_send < (starting ? 120u : 650u)) return;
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
        } else if (page == Page::Room) {
            send(room.roster, Type::Leave, server);
        }
        host().remove_path(path);
    }
    if (socket >= 0) host().udp_close(socket);
    if (discovery >= 0) host().udp_close(discovery);
    socket = discovery = -1;
    // Any background job (the router request or the address lookup) writes
    // into this session, so it has to finish before the session goes away.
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

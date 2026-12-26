// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "session.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <vector>

namespace riftwii::lobby {
namespace {

enum Action { None, Host, Join, Watch, Code, Address, EditCode, EditIp, EditPort, Seats, Connect,
              Controls, Allow, Start, NearbyOne, NearbyTwo, NearbyThree, Fresh, Guide, Recheck, Forwarded,
              CloseGuide, CloseNote, OpenRemove, CloseRemove, RemoveFirst };

struct Target {
    Action action;
    int left, top, width, height;
};

class Screen {
public:
    explicit Screen(const rwp_screen_info& info) : view(info), left(info.safe_x + 6), width(info.safe_w - 12) {}

    void init(rwp_netplay_request& request) {
        session.init(request);
        title.assign(request.title);
        commands.reserve(96);
        labels.reserve(96);
        targets.reserve(12);
    }

    bool loop();
    // After an allocation failure the launch leaves without unwinding:
    // close the room and its sockets now, before the tracked blocks go back.
    void abandon() { session.leave(false); }

private:
    Session session;
    rwp_screen_info view;
    int left, width;
    std::string title;
    std::vector<rwp_draw> commands;
    std::vector<std::string> labels;
    std::vector<Target> targets;
    unsigned focus = 0;
    bool use_code = true;
    // The guide to internet play when the router didn't open the port.
    bool guide = false;
    // The list to take a player out of the room, and who each of its buttons
    // was in the last frame: a press is about what the host saw.
    bool removing = false;
    Endpoint picks[max_room_links]{};
    const char* note = nullptr;  // a message over the room, which goes on behind it
    char code[meet::kCodeLen + 2]{}, ip[16]{}, port[6]{};  // the code with its dash

    rwp_draw& draw(unsigned kind, int x = 0, int y = 0, int wide = 0, int high = 0) {
        commands.emplace_back();
        auto& command = commands.back();
        command.kind = kind;
        command.x = x;
        command.y = y;
        command.w = wide;
        command.h = high;
        command.alpha = 255;
        return command;
    }

    void text(int x, int y, int wide, const std::string& label, int size = 17,
              unsigned colour = RWP_COLOR_INK, int lines = 0) {
        labels.push_back(label);
        auto& command = draw(RWP_DRAW_TEXT, lines ? x : x + wide / 2, y, wide, lines);
        command.align = lines ? RWP_ALIGN_LEFT : RWP_ALIGN_CENTER;
        command.text = labels.back().c_str();
        while (!lines && size > 12 && host().text_width(command.text, size) > wide) --size;
        command.size = size;
        command.color = colour;
    }

    void button(Action action, int x, int y, int wide, int high, const std::string& label, bool primary = false) {
        const bool lit = action != None && targets.size() == focus;
        if (action != None) targets.push_back({action, x, y, wide, high});
        if (high >= 55 || primary || action == None) {
            draw(RWP_DRAW_CARD, x, y, wide, high).flags = (lit ? RWP_LIT : 0) | (primary ? RWP_PRIMARY : 0);
        } else {
            draw(RWP_DRAW_SKIN, x, y, wide, high).arg = lit ? RWP_SKIN_PILL_LIT : RWP_SKIN_PILL;
        }
        const int size = high >= 55 ? 24 : 17;
        text(x + 9, y + (high - size) / 2 - 1, wide - 18, label, size, action ? RWP_COLOR_INK : RWP_COLOR_INK_SOFT);
    }

    void choice(Action action, int x, int y, int wide, int high, const std::string& label,
                const std::string& detail, bool primary = false) {
        const bool lit = targets.size() == focus;
        targets.push_back({action, x, y, wide, high});
        draw(RWP_DRAW_CARD, x, y, wide, high).flags = (lit ? RWP_LIT : 0) | (primary ? RWP_PRIMARY : 0);
        text(x + 18, y + 12, wide - 36, label, 24, RWP_COLOR_INK, 1);
        text(x + 18, y + 44, wide - 36, detail, 15, RWP_COLOR_INK_SOFT, 1);
    }

    void prompt(unsigned key, const char* label) {
        auto& command = draw(RWP_DRAW_PROMPT);
        command.arg = key;
        command.text = label;
    }

    void close_remove() {
        if (removing) focus = 0;
        removing = false;
    }

    void hub();
    void join(uint32_t now);
    void room(uint32_t now);
    void port_guide();
    void remove_card();
    void note_card();
    void frame(uint32_t now);
    void act(Action action, uint32_t now);
    void connect(uint32_t now);
    Action input(const rwp_input& keys);
};

void Screen::hub() {
    const int column = view.widescreen ? width * 56 / 100 : width;
    text(left, 88, width, title, 23, RWP_COLOR_ACCENT);
    choice(Host, left, 135, column, 76, tr("Host a room"),
           tr("Open a room on this Wii. Friends join you."), true);
    choice(Join, left, 224, column, 76, tr("Join a room"),
           tr("Play in a friend's room."));
    choice(Watch, left, 313, column, 76, tr("Watch"),
           tr("See a friend's game. Your controllers stay off."));
    if (view.widescreen) {
        const int start = left + column + 16;
        const int wide = width - column - 16;
        draw(RWP_DRAW_CARD, start, 135, wide, 254);
        text(start + 14, 159, wide - 28, tr("RiftPlay"), 24, RWP_COLOR_ACCENT);
        text(start + 20, 209, wide - 40, tr("Play with friends on other Wiis, at home or online."), 18, RWP_COLOR_INK, 3);
        text(start + 20, 293, wide - 40, tr("Use the same game and revision as the host."), 17, RWP_COLOR_INK_SOFT, 4);
    }
}

void Screen::join(uint32_t now) {
    const int half = width / 2 - 5;
    button(Code, left, 87, half, 46, tr("Room code"), use_code);
    button(Address, left + half + 10, 87, half, 46, tr("Host address"), !use_code);
    if (use_code) {
        // As typed, without the dash and spaces.
        std::string typed;
        for (const char* at = code; *at; ++at) {
            if (*at != '-' && *at != ' ') typed += *at >= 'a' && *at <= 'z' ? static_cast<char>(*at - 32) : *at;
        }
        constexpr int cells = meet::kCodeLen;
        const int cell = width / cells;
        targets.push_back({EditCode, left, 145, width, 51});
        for (int index = 0; index < cells; ++index) {
            const int x = left + cell * index;
            draw(RWP_DRAW_CARD, x + 3, 145, cell - 6, 51).flags = focus == 2 ? RWP_LIT : 0;
            text(x, 155, cell, index < static_cast<int>(typed.size()) ? std::string(1, typed[index]) : "-", 24);
        }
    } else {
        button(EditIp, left, 145, width - 148, 51, ip[0] ? ip : tr("Type the host's address"));
        button(EditPort, left + width - 138, 145, 138, 51, port[0] ? port : std::string(tr("Port")) + " 53790");
    }
    const unsigned seats = session.identity.members[0].seats;
    if (seats) button(Seats, left, 206, half, 40, std::string(tr("Controllers on this Wii")) + ": " + std::to_string(seats));
    else text(left, 215, half, tr("Watch only"));
    button(Connect, left + half + 10, 206, half, 40, tr("Connect"), true);
    text(left, 253, width, tr("Rooms on your home network"), 17, RWP_COLOR_ACCENT);
    // Rooms that stopped announcing drop out, and the rest close up the gap.
    int shown = 0;
    for (unsigned index = 0; index < 3; ++index) {
        const Nearby& item = session.nearby[index];
        if (!item.endpoint.ip || now - item.seen >= timeout_ms) continue;
        button(static_cast<Action>(NearbyOne + index), left, 277 + shown * 41, width, 37, item.label);
        ++shown;
    }
    // Without the search port (another program holds it) a typed address
    // still works.
    const char* empty = session.discovery >= 0 ? tr("Looking for rooms...")
                                               : tr("Can't look for rooms here. Type the host's address.");
    if (!shown) text(left, 290, width, empty, 16, RWP_COLOR_INK_SOFT);
    prompt(RWP_KEY_PLUS, tr("Connect"));
}

void Screen::room(uint32_t now) {
    const Packet& roster = session.room.roster;
    const unsigned room_focus = focus;
    if (guide || removing) focus = ~0u;
    const int column = width * 56 / 100;
    const int right = left + column + 10;
    const int side = width - column - 10;
    draw(RWP_DRAW_CARD, left, 82, column, 78);
    // A room code needs no open port, so the router's guide is only offered
    // once a friend couldn't connect with it. It used to be the first thing
    // the host's cursor stood on, and A told them to forward a port.
    bool code_is_enough = false;
    if (session.hosting) {
        bool is_code;
        const std::string code_text = session.code_text(is_code);
        if (is_code) {
            code_is_enough = !session.codes.missed_any_friend();
            text(left + 8, 87, column - 16, title, 17);
            text(left + 8, 111, column - 16, std::string(tr("Room code")) + ": " + code_text, 20, RWP_COLOR_ACCENT);
            text(left + 8, 139, column - 16, session.codes.missed_friend(now)
                     ? tr("A friend could not connect directly.") : tr("Friends join with this code."),
                 14, RWP_COLOR_INK_SOFT);
        } else {
            text(left + 8, 87, column - 16, title, 17);
            text(left + 8, 114, column - 16, code_text, 15, RWP_COLOR_INK_SOFT, 2);
        }
    } else {
        text(left + 8, 109, column - 16, title, 20);
    }
    draw(RWP_DRAW_CARD, right, 82, side, 78);
    const bool busy = host().background_running();
    const bool internet = session.hosting && !busy && session.external[0];
    // The router opened the port (a ticket), or the player says they
    // forwarded it by hand; only then can friends on the internet reach it.
    const bool opened = session.map_ticket != 0;
    std::string endpoint = address(session.server.ip, session.server.port);
    if (session.hosting) endpoint = internet ? std::string(session.external) + ":" + std::to_string(session.port)
                                             : address(roster.members[0].ip.get(), session.port);
    text(right + 6, 87, side - 12, session.hosting ? tr("This Wii's address") : tr("Host address"), 15);
    text(right + 6, 110, side - 12, endpoint, 19, RWP_COLOR_ACCENT);
    const bool edit_room = session.hosting && session.page == Page::Room;
    if (session.hosting && busy) {
        text(right + 5, 137, side - 10, tr("Checking the router..."), 14, RWP_COLOR_INK_SOFT);
    } else if (session.hosting && internet && !opened) {
        text(right + 5, 137, side - 10, tr("If the port is forwarded"), 14, RWP_COLOR_INK_SOFT);
    } else if (session.hosting && !internet && !code_is_enough) {
        // A small button, not a line of text: it opens the guide.
        button(edit_room ? Guide : None, right + 4, 134, side - 8, 22, tr("Set up internet play"));
    }

    constexpr unsigned colours[] = {0x2472ceff, 0xd03f46ff, 0x228553ff, 0xbc7515ff};
    unsigned member = 0, controller = 0;
    for (unsigned seat = 0; seat < 4; ++seat) {
        const int top = 170 + seat * 45;
        draw(RWP_DRAW_CARD, left, top, column, 41);
        auto& badge = draw(RWP_DRAW_RECT, left + 6, top + 5, 34, 31);
        badge.color = colours[seat];
        badge.arg = 1;
        text(left + 6, top + 10, 34, "P" + std::to_string(seat + 1), 16, 0xffffffff);
        while (member < roster.count && controller >= roster.members[member].seats) {
            ++member;
            controller = 0;
        }
        if (member == roster.count) {
            text(left + 44, top + 10, column - 52, tr("Open"), 16, RWP_COLOR_INK_SOFT);
            continue;
        }
        const auto& player = roster.members[member];
        const unsigned self = session.hosting ? 0 : roster.recipient;
        // The host's row shows the host's ping as each guest measured it; a
        // guest sees its own ping to the host on the host's row.
        const unsigned ping = member ? player.ping.get() : roster.members[roster.recipient].ping.get();
        std::string name = player.name;
        if (!member) name += std::string("  (") + tr("Host") + ")";
        text(left + 44, top + 1, column - 135, name, 16, RWP_COLOR_INK, 1);
        // The number counts the controllers on that console, not the players,
        // so a Wii with one Wii Remote shows none: "Wii Remote 1" beside P2
        // read as player 1. A GameCube controller's is the port to use.
        std::string controls = roster.cube ? tr("Controller") : tr("Wii Remote");
        ++controller;
        if (roster.cube || player.seats > 1) controls += " " + std::to_string(controller);
        text(left + 44, top + 21, column - 135, controls, 14, RWP_COLOR_INK_SOFT, 1);
        if (member == self) {
            text(left + column - 90, top + 11, 84, tr("This Wii"), 14, RWP_COLOR_ACCENT);
            continue;
        }
        for (int bar = 0; bar < 3; ++bar) {
            const int height = 6 + bar * 5;
            draw(RWP_DRAW_RECT, left + column - 86 + bar * 6, top + 28 - height, 4, height).color =
                ping < static_cast<unsigned>(240 - bar * 90) ? RWP_COLOR_ACCENT : RWP_COLOR_FIELD;
        }
        text(left + column - 65, top + 11, 60, std::to_string(ping) + " ms", 14);
    }
    draw(RWP_DRAW_CARD, left, 351, column, 46);
    const unsigned observers = watching(roster);
    std::string watchers = std::string(tr("Watchers")) + ": " + std::to_string(observers);
    if (!roster.cube && observers == 2) {
        // Give each name its own row so two long nicknames still fit.
        const int label_width = column / 3;
        text(left + 4, 363, label_width, watchers, 15);
        int top = 353;
        for (unsigned index = 1; index < roster.count; ++index) {
            if (roster.members[index].seats) continue;
            text(left + label_width + 8, top, column - label_width - 14, roster.members[index].name, 15);
            top += 20;
        }
    } else {
        for (unsigned index = 1; index < roster.count; ++index) {
            if (!roster.members[index].seats) watchers += std::string("  ") + roster.members[index].name;
        }
        text(left + 6, 363, column - 12, watchers, 16);
    }
    const bool edit = session.hosting && session.page == Page::Room;
    const char* feel = roster.slack == 2 ? tr("Short") : roster.slack == 4 ? tr("Normal") : tr("Long");
    // A Wii room has a fourth choice, the save everyone starts from, so its
    // buttons are a little shorter. GameCube netplay always starts from the
    // host's memory card.
    const bool wii = !roster.cube;
    const int step = wii ? 35 : 45;
    const int tall = wii ? 31 : 40;
    button(edit ? Controls : None, right, 170, side, tall, std::string(tr("Button delay")) + ": " + feel);
    // Every player sets their own console's number; the rest is the host's.
    const bool edit_seats = session.page == Page::Room && roster.members[roster.recipient].seats;
    button(edit_seats ? Seats : None, right, 170 + step, side, tall, std::string(tr("Controllers on this Wii")) + ": " +
           std::to_string(roster.members[roster.recipient].seats));
    button(edit ? Allow : None, right, 170 + 2 * step, side, tall, std::string(tr("Allow watchers")) + ": " +
           (roster.watchers ? tr("On") : tr("Off")));
    if (wii)
        button(edit ? Fresh : None, right, 170 + 3 * step, side, tall, std::string(tr("Saves")) + ": " +
               (roster.fresh ? tr("Fresh") : tr("Host's")));
    const bool ready = playable(roster);
    const int status = wii ? 310 : 307;
    text(right + 4, status, side - 8, tr("Same game / Same mods"), 15, RWP_COLOR_ACCENT);
    text(right + 4, status + (wii ? 17 : 19), side - 8, ready ? tr("Connected") : tr("Waiting for players"), 15);
    if (session.page == Page::Starting) {
        text(right + 5, 356, side - 10, tr("Getting everyone ready..."), 16, RWP_COLOR_INK, 2);
    } else if (session.hosting) {
        button(edit && ready ? Start : None, right, 351, side, 46, tr("Start game"), ready);
        if (edit && ready) prompt(RWP_KEY_PLUS, tr("Start game"));
    } else text(right + 5, 356, side - 10, tr("Waiting for the host to start"), 16, RWP_COLOR_INK, 2);
    focus = room_focus;
    if (guide && session.page == Page::Room && session.hosting) port_guide();
    if (session.page != Page::Room || !session.hosting || roster.count < 2) close_remove();
    if (removing) remove_card();
    else if (session.page == Page::Room && session.hosting && roster.count > 1 && !guide && !note)
        prompt(RWP_KEY_MINUS, tr("Remove a player"));
    if (note) note_card();
    if (session.page != Page::Ready) return;
    draw(RWP_DRAW_RECT, view.left, 0, view.width, 480).color = 0x00000088;
    draw(RWP_DRAW_CARD, 79, 140, 482, 200);
    text(95, 160, 450, tr("Everyone's ready"), 26, RWP_COLOR_ACCENT);
    const unsigned seats = roster.members[roster.recipient].seats;
    std::string ports = seats ? (roster.cube ? tr("Controller") : tr("Wii Remote")) : tr("Watch only");
    const unsigned first = first_seat(roster);
    for (unsigned index = 1; index <= seats; ++index) {
        if (roster.cube || seats > 1) ports += "  " + std::to_string(index);
        if (!roster.cube) ports += " (P" + std::to_string(first + index) + ")";
    }
    text(95, 207, 450, ports, 21);
    text(95, 244, 450, seats ? tr("Leave the other controllers off.") : tr("Turn off all controllers."), 18);
    text(95, 278, 450, std::to_string(3 - (now - session.started) / 1000), 32, RWP_COLOR_ACCENT);
}

// Why a start was called off. Drawn over the room, not a popup: a popup
// waits for this player, and the other consoles would hear nothing from the
// room meanwhile and leave it.
void Screen::note_card() {
    targets.clear();
    focus = 0;
    draw(RWP_DRAW_RECT, view.left, 0, view.width, 480).color = 0x00000088;
    draw(RWP_DRAW_CARD, 79, 140, 482, 200);
    text(95, 156, 450, tr("RiftPlay"), 24, RWP_COLOR_ACCENT);
    text(95, 194, 450, note, 17, RWP_COLOR_INK, 4);
    button(CloseNote, 245, 288, 150, 40, tr("OK"), true);
}

// Over the room, for its host: everyone else in it, one button each.
void Screen::remove_card() {
    targets.clear();
    const Packet& roster = session.room.roster;
    const unsigned others = roster.count - 1;
    // Someone came or went: the buttons moved, so the choice goes back to
    // Close, where it also starts.
    bool moved = false;
    for (unsigned index = 0; index < max_room_links; ++index) {
        Endpoint guest;
        if (index < others) {
            const Member& member = roster.members[index + 1];
            guest = {member.ip.get(), static_cast<uint16_t>(member.port.get())};
        }
        moved = moved || guest.ip != picks[index].ip || guest.port != picks[index].port;
        picks[index] = guest;
    }
    if (moved || focus > others) focus = others;
    draw(RWP_DRAW_RECT, view.left, 0, view.width, 480).color = 0x00000088;
    const int wide = std::min(width, 540);
    const int x = left + (width - wide) / 2;
    draw(RWP_DRAW_CARD, x, 84, wide, 318);
    text(x + 16, 96, wide - 32, tr("Remove a player"), 24, RWP_COLOR_ACCENT);
    text(x + 18, 132, wide - 36, tr("They can't join this room again."), 16);
    unsigned seat = roster.members[0].seats;
    for (unsigned index = 0; index < others; ++index) {
        const Member& member = roster.members[index + 1];
        const std::string place = member.seats ? "P" + std::to_string(seat + 1) : std::string(tr("Watch only"));
        seat += member.seats;
        button(static_cast<Action>(RemoveFirst + index), x + 18, 164 + static_cast<int>(index) * 36, wide - 36, 32,
               place + "  -  " + member.name);
    }
    button(CloseRemove, x + (wide - 150) / 2, 352, 150, 40, tr("Close"));
}

// Over the room, for a host whose router didn't open the port by itself:
// what to forward, with this Wii's own numbers, then "Check again" (the
// router once more, say after turning UPnP on) or "I've forwarded it" (for
// routers that never answer; the room then shows the public address).
void Screen::port_guide() {
    // Only the guide's buttons can be chosen while it is open.
    targets.clear();
    if (focus > 2) focus = 0;
    const Packet& roster = session.room.roster;
    draw(RWP_DRAW_RECT, view.left, 0, view.width, 480).color = 0x00000088;
    const int wide = std::min(width, 540);
    const int x = left + (width - wide) / 2;
    draw(RWP_DRAW_CARD, x, 84, wide, 318);
    text(x + 16, 96, wide - 32, tr("Play over the internet"), 24, RWP_COLOR_ACCENT);
    const char* why = session.rechecked ? tr("The router still didn't open the port.")
                                        : tr("Your router didn't open the port for RiftPlay by itself.");
    text(x + 18, 132, wide - 36, why, 16, RWP_COLOR_INK, 2);
    text(x + 18, 160, wide - 36, tr("In your router's settings, forward this port to this Wii:"), 16,
         RWP_COLOR_INK, 2);
    // The two numbers to type are read, not pressed: plain text.
    const int half = (wide - 46) / 2;
    text(x + 18, 196, half, std::string(tr("UDP port")), 14, RWP_COLOR_INK_SOFT);
    text(x + 18, 214, half, std::to_string(session.port), 22, RWP_COLOR_ACCENT);
    text(x + 28 + half, 196, half, std::string(tr("This Wii's address")), 14, RWP_COLOR_INK_SOFT);
    text(x + 28 + half, 214, half, address(roster.members[0].ip.get()), 22, RWP_COLOR_ACCENT);
    const char* where = tr("It is usually under Port Forwarding, Firewall or Advanced. Or turn on UPnP, which lets games open the port themselves.");
    text(x + 18, 254, wide - 36, where, 15, RWP_COLOR_INK_SOFT, 3);
    const int third = (wide - 56) / 3;
    button(Recheck, x + 18, 344, third, 42, tr("Check again"));
    button(Forwarded, x + 28 + third, 344, third, 42, tr("I've forwarded it"));
    button(CloseGuide, x + 38 + 2 * third, 344, third, 42, tr("Close"));
}

void Screen::frame(uint32_t now) {
    commands.clear();
    labels.clear();
    targets.clear();
    draw(RWP_DRAW_BACKGROUND);
    draw(RWP_DRAW_SKIN, view.left, 0, view.width, 73).arg = RWP_SKIN_TITLE_BAND;
    draw(RWP_DRAW_SKIN, view.left, 410, view.width, 70).arg = RWP_SKIN_FOOTER;
    const Page page = session.page;
    const bool in_room = page == Page::Room || page == Page::Starting || page == Page::Ready;
    const char* heading = in_room ? tr("RiftPlay room") : tr("RiftPlay");
    if (page == Page::Join) heading = session.identity.members[0].seats ? tr("Join a room") : tr("Watch");
    text(left, 27, width, heading, 28, RWP_COLOR_ON_BAND);
    if (page != Page::Ready && (page != Page::Starting || session.stuck(now))) prompt(RWP_KEY_B, in_room ? tr("Leave room") : tr("Back"));
    if (page == Page::Hub) hub();
    else if (page == Page::Join) join(now);
    else if (page == Page::Connecting) text(left, 214, width, tr("Connecting..."), 24);
    else room(now);
    if (!targets.empty()) prompt(RWP_KEY_A, tr("Select"));
}

Action Screen::input(const rwp_input& keys) {
    if ((keys.pressed & RWP_KEY_MINUS) && session.page == Page::Room && session.hosting &&
        session.room.roster.count > 1 && !guide && !note && !removing) return OpenRemove;
    if ((keys.pressed & RWP_KEY_PLUS) && !guide && !note && !removing) {
        if (session.page == Page::Join) return Connect;
        if (session.page == Page::Room && session.hosting && playable(session.room.roster)) return Start;
    }
    if (targets.empty()) return None;
    if (focus >= targets.size()) focus = 0;
    const unsigned previous = focus;
    if (keys.pressed & (RWP_KEY_RIGHT | RWP_KEY_DOWN)) focus = (focus + 1) % targets.size();
    if (keys.pressed & (RWP_KEY_LEFT | RWP_KEY_UP)) focus = focus ? focus - 1 : targets.size() - 1;
    bool hit = !keys.pointer;
    if (keys.pointer) {
        for (unsigned index = 0; index < targets.size(); ++index) {
            const auto& target = targets[index];
            if (keys.x >= target.left && keys.x < target.left + target.width &&
                keys.y >= target.top && keys.y < target.top + target.height) {
                focus = index;
                hit = true;
            }
        }
    }
    if (focus != previous) host().sound(RWP_SOUND_HOVER);
    return hit && (keys.pressed & RWP_KEY_A) ? targets[focus].action : None;
}

void Screen::connect(uint32_t now) {
    Endpoint endpoint;
    if (use_code) {
        meet::Code wanted;
        if (!meet::parse_room_code(code, wanted)) {
            host().ask_choice(tr("Room code"), tr("A room code has 8 letters and numbers, like KART-42QX."), tr("OK"), nullptr);
            return;
        }
        session.join_by_code(wanted, now);
        return;
    } else {
        std::string typed = ip, normalized, error;
        if (port[0]) typed += std::string(":") + port;
        if (!NormalizePeer(typed, 53790, normalized, error)) {
            host().ask_choice(tr("Host address"), tr("Enter an IP address, then a port from 1 to 65535."), tr("OK"), nullptr);
            return;
        }
        unsigned number = 0;
        for (char byte : normalized) {
            if (byte == '.' || byte == ':') {
                endpoint.ip = (endpoint.ip << 8) | number;
                number = 0;
            } else number = number * 10 + byte - '0';
        }
        endpoint.port = number;
    }
    session.connect(endpoint, now);
}

void Screen::act(Action action, uint32_t now) {
    auto& roster = session.room.roster;
    switch (action) {
        case Host: case Join: case Watch:
            // open() says why in session.error when it fails.
            session.open(action == Host, action == Watch);
            focus = action == Host ? 0 : 2;
            break;
        case Code: case Address:
            use_code = action == Code;
            focus = 2;
            break;
        case EditCode: host().ask_search(code, sizeof(code), nullptr, nullptr); break;
        case EditIp: host().ask_search(ip, sizeof(ip), nullptr, nullptr); break;
        case EditPort: host().ask_search(port, sizeof(port), nullptr, nullptr); break;
        case Connect: connect(now); break;
        case Controls: roster.slack = roster.slack == 8 ? 2 : roster.slack * 2; break;
        case Allow: roster.watchers = !roster.watchers; break;
        case Fresh: roster.fresh = !roster.fresh; break;
        case Seats: {
            if (session.page == Page::Room) {
                session.next_seats(now);
                break;
            }
            auto& seats = session.identity.members[0].seats;
            seats = seats >= 3 ? 1 : seats + 1;
            break;
        }
        case Start: session.start(now); break;
        case Guide:
            guide = true;
            focus = 0;
            break;
        case Recheck:
            session.recheck();
            guide = false;
            focus = 0;
            break;
        case Forwarded:
            session.forward();
            guide = false;
            focus = 0;
            break;
        case CloseNote:
            note = nullptr;
            focus = 0;
            break;
        case CloseGuide:
            guide = false;
            focus = 0;
            break;
        case OpenRemove:
            removing = true;
            // No button yet is anyone's, so remove_card() starts on Close.
            for (auto& pick : picks) pick = {};
            break;
        case CloseRemove: close_remove(); break;
        case NearbyOne: case NearbyTwo: case NearbyThree: session.connect(session.nearby[action - NearbyOne].endpoint, now); break;
        case None: break;
        default:
            session.remove_player(picks[action - RemoveFirst], now);
            close_remove();
            break;
    }
}

bool Screen::loop() {
    bool launch = false;
    for (;;) {
        const uint32_t now = host().milliseconds();
        session.pump(now);
        if (session.error) {
            // Leave first, so the others hear it before the popup waits
            // for this player.
            const char* why = session.error;
            session.error = nullptr;
            session.leave(false);
            guide = false;
            focus = 0;
            host().ask_choice(tr("RiftPlay"), why, tr("OK"), nullptr);
        }
        if (session.notice) {
            note = session.notice;
            session.notice = nullptr;
            guide = false;
            removing = false;
        }
        if (session.page != Page::Room) {
            note = nullptr;
            removing = false;  // HOME left the room with the list open
        }
        if (session.page == Page::Ready && now - session.started >= 3000) {
            launch = true;
            break;
        }
        frame(now);
        rwp_input keys{};
        if (host().screen_frame(commands.data(), commands.size(), &keys) != 0) break;
        if (session.page == Page::Ready) continue;
        if (session.page == Page::Starting) {
            if (session.stuck(now) && (keys.pressed & (RWP_KEY_B | RWP_KEY_HOME))) {
                session.leave(false);
                guide = false;
                focus = 0;
            }
            continue;
        }
        if (note && (keys.pressed & RWP_KEY_B)) {
            note = nullptr;
            focus = 0;
        } else if (removing && (keys.pressed & RWP_KEY_B)) {
            close_remove();
        } else if (guide && (keys.pressed & RWP_KEY_B)) {
            guide = false;
            focus = 0;
        } else if (keys.pressed & (RWP_KEY_B | RWP_KEY_HOME)) {
            if (session.page == Page::Hub) break;
            session.leave(false);
            guide = false;
            focus = 0;
        } else act(input(keys), now);
    }
    session.leave(launch);
    return launch;
}

}  // namespace

struct LaunchCleanup {
    bool screen_open = false;
    Screen* screen = nullptr;
    void* screen_raw = nullptr;
    // The test build's headless room (autorun), placed in raw memory for the
    // same reason as the screen: the escape path closes its sockets.
    Session* session = nullptr;
    void* session_raw = nullptr;
};

static LaunchCleanup g_launch;

#ifdef RT_TEST_BUILD
static int autorun(rwp_netplay_request& request) {
    constexpr uint32_t timeout = 300000;  // by code, the guest's Dolphin starts after the host's room
    constexpr uint32_t announce_go = 3000;
    const bool hosting = !request.joining;
    void* const raw = host().mem1_alloc(sizeof(Session));
    if (raw == nullptr) return RWP_LAUNCH_NO_MEMORY;
    g_launch.session_raw = raw;
    Session& session = *new (raw) Session();
    g_launch.session = &session;
    const auto finish = [&](int result) {
        session.~Session();
        host().mem1_free(raw);
        g_launch = LaunchCleanup{};
        return result;
    };
    session.init(request);
    session.test_port = request.local_port;
    session.use_codes = request.code[0] != 0;
    // The command's own word is this console's name in the room.
    if (!session.open(hosting, std::strcmp(request.nickname, "watch") == 0)) {
        host().log("The room could not open: %s", session.error);
        return finish(RWP_LAUNCH_FAILED);
    }
    const uint32_t began = host().milliseconds();
    if (!hosting && session.use_codes) {
        meet::Code wanted;
        if (!meet::parse_room_code(request.code, wanted)) {
            session.leave(false);
            return finish(RWP_LAUNCH_FAILED);
        }
        session.join_by_code(wanted, began);
    } else if (!hosting) session.connect({request.host_ip, request.host_port}, began);
    unsigned members = 1;
    uint32_t changed = began;
    while (!session.error && !session.notice) {
        const uint32_t now = host().milliseconds();
        if (now - began >= timeout) break;
        session.pump(now);
        if (session.room.roster.count != members) {
            members = session.room.roster.count;
            changed = now;
            host().log("The room now has %u consoles.", members);
        }
        // Test Wiis boot at different speeds. Give later guests a chance
        // to join before pressing Start, then require a reply from each.
        if (hosting && session.page == Page::Room && members > 1 && (request.cube || now - changed >= 6000)) {
            unsigned answered = 0;
            for (const auto& channel : session.channels) {
                if (channel.endpoint.ip && channel.link.received) ++answered;
            }
            if (answered + 1 == members) session.start(now);
        }
        if (session.page == Page::Ready && now - session.started >= announce_go) {
            host().log("All %u consoles agreed on keys and confirmed the start.", members);
            request.start = 1;
            break;
        }
        request.pause_frame();
    }
    if (!request.start) {
        const char* reason = session.error ? session.error : session.notice;
        host().log("The room stopped: %s", reason ? reason : "Timed out waiting for the other player.");
    }
    session.leave(request.start);
    return finish(RWP_LAUNCH_DONE);
}
#endif

int run(rwp_netplay_request& request) {
#ifdef RT_TEST_BUILD
    if (request.pause_frame) return autorun(request);
#endif
    rwp_screen_info info{};
    if (host().screen_open(&info) != 0) return RWP_LAUNCH_FAILED;
    g_launch.screen_open = true;
    // The screen is placed in raw memory so the escape path can still
    // reach its session to close sockets, the port mapping and the file.
    void* const raw = host().mem1_alloc(sizeof(Screen));
    if (raw == nullptr) {
        host().screen_close();
        g_launch.screen_open = false;
        return RWP_LAUNCH_NO_MEMORY;
    }
    g_launch.screen_raw = raw;
    Screen* const screen = new (raw) Screen(info);
    g_launch.screen = screen;
    screen->init(request);
    request.start = screen->loop();
    screen->~Screen();
    host().screen_close();
    host().mem1_free(raw);
    g_launch = LaunchCleanup{};
    return RWP_LAUNCH_DONE;
}

}  // namespace riftwii::lobby

extern "C" {
int32_t rwp_init(const rwp_host* host) {
    if (!riftwii::plugin::start_runtime(host) || !RWP_HOST_HAS(host, milliseconds)) return 1;
    return 0;
}

static int32_t launch(const void* raw, uint32_t bytes) {
    if (!raw || bytes < sizeof(rwp_netplay_request)) return RWP_LAUNCH_FAILED;
    auto& request = *static_cast<rwp_netplay_request*>(const_cast<void*>(raw));
    if (request.size < sizeof(request)) return RWP_LAUNCH_FAILED;
    constexpr std::uint32_t kTrackSlots = 4096;
    void** const track = static_cast<void**>(riftwii::plugin::host().mem1_alloc(kTrackSlots * sizeof(void*)));
    if (track == nullptr) return RWP_LAUNCH_NO_MEMORY;
    if (__builtin_setjmp(riftwii::plugin::escape_buffer()) != 0) {
        // Back from escape(): close the screen's session and screen, then
        // give back every heap block and stream the launch still held.
        if (riftwii::lobby::g_launch.screen != nullptr) riftwii::lobby::g_launch.screen->abandon();
        if (riftwii::lobby::g_launch.session != nullptr) riftwii::lobby::g_launch.session->leave(false);
        if (riftwii::lobby::g_launch.screen_open) riftwii::plugin::host().screen_close();
        (void)riftwii::plugin::close_open_streams();
        (void)riftwii::plugin::free_tracked_blocks();
        if (riftwii::lobby::g_launch.screen_raw != nullptr)
            riftwii::plugin::host().mem1_free(riftwii::lobby::g_launch.screen_raw);
        if (riftwii::lobby::g_launch.session_raw != nullptr)
            riftwii::plugin::host().mem1_free(riftwii::lobby::g_launch.session_raw);
        riftwii::plugin::host().mem1_free(track);
        riftwii::lobby::g_launch = riftwii::lobby::LaunchCleanup{};
        const riftwii::plugin::Escape taken = riftwii::plugin::escape_taken();
        riftwii::plugin::host().log("the netplay launch stopped: %s",
                                    taken.why ? taken.why : "no reason given");
        return taken.result;
    }
    riftwii::plugin::track_blocks(track, kTrackSlots);
    riftwii::plugin::arm_escape();
    const int32_t result = riftwii::lobby::run(request);
    riftwii::plugin::disarm_escape();
    riftwii::plugin::untrack_blocks();
    riftwii::plugin::host().mem1_free(track);
    return result;
}

extern const rwp_plugin rwp_exports = {
    sizeof(rwp_plugin), RWP_API_VERSION, 1, 0, nullptr, nullptr, launch,
};
}

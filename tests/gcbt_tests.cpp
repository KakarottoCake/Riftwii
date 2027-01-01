// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Wii Remotes in a GameCube game (runtime/gc/gc_bt.c): the real driver,
// polled as PADRead polls it, against a made-up IOS, Bluetooth controller and
// Wii Remotes. The remotes send what a real one does to get connected (HCI
// events, then both L2CAP HID channels) and never send anything twice, so a
// packet the driver drops stays lost. One that answers at once stands for the
// ProMote plugin on a Wii U.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <map>
#include <vector>

extern "C" {
#include "gc_bt.h"
#include "gc_rt.h"
}
#include "riftwii/gccontrols.hpp"

namespace {

int failures = 0;

#define EXPECT_EQ(a, b)                                                                   \
    do {                                                                                  \
        const unsigned expect_a = static_cast<unsigned>(a);                               \
        const unsigned expect_b = static_cast<unsigned>(b);                               \
        if (expect_a != expect_b) {                                                       \
            std::printf("FAILED: %s == %s (%u, %u) at line %d\n", #a, #b, expect_a, expect_b, \
                        __LINE__);                                                        \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kPassMs = 16;  // one PADRead a frame
constexpr std::uint32_t kConnectPasses = 100;
// The second button byte of a remote's reports.
constexpr std::uint8_t kButtonTwo = 0x01;
constexpr std::uint8_t kButtonA = 0x08;

gc_bt g_bt;
gc_rt_context g_context;

// gc_bt.c gives IOS the low 30 bits of an address. Every buffer it names is
// inside g_bt, so the distance from g_bt's own low bits finds it again.
std::uint8_t* from_physical(std::uint32_t physical) {
    constexpr std::uint32_t mask = 0x3FFFFFFFu;
    const auto base = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&g_bt)) & mask;
    const std::uint32_t offset = (physical - base) & mask;
    if (offset >= sizeof(g_bt)) {
        std::printf("FAILED: an address outside struct gc_bt reached IOS\n");
        ++failures;
        return reinterpret_cast<std::uint8_t*>(&g_bt);
    }
    return reinterpret_cast<std::uint8_t*>(&g_bt) + offset;
}

std::uint32_t le16(const std::uint8_t* p) { return p[0] | (static_cast<std::uint32_t>(p[1]) << 8); }
std::uint8_t low(std::uint32_t v) { return static_cast<std::uint8_t>(v & 0xFFu); }
std::uint8_t high(std::uint32_t v) { return static_cast<std::uint8_t>((v >> 8) & 0xFFu); }

struct Remote;

// IOS and the Bluetooth controller: reads wait until there is something to
// put in them, writes finish at once.
struct Controller {
    struct Pipe {
        std::deque<std::uint32_t> reads;  // requests IOS holds, by address
        std::deque<Bytes> data;           // what has arrived and waits for a read
    };
    struct Arrival {
        Pipe* pipe;
        Bytes bytes;
    };

    std::uint32_t now = 0;
    Pipe events;
    Pipe acl;
    std::multimap<std::uint32_t, Arrival> coming;  // by the time it arrives
    std::deque<std::uint32_t> replies;
    std::vector<Remote*> remotes;

    static void finish_reads(Pipe& pipe, std::deque<std::uint32_t>& replies) {
        while (!pipe.reads.empty() && !pipe.data.empty()) {
            const std::uint32_t request = pipe.reads.front();
            auto* rq = reinterpret_cast<gc_bt_rq*>(from_physical(request));
            const Bytes& bytes = pipe.data.front();
            std::memcpy(from_physical(rq->vec[4]), bytes.data(), bytes.size());
            rq->ipc[1] = static_cast<std::uint32_t>(bytes.size());
            replies.push_back(request);
            pipe.reads.pop_front();
            pipe.data.pop_front();
        }
    }

    void deliver() {
        while (!coming.empty() && coming.begin()->first <= now) {
            Arrival arrival = coming.begin()->second;
            coming.erase(coming.begin());
            arrival.pipe->data.push_back(arrival.bytes);
            finish_reads(*arrival.pipe, replies);
        }
    }

    void send_later(Pipe& pipe, std::uint32_t delay, const Bytes& bytes) {
        coming.insert({now + delay, Arrival{&pipe, bytes}});
        deliver();
    }

    void event(std::uint32_t delay, std::uint8_t code, const Bytes& parameters) {
        Bytes bytes{code, static_cast<std::uint8_t>(parameters.size())};
        bytes.insert(bytes.end(), parameters.begin(), parameters.end());
        send_later(events, delay, bytes);
    }

    void acl_packet(std::uint32_t delay, std::uint32_t handle, std::uint32_t cid, const Bytes& payload) {
        const auto length = static_cast<std::uint32_t>(payload.size());
        Bytes bytes{low(handle),     static_cast<std::uint8_t>(high(handle) | 0x20u),
                    low(length + 4), high(length + 4),
                    low(length),     high(length),
                    low(cid),        high(cid)};
        bytes.insert(bytes.end(), payload.begin(), payload.end());
        send_later(acl, delay, bytes);
    }

    void command(const std::uint8_t* command);
    void outgoing_acl(const std::uint8_t* packet);
    void request(std::uint32_t physical);
};

Controller g_controller;

// A Wii Remote, alone or with a Classic Controller.
struct Remote {
    std::uint8_t address;          // the last byte of its Bluetooth address
    std::uint32_t delay;           // how long it takes to answer, in ms
    bool completes = true;         // false: its connection never finishes
    bool classic = false;          // a Classic Controller is plugged in
    std::uint8_t classic_buttons[2] = {0xFF, 0xFF};  // active low
    std::uint32_t handle = 0;
    std::uint32_t slot_cid[2] = {};  // the driver's end of control, interrupt
    bool channel_open = false;       // the control channel is configured
    std::uint8_t leds = 0;
    std::uint8_t report_mode = 0;

    static constexpr std::uint32_t kControlCid = 0x70;
    static constexpr std::uint32_t kInterruptCid = 0x71;
    static constexpr std::uint32_t kFirstPacketMs = 5;

    Bytes bdaddr() const { return Bytes{address, 2, 3, 4, 5, 6}; }

    void connect(std::uint32_t new_handle) {
        handle = new_handle;
        channel_open = false;
        leds = 0;
        report_mode = 0;
        Bytes request = bdaddr();
        request.insert(request.end(), {0x04, 0x25, 0x00, 0x01});  // class, link type
        g_controller.event(delay, 0x04, request);
    }

    void disconnect(std::uint32_t after) {
        g_controller.event(after, 0x05, {0, low(handle), high(handle), 0x13});
    }

    void signal(std::uint32_t after, const Bytes& bytes) { g_controller.acl_packet(after, handle, 0x0001, bytes); }

    void open_channel(std::uint32_t after, std::uint8_t psm, std::uint32_t cid) {
        signal(after, {0x02, psm, 4, 0, psm, 0, low(cid), high(cid)});
    }

    // The answers to Accept_Connection, all at once, then the first channel.
    void accepted() {
        g_controller.event(delay, 0x0F, {0, 1, 0x09, 0x04});  // Command_Status
        if (!completes) return;
        Bytes role{0};
        const Bytes mine = bdaddr();
        role.insert(role.end(), mine.begin(), mine.end());
        role.push_back(0);
        g_controller.event(delay, 0x12, role);  // Role_Change
        Bytes complete{0, low(handle), high(handle)};
        complete.insert(complete.end(), mine.begin(), mine.end());
        complete.insert(complete.end(), {1, 0});
        g_controller.event(delay, 0x03, complete);  // Connection_Complete
        // Its first L2CAP packet: 5 ms behind the events from one that answers
        // at once, a whole answer time behind them from a slow one.
        open_channel(delay + (delay > kFirstPacketMs ? delay : kFirstPacketMs), 0x11, kControlCid);
    }

    void on_signal(const std::uint8_t* s) {
        const std::uint8_t code = s[0];
        const std::uint8_t ident = s[1];
        const std::uint8_t* data = s + 4;
        if (code == 0x03) {  // Connection Response: their end of the channel
            const std::uint32_t ours = le16(data + 2);
            slot_cid[ours == kInterruptCid ? 1 : 0] = le16(data);
        } else if (code == 0x04) {  // Configuration Request: accept, then ask ours
            const std::uint32_t ours = le16(data);
            const std::uint32_t theirs = slot_cid[ours == kInterruptCid ? 1 : 0];
            signal(delay, {0x05, ident, 6, 0, low(theirs), high(theirs), 0, 0, 0, 0});
            signal(delay, {0x04, 1, 4, 0, low(theirs), high(theirs), 0, 0});
        } else if (code == 0x05 && !channel_open) {  // control is up: now interrupt
            channel_open = true;
            open_channel(delay, 0x13, kInterruptCid);
        }
    }

    void input(std::uint32_t after, const Bytes& report) {
        g_controller.acl_packet(after, handle, slot_cid[1], report);
    }

    void on_output(const std::uint8_t* report) {
        if (report[1] == 0x11) leds = static_cast<std::uint8_t>(report[2] >> 4);
        if (report[1] == 0x12) report_mode = report[3];
        if (report[1] == 0x15) {  // status request; 0x02: an extension is plugged in
            const std::uint8_t flags = classic ? 0x02 : 0x00;
            input(delay, {0xA1, 0x20, 0, 0, flags, 0, 0, 0x80});
        }
        if (report[1] == 0x16) answer_register_write(report);
        if (report[1] == 0x17) answer_register_read(report);
    }

    // The extension's unencrypted start: 0xA400F0, then 0xA400FB.
    void answer_register_write(const std::uint8_t* report) {
        const std::uint8_t reg = report[5];
        const bool known = classic && (reg == 0xF0 || reg == 0xFB);
        EXPECT_EQ(known, true);
        input(delay, {0xA1, 0x22, 0, 0, 0x16, 0});  // acknowledged, no error
    }

    // Its ID, six bytes at 0xA400FA; a Classic Controller's ends 01 01.
    void answer_register_read(const std::uint8_t* report) {
        EXPECT_EQ(report[5], 0xFA);
        input(delay, {0xA1, 0x21, 0, 0, 0x50, 0x00, 0xFA, 0x00, 0x00, 0xA4, 0x20, 0x01, 0x01});
    }

    // A data report with `buttons` as the second button byte.
    void press(std::uint32_t after, std::uint8_t buttons) {
        Bytes report{0xA1, report_mode, 0, buttons};
        if (report_mode == 0x31 || report_mode == 0x35)
            report.insert(report.end(), {0x80, 0x80, 0x9A});  // lying still
        if (report_mode == 0x32 || report_mode == 0x35) {
            // Both sticks centred, triggers up, then the two button bytes.
            Bytes extension{0xA0, 0x20, 0x10, 0x00, classic_buttons[0], classic_buttons[1]};
            extension.resize(report_mode == 0x32 ? 8 : 16, 0);
            report.insert(report.end(), extension.begin(), extension.end());
        }
        input(after, report);
    }

    void press_classic(std::uint32_t after, std::uint8_t byte4, std::uint8_t byte5) {
        classic_buttons[0] = byte4;
        classic_buttons[1] = byte5;
        press(after, 0);
    }
};

void Controller::command(const std::uint8_t* command) {
    const std::uint32_t opcode = le16(command);
    const std::uint8_t* parameters = command + 3;
    if (opcode == 0x0409u) {  // Accept_Connection
        for (Remote* remote : remotes)
            if (parameters[0] == remote->address) remote->accepted();
    } else if (opcode == 0x0411u) {  // Authentication_Requested
        event(1, 0x0F, {0, 1, command[0], command[1]});
        event(1, 0x06, {0, parameters[0], parameters[1]});
    } else {
        event(1, 0x0E, {1, command[0], command[1], 0});  // Command_Complete
    }
}

void Controller::outgoing_acl(const std::uint8_t* packet) {
    const std::uint32_t handle = le16(packet) & 0x0FFFu;
    const std::uint32_t cid = le16(packet + 6);
    for (Remote* remote : remotes) {
        if (remote->handle != handle) continue;
        if (cid == 0x0001u) remote->on_signal(packet + 8);
        else remote->on_output(packet + 8);
    }
}

void Controller::request(std::uint32_t physical) {
    auto* rq = reinterpret_cast<gc_bt_rq*>(from_physical(physical));
    if (rq->ipc[0] == 1u) {  // open
        rq->ipc[1] = 3;
        replies.push_back(physical);
        return;
    }
    if (rq->ipc[3] == 0u) {  // a control message: an HCI command
        command(from_physical(rq->vec[12]));
        rq->ipc[1] = rq->vec[13];
        replies.push_back(physical);
        return;
    }
    const std::uint8_t endpoint = *from_physical(rq->vec[0]);
    if (endpoint == 0x81u) {
        events.reads.push_back(physical);
        finish_reads(events, replies);
    } else if (endpoint == 0x82u) {
        acl.reads.push_back(physical);
        finish_reads(acl, replies);
    } else {
        outgoing_acl(from_physical(rq->vec[4]));
        rq->ipc[1] = rq->vec[5];
        replies.push_back(physical);
    }
}

}  // namespace

// What gc_bt.c uses from the rest of the blob (gc_rt.h).
extern "C" {
std::int32_t gc_ipc_send(std::uint32_t physical, struct gc_rt_context*) {
    g_controller.request(physical);
    return 0;
}
std::uint32_t gc_ipc_take(void) {
    if (g_controller.replies.empty()) return 0;
    const std::uint32_t reply = g_controller.replies.front();
    g_controller.replies.pop_front();
    return reply;
}
void gc_ipc_route(struct gc_rt_context*, std::uint32_t reply) { gc_bt_on_reply(&g_bt, reply); }
void gc_flush(std::uint32_t, std::uint32_t) {}
void gc_invalidate(std::uint32_t, std::uint32_t) {}
void gc_guard(struct gc_rt_context*) {}
std::uint32_t gc_irq_off(void) { return 0; }
void gc_irq_restore(std::uint32_t) {}
}

namespace {

std::uint8_t g_status[4 * 12];

// One PADRead: the driver's poll, then its ports over a game that reads no
// GameCube controller anywhere.
void pass() {
    g_controller.now += kPassMs;
    g_controller.deliver();
    gc_bt_poll(&g_context, &g_bt);
    std::memset(g_status, 0, sizeof(g_status));
    for (int port = 0; port < 4; ++port) g_status[12 * port + 10] = 0xFF;
    gc_bt_fill(&g_bt, g_status, 0, 0);
}

void run(std::uint32_t passes) {
    while (passes--) pass();
}

std::uint32_t buttons(int port) {
    return (static_cast<std::uint32_t>(g_status[12 * port]) << 8) | g_status[12 * port + 1];
}

// What the built-in map presses for one of a sideways remote's buttons.
std::uint32_t mapped(std::uint32_t input) {
    return gc_map_targets(&g_bt.map, GC_MAP_REMOTE, 1u << input) & GC_PAD_BUTTONS;
}

// A fresh driver and controller, started up with page scan on.
void start(std::initializer_list<Remote*> remotes) {
    std::memset(&g_bt, 0, sizeof(g_bt));
    g_context = gc_rt_context{};
    g_controller = Controller{};
    g_controller.remotes = remotes;
    riftwii::gc_controls_default(g_bt.map);
    run(10);
    EXPECT_EQ(g_bt.stage, GC_BT_STAGE_READY);
}

// The remote is connected on `port` with its LED, and its A reaches the game.
void expect_plays(Remote& remote, int port) {
    EXPECT_EQ(g_bt.remotes[port].used, 1);
    EXPECT_EQ(g_bt.remotes[port].ready, 1);
    EXPECT_EQ(remote.leds, 1u << port);
    EXPECT_EQ(remote.report_mode == 0x30 || remote.report_mode == 0x31, true);
    if (remote.report_mode == 0) return;  // never connected: nothing to press
    remote.press(1, kButtonA);
    run(2);
    EXPECT_EQ(mapped(GC_IN_A) != 0, true);
    EXPECT_EQ(buttons(port), mapped(GC_IN_A));
    remote.press(1, 0);
    run(2);
    EXPECT_EQ(buttons(port), 0);
}

void test_instant_remote() {
    Remote remote{0x11, 0};
    start({&remote});
    remote.connect(0x100);
    run(kConnectPasses);
    expect_plays(remote, 0);
}

void test_slow_remote_reconnects() {
    Remote remote{0x22, 40};
    start({&remote});
    remote.connect(0x100);
    run(kConnectPasses);
    expect_plays(remote, 0);
    remote.disconnect(remote.delay);
    run(10);
    EXPECT_EQ(g_bt.remotes[0].used, 0);
    remote.connect(0x101);
    run(kConnectPasses);
    expect_plays(remote, 0);
}

void test_instant_remote_beside_a_playing_one() {
    Remote playing{0x22, 40};
    Remote instant{0x11, 0};
    start({&playing, &instant});
    playing.connect(0x100);
    run(kConnectPasses);
    expect_plays(playing, 0);

    instant.connect(0x101);
    pass();  // the request is accepted; the instant remote answers at once
    EXPECT_EQ(g_bt.connecting, 1);
    // Two reports of the playing remote arrive behind the newcomer's first
    // packet, and wait with it for the Connection_Complete event.
    playing.press(7, kButtonA);
    playing.press(9, kButtonTwo);
    pass();
    EXPECT_EQ(buttons(0), 0);
    pass();
    EXPECT_EQ(mapped(GC_IN_2) != mapped(GC_IN_A), true);
    EXPECT_EQ(buttons(0), mapped(GC_IN_2));  // the later report is the one that stays

    run(kConnectPasses);
    expect_plays(instant, 1);
    playing.press(1, 0);
    run(2);
    expect_plays(playing, 0);
}

// The first packet of a connection (an L2CAP Connection Request), for a handle
// no remote has.
void send_unknown_signalling() {
    g_controller.acl_packet(1, 0x0099, 0x0001, {0x02, 1, 4, 0, 0x11, 0, 0x40, 0});
}

// The poll at which an already queued A press reaches `port` (0: never).
std::uint32_t polls_until_a(int port) {
    for (std::uint32_t poll = 1; poll <= 5 * GC_BT_ACL_HOLD_PASSES; ++poll) {
        pass();
        if (buttons(port) == mapped(GC_IN_A)) return poll;
    }
    return 0;
}

// Queues an unknown signalling packet with a press behind it, and lets go
// again afterwards.
std::uint32_t polls_until_press_behind_stray(Remote& playing) {
    send_unknown_signalling();
    playing.press(2, kButtonA);
    const std::uint32_t seen = polls_until_a(0);
    playing.press(1, 0);
    run(2);
    EXPECT_EQ(buttons(0), 0);
    return seen;
}

void test_connection_that_never_completes() {
    Remote playing{0x22, 40};
    Remote stuck{0x33, 0};
    stuck.completes = false;
    start({&playing, &stuck});
    playing.connect(0x100);
    run(kConnectPasses);
    expect_plays(playing, 0);
    stuck.connect(0x101);
    run(10);
    EXPECT_EQ(g_bt.connecting, 1);

    EXPECT_EQ(polls_until_press_behind_stray(playing), GC_BT_ACL_HOLD_PASSES + 1);
    // The wait is used up: the next one is dropped at once.
    EXPECT_EQ(polls_until_press_behind_stray(playing), 1);
    // A new Connection_Request gives holding another go.
    stuck.connect(0x102);
    run(10);
    EXPECT_EQ(polls_until_press_behind_stray(playing), GC_BT_ACL_HOLD_PASSES + 1);
}

void test_stray_packet_with_nothing_connecting() {
    Remote playing{0x22, 40};
    start({&playing});
    playing.connect(0x100);
    run(kConnectPasses);
    expect_plays(playing, 0);
    EXPECT_EQ(g_bt.connecting, 0);
    EXPECT_EQ(polls_until_press_behind_stray(playing), 1);
}

// Reports still queued from a remote that has just left are not held, even
// while another connection is under way.
void test_leftover_reports_of_a_remote_that_left() {
    Remote leaving{0x22, 40};
    Remote playing{0x44, 40};
    Remote pending{0x33, 0};
    pending.completes = false;
    start({&leaving, &playing, &pending});
    leaving.connect(0x100);
    run(kConnectPasses);
    playing.connect(0x101);
    run(kConnectPasses);
    expect_plays(leaving, 0);
    expect_plays(playing, 1);
    pending.connect(0x102);
    run(10);
    EXPECT_EQ(g_bt.connecting, 1);

    leaving.disconnect(1);
    for (int report = 0; report < 4; ++report) leaving.press(2, 0);
    playing.press(3, kButtonA);
    EXPECT_EQ(polls_until_a(1), 1);
    EXPECT_EQ(g_bt.remotes[0].used, 0);
}

void test_two_instant_remotes_at_once() {
    Remote first{0x11, 0};
    Remote second{0x12, 0};
    start({&first, &second});
    first.connect(0x100);
    second.connect(0x101);
    run(kConnectPasses);
    // The driver takes events in the order of its two reads, so either may
    // get the first port.
    const int first_port = first.leds == 1 ? 0 : 1;
    expect_plays(first, first_port);
    expect_plays(second, 1 - first_port);
}

void test_instant_remote_with_a_classic_controller() {
    Remote remote{0x11, 0};
    remote.classic = true;
    start({&remote});
    remote.connect(0x100);
    run(kConnectPasses);
    EXPECT_EQ(g_bt.remotes[0].ready, 1);
    EXPECT_EQ(g_bt.remotes[0].ext_kind, GC_BT_EXT_CLASSIC);
    const bool extension_mode = remote.report_mode == 0x32 || remote.report_mode == 0x35;
    EXPECT_EQ(extension_mode, true);
    if (!extension_mode) return;

    // Before its first report, the sticks are centred and the triggers up.
    for (int axis = 2; axis < 8; ++axis) EXPECT_EQ(g_status[axis], 0);

    const std::uint32_t a_button =
        gc_map_targets(&g_bt.map, GC_MAP_CLASSIC, 1u << GC_IN_A) & GC_PAD_BUTTONS;
    EXPECT_EQ(a_button != 0, true);
    remote.press_classic(1, 0xFF, 0xEF);  // a
    run(2);
    EXPECT_EQ(buttons(0), a_button);
    EXPECT_EQ(gc_bt_home_held(&g_bt), 0);
    remote.press_classic(1, 0xF7, 0xFF);  // HOME
    run(2);
    EXPECT_EQ(gc_bt_home_held(&g_bt), 1);
}

}  // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"instant remote", test_instant_remote},
        {"slow remote reconnects", test_slow_remote_reconnects},
        {"instant remote beside a playing one", test_instant_remote_beside_a_playing_one},
        {"connection that never completes", test_connection_that_never_completes},
        {"stray packet with nothing connecting", test_stray_packet_with_nothing_connecting},
        {"leftover reports of a remote that left", test_leftover_reports_of_a_remote_that_left},
        {"two instant remotes at once", test_two_instant_remotes_at_once},
        {"instant remote with a Classic Controller", test_instant_remote_with_a_classic_controller},
    };
    for (const Test& test : tests) {
        const int before = failures;
        test.run();
        std::printf("%s: %s\n", test.name, failures == before ? "ok" : "FAILED");
    }
    if (failures != 0) return 1;
    std::printf("gcbt tests passed\n");
    return 0;
}

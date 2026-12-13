// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The WUP-028 driver (runtime/rtgcad.c) against a fake /dev/usb/hid that
// follows the documented behaviour of both versions: v4 (wiibrew
// "/dev/usb/hid (v4)", Dolphin's USB_HIDv4) and v5 (wiibrew "/dev/usb/hid
// (v5)" and "/dev/usb/ven", Dolphin's USB_HIDv5): exact buffer sizes,
// the first device list at once and later ones only on a change, the v5
// lock until AttachFinish, ownership through Attach, SuspendResume
// refusing a state it is already in, GetDeviceInfo before transfers,
// the interrupt direction word, transfers cancelled with -7022 when the
// adapter is unplugged. Reports and rumble are the adapter's (Dolphin's
// GCAdapter.cpp).
#include "rtgcad.h"
#include "riftwii/padcal.hpp"
#include "riftwii/mempatch.hpp"
#include "riftwii/symsearch.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) do { if (cond) { std::cerr << "FAILED: false expected for " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { const auto va_ = (a); const auto vb_ = (b); if (va_ != vb_) { std::cerr << "FAILED: " #a " == " #b " (" << va_ << " != " << vb_ << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

namespace {

constexpr std::int32_t kEinval = -4;
constexpr std::int32_t kEnoent = -6;
constexpr std::int32_t kCancelled = -7022;

struct Request {
    std::uint32_t tag = 0;
    std::uint32_t cmd = 0;
    bool ioctlv = false;
    std::vector<std::uint8_t> in;     // ioctl input or ioctlv first vector (copied)
    std::uint8_t* out = nullptr;      // ioctl output
    std::uint32_t out_len = 0;
    std::uint8_t* data = nullptr;     // ioctlv second vector
    std::uint32_t data_len = 0;
    bool data_in = false;
};

std::uint32_t be32(const std::uint8_t* p) { return gcad_get32(p); }

// One report: 0x21, then 9 bytes per port.
std::vector<std::uint8_t> Report(std::uint8_t status0, std::uint8_t b1, std::uint8_t b2, std::uint8_t sx,
                                 std::uint8_t sy, std::uint8_t l = 30, std::uint8_t r = 30) {
    std::vector<std::uint8_t> rep(37, 0);
    rep[0] = 0x21;
    for (int p = 0; p < 4; ++p) rep[1 + p * 9] = 0x04;  // powered, nothing plugged
    rep[1] = status0;
    rep[2] = b1;
    rep[3] = b2;
    rep[4] = sx;
    rep[5] = sy;
    rep[6] = 128;
    rep[7] = 128;
    rep[8] = l;
    rep[9] = r;
    return rep;
}

// The fake IOS. Requests are queued; the test decides when IOS answers.
struct FakeHid {
    std::uint32_t version = 5;
    bool adapter = true;
    std::uint32_t dev_id = 0x00010042;  // v5: interface byte 0, index 1, number 0x42
    std::uint32_t other_adapter = 0;    // a second adapter's id, listed before the first (0: none)
    bool first_list_done = false;
    bool list_changed = false;          // a change happened while nobody listened
    bool locked = false;                // v5: locked to our handle until AttachFinish
    bool owned_by_other = false;        // v5: another handle attached it
    bool ours = false;
    int attach_calls = 0;                // v5 Attach/Release requests seen
    int control_answer = 0;              // v5 SET_PROTOCOL: 0 ok, <0 refused (Mayflash), 1 no answer
    bool resumed = false;
    bool info_read = false;
    std::deque<Request> queue;          // answered at once when possible
    std::vector<Request> waiting_list;  // device list hooks
    std::vector<Request> waiting_in;    // polls waiting for a report
    std::vector<std::vector<std::uint8_t>> sent_out;  // OUT transfers' bytes
    std::vector<std::uint32_t> control_setup;          // bmRequestType << 8 | bRequest
    std::vector<std::pair<std::uint32_t, std::int32_t>> replies;  // tag, result
    std::map<std::uint32_t, std::uint8_t*> addresses;  // v4 virtual pointers
    std::uint32_t next_address = 0x90001000;
    int in_flight_transfers = 0;
    int max_in_flight = 0;
};

FakeHid* g_hid = nullptr;

void FillList(Request& r) {
    FakeHid& h = *g_hid;
    std::memset(r.out, 0, r.out_len);
    if (h.version == 4) {
        std::uint32_t at = 0;
        // A keyboard first, then the adapter (0x44 bytes, as wiibrew shows).
        gcad_put32(r.out + at, 0x44);
        gcad_put32(r.out + at + 4, 3);
        gcad_put32(r.out + at + 8, 0x12010110);
        gcad_put32(r.out + at + 16, 0x046D0001);
        at += 0x44;
        if (h.other_adapter != 0) {
            gcad_put32(r.out + at, 0x44);
            gcad_put32(r.out + at + 4, h.other_adapter);
            gcad_put32(r.out + at + 8, 0x12010200);
            gcad_put32(r.out + at + 16, GCAD_VID_PID);
            at += 0x44;
        }
        if (h.adapter) {
            gcad_put32(r.out + at, 0x44);
            gcad_put32(r.out + at + 4, h.dev_id);
            gcad_put32(r.out + at + 8, 0x12010200);
            gcad_put32(r.out + at + 16, GCAD_VID_PID);
            at += 0x44;
        }
        gcad_put32(r.out + at, 0xFFFFFFFFu);
        h.replies.push_back({r.tag, 0});
    } else {
        std::uint32_t n = 0;
        gcad_put32(r.out, 0x00000105);
        gcad_put32(r.out + 4, 0x046D0001);
        ++n;
        if (h.other_adapter != 0) {
            gcad_put32(r.out + n * 12, h.other_adapter);
            gcad_put32(r.out + n * 12 + 4, GCAD_VID_PID);
            ++n;
        }
        if (h.adapter) {
            gcad_put32(r.out + n * 12, h.dev_id);
            gcad_put32(r.out + n * 12 + 4, GCAD_VID_PID);
            ++n;
        }
        h.locked = true;
        h.replies.push_back({r.tag, static_cast<std::int32_t>(n)});
    }
}

std::int32_t Handle(Request& r) {
    FakeHid& h = *g_hid;
    if (h.version == 4) {
        switch (r.cmd) {
        case GCAD_V4_GET_DEVICE_CHANGE:
            if (r.out_len != 0x600 || r.out == nullptr) return kEinval;
            if (!h.first_list_done || h.list_changed) {
                h.first_list_done = true;
                h.list_changed = false;
                FillList(r);
            } else {
                // r is the caller's own copy and isn't used after this: move
                // it (copying an empty vector here trips GCC 13's -Warray-bounds at -O2).
                h.waiting_list.push_back(std::move(r));
            }
            return 0;
        case GCAD_V4_CONTROL:
        case GCAD_V4_INTERRUPT_IN:
        case GCAD_V4_INTERRUPT_OUT: {
            if (r.in.size() != 32) return kEinval;
            if (!h.adapter || be32(r.in.data() + 16) != h.dev_id) {
                h.replies.push_back({r.tag, kEnoent});
                return 0;
            }
            if (r.cmd == GCAD_V4_CONTROL) {
                h.control_setup.push_back((r.in[20] << 8) | r.in[21]);
                h.replies.push_back({r.tag, 0});
                return 0;
            }
            const std::uint32_t endpoint = be32(r.in.data() + 20);
            const std::uint32_t len = be32(r.in.data() + 24);
            std::uint8_t* data = h.addresses[be32(r.in.data() + 28)];
            if (data == nullptr) return kEinval;
            if (r.cmd == GCAD_V4_INTERRUPT_OUT) {
                if (endpoint != 0x02) return kEinval;
                h.sent_out.emplace_back(data, data + len);
                h.replies.push_back({r.tag, static_cast<std::int32_t>(len)});
            } else {
                if (endpoint != 0x81 || len != 37) return kEinval;
                r.data = data;
                r.data_len = len;
                h.waiting_in.push_back(r);
            }
            return 0;
        }
        case GCAD_V4_SHUTDOWN:
            for (Request& w : h.waiting_list) h.replies.push_back({w.tag, -1});
            h.waiting_list.clear();
            h.replies.push_back({r.tag, 0});
            return 0;
        case GCAD_V4_CANCEL_INTERRUPT:
            if (r.in.size() != 8) return kEinval;
            if (r.in[4] == 0x81) {
                for (Request& w : h.waiting_in) h.replies.push_back({w.tag, kCancelled});
                h.waiting_in.clear();
            }
            h.replies.push_back({r.tag, 0});
            return 0;
        default:
            return kEinval;
        }
    }
    switch (r.cmd) {
    case GCAD_V5_GET_DEVICE_CHANGE:
        if (r.out_len != 0x180 || !r.in.empty()) return kEinval;
        if (!h.waiting_list.empty()) return kEinval;
        if (!h.first_list_done || h.list_changed) {
            h.first_list_done = true;
            h.list_changed = false;
            FillList(r);
        } else {
            h.waiting_list.push_back(std::move(r));  // as for v4 above
        }
        return 0;
    case GCAD_V5_ATTACH_FINISH:
        if (!h.locked) {
            h.replies.push_back({r.tag, kEinval});
            return 0;
        }
        h.locked = false;
        h.replies.push_back({r.tag, 0});
        return 0;
    case GCAD_V5_SHUTDOWN:
        for (Request& w : h.waiting_list) h.replies.push_back({w.tag, 0});
        h.waiting_list.clear();
        h.replies.push_back({r.tag, 0});
        return 0;
    case GCAD_V5_ATTACH:
    case GCAD_V5_RELEASE:
    case GCAD_V5_SUSPEND_RESUME:
    case GCAD_V5_GET_DEVICE_INFO:
    case GCAD_V5_CANCEL_ENDPOINT: {
        if (r.in.size() != 0x20) return kEinval;
        if (!h.adapter || be32(r.in.data()) != h.dev_id) {
            h.replies.push_back({r.tag, kEinval});
            return 0;
        }
        std::int32_t result = 0;
        if (r.cmd == GCAD_V5_ATTACH || r.cmd == GCAD_V5_RELEASE) {
            h.attach_calls += 1;  // IOS 58 needs neither; the driver sends none
        } else if (r.cmd == GCAD_V5_SUSPEND_RESUME) {
            const bool want = r.in[11] != 0;
            if (want == h.resumed) result = kEinval;
            else h.resumed = want;
        } else if (r.cmd == GCAD_V5_GET_DEVICE_INFO) {
            // Another handle owns it: refused until it lets go.
            if (r.out_len != 0x60 || r.in[8] != 0 || h.owned_by_other || !h.resumed) {
                result = kEinval;
            } else {
                std::memset(r.out, 0, 0x60);
                gcad_put32(r.out, h.dev_id);
                r.out[80 + 2] = 0x81;
                r.out[88 + 2] = 0x02;
                h.info_read = true;
                h.ours = true;
            }
        } else {
            const std::uint8_t which = r.in[8];
            if (which == 1) {
                for (Request& w : h.waiting_in) {
                    h.replies.push_back({w.tag, kCancelled});
                    --h.in_flight_transfers;
                }
                h.waiting_in.clear();
            }
        }
        h.replies.push_back({r.tag, result});
        return 0;
    }
    case GCAD_V5_CONTROL:
    case GCAD_V5_INTERRUPT: {
        if (!r.ioctlv || r.in.size() != 0x40) return kEinval;
        if (!h.adapter || be32(r.in.data()) != h.dev_id || !h.ours || !h.info_read) {
            h.replies.push_back({r.tag, kEinval});
            return 0;
        }
        if (h.in_flight_transfers >= 32) return -5;
        if (r.cmd == GCAD_V5_CONTROL) {
            if (!r.data_in) return kEinval;
            h.control_setup.push_back((r.in[8] << 8) | r.in[9]);
            if (h.control_answer != 1) h.replies.push_back({r.tag, h.control_answer});
            return 0;
        }
        const bool out = be32(r.in.data() + 8) != 0;
        if (out != r.data_in) return kEinval;  // OUT is 2 in / 0 io, IN 1 in / 1 io
        if (out) {
            h.sent_out.emplace_back(r.data, r.data + r.data_len);
            h.replies.push_back({r.tag, static_cast<std::int32_t>(r.data_len)});
        } else {
            h.waiting_in.push_back(r);
            ++h.in_flight_transfers;
            if (h.in_flight_transfers > h.max_in_flight) h.max_in_flight = h.in_flight_transfers;
        }
        return 0;
    }
    default:
        return kEinval;
    }
}

struct Driver {
    gcad* g = nullptr;
    std::uint32_t now = 1000;
    std::vector<std::string> events;
};
Driver* g_driver = nullptr;

// IOS answers: every queued reply goes back to the driver, which may
// submit more; until nothing is left.
void Pump() {
    for (int guard = 0; guard < 1000 && !g_hid->replies.empty(); ++guard) {
        const auto reply = g_hid->replies.front();
        g_hid->replies.erase(g_hid->replies.begin());
        gcad_on_reply(g_driver->g, reply.first, reply.second, g_driver->now);
    }
}

// The adapter sends a report: the oldest waiting poll gets it.
bool Deliver(const std::vector<std::uint8_t>& report) {
    FakeHid& h = *g_hid;
    if (h.waiting_in.empty()) return false;
    Request r = h.waiting_in.front();
    h.waiting_in.erase(h.waiting_in.begin());
    if (h.version == 5) --h.in_flight_transfers;
    std::memcpy(r.data, report.data(), report.size());
    h.replies.push_back({r.tag, static_cast<std::int32_t>(report.size())});
    Pump();
    return true;
}

// A pad appearing: the readings at rest its origin waits for
// (GCAD_ORIGIN_STEADY_READS in a row, 8 ms apart).
bool DeliverSettled(const std::vector<std::uint8_t>& report) {
    for (int k = 0; k < GCAD_ORIGIN_STEADY_READS; ++k) {
        if (k != 0) g_driver->now += 8;
        if (!Deliver(report)) return false;
    }
    return true;
}

void Unplug() {
    FakeHid& h = *g_hid;
    h.adapter = false;
    h.ours = false;
    h.resumed = false;
    h.info_read = false;
    for (Request& w : h.waiting_in) h.replies.push_back({w.tag, kCancelled});
    if (h.version == 5) h.in_flight_transfers = 0;
    h.waiting_in.clear();
    if (!h.waiting_list.empty()) {
        Request w = h.waiting_list.front();
        h.waiting_list.clear();
        FillList(w);
    } else {
        h.list_changed = true;
    }
    Pump();
}

// The device list changes without the adapter in use going anywhere.
void Relist() {
    FakeHid& h = *g_hid;
    if (!h.waiting_list.empty()) {
        Request w = h.waiting_list.front();
        h.waiting_list.clear();
        FillList(w);
    } else {
        h.list_changed = true;
    }
    Pump();
    if (h.version == 5 && g_driver != nullptr) {
        g_driver->now += GCAD_SETTLE_MS;
        gcad_tick(g_driver->g, g_driver->now);
        Pump();
    }
}

void Plug(std::uint32_t new_id) {
    FakeHid& h = *g_hid;
    h.adapter = true;
    h.dev_id = new_id;
    if (!h.waiting_list.empty()) {
        Request w = h.waiting_list.front();
        h.waiting_list.clear();
        FillList(w);
    } else {
        h.list_changed = true;
    }
    Pump();
    // v5: the driver sets a newly listed adapter up after a short wait.
    if (h.version == 5 && g_driver != nullptr) {
        g_driver->now += GCAD_SETTLE_MS;
        gcad_tick(g_driver->g, g_driver->now);
        Pump();
    }
}

gcad* NewState() {
    // 32-byte aligned, as MEM2 buffers must be.
    static std::vector<std::uint8_t> storage;
    storage.assign(sizeof(gcad) + 64, 0);
    std::uintptr_t p = reinterpret_cast<std::uintptr_t>(storage.data());
    p = (p + 31) & ~std::uintptr_t(31);
    return reinterpret_cast<gcad*>(p);
}

void Start(FakeHid& hid, Driver& driver, std::uint32_t version) {
    hid.version = version;
    g_hid = &hid;
    g_driver = &driver;
    driver.g = NewState();
    gcad_init(driver.g, &driver, 7, version, 1);
    gcad_tick(driver.g, driver.now);
    Pump();
    if (version == 5) {
        driver.now += GCAD_SETTLE_MS;
        gcad_tick(driver.g, driver.now);
        Pump();
    }
}

}  // namespace

extern "C" {
std::int32_t gcad_env_ioctl(gcad* g, std::uint32_t tag, std::uint32_t cmd, void* in, std::uint32_t in_len, void* out,
                            std::uint32_t out_len) {
    (void)g;
    Request r;
    r.tag = tag;
    r.cmd = cmd;
    if (in != nullptr) r.in.assign(static_cast<std::uint8_t*>(in), static_cast<std::uint8_t*>(in) + in_len);
    r.out = static_cast<std::uint8_t*>(out);
    r.out_len = out_len;
    return Handle(r);
}

std::int32_t gcad_env_ioctlv(gcad* g, std::uint32_t tag, std::uint32_t cmd, void* msg, std::uint32_t msg_len,
                             void* data, std::uint32_t data_len, int data_in) {
    (void)g;
    Request r;
    r.tag = tag;
    r.cmd = cmd;
    r.ioctlv = true;
    r.in.assign(static_cast<std::uint8_t*>(msg), static_cast<std::uint8_t*>(msg) + msg_len);
    r.data = static_cast<std::uint8_t*>(data);
    r.data_len = data_len;
    r.data_in = data_in != 0;
    return Handle(r);
}

std::uint32_t gcad_env_address(gcad* g, void* p) {
    (void)g;
    for (const auto& a : g_hid->addresses) {
        if (a.second == p) return a.first;
    }
    const std::uint32_t address = g_hid->next_address;
    g_hid->next_address += 0x40;
    g_hid->addresses[address] = static_cast<std::uint8_t*>(p);
    return address;
}

void gcad_env_flush(gcad*, void*, std::uint32_t) {}
void gcad_env_invalidate(gcad*, void*, std::uint32_t) {}

void gcad_env_event(gcad* g, std::uint32_t code, std::uint32_t a, std::int32_t b) {
    (void)g;
    g_driver->events.push_back(std::to_string(code) + ":" + std::to_string(a) + ":" + std::to_string(b));
}
}

static void TestHelpers() {
    std::uint8_t raw[9] = {0x14, 0x01 | 0x80, 0x01 | 0x02 | 0x04 | 0x08, 200, 60, 128, 128, 255, 20};
    const std::uint8_t origin[6] = {130, 126, 128, 128, 30, 30};
    gcad_pad pad{};
    EXPECT_TRUE(gcad_decode(raw, origin, &pad));
    EXPECT_EQ(pad.buttons, GCAD_PAD_A | GCAD_PAD_UP | GCAD_PAD_START | GCAD_PAD_Z | GCAD_PAD_R | GCAD_PAD_L);
    EXPECT_EQ(static_cast<int>(pad.stick_x), 70);
    EXPECT_EQ(static_cast<int>(pad.stick_y), -66);
    EXPECT_EQ(static_cast<int>(pad.trigger_l), 225);
    EXPECT_EQ(static_cast<int>(pad.trigger_r), 0);  // below the origin reads 0
    EXPECT_EQ(static_cast<int>(pad.wireless), 0);
    raw[0] = 0x24;  // a WaveBird
    EXPECT_TRUE(gcad_decode(raw, origin, &pad));
    EXPECT_EQ(static_cast<int>(pad.wireless), 1);
    raw[0] = 0x04;  // powered, nothing plugged
    EXPECT_FALSE(gcad_decode(raw, origin, &pad));
    // Far from the origin, the value clamps instead of wrapping.
    std::uint8_t far[9] = {0x10, 0, 0, 0, 255, 128, 128, 0, 0};
    const std::uint8_t off[6] = {200, 10, 128, 128, 0, 0};
    EXPECT_TRUE(gcad_decode(far, off, &pad));
    EXPECT_EQ(static_cast<int>(pad.stick_x), -128);
    EXPECT_EQ(static_cast<int>(pad.stick_y), 127);

    std::vector<std::uint8_t> v4(0x600, 0);
    gcad_put32(v4.data(), 0x44);
    gcad_put32(v4.data() + 4, 0);
    gcad_put32(v4.data() + 16, 0x1BAD3330);
    gcad_put32(v4.data() + 0x44, 0x48);
    gcad_put32(v4.data() + 0x48, 5);
    gcad_put32(v4.data() + 0x54, GCAD_VID_PID);
    gcad_put32(v4.data() + 0x8C, 0xFFFFFFFF);
    EXPECT_EQ(gcad_find_v4(v4.data(), 0x600), 5);
    gcad_put32(v4.data() + 0x44, 0xFFFFFFFF);
    EXPECT_EQ(gcad_find_v4(v4.data(), 0x600), -1);
    gcad_put32(v4.data(), 3);  // a broken size ends the walk
    EXPECT_EQ(gcad_find_v4(v4.data(), 0x600), -1);

    std::vector<std::uint8_t> v5(0x180, 0);
    gcad_put32(v5.data() + 12, 0x00020007);
    gcad_put32(v5.data() + 16, GCAD_VID_PID);
    EXPECT_EQ(gcad_find_v5(v5.data(), 2), 0x00020007);
    EXPECT_EQ(gcad_find_v5(v5.data(), 1), -1);
}

// What keeps the screen lit: a button, or a stick or trigger moved
// GCAD_ACTIVE_STEP or more since the last read; a resting stick's wobble
// does not.
static void TestPadMoved() {
    gcad_pad before{};
    before.stick_x = 3;
    before.stick_y = -2;
    before.trigger_l = 12;
    gcad_pad now = before;
    EXPECT_FALSE(gcad_pad_moved(&before, &now));
    now.buttons = GCAD_PAD_A;
    EXPECT_TRUE(gcad_pad_moved(&before, &now));
    now = before;
    now.stick_x = static_cast<std::int8_t>(before.stick_x + GCAD_ACTIVE_STEP - 1);  // wobble
    now.stick_y = static_cast<std::int8_t>(before.stick_y - GCAD_ACTIVE_STEP + 1);
    EXPECT_FALSE(gcad_pad_moved(&before, &now));
    now.stick_x = static_cast<std::int8_t>(before.stick_x + GCAD_ACTIVE_STEP);
    EXPECT_TRUE(gcad_pad_moved(&before, &now));
    now = before;
    now.substick_y = -GCAD_ACTIVE_STEP;  // down counts as much as up
    EXPECT_TRUE(gcad_pad_moved(&before, &now));
    now = before;
    now.trigger_r = GCAD_ACTIVE_STEP;
    EXPECT_TRUE(gcad_pad_moved(&before, &now));
    now = before;
    now.wireless = 1;  // not something the player does
    EXPECT_FALSE(gcad_pad_moved(&before, &now));
    now = before;
    now.extra = GCAD_EXTRA_L;  // a USB pad's L alone, where the build has them
    EXPECT_EQ(gcad_pad_moved(&before, &now) != 0, GCAD_EXTRAS != 0);
}

static void ExpectPort(gcad* g, std::uint32_t port, std::uint16_t buttons, int stick_x, std::uint32_t now) {
    gcad_pad pad{};
    EXPECT_TRUE(gcad_port(g, port, &pad, now));
    EXPECT_EQ(pad.buttons, buttons);
    EXPECT_EQ(static_cast<int>(pad.stick_x), stick_x);
}

static void TestV5() {
    FakeHid hid;
    Driver d;
    Start(hid, d, 5);
    gcad* g = d.g;
    // List, a short wait, resume, info, AttachFinish, SET_PROTOCOL, init;
    // no Attach (IOS 58 lists it attached; libogc and Nintendont send none).
    EXPECT_FALSE(hid.locked);
    EXPECT_TRUE(hid.ours);
    EXPECT_TRUE(hid.resumed);
    EXPECT_TRUE(hid.info_read);
    EXPECT_EQ(g->link, GCAD_LINK_POLL);
    EXPECT_EQ(hid.attach_calls, 0);
    EXPECT_EQ(hid.control_setup.size(), 1u);
    if (!hid.control_setup.empty()) EXPECT_EQ(hid.control_setup[0], 0x210B);
    EXPECT_TRUE(!hid.sent_out.empty() && hid.sent_out[0].size() == 1 && hid.sent_out[0][0] == 0x13);
    EXPECT_EQ(hid.waiting_in.size(), 1u);
    EXPECT_EQ(hid.waiting_list.size(), 1u);  // listening for the next change
    EXPECT_FALSE(gcad_port(g, 0, nullptr, d.now));

    // A pad on port 1: its first readings at rest are its origin.
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 131, 125)));
    ExpectPort(g, 0, 0, 0, d.now);
    // The rumble-off command goes between polls.
    EXPECT_EQ(hid.sent_out.size(), 2u);
    if (hid.sent_out.size() >= 2) {
        const std::vector<std::uint8_t> off = {0x11, 0, 0, 0, 0};
        EXPECT_TRUE(hid.sent_out[1] == off);
    }
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0x01 | 0x10, 0x01, 200, 125)));
    ExpectPort(g, 0, GCAD_PAD_A | GCAD_PAD_LEFT | GCAD_PAD_START, 69, d.now);
    gcad_pad unused{};
    EXPECT_FALSE(gcad_port(g, 1, &unused, d.now));

    // Rumble: one command, then nothing while it is unchanged.
    gcad_rumble(g, 0, 1);
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 131, 125)));
    EXPECT_EQ(hid.sent_out.size(), 3u);
    if (hid.sent_out.size() >= 3) EXPECT_EQ(static_cast<int>(hid.sent_out[2][1]), 1);
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 131, 125)));
    EXPECT_EQ(hid.sent_out.size(), 3u);
    gcad_rumble(g, 0, 2);  // hard stop is a stop
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 131, 125)));
    EXPECT_EQ(hid.sent_out.size(), 4u);
    if (hid.sent_out.size() >= 4) EXPECT_EQ(static_cast<int>(hid.sent_out[3][1]), 0);
    EXPECT_TRUE(hid.max_in_flight <= 1);

    // A malformed report changes nothing; the poll goes on.
    d.now += 8;
    std::vector<std::uint8_t> junk(37, 0x55);
    EXPECT_TRUE(Deliver(junk));
    EXPECT_EQ(g->bad_reports, 1u);
    ExpectPort(g, 0, 0, 0, d.now);

    // Silence: after the timeout every port reads as unplugged.
    d.now += GCAD_TIMEOUT_MS + 1;
    gcad_tick(g, d.now);
    EXPECT_FALSE(gcad_port(g, 0, &unused, d.now));
    d.now += 8;
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 140, 125)));
    ExpectPort(g, 0, 0, 0, d.now);  // a fresh origin after the gap

    // X+Y+Start held for three seconds: a new origin.
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0x0C, 0x01, 150, 125)));
    d.now += GCAD_RECAL_MS;
    EXPECT_TRUE(Deliver(Report(0x14, 0x0C, 0x01, 150, 125)));
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 150, 125)));
    ExpectPort(g, 0, 0, 0, d.now);

    // Unplugged: the poll is cancelled (-7022), the list says it is gone.
    Unplug();
    EXPECT_EQ(g->dev_id, -1);
    EXPECT_FALSE(gcad_port(g, 0, &unused, d.now));
    EXPECT_FALSE(hid.locked);
    // Back, with a new device number: set up again.
    Plug(0x00010043);
    EXPECT_EQ(g->dev_id, 0x00010043);
    EXPECT_EQ(g->link, GCAD_LINK_POLL);
    EXPECT_FALSE(hid.locked);
    d.now += 8;
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0x02, 0, 128, 128)));
    ExpectPort(g, 0, GCAD_PAD_B, 0, d.now);

    // Stop: the list hook and the poll are cancelled, the device released.
    gcad_stop(g, d.now);
    Pump();
    EXPECT_TRUE(gcad_idle(g));
    EXPECT_EQ(hid.attach_calls, 0);  // nothing taken, nothing released
    EXPECT_TRUE(hid.waiting_list.empty());
    EXPECT_TRUE(hid.waiting_in.empty());
    EXPECT_FALSE(gcad_port(g, 0, &unused, d.now));
}

// The gray plug (#506): no rumble while the adapter says it is out (port
// status 0x10 without 0x04); rumble once it is in; pulled while a motor
// runs, the adapter is told to stop.
// A game's copy of an adapter port gets that port's calibration
// (rtpadcal.h): a worn stick reaching 70 reads as a healthy one's full
// tilt, another port and the driver's own reading stay as they were, and
// with no table nothing changes.
static void TestCalibrationApplied() {
    FakeHid hid;
    Driver d;
    Start(hid, d, 5);
    gcad* g = d.g;
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 131, 125)));  // the origin
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 131 + 70, 125 - 35)));
    gcad_pad out[GCAD_PORTS];
    EXPECT_EQ(gcad_read_ports(g, 0, out, d.now) & 1u, 1u);
    EXPECT_EQ(static_cast<int>(out[0].stick_x), 70);  // no table: as it is

    riftwii::PadCalibration worn;
    worn.main = {70, 70, 70, 70};
    static rtpadcal_table table;
    table = rtpadcal_table{};
    table.adapter[1] = riftwii::pad_calibration_stretch(worn);
    g->cal = &table;
    EXPECT_EQ(gcad_read_ports(g, 0, out, d.now) & 1u, 1u);
    EXPECT_EQ(static_cast<int>(out[0].stick_x), 70);  // port 2's calibration, not this one's
    table.adapter[0] = table.adapter[1];
    EXPECT_EQ(gcad_read_ports(g, 0, out, d.now) & 1u, 1u);
    EXPECT_EQ(static_cast<int>(out[0].stick_x), static_cast<int>(riftwii::kPadMainStickReach));
    EXPECT_EQ(static_cast<int>(out[0].stick_y), -52);  // half way down is half of 104
    // Again: the driver keeps the controller's own values, so nothing is
    // stretched twice.
    EXPECT_EQ(gcad_read_ports(g, 0, out, d.now) & 1u, 1u);
    EXPECT_EQ(static_cast<int>(out[0].stick_x), static_cast<int>(riftwii::kPadMainStickReach));
    g->cal = nullptr;
    gcad_stop(g, d.now);
    Pump();
}

static void TestRumbleNeedsGrayPlug() {
    FakeHid hid;
    Driver d;
    Start(hid, d, 5);
    gcad* g = d.g;
    EXPECT_TRUE(DeliverSettled(Report(0x10, 0, 0, 131, 125)));  // wired, gray plug out
    const std::size_t before = hid.sent_out.size();
    gcad_rumble(g, 0, 1);
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x10, 0, 0, 131, 125)));
    EXPECT_EQ(hid.sent_out.size(), before);  // nothing asked of the motors
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 131, 125)));  // the gray plug in
    gcad_rumble(g, 0, 1);
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 131, 125)));
    EXPECT_EQ(hid.sent_out.size(), before + 1);
    if (hid.sent_out.size() == before + 1) EXPECT_EQ(static_cast<int>(hid.sent_out[before][1]), 1);
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x10, 0, 0, 131, 125)));  // pulled while it runs
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x10, 0, 0, 131, 125)));
    EXPECT_EQ(hid.sent_out.size(), before + 2);
    if (hid.sent_out.size() == before + 2) EXPECT_EQ(static_cast<int>(hid.sent_out[before + 1][1]), 0);
    gcad_stop(g, d.now);
    Pump();
}

// The adapter's controller in its port 1 rumbling, then a controller
// plugged into the Wii's own port 1 takes that port and moves it to port 2
// (gcad_read_ports): its rumble stops there and then, a stop for port 1
// (now the Wii's own controller) no longer reaches it, and the game's
// rumble for port 2 does. Moved back, it stops again (CodeRabbit on #680).
static void TestRumbleFollowsMovedPort() {
    FakeHid hid;
    Driver d;
    Start(hid, d, 5);
    gcad* g = d.g;
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 131, 125)));  // wired, gray plug in
    gcad_pad out[GCAD_PORTS];
    EXPECT_EQ(gcad_read_ports(g, 0, out, d.now), 1u);
    gcad_rumble(g, 0, 1);
    EXPECT_EQ(static_cast<int>(g->port[0].rumble_want), 1);

    EXPECT_EQ(gcad_read_ports(g, 1u, out, d.now), 2u);  // the Wii's own port 1 taken
    EXPECT_EQ(static_cast<int>(g->port[0].rumble_want), 0);  // moved: stopped
    gcad_rumble(g, 1, 1);
    EXPECT_EQ(static_cast<int>(g->port[0].rumble_want), 1);  // port 2 is this controller now
    gcad_rumble(g, 0, 0);
    EXPECT_EQ(static_cast<int>(g->port[0].rumble_want), 1);  // port 1's stop is the Wii's controller's
    EXPECT_EQ(gcad_read_ports(g, 1u, out, d.now), 2u);  // still there: still rumbling
    EXPECT_EQ(static_cast<int>(g->port[0].rumble_want), 1);

    EXPECT_EQ(gcad_read_ports(g, 0, out, d.now), 1u);  // the Wii's controller gone: back to port 1
    EXPECT_EQ(static_cast<int>(g->port[0].rumble_want), 0);
    gcad_stop(g, d.now);
    Pump();
}

static void TestV5OwnedElsewhere() {
    // Another handle (fakemote while it looks for a driver) has it: the
    // info read is refused, AttachFinish still goes out, and the next
    // change (its release) brings it to us.
    FakeHid hid;
    hid.owned_by_other = true;
    Driver d;
    Start(hid, d, 5);
    gcad* g = d.g;
    EXPECT_EQ(g->link, GCAD_LINK_BUSY);
    EXPECT_FALSE(hid.locked);
    EXPECT_EQ(hid.waiting_list.size(), 1u);
    EXPECT_TRUE(hid.waiting_in.empty());
    hid.owned_by_other = false;
    Plug(hid.dev_id);  // the release shows up as a change
    EXPECT_EQ(g->link, GCAD_LINK_POLL);
    EXPECT_TRUE(DeliverSettled(Report(0x24, 0, 0, 128, 128)));
    gcad_pad pad{};
    EXPECT_TRUE(gcad_port(g, 0, &pad, d.now));
    EXPECT_EQ(static_cast<int>(pad.wireless), 1);
    gcad_rumble(g, 0, 1);  // no motor in a WaveBird
    const std::size_t sent = hid.sent_out.size();
    EXPECT_TRUE(Deliver(Report(0x24, 0, 0, 128, 128)));
    EXPECT_EQ(hid.sent_out.size(), sent);

    // Or it frees up without a change: tried again after a while.
    FakeHid hid2;
    hid2.owned_by_other = true;
    Driver d2;
    Start(hid2, d2, 5);
    EXPECT_EQ(d2.g->link, GCAD_LINK_BUSY);
    hid2.owned_by_other = false;
    d2.now += GCAD_RESCAN_MS;
    gcad_tick(d2.g, d2.now);
    Pump();
    EXPECT_EQ(d2.g->link, GCAD_LINK_POLL);
}

static void TestV5AlreadyResumed() {
    // Resumed by an earlier user: SuspendResume answers -4, which is fine.
    FakeHid hid;
    hid.resumed = true;
    Driver d;
    Start(hid, d, 5);
    EXPECT_EQ(d.g->resume_result, kEinval);
    EXPECT_EQ(d.g->link, GCAD_LINK_POLL);
}

static void TestV5SetProtocolRefused() {
    // Mayflash adapters refuse SET_PROTOCOL: init follows anyway.
    FakeHid hid;
    hid.control_answer = -4;
    Driver d;
    Start(hid, d, 5);
    EXPECT_EQ(d.g->ctrl_result, -4);
    EXPECT_EQ(d.g->link, GCAD_LINK_POLL);
    EXPECT_TRUE(!hid.sent_out.empty() && hid.sent_out[0][0] == 0x13);

    // No answer at all: init after GCAD_CTRL_MS.
    FakeHid hid2;
    hid2.control_answer = 1;
    Driver d2;
    Start(hid2, d2, 5);
    EXPECT_EQ(d2.g->link, GCAD_LINK_CTRL);
    EXPECT_TRUE(hid2.sent_out.empty());
    d2.now += GCAD_CTRL_MS;
    gcad_tick(d2.g, d2.now);
    Pump();
    EXPECT_EQ(d2.g->link, GCAD_LINK_POLL);
    EXPECT_TRUE(!hid2.sent_out.empty() && hid2.sent_out[0][0] == 0x13);
}

static void TestV5KnownDevice() {
    // The menu's USB took v5's list: the driver's own request waits for
    // the next change, and the device the loader passed links anyway.
    FakeHid hid;
    hid.version = 5;
    hid.first_list_done = true;
    g_hid = &hid;
    Driver d;
    g_driver = &d;
    d.g = NewState();
    gcad_init(d.g, &d, 7, 5, 1);
    gcad_expect(d.g, static_cast<std::int32_t>(hid.dev_id));
    gcad_tick(d.g, d.now);
    Pump();
    EXPECT_EQ(hid.waiting_list.size(), 1u);  // still listening
    EXPECT_TRUE(hid.ours);
    EXPECT_EQ(d.g->link, GCAD_LINK_POLL);
    EXPECT_TRUE(!hid.sent_out.empty() && hid.sent_out[0].size() == 1 && hid.sent_out[0][0] == 0x13);
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 128, 128)));
    gcad_pad pad{};
    EXPECT_TRUE(gcad_port(d.g, 0, &pad, d.now));
}

// Two adapters (grantendo/wiiu#5): a second one plugged in, listed first,
// doesn't take over; it takes over when the first is unplugged, and
// keeps the controllers when the first is plugged back in.
static void TestTwoAdapters(std::uint32_t version) {
    FakeHid hid;
    Driver d;
    Start(hid, d, version);
    gcad* g = d.g;
    const std::int32_t first = static_cast<std::int32_t>(hid.dev_id);
    const std::uint32_t second = version == 4 ? 7u : 0x00020044u;
    EXPECT_EQ(g->dev_id, first);
    EXPECT_EQ(g->link, GCAD_LINK_POLL);
    const std::uint32_t links = g->links;
    hid.other_adapter = second;
    Relist();
    EXPECT_EQ(g->dev_id, first);
    EXPECT_EQ(g->links, links);  // the link in use was never dropped
    Unplug();
    EXPECT_EQ(g->dev_id, static_cast<std::int32_t>(second));
    hid.adapter = true;  // the first one back, listed after the second
    Relist();
    EXPECT_EQ(g->dev_id, static_cast<std::int32_t>(second));
    gcad_stop(g, d.now);
    Pump();
}

static void TestV4() {
    FakeHid hid;
    hid.dev_id = 2;
    Driver d;
    Start(hid, d, 4);
    gcad* g = d.g;
    EXPECT_EQ(g->dev_id, 2);
    EXPECT_EQ(g->link, GCAD_LINK_POLL);
    EXPECT_EQ(g->listed, 2u);
    EXPECT_EQ(hid.control_setup.size(), 1u);  // SET_PROTOCOL, answer ignored
    EXPECT_TRUE(!hid.sent_out.empty() && hid.sent_out[0][0] == 0x13);
    EXPECT_EQ(hid.waiting_list.size(), 1u);
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0x08, 0, 128, 128)));
    gcad_pad pad{};
    EXPECT_TRUE(gcad_port(g, 0, &pad, d.now));
    EXPECT_EQ(pad.buttons, GCAD_PAD_Y);
    // A second pad on port 3.
    std::vector<std::uint8_t> rep = Report(0x14, 0, 0, 128, 128);
    rep[1 + 2 * 9] = 0x14;
    rep[1 + 2 * 9 + 1] = 0x01;
    rep[1 + 2 * 9 + 3] = 128;
    rep[1 + 2 * 9 + 4] = 128;
    rep[1 + 2 * 9 + 5] = 128;  // the C-stick at rest too
    rep[1 + 2 * 9 + 6] = 128;
    EXPECT_TRUE(DeliverSettled(rep));
    rep[1 + 2 * 9 + 1] = 0x02;
    EXPECT_TRUE(Deliver(rep));
    EXPECT_TRUE(gcad_port(g, 2, &pad, d.now));
    EXPECT_EQ(pad.buttons, GCAD_PAD_B);

    Unplug();
    EXPECT_EQ(g->dev_id, -1);
    Plug(4);
    EXPECT_EQ(g->dev_id, 4);
    EXPECT_EQ(g->link, GCAD_LINK_POLL);
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0x01, 0, 128, 128)));
    EXPECT_TRUE(gcad_port(g, 0, &pad, d.now));

    gcad_stop(g, d.now);
    Pump();
    EXPECT_TRUE(gcad_idle(g));
    EXPECT_TRUE(hid.waiting_list.empty());
    EXPECT_TRUE(hid.waiting_in.empty());
}

static unsigned OriginEvents(const Driver& d, std::uint32_t port, std::uint32_t how) {
    const std::string prefix = std::to_string(GCAD_EV_ORIGIN) + ":";
    unsigned count = 0;
    for (const std::string& e : d.events) {
        if (e.compare(0, prefix.size(), prefix) != 0) continue;
        const std::uint32_t a = static_cast<std::uint32_t>(std::stoul(e.substr(prefix.size())));
        if ((a & 0xFF) == port && ((a >> 8) & 0xFF) == how) ++count;
    }
    return count;
}

// The origin comes only from the pad at rest: a reading far off (a stick
// pinned to a corner at RiftWii's start on a Wii U) is passed over and the
// port reads empty until one at rest; a pad held off the middle gets the
// middle for those axes after GCAD_ORIGIN_WAIT_MS.
static void TestOriginAtRest() {
    FakeHid hid;
    hid.dev_id = 2;
    Driver d;
    Start(hid, d, 4);
    gcad* g = d.g;
    gcad_pad pad{};

    // Sticks at 0 in the pad's first reading: no origin from it.
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 0, 0)));
    EXPECT_FALSE(gcad_port(g, 0, &pad, d.now));
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_RESTING), 0u);
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_PASSED), 1u);  // logged once
    // The next readings at rest, steady, are the origin.
    d.now += 8;
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 131, 125)));
    ExpectPort(g, 0, 0, 0, d.now);
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_RESTING), 1u);
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 231, 125)));
    ExpectPort(g, 0, 0, 100, d.now);

    // Plugged in again with the stick held right: empty while it waits.
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x04, 0, 0, 128, 128)));
    EXPECT_FALSE(gcad_port(g, 0, &pad, d.now));
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 230, 128)));
    EXPECT_FALSE(gcad_port(g, 0, &pad, d.now));
    d.now += GCAD_ORIGIN_WAIT_MS - 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 230, 128)));
    EXPECT_FALSE(gcad_port(g, 0, &pad, d.now));
    // Still held at the end of the wait: x takes the middle, y (at rest)
    // its reading, so the stick reads as held, and centred once let go.
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 230, 128)));
    ExpectPort(g, 0, 0, 102, d.now);
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_MIDDLE), 1u);
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_PASSED), 2u);  // once for the whole wait, not per reading
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 128, 128)));
    ExpectPort(g, 0, 0, 0, d.now);

    // A trigger held at the start: it takes 0, the rest their readings.
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x04, 0, 0, 128, 128)));
    d.now += 8;
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 126, 128, 200, 30)));  // the axes at rest settle
    d.now += GCAD_ORIGIN_WAIT_MS;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 126, 128, 200, 30)));
    EXPECT_TRUE(gcad_port(g, 0, &pad, d.now));
    EXPECT_EQ(static_cast<int>(pad.stick_x), 0);
    EXPECT_EQ(static_cast<int>(pad.trigger_l), 200);
    EXPECT_EQ(static_cast<int>(pad.trigger_r), 0);

    // X+Y+Start still takes the reading as it is, as the pad does.
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0x0C, 0x01, 200, 128)));
    d.now += GCAD_RECAL_MS;
    EXPECT_TRUE(Deliver(Report(0x14, 0x0C, 0x01, 200, 128)));
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 200, 128)));
    ExpectPort(g, 0, 0, 0, d.now);
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_RECAL), 1u);

    // A pad that sends readings jumping about for a moment after it
    // appears, as one did at RiftWii's start on a Wii U (2610-603):
    // 233,147 then 99,83 while sitting still, then its own rest. None of
    // the jumping readings is the origin; three steady ones at rest are.
    const unsigned resting = OriginEvents(d, 0, GCAD_ORIGIN_RESTING);
    const unsigned middle = OriginEvents(d, 0, GCAD_ORIGIN_MIDDLE);
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x04, 0, 0, 128, 128)));
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 233, 147)));
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 99, 83)));  // 45 below the middle: not at rest
    EXPECT_FALSE(gcad_port(g, 0, &pad, d.now));
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 110, 120)));  // at rest, but
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 125, 131)));  // still moving
    EXPECT_FALSE(gcad_port(g, 0, &pad, d.now));
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 132, 134)));
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 131, 134)));
    EXPECT_FALSE(gcad_port(g, 0, &pad, d.now));  // two steady so far
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 132, 135)));
    ExpectPort(g, 0, 0, 0, d.now);
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_RESTING), resting + 1);
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_MIDDLE), middle);  // and not the middle

    // A stick jumping between two readings that are each at rest (100 and
    // 120) never settles: at the end of the wait it takes the middle, not
    // whichever it read last, while the y axis, steady, keeps its reading.
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x04, 0, 0, 128, 128)));
    const std::uint32_t appeared = d.now + 8;
    for (int k = 0; d.now < appeared + GCAD_ORIGIN_WAIT_MS; ++k) {
        d.now += 8;
        EXPECT_TRUE(Deliver(Report(0x14, 0, 0, (k & 1) ? 120 : 100, 130)));
    }
    EXPECT_EQ(OriginEvents(d, 0, GCAD_ORIGIN_MIDDLE), middle + 1);
    d.now += 8;
    EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 128, 130)));
    ExpectPort(g, 0, 0, 0, d.now);  // centred: x took the middle, y its own 130
}

static void TestNoAdapter() {
    FakeHid hid;
    hid.adapter = false;
    Driver d;
    Start(hid, d, 5);
    EXPECT_EQ(d.g->dev_id, -1);
    EXPECT_FALSE(hid.locked);  // AttachFinish went out
    EXPECT_EQ(hid.waiting_list.size(), 1u);
    Plug(0x00030009);
    EXPECT_EQ(d.g->link, GCAD_LINK_POLL);
    gcad_stop(d.g, d.now);
    Pump();
    EXPECT_TRUE(gcad_idle(d.g));
}

// A replacement controller must not inherit the unplugged pad's motor request.
static void TestRumbleDisconnect() {
    for (std::uint32_t version : {4u, 5u}) {
        FakeHid hid;
        Driver driver;
        Start(hid, driver, version);
        gcad* g = driver.g;
        EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 128, 128)));
        gcad_rumble(g, 0, 1);
        EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 128, 128)));
        EXPECT_EQ(hid.sent_out.back()[1], 1);

        // The game stops addressing the port once it reads as unplugged.
        EXPECT_TRUE(Deliver(Report(0x04, 0, 0, 128, 128)));
        EXPECT_EQ(hid.sent_out.back()[1], 0);
        EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 128, 128)));
        EXPECT_EQ(hid.sent_out.back()[1], 0);

        // Losing the whole adapter must forget its motors as well.
        gcad_rumble(g, 0, 1);
        EXPECT_TRUE(Deliver(Report(0x14, 0, 0, 128, 128)));
        EXPECT_EQ(hid.sent_out.back()[1], 1);
        Unplug();
        Plug(hid.dev_id + 1);
        EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 128, 128)));
        EXPECT_EQ(hid.sent_out.back()[1], 0);
    }
}

static void TestTransferErrorRelinks() {
    FakeHid hid;
    Driver d;
    Start(hid, d, 5);
    gcad* g = d.g;
    // A poll fails while the adapter stays listed: linked again later.
    Request r = hid.waiting_in.front();
    hid.waiting_in.clear();
    hid.in_flight_transfers = 0;
    hid.replies.push_back({r.tag, -7005});
    Pump();
    EXPECT_EQ(g->link, GCAD_LINK_FAILED);
    d.now += GCAD_RELINK_MS;
    gcad_tick(g, d.now);
    Pump();
    EXPECT_EQ(g->link, GCAD_LINK_POLL);
    EXPECT_EQ(g->links, 2u);
    EXPECT_TRUE(DeliverSettled(Report(0x14, 0, 0, 128, 128)));
    gcad_pad pad{};
    EXPECT_TRUE(gcad_port(g, 0, &pad, d.now));
}

static void TestListErrorRetries() {
    FakeHid hid;
    Driver d;
    hid.version = 5;
    g_hid = &hid;
    g_driver = &d;
    d.g = NewState();
    gcad_init(d.g, &d, 7, 5, 1);
    hid.waiting_list.push_back(Request{});  // someone else's hook: the first list is refused
    gcad_tick(d.g, d.now);
    Pump();
    EXPECT_TRUE(d.g->change_failed);
    hid.waiting_list.clear();
    d.now += GCAD_RESCAN_MS;
    gcad_tick(d.g, d.now);
    Pump();
    EXPECT_EQ(d.g->link, GCAD_LINK_SETTLE);  // listed now, set up after the wait
    d.now += GCAD_SETTLE_MS;
    gcad_tick(d.g, d.now);
    Pump();
    EXPECT_EQ(d.g->link, GCAD_LINK_POLL);
}

// The PAD search (riftwii/symsearch.hpp) on made-up functions shaped like
// the SDK's: no game code is needed or kept here.
struct Asm {
    std::uint32_t base;
    std::vector<std::uint32_t> words;
    std::uint32_t here() const { return base + static_cast<std::uint32_t>(words.size() * 4); }
    void op(std::uint32_t w) { words.push_back(w); }
    void bl(std::uint32_t target) { op(0x48000001u | ((target - here()) & 0x03FFFFFCu)); }
    void prologue() {
        op(0x9421FFB0u);  // stwu r1,-80(r1)
        op(0x7C0802A6u);  // mflr r0
    }
    void blr() { op(0x4E800020u); }
    // The error store PADRead makes for a port it cannot read.
    void pad_error(unsigned err_reg, unsigned status_reg, std::uint32_t memset) {
        op(0x9800000Au | (err_reg << 21) | (status_reg << 16));                    // stb rE,10(rS)
        op(0x7C000378u | (status_reg << 21) | (3u << 16) | (status_reg << 11));  // mr r3,rS
        op(0x38800000u);                                                         // li r4,0
        op(0x38A0000Au);                                                         // li r5,10
        bl(memset);
    }
    void motor_body() {
        op(0x3C608000u);  // lis r3,0x8000
        op(0x880330E3u);  // lbz r0,0x30E3(r3)
        op(0x540006B5u);  // rlwinm. r0,r0,0,26,26
        op(0x64840040u);  // oris r4,r4,0x40
    }
    std::vector<std::uint8_t> bytes() const {
        std::vector<std::uint8_t> out;
        for (std::uint32_t w : words) {
            out.push_back(static_cast<std::uint8_t>(w >> 24));
            out.push_back(static_cast<std::uint8_t>(w >> 16));
            out.push_back(static_cast<std::uint8_t>(w >> 8));
            out.push_back(static_cast<std::uint8_t>(w));
        }
        return out;
    }
};

static void TestPadSearch() {
    constexpr std::uint32_t kMemset = 0x80004000u;
    Asm a{0x80200000u, {}};
    a.op(0x60000000u);
    a.blr();
    const std::uint32_t read = a.here();
    a.prologue();
    for (unsigned k = 0; k < 4; ++k) {
        a.op(0x60000000u);
        a.pad_error(27, 19, kMemset);
    }
    a.blr();
    const std::uint32_t motor = a.here();
    a.prologue();
    a.op(0x60000000u);
    a.motor_body();
    a.blr();
    std::vector<std::uint8_t> code = a.bytes();
    std::vector<riftwii::CodeRange> text = {{a.base, code.data(), code.size()}};
    riftwii::PadSymbols pad;
    std::string error;
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.read, read);
    EXPECT_EQ(pad.read_sites, 4u);
    EXPECT_EQ(pad.control_motor, motor);

    // A game without the PAD library: nothing, and no error.
    Asm none{0x80200000u, {}};
    none.prologue();
    none.pad_error(27, 19, kMemset);  // one lone site is not PADRead
    none.op(0x3C608000u);             // the flag read without the command
    none.op(0x880330E3u);
    none.blr();
    code = none.bytes();
    text = {{none.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.read, 0u);
    EXPECT_EQ(pad.control_motor, 0u);

    // Sites calling different functions are not PADRead's memsets.
    Asm mixed{0x80200000u, {}};
    mixed.prologue();
    mixed.pad_error(27, 19, kMemset);
    mixed.pad_error(27, 19, kMemset + 0x40);
    mixed.pad_error(27, 19, kMemset);
    mixed.blr();
    code = mixed.bytes();
    text = {{mixed.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.read, 0u);

    // Two functions that both look like PADRead: refused, not guessed.
    Asm twice{0x80200000u, {}};
    for (unsigned f = 0; f < 2; ++f) {
        twice.prologue();
        for (unsigned k = 0; k < 3; ++k) twice.pad_error(27, 19, kMemset);
        twice.blr();
    }
    code = twice.bytes();
    text = {{twice.base, code.data(), code.size()}};
    EXPECT_FALSE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_TRUE(error.find("two PADRead") != std::string::npos);

    // Sites outside any framed function (a blr comes before a prologue).
    Asm loose{0x80200000u, {}};
    loose.blr();
    for (unsigned k = 0; k < 3; ++k) loose.pad_error(27, 19, kMemset);
    loose.blr();
    code = loose.bytes();
    text = {{loose.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.read, 0u);
}

// The game as loaded, for PatchedCode: 3 MiB of MEM1 from 0x80000000.
class LoadedRam final : public riftwii::MemoryAccess {
public:
    std::vector<std::uint8_t> ram = std::vector<std::uint8_t>(0x300000, 0);
    void put(std::uint32_t address, const std::vector<std::uint8_t>& bytes) {
        std::memcpy(ram.data() + (address - 0x80000000u), bytes.data(), bytes.size());
    }
    bool read(std::uint32_t address, std::uint8_t* out, std::size_t length) override {
        if (address < 0x80000000u || address - 0x80000000u + length > ram.size()) return false;
        std::memcpy(out, ram.data() + (address - 0x80000000u), length);
        return true;
    }
    bool write(std::uint32_t, const std::uint8_t*, std::size_t) override { return false; }  // never written
};

static riftwii::MemoryPatch PlainPatch(std::uint32_t at, const std::vector<std::uint8_t>& value) {
    riftwii::MemoryPatch p;
    p.offset = at;
    p.has_offset = true;
    p.value = value;
    return p;
}

// A PADRead a pack writes with a <memory> patch is found where it will be
// written, as the patches will leave it, and wins over the game's own; the
// game's PADControlMotor stays.
static void TestPadSearchInPatches() {
    constexpr std::uint32_t kMemset = 0x80004000u;
    // The game: its own PADRead (say an SDK copy it never calls) and
    // PADControlMotor.
    Asm game{0x80200000u, {}};
    const std::uint32_t game_read = game.here();
    game.prologue();
    for (unsigned k = 0; k < 4; ++k) game.pad_error(27, 19, kMemset);
    game.blr();
    const std::uint32_t motor = game.here();
    game.prologue();
    game.motor_body();
    game.blr();
    const std::vector<std::uint8_t> game_code = game.bytes();
    const std::vector<riftwii::CodeRange> text = {{game.base, game_code.data(), game_code.size()}};

    // The pack's PADRead, for low memory.
    Asm pack{0x80001800u, {}};
    const std::uint32_t pack_read = pack.here();
    pack.prologue();
    for (unsigned k = 0; k < 4; ++k) pack.pad_error(27, 19, kMemset);
    pack.blr();
    const std::vector<std::uint8_t> pack_code = pack.bytes();
    LoadedRam loaded;
    riftwii::PadSymbols pad;
    bool from_patch = false;
    std::string error;
    const auto search = [&](const std::vector<riftwii::MemoryPatch>& patches) {
        riftwii::PatchedCode patched;
        EXPECT_TRUE(patched.build(patches, loaded, error));
        return riftwii::find_pad_symbols_with_patches(text, patched.ranges(), pad, from_patch, error);
    };

    // One plain patch (written at 0x80001800 from offset 0x1800): its
    // PADRead wins over the game's.
    const riftwii::MemoryPatch plain = PlainPatch(0x1800, pack_code);
    EXPECT_TRUE(search({plain}));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.read, pack_read);
    EXPECT_EQ(pad.read_sites, 4u);
    EXPECT_EQ(pad.control_motor, motor);

    // No patches: the game's own, as before.
    EXPECT_TRUE(search({}));
    EXPECT_FALSE(from_patch);
    EXPECT_EQ(pad.read, game_read);
    EXPECT_EQ(pad.control_motor, motor);

    // Patches with no PADRead in them (a few words of a code patch): the
    // game's own, as before.
    EXPECT_TRUE(search({PlainPatch(0x80200010u, {0x60, 0x00, 0x00, 0x00})}));
    EXPECT_FALSE(from_patch);
    EXPECT_EQ(pad.read, game_read);

    // Search and ocarina patches have no address until they're applied,
    // and an unread valuefile has no bytes: none of them is searched.
    riftwii::MemoryPatch found_later = plain;
    found_later.search = true;
    found_later.original = {0x60, 0x00, 0x00, 0x00};
    riftwii::MemoryPatch ocarina = plain;
    ocarina.ocarina = true;
    riftwii::MemoryPatch unread = PlainPatch(0x1800, {});
    unread.valuefile = "/pad.bin";
    EXPECT_TRUE(search({found_later, ocarina, unread}));
    EXPECT_FALSE(from_patch);
    EXPECT_EQ(pad.read, game_read);

    // An uncached offset lands at its cached alias.
    EXPECT_TRUE(search({PlainPatch(0xC0001800u, pack_code)}));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.read, pack_read);

    // The PADRead written in pieces of 8 bytes, one after another, is the
    // same code once they're all in.
    std::vector<riftwii::MemoryPatch> pieces;
    for (std::size_t at = 0; at < pack_code.size(); at += 8) {
        const std::size_t end = std::min(pack_code.size(), at + 8);
        pieces.push_back(PlainPatch(0x1800 + static_cast<std::uint32_t>(at),
                                    std::vector<std::uint8_t>(pack_code.begin() + at, pack_code.begin() + end)));
    }
    EXPECT_TRUE(search(pieces));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.read, pack_read);

    // A later patch over the PADRead (its sites become nops): what's left
    // isn't one, so the game's own is taken.
    EXPECT_TRUE(search({plain, PlainPatch(0x1800 + 8, std::vector<std::uint8_t>(pack_code.size() - 8, 0x60))}));
    EXPECT_FALSE(from_patch);
    EXPECT_EQ(pad.read, game_read);

    // A patch whose original differs from the game is skipped, as when the
    // patches go in: the game's own PADRead.
    riftwii::MemoryPatch guarded = plain;
    guarded.original = {0x12, 0x34, 0x56, 0x78};
    EXPECT_TRUE(search({guarded}));
    EXPECT_FALSE(from_patch);
    EXPECT_EQ(pad.read, game_read);
    // ... and written when the game has those bytes there.
    loaded.put(0x80001800u, {0x12, 0x34, 0x56, 0x78});
    EXPECT_TRUE(search({guarded}));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.read, pack_read);
    // An original is compared with what earlier patches wrote.
    loaded.put(0x80001800u, {0, 0, 0, 0});
    EXPECT_TRUE(search({PlainPatch(0x1800, {0x12, 0x34, 0x56, 0x78}), guarded}));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.read, pack_read);

    // A game unsure of its own (two candidates) still plays from the
    // pack's PADRead; there's no PADControlMotor to take from it then.
    Asm twice{0x80200000u, {}};
    for (unsigned f = 0; f < 2; ++f) {
        twice.prologue();
        for (unsigned k = 0; k < 3; ++k) twice.pad_error(27, 19, kMemset);
        twice.blr();
    }
    const std::vector<std::uint8_t> twice_code = twice.bytes();
    const std::vector<riftwii::CodeRange> unsure = {{twice.base, twice_code.data(), twice_code.size()}};
    // (The patch list outlives the ranges: they point into it.)
    const std::vector<riftwii::MemoryPatch> just_plain = {plain};
    riftwii::PatchedCode patched;
    EXPECT_TRUE(patched.build(just_plain, loaded, error));
    EXPECT_TRUE(riftwii::find_pad_symbols_with_patches(unsure, patched.ranges(), pad, from_patch, error));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.read, pack_read);
    EXPECT_EQ(pad.control_motor, 0u);
    // ... but without the patches it stays refused.
    EXPECT_FALSE(riftwii::find_pad_symbols_with_patches(unsure, {}, pad, from_patch, error));

    // Two PADReads in the patches: refused, not guessed.
    EXPECT_FALSE(search({plain, PlainPatch(0x2400, pack_code)}));
    EXPECT_TRUE(error.find("memory patches") != std::string::npos);
    EXPECT_EQ(pad.read, 0u);
}

// A mod pack's own PADRead, the supported way for a pack to give a
// Wii-Remote-only game GameCube controllers (#352, docs/ARCHITECTURE.md): a
// framed function in a section the pack adds, with the SDK's "no controller"
// path written out once per port, each calling the pack's own small memset.
// The shape of the Super Sentai Battle: Ranger Cross pad pack's routine (our
// own code, no game's), in a game whose own code has no PAD library. The
// search must keep finding it, or packs like it stop working quietly.
static void TestPackPadRead() {
    Asm game{0x80004000u, {}};  // the game's code: no PADRead
    game.prologue();
    game.op(0x60000000u);
    game.blr();

    Asm pack{0x80600000u, {}};  // the section the pack adds
    const std::uint32_t si_read = pack.here();
    pack.prologue();
    pack.blr();
    const std::uint32_t read = pack.here();
    const std::uint32_t pad_memset = read + 0xCC;  // the leaf after PADRead's 51 words (checked below)
    pack.op(0x9421FFE0u);  // stwu r1,-32(r1)
    pack.op(0x7C0802A6u);  // mflr r0
    pack.op(0x90010024u);  // stw r0,36(r1)
    pack.op(0x93E1001Cu);  // stw r31,28(r1)
    pack.op(0x93C10018u);  // stw r30,24(r1)
    pack.op(0x7C7F1B78u);  // mr r31,r3 (the four PADStatus)
    pack.bl(si_read);      // the console's own ports; r3 = the ports with no pad
    pack.op(0x7C7E1B78u);  // mr r30,r3
    pack.op(0x3800FFFFu);  // li r0,-1 (PAD_ERR_NO_CONTROLLER)
    for (unsigned port = 0; port < 4; ++port) {
        const bool last = port == 3;
        pack.op(0x73C90000u | (1u << port));                      // andi. r9,r30,(1 << port)
        pack.op(0x41820000u | (last ? 28u : 32u));                // beq past this port
        pack.op(0x393F0000u | (port * 12u));                      // addi r9,r31,port*12
        pack.pad_error(0, 9, pad_memset);                         // stb r0,10(r9); mr r3,r9; ...; bl memset
        if (!last) pack.op(0x3800FFFFu);                          // li r0,-1 again (memset took r0)
    }
    pack.op(0x38600000u);  // li r3,0 (no rumble motors)
    pack.op(0x83C10018u);  // lwz r30,24(r1)
    pack.op(0x83E1001Cu);  // lwz r31,28(r1)
    pack.op(0x80010024u);  // lwz r0,36(r1)
    pack.op(0x7C0803A6u);  // mtlr r0
    pack.op(0x38210020u);  // addi r1,r1,32
    pack.blr();
    EXPECT_EQ(pack.here(), pad_memset);
    pack.op(0x2C050000u);  // cmpwi r5,0
    pack.op(0x4D820020u);  // beqlr
    pack.op(0x7CA903A6u);  // mtctr r5
    pack.op(0x3923FFFFu);  // addi r9,r3,-1
    pack.op(0x9C890001u);  // stbu r4,1(r9)
    pack.op(0x4200FFFCu);  // bdnz back to the stbu
    pack.blr();

    const std::vector<std::uint8_t> game_code = game.bytes();
    const std::vector<std::uint8_t> pack_code = pack.bytes();
    const std::vector<riftwii::CodeRange> text = {{game.base, game_code.data(), game_code.size()},
                                                 {pack.base, pack_code.data(), pack_code.size()}};
    riftwii::PadSymbols pad;
    std::string error;
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.read, read);
    EXPECT_EQ(pad.read_sites, 4u);
    EXPECT_EQ(pad.control_motor, 0u);  // the pack brings no motor control: no rumble
    EXPECT_EQ(pad.idle_reset, 0u);     // nor the dimming reset: the pack clears the game's dimming itself
}

// The screen-dimming reset: li r0,0, then the store and li r3,1 in the
// order `store_first` gives, then blr. Returns its address.
static std::uint32_t idle_reset_function(Asm& a, std::int16_t sda_offset, bool store_first) {
    const std::uint32_t start = a.here();
    const std::uint32_t store = 0x900D0000u | static_cast<std::uint16_t>(sda_offset);  // stw r0,d(r13)
    a.op(0x38000000u);  // li r0,0
    a.op(store_first ? store : 0x38600001u);
    a.op(store_first ? 0x38600001u : store);
    a.blr();
    return start;
}

static void TestIdleResetSearch() {
    constexpr std::uint32_t kMemset = 0x80004000u;
    std::vector<std::uint8_t> code;
    std::vector<riftwii::CodeRange> text;
    riftwii::PadSymbols pad;
    std::string error;

    // Called from PADRead itself (Mario Kart Wii, Tatsunoko vs. Capcom),
    // next to the video code's other reset, which the Wii Remote side calls.
    Asm inside{0x80200000u, {}};
    inside.blr();
    const std::uint32_t remotes = idle_reset_function(inside, -0x6034, false);
    const std::uint32_t ports = idle_reset_function(inside, -0x6038, false);
    inside.prologue();
    for (unsigned k = 0; k < 3; ++k) inside.pad_error(27, 19, kMemset);
    inside.bl(ports);
    inside.blr();
    code = inside.bytes();
    text = {{inside.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_TRUE(pad.read != 0);
    EXPECT_EQ(pad.idle_reset, ports);
    EXPECT_TRUE(pad.idle_reset != remotes);

    // Called from the status helper linked after PADRead (Brawl), with the
    // store before the return value (Kamen Rider), after its Wii Remote twin.
    Asm helper{0x80200000u, {}};
    helper.blr();
    idle_reset_function(helper, -0x69B4, true);
    const std::uint32_t store_first = idle_reset_function(helper, -0x69B8, true);
    helper.prologue();
    for (unsigned k = 0; k < 3; ++k) helper.pad_error(27, 19, kMemset);
    helper.blr();
    helper.prologue();
    helper.op(0x60000000u);
    helper.bl(store_first);
    helper.blr();
    code = helper.bytes();
    text = {{helper.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.idle_reset, store_first);

    // A call past the window is someone else's: none found.
    Asm distant{0x80200000u, {}};
    distant.blr();
    idle_reset_function(distant, -0x6034, false);
    const std::uint32_t distant_reset = idle_reset_function(distant, -0x6038, false);
    const std::uint32_t distant_read = distant.here();
    distant.prologue();
    for (unsigned k = 0; k < 3; ++k) distant.pad_error(27, 19, kMemset);
    distant.blr();
    while (distant.here() < distant_read + 0x1000) distant.op(0x60000000u);
    distant.bl(distant_reset);
    code = distant.bytes();
    text = {{distant.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.read, distant_read);
    EXPECT_EQ(pad.idle_reset, 0u);

    // Two different resets (each after its twin) called near PADRead:
    // unsure, so none.
    Asm two{0x80200000u, {}};
    two.blr();
    idle_reset_function(two, -0x6034, false);
    const std::uint32_t first = idle_reset_function(two, -0x6038, false);
    idle_reset_function(two, -0x5034, false);
    const std::uint32_t second = idle_reset_function(two, -0x5038, false);
    two.prologue();
    for (unsigned k = 0; k < 3; ++k) two.pad_error(27, 19, kMemset);
    two.bl(first);
    two.bl(second);
    two.blr();
    code = two.bytes();
    text = {{two.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.idle_reset, 0u);

    // The right shape but alone, or after a twin for a flag that isn't next
    // to it: some other function, not the video library's pair.
    for (int twin_flag : {0, -0x7000}) {  // 0: no twin before it
        Asm lone{0x80200000u, {}};
        lone.blr();
        if (twin_flag != 0) idle_reset_function(lone, static_cast<std::int16_t>(twin_flag), false);
        const std::uint32_t reset = idle_reset_function(lone, -0x6038, false);
        lone.prologue();
        for (unsigned k = 0; k < 3; ++k) lone.pad_error(27, 19, kMemset);
        lone.bl(reset);
        lone.blr();
        code = lone.bytes();
        text = {{lone.base, code.data(), code.size()}};
        EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
        EXPECT_TRUE(pad.read != 0);
        EXPECT_EQ(pad.idle_reset, 0u);
    }

    // Clearing a flag but returning 0 is not the reset.
    Asm other{0x80200000u, {}};
    other.blr();
    const std::uint32_t returns_zero = other.here();
    other.op(0x38000000u);  // li r0,0
    other.op(0x900D9FC8u);  // stw r0,-24632(r13)
    other.op(0x38600000u);  // li r3,0
    other.blr();
    other.prologue();
    for (unsigned k = 0; k < 3; ++k) other.pad_error(27, 19, kMemset);
    other.bl(returns_zero);
    other.blr();
    code = other.bytes();
    text = {{other.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_EQ(pad.idle_reset, 0u);
}

// With a pack's PADRead, the screen-dimming reset it calls in the game is
// read as the patches leave the game's code: a short patch over the reset
// makes it no reset.
static void TestPadSearchInPatchesDimming() {
    constexpr std::uint32_t kMemset = 0x80004000u;
    Asm game{0x80200000u, {}};
    game.blr();
    idle_reset_function(game, -0x6034, false);
    const std::uint32_t ports = idle_reset_function(game, -0x6038, false);
    const std::vector<std::uint8_t> game_code = game.bytes();
    const std::vector<riftwii::CodeRange> text = {{game.base, game_code.data(), game_code.size()}};

    Asm pack{0x80001800u, {}};
    pack.prologue();
    for (unsigned k = 0; k < 3; ++k) pack.pad_error(27, 19, kMemset);
    pack.bl(ports);
    pack.blr();
    LoadedRam loaded;
    loaded.put(game.base, game_code);
    riftwii::PadSymbols pad;
    bool from_patch = false;
    std::string error;
    // (The patch lists outlive the ranges: they point into them.)
    const std::vector<riftwii::MemoryPatch> pack_only = {PlainPatch(0x1800, pack.bytes())};
    const std::vector<riftwii::MemoryPatch> reset_moved = {PlainPatch(0x1800, pack.bytes()),
                                                           PlainPatch(ports + 8, {0x90, 0x0D, 0x9F, 0xD0})};
    riftwii::PatchedCode patched;
    EXPECT_TRUE(patched.build(pack_only, loaded, error));
    EXPECT_TRUE(riftwii::find_pad_symbols_with_patches(text, patched.ranges(), pad, from_patch, error));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.idle_reset, ports);

    // The ports' reset stores to another flag once a patch is in: it no
    // longer follows the Wii Remotes' one, so there is none.
    EXPECT_TRUE(patched.build(reset_moved, loaded, error));
    EXPECT_TRUE(riftwii::find_pad_symbols_with_patches(text, patched.ranges(), pad, from_patch, error));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.idle_reset, 0u);

    // The same with one byte: a patch over part of the store's offset.
    const std::vector<riftwii::MemoryPatch> one_byte = {PlainPatch(0x1800, pack.bytes()),
                                                        PlainPatch(ports + 11, {0xD0})};
    EXPECT_TRUE(patched.build(one_byte, loaded, error));
    EXPECT_TRUE(riftwii::find_pad_symbols_with_patches(text, patched.ranges(), pad, from_patch, error));
    EXPECT_TRUE(from_patch);
    EXPECT_EQ(pad.idle_reset, 0u);
    // (Built again with the four-byte patch for the view below.)
    EXPECT_TRUE(patched.build(reset_moved, loaded, error));

    // code_with_patches: the game's code around a patch, none overlapping.
    std::vector<riftwii::CodeRange> view;
    EXPECT_TRUE(riftwii::code_with_patches(text, patched.ranges(), view));
    std::size_t covered = 0;
    for (std::size_t k = 0; k < view.size(); ++k) {
        if (k > 0) EXPECT_TRUE(view[k - 1].address + view[k - 1].size <= view[k].address);
        if (view[k].address >= game.base && view[k].address < game.base + game_code.size()) covered += view[k].size;
    }
    EXPECT_EQ(covered, game_code.size());
}

// is_pad_read checks one function, whatever follows it: the check made
// again once the patches are in, with another PADRead-shaped function
// close behind the pack's (find_pad_symbols would call that ambiguous).
static void TestIsPadRead() {
    constexpr std::uint32_t kMemset = 0x80004000u;
    Asm a{0x80001800u, {}};
    const std::uint32_t first = a.here();
    a.prologue();
    for (unsigned k = 0; k < 3; ++k) a.pad_error(27, 19, kMemset);
    a.blr();
    const std::uint32_t second = a.here();
    a.prologue();
    for (unsigned k = 0; k < 3; ++k) a.pad_error(27, 19, kMemset);
    a.blr();
    const std::uint32_t other = a.here();
    a.prologue();
    a.pad_error(27, 19, kMemset);  // one site only
    a.blr();
    const std::vector<std::uint8_t> code = a.bytes();
    const std::vector<riftwii::CodeRange> text = {{a.base, code.data(), code.size()}};
    riftwii::PadSymbols pad;
    std::string error;
    EXPECT_FALSE(riftwii::find_pad_symbols(text, pad, error));
    EXPECT_TRUE(riftwii::is_pad_read(text, first));
    EXPECT_TRUE(riftwii::is_pad_read(text, second));
    EXPECT_FALSE(riftwii::is_pad_read(text, other));
    EXPECT_FALSE(riftwii::is_pad_read(text, first + 4));
}

// PatchedCode's ranges: two writes into one word are one range, with both
// in it (the rest of the word the game's); past its cap it reads none.
static void TestPatchedCodeRanges() {
    LoadedRam loaded;
    loaded.put(0x80001800u, {0x11, 0x22, 0x33, 0x44});
    std::string error;
    riftwii::PatchedCode patched;
    const std::vector<riftwii::MemoryPatch> two_bytes = {PlainPatch(0x1800, {0xAA}), PlainPatch(0x1802, {0xBB})};
    EXPECT_TRUE(patched.build(two_bytes, loaded, error));
    EXPECT_EQ(patched.ranges().size(), 1u);
    if (patched.ranges().size() == 1) {
        const riftwii::CodeRange& r = patched.ranges()[0];
        EXPECT_EQ(r.address, 0x80001800u);
        EXPECT_EQ(r.size, 4u);
        EXPECT_EQ(r.bytes[0], 0xAAu);
        EXPECT_EQ(r.bytes[1], 0x22u);
        EXPECT_EQ(r.bytes[2], 0xBBu);
        EXPECT_EQ(r.bytes[3], 0x44u);
    }
    std::vector<riftwii::MemoryPatch> many;
    for (std::size_t k = 0; k <= riftwii::PatchedCode::kMaxPreviewedPatches; ++k)
        many.push_back(PlainPatch(0x2000 + static_cast<std::uint32_t>(8 * k), {0x60, 0, 0, 0}));
    EXPECT_FALSE(patched.build(many, loaded, error));
    EXPECT_TRUE(patched.ranges().empty());
    EXPECT_TRUE(error.find("plain memory patches") != std::string::npos);
}

// The Wii Remotes' screen-dimming reset found with no PADRead to start
// from: the one-store reset the Wii Remote library (near WPADProbe) calls.
// KPAD's camera switch where the game never links KPADEnableDPD, found
// where KPAD reads it before WPADIsDpdEnabled (Super Mario Galaxy 2's KPAD:
// blocks from 0x80750A00, 1672 bytes each, the switch at +0x642).
static void TestKpadDpdSwitch() {
    const auto is_dpd = [](Asm& a) {
        const std::uint32_t at = a.here();
        a.prologue();
        a.op(0x3C808079u);  // lis r4,0x8079
        a.op(0x5460103Au);  // slwi r0,r3,2
        a.op(0x38841C10u);  // addi r4,r4,0x1C10
        a.op(0x7FE4002Eu);  // lwzx r31,r4,r0
        a.op(0x83FF0838u);  // lwz r31,0x838(r31): +2104
        a.op(0x7FE3FB78u);  // mr r3,r31
        a.blr();
        return at;
    };
    const auto reader = [](Asm& a, std::uint32_t call, std::uint32_t lbz) {
        a.prologue();
        a.op(0x3FE08075u);  // lis r31,0x8075
        a.op(0x3BFF0A00u);  // addi r31,r31,0x0A00
        a.op(0x1CC30688u);  // mulli r6,r3,1672
        a.op(0x389F0000u);  // addi r4,r31,0 (a copy of the base)
        a.op(0x7FC43214u);  // add r30,r4,r6
        a.op(lbz);          // lbz r0,offset(r30)
        a.op(0x2C000000u);  // cmpwi r0,0
        a.op(0x7F83E378u);  // mr r3,r28
        a.bl(call);
        a.blr();
    };
    Asm a{0x8054C000u, {}};
    const std::uint32_t call = is_dpd(a);
    reader(a, call, 0x881E0642u);  // lbz r0,0x642(r30)
    std::vector<std::uint8_t> code = a.bytes();
    std::vector<riftwii::CodeRange> text = {{a.base, code.data(), code.size()}};
    riftwii::KpadDpd k = riftwii::find_kpad_dpd_switch(text);
    EXPECT_EQ(k.base, 0x80750A00u);
    EXPECT_EQ(k.stride, 1672u);
    EXPECT_EQ(k.offset, 0x642u);
    EXPECT_TRUE(k.enable != 0);
    // The reading function split across touching entries of the code's view
    // (a pack's patch over one of its words): still read whole (CodeRabbit,
    // fork #23).
    // The rest of the code in an entry with no bytes behind it: not read,
    // and nothing found (CodeRabbit CLI, fork #23).
    for (std::size_t cut : {std::size_t{16}, code.size() - 20}) {
        text = {{a.base, code.data(), cut}, {a.base + static_cast<std::uint32_t>(cut), nullptr, code.size() - cut}};
        EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, 0u);
        EXPECT_EQ(riftwii::find_kpad_enable_dpd(text).enable, 0u);
    }
    // The query split the same way (fork #23), after its stwu.
    for (std::size_t cut : {8u, 16u, 24u}) {
        text = {{a.base, code.data(), cut}, {a.base + static_cast<std::uint32_t>(cut), code.data() + cut, code.size() - cut}};
        EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, k.enable);
    }
    for (std::size_t back : {12u, 20u, 32u}) {
        const std::size_t cut = code.size() - back;
        text = {{a.base, code.data(), cut}, {a.base + static_cast<std::uint32_t>(cut), code.data() + cut, code.size() - cut}};
        const riftwii::KpadDpd split = riftwii::find_kpad_dpd_switch(text);
        EXPECT_EQ(split.base, 0x80750A00u);
        EXPECT_EQ(split.offset, 0x642u);
        EXPECT_EQ(split.enable, k.enable);
    }
    // A second read of another byte before another call: two switches, not guessed.
    reader(a, call, 0x881E0645u);  // lbz r0,0x645(r30)
    code = a.bytes();
    text = {{a.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, 0u);
    // The block moved before the read (`addi r30,r30,4`): not the block any
    // more, so nothing.
    {
        Asm c{0x8054C000u, {}};
        const std::uint32_t is = is_dpd(c);
        c.prologue();
        c.op(0x3FE08075u);  // lis r31,0x8075
        c.op(0x3BFF0A00u);  // addi r31,r31,0x0A00
        c.op(0x1CC30688u);  // mulli r6,r3,1672
        c.op(0x7FDF3214u);  // add r30,r31,r6
        c.op(0x3BDE0004u);  // addi r30,r30,4
        c.op(0x881E0642u);  // lbz r0,0x642(r30)
        c.bl(is);
        c.blr();
        code = c.bytes();
        text = {{c.base, code.data(), code.size()}};
        EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, 0u);
    }
    // Two different bytes read just before the one call: not guessed.
    {
        Asm c{0x8054C000u, {}};
        const std::uint32_t is = is_dpd(c);
        c.prologue();
        c.op(0x3FE08075u);  // lis r31,0x8075
        c.op(0x3BFF0A00u);  // addi r31,r31,0x0A00
        c.op(0x1CC30688u);  // mulli r6,r3,1672
        c.op(0x7FDF3214u);  // add r30,r31,r6
        c.op(0x881E0642u);  // lbz r0,0x642(r30)
        c.op(0x887E0645u);  // lbz r3,0x645(r30)
        c.bl(is);
        c.blr();
        code = c.bytes();
        text = {{c.base, code.data(), code.size()}};
        EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, 0u);
    }
    // The read and call with no function start before them (a `blr` ends
    // the code before): not inside a framed function, so nothing.
    {
        Asm c{0x8054C000u, {}};
        const std::uint32_t is = is_dpd(c);
        c.op(0x3FE08075u);  // lis r31,0x8075
        c.op(0x3BFF0A00u);  // addi r31,r31,0x0A00
        c.op(0x1CC30688u);  // mulli r6,r3,1672
        c.op(0x7FDF3214u);  // add r30,r31,r6
        c.op(0x881E0642u);  // lbz r0,0x642(r30)
        c.bl(is);
        c.blr();
        code = c.bytes();
        text = {{c.base, code.data(), code.size()}};
        EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, 0u);
    }
    // The stride overwritten before the add (`li r6,0` after `mulli r6`): the
    // read no longer depends on the channel, so nothing.
    {
        Asm c{0x8054C000u, {}};
        const std::uint32_t is = is_dpd(c);
        c.prologue();
        c.op(0x3FE08075u);  // lis r31,0x8075
        c.op(0x3BFF0A00u);  // addi r31,r31,0x0A00
        c.op(0x1CC30688u);  // mulli r6,r3,1672
        c.op(0x38C00000u);  // li r6,0
        c.op(0x7FDF3214u);  // add r30,r31,r6
        c.op(0x881E0642u);  // lbz r0,0x642(r30)
        c.bl(is);
        c.blr();
        code = c.bytes();
        text = {{c.base, code.data(), code.size()}};
        EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, 0u);
    }
    // A "WPADIsDpdEnabled" that loads the word and then returns 0 (`li r3,0`
    // before its blr) isn't the camera query, so nothing is found.
    {
        Asm c{0x8054C000u, {}};
        const std::uint32_t is = c.here();
        c.prologue();
        c.op(0x3C808079u);  // lis r4,0x8079
        c.op(0x5460103Au);  // slwi r0,r3,2
        c.op(0x38841C10u);  // addi r4,r4,0x1C10
        c.op(0x7FE4002Eu);  // lwzx r31,r4,r0
        c.op(0x807F0838u);  // lwz r3,0x838(r31)
        c.op(0x38600000u);  // li r3,0
        c.blr();
        reader(c, is, 0x881E0642u);
        code = c.bytes();
        text = {{c.base, code.data(), code.size()}};
        EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, 0u);
    }
    // No WPADIsDpdEnabled: nothing.
    Asm b{0x8054C000u, {}};
    reader(b, 0x8054C000u, 0x881E0642u);
    code = b.bytes();
    text = {{b.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_kpad_dpd_switch(text).enable, 0u);
}

// A pack's code that reads the GameCube ports itself (quatric's Excite
// Truck GameCube patch: `lis r6,0xCD00` then `add r6,r6,r5` and `lwz
// r8,0x6404(r6)`... here with the access right after): found; other
// hardware registers, or an SI offset through another register: not.
static void TestReadsGcPorts() {
    const auto bytes = [](std::initializer_list<std::uint32_t> words) {
        std::vector<std::uint8_t> out;
        for (std::uint32_t w : words) {
            out.push_back(static_cast<std::uint8_t>(w >> 24));
            out.push_back(static_cast<std::uint8_t>(w >> 16));
            out.push_back(static_cast<std::uint8_t>(w >> 8));
            out.push_back(static_cast<std::uint8_t>(w));
        }
        return out;
    };
    std::vector<std::uint8_t> code = bytes({0x3CC0CD00u, 0x60000000u, 0x81066404u, 0x4E800020u});  // lis r6,0xCD00; nop; lwz r8,0x6404(r6)
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CC00u, 0x60C66430u, 0x4E800020u});  // lis r6,0xCC00; ori r6,r6,0x6430 (SIPOLL)
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x81060000u, 0x4E800020u});  // lis r6,0xCD00; lwz r8,0(r6): IPC, not the ports
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x81076404u, 0x4E800020u});  // the SI offset through r7, not r6
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC08000u, 0x81066404u, 0x4E800020u});  // lis r6,0x8000: plain memory
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x3CC08000u, 0x81066404u});  // lis r6,0xCD00; lis r6,0x8000: plain memory again
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x7C661B78u, 0x81066404u});  // lis r6,0xCD00; mr r6,r3: plain memory
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x7CC62A14u, 0x81066404u});  // lis r6,0xCD00; add r6,r6,r5 (a port's offset): still a port read
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3C00CD00u, 0x60000000u, 0x60006430u});  // lis r0,0xCD00; nop; ori r0,r0,0x6430: still a port read
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x7CC3252Eu, 0x81066404u});  // lis r6,0xCD00; stfsx f6,r3,r4 (no GPR written): still one
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0xC4C30004u, 0x81066404u});  // lis r6,0xCD00; lfsu f6,4(r3) (r3 is its base): still one
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0xC4060004u, 0x81066404u});  // lis r6,0xCD00; lfsu f0,4(r6): r6 = base + 4, still one
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x8D060000u, 0x81066404u});  // lis r6,0xCD00; lbzu r8,0(r6): r6 kept, still one
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3C00CD00u, 0x60000000u, 0x38606430u});  // lis r0,0xCD00; nop; li r3,0x6430 (zero, not r0): none
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3C00CD00u, 0x38000005u, 0x60006430u});  // lis r0,0xCD00; li r0,5; ori r0,r0,0x6430: none
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x7C6424AAu, 0x81066404u});  // lis r6,0xCD00; lswi r3,r4,4 (r3 only): still one
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x7CA444AAu, 0x81066404u});  // lis r6,0xCD00; lswi r5,r4,8 (r5 and r6): plain memory
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x85066404u});  // lis r6,0xCD00; lwzu r8,0x6404(r6): an update form reads it too
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x48000101u, 0x81066404u});  // lis r6,0xCD00; bl: the call may change r6 (fork #25)
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x4E800421u, 0x81066404u});  // lis r6,0xCD00; bctrl: the same
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x48000101u, 0x3CC0CD00u, 0x81066404u});  // a fresh lis after the call: one
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x429F0005u, 0x7CE802A6u, 0x81066404u});  // bcl 20,31,$+4; mflr r7: r6 kept, one
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x38C69C00u, 0x81066404u});  // lis r6,0xCD00; addi r6,r6,-0x6400; 0x6404(r6): 0xCD000004
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x38C6000Cu, 0x810663F8u});  // ...; addi r6,r6,12; lwz r8,0x63F8(r6): 0xCD006404
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x38C6FFFCu, 0x94C60004u, 0x81066400u});  // addi r6,r6,-4; stwu r6,4(r6); 0x6400(r6)
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x4E800020u, 0x81066404u});  // lis r6,0xCD00; blr; then the next function's 0x6404(r6)
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x48000008u, 0x60000000u, 0x81066404u, 0x4E800020u});  // b +8 over a word: still one
    EXPECT_TRUE(riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x48001000u, 0x81066404u});  // lis r6,0xCD00; b far away: the word after isn't its own
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
    code = bytes({0x3CC0CD00u, 0x4BFFFFFCu, 0x81066404u});  // b back: not followed, nor the word after
    EXPECT_TRUE(!riftwii::reads_gc_ports(code.data(), code.size()));
}

// KPAD's camera switch, read from KPADEnableDPD's code just after
// KPADDisableDPD's (Batman: The Brave and the Bold's pair).
static void TestKpadEnableDpd() {
    const auto setter = [](Asm& a, std::uint32_t value) {
        const std::uint32_t at = a.here();
        a.op(0x1C030688u);           // mulli r0,r3,1672
        a.op(0x3C60805Fu);           // lis r3,0x805F
        a.op(0x38800000u | value);   // li r4,value
        a.op(0x386371C8u);           // addi r3,r3,0x71C8
        a.op(0x7C630214u);           // add r3,r3,r0
        a.op(0x98830642u);           // stb r4,0x642(r3)
        a.blr();
        return at;
    };
    Asm a{0x80458FB0u, {}};
    setter(a, 0);
    a.op(0);  // the padding between them
    const std::uint32_t on = setter(a, 1);
    std::vector<std::uint8_t> code = a.bytes();
    std::vector<riftwii::CodeRange> text = {{a.base, code.data(), code.size()}};
    riftwii::KpadDpd k = riftwii::find_kpad_enable_dpd(text);
    EXPECT_EQ(k.enable, on);
    EXPECT_EQ(k.base, 0x805F71C8u);
    EXPECT_EQ(k.stride, 1672u);
    EXPECT_EQ(k.offset, 0x642u);
    // A negative displacement (stb's is signed) is kept signed.
    Asm neg{0x80458FB0u, {}};
    const auto setter_at = [](Asm& a, std::uint32_t value, std::uint32_t stb) {
        a.op(0x1C030688u);
        a.op(0x3C60805Fu);
        a.op(0x38800000u | value);
        a.op(0x386371C8u);
        a.op(0x7C630214u);
        a.op(stb);
        a.blr();
    };
    setter_at(neg, 0, 0x9883FFFCu);  // stb r4,-4(r3)
    setter_at(neg, 1, 0x9883FFFCu);
    code = neg.bytes();
    text = {{neg.base, code.data(), code.size()}};
    k = riftwii::find_kpad_enable_dpd(text);
    EXPECT_EQ(k.offset, 0xFFFFFFFCu);
    EXPECT_EQ(k.base + k.offset, 0x805F71C4u);
    // Without its Disable twin just before: not taken.
    Asm lone{0x80458FD0u, {}};
    setter(lone, 1);
    code = lone.bytes();
    text = {{lone.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_kpad_enable_dpd(text).enable, 0u);
    // Two pairs: not guessed.
    Asm two = a;
    setter(two, 0);
    setter(two, 1);
    code = two.bytes();
    text = {{two.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_kpad_enable_dpd(text).enable, 0u);
    // The pair split across touching entries of the code's view (a pack's
    // patch over one of its words, or over the padding): still found; a
    // gap in the middle of a setter is not (CodeRabbit, fork #23).
    code = a.bytes();
    for (std::size_t cut : {8u, 28u, 40u}) {
        text = {{a.base, code.data(), cut}, {a.base + static_cast<std::uint32_t>(cut), code.data() + cut, code.size() - cut}};
        EXPECT_EQ(riftwii::find_kpad_enable_dpd(text).enable, on);
    }
    text = {{a.base, code.data(), 40u}, {a.base + 44u, code.data() + 44, code.size() - 44}};
    EXPECT_EQ(riftwii::find_kpad_enable_dpd(text).enable, 0u);
}

static void TestRemotesIdleReset() {
    Asm a{0x80200000u, {}};
    a.blr();
    const std::uint32_t remotes = idle_reset_function(a, -0x6034, false);
    const std::uint32_t other = idle_reset_function(a, -0x6020, true);  // never called near WPADProbe
    // The lis form (LEGO Star Wars III's other reset): lis r3,hi; li r0,0; stw r0,lo(r3); li r3,1; blr.
    const std::uint32_t lis_form = a.here();
    a.op(0x3C60809Cu);
    a.op(0x38000000u);
    a.op(0x9003FB48u);
    a.op(0x38600001u);
    a.blr();
    const std::uint32_t probe = a.here();  // "WPADProbe", and the library's calls around it
    a.prologue();
    a.bl(remotes);
    a.op(0x60000000u);
    a.bl(remotes);
    a.blr();
    std::vector<std::uint8_t> code = a.bytes();
    std::vector<riftwii::CodeRange> text = {{a.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe), remotes);
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, 0), 0u);
    // A second reset called once near WPADProbe (the Reset button's in
    // Metroid: Other M and Punch-Out!!, the 2006 KPAD's in WarioWare: Smooth
    // Moves and Rayman Raving Rabbids): not the library's, so the one it
    // calls twice is still taken.
    Asm two = a;
    two.prologue();
    two.bl(lis_form);
    two.blr();
    code = two.bytes();
    text = {{two.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe), remotes);
    // The same with the once-called one an r13 reset right after the
    // library's (the 2006 shape: two resets 16 bytes apart).
    Asm kpad2006{0x80200000u, {}};
    kpad2006.blr();
    const std::uint32_t library_reset = idle_reset_function(kpad2006, -0x4F34, false);
    const std::uint32_t pointer_reset = idle_reset_function(kpad2006, -0x4F38, false);
    const std::uint32_t probe_2006 = kpad2006.here();
    kpad2006.prologue();
    kpad2006.bl(pointer_reset);
    kpad2006.op(0x60000000u);
    kpad2006.bl(library_reset);
    kpad2006.op(0x60000000u);
    kpad2006.bl(library_reset);
    kpad2006.blr();
    code = kpad2006.bytes();
    text = {{kpad2006.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe_2006), library_reset);
    // Two resets each called twice there: not guessed.
    Asm both = two;
    both.prologue();
    both.bl(lis_form);
    both.blr();
    code = both.bytes();
    text = {{both.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe), 0u);
    // A game helper of the reset's shape with two call sites of the game's
    // own in the window, beside the library's reset and a once-called one
    // (the Reset button's): the once-called one is left out, which leaves
    // two called twice, so still none (JackW6809 on #651: dropping the
    // once-called ones must not turn two candidates into a pick).
    Asm helper{0x80200000u, {}};
    helper.blr();
    const std::uint32_t helper_library = idle_reset_function(helper, -0x6034, false);
    const std::uint32_t helper_button = idle_reset_function(helper, -0x6038, false);
    const std::uint32_t helper_game = idle_reset_function(helper, -0x6040, false);
    const std::uint32_t probe_helper = helper.here();
    helper.prologue();
    helper.bl(helper_library);
    helper.op(0x60000000u);
    helper.bl(helper_library);
    helper.op(0x60000000u);
    helper.bl(helper_button);
    helper.blr();
    helper.prologue();  // the game's own function, still within 64 KiB
    helper.bl(helper_game);
    helper.op(0x60000000u);
    helper.bl(helper_game);
    helper.blr();
    code = helper.bytes();
    text = {{helper.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe_helper), 0u);
    // A once-called second reset alongside one the game also calls from far
    // away: neither is the library's, so none.
    Asm far_two{0x80200000u, {}};
    const std::uint32_t far_two_reset = idle_reset_function(far_two, -0x6034, false);
    const std::uint32_t far_two_once = idle_reset_function(far_two, -0x6038, false);
    const std::uint32_t probe5 = far_two.here();
    far_two.prologue();
    far_two.bl(far_two_reset);
    far_two.op(0x60000000u);
    far_two.bl(far_two_reset);
    far_two.op(0x60000000u);
    far_two.bl(far_two_once);
    far_two.blr();
    while (far_two.here() < probe5 + 0x10010) far_two.op(0x60000000u);
    far_two.bl(far_two_reset);
    code = far_two.bytes();
    text = {{far_two.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe5), 0u);
    // ... but the lis form alone is taken.
    Asm lis_only{0x80200000u, {}};
    const std::uint32_t lone = lis_only.here();
    lis_only.op(0x3C60809Cu);
    lis_only.op(0x38000000u);
    lis_only.op(0x9003FB48u);
    lis_only.op(0x38600001u);
    lis_only.blr();
    const std::uint32_t probe2 = lis_only.here();
    lis_only.prologue();
    lis_only.bl(lone);
    lis_only.op(0x60000000u);
    lis_only.bl(lone);  // the library's two calls, as in every dumped game
    lis_only.blr();
    code = lis_only.bytes();
    text = {{lis_only.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe2), lone);
    // The return value loaded before the store, the address in r4 (CodeRabbit
    // on #609): li r0,0; lis r4,hi; li r3,1; stw r0,lo(r4); blr. Taken; with
    // the address in r3 the same order would lose it, so not.
    for (const bool in_r3 : {false, true}) {
        Asm early{0x80200000u, {}};
        const std::uint32_t reset = early.here();
        early.op(0x38000000u);
        early.op(in_r3 ? 0x3C60809Cu : 0x3C80809Cu);
        early.op(0x38600001u);
        early.op(in_r3 ? 0x9003FB48u : 0x9004FB48u);
        early.blr();
        const std::uint32_t probe_early = early.here();
        early.prologue();
        early.bl(reset);
        early.op(0x60000000u);
        early.bl(reset);
        early.blr();
        code = early.bytes();
        text = {{early.base, code.data(), code.size()}};
        EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe_early), in_r3 ? 0u : reset);
    }
    // Called only once near WPADProbe: not the library's (CodeRabbit on #609).
    Asm once{0x80200000u, {}};
    const std::uint32_t once_reset = idle_reset_function(once, -0x6034, false);
    const std::uint32_t probe3 = once.here();
    once.prologue();
    once.bl(once_reset);
    once.blr();
    code = once.bytes();
    text = {{once.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe3), 0u);
    // Called twice near WPADProbe and also from the game's own code far
    // from it: a game helper of the same shape, not taken.
    Asm far{0x80200000u, {}};
    const std::uint32_t far_reset = idle_reset_function(far, -0x6034, false);
    const std::uint32_t probe4 = far.here();
    far.prologue();
    far.bl(far_reset);
    far.op(0x60000000u);
    far.bl(far_reset);
    far.blr();
    while (far.here() < probe4 + 0x10010) far.op(0x60000000u);
    far.bl(far_reset);  // the game's own call, out of WPAD's reach
    code = far.bytes();
    text = {{far.base, code.data(), code.size()}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe4), 0u);
    // The lis-form reset split across two touching ranges (a pack's patch
    // over its middle with the same bytes, as code_with_patches gives it):
    // still found (CodeRabbit on #610); with a gap between, not.
    code = lis_only.bytes();
    const std::uint32_t split = lone - lis_only.base + 8;  // after its first two words
    text = {{lis_only.base, code.data(), split}, {lis_only.base + split, code.data() + split, code.size() - split}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe2), lone);
    text = {{lis_only.base, code.data(), split}, {lis_only.base + split + 4, code.data() + split + 4, code.size() - split - 4}};
    EXPECT_EQ(riftwii::find_wii_remote_idle_reset(text, probe2), 0u);
    (void)other;
}

// A GameCube game's PADControlMotor: the command's low two bits ORed with
// 0x40 in the top half, then SISetCommand and SITransferCommands in a row.
static void gc_motor_function(Asm& a, std::uint32_t set_command, std::uint32_t transfer, bool second_call) {
    a.op(0x7C0802A6u);  // mflr r0
    a.op(0x90010004u);  // stw r0,4(r1)
    a.op(0x9421FFD8u);  // stwu r1,-40(r1)
    a.op(0x808D8CE0u);  // lwz r4,-29472(r13): the analog mode
    a.op(0x57C007BEu);  // clrlwi r0,r30,30
    a.op(0x387D0000u);  // addi r3,r29,0
    a.op(0x64840040u);  // oris r4,r4,0x40
    a.op(0x7C840378u);  // or r4,r4,r0
    a.bl(set_command);
    if (second_call) a.bl(transfer);
    else a.op(0x60000000u);
    a.op(0x80010034u);  // lwz r0,52(r1)
    a.op(0x38210028u);  // addi r1,r1,40
    a.op(0x7C0803A6u);  // mtlr r0
    a.blr();
}

static void TestGcPadMotorSearch() {
    constexpr std::uint32_t kSetCommand = 0x80004000u;
    constexpr std::uint32_t kTransfer = 0x80004040u;
    std::string error;
    std::uint32_t found = 0;

    Asm one{0x80200000u, {}};
    one.op(0x60000000u);
    one.blr();
    const std::uint32_t motor = one.here();
    gc_motor_function(one, kSetCommand, kTransfer, true);
    std::vector<std::uint8_t> code = one.bytes();
    std::vector<riftwii::CodeRange> text = {{one.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_gc_pad_motor(text, found, error));
    EXPECT_EQ(found, motor);

    // The same words with only one call after them: not the motor.
    Asm other{0x80200000u, {}};
    other.blr();
    gc_motor_function(other, kSetCommand, kTransfer, false);
    code = other.bytes();
    text = {{other.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_gc_pad_motor(text, found, error));
    EXPECT_EQ(found, 0u);
    EXPECT_TRUE(error.empty());

    // An early return inside it (a `blr` before the motor's words): the
    // word after that `blr` is no function's start, so nothing is hooked.
    Asm early{0x80200000u, {}};
    early.blr();
    early.op(0x7C0802A6u);  // mflr r0
    early.op(0x9421FFD8u);  // stwu r1,-40(r1)
    early.op(0x2C030000u);  // cmpwi r3,0
    early.blr();            // (a return the compiler kept in the middle)
    early.op(0x808D8CE0u);  // lwz r4,-29472(r13)
    early.op(0x57C007BEu);  // clrlwi r0,r30,30
    early.op(0x64840040u);  // oris r4,r4,0x40
    early.bl(kSetCommand);
    early.bl(kTransfer);
    early.blr();
    code = early.bytes();
    text = {{early.base, code.data(), code.size()}};
    EXPECT_TRUE(!riftwii::find_gc_pad_motor(text, found, error));
    EXPECT_EQ(found, 0u);

    EXPECT_TRUE(!error.empty());

    // A function that opens with stwu instead of mflr is a function too.
    Asm framed{0x80200000u, {}};
    framed.blr();
    const std::uint32_t framed_start = framed.here();
    framed.op(0x9421FFD8u);  // stwu r1,-40(r1)
    framed.op(0x7C0802A6u);  // mflr r0
    framed.op(0x90010030u);  // stw r0,48(r1)
    framed.op(0x808D8CE0u);  // lwz r4,-29472(r13)
    framed.op(0x57C007BEu);  // clrlwi r0,r30,30
    framed.op(0x64840040u);  // oris r4,r4,0x40
    framed.bl(kSetCommand);
    framed.bl(kTransfer);
    framed.blr();
    code = framed.bytes();
    text = {{framed.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_gc_pad_motor(text, found, error));
    EXPECT_EQ(found, framed_start);

    // A branch among the four words the replay slot copies (here the
    // fourth) is refused with the reason; the first word alone is not all.
    Asm branchy{0x80200000u, {}};
    branchy.blr();
    branchy.op(0x7C0802A6u);  // mflr r0
    branchy.op(0x90010004u);  // stw r0,4(r1)
    branchy.op(0x9421FFD8u);  // stwu r1,-40(r1)
    branchy.op(0x4182000Cu);  // beq +12
    branchy.op(0x57C007BEu);  // clrlwi r0,r30,30
    branchy.op(0x64840040u);  // oris r4,r4,0x40
    branchy.bl(kSetCommand);
    branchy.bl(kTransfer);
    branchy.blr();
    code = branchy.bytes();
    text = {{branchy.base, code.data(), code.size()}};
    EXPECT_TRUE(!riftwii::find_gc_pad_motor(text, found, error));
    EXPECT_EQ(found, 0u);
    EXPECT_TRUE(error.find("branch") != std::string::npos);

    // GCC's PADControlMotor (Sonic Riders Tournament Edition): its early
    // return's epilogue and blr come before the motor's words, then mflr r0
    // takes the link register mid-function. The start is the stwu after the
    // previous function's blr, not the word after the early blr.
    Asm gcc{0x80200000u, {}};
    gcc.blr();
    const std::uint32_t gcc_start = gcc.here();
    gcc.op(0x9421FFE8u);  // stwu r1,-24(r1)
    gcc.op(0x93E10014u);  // stw r31,20(r1)
    gcc.op(0x3BE00000u);  // li r31,0
    gcc.op(0x7FE9FB78u);  // mr r9,r31
    gcc.op(0x40820010u);  // bne +16 (to the mflr)
    gcc.op(0x83E10014u);  // lwz r31,20(r1)
    gcc.op(0x38210018u);  // addi r1,r1,24
    gcc.blr();            // the early return
    gcc.op(0x7C0802A6u);  // mflr r0
    gcc.op(0x93A1000Cu);  // stw r29,12(r1)
    gcc.op(0x57A407BEu);  // clrlwi r4,r29,30
    gcc.op(0x64840040u);  // oris r4,r4,0x40
    gcc.op(0x60840300u);  // ori r4,r4,0x300
    gcc.op(0x7FC3F378u);  // mr r3,r30
    gcc.bl(kSetCommand);
    gcc.bl(kTransfer);
    gcc.blr();
    code = gcc.bytes();
    text = {{gcc.base, code.data(), code.size()}};
    EXPECT_TRUE(riftwii::find_gc_pad_motor(text, found, error));
    EXPECT_EQ(found, gcc_start);

    // Two such functions: refused, not guessed.
    Asm twice{0x80200000u, {}};
    twice.blr();
    gc_motor_function(twice, kSetCommand, kTransfer, true);
    gc_motor_function(twice, kSetCommand, kTransfer, true);
    code = twice.bytes();
    text = {{twice.base, code.data(), code.size()}};
    EXPECT_FALSE(riftwii::find_gc_pad_motor(text, found, error));
    EXPECT_TRUE(error.find("PADControlMotor") != std::string::npos);
}

// A self-authored SIGetStatus-shaped function with a different register
// allocation and a cache whose signed low half requires a high-half carry.
static void si_status_function(Asm& code, std::uint32_t cache, bool wii) {
    code.prologue();
    code.op(0x3D200000u | (wii ? 0xCD00u : 0xCC00u));  // lis r9,MMIO
    code.op(0x21430003u);  // subfic r10,r3,3
    code.op(0x81696438u);  // lwz r11,0x6438(r9)
    code.op(0x554A1838u);  // slwi r10,r10,3
    code.op(0x7D6B5430u);  // srw r11,r11,r10
    code.op(0x55600739u);  // rlwinm. r0,r11,0,28,28
    code.op(0x41820028u);  // beq past update
    code.op(0x3D800000u | ((cache + 0x8000u) >> 16));  // lis r12,ha(cache)
    code.op(0x5469103Au);  // slwi r9,r3,2
    code.op(0x398C0000u | (cache & 0xFFFFu));  // addi r12,r12,lo(cache)
    code.op(0x7D8C4A14u);  // add r12,r12,r9
    code.op(0x812C0000u);  // lwz r9,0(r12)
    code.op(0x55200631u);  // rlwinm. r0,r9,0,24,24
    code.op(0x4082000Cu);  // bne past store
    code.op(0x39200008u);  // li r9,8
    code.op(0x912C0000u);  // stw r9,0(r12)
    code.blr();
}

static void TestGcSiTypeCacheSearch() {
    constexpr std::uint32_t kCache = 0x8034ABC0u;
    for (const bool wii : {false, true}) {
        Asm code{0x80004000u, {}};
        code.bl(code.base + 12);
        code.bl(code.base + 12);  // repeated calls to one table agree
        code.blr();
        si_status_function(code, kCache, wii);
        const auto find = [&](const Asm& input) {
            const auto bytes = input.bytes();
            return riftwii::find_gc_si_type_cache({{input.base, bytes.data(), bytes.size()}}, input.base);
        };
        EXPECT_EQ(find(code), kCache);
        // Neither a different hardware block, a mismatched channel
        // index, a different error bit nor an incomplete update qualifies.
        for (unsigned index : {2u, 3u, 4u, 5u, 6u, 7u, 8u, 10u, 12u, 13u, 14u, 15u, 16u, 17u}) {
            Asm changed = code;
            changed.words[3 + index] ^= 4u;
            EXPECT_EQ(find(changed), 0u);
        }
        Asm truncated = code;
        truncated.words.resize(truncated.words.size() - 2);
        EXPECT_EQ(find(truncated), 0u);
        Asm unrelated = code;
        unrelated.words[0] = 0x60000000u;
        unrelated.words[1] = 0x60000000u;
        EXPECT_EQ(find(unrelated), 0u);
        Asm invalid = code;
        invalid.words[3 + 7] = 0x3D80CD00u;  // hardware address in place of RAM
        EXPECT_EQ(find(invalid), 0u);
        Asm conflict = code;
        const std::uint32_t second = conflict.here();
        si_status_function(conflict, kCache + 16, wii);
        conflict.words[1] = 0x48000001u | ((second - (conflict.base + 4)) & 0x03FFFFFCu);
        EXPECT_EQ(find(conflict), 0u);
    }
    EXPECT_EQ(riftwii::find_gc_si_type_cache({}, 0), 0u);
}

// A self-authored SIProbe: SIDecodeType(SIGetType(chan)) in a small
// frame, with the prologue and epilogue orders the two compilers use.
static void si_probe_function(Asm& code, std::uint32_t get_type, std::uint32_t decode, bool older) {
    if (older) {
        code.op(0x7C0802A6u);  // mflr r0
        code.op(0x90010004u);  // stw r0,4(r1)
        code.op(0x9421FFF8u);  // stwu r1,-8(r1)
    } else {
        code.op(0x9421FFF0u);  // stwu r1,-16(r1)
        code.op(0x7C0802A6u);  // mflr r0
        code.op(0x90010014u);  // stw r0,20(r1)
    }
    code.bl(get_type);
    code.bl(decode);
    if (older) {
        code.op(0x8001000Cu);  // lwz r0,12(r1)
        code.op(0x38210008u);  // addi r1,r1,8
        code.op(0x7C0803A6u);  // mtlr r0
    } else {
        code.op(0x80010014u);  // lwz r0,20(r1)
        code.op(0x7C0803A6u);  // mtlr r0
        code.op(0x38210010u);  // addi r1,r1,16
    }
    code.blr();
}

// SIProbe with a pack's PADRead in its memory patches: found in the game's
// code even with a patch inside it that writes the same bytes, and not
// once a patch changes it. And an unsure PADControlMotor in the patches
// doesn't keep the game's own PADRead from being searched.
static void TestPatchedSiProbeAndMotor() {
    Asm game{0x80004000u, {}};
    const std::uint32_t get_type = game.here();
    game.op(0x38600008u);  // li r3,8
    game.blr();
    const std::uint32_t decode = game.here();
    game.op(0x38600008u);  // li r3,8
    game.blr();
    game.op(0x3C608B10u);  // lis r3,0x8B10
    game.blr();
    const std::uint32_t probe = game.here();
    si_probe_function(game, get_type, decode, false);
    const std::vector<std::uint8_t> game_code = game.bytes();
    const std::vector<riftwii::CodeRange> text = {{game.base, game_code.data(), game_code.size()}};

    Asm pack{0x80001800u, {}};
    const std::uint32_t pack_read = pack.here();
    pack.bl(get_type);
    pack.blr();
    LoadedRam loaded;
    loaded.put(game.base, game_code);
    std::string error;
    // (The patch lists outlive the ranges: they point into them.)
    const std::uint32_t inside_probe = probe + 12;  // its first bl
    const std::vector<std::uint8_t> same(game_code.begin() + (inside_probe - game.base),
                                         game_code.begin() + (inside_probe - game.base) + 4);
    const std::vector<riftwii::MemoryPatch> same_bytes = {PlainPatch(0x1800, pack.bytes()), PlainPatch(inside_probe, same)};
    riftwii::PatchedCode patched;
    EXPECT_TRUE(patched.build(same_bytes, loaded, error));
    EXPECT_EQ(riftwii::find_gc_si_probe_with_patches(text, patched.ranges(), pack_read), probe);
    const std::vector<riftwii::MemoryPatch> changed = {PlainPatch(0x1800, pack.bytes()),
                                                       PlainPatch(inside_probe, {0x60, 0x00, 0x00, 0x00})};
    EXPECT_TRUE(patched.build(changed, loaded, error));
    EXPECT_EQ(riftwii::find_gc_si_probe_with_patches(text, patched.ranges(), pack_read), 0u);

    // Thousands of one-word patches over the game's code (each writing the
    // same bytes): SIProbe is still found, read across all those pieces.
    std::vector<riftwii::MemoryPatch> many = {PlainPatch(0x1800, pack.bytes())};
    for (std::uint32_t at = game.base; at + 4 <= game.base + game_code.size(); at += 8) {
        const std::size_t off = at - game.base;
        many.push_back(PlainPatch(at, std::vector<std::uint8_t>(game_code.begin() + off, game_code.begin() + off + 4)));
    }
    for (std::uint32_t k = 0; k < 3000; ++k) many.push_back(PlainPatch(0x80100000u + 8 * k, {0, 0, 0, 0}));
    EXPECT_TRUE(patched.build(many, loaded, error));
    EXPECT_EQ(riftwii::find_gc_si_probe_with_patches(text, patched.ranges(), pack_read), probe);

    // Two PADControlMotor shapes in the patches, no PADRead there: the
    // game's own PADRead is still found.
    constexpr std::uint32_t kMemset = 0x80004000u;
    Asm game2{0x80200000u, {}};
    const std::uint32_t game_read = game2.here();
    game2.prologue();
    for (unsigned k = 0; k < 4; ++k) game2.pad_error(27, 19, kMemset);
    game2.blr();
    const std::vector<std::uint8_t> game2_code = game2.bytes();
    const std::vector<riftwii::CodeRange> text2 = {{game2.base, game2_code.data(), game2_code.size()}};
    Asm motors{0x80001800u, {}};
    for (unsigned f = 0; f < 2; ++f) {
        motors.prologue();
        motors.motor_body();
        motors.blr();
    }
    const std::vector<riftwii::MemoryPatch> two_motors = {PlainPatch(0x1800, motors.bytes())};
    EXPECT_TRUE(patched.build(two_motors, loaded, error));
    riftwii::PadSymbols pad;
    bool from_patch = true;
    EXPECT_TRUE(riftwii::find_pad_symbols_with_patches(text2, patched.ranges(), pad, from_patch, error));
    EXPECT_FALSE(from_patch);
    EXPECT_EQ(pad.read, game_read);
}

static void TestGcSiProbeSearch() {
    for (const bool older : {true, false}) {
        // PADRead calls SIGetType and something else; SIDecodeType returns
        // early several times before it gives the WaveBird's type.
        Asm code{0x80004000u, {}};
        const std::uint32_t pad_read = code.here();
        code.bl(pad_read + 12);
        code.bl(pad_read + 20);
        code.blr();
        const std::uint32_t get_type = code.here();
        code.op(0x38600008u);  // li r3,8
        code.blr();
        code.blr();  // PADRead's other call
        const std::uint32_t decode = code.here();
        code.op(0x38600008u);  // li r3,8
        code.blr();
        code.op(0x3C608B10u);  // lis r3,0x8B10
        code.blr();
        const std::uint32_t no_wavebird = code.here();
        code.op(0x3C600900u);  // lis r3,0x0900
        code.blr();
        const std::uint32_t probe = code.here();
        si_probe_function(code, get_type, decode, older);
        const auto find = [&](const Asm& input, std::uint32_t pad) {
            const auto bytes = input.bytes();
            return riftwii::find_gc_si_probe({{input.base, bytes.data(), bytes.size()}}, pad);
        };
        EXPECT_EQ(find(code, pad_read), probe);
        EXPECT_EQ(find(code, 0), 0u);
        // A wrapper whose first call PADRead does not make, or whose second
        // never gives a WaveBird's type, is not SIProbe.
        Asm not_get_type = code;
        si_probe_function(not_get_type, decode, decode, older);
        EXPECT_EQ(find(not_get_type, pad_read), probe);
        Asm wrong_first = code;
        wrong_first.words.resize((probe - code.base) / 4);
        si_probe_function(wrong_first, no_wavebird, decode, older);
        EXPECT_EQ(find(wrong_first, pad_read), 0u);
        Asm wrong_second = code;
        wrong_second.words.resize((probe - code.base) / 4);
        si_probe_function(wrong_second, get_type, no_wavebird, older);
        EXPECT_EQ(find(wrong_second, pad_read), 0u);
        // Two candidates: nothing is hooked rather than the wrong one.
        Asm twice = code;
        si_probe_function(twice, get_type, decode, !older);
        EXPECT_EQ(find(twice, pad_read), 0u);
        // Anything but lwz r0 after the two calls is not the small shape.
        Asm bigger = code;
        bigger.words[(probe - code.base) / 4 + 5] = 0x93E1000Cu;  // stw r31,12(r1)
        EXPECT_EQ(find(bigger, pad_read), 0u);
    }
}

// The SDK's SamplingHandler as a compiler lays it out (self-authored): a
// frame of `frame` bytes, the callback tested, `context_calls` calls given
// the frame's context, then the callback through LR or CTR.
static void sampling_handler(Asm& code, std::uint32_t frame, unsigned context_calls, bool through_ctr) {
    const std::uint32_t clear_context = code.base + 0x1000;
    const std::uint32_t set_context = code.base + 0x1100;
    code.op(0x7C0802A6u);                                   // mflr r0
    code.op(0x90010004u);                                   // stw r0,4(r1)
    code.op(0x94210000u | ((0x10000u - frame) & 0xFFFFu));  // stwu r1,-frame(r1)
    code.op(0x93E10000u | (frame - 4));                     // stw r31,frame-4(r1)
    code.op(0x3BE40000u);                                   // addi r31,r4,0
    code.op(0x800D9000u);                                   // lwz r0,-0x7000(r13)
    code.op(0x28000000u);                                   // cmplwi r0,0
    code.op(0x41820030u);                                   // beq past the call
    for (unsigned i = 0; i < context_calls; ++i) {
        code.op(0x38610010u);  // addi r3,r1,16
        code.bl(i == 0 ? clear_context : set_context);
    }
    code.op(0x818D9000u);                              // lwz r12,-0x7000(r13)
    code.op(through_ctr ? 0x7D8903A6u : 0x7D8803A6u);  // mtctr r12 / mtlr r12
    code.op(through_ctr ? 0x4E800421u : 0x4E800021u);  // bctrl / blrl
    code.op(0x38610010u);                              // addi r3,r1,16
    code.bl(clear_context);
    code.op(0x7FE3FB78u);  // mr r3,r31
    code.bl(set_context);
    for (unsigned i = 0; i < 8; ++i) code.op(0x60000000u);  // nop: the epilogue's room
    code.blr();
}

// PADSetSamplingCallback's registration: the handler's address into r3.
static void take_address(Asm& code, std::uint32_t target) {
    code.op(0x3C600000u | (((target + 0x8000u) >> 16) & 0xFFFFu));  // lis r3,ha
    code.op(0x38630000u | (target & 0xFFFFu));                      // addi r3,r3,lo
    code.blr();
}

static void TestGcPadSamplingSearch() {
    const auto find = [](const Asm& input) {
        const auto bytes = input.bytes();
        return riftwii::find_gc_pad_sampling({{input.base, bytes.data(), bytes.size()}});
    };
    // At 0x80008000 the low half reads as negative: lis takes the adjusted high half.
    for (const bool through_ctr : {false, true}) {
        Asm code{0x80008000u, {}};
        const std::uint32_t handler = code.here();
        sampling_handler(code, 0x2E0, 2, through_ctr);
        take_address(code, handler);
        EXPECT_EQ(find(code), handler);
    }
    // Its address never taken: nothing registers it, so not SamplingHandler.
    Asm unregistered{0x80008000u, {}};
    sampling_handler(unregistered, 0x2E0, 2, false);
    EXPECT_EQ(find(unregistered), 0u);
    // A frame too small for an OSContext, or one context call only.
    Asm small{0x80008000u, {}};
    sampling_handler(small, 0x100, 2, false);
    take_address(small, small.base);
    EXPECT_EQ(find(small), 0u);
    Asm one_call{0x80008000u, {}};
    sampling_handler(one_call, 0x2E0, 1, false);
    take_address(one_call, one_call.base);
    EXPECT_EQ(find(one_call), 0u);
    // Two candidates: none is called rather than the wrong one.
    Asm twice{0x80008000u, {}};
    sampling_handler(twice, 0x2E0, 2, false);
    const std::uint32_t second = twice.here();
    sampling_handler(twice, 0x2E0, 2, true);
    take_address(twice, twice.base);
    take_address(twice, second);
    EXPECT_EQ(find(twice), 0u);
}

// The three layouts of the SDK's SamplingHandler that compilers produce
// (self-authored, with RiftWii's own frame sizes, small-data offsets, call
// targets and addresses; no game's words): the interrupted context kept in
// r31 and the callback through LR; kept on the stack; and the frame made
// before mflr, a signed zero test, the context at 8 and the callback
// through CTR (the variant found in Need for Speed ProStreet that the old
// finder missed).
enum class SamplingLayout { KeptInR31, KeptOnStack, FrameFirst };

static std::vector<std::uint32_t> sampling_layout(std::uint32_t base, SamplingLayout layout) {
    Asm code{base, {}};
    const std::uint32_t frame = layout == SamplingLayout::KeptOnStack ? 0x2E8u : 0x2F0u;
    const std::uint16_t slot = 0x85F0;  // the callback's small-data slot, -0x7A10(r13)
    const std::uint32_t context = layout == SamplingLayout::FrameFirst ? 8u : 16u;
    const std::uint32_t clear_context = base + 0x2400;
    const std::uint32_t set_context = base + 0x2380;
    const std::uint32_t stwu = 0x94210000u | ((0x10000u - frame) & 0xFFFFu);  // stwu r1,-frame(r1)
    if (layout == SamplingLayout::FrameFirst) {
        code.op(stwu);
        code.op(0x7C0802A6u);                 // mflr r0
        code.op(0x90010000u | (frame + 4));  // stw r0,frame+4(r1)
    } else {
        code.op(0x7C0802A6u);  // mflr r0
        code.op(0x90010004u);  // stw r0,4(r1)
        code.op(stwu);
    }
    if (layout == SamplingLayout::KeptOnStack) {
        code.op(0x9081000Cu);  // stw r4,12(r1)
    } else {
        code.op(0x93E10000u | (frame - 4));                                        // stw r31,frame-4(r1)
        code.op(layout == SamplingLayout::FrameFirst ? 0x7C9F2378u : 0x3BE40000u);  // mr r31,r4 / addi r31,r4,0
    }
    code.op(0x800D0000u | slot);                                                // lwz r0,slot(r13)
    code.op(layout == SamplingLayout::FrameFirst ? 0x2C000000u : 0x28000000u);  // cmpwi / cmplwi r0,0
    code.op(0x41820030u);                                                       // beq past the call
    code.op(0x38610000u | context);  // addi r3,r1,context
    code.bl(clear_context);
    code.op(0x38610000u | context);
    code.bl(set_context);
    code.op(0x818D0000u | slot);  // lwz r12,slot(r13)
    const bool ctr = layout == SamplingLayout::FrameFirst;
    code.op(ctr ? 0x7D8903A6u : 0x7D8803A6u);  // mtctr r12 / mtlr r12
    code.op(ctr ? 0x4E800421u : 0x4E800021u);  // bctrl / blrl
    code.op(0x38610000u | context);
    code.bl(clear_context);
    code.op(layout == SamplingLayout::KeptOnStack ? 0x8061000Cu : 0x7FE3FB78u);  // lwz r3,12(r1) / mr r3,r31
    code.bl(set_context);
    code.op(0x80010000u | (frame + 4));  // lwz r0,frame+4(r1)
    if (layout != SamplingLayout::KeptOnStack) code.op(0x83E10000u | (frame - 4));  // lwz r31,frame-4(r1)
    if (layout == SamplingLayout::FrameFirst) {
        code.op(0x7C0803A6u);            // mtlr r0
        code.op(0x38210000u | frame);  // addi r1,r1,frame
    } else {
        code.op(0x38210000u | frame);
        code.op(0x7C0803A6u);
    }
    code.blr();
    // The next function's first words, which the finder must not need.
    code.op(0x7C0802A6u);
    code.op(0x90010004u);
    return code.words;
}

static void TestGcPadSamplingLayouts() {
    struct Fixture {
        std::uint32_t address;
        std::size_t callback_word;
        std::vector<std::uint32_t> words;
    };
    const Fixture fixtures[] = {
        {0x80214A40u, 5, sampling_layout(0x80214A40u, SamplingLayout::KeptInR31)},
        {0x8001C2E0u, 5, sampling_layout(0x8001C2E0u, SamplingLayout::KeptInR31)},
        {0x80652B10u, 4, sampling_layout(0x80652B10u, SamplingLayout::KeptOnStack)},
        {0x80498E20u, 5, sampling_layout(0x80498E20u, SamplingLayout::FrameFirst)},
    };
    const auto find = [](const Asm& input) {
        const auto bytes = input.bytes();
        return riftwii::find_gc_pad_sampling({{input.base, bytes.data(), bytes.size()}});
    };
    for (const Fixture& fixture : fixtures) {
        Asm code{fixture.address, fixture.words};
        take_address(code, fixture.address);
        EXPECT_EQ(find(code), fixture.address);
        Asm unregistered{fixture.address, fixture.words};
        EXPECT_EQ(find(unregistered), 0u);

        // Registration may be in another section. Do not require bytes
        // past the handler's return, or borrow them from the next section.
        Asm function{fixture.address, fixture.words};
        const auto end = std::find(function.words.begin(), function.words.end(), 0x4E800020u);
        function.words.erase(end + 1, function.words.end());
        const auto function_bytes = function.bytes();
        Asm registration{fixture.address + 0x100, {}};
        take_address(registration, fixture.address);
        const auto registration_bytes = registration.bytes();
        EXPECT_EQ(riftwii::find_gc_pad_sampling({
                      {function.base, function_bytes.data(), function_bytes.size()},
                      {registration.base, registration_bytes.data(), registration_bytes.size()}}),
                  fixture.address);

        const bool frame_first = fixture.words[0] != 0x7C0802A6u;
        const std::size_t test = fixture.callback_word;
        // Do not relax the callback slot, its zero test, the context's
        // location, the indirect call or the repeated clear/set pair.
        for (const std::size_t index : {test - 1, test + 1, test + 2, test + 5, test + 7,
                                        test + 8, test + 9, test + 10, test + 11, test + 12, test + 13}) {
            Asm changed = code;
            changed.words[index] ^= 4u;
            EXPECT_EQ(find(changed), 0u);
        }
        Asm small = code;
        small.words[frame_first ? 0 : 2] = 0x9421FF00u;
        EXPECT_EQ(find(small), 0u);
        Asm truncated{fixture.address, fixture.words};
        truncated.words.resize(test + 13);
        take_address(truncated, fixture.address);
        EXPECT_EQ(find(truncated), 0u);
        if (frame_first) {
            // The mflr one word into the function is not a callable entry.
            Asm inside{fixture.address, fixture.words};
            take_address(inside, fixture.address + 4);
            EXPECT_EQ(find(inside), 0u);
        }
    }
}

// Self-authored disabled-port block, with a shifted channel mask and
// register allocation distinct from F-Zero's executable.
static void pad_enabled_block(Asm& code, std::int16_t offset) {
    code.op(0x3D408000u);  // lis r10,0x8000
    code.op(0x7D494C30u);  // srw r9,r10,r9
    code.op(0x80AD0000u | static_cast<std::uint16_t>(offset));  // lwz r5,d(r13)
    code.op(0x7CA54839u);  // and. r5,r5,r9
    code.op(0x40820020u);
    code.op(0x38C0FFFFu);  // li r6,-1
    code.op(0x98DE000Au);  // stb r6,10(r30)
    code.op(0x387E0000u);  // addi r3,r30,0
    code.op(0x38800000u);
    code.op(0x38A0000Au);
    code.bl(code.base + 0x500);
}

static void TestGcPadEnabledSearch() {
    const auto find = [](const Asm& input) {
        const auto bytes = input.bytes();
        return riftwii::find_gc_pad_enabled_offset({{input.base, bytes.data(), bytes.size()}}, input.base);
    };
    for (const std::int16_t offset : {-0x7134, 0x1234}) {
        Asm code{0x80004000u, {}};
        pad_enabled_block(code, offset);
        code.blr();
        EXPECT_EQ(find(code), static_cast<std::int32_t>(offset));
        for (unsigned index = 0; index < 11; ++index) {
            Asm changed = code;
            std::uint32_t changed_field = 4u;
            if (index == 2) changed_field = 0x10000u;
            if (index == 10) changed_field = 1u;
            changed.words[index] ^= changed_field;
            EXPECT_EQ(find(changed), 0);
        }
        Asm truncated = code;
        truncated.words.resize(9);
        EXPECT_EQ(find(truncated), 0);
        Asm conflict = code;
        conflict.words.pop_back();
        pad_enabled_block(conflict, offset + 4);
        conflict.blr();
        EXPECT_EQ(find(conflict), 0);
    }
    for (const std::int16_t offset : {0, 3}) {
        Asm invalid{0x80004000u, {}};
        pad_enabled_block(invalid, offset);
        invalid.blr();
        EXPECT_EQ(find(invalid), 0);
    }
    EXPECT_EQ(riftwii::find_gc_pad_enabled_offset({}, 0), 0);
}

int main() {
    EXPECT_EQ(sizeof(gcad) % 4, 0u);
    EXPECT_EQ(offsetof(gcad, setup_in) % 32, 0u);
    EXPECT_EQ(offsetof(gcad, in_data) % 32, 0u);
    EXPECT_EQ(offsetof(gcad, out_data) % 32, 0u);
    EXPECT_EQ(offsetof(gcad, env) % 32, 0u);
    TestHelpers();
    TestPadMoved();
    TestV5();
    TestRumbleNeedsGrayPlug();
    TestRumbleFollowsMovedPort();
    TestCalibrationApplied();
    TestV5OwnedElsewhere();
    TestV5AlreadyResumed();
    TestV5SetProtocolRefused();
    TestV5KnownDevice();
    TestTwoAdapters(5);
    TestTwoAdapters(4);
    TestV4();
    TestOriginAtRest();
    TestNoAdapter();
    TestRumbleDisconnect();
    TestTransferErrorRelinks();
    TestListErrorRetries();
    TestPadSearch();
    TestPadSearchInPatches();
    TestPadSearchInPatchesDimming();
    TestIsPadRead();
    TestPatchedCodeRanges();
    TestPatchedSiProbeAndMotor();
    TestPackPadRead();
    TestIdleResetSearch();
    TestRemotesIdleReset();
    TestKpadEnableDpd();
    TestKpadDpdSwitch();
    TestReadsGcPorts();
    TestGcPadMotorSearch();
    TestGcSiTypeCacheSearch();
    TestGcSiProbeSearch();
    TestGcPadSamplingSearch();
    TestGcPadSamplingLayouts();
    TestGcPadEnabledSearch();
    if (g_failures == 0) std::cout << "gcad tests passed" << std::endl;
    return g_failures == 0 ? 0 : 1;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/hidconfig.hpp"
#include "rtgcad.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
#include "riftwii/gccrash.hpp"

namespace {

unsigned failures = 0;
#define CHECK(condition) do { if (!(condition)) { std::cerr << __LINE__ << ": " #condition "\n"; ++failures; } } while (0)

// These are test fixtures written for RiftWii, not upstream config files.
std::string Config(const std::string& extra = {}) {
    return "[Test pad]\nVID=1234\nPID=5678\nPolltype=1\nDigitalLR=1\n"
           "A=0,01\nB=0,02\nX=0,04\nY=0,08\nZ=0,10\nS=0,20\nPower=0,40\n"
           "L=1,01\nR=1,02\nZL=1,04\nLeft=2,01\nDown=2,02\nRight=2,04\nUp=2,08\n"
           "StickX=3,08,100\nStickY=4,08,100\nCStickX=5\nCStickY=6\n" + extra;
}

// The packed layouts the driver uses (#506), made from the tests' mappings.
struct Packed {
    alignas(4) std::uint8_t bytes[RTHID_LAYOUT_MAX] = {};
    const rthid_layout* get() const { return reinterpret_cast<const rthid_layout*>(bytes); }
};

bool Pack(const rthid_mapping& mapping, Packed& out) {
    return rthid_pack(&mapping, reinterpret_cast<rthid_layout*>(out.bytes), sizeof(out.bytes)) != 0;
}

// As rthid_decode did on a mapping: a mapping that doesn't pass decodes to nothing.
int Decode(const rthid_mapping& mapping, const std::uint8_t* report, std::uint32_t bytes, gcad_pad* out) {
    Packed packed;
    return Pack(mapping, packed) ? rthid_decode(packed.get(), report, bytes, out) : 0;
}

// The catalog holding `mapping` alone.
void SetOnly(rthid_catalog& catalog, const rthid_mapping& mapping) {
    Packed packed;
    catalog.count = 0;
    catalog.layout_bytes = 0;
    CHECK(Pack(mapping, packed) && rthid_catalog_add(&catalog, packed.get()));
}

// The catalog holding the built-in Switch Pro Controller layout alone.
void SwitchOnly(rthid_catalog& catalog) {
    rthid_mapping mapping{};
    gcad_switch_mapping(&mapping);
    SetOnly(catalog, mapping);
}

rthid_mapping Parse(const std::string& text) {
    rthid_mapping mapping{};
    std::string error;
    const bool valid = riftwii::parse_hid_config(text, mapping, error);
    if (!valid) std::cerr << error << '\n';
    CHECK(valid);
    CHECK(rthid_valid(&mapping));
    return mapping;
}

void Reject(const std::string& text) {
    rthid_mapping mapping{};
    mapping.vid = 0xFFFF;
    std::string error;
    CHECK(!riftwii::parse_hid_config(text, mapping, error));
    CHECK(!error.empty());
    CHECK(mapping.vid == 0);
}

void ParserAndReports() {
    const auto mapping = Parse(Config("# comment\r\nMultiIn=0\n"));
    CHECK(mapping.report_bytes == 7);
    CHECK(mapping.axes[0].deadzone == 8);
    CHECK(mapping.axes[0].scale == 1066); // decimal radius, hex deadzone
    std::array<std::uint8_t, RTHID_REPORT_MAX> report{};
    report[0] = 0x3F;
    report[1] = 3;
    report[2] = 9;
    report[3] = 128;
    report[4] = 127;
    report[5] = 128;
    report[6] = 127;
    gcad_pad pad{};
    CHECK(Decode(mapping, report.data(), 7, &pad));
    CHECK(pad.buttons == (GCAD_PAD_A | GCAD_PAD_B | GCAD_PAD_X | GCAD_PAD_Y | GCAD_PAD_Z |
                          GCAD_PAD_START | GCAD_PAD_L | GCAD_PAD_R | GCAD_PAD_LEFT | GCAD_PAD_UP));
    CHECK(pad.trigger_l == 255 && pad.trigger_r == 255);
    CHECK(pad.stick_x == 0 && pad.stick_y == 0);
    CHECK(pad.substick_x == 0 && pad.substick_y == 0);
    CHECK(pad.wireless == 1);
    report[1] = 7;
    report[3] = 255;
    report[4] = 0;
    CHECK(Decode(mapping, report.data(), 7, &pad));
    CHECK(!(pad.buttons & (GCAD_PAD_L | GCAD_PAD_R)));
    CHECK(pad.trigger_l == 127 && pad.trigger_r == 127);
    CHECK(pad.stick_x == 126 && pad.stick_y == 126);
    report[3] = 136;
    report[4] = 119;
    CHECK(Decode(mapping, report.data(), 7, &pad));
    CHECK(pad.stick_x == 0 && pad.stick_y == 0);
    CHECK(!Decode(mapping, report.data(), 6, &pad));
    CHECK(!Decode(mapping, report.data(), RTHID_REPORT_MAX + 1, &pad));

    auto analog_text = Config("LAnalog=7\nRAnalog=8\n");
    analog_text.replace(analog_text.find("DigitalLR=1"), 11, "DigitalLR=2");
    analog_text.replace(analog_text.find("L=1,01"), 6, "L=7,F0");
    analog_text.replace(analog_text.find("R=1,02"), 6, "R=8,F0");
    const auto analog = Parse(analog_text);
    report[7] = 239;
    report[8] = 240;
    CHECK(Decode(analog, report.data(), 9, &pad));
    CHECK(!(pad.buttons & GCAD_PAD_L) && (pad.buttons & GCAD_PAD_R));
    CHECK(pad.trigger_l == 236 && pad.trigger_r == 237);
    report[7] = 26;
    report[8] = 255;
    CHECK(Decode(analog, report.data(), 9, &pad));
    CHECK(pad.trigger_l == 0 && pad.trigger_r == 254);

    const auto hat = Parse("VID=1234\nPID=5678\nPolltype=1\nDPAD=1\n"
                           "Up=0,00\nRightUp=0,01\nRight=0,02\nDownRight=0,03\n"
                           "Down=0,04\nDownLeft=0,05\nLeft=0,06\nUpLeft=0,07\n");
    const std::array<std::uint16_t, 9> directions = {
        GCAD_PAD_UP, GCAD_PAD_UP | GCAD_PAD_RIGHT, GCAD_PAD_RIGHT,
        GCAD_PAD_RIGHT | GCAD_PAD_DOWN, GCAD_PAD_DOWN, GCAD_PAD_DOWN | GCAD_PAD_LEFT,
        GCAD_PAD_LEFT, GCAD_PAD_LEFT | GCAD_PAD_UP, 0
    };
    for (unsigned i = 0; i < directions.size(); ++i) {
        report[0] = static_cast<std::uint8_t>(i | 0xA0);
        CHECK(Decode(hat, report.data(), 1, &pad));
        CHECK(pad.buttons == directions[i]);
    }
    const auto filtered = Parse(Config("MultiIn=1\nMultiInValue=AA\n"));
    report[0] = 0xAB;
    CHECK(!Decode(filtered, report.data(), 7, &pad));
    report[0] = 0xAA;
    CHECK(Decode(filtered, report.data(), 7, &pad));
    const auto rumble = Parse(Config("Rumble=1\nRumbleType=1\nRumbleDataLen=4\n"
                                     "RumbleDataOn=1,2,3,4\nRumbleDataOff=0,0,0,0\n"
                                     "RumbleTransferLen=2\nRumbleTransfers=2\n"));
    CHECK(rumble.rumble_on[3] == 4);
    CHECK(rumble.rumble_count == 2);
    Reject(Config("A=0,02\n"));
    Reject(Config("Unknown=1\n"));
    Reject(Config("MultiIn=4\n"));
    Reject(Config("Polltype=0\n"));
    Reject(Config("LAnalog=80\n"));
    Reject(Config("Rumble=1\nRumbleDataLen=81\n"));
    Reject(Config("Rumble=1\nRumbleDataLen=2\nRumbleDataOn=1,2,3\nRumbleDataOff=0,0\n"));
    Reject(Config("RumbleDataLen=1\n"));
    Reject(Config("[Second pad]\n"));
    Reject("VID=10000\nPID=1\nPolltype=1\n");
    Reject("VID=1\nPID=1\nPolltype=1\nA=0,100\n");
    Reject("VID=1\nPID=1\nPolltype=1\nA=0,1,2\n");
    Reject("VID=1\nPID=1\nPolltype=1\nStickX=0,80\n");
    Reject("VID=1\nPID=1\nPolltype=1\nStickX=0,0,-1\n");
    Reject("VID=1\nPID=1\nPolltype=1\nStickX=0,0,1001\n");
    Reject("VID=1\nPID=1\nPolltype=1\nStickX=0,0,\n");
    CHECK(Parse("VID=1\nPID=1\nPolltype=1\nDPAD=1\n").dpad_mask == 15);
    Reject("VID=1\nPID=1\nPolltype=1\nDPAD=\n");
    Reject(std::string(8193, '#'));
    Reject(std::string("VID=1\0PID=1", 11));
    Reject("VID=FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF\nPID=1\nPolltype=1\n");

    // Validate the binary boundary again inside the runtime, including
    // offsets in unused fields and the multiplication for rumble lengths.
    auto bad = mapping;
    bad.buttons[RTHID_POWER].offset = 128;
    CHECK(!rthid_valid(&bad));
    bad = mapping;
    bad.bytes--;
    CHECK(!rthid_valid(&bad));
    bad = mapping;
    bad.axes[0].scale = 0xFFFFFFFF;
    CHECK(!rthid_valid(&bad));
    bad = rumble;
    bad.rumble_count = 65535;
    CHECK(!rthid_valid(&bad));
    rthid_catalog catalog{};
    SetOnly(catalog, mapping);
    CHECK(rthid_catalog_valid(&catalog));
    CHECK(rthid_find(&catalog, 0x12345678) == rthid_layout_at(&catalog, 0));
    catalog.known_count = RTHID_KNOWN_MAX + 1;
    CHECK(!rthid_catalog_valid(&catalog));
    catalog.known_count = RTHID_KNOWN_MAX;
    CHECK(rthid_catalog_valid(&catalog));
    catalog.ven_known_count = RTHID_VEN_KNOWN_MAX + 1;
    CHECK(!rthid_catalog_valid(&catalog));
    catalog.ven_known_count = 0;
    catalog.known_count = 0;
    catalog.count = 17;
    CHECK(!rthid_catalog_valid(&catalog));
}

struct Request {
    bool pending = false;
    gcad* driver = nullptr;
    std::uint32_t tag = 0, command = 0;
    void* output = nullptr;
    std::uint32_t bytes = 0;
    std::array<std::uint8_t, 128> payload{};
    std::int32_t fd = -1;
    std::array<std::uint8_t, 64> message{};  // an ioctlv's first vector
};

struct Bus {
    gcad_hub hub{};
    std::array<Request, GCAD_REQUESTS> requests{};
    unsigned finishes = 0;
    unsigned missing = 0;
    unsigned found = 0;
    unsigned lost = 0;
    unsigned discoveries = 0;
    struct Diagnostic { unsigned step, detail; int result; };
    std::vector<Diagnostic> diagnostics;
    std::vector<Request> outputs;
    unsigned refuse_slot = GCAD_REQUESTS;
    std::uint32_t clock = 100;
    std::vector<std::int32_t> devices_asked;  // every device a pad link sent a request to
    // The driver's state: the hub, or a game's packed layout (Game()) in
    // `game`, with guard bytes after it that must stay untouched.
    gcad* owner = &hub.adapter;
    gcad* ven_owner = &hub.ven;
    std::vector<std::uint8_t> game;
    std::uint32_t game_bytes = 0;
    static constexpr std::uint8_t kGuard = 0xA5;
    static constexpr unsigned kGuardBytes = 4096;

    explicit Bus(unsigned version = 5, const std::string& config = Config()) {
        SetOnly(hub.catalog, Parse(config));
        gcad_hub_init(&hub, this, 42, version, 1);
        gcad_tick(&hub.adapter, clock);
    }

    // A code build's state as RiftWii lays it out (#496): `links` pad links
    // GCAD_LINK_BYTES apart, the catalog with one mapping (`config`), the
    // ven list when `ven_fd` >= 0, and a dormant /dev/usb/hid owner when
    // `dormant`.
    Bus(unsigned version, unsigned links, std::int32_t ven_fd, bool dormant, const std::string& config = Config()) {
        gcad_layout l{};
        const std::uint32_t owner_bytes = dormant ? GCAD_DORMANT_BYTES : GCAD_OWNER_BYTES(version);
        const auto mapping = Parse(config);
        gcad_layout_for(&l, owner_bytes, links, ven_fd >= 0, RTHID_LAYOUT_BYTES(mapping.rumble_bytes));
        game_bytes = l.bytes;
        game.assign(l.bytes + kGuardBytes + 64, kGuard);
        std::uint8_t* base = Base();
        std::memset(base, 0, l.bytes);
        auto* catalog = reinterpret_cast<rthid_catalog*>(base + l.catalog);
        SetOnly(*catalog, mapping);
        owner = reinterpret_cast<gcad*>(base);
        gcad_links_init_ex(owner, owner_bytes, dormant ? 1 : 0, reinterpret_cast<gcad*>(base + l.links), links,
                           GCAD_LINK_BYTES, catalog, this, 42, version, 1);
        ven_owner = nullptr;
        if (ven_fd >= 0) {
            ven_owner = reinterpret_cast<gcad*>(base + l.ven);
            gcad_ven_init_ex(owner, ven_owner, GCAD_OWNER_BYTES(5), reinterpret_cast<gcad_xbox_layout*>(base + l.xbox),
                             this, ven_fd, 1);
        }
        gcad_tick(owner, clock);
    }

    std::uint8_t* Base() {
        auto at = reinterpret_cast<std::uintptr_t>(game.data());
        return reinterpret_cast<std::uint8_t*>((at + 31u) & ~static_cast<std::uintptr_t>(31u));
    }
    // The guard bytes after a packed layout: true while nothing wrote past it.
    bool GuardIntact() {
        const std::uint8_t* end = Base() + game_bytes;
        for (unsigned i = 0; i < kGuardBytes; ++i)
            if (end[i] != kGuard) return false;
        return true;
    }
    gcad& Pad(unsigned i) {
        return *reinterpret_cast<gcad*>(reinterpret_cast<std::uint8_t*>(owner->peers) + i * owner->peer_stride);
    }
    unsigned ListBytes(const gcad& list) const { return list.version == 4 ? 0x600u : 0x180u; }

    void Reply(unsigned slot, int result = 0) {
        const auto request = requests[slot];
        CHECK(request.pending);
        requests[slot].pending = false;
        gcad_on_reply(owner, request.tag, result, clock);
    }

    static void Descriptors(std::uint8_t* data, unsigned start) {
        data[start] = 18;
        data[start + 1] = 1;
        data[start + 20] = 9;
        data[start + 21] = 2;
        data[start + 32] = 9;
        data[start + 33] = 4;
        data[start + 37] = 3;
        data[start + 44] = 7;
        data[start + 45] = 5;
        data[start + 46] = 0x83;
        data[start + 47] = 3;
        data[start + 49] = 64;
        data[start + 52] = 7;
        data[start + 53] = 5;
        data[start + 54] = 0x04;
        data[start + 55] = 3;
        data[start + 57] = 64;
    }

    // /dev/usb/ven's GetDeviceInfo for a wired Xbox 360 pad's interface:
    // 0 the gamepad (0xFF/0x5D/0x01), 1 and 2 its headset (0x5D/0x03,
    // 0x5D/0x02), 3 its security interface (0xFD/0x13). Endpoints 0x81 IN
    // and 0x01 OUT, 32 bytes.
    static void VenInfo(std::uint8_t* out, unsigned interface_number) {
        static const std::uint8_t kSubclass[4] = {0x5D, 0x5D, 0x5D, 0xFD};
        static const std::uint8_t kProtocol[4] = {0x01, 0x03, 0x02, 0x13};
        const unsigned i = interface_number < 4 ? interface_number : 3;
        std::memset(out, 0, GCAD_VEN_INFO_BYTES);
        out[52] = 9;
        out[53] = 4;
        out[54] = static_cast<std::uint8_t>(interface_number);
        out[56] = 2;
        out[57] = 0xFF;
        out[58] = kSubclass[i];
        out[59] = kProtocol[i];
        const std::uint8_t endpoints[2] = {0x81, 0x01};
        for (unsigned e = 0; e < 2; ++e) {
            std::uint8_t* endpoint = out + 64 + 8 * e;
            endpoint[0] = 7;
            endpoint[1] = 5;
            endpoint[2] = endpoints[e];
            endpoint[3] = 3;
            endpoint[5] = 32;
        }
    }

    // ven's device ids as Dolphin gives them (as IOS by its hardware
    // tests): 0xE7 on top, negative as an int32_t, then an index counting
    // down per interface. The interface itself is not in the id.
    static std::int32_t VenId(unsigned interface_number) {
        return static_cast<std::int32_t>(0xE71F0021u - (interface_number << 16));
    }
    static unsigned VenInterface(std::int32_t id) {
        return 0x1Fu - ((static_cast<std::uint32_t>(id) >> 16) & 0xFFu);
    }

    void VenList(const std::vector<rthid_device>& devices) {
        auto* list = ven_owner->change;
        std::memset(list, 0, ListBytes(*ven_owner));
        for (unsigned i = 0; i < devices.size(); ++i) {
            gcad_put32(list + i * 12, devices[i].id);
            gcad_put32(list + i * 12 + 4, devices[i].vid_pid);
        }
        Reply(GCAD_VEN_SLOT * GCAD_TAGS + GCAD_TAG_CHANGE, static_cast<int>(devices.size()));
    }

    void List(const std::vector<rthid_device>& devices, unsigned packet_bytes = 64) {
        auto* list = owner->change;
        std::memset(list, 0, ListBytes(*owner));
        if (owner->version == 5) {
            for (unsigned i = 0; i < devices.size(); ++i) {
                gcad_put32(list + i * 12, devices[i].id);
                gcad_put32(list + i * 12 + 4, devices[i].vid_pid);
            }
            Reply(GCAD_TAG_CHANGE, static_cast<int>(devices.size()));
        } else {
            unsigned offset = 0;
            for (const auto& device : devices) {
                gcad_put32(list + offset, 68);
                gcad_put32(list + offset + 4, device.id);
                Descriptors(list + offset, 8);
                list[offset + 8 + 49] = static_cast<std::uint8_t>(packet_bytes);
                gcad_put32(list + offset + 16, device.vid_pid);
                offset += 68;
            }
            gcad_put32(list + offset, 0xFFFFFFFF);
            Reply(GCAD_TAG_CHANGE);
        }
    }

    void Settle() {
        clock += 600;
        for (unsigned step = 0; step < 20; ++step) {
            gcad_tick(owner, clock);
            for (unsigned slot = 0; slot < requests.size(); ++slot) {
                auto& request = requests[slot];
                if (!request.pending || (slot % GCAD_TAGS) == GCAD_TAG_IN) continue;
                if ((slot % GCAD_TAGS) == GCAD_TAG_CHANGE) {
                    if (request.command != GCAD_V5_ATTACH_FINISH) continue;
                    for (unsigned i = 0; i < owner->peer_count; ++i)
                        CHECK(Pad(i).link != GCAD_LINK_SETUP && Pad(i).link != GCAD_LINK_SETTLE);
                    ++finishes;
                }
                if (owner->version == 5 && request.command == GCAD_V5_GET_DEVICE_INFO) {
                    if (request.driver->ven) {
                        VenInfo(static_cast<std::uint8_t*>(request.output),
                                VenInterface(request.driver->dev_id));
                    } else {
                        Descriptors(static_cast<std::uint8_t*>(request.output), 36);
                    }
                }
                const bool wake = request.driver->mapping && (slot % GCAD_TAGS) == GCAD_TAG_SETUP &&
                                  request.driver->setup_step == GCAD_STEP_CTRL;
                if (wake) {
                    const auto* message = request.driver->out_msg;
                    const unsigned offset = owner->version == 5 ? 8 : 20;
                    CHECK(message[offset] == 0xA1 && message[offset + 1] == 1);
                    CHECK(message[offset + 2] == 3 && message[offset + 3] == 0xF2);
                    CHECK(owner->version == 4 ? message[27] == 17 : request.bytes == 17);
                    CHECK(!requests[(slot / GCAD_TAGS) * GCAD_TAGS + GCAD_TAG_IN].pending);
                }
                Reply(slot, wake ? 17 : 0);
            }
        }
    }

    void Report(unsigned pad, std::uint8_t button) {
        auto& driver = Pad(pad);
        std::memset(driver.in_data, 128, sizeof(driver.in_data));
        driver.in_data[0] = button;
        driver.in_data[1] = 0;
        driver.in_data[2] = 0;
        driver.in_data[4] = driver.in_data[6] = 127;
        Reply((pad + 1) * GCAD_TAGS + GCAD_TAG_IN, 64);
    }

    unsigned Count(unsigned step) const {
        unsigned count = 0;
        for (const auto& diagnostic : diagnostics) {
            if (diagnostic.step == step) ++count;
        }
        return count;
    }
};

// RiftWii's own keys: the four shoulders count only all together, and -
// falls back to the Power key only when that is one button.
void ExtraKeys() {
    std::array<std::uint8_t, RTHID_REPORT_MAX> report{};
    report[3] = 128;
    report[4] = 127;
    report[5] = 128;
    report[6] = 127;
    gcad_pad pad{};
    // ZL and ZR alone: the shoulders aren't known, so the stand-in keeps the
    // GameCube L, R and Z for the Classic Controller's L, R and ZR, and the
    // two keys press nothing of their own (one button would otherwise be
    // both a GameCube button and its own).
    auto some = Parse(Config("ClassicZL=2,10\nClassicZR=2,20\n"));
    report[2] = 0x10;
    CHECK(Decode(some, report.data(), 7, &pad));
    CHECK(pad.extra == 0);
    report[2] = 0x30;
    CHECK(Decode(some, report.data(), 7, &pad));
    CHECK(pad.extra == 0);
    report[2] = 0x10;
    auto all = Parse(Config("ClassicL=2,10\nClassicR=2,20\nClassicZL=2,40\nClassicZR=2,80\n"));
    CHECK(Decode(all, report.data(), 7, &pad));
    CHECK(pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_L));
    report[2] = 0;
    // A Home key: the pad has a HOME of its own, pressed or not (the HOME
    // Menu's combo leaves its port alone, pad_home_check); without one, not.
    auto home = Parse(Config("Home=2,10\n"));
    CHECK(Decode(home, report.data(), 7, &pad));
    CHECK(pad.extra == GCAD_EXTRA_HAS_HOME);
    report[2] = 0x10;
    CHECK(Decode(home, report.data(), 7, &pad));
    CHECK(pad.extra == (GCAD_EXTRA_HAS_HOME | GCAD_EXTRA_HOME));
    report[2] = 0;
    CHECK(Decode(some, report.data(), 7, &pad));
    CHECK((pad.extra & GCAD_EXTRA_HAS_HOME) == 0);
    // A Home key with no bit (Home=2,00) can never be pressed: no HOME of
    // its own, so the combo stays on its port.
    auto no_bit = Parse(Config("Home=2,00\n"));
    CHECK(Decode(no_bit, report.data(), 7, &pad));
    CHECK((pad.extra & GCAD_EXTRA_HAS_HOME) == 0);
    // Power=0,40 is one button: it is - without a Minus key.
    report[0] = 0x40;
    CHECK(Decode(some, report.data(), 7, &pad));
    CHECK(pad.extra == GCAD_EXTRA_MINUS);
    // A Power combination (A and B here) presses no -, either button alone
    // or both together.
    std::string combo = Config();
    combo.replace(combo.find("Power=0,40"), 10, "Power=0,03");
    auto paired = Parse(combo);
    for (std::uint8_t bits : {std::uint8_t{0x01}, std::uint8_t{0x03}}) {
        report[0] = bits;
        CHECK(Decode(paired, report.data(), 7, &pad));
        CHECK(pad.extra == 0);
    }
    report[0] = 0;
}

void LegacyConfigs() {
    // Field values from the two reported Nintendont configurations. Keep
    // these fixtures local: the tests do not depend on a reference checkout.
    const auto saitek = Parse("[Saitek P990]\nVID=06A3\nPID=040B\nPolltype=1\nDPAD=1\nDigitalLR=0\n"
        "Power=7,20\nA=6,4\nB=6,2\nX=7,1\nY=7,2\nZ=6,20\nL=6,40\nR=6,80\nS=7,10\n"
        "Left=5,7\nDown=5,5\nRight=5,3\nUp=5,1\nStickX=0\nStickY=1\nCStickX=2\nCStickY=3\n"
        "RAnalog=7,8\nLAnalog=7,4\n");
    CHECK(saitek.analog_l == 7 && saitek.analog_r == 7 && saitek.report_bytes == 8);
    CHECK(saitek.buttons[RTHID_RIGHT_UP].offset == 0 && saitek.buttons[RTHID_RIGHT_UP].mask == 0);
    CHECK(saitek.dpad_mask == 255);
    const auto gravis = Parse("[Gravis AfterShock]\nVID=047D\nPID=4006\nPolltype=1\nDPAD=1\n"
        "B=6,02\nA=6,04\nY=6,01\nX=6,08\nL=6,10\nZL=6,40\nZ=6,80\nR=6,20\nS=7,02\nPower=7,03\n"
        "Left=4,00\nDown=5,FF\nRight=4,FF\nUp=5,00\nStickX=0\nStickY=1\nCStickX=3\nCStickY=2\n"
        "DigitalLR=1\nLAnalog=0\nRAnalog=0\nRumble=1\nRumbleType=0\nRumbleDataLen=05\n"
        "RumbleDataOn=01,00,00,7F,7F\nRumbleDataOff=01,00,00,00,00\nRumbleTransferLen=05\nRumbleTransfers=1\n");
    CHECK(gravis.dpad_mask == 255 && gravis.rumble_bytes == 5);
    std::uint8_t report[8] = {128, 127, 128, 127, 0, 255, 4, 0};
    gcad_pad pad{};
    CHECK(Decode(gravis, report, sizeof(report), &pad));
    CHECK(pad.buttons == (GCAD_PAD_A | GCAD_PAD_LEFT | GCAD_PAD_DOWN));
    Reject("VID=1\nPID=1\nPolltype=1\nLAnalog=80,4\n");
    Reject("VID=1\nPID=1\nPolltype=1\nLAnalog=7,100\n");
}

void SetupDiagnostics(unsigned version) {
    const unsigned setup = GCAD_TAGS + GCAD_TAG_SETUP;
    const unsigned input = GCAD_TAGS + GCAD_TAG_IN;
    const unsigned output = GCAD_TAGS + GCAD_TAG_OUT;
    Bus bus(version, "VID=054C\nPID=0268\nPolltype=0\nA=2,40\nLAnalog=30\n");
    bus.hub.adapter.adapter_disabled = 1;
    bus.List({{11, 0x054C0268}, {12, GCAD_VID_PID}});
    bus.Settle();
    CHECK(bus.hub.adapter.dev_id == -1);
    CHECK(bus.hub.pads[0].link == GCAD_LINK_POLL);
    CHECK(bus.outputs.size() == 1);
    if (!bus.outputs.empty()) {
        const auto& wake = bus.outputs[0];
        CHECK(wake.bytes == 49 && wake.payload[0] == 1 && wake.payload[10] == 2);
        CHECK(wake.payload[2] == 255 && wake.payload[3] == 0 && wake.payload[4] == 255 && wake.payload[5] == 0);
        CHECK(wake.payload[11] == 255 && wake.payload[12] == 0x27 && wake.payload[15] == 0x32);
    }
    CHECK(bus.Count(GCAD_HID_WAKE) == 1 && bus.Count(GCAD_HID_OUTPUT) == 1 && bus.Count(GCAD_HID_POLL) == 1);
    bus.clock += 2100;
    gcad_tick(&bus.hub.adapter, bus.clock);
    gcad_tick(&bus.hub.adapter, bus.clock + 1);
    CHECK(bus.Count(GCAD_HID_SILENT) == 1);
    bus.Reply(input, 4);
    bus.Reply(input, 4);
    CHECK(bus.Count(GCAD_HID_SHORT) == 1);
    bus.hub.pads[0].in_data[2] = 0x40;
    bus.Reply(input, 49);
    CHECK(bus.Count(GCAD_HID_INPUT) == 1 && bus.requests[output].pending);
    CHECK(bus.requests[output].payload[10] == 2);
    bus.Reply(output, 49);
    CHECK(bus.Count(GCAD_HID_LED) == 1);
    bus.Reply(input, -7022);
    CHECK(bus.Count(GCAD_HID_POLL_ERROR) == 1);

    Bus small(version);
    small.List({{11, 0x12345678}}, 4);
    if (version == 5) {
        small.clock += 600;
        gcad_tick(&small.hub.adapter, small.clock);
        small.Reply(setup, -4); // already resumed: still request device info
        Bus::Descriptors(small.hub.pads[0].setup_out, 36);
        small.hub.pads[0].setup_out[36 + 49] = 4;
        small.Reply(setup);
    } else {
        small.hub.adapter.descriptors[0].packet_bytes = 4;
        gcad_refresh_hid(&small.hub.adapter, small.clock);
    }
    CHECK(small.Count(GCAD_HID_DESCRIPTORS) == 1);
    CHECK(!small.requests[input].pending);
    if (version == 5) {
        CHECK(small.hub.pads[0].link == GCAD_LINK_FAILED || small.hub.pads[0].link == GCAD_LINK_BUSY);
    } else {
        // v4's list descriptors don't change while it stays plugged in: left
        // out, its link given back.
        CHECK(small.hub.adapter.excluded_count == 1 && small.hub.pads[0].dev_id == GCAD_NO_DEVICE);
    }
}

void SetupFailures() {
    const unsigned setup = GCAD_TAGS + GCAD_TAG_SETUP;
    for (unsigned stage = 0; stage < 5; ++stage) {
        Bus bus(5, "VID=054C\nPID=0268\nPolltype=0\nA=2,40\n");
        bus.List({{11, 0x054C0268}});
        if (stage == 0) bus.refuse_slot = setup;
        bus.clock += 600;
        gcad_tick(&bus.hub.adapter, bus.clock);
        if (stage == 0) {
            CHECK(bus.Count(GCAD_HID_RESUME) == 1);
            continue;
        }
        if (stage == 1) bus.refuse_slot = setup;
        bus.Reply(setup);
        if (stage == 1) {
            CHECK(bus.Count(GCAD_HID_INFO) == 1);
            continue;
        }
        Bus::Descriptors(bus.hub.pads[0].setup_out, 36);
        if (stage == 2) bus.refuse_slot = setup;
        bus.Reply(setup);
        if (stage == 2) {
            CHECK(bus.Count(GCAD_HID_WAKE) == 1);
            continue;
        }
        if (stage == 3) bus.refuse_slot = GCAD_TAGS + GCAD_TAG_OUT;
        bus.Reply(setup, 17);
        if (stage == 3) {
            CHECK(bus.Count(GCAD_HID_OUTPUT) == 1);
            continue;
        }
        bus.refuse_slot = GCAD_TAGS + GCAD_TAG_IN;
        bus.Reply(GCAD_TAGS + GCAD_TAG_OUT, 49);
        CHECK(bus.Count(GCAD_HID_POLL) == 1);
    }

    Bus waiting(5, "VID=054C\nPID=0268\nPolltype=0\nA=2,40\n");
    waiting.List({{11, 0x054C0268}});
    waiting.clock += 600;
    gcad_tick(&waiting.hub.adapter, waiting.clock);
    waiting.clock += 2100;
    gcad_tick(&waiting.hub.adapter, waiting.clock);
    gcad_tick(&waiting.hub.adapter, waiting.clock + 1);
    CHECK(waiting.Count(GCAD_HID_TIMEOUT) == 1);
    CHECK(waiting.diagnostics.back().detail == GCAD_STEP_RESUME);

    Bus failed_info;
    failed_info.List({{11, 0x12345678}});
    failed_info.clock += 600;
    gcad_tick(&failed_info.hub.adapter, failed_info.clock);
    failed_info.Reply(setup);
    failed_info.Reply(setup, -6);
    CHECK(failed_info.Count(GCAD_HID_INFO) == 1);
    CHECK(failed_info.hub.pads[0].link == GCAD_LINK_BUSY);

    Bus no_endpoints;
    no_endpoints.List({{11, 0x12345678}});
    no_endpoints.clock += 600;
    gcad_tick(&no_endpoints.hub.adapter, no_endpoints.clock);
    no_endpoints.Reply(setup);
    no_endpoints.Reply(setup); // all-zero device-info reply
    CHECK(no_endpoints.Count(GCAD_HID_DESCRIPTORS) == 1);
    CHECK(no_endpoints.hub.pads[0].link == GCAD_LINK_BUSY);
}

void SharedDriver(unsigned version) {
    Bus bus(version);
    bus.List({{11, 0x12345678}, {12, 0x12345678}, {13, 0x99990001}});
    bus.Settle();
    CHECK(bus.hub.pads[0].link == GCAD_LINK_POLL);
    CHECK(bus.hub.pads[1].link == GCAD_LINK_POLL);
    CHECK(bus.hub.pads[0].endpoint_in == 0x83);
    CHECK(bus.hub.pads[0].endpoint_out == 4);
    CHECK(bus.missing == 1 && bus.found == 2);
    CHECK(version == 4 || bus.finishes == 1);
    bus.Report(0, 1);
    bus.Report(1, 2);
    gcad_pad pads[4]{};
    CHECK(gcad_read_ports(&bus.hub.adapter, 1, pads, bus.clock) == 6);
    CHECK(pads[1].buttons == GCAD_PAD_A && pads[2].buttons == GCAD_PAD_B);
    // Adapter first, even when a native pad occupies its usual port.
    auto& adapter = bus.hub.adapter;
    adapter.link = GCAD_LINK_POLL;
    adapter.stale = 0;
    adapter.data_time = bus.clock;
    adapter.port[1].raw[0] = 0x14;  // wired, the gray plug in
    adapter.port[1].raw[1] = 4;
    adapter.port[1].origin_valid = 1;
    CHECK(gcad_read_ports(&adapter, 2, pads, bus.clock) == 13);
    CHECK(pads[0].buttons == GCAD_PAD_X);
    CHECK(pads[2].buttons == GCAD_PAD_A && pads[3].buttons == GCAD_PAD_B);
    gcad_rumble(&adapter, 0, 1);
    CHECK(adapter.port[1].rumble_want == 1);
    // The Wii's own port 1 taken too: the adapter's controller moves to
    // port 3 and the first USB pad to port 4, so each stops rumbling, and
    // the second USB pad, left without a port, stops too (CodeRabbit on
    // #680: a stop for the old port would no longer reach them).
    bus.hub.pads[0].port[0].rumble_want = 1;
    bus.hub.pads[1].port[0].rumble_want = 1;
    CHECK(gcad_read_ports(&adapter, 3, pads, bus.clock) == 12);
    CHECK(pads[2].buttons == GCAD_PAD_X && pads[3].buttons == GCAD_PAD_A);
    CHECK(adapter.port[1].rumble_want == 0);
    CHECK(bus.hub.pads[0].port[0].rumble_want == 0 && bus.hub.pads[1].port[0].rumble_want == 0);
    adapter.link = GCAD_LINK_NONE;
    bus.List({{12, 0x12345678}, {13, 0x99990001}});
    CHECK(bus.lost == 1 && bus.missing == 1);
    // A delayed report from the unplugged link cannot resurrect it.
    bus.Reply(GCAD_TAGS + GCAD_TAG_IN, 64);
    CHECK(bus.hub.pads[0].stale);
    CHECK(gcad_read_ports(&adapter, 0, pads, bus.clock) == 1);
    CHECK(pads[0].buttons == GCAD_PAD_B);
    CHECK(gcad_read_ports(&adapter, 0, pads, bus.clock + GCAD_TIMEOUT_MS) == 0);
}

void CompositeV4() {
    Bus bus(4);
    bus.List({{11, 0x12345678}, {12, 0x12345678}, {13, 0x12345678}, {14, 0x12345678}});
    for (unsigned i = 0; i < 3; ++i) {
        auto& info = bus.hub.adapter.descriptors[i];
        info.interface_number = static_cast<std::uint8_t>(i);
        info.interface_class = 1;
    }
    gcad_refresh_hid(&bus.hub.adapter, bus.clock);
    bus.Settle();
    CHECK(bus.hub.adapter.excluded_count == 3);
    for (unsigned i = 0; i < 3; ++i) CHECK(bus.hub.pads[i].dev_id == -1);
    CHECK(bus.hub.pads[3].link == GCAD_LINK_POLL);
    // The same list does not bring the audio interfaces back.
    gcad_refresh_hid(&bus.hub.adapter, bus.clock);
    for (unsigned i = 0; i < 3; ++i) CHECK(bus.hub.pads[i].dev_id == -1);
    CHECK(bus.Count(GCAD_HID_INTERFACE) == 3);
    bus.List({{14, 0x12345678}});
    CHECK(bus.hub.adapter.excluded_count == 0);
}

// The same composite controller on a launch that reserved only two links:
// its audio interfaces take both first, give them back once found out, and
// the gamepad gets one in the same change (CodeRabbit).
void CompositeV4FewLinks() {
    Bus bus(4, 2, -1, false);
    bus.List({{11, 0x12345678}, {12, 0x12345678}, {13, 0x12345678}, {14, 0x12345678}});
    for (unsigned i = 0; i < 3; ++i) {
        auto& info = bus.owner->descriptors[i];
        info.interface_number = static_cast<std::uint8_t>(i);
        info.interface_class = 1;
    }
    gcad_refresh_hid(bus.owner, bus.clock);
    bus.Settle();
    CHECK(bus.owner->excluded_count == 3);
    unsigned linked = 0;
    for (unsigned i = 0; i < 2; ++i)
        if (bus.Pad(i).dev_id == 14 && bus.Pad(i).link == GCAD_LINK_POLL) ++linked;
    CHECK(linked == 1);
    CHECK(bus.GuardIntact());
}

// The same with HID interfaces whose packets can't carry the mapping's
// report: left out like the audio ones, so the one that can gets a link
// (CodeRabbit).
void CompositeV4SmallPackets() {
    Bus bus(4, 2, -1, false);
    bus.List({{11, 0x12345678}, {12, 0x12345678}, {13, 0x12345678}});
    for (unsigned i = 0; i < 2; ++i) bus.owner->descriptors[i].packet_bytes = 4;
    gcad_refresh_hid(bus.owner, bus.clock);
    bus.Settle();
    CHECK(bus.owner->excluded_count == 2);
    unsigned linked = 0;
    for (unsigned i = 0; i < 2; ++i)
        if (bus.Pad(i).dev_id == 13 && bus.Pad(i).link == GCAD_LINK_POLL) ++linked;
    CHECK(linked == 1);
    CHECK(bus.GuardIntact());
}

void XboxReports() {
    std::uint8_t report[20] = {0, 0x14};
    gcad_pad pad{};
    CHECK(gcad_xbox_decode(report, sizeof(report), &pad));
    CHECK(pad.buttons == 0 && pad.stick_x == 0 && pad.stick_y == 0 && pad.trigger_l == 0 && !pad.wireless);
    report[2] = 0x1F;  // the D-pad and Start
    report[3] = 0xF3;  // both bumpers, A, B, X, Y
    report[4] = 255;   // left trigger all the way: also L
    report[5] = 100;   // right trigger part way
    const auto put = [&](unsigned at, int value) {
        report[at] = static_cast<std::uint8_t>(value & 0xFF);
        report[at + 1] = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    };
    put(6, 32767);   // left stick right
    put(8, -32768);  // and down
    put(10, 5000);   // right stick inside the dead zone
    put(12, -7000);  // just past it, down
    CHECK(gcad_xbox_decode(report, sizeof(report), &pad));
    CHECK(pad.buttons == (GCAD_PAD_UP | GCAD_PAD_DOWN | GCAD_PAD_LEFT | GCAD_PAD_RIGHT | GCAD_PAD_START |
                          GCAD_PAD_Z | GCAD_PAD_A | GCAD_PAD_B | GCAD_PAD_X | GCAD_PAD_Y | GCAD_PAD_L));
    CHECK(pad.trigger_l == 255 && pad.trigger_r == 100);
    // Beyond the GameCube shape: LB and RB as L and R, the left trigger all
    // the way as ZL (the right one only part way: no ZR).
    CHECK(pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | GCAD_EXTRA_L | GCAD_EXTRA_R | GCAD_EXTRA_ZL));
    CHECK(pad.stick_x == 103 && pad.stick_y == -104);
    CHECK(pad.substick_x == 0 && pad.substick_y == -4);
    // The Guide button, or Back with Start: the way back's L+R+Z+Start.
    const std::uint16_t way_back = GCAD_PAD_L | GCAD_PAD_R | GCAD_PAD_Z | GCAD_PAD_START;
    std::memset(report + 2, 0, 12);
    CHECK(gcad_xbox_decode(report, sizeof(report), &pad) && pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME));
    report[3] = 0x04;  // Guide: also HOME
    CHECK(gcad_xbox_decode(report, sizeof(report), &pad) && pad.buttons == way_back);
    CHECK(pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | GCAD_EXTRA_HOME));
    report[3] = 0;
    report[2] = 0x20;  // Back alone: - only
    CHECK(gcad_xbox_decode(report, sizeof(report), &pad) && pad.buttons == 0);
    CHECK(pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | GCAD_EXTRA_MINUS));
    report[2] = 0x30;
    CHECK(gcad_xbox_decode(report, sizeof(report), &pad) && pad.buttons == way_back);
    report[2] = 0;
    report[5] = 255;  // the right trigger all the way: ZR
    CHECK(gcad_xbox_decode(report, sizeof(report), &pad) && pad.buttons == GCAD_PAD_R);
    CHECK(pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | GCAD_EXTRA_ZR));
    report[5] = 0;
    // LED and rumble status reports, and a cut-off report, are no input.
    const std::uint8_t led[3] = {1, 3, 6};
    CHECK(!gcad_xbox_decode(led, sizeof(led), &pad));
    CHECK(!gcad_xbox_decode(report, 13, &pad));
    report[1] = 0x13;
    CHECK(!gcad_xbox_decode(report, sizeof(report), &pad));
    CHECK(gcad_xbox_vendor(0x24C6) && gcad_xbox_vendor(0x045E));
    CHECK(!gcad_xbox_vendor(0x0781) && !gcad_xbox_vendor(0x054C));
}

// /dev/usb/ven beside /dev/usb/hid: a configured HID pad, a wired Xbox
// 360 pad's four interfaces and a USB drive. Only the gamepad interface
// is taken, the drive is never asked anything, and the two pads share
// the four links and the ports.
void XboxPads() {
    constexpr std::int32_t kVenFd = 77;
    const std::int32_t kGamepad = Bus::VenId(0);
    const std::int32_t kDrive = static_cast<std::int32_t>(0xE7100031u);
    Bus bus(5);
    gcad_ven_init(&bus.hub.adapter, &bus.hub.ven, bus.hub.xbox, &bus, kVenFd, 1);
    gcad_tick(&bus.hub.adapter, bus.clock);
    const unsigned ven_change = GCAD_VEN_SLOT * GCAD_TAGS + GCAD_TAG_CHANGE;
    CHECK(bus.requests[ven_change].pending && bus.requests[ven_change].fd == kVenFd);
    CHECK(bus.requests[ven_change].command == GCAD_V5_GET_DEVICE_CHANGE && bus.requests[ven_change].bytes == 0x180);
    bus.List({{11, 0x12345678}});
    bus.VenList({{kGamepad, 0x24C6530A}, {Bus::VenId(1), 0x24C6530A}, {Bus::VenId(2), 0x24C6530A},
                 {Bus::VenId(3), 0x24C6530A}, {kDrive, 0x07815581}});
    // Three links free for four interfaces: the last waits for one the
    // headset gave back, and settles a round later.
    bus.Settle();
    bus.Settle();
    CHECK(bus.finishes >= 2);  // each list's AttachFinish
    for (const std::int32_t device : bus.devices_asked) CHECK(device != kDrive);
    const gcad& hid = bus.hub.pads[0];
    CHECK(hid.link == GCAD_LINK_POLL && !hid.ven && hid.fd == 42);
    const gcad* xbox = nullptr;
    unsigned xbox_index = 0, polling = 0;
    for (unsigned i = 1; i < GCAD_HID_PADS; ++i) {
        const gcad& pad = bus.hub.pads[i];
        if (pad.link == GCAD_LINK_POLL) ++polling;
        if (pad.dev_id == kGamepad) {
            xbox = &pad;
            xbox_index = i;
        }
    }
    CHECK(polling == 1 && xbox != nullptr);
    if (xbox == nullptr) return;
    CHECK(xbox->ven && xbox->fd == kVenFd && xbox->link == GCAD_LINK_POLL);
    CHECK(xbox->endpoint_in == 0x81 && xbox->endpoint_out == 0x01 && xbox->input_bytes == 32);
    CHECK(xbox->mapping == &bus.hub.xbox[xbox_index].layout);
    CHECK(xbox->mapping->vid == 0x24C6 && xbox->mapping->pid == 0x530A);
    CHECK(bus.Count(GCAD_HID_INTERFACE) == 3);  // the headset's two and the security interface
    const unsigned input = (xbox_index + 1) * GCAD_TAGS + GCAD_TAG_IN;
    const unsigned output = (xbox_index + 1) * GCAD_TAGS + GCAD_TAG_OUT;
    CHECK(bus.requests[input].pending && bus.requests[input].fd == kVenFd);
    CHECK(bus.requests[input].command == GCAD_V5_INTERRUPT && bus.requests[input].message[14] == 0x81);
    CHECK(bus.requests[input].bytes == 32);

    // Input from both: the HID pad on port 1, the Xbox pad on port 2.
    bus.Report(0, 1);
    auto& driver = bus.hub.pads[xbox_index];
    // IOS writes each report into the buffer the driver cleared for it.
    const auto pressing_a = [&]() {
        std::memset(driver.in_data, 0, sizeof(driver.in_data));
        driver.in_data[1] = 0x14;
        driver.in_data[3] = 0x10;  // A
        bus.Reply(input, 20);
    };
    pressing_a();
    // The first poll's reply turns the motors off, as for every USB pad.
    const std::uint8_t off[8] = {0, 8, 0, 0, 0, 0, 0, 0};
    CHECK(bus.requests[output].pending && bus.requests[output].bytes == 8);
    CHECK(std::memcmp(bus.requests[output].payload.data(), off, sizeof(off)) == 0);
    bus.Reply(output, 8);
    gcad_pad pads[GCAD_PORTS]{};
    CHECK(gcad_read_ports(&bus.hub.adapter, 0, pads, bus.clock) == 0x3u);
    CHECK(pads[0].buttons == GCAD_PAD_A && pads[1].buttons == GCAD_PAD_A);
    // Its ring then shows the second light, between two polls.
    pressing_a();
    CHECK(bus.requests[output].pending && bus.requests[output].fd == kVenFd);
    CHECK(bus.requests[output].message[14] == 0x01 && bus.requests[output].bytes == 3);
    CHECK(bus.requests[output].payload[0] == 1 && bus.requests[output].payload[1] == 3);
    CHECK(bus.requests[output].payload[2] == 7);
    bus.Reply(output, 3);
    // The game's rumble: both motors, then off.
    gcad_rumble(&bus.hub.adapter, 1, 1);
    pressing_a();
    CHECK(bus.requests[output].pending && bus.requests[output].bytes == 8);
    const std::uint8_t on[8] = {0, 8, 0, 0xFF, 0xFF, 0, 0, 0};
    CHECK(std::memcmp(bus.requests[output].payload.data(), on, sizeof(on)) == 0);
    bus.Reply(output, 8);
    gcad_rumble(&bus.hub.adapter, 1, 2);
    pressing_a();
    CHECK(bus.requests[output].pending && bus.requests[output].payload[3] == 0);
    CHECK(bus.requests[output].payload[4] == 0);
    bus.Reply(output, 8);
    // An LED status report between inputs is no input and no bad report.
    driver.in_data[0] = 1;
    driver.in_data[1] = 3;
    bus.Reply(input, 3);
    CHECK(driver.bad_reports == 0 && bus.Count(GCAD_HID_SHORT) == 0);

    // Stopping: ven's list is shut down and the pad's endpoint cancelled
    // by its address, both on ven's handle.
    gcad_stop(&bus.hub.adapter, bus.clock);
    const unsigned ven_stop = GCAD_VEN_SLOT * GCAD_TAGS + GCAD_TAG_STOP;
    CHECK(bus.requests[ven_stop].pending && bus.requests[ven_stop].command == GCAD_V5_SHUTDOWN);
    CHECK(bus.requests[ven_stop].fd == kVenFd);
    const unsigned pad_stop = (xbox_index + 1) * GCAD_TAGS + GCAD_TAG_STOP;
    CHECK(bus.requests[pad_stop].pending && bus.requests[pad_stop].command == GCAD_V5_CANCEL_ENDPOINT);
    CHECK(driver.stop_msg[8] == 0x81 && bus.requests[pad_stop].fd == kVenFd);
    CHECK(!gcad_idle(&bus.hub.adapter));

    // Unplugged: ven's list drops its link, the HID pad's stays.
    Bus again(5);
    gcad_ven_init(&again.hub.adapter, &again.hub.ven, again.hub.xbox, &again, kVenFd, 1);
    gcad_tick(&again.hub.adapter, again.clock);
    again.List({{11, 0x12345678}});
    again.VenList({{kGamepad, 0x045E028E}});
    again.Settle();
    CHECK(again.hub.pads[1].dev_id == kGamepad && again.hub.pads[1].ven);
    const unsigned lost = again.lost;
    again.VenList({});
    CHECK(again.hub.pads[1].dev_id == -1 && again.lost == lost + 1);
    CHECK(again.hub.pads[0].dev_id == 11);

    // In a game: the menu's libogc took ven's one answer, so the game's
    // list request waits for the next plug. The list read before the
    // launch sets the pad up without it.
    Bus carried(5);
    carried.hub.catalog.ven_known[0] = {kGamepad, 0x24C6530A};
    carried.hub.catalog.ven_known[1] = {kDrive, 0x07815581};
    carried.hub.catalog.ven_known_count = 2;
    gcad_ven_init(&carried.hub.adapter, &carried.hub.ven, carried.hub.xbox, &carried, kVenFd, 1);
    gcad_tick(&carried.hub.adapter, carried.clock);
    carried.Settle();
    const unsigned carried_change = GCAD_VEN_SLOT * GCAD_TAGS + GCAD_TAG_CHANGE;
    CHECK(carried.requests[carried_change].pending);  // still waiting, unanswered
    CHECK(carried.hub.pads[0].dev_id == kGamepad && carried.hub.pads[0].ven);
    CHECK(carried.hub.pads[0].link == GCAD_LINK_POLL);
    for (const std::int32_t device : carried.devices_asked) CHECK(device != kDrive);
}

// A wired Switch Pro Controller's input report (0x30): buttons at 3 to 5,
// then each stick's two 12-bit values packed in three bytes.
std::array<std::uint8_t, 64> SwitchReport(std::uint8_t right, std::uint8_t middle, std::uint8_t left,
                                          unsigned lx = 2048, unsigned ly = 2048, unsigned rx = 2048,
                                          unsigned ry = 2048, std::uint8_t id = 0x30) {
    std::array<std::uint8_t, 64> report{};
    const auto pack = [&report](unsigned at, unsigned x, unsigned y) {
        report[at] = static_cast<std::uint8_t>(x & 0xFF);
        report[at + 1] = static_cast<std::uint8_t>(((x >> 8) & 0x0F) | ((y & 0x0F) << 4));
        report[at + 2] = static_cast<std::uint8_t>(y >> 4);
    };
    report[0] = id;
    report[2] = 0x91;  // battery and connection: not read
    report[3] = right;
    report[4] = middle;
    report[5] = left;
    pack(6, lx, ly);
    pack(9, rx, ry);
    return report;
}

void SwitchReports() {
    rthid_mapping mapping{};
    gcad_switch_mapping(&mapping);
    CHECK(rthid_valid(&mapping));
    CHECK(mapping.vid == 0x057E && mapping.pid == 0x2009 && mapping.polltype == 1);
    CHECK(mapping.report_bytes == GCAD_SWITCH_REPORT_BYTES && mapping.rumble_bytes == 0);

    // At rest, near the middle: the top 8 bits of each 12-bit value.
    auto report = SwitchReport(0, 0, 0, 2048, 2047, 0x7A5, 0x83F);
    std::uint8_t sticks[4]{};
    CHECK(gcad_switch_sticks(report.data(), report.size(), sticks));
    CHECK(sticks[0] == 0x80 && sticks[1] == 0x7F && sticks[2] == 0x7A && sticks[3] == 0x83);
    gcad_pad pad{};
    CHECK(gcad_switch_decode(report.data(), report.size(), sticks, &pad));
    CHECK(pad.buttons == 0 && pad.trigger_l == 0 && pad.trigger_r == 0);
    CHECK(pad.stick_x == 0 && pad.stick_y == 0 && pad.substick_x == 0 && pad.substick_y == 0);
    CHECK(pad.wireless == 1);  // no motor: rumble is not sent to it

    // Every button the layout uses: A, B, X, Y; R as Z; ZR and ZL as R and
    // L all the way down; + as Start; the D-pad.
    report = SwitchReport(0xFF & ~0x30, 0x02, 0x0F | 0x80);
    CHECK(gcad_switch_decode(report.data(), report.size(), sticks, &pad));
    CHECK(pad.buttons == (GCAD_PAD_A | GCAD_PAD_B | GCAD_PAD_X | GCAD_PAD_Y | GCAD_PAD_Z | GCAD_PAD_R |
                          GCAD_PAD_L | GCAD_PAD_START | GCAD_PAD_UP | GCAD_PAD_DOWN | GCAD_PAD_LEFT |
                          GCAD_PAD_RIGHT));
    CHECK(pad.trigger_l == 255 && pad.trigger_r == 255);
    // Beyond the GameCube shape: ZL and ZR as themselves, R as R (and Z).
    CHECK(pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | GCAD_EXTRA_R | GCAD_EXTRA_ZL | GCAD_EXTRA_ZR));
    report = SwitchReport(0x08, 0, 0x02);
    CHECK(gcad_switch_decode(report.data(), report.size(), sticks, &pad));
    CHECK(pad.buttons == (GCAD_PAD_A | GCAD_PAD_UP) && pad.trigger_l == 0 && pad.trigger_r == 0);
    CHECK(pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME));
    // Left out of the GameCube shape: L, -, the stick clicks, HOME, Capture
    // (and a Joy-Con's SL and SR). L, - and HOME come as extras.
    report = SwitchReport(0x30, 0x01 | 0x04 | 0x08 | 0x10 | 0x20, 0x40 | 0x30);
    CHECK(gcad_switch_decode(report.data(), report.size(), sticks, &pad));
    CHECK(pad.buttons == 0);
    CHECK(pad.extra == (GCAD_EXTRA_SHOULDERS | GCAD_EXTRA_HAS_HOME | GCAD_EXTRA_L | GCAD_EXTRA_MINUS | GCAD_EXTRA_HOME));

    // Sticks against the origin: about 1,500 of the 12-bit range each way
    // is a GameCube stick's 104 at its gate; up is positive, as on a
    // GameCube controller; past that it stops at 127.
    const std::uint8_t middle[4] = {0x80, 0x80, 0x7A, 0x7A};
    report = SwitchReport(0, 0, 0, 2056 + 1500, 2056 - 1500, 0x7A8 + 750, 4095);
    CHECK(gcad_switch_decode(report.data(), report.size(), middle, &pad));
    CHECK(pad.stick_x == 104 && pad.stick_y == -104);
    CHECK(pad.substick_x == 52 && pad.substick_y == 127);
    report = SwitchReport(0, 0, 0, 0, 2056, 0x7A8, 0x7A8);
    CHECK(gcad_switch_decode(report.data(), report.size(), middle, &pad));
    CHECK(pad.stick_x == -127 && pad.stick_y == 0 && pad.substick_x == 0 && pad.substick_y == 0);

    // A subcommand's answer (0x21) starts like an input report; an answer
    // to a start-up message (0x81) and a short report carry no input.
    report = SwitchReport(0x04, 0, 0, 2048, 2048, 2048, 2048, 0x21);
    CHECK(gcad_switch_decode(report.data(), report.size(), sticks, &pad) && pad.buttons == GCAD_PAD_B);
    report = SwitchReport(0x08, 0, 0, 2048, 2048, 2048, 2048, 0x81);
    CHECK(!gcad_switch_sticks(report.data(), report.size(), sticks));
    CHECK(!gcad_switch_decode(report.data(), report.size(), middle, &pad));
    report = SwitchReport(0x08, 0, 0);
    CHECK(!gcad_switch_decode(report.data(), GCAD_SWITCH_REPORT_BYTES - 1, middle, &pad));

    CHECK(riftwii::describe_hid_diagnostic(GCAD_SWITCH_VID_PID, GCAD_HID_SWITCH | (1u << 8), 0).find(
              "status answered, handshake not answered, high speed not answered, handshake again not answered") !=
          std::string::npos);
    // Bits 4 and up: the handshakes sent twice.
    CHECK(riftwii::describe_hid_diagnostic(GCAD_SWITCH_VID_PID, GCAD_HID_SWITCH | ((0x0Fu | 0x20u) << 8), 0).find(
              "handshake answered on the second try, high speed answered, handshake again answered)") !=
          std::string::npos);
    CHECK(riftwii::describe_hid_diagnostic(GCAD_SWITCH_VID_PID, GCAD_HID_SWITCH | ((0x05u | 0xA0u) << 8), 0).find(
              "handshake not answered after two tries, high speed answered, handshake again not answered after two "
              "tries") != std::string::npos);
    // A start-up read: the message sent last, the read's length, its first five bytes.
    CHECK(riftwii::describe_hid_diagnostic(GCAD_SWITCH_VID_PID,
                                           GCAD_HID_SWITCH_READ | ((0x02u | 64u << 8 | 0x5Au << 16) << 8),
                                           static_cast<std::int32_t>(0x81020003u)) ==
          "USB controller 057e:2009: start-up read after 80 02: 64 bytes, 81 02 00 03 5a.");
    CHECK(riftwii::describe_hid_diagnostic(GCAD_SWITCH_VID_PID, GCAD_HID_SWITCH_READ | (0x09u << 24),
                                           static_cast<std::int32_t>(0x30120000u)) ==
          "USB controller 057e:2009: start-up read after the full-report subcommand: length not given, "
          "30 12 00 00 09.");
    CHECK(riftwii::describe_hid_diagnostic(GCAD_SWITCH_VID_PID, GCAD_HID_OUTPUT | (1u << 8), -22).find(
              "Switch Pro start-up message was not sent") != std::string::npos);
    CHECK(riftwii::describe_hid_diagnostic(0x054C0268, GCAD_HID_OUTPUT, 0).find("PS3") != std::string::npos);
}

// The Switch Pro's start-up on a pad link: 80 01, 80 02, 80 03 and 80 02
// again, each answer read before the next message, then 80 04 and the
// subcommand for full reports, then input once the sticks' origin is taken.
void SwitchPad(unsigned version) {
    const unsigned input = GCAD_TAGS + GCAD_TAG_IN;
    const unsigned output = GCAD_TAGS + GCAD_TAG_OUT;
    Bus bus(version);
    SwitchOnly(bus.hub.catalog);
    bus.hub.adapter.adapter_disabled = 1;
    bus.List({{11, GCAD_SWITCH_VID_PID}});
    bus.Settle();
    auto& driver = bus.hub.pads[0];
    const auto answer = [&](std::uint8_t command) {
        std::memset(driver.in_data, 0, sizeof(driver.in_data));
        driver.in_data[0] = 0x81;
        driver.in_data[1] = command;
        bus.Reply(input, 64);
    };
    const auto send = [&](const std::array<std::uint8_t, 64>& report) {
        std::memcpy(driver.in_data, report.data(), report.size());
        bus.Reply(input, 64);
    };
    const auto sent = [&](unsigned index, std::initializer_list<std::uint8_t> bytes) {
        if (bus.outputs.size() <= index) return false;
        const auto& out = bus.outputs[index];
        return out.bytes == bytes.size() && std::equal(bytes.begin(), bytes.end(), out.payload.begin());
    };
    // The status message is out and answered by the time it is read.
    CHECK(driver.link == GCAD_LINK_INIT && driver.endpoint_out == 0x04 && driver.input_bytes == 64);
    CHECK(bus.outputs.size() == 1 && sent(0, {0x80, 0x01}));
    CHECK(bus.requests[input].pending && !bus.requests[output].pending);
    // The pad's own status announcement from being plugged in, then the answer.
    answer(0x01);
    CHECK(bus.outputs.size() == 2 && sent(1, {0x80, 0x02}));
    CHECK(!bus.requests[input].pending && bus.requests[output].pending);
    bus.Reply(output, 2);
    CHECK(bus.requests[input].pending);
    send(SwitchReport(0, 0, 0));  // something else: read again
    CHECK(bus.requests[input].pending && bus.outputs.size() == 2);
    answer(0x01);  // a late answer to an earlier message: read past
    CHECK(bus.requests[input].pending && bus.outputs.size() == 2);
    // The answer may take most of GCAD_SWITCH_ANSWER_MS.
    bus.clock += GCAD_SWITCH_ANSWER_MS - 1;
    gcad_tick(&bus.hub.adapter, bus.clock);
    CHECK(bus.outputs.size() == 2);
    answer(0x02);
    // The faster link inside the pad, then the handshake again.
    CHECK(bus.outputs.size() == 3 && sent(2, {0x80, 0x03}));
    bus.Reply(output, 2);
    answer(0x03);
    CHECK(bus.outputs.size() == 4 && sent(3, {0x80, 0x02}));
    bus.Reply(output, 2);
    answer(0x02);
    CHECK(bus.outputs.size() == 5 && sent(4, {0x80, 0x04}));
    bus.Reply(output, 2);
    // No answer to 80 04: the subcommand for full reports follows at once.
    CHECK(bus.outputs.size() == 6 &&
          sent(5, {0x01, 0x00, 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40, 0x03, 0x30}));
    CHECK(!bus.requests[input].pending);
    bus.Reply(output, 12);
    CHECK(driver.link == GCAD_LINK_POLL && bus.requests[input].pending);
    CHECK(bus.Count(GCAD_HID_SWITCH) == 1 && bus.Count(GCAD_HID_POLL) == 1);
    for (const auto& diagnostic : bus.diagnostics) {
        if (diagnostic.step == GCAD_HID_SWITCH) CHECK(diagnostic.detail == 0x0F);
    }
    // Every start-up read is logged with the message sent last, its
    // length and its first five bytes.
    CHECK(bus.Count(GCAD_HID_SWITCH_READ) == 6);
    for (const auto& diagnostic : bus.diagnostics) {
        if (diagnostic.step != GCAD_HID_SWITCH_READ) continue;
        CHECK(diagnostic.detail == (0x01u | 64u << 8));
        CHECK(static_cast<std::uint32_t>(diagnostic.result) == 0x81010000u);
        break;
    }

    // The sticks' origin takes three steady readings at rest; until then
    // the pad stays out of the ports.
    gcad_pad pads[GCAD_PORTS]{};
    send(SwitchReport(0x08, 0, 0, 0x7A0, 0x845));
    send(SwitchReport(0x08, 0, 0, 0x7A2, 0x846));
    CHECK(gcad_read_ports(&bus.hub.adapter, 0, pads, bus.clock) == 0);
    send(SwitchReport(0x08, 0, 0, 0x7A1, 0x845));
    CHECK(gcad_read_ports(&bus.hub.adapter, 0, pads, bus.clock) == 1);
    CHECK(pads[0].buttons == GCAD_PAD_A && pads[0].stick_x == 0 && pads[0].stick_y == 0);
    // The answers and the subcommand's own 0x21 are no bad reports.
    answer(0x01);
    CHECK(driver.bad_reports == 0 && bus.Count(GCAD_HID_SHORT) == 0);
    // Pushed all the way right, from that origin.
    send(SwitchReport(0x80, 0x02, 0, 0x7A8 + 1500, 0x848));
    CHECK(gcad_read_ports(&bus.hub.adapter, 0, pads, bus.clock) == 1);
    CHECK(pads[0].buttons == (GCAD_PAD_R | GCAD_PAD_START) && pads[0].trigger_r == 255);
    CHECK(pads[0].stick_x == 104 && pads[0].stick_y == 0);
    // The game's rumble is not sent: the pad has no motor as RiftWii sees it.
    gcad_rumble(&bus.hub.adapter, 0, 1);
    send(SwitchReport(0, 0, 0));
    CHECK(!bus.requests[output].pending && bus.outputs.size() == 6);
    // Unplugged: the poll fails, and the next list drops it.
    bus.Reply(input, -7022);
    CHECK(driver.link == GCAD_LINK_FAILED);
    bus.List({});
    CHECK(driver.dev_id == GCAD_NO_DEVICE);
}

// A pad that answers nothing (the menu already started it, or a
// look-alike): each message waits GCAD_SWITCH_ANSWER_MS for its answer,
// each handshake is sent once more, a late answer to an earlier message
// is read past, and the one read left out becomes the first poll.
void SwitchPadStarted() {
    const unsigned input = GCAD_TAGS + GCAD_TAG_IN;
    const unsigned output = GCAD_TAGS + GCAD_TAG_OUT;
    Bus bus(5);
    SwitchOnly(bus.hub.catalog);
    bus.List({{11, GCAD_SWITCH_VID_PID}});
    bus.Settle();
    auto& driver = bus.hub.pads[0];
    const auto answer = [&](Bus& on, gcad& pad, std::uint8_t command) {
        std::memset(pad.in_data, 0, sizeof(pad.in_data));
        pad.in_data[0] = 0x81;
        pad.in_data[1] = command;
        on.Reply(input, 64);
    };
    const auto stream = [&](unsigned reads) {
        for (unsigned i = 0; i < reads; ++i) {
            const auto report = SwitchReport(0, 0, 0);
            std::memcpy(driver.in_data, report.data(), report.size());
            bus.Reply(input, 64);
        }
    };
    // A full wait without an answer, then the message that follows it.
    const auto unanswered = [&](std::uint8_t next) {
        bus.Reply(output, 2);
        const auto before = bus.outputs.size();
        bus.clock += GCAD_SWITCH_ANSWER_MS - 1;
        gcad_tick(&bus.hub.adapter, bus.clock);
        CHECK(bus.outputs.size() == before);
        bus.clock += 1;
        gcad_tick(&bus.hub.adapter, bus.clock);
        CHECK(bus.outputs.size() == before + 1 && bus.outputs.back().payload[0] == 0x80 &&
              bus.outputs.back().payload[1] == next);
    };
    CHECK(driver.link == GCAD_LINK_INIT && bus.outputs.size() == 1 && bus.requests[input].pending);
    // The Bus already let 80 01 out; its wait runs from there.
    bus.clock += GCAD_SWITCH_ANSWER_MS - 1;
    gcad_tick(&bus.hub.adapter, bus.clock);
    CHECK(bus.outputs.size() == 1);
    bus.clock += 1;
    gcad_tick(&bus.hub.adapter, bus.clock);
    CHECK(bus.outputs.size() == 2 && bus.outputs[1].payload[1] == 0x02 && bus.requests[output].pending);
    // The status answer, late, while 80 02 is out: read past, and read on.
    answer(bus, driver, 0x01);
    CHECK(bus.requests[input].pending && bus.outputs.size() == 2);
    unanswered(0x02);  // the handshake once more
    unanswered(0x03);
    unanswered(0x02);  // the handshake again
    unanswered(0x02);  // and once more
    unanswered(0x04);
    bus.Reply(output, 2);
    CHECK(bus.outputs.size() == 8 && bus.outputs[7].payload[0] == 0x01);
    bus.Reply(output, 12);
    CHECK(driver.link == GCAD_LINK_POLL && bus.requests[input].pending);
    CHECK(bus.Count(GCAD_HID_SWITCH) == 1);
    for (const auto& diagnostic : bus.diagnostics) {
        if (diagnostic.step == GCAD_HID_SWITCH) CHECK(diagnostic.detail == (0x02u | 0x08u) << 4);
    }
    stream(3);
    gcad_pad pads[GCAD_PORTS]{};
    CHECK(gcad_read_ports(&bus.hub.adapter, 0, pads, bus.clock) == 1 && pads[0].buttons == 0);
    // Silent for GCAD_RESCAN_MS in play: the start-up runs again, once at
    // a time, with the read that is still out.
    bus.clock += GCAD_RESCAN_MS - 1;
    gcad_tick(&bus.hub.adapter, bus.clock);
    CHECK(driver.link == GCAD_LINK_POLL && bus.outputs.size() == 8);
    bus.clock += 1;
    gcad_tick(&bus.hub.adapter, bus.clock);
    CHECK(driver.link == GCAD_LINK_INIT && bus.outputs.size() == 9 && bus.outputs[8].payload[1] == 0x01);
    CHECK(bus.requests[input].pending && bus.requests[output].pending);
    gcad_tick(&bus.hub.adapter, bus.clock + GCAD_RESCAN_MS - 1);
    CHECK(bus.outputs.size() == 9);
    CHECK(gcad_read_ports(&bus.hub.adapter, 0, pads, bus.clock) == 0);
    // Input again once it is started: SWITCH_READS input reports move each
    // answered message on. While the origin is taken anew the pad counts
    // as heard from, so the start-up doesn't run once more.
    bus.Reply(output, 2);
    for (unsigned message = 0; message < 4; ++message) {
        stream(8);
        bus.Reply(output, 2);
    }
    CHECK(bus.outputs.size() == 14 && bus.outputs[12].payload[1] == 0x04);
    bus.Reply(output, 12);
    CHECK(driver.link == GCAD_LINK_POLL);
    bus.clock += GCAD_RESCAN_MS;
    stream(1);  // the first of the three the origin waits for
    gcad_tick(&bus.hub.adapter, bus.clock);
    CHECK(driver.link == GCAD_LINK_POLL && bus.outputs.size() == 14);
    // The reads logged stop at 16 per plug-in, however often it runs.
    CHECK(bus.Count(GCAD_HID_SWITCH_READ) == 16);

    // The handshake's answer to its first try, while the second goes out:
    // it counts, and the next message follows once the second is out.
    Bus late(5);
    SwitchOnly(late.hub.catalog);
    late.List({{11, GCAD_SWITCH_VID_PID}});
    late.Settle();
    auto& slow = late.hub.pads[0];
    answer(late, slow, 0x01);
    late.Reply(output, 2);
    late.clock += GCAD_SWITCH_ANSWER_MS;
    gcad_tick(&late.hub.adapter, late.clock);
    CHECK(late.outputs.size() == 3 && late.outputs[2].payload[1] == 0x02 && late.requests[output].pending);
    answer(late, slow, 0x02);
    CHECK(late.outputs.size() == 3 && !late.requests[input].pending);
    late.Reply(output, 2);
    CHECK(late.outputs.size() == 4 && late.outputs[3].payload[1] == 0x03 && late.requests[output].pending);
    late.Reply(output, 2);
    CHECK(late.requests[input].pending);
    answer(late, slow, 0x03);
    late.Reply(output, 2);
    answer(late, slow, 0x02);
    late.Reply(output, 2);
    late.Reply(output, 12);
    CHECK(slow.link == GCAD_LINK_POLL && late.outputs.size() == 7);
    CHECK(late.Count(GCAD_HID_SWITCH) == 1);
    for (const auto& diagnostic : late.diagnostics) {
        if (diagnostic.step == GCAD_HID_SWITCH) CHECK(diagnostic.detail == (0x0Fu | 0x02u << 4));
    }
    CHECK(riftwii::describe_hid_diagnostic(GCAD_SWITCH_VID_PID, GCAD_HID_SWITCH | (0x2Fu << 8), 0).find(
              "handshake answered on the second try") != std::string::npos);

    // Input already flowing while it waits for an answer: after
    // SWITCH_READS reads of it the next message goes.
    Bus flowing(4);
    SwitchOnly(flowing.hub.catalog);
    flowing.List({{11, GCAD_SWITCH_VID_PID}});
    flowing.Settle();
    auto& streaming = flowing.hub.pads[0];
    CHECK(streaming.link == GCAD_LINK_INIT && flowing.outputs.size() == 1);
    for (unsigned i = 0; i < 8; ++i) {
        CHECK(flowing.requests[input].pending && flowing.outputs.size() == 1);
        const auto report = SwitchReport(0, 0, 0);
        std::memcpy(streaming.in_data, report.data(), report.size());
        flowing.Reply(input, 64);
    }
    CHECK(flowing.outputs.size() == 2 && flowing.outputs[1].payload[0] == 0x80 &&
          flowing.outputs[1].payload[1] == 0x02);
}

// A start-up message that never finishes going out (the pad takes
// nothing, though still listed): after GCAD_RESCAN_MS it is cancelled,
// again after each GCAD_RESCAN_MS while it stays out (the cancel refused,
// or failing); then the read still out on the failed link, after
// GCAD_RELINK_MS; and the link starts over. A message that goes out after
// all, cancelled or not, leaves nothing behind: the next one stuck is
// cancelled too.
void SwitchPadStuck(unsigned version) {
    const unsigned input = GCAD_TAGS + GCAD_TAG_IN;
    const unsigned output = GCAD_TAGS + GCAD_TAG_OUT;
    const unsigned stop = GCAD_TAGS + GCAD_TAG_STOP;
    Bus bus(version);
    SwitchOnly(bus.hub.catalog);
    bus.List({{11, GCAD_SWITCH_VID_PID}});
    bus.Settle();
    auto& driver = bus.hub.pads[0];
    const auto cancelled = [&](bool out) {
        if (!bus.requests[stop].pending) return false;
        if (version == 4) {
            return bus.requests[stop].command == GCAD_V4_CANCEL_INTERRUPT &&
                   driver.stop_msg[4] == (out ? driver.endpoint_out : driver.endpoint_in);
        }
        return bus.requests[stop].command == GCAD_V5_CANCEL_ENDPOINT && driver.stop_msg[8] == (out ? 2 : 1);
    };
    const auto wait = [&](std::uint32_t ms) {
        bus.clock += ms - 1;
        gcad_tick(&bus.hub.adapter, bus.clock);
        CHECK(!bus.requests[stop].pending);
        bus.clock += 1;
        gcad_tick(&bus.hub.adapter, bus.clock);
    };
    // 80 01 unanswered: 80 02 goes, with the read still out.
    bus.clock += GCAD_SWITCH_ANSWER_MS;
    gcad_tick(&bus.hub.adapter, bus.clock);
    CHECK(bus.outputs.size() == 2 && bus.requests[output].pending && bus.requests[input].pending);
    // The first cancel refused: asked again GCAD_RESCAN_MS later.
    bus.refuse_slot = stop;
    wait(GCAD_RESCAN_MS);
    CHECK(!bus.requests[stop].pending && bus.requests[output].pending);
    CHECK(bus.Count(GCAD_HID_POLL) == 0);  // not logged as the first poll
    bus.refuse_slot = GCAD_REQUESTS;
    wait(GCAD_RESCAN_MS);
    CHECK(cancelled(true));
    gcad_tick(&bus.hub.adapter, bus.clock + GCAD_RESCAN_MS);  // one at a time
    // That cancel fails and the message stays out: asked again.
    bus.Reply(stop, -4);
    CHECK(driver.link == GCAD_LINK_INIT && bus.requests[output].pending);
    wait(GCAD_RESCAN_MS);
    CHECK(cancelled(true));
    bus.Reply(stop);
    bus.Reply(output, -22);
    CHECK(driver.link == GCAD_LINK_FAILED && bus.requests[input].pending);
    // The read still out holds back the next start: cancelled after
    // GCAD_RELINK_MS, and the start-up runs from its start.
    wait(GCAD_RELINK_MS);
    CHECK(cancelled(false) && driver.link == GCAD_LINK_FAILED);
    bus.Reply(input, -22);
    bus.Reply(stop);
    CHECK(!bus.requests[input].pending && !bus.requests[output].pending && bus.outputs.size() == 2);
    bus.clock += GCAD_RELINK_MS;
    bus.Settle();
    CHECK(driver.link == GCAD_LINK_INIT && bus.outputs.size() == 3 && bus.outputs[2].payload[1] == 0x01);

    // A cancelled message that went out after all: the start-up goes on,
    // and the next message stuck is cancelled as well.
    Bus late(version);
    SwitchOnly(late.hub.catalog);
    late.List({{11, GCAD_SWITCH_VID_PID}});
    late.Settle();
    auto& pad = late.hub.pads[0];
    const auto answer = [&](std::uint8_t command) {
        std::memset(pad.in_data, 0, sizeof(pad.in_data));
        pad.in_data[0] = 0x81;
        pad.in_data[1] = command;
        late.Reply(input, 64);
    };
    answer(0x01);
    CHECK(late.outputs.size() == 2 && late.requests[output].pending);
    late.clock += GCAD_RESCAN_MS;
    gcad_tick(&late.hub.adapter, late.clock);
    CHECK(late.requests[stop].pending);
    late.Reply(output, 2);
    late.Reply(stop);
    answer(0x02);
    CHECK(pad.link == GCAD_LINK_INIT && late.outputs.size() == 3 && late.outputs[2].payload[1] == 0x03);
    late.clock += GCAD_RESCAN_MS;
    gcad_tick(&late.hub.adapter, late.clock);
    CHECK(late.requests[stop].pending && late.requests[output].pending);

    // The read fails while a message is still out: the failed link's
    // message is cancelled after GCAD_RELINK_MS, and the link starts over.
    Bus failing(version);
    SwitchOnly(failing.hub.catalog);
    failing.List({{11, GCAD_SWITCH_VID_PID}});
    failing.Settle();
    auto& broken = failing.hub.pads[0];
    failing.clock += GCAD_SWITCH_ANSWER_MS;
    gcad_tick(&failing.hub.adapter, failing.clock);
    CHECK(failing.requests[output].pending && failing.requests[input].pending);
    failing.Reply(input, -22);
    CHECK(broken.link == GCAD_LINK_FAILED && failing.requests[output].pending);
    failing.clock += GCAD_RELINK_MS - 1;
    gcad_tick(&failing.hub.adapter, failing.clock);
    CHECK(!failing.requests[stop].pending);
    failing.clock += 1;
    gcad_tick(&failing.hub.adapter, failing.clock);
    CHECK(failing.requests[stop].pending && failing.requests[stop].command ==
          (version == 4 ? GCAD_V4_CANCEL_INTERRUPT : GCAD_V5_CANCEL_ENDPOINT));
    CHECK(version == 4 ? broken.stop_msg[4] == broken.endpoint_out : broken.stop_msg[8] == 2);
    failing.Reply(output, -22);
    // The cancel is still out: the next start waits for it as well, and a
    // device list that still has the pad (settled too, on v5) leaves it.
    failing.clock += GCAD_RELINK_MS;
    gcad_tick(&failing.hub.adapter, failing.clock);
    CHECK(broken.link == GCAD_LINK_FAILED && failing.requests[stop].pending && failing.outputs.size() == 2);
    failing.List({{11, GCAD_SWITCH_VID_PID}});
    failing.clock += GCAD_SETTLE_MS;
    gcad_tick(&failing.hub.adapter, failing.clock);
    CHECK(broken.link == GCAD_LINK_FAILED && failing.requests[stop].pending && failing.outputs.size() == 2);
    auto& change = failing.requests[GCAD_TAG_CHANGE];
    if (change.pending && change.command == GCAD_V5_ATTACH_FINISH) failing.Reply(GCAD_TAG_CHANGE);
    // Its answer lets the next start go at once.
    failing.Reply(stop);
    gcad_tick(&failing.hub.adapter, failing.clock);
    CHECK(broken.link != GCAD_LINK_FAILED);
    failing.clock += GCAD_RELINK_MS;
    failing.Settle();
    CHECK(broken.link == GCAD_LINK_INIT && failing.outputs.size() == 3 && failing.outputs[2].payload[1] == 0x01);
}

// A failing device list is asked again every GCAD_RESCAN_MS: each kind of
// discovery record (asked, answered) repeats only with a new result, so a
// game whose trace writes stall cannot fill its queue with them.
void DiscoveryRepeats() {
    Bus bus(5);
    CHECK(bus.discoveries == 1);  // asked
    bus.Reply(GCAD_TAG_CHANGE, -4);
    CHECK(bus.discoveries == 2);  // answered -4
    for (unsigned retry = 0; retry < 5; ++retry) {
        bus.clock += GCAD_RESCAN_MS + 1;
        gcad_tick(&bus.hub.adapter, bus.clock);
        bus.Reply(GCAD_TAG_CHANGE, -4);
    }
    CHECK(bus.discoveries == 2);
    bus.clock += GCAD_RESCAN_MS + 1;
    gcad_tick(&bus.hub.adapter, bus.clock);
    bus.List({{11, 0x12345678}});
    CHECK(bus.discoveries == 3);  // answered with one device
}

void RumbleAndControl() {
    Bus bus(5, Config("Rumble=1\nRumbleType=1\nRumbleDataLen=4\nRumbleDataOn=AA,BB,CC,DD\n"
                      "RumbleDataOff=0,0,0,0\nRumbleTransferLen=2\nRumbleTransfers=2\n"));
    bus.List({{11, 0x12345678}});
    bus.Settle();
    bus.Report(0, 1);
    bus.Settle(); // complete the initial motor-off command
    gcad_pad pads[4]{};
    gcad_read_ports(&bus.hub.adapter, 0, pads, bus.clock);
    gcad_rumble(&bus.hub.adapter, 0, 1);
    bus.Report(0, 1);
    auto& out = bus.requests[GCAD_TAGS + GCAD_TAG_OUT];
    CHECK(out.pending && out.bytes == 2 && out.payload[0] == 0xAA && out.payload[1] == 0xBB);
    bus.Reply(GCAD_TAGS + GCAD_TAG_OUT);
    CHECK(out.pending && out.payload[0] == 0xCC && out.payload[1] == 0xDD);
    bus.Reply(GCAD_TAGS + GCAD_TAG_OUT);
    CHECK(bus.hub.pads[0].port[0].rumble_sent == 1);

    Bus control(5, "VID=054C\nPID=0268\nPolltype=0\nA=2,40\n");
    control.List({{11, 0x054C0268}});
    control.Settle();
    CHECK(control.hub.pads[0].link == GCAD_LINK_POLL);
    const auto& in = control.requests[GCAD_TAGS + GCAD_TAG_IN];
    CHECK(in.pending && in.command == GCAD_V5_CONTROL && in.bytes == 49);
    control.hub.pads[0].in_data[2] = 0x40;
    control.Reply(GCAD_TAGS + GCAD_TAG_IN, 49);
    CHECK(gcad_read_ports(&control.hub.adapter, 0, pads, control.clock) == 1);
    CHECK(pads[0].buttons == GCAD_PAD_A);
}

}  // namespace

extern "C" {
int32_t gcad_env_ioctl(gcad* driver, uint32_t tag, uint32_t command, void*, uint32_t, void* out, uint32_t bytes) {
    auto& bus = *static_cast<Bus*>(driver->env_ctx);
    if (bus.refuse_slot == GCAD_REQUEST_SLOT(tag)) return -22;
    auto& request = bus.requests[GCAD_REQUEST_SLOT(tag)];
    CHECK(!request.pending);
    request = {};
    request.pending = true;
    request.driver = driver;
    request.tag = tag;
    request.command = command;
    request.output = out;
    request.bytes = bytes;
    request.fd = driver->fd;
    if (driver->owner && driver->dev_id != GCAD_NO_DEVICE) bus.devices_asked.push_back(driver->dev_id);
    if (driver->version == 4 && command == GCAD_V4_INTERRUPT_OUT) {
        request.bytes = gcad_get32(driver->out_msg + 24);
        std::memcpy(request.payload.data(), driver->out_data, request.bytes);
        bus.outputs.push_back(request);
    }
    return 0;
}

int32_t gcad_env_ioctlv(gcad* driver, uint32_t tag, uint32_t command, void* message, uint32_t message_bytes,
                       void* data, uint32_t bytes, int data_in) {
    const auto result = gcad_env_ioctl(driver, tag, command, nullptr, 0, data, bytes);
    if (result < 0) return result;
    auto& bus = *static_cast<Bus*>(driver->env_ctx);
    auto& sent = bus.requests[GCAD_REQUEST_SLOT(tag)].message;
    std::memcpy(sent.data(), message, message_bytes < sent.size() ? message_bytes : sent.size());
    if (data_in && bytes) std::memcpy(bus.requests[GCAD_REQUEST_SLOT(tag)].payload.data(), data, bytes);
    if (data_in && command == GCAD_V5_INTERRUPT) bus.outputs.push_back(bus.requests[GCAD_REQUEST_SLOT(tag)]);
    return 0;
}
uint32_t gcad_env_address(gcad*, void*) { return 0; }
void gcad_env_flush(gcad*, void*, uint32_t) {}
void gcad_env_invalidate(gcad*, void*, uint32_t) {}
void gcad_env_event(gcad* driver, uint32_t code, uint32_t a, int32_t b) {
    auto& bus = *static_cast<Bus*>(driver->env_ctx);
    if (code == GCAD_EV_HID_MISSING) ++bus.missing;
    if (code == GCAD_EV_HID_FOUND) ++bus.found;
    if (code == GCAD_EV_HID_LOST) ++bus.lost;
    if (code == GCAD_EV_HID_LIST) ++bus.discoveries;
    if (code == GCAD_EV_HID_DIAG) bus.diagnostics.push_back({a & 255u, a >> 8, b});
}
}

// A code build's packed layout (#496): one pad link for one configured pad
// plugged in, the list owner only as long as its version's list. The pad
// works as in the hub; a second configured pad finds no link and waits;
// nothing is written past the state.
void GameLayout(unsigned version) {
    Bus bus(version, 1, -1, false);
    CHECK(bus.owner->peer_count == 1 && bus.owner->peer_stride == GCAD_LINK_BYTES);
    CHECK(GCAD_LINK_BYTES < GCAD_OWNER_BYTES(version) && GCAD_OWNER_BYTES(version) <= sizeof(gcad));
    CHECK(bus.game_bytes < sizeof(gcad_hub));
    bus.List({{11, 0x12345678}, {12, 0x12345678}, {13, 0x99990001}});
    bus.Settle();
    CHECK(bus.Pad(0).link == GCAD_LINK_POLL && bus.Pad(0).dev_id == 11);
    CHECK(bus.found == 1 && bus.missing == 1);
    bus.Report(0, 1);
    gcad_pad pads[GCAD_PORTS]{};
    CHECK(gcad_read_ports(bus.owner, 0, pads, bus.clock) == 0x1u);
    CHECK(pads[0].buttons == GCAD_PAD_A);
    // Unplugged: IOS hands back the old pad's read, then the new list; the
    // waiting pad takes the link.
    if (bus.requests[GCAD_TAGS + GCAD_TAG_IN].pending) bus.Reply(GCAD_TAGS + GCAD_TAG_IN, -1);
    bus.List({{12, 0x12345678}});
    bus.Settle();
    CHECK(bus.Pad(0).link == GCAD_LINK_POLL && bus.Pad(0).dev_id == 12);
    gcad_stop(bus.owner, bus.clock);
    CHECK(bus.GuardIntact());
}

// Two configured pads plugged in at a code build's start (#496): two
// packed links, each set up and read on its own (a link spaced as a whole
// gcad would land the second on the first's bytes or past the state).
void GameLayoutTwo(unsigned version) {
    Bus bus(version, 2, -1, false);
    CHECK(bus.owner->peer_count == 2 && bus.owner->peer_stride == GCAD_LINK_BYTES);
    bus.List({{11, 0x12345678}, {12, 0x12345678}, {13, 0x99990001}});
    bus.Settle();
    CHECK(bus.Pad(0).link == GCAD_LINK_POLL && bus.Pad(0).dev_id == 11);
    CHECK(bus.Pad(1).link == GCAD_LINK_POLL && bus.Pad(1).dev_id == 12);
    CHECK(bus.found == 2 && bus.missing == 1);
    bus.Report(0, 1);
    bus.Report(1, 2);
    gcad_pad pads[GCAD_PORTS]{};
    CHECK(gcad_read_ports(bus.owner, 0, pads, bus.clock) == 0x3u);
    CHECK(pads[0].buttons == GCAD_PAD_A && pads[1].buttons == GCAD_PAD_B);
    gcad_stop(bus.owner, bus.clock);
    CHECK(bus.GuardIntact());
}

// A pad link holds one port of the adapter's four (GCAD_LINK_BYTES ends
// after port[0]): a pad's set-up, reports, rumble, going quiet and being
// unplugged stay in its own bytes, and the idle link packed right after it
// is left as it was. The list owner keeps all four ports, dormant or not.
void LinkKeepsToItsBytes(unsigned version) {
    Bus bus(version, 2, -1, false,
            Config("Rumble=1\nRumbleType=1\nRumbleDataLen=4\nRumbleDataOn=AA,BB,CC,DD\n"
                   "RumbleDataOff=0,0,0,0\nRumbleTransferLen=2\nRumbleTransfers=2\n"));
    CHECK(bus.owner->port_count == GCAD_PORTS);
    CHECK(bus.Pad(0).port_count == 1 && bus.Pad(1).port_count == 1);
    bus.List({{11, 0x12345678}});
    bus.Settle();
    CHECK(bus.Pad(0).link == GCAD_LINK_POLL && bus.Pad(1).dev_id == GCAD_NO_DEVICE);
    std::vector<std::uint8_t> idle(GCAD_LINK_BYTES);
    std::memcpy(idle.data(), &bus.Pad(1), GCAD_LINK_BYTES);
    bus.Report(0, 1);
    bus.Settle();  // the first motor-off command goes out
    gcad_pad pads[GCAD_PORTS]{};
    CHECK(gcad_read_ports(bus.owner, 0, pads, bus.clock) == 0x1u);
    // Rumble on and off: each goes out from the next report (two transfers
    // each), and only into this link's port.
    const unsigned output = GCAD_TAGS + GCAD_TAG_OUT;
    auto& out = bus.requests[output];
    gcad_rumble(bus.owner, 0, 1);
    bus.Report(0, 1);
    CHECK(out.pending && out.bytes == 2 && out.payload[0] == 0xAA && out.payload[1] == 0xBB);
    bus.Reply(output);
    CHECK(out.pending && out.payload[0] == 0xCC && out.payload[1] == 0xDD);
    bus.Reply(output);
    CHECK(bus.Pad(0).port[0].rumble_sent == 1);
    CHECK(std::memcmp(idle.data(), &bus.Pad(1), GCAD_LINK_BYTES) == 0);
    gcad_rumble(bus.owner, 0, 0);
    bus.Report(0, 1);
    CHECK(out.pending && out.payload[0] == 0 && out.payload[1] == 0);
    bus.Reply(output);
    CHECK(out.pending);
    bus.Reply(output);
    CHECK(bus.Pad(0).port[0].rumble_sent == 0);
    // No report for longer than GCAD_TIMEOUT_MS: the pad reads as unplugged.
    bus.clock += GCAD_TIMEOUT_MS + 1;
    gcad_tick(bus.owner, bus.clock);
    CHECK(gcad_read_ports(bus.owner, 0, pads, bus.clock) == 0u);
    if (bus.requests[GCAD_TAGS + GCAD_TAG_IN].pending) bus.Reply(GCAD_TAGS + GCAD_TAG_IN, -1);
    bus.List({});
    bus.Settle();
    CHECK(std::memcmp(idle.data(), &bus.Pad(1), GCAD_LINK_BYTES) == 0);
    gcad_stop(bus.owner, bus.clock);
    CHECK(bus.GuardIntact());

    Bus dormant(5, 1, 77, true);
    CHECK(dormant.owner->port_count == GCAD_PORTS);
}

// The state's sizes: a v5 list owner stops before the descriptor list only
// v4 fills; a dormant owner keeps its four ports; a link keeps one.
void StateSizes() {
    CHECK(GCAD_LINK_BYTES >= offsetof(gcad, port) + sizeof(gcad_port_state));
    CHECK(GCAD_LINK_BYTES < offsetof(gcad, port) + 2 * sizeof(gcad_port_state) + 32);
    CHECK(GCAD_LINK_BYTES < GCAD_DORMANT_BYTES);
    CHECK(GCAD_DORMANT_BYTES >= offsetof(gcad, port) + GCAD_PORTS * sizeof(gcad_port_state));
    CHECK(GCAD_DORMANT_BYTES <= offsetof(gcad, ignored_count) + 31u);
    CHECK(GCAD_OWNER_BYTES(5) <= offsetof(gcad, descriptors));
    CHECK(GCAD_OWNER_BYTES(5) >= offsetof(gcad, change) + 0x180u);
    CHECK(GCAD_OWNER_BYTES(4) >= sizeof(gcad));
    CHECK(GCAD_OWNER_BYTES(4) % 32 == 0 && GCAD_OWNER_BYTES(5) % 32 == 0 && GCAD_LINK_BYTES % 32 == 0);
    // The catalog's two device lists are the short ones a game carries.
    CHECK(sizeof(((rthid_catalog*)nullptr)->known) == RTHID_KNOWN_MAX * sizeof(rthid_device));
    CHECK(sizeof(((rthid_catalog*)nullptr)->ven_known) == RTHID_VEN_KNOWN_MAX * sizeof(rthid_device));
    // An ordinary launch's links: the pads plugged in, the models away and
    // one spare, at most four.
    CHECK(gcad_links_for_launch(0, 0) == 1);
    CHECK(gcad_links_for_launch(1, 0) == 2);
    CHECK(gcad_links_for_launch(0, 1) == 2);
    CHECK(gcad_links_for_launch(2, 0) == 3);
    CHECK(gcad_links_for_launch(1, 1) == 3);
    CHECK(gcad_links_for_launch(3, 0) == 4);
    CHECK(gcad_links_for_launch(2, 3) == GCAD_HID_PADS);
    CHECK(gcad_links_for_launch(4, 0) == GCAD_HID_PADS);
}

// Only Xbox 360 pads at a code build's start (#496): the /dev/usb/hid
// owner lies dormant (no list asked for, a pad link's size) and the ven
// list's pad takes the one link.
void GameLayoutXboxOnly() {
    constexpr std::int32_t kVenFd = 77;
    Bus bus(5, 1, kVenFd, true);
    CHECK(!bus.requests[GCAD_TAG_CHANGE].pending);
    const unsigned ven_change = GCAD_VEN_SLOT * GCAD_TAGS + GCAD_TAG_CHANGE;
    CHECK(bus.requests[ven_change].pending && bus.requests[ven_change].fd == kVenFd);
    bus.VenList({{Bus::VenId(0), 0x045E028E}, {Bus::VenId(1), 0x045E028E}});
    bus.Settle();
    CHECK(!bus.requests[GCAD_TAG_CHANGE].pending);
    gcad& pad = bus.Pad(0);
    CHECK(pad.ven && pad.fd == kVenFd && pad.link == GCAD_LINK_POLL && pad.dev_id == Bus::VenId(0));
    CHECK(pad.mapping != nullptr && pad.mapping->vid == 0x045E && pad.mapping->pid == 0x028E);
    std::memset(pad.in_data, 0, sizeof(pad.in_data));
    pad.in_data[1] = 0x14;
    pad.in_data[3] = 0x10;  // A
    bus.Reply(GCAD_TAGS + GCAD_TAG_IN, 20);
    gcad_pad pads[GCAD_PORTS]{};
    CHECK(gcad_read_ports(bus.owner, 0, pads, bus.clock) == 0x1u);
    CHECK(pads[0].buttons == GCAD_PAD_A);
    gcad_stop(bus.owner, bus.clock);
    CHECK(bus.GuardIntact());
}

int main() {
    ParserAndReports();
    ExtraKeys();
    LegacyConfigs();
    SetupDiagnostics(4);
    SetupDiagnostics(5);
    SetupFailures();
    SharedDriver(4);
    SharedDriver(5);
    CompositeV4();
    CompositeV4FewLinks();
    CompositeV4SmallPackets();
    RumbleAndControl();
    XboxReports();
    XboxPads();
    SwitchReports();
    SwitchPad(4);
    SwitchPad(5);
    SwitchPadStarted();
    SwitchPadStuck(4);
    SwitchPadStuck(5);
    DiscoveryRepeats();
    GameLayout(4);
    GameLayout(5);
    GameLayoutTwo(4);
    GameLayoutTwo(5);
    GameLayoutXboxOnly();
    LinkKeepsToItsBytes(4);
    LinkKeepsToItsBytes(5);
    StateSizes();
    if (failures) std::cerr << failures << " failures\n";
    return failures ? 1 : 0;
}

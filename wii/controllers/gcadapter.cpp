// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2017 Alex Chadwick (wup-028-bslug) <https://github.com/Chadderz121/wup-028-bslug>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "gcadapter.hpp"
#include "hidpads.hpp"

#include <gccore.h>
#include <ogc/cache.h>
#include <ogc/ipc.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <ogc/usb.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "boot.hpp"
#include "loadersettings.hpp"
#include "log.hpp"
#include "usbcatalog.hpp"
#include "padhook.hpp"
#include "pentablet.h"
#include "skin.hpp"
#include "riftwii/hidconfig.hpp"

namespace riftwii::wii {
namespace {

gcad* g_state = nullptr;   // in MEM2, taken once (skin::Mem2Alloc)
std::int32_t g_fd = -1;    // RiftWii's own /dev/usb/hid, -1 on libogc's
bool g_running = false;
bool g_usb_enabled = false;
bool g_adapter_enabled = false;
std::uint32_t g_config_changes = 0;

// The driver's log events, queued in the IPC interrupt and written out
// by GcAdapterPoll (the log writes to the card).
struct Event {
    std::uint32_t code, a;
    std::int32_t b;
    std::uint32_t pad;
};
constexpr unsigned kEvents = 128;
Event g_events[kEvents];
volatile unsigned g_event_head = 0, g_event_tail = 0;
volatile unsigned g_events_lost = 0;
// The menu keeps the adapter running: a failure that repeats every
// second is logged this many times, then no more.
constexpr unsigned kErrorLines = 12;
unsigned g_error_lines = 0;

// The menu's USB storage started libogc's USB, which keeps v5's one
// device-change request pending, so ours is refused. The driver's lists
// then come from libogc's (a change it sees answers the waiting one) and
// its AttachFinish and the cancel are answered here.
bool g_shared = false;
// On libogc's handle (g_ogc) every device request goes through libogc as
// well: the ones below that libogc makes synchronously wait in g_ops
// for ServeShared, and the interrupt transfers are libogc's.
bool g_ogc = false;
// The adapter as libogc opened it (USB_OpenDevice), closed when the driver
// stops: left open, libogc's handle kept the adapter, and a disc game
// (the menu's IOS kept, nothing reloaded) could not take it.
s32 g_ogc_dev_fd[GCAD_INSTANCES] = {-1, -1, -1, -1, -1, -1};
volatile bool g_list_wanted = false;   // the driver's device list waits
volatile bool g_ogc_changed = false;   // libogc has a list not yet given
bool g_notify_armed = false;
std::uint32_t g_list_tag = 0;
void* g_list_out = nullptr;
int g_refused = 0;                     // what the refused request answered, logged once
struct Reply {
    std::uint32_t tag;
    std::int32_t result;
};
// The same for libogc's /dev/usb/ven list (wired Xbox 360 pads): its
// device-change notices answer the ven list's waiting request.
constexpr u8 kVenClass = 0xFF;  // libogc: any class but HID is the ven list
volatile bool g_ven_wanted = false;
volatile bool g_ven_changed = false;
bool g_ven_armed = false;
// Each ven device's interface number, from the last ven list: a v5 entry
// has it in byte 10. hid's device ids carry it in their top byte, ven's
// do not (0xE7 there, in Dolphin as on IOS by its hardware tests).
struct VenInterface {
    std::int32_t device;
    std::uint8_t number;
};
VenInterface g_ven_interfaces[32];
unsigned g_ven_interface_count = 0;

unsigned InterfaceOf(const gcad* driver) {
    if (!driver->ven) return static_cast<std::uint32_t>(driver->dev_id) >> 24;
    for (unsigned i = 0; i < g_ven_interface_count; ++i) {
        if (g_ven_interfaces[i].device == driver->dev_id) return g_ven_interfaces[i].number;
    }
    return 256;  // matches no interface
}
std::uint32_t g_ven_tag = 0;
void* g_ven_out = nullptr;
Reply g_replies[GCAD_REQUESTS];
unsigned g_reply_count = 0;
struct Op {
    std::uint32_t tag, cmd;
    std::int32_t dev;
    gcad* driver;
};
Op g_ops[GCAD_REQUESTS];
unsigned g_op_count = 0;

// The menu's use (GcAdapterMenuPads).
bool g_menu_started = false;   // the menu started the driver (not the test page)
bool g_menu_ended = false;
bool g_menu_allowed = false;  // GcAdapterMenuAllowStart
std::atomic<bool> g_menu_looked{false};  // GcAdapterMenuLooked
bool g_menu_failed = false;    // it would not start: not tried again
bool g_menu_said_off = false;
GcAdapterView g_menu_view;
bool g_menu_view_set = false;
u64 g_menu_checked = 0;
bool g_menu_missing = false;  // the menu's last look found no adapter in the USB list
u64 g_menu_end = 0;           // GcAdapterMenuEnd

std::uint32_t Now() { return static_cast<std::uint32_t>(gettime()); }

bool ListStep(std::uint32_t tag) {
    return (tag & 15u) == GCAD_TAG_CHANGE && g_state->change_step == GCAD_STEP_CHANGE;
}

s32 OnReply(s32 result, void* tag) {
    if (g_state == nullptr) return 0;
    const std::uint32_t t = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(tag));
    if (result < 0 && !g_shared && g_state->version == 5 && !g_state->stopping && ListStep(t)) {
        g_shared = true;
        g_refused = result;
        g_list_wanted = true;
        g_ogc_changed = true;  // libogc's current list answers it
        return 0;
    }
    gcad_on_reply(g_state, t, result, Now());
    return 0;
}

s32 OnOgcChange(s32 result, void* data) {
    (void)result;
    (void)data;
    g_notify_armed = false;
    g_ogc_changed = true;
    return 0;
}

s32 OnVenChange(s32 result, void* data) {
    (void)result;
    (void)data;
    g_ven_armed = false;
    g_ven_changed = true;
    return 0;
}

// A /dev/usb/ven device's reply as IOS gives it (rtgcad.c read_ven_info):
// its interface descriptor at 52, its endpoints from 64, 8 bytes each.
// True when that interface is a wired Xbox 360 pad's gamepad.
bool VenDescriptors(gcad* driver, const usb_interfacedesc& interface) {
    auto* out = driver->setup_out;
    std::memcpy(out + 52, &interface, 9);
    unsigned offset = 64;
    for (unsigned e = 0; e < interface.bNumEndpoints && offset + 8 <= GCAD_VEN_INFO_BYTES; ++e) {
        std::memcpy(out + offset, &interface.endpoints[e], 7);
        offset += 8;
    }
    return interface.bInterfaceClass == GCAD_XBOX_CLASS && interface.bInterfaceSubClass == GCAD_XBOX_SUBCLASS &&
           interface.bInterfaceProtocol == GCAD_XBOX_PROTOCOL;
}

// Both run with interrupts off (the driver's calls into the environment
// come from its IPC replies or from under _CPU_ISR_Disable).
void Answer(std::uint32_t tag, std::int32_t result) {
    if (g_reply_count < sizeof(g_replies) / sizeof(g_replies[0])) g_replies[g_reply_count++] = Reply{tag, result};
}

bool Defer(std::uint32_t tag, std::uint32_t cmd, std::int32_t dev, gcad* driver) {
    if (g_op_count >= sizeof(g_ops) / sizeof(g_ops[0])) return false;
    g_ops[g_op_count++] = Op{tag, cmd, dev, driver};
    return true;
}

// libogc already read the descriptors while opening the device. Rebuild
// the small IOS descriptor reply the shared driver consumes, keeping the
// interface for this device id and at most two interrupt endpoints.
int SharedDescriptors(gcad* driver) {
    usb_devdesc description{};
    const s32 result = USB_GetDescriptors(driver->dev_id, &description);
    if (result < 0) return result;
    bool found = false;
    bool usable_interface = false;
    auto* out = driver->setup_out;
    std::memset(out, 0, sizeof(driver->setup_out));
    for (unsigned c = 0; c < description.bNumConfigurations && !found; ++c) {
        const auto& config = description.configurations[c];
        for (unsigned i = 0; i < config.bNumInterfaces && !found; ++i) {
            const auto& interface = config.interfaces[i];
            if (interface.bInterfaceNumber != InterfaceOf(driver)) continue;
            found = true;
            if (driver->ven) {
                usable_interface = VenDescriptors(driver, interface);
                continue;
            }
            usable_interface = interface.bInterfaceClass == USB_CLASS_HID;
            out[36] = 18;
            out[37] = 1;
            out[56] = 9;
            out[57] = 2;
            std::memcpy(out + 68, &interface, 9);
            // hid's reply is 0x60 bytes: room for two interrupt endpoints.
            unsigned offset = 80;
            for (unsigned e = 0; e < interface.bNumEndpoints && offset + 8 <= 0x60; ++e) {
                const auto& endpoint = interface.endpoints[e];
                if ((endpoint.bmAttributes & 3u) != 3u) continue;
                std::memcpy(out + offset, &endpoint, 7);
                offset += 8;
            }
        }
    }
    USB_FreeDescriptors(&description);
    if (found && !usable_interface) {
        // A composite pad's audio interfaces must not retain libogc
        // device handles after the driver frees their candidate slots.
        s32& fd = g_ogc_dev_fd[driver->slot];
        if (fd >= 0) USB_CloseDevice(&fd);
        fd = -1;
    }
    DCFlushRange(out, sizeof(driver->setup_out));
    return found ? 0 : -4;
}

// Gives the shared mode's answers to the driver, and makes libogc's
// synchronous calls. Runs with interrupts on: libogc's calls use IPC.
void ServeShared() {
    if (!g_shared) return;
    if (g_refused != 0) {
        logf("GameCube adapter: the device list is libogc's (ours was refused, %d)\n", g_refused);
        g_refused = 0;
    }
    u32 level;
    Op ops[sizeof(g_ops) / sizeof(g_ops[0])];
    _CPU_ISR_Disable(level);
    const unsigned n_ops = g_op_count;
    std::memcpy(ops, g_ops, sizeof(ops));
    g_op_count = 0;
    _CPU_ISR_Restore(level);
    for (unsigned i = 0; i < n_ops; ++i) {
        s32 result = 0;
        if (ops[i].cmd == GCAD_V5_SUSPEND_RESUME) {
            // Resumes it and reads its descriptors, which v5 wants before
            // any transfer (libogc's USB_OpenDevice).
            s32 fd = -1;
            const gcad* driver = ops[i].driver;
            const unsigned vid = driver->mapping ? driver->mapping->vid : GCAD_VID_PID >> 16;
            const unsigned pid = driver->mapping ? driver->mapping->pid : GCAD_VID_PID & 0xFFFF;
            result = USB_OpenDevice(ops[i].dev, vid, pid, &fd);
            if (result >= 0 && fd >= 0) {
                s32& previous = g_ogc_dev_fd[driver->slot];
                if (previous >= 0 && previous != fd) USB_CloseDevice(&previous);
                previous = fd;
            }
        } else if (ops[i].cmd == GCAD_V5_GET_DEVICE_INFO) {
            result = SharedDescriptors(ops[i].driver);
        } else {
            result = USB_ClearHalt(ops[i].dev, 0);  // v5: cancels its control and interrupt transfers
        }
        _CPU_ISR_Disable(level);
        Answer(ops[i].tag, result);
        _CPU_ISR_Restore(level);
    }
    static usb_device_entry list[32] ATTRIBUTE_ALIGN(32);
    static_assert(sizeof(usb_device_entry) == 12, "v5 device entries are 12 bytes");
    u8 count = 0;
    bool have_list = false;
    if (g_list_wanted && g_ogc_changed) {
        g_ogc_changed = false;
        have_list = true;
        if (USB_GetDeviceListUnfiltered(list, 32, USB_CLASS_HID, &count) < 0) count = 0;
        rthid_device devices[RTHID_DEVICE_MAX];
        for (unsigned i = 0; i < count; ++i) {
            devices[i] = {list[i].device_id, (static_cast<std::uint32_t>(list[i].vid) << 16) | list[i].pid};
        }
        HidPadsRemember(devices, count);
    } else if (g_list_wanted && !g_notify_armed) {
        g_notify_armed = true;  // left set when refused: libogc has no HID list to follow
        USB_DeviceChangeNotifyAsync(USB_CLASS_HID, OnOgcChange, nullptr);
    }
    static usb_device_entry ven_list[32] ATTRIBUTE_ALIGN(32);
    u8 ven_count = 0;
    bool have_ven_list = false;
    if (g_ven_wanted && g_ven_changed) {
        g_ven_changed = false;
        have_ven_list = true;
        if (USB_GetDeviceListUnfiltered(ven_list, 32, kVenClass, &ven_count) < 0) ven_count = 0;
        rthid_device devices[RTHID_DEVICE_MAX];
        for (unsigned i = 0; i < ven_count; ++i) {
            devices[i] = {ven_list[i].device_id, (static_cast<std::uint32_t>(ven_list[i].vid) << 16) | ven_list[i].pid};
            g_ven_interfaces[i] = {ven_list[i].device_id, reinterpret_cast<const std::uint8_t*>(&ven_list[i])[10]};
        }
        g_ven_interface_count = ven_count;
        HidPadsRememberVen(devices, ven_count);
    } else if (g_ven_wanted && !g_ven_armed) {
        g_ven_armed = true;
        USB_DeviceChangeNotifyAsync(kVenClass, OnVenChange, nullptr);
    }
    _CPU_ISR_Disable(level);
    HidPadsCopyCatalog(reinterpret_cast<gcad_hub*>(g_state)->catalog);
    const std::uint32_t now = Now();
    Reply replies[sizeof(g_replies) / sizeof(g_replies[0])];
    const unsigned n = g_reply_count;
    std::memcpy(replies, g_replies, sizeof(replies));
    g_reply_count = 0;
    for (unsigned i = 0; i < n; ++i) gcad_on_reply(g_state, replies[i].tag, replies[i].result, now);
    if (have_list && g_list_wanted) {
        g_list_wanted = false;
        std::memset(g_list_out, 0, 0x180);
        std::memcpy(g_list_out, list, count * sizeof(usb_device_entry));
        DCFlushRange(g_list_out, 0x180);  // the driver invalidates it before reading
        gcad_on_reply(g_state, g_list_tag, count, now);
    }
    if (have_ven_list && g_ven_wanted) {
        g_ven_wanted = false;
        std::memset(g_ven_out, 0, 0x180);
        std::memcpy(g_ven_out, ven_list, ven_count * sizeof(usb_device_entry));
        DCFlushRange(g_ven_out, 0x180);
        gcad_on_reply(g_state, g_ven_tag, ven_count, now);
    }
    _CPU_ISR_Restore(level);
}

const char* StepName(unsigned step) {
    static const char* const names[] = {"list", "attach finish", "set protocol", "resume", "device info", "init",
                                        "rumble", "poll", "cancel", "set protocol"};
    return step < sizeof(names) / sizeof(names[0]) ? names[step] : "?";
}

bool ErrorLine() {
    if (g_error_lines > kErrorLines) return false;
    if (++g_error_lines > kErrorLines) {
        logf("GameCube adapter: more failures, no longer logged\n");
        return false;
    }
    return true;
}

void Drain() {
    while (g_event_tail != g_event_head) {
        const Event e = g_events[g_event_tail % kEvents];
        g_event_tail = g_event_tail + 1;
        if (e.pad && e.code != GCAD_EV_HID_DIAG &&
            (e.code == GCAD_EV_REPLY || e.code == GCAD_EV_SUBMIT_FAIL)) continue;
        switch (e.code) {
            case GCAD_EV_HID_DIAG:
            case GCAD_EV_HID_LIST:
                logf("%s\n", describe_hid_diagnostic(e.pad, e.a, e.b).c_str());
                break;
            case GCAD_EV_HID_FOUND:
                logf("USB controller %04x:%04x: found device %08x.\n", static_cast<unsigned>(e.a >> 16),
                     static_cast<unsigned>(e.a & 65535u), static_cast<unsigned>(e.b));
                break;
            case GCAD_EV_HID_LOST:
                logf("USB controller %04x:%04x: unplugged.\n", static_cast<unsigned>(e.a >> 16),
                     static_cast<unsigned>(e.a & 65535u));
                break;
            case GCAD_EV_HID_PORT:
                logf("USB controller %04x:%04x: playing on GameCube port %u.\n", static_cast<unsigned>(e.a >> 16),
                     static_cast<unsigned>(e.a & 65535u), static_cast<unsigned>(e.b) + 1);
                break;
            case GCAD_EV_HID_MISSING: break; // the file reader already named the config path
            case GCAD_EV_SUBMIT_FAIL:
                if (ErrorLine()) logf("GameCube adapter: %s not sent (%d)\n", StepName(e.a >> 8), static_cast<int>(e.b));
                break;
            case GCAD_EV_DEVICE:
                logf("USB: device %08x, %04x:%04x\n", static_cast<unsigned>(e.a),
                     static_cast<unsigned>(e.b) >> 16, static_cast<unsigned>(e.b) & 0xFFFF);
                break;
            case GCAD_EV_FOUND: logf("GameCube adapter: found (device %08x)\n", static_cast<unsigned>(e.a)); break;
            case GCAD_EV_LOST: logf("GameCube adapter: unplugged\n"); break;
            case GCAD_EV_LINKED: logf("GameCube adapter: reports flowing\n"); break;
            case GCAD_EV_PORT:
                logf("GameCube adapter: port %u %s\n", static_cast<unsigned>(e.a) + 1,
                     (e.b & 0x30) != 0 ? "plugged in" : "empty");
                break;
            case GCAD_EV_FIRST_REPORT: {
                // Each port's status byte: 0x10 a wired controller, 0x20 a
                // wireless one, 0x04 the power (grey) cable plugged in.
                const std::uint32_t s = static_cast<std::uint32_t>(e.b);
                logf("GameCube adapter: first report, port status %02x %02x %02x %02x\n",
                     static_cast<unsigned>(s >> 24), static_cast<unsigned>((s >> 16) & 0xFF),
                     static_cast<unsigned>((s >> 8) & 0xFF), static_cast<unsigned>(s & 0xFF));
                break;
            }
            case GCAD_EV_ORIGIN: {
                // Where each stick's middle was taken: a problem report
                // with a drifting stick shows whether the origin was off.
                const std::uint32_t sticks = static_cast<std::uint32_t>(e.b);
                const std::uint32_t how = (e.a >> 8) & 0xFF;
                const char* const what = how == GCAD_ORIGIN_PASSED   ? "first reading off rest, skipped"
                                         : how == GCAD_ORIGIN_MIDDLE ? "centre: middle (held at start)"
                                         : how == GCAD_ORIGIN_RECAL  ? "centre: X+Y+Start"
                                                                     : "centre: at rest";
                // A USB pad's (the Switch Pro's) comes from its own link,
                // port 0 of it; the GameCube port it plays on is logged apart.
                char who[48];
                if (e.pad) {
                    std::snprintf(who, sizeof(who), "USB controller %04x:%04x:", static_cast<unsigned>(e.pad >> 16),
                                  static_cast<unsigned>(e.pad & 65535u));
                } else {
                    std::snprintf(who, sizeof(who), "GameCube adapter: port %u", static_cast<unsigned>(e.a & 0xFF) + 1);
                }
                logf("%s %s: stick %u,%u C %u,%u L/R %u,%u\n", who, what, static_cast<unsigned>(sticks >> 24),
                     static_cast<unsigned>((sticks >> 16) & 0xFF), static_cast<unsigned>((sticks >> 8) & 0xFF),
                     static_cast<unsigned>(sticks & 0xFF), static_cast<unsigned>((e.a >> 16) & 0xFF),
                     static_cast<unsigned>(e.a >> 24));
                break;
            }
            case GCAD_EV_BAD_REPORT:
                if (ErrorLine()) {
                    logf("GameCube adapter: odd report (first byte 0x%02x, result %d)\n", static_cast<unsigned>(e.a),
                         static_cast<int>(e.b));
                }
                break;
            case GCAD_EV_REPLY:
                if (e.b < 0 && ErrorLine()) {
                    logf("GameCube adapter: %s failed (%d)\n", StepName(e.a >> 8), static_cast<int>(e.b));
                }
                break;
            default: break;
        }
    }
    if (g_events_lost != 0) {
        logf("GameCube adapter: %u log line(s) dropped\n", g_events_lost);
        g_events_lost = 0;
    }
}

void ResetShared() {
    g_shared = false;
    g_ogc = false;
    g_list_wanted = false;
    g_ogc_changed = false;
    g_notify_armed = false;
    g_ven_wanted = false;
    g_ven_changed = false;
    g_ven_armed = false;
    g_refused = 0;
    g_reply_count = 0;
    g_op_count = 0;
    g_error_lines = 0;
    g_config_changes = 0;
}

// The start's USB work is over: a device list has come back (and
// /dev/usb/ven's too, when wired Xbox 360 pads are looked for), and the
// adapter and each mapped USB pad, Xbox ones included, have their reports
// flowing, or have given up for now. Until then the driver is still
// opening devices (v5 settles a newly listed adapter first,
// GCAD_SETTLE_MS), and the menu's first drive scan waits
// (GcAdapterMenuLooked). A list that never comes back leaves it to the
// menu's time limit.
bool StartSettled() {
    if (g_state == nullptr) return true;
    const auto done = [](const gcad& g) {
        return g.link == GCAD_LINK_POLL || g.link == GCAD_LINK_FAILED || g.link == GCAD_LINK_BUSY;
    };
    u32 level;
    _CPU_ISR_Disable(level);
    bool settled = g_state->changes != 0 && (g_state->ven_list == nullptr || g_state->ven_list->changes != 0) &&
                   (g_state->dev_id == GCAD_NO_DEVICE ? g_state->link == GCAD_LINK_NONE : done(*g_state));
    for (unsigned i = 0; settled && g_state->peers != nullptr && i < GCAD_HID_PADS; ++i) {
        const gcad& pad = g_state->peers[i];
        if (pad.mapping && pad.dev_id != GCAD_NO_DEVICE && !done(pad)) settled = false;
    }
    _CPU_ISR_Restore(level);
    return settled;
}

// Why the menu leaves the adapter alone, or nullptr.
const char* MenuOff() {
    if (Settings().gc_adapter == "off" && Settings().usb_input != "on") return "USB controllers are off";
    // A Wii U's d2x cIOS never answered /dev/usb/hid with an adapter in
    // (On tries anyway; every call at the start has a time limit).
    if (Settings().gc_adapter != "on" && IOS_GetVersion() != 58 && is_wii_u() && IOS_GetVersion() != wii_u_adapter_slot()) {
        return "on a Wii U it needs IOS 58 as the Menu IOS (or the setting On)";
    }
    return nullptr;
}

}  // namespace

bool GcAdapterStart(std::string& why, bool own_handle) {
    if (g_running) return true;
    if (g_state == nullptr) {
        g_state = reinterpret_cast<gcad*>(skin::Mem2Alloc(sizeof(gcad_hub), skin::Mem2Part::Controllers));
        if (g_state == nullptr) {
            why = "no memory for the adapter's buffers";
            return false;
        }
    }
    ResetShared();
    // A v5 device id in libogc's list: libogc keeps that list from
    // /dev/usb/hid's device changes when it is v5 (on v4 it comes from
    // /dev/usb/oh0, without ids).
    std::int32_t dev = -1;
    std::uint32_t version = 5;
    std::string devices;
    if (!own_handle && ogc_adapter(dev, devices) == AdapterSeen::Found) {
        // libogc's USB owns v5's handle: its device-change notices, its
        // list and its transfers stand in for ours.
        g_fd = -1;
        g_shared = g_ogc = true;
        g_ogc_changed = true;  // libogc's current list answers the first request
        g_notify_armed = USB_DeviceChangeNotifyAsync(USB_CLASS_HID, OnOgcChange, nullptr) >= 0;
        logf("USB controllers: through libogc's USB (/dev/usb/hid v5 on IOS%d), adapter device %08x\n", IOS_GetVersion(),
             static_cast<unsigned>(dev));
    } else {
        if (!open_usb_hid(g_fd, version, why)) {
            logf("GameCube adapter: %s (IOS%d)\n", why.c_str(), IOS_GetVersion());
            return false;
        }
        logf("GameCube adapter: /dev/usb/hid v%u on IOS%d, fd %d\n", version, IOS_GetVersion(),
             static_cast<int>(g_fd));
    }
    HidPadsPreload();
    g_running = true;
    g_usb_enabled = Settings().usb_input != "off";
    g_adapter_enabled = Settings().gc_adapter != "off";
    u32 level;
    _CPU_ISR_Disable(level);
    auto* hub = reinterpret_cast<gcad_hub*>(g_state);
    HidPadsCopyCatalog(hub->catalog);
    gcad_hub_init(hub, nullptr, g_fd, version, TB_TIMER_CLOCK);
    if (dev >= 0) gcad_expect(g_state, dev);
    // Wired Xbox 360 pads, through libogc's /dev/usb/ven list. Only on
    // libogc's handles: RiftWii's own handle is for a menu without them.
    if (g_ogc && Settings().usb_input == "on") {
        gcad_ven_init(g_state, &hub->ven, hub->xbox, nullptr, -1, TB_TIMER_CLOCK);
        g_ven_changed = true;  // libogc's current list answers the first request
    }
    gcad_tick(g_state, Now());
    _CPU_ISR_Restore(level);
    return true;
}

bool GcAdapterRunning() { return g_running; }

std::string GcAdapterDiag() {
    if (g_state == nullptr) return "not started";
    static const char* const kLinks[] = {"no adapter listed", "setting up", "init sent", "reports flowing",
                                         "failed, trying again", "busy (another handle)", "SET_PROTOCOL sent",
                                         "settling"};
    u32 level;
    _CPU_ISR_Disable(level);
    const gcad g = *g_state;
    _CPU_ISR_Restore(level);
    char buf[400];
    std::snprintf(buf, sizeof(buf),
                  "v%u fd %d, link %s, device %08x, %u listed, %u changes, %u links, %u reports (%u bad), "
                  "%u errors (last %d at %s), SET_PROTOCOL %d, resume %d, info %d, init %d, ports %02x %02x %02x %02x",
                  static_cast<unsigned>(g.version), static_cast<int>(g.fd),
                  g.link < sizeof(kLinks) / sizeof(kLinks[0]) ? kLinks[g.link] : "?", static_cast<unsigned>(g.dev_id),
                  static_cast<unsigned>(g.listed), static_cast<unsigned>(g.changes), static_cast<unsigned>(g.links),
                  static_cast<unsigned>(g.reports), static_cast<unsigned>(g.bad_reports),
                  static_cast<unsigned>(g.errors), static_cast<int>(g.last_error), StepName(g.last_error_step),
                  static_cast<int>(g.ctrl_result), static_cast<int>(g.resume_result), static_cast<int>(g.info_result),
                  static_cast<int>(g.init_result), g.port[0].raw[0], g.port[1].raw[0], g.port[2].raw[0], g.port[3].raw[0]);
    return buf;
}

void GcAdapterPoll(GcAdapterView& out) {
    out = GcAdapterView{};
    if (!g_running || g_state == nullptr) return;
    ServeShared();
    // v4's list arrives through our own IPC callback. Compile any newly
    // seen device's file here, with interrupts on, then reconsider that
    // saved list. v5's shared path already did this in ServeShared.
    if (!g_shared && g_config_changes != g_state->changes) {
        rthid_device devices[RTHID_DEVICE_MAX];
        u32 snapshot_level;
        _CPU_ISR_Disable(snapshot_level);
        const unsigned count = g_state->device_count;
        std::memcpy(devices, g_state->devices, count * sizeof(devices[0]));
        g_config_changes = g_state->changes;
        _CPU_ISR_Restore(snapshot_level);
        HidPadsRemember(devices, count);
        _CPU_ISR_Disable(snapshot_level);
        HidPadsCopyCatalog(reinterpret_cast<gcad_hub*>(g_state)->catalog);
        gcad_refresh_hid(g_state, Now());
        _CPU_ISR_Restore(snapshot_level);
    }
    u32 level;
    _CPU_ISR_Disable(level);
    const std::uint32_t now = Now();
    gcad_tick(g_state, now);
    out.open = true;
    out.through_ogc = g_ogc;
    out.version = g_state->version;
    out.link = g_state->link;
    out.reports = g_state->reports;
    out.listed = g_state->listed;
    out.last_error = g_state->last_error;
    out.adapter_present = g_state->dev_id != GCAD_NO_DEVICE;
    if (out.adapter_present && g_state->reports != 0) {
        out.adapter_reporting = true;
        for (unsigned p = 0; p < GCAD_PORTS; ++p) {
            if (g_state->port[p].raw[0] & GCAD_STATUS_RUMBLE_POWER) out.rumble_power = true;
        }
    }
    for (unsigned i = 0; i < GCAD_HID_PADS; ++i) {
        const gcad& pad = g_state->peers[i];
        if (pad.mapping && pad.dev_id != GCAD_NO_DEVICE) {
            out.hid_ids[i] = (static_cast<std::uint32_t>(pad.mapping->vid) << 16) | pad.mapping->pid;
            out.hid_input[i] = pad.reports != 0;
        }
        if (pad.link == GCAD_LINK_POLL && !pad.stale) ++out.hid_pads;
        out.reports += pad.reports;
    }
    if (out.hid_pads && out.link == GCAD_LINK_NONE) out.link = GCAD_LINK_POLL;
    for (unsigned p = 0; p < GCAD_PORTS; ++p) out.present[p] = gcad_port(g_state, p, &out.pads[p], now) != 0;
    for (unsigned p = 0; p < GCAD_PORTS; ++p) {
        out.adapter_ports[p] = out.present[p] && g_state->port_source[p] < GCAD_PORTS;
        out.sources[p] = out.present[p] ? g_state->port_source[p] : 255;
    }
    _CPU_ISR_Restore(level);
    Drain();
}

void GcAdapterStop() {
    if (!g_running || g_state == nullptr) return;
    u32 level;
    _CPU_ISR_Disable(level);
    gcad_stop(g_state, Now());
    _CPU_ISR_Restore(level);
    // Cancels answer quickly; a second is plenty.
    for (int i = 0; i < 100 && !gcad_idle(g_state); ++i) {
        ServeShared();
        usleep(10000);
    }
    ServeShared();
    const bool idle = gcad_idle(g_state);
    gcad_release(g_state);
    for (auto& fd : g_ogc_dev_fd) {
        if (fd >= 0) USB_CloseDevice(&fd);
        fd = -1;
    }
    if (g_fd >= 0) IOS_Close(g_fd);
    g_fd = -1;
    g_running = false;
    g_menu_started = false;
    Drain();
    logf("GameCube adapter: closed%s\n", idle ? "" : " (a request was still in flight)");
}

void GcAdapterMenuPads(GcAdapterView& out) {
    out = GcAdapterView{};
    if (g_menu_ended) return;
    if (g_running && g_menu_started &&
        (g_usb_enabled != (Settings().usb_input != "off") ||
         g_adapter_enabled != (Settings().gc_adapter != "off"))) {
        GcAdapterStop();
        g_menu_checked = 0;
        g_menu_failed = false;
    }
    if (g_running && g_menu_started && Settings().gc_adapter == "off" && Settings().usb_input != "on") {
        GcAdapterStop();
        return;
    }
    if (!g_running) {
        if (!g_menu_allowed) return;
        // Looked for every 2 s, so it can be plugged in with the menu up.
        const u64 now = gettime();
        if (g_menu_failed || (g_menu_checked != 0 && diff_msec(g_menu_checked, now) < 2000)) return;
        g_menu_checked = now;
        // Set on every way out of this look but a start, whose USB work goes
        // on over the next frames (StartSettled, below): the drive scan
        // waiting for the look then starts after all of it.
        struct LookOver {
            bool started = false;
            ~LookOver() {
                if (!started) g_menu_looked = true;
            }
        } look_over;
        if (const char* off = MenuOff()) {
            if (!g_menu_said_off) logf("GameCube adapter: not used in the menu: %s\n", off);
            g_menu_said_off = true;
            return;
        }
        g_menu_said_off = false;
        std::int32_t dev = -1;
        std::string devices;
        // ogc_adapter keeps the last ven list over an empty one (the launch
        // restarts libogc's USB, whose first list is empty): here, every
        // 2 s in the menu, an empty list means an Xbox pad was unplugged.
        HidPadsRefreshVen();
        const AdapterSeen seen = ogc_adapter(dev, devices);
        g_menu_missing = seen == AdapterSeen::Missing;
        if (seen != AdapterSeen::Found) return;
        logf("%s (USB lists %s); the menu takes its controllers.\n",
             dev >= 0 ? "GameCube adapter: plugged in" : "GameCube adapter: not plugged in; mapped USB controller(s) found",
             devices.c_str());
        std::string why;
        if (!GcAdapterStart(why)) {
            g_menu_failed = true;
            return;
        }
        g_menu_started = true;
        look_over.started = true;
    }
    GcAdapterPoll(out);
    g_menu_view = out;
    g_menu_view_set = true;
    if (g_menu_started && !g_menu_looked && StartSettled()) g_menu_looked = true;
}

bool GcAdapterMenuLastView(GcAdapterView& out) {
    out = g_menu_view;
    return g_menu_view_set;
}

void GcAdapterMenuAllowStart() {
    g_menu_allowed = true;
}

bool GcAdapterMenuLooked() {
    return g_menu_looked || g_menu_ended;
}

bool GcAdapterMenuSawNone() {
    // The menu looks every 2 s while none is plugged in: a look older than
    // that at the menu's end means it had stopped looking.
    return g_menu_missing && !g_menu_failed && g_menu_checked != 0 && g_menu_end != 0 &&
           diff_msec(g_menu_checked, g_menu_end) < 2500;
}

void GcAdapterMenuEnd() {
    if (!g_menu_ended) g_menu_end = gettime();
    g_menu_ended = true;
    GcAdapterStop();
}

bool GcAdapterScreenStart(bool say_why) {
    static bool failed = false;  // the driver would not start: not tried again
    if (g_running || failed) return false;
    if (const char* off = MenuOff()) {
        if (say_why) logf("GameCube adapter: not started for this screen: %s\n", off);
        return false;
    }
    // As the menu does: only when USB lists it (or a mapped USB pad), so a
    // console without one leaves /dev/usb/hid alone.
    std::int32_t dev = -1;
    std::string devices;
    if (ogc_adapter(dev, devices) != AdapterSeen::Found) {
        if (say_why) {
            logf("GameCube adapter: not started for this screen: none plugged in (USB lists %s)\n", devices.c_str());
        }
        return false;
    }
    std::string why;
    if (!GcAdapterStart(why)) {
        failed = true;
        logf("GameCube adapter: not started for this screen, and not tried again: %s\n", why.c_str());
        return false;
    }
    logf("GameCube adapter: started for this screen (IOS%d)\n", IOS_GetVersion());
    return true;
}

}  // namespace riftwii::wii

// The driver's environment in the menu (runtime/rtgcad.h): libogc's
// asynchronous IPC, replies in its interrupt.
extern "C" {

int32_t gcad_env_ioctl(gcad* g, uint32_t tag, uint32_t cmd, void* in, uint32_t in_len, void* out, uint32_t out_len) {
    using namespace riftwii::wii;
    if (g->version == 5 && cmd == GCAD_V5_GET_DEVICE_CHANGE) {
        (g->ven ? g_ven_tag : g_list_tag) = tag;
        (g->ven ? g_ven_out : g_list_out) = out;
    }
    if (g_shared) {
        switch (cmd) {
            case GCAD_V5_GET_DEVICE_CHANGE:
                (g->ven ? g_ven_wanted : g_list_wanted) = true;
                return 0;
            case GCAD_V5_ATTACH_FINISH: Answer(tag, 0); return 0;  // libogc sends its own
            case GCAD_V5_SHUTDOWN:  // it would cancel libogc's
                if (g->ven) {
                    if (g_ven_wanted) {
                        g_ven_wanted = false;
                        Answer(g_ven_tag, 0);
                    }
                } else if (g_list_wanted) {
                    g_list_wanted = false;
                    Answer(g_list_tag, 0);
                }
                Answer(tag, 0);
                return 0;
            default: break;
        }
    }
    if (g_ogc) {
        switch (cmd) {
            // libogc attached it (its AttachFinish) and releases nothing.
            case GCAD_V5_ATTACH:
            case GCAD_V5_RELEASE:
            // USB_OpenDevice read the descriptors with the resume.
                Answer(tag, 0); return 0;
            case GCAD_V5_GET_DEVICE_INFO:
                if (!g->mapping) { Answer(tag, 0); return 0; }
                return Defer(tag, cmd, g->dev_id, g) ? 0 : -22;
            case GCAD_V5_SUSPEND_RESUME:
            case GCAD_V5_CANCEL_ENDPOINT:
                return Defer(tag, cmd, static_cast<std::int32_t>(gcad_get32(static_cast<const uint8_t*>(in))), g) ? 0 : -22;
            default: return -4;
        }
    }
    return IOS_IoctlAsync(g->fd, static_cast<s32>(cmd), in, static_cast<s32>(in_len), out, static_cast<s32>(out_len),
                          riftwii::wii::OnReply, reinterpret_cast<void*>(static_cast<std::uintptr_t>(tag)));
}

int32_t gcad_env_ioctlv(gcad* g, uint32_t tag, uint32_t cmd, void* msg, uint32_t msg_len, void* data,
                        uint32_t data_len, int data_in) {
    if (riftwii::wii::g_ogc) {
        // The v5 interrupt transfer, as libogc sends it on its handle: the
        // device and the direction from the driver's message.
        const uint8_t* m = static_cast<const uint8_t*>(msg);
        const s32 dev = static_cast<s32>(gcad_get32(m));
        void* t = reinterpret_cast<void*>(static_cast<std::uintptr_t>(tag));
        if (cmd == GCAD_V5_CONTROL) {
            // HID SET_PROTOCOL, which some third-party adapters need before
            // they report their controllers: the request from the driver's
            // message (bmRequestType, bRequest, then wValue and wIndex big-endian).
            // No data with no length: libogc refuses a buffer with length 0
            // (IPC_EINVAL, the -4 two testers' third-party adapters got,
            // whose ports then stayed empty).
            return USB_WriteCtrlMsgAsync(dev, m[8], m[9], static_cast<u16>((m[10] << 8) | m[11]),
                                         static_cast<u16>((m[12] << 8) | m[13]), static_cast<u16>(data_len),
                                         data_len ? data : nullptr, riftwii::wii::OnReply, t);
        }
        if (cmd != GCAD_V5_INTERRUPT) return -4;
        // hid: a direction word at 8; ven: the endpoint itself at 14.
        const bool out = g->ven ? (m[14] & 0x80) == 0 : gcad_get32(m + 8) != 0;
        return out

                   ? USB_WriteIntrMsgAsync(dev, g->endpoint_out, static_cast<u16>(data_len), data, riftwii::wii::OnReply, t)
                   : USB_ReadIntrMsgAsync(dev, g->endpoint_in, static_cast<u16>(data_len), data, riftwii::wii::OnReply, t);
    }
    // Each slot its own vectors, kept until the reply: libogc turns them
    // into physical addresses in place. The slots using ioctlv are 2-4.
    const uint32_t slot = (tag & 15u) - GCAD_TAG_SETUP;
    if (slot > 2) return -4;
    ioctlv* vec = reinterpret_cast<ioctlv*>(g->env + slot * 16u);
    vec[0].data = msg;
    vec[0].len = msg_len;
    vec[1].data = data;
    vec[1].len = data_len;
    return IOS_IoctlvAsync(g->fd, static_cast<s32>(cmd), data_in ? 2 : 1, data_in ? 0 : 1, vec,
                           riftwii::wii::OnReply, reinterpret_cast<void*>(static_cast<std::uintptr_t>(tag)));
}

uint32_t gcad_env_address(gcad* g, void* p) {
    (void)g;
    return static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(p));  // v4 takes the virtual address
}

void gcad_env_flush(gcad* g, void* p, uint32_t len) {
    (void)g;
    DCFlushRange(p, len);
}

void gcad_env_invalidate(gcad* g, void* p, uint32_t len) {
    (void)g;
    DCInvalidateRange(p, len);
}

void gcad_env_event(gcad* g, uint32_t code, uint32_t a, int32_t b) {
    using namespace riftwii::wii;
    if (g_event_head - g_event_tail >= kEvents) {
        g_events_lost = g_events_lost + 1;
        return;
    }
    const rthid_layout* mapping = g->mapping;
    if (code == GCAD_EV_HID_LIST && g->catalog && g->catalog->count) mapping = rthid_layout_at(g->catalog, 0);
    const std::uint32_t pad = mapping ? (static_cast<std::uint32_t>(mapping->vid) << 16) | mapping->pid : 0;
    g_events[g_event_head % kEvents] = Event{code, a, b, pad};
    g_event_head = g_event_head + 1;
}

}  // extern "C"

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real mapping loader with a full config folder and a connected
// pad whose only mapping is controller.ini, outside the directory preload.
// Launch hooks and automatic diagnostics require a connected mapped pad.
#include "hidpads.hpp"
#include "loadersettings.hpp"
#include "pentablet.h"
#include "wpadhook.hpp"

#include <ogc/usb.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>

namespace {

int failures = 0;
unsigned list_calls = 0;
unsigned initialize_calls = 0;
bool needs_initialize = false;
bool configs_loaded = false;
bool list_failed = false;
usb_device_entry listed_devices[2]{};
std::uint8_t listed_count = 0;
// libogc's /dev/usb/ven list (any class but HID), for Xbox 360 pads.
usb_device_entry ven_devices[4]{};
std::uint8_t ven_count = 0;
unsigned ven_calls = 0;
// The descriptor reads that tell a pad from its maker's other devices.
unsigned descriptor_calls = 0;
// Set while a test hands the list a device whose ID is another's.
bool reused_id = false;
riftwii::LoaderSettings settings;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            std::printf("FAILED: %s at line %d\n", #condition, __LINE__); \
            ++failures; \
        } \
    } while (0)

bool WriteConfig(const char* path, unsigned vid, unsigned pid) {
    FILE* file = std::fopen(path, "wb");
    if (!file) return false;
    const bool written = std::fprintf(file, "VID=%04X\nPID=%04X\nPolltype=1\nA=0,01\n", vid, pid) > 0;
    return std::fclose(file) == 0 && written;
}

}  // namespace

namespace riftwii::wii {

LoaderSettings& Settings() { return settings; }
void logf(const char*, ...) {}

}  // namespace riftwii::wii

std::int32_t USB_GetDeviceListUnfiltered(usb_device_entry* entries, std::uint8_t capacity,
                                       std::uint8_t device_class, std::uint8_t* count) {
    CHECK(capacity == RTHID_DEVICE_MAX);
    if (device_class == 0xFF) {
        ++ven_calls;
        for (unsigned i = 0; i < ven_count; ++i) entries[i] = ven_devices[i];
        *count = ven_count;
        return 0;
    }
    ++list_calls;
    CHECK(device_class == USB_CLASS_HID);
    // No absent mapping may consume a slot before the connected list is read.
    if (!configs_loaded) CHECK(riftwii::wii::HidPadsCatalog().count == 0);
    if (list_failed) return -4;
    if (needs_initialize && list_calls == 1) return -4;
    if (needs_initialize && list_calls == 2) {
        *count = 0;
        return 0;
    }
    for (unsigned i = 0; i < listed_count; ++i) entries[i] = listed_devices[i];
    *count = listed_count;
    return 0;
}

std::int32_t USB_Initialize(void) {
    ++initialize_calls;
    return 0;
}

// A ven-list device's interface, as the game's driver checks it: the pad's
// gamepad interface is 0xFF/0x5D/0x01 (the Xbox 360 protocol), the USB
// microphone's is audio (0x01) and the drive's is mass storage.
std::int32_t USB_OpenDevice(std::uint32_t device_id, std::uint16_t vid, std::uint16_t pid, std::int32_t* fd) {
    // The device's own VID and PID, which IOS's older USB interface opens
    // it by (/dev/usb/oh0/<vid>/<pid>), not its ID's halves.
    for (unsigned i = 0; i < ven_count; ++i) {
        if (reused_id || static_cast<std::uint32_t>(ven_devices[i].device_id) != device_id) continue;
        CHECK(vid == ven_devices[i].vid);
        CHECK(pid == ven_devices[i].pid);
    }
    *fd = static_cast<std::int32_t>(device_id);
    return 0;
}

std::int32_t USB_GetDescriptors(std::int32_t fd, usb_devdesc* description) {
    ++descriptor_calls;
    for (unsigned i = 0; i < ven_count; ++i) {
        if (ven_devices[i].device_id != fd) continue;
        // A device given another's ID (an F310 in the mic's port) is a pad.
        const bool pad = reused_id || ven_devices[i].vid == 0x24C6 ||
                         (ven_devices[i].vid == 0x046D && ven_devices[i].pid == 0xC21D);
        std::memset(description, 0, sizeof(*description));
        description->bNumConfigurations = 1;
        description->configurations[0].bNumInterfaces = 1;
        usb_interfacedesc& interface = description->configurations[0].interfaces[0];
        interface.bInterfaceClass = pad ? 0xFF : 0x01;
        interface.bInterfaceSubClass = pad ? 0x5D : 0x02;
        interface.bInterfaceProtocol = pad ? 0x01 : 0x00;
        return 0;
    }
    return -4;
}

std::int32_t USB_FreeDescriptors(usb_devdesc*) { return 0; }

std::int32_t USB_CloseDevice(std::int32_t* fd) {
    *fd = -1;
    return 0;
}

int main(int argc, char** argv) {
    if (argc != 3) return 1;
    const bool disabled = std::string(argv[1]) == "off";
    needs_initialize = std::string(argv[1]) == "initialize";
    const bool connected = std::string(argv[1]) == "connected" || needs_initialize;
    // A wired Xbox 360 pad on the ven list counts with no config; a USB
    // drive (SanDisk) there does not. Logitech's microphone and an F310 in
    // its Xbox mode share a maker: only the gamepad interface tells the
    // pad from the microphone (Rock Band 3's, #679).
    const bool xbox = std::string(argv[1]) == "xbox";
    const bool logitech = std::string(argv[1]) == "logitech";
    const bool mic = std::string(argv[1]) == "mic";
    ven_devices[0] = {60, 0x0781, 0x5581};
    ven_count = 1;
    if (xbox) {
        ven_devices[1] = {61, 0x24C6, 0x530A};
        ven_count = 2;
    } else if (logitech) {
        ven_devices[1] = {61, 0x046D, 0x0A03};
        ven_devices[2] = {62, 0x046D, 0xC21D};
        ven_count = 3;
    } else if (mic) {
        ven_devices[1] = {61, 0x046D, 0x0A03};
        ven_count = 2;
    }
    // A wired Switch Pro Controller needs no file: RiftWii's own support.
    const bool switch_pro = std::string(argv[1]) == "switchpro";
    const bool plugged = connected || xbox || logitech || switch_pro;
    if (switch_pro) {
        listed_devices[0] = {46, 0x057E, 0x2009};
        listed_count = 1;
    } else if (connected) {
        listed_devices[0] = {42, 0x1234, 0x5678};
        listed_devices[1] = {43, 0x057E, 0x0337};
        listed_count = 2;
    } else if (std::string(argv[1]) == "unmapped") {
        listed_devices[0] = {44, 0x9999, 0x8888};
        listed_count = 1;
    } else if (std::string(argv[1]) == "adapter") {
        listed_devices[0] = {43, 0x057E, 0x0337};
        listed_count = 1;
    }
    settings.usb_input = disabled ? "off" : "on";
    settings.gc_adapter = "off";

    std::error_code error;
    const std::filesystem::path folder = argv[2];
    std::filesystem::create_directories(folder / "sd:/riftwii/controllers", error);
    CHECK(!error);
    if (error) return 1;
    std::filesystem::current_path(folder, error);
    CHECK(!error);
    if (error) return 1;
    for (unsigned pid = 1; pid <= RTHID_CONFIG_MAX; ++pid) {
        char path[96];
        std::snprintf(path, sizeof(path), "sd:/riftwii/controllers/ABCD_%04X.ini", pid);
        CHECK(WriteConfig(path, 0xABCD, pid));
    }
    CHECK(WriteConfig("sd:/controller.ini", 0x1234, 0x5678));

    riftwii::wii::HidPadsPreload();
    configs_loaded = true;
    const rthid_catalog& catalog = riftwii::wii::HidPadsCatalog();
    CHECK(riftwii::wii::HidPadsWanted() == !disabled);
    // This is the launch's USB driver gate. Configs, unrelated devices,
    // and a real adapter alone do not request the driver for mapped pads.
    CHECK(riftwii::wii::HidPadsConnected() == plugged);
    // The adapter and pads with a mapping are RiftWii's; any other device
    // could be the game's own accessory, and no device at all says nothing.
    CHECK(riftwii::wii::HidPadsOnlyControllersListed() == (plugged || std::string(argv[1]) == "adapter"));
    CHECK(riftwii::wii::HidPadsXboxPlugged() == (xbox ? 0x24C6530Au : logitech ? 0x046DC21Du : 0u));
    CHECK(ven_calls == (disabled ? 0u : 1u));
    // A maker's device is asked for its interface once, as the storage
    // check reads a device's descriptors; its answer stays while the menu
    // reads the same list again (every 2 s).
    if (!disabled) {
        const unsigned descriptors = descriptor_calls;
        CHECK(descriptors == (xbox || mic ? 1u : logitech ? 2u : 0u));
        rthid_device devices[4];
        for (unsigned i = 0; i < ven_count; ++i) {
            devices[i] = {ven_devices[i].device_id,
                          (static_cast<std::uint32_t>(ven_devices[i].vid) << 16) | ven_devices[i].pid};
        }
        riftwii::wii::HidPadsRememberVen(devices, ven_count);
        CHECK(descriptor_calls == descriptors);
        // A device whose descriptors could not be read (the mock knows no
        // device 77) is not remembered: it is asked again at the next list.
        const rthid_device unread = {77, 0x046D0A03u};
        riftwii::wii::HidPadsRememberVen(&unread, 1);
        riftwii::wii::HidPadsRememberVen(&unread, 1);
        CHECK(descriptor_calls == descriptors + 2u);
        CHECK(riftwii::wii::HidPadsXboxPlugged() == 0u);
        // Another device given a remembered device's ID is asked too: an
        // F310 plugged in where device 61 (remembered in the xbox,
        // logitech and mic runs) was is read, and taken for the pad it is.
        if (ven_count > 1) {
            const rthid_device reused = {devices[1].id, 0x046DC21Du};
            reused_id = true;
            riftwii::wii::HidPadsRememberVen(&reused, 1);
            reused_id = false;
            CHECK(descriptor_calls == descriptors + 3u);
            CHECK(riftwii::wii::HidPadsXboxPlugged() == 0x046DC21Du);
        }
        // The real list again, answered from what was remembered.
        riftwii::wii::HidPadsRememberVen(devices, ven_count);
        CHECK(descriptor_calls == descriptors + (ven_count > 1 ? 3u : 2u));
    }
    std::string why;
    CHECK(riftwii::wii::wpad_log_wanted(0, true, why) == plugged);
    if (plugged) CHECK(why.find("plugged in at launch") != std::string::npos);
    CHECK(!riftwii::wii::wpad_log_wanted(0, false, why));
    settings.other["wpad_log"] = "off";
    CHECK(!riftwii::wii::wpad_log_wanted(0, true, why));
    settings.other["wpad_log"] = "on";
    CHECK(riftwii::wii::wpad_log_wanted(0, false, why));
    settings.other.erase("wpad_log");
    if (disabled) {
        CHECK(list_calls == 0);
        CHECK(catalog.count == 0);
        CHECK(catalog.known_count == 0);
    } else {
        CHECK(list_calls == (needs_initialize ? 3u : 1u));
        CHECK(initialize_calls == (needs_initialize ? 1u : 0u));
        CHECK(catalog.count == RTHID_CONFIG_MAX);
        if (connected) {
            const rthid_layout* first = rthid_layout_at(&catalog, 0);
            CHECK(first != nullptr && first->vid == 0x1234);
            CHECK(first != nullptr && first->pid == 0x5678);
            CHECK(rthid_find(&catalog, 0x12345678) != nullptr);
            // The adapter first in the game's copy, then the mapped pad.
            CHECK(catalog.known_count == 2 && catalog.known[0].id == 43);
            CHECK(catalog.known[1].id == 42);
            CHECK(catalog.known[1].vid_pid == 0x12345678);
        }
        if (switch_pro) {
            const rthid_layout* mapping = rthid_find(&catalog, 0x057E2009);
            CHECK(mapping == rthid_layout_at(&catalog, 0));
            CHECK(mapping != nullptr && mapping->report_bytes == 12 && mapping->rumble_bytes == 0);
        }
        CHECK(rthid_find(&catalog, 0x057E0337) == nullptr);
        // The ven list keeps only a pad's gamepad interface entry: the
        // microphone and the drive are not pads.
        CHECK(catalog.ven_known_count == ((xbox || logitech) ? 1u : 0u));
        CHECK(catalog.known_count == listed_count);
        rthid_catalog copied{};
        riftwii::wii::HidPadsCopyCatalog(copied);
        CHECK(copied.adapter_disabled == 1);
        CHECK(copied.count == RTHID_CONFIG_MAX);
    }
    const unsigned previous_calls = list_calls;
    riftwii::wii::HidPadsPreload();
    CHECK(list_calls == previous_calls);
    if (disabled) {
        // USB input off: the adapter still plays, so a launch still asks what
        // is plugged in now, not what the menu saw before.
        listed_devices[0] = {43, 0x057E, 0x0337};
        listed_devices[1] = {52, 0x1430, 0x0150};
        listed_count = 1;
        riftwii::wii::HidPadsPreload(true);
        CHECK(list_calls == 0);  // the adapter is off too: USB is left alone
        settings.gc_adapter = "auto";
        // Started without the menu, libogc's USB isn't running yet: its
        // first list is refused, and it is started.
        needs_initialize = true;
        riftwii::wii::HidPadsPreload(true);
        needs_initialize = false;
        CHECK(initialize_calls == 1);
        CHECK(riftwii::wii::HidPadsOnlyControllersListed());
        listed_count = 2;
        riftwii::wii::HidPadsPreload(true);
        CHECK(!riftwii::wii::HidPadsOnlyControllersListed());
        // No list: an earlier one doesn't say what is plugged in now.
        listed_count = 1;
        riftwii::wii::HidPadsPreload(true);
        CHECK(riftwii::wii::HidPadsOnlyControllersListed());
        list_failed = true;
        riftwii::wii::HidPadsPreload(true);
        CHECK(!riftwii::wii::HidPadsOnlyControllersListed());
        CHECK(catalog.count == 0 && ven_calls == 0);
        settings.gc_adapter = "off";
    }
    if (!disabled) {
        // Unplugged from the ven list: the HID checks below are alone.
        ven_count = 1;
        riftwii::wii::HidPadsPreload(true);
        CHECK(riftwii::wii::HidPadsXboxPlugged() == 0);
        // Refresh at launch even if the menu loaded the folder earlier.
        listed_devices[0] = {45, rthid_layout_at(&catalog, 0)->vid, rthid_layout_at(&catalog, 0)->pid};
        listed_count = 1;
        riftwii::wii::HidPadsPreload(true);
        CHECK(riftwii::wii::HidPadsConnected());
        CHECK(riftwii::wii::wpad_log_wanted(0, true, why));

        listed_count = 0;
        riftwii::wii::HidPadsPreload(true);
        CHECK(riftwii::wii::HidPadsWanted());
        CHECK(!riftwii::wii::HidPadsConnected());
        CHECK(!riftwii::wii::wpad_log_wanted(0, true, why));
        CHECK(!riftwii::wii::wpad_log_wanted(1, true, why));

        listed_count = 1;
        riftwii::wii::HidPadsPreload(true);
        CHECK(riftwii::wii::HidPadsConnected());
        list_failed = true;
        riftwii::wii::HidPadsPreload(true);
        CHECK(!riftwii::wii::HidPadsConnected());
        CHECK(!riftwii::wii::HidPadsOnlyControllersListed());
        CHECK(!riftwii::wii::wpad_log_wanted(0, true, why));

        // A Portal of Power beside the adapter and a mapped pad, in any place.
        {
            const rthid_layout* mapped = rthid_layout_at(&catalog, 0);
            const rthid_device portal = {52, 0x14300150u};
            rthid_device mixed[3] = {{50, 0x057E0337u},
                                     {51, (static_cast<std::uint32_t>(mapped->vid) << 16) | mapped->pid}, portal};
            riftwii::wii::HidPadsRemember(mixed, 2);
            CHECK(riftwii::wii::HidPadsOnlyControllersListed());
            riftwii::wii::HidPadsRemember(mixed, 3);
            CHECK(!riftwii::wii::HidPadsOnlyControllersListed());
            mixed[2] = mixed[0];
            mixed[0] = portal;
            riftwii::wii::HidPadsRemember(mixed, 3);
            CHECK(!riftwii::wii::HidPadsOnlyControllersListed());
            riftwii::wii::HidPadsRemember(&portal, 1);
            CHECK(!riftwii::wii::HidPadsOnlyControllersListed());
        }

        // More devices than the game's copy of the list holds: the adapter
        // first, then the mapped pad, then the others while there is room.
        {
            const rthid_layout* mapped = rthid_layout_at(&catalog, 0);
            rthid_device many[RTHID_KNOWN_MAX + 4];
            const unsigned many_count = RTHID_KNOWN_MAX + 4;
            for (unsigned i = 0; i + 2 < many_count; ++i) many[i] = {static_cast<std::int32_t>(100 + i), 0x99990001u + i};
            many[many_count - 2] = {200, (static_cast<std::uint32_t>(mapped->vid) << 16) | mapped->pid};
            many[many_count - 1] = {201, 0x057E0337u};
            riftwii::wii::HidPadsRemember(many, many_count);
            CHECK(catalog.known_count == RTHID_KNOWN_MAX);
            CHECK(catalog.known[0].id == 201 && catalog.known[1].id == 200);
            CHECK(catalog.known[2].id == 100 && catalog.known[RTHID_KNOWN_MAX - 1].id == 100 + RTHID_KNOWN_MAX - 3);
            // Mapped entries alone filling the copy (a composite pad lists one
            // per interface) still leave the adapter in it.
            const std::uint32_t mapped_id = (static_cast<std::uint32_t>(mapped->vid) << 16) | mapped->pid;
            for (unsigned i = 0; i + 1 < many_count; ++i) many[i] = {static_cast<std::int32_t>(300 + i), mapped_id};
            many[many_count - 1] = {399, 0x057E0337u};
            riftwii::wii::HidPadsRemember(many, many_count);
            CHECK(catalog.known_count == RTHID_KNOWN_MAX);
            CHECK(catalog.known[0].id == 399 && catalog.known[1].id == 300);
            // Full: another device may have been left out.
            CHECK(!riftwii::wii::HidPadsOnlyControllersListed());
            riftwii::wii::HidPadsRemember(many, 2);
            CHECK(catalog.known_count == 2 && catalog.known[0].id == 300 && catalog.known[1].id == 301);
        }

        // Turning USB input off also overrides a previously remembered pad.
        const rthid_layout* first = rthid_layout_at(&catalog, 0);
        const rthid_device device = {45, (static_cast<std::uint32_t>(first->vid) << 16) | first->pid};
        riftwii::wii::HidPadsRemember(&device, 1);
        settings.usb_input = "off";
        CHECK(!riftwii::wii::HidPadsConnected());
        CHECK(!riftwii::wii::wpad_log_wanted(0, true, why));
    }
    // A code build's translator alone (#710): never for a USB pad, a pairing
    // alone or wpad_log = on; for pro_controller = every (Dolphin) or a Pro
    // seen in the menu, unless pro_controller or wpad_log is off.
    settings.other["wpad_log"] = "on";
    CHECK(!riftwii::wii::pro_translator_alone_wanted(1, why));
    CHECK(why.find("none was connected") != std::string::npos);
    settings.other.erase("wpad_log");
    settings.other["pro_controller"] = "every";
    CHECK(riftwii::wii::pro_translator_alone_wanted(0, why));
    CHECK(why == "pro_controller = every");
    settings.other["wpad_log"] = "off";
    CHECK(!riftwii::wii::pro_translator_alone_wanted(0, why));
    CHECK(why == "wpad_log = off");
    settings.other.erase("wpad_log");
    settings.other.erase("pro_controller");
    riftwii::wii::note_wiiu_pro_seen();
    CHECK(riftwii::wii::wpad_log_wanted(0, false, why));
    CHECK(riftwii::wii::pro_translator_alone_wanted(0, why));
    CHECK(why.find("connected in the menu") != std::string::npos);
    settings.other["pro_controller"] = "off";
    CHECK(!riftwii::wii::pro_translator_alone_wanted(1, why));
    CHECK(why == "pro_controller = off");
    settings.other.erase("pro_controller");
    if (failures == 0) std::printf("hidpads %s: all passed\n", argv[1]);
    return failures == 0 ? 0 : 1;
}

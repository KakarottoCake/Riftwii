// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "hidpads.hpp"

#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <atomic>
#include <memory>
#include <new>
#include <ogc/usb.h>
#include <unistd.h>

#include "riftwii/builtinpads.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/hidconfig.hpp"
#include "rtgcad.h"
#include "loadersettings.hpp"
#include "log.hpp"
#include "pentablet.h"

namespace riftwii::wii {
namespace {

rthid_catalog g_catalog{};
std::atomic<unsigned> g_published_count{0};
// A controller file's bounded text buffer: never on the GUI thread's 24 KiB
// stack, and not in .bss either (the test build's .bss reached the pinned
// buffers at 0x80FFC000 with the pad code's MEM2 move on top of main). It
// is taken from the heap at the first USB controller scan (the start-up
// preload, or the first file read) and kept, as the .bss buffer was, so a
// controller plugged in later never needs new memory to be read. Scans
// run serially on the menu/loader side, one file at a time.
constexpr std::size_t kTextBytes = kHidConfigMaxBytes + 1;

char* TextBuffer() {
    static char* text = nullptr;
    if (text == nullptr && can_allocate(kTextBytes)) text = new (std::nothrow) char[kTextBytes];
    return text;
}
// Set by LoadConfig when a file was there but there was no memory for the
// buffer (only possible if the first scan found no 8 KiB to spare): that
// attempt isn't remembered, so the next scan tries again.
bool g_text_short = false;
// One attempt per plugged-in device, including missing/bad configurations.
rthid_device g_checked[RTHID_DEVICE_MAX]{};
unsigned g_checked_count = 0;
bool g_preloaded = false;
// A ven-list device's answer, kept while it stays listed: the menu reads
// the list every 2 s, and opening a pad again each time is not needed.
// Kept by device ID and VID/PID together, so another device that gets a
// reused ID is asked again. Cleared when it fills (32 devices between
// replugs).
struct VenCheck {
    std::int32_t id;
    std::uint32_t vid_pid;
    bool pad;
};
VenCheck g_ven_checks[RTHID_DEVICE_MAX];
unsigned g_ven_check_count = 0;

void StoreMapping(const rthid_mapping& mapping) {
    if (g_catalog.count >= RTHID_CONFIG_MAX) return;
    // Packed as the driver and the games use it (#506); only a mapping that
    // passes rthid_valid packs, so every layout in the catalog is checked.
    alignas(4) static std::uint8_t packed[RTHID_LAYOUT_MAX];
    auto* layout = reinterpret_cast<rthid_layout*>(packed);
    if (rthid_pack(&mapping, layout, sizeof(packed)) == 0) {
        logf("USB controller %04x:%04x: its layout failed the check; not used\n", static_cast<unsigned>(mapping.vid),
             static_cast<unsigned>(mapping.pid));
        return;
    }
    if (!rthid_catalog_add(&g_catalog, layout)) return;
    g_published_count.store(g_catalog.count, std::memory_order_release);
}

bool LoadConfig(std::uint32_t id, rthid_mapping& mapping) {
    char paths[3][96];
    const unsigned vid = id >> 16;
    const unsigned pid = id & 65535u;
    if (id == GCAD_SWITCH_VID_PID) {
        // No file can describe it (its start-up messages, its packed
        // sticks): the driver knows the pad by its IDs (rtgcad.c).
        gcad_switch_mapping(&mapping);
        logf("USB controller %04x:%04x: a Switch Pro Controller, read by RiftWii's own support (no file is used "
             "for it).\n", vid, pid);
        return true;
    }
    std::snprintf(paths[0], sizeof(paths[0]), "sd:/riftwii/controllers/%04X_%04X.ini", vid, pid);
    std::snprintf(paths[1], sizeof(paths[1]), "sd:/controllers/%04X_%04X.ini", vid, pid);
    std::snprintf(paths[2], sizeof(paths[2]), "sd:/controller.ini");
    for (unsigned i = 0; i < 3; ++i) {
        FILE* file = std::fopen(paths[i], "rb");
        if (!file) {
            // FAT is case insensitive on a Wii. Keep the same behaviour
            // for case-sensitive development cards and network mounts.
            if (i == 2) continue;
            std::snprintf(paths[i], sizeof(paths[i]), i == 0 ? "sd:/riftwii/controllers/%04x_%04x.ini"
                                                             : "sd:/controllers/%04x_%04x.ini", vid, pid);
            file = std::fopen(paths[i], "rb");
            if (!file) continue;
        }
        char* const text = TextBuffer();
        if (!text) {
            std::fclose(file);
            g_text_short = true;
            // Like a broken file: a lower folder's mapping mustn't stand in.
            logf("USB controller %04x:%04x: cannot use %s: there is not enough memory to read it.\n", vid, pid,
                 paths[i]);
            return false;
        }
        const std::size_t size = std::fread(text, 1, kTextBytes, file);
        const bool read_error = std::ferror(file) != 0;
        std::fclose(file);
        std::string error;
        if (read_error || !parse_hid_config(std::string_view(text, size), mapping, error)) {
            logf("USB controller %04x:%04x: cannot use %s: %s\n", vid, pid, paths[i],
                 read_error ? "The file could not be read." : error.c_str());
            // A higher-priority file that exists but is broken must not
            // silently select a different mapping from a lower folder.
            return false;
        }
        if ((((std::uint32_t)mapping.vid << 16) | mapping.pid) != id) {
            // sd:/controller.ini is one pad's; another pad goes on to
            // RiftWii's own layouts.
            if (i == 2) {
                mapping = rthid_mapping{};
                continue;
            }
            logf("USB controller %04x:%04x: %s names a different device.\n", vid, pid, paths[i]);
            return false;
        }
        logf("USB controller %04x:%04x: using %s.\n", vid, pid, paths[i]);
        return true;
    }
    // No file of the player's: the layout RiftWii carries for this pad, if
    // any (Nintendont's collection, riftwii/builtinpads.hpp).
    const BuiltinPad* builtin = find_builtin_pad(id);
    if (builtin == nullptr) return false;
    std::string text;
    bool no_memory = false;
    if (!builtin_pad_text(*builtin, text, &no_memory)) {
        // No room now is tried again at the next scan, as a file the text
        // buffer had no room for is; a stash that can't be unpacked is not.
        if (no_memory) g_text_short = true;
        logf("USB controller %04x:%04x: RiftWii's own layout (%s) could not be read%s.\n", vid, pid,
             builtin->file, no_memory ? " for want of memory; it is tried again at the next scan" : "");
        return false;
    }
    std::string error;
    if (!parse_hid_config(text, mapping, error)) {
        logf("USB controller %04x:%04x: RiftWii's own layout (%s) cannot be used: %s\n", vid, pid, builtin->file,
             error.c_str());
        return false;
    }
    logf("USB controller %04x:%04x: using RiftWii's own layout for the %s (put a file in "
         "sd:/riftwii/controllers/%04X_%04X.ini to change it).\n",
         vid, pid, builtin->name, vid, pid);
    return true;
}

// Whether the device at `id` is a wired Xbox 360 pad. The ven list names
// every device that is not HID, and its makers' other devices are not
// pads: Logitech's USB microphone (046d:0a03, the one Rock Band 3 uses)
// is listed too. Only a device with the gamepad interface (0xFF/0x5D/0x01,
// as the game's driver reads it) is one. Opening and closing it only
// resumes it, as the storage check reads every non-HID device. A device
// that could not be opened or read is not remembered: a pad that was busy
// once is asked again at the next list.
bool XboxPadDevice(const rthid_device& device) {
    for (unsigned i = 0; i < g_ven_check_count; ++i) {
        if (g_ven_checks[i].id == device.id && g_ven_checks[i].vid_pid == device.vid_pid) {
            return g_ven_checks[i].pad;
        }
    }
    s32 fd = -1;
    const std::uint16_t vid = static_cast<std::uint16_t>(device.vid_pid >> 16);
    const std::uint16_t pid = static_cast<std::uint16_t>(device.vid_pid);
    if (USB_OpenDevice(static_cast<std::uint32_t>(device.id), vid, pid, &fd) < 0) return false;
    usb_devdesc description;
    std::memset(&description, 0, sizeof(description));
    const bool read = USB_GetDescriptors(fd, &description) >= 0;
    bool pad = false;
    if (read) {
        for (unsigned c = 0; c < description.bNumConfigurations && !pad; ++c) {
            const usb_configurationdesc& config = description.configurations[c];
            for (unsigned i = 0; i < config.bNumInterfaces && !pad; ++i) {
                const usb_interfacedesc& interface = config.interfaces[i];
                pad = interface.bInterfaceClass == GCAD_XBOX_CLASS &&
                      interface.bInterfaceSubClass == GCAD_XBOX_SUBCLASS &&
                      interface.bInterfaceProtocol == GCAD_XBOX_PROTOCOL;
            }
        }
        USB_FreeDescriptors(&description);
    }
    USB_CloseDevice(&fd);
    if (!read) return false;
    if (g_ven_check_count == RTHID_DEVICE_MAX) g_ven_check_count = 0;
    g_ven_checks[g_ven_check_count++] = VenCheck{device.id, device.vid_pid, pad};
    return pad;
}

// sd:/controller.ini, the single-device file, which can describe a pad that
// is currently absent. Sets g_text_short when there was no memory to read
// it (or the file it points LoadConfig to).
void PreloadSingleDeviceFile() {
    FILE* file = std::fopen("sd:/controller.ini", "rb");
    if (!file) return;
    rthid_mapping mapping{};
    bool parsed = false;
    {
        // Parsed before LoadConfig, which reads into the same buffer.
        char* const text = TextBuffer();
        if (!text) {
            std::fclose(file);
            logf("USB controllers: sd:/controller.ini was not read: there is not enough memory to read it.\n");
            g_text_short = true;
            return;
        }
        const std::size_t bytes = std::fread(text, 1, kTextBytes, file);
        const bool read_error = std::ferror(file) != 0;
        std::fclose(file);
        std::string error;
        parsed = !read_error && parse_hid_config(std::string_view(text, bytes), mapping, error);
    }
    if (!parsed) return;
    const std::uint32_t id = (static_cast<std::uint32_t>(mapping.vid) << 16) | mapping.pid;
    if (id != 0x057E0337u && !rthid_find(&g_catalog, id) && LoadConfig(id, mapping)) StoreMapping(mapping);
}

}  // namespace

bool HidPadsConfigured(std::uint32_t vid_pid) {
    return Settings().usb_input == "on" && rthid_find(&g_catalog, vid_pid) != nullptr;
}

namespace {

// Where the game's copy of the catalog keeps a listed device: the adapter
// first, then whatever has a mapping, then the rest, each in the list's
// order. The copy has room for RTHID_KNOWN_MAX entries, and a device it
// leaves out is one the game hears of only when something is plugged in or
// out (a composite pad lists an interface per mapping, so mapped entries
// alone could crowd the adapter out).
unsigned KnownRank(std::uint32_t vid_pid) {
    if (vid_pid == 0x057E0337u) return 0;
    return rthid_find(&g_catalog, vid_pid) != nullptr ? 1u : 2u;
}

void KeepKnown(const rthid_device* devices, unsigned count) {
    unsigned kept = 0;
    for (unsigned rank = 0; rank < 3; ++rank) {
        for (unsigned i = 0; i < count && kept < RTHID_KNOWN_MAX; ++i) {
            if (KnownRank(devices[i].vid_pid) == rank) g_catalog.known[kept++] = devices[i];
        }
    }
    // Once per list length: the menu reads the list again at every scan.
    static unsigned said_for = 0;
    if (kept < count && count != said_for) {
        logf("USB devices: %u listed; the game is told of %u (the adapter and the controllers with a mapping "
             "first).\n", count, kept);
    }
    if (kept == count) said_for = 0;
    else said_for = count;
    g_catalog.known_count = kept;
}

}  // namespace

void HidPadsRemember(const rthid_device* devices, unsigned count) {
    if (count > RTHID_DEVICE_MAX) count = RTHID_DEVICE_MAX;
    rthid_device checked[RTHID_DEVICE_MAX];
    unsigned checked_count = 0;
    for (unsigned i = 0; i < count; ++i) {
        const std::uint32_t id = devices[i].vid_pid;
        if (id == 0x057E0337u || Settings().usb_input != "on") continue;
        bool attempted = false;
        for (unsigned j = 0; j < g_checked_count; ++j) {
            if (g_checked[j].id == devices[i].id && g_checked[j].vid_pid == id) attempted = true;
        }
        checked[checked_count++] = devices[i];
        if (attempted || rthid_find(&g_catalog, id)) continue;
        rthid_mapping mapping{};
        g_text_short = false;
        if (LoadConfig(id, mapping)) {
            if (g_catalog.count == RTHID_CONFIG_MAX) {
                logf("USB controller %04x:%04x: the limit of %u controller mappings was reached.\n",
                     static_cast<unsigned>(id >> 16), static_cast<unsigned>(id & 65535u), RTHID_CONFIG_MAX);
            } else {
                StoreMapping(mapping);
            }
        } else if (g_text_short) {
            // Its file couldn't be read for want of memory (logged): not
            // remembered as tried, so the next scan reads it again.
            --checked_count;
        } else {
            logf("USB controller %04x:%04x: no usable config; put one in sd:/riftwii/controllers/%04X_%04X.ini.\n",
                 static_cast<unsigned>(id >> 16), static_cast<unsigned>(id & 65535u),
                 static_cast<unsigned>(id >> 16), static_cast<unsigned>(id & 65535u));
        }
    }
    std::memcpy(g_checked, checked, checked_count * sizeof(checked[0]));
    g_checked_count = checked_count;
    // After the mappings above: a pad whose mapping was just loaded ranks
    // with the others that have one.
    KeepKnown(devices, count);
}

const rthid_catalog& HidPadsCatalog() {
    return g_catalog;
}

bool HidPadsWanted() {
    return Settings().usb_input == "on" && g_published_count.load(std::memory_order_acquire) != 0;
}

void HidPadsRememberVen(const rthid_device* devices, unsigned count) {
    if (count > RTHID_DEVICE_MAX) count = RTHID_DEVICE_MAX;
    const std::uint32_t before = HidPadsXboxPlugged();
    // The ven list names every device that is not HID, drives and the
    // makers' other devices too: only a device with the gamepad interface
    // is a pad (#679), as the game's driver checks it. A Logitech USB
    // microphone (046d:0a03, Rock Band 3's) stays the game's, and the
    // adapter is not switched on for it.
    const bool on = Settings().usb_input == "on";
    unsigned kept = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!on || !gcad_xbox_vendor(devices[i].vid_pid >> 16) || !XboxPadDevice(devices[i])) continue;
        if (kept == RTHID_VEN_KNOWN_MAX) break;
        g_catalog.ven_known[kept++] = devices[i];
    }
    g_catalog.ven_known_count = kept;
    const std::uint32_t now = HidPadsXboxPlugged();
    if (now != 0 && now != before) {
        logf("USB controller %04x:%04x: plugged in; an Xbox 360 maker's device, tried as a wired Xbox 360 pad.\n",
             static_cast<unsigned>(now >> 16), static_cast<unsigned>(now & 65535u));
    }
}

void HidPadsRefreshVen() {
    static usb_device_entry list[RTHID_DEVICE_MAX] __attribute__((aligned(32)));
    std::uint8_t count = 0;
    if (USB_GetDeviceListUnfiltered(list, RTHID_DEVICE_MAX, 0xFF, &count) < 0) return;
    if (count > RTHID_DEVICE_MAX) count = RTHID_DEVICE_MAX;
    rthid_device devices[RTHID_DEVICE_MAX];
    for (unsigned i = 0; i < count; ++i) {
        devices[i] = {list[i].device_id, (static_cast<std::uint32_t>(list[i].vid) << 16) | list[i].pid};
    }
    HidPadsRememberVen(devices, count);
}

std::uint32_t HidPadsXboxPlugged() {
    if (Settings().usb_input != "on") return 0;
    for (unsigned i = 0; i < g_catalog.ven_known_count; ++i) {
        if (gcad_xbox_vendor(g_catalog.ven_known[i].vid_pid >> 16)) return g_catalog.ven_known[i].vid_pid;
    }
    return 0;
}

bool HidPadsConnected() {
    if (HidPadsXboxPlugged() != 0) return true;
    if (!HidPadsWanted()) return false;
    for (unsigned i = 0; i < g_catalog.known_count; ++i) {
        const std::uint32_t id = g_catalog.known[i].vid_pid;
        if (id != 0x057E0337u && rthid_find(&g_catalog, id) != nullptr) return true;
    }
    return false;
}

void HidPadsCopyCatalog(rthid_catalog& out) {
    out = g_catalog;
    // Every layout was checked as it was packed (StoreMapping), so the games
    // take them as they are (the blobs carry no rthid_valid, #506).
    out.adapter_disabled = Settings().gc_adapter == "off" ? 1 : 0;
    if (Settings().usb_input != "on") {
        out.count = 0;
        out.layout_bytes = 0;
        out.ven_known_count = 0;
    }
}

void HidPadsPreload(bool refresh_devices) {
    if ((g_preloaded && !refresh_devices) || Settings().usb_input == "off") return;
    // Take the file buffer now, while the menu starts up with memory to
    // spare, so a controller connected later can't miss its file for want
    // of 8 KiB (the adapter's own scan has no later event to retry on).
    // Its own scope: this early try is optional, so failing it must not
    // count as the running launch's memory error.
    {
        OutOfMemoryScope optional_try;
        TextBuffer();
    }
    // A headless launch may reach here before any menu or adapter scan.
    // Use the unfiltered list so the keyboard/tablet filter cannot hide pads.
    static usb_device_entry list[RTHID_DEVICE_MAX] __attribute__((aligned(32)));
    std::uint8_t count = 0;
    std::int32_t result = USB_GetDeviceListUnfiltered(list, RTHID_DEVICE_MAX, USB_CLASS_HID, &count);
    if (result < 0 && USB_Initialize() >= 0) {
        // As in the adapter probe, allow libogc's first device-change reply.
        for (unsigned attempt = 0; attempt < 30; ++attempt) {
            result = USB_GetDeviceListUnfiltered(list, RTHID_DEVICE_MAX, USB_CLASS_HID, &count);
            if (result < 0 || count != 0) break;
            usleep(10000);
        }
    }
    if (result >= 0) {
        if (count > RTHID_DEVICE_MAX) count = RTHID_DEVICE_MAX;
        rthid_device devices[RTHID_DEVICE_MAX];
        for (unsigned i = 0; i < count; ++i) {
            devices[i] = {list[i].device_id, (static_cast<std::uint32_t>(list[i].vid) << 16) | list[i].pid};
        }
        HidPadsRemember(devices, count);
    } else {
        // A previous menu list cannot prove a pad is still connected.
        HidPadsRemember(nullptr, 0);
    }
    // libogc's /dev/usb/ven list, for wired Xbox 360 pads: every device
    // that is not HID, the libogc way (any class but HID).
    count = 0;
    if (result >= 0 && USB_GetDeviceListUnfiltered(list, RTHID_DEVICE_MAX, 0xFF, &count) >= 0) {
        if (count > RTHID_DEVICE_MAX) count = RTHID_DEVICE_MAX;
        rthid_device devices[RTHID_DEVICE_MAX];
        for (unsigned i = 0; i < count; ++i) {
            devices[i] = {list[i].device_id, (static_cast<std::uint32_t>(list[i].vid) << 16) | list[i].pid};
        }
        HidPadsRememberVen(devices, count);
    } else {
        HidPadsRememberVen(nullptr, 0);
    }

    if (g_preloaded) return;
    g_preloaded = true;
    // A file left unread for want of memory marks the preload unfinished
    // (below), so the next one tries again; mappings stored stay.
    g_text_short = false;
    // Connected pads now have their mappings. Fill remaining slots for
    // in-game hotplug, with a bounded directory walk and no path from an
    // untrusted filename ever passed to fopen.
    const char* folders[] = {"sd:/riftwii/controllers", "sd:/controllers"};
    for (const char* folder : folders) {
        DIR* directory = opendir(folder);
        if (!directory) continue;
        unsigned visited = 0;
        while (g_catalog.count < RTHID_CONFIG_MAX && visited++ < 512) {
            const dirent* entry = readdir(directory);
            if (!entry) break;
            if (std::strlen(entry->d_name) != 13 || entry->d_name[4] != '_' ||
                entry->d_name[9] != '.' ||
                (entry->d_name[10] != 'i' && entry->d_name[10] != 'I') ||
                (entry->d_name[11] != 'n' && entry->d_name[11] != 'N') ||
                (entry->d_name[12] != 'i' && entry->d_name[12] != 'I')) continue;
            std::uint32_t id = 0;
            bool valid = true;
            for (unsigned i = 0; i < 9; ++i) {
                if (i == 4) continue;
                const char c = entry->d_name[i];
                unsigned digit = 16;
                if (c >= '0' && c <= '9') digit = c - '0';
                if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
                if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
                if (digit == 16) {
                    valid = false;
                    break;
                }
                id = (id << 4) | digit;
            }
            if (!valid || id == 0x057E0337u || rthid_find(&g_catalog, id)) continue;
            rthid_mapping mapping{};
            if (LoadConfig(id, mapping)) StoreMapping(mapping);
        }
        closedir(directory);
    }
    if (g_catalog.count < RTHID_CONFIG_MAX) PreloadSingleDeviceFile();
    // Whichever way the walk and that file ended.
    if (g_text_short) g_preloaded = false;
}

bool HidPadsReserved(std::uint32_t id) {
    // The USB scanner may call this on another thread. Published entries
    // never change; acquiring the count makes their earlier writes visible.
    const unsigned count = g_published_count.load(std::memory_order_acquire);
    for (unsigned i = 0; i < count; ++i) {
        const rthid_layout* layout = rthid_layout_at(&g_catalog, i);
        if (layout && ((static_cast<std::uint32_t>(layout->vid) << 16) | layout->pid) == id) return true;
    }
    return false;
}

}  // namespace riftwii::wii

extern "C" int riftwii_hid_pad_configured(std::uint16_t vid, std::uint16_t pid) {
    return riftwii::wii::HidPadsReserved((static_cast<std::uint32_t>(vid) << 16) | pid) ? 1 : 0;
}

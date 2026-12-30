// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The USB drive while RiftWii's piece in IOS has it, and which drive that is
// (wii/storage/usbhold.cpp), with libogc's USB made up.
#include "usbhold.hpp"
#include "usbscanlimit.hpp"

#include <gccore.h>
#include <ogc/usbstorage.h>

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

extern "C" s32 __wrap_USB_Initialize(void);

namespace {
int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { \
    std::cerr << "Failed at line " << __LINE__ << ": " #condition "\n"; \
    ++failures; } } while (0)

struct Unit {
    char start = 'A';  // what fills its sector 0
    u32 last_sector = 999;
    u32 sector_bytes = 512;
    bool mounts = true, reads = true, says_size = true;
};
struct Drive {
    u16 vid = 0x1234, pid = 0x5678;
    std::vector<Unit> units{Unit{}};
    s32 opens = 0;
};
std::vector<Drive> drives;
int started = 0, open_handles = 0;
bool in_time = true, list_works = true, has_room = true;

struct Found {
    bool ok = false;
    riftwii::wii::UsbDriveSeen seen;
    std::string error;
};
Found find(char start = 'A') {
    alignas(32) std::uint8_t sector0[512], work[512] = {};
    std::memset(sector0, start, sizeof(sector0));
    Found out;
    out.ok = riftwii::wii::find_usb_drive(sector0, work, out.seen, out.error);
    EXPECT(out.ok == out.error.empty());
    EXPECT(open_handles == 0);
    return out;
}

void test_hold() {
    using namespace riftwii::wii;
    drives = {Drive{}};
    EXPECT(!usb_held_by_ios_piece());
    started = 0;
    EXPECT(__wrap_USB_Initialize() == 0 && started == 1);
    hold_usb_for_ios_piece(true);
    EXPECT(usb_held_by_ios_piece());
    EXPECT(__wrap_USB_Initialize() == IPC_ENOENT);
    EXPECT(!find().ok);  // and nothing else gets round it
    EXPECT(started == 1);
    hold_usb_for_ios_piece(false);
    EXPECT(!usb_held_by_ios_piece());
    EXPECT(find().ok && started == 2);
}

void test_which_drive() {
    Drive other;
    other.vid = 0x4321;
    other.units[0].start = 'B';
    Drive wanted;
    wanted.units = {Unit{'C'}, Unit{'A', 0xE8E088AF}};
    drives = {other, wanted};
    const Found found = find();
    EXPECT(found.ok && found.seen.vid == 0x1234 && found.seen.pid == 0x5678 && found.seen.lun == 1 &&
           found.seen.last_sector == 0xE8E088AF);
    EXPECT(!find('D').ok);
    // Two that start the same, on one drive or on two.
    drives = {wanted, Drive{}};
    EXPECT(!find().ok);
    drives = {Drive{}};
    drives[0].units.push_back(Unit{});
    EXPECT(!find().ok);
    // Not a drive the piece could read.
    for (int what = 0; what < 3; ++what) {
        drives = {Drive{}};
        if (what == 0) drives[0].units[0].sector_bytes = 4096;
        if (what == 1) drives[0].units[0].mounts = false;
        if (what == 2) drives[0].units[0].reads = false;
        EXPECT(!find().ok);
    }
    // One of the same kind that can't be looked at might be the one. Another kind,
    // or a device with no storage on it, can't.
    for (const bool same_kind : {true, false})
        for (const s32 answer : {-4, USBSTORAGE_ENOINTERFACE}) {
            Drive silent;
            silent.opens = answer;
            if (!same_kind) silent.pid = 1;
            drives = {silent, Drive{}};
            EXPECT(find().ok == (!same_kind || answer == USBSTORAGE_ENOINTERFACE));
        }
    // As little if it opens and then can't be read, first or last in the list, on any
    // of its logical drives.
    for (const bool same_kind : {true, false})
        for (const bool first : {true, false})
            for (int what = 0; what < 5; ++what) {
                Drive like;
                if (!same_kind) like.vid = 1;
                Unit unit{'B'};
                if (what == 0) unit.mounts = false;
                if (what == 1) unit.says_size = false;
                if (what == 2) unit.reads = false;
                if (what == 3) unit.sector_bytes = 4096;  // known not to be it
                like.units = {Unit{'B'}, unit};
                drives = first ? std::vector<Drive>{like, Drive{}} : std::vector<Drive>{Drive{}, like};
                EXPECT(find().ok == (!same_kind || what >= 3));
            }
    // An empty slot beside the wanted one, in the same reader.
    drives = {Drive{}};
    drives[0].units.insert(drives[0].units.begin(), Unit{});
    drives[0].units[0].mounts = false;
    EXPECT(find().ok && find().seen.lun == 1);
    drives = {Drive{}};
    in_time = false;
    EXPECT(!find().ok);
    in_time = true;
    list_works = false;
    EXPECT(!find().ok);
    list_works = true;
    has_room = false;
    EXPECT(!find().ok);
    has_room = true;
    EXPECT(find().ok);
}
}  // namespace

extern "C" {
s32 __real_USB_Initialize(void) {
    ++started;
    return 0;
}
// As the linker has it on the Wii (-Wl,--wrap,USB_Initialize).
s32 USB_Initialize() { return __wrap_USB_Initialize(); }
s32 USB_GetDeviceList(usb_device_entry* out, u8 most, u8 interface_class, u8* count) {
    EXPECT(interface_class == 8);
    if (!list_works) return -1;
    *count = 0;
    for (std::size_t i = 0; i < drives.size() && *count < most; ++i)
        out[(*count)++] = {static_cast<s32>(i) + 100, drives[i].vid, drives[i].pid, 0};
    return 0;
}
s32 USBStorage_Initialize() { return 0; }
s32 USBStorage_Open(usbstorage_handle* handle, s32 id, u16 vid, u16 pid) {
    const Drive& drive = drives.at(static_cast<std::size_t>(id - 100));
    EXPECT(drive.vid == vid && drive.pid == pid);
    if (drive.opens < 0) return drive.opens;
    handle->device = id - 100;
    ++open_handles;
    return 0;
}
s32 USBStorage_Close(usbstorage_handle*) {
    --open_handles;
    return 0;
}
s32 USBStorage_GetMaxLUN(usbstorage_handle* handle) {
    return static_cast<s32>(drives[static_cast<std::size_t>(handle->device)].units.size());
}
s32 USBStorage_MountLUN(usbstorage_handle* handle, u8 lun) {
    return drives[static_cast<std::size_t>(handle->device)].units.at(lun).mounts ? 0 : -1;
}
s32 USBStorage_ReadCapacity(usbstorage_handle* handle, u8 lun, u32* bytes, u32* last_sector) {
    const Unit& unit = drives[static_cast<std::size_t>(handle->device)].units.at(lun);
    *bytes = unit.sector_bytes;
    *last_sector = unit.last_sector;
    return unit.says_size ? 0 : -1;
}
s32 USBStorage_Read(usbstorage_handle* handle, u8 lun, u32 sector, u16 count, u8* out) {
    const Unit& unit = drives[static_cast<std::size_t>(handle->device)].units.at(lun);
    EXPECT(sector == 0 && count == 1);
    if (!unit.reads) return -1;
    std::memset(out, unit.start, 512);
    return 0;
}
}

namespace riftwii::wii {
void logf(const char*, ...) {}
bool UsbScanAllocationFailed() { return !has_room; }
UsbScanLimit::UsbScanLimit(std::uint32_t) {}
UsbScanLimit::~UsbScanLimit() = default;
bool UsbScanLimit::expired() const { return !in_time; }
}  // namespace riftwii::wii

int main() {
    test_hold();
    test_which_drive();
    if (failures == 0) std::cout << "All usbhold tests passed.\n";
    return failures == 0 ? 0 : 1;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "usbcatalog.hpp"

#include <fat.h>
#include <gccore.h>
#include <ogc/es.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/usbstorage.h>
#include <malloc.h>
#include <network.h>
#include <unistd.h>
#include <sdcard/wiisd_io.h>

#include <algorithm>
#include <optional>
#include <functional>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <set>
#include <sys/stat.h>

#include "d2xsd.hpp"
#include "i18n.hpp"
#include "gclaunch.hpp"
#include "loadersettings.hpp"
#include "online.hpp"
#include "boot.hpp"
#include "di.hpp"
#include "ios_reload.hpp"
#include "log.hpp"
#include "wfsdrive.hpp"
#include "mem1tail.h"
#include "menuios.hpp"
#include "netshares.hpp"
#include "netsock.hpp"
#include "riftwii/apply.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/disc.hpp"
#include "riftwii/gxpatches.hpp"
#include "riftwii/imagecache.hpp"
#include "riftwii/launch.hpp"
#include "riftwii/netshare_client.hpp"
#include "riftwii/rvz.hpp"
#include "riftwii/sha1.hpp"
#include "riftwii/textlines.hpp"
#include "riftwii/titles.hpp"
#include "riftwii/wbfspart.hpp"
#include "riftwii/bnr.hpp"
#include "riftwii/d2xversion.hpp"
#include "riftwii/wiicrypt.hpp"
#include "otpkey.hpp"
#include "memlimits.hpp"
#include "menumusic.hpp"
#include "progress.hpp"
#include "umsdev.hpp"
#include "usbscanlimit.hpp"
#include "gcadapter.hpp"
#include "usbinput.hpp"
#include "skin.hpp"
#include "nanduse.hpp"
#include "nandpermissions.hpp"
#include "textfile.hpp"

namespace riftwii::wii {
namespace {
// A USB drive's first block, read with room for a 4 KiB sector.
constexpr std::size_t kBlock0Bytes = 4096;
// USB drives may be FAT32 or NTFS, or formatted as WBFS (read through
// RiftWii's own walkers, the same way d2x will read the image: raw 512-byte
// blocks); SD images stay FAT32 or NTFS. libfat is only asked to mount usb:
// to bring the storage interface up; its answer does not matter.
std::vector<MountedImageVolume> g_usb_volumes;
std::vector<ImagePartitionFailure> g_usb_partition_failures;
std::uint64_t g_usb_mount_generation = 0;
bool g_usb_preferred_known = false;
std::uint64_t g_usb_preferred_lba = 0;
// The USB drive is used by several threads: the drive scan (Home's scan
// thread), the covers' loader (emulator covers, the player's own covers)
// and the menu thread (music, icons, mod folders, a game's page). The
// volumes' FAT32 and NTFS code keeps caches in its const methods, the
// storage driver its request, and read_usb_range the last file it looked
// up, so every use of the drive takes this one lock: each volume operation
// and sector read on its own, a lookup for its whole length, and mounting or
// dropping the volumes while the list changes (which reads the drive, so can
// hold it a long while: the GUI's and the covers' reads wait for the scan,
// DriveScanDone, rather than for the lock). Deletes and saves also replace
// the volume list. The lock is recursive because a lookup
// that holds it reads through a volume, which takes it again. Made at start
// (InitUsbLock), before any other thread runs.
mutex_t g_usb_lock = LWP_MUTEX_NULL;
struct UsbLocked {
    UsbLocked() {
        if (g_usb_lock != LWP_MUTEX_NULL) LWP_MutexLock(g_usb_lock);
    }
    ~UsbLocked() {
        if (g_usb_lock != LWP_MUTEX_NULL) LWP_MutexUnlock(g_usb_lock);
    }
};
// A mounted USB volume whose every operation holds the lock.
class LockedVolume : public ImageVolume {
public:
    explicit LockedVolume(std::unique_ptr<ImageVolume>&& inner) : inner_(std::move(inner)) {}
    const char* kind() const override { return inner_->kind(); }
    bool lookup(const std::string& path, VolumeFile& out, std::string& error) const override {
        UsbLocked locked;
        return inner_->lookup(path, out, error);
    }
    bool list(const std::string& path, std::vector<VolumeEntry>& out, std::string& error) const override {
        UsbLocked locked;
        return inner_->list(path, out, error);
    }
    bool read(const VolumeFile& file, std::uint64_t offset, std::uint8_t* out, std::size_t length) const override {
        UsbLocked locked;
        return inner_->read(file, offset, out, length);
    }
    bool fat32_start(std::uint64_t& lba) const override { return inner_->fat32_start(lba); }

private:
    std::unique_ptr<ImageVolume> inner_;
};
// A USB drive formatted as WBFS, with no file system: read only through
// wbfspart, its games in slots rather than files.
std::vector<WbfsPartition> g_usb_wbfs;
std::unique_ptr<ImageVolume> g_sd_volume;
bool g_raw_mounted = false;
bool g_libfat_mounted = false;
bool g_usb_started = false;  // libogc's USB storage driver runs
bool g_sd_back = false;  // SD remounted (and the log reopened) after an IOS reload
bool g_usb_wiiu_drive = false;  // the only drive found is a Wii U's own (usb_only_wiiu_drive)
std::string g_usb_unreadable_devices;
UsbReadFailure g_usb_read_failure = UsbReadFailure::Unspecified;
// What a drive whose block 0 looks encrypted is called in the log and the
// scan's error (the menu words it for players itself).
constexpr const char* kWiiUDriveError =
    "the USB drive is a Wii U's own storage drive (encrypted by the Wii U); RiftWii cannot read it and leaves it alone";
// The RVZ game being launched: the loader's partition reads come from it.
std::shared_ptr<const ByteSource> g_rvz_file;
std::unique_ptr<RvzImage> g_rvz;
// The file d2x's stub was made from (prepare_rvz_launch): its size and the
// stub's SHA-1, for checking that the file read after the IOS reload is
// still the same one.
std::uint64_t g_stub_file_bytes = 0;
Sha1Digest g_stub_digest{};
// And whether a share session of this Play signed, or a reply's signature
// was wrong: the game must not then be read over an unsigned one, after the
// reload or when another cIOS slot is tried (#751). Only a new Play clears
// it (open_share_game).
bool g_play_signed = false;
std::string signing_lost_error() {
    return std::string("RVZ: ") +
           tr("this SMB server needed signing earlier but does not use it now, so the game was not started");
}
std::unique_ptr<RvzPartitionSource> g_rvz_partition;
std::size_t g_rvz_partition_index = SIZE_MAX;  // the partition last opened
VolumeFile g_rvz_volume_file;
bool g_rvz_on_usb = false;

// An RVZ on a network share (issue #699, docs/NETSHARES.md), for the
// loader's own reads. The game's reads go over a second connection that
// the runtime takes over (rvz_resident_options).
class ShareFileSource final : public ByteSource {
public:
    explicit ShareFileSource(netshare::Game game) : game_(std::move(game)) {}

    bool connect(std::string& error) {
        transport_ = NetShareTransport();
        if (transport_) client_.reset(new (std::nothrow) netshare::Client(*transport_));
        if (!client_) {
            error = "out of memory for the share connection";
            return false;
        }
        netshare::Entry entry;
        const bool connected = client_->connect(game_.share, error);
        note_signing();
        if (!connected) return false;
        if (!client_->stat(game_.path, entry, error)) {
            note_signing();
            return false;
        }
        size_ = entry.size;
        entry_ = entry;
        return true;
    }

    // Whether the loader's own session signs (SMB signing, #715).
    bool signing() const { return client_ && client_->signing_active(); }
    // Whether reconnect found the server no longer signing after it had.
    bool signing_lost() const { return signing_lost_; }

    // For after the network was stopped under the connection: its socket is
    // gone, and its number may already be a new socket's, so it is
    // forgotten rather than closed.
    // The file must still be the one the image's header and group table
    // were read from: one whose size or write or change time (SMB's
    // LastWriteTime and ChangeTime, NFS's time_modify) differs from the
    // first stat's is refused (netshare::same_file).
    bool reconnect(std::string& error) {
        const netshare::Entry opened = entry_;
        if (transport_) transport_->release_socket();
        client_.reset();
        transport_.reset();
        if (!NetStart(error, true) || !connect(error)) return false;
        if (!netshare::same_file(opened, entry_)) {
            error = "the file changed on the share since it was opened";
            return false;
        }
        // The image's header and group table came over a signing session, or a
        // reply since was signed wrongly: an unsigned replacement must not
        // stand in for it.
        if (signed_once_ && !signing()) {
            signing_lost_ = true;
            error = "the share's new connection is not signed, and this game's has to be";
            return false;
        }
        return true;
    }

    std::uint64_t size() const override { return size_; }

    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        if (!client_) return false;
        std::string error;
        if (client_->read(game_.path, offset, destination, length, error)) return true;
        note_signing();
        logf("Network share: reading %s at 0x%llx failed (%s)\n", game_.path.c_str(),
             static_cast<unsigned long long>(offset), error.c_str());
        return false;
    }

    const netshare::Game& game() const { return game_; }
    // The file as the loader's stat found it (its size and times).
    const netshare::Entry& opened() const { return entry_; }

private:
    // Kept across reconnect, as the group table and header were read over a
    // signed session, and for the whole Play, whose next cIOS slot opens the
    // file anew (#751 review). Noted when a connection is made, and again
    // when a stat or a read fails: a reply's signature can be wrong at any
    // point, on a session that had not needed signing too.
    void note_signing() const {
        if (!client_->next_must_sign()) return;
        signed_once_ = true;
        g_play_signed = true;
    }

    netshare::Game game_;
    std::uint64_t size_ = 0;
    netshare::Entry entry_;
    mutable bool signed_once_ = false;  // a session of this image signed, or stopped over signing
    bool signing_lost_ = false;         // and reconnect found a session that did not
    std::unique_ptr<netshare::Transport> transport_;  // outlives the client, which borrows it
    mutable std::unique_ptr<netshare::Client> client_;
};
std::shared_ptr<ShareFileSource> g_rvz_share;
// The runtime's connection (rvz_resident_options) went to the game with it.
bool g_share_stream_given = false;
// After the reload into the cIOS: the USB drive through d2x's /dev/usb2,
// for an RVZ game on it (libogc's USB driver is shut down by then).
std::vector<MountedImageVolume> g_rvz_usb_volumes;
constexpr const char* kRvzStubDir = "sd:/riftwii/rvz";
constexpr std::size_t kMaxGames = 4000;
constexpr u8 kUsbClassMassStorage = 0x08;

// With more than one drive plugged in (a Wii U's own drive beside the one
// with the games), libogc's storage driver takes whichever answers first.
// RiftWii opens the one it can read instead (pick_drive) and reads it
// through this, as libogc's driver would.
struct PickedDrive {
    bool open = false;
    usbstorage_handle handle{};
    u8 lun = 0;
    u32 sector_bytes = 0;
    u8* bounce = nullptr;  // MEM2, 32-byte aligned, as the driver wants
    // What it is, to find it again (a USB device change gives it a new
    // device id) and for d2x to pick the same drive at launch.
    u16 vid = 0, pid = 0;
    u32 sectors = 0;
    std::uint64_t sector0_hash = 0;
    bool known = false;
};
PickedDrive g_picked;
constexpr u32 kPickedBounce = 32 * 1024;

bool reopen_picked();

bool picked_read_once(sec_t sector, sec_t count, void* out) {
    if (!g_picked.open || g_picked.sector_bytes == 0) return false;
    auto* dst = static_cast<std::uint8_t*>(out);
    const u32 per = kPickedBounce / g_picked.sector_bytes;
    while (count > 0) {
        const u32 n = std::min<u32>(count, per);
        if (USBStorage_Read(&g_picked.handle, g_picked.lun, sector, static_cast<u16>(n), g_picked.bounce) < 0)
            return false;
        std::memcpy(dst, g_picked.bounce, n * g_picked.sector_bytes);
        dst += n * g_picked.sector_bytes;
        sector += n;
        count -= n;
    }
    return true;
}
bool picked_write(sec_t sector, sec_t count, const void* in) {
    if (!g_picked.open || g_picked.sector_bytes == 0) return false;
    const auto* src = static_cast<const std::uint8_t*>(in);
    const u32 per = kPickedBounce / g_picked.sector_bytes;
    while (count > 0) {
        const u32 n = std::min<u32>(count, per);
        std::memcpy(g_picked.bounce, src, n * g_picked.sector_bytes);
        if (USBStorage_Write(&g_picked.handle, g_picked.lun, sector, static_cast<u16>(n), g_picked.bounce) < 0)
            return false;
        src += n * g_picked.sector_bytes;
        sector += n;
        count -= n;
    }
    return true;
}
bool picked_yes() { return g_picked.open; }
bool picked_shutdown() {
    if (g_picked.open) USBStorage_Close(&g_picked.handle);
    g_picked.open = false;
    return true;
}
// libogc's storage driver takes a USB device change reported by IOS as
// the drive's removal and fails every read from then on: bringing up the
// network of a USB LAN adapter does that on IOS 58. isInserted() finds
// the drive again (opened under its new device id), so a failed read does
// that once and is tried again.
bool usb_read_sectors(sec_t sector, sec_t count, void* out) {
    UsbLocked locked;
    // Reopening can clear g_picked.open. Retry with the reader we started with.
    const bool picked = g_picked.open;
    const auto read = picked ? picked_read_once : __io_usbstorage.readSectors;
    if (read(sector, count, out)) return true;
    const bool back = picked ? reopen_picked() : __io_usbstorage.isInserted();
    logf("USB: a read of sector %lu failed; the drive %s\n", static_cast<unsigned long>(sector),
         back ? "was opened again (a USB device change, such as a network adapter starting?)" : "is gone");
    return back && read(sector, count, out);
}
const DISC_INTERFACE kPickedIo = {DEVICE_TYPE_WII_USB, FEATURE_MEDIUM_CANREAD | FEATURE_MEDIUM_CANWRITE | FEATURE_WII_USB,
                                  picked_yes, picked_yes, usb_read_sectors, picked_write, picked_yes, picked_shutdown};

// libfat's usb: goes through the same retry.
DISC_INTERFACE g_usb_io;

bool usb_read(std::uint64_t sector, std::uint32_t count, std::uint8_t* out) {
    return sector <= 0xFFFFFFFFull && usb_read_sectors(static_cast<sec_t>(sector), count, out);
}
// The volume code reads 512-byte blocks: a drive with bigger sectors would
// overrun its buffers.
bool d2x_usb_block_read(std::uint64_t sector, std::uint32_t count, std::uint8_t* out) {
    return ums::SectorBytes() == 512 && ums::Read(sector, count, out);
}
// A read of the card can fail for a moment (it did as the menu's GameCube
// adapter started): tried again before the card counts as unreadable.
bool sd_read(std::uint64_t sector, std::uint32_t count, std::uint8_t* out) {
    if (sector > 0xFFFFFFFFull) return false;
    for (int attempt = 1; attempt <= 4; ++attempt) {
        if (sd_interface()->readSectors(static_cast<sec_t>(sector), count, out)) {
            if (attempt > 1) logf("SD: a read of sector %lu worked on try %d\n", static_cast<unsigned long>(sector), attempt);
            return true;
        }
        usleep(50000);
    }
    logf("SD: a read of sector %lu failed 4 times\n", static_cast<unsigned long>(sector));
    return false;
}
const char* device_name(ImageDevice device) { return device == ImageDevice::Usb ? "USB" : "SD"; }
// On IOS 58 libogc lists every USB device that is not HID under the
// mass-storage class, a USB LAN adapter too (once IOS has seen it, so not
// always on the first start). Such an entry is asked for its interfaces as
// libogc's storage driver does; opening one there only resumes it and
// closing does not suspend it. Under a cIOS (device id 0) IOS filters the
// class itself. An unreadable descriptor is kept as an unknown device: it
// must not turn a listed, broken drive into a claim that nothing is plugged in.
bool is_mass_storage(const usb_device_entry& entry, bool& no_interface) {
    no_interface = false;
    bool bulk_only = false;
    if (entry.device_id == 0) return true;
    s32 fd = -1;
    if (USB_OpenDevice(entry.device_id, entry.vid, entry.pid, &fd) < 0) {
        logf("USB: device %04x:%04x is listed but its descriptors could not be opened.\n", entry.vid, entry.pid);
        return true;
    }
    usb_devdesc desc;
    std::memset(&desc, 0, sizeof(desc));
    bool storage = false;
    const s32 described = USB_GetDescriptors(fd, &desc);
    if (described >= 0) {
        for (u8 c = 0; c < desc.bNumConfigurations; ++c) {
            const usb_configurationdesc& conf = desc.configurations[c];
            for (u8 i = 0; i < conf.bNumInterfaces; ++i) {
                const usb_interfacedesc& iface = conf.interfaces[i];
                logf("USB: device %04x:%04x interface %u alternate %u: class %02x, subclass %02x, protocol %02x, %u endpoints.\n",
                     entry.vid, entry.pid, iface.bInterfaceNumber, iface.bAlternateSetting,
                     iface.bInterfaceClass, iface.bInterfaceSubClass, iface.bInterfaceProtocol, iface.bNumEndpoints);
                if (iface.bInterfaceClass == kUsbClassMassStorage) {
                    storage = true;
                    if (iface.bInterfaceProtocol == 0x50) bulk_only = true;
                    if (iface.bInterfaceProtocol != 0x50) {
                        logf("USB: device %04x:%04x does not expose bulk-only storage on this interface; IOS58's storage driver cannot use UASP.\n",
                             entry.vid, entry.pid);
                    }
                }
            }
        }
        USB_FreeDescriptors(&desc);
    }
    USB_CloseDevice(&fd);
    if (described < 0) {
        logf("USB: device %04x:%04x is listed but reading its descriptors failed (%d).\n", entry.vid, entry.pid, described);
        return true;
    }
    no_interface = storage && !bulk_only;
    if (!storage) logf("USB: %04x:%04x is not a drive (a network adapter or hub?), not counted\n", entry.vid, entry.pid);
    return storage;
}

// Reopens the picked drive by what it is, after it went away.
bool reopen_picked() {
    if (!g_picked.known) return false;
    if (g_picked.open) USBStorage_Close(&g_picked.handle);
    g_picked.open = false;
    static usb_device_entry devices[8] ATTRIBUTE_ALIGN(32);
    u8 listed = 0;
    if (USB_GetDeviceList(devices, 8, kUsbClassMassStorage, &listed) < 0) return false;
    for (u8 i = 0; i < listed && i < 8; ++i) {
        if (UsbScanExpired()) break;
        const usb_device_entry& d = devices[i];
        if (d.vid != g_picked.vid || d.pid != g_picked.pid) continue;
        usbstorage_handle h{};
        if (USBStorage_Open(&h, d.device_id, d.vid, d.pid) < 0) continue;
        u32 bytes = 0, sectors = 0;
        if (USBStorage_MountLUN(&h, g_picked.lun) >= 0 && USBStorage_ReadCapacity(&h, g_picked.lun, &bytes, &sectors) >= 0 &&
            bytes == g_picked.sector_bytes && sectors == g_picked.sectors &&
            USBStorage_Read(&h, g_picked.lun, 0, 1, g_picked.bounce) >= 0 &&
            usb_sector0_hash(g_picked.bounce, bytes) == g_picked.sector0_hash) {
            g_picked.handle = h;
            g_picked.open = true;
            return true;
        }
        USBStorage_Close(&h);
    }
    return false;
}

// Of several drives, the one with the games: a drive a USB loader
// formatted as WBFS, a DVD drive (2048-byte sectors, a disc), or one whose
// volume holds a game folder (usb_wanted_folders). Failing that, the first
// RiftWii can read at all (a partition table or a FAT32, NTFS or exFAT
// volume: the 0x55AA that ends sector 0). A Wii U's own drive has none of
// them. False when none is (each drive and what it holds go to the log).
// With a FAT32 stick and a games drive both plugged in, the first readable
// one used to win, and d2x could then read the other at launch.
enum class PickDriveResult { Ready, NotReady, Unsuitable, SetupFailed };

// `wiiu_drive_seen` is set when one of the drives is a Wii U's own.
PickDriveResult pick_drive(const usb_device_entry* devices, u8 listed, UsbScanDiagnosis& diagnosis,
                           bool& wiiu_drive_seen, std::string& error) {
    if (!g_picked.bounce) g_picked.bounce = skin::Mem2Alloc(kPickedBounce, skin::Mem2Part::UsbDrives);
    if (!g_picked.bounce) {
        error = "no MEM2 left for the USB buffer";
        g_usb_read_failure = UsbReadFailure::Memory;
        return PickDriveResult::SetupFailed;
    }
    if (USBStorage_Initialize() < 0) {
        error = "USB storage could not allocate its request memory";
        g_usb_read_failure = UsbReadFailure::Memory;
        return PickDriveResult::SetupFailed;
    }
    const std::vector<std::string> wanted = usb_wanted_folders();
    struct Candidate {
        usbstorage_handle handle{};
        u8 lun = 0;
        u32 bytes = 0, sectors = 0;
        u16 vid = 0, pid = 0;
        std::uint64_t hash = 0;
        bool games = false;
    };
    std::vector<Candidate> readable;
    bool saw_wiiu = false;
    bool may_become_ready = false;
    for (u8 i = 0; i < listed && i < 8; ++i) {
        if (UsbScanExpired()) break;
        const usb_device_entry& d = devices[i];
        usbstorage_handle h{};
        const s32 opened = USBStorage_Open(&h, d.device_id, d.vid, d.pid);
        if (opened < 0) {
            logf("USB: drive %04x:%04x did not open (%d; -10000 means no bulk-only storage interface, -10008 means a timeout).\n",
                 d.vid, d.pid, opened);
            if (opened != USBSTORAGE_ENOINTERFACE) may_become_ready = true;
            continue;
        }
        bool kept = false;
        const s32 luns = std::max<s32>(1, USBStorage_GetMaxLUN(&h));
        logf("USB: drive %04x:%04x selected interface %u alternate %u, bulk endpoints %02x/%02x, %d logical drive(s).\n",
             d.vid, d.pid, static_cast<unsigned>(h.interface), static_cast<unsigned>(h.altInterface), h.ep_in, h.ep_out, luns);
        for (s32 lun = 0; lun < luns && lun < 8; ++lun) {
            if (UsbScanExpired()) break;
            u32 bytes = 0, sectors = 0;
            const s32 mounted = USBStorage_MountLUN(&h, static_cast<u8>(lun));
            const s32 capacity = mounted < 0 ? mounted : USBStorage_ReadCapacity(&h, static_cast<u8>(lun), &bytes, &sectors);
            if (capacity < 0) {
                may_become_ready = true;
                logf("USB: drive %04x:%04x logical drive %d did not become readable (readiness %d, capacity %d).\n",
                     d.vid, d.pid, static_cast<int>(lun), mounted, capacity);
                continue;
            }
            if (bytes != 512 && bytes != 2048) {
                diagnosis.unsupported_sector_size();
                logf("USB: drive %04x:%04x logical drive %d has %u-byte sectors; game files need 512-byte sectors.\n",
                     d.vid, d.pid, static_cast<int>(lun), static_cast<unsigned>(bytes));
                continue;
            }
            bool ok = bytes == 2048, games = ok;
            const char* what = ok ? "a DVD drive" : "nothing RiftWii reads (a Wii U's own drive?)";
            std::uint64_t hash = 0;
            const s32 block_read = USBStorage_Read(&h, static_cast<u8>(lun), 0, 1, g_picked.bounce);
            if (block_read < 0) may_become_ready = true;
            if (block_read >= 0) {
                diagnosis.readable_media();
                const u8* b = g_picked.bounce;
                hash = usb_sector0_hash(b, bytes);
                const u8 unit = static_cast<u8>(lun);
                const BlockReader read = [&h, unit](std::uint64_t sector, std::uint32_t count, std::uint8_t* out) {
                    while (count > 0) {
                        const u32 n = std::min<u32>(count, kPickedBounce / 512);
                        if (sector > 0xFFFFFFFFull ||
                            USBStorage_Read(&h, unit, static_cast<u32>(sector), static_cast<u16>(n), g_picked.bounce) < 0)
                            return false;
                        std::memcpy(out, g_picked.bounce, n * 512);
                        out += n * 512;
                        sector += n;
                        count -= n;
                    }
                    return true;
                };
                if (bytes == 512 && b[510] == 0x55 && b[511] == 0xAA) {
                    ok = true;
                    what = "a partition table or a FAT32/NTFS volume";
                    // Whether its volume holds a game folder, read through
                    // this drive's own handle.
                    std::unique_ptr<ImageVolume> volume;
                    std::string why;
                    if (mount_image_volume(read, volume, why, wanted)) {
                        for (const std::string& folder : wanted) {
                            if (folder == "riivolution") continue;  // packs, not games
                            std::vector<VolumeEntry> entries;
                            const std::string path = folder[0] == '/' ? folder : "/" + folder;
                            if (volume->list(path, entries, why)) {
                                games = true;
                                what = "a volume with a game folder";
                                break;
                            }
                        }
                    }
                } else if (bytes == 512 && std::memcmp(b, "WBFS", 4) == 0) {
                    ok = games = true;
                    what = "a WBFS drive";
                } else if (bytes == 512 && classify_drive_block0(b) == DriveBlock0::WiiU) {
                    // Encrypted: a Wii U's own drive, or this Wii's WFS drive
                    // (Dragon Quest X's), which only this Wii's key opens.
                    char which[48];
                    std::snprintf(which, sizeof which, "drive %04x:%04x LUN %d", d.vid, d.pid, static_cast<int>(lun));
                    what = ProbeWfsDrive(read, sectors, which) ? "this Wii's WFS drive (Dragon Quest X's; its game is not read from here)"
                                                               : "a Wii U's own drive (encrypted; left alone)";
                    saw_wiiu = true;
                }
            }
            logf("USB: drive %04x:%04x LUN %d: %u sectors of %u bytes, %s\n", d.vid, d.pid, static_cast<int>(lun),
                 static_cast<unsigned>(sectors), static_cast<unsigned>(bytes), what);
            if (ok && !UsbScanPending(h.usb_fd)) {
                readable.push_back(Candidate{h, static_cast<u8>(lun), bytes, sectors, d.vid, d.pid, hash, games});
                kept = true;
                break;  // one LUN per drive
            }
            if (UsbScanPending(h.usb_fd)) may_become_ready = true;
        }
        if (!kept) USBStorage_Close(&h);
    }
    if (readable.empty()) {
        if (saw_wiiu) wiiu_drive_seen = true;
        error = "none of the USB drives plugged in has a FAT32 or NTFS volume RiftWii can read (a Wii U-formatted "
                "drive cannot be read: the games need a drive formatted FAT32 or NTFS on a computer)";
        // A readable but unformatted disk must not stop a second disk from
        // spinning up. Retry only if some candidate had a readiness/read error.
        return may_become_ready ? PickDriveResult::NotReady : PickDriveResult::Unsuitable;
    }
    std::size_t pick = 0;
    for (std::size_t i = 0; i < readable.size(); ++i) {
        if (readable[i].games) {
            pick = i;
            break;
        }
    }
    for (std::size_t i = 0; i < readable.size(); ++i) {
        if (i != pick) USBStorage_Close(&readable[i].handle);
    }
    const Candidate& c = readable[pick];
    g_picked.handle = c.handle;
    g_picked.lun = c.lun;
    g_picked.sector_bytes = c.bytes;
    g_picked.vid = c.vid;
    g_picked.pid = c.pid;
    g_picked.sectors = c.sectors;
    g_picked.sector0_hash = c.hash;
    g_picked.known = true;
    g_picked.open = true;
    __io_usbstorage_sector_size = c.bytes;  // as libogc's driver sets it: the rest reads it
    logf("USB: using drive %04x:%04x%s\n", c.vid, c.pid,
         c.games ? "" : " (no game folder found on any drive)");
    return PickDriveResult::Ready;
}

// A USB DVD drive (2048-byte sectors) holding a Wii disc burned as-is:
// the whole drive is the disc, listed as one game and handed to d2x as a
// single fragment (riftwii/usbgame.hpp, build_raw_disc_fragments).
bool g_usb_raw_disc = false;
ImageGame g_usb_disc_game;

// The drive's sectors as a disc, through libogc's driver.
class UsbRawDisc final : public ByteSource {
public:
    std::uint64_t size() const override { return 0x230480000ull; }  // a dual-layer Wii disc
    bool read(std::uint64_t offset, std::uint8_t* destination, std::size_t length) const override {
        // Kept after Home's scan stack (wii/core/mem1tail.c).
        auto& bounce = riftwii_usb_disc_bounce;
        const std::uint32_t bytes = __io_usbstorage_sector_size;
        if (bytes == 0 || bytes > sizeof(bounce)) return false;
        while (length > 0) {
            const std::uint64_t sector = offset / bytes;
            const std::size_t skip = static_cast<std::size_t>(offset % bytes);
            const std::uint32_t count = static_cast<std::uint32_t>(
                std::min<std::uint64_t>((skip + length + bytes - 1) / bytes, sizeof(bounce) / bytes));
            if (sector > 0xFFFFFFFFull || !usb_read_sectors(static_cast<sec_t>(sector), count, bounce)) return false;
            const std::size_t take = std::min<std::size_t>(length, count * bytes - skip);
            std::memcpy(destination, bounce + skip, take);
            destination += take;
            offset += take;
            length -= take;
        }
        return true;
    }
};

// A drive with sectors other than 512 bytes: a Wii disc burned to a DVD in
// a USB DVD drive, or nothing RiftWii can use.
bool open_usb_raw_disc(std::string& error) {
    const std::uint32_t bytes = __io_usbstorage_sector_size;
    const UsbRawDisc disc;
    DiscHeader header;
    std::string why;
    if (!read_disc_header(disc, header, why) || !header.wii_magic) {
        error = "the USB device has " + std::to_string(bytes) +
                "-byte sectors and holds no Wii disc (a USB DVD drive plays a Wii game burned to the DVD as it is; "
                "other drives need 512-byte sectors)";
        return false;
    }
    std::uint64_t end = 0;
    ImageGame game;
    if (!disc_data_end(disc, end, why) || !build_raw_disc_fragments(end, bytes, game.fragments, why)) {
        error = "the Wii disc in the USB DVD drive cannot be read: " + why;
        return false;
    }
    game.device = ImageDevice::Usb;
    game.path = "usb:/";
    game.format = UsbImageFormat::Iso;
    game.id = header.game_id;
    game.title = header.title;
    game.revision = header.version;
    game.disc_number = header.disc_number;
    game.checked = true;
    logf("USB DVD: %s \"%s\", data to %llu MiB, %u sectors of %u bytes\n", game.id.c_str(), game.title.c_str(),
         static_cast<unsigned long long>(end >> 20), static_cast<unsigned>(game.fragments.entries[0].count),
         static_cast<unsigned>(bytes));
    g_usb_disc_game = std::move(game);
    g_usb_raw_disc = true;
    return true;
}

bool lock_volumes(std::vector<MountedImageVolume>& volumes) {
    for (MountedImageVolume& item : volumes) {
        auto* wrapped = new (std::nothrow) LockedVolume(std::move(item.volume));
        if (!wrapped) return false;
        item.volume.reset(wrapped);
    }
    return true;
}

bool (*g_usb_search_stop)() = nullptr;  // SetUsbSearchStop
bool g_usb_search_stopped = false;

bool ensure_usb(std::string& error) {
    UsbLocked scan_locked;
    g_usb_search_stopped = false;
    if (g_raw_mounted && (!g_usb_volumes.empty() || g_usb_raw_disc || !g_usb_wbfs.empty())) {
        g_usb_unreadable_devices.clear();
        return true;
    }
    // Without the lock (InitUsbLock failed), the drive is shared by threads
    // that would trip over each other: not mounted at all.
    if (g_usb_lock == LWP_MUTEX_NULL) {
        error = "the USB drive's lock could not be set up";
        return false;
    }
    // IOS58 descriptor probes open the same device identifier as the live
    // reader. Closing a probe removes its removal callback too. Shut down
    // the old reader first so libogc opens it and registers that callback anew.
    if (g_usb_started) {
        __io_usbstorage.shutdown();
        g_usb_started = false;
    }
    g_usb_partition_failures.clear();
    g_usb_preferred_known = false;
    g_usb_wiiu_drive = false;
    ForgetWfsDrive();
    // The limit covers finding the drive and waiting for it to be ready,
    // nothing after: mounting a big drive can take seconds on its own (a
    // tester's 326-game WBFS hard drive spent 7 s in libfat's attempt), and
    // a spinning-up disk must not leave it less time than it had before.
    std::optional<UsbScanLimit> ready_limit(std::in_place, 10000);
    struct CloseFailedMount {
        ~CloseFailedMount() {
            if (g_raw_mounted) g_usb_unreadable_devices.clear();
            else release_usb_driver();
        }
    } close_failed_mount;
    g_usb_unreadable_devices.clear();
    g_usb_read_failure = UsbReadFailure::Unspecified;
    if (UsbScanAllocationFailed()) {
        g_usb_read_failure = UsbReadFailure::Memory;
        error = "there is not enough MEM2 for the USB scan request buffers";
        return false;
    }
    logf("USB: looking for readable storage; requests and retries share a 10 s limit.\n");
    if (USB_Initialize() < 0) {
        error = "USB storage did not start";
        return false;
    }
    static usb_device_entry devices[8] ATTRIBUTE_ALIGN(32);
    u8 listed = 0;
    u8 drives = 0;
    UsbScanDiagnosis diagnosis;
    do {
        if (USB_GetDeviceList(devices, 8, kUsbClassMassStorage, &listed) < 0) {
            error = "the USB device list could not be read";
            return false;
        }
        for (u8 i = 0; i < listed && i < 8; ++i) {
            bool no_interface = false;
            const bool picked_open = g_picked.open && devices[i].device_id == g_picked.handle.usb_fd;
            if (!picked_open && !is_mass_storage(devices[i], no_interface)) continue;
            diagnosis.listed_device(no_interface);
            char ids[16];
            std::snprintf(ids, sizeof ids, "%04x:%04x", devices[i].vid, devices[i].pid);
            if (!g_usb_unreadable_devices.empty()) g_usb_unreadable_devices += ", ";
            g_usb_unreadable_devices += ids;
            devices[drives++] = devices[i];
        }
        if (drives != 0 || ready_limit->expired()) break;
        if (g_usb_search_stop && g_usb_search_stop()) {
            g_usb_search_stopped = true;
            error = "the search for a USB drive was stopped";
            logf("USB: the search for a drive was stopped, as something was opened; it is done again later\n");
            return false;
        }
        usleep(250000);
    } while (!ready_limit->expired());
    if (drives == 0) {
        error = "no USB mass-storage device is inserted";
        return false;
    }
    // Keep libogc's standard reader for one drive. Only several drives
    // need RiftWii to choose the one with readable games.
    bool ready = g_picked.open;
    if (drives > 1) {
        logf("USB: %u drives plugged in; looking for the one with the games\n", static_cast<unsigned>(drives));
        bool wiiu_drive_seen = false;
        while (!ready && !ready_limit->expired()) {
            const PickDriveResult result = pick_drive(devices, drives, diagnosis, wiiu_drive_seen, error);
            if (result == PickDriveResult::SetupFailed) return false;
            ready = result == PickDriveResult::Ready;
            if (UsbScanExhausted() || result == PickDriveResult::Unsuitable) break;
            if (!ready) usleep(250000);
        }
        // Said only once no other drive can still become ready: a games
        // drive beside the Wii U's own may need a few seconds to start up.
        if (!ready && wiiu_drive_seen) {
            g_usb_wiiu_drive = true;
            error = kWiiUDriveError;
            return false;
        }
    } else {
        logf("USB: starting storage\n");
        if (!__io_usbstorage.startup()) {
            error = "USB storage did not start (use a powered USB drive)";
            return false;
        }
        g_usb_started = true;
        logf("USB: checking for a device\n");
        while (!ready && !ready_limit->expired()) {
            ready = __io_usbstorage.isInserted();
            if (UsbScanExhausted()) break;
            if (!ready) usleep(250000);
        }
    }
    // A probe may have read sector 0 before a later request stalled. Do not
    // leave readiness with that handle still running an unanswered command.
    // V5 device identifiers are transfer handles. V0's single list entry
    // has identifier zero, so only that path needs the scope-wide fallback.
    bool pending = false;
    if (g_picked.open) pending = UsbScanPending(g_picked.handle.usb_fd);
    else if (devices[0].device_id == 0) pending = UsbScanPending();
    else pending = UsbScanPending(devices[0].device_id);
    if (!ready || pending) {
        g_usb_read_failure = pending ? UsbReadFailure::NotReady : diagnosis.failure();
        if (UsbScanExhausted()) {
            g_usb_read_failure = UsbReadFailure::RequestSlots;
            error = "USB scanning cannot continue because all four request slots still have unanswered IOS requests; "
                    "try again after they finish, or restart the console";
        } else if (g_usb_read_failure == UsbReadFailure::Interface) {
            error = "USB device " + g_usb_unreadable_devices +
                    " is listed but has no bulk-only storage interface available under the menu IOS";
        } else if (g_usb_read_failure == UsbReadFailure::SectorSize) {
            error = "USB device(s) " + g_usb_unreadable_devices +
                    " use unsupported sector sizes; game files need 512-byte sectors";
        } else if (g_usb_read_failure == UsbReadFailure::NotReady) {
            error = "USB device(s) " + g_usb_unreadable_devices +
                    " are listed but could not be read within 10 s; see the storage results in session.log";
        }
        logf("USB: %s.\n", error.c_str());
        return false;
    }
    // Ready: the rest is ordinary reads with libogc's own per-request limits.
    ready_limit.reset();
    g_usb_read_failure = UsbReadFailure::Unspecified;
    // libfat's mount path populates the default driver's sector-size state.
    // It fails on NTFS, which is fine: the drive is read raw below.
    // Skip libfat for a known WBFS drive, whose failed FAT mount can take
    // seconds. When the sector size is unknown, libfat must be tried first.
    bool wbfs_drive = false;
    if (!g_libfat_mounted && __io_usbstorage_sector_size == 512) {
        // Room for a 4 KiB sector all the same: the size is the driver's
        // word until libfat has asked the drive. Borrowed from the heap for
        // the read rather than kept in .bss (the test build's .bss reached
        // the pinned buffers at 0x80FFC000); with no memory, libfat is
        // simply tried first, as for any drive.
        std::uint8_t* const block0 = static_cast<std::uint8_t*>(memalign(32, kBlock0Bytes));
        if (block0 != nullptr) {
            wbfs_drive = usb_read(0, 1, block0) && classify_drive_block0(block0) == DriveBlock0::Wbfs;
            free(block0);
        }
        if (wbfs_drive) logf("USB: a WBFS drive; read raw without trying libfat\n");
    }
    if (!g_libfat_mounted && !wbfs_drive) {
        logf("USB: mounting\n");
        g_usb_io = g_picked.open ? kPickedIo : __io_usbstorage;
        g_usb_io.readSectors = usb_read_sectors;
        g_libfat_mounted = fatMountSimple("usb", &g_usb_io);
        if (!g_libfat_mounted) logf("USB: libfat cannot mount it (not FAT32); reading it raw\n");
    }
    logf("USB: %u-byte sectors\n", static_cast<unsigned>(__io_usbstorage_sector_size));
    if (__io_usbstorage_sector_size != 512) {
        if (__io_usbstorage_sector_size != 2048) {
            g_usb_read_failure = UsbReadFailure::SectorSize;
        }
        const bool disc_opened = open_usb_raw_disc(error);
        if (!disc_opened) {
            unmount_usb_games();
            return false;
        }
        // A new mount, a new generation (as below).
        ++g_usb_mount_generation;
        g_raw_mounted = true;
        return true;
    }
    // A new mount is a new generation: a lookup cached while the drive was
    // unmounted (before the first mount, or during a rescan) mustn't stand
    // for it, or usb:/riftwii/covers stays "not there" (UsbCoversFolderThere).
    ++g_usb_mount_generation;
    std::vector<std::string> partition_notes;
    const bool mounted = mount_image_volumes(&usb_read, g_usb_volumes, error, usb_wanted_folders(),
                                             &partition_notes, nullptr, &g_usb_partition_failures);
    // Every volume behind the lock, or none used: with no memory for a
    // wrapper, the drive counts as not mounted (an unlocked volume's caches
    // would be open to every thread).
    const bool wrapped_all = lock_volumes(g_usb_volumes);
    if (mounted && !wrapped_all) {
        error = "no memory to share the USB drive between threads";
        unmount_usb_games();
        return false;
    }
    for (const std::string& note : partition_notes) logf("USB: %s\n", note.c_str());
    // Older USB loaders also used WBFS-format partitions. They remain
    // readable beside FAT32/NTFS rather than being a fallback for the drive.
    std::string why;
    find_wbfs_partitions(&usb_read, g_usb_wbfs, why);
    // WBFS uses its own reader; a successful WBFS mount is not a failure
    // merely because the FAT32/NTFS reader left it out.
    g_usb_partition_failures.erase(
        std::remove_if(g_usb_partition_failures.begin(), g_usb_partition_failures.end(),
                       [&](const ImagePartitionFailure& failure) {
                           for (const WbfsPartition& wbfs : g_usb_wbfs) {
                               if (failure.lba == wbfs.lba) return true;
                           }
                           return false;
                       }),
        g_usb_partition_failures.end());
    for (const ImagePartitionFailure& failure : g_usb_partition_failures) {
        logf("USB: partition %u could not be opened (%s); games on other partitions are kept.\n",
             failure.partition, failure.reason.c_str());
    }
    for (const WbfsPartition& wbfs : g_usb_wbfs) {
        const bool legacy = g_usb_volumes.empty() && &wbfs == &g_usb_wbfs.front();
        const std::string prefix = legacy ? "usb:/" : "usb" + std::to_string(wbfs.partition) + ":/";
        logf("USB: partition %u at block %llu is read as %s (WBFS, %u used slots).\n",
             wbfs.partition, static_cast<unsigned long long>(wbfs.lba), prefix.c_str(),
             static_cast<unsigned>(wbfs.layout.used.size()));
    }
    if (!mounted) {
        if (!g_usb_wbfs.empty()) {
            g_raw_mounted = true;
            error.clear();
            return true;
        }
        // A WBFS it refuses is named; otherwise the drive is simply neither.
        if (why.compare(0, 5, "WBFS ") == 0) {
            error = "USB has a WBFS partition RiftWii cannot use: " + why;
            unmount_usb_games();
            return false;
        }
        // A Wii U's own drive: named as such, and left alone. Or this
        // Wii's WFS drive (Dragon Quest X's), which looks the same until
        // this Wii's key opens it; its size is worked out from the drive.
        static std::uint8_t block0[512] ATTRIBUTE_ALIGN(32);
        const bool block_read = usb_read(0, 1, block0);
        if (block_read && classify_drive_block0(block0) == DriveBlock0::WiiU) {
            if (ProbeWfsDrive(&usb_read, 0, "the USB drive")) {
                logf("USB: the drive is this Wii's WFS drive (Dragon Quest X's); it holds no Wii game images\n");
            } else {
                logf("USB: %s\n", kWiiUDriveError);
            }
            g_usb_wiiu_drive = true;
            error = kWiiUDriveError;
            unmount_usb_games();
            return false;
        }
        error = "USB has no readable FAT32 or NTFS volume: " + error;
        if (error.find("signature missing") != std::string::npos) {
            error += " (a Wii U-formatted drive cannot be read: format it FAT32 on a computer)";
        }
        unmount_usb_games();
        return false;
    }
    for (const MountedImageVolume& mounted_volume : g_usb_volumes) {
        if (mounted_volume.preferred) {
            g_usb_preferred_lba = mounted_volume.lba;
            g_usb_preferred_known = true;
        }
    }
    g_raw_mounted = true;
    return true;
}
bool add_piece(const ImageVolume& volume, const std::string& prefix, const std::string& path, UsbImage& image, std::string& error) {
    if (path.compare(0, prefix.size(), prefix) != 0) { error = "internal image path is invalid"; return false; }
    UsbImagePiece p; p.path=path;
    if (!volume.lookup(path.substr(prefix.size() - 1), p.file, error)) return false;
    if (p.file.entry.is_directory) { error = "'" + path + "' is a directory"; return false; }
    if (!p.file.inline_bytes.empty()) { error = "'" + path + "' is too small to be a disc image"; return false; }
    // Headers are read through the same fragment list d2x will be given,
    // so what the catalog validates is exactly what the game will read.
    p.source = std::make_shared<VolumeFileSource>(volume, p.file);
    image.pieces.push_back(std::move(p)); return true;
}
bool make_image(const ImageVolume& volume, const std::string& prefix, const std::string& primary, const std::vector<std::string>& siblings, UsbImageFormat format,
                UsbImage& image, std::string& error) {
    image = UsbImage{}; image.format = format;
    const std::size_t slash = primary.find_last_of('/');
    if (slash == std::string::npos) { error = "internal image path is invalid"; return false; }
    std::vector<std::string> pieces;
    if (!collect_split_pieces(primary.substr(0, slash), primary.substr(slash + 1), siblings, format, pieces,
                              error)) {
        return false;
    }
    for (const std::string& p : pieces) {
        if (!add_piece(volume, prefix, p, image, error)) return false;
    }
    return true;
}
void set_rvz_details(ImageGame& game, const RvzHead& head, const DiscHeader& header, const RvzVerdict& verdict) {
    game.gamecube = head.disc_type == 1;
    game.id = header.game_id;
    game.title = header.title;
    game.revision = header.version;
    game.disc_number = header.disc_number;
    game.rvz_support = verdict.support;
    game.rvz_reasons = verdict.reasons;
    game.rvz_disc_bytes = head.iso_size;
    game.rvz_chunk_bytes = head.chunk_size;
    game.checked = true;
}

// An RVZ game: its headers and what check_rvz says. The stub and fragment
// list d2x needs are made at launch (prepare_rvz_launch).
bool open_rvz_game(const ImageVolume& volume, const std::string& prefix, ImageGame& game, std::string& error) {
    UsbImage image;
    if (!add_piece(volume, prefix, game.path, image, error)) return false;
    RvzHead head;
    if (!read_rvz_head(*image.pieces[0].source, head, error)) return false;
    DiscHeader header;
    if (!parse_disc_header(head.disc_header.data(), head.disc_header.size(), header, error)) return false;
    RvzVerdict verdict = check_rvz(head, image.pieces[0].file.entry.size);
    set_rvz_details(game, head, header, verdict);
    logf("  %s\n", describe_rvz(head).c_str());
    for (const std::string& r : game.rvz_reasons) logf("  %s\n", r.c_str());
    return true;
}

bool rvz_refused(const ImageGame& game, std::string& error) {
    if (game.format != UsbImageFormat::Rvz || game.rvz_support != RvzSupport::Unsupported) return false;
    error = "This RVZ cannot be played. " + (game.rvz_reasons.empty() ? std::string() : game.rvz_reasons.front());
    return true;
}

// A partition opened on the stub: its data from the RVZ.
const ByteSource* rvz_partition(std::uint64_t partition_offset) {
    if (!g_rvz) return nullptr;
    const RvzRawSource raw(*g_rvz);
    PartitionHeader header;
    std::string error;
    std::size_t index = SIZE_MAX;
    if (read_partition_header(raw, partition_offset, header, error)) index = g_rvz->partition_at(header.data_offset);
    if (index == SIZE_MAX) {
        logf("RVZ: no data for the partition at 0x%llx%s%s\n", static_cast<unsigned long long>(partition_offset),
             error.empty() ? "" : ": ", error.c_str());
        return nullptr;
    }
    g_rvz_partition.reset(new RvzPartitionSource(*g_rvz, index));
    g_rvz_partition_index = index;
    logf("RVZ: partition at 0x%llx read from the image (%llu bytes of data)\n",
         static_cast<unsigned long long>(partition_offset), static_cast<unsigned long long>(g_rvz_partition->size()));
    return g_rvz_partition.get();
}

void close_rvz_reads() {
    di::set_partition_resolver(nullptr);
    g_rvz_partition.reset();
    g_rvz_partition_index = SIZE_MAX;
    g_rvz.reset();
    g_rvz_file.reset();
    g_rvz_share.reset();
    g_rvz_volume_file = VolumeFile{};
    g_rvz_on_usb = false;
}

// Opens the RVZ at `path` ("sd:/..." or "usb:/...") on `volume` for the
// loader's partition reads.
bool open_rvz_reads(const ImageVolume* volume, const std::string& path, std::string& error) {
    close_rvz_reads();
    const bool usb = is_usb_path(path);
    VolumeFile file;
    if (volume == nullptr || !volume->lookup(image_volume_path(path), file, error)) {
        error = "cannot find " + path + (error.empty() ? "" : ": " + error);
        return false;
    }
    g_rvz_volume_file = file;
    g_rvz_on_usb = usb;
    g_rvz_file = std::make_shared<VolumeFileSource>(*volume, file);
    if (!RvzImage::open(g_rvz_file, g_rvz, error)) {
        error = path + ": " + error;
        close_rvz_reads();
        return false;
    }
    di::set_partition_resolver(&rvz_partition);
    logf("RVZ: %s, %s\n", path.c_str(), describe_rvz(g_rvz->head()).c_str());
    return true;
}

// An ISO or WBFS on a network share, read the way an RVZ is
// (RvzImage::open_disc): the disc through the image's own layout (a WBFS's
// block table), its partitions' title keys unwrapped by IOS (ES_Decrypt,
// the common key never leaves it), else with the common key from this
// Wii's OTP, else from BootMii's sd:/keys.bin. Each way is checked against
// the game's ID before it is used: Dolphin, for one, answers IOS's way but
// has no OTP. Nothing is kept beyond the title keys the runtime needs.
bool open_share_disc(const std::shared_ptr<ShareFileSource>& source, netshare::Format format, std::string& error) {
    UsbImage image;
    image.format = format == netshare::Format::Wbfs ? UsbImageFormat::Wbfs : UsbImageFormat::Iso;
    UsbImagePiece piece;
    piece.source = source;
    piece.file.entry.size = source->size();
    piece.path = source->game().path;
    image.pieces.push_back(std::move(piece));
    std::unique_ptr<UsbDiscSource> opened;
    if (!UsbDiscSource::open(image, opened, error)) return false;
    const std::shared_ptr<const UsbDiscSource> disc(std::move(opened));
    const RvzImage::DiscFileMap map = [disc](std::uint64_t disc_offset, std::uint64_t length,
                                             std::uint64_t& file_offset) {
        return disc->file_offset(disc_offset, length, file_offset);
    };
    const struct {
        WadKeySource source;
        const char* name;
    } ways[] = {{WadKeySource::Ios, "IOS"}, {WadKeySource::Otp, "this Wii's OTP key"},
                {WadKeySource::BootMiiKeys, "sd:/keys.bin"}};
    const bool holes = format == netshare::Format::Wbfs;
    // The reason shown is the most telling one: a key that unwrapped but
    // did not decrypt the game says more than a way that had no key.
    std::string why;
    bool why_is_mismatch = false;
    for (const auto& way : ways) {
        const WadKeySource key_source = way.source;
        const RvzImage::TitleKeyReader title_key = [key_source](const std::vector<std::uint8_t>& ticket,
                                                                std::uint8_t out[16]) {
            return ConsoleWadTitleKey(key_source, ticket, out);
        };
        std::string attempt;
        RvzImage::DiscKeyFailure failure = RvzImage::DiscKeyFailure::None;
        if (RvzImage::open_disc(disc, map, title_key, holes, g_rvz, attempt, &failure)) {
            logf("Network share: the game's title key came from %s\n", way.name);
            return true;
        }
        logf("Network share: the title key from %s did not work (%s)\n", way.name, attempt.c_str());
        const bool mismatch = failure == RvzImage::DiscKeyFailure::WrongKey;
        if (failure == RvzImage::DiscKeyFailure::Other) {
            // Not about the key (an incomplete copy, a read that failed):
            // another way would fail the same.
            error = attempt;
            return false;
        }
        if (why.empty() || (mismatch && !why_is_mismatch)) {
            why = attempt;
            why_is_mismatch = mismatch;
        }
    }
    error = "the game cannot be decrypted on this console: " + why;
    return false;
}

// The same for an RVZ, ISO or WBFS on a network share: the loader reads it
// over its own connection, which starts the network if it is not up.
// `must_sign`: this Play already read the game over a session that signed,
// so one that does not is refused before anything of the image is read.
bool open_share_rvz_reads(const netshare::Game& game, std::string& error, bool must_sign = false) {
    close_rvz_reads();
    auto source = std::make_shared<ShareFileSource>(game);
    const bool connected = NetStart(error, true) && source->connect(error);
    if (!connected) {
        error = game.share.label() + ": " + error;
        return false;
    }
    if (must_sign && !source->signing()) {
        error = signing_lost_error();
        logf("%s\n", error.c_str());
        return false;
    }
    g_rvz_share = source;
    g_rvz_file = source;
    const bool rvz = game.format == netshare::Format::Rvz;
    if (!(rvz ? RvzImage::open(g_rvz_file, g_rvz, error) : open_share_disc(source, game.format, error))) {
        error = game.path + ": " + error;
        close_rvz_reads();
        return false;
    }
    di::set_partition_resolver(&rvz_partition);
    if (rvz) {
        logf("RVZ: %s on %s, %s\n", game.path.c_str(), game.share.label().c_str(),
             describe_rvz(g_rvz->head()).c_str());
    } else {
        logf("RVZ: %s on %s, a Wii %s read as stored and decrypted as it is read\n", game.path.c_str(),
             game.share.label().c_str(), game.format == netshare::Format::Wbfs ? "WBFS" : "ISO");
    }
    return true;
}

// An RVZ game's reads for its launch, opened from wherever it is.
bool open_game_rvz_reads(const ImageGame& game, const ImageVolume* volume, std::string& error) {
    if (game.share) return open_share_rvz_reads(*game.share, error, g_play_signed);
    return open_rvz_reads(volume, game.path, error);
}

bool write_if_changed(const std::string& path, const std::vector<std::uint8_t>& bytes, std::string& error) {
    std::vector<std::uint8_t> old;
    if (ReadWholeFile(path, old) && old == bytes) return true;
    if (!WriteWholeFile(path, bytes.data(), bytes.size())) {
        error = "cannot write " + path;
        return false;
    }
    return true;
}

// After the IOS reload: d2x boots the stub made from the file before it,
// and the partitions are read from the file opened again. A file replaced
// meanwhile (another computer writing to the share, a card swapped) would
// pair one disc's headers with another's data: same size and same stub, or
// the launch stops.
bool same_file_as_stub(std::string& error) {
    if (g_rvz_file->size() != g_stub_file_bytes) {
        error = "the game's file changed size during the IOS reload (" + std::to_string(g_stub_file_bytes) + " bytes, now " +
                std::to_string(g_rvz_file->size()) + ")";
        return false;
    }
    RvzStub stub;
    if (!build_rvz_stub(*g_rvz, stub, error)) {
        error = "cannot read the game's headers again after the IOS reload: " + error;
        return false;
    }
    if (sha1(stub.bytes.data(), stub.bytes.size()) != g_stub_digest) {
        error = "the game's file changed during the IOS reload (its disc headers are not the ones d2x was given)";
        return false;
    }
    return true;
}

// Before the IOS reload: the stub d2x boots from (the disc's headers,
// sd:/riftwii/rvz/<ID>.stub) and the fragment list that places it.
bool prepare_rvz_launch(const ImageGame& game, D2xFragmentList& fragments, std::string& error) {
    UsbLocked locked;
    if (rvz_refused(game, error)) return false;
    // The stub goes on the SD card whichever drive holds the RVZ: d2x
    // boots the headers from there, and the loader writes nothing to USB.
    if (!g_sd_volume && !mount_image_volume(&sd_read, g_sd_volume, error)) {
        error = "RVZ games need the SD card for their headers: " + error;
        return false;
    }
    const bool usb = game.device == ImageDevice::Usb;
    const ImageVolume* volume = usb ? find_image_volume(g_usb_volumes, game.path) : g_sd_volume.get();
    if (!open_game_rvz_reads(game, volume, error)) return false;
    RvzStub stub;
    const bool built = build_rvz_stub(*g_rvz, stub, error);
    g_stub_file_bytes = g_rvz_file->size();
    if (built) g_stub_digest = sha1(stub.bytes.data(), stub.bytes.size());
    close_rvz_reads();
    if (!built) {
        error = "cannot make the RVZ's stub: " + error;
        return false;
    }
    mkdir("sd:/riftwii", 0777);
    mkdir(kRvzStubDir, 0777);
    const std::string path = std::string(kRvzStubDir) + "/" + game.id + ".stub";
    if (!write_if_changed(path, stub.bytes, error)) return false;
    // The raw volume remembers folders and FAT blocks from before libfat
    // wrote the stub.
    if (!mount_image_volume(&sd_read, g_sd_volume, error)) {
        error = "SD volume after writing the RVZ stub: " + error;
        return false;
    }
    UsbImage file;
    if (!add_piece(*g_sd_volume, "sd:/", path, file, error)) return false;
    std::vector<DiscRange> ranges;
    for (const RvzStubRange& r : stub.ranges) ranges.push_back(DiscRange{r.disc_offset, r.stub_offset, r.length});
    if (!build_sparse_fragments(file, ranges, game.rvz_disc_bytes, fragments, error)) {
        error = "RVZ stub fragments: " + error;
        return false;
    }
    logf("RVZ: stub %s, %u bytes in %u range(s), %u fragment(s)\n", path.c_str(),
         static_cast<unsigned>(stub.bytes.size()), static_cast<unsigned>(stub.ranges.size()),
         static_cast<unsigned>(fragments.entries.size()));
    return true;
}

// Reads an image's disc header and builds its d2x fragment list, the
// same way for a file and for a slot of a WBFS drive.
bool open_disc(const UsbImage& image, ImageGame& game, std::string& error) {
    std::unique_ptr<UsbDiscSource> disc;
    if (!UsbDiscSource::open(image, disc, error)) return false;
    DiscHeader header;
    if (!read_disc_header(*disc, header, error)) return false;
    game.id = header.game_id;
    game.title = header.title;
    game.revision = header.version;
    game.disc_number = header.disc_number;
    if (!header.wii_magic) {
        // The GameCube scan owns these entries, including loose files.
        // It also pairs second discs before putting games in the list.
        if (header.gamecube_magic) {
            game.gamecube = true;
            game.checked = true;
            return true;
        }
        error = "not a Wii image";
        return false;
    }
    if (!build_usb_fragments(image, game.fragments, error)) return false;
    // The IOS the game asks for, for USB Loader GX's cIOS choice.
    {
        std::vector<PartitionEntry> table;
        PartitionEntry partition;
        PartitionHeader partition_header;
        Tmd tmd;
        std::string why;
        if (read_partition_table(*disc, table, why) && find_game_partition(table, partition) &&
            read_partition_header(*disc, partition.offset, partition_header, why) &&
            read_tmd(*disc, partition_header, tmd, why)) {
            game.required_ios = tmd.required_ios();
            game.title_id = tmd.title_id;
            game.tmd.assign(partition_header.tmd_size, 0);
            if (!disc->read(partition_header.tmd_offset, game.tmd.data(), game.tmd.size())) game.tmd.clear();
        }
    }
    game.checked = true;
    return true;
}
// Opens `game.path`: its pieces, the disc header and the d2x fragment list.
bool open_game(const ImageVolume& volume, const std::string& prefix, const std::vector<std::string>& siblings,
               ImageGame& game, unsigned& pieces, std::string& error) {
    if (game.format == UsbImageFormat::Rvz) {
        pieces = 1;
        return open_rvz_game(volume, prefix, game, error);
    }
    UsbImage image;
    const bool wbfs = game.format == UsbImageFormat::Wbfs;
    const u64 started = gettime();
    const bool found_pieces = make_image(volume, prefix, game.path, siblings, game.format, image, error);
    const u64 found_at = gettime();
    if (wbfs) {
        logf("%s: Looking up the WBFS files on the drive %s after %u ms.\n", device_name(game.device),
             found_pieces ? "finished" : "failed", static_cast<unsigned>(ticks_to_millisecs(found_at - started)));
    }
    if (!found_pieces) return false;
    pieces = static_cast<unsigned>(image.pieces.size());
    const u64 check_started = gettime();
    const bool opened = open_disc(image, game, error);
    if (wbfs) {
        logf("%s: Checking the WBFS disc and building its map %s after %u ms.\n", device_name(game.device),
             opened ? "finished" : "failed", static_cast<unsigned>(ticks_to_millisecs(gettime() - check_started)));
    }
    return opened;
}
// What opening an image without an ID in its name found, kept on the card
// for the next start (riftwii/imagecache.hpp). Read at the first scan of a
// run and written after a scan that changed it, or after picking a game whose
// entry was stale; a menu action and a scan never run at the same time.
constexpr const char* kImageCachePath = "sd:/riftwii/imagecache.txt";
std::vector<CachedImage> g_image_cache;
std::set<std::string> g_image_cache_seen;  // entries claimed by their own scan
// The volumes this scan walked ("sd:/", "usb1:/"): only their entries can be
// forgotten, so a drive that is not plugged in, or a WBFS drive in its
// place, keeps the list of the one that will come back.
std::vector<std::string> g_image_cache_roots;
bool g_image_cache_read = false;
bool g_image_cache_changed = false;
unsigned g_image_cache_hits = 0;  // this scan's images listed from the cache

// Read once per run, at the first image that needs it or at the end of the
// first scan, so a scan with no image left to look up still forgets the gone
// ones.
void read_image_cache() {
    if (g_image_cache_read) return;
    g_image_cache_read = true;
    std::string text;
    if (ReadTextFile(kImageCachePath, text, kImageCacheMaxBytes) && !parse_image_cache(text, g_image_cache))
        logf("Scan: %s is not whole, so every image without an ID in its name is opened again\n", kImageCachePath);
}

// The image that had this path before (another size or time, or a Wii image
// now replaced by a GameCube one) is gone. `gamecube_too`: false leaves a
// GameCube entry, which only the GameCube scan replaces.
void forget_image(const std::string& path, bool gamecube_too) {
    const std::size_t before = g_image_cache.size();
    g_image_cache.erase(std::remove_if(g_image_cache.begin(), g_image_cache.end(),
                                       [&](const CachedImage& entry) {
                                           return entry.path == path && (gamecube_too || !entry.gamecube);
                                       }),
                        g_image_cache.end());
    if (g_image_cache.size() != before) g_image_cache_changed = true;
}

const CachedImage* cached_image(const std::string& path, std::uint64_t size, std::uint64_t modified) {
    read_image_cache();
    const std::size_t before = g_image_cache.size();
    const CachedImage* match = scan_cached_image(g_image_cache, path, size, modified);
    if (g_image_cache.size() != before) g_image_cache_changed = true;
    return match;
}

// The image's entry, written over the path's old one. Entries are told apart
// by path, size and time; one already there as it would be written is kept,
// so a scan that opens an image at every start (a GameCube RVZ) does not
// rewrite the file each time.
void store_image(const ImageGame& game, std::uint64_t size, std::uint64_t modified) {
    CachedImage entry;
    entry.size = size;
    entry.modified = modified;
    entry.id = game.id;
    entry.revision = game.revision;
    entry.disc_number = game.disc_number;
    entry.gamecube = game.gamecube;
    entry.title = game.title;
    entry.path = game.path;
    if (store_cached_image(g_image_cache, std::move(entry))) g_image_cache_changed = true;
}

// What the Wii scan, or picking a Wii game, found by opening an image. A
// GameCube image is the GameCube scan's to remember, from the header that
// scan lists: here only a Wii entry the path had is dropped.
void remember_image(const ImageGame& game, std::uint64_t size, std::uint64_t modified) {
    if (game.gamecube) {
        forget_image(game.path, false);
        return;
    }
    store_image(game, size, modified);
}

// At the start of a drive's scan: a scan cut short before its end (a
// deferred USB listing) leaves its counts behind, which belong to no one.
void begin_image_cache_scan() {
    g_image_cache_seen.clear();
    g_image_cache_roots.clear();
    g_image_cache_hits = 0;
}

void walked_image_volume(const std::string& root) {
    try_push_back(g_image_cache_roots, root);
}

bool on_walked_volume(const std::string& path) {
    for (const std::string& root : g_image_cache_roots)
        if (path.compare(0, root.size(), root) == 0) return true;
    return false;
}

// After a drive's scan: forgets the images on the volumes it walked that it
// did not see (deleted or moved), then writes the cache if it changed.
void finish_image_cache(ImageDevice device) {
    read_image_cache();
    if (g_image_cache_hits > 0)
        logf("%s: %u image(s) without an ID in their name listed from %s, without opening them\n",
             device_name(device), g_image_cache_hits, kImageCachePath);
    const std::size_t before = g_image_cache.size();
    g_image_cache.erase(std::remove_if(g_image_cache.begin(), g_image_cache.end(),
                                       [&](const CachedImage& entry) {
                                           return on_walked_volume(entry.path) &&
                                                  g_image_cache_seen.count(entry.path) == 0;
                                       }),
                        g_image_cache.end());
    if (g_image_cache.size() != before) g_image_cache_changed = true;
    begin_image_cache_scan();
    flush_image_cache();
}

bool add_game(const ImageVolume& volume, const std::string& prefix, ImageDevice device, const std::string& path,
              std::uint64_t size, std::uint64_t modified, const std::vector<std::string>& siblings, UsbImageFormat fmt, ImageCatalog& catalog,
              std::string& failure) {
    ImageGame game; game.device=device; game.path=path; game.format=fmt;
    // Named "Title [ID]/ID.wbfs" by a backup manager: listed as it is and
    // opened when picked (check_image_game), so hundreds of games list in
    // seconds.
    game.id = id_from_image_path(path);
    if (!game.id.empty()) { catalog.games.push_back(std::move(game)); return true; }
    // Opened at an earlier start and unchanged since: listed the same way,
    // with what its header said then. Picking it opens it again.
    if (const CachedImage* cached = cached_image(path, size, modified)) {
        // Only the GameCube scan can keep this entry alive. In particular,
        // a failed RVZ check must let the next Wii scan retry the file.
        if (cached->gamecube) return true;
        g_image_cache_seen.insert(path);
        ++g_image_cache_hits;
        game.cached_wii = true;
        game.id = cached->id;
        game.title = cached->title;
        game.revision = cached->revision;
        game.disc_number = cached->disc_number;
        catalog.games.push_back(std::move(game));
        return true;
    }
    // Logged before the work, so a scan that never ends names its image.
    logf("%s scan: %s\n", device_name(device), path.c_str());
    std::string error; unsigned pieces = 0;
    if (!open_game(volume, prefix, siblings, game, pieces, error)) {
        logf("  skipped: %s\n", error.c_str());
        failure = error;
        return false;
    }
    remember_image(game, size, modified);
    if (game.gamecube) return true;
    g_image_cache_seen.insert(path);
    logf("  %s \"%s\", %u piece(s)\n", game.id.c_str(), game.title.c_str(), pieces);
    catalog.games.push_back(std::move(game)); return true;
}

}  // namespace

// Writes the cache when it changed. A failed write leaves it changed, so the
// next scan tries again.
void flush_image_cache() {
    if (!g_image_cache_changed) return;
    const std::string text = serialize_image_cache(g_image_cache);
    if (text.empty()) {
        logf("Scan: no memory to write %s, so the next start opens those images again\n", kImageCachePath);
        return;
    }
    mkdir("sd:/riftwii", 0777);
    if (!WriteWholeFile(kImageCachePath, text.data(), text.size()))
        logf("Scan: %s could not be written, so the next start opens those images again\n", kImageCachePath);
    else
        g_image_cache_changed = false;
}

void forget_cached_gamecube(const std::string& path) {
    read_image_cache();
    forget_image(path, true);
    flush_image_cache();
}

bool cached_gamecube_image(const std::string& path, std::uint64_t size, std::uint64_t modified, ImageGame& game) {
    const CachedImage* cached = cached_image(path, size, modified);
    if (!cached || !cached->gamecube) return false;
    g_image_cache_seen.insert(path);
    game = ImageGame{};
    game.device = is_usb_path(path) ? ImageDevice::Usb : ImageDevice::Sd;
    game.path = path;
    game.format = UsbImageFormat::Iso;
    game.id = cached->id;
    game.title = cached->title;
    game.revision = cached->revision;
    game.disc_number = cached->disc_number;
    // Listed as the GameCube scan lists an image it opened. Its header was
    // not read at this scan: picking it reads it again (check_image_game),
    // since a file swapped for another of the same size and time would
    // otherwise pick the old game's choices and memory card.
    game.checked = true;
    game.gamecube = true;
    game.cached_gamecube = true;
    return true;
}

void remember_gamecube_image(const ImageGame& game, std::uint64_t size, std::uint64_t modified) {
    read_image_cache();
    g_image_cache_seen.insert(game.path);
    store_image(game, size, modified);
}

namespace {
// A game folder ("Title [ID]") holding no .wbfs, .iso or .rvz the scan
// can use: logged with the first few names it does hold (a split image's
// .wbf1 alone, a short 8.3 name, a file one folder too deep).
void log_folder_without_image(ImageDevice device, const std::string& path, const std::vector<VolumeEntry>& entries) {
    constexpr std::size_t kNamesShown = 4;
    std::string names;
    std::size_t shown = 0;
    for (const VolumeEntry& entry : entries) {
        if (is_mac_metadata(entry.name)) continue;
        if (shown == kNamesShown) {
            names += ", ...";
            break;
        }
        if (shown > 0) names += ", ";
        names += entry.is_directory ? entry.name + "/" : entry.name;
        ++shown;
    }
    if (names.empty()) names = "nothing";
    logf("%s scan: %s has no .wbfs, .iso or .rvz (it holds %s)\n", device_name(device), path.c_str(), names.c_str());
}

// Lists a catalog directory with the volume's own bounded walker,
// never libfat's readdir: a cross-linked directory chain (e.g. from an
// interrupted multi-GB copy) loops readdir forever on successful reads,
// which looks exactly like a hang and releases the moment the card is
// pulled. Missing game folders are normal; other read errors are reported.
void scan_dir(const ImageVolume& volume, const std::string& prefix, ImageDevice device, const std::string& dir,
              bool nested, UsbImageFormat fmt, ImageCatalog& c, std::string& failure, bool (*stop)() = nullptr) {
    if (stop && stop()) return;
    // dir like "usb:/wbfs": the part after the device prefix addresses the volume.
    const std::string sub = dir.substr(prefix.size() - 1);
    std::vector<VolumeEntry> entries;
    std::string error;
    if (!volume.list(sub, entries, error)) {
        // A missing games folder is normal (disc-only users); anything else
        // is recorded. The marker is this codebase's own tested error text.
        if (!error.empty() && error.find("no such ") == std::string::npos) {
            logf("%s scan: cannot list %s: %s\n", device_name(device), dir.c_str(), error.c_str());
            failure = error;
        }
        return;
    }
    std::sort(entries.begin(), entries.end(),
              [](const VolumeEntry& a, const VolumeEntry& b) { return a.name < b.name; });
    std::vector<std::string> siblings;
    siblings.reserve(entries.size());
    for (const VolumeEntry& e : entries) siblings.push_back(e.name);
    for (const VolumeEntry& e : entries) {
        if (stop && stop()) return;
        if (c.games.size() >= kMaxGames) return;
        std::string path;
        if (!join_game_path(dir, e.name, path)) continue;
        if (e.is_directory && nested) {
            std::vector<VolumeEntry> subentries;
            if (!volume.list(sub + "/" + e.name, subentries, error)) {
                if (!error.empty() && error.find("no such ") == std::string::npos) {
                    logf("%s scan: cannot list %s: %s\n", device_name(device), path.c_str(), error.c_str());
                    failure = error;
                }
                continue;
            }
            std::sort(subentries.begin(), subentries.end(),
                      [](const VolumeEntry& a, const VolumeEntry& b) { return a.name < b.name; });
            std::vector<std::string> subnames;
            subnames.reserve(subentries.size());
            for (const VolumeEntry& x : subentries) subnames.push_back(x.name);
            const UsbImageFormat inner = fmt == UsbImageFormat::Rvz ? fmt : UsbImageFormat::Wbfs;
            bool found_image = false;
            for (const VolumeEntry& x : subentries) {
                if (stop && stop()) return;
                if (c.games.size() >= kMaxGames) return;
                std::string p;
                UsbImageFormat f;
                if (!catalog_image_format(x.name, inner, f)) {
                    if (is_ciso_image_name(x.name) && join_game_path(path, x.name, p)) c.ciso.note(p);
                    continue;
                }
                found_image = true;
                if (join_game_path(path, x.name, p)) add_game(volume, prefix, device, p, x.size, x.modified, subnames, f, c, failure);
            }
            // Not for a game_folders folder of the user's own, which may hold anything.
            if (!found_image && fmt != UsbImageFormat::Rvz) log_folder_without_image(device, path, subentries);
        } else if (!e.is_directory) {
            UsbImageFormat f;
            if (catalog_image_format(e.name, fmt, f)) add_game(volume, prefix, device, path, e.size, e.modified, siblings, f, c, failure);
            else if (is_ciso_image_name(e.name)) c.ciso.note(path);
        }
    }
}

// A USB drive formatted as WBFS: one game per used slot, listed from the
// slot's copy of the disc header and opened when picked, like a named
// image file. Slots that are not Wii discs (a loader's own settings entry)
// are logged and left out.
void scan_wbfs(const WbfsPartition& partition, const std::string& prefix,
               ImageCatalog& c, std::string& failure, bool (*stop)()) {
    std::vector<WbfsDisc> discs;
    std::vector<std::string> skipped;
    std::string error;
    if (!list_wbfs_discs(&usb_read, partition, discs, skipped, error, stop)) {
        if (stop && stop()) return;
        logf("USB scan: %s\n", error.c_str());
        failure = error;
        return;
    }
    for (const std::string& s : skipped) logf("USB scan: WBFS %s: skipped\n", s.c_str());
    for (const WbfsDisc& disc : discs) {
        if (c.games.size() >= kMaxGames) return;
        ImageGame game;
        game.device = ImageDevice::Usb;
        game.path = prefix + "wbfs slot " + std::to_string(disc.slot);
        game.id = disc.id;
        game.title = disc.title;
        game.format = UsbImageFormat::Wbfs;
        game.wbfs_slot = static_cast<int>(disc.slot);
        game.wbfs_partition_lba = partition.lba;
        c.games.push_back(std::move(game));
    }
}

// The folders settings.txt adds (game_folders), each with its own
// subfolders one level down, any image kind.
void scan_own_folders(const ImageVolume& volume, const std::string& device, ImageDevice kind, ImageCatalog& c,
                      std::string& failure, bool (*stop)() = nullptr) {
    // The paths listed so far (path_fold_case): a folder inside wbfs or
    // another listed one finds some games a second time, and the same file
    // (case ignored) is listed once.
    std::set<std::string> listed;
    for (const ImageGame& game : c.games) listed.insert(path_fold_case(game.path));
    for (const std::string& folder : game_folders_on(Settings(), device)) {
        if (stop && stop()) return;
        const std::size_t before = c.games.size();
        scan_dir(volume, device + ":/", kind, device + ":" + folder, true, UsbImageFormat::Rvz, c, failure, stop);
        for (std::size_t i = before; i < c.games.size();) {
            if (listed.insert(path_fold_case(c.games[i].path)).second) ++i;
            else c.games.erase(c.games.begin() + static_cast<std::ptrdiff_t>(i));
        }
        logf("%s scan: %s:%s (game_folders): %u game(s)\n", device_name(kind), device.c_str(), folder.c_str(),
             static_cast<unsigned>(c.games.size() - before));
    }
}

// Where a GameTDB titles.txt ("ID = Title" per line) may already sit on the
// card: RiftWii's own folder first, then where other loaders keep theirs.
const char* const kTitleFiles[] = {
    "sd:/riftwii/titles.txt", "sd:/titles.txt", "sd:/wiitdb.txt",
    "sd:/config/titles.txt", "sd:/apps/usbloader_gx/titles.txt", "sd:/usb-loader/titles.txt",
};

std::vector<std::string> TitleListPaths(const std::string& lang) {
    std::vector<std::string> paths = {TitlesPath(lang)};
    const std::string english = TitlesPath("en");
    if (paths.front() != english) paths.push_back(english);
    for (const char* path : kTitleFiles) paths.push_back(path);
    return paths;
}

bool less_folded(const std::string& a, const std::string& b) {
    const std::size_t n = std::min(a.size(), b.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int x = std::tolower(static_cast<unsigned char>(a[i]));
        const int y = std::tolower(static_cast<unsigned char>(b[i]));
        if (x != y) return x < y;
    }
    return a.size() < b.size();
}

// The game names for this session: GameTDB's list in the menu's
// language, downloaded to the card when the Wii is online (at most weekly),
// else a titles.txt another loader left on the card.
TitleTable g_titles;
bool g_titles_loaded = false;
std::string g_titles_from;

// The download, on the network's thread: with no Internet the network
// takes 20 s or more to give up, and the first scan waited for it at
// every start (a tester: "takes stupidly long to realize the Wii isn't
// connected"). The scan waits this long, then names the games after their
// folders; a list that arrives later is used from the next scan on.
constexpr unsigned kTitlesWaitMs = 4000;
std::string g_titles_lang;
void FetchTitles() {
    std::string error;
    if (!UpdateTitles(g_titles_lang, false, error)) logf("Titles: not downloaded: %s\n", error.c_str());
}

const TitleTable* titles() {
    if (g_titles_loaded) return g_titles_from.empty() ? nullptr : &g_titles;
    g_titles_loaded = true;
    const std::string lang = MenuLanguage();
    if (Settings().online) {
        g_titles_lang = lang;
        if (NetRunInBackground(FetchTitles)) {
            const u64 start = gettime();
            while (NetBackgroundBusy() && diff_msec(start, gettime()) < kTitlesWaitMs) usleep(50000);
            if (NetBackgroundBusy())
                logf("Titles: still downloading after %u s; folder names for now (the list is used once it is here)\n",
                     kTitlesWaitMs / 1000);
        } else {
            logf("Titles: not downloaded now: the network is busy\n");
        }
    }
    const auto paths = TitleListPaths(lang);
    for (const std::string& path : paths) {
        std::string text;
        if (!ReadWholeFile(path, text)) continue;
        g_titles.add_text(text);
        if (g_titles.size() == 0) continue;
        g_titles_from = path;
        logf("Titles: %u game names from %s\n", static_cast<unsigned>(g_titles.size()), path.c_str());
        return &g_titles;
    }
    logf("Titles: no title list on SD; using folder and disc names\n");
    return nullptr;
}

// Gives every game its display name and sorts the list by it, so the list
// reads "Super Mario Galaxy 2", not "SUPER MARIO GALAXY MORE".
void apply_titles(ImageCatalog& c) {
    const TitleTable* table = titles();
    for (ImageGame& g : c.games) g.display = display_title(table, g.id, g.path, g.title);
    std::stable_sort(c.games.begin(), c.games.end(), [](const ImageGame& a, const ImageGame& b) {
        if (less_folded(a.display, b.display)) return true;
        if (less_folded(b.display, a.display)) return false;
        return a.id == b.id ? a.path < b.path : a.id < b.id;
    });
}

bool restore_sd_and_log(const char* log_path, std::string& error) {
    if (g_sd_back) return true;  // remounted right after the reload; the log is open
    if (!fatMountSimple("sd", sd_interface())) {
        error += "; additionally could not remount SD after IOS reload";
        return false;
    }
    if (log_path) LogOpen(log_path, true);
    return true;
}

bool post_reload_failure(const char* log_path, std::string& error) {
    restore_sd_and_log(log_path, error);
    // The next slot's reload would land in this cIOS otherwise.
    if (di::ios_reload_block_active()) {
        std::string why;
        if (di::set_ios_reload_block(false, 0, why)) logf("d2x: IOS reload block cleared\n");
        else logf("d2x: IOS reload block could not be cleared (%s)\n", why.c_str());
    }
    return false;
}

// A slot can hold a ticket while the title behind it is missing, stubbed or
// half-installed. ES_LaunchTitleBackground still succeeds for those, and IOS
// then never comes back up -- by which point IPC, SD and USB have already
// been torn down and nothing can report the failure. Reading the installed
// TMD view costs one IPC call on the *current* IOS and tells us the title
// really is there, so a bad slot is skipped instead of stranding the
// console. Only positive evidence of a bad slot rejects it. The view's room
// is borrowed from the heap for the call, not kept in .bss (the test
// build's .bss reached the pinned buffers at 0x80FFC000).
constexpr std::size_t kTmdViewCount = (4096 + sizeof(tmd_view)) / sizeof(tmd_view);
constexpr std::size_t kTmdViewBytes = kTmdViewCount * sizeof(tmd_view);
// Whole 32-byte cache lines: the reply's cache invalidate covers the
// buffer's last line, which must not hold the heap's next block.
constexpr std::size_t kTmdViewRoom = (kTmdViewBytes + 31) & ~static_cast<std::size_t>(31);

// What the installed TMD view says about the title; empty when it's fine.
std::string tmd_view_problem(u64 title, u32 size) {
    tmd_view* const view = static_cast<tmd_view*>(memalign(32, kTmdViewRoom));
    // Unchecked, the slot could hold a stub that never brings IOS back, and
    // nothing after the reload could recover from that: refused, as for an
    // unreadable view (the launch stops and says so).
    if (view == nullptr) return "not enough memory to check the title";
    std::memset(view, 0, kTmdViewRoom);
    std::string problem;
    const s32 got = ES_GetTMDView(title, view, size);
    if (got < 0) {
        problem = "title metadata unreadable (ES " + std::to_string(got) + ")";
    } else if (view[0].num_contents == 0) {
        problem = "title has no contents";
    } else if (cios_revision_is_stub(view[0].title_version)) {
        problem = "holds a stub, not a cIOS";
    }
    free(view);
    return problem;
}

bool slot_title_is_launchable(int slot, std::string& why) {
    const u64 title = 0x100000000ull | static_cast<u64>(slot);
    u32 views = 0;
    if (ES_GetNumTicketViews(title, &views) < 0 || views < 1) {
        why = "no ticket";
        return false;
    }
    u32 size = 0;
    const s32 sized = ES_GetTMDViewSize(title, &size);
    if (sized < 0) {
        why = "installed ticket but no title (ES " + std::to_string(sized) + ")";
        return false;
    }
    if (size < sizeof(tmd_view) || size > kTmdViewBytes) {
        // An implausible size is not evidence the title is broken; let the
        // existing post-reload checks judge it.
        return true;
    }
    const std::string problem = tmd_view_problem(title, size);
    if (!problem.empty()) {
        why = problem;
        return false;
    }
    return true;
}
}

std::string GameCubeRescanMessage() {
    return tr("This GameCube file changed or cannot be read. Use Settings > Drives > Look for games again.");
}

// A GameCube ISO listed from the image cache, picked: its header read now,
// before its ID chooses the game's choices, memory card and fixes. A header
// that no longer matches the entry corrects the listing and drops the entry,
// so the next start opens the file again.
bool refresh_cached_gamecube(ImageGame& game) {
    ImageGame header;
    if (!ReadGcImageHeader(game.path, header)) {
        logf("%s: %s was listed from %s but is no longer a readable GameCube image\n", device_name(game.device),
             game.path.c_str(), kImageCachePath);
        forget_image(game.path, true);
        return false;
    }
    const bool same = header.id == game.id && header.title == game.title && header.revision == game.revision &&
                      header.disc_number == game.disc_number;
    if (!same) {
        logf("%s: %s was listed from %s as %s, its header now says %s \"%s\"\n", device_name(game.device),
             game.path.c_str(), kImageCachePath, game.id.c_str(), header.id.c_str(), header.title.c_str());
        game.id = header.id;
        game.title = header.title;
        game.revision = header.revision;
        game.disc_number = header.disc_number;
        forget_image(game.path, true);
    }
    game.cached_gamecube = false;
    return true;
}

static bool check_listed_game(ImageGame& game, std::string& error) {
    // Before the lock: reading a USB image takes it itself.
    if (game.cached_gamecube) {
        const bool readable = refresh_cached_gamecube(game);
        flush_image_cache();
        if (!readable) {
            error = GameCubeRescanMessage();
            return false;
        }
        game.display = display_title(titles(), game.id, game.path, game.title);
    }
    UsbLocked locked;
    if (game.checked) return !rvz_refused(game, error);
    if (game.wbfs_slot >= 0) {
        const auto partition = std::find_if(g_usb_wbfs.begin(), g_usb_wbfs.end(), [&](const WbfsPartition& wbfs) {
            return wbfs.lba == game.wbfs_partition_lba;
        });
        if (game.device != ImageDevice::Usb || partition == g_usb_wbfs.end()) {
            error = "the game's WBFS partition is not mounted any more";
            return false;
        }
        logf("USB: opening WBFS slot %d\n", game.wbfs_slot);
        const std::string named = game.id;
        ImageGame opened = game;
        if (!open_disc(wbfs_slot_image(&usb_read, *partition, static_cast<std::uint32_t>(game.wbfs_slot)), opened, error)) {
            logf("  cannot use it: %s\n", error.c_str());
            return false;
        }
        if (opened.id != named) logf("  the WBFS table says %s, the disc is %s\n", named.c_str(), opened.id.c_str());
        if (opened.display.empty() || opened.display == named) {
            opened.display = display_title(nullptr, opened.id, opened.path, opened.title);
        }
        logf("  %s \"%s\", %u fragment(s)\n", opened.id.c_str(), opened.title.c_str(),
             static_cast<unsigned>(opened.fragments.entries.size()));
        game = std::move(opened);
        error.clear();
        return true;
    }
    const ImageVolume* volume = game.device == ImageDevice::Usb ? find_image_volume(g_usb_volumes, game.path) : g_sd_volume.get();
    const std::string prefix = game.device == ImageDevice::Usb ? usb_path_device(game.path) + "/" : "sd:/";
    const std::size_t slash = game.path.find_last_of('/');
    if (!volume || game.path.compare(0, prefix.size(), prefix) != 0 || slash == std::string::npos ||
        slash < prefix.size() - 1) {
        error = std::string(device_name(game.device)) + " drive is not mounted any more";
        return false;
    }
    logf("%s: opening %s\n", device_name(game.device), game.path.c_str());
    // The folder's names, for the pieces of a split image (.wbf1, ...).
    std::vector<VolumeEntry> entries;
    std::vector<std::string> siblings;
    if (!volume->list(game.path.substr(prefix.size() - 1, slash - (prefix.size() - 1)), entries, error)) {
        error = "cannot list the game's folder: " + error;
        logf("  %s\n", error.c_str());
        return false;
    }
    for (const VolumeEntry& e : entries) siblings.push_back(e.name);
    const std::string named = game.id;
    ImageGame opened = game;
    unsigned pieces = 0;
    if (!open_game(*volume, prefix, siblings, opened, pieces, error)) {
        logf("  cannot use it: %s\n", error.c_str());
        return false;
    }
    if (opened.id != named) logf("  its name says %s, the disc is %s\n", named.c_str(), opened.id.c_str());
    // An image without an ID in its name: what the header says now replaces
    // what the saved list held (a file swapped under the same name heals).
    if (id_from_image_path(opened.path).empty()) {
        const std::string base = opened.path.substr(slash + 1);
        for (const VolumeEntry& e : entries) {
            if (e.name != base) continue;
            // An unchanged entry stays as it is, and nothing is written then:
            // picking a game whose entry is right costs no write to the card.
            read_image_cache();
            remember_image(opened, e.size, e.modified);
            flush_image_cache();
            break;
        }
    }
    if (id_from_image_path(opened.path).empty() && opened.id != named) {
        // The list showed the saved entry's name: this is another game now,
        // named by the same rules as at a scan.
        opened.display = display_title(titles(), opened.id, opened.path, opened.title);
    } else if (opened.display.empty() || opened.display == named) {
        opened.display = display_title(nullptr, opened.id, opened.path, opened.title);
    }
    logf("  %s \"%s\", %u piece(s)\n", opened.id.c_str(), opened.title.c_str(), pieces);
    game = std::move(opened);
    error.clear();
    return !rvz_refused(game, error);
}

// A game of the saved list, picked: nothing has looked at its file since
// an earlier start, so it is opened as a scan would have opened it.
static bool check_saved_game(ImageGame& game, std::string& error) {
    logf("%s: %s is from the saved list; checking %s\n", device_name(game.device), game.id.c_str(), game.path.c_str());
    ImageGame opened = game;
    opened.from_saved_list = false;
    bool found = false;
    if (!game.gc_patch_source.empty()) {
        // Made on the card from the original, which the box that asks
        // about it looks for (AskGcBuild): the patch only has to be there.
        struct stat info {};
        found = stat(game.path.c_str(), &info) == 0;
        opened.checked = true;
    } else if (game.gamecube) {
        found = ReadGcImageHeader(game.path, opened);
        opened.checked = true;
        if (found && opened.id != game.id) opened.display = display_title(titles(), opened.id, opened.path, opened.title);
    } else {
        found = check_listed_game(opened, error);
        // Read, and refused for a reason of its own (an RVZ).
        if (!found && opened.checked) {
            game = std::move(opened);
            return false;
        }
    }
    if (found) {
        game = std::move(opened);
        error.clear();
        return true;
    }
    logf("%s: %s cannot be opened%s%s\n", device_name(game.device), game.path.c_str(), error.empty() ? "" : ": ", error.c_str());
    error = game.device == ImageDevice::Usb && !g_raw_mounted
        ? tr("The USB drive isn't connected or can't be read. Check it, then open the game again.")
        : tr("This game was moved or deleted, or can't be read. Use Settings > Drives > Look for games again.");
    return false;
}

bool check_image_game(ImageGame& game, std::string& error) {
    return game.from_saved_list ? check_saved_game(game, error) : check_listed_game(game, error);
}

bool prepare_channel_partition_layout(ImageGame& game, std::string& error, bool* no_fat32) {
    UsbLocked locked;
    if (no_fat32) *no_fat32 = false;
    if (!game.checked || game.format == UsbImageFormat::Rvz) {
        error = "a channel's disc needs a checked ISO or WBFS image";
        return false;
    }
    // USB DVDs use 2048-byte drive sectors for both reads and fragment
    // offsets. This header overlay supports only 512-byte sectors.
    if (game.device == ImageDevice::Usb && __io_usbstorage_sector_size != 512) {
        error = "the channel's replacement disc header needs 512-byte USB sectors";
        return false;
    }
    constexpr std::uint32_t logical = 0x40000 / 512;
    const auto entry = std::find_if(game.fragments.entries.begin(), game.fragments.entries.end(),
        [](const D2xFragment& fragment) {
            return logical >= fragment.offset && std::uint64_t(logical) <
                   std::uint64_t(fragment.offset) + fragment.count;
        });
    if (entry == game.fragments.entries.end()) {
        error = "the image does not contain its partition table sector";
        return false;
    }
    const std::uint64_t physical = std::uint64_t(entry->sector) + logical - entry->offset;
    const BlockReader reader = game.device == ImageDevice::Usb ? BlockReader(&usb_read) : BlockReader(&sd_read);
    std::array<std::uint8_t, 512> sector ATTRIBUTE_ALIGN(32);
    bool changed = false;
    if (!reader(physical, 1, sector.data())) {
        error = "the image's partition table could not be read";
        return false;
    }
    if (!second_game_partition(sector, std::uint64_t(game.fragments.size) * 512, changed, error)) return false;
    if (!changed) return true;

    // d2x's fragment list uses one device for all its sectors. Keep the
    // replacement header on that same drive, including for USB images.
    // A temporary, exclusive FAT mount also works when the game itself
    // is on another (NTFS or WBFS) partition of this drive.
    const bool usb = game.device == ImageDevice::Usb;
    std::uint64_t cache_lba = 0;
    bool legacy = false;
    std::string root = "sd:/";
    if (usb) {
        const auto volume = std::find_if(g_usb_volumes.begin(), g_usb_volumes.end(),
            [](const MountedImageVolume& mounted) { return std::strcmp(mounted.volume->kind(), "FAT32") == 0; });
        if (volume == g_usb_volumes.end()) {
            if (no_fat32) *no_fat32 = true;
            error = "the channel's virtual disc needs a FAT32 partition on the image's drive for its header";
            return false;
        }
        if (volume->lba > 0xffffffffu) {
            error = "the drive's FAT32 partition starts past 2 TiB, beyond what d2x's fragment list can name";
            return false;
        }
        cache_lba = volume->lba;
        legacy = g_libfat_mounted;
        if (legacy) fatUnmount("usb:");
        g_libfat_mounted = false;
        if (!fatMount("rwlayout", &g_usb_io, static_cast<sec_t>(cache_lba), 8, 64)) {
            if (legacy) g_libfat_mounted = fatMountSimple("usb", &g_usb_io);
            error = "the channel's header folder could not be mounted";
            return false;
        }
        root = "rwlayout:/";
    }
    const std::string folder = root + "riftwii";
    const std::string path = folder + "/channel-partition.bin";
    mkdir(folder.c_str(), 0777);
    const bool written = WriteWholeFile(path, sector.data(), sector.size());
    if (usb) {
        fatUnmount("rwlayout:");
        if (legacy) g_libfat_mounted = fatMountSimple("usb", &g_usb_io);
    }
    if (!written) {
        error = "the channel's replacement disc header could not be written";
        return false;
    }
    std::vector<Fragment> fragments;
    std::uint64_t bytes = 0;
    if (usb) {
        Fat32Volume volume;
        Fat32File file;
        if (!Fat32Volume::mount_at(reader, cache_lba, volume, error) ||
            !volume.lookup("/riftwii/channel-partition.bin", file, error)) return false;
        bytes = file.entry.size;
        fragments = std::move(file.fragments);
    } else if (!sd_file_pieces(path, bytes, fragments, error)) return false;
    if (bytes != sector.size() || fragments.empty() || fragments.front().sector_count == 0 ||
        fragments.front().sector > 0xffffffffu) {
        error = "the channel's replacement disc header has no usable file sector";
        return false;
    }
    std::array<std::uint8_t, 512> checked ATTRIBUTE_ALIGN(32);
    if (!reader(fragments.front().sector, 1, checked.data()) || checked != sector) {
        error = "the channel's replacement disc header did not read back correctly";
        return false;
    }
    if (!replace_d2x_sector(game.fragments, logical, static_cast<std::uint32_t>(fragments.front().sector), error))
        return false;
    logf("Homebrew app: the virtual disc presents its game in partition slot 1 using a separate header on %s; "
         "the original image is unchanged\n", usb ? "the USB drive" : "the SD card");
    return true;
}

// Opens the game partition of an image on SD or USB and hands its decrypted
// data to `use`, all under the USB lock.
static bool with_image_partition(const ImageGame& game, const std::function<bool(const ByteSource&)>& use,
                                 std::string& error) {
    UsbLocked locked;
    UsbImage image;
    if (game.wbfs_slot >= 0) {
        const auto partition = std::find_if(g_usb_wbfs.begin(), g_usb_wbfs.end(), [&](const WbfsPartition& wbfs) {
            return wbfs.lba == game.wbfs_partition_lba;
        });
        if (game.device != ImageDevice::Usb || partition == g_usb_wbfs.end()) {
            error = "the game's WBFS partition is not mounted any more";
            return false;
        }
        image = wbfs_slot_image(&usb_read, *partition, static_cast<std::uint32_t>(game.wbfs_slot));
    } else {
        const ImageVolume* volume = game.device == ImageDevice::Usb ? find_image_volume(g_usb_volumes, game.path) : g_sd_volume.get();
        const std::string prefix = game.device == ImageDevice::Usb ? usb_path_device(game.path) + "/" : "sd:/";
        const std::size_t slash = game.path.find_last_of('/');
        if (!volume || game.path.compare(0, prefix.size(), prefix) != 0 || slash == std::string::npos ||
            slash < prefix.size() - 1) {
            error = std::string(device_name(game.device)) + " drive is not mounted any more";
            return false;
        }
        if (game.format == UsbImageFormat::Rvz) {
            // An RVZ keeps its partitions decrypted: no key needed.
            if (!add_piece(*volume, prefix, game.path, image, error)) return false;
            std::unique_ptr<RvzImage> rvz;
            if (!RvzImage::open(image.pieces[0].source, rvz, error)) return false;
            RvzRawSource raw(*rvz);
            std::vector<PartitionEntry> table;
            PartitionEntry partition;
            PartitionHeader header;
            if (!read_partition_table(raw, table, error)) return false;
            if (!find_game_partition(table, partition)) { error = "the disc has no game partition"; return false; }
            if (!read_partition_header(raw, partition.offset, header, error)) return false;
            const std::size_t index = rvz->partition_at(header.data_offset);
            if (index == SIZE_MAX) { error = "the RVZ has no data for its game partition"; return false; }
            const RvzPartitionSource data(*rvz, index);
            return use(data);
        }
        std::vector<VolumeEntry> entries;
        std::vector<std::string> siblings;
        if (!volume->list(game.path.substr(prefix.size() - 1, slash - (prefix.size() - 1)), entries, error)) {
            error = "cannot list the game's folder: " + error;
            return false;
        }
        for (const VolumeEntry& e : entries) siblings.push_back(e.name);
        if (!make_image(*volume, prefix, game.path, siblings, game.format, image, error)) return false;
    }
    std::unique_ptr<UsbDiscSource> disc;
    if (!UsbDiscSource::open(image, disc, error)) return false;
    std::uint8_t key[16];
    if (!ConsoleCommonKey(key)) {
        error = "this Wii's key cannot be read (no hardware access)";
        return false;
    }
    std::unique_ptr<WiiPartitionSource> data;
    const bool opened = open_game_partition(*disc, key, data, error);
    std::memset(key, 0, sizeof key);
    if (!opened) return false;
    return use(*data);
}

bool read_image_disc_file(const ImageGame& game, const std::string& disc_path, std::vector<std::uint8_t>& out,
                          std::string& error) {
    return with_image_partition(
        game, [&](const ByteSource& data) { return read_partition_file(data, disc_path, out, error); }, error);
}

bool read_image_disc_file(const ImageGame& game, const std::string& disc_path, const PartitionFileSink& sink,
                          std::uint32_t* size, std::string& error) {
    return with_image_partition(
        game, [&](const ByteSource& data) { return read_partition_file(data, disc_path, sink, size, error); },
        error);
}

std::vector<std::string> usb_mod_folders(const std::string& game_id) {
    UsbLocked locked;
    std::vector<std::string> out;
    if (game_id.empty()) return out;
    for (const std::string& prefix : usb_volume_roots()) {
        const ImageVolume& volume = *find_image_volume(g_usb_volumes, prefix);
        const std::string device = usb_path_device(prefix);
        const auto lower = [](std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        };
        const auto found = [&](const std::string& folder, const std::string& file) {
            logf("USB: mod for %s on the USB drive: %s%s\n", game_id.c_str(), device.c_str(), file.c_str());
            const std::string where = device + folder;
            if (std::find(out.begin(), out.end(), where) == out.end()) out.push_back(where);
        };
        std::string error;
        // Found the way the SD card's are (codebuilds.cpp).
        const std::string want = lower(game_id) + ".gct";
        std::vector<VolumeEntry> top;
        if (!volume.list("/", top, error)) continue;
        for (const VolumeEntry& t : top) {
            if (!t.is_directory || t.name.empty() || t.name[0] == '.') continue;
            // usb:/codes is USB Loader GX's cheat folder (its downloaded
            // RSBE01.gct and the like), not a code build: counted as one, it
            // refused those games' launches, telling the player to move it.
            if (lower(t.name) == "codes") continue;
            std::vector<std::string> dirs{"/" + t.name, "/" + t.name + "/codes"};
            for (const std::string& dir : dirs) {
                std::vector<VolumeEntry> entries;
                if (!volume.list(dir, entries, error)) continue;
                for (const VolumeEntry& e : entries) {
                    if (e.is_directory || lower(e.name) != want) continue;
                    found("/" + t.name, dir + "/" + e.name);
                }
            }
        }
    }
    return out;
}

std::vector<std::string> usb_file_names(const std::string& folder, const char* ext) {
    UsbLocked locked;
    std::vector<std::string> out;
    std::vector<VolumeEntry> entries;
    std::string error;
    const std::string path = is_usb_path(folder) ? folder : "usb:" + folder;
    const ImageVolume* volume = find_image_volume(g_usb_volumes, path);
    if (!volume || !volume->list(image_volume_path(path), entries, error)) return out;
    for (const VolumeEntry& e : entries) {
        if (!e.is_directory && !e.name.empty() && e.name[0] != '.' && has_extension(e.name, ext)) out.push_back(e.name);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::string> usb_xml_names(const std::string& folder) { return usb_file_names(folder, ".xml"); }

bool read_usb_text(const std::string& usb_path, std::string& out, std::size_t cap) {
    UsbLocked locked;
    out.clear();
    VolumeFile file;
    std::string error;
    const ImageVolume* volume = find_image_volume(g_usb_volumes, usb_path);
    if (!volume) return false;
    if (!volume->lookup(image_volume_path(usb_path), file, error) || file.entry.is_directory ||
        file.entry.size > cap) {
        return false;
    }
    if (!try_resize(out, static_cast<std::size_t>(file.entry.size))) return false;
    if (!out.empty() && !volume->read(file, 0, reinterpret_cast<std::uint8_t*>(&out[0]), out.size())) {
        out.clear();
        return false;
    }
    return true;
}

bool read_usb_range(const std::string& usb_path, std::uint64_t offset, std::uint8_t* out, std::size_t length,
                    std::uint64_t& size) {
    UsbLocked locked;
    // The last file looked up is kept: a mounted image reads it sector by sector.
    static std::string cached_path;
    static VolumeFile cached;
    static const ImageVolume* cached_volume = nullptr;
    static std::uint64_t cached_generation = 0;
    std::string error;
    size = 0;
    const ImageVolume* volume = find_image_volume(g_usb_volumes, usb_path);
    if (!volume) return false;
    if (cached_path != usb_path || cached_volume != volume || cached_generation != g_usb_mount_generation) {
        cached_path.clear();
        if (!volume->lookup(image_volume_path(usb_path), cached, error) || cached.entry.is_directory) return false;
        cached_path = usb_path;
        cached_volume = volume;
        cached_generation = g_usb_mount_generation;
    }
    size = cached.entry.size;
    if (offset > size || length > size - offset) return false;
    return length == 0 || volume->read(cached, offset, out, length);
}

void InitUsbLock() {
    if (g_usb_lock != LWP_MUTEX_NULL) return;
    if (LWP_MutexInit(&g_usb_lock, true) < 0) g_usb_lock = LWP_MUTEX_NULL;  // ensure_usb then mounts nothing
}

void LockUsbScan() {
    if (g_usb_lock != LWP_MUTEX_NULL) LWP_MutexLock(g_usb_lock);
}

void UnlockUsbScan() {
    if (g_usb_lock != LWP_MUTEX_NULL) LWP_MutexUnlock(g_usb_lock);
}

bool usb_volume_ready() {
    UsbLocked locked;
    return !g_usb_volumes.empty();
}

std::uint64_t usb_mount_generation() {
    UsbLocked locked;
    return g_usb_mount_generation;
}

bool usb_fat32_mounted() { return g_libfat_mounted; }

namespace {

// Caller holds UsbLocked and has flushed every temporary libfat mount.
bool refresh_usb_file_views(std::string& error) {
    // The raw readers cache directory sectors too. Replace those views
    // only under the shared lock, so cover reads cannot use stale extents.
    std::vector<MountedImageVolume> refreshed;
    std::string refresh_error;
    const auto* preferred = g_usb_preferred_known ? &g_usb_preferred_lba : nullptr;
    bool refresh_ok = mount_image_volumes(&usb_read, refreshed, refresh_error, usb_wanted_folders(), nullptr, preferred);
    if (refresh_ok && !lock_volumes(refreshed)) {
        refresh_error = "There was not enough memory to refresh the USB drive's file views.";
        refresh_ok = false;
    }
    if (refresh_ok) {
        g_usb_volumes.swap(refreshed);
        ++g_usb_mount_generation;
    } else {
        // After a write, old cached extents are unsafe. Let the next scan
        // reopen the drive instead of reading a file's previous clusters.
        g_usb_volumes.clear();
        ++g_usb_mount_generation;
        error = "The USB drive's file views could not be refreshed: " + refresh_error;
        return false;
    }
    return true;
}

}  // namespace

bool delete_usb_image_files(const std::vector<std::string>& paths, const std::string& empty_folder,
                            std::string& error, std::vector<std::string>* remaining) {
    UsbLocked locked;
    if (paths.empty()) return false;
    const ImageVolume* volume = find_image_volume(g_usb_volumes, paths.front());
    if (!volume || std::strcmp(volume->kind(), "FAT32") != 0) {
        error = "RiftWii can only delete image files from a FAT32 drive.";
        return false;
    }
    std::uint64_t lba = 0;
    for (const MountedImageVolume& mounted : g_usb_volumes)
        if (mounted.volume.get() == volume) lba = mounted.lba;
    if (lba > 0xFFFFFFFFull) return false;
    const std::string device = usb_path_device(paths.front());
    for (const std::string& path : paths)
        if (usb_path_device(path) != device) return false;
    // Flush libfat's old directory cache before a second mount changes it.
    const bool remount_legacy = g_libfat_mounted;
    if (remount_legacy) fatUnmount("usb:");
    g_libfat_mounted = false;
    const bool mounted = fatMount("rwdelete", &g_usb_io, static_cast<sec_t>(lba), 8, 64);
    bool ok = mounted;
    if (mounted) {
        for (const std::string& path : paths) {
            const std::string writable = "rwdelete:" + image_volume_path(path);
            if (std::remove(writable.c_str()) != 0 && errno != ENOENT) {
                error = "Could not delete " + path;
                if (remaining) try_push_back(*remaining, path);
                ok = false;
            }
        }
        if (ok && !empty_folder.empty()) rmdir(("rwdelete:" + image_volume_path(empty_folder)).c_str());
        fatUnmount("rwdelete:");
    } else error = "The game's FAT32 partition could not be opened for writing.";
    if (remount_legacy) g_libfat_mounted = fatMountSimple("usb", &g_usb_io);
    if (!refresh_usb_file_views(error)) return false;
    return ok;
}

bool replace_usb_file(const std::string& path, const void* data, std::size_t size, std::string& error,
                      bool* written) {
    UsbLocked locked;
    if (written) *written = false;
    const ImageVolume* volume = find_image_volume(g_usb_volumes, path);
    if (!volume || std::strcmp(volume->kind(), "FAT32") != 0) {
        error = "the file is not on a writable FAT32 partition";
        return false;
    }
    std::uint64_t lba = 0;
    for (const MountedImageVolume& mounted : g_usb_volumes) {
        if (mounted.volume.get() == volume) lba = mounted.lba;
    }
    if (lba > 0xFFFFFFFFull) {
        error = "the file's partition starts past the first 2 TiB of the drive";
        return false;
    }
    // usb:/ may name a different partition in libfat than in our readers.
    // Mount the exact one, with the old writer flushed and out of the way.
    const bool remount_legacy = g_libfat_mounted;
    if (remount_legacy) fatUnmount("usb:");
    g_libfat_mounted = false;
    const bool mounted = fatMount("rwcheat", &g_usb_io, static_cast<sec_t>(lba), 8, 64);
    bool saved = false;
    if (mounted) {
        const std::string writable = "rwcheat:" + image_volume_path(path);
        saved = ReplaceWholeFile(writable, data, size);
        fatUnmount("rwcheat:");
    }
    if (remount_legacy) g_libfat_mounted = fatMountSimple("usb", &g_usb_io);
    if (written) *written = saved;
    // Renaming changes clusters and directory entries. Refresh even after
    // failure: a failed final rename may have restored the backup.
    if (!refresh_usb_file_views(error)) return false;
    if (!saved) {
        error = "cannot save " + path + "; check that the drive has room and can be written";
        return false;
    }
    error.clear();
    return true;
}

namespace {

// The volume a USB folder is on and where it starts, FAT32 only.
bool usb_fat32_volume(const std::string& usb_folder, std::uint64_t& lba, std::string& why) {
    const ImageVolume* volume = find_image_volume(g_usb_volumes, usb_folder);
    if (!volume) {
        why = "the USB drive or its partition " + usb_path_device(usb_folder) + " is not mounted";
        return false;
    }
    if (std::strcmp(volume->kind(), "FAT32") != 0) {
        why = "the emulated NAND's partition is " + std::string(volume->kind()) + ", and d2x keeps one only on FAT32";
        return false;
    }
    for (const MountedImageVolume& mounted : g_usb_volumes)
        if (mounted.volume.get() == volume) lba = mounted.lba;
    if (lba > 0xFFFFFFFFull) {
        why = "the emulated NAND's partition starts past the first 2 TiB of the drive";
        return false;
    }
    return true;
}

bool g_nand_folder_mounted = false;
bool g_nand_folder_legacy = false;

}  // namespace

bool usb_d2x_nand_partition(const std::string& usb_folder, std::int32_t& index, std::string& why) {
    UsbLocked locked;
    std::uint64_t lba = 0;
    if (!usb_fat32_volume(usb_folder, lba, why)) return false;
    // A 4 KiB sector's room: d2x's FatFs reads the drive's own sector size.
    // Borrowed from the heap for the read, not kept in .bss (as above).
    std::uint8_t* const block0 = static_cast<std::uint8_t*>(memalign(32, kBlock0Bytes));
    if (block0 == nullptr) {
        why = "there is not enough memory to read the USB drive's first block";
        return false;
    }
    bool found = false;
    if (!usb_read(0, 1, block0)) {
        why = "the USB drive's first block could not be read";
    } else {
        found = d2x_usb_partition(block0, lba, index, why);
    }
    free(block0);
    return found;
}

bool mount_usb_nand_folder(const std::string& usb_folder, std::string& writable, std::string& why) {
    UsbLocked locked;
    if (g_nand_folder_mounted) {
        why = "the emulated NAND's partition is already mounted";
        return false;
    }
    std::uint64_t lba = 0;
    if (!usb_fat32_volume(usb_folder, lba, why)) return false;
    g_nand_folder_legacy = g_libfat_mounted;
    if (g_nand_folder_legacy) fatUnmount("usb:");
    g_libfat_mounted = false;
    if (!fatMount("rwnand", &g_usb_io, static_cast<sec_t>(lba), 8, 64)) {
        if (g_nand_folder_legacy) g_libfat_mounted = fatMountSimple("usb", &g_usb_io);
        why = "the emulated NAND's FAT32 partition could not be opened for writing";
        return false;
    }
    g_nand_folder_mounted = true;
    writable = "rwnand:" + image_volume_path(usb_folder);
    return true;
}

void unmount_usb_nand_folder() {
    UsbLocked locked;
    if (!g_nand_folder_mounted) return;
    fatUnmount("rwnand:");
    g_nand_folder_mounted = false;
    if (g_nand_folder_legacy) g_libfat_mounted = fatMountSimple("usb", &g_usb_io);
}

namespace {
bool g_libfat_with_d2x = false;
}  // namespace

bool usb_libfat_hand_to_d2x() {
    UsbLocked locked;
    g_libfat_with_d2x = g_libfat_mounted;
    if (g_libfat_mounted) fatUnmount("usb:");
    g_libfat_mounted = false;
    return g_libfat_with_d2x;
}

void usb_libfat_back_from_d2x() {
    UsbLocked locked;
    if (g_libfat_with_d2x && !g_libfat_mounted) g_libfat_mounted = fatMountSimple("usb", &g_usb_io);
    g_libfat_with_d2x = false;
}

bool usb_preferred_volume_lba(std::uint64_t& lba) {
    lba = g_usb_preferred_lba;
    return g_usb_preferred_known;
}

std::vector<std::string> usb_volume_roots() {
    UsbLocked locked;
    std::vector<std::string> roots;
    if (!try_reserve(roots, g_usb_volumes.size())) return roots;
    // Keep the legacy volume first wherever scan order creates saved keys.
    for (const MountedImageVolume& mounted : g_usb_volumes) {
        if (mounted.preferred) roots.push_back(usb_volume_prefix(mounted));
    }
    for (const MountedImageVolume& mounted : g_usb_volumes) {
        if (!mounted.preferred) roots.push_back(usb_volume_prefix(mounted));
    }
    return roots;
}

bool list_usb_folder(const std::string& usb_path, std::vector<VolumeEntry>& out, std::string* error) {
    UsbLocked locked;
    out.clear();
    std::string why;
    const ImageVolume* volume = find_image_volume(g_usb_volumes, usb_path);
    if (!volume) {
        if (error) *error = "the USB drive is not mounted";
        return false;
    }
    if (!volume->list(image_volume_path(usb_path), out, why)) {
        if (error) *error = why;
        return false;
    }
    std::sort(out.begin(), out.end(), [](const VolumeEntry& a, const VolumeEntry& b) { return a.name < b.name; });
    return true;
}

bool write_usb_file_range(const std::string& path, std::uint64_t offset, const std::uint8_t* data,
                          std::size_t length) {
    UsbLocked locked;
    const ImageVolume* volume = find_image_volume(g_usb_volumes, path);
    if (!volume || std::strcmp(volume->kind(), "FAT32") != 0 || offset % 512 || length % 512) return false;
    VolumeFile file;
    std::string error;
    if (!volume->lookup(image_volume_path(path), file, error) || file.entry.is_directory ||
        offset > file.entry.size || length > file.entry.size - offset) return false;
    // Only file data is changed. Allocation tables and directory entries stay
    // intact, as for the runtime's card writes through these same extents.
    const DISC_INTERFACE& io = g_picked.open ? kPickedIo : __io_usbstorage;
    std::uint8_t buffer[8192] ATTRIBUTE_ALIGN(32);
    std::uint64_t file_offset = 0;
    for (const Fragment& fragment : file.fragments) {
        const std::uint64_t fragment_bytes = fragment.sector_count * 512;
        if (offset >= file_offset + fragment_bytes) {
            file_offset += fragment_bytes;
            continue;
        }
        std::uint64_t inside = offset - file_offset;
        while (length && inside < fragment_bytes) {
            const std::size_t bytes = static_cast<std::size_t>(std::min<std::uint64_t>(
                std::min<std::size_t>(length, sizeof(buffer)), fragment_bytes - inside));
            const std::uint64_t sector = fragment.sector + inside / 512;
            if (sector > 0xffffffffu || bytes / 512 > 0x100000000ull - sector) return false;
            std::memcpy(buffer, data, bytes);
            if (!io.writeSectors(static_cast<sec_t>(sector), bytes / 512, buffer)) return false;
            data += bytes;
            length -= bytes;
            offset += bytes;
            inside += bytes;
        }
        file_offset += fragment_bytes;
        if (!length) return true;
    }
    return length == 0;
}

bool usb_file_writable(const std::string& path) {
    UsbLocked locked;
    const ImageVolume* volume = find_image_volume(g_usb_volumes, path);
    return volume && std::strcmp(volume->kind(), "FAT32") == 0;
}

bool usb_file_lookup(const std::string& usb_path, VolumeFile& out, std::string& error) {
    UsbLocked locked;
    out = VolumeFile{};
    const ImageVolume* volume = find_image_volume(g_usb_volumes, usb_path);
    if (!volume) {
        error = "not on the USB drive";
        return false;
    }
    return volume->lookup(image_volume_path(usb_path), out, error);
}

bool usb_file_pieces(const std::string& usb_path, std::uint64_t& size, std::vector<Fragment>& out,
                     std::string& error) {
    UsbLocked locked;
    out.clear();
    size = 0;
    VolumeFile file;
    if (!usb_file_lookup(usb_path, file, error)) return false;
    if (file.entry.is_directory) {
        error = "it is a folder";
        return false;
    }
    if (file.fragments.empty()) {
        error = "it is too small to be a disc image";
        return false;
    }
    size = file.entry.size;
    out = file.fragments;
    return true;
}

std::string rvz_warning(const ImageGame& game) {
    if (game.format != UsbImageFormat::Rvz) return std::string();
    if (gx_protected_game(game.id)) {
        // Serving an RVZ's reads means hooking the game's code, which these
        // games check: MetaFortress stops them.
        return "This game checks its own code (MetaFortress), and RiftWii has to change it to play it from an RVZ: "
               "it will likely stop with \"MetaFortress response\". Use a WBFS or ISO copy.";
    }
    if (game_clears_mem1_top(game.id) && game_runs_no_mem2_code(game.id)) {
        // The RVZ's reader has nowhere else to go: the game overwrites it
        // (Ghostbusters froze in the hotel's elevator on a tester's Wii,
        // before #734 let its runtime run from MEM2's top; no game is
        // listed so now).
        return "This game overwrites the memory RiftWii needs to play it from an RVZ: it will likely freeze partway. "
               "Use a WBFS or ISO copy.";
    }
    if (game.rvz_support != RvzSupport::AtOwnRisk) return std::string();
    std::string text = tr("Play at your own risk:");
    for (const std::string& r : game.rvz_reasons) text += " " + r;
    return text;
}

bool serve_disc_from_rvz(const std::string& sd_path, std::string& error) {
    if (!g_sd_volume && !mount_image_volume(&sd_read, g_sd_volume, error)) {
        error = "SD has no readable volume: " + error;
        return false;
    }
    return open_rvz_reads(g_sd_volume.get(), sd_path, error);
}

bool open_share_game(const netshare::Game& share_game, ImageGame& out, std::string& error) {
    out = ImageGame{};
    // Every Play of a share's game starts here, before its first connection.
    g_play_signed = false;
    if (!open_share_rvz_reads(share_game, error)) return false;
    const RvzHead head = g_rvz->head();
    const std::uint64_t file_bytes = g_rvz_file->size();
    const bool disc = g_rvz->is_disc();
    close_rvz_reads();
    DiscHeader header;
    if (!parse_disc_header(head.disc_header.data(), head.disc_header.size(), header, error)) return false;
    // An ISO or WBFS goes the RVZ's way (its stub and table on the card,
    // its reads served by the runtime), with nothing to check about
    // compression: it is read as the disc's own clusters.
    const RvzVerdict verdict = disc ? RvzVerdict{} : check_rvz(head, file_bytes);
    out.device = ImageDevice::Sd;
    out.path = share_game.share.label() + "/" + share_game.path;
    out.format = UsbImageFormat::Rvz;
    out.share = std::make_shared<const netshare::Game>(share_game);
    set_rvz_details(out, head, header, verdict);
    out.display = share_game.title.empty() ? header.title : share_game.title;
    for (const std::string& r : out.rvz_reasons) logf("  %s\n", r.c_str());
    if (out.gamecube) {
        error = "GameCube games cannot be played from a network share yet.";
        return false;
    }
    return !rvz_refused(out, error);
}

void close_share_reads() {
    if (!g_rvz_share) return;
    close_rvz_reads();
    g_share_stream_given = true;
    logf("RVZ: closed the loader's own connection to the network share\n");
}

void release_share_stream(RvzResidentOptions& rvz) {
    if (!rvz.on_net || g_share_stream_given) return;
    if (rvz.net.socket >= 0) net_close(rvz.net.socket);
    if (rvz.net_fd >= 0) IOS_Close(rvz.net_fd);
    rvz.net = netshare::StreamHandle{};
    rvz.net_fd = -1;
    rvz.on_net = false;
    logf("RVZ: the launch stopped, so the game's own connection to the network share was closed\n");
}

namespace {

// A file's pieces on the card for the runtime (absolute sectors).
bool card_extents(const VolumeFile& file, std::vector<rt_rvz_extent>& out, std::string& error) {
    out.clear();
    std::uint64_t file_sector = 0;
    for (const Fragment& f : file.fragments) {
        if (f.sector + f.sector_count > UINT32_MAX || file_sector + f.sector_count > UINT32_MAX) {
            error = "the file lies beyond the card's first 2 TiB";
            return false;
        }
        out.push_back(rt_rvz_extent{static_cast<std::uint32_t>(file_sector), static_cast<std::uint32_t>(f.sector),
                                    static_cast<std::uint32_t>(f.sector_count)});
        file_sector += f.sector_count;
    }
    return true;
}

// An RVZ on a network share. The network was stopped before the launch
// (NetStopForLaunch), taking the loader's connection with it: that one is
// opened again for the group table and the apploader's reads.
bool share_reconnect_for_launch(std::string& error) {
    if (g_rvz_share->reconnect(error)) return true;
    if (g_rvz_share->signing_lost()) {
        error = signing_lost_error();
        return false;
    }
    error = "RVZ: the network share could not be reached again: " + error;
    return false;
}

// A second connection is opened and given to the runtime, which reads the
// game's data through it. Last of the launch's steps that can fail, so a
// failure after it only has this connection to give back.
bool share_stream_for_runtime(RvzResidentOptions& out, std::string& error) {
    const netshare::Game& game = g_rvz_share->game();
    std::unique_ptr<netshare::Transport> transport = NetShareTransport();
    if (!transport) {
        error = "RVZ: out of memory for the game's share connection";
        return false;
    }
    netshare::Client client(*transport);
    if (!client.connect(game.share, error) || !client.hand_off(game.path, out.net, error)) {
        error = "RVZ: the game's connection to the network share could not be opened: " + error;
        return false;
    }
    // The game's connection must follow the loader's: a server that
    // required signing for the loader's reads does not get an unsigned
    // game connection because the second login happened to negotiate none.
    if (g_rvz_share->signing() && !out.net.signing) {
        logf("RVZ: the game's connection to the network share came up unsigned, although the share signs\n");
        error = signing_lost_error();
        net_close(out.net.socket);
        out.net = netshare::StreamHandle{};
        return false;
    }
    // As reconnect: the file the game reads must still be the one the group
    // table was made from, by its size and its times.
    if (!netshare::same_file(g_rvz_share->opened(), out.net)) {
        error = "RVZ: the file changed on the network share since it was opened";
        net_close(out.net.socket);
        out.net = netshare::StreamHandle{};
        return false;
    }
    // The runtime's own handle to IOS's network device, to send and
    // receive on the socket it was given.
    out.net_fd = IOS_Open("/dev/net/ip/top", 0);
    if (out.net_fd < 0) {
        error = "RVZ: IOS's network device did not open (" + std::to_string(out.net_fd) + ")";
        net_close(out.net.socket);
        out.net = netshare::StreamHandle{};
        return false;
    }
    out.on_net = true;
    g_share_stream_given = false;
    logf("RVZ: the game reads %s over its own %s connection (socket %d)%s\n", game.path.c_str(),
         out.net.protocol == netshare::Protocol::Smb2 ? "SMB2" : "NFS", static_cast<int>(out.net.socket),
         out.net.signing ? ", its READs signed" : "");
    return true;
}

}  // namespace

bool rvz_resident_options(RvzResidentOptions& out, std::string& error) {
    out = RvzResidentOptions{};
    if (!g_rvz || g_rvz_partition_index == SIZE_MAX) {
        error = "RVZ: the game's partition was never opened from the image";
        return false;
    }
    if (g_rvz_on_usb) {
        out.usb_fd = ums::Fd();
        if (out.usb_fd < 0) {
            error = "RVZ: d2x's USB device is not open";
            return false;
        }
    }
    if (g_rvz_share && !share_reconnect_for_launch(error)) return false;
    if (!g_rvz->runtime_table(g_rvz_partition_index, out.table, error)) {
        error = "RVZ: " + error;
        return false;
    }
    const std::string id(reinterpret_cast<const char*>(g_rvz->head().disc_header.data()), 6);
    mkdir("sd:/riftwii", 0777);
    mkdir(kRvzStubDir, 0777);
    const std::string path = std::string(kRvzStubDir) + "/" + id + ".groups";
    if (!write_if_changed(path, out.table.entries, error)) return false;
    out.table.entries = std::vector<std::uint8_t>();
    // A fresh view of the card finds the file libfat just wrote; the
    // RVZ's own file, open on the current one, has not moved.
    std::unique_ptr<ImageVolume> volume;
    VolumeFile groups;
    if (!mount_image_volume(&sd_read, volume, error) || !volume->lookup(path.substr(3), groups, error)) {
        error = "RVZ: cannot find " + path + " on the card: " + error;
        return false;
    }
    const bool extents_found = (g_rvz_share || card_extents(g_rvz_volume_file, out.extents, error)) &&
                               card_extents(groups, out.table_extents, error);
    if (!extents_found) {
        error = "RVZ: " + error;
        return false;
    }
    if (g_rvz_share && !share_stream_for_runtime(out, error)) return false;
    out.enabled = true;
    if (g_rvz_share) {
        logf("RVZ: %u %s for the game, table %s, the image on the network share\n", out.table.group_count,
             out.table.encrypted ? "encrypted clusters" : "groups", path.c_str());
    } else {
        logf("RVZ: %u groups for the game, table %s, the RVZ in %u piece(s) on the %s\n", out.table.group_count,
             path.c_str(), static_cast<unsigned>(out.extents.size()), g_rvz_on_usb ? "USB drive" : "SD card");
    }
    error.clear();
    return true;
}

bool sd_file_pieces(const std::string& sd_path, std::uint64_t& size, std::vector<Fragment>& out, std::string& error) {
    out.clear();
    size = 0;
    std::unique_ptr<ImageVolume> volume;
    VolumeFile file;
    if (sd_path.compare(0, 4, "sd:/") != 0) {
        error = "not on the SD card";
        return false;
    }
    if (!mount_image_volume(&sd_read, volume, error) || !volume->lookup(sd_path.substr(3), file, error)) return false;
    if (file.entry.is_directory) {
        error = "it is a folder";
        return false;
    }
    size = file.entry.size;
    out = file.fragments;
    return true;
}

bool sd_free_pieces(std::uint64_t file_bytes, std::uint64_t max_pieces, const std::vector<std::string>& replaced,
                    FreeSpaceReport& out, std::string& error) {
    // 65536 blocks is 32 MiB of FAT: 8 million clusters, a 256 GB card at
    // 32 KB clusters. It reads in a few seconds; a bigger card is checked as
    // far as that and reported Unchecked when it was not enough to know.
    constexpr std::uint64_t kMaxFatBlocks = 65536;
    Fat32Volume volume;
    if (!Fat32Volume::mount(&sd_read, volume, error)) return false;
    std::vector<Fragment> also_free;
    for (const std::string& path : replaced) {
        Fat32File file;
        std::string ignored;
        if (path.compare(0, 4, "sd:/") != 0 || !volume.lookup(path.substr(3), file, ignored)) continue;
        also_free.insert(also_free.end(), file.fragments.begin(), file.fragments.end());
    }
    return volume.free_pieces(file_bytes, max_pieces, kMaxFatBlocks, also_free, out, error);
}

std::string GameDisplayName(const std::string& id, const std::string& internal) {
    return display_title(titles(), id, std::string(), internal);
}

const TitleTable* LoadedTitles() { return g_titles_loaded && !g_titles_from.empty() ? &g_titles : nullptr; }

bool GameTitleListed(const std::string& id, std::string& title) {
    const TitleTable* table = titles();
    title.clear();
    if (table == nullptr) return false;
    if (const std::string* found = table->find(id)) title = *found;
    return true;
}

std::string GameTitleOnCard(const std::string& id) {
    if (id.empty()) return std::string();
    const std::string lang = MenuLanguage();
    const auto paths = TitleListPaths(lang);
    // Lists may name a game by its first four characters alone (GALE for
    // GALE01), which TitleTable::find falls back to.
    std::set<std::string> wanted = {id};
    if (id.size() == 6) wanted.insert(id.substr(0, 4));
    for (const std::string& path : paths) {
        std::string text;
        if (!ReadWholeFile(path, text)) continue;
        TitleTable table;
        // Only this game's line is kept from the list.
        table.add_text(text, &wanted);
        if (const std::string* found = table.find(id)) return *found;
    }
    return std::string();
}

void ReloadTitles() {
    g_titles = TitleTable{};
    g_titles_loaded = false;
    g_titles_from.clear();
}

void RenameGames(ImageCatalog& catalog) { apply_titles(catalog); }

bool slot_has_ticket(int slot) {
    std::string why;
    return slot_title_is_launchable(slot, why);
}

namespace {

// Each cIOS slot's d2x information block (riftwii/d2xversion.hpp), read
// once: slots with no title behind them are not listed.
struct SlotInfo {
    int slot = 0;
    bool read = false;  // the block was read (d2x or not)
    D2xInfo info;
    std::string why;    // why it could not be read
};

// The first 0x40 bytes of the slot's first content, from the NAND as USB
// Loader GX's IosLoader reads them (/title/00000001/<slot>/content/<id of
// the TMD's first content>.app). Through ES (ES_OpenTitleContent with the
// slot's ticket) every console refused it. The Homebrew Channel's IOS
// refuses the file (-102) until its permission check is opened.
bool read_slot_info(int slot, SlotInfo& out, bool permissions_open) {
    const u64 title = 0x100000000ull | static_cast<u64>(slot);
    u32 tmd_size = 0;
    if (ES_GetStoredTMDSize(title, &tmd_size) < 0 || tmd_size < 0x1E4 + 36 || tmd_size > 0x10000) return false;
    out.slot = slot;
    std::unique_ptr<u8, decltype(&std::free)> tmd(static_cast<u8*>(memalign(32, (tmd_size + 31) & ~31u)), &std::free);
    if (!tmd || ES_GetStoredTMD(title, reinterpret_cast<signed_blob*>(tmd.get()), tmd_size) < 0) {
        out.why = "its TMD could not be read";
        return true;
    }
    const u8* c = tmd.get() + 0x1E4;  // the first content record: its ID first
    const u32 content = (u32(c[0]) << 24) | (u32(c[1]) << 16) | (u32(c[2]) << 8) | c[3];
    static char path[64] ATTRIBUTE_ALIGN(32);
    std::snprintf(path, sizeof(path), "/title/00000001/%08x/content/%08x.app", static_cast<unsigned>(slot),
                  static_cast<unsigned>(content));
    s32 fd = ISFS_Open(path, ISFS_OPEN_READ);
    if (fd == -102 && permissions_open) {
        logf("cIOS check: %s was still refused (-102) with the NAND permission check open.\n", path);
    }
    if (fd < 0) {
        out.why = std::string(path) + " could not be opened (" + std::to_string(fd) + ")";
        return true;
    }
    alignas(32) static u8 head[0x40];
    const s32 got = ISFS_Read(fd, head, sizeof(head));
    ISFS_Close(fd);
    if (got < 0x30) {
        out.why = std::string(path) + " gave " + std::to_string(got) + " bytes";
        return true;
    }
    out.read = true;
    out.info = parse_d2x_info(head, static_cast<std::size_t>(got));
    return true;
}

const std::vector<SlotInfo>& slot_infos() {
    static std::vector<SlotInfo> infos;
    static bool done = false;
    if (done) return infos;
    done = true;
    logf("cIOS: reading the cIOS slots 200-255\n");
    NandUse nand_use;
    if (nand_use.opened < 0) {
        logf("cIOS check: the Wii's filesystem could not be opened.\n");
        return infos;
    }
    NandPermissionSession permissions("cIOS check");
    for (int ios = 200; ios <= 255; ++ios) {
        SlotInfo info;
        if (!read_slot_info(ios, info, permissions.IsOpen())) continue;
        if (!info.read) logf("cIOS: IOS%d: %s\n", ios, info.why.c_str());
        else if (!info.info.d2x) logf("cIOS: IOS%d: not d2x\n", ios);
        else
            logf("cIOS: IOS%d: %s, base %d%s\n", ios, d2x_name(info.info).c_str(), info.info.base,
                 d2x_current(info.info)   ? ""
                 : d2x_allowed(info.info) ? " (out of date: d2x v11 beta3 is the latest)"
                                          : " (too old: RiftWii needs d2x v11 beta3)");
        infos.push_back(info);
    }
    return infos;
}

// USB Loader GX's IosLoader: every d2x cIOS and its base IOS, the ones
// RiftWii runs games on (d2x v11 or newer). Nothing found keeps 249, 250
// and 251.
const std::vector<D2xSlot>& d2x_slots() {
    static std::vector<D2xSlot> slots;
    static bool read = false;
    if (read) return slots;
    read = true;
    std::string found;
    for (const SlotInfo& s : slot_infos()) {
        if (!s.read || !d2x_allowed(s.info)) continue;
        slots.push_back(D2xSlot{s.slot, s.info.base});
        found += (found.empty() ? "" : ", ") + std::to_string(s.slot) + " (base " + std::to_string(s.info.base) + ")";
    }
    logf("cIOS: d2x in %s\n", found.empty() ? "no slot that could be read" : found.c_str());
    mem::CheckHeap("after the cIOS search");
    return slots;
}

}  // namespace

// The slot's information block, null when it was not read.
const D2xInfo* slot_info(int slot) {
    for (const SlotInfo& s : slot_infos())
        if (s.slot == slot && s.read) return &s.info;
    return nullptr;
}

namespace {

// What the slot holds, for the check of the guide's four slots:
// slot_infos lists every slot that has a title, read or not.
D2xSlotStatus slot_status(int slot) {
    for (const SlotInfo& s : slot_infos())
        if (s.slot == slot) return d2x_slot_status(slot, true, s.read ? &s.info : nullptr);
    return d2x_slot_status(slot, false, nullptr);
}

void set_setup_verdict(const std::vector<D2xSlotStatus>& statuses, CiosCheck& check) {
    const D2xSetup setup = d2x_setup_verdict(statuses, check.behind);
    if (setup == D2xSetup::OutOfDate) check.verdict = CiosCheck::Verdict::OutOfDate;
    else if (setup == D2xSetup::Incomplete) check.verdict = CiosCheck::Verdict::Incomplete;
}

#ifdef RIFTWII_TEST_BUILD
// Test builds only (docs/DEVELOPING.md): sd:/riftwii/test_cios.txt stands
// in for the cIOS slots in the check before a game starts, so its reminder
// can be seen in Dolphin, which has no cIOS, and in Gecko, whose slots
// can't be read. One slot a line: "249 current", "251 old d2x v5",
// "250 notd2x" or "248 empty".
bool test_cios_check(CiosCheck& check) {
    std::string text;
    if (!ReadWholeFile("sd:/riftwii/test_cios.txt", text)) return false;
    std::vector<D2xSlotStatus> statuses;
    LineReader lines(text);
    std::string line;
    while (lines.next(line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        D2xSlotStatus status;
        char state[16] = "";
        int name_at = 0;
        if (std::sscanf(line.c_str(), "%d %15s %n", &status.slot, state, &name_at) < 2) continue;
        const std::string word = state;
        if (word == "current") {
            status.state = D2xSlotState::Current;
            status.name = kD2xWantedName;
        } else if (word == "old") {
            status.state = D2xSlotState::OutOfDate;
            if (name_at > 0 && static_cast<std::size_t>(name_at) <= line.size()) status.name = line.substr(name_at);
        } else if (word == "notd2x") {
            status.state = D2xSlotState::NotD2x;
        } else if (word == "empty") {
            status.state = D2xSlotState::Empty;
        } else {
            continue;
        }
        if (check.slot == 0 && status.state != D2xSlotState::Empty) check.slot = status.slot;
        statuses.push_back(status);
    }
    logf("cIOS: TEST BUILD: %u slots from test_cios.txt stand in for the NAND's\n",
         static_cast<unsigned>(statuses.size()));
    set_setup_verdict(statuses, check);
    return true;
}
#endif

}  // namespace

bool d2x_slot_allowed(int slot, std::string& why) {
    const D2xInfo* info = slot_info(slot);
    if (info == nullptr || d2x_allowed(*info)) return true;  // not read: the check cannot tell
    if (!info->d2x) {
        why = "IOS" + std::to_string(slot) + " is not a d2x cIOS, and RiftWii only starts games from the SD card or "
              "a USB drive on d2x. The other loaders moved on to d2x years ago; your Wii can too, in a few "
              "minutes: install " + std::string(kD2xWantedName) + " (wii.hacks.guide/cios)";
    } else {
        why = "IOS" + std::to_string(slot) + " is " + d2x_name(*info) + ", from before d2x v11, and RiftWii only "
              "starts games from the SD card or a USB drive on v11 or newer. It's been a while: install " +
              std::string(kD2xWantedName) + " (wii.hacks.guide/cios)";
    }
    return false;
}

CiosCheck image_cios_check(const ImageGame& game, int chosen, bool uses_sd, bool riftwii_adapter) {
    CiosCheck check;
#ifdef RIFTWII_TEST_BUILD
    if (test_cios_check(check)) return check;
#endif
    if (running_in_dolphin()) return check;
    for (int slot : image_cios_order(game, chosen, uses_sd, riftwii_adapter)) {
        if (!slot_has_ticket(slot)) continue;
        std::string why;
        if (!d2x_slot_allowed(slot, why)) {
            if (check.why.empty()) check.why = why;
            continue;
        }
        // The slot the launch will take (activate_image_game's order).
        check.slot = slot;
        check.why.clear();
        // The four slots the guide fills, and the launch's own slot when it
        // is another one: all on the latest d2x, or a reminder listing the
        // ones that are not.
        std::vector<D2xSlotStatus> statuses;
        bool launch_slot_listed = false;
        for (const int setup_slot : kD2xSetupSlots) {
            statuses.push_back(slot_status(setup_slot));
            if (setup_slot == slot) launch_slot_listed = true;
        }
        if (!launch_slot_listed) statuses.push_back(slot_status(slot));
        set_setup_verdict(statuses, check);
        return check;
    }
    // No slot to start on: refused when one was turned down; otherwise
    // the launch says what is missing, as before.
    if (!check.why.empty()) check.verdict = CiosCheck::Verdict::Refused;
    return check;
}

D2xCheck slot_d2x_check(int slot) {
    const D2xInfo* info = slot_info(slot);
    if (info == nullptr) return D2xCheck::Unread;
    return d2x_allowed(*info) ? D2xCheck::D2x : D2xCheck::NotD2x;
}

bool slot_known_not_d2x(int slot) {
    const D2xInfo* info = slot_info(slot);
    return info != nullptr && !info->d2x;
}

int d2x_base(int slot) {
    for (const D2xSlot& s : d2x_slots())
        if (s.slot == slot) return s.base;
    return 0;
}

int wii_u_adapter_slot(std::string* why) {
    for (const D2xSlot& s : d2x_slots()) {
        if (s.base != 58) continue;
        if (why) *why = "d2x base 58";
        return s.slot;
    }
    if (!d2x_slots().empty()) return 0;  // bases read, none is 58
    // "IOS251 rev ...: adapter plugged in (...)" in the check's results.
    if (FILE* f = std::fopen("sd:/riftwii/usbcheck.txt", "rb")) {
        char line[256];
        int found = 0;
        while (!found && std::fgets(line, sizeof(line), f)) {
            if (std::strncmp(line, "IOS", 3) != 0) continue;
            const int ios = static_cast<int>(std::strtol(line + 3, nullptr, 10));
            if (ios >= 200 && ios <= 255 &&
                std::strstr(line, ": adapter plugged in") && slot_has_ticket(ios))
                found = ios;
        }
        std::fclose(f);
        if (found) {
            if (why) *why = "its base could not be read; Check each cIOS saw the adapter with it";
            return found;
        }
    }
    if (slot_has_ticket(251)) {
        if (why) *why = "no d2x base could be read; the vWii d2x installer puts base 58 there";
        return 251;
    }
    return 0;
}

bool cios_reaches_front_ports(const ImageGame& game, int cios_slot) {
    // The launch's own order (slot 0) starts on a base-58 slot when there
    // is one (wii_u_adapter_slot), except for a game that reads a USB
    // keyboard: its order starts with a slot that has a keyboard driver
    // (keyboard_slots_first), never base 58.
    if (cios_slot == 0 && game_uses_usb_keyboard(game.id)) return false;
    // Only a base read from a slot counts: wii_u_adapter_slot's fallbacks
    // (where Check each cIOS saw the adapter, or slot 251 by default) say
    // nothing about the front ports. The launch also skips a slot without a
    // ticket to start it (image_cios_check), and its own order puts only the
    // first base-58 slot first, so that slot decides: when it is skipped the
    // note stays, even if a later slot turns out to be base 58 too.
    for (const D2xSlot& s : d2x_slots()) {
        if (s.base == 58 && (cios_slot == 0 || s.slot == cios_slot)) return slot_has_ticket(s.slot);
    }
    return false;
}

std::vector<int> image_cios_order(const ImageGame& game, int chosen, bool uses_sd, bool riftwii_adapter) {
    if (chosen != 0) return {chosen};
    // d2x reads the SD card for this launch: a game on it, a launch that
    // keeps it open, or an RVZ on either drive, whose stub d2x boots from
    // the card (prepare_rvz_launch).
    const bool reads_sd =
        game.device == ImageDevice::Sd || uses_sd || game.format == UsbImageFormat::Rvz;
    std::vector<int> order;
    // The GameCube adapter on a Wii U: a base-58 d2x first, the only d2x
    // that reaches the front USB ports, for games on the SD card and on a
    // USB drive (a tester's Brawl from USB on IOS251 played with it).
    // Not for a launch that leaves RiftWii's adapter code out of the game:
    // a tester's CTGP-R started natively from USB on a Wii U froze on its
    // splash screen whenever the adapter put a base-58 slot first, adapter
    // plugged in or not, and started on the game's usual choice (#716).
    if (!running_in_dolphin() && is_wii_u() && !riftwii_adapter) {
        logf("cIOS: the GameCube adapter setting leaves the cIOS choice alone: RiftWii's adapter code stays out of "
             "this game\n");
    } else if (!running_in_dolphin() && is_wii_u()) {
        const std::string& mode = Settings().gc_adapter;
        GcAdapterView seen;
        const bool adapter = mode == "on" || (mode == "auto" && GcAdapterMenuLastView(seen));
        std::string why;
        const int slot = adapter ? wii_u_adapter_slot(&why) : 0;
        if (slot) {
            logf("cIOS: the GameCube adapter on a Wii U: IOS%d first (%s), which reaches every USB port\n", slot,
                 why.c_str());
            order.push_back(slot);
        } else if (adapter) {
            logf("cIOS: the GameCube adapter on a Wii U: no d2x on base 58 found\n");
        }
    }
    if (!running_in_dolphin() && game.required_ios != 0) {
        std::string why;
        const int pick = gx_pick_cios(game.id, static_cast<int>(game.required_ios), d2x_slots(),
                                      reads_sd, why);
        if (pick && std::find(order.begin(), order.end(), pick) == order.end()) {
            logf("cIOS: %s asks for IOS%u; IOS%d %s (USB Loader GX's choice%s%s)\n", game.id.c_str(),
                 static_cast<unsigned>(game.required_ios), pick, order.empty() ? "first" : "next", why.empty() ? "" : ": ",
                 why.c_str());
            order.push_back(pick);
        } else if (!why.empty()) {
            logf("cIOS: %s\n", why.c_str());
        }
    }
    for (int slot : {249, 250, 251}) {
        if (std::find(order.begin(), order.end(), slot) == order.end()) order.push_back(slot);
    }
    if (game_uses_usb_keyboard(game.id)) {
        // A base-58 d2x has no keyboard driver: a tester's City Folk ran on
        // IOS251 after IOS249 (base 56) did not start the drive, and took
        // no keyboard (2610-412).
        order = keyboard_slots_first(order, d2x_slots(), reads_sd);
        std::string list;
        for (int slot : order) list += (list.empty() ? "" : ", ") + std::to_string(slot);
        logf("cIOS: %s reads a USB keyboard, which d2x bases 57-59 have no driver for: preferred slots %s\n",
             game.id.c_str(), list.c_str());
    }
    // Adapter, per-game, conventional and keyboard choices keep their
    // precedence. Only the remaining known d2x slots extend that order.
    if (!running_in_dolphin()) {
        order = append_d2x_fallbacks(order, d2x_slots(), game.required_ios,
                                     reads_sd);
    }
    return order;
}

std::vector<int> channel_cios_order(const ImageGame& game, const std::string& emu_nand) {
    return riftwii::channel_cios_order(emu_nand, image_cios_order(game, 0), d2x_slots());
}

bool wait_for_usb_drive(int seconds) {
    USB_Initialize();
    static usb_device_entry devices[8] ATTRIBUTE_ALIGN(32);
    for (int tick = 0; tick <= seconds * 4; ++tick) {
        u8 listed = 0;
        if (USB_GetDeviceList(devices, 8, kUsbClassMassStorage, &listed) >= 0 && listed > 0) {
            if (tick > 0) logf("USB: a drive is listed after %d.%02d s\n", tick / 4, (tick % 4) * 25);
            return true;
        }
        if (tick == 0) logf("USB: no drive listed yet; waiting up to %d s\n", seconds);
        usleep(250000);
    }
    logf("USB: still no drive listed after %d s\n", seconds);
    return false;
}

// The slots the scans' "no cIOS" warning checks: the usual three, then
// every other slot holding a d2x a launch would accept, since
// image_cios_order now falls back to those too (append_d2x_fallbacks).
// Without them, a Wii whose only d2x sits in an unusual slot was told its
// image games could not boot. For the SD card's scan, only the extras
// an SD game falls back to (bases 56-60) count.
static CiosReadiness slot_readiness(bool sd_card) {
    std::vector<CiosSlotState> slots = {{249, slot_has_ticket(249)}, {250, slot_has_ticket(250)},
                                        {251, slot_has_ticket(251)}};
    for (const D2xSlot& d2x : d2x_slots()) {
        if (d2x.slot >= 249 && d2x.slot <= 251) continue;
        if (sd_card && !d2x_base_reads_sd(d2x.base)) continue;
        // Only a slot a launch would really use: activate_image_game skips
        // one without a launchable ticket.
        slots.push_back(CiosSlotState{d2x.slot, slot_has_ticket(d2x.slot)});
    }
    return cios_readiness(slots.data(), slots.size());
}

bool mount_usb_files(std::string& error) {
    if (!g_raw_mounted && !wait_for_usb_drive(5)) {
        error = "no USB drive answered before the menu font was needed";
        return false;
    }
    return ensure_usb(error);
}

void SetUsbSearchStop(bool (*stop)()) { g_usb_search_stop = stop; }
bool usb_search_stopped() { return g_usb_search_stopped; }

bool scan_usb_games(ImageCatalog& out, std::string& error, bool (*defer_listing)(), bool keep_open) {
    out = ImageCatalog{};
    out.device = ImageDevice::Usb;
    if (!keep_open || Settings().usb_games == "off") {
        // A rescan must retry partitions that failed earlier, including after
        // the player repairs the drive on a computer and plugs it back in.
        unmount_usb_games();
        // Close the drive picked last time and forget it, so the scan picks
        // from the drives plugged in now rather than retrying only that one.
        if (g_picked.open) picked_shutdown();
        g_picked.known = false;
    }
    // For setups that keep everything on the SD card: no USB drive is
    // looked for at all. The search waits up to 10 s for a drive to be
    // listed, and the GameCube adapter may start before the scan (StartScan
    // in rift_menu.cpp). No status either, so Home shows no "no USB
    // drive" problem for a drive that was never meant to be there.
    if (Settings().usb_games == "off") {
        release_usb_driver();
        // What an earlier look found out about a drive (a Wii U's own, an
        // unreadable one) no longer applies, so Home names none of it.
        g_usb_partition_failures.clear();
        g_usb_preferred_known = false;
        g_usb_wiiu_drive = false;
        g_usb_unreadable_devices.clear();
        ForgetWfsDrive();
        logf("USB: not looking for a drive (Settings: Games on a USB drive is off)\n");
        error.clear();
        return true;
    }
    const bool mounted = ensure_usb(error);
    // Kept even when nothing mounted: then every partition failed, and
    // Home and USB scan details still name them.
    out.partition_failures = g_usb_partition_failures;
    if (!mounted) return false;
    begin_image_cache_scan();
    if (defer_listing && defer_listing()) return true;
    if (g_usb_raw_disc) {
        out.games.push_back(g_usb_disc_game);
        apply_titles(out);
        out.status = "USB DVD drive: " + g_usb_disc_game.id;
        logf("%s\n", out.status.c_str());
        if (!running_in_dolphin()) {
            out.cios = slot_readiness(false);
        }
        error.clear();
        return true;
    }
    std::string failure;
    for (const WbfsPartition& partition : g_usb_wbfs) {
        if (defer_listing && defer_listing()) return true;
        const bool legacy = g_usb_volumes.empty() && &partition == &g_usb_wbfs.front();
        const std::string prefix = legacy ? "usb:/" : "usb" + std::to_string(partition.partition) + ":/";
        scan_wbfs(partition, prefix, out, failure, defer_listing);
    }
    if (!g_usb_volumes.empty()) {
        for (const std::string& prefix : usb_volume_roots()) {
            if (defer_listing && defer_listing()) return true;
            const ImageVolume* volume = find_image_volume(g_usb_volumes, prefix);
            const std::size_t before = out.games.size();
            walked_image_volume(prefix);
            scan_dir(*volume, prefix, ImageDevice::Usb, prefix + "wbfs", true, UsbImageFormat::Wbfs, out, failure, defer_listing);
            scan_dir(*volume, prefix, ImageDevice::Usb, prefix + "games", false, UsbImageFormat::Iso, out, failure, defer_listing);
            scan_own_folders(*volume, prefix.substr(0, prefix.size() - 2), ImageDevice::Usb, out, failure, defer_listing);
            logf("USB: read %s and found %u Wii image(s).\n", prefix.c_str(),
                 static_cast<unsigned>(out.games.size() - before));
        }
        if (defer_listing && defer_listing()) return true;
        ScanUsbGcImages(out.games, &out.ciso, defer_listing);
    }
    if (defer_listing && defer_listing()) return true;
    // Nothing but errors from a drive that was open before: it was unplugged
    // meanwhile, and what it held is not to be forgotten.
    if (keep_open && out.games.empty() && !failure.empty()) {
        begin_image_cache_scan();
        error = failure;
        return false;
    }
    finish_image_cache(ImageDevice::Usb);
    apply_titles(out);
    const std::string empty_drive = g_usb_volumes.empty() ? std::string("No Wii games on the WBFS drive") : std::string("No valid Wii images in wbfs or games on the USB partitions");
    const std::string unreadable = (g_usb_volumes.empty() ? "Cannot read the WBFS drive: " : "No valid USB images: ") + failure;
    out.status = out.games.empty() ? (failure.empty() ? empty_drive : unreadable) : "USB: " + std::to_string(out.games.size()) + " valid game(s)";
    logf("%s\n", out.status.c_str());
    // Dolphin has no cIOS slots by design; warning there would be noise.
    if (!running_in_dolphin()) {
        logf("USB: checking cIOS slots\n");
        check_saved_usb_cios(out);
        if (out.cios == CiosReadiness::Missing)
            logf("USB games cannot start because no candidate cIOS slot is installed. Install d2x cIOS using the setup guide.\n");
    }
    error.clear(); return true;
}

void check_saved_usb_cios(ImageCatalog& catalog) {
    if (running_in_dolphin()) return;
    // RVZ games and GameCube games launch through the SD card
    // (image_cios_order; gclaunch passes uses_sd), so a drive holding
    // only those counts only SD-capable extras. One WBFS or ISO Wii
    // game can use any base.
    bool every_game_reads_sd = !catalog.games.empty();
    for (const ImageGame& game : catalog.games) {
        if (!game.gamecube && game.format != UsbImageFormat::Rvz) every_game_reads_sd = false;
    }
    catalog.cios = slot_readiness(every_game_reads_sd);
}

void prepare_saved_game(ImageGame& game) {
    game.from_saved_list = true;
    game.format = UsbImageFormat::Iso;  // also a GameCube game's .gcm, and a patch
    const std::string name = game.path.substr(game.path.find_last_of('/') + 1);
    // As scan_wbfs names them. The partition is found once the drive opens.
    unsigned slot = 0;
    int used = 0;
    if (game.device == ImageDevice::Usb && std::sscanf(name.c_str(), "wbfs slot %u%n", &slot, &used) == 1 &&
        static_cast<std::size_t>(used) == name.size() && slot <= 0xFFFFu) {
        game.format = UsbImageFormat::Wbfs;
        game.wbfs_slot = static_cast<int>(slot);
        return;
    }
    UsbImageFormat format;
    if (catalog_image_format(name, UsbImageFormat::Wbfs, format)) game.format = format;
}

bool usb_is_raw_disc() {
    UsbLocked locked;
    return g_usb_raw_disc;
}

void place_saved_wbfs_games(ImageCatalog& catalog) {
    UsbLocked locked;
    for (ImageGame& game : catalog.games) {
        if (!game.from_saved_list || game.wbfs_slot < 0) continue;
        for (const WbfsPartition& partition : g_usb_wbfs) {
            // The names scan_usb_games gives the partitions.
            const bool legacy = g_usb_volumes.empty() && &partition == &g_usb_wbfs.front();
            const std::string device = legacy ? "usb:" : "usb" + std::to_string(partition.partition) + ":";
            if (usb_path_device(game.path) == device) game.wbfs_partition_lba = partition.lba;
        }
    }
}

bool open_saved_usb_games(ImageCatalog& catalog, std::string& error) {
    std::vector<ImageGame> games = std::move(catalog.games);
    // Everything a scan does before its first folder, and nothing after.
    const bool ok = scan_usb_games(catalog, error, [] { return true; });
    catalog.games = std::move(games);
    if (ok) place_saved_wbfs_games(catalog);
    check_saved_usb_cios(catalog);
    logf("USB: %s; its %u game(s) are from the saved list\n", ok ? "the drive is open" : "the drive could not be opened",
         static_cast<unsigned>(catalog.games.size()));
    return ok;
}

std::uint64_t usb_sector0_hash(const std::uint8_t* sector, std::size_t bytes) {
    std::uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (std::size_t i = 0; i < bytes && i < 512; ++i) h = (h ^ sector[i]) * 1099511628211ull;
    return h;
}

bool usb_only_wiiu_drive() { return g_usb_wiiu_drive; }
const std::string& usb_unreadable_devices() { return g_usb_unreadable_devices; }
UsbReadFailure usb_read_failure() { return g_usb_read_failure; }

bool usb_picked_drive(std::uint32_t& sector_bytes, std::uint64_t& sector0_hash) {
    if (!g_picked.known) return false;
    sector_bytes = g_picked.sector_bytes;
    sector0_hash = g_picked.sector0_hash;
    return true;
}

std::vector<std::string> usb_wanted_folders() {
    std::vector<std::string> wanted = game_folders_on(Settings(), "usb");
    const std::vector<std::string>& defaults = default_wanted_folders();
    wanted.insert(wanted.end(), defaults.begin(), defaults.end());
    return wanted;
}

bool open_saved_sd_games(ImageCatalog& catalog, std::string& error) {
    catalog.device = ImageDevice::Sd;
    if (Settings().sd_games == "off") {
        catalog = ImageCatalog{};
        catalog.device = ImageDevice::Sd;
        error.clear();
        return true;
    }
    logf("SD: not looking for games (Settings: Look for games at start is off); its %u game(s) are from the saved list\n",
         static_cast<unsigned>(catalog.games.size()));
    if (!libogc_sd_inserted()) { error = "no SD card is inserted"; return false; }
    if (!mount_image_volume(&sd_read, g_sd_volume, error)) { error = "SD has no readable FAT32 or NTFS volume: " + error; return false; }
    if (!running_in_dolphin()) {
        catalog.cios = slot_readiness(true);
    }
    error.clear();
    return true;
}

bool scan_sd_games(ImageCatalog& out, std::string& error, bool (*stop)()) {
    out = ImageCatalog{}; out.device = ImageDevice::Sd;
    // For setups that keep every game on a USB drive: the card still serves packs,
    // themes, saves and logs, only the image scan is skipped. No status either, so
    // Home shows no "no games" problem for a card that was never meant to have any.
    if (Settings().sd_games == "off") {
        logf("SD: not looking for games there (Settings: Games on the SD card is off)\n");
        error.clear();
        return true;
    }
    logf("SD: scanning for images\n");
    if (!libogc_sd_inserted()) { error = "no SD card is inserted"; return false; }
    if (!mount_image_volume(&sd_read, g_sd_volume, error)) { error = "SD has no readable FAT32 or NTFS volume: " + error; return false; }
    begin_image_cache_scan();
    walked_image_volume("sd:/");
    std::string failure;
    scan_dir(*g_sd_volume, "sd:/", ImageDevice::Sd, "sd:/wbfs", true, UsbImageFormat::Wbfs, out, failure, stop);
    scan_dir(*g_sd_volume, "sd:/", ImageDevice::Sd, "sd:/games", false, UsbImageFormat::Iso, out, failure, stop);
    scan_own_folders(*g_sd_volume, "sd", ImageDevice::Sd, out, failure, stop);
    // Stopped: the images not reached yet are not gone from the cache.
    if (stop && stop()) return true;
    ScanGcImages(out.games, &out.ciso, g_sd_volume.get(), stop);
    if (stop && stop()) return true;
    finish_image_cache(ImageDevice::Sd);
    apply_titles(out);
    out.status = out.games.empty() ? (failure.empty() ? "No valid Wii images under sd:/wbfs or sd:/games" : "No valid SD images: " + failure) : "SD: " + std::to_string(out.games.size()) + " valid game(s)";
    logf("%s\n", out.status.c_str());
    if (!running_in_dolphin()) {
        logf("SD: checking cIOS slots\n");
        out.cios = slot_readiness(true);
        if (out.cios == CiosReadiness::Missing)
            logf("SD games cannot start because no candidate cIOS slot is installed. Install d2x cIOS using the setup guide.\n");
    }
    error.clear(); return true;
}
void unmount_usb_games() {
    UsbLocked locked;
    if (g_libfat_mounted) fatUnmount("usb:");
    g_libfat_mounted = false;
    g_raw_mounted = false;
    ++g_usb_mount_generation;
    g_usb_volumes.clear();
    g_usb_wbfs.clear();
    g_usb_raw_disc = false;
}
void release_usb_driver() {
    unmount_usb_games();
    if (g_picked.open) picked_shutdown();
    else if (g_usb_started) __io_usbstorage.shutdown();
    g_usb_started = false;
}
#ifdef RIFTWII_TEST_BUILD
bool read_usb_sectors(std::uint32_t sector, std::uint32_t count, std::uint8_t* out) {
    return g_raw_mounted && !g_usb_raw_disc && __io_usbstorage_sector_size == 512 && usb_read(sector, count, out);
}
#endif

namespace {
// Everything the menu has open in IOS, let go of for a reload into a cIOS
// (the log is closed by now), the heap checked after each step: a tester's
// Wii U had it damaged across this sequence and the reload, and only the
// first step that breaks it says which (reload_ios closes the network, the
// adapter, d2x's USB device and the NAND again; they are no-ops by then).
// "" when every step left it whole.
std::string release_for_reload() {
    std::string note;
    const auto step = [&note](const char* after) {
        std::string problem;
        if (note.empty() && !mem::HeapIntact(problem)) note = std::string("broken after ") + after + ": " + problem;
    };
    // Already broken before any of it (in the menu): said so, not blamed
    // on the first step.
    {
        std::string problem;
        if (!mem::HeapIntact(problem)) note = "already broken before releasing anything: " + problem;
    }
    release_wii_remotes();
    step("releasing the Wii Remotes");
    fatUnmount("sd:");
    libogc_sd_stop();
    g_sd_back = false;
    step("closing the SD card");
    UsbInputStop();
    step("stopping the USB keyboard, mouse and pen tablet");
    release_usb_driver();
    step("closing the USB drive");
    di::close();
    step("closing the disc drive");
    NetStop();
    step("stopping the network");
    GcAdapterStop();
    step("stopping the GameCube adapter");
    ums::Forget();
    step("closing d2x's USB device");
    NandCloseAll();
    step("closing the NAND");
    return note;
}

// After the reload, the log open again: what release_for_reload found, and
// the heap as the new IOS left it.
void log_release_heap(const std::string& before_reload) {
    std::string after;
    if (!before_reload.empty()) logf("Heap across the reload: %s\n", before_reload.c_str());
    else if (!mem::HeapIntact(after)) logf("Heap across the reload: whole after releasing, broken by the reload itself: %s\n", after.c_str());
}

// A d2x USB request that never answered stays outstanding for the rest of
// this run (ums::Stuck), and an IOS reload with it outstanding may hang.
// A later launch in the same run (none after A on the failure screen,
// which restarts RiftWii with fresh memory, but any other way back) fails
// at once with the same reason instead of reloading.
bool refuse_reload_while_stuck(std::string& error) {
    if (!ums::Stuck()) return false;
    logf("USB (d2x): an earlier d2x request never answered; not reloading IOS again this run\n");
    error = d2x_usb_unreadable_error(kD2xStuckReason);
    return true;
}
}  // namespace

bool activate_disc_cios(int cios_slot, const char* log_path, std::string& error, const char* purpose) {
    if (refuse_reload_while_stuck(error)) return false;
    const int slots[] = {cios_slot ? cios_slot : 249, cios_slot ? 0 : 250, cios_slot ? 0 : 251};
    std::string skipped;
    for (int slot : slots) {
        if (!slot) continue;
        std::string why;
        // Vetted while this IOS still runs, as for USB games.
        if (!running_in_dolphin() && !slot_title_is_launchable(slot, why)) {
            logf("Disc: skipping IOS%d (%s)\n", slot, why.c_str());
            skipped += (skipped.empty() ? "" : ", ") + std::string("IOS") + std::to_string(slot) + ": " + why;
            continue;
        }
        logf("Disc: reload IOS%d for %s; releasing Wii Remotes, USB, SD and DI\n", slot, purpose);
        mem::CheckHeap("before the cIOS reload");
        LaunchMusicPauseForReload("the disc's cIOS is loaded next");
        LogClose();
        const std::string released = release_for_reload();
        const ReloadResult r = reload_ios(slot, error, true);
        if (r == ReloadResult::Terminal) return false;
        g_sd_back = fatMountSimple("sd", sd_interface());
        if (g_sd_back && log_path) LogOpen(log_path, true);
        log_release_heap(released);
        if (r == ReloadResult::NotInstalled || r == ReloadResult::Failed) {
            logf("Disc: IOS%d: %s\n", slot, error.c_str());
            skipped += (skipped.empty() ? "" : ", ") + std::string("IOS") + std::to_string(slot) + ": " + error;
            continue;
        }
        logf("Disc: reloaded IOS%d rev %d (%s)\n", IOS_GetVersion(), IOS_GetRevision(), last_reload_detail().c_str());
        error.clear();
        return true;
    }
    error = std::string(purpose) + " needs a d2x cIOS (249, 250 or 251), and none could be started" +
            (skipped.empty() ? std::string() : " (" + skipped + ")");
    return false;
}

namespace {
// Before d2x gets the list: the list, what d2x's own USB device sees of
// the drive, and the game's first sector read through it. Some drives
// (a USB 3 HDD on a Wii U) left d2x's first read of the game hanging
// forever after the reload to the cIOS unless something had read the
// drive through d2x first; this read does, and waits for a drive that is
// slow to answer (up to 20 s).
// If the drive never answers, try the next slot rather than let the game
// hang on its first read. Another d2x base may reach that USB port.
constexpr int kD2xDriveWaitSeconds = 20;
// How long a launch from the SD card waits for d2x's SD device to appear
// after the reload into the cIOS (d2x_sd_open_waiting). On a vWii it should
// be there before the reload's own 400 ms wait ends (not yet seen in a
// console log); 2 s leaves a slow console room.
constexpr int kD2xSdWaitMs = 2000;

// Set by the activations below when d2x could not read the game's drive.
bool g_d2x_usb_drive_failed = false;

bool check_d2x_usb_drive(const ImageGame& game, int cios_slot, std::string& error) {
    const D2xFragmentList& list = game.fragments;
    logf("USB: %u fragment(s), %u disc sectors\n", static_cast<unsigned>(list.entries.size()),
         static_cast<unsigned>(list.size));
    for (std::size_t i = 0; i < list.entries.size() && i < 4; ++i) {
        const D2xFragment& f = list.entries[i];
        logf("USB: fragment %u: disc sector %u, %u sectors, at drive sector %u\n", static_cast<unsigned>(i),
             static_cast<unsigned>(f.offset), static_cast<unsigned>(f.count), static_cast<unsigned>(f.sector));
    }
    if (list.entries.empty()) return true;  // nothing to read; d2x's own probe judges it
    // One sector of any size, kept after Home's scan stack (wii/core/mem1tail.c).
    auto& first = riftwii_usb_check_bounce;
    const std::uint32_t first_sector = list.entries[0].sector;
    bool read = false;
    std::string last_why;
    // A deadline, not a count of tries: one try can take up to the device
    // calls' own time limit (umsdev.cpp) and still return an error. No new
    // try starts past it; one already started runs to its end.
    const u64 wait_started = gettime();
    const auto waited_long_enough = [&] {
        return ticks_to_millisecs(gettime() - wait_started) >= static_cast<u64>(kD2xDriveWaitSeconds) * 1000;
    };
    const bool usb_dvd_disc = game.path == "usb:/";  // open_usb_raw_disc's game
    for (int attempt = 1; !read; ++attempt) {
        if (attempt > 1 && waited_long_enough()) break;
        // The bar sits at "Opening the game image" meanwhile: say why.
        char stage[64];
        std::snprintf(stage, sizeof(stage), "Waiting for the USB drive (d2x, IOS%d, try %d)", cios_slot, attempt);
        ProgressStage(stage, 3);
        // Logged before each call (logf writes it to the card at once): a
        // console that freezes inside one shows which in boot.log.
        logf("USB (d2x): opening the drive through d2x (IOS%d, try %d)\n", cios_slot, attempt);
        std::string why;
        if (!ums::Open(why)) {
            logf("USB (d2x): %s\n", why.c_str());
            last_why = why;
        } else if (ums::SectorBytes() != kUsbSectorBytes && !usb_dvd_disc) {
            // A game file's map is counted in 512-byte sectors, as the
            // GameCube and RVZ launches already check: checked before the
            // first read, which would ask for the wrong sector on another
            // drive. A Wii disc in a USB DVD drive is mapped in the drive's
            // own 2048-byte sectors (open_usb_raw_disc), so it passes.
            logf("USB (d2x): the drive has %u-byte sectors, and d2x reads only 512-byte ones, so the game is not "
                 "started\n",
                 static_cast<unsigned>(ums::SectorBytes()));
            error = d2x_sector_size_problem(ums::SectorBytes(), "Wii games");
            g_d2x_usb_drive_failed = true;
            return false;
        } else {
            logf("USB (d2x): reading drive sector %u, the game's first (try %d)\n",
                 static_cast<unsigned>(first_sector), attempt);
            read = ums::Read(first_sector, 1, first);
            if (!read) {
                logf("USB (d2x): that read failed (try %d)\n", attempt);
                last_why = "the game's first sector (" + std::to_string(first_sector) + ") could not be read";
            }
        }
        if (ums::Stuck()) {
            // The call cannot be cancelled: no more tries, and no other
            // slot (the launch loop stops on ums::Stuck too).
            last_why = kD2xStuckReason;
            break;
        }
        if (!read) {
            ums::Forget();  // opened again from scratch on the next try
            if (waited_long_enough()) break;
            usleep(1000000);
        }
    }
    ProgressStage("Opening the game image", 3);
    if (!read && ums::Stuck()) {
        logf("USB (d2x): d2x stopped answering, so the game is not started and no other cIOS slot is tried\n");
        error = d2x_usb_unreadable_error(last_why);
        g_d2x_usb_drive_failed = true;
        return false;
    }
    if (!read) {
        logf("USB (d2x): the drive did not answer in %d s, so the game is not started (it would crash at its "
             "first disc read)\n",
             kD2xDriveWaitSeconds);
        error = d2x_usb_unreadable_error(last_why);
        g_d2x_usb_drive_failed = true;
        return false;
    }
    char id[7];
    for (int i = 0; i < 6; ++i) id[i] = first[i] >= 0x20 && first[i] < 0x7F ? static_cast<char>(first[i]) : '.';
    id[6] = 0;
    logf("USB (d2x): The first game sector starts with \"%s\" (%02x %02x %02x %02x); the drive check took %u ms.\n",
         id, first[0], first[1], first[2], first[3], static_cast<unsigned>(ticks_to_millisecs(gettime() - wait_started)));
    if (!d2x_first_sector_is_game(first, ums::SectorBytes(), list.entries[0].offset, game.id)) {
        logf("USB (d2x): that is not %s, so d2x reads another drive than the menu listed the game from; the game "
             "is not started\n",
             game.id.c_str());
        error = d2x_usb_other_drive_error();
        g_d2x_usb_drive_failed = true;
        return false;
    }
    // The check above reads only the game's first sector. Reading its
    // last one too (the end of the piece d2x maps last on the disc) shows
    // in boot.log whether the drive answers as well at the far end of the
    // file (#674: a game that stalled once it was running, after a normal
    // launch). A failed read is only logged; a d2x that stops answering
    // stops the launch, as the game would hang on that read too.
    const D2xFragment& end_piece = list.entries.back();
    const std::uint64_t last_sector = static_cast<std::uint64_t>(end_piece.sector) + end_piece.count - 1;
    if (end_piece.count > 0 && last_sector != first_sector) {
        const u64 tail_started = gettime();
        const bool tail_ok = ums::Read(last_sector, 1, first);
        logf("USB (d2x): The game's last sector (drive sector %llu) %s in %u ms.\n",
             static_cast<unsigned long long>(last_sector), tail_ok ? "read fine" : "could not be read",
             static_cast<unsigned>(ticks_to_millisecs(gettime() - tail_started)));
        if (ums::Stuck()) {
            logf("USB (d2x): d2x stopped answering while reading the game's last sector, so the game is not "
                 "started\n");
            error = d2x_usb_unreadable_error(kD2xStuckReason);
            g_d2x_usb_drive_failed = true;
            return false;
        }
    }
    return true;
}
}  // namespace

bool d2x_usb_drive_failed() { return g_d2x_usb_drive_failed; }

namespace {
// Check while IPC, SD and USB still work: after teardown a failed start
// cannot be reported or recovered. A null device denotes GameCube USB.
bool check_reload_slot(int cios_slot, const char* device, std::string& error) {
    g_d2x_usb_drive_failed = refuse_reload_while_stuck(error);
    if (g_d2x_usb_drive_failed) return false;
    if (cios_slot < 3 || cios_slot > 255) {
        error = "cIOS slot must be 3..255";
        return false;
    }
    // Dolphin has no cIOS slots and reload_ios() special-cases it there.
    if (running_in_dolphin()) return true;
    std::string why;
    if (!slot_title_is_launchable(cios_slot, why)) {
        const std::string need = device ? std::string(device) + " boot needs" : "GameCube games on a USB drive need";
        error = "IOS slot " + std::to_string(cios_slot) + ": " + why + "; " + need +
                " d2x (v11 beta3 is the latest) in 249, 250 or 251";
    } else if (!d2x_slot_allowed(cios_slot, why)) {
        error = why;
    } else {
        return true;
    }
    logf("%s: skipping IOS%d (%s)\n", device ? device : "GameCube (USB)", cios_slot, why.c_str());
    return false;
}

bool check_reload_revision(int cios_slot, s32 revision, std::string& error) {
    if (revision < 0 || !cios_revision_is_stub(static_cast<std::uint32_t>(revision))) return true;
    error = "IOS slot " + std::to_string(cios_slot) +
            " holds a stub, not a cIOS: install d2x (v11 beta3 is the latest) in 249, 250 or 251";
    return false;
}

bool check_reload_heap(int cios_slot, std::string& error) {
    if (mem::CheckHeap("after the cIOS reload")) return true;
    error = "RiftWii's memory was damaged during the reload into IOS" + std::to_string(cios_slot) +
            " (the details are in boot.log)";
    return false;
}
}  // namespace

bool activate_gamecube_usb(const std::uint8_t* first_bytes, std::uint64_t first_sector, int cios_slot,
                           const char* log_path, std::string& error) {
    if (!check_reload_slot(cios_slot, nullptr, error)) return false;
    // The game keeps this cIOS: its loader reads the image through d2x's
    // USB device while it runs, as the resident runtime does for a Wii RVZ
    // on the drive (libogc's USB driver only works under IOS 58).
    logf("GameCube (USB): reload IOS%d for d2x's USB device; releasing Wii Remotes, USB, SD and DI\n", cios_slot);
    LaunchMusicPauseForReload("the game's cIOS is loaded next");
    LogClose();
    const std::string released = release_for_reload();
    const ReloadResult r = reload_ios(cios_slot, error, true);
    if (r == ReloadResult::Terminal) return false;
    if (r == ReloadResult::NotInstalled || r == ReloadResult::Failed) return post_reload_failure(log_path, error);
    const s32 running = IOS_GetVersion();
    const s32 revision = IOS_GetRevision();
    g_sd_back = fatMountSimple("sd", sd_interface());
    if (g_sd_back) {
        if (log_path) LogOpen(log_path, true);
        else LogReopen();  // the log the launch was writing
    }
    log_release_heap(released);
    logf("GameCube (USB): reloaded IOS%d rev %d for slot %d (%s)\n", running, revision, cios_slot,
         last_reload_detail().c_str());
    if (!check_reload_revision(cios_slot, revision, error)) return post_reload_failure(log_path, error);
    if (!g_sd_back) {
        error = "the SD card could not be mounted again after the reload into IOS" + std::to_string(cios_slot) +
                " (GameCube games keep their memory cards there)";
        return post_reload_failure(log_path, error);
    }
    if (!check_reload_heap(cios_slot, error)) return post_reload_failure(log_path, error);
    if (!debug_off("musicresume")) LaunchMusicResumeAfterReload();
    // Some drives take a while to start after the reload (OpenWaiting).
    char stage[64];
    std::snprintf(stage, sizeof(stage), "Waiting for the USB drive (d2x, IOS%d)", cios_slot);
    ProgressStage(stage, 3);
    // Logged before each call: a console that freezes inside one shows
    // which in boot.log.
    logf("GameCube (USB): opening the drive through d2x (IOS%d)\n", cios_slot);
    const bool opened = ums::OpenWaiting(error, kD2xDriveWaitSeconds);
    ProgressStage("Getting the game ready", 3);  // a GameCube launch has no stage of its own here
    if (!opened) {
        logf("GameCube (USB): d2x did not start the drive (%s)\n", error.c_str());
        error = d2x_usb_unreadable_error(error);
        g_d2x_usb_drive_failed = true;
        return post_reload_failure(log_path, error);
    }
    if (ums::SectorBytes() != kUsbSectorBytes) {
        error = d2x_sector_size_problem(ums::SectorBytes(), "GameCube games");
        return post_reload_failure(log_path, error);
    }
    std::uint8_t first[kUsbSectorBytes];
    logf("GameCube (USB): reading drive sector %llu, the game's first\n", static_cast<unsigned long long>(first_sector));
    if (!ums::Read(first_sector, 1, first)) {
        logf("GameCube (USB): d2x could not read the game's first sector (%llu)\n",
             static_cast<unsigned long long>(first_sector));
        error = d2x_usb_unreadable_error(ums::Stuck() ? std::string(kD2xStuckReason)
                                                      : "the game's first sector (" + std::to_string(first_sector) +
                                                            ") could not be read");
        g_d2x_usb_drive_failed = true;
        return post_reload_failure(log_path, error);
    }
    if (std::memcmp(first, first_bytes, 32) != 0) {
        logf("GameCube (USB): the first sector d2x read is not the game's, so d2x reads another drive\n");
        error = d2x_usb_other_drive_error();
        g_d2x_usb_drive_failed = true;
        return post_reload_failure(log_path, error);
    }
    logf("GameCube (USB): d2x's /dev/usb2 (fd %d) reads the game's first sector %llu\n", ums::Fd(),
         static_cast<unsigned long long>(first_sector));
    return true;
}

bool prepare_image_launch(const ImageGame& game, D2xFragmentList& rvz_map, std::string& error) {
    if (!game.checked) {
        error = "internal: the game was not opened before launch";
        return false;
    }
    if (game.format != UsbImageFormat::Rvz) return true;
    return prepare_rvz_launch(game, rvz_map, error);
}

#ifdef RIFTWII_TEST_BUILD
namespace {

// As rvz_resident_options writes it, but before the game's partition was opened.
bool write_rvz_group_table(std::string& error) {
    const RvzRawSource raw(*g_rvz);
    std::vector<PartitionEntry> partitions;
    PartitionEntry partition;
    PartitionHeader header;
    if (!read_partition_table(raw, partitions, error)) return false;
    if (!find_game_partition(partitions, partition)) {
        error = "the disc has no game partition";
        return false;
    }
    if (!read_partition_header(raw, partition.offset, header, error)) return false;
    const std::size_t index = g_rvz->partition_at(header.data_offset);
    if (index == SIZE_MAX) {
        error = "it has no data for the game's partition";
        return false;
    }
    RvzRuntimeTable table;
    if (!g_rvz->runtime_table(index, table, error)) return false;
    const std::string id(reinterpret_cast<const char*>(g_rvz->head().disc_header.data()), 6);
    const std::string path = std::string(kRvzStubDir) + "/" + id + ".groups";
    if (!write_if_changed(path, table.entries, error)) return false;
    logf("RVZ: %u groups in %s, written before RiftWii's piece in IOS has the card\n", table.group_count, path.c_str());
    return true;
}

}  // namespace

bool prepare_piece_image(const ImageGame& game, D2xFragmentList& rvz_map, std::string& error) {
    const bool usb = game.device == ImageDevice::Usb;
    if (usb && game.format == UsbImageFormat::Rvz && !mount_usb_files(error)) return false;
    if (!prepare_image_launch(game, rvz_map, error)) return false;
    if (game.format != UsbImageFormat::Rvz) return true;
    UsbLocked locked;
    bool written = open_game_rvz_reads(
        game, usb ? find_image_volume(g_usb_volumes, game.path) : g_sd_volume.get(), error);
    // The launch would find this only once the piece has the card (install_resident).
    if (written && g_rvz_volume_file.fragments.size() > RT_RVZ_MAX_EXTENTS) {
        const std::string where = usb ? "the drive" : "the card";
        error = "the file is in " + std::to_string(g_rvz_volume_file.fragments.size()) + " pieces on " + where +
                " (at most " + std::to_string(RT_RVZ_MAX_EXTENTS) + "); copy it to " + where + " again";
        written = false;
    }
    written = written && write_rvz_group_table(error);
    close_rvz_reads();
    if (!written) error = "RVZ: " + error;
    return written;
}

bool open_piece_image(const ImageGame& game, std::string& error) {
    if (game.format != UsbImageFormat::Rvz) return true;
    const ImageVolume* volume = nullptr;
    if (game.device == ImageDevice::Usb) {
        // The drive as the piece shares it, which has the names of d2x's.
        if (!ums::Open(error) ||
            !mount_image_volumes(&d2x_usb_block_read, g_rvz_usb_volumes, error, usb_wanted_folders(), nullptr,
                                 g_usb_preferred_known ? &g_usb_preferred_lba : nullptr)) {
            error = "the USB drive could not be read through RiftWii's piece: " + error;
            return false;
        }
        volume = find_image_volume(g_rvz_usb_volumes, game.path);
    } else {
        if (!g_sd_volume && !mount_image_volume(&sd_read, g_sd_volume, error)) return false;
        volume = g_sd_volume.get();
    }
    if (open_game_rvz_reads(game, volume, error) && same_file_as_stub(error)) return true;
    close_rvz_reads();
    return false;
}

void close_piece_image() {
    close_rvz_reads();
    g_rvz_usb_volumes.clear();
}

bool piece_game_files(const ImageGame& game, std::vector<Fragment>& out, std::string& error) {
    out.clear();
    const std::string prefix = "sd:/";
    const std::size_t slash = game.path.find_last_of('/');
    if (game.device != ImageDevice::Sd || game.share || game.path.compare(0, prefix.size(), prefix) != 0 ||
        slash < prefix.size()) {
        error = "this is not a game in a folder of the SD card";
        return false;
    }
    std::unique_ptr<ImageVolume> volume;
    if (!mount_image_volume(&sd_read, volume, error)) return false;
    std::vector<VolumeEntry> entries;
    std::vector<std::string> siblings, paths;
    if (!volume->list(game.path.substr(prefix.size() - 1, slash - (prefix.size() - 1)), entries, error)) return false;
    for (const VolumeEntry& entry : entries) siblings.push_back(entry.name);
    if (!piece_game_paths(game.path, game.format, game.id, kRvzStubDir, siblings, paths, error)) return false;
    UsbImage image;
    for (const std::string& path : paths)
        if (!add_piece(*volume, prefix, path, image, error)) return false;
    for (const UsbImagePiece& piece : image.pieces) {
        const std::vector<Fragment>& places = piece.file.fragments;
        out.insert(out.end(), places.begin(), places.end());
        logf("SD: %s is in %u fragments\n", piece.path.c_str(), static_cast<unsigned>(places.size()));
    }
    return true;
}
#endif

bool activate_image_game(const ImageGame& game, const D2xFragmentList& rvz_map, int cios_slot, void*& storage,
                         std::size_t& storage_bytes, const char* log_path, std::string& error,
                         bool block_ios_reload) {
    if (!check_reload_slot(cios_slot, device_name(game.device), error)) return false;
    const bool rvz = game.format == UsbImageFormat::Rvz;
    if (block_ios_reload && rvz) {
        // RiftWii's own resident code reads an RVZ; d2x only has its stub.
        error = "an RVZ game can't be kept as the disc for another program: use an ISO or WBFS";
        return false;
    }
    const D2xFragmentList& disc_map = rvz ? rvz_map : game.fragments;
    std::vector<std::uint8_t> bytes; if (!disc_map.encode(bytes,error)) return false;
    const std::size_t padded = (bytes.size()+31)&~std::size_t(31); void* allocated=memalign(32,padded);
    if (!allocated) { error="out of memory for d2x fragment list"; return false; }
    std::memset(allocated,0,padded); std::memcpy(allocated,bytes.data(),bytes.size());
    if (storage) free(storage);
    storage=allocated;
    storage_bytes=padded;
    // IOS reload makes every libfat descriptor stale. Release everything
    // that talks to the running IOS first, as other loaders do before
    // IOS_ReloadIOS: the Wii Remote stack (Bluetooth IPC in flight across a
    // reload can keep the new IOS from coming up), USB storage, SD and DI.
    // d2x then owns the image device and SD is mounted again for XML/saves.
    logf("%s: reload IOS%d (fragment list %u bytes); releasing Wii Remotes, USB, SD and DI\n",
         device_name(game.device), cios_slot, static_cast<unsigned>(bytes.size()));
    // A Homebrew Channel app run in place of the game (CTGP) may ask for
    // hardware access, which an IOS reload ends: the running IOS's ES is
    // told to leave it on for the cIOS.
    if (block_ios_reload) keep_hardware_access(device_name(game.device));
    LaunchMusicPauseForReload("the game's cIOS is loaded next");
    LogClose();
    const std::string released = release_for_reload();
    const PadPairings pads_before = ReadPadPairings();
    const ReloadResult r=reload_ios(cios_slot,error,true);
    if (r == ReloadResult::Terminal) return false;
    if (r==ReloadResult::NotInstalled || r==ReloadResult::Failed) return post_reload_failure(log_path, error);
    const s32 running = IOS_GetVersion();
    const s32 revision = IOS_GetRevision();
    // The log is closed across the reload. Bring the card back first so
    // every later step, and any failure, lands in boot.log. A game on the
    // SD card is read by d2x through its own SD device, which must then be
    // the card's only driver: the loader uses it too (d2xsd.hpp).
    // An RVZ game's disc is its stub, on the card (prepare_rvz_launch).
    const ImageDevice disc_device = rvz ? ImageDevice::Sd : game.device;
    int d2x_sd_wait_ms = 0;
    bool d2x_sd_appeared = false;
    if (disc_device == ImageDevice::Sd) {
        use_d2x_sd(true);
        // d2x's SD device can still be starting: wait for it here, so the
        // card (and the log on it) comes back and d2x has started the card
        // before the disc map is sent. A device that never appears fails
        // the remount below as before, with d2x's answer in the error.
        std::string ignored;
        d2x_sd_appeared = d2x_sd_open_waiting(ignored, kD2xSdWaitMs, d2x_sd_wait_ms);
    }
    g_sd_back = fatMountSimple("sd", sd_interface());
    if (g_sd_back && log_path) LogOpen(log_path, true);
    log_release_heap(released);
    logf("%s: reloaded IOS%d rev %d for slot %d (%s)\n", device_name(game.device), running, revision, cios_slot,
         last_reload_detail().c_str());
    if (d2x_sd_appeared) {
        logf("%s: d2x's SD device was ready %d ms after the reload had finished\n", device_name(game.device),
             d2x_sd_wait_ms);
    }
    {
        // fakemote writes its pairings when its IOS starts; entries that
        // appear across this reload prove it is in this slot.
        const PadPairings pads = ReadPadPairings();
        logf("%s: %s%s\n", device_name(game.device), DescribePadPairings(pads).c_str(),
             pads.fake > pads_before.fake ? ", added by this IOS just now (fakemote, ProMote or PadMote is in it)" : "");
    }
    if (!check_reload_revision(cios_slot, revision, error)) return post_reload_failure(log_path, error);
    if (!di::open(error)) { error = "after cIOS reload: " + error; return post_reload_failure(log_path, error); }
    std::uint32_t mode=0;
    logf("%s: d2x probe\n", device_name(game.device));
    if (!di::probe_d2x(mode,error)) {
        error = "IOS" + std::to_string(cios_slot) + " is not a d2x cIOS: " + error +
                "; " + std::string(device_name(game.device)) + " boot needs d2x (v11 beta3 is the latest) in 249, 250 or 251";
        return post_reload_failure(log_path, error);
    }
    const std::uint32_t device = disc_device == ImageDevice::Usb ? 1 : 2;
    if (!check_reload_heap(cios_slot, error)) return post_reload_failure(log_path, error);
    // The cIOS is up and the heap whole: the menu's music again for the
    // rest of the launch (debug_off = musicresume keeps it quiet).
    if (!debug_off("musicresume")) LaunchMusicResumeAfterReload();
    if (disc_device == ImageDevice::Usb && !rvz && !check_d2x_usb_drive(game, cios_slot, error)) {
        return post_reload_failure(log_path, error);
    }
    std::uint32_t mapped_sectors = 0;
    unsigned short_runs = 0;
    for (const D2xFragment& fragment : disc_map.entries) {
        mapped_sectors += fragment.count;
        if (fragment.count <= 64) ++short_runs;
    }
    logf("%s: Sending d2x the disc map (F9) on %s: %u of %u sectors stored, in %u runs (%u at most 64 sectors).\n",
         device_name(game.device), device_name(disc_device), static_cast<unsigned>(mapped_sectors),
         static_cast<unsigned>(disc_map.size), static_cast<unsigned>(disc_map.entries.size()), short_runs);
    const u64 fragment_setup_started = gettime();
    if (!di::configure_frag(device,storage,static_cast<std::uint32_t>(bytes.size()),error)) { error = "d2x F9 fragment setup failed: " + error; return post_reload_failure(log_path, error); }
    logf("%s: d2x accepted the disc map after %u ms.\n", device_name(game.device),
         static_cast<unsigned>(ticks_to_millisecs(gettime() - fragment_setup_started)));
    // Existing physical probes reset the drive. Disable reset after F9 so
    // the following virtual probe cannot clear d2x's emulation state.
    logf("%s: d2x F6 reset-disable\n", device_name(game.device));
    if (!di::disable_reset(error)) { error = "d2x F6 reset-disable failed: " + error; return post_reload_failure(log_path, error); }
    {
        // Before the first partition probe: d2x hides its ES commands once
        // ES has identified the disc's title. For every game, as USB Loader
        // GX does by default: an IOS reload the game asks for lands in this
        // cIOS again instead of dropping d2x and the game image with it.
        // Required for a Homebrew Channel app run in place of the game
        // (CTGP reloads IOS itself); for a game, d2x without it still runs
        // most games.
        std::string why;
        if (di::set_ios_reload_block(true, static_cast<std::uint32_t>(running), why)) {
            logf("%s: d2x keeps IOS%d across the program's own IOS reloads\n", device_name(game.device), running);
            // The app's own reloads (into this cIOS again) go through this
            // IOS's ES: it is told the same.
            if (block_ios_reload) keep_hardware_access(device_name(game.device));
        } else if (block_ios_reload) {
            error = why;
            return post_reload_failure(log_path, error);
        } else {
            logf("%s: d2x does not keep IOS%d across the game's IOS reloads (%s)\n", device_name(game.device),
                 running, why.c_str());
        }
    }
    if (!g_sd_back) {
        error="d2x is configured but SD could not be remounted after IOS reload";
        // Through d2x's SD device: what it answered, as the log may not
        // have reopened to say it.
        const std::string& d2x_reason = d2x_sd_last_error();
        if (using_d2x_sd() && !d2x_reason.empty()) {
            error += " (" + d2x_reason + ")";
        }
        return post_reload_failure(log_path, error);
    }
    if (rvz && game.device == ImageDevice::Usb) {
        // The RVZ itself, through d2x's USB device from now on.
        logf("USB: d2x's /dev/usb2 for the RVZ\n");
        char stage[64];
        std::snprintf(stage, sizeof(stage), "Waiting for the USB drive (d2x, IOS%d)", cios_slot);
        ProgressStage(stage, 3);
        logf("USB: opening the drive through d2x for the RVZ (IOS%d)\n", cios_slot);
        bool ok = ums::OpenWaiting(error, kD2xDriveWaitSeconds);
        ProgressStage("Opening the game image", 3);
        if (!ok) {
            logf("USB: d2x did not start the drive (%s)\n", error.c_str());
            error = d2x_usb_unreadable_error(error);
            g_d2x_usb_drive_failed = true;
            return post_reload_failure(log_path, error);
        }
        if (ums::SectorBytes() != 512) {
            error = d2x_sector_size_problem(ums::SectorBytes(), "RVZ games");
            ok = false;
        }
        const std::uint64_t* preferred = g_usb_preferred_known ? &g_usb_preferred_lba : nullptr;
        if (!ok || !mount_image_volumes(&d2x_usb_block_read, g_rvz_usb_volumes, error, usb_wanted_folders(),
                                        nullptr, preferred)) {
            error = "USB drive after the cIOS reload: " + error;
            if (ums::Stuck()) {
                error = d2x_usb_unreadable_error(kD2xStuckReason);
                g_d2x_usb_drive_failed = true;
            }
            return post_reload_failure(log_path, error);
        }
    }
    if (rvz && !open_game_rvz_reads(game, game.device == ImageDevice::Usb ? find_image_volume(g_rvz_usb_volumes, game.path)
                                                                            : g_sd_volume.get(),
                                     error)) {
        if (ums::Stuck()) {
            error = d2x_usb_unreadable_error(kD2xStuckReason);
            g_d2x_usb_drive_failed = true;
        }
        return post_reload_failure(log_path, error);
    }
    if (rvz && !same_file_as_stub(error)) {
        close_rvz_reads();
        return post_reload_failure(log_path, error);
    }
    logf("%s: d2x ready\n", device_name(game.device));
    mem::CheckHeap("d2x ready");
    return true;
}

}  // namespace riftwii::wii

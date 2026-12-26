// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/usbdrive.hpp"

#include <array>
#include <cstring>
#include <iostream>
#include <vector>

using namespace riftwii;
using Reopened = MountedUsbDrive::Reopened;

namespace {
int failures = 0;
#define EXPECT(condition) do { if (!(condition)) { \
    std::cerr << "Failed at line " << __LINE__ << ": " #condition "\n"; \
    ++failures; } } while (0)

struct Drive {
    std::uint32_t sector_bytes;
    std::vector<std::uint8_t> data;
};

Drive make_drive(std::uint32_t sector_bytes, std::uint8_t fill) {
    return Drive{sector_bytes, std::vector<std::uint8_t>(sector_bytes * 16, fill)};
}

// A port a drive can be pulled out of, and a driver that opens whatever is
// in it when asked again, as libogc's does.
class Port final : public UsbDriveIo {
public:
    Drive* plugged = nullptr;
    Drive* open = nullptr;
    bool sector0_unreadable = false;
    int reads = 0;
    int writes = 0;
    int reopens = 0;
    int closes = 0;
    // The driver holds on to the connection from before an unplug: it says
    // the drive is back, but nothing can be read or written through it.
    bool old_connection = false;
    bool opening_fails = false;
    std::uint32_t bad_sector = UINT32_MAX;

    void swap(Drive* next) {
        open = nullptr;
        plugged = next;
    }
    // Unplugged, and `next` plugged in, with no read in between.
    void replug(Drive* next) {
        plugged = next;
        old_connection = true;
    }
    std::uint32_t sector_bytes() override { return open ? open->sector_bytes : 0; }
    bool read(std::uint32_t sector, std::uint32_t count, void* out) override {
        ++reads;
        if (!open || old_connection || sector == bad_sector || (sector == 0 && sector0_unreadable)) return false;
        std::memcpy(out, open->data.data() + sector * open->sector_bytes, count * open->sector_bytes);
        return true;
    }
    bool write(std::uint32_t sector, std::uint32_t count, const void* in) override {
        ++writes;
        if (!open || old_connection) return false;
        std::memcpy(open->data.data() + sector * open->sector_bytes, in, count * open->sector_bytes);
        return true;
    }
    bool reopen() override {
        ++reopens;
        if (old_connection) return true;
        open = plugged;
        return open != nullptr;
    }
    bool close_and_reopen() override {
        ++closes;
        old_connection = false;
        open = opening_fails ? nullptr : plugged;
        return open != nullptr;
    }
};

struct Mounted {
    Port port;
    MountedUsbDrive drive;
    std::array<std::uint8_t, MountedUsbDrive::kCheckBytes> check{};

    explicit Mounted(Drive& first) {
        port.swap(&first);
        port.reopen();
        drive.use_buffer(check.data());
        EXPECT(drive.remember(port));
        port.reopens = 0;
    }
};

void TestSameDriveComesBack() {
    Drive first = make_drive(512, 'a');
    Mounted m(first);
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::Gone;
    EXPECT(m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::No && m.port.reopens == 0);

    m.port.swap(&first);
    sector.fill(0);
    EXPECT(m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Same);
    EXPECT(m.port.closes == 0);
    EXPECT(sector[0] == 'a');
    EXPECT(m.drive.write(m.port, 5, 1, sector.data()));

    // Out for a while, then back: nothing to rescan for.
    m.port.swap(nullptr);
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Gone);
    m.port.swap(&first);
    EXPECT(m.drive.read(m.port, 5, 1, sector.data(), reopened));
}

void TestAnotherSectorSize() {
    Drive first = make_drive(512, 'a');
    Drive other = make_drive(4096, 'a');
    Mounted m(first);
    m.port.swap(&other);
    // Room for one 512-byte sector, and bytes behind it that must stay.
    std::array<std::uint8_t, 8192> buffer;
    buffer.fill(0xEE);
    Reopened reopened = Reopened::No;
    const int reads = m.port.reads;
    EXPECT(!m.drive.read(m.port, 1, 1, buffer.data(), reopened));
    EXPECT(reopened == Reopened::Different);
    EXPECT(m.port.reads == reads + 1);  // the failed one: nothing was read from the other drive
    for (std::uint8_t byte : buffer) EXPECT(byte == 0xEE);
}

void TestAnotherSectorZero() {
    Drive first = make_drive(512, 'a');
    Drive other = make_drive(512, 'b');
    Mounted m(first);
    m.port.swap(&other);
    std::array<std::uint8_t, 512> sector;
    sector.fill(0xEE);
    Reopened reopened = Reopened::No;
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Different);
    EXPECT(sector[0] == 0xEE);
    // Every later use is refused without asking the drive.
    const int reads = m.port.reads;
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::No);
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(!m.drive.same_drive_inserted(m.port, reopened));
    EXPECT(m.port.reads == reads && m.port.writes == 0);
    EXPECT(other.data[5 * 512] == 'b');
    // The next scan takes the drive as it is.
    m.port.reopen();
    EXPECT(m.drive.remember(m.port));
    EXPECT(m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(sector[0] == 'b');
}

void TestMountOpensAnotherDrive() {
    Drive first = make_drive(512, 'a');
    Drive other = make_drive(512, 'b');
    Mounted m(first);
    Reopened reopened = Reopened::No;
    EXPECT(m.drive.same_drive_inserted(m.port, reopened));
    m.port.swap(&other);
    // libfat asks whether a drive is there before it reads or writes.
    EXPECT(!m.drive.same_drive_inserted(m.port, reopened));
    EXPECT(reopened == Reopened::Different);
    std::array<std::uint8_t, 512> sector{};
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(m.port.writes == 0);
}

void TestSectorZeroUnreadableAfterReopen() {
    Drive first = make_drive(512, 'a');
    Mounted m(first);
    m.port.swap(&first);
    m.port.sector0_unreadable = true;
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::No;
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Unchecked);
    // Not used until it was compared, even though it would answer.
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(m.port.writes == 0);
    m.port.sector0_unreadable = false;
    EXPECT(m.drive.read(m.port, 5, 1, sector.data(), reopened));
    // It was closed and opened again on the way, so it is only read from.
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(m.port.writes == 0);
}

void TestReplugNeedsAFullReopen() {
    Drive first = make_drive(512, 'a');
    Mounted m(first);
    m.port.replug(&first);
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::No;
    EXPECT(m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::SameAfterClose);
    EXPECT(sector[0] == 'a');
    EXPECT(m.port.reopens == 1 && m.port.closes == 1);
    // From here on it is an ordinary drive again.
    EXPECT(m.drive.read(m.port, 6, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::No);
    EXPECT(m.port.closes == 1);
}

// Its files may have been moved on a computer while it was unplugged.
void TestNoWritesAfterAFullReopen() {
    Drive first = make_drive(512, 'a');
    Mounted m(first);
    std::array<std::uint8_t, 512> sector;
    sector.fill('z');
    // The write itself comes first after the replug, then one after a read.
    m.port.replug(&first);
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(!m.drive.read_only());
    std::array<std::uint8_t, 512> in{};
    Reopened reopened = Reopened::No;
    EXPECT(m.drive.read(m.port, 5, 1, in.data(), reopened));
    EXPECT(m.drive.read_only());
    const int writes = m.port.writes;
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(m.drive.same_drive_inserted(m.port, reopened));
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(m.port.writes == writes);
    EXPECT(first.data[5 * 512] == 'a');
    // The next scan reads everything afresh, so writes are fine again.
    EXPECT(m.drive.remember(m.port));
    EXPECT(!m.drive.read_only());
    EXPECT(m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(first.data[5 * 512] == 'z');
}

void TestWriteFirstAfterAnotherDrive() {
    Drive first = make_drive(512, 'a');
    Drive other = make_drive(512, 'b');
    Mounted m(first);
    m.port.replug(&other);
    std::array<std::uint8_t, 512> sector;
    sector.fill('z');
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(other.data[5 * 512] == 'b');
}

// libogc says no once when the drive now plugged in has other ids.
void TestAnotherDriveAfterGone() {
    Drive first = make_drive(512, 'a');
    Drive other = make_drive(512, 'b');
    Mounted m(first);
    m.port.swap(nullptr);
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::No;
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Gone);
    m.port.swap(&other);
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Different);
}

void TestMountBeforeTheDriveIsKnown() {
    Drive first = make_drive(512, 'a');
    Port port;
    port.swap(&first);
    MountedUsbDrive drive;
    Reopened reopened = Reopened::Gone;
    EXPECT(drive.same_drive_inserted(port, reopened));
    EXPECT(reopened == Reopened::No && port.closes == 0);
}

// A device change between the scan opening the drive and its first read.
void TestRememberOpensTheDriveAfresh() {
    Drive first = make_drive(512, 'a');
    Port port;
    port.swap(&first);
    port.reopen();
    port.replug(&first);
    MountedUsbDrive drive;
    std::array<std::uint8_t, MountedUsbDrive::kCheckBytes> check{};
    drive.use_buffer(check.data());
    EXPECT(drive.remember(port));
    EXPECT(port.closes == 1 && !drive.read_only());
    std::array<std::uint8_t, 512> sector{};
    EXPECT(drive.write(port, 5, 1, sector.data()));
}

void TestUnknownDriveIsNotClosed() {
    Drive first = make_drive(512, 'a');
    Port port;
    port.swap(&first);
    port.reopen();
    MountedUsbDrive drive;  // its sector 0 was never read
    port.swap(nullptr);
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::No;
    EXPECT(!drive.read(port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Gone);
    port.swap(&first);
    EXPECT(!drive.read(port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Unchecked);
    EXPECT(port.closes == 0 && !drive.read_only());
}

void TestReplugWithAnotherDrive() {
    Drive first = make_drive(512, 'a');
    Drive other_content = make_drive(512, 'b');
    Drive other_sectors = make_drive(4096, 'a');
    for (Drive* other : {&other_content, &other_sectors}) {
        Mounted m(first);
        m.port.replug(other);
        std::array<std::uint8_t, 512> sector;
        sector.fill(0xEE);
        Reopened reopened = Reopened::No;
        EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
        EXPECT(reopened == Reopened::Different);
        EXPECT(sector[0] == 0xEE);
        EXPECT(m.port.closes == 1);
        // Refused until the next scan, without asking the drive again.
        const int reads = m.port.reads;
        EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
        EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
        EXPECT(m.port.reads == reads && m.port.writes == 0 && m.port.closes == 1);
    }
}

void TestFullReopenFails() {
    Drive first = make_drive(512, 'a');
    Mounted m(first);
    m.port.replug(&first);
    m.port.opening_fails = true;
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::No;
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Gone);
    EXPECT(m.port.closes == 1);
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    // One full reopen for each failed read, and nothing else opens a drive.
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Gone);
    EXPECT(m.port.reopens == 1 && m.port.closes == 2);
    m.port.opening_fails = false;
    EXPECT(m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::SameAfterClose);
    EXPECT(m.port.closes == 3);
}

void TestStillUnreadableAfterFullReopen() {
    Drive first = make_drive(512, 'a');
    Mounted m(first);
    m.port.replug(&first);
    m.port.sector0_unreadable = true;
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::No;
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Unchecked);
    EXPECT(m.port.closes == 1);
    EXPECT(!m.drive.write(m.port, 5, 1, sector.data()));
    EXPECT(m.port.writes == 0);
}

void TestBadSectorIsNoReasonToClose() {
    Drive first = make_drive(512, 'a');
    Mounted m(first);
    m.port.bad_sector = 5;
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::No;
    EXPECT(!m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Same);
    EXPECT(m.port.closes == 0);
    EXPECT(m.drive.read(m.port, 6, 1, sector.data(), reopened));
}

void TestMountAfterReplug() {
    Drive first = make_drive(512, 'a');
    Drive other = make_drive(512, 'b');
    Mounted m(first);
    m.port.replug(&first);
    Reopened reopened = Reopened::No;
    EXPECT(m.drive.same_drive_inserted(m.port, reopened));
    EXPECT(reopened == Reopened::SameAfterClose);
    m.port.replug(&other);
    EXPECT(!m.drive.same_drive_inserted(m.port, reopened));
    EXPECT(reopened == Reopened::Different);
}

void TestOwnWriteToSectorZero() {
    Drive first = make_drive(512, 'a');
    Mounted m(first);
    std::array<std::uint8_t, 1024> two;
    two.fill('c');
    EXPECT(m.drive.write(m.port, 0, 2, two.data()));
    m.port.swap(&first);
    std::array<std::uint8_t, 512> sector{};
    Reopened reopened = Reopened::No;
    EXPECT(m.drive.read(m.port, 5, 1, sector.data(), reopened));
    EXPECT(reopened == Reopened::Same);
}

void TestTransferSize() {
    std::array<std::uint8_t, 31> command{};
    std::memcpy(command.data(), "USBC", 4);
    command[8] = 0x00;
    command[9] = 0x02;  // 512 bytes
    command[15] = 0x28;
    command[23] = 1;
    EXPECT(!usb_transfer_size_changed(command.data(), command.size(), 512));
    EXPECT(usb_transfer_size_changed(command.data(), command.size(), 2048));
    EXPECT(!usb_transfer_size_changed(command.data(), command.size(), 0));
    command[9] = 0x10;  // 4096 bytes for one sector
    EXPECT(usb_transfer_size_changed(command.data(), command.size(), 512));
    command[15] = 0x2A;
    EXPECT(usb_transfer_size_changed(command.data(), command.size(), 512));
    command[15] = 0x25;  // the capacity question has a fixed answer size
    EXPECT(!usb_transfer_size_changed(command.data(), command.size(), 512));
    EXPECT(!usb_transfer_size_changed(command.data(), 30, 512));
    EXPECT(!usb_transfer_size_changed(nullptr, 31, 512));
}
}  // namespace

int main() {
    TestSameDriveComesBack();
    TestAnotherSectorSize();
    TestAnotherSectorZero();
    TestMountOpensAnotherDrive();
    TestSectorZeroUnreadableAfterReopen();
    TestReplugNeedsAFullReopen();
    TestNoWritesAfterAFullReopen();
    TestWriteFirstAfterAnotherDrive();
    TestAnotherDriveAfterGone();
    TestMountBeforeTheDriveIsKnown();
    TestRememberOpensTheDriveAfresh();
    TestUnknownDriveIsNotClosed();
    TestReplugWithAnotherDrive();
    TestFullReopenFails();
    TestStillUnreadableAfterFullReopen();
    TestBadSectorIsNoReasonToClose();
    TestMountAfterReplug();
    TestOwnWriteToSectorZero();
    TestTransferSize();
    if (failures == 0) std::cout << "usbdrive: all tests passed\n";
    return failures == 0 ? 0 : 1;
}

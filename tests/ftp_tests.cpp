// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/ftp.hpp"
#include "../plugins/ftp/ftpintegrity.hpp"
#include "../plugins/ftp/ftprecovery.hpp"
#include "riftwii/parental.hpp"
#include "riftwii/problemreport.hpp"
#include "riftwii/settingsfile.hpp"

#include <cstdio>
#include <cstdlib>

using namespace riftwii::ftp;

static void check(bool passed, int line) {
    if (!passed) {
        std::fprintf(stderr, "FTP check failed at line %d\n", line);
        std::exit(1);
    }
}
#define CHECK(test) check((test), __LINE__)

static void check_log_sharing(Options options, Session client) {
    const std::string folder = "/sd/riftwii/logs";
    const auto run = [&](const std::string& command) { return client.command(options, command); };
    CHECK(client.logged_in && !options.share_logs);
    options.log = true;
    CHECK(run("MLSD " + folder).text == "550 Path unavailable");
    CHECK(run("RETR " + folder + "/ftp.log").text == "550 Path unavailable");
    CHECK(run("SIZE " + folder + "/ftp.old").text == "550 Path unavailable");

    // Existing logs can be shared without recording any more activity.
    options.log = false;
    options.share_logs = true;
    options.remove = true;
    options.replace = true;
    CHECK(run("CWD " + folder).op == Op::Change);
    CHECK(run("MLSD " + folder).op == Op::MachineList);
    CHECK(run("RMD /sd/RiftWii/Logs").text == "550 Protected path");
    CHECK(run("MKD " + folder).text == "550 Protected path");
    client.cwd = folder;
    for (const std::string name : {"ftp.log", "ftp.old", "FTP.LOG", "Ftp.Old"}) {
        CHECK(run("RETR " + name).op == Op::Download);
        CHECK(run("MLST " + name).op == Op::MachineInfo);
        CHECK(run("SIZE " + name).op == Op::Size);
        for (const std::string verb : {"STOR ", "DELE ", "MKD ", "RMD "}) {
            CHECK(run(verb + name).text == "550 Protected path");
        }
    }
    for (const std::string name : {"session.log", "ftp.log.bak", "ftp.old/other", "ftp~1.log",
                                   "../settings.txt", "/usb/riftwii/logs/ftp.log"}) {
        CHECK(run("RETR " + name).text == "550 Path unavailable");
        CHECK(run("STOR " + name).text == "550 Path unavailable");
    }
    CHECK(run("DELE ../logs/FTP.LOG").text == "550 Protected path");
    CHECK(run("STOR ../music/song.ogg").op == (options.protect ? Op::Upload : Op::Reply));
    options.sd = false;
    CHECK(run("RETR " + folder + "/ftp.log").text == "550 Path unavailable");
    CHECK(run("LIST " + folder).text == "550 Path unavailable");
}

static void check_home_refresh() {
    HomeRefresh refresh;
    const std::uint32_t start = 0xfffffff0;
    CHECK(refresh.take(0, false, false) == Refresh::None);
    refresh.mark(false, start);
    CHECK(refresh.take(start + 10000, true, false) == Refresh::None);
    CHECK(refresh.take(start + 12000, false, false) == Refresh::None);
    CHECK(refresh.take(start + 12100, true, false) == Refresh::None);
    CHECK(refresh.take(start + 15100, false, false) == Refresh::Card);
    CHECK(refresh.take(start + 25100, false, false) == Refresh::None);

    // A later SD write must not hide pending changes to a USB file.
    refresh.mark(true, 30000);
    refresh.mark(false, 31000);
    CHECK(refresh.take(33999, false, false) == Refresh::None);
    CHECK(refresh.take(34000, false, false) == Refresh::Mounted);
    refresh.mark(false, 35000);
    CHECK(refresh.take(38000, false, true) == Refresh::Card);

    // Two manual requests during overlapping uploads. One transfer
    // finishing cannot unblock the scan while the other is still open.
    CHECK(refresh.defer(Refresh::Rescan, 40000, true));
    CHECK(refresh.defer(Refresh::Rescan, 74000, true));
    refresh.mark(true, 80000);
    CHECK(refresh.take(95000, true, true) == Refresh::None);
    refresh.mark(true, 100000);
    refresh.usb_closed(100000);
    CHECK(refresh.take(102999, false, false) == Refresh::None);
    // Readback within the quiet period, then an idle control connection.
    CHECK(refresh.take(110000, true, true) == Refresh::None);
    refresh.usb_closed(112000);
    CHECK(refresh.take(114999, true, false) == Refresh::None);
    CHECK(refresh.take(115000, true, false) == Refresh::Rescan);
    CHECK(refresh.take(120000, false, false) == Refresh::None);

    // A request in a gap between USB files still waits across clock wrap.
    refresh.usb_closed(start);
    CHECK(refresh.defer(Refresh::Rescan, start + 2000, false));
    CHECK(refresh.defer(Refresh::Mounted, start + 2100, true));
    CHECK(refresh.take(start + 3000, false, false) == Refresh::Rescan);
    CHECK(!refresh.defer(Refresh::Rescan, 5000, false));
    // The scan worker encounters a new upload after the initial check.
    CHECK(refresh.defer(Refresh::Rescan, 5500, true));
    refresh.usb_closed(6000);
    CHECK(refresh.take(9000, false, false) == Refresh::Rescan);
    CHECK(refresh.take(9001, false, false) == Refresh::None);
    CHECK(refresh.defer(Refresh::Mounted, 10000, true));
    refresh.usb_closed(10000);
    CHECK(refresh.take(13000, false, false) == Refresh::Mounted);
}

static void check_readback_rescan() {
    // Reproduce the Wii run in which PASV took 3012 ms to connect.
    // Both Settings presses must lead to just one scan after readback.
    HomeRefresh refresh;
    const std::uint32_t end = 0xfffffff0u;
    CHECK(refresh.defer(Refresh::Rescan, end - 76000, true));
    CHECK(refresh.defer(Refresh::Rescan, end - 52000, true));
    refresh.mark(true, end);
    refresh.usb_closed(end);
    CHECK(refresh.take(end + 450, true, false, true) == Refresh::None);
    CHECK(refresh.take(end + 3000, true, false, true) == Refresh::None);
    CHECK(refresh.defer(Refresh::Rescan, end + 3200, false, true));
    CHECK(refresh.take(end + 3462, true, false, true) == Refresh::None);
    // The handle takes over before the reservation is released.
    CHECK(refresh.take(end + 3463, true, true, true) == Refresh::None);
    CHECK(refresh.take(end + 47000, true, true, false) == Refresh::None);
    refresh.usb_closed(end + 51000);
    CHECK(refresh.take(end + 52000, true, true, false) == Refresh::None);
    refresh.mark(true, end + 86000);
    refresh.usb_closed(end + 86000);
    CHECK(refresh.take(end + 88999, false, false) == Refresh::None);
    CHECK(refresh.take(end + 89000, true, false) == Refresh::Rescan);
    CHECK(refresh.take(end + 96000, false, false) == Refresh::None);

    // A reserved but unused port can expire or be cancelled without
    // touching USB. The signed-in client can stay on Home indefinitely.
    CHECK(refresh.defer(Refresh::Rescan, 100000, true));
    refresh.usb_closed(101000);
    CHECK(refresh.take(115999, true, false, true) == Refresh::None);
    CHECK(refresh.take(116000, true, false, false) == Refresh::Rescan);
    CHECK(refresh.take(116001, true, false, false) == Refresh::None);
    // A new port can be reserved between taking the queued rescan and
    // reaching USB. The final check must put that same request back.
    CHECK(refresh.defer(Refresh::Rescan, 116002, false, true));
    CHECK(refresh.take(117000, true, false, true) == Refresh::None);
    CHECK(refresh.take(118000, true, false, false) == Refresh::Rescan);
    CHECK(refresh.take(118001, true, false, false) == Refresh::None);
    // A reservation by itself must not trigger a rescan or block the SD list.
    CHECK(refresh.take(120000, true, false, true) == Refresh::None);
    CHECK(!refresh.defer(Refresh::Mounted, 120000, false, true));
    refresh.mark(false, 120000);
    CHECK(refresh.take(123000, false, false, true) == Refresh::Card);
}

static void check_receive_recovery() {
    // A delayed SYN can still be rescued before a command. In the Wii
    // trace, MLSD got 150 but IOS had not returned the socket two seconds
    // later. Closing the listener then reset the connected client.
    CHECK(!retry_passive(false, false, false, 1999));
    CHECK(retry_passive(false, false, false, 2000));
    CHECK(!retry_passive(true, false, false, 2001));
    CHECK(!retry_passive(false, false, true, 3000));
    CHECK(retry_passive(false, false, false, 14999));
    CHECK(!retry_passive(false, false, false, 15000));
    for (unsigned ms : {0u, 1999u, 2000u, 2052u, 14999u, 15000u}) {
        CHECK(!retry_passive(false, true, false, ms));
        CHECK(!retry_passive(true, true, false, ms));
    }

    // A slow listing may take longer than the old 1.2 s limit. A reset
    // must remain distinguishable from a peer waiting for the FTP reply.
    CHECK(close_step(-EAGAIN, 1200) == CloseStep::Wait);
    CHECK(close_step(-EINTR, kCloseGrace - 1) == CloseStep::Wait);
    CHECK(close_step(0, 3500) == CloseStep::Done);
    CHECK(close_step(-ECONNRESET, 1600) == CloseStep::Failed);
    CHECK(close_step(1, 0) == CloseStep::Failed);
    CHECK(close_step(-EAGAIN, kCloseGrace) == CloseStep::Deadline);
    CHECK(close_step(0, kCloseGrace) == CloseStep::Done);
    CHECK(close_step(-ECONNRESET, kCloseGrace) == CloseStep::Failed);
    CHECK(receive_interval(0) == 5);
    CHECK(receive_interval(99) == 5);
    CHECK(receive_interval(100) == kPollIntervalMs);

    TransferTimer first{0xfffffff0u};
    TransferTimer second = first;
    const auto start = first.last_progress;
    // Both clients keep making progress past the passive port lifetime.
    // Readiness can be missed or interrupted across clock wrap.
    for (unsigned elapsed = 0; elapsed <= 30000; elapsed += 1000) {
        CHECK(first.check(16384, start + elapsed) == 16384);
        CHECK(second.check(-EAGAIN, start + elapsed) == -EAGAIN);
        CHECK(second.check(-EINTR, start + elapsed) == -EINTR);
        if (elapsed % 10000 == 0) CHECK(second.check(1, start + elapsed) == 1);
    }
    // A healthy neighbor must not mask an actual stall or a reset.
    CHECK(first.check(512, start + 45000) == 512);
    CHECK(second.check(-EAGAIN, start + 44999) == -EAGAIN);
    CHECK(second.check(-EAGAIN, start + 45000) == -ETIMEDOUT);
    CHECK(first.check(-EAGAIN, start + 45000) == -EAGAIN);
    CHECK(first.check(-ECONNRESET, start + 45001) == -ECONNRESET);
    CHECK(first.check(0, start + 45002) == 0);

    Session slots[kSlots];
    slots[0].data_busy = true;
    slots[1].data_busy = true;
    CHECK(idle_slot(slots, 200000, -1) == 2);
    slots[2].data_busy = true;
    CHECK(idle_slot(slots, 200000, -1) == -1);
    slots[1].data_busy = false;
    CHECK(idle_slot(slots, 200000, -1) == 1);
}

static void check_usb_writes() {
    // Simulate a temporary file across a 4 MiB verification boundary.
    // Errors are local to this write. A previous syscall can leave errno set.
    struct File {
        int first = 0;
        int error = 0;
        bool stuck = false;
        bool moved = false;
        bool wrong_size = false;
        mutable unsigned calls = 0;
        mutable unsigned seeks = 0;
        mutable int last = ENOSPC;
        mutable std::string contents;

        unsigned usb_generation() const { return moved && calls ? 9 : 8; }
        void reset_error() const { last = 0; }
        int last_error() const { return last; }
        int write(int fd, const unsigned char* data, unsigned count) const {
            CHECK(fd == 3);
            ++calls;
            const int wrote = calls == 1 || stuck ? first : static_cast<int>(count);
            if (calls == 1) last = error;
            if (wrote > 0) contents.append(reinterpret_cast<const char*>(data), wrote);
            return wrote;
        }
        long lseek(int fd, int offset, int whence) const {
            CHECK(fd == 3 && offset == 0 && whence == SEEK_END);
            ++seeks;
            return 8388608 + static_cast<long>(contents.size()) + (wrong_size ? 1 : 0);
        }
    };
    const auto send = [](const File& file, unsigned expected_retries) {
        unsigned retries = 0;
        const unsigned char block[] = "abcdef";
        const int result = write_usb_block(file, 3, 8, block, 6, 8388608, retries);
        CHECK(retries == expected_retries);
        if (!result) CHECK(file.contents == "abcdef");
        return result;
    };
    File file;
    CHECK(send(file, 1) == 0 && file.calls == 2);
    file = {};
    file.first = 2;
    CHECK(send(file, 1) == 0 && file.calls == 2);
    file = {};
    file.first = 6;
    CHECK(send(file, 0) == 0 && file.seeks == 0);
    file = {};
    file.first = -1;
    file.error = EINTR;
    CHECK(send(file, 1) == 0);
    file = {};
    file.stuck = true;
    CHECK(send(file, 2) == EIO && file.calls == 3);
    file = {};
    file.wrong_size = true;
    CHECK(send(file, 0) == EIO && file.calls == 1);
    file = {};
    file.moved = true;
    CHECK(send(file, 0) == ENODEV && file.calls == 1 && file.seeks == 0);
    file = {};
    file.moved = true;
    file.first = 6;
    CHECK(send(file, 0) == ENODEV && file.calls == 1);
    for (int error : {ENOSPC, EIO, EROFS}) {
        file = {};
        file.error = error;
        CHECK(send(file, 0) == error && file.calls == 1 && file.seeks == 0);
    }
}

static void check_upload_integrity() {
    UploadIntegrity stream;
    CHECK(stream.readback_matches());
    CHECK(stream.matches_sender("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    const std::uint8_t block[] = {'a', 'b', 'c'};
    stream.received.update(block, 1);
    stream.received.update(block + 1, 2);
    UploadIntegrity damaged = stream;
    CHECK(!damaged.before_write(block, 2));
    CHECK(stream.before_write(block, 3));
    CHECK(stream.matches_sender("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK(stream.matches_sender(""));
    CHECK(!stream.matches_sender(std::string(64, '0')));
    CHECK(!stream.readback_matches());
    stream.reopened.update(block, 3);
    CHECK(stream.readback_matches());

    // A later block can be damaged in memory or on disk without changing size.
    stream.received.update(block, 3);
    const std::uint8_t changed[] = {'a', 'x', 'c'};
    damaged = stream;
    CHECK(!damaged.before_write(changed, 3));
    CHECK(stream.before_write(block, 3));
    damaged = stream;
    damaged.reopened.update(changed, 3);
    CHECK(!damaged.readback_matches());
    stream.reopened.update(block, 3);
    CHECK(stream.readback_matches());
}

int main() {
    check_usb_writes();
    check_upload_integrity();
    check_receive_recovery();
    check_home_refresh();
    check_readback_rescan();
    Options options = load({});
    CHECK(options.port == 21 && options.sd && options.usb);
    CHECK(load({{"ftp_port", "2121"}}).port == 2121);
    CHECK(!options.protect && !options.automatic && !options.nand && !options.log && !options.warned);
    CHECK(!options.remove && !options.replace);
    const auto legacy = load({{"ftp_protect", "off"}, {"ftp_delete", "on"}, {"ftp_replace", "on"},
                              {"ftp_password", "ignored"}, {"ftp_nand", "on"}});
    CHECK(!legacy.remove && !legacy.replace && legacy.record.empty() && !legacy.nand);
    CHECK(!load({{"ftp_delete", "invalid"}}).remove);
    CHECK(!load({{"ftp_replace", "invalid"}}).replace);
    Fields prior = {{"ftp_delete", "off"}, {"ftp_replace", "off"}, {"ftp_port", "2121"},
                    {"ftp_warned", "yes"}, {"ftp_auto", "on"}, {"language", "pt"}};
    const auto existing = load(prior);
    CHECK(!existing.remove && !existing.replace && existing.automatic && existing.port == 2121);
    CHECK(!load({{"ftp_auto", "on"}}).automatic);
    Options{}.save(prior);
    const auto defaults = load(prior);
    CHECK(!defaults.remove && !defaults.replace && defaults.sd && defaults.usb && defaults.port == 21);
    CHECK(!defaults.automatic && !defaults.warned && !defaults.log && !defaults.share_logs);
    CHECK(!defaults.protect && defaults.record.empty() && !defaults.nand && prior.at("language") == "pt");
    CHECK(!options.share_logs && !load({{"ftp_share_logs", "invalid"}}).share_logs);
    CHECK(!parse_port("0", options.port) && !parse_port("65536", options.port));
    CHECK(!parse_port("21x", options.port) && parse_port("65535", options.port));
    CHECK(local_peer(0xc0a80111, 0xffffff00, 0xc0a80105));
    CHECK(!local_peer(0xc0a80111, 0xffffff00, 0xc0a80205));
    CHECK(!local_peer(0xc0a80111, 0, 0xc0a80105));
    CHECK(on_usb("/usb") && on_usb("/usb/folder/file"));
    CHECK(!on_usb("/sd/usb") && !on_usb("/usb2") && !on_usb("/"));

    Session client;
    const auto run = [&](const std::string& line) { return client.command(options, line); };
    CHECK(run("PASV").text.substr(0, 3) == "530");
    const std::string expect = "SITE EXPECTSHA256 " + std::string(64, 'A');
    CHECK(run("FEAT").text.find(" SITE EXPECTSHA256") != std::string::npos);
    CHECK(run(expect).text == "530 Login required");
    CHECK(run("SITE USBFREE").text == "530 Login required");
    CHECK(run("USER anonymous").text.substr(0, 3) == "331");
    CHECK(run("PASS guest@example.org").text.substr(0, 3) == "230");
    CHECK(run(expect).text == "550 Read only");
    CHECK(run("SITE USBFREE").text == "550 Read only");
    check_log_sharing(options, client);
    CHECK(run("PASV").op == Op::Passive && run("EPSV").op == Op::ExtendedPassive);
    CHECK(run("LIST -la").text == "/");
    CHECK(run("LIST -a -L /*").text == "/");
    CHECK(run("MLST /").op == Op::MachineInfo && run("MLST /").text == "/");
    CHECK(run("OPTS MLST Type;Size;Modify;").text == "200 MLST type;size;");
    CHECK(run("MLSD /sd/").op == Op::MachineList && run("MLSD /sd/").text == "/sd");
    CHECK(run("NLST /usb/*").text == "/usb");
    CHECK(run("EPSV 1").op == Op::ExtendedPassive && run("EPSV 2").op == Op::Reply);
    const auto active = [&](const char* cmd) { return client.command(options, cmd, 0xc0a80105); };
    CHECK(active("PORT 192,168,1,5,200,10").port == 51210);
    CHECK(active("EPRT |1|192.168.1.5|51210|").port == 51210);
    CHECK(active("EPRT !1!192.168.1.5!65535!").port == 65535);
    for (const char* bad : {"PORT 192,168,1,6,200,0", "PORT 192,168,1,5,0,21", "PORT 192,168,1,5,256,20",
                            "PORT 192,168,1,5,4,0,", "EPRT |1|192.168.1.6|1024|", "EPRT |1|192.168.1.5|65536|",
                            "EPRT |1|192.168.1.5|20|", "EPRT |1|192.168.1.5|5000|extra", "EPRT |2|::1|2000|"})
        CHECK(active(bad).op == Op::Reply && active(bad).text.substr(0, 3) == "501");
    CHECK(run("CWD /sd").op == Op::Change);
    client.cwd = "/sd";
    CHECK(run("MLSD -mods").text == "/sd/-mods");
    CHECK(run("NLST -music").text == "/sd/-music");
    CHECK(run("LIST -la -L games").text == "/sd/games");
    CHECK(run("RETR /sd/music/song.ogg").op == Op::Download);
    CHECK(!client.password_verified);
    options.remove = options.replace = true;
    for (const char* verb : {"STOR ", "DELE ", "MKD ", "RMD "}) {
        for (const char* path : {"file.bin", "/usb/file.bin"}) {
            const auto denied = run(std::string(verb) + path);
            CHECK(denied.op == Op::Reply && denied.text.find("550 Read only") == 0);
        }
    }
    options = Options{};
    options.protect = true;
    std::uint8_t salt[riftwii::kParentalSaltSize] = {};
    options.record = riftwii::password_record("Test password", salt);
    CHECK(run("STOR file").op == Op::Reply);
    CHECK(run("USER riftwii").op == Op::Reply && !client.logged_in);
    CHECK(run("PASS Test password").op == Op::Reply && client.password_verified);
    client.cwd = "/sd";
    CHECK(run(expect).text.substr(0, 3) == "200");
    CHECK(run("FEAT").text.find(" SITE USBFREE") != std::string::npos);
    CHECK(run("site usbfree").op == Op::UsbFree && run("SITE USBFREE").text == "/usb");
    options.usb = false;
    CHECK(run("SITE USBFREE").text == "550 USB access disabled");
    options.usb = true;
    CHECK(run("TYPE I").text == "200 OK" && run("PASV").op == Op::Passive);
    CHECK(run("STOR file").expected_sha256 == std::string(64, 'a'));
    CHECK(run("STOR other").expected_sha256.empty());
    CHECK(run(expect).text.substr(0, 3) == "200");
    CHECK(run("sToR " + std::string(508, 'x')).text == "500 Bad command");
    CHECK(run("STOR file").expected_sha256.empty());
    // Preserve a conflict before deletion, and an incomplete drive record
    // before accepting another replacement. Never reuse an occupied slot.
    struct SavedFile {
        int error = EEXIST;
        int occupied = 1;
        bool fail_move = false;
        std::string from, to, removed;
        int last_error() const { return error; }
        int mkdir(const char*, int) { return occupied-- > 0 ? -1 : 0; }
        int rename(const char* source, const char* destination) {
            from = source;
            to = destination;
            return fail_move ? -1 : 0;
        }
        int rmdir(const char* folder) {
            removed = folder;
            return 0;
        }
    } disk;
    CHECK(keep_aside(disk, "sd:/games/.rwftp.old/file", "sd:/games/file"));
    CHECK(disk.from == "sd:/games/.rwftp.old/file" && disk.to == "sd:/games/.rwftp.saved1/file");
    CHECK(disk.removed.empty());
    disk = {};
    disk.fail_move = true;
    CHECK(!keep_aside(disk, "usb:/.rwftp.pending", "usb:/.rwftp.pending"));
    CHECK(disk.removed == "usb:/.rwftp.saved1" && disk.to == "usb:/.rwftp.saved1/.rwftp.pending");
    disk = {};
    disk.occupied = 16;
    CHECK(!keep_aside(disk, "sd:/file", "sd:/file") && disk.from.empty());
    disk = {};
    disk.error = EIO;
    CHECK(!keep_aside(disk, "sd:/file", "sd:/file") && disk.from.empty());
    CHECK(recovery_target(options, false, "/sd/folder/file.bin"));
    CHECK(recovery_target(options, true, "/usb/file.bin"));
    CHECK(!recovery_target(Options{}, false, "/sd/file.bin"));
    for (const char* path : {"/usb/file", "/sd/../usb/file", "/sd//file", "/sd/.rwftp.pending",
                             "/sd/.rwftp.saved0/file", "/sd/test/.RWFTP.saved1/old",
                             "/sd/riftwii/logs/ftp.log", "/sd/", "/nand/00000000/file"}) {
        CHECK(!recovery_target(options, false, path));
    }
    CHECK(!recovery_target(options, false, "/sd/" + std::string(477, 'a')));
    for (const auto& cancel : {expect + "0", expect.substr(0, expect.size() - 1),
                               expect.substr(0, expect.size() - 1) + "G", std::string("STOR /usb"),
                               std::string("ABOR")}) {
        CHECK(run(expect).text.substr(0, 3) == "200");
        CHECK(run(cancel).op == Op::Reply);
        CHECK(run("STOR file").expected_sha256.empty());
    }
    CHECK(run(expect).text.substr(0, 3) == "200");
    CHECK(run("USER " + options.user).op == Op::Reply && client.next_sha256.empty());
    CHECK(run("PASS Test password").op == Op::Reply && client.password_verified);
    client.cwd = "/sd";
    CHECK(run("DELE file").text == "550 Deletion disabled");
    CHECK(!options.replace);
    options.protect_folders("sd:/apps//Custom/./boot.dol", "usb:/alternate/plugins/");
    CHECK(run("STOR /sd/apps/custom/boot.dol").op == Op::Reply);
    CHECK(!recovery_target(options, false, "/sd/apps/custom/boot.dol"));
    CHECK(run("RETR /sd/APPS/CUSTOM/plugins/test.rwp").op == Op::Reply);
    CHECK(run("CWD /usb/alternate/plugins").op == Op::Reply);
    CHECK(run("RETR /sd/apps/custom2/boot.dol").op == Op::Download);
    CHECK(run("RETR /usb/apps/custom/boot.dol").op == Op::Download);
    options.protect_folders("/apps/other/../custom/boot.dol", "");
    CHECK(run("CWD /sd/apps/custom").op == Op::Reply);
    options.protect_folders("USB:/apps/Custom/boot.dol", "");
    CHECK(run("CWD /usb/apps/custom").op == Op::Reply);
    options.protect_folders("", "");
    CHECK(run("STOR riivolution/New pack.xml").text == "/sd/riivolution/New pack.xml");
    CHECK(run("RETR ../usb/file").op == Op::Download);
    CHECK(run("MKD new").op == Op::Make);
    CHECK(run("DELE file").op == Op::Reply && run("RMD dir").op == Op::Reply);
    options.remove = true;
    CHECK(run("DELE file").op == Op::Delete && run("RMD dir").op == Op::RemoveDir);
    CHECK(run("RMD /sd").op == Op::Reply && run("STOR /usb").op == Op::Reply);
    CHECK(run("PORT 1,2,3,4,5,6").op == Op::Reply);
    CHECK(run("USER other").op == Op::Reply && !client.logged_in && !client.password_verified);
    CHECK(run("PASS bad").text.substr(0, 3) == "530");
    for (const char* path : {"../../bad", "sd:/x", "a\\b", "foo.", "a\nb", "/nand", "/SD", "/sd/RIFTWII/seed.bin",
             "/sd/riftwii/Settings.txt", "/sd/riftwii/shares.txt", "/sd/riftwii/launch.txt", "/sd/riftwi~1/secret",
             "/sd/apps/RiftWii/boot.dol", "/sd/apps/riftwii-ftp", "/sd/APPS/RiftWii-HM/boot.dol",
             "/sd/apps/riftwii_channel/boot.dol", "/usb/apps/riftwii-ftp/plugins/file.rwp",
             "/sd/.rwftp.tmp", "/usb/../..", "/sd/riftwii /settings.txt"}) {
        CHECK(resolve(options, "/sd", path).empty());
    }
    CHECK(resolve(options, "/sd/apps", "other-app/boot.dol") == "/sd/apps/other-app/boot.dol");
    CHECK(resolve(options, "/sd", "riftwii/themes/a.zip") == "/sd/riftwii/themes/a.zip");
    CHECK(resolve(options, "/sd", std::string(513, 'a')).empty());
    options.usb = false;
    CHECK(resolve(options, "/", "/usb/file").empty());

    options.protect = false;
    options.record.clear();
    options.nand = true;
    CHECK(!options.ready());
    CHECK(resolve(options, "/", "/nand").empty());
    options.protect = true;
    options.automatic = true;
    options.warned = true;
    options.user = "TestUser";
    CHECK(!options.ready());
    options.record = riftwii::password_record("Test password", salt);
    CHECK(options.ready());
    CHECK(run("USER anonymous").op == Op::Reply && run("PASS test").op == Op::Reply && !client.logged_in);
    CHECK(run("USER TestUser").op == Op::Reply && run("PASS Test password").op == Op::Reply && client.logged_in);
    check_log_sharing(options, client);
    options.share_logs = true;
    CHECK(run("STOR /nand/12345678/save.bin").op == Op::Upload);
    CHECK(run("STOR /nand/12345678").op == Op::Reply);
    CHECK(run("STOR /nand/12345678/too-long-name").op == Op::Reply);
    CHECK(run("STOR /nand/sys/file").op == Op::Reply);
    riftwii::LoaderSettings settings;
    options.save(settings.other);
    const auto text = settings.serialize();
    CHECK(text.find("Test password") == std::string::npos);
    const auto report = riftwii::hide_settings_secrets(text);
    CHECK(report.find(options.record) == std::string::npos && report.find(options.user) == std::string::npos);
    riftwii::LoaderSettings saved;
    saved.parse_saved(text);
    auto restored = load(saved.other);
    CHECK(restored.protect && restored.automatic && restored.ready() && restored.remove && !restored.usb);
    CHECK(restored.share_logs && !restored.log);
    CHECK(!restored.nand && restored.user == options.user && restored.record == options.record);
    saved.other.erase("ftp_password");
    CHECK(!load(saved.other).automatic && !load(saved.other).ready());

    Session slots[kSlots];
    CHECK(idle_slot(slots, 50, -1) == -1);
    slots[0].last_command = 1000;
    slots[1].last_command = 2000;
    CHECK(idle_slot(slots, 9000, 2) == 0);
    slots[0].data_busy = true;
    CHECK(idle_slot(slots, 9000, 2) == 1);
    slots[1].data_busy = true;
    CHECK(idle_slot(slots, 9000, 2) == -1);
    slots[0].data_busy = false;
    slots[1].data_busy = false;
    CHECK(slots[0].expired(16000));
    slots[0].logged_in = true;
    CHECK(!slots[0].expired(16000) && slots[0].expired(121000));
    slots[0].passive_since = 0xfffffff0;
    CHECK(slots[0].passive_expired(15000));
    for (unsigned now = 30000; now < 1000000; now += 6000) {
        const int slot = idle_slot(slots, now, 1);
        CHECK(slot != 1 && slot >= 0);
        slots[slot].last_command = now;
    }
    return 0;
}

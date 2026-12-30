// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// IOS's /dev/usb/ven with made-up drives behind it, for RiftWii's piece on the
// ARM stand-in (iospiece_tests.cpp). It is as strict as a drive may be: it only
// knows commands that read, each step in its order, and after anything that went
// wrong it answers nothing until it was reset the way the class asks for. What it
// is not: proof of how IOS or a real drive does it.

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "arm926.hpp"

struct FakeDrive {
    std::uint32_t id = 0xE7000001, vendor_product = 0x12345678;
    std::uint32_t lun = 0, sector_bytes = 512, last_sector = 0x00FFFFFF;
    std::uint32_t seed = 7;  // what is on it
    bool is_storage = true, plugged = true;
    std::uint32_t storage_alternate = 0, alternates = 1;
    std::uint32_t first_alternate = 0;  // the first one's number
    std::uint32_t in = 0x81, out = 0x02, configuration = 1, chosen = 1;
    int not_ready = 0;     // so many commands but REQUEST SENSE are refused first
    // How it refuses one that has data: with an error that a cancel ends, one
    // that only a reset ends, or with no bytes.
    enum { Cancelled, NeedsReset, Empty } refuses = Cancelled;
    std::uint32_t sense = 0x062900, sense_bytes = 18;
    bool stopped = false;  // refuses with 02/04/02 until it is told to start, and
    int turns_after = 0;   // is not ready for so many commands then
    bool rejects_start = false, start_is_silent = false;
    bool says_all_sent = false;  // whatever it sent
    bool only_reads_wait = false;  // it says ready all the same, and a start changes nothing
    bool deaf = false;     // never answers a transfer, until it is cancelled

    // Where it is in a command.
    enum { Idle, Data, Halted, Status, Broken } step = Idle;
    bool was_reset = false, status_waits = false;
    std::uint32_t command = 0, sector = 0, bytes = 0, sent = 0, tag = 0, status = 0;
    std::uint32_t alternate = 0;

    std::uint32_t word(std::uint32_t at_sector, std::uint32_t index) const {
        return (at_sector * 128 + index) * 2654435761u ^ at_sector ^ seed;
    }
};

struct FakeUsb {
    using u32 = std::uint32_t;
    static constexpr u32 kHandle = 0x35, kStall = static_cast<u32>(-7004), kGone = static_cast<u32>(-7022),
                         kCancelled = static_cast<u32>(-7102), kInvalid = static_cast<u32>(-4);
    explicit FakeUsb(arm926::Arm& processor) : arm(processor) {}

    arm926::Arm& arm;
    std::function<void(const std::string&)> wrong;  // what no program may do
    u32 room_from = 0, room_to = 0;                 // where its buffers may be
    std::vector<FakeDrive> drives;

    bool by_processor = false;  // answers go through the cache, not around it
    int empty_lists = 0;        // first
    bool list_is_silent = false, open_is_silent = false;
    u32 version = 0x00050001, open_answer = kHandle;
    int refused_closes = 0;
    // One thing that goes wrong: at that bulk transfer, counted from now on.
    enum Fault { None, StatusOnce, Stall, Short, Tag, Mark, Residue, Phase, Silent, Lost, Unplug, Refuse, Extra };
    Fault fault = None;
    int fault_at = 0, fault_times = 1, fault_from = 0;  // the next one after so many more
    u32 refuse_sense = 0;

    int opens = 0, closes = 0, bulks = 0, resets = 0, cancels = 0, shutdowns = 0, sector_reads = 0;
    std::map<u32, u32> commands;

    struct Owed {
        u32 queue, message, data, bytes;
        bool cancellable, list;
        u32 device, endpoint;
    };
    std::vector<Owed> owed;  // requests without an answer
    std::map<u32, std::vector<u32>> mail;  // by queue
    bool handle_open = false, asked_list = false;

    void expect(bool fine, const std::string& what) {
        if (!fine) wrong(what);
    }
    u32 raw(u32 at) const {
        const auto it = arm.memory.find(at);
        return it == arm.memory.end() ? 0 : it->second;
    }
    u32 raw_byte(u32 at) const { return raw(at & ~3u) >> (24 - (at & 3) * 8) & 0xFF; }
    void write(u32 at, const std::vector<std::uint8_t>& bytes) {
        for (u32 i = 0; i < bytes.size(); i += 4) {
            u32 word = by_processor ? arm.seen(at + i) : raw(at + i);
            for (u32 j = 0; j < 4 && i + j < bytes.size(); ++j)
                word = (word & ~(0xFFu << (24 - j * 8))) | static_cast<u32>(bytes[i + j]) << (24 - j * 8);
            if (by_processor) arm.put(at + i, word);
            else arm.memory[at + i] = word;
        }
        // The cache may need its lines for something else at any time: whatever
        // the program left unwritten there lands on the answer.
        if (!by_processor) arm.write_back(at, static_cast<u32>(bytes.size()));
    }
    static void put32(std::vector<std::uint8_t>& out, u32 word) {
        for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(word >> shift));
    }
    static u32 swapped(u32 w) { return w << 24 | (w & 0xFF00) << 8 | (w >> 8 & 0xFF00) | w >> 24; }

    void check_room(u32 at, u32 bytes, const char* what) {
        if (bytes == 0) return expect(at == 0, std::string(what) + ": an address without bytes");
        expect((at & 31) == 0 && at >= room_from && at + bytes <= room_to, std::string(what) + ": not in its own memory");
        for (const Owed& o : owed)
            expect(at + bytes <= o.data || at >= o.data + o.bytes, std::string(what) + ": IOS may still write there");
    }
    void answer(u32 queue, u32 message, u32 result) {
        arm.put(message, 8);
        arm.put(message + 4, result);
        mail[queue].push_back(message);
    }
    // The answers IOS still owed, at last.
    void answer_owed(u32 result = kCancelled) {
        const std::vector<Owed> all = std::move(owed);
        owed.clear();
        for (const Owed& o : all) answer(o.queue, o.message, result);
    }
    FakeDrive* find(u32 id) {
        for (FakeDrive& drive : drives)
            if (drive.id == id) return &drive;
        return nullptr;
    }

    // The registers of one of IOS's calls; `text` is the name for an open. False
    // for a call that is none of this device's.
    bool call(u32 number, const std::array<u32, 16>& r, const std::string& text, u32& result) {
        const auto stacked = [&](u32 index) { return arm.seen(r[13] + index * 4); };
        result = 0;
        switch (number) {
        case 0x23:
            expect(text == "/dev/usb/ven" && r[1] == 0 && !handle_open, "an open of " + text);
            ++opens;
            if (open_is_silent) owed.push_back({r[2], r[3], 0, 0, false, false, 0, 0});
            else answer_open(r[2], r[3]);
            return true;
        case 0x24:
            expect(r[0] == kHandle && handle_open && owed.empty(), "a close");
            if (refused_closes != 0) {
                --refused_closes;
                answer(r[1], r[2], kInvalid);
                return true;
            }
            ++closes;
            handle_open = asked_list = false;
            answer(r[1], r[2], 0);
            return true;
        case 0x28:
            check_owed(stacked(3));
            ioctl(r[0], r[1], r[2], r[3], stacked(0), stacked(1), stacked(2), stacked(3));
            return true;
        case 0x29:
            check_owed(stacked(2));
            ioctlv(r[0], r[1], r[2], r[3], stacked(0), stacked(1), stacked(2));
            return true;
        default: return false;
        }
    }
    void answer_open(u32 queue, u32 message) {
        handle_open = open_answer == kHandle;
        asked_list = false;
        answer(queue, message, open_answer);
    }
    void check_owed(u32 message) {
        for (const Owed& o : owed) expect(o.message != message, "a message IOS still has");
    }

    void ioctl(u32 fd, u32 command, u32 in, u32 in_bytes, u32 out, u32 out_bytes, u32 queue, u32 message) {
        expect(fd == kHandle && handle_open, "a request without a handle");
        check_room(out, out_bytes, "an answer");
        std::vector<std::uint8_t> back;
        if (command == 0) {
            expect(in == 0 && in_bytes == 0 && out_bytes == 32, "the version");
            put32(back, version);
            back.resize(32);
            write(out, back);
            return answer(queue, message, 0);
        }
        if (command == 1) {
            expect(in == 0 && in_bytes == 0 && out_bytes == 0x180 && !asked_list, "the list of devices");
            asked_list = true;
            if (list_is_silent) return owed.push_back({queue, message, out, out_bytes, false, true, 0, 0});
            u32 count = 0;
            if (empty_lists != 0) --empty_lists;
            else
                for (const FakeDrive& drive : drives) {
                    if (!drive.plugged) continue;
                    put32(back, drive.id);
                    put32(back, drive.vendor_product);
                    put32(back, 0x00010000 | drive.alternates);
                    ++count;
                }
            back.resize(0x180);
            write(out, back);
            return answer(queue, message, count);
        }
        if (command == 2 || command == 6) {
            expect(in == 0 && in_bytes == 0 && out == 0 && out_bytes == 0, "a request without anything");
            expect(command == 2 || asked_list, "taken before it was asked");
            if (command == 2) {
                ++shutdowns;
                if (fault != Lost) {
                    std::vector<Owed> left;
                    for (const Owed& o : owed)
                        if (o.list) answer(o.queue, o.message, 0);
                        else left.push_back(o);
                    owed = left;
                }
            }
            return answer(queue, message, 0);
        }
        expect(in_bytes == 32 && (in & 31) == 0 && in >= room_from && in < room_to, "a request about a device");
        FakeDrive* const drive = find(raw(in));
        if (drive == nullptr || !drive->plugged) return answer(queue, message, kInvalid);
        const u32 kind = raw_byte(in + 8);
        switch (command) {
        case 3: {
            expect(out_bytes == 0xC0, "the descriptors");
            if (kind >= drive->alternates) return answer(queue, message, kInvalid);
            const bool storage = drive->is_storage && kind == drive->storage_alternate;
            back.assign(20, 0);
            put32(back, 0x12010200);
            put32(back, 0x00000040);
            put32(back, drive->vendor_product);
            put32(back, 0x01000102);
            put32(back, 0x03010000);
            put32(back, 0x09020020);
            put32(back, 0x01000080 | drive->configuration << 16);
            put32(back, 0x32000000);
            put32(back, 0x09040300 | (kind + drive->first_alternate));  // interface 3
            put32(back, 0x03080600 | (storage ? 0x50 : 0x62));
            put32(back, 0);
            // An interrupt endpoint, and something of the vendor's in between.
            put32(back, 0x07058303);
            put32(back, 0x00080A00);
            put32(back, 0x06240102);
            put32(back, 0x03040000);
            put32(back, 0x07050002 | drive->in << 8);
            put32(back, 0x02000000);
            put32(back, 0x07050002 | drive->out << 8);
            put32(back, 0x02000000);
            back.resize(0xC0);
            write(out, back);
            return answer(queue, message, 0);
        }
        case 16: expect(raw(in + 8) == 1, "a resume"); return answer(queue, message, kInvalid);  // it runs already
        case 17: {
            ++cancels;
            bool any = false;
            std::vector<Owed> left;
            for (const Owed& o : owed) {
                const bool is_it = o.cancellable && o.device == drive->id &&
                                   (kind == o.endpoint || (kind < 3 && kind == (o.endpoint == 0 ? 0u : o.endpoint & 0x80 ? 1u : 2u)));
                if (is_it) {
                    any = true;
                    answer(o.queue, o.message, kCancelled);
                } else {
                    left.push_back(o);
                }
            }
            owed = left;
            if (drive->step == FakeDrive::Halted && (kind == 1 || kind == drive->in) &&
                drive->refuses == FakeDrive::Cancelled)
                drive->step = FakeDrive::Status;
            if (kind == 1 || kind == drive->in) drive->status_waits = false;
            if (drive->was_reset && kind != 0) {
                drive->step = FakeDrive::Idle;
                drive->was_reset = false;
            }
            return answer(queue, message, any ? 0 : kInvalid);
        }
        default: return wrong("request " + std::to_string(command));
        }
    }

    void ioctlv(u32 fd, u32 command, u32 ins, u32 outs, u32 vectors, u32 queue, u32 message) {
        expect(fd == kHandle && handle_open, "a transfer without a handle");
        const u32 in = raw(vectors), data = raw(vectors + 8), bytes = raw(vectors + 12);
        expect(raw(vectors + 4) == 64 && (in & 31) == 0, "a transfer's message");
        check_room(data, bytes, "a transfer");
        FakeDrive* const drive = find(raw(in));
        if (drive == nullptr) return wrong("a transfer to a device that never was");
        if (!drive->plugged) return answer(queue, message, kGone);
        if (command == 18) {
            const u32 setup = raw(in + 8);
            expect(raw(in + 16) == data && (raw(in + 12) & 0xFFFF) == bytes, "a control message");
            expect(setup >> 31 ? ins == 1 && outs == 1 : ins == 2 && outs == 0, "its vectors");
            const u32 index = raw(in + 12) >> 16;
            if (drive->deaf) return owed.push_back({queue, message, data, bytes, true, false, drive->id, 0});
            if (setup == 0x21FF0000) {
                expect(index == 3 && bytes == 0, "a reset");
                ++resets;
                drive->was_reset = true;
            } else if (setup == 0x80080000) {
                expect(bytes == 1, "the configuration");
                write(data, {static_cast<std::uint8_t>(drive->chosen)});
            } else if (setup == (0x00090000 | drive->configuration)) {
                drive->chosen = drive->configuration;
            } else if (setup >> 16 == 0x010B) {
                expect(index == 3, "an alternate setting");
                drive->alternate = setup & 0xFF;
            } else {
                wrong("control message " + std::to_string(setup));
            }
            return answer(queue, message, bytes == 0 ? 0 : bytes + 8);  // as saoirse has seen it
        }
        expect(command == 21, "transfer " + std::to_string(command));
        const u32 endpoint = raw_byte(in + 18);
        expect(raw(in + 8) == data && raw(in + 12) == bytes << 16 && bytes <= 0x4000, "a bulk message");
        expect(endpoint & 0x80 ? ins == 1 && outs == 1 : ins == 2 && outs == 0, "its vectors");
        expect(endpoint == drive->in || endpoint == drive->out, "its endpoint");
        expect(drive->alternate == drive->first_alternate + drive->storage_alternate && drive->chosen == drive->configuration, "the drive's setting");
        ++bulks;
        Fault now = None;
        if (fault != None && fault_at-- <= 0 && fault_times != 0) {
            now = fault;
            if (fault_times > 0) --fault_times;
            fault_at = fault_from;
        }
        const Owed silent = {queue, message, data, bytes, now != Lost, false, drive->id, endpoint};
        if (now == Unplug) {
            drive->plugged = false;
            return answer(queue, message, kGone);
        }
        if (drive->deaf || now == Silent || now == Lost) {
            drive->step = FakeDrive::Broken;
            return owed.push_back(silent);
        }
        // Its status is stalled, and still there once that is cleared.
        if (now == StatusOnce && drive->step == FakeDrive::Status) {
            drive->status_waits = true;
            return answer(queue, message, kStall);
        }
        if (drive->status_waits) return answer(queue, message, kStall);
        if (now == Stall) drive->step = FakeDrive::Broken;
        if (drive->step == FakeDrive::Broken) return answer(queue, message, kStall);
        answer(queue, message, endpoint & 0x80 ? give(*drive, data, bytes, now) : take(*drive, data, bytes, now));
    }

    // A command. There is nothing else a program may send to a drive.
    u32 take(FakeDrive& drive, u32 data, u32 bytes, Fault now) {
        expect(drive.step == FakeDrive::Idle && bytes == 31 && raw(data) == 0x55534243, "a command");
        if (now != None && now != Refuse && now != Extra) {
            drive.step = FakeDrive::Broken;
            return now == Short ? 30 : kStall;
        }
        drive.tag = raw(data + 4);
        drive.bytes = swapped(raw(data + 8));
        expect(raw_byte(data + 12) == 0x80, "a command that writes");
        expect(raw_byte(data + 13) == drive.lun, "the logical unit");
        const auto cdb = [&](u32 i) { return raw_byte(data + 15 + i); };
        drive.command = cdb(0);
        ++commands[drive.command];
        drive.sent = drive.status = 0;
        bool refused = now == Refuse;
        if (refused) drive.sense = refuse_sense;
        if (drive.stopped && drive.command != 0x03 && drive.command != 0x1B &&
            !(drive.only_reads_wait && drive.command != 0x28)) {
            drive.sense = 0x020402;
            refused = true;
        } else if (drive.not_ready != 0 && drive.command != 0x03) {
            --drive.not_ready;
            refused = true;
        }
        switch (drive.command) {
        case 0x00:
            expect(raw_byte(data + 14) == 6 && drive.bytes == 0, "TEST UNIT READY");
            break;
        case 0x03: expect(raw_byte(data + 14) == 6 && drive.bytes == 18 && cdb(4) == 18, "REQUEST SENSE"); break;
        case 0x1B: {
            // Start, and nothing else: no other byte of this may ever change.
            const u32 wake[16] = {0x1B, 1, 0, 0, 1, 0};
            for (u32 i = 0; i < 16; ++i) expect(cdb(i) == wake[i], "START STOP UNIT's bytes");
            expect(raw_byte(data + 14) == 6 && drive.bytes == 0, "START STOP UNIT");
            expect(drive.stopped, "a start that the drive did not ask for");
            if (drive.start_is_silent) {
                drive.deaf = true;
                return 31;
            }
            if (drive.rejects_start) {
                drive.sense = 0x052000;
                refused = true;
            } else {
                drive.stopped = drive.only_reads_wait;
                drive.sense = 0x020401;
                drive.not_ready = drive.turns_after;
            }
            break;
        }
        case 0x25: expect(raw_byte(data + 14) == 10 && drive.bytes == 8, "READ CAPACITY"); break;
        case 0x28: {
            ++sector_reads;
            drive.sector = cdb(2) << 24 | cdb(3) << 16 | cdb(4) << 8 | cdb(5);
            const u32 count = cdb(7) << 8 | cdb(8);
            expect(raw_byte(data + 14) == 10 && cdb(1) == drive.lun << 5 && cdb(6) == 0 && cdb(9) == 0, "READ");
            expect(count != 0 && count <= 64 && drive.bytes == count * 512, "READ's length");
            expect(drive.sector <= drive.last_sector && count - 1 <= drive.last_sector - drive.sector, "READ's sectors");
            break;
        }
        // Above all none that writes.
        default: wrong("command " + std::to_string(drive.command)); break;
        }
        if (refused) drive.status = 1;
        drive.step = drive.bytes == 0 ? FakeDrive::Status : refused ? FakeDrive::Halted : FakeDrive::Data;
        return 31;
    }
    // Its data, or its status.
    u32 give(FakeDrive& drive, u32 data, u32 bytes, Fault now) {
        std::vector<std::uint8_t> back;
        if (drive.step == FakeDrive::Data) {
            if (drive.command == 0x25) {
                put32(back, drive.last_sector);
                put32(back, drive.sector_bytes);
            } else if (drive.command == 0x03) {
                back.assign(18, 0);
                back[0] = 0x70;
                back[2] = static_cast<std::uint8_t>(drive.sense >> 16);
                back[12] = static_cast<std::uint8_t>(drive.sense >> 8);
                back[13] = static_cast<std::uint8_t>(drive.sense);
                back.resize(drive.sense_bytes);
            } else {
                for (u32 i = 0; i < drive.bytes; i += 4) put32(back, drive.word(drive.sector + i / 512, i / 4 % 128));
            }
            back.erase(back.begin(), back.begin() + drive.sent);
            if (back.size() > bytes) back.resize(bytes);
            if (now == Short) back.resize(back.size() / 2 & ~3u);
            write(data, back);
            drive.sent += static_cast<u32>(back.size());
            if (now == Short || drive.sent == drive.bytes || drive.command == 0x03) drive.step = FakeDrive::Status;
            if (now == Extra) return bytes + 1;
            return static_cast<u32>(back.size());
        }
        if (drive.step == FakeDrive::Halted && drive.refuses == FakeDrive::Empty) {
            drive.step = FakeDrive::Status;
            return 0;
        }
        if (drive.step != FakeDrive::Status) return kStall;
        put32(back, now == Mark ? 0x55534243 : 0x55534253);
        put32(back, now == Tag ? drive.tag ^ 0x01000000 : drive.tag);
        put32(back, swapped(drive.says_all_sent ? 0 : drive.bytes - drive.sent + (now == Residue ? 512 : 0)));
        back.push_back(static_cast<std::uint8_t>(now == Phase ? 2 : drive.status));
        if (now == Short) back.resize(12);
        if (back.size() > bytes) back.resize(bytes);
        write(data, back);
        drive.step = now == Phase || now == Tag || now == Mark || now == Short || now == Extra ? FakeDrive::Broken : FakeDrive::Idle;
        return now == Extra ? bytes + 1 : static_cast<u32>(back.size());
    }
};

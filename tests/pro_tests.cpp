// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The Wii U Pro Controller translator (runtime/rtpro.h): links followed
// from HCI events, the reporting mode asked for, the extension ID, the
// calibration reads, the acknowledgements and the data reports rebuilt as
// a Classic Controller's; what a Pro cannot take (the Wii Remote's
// memory, IR camera and speaker) sent as something it can and answered as
// a Wii Remote would; the extension's encryption, with made-up lookup
// tables (a game's own are never in the repository).
#include "rtpro.h"

#include <cstdint>
#include <iostream>
#include <utility>
#include <vector>

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << +(a) << " != " << +(b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using Bytes = std::vector<std::uint8_t>;

namespace {

constexpr std::uint16_t kPro = 0x0021, kRemote = 0x0022;
const std::uint8_t kProAddress[6] = {0x93, 0x11, 0x22, 0x33, 0x44, 0x55};    // as in SYSCONF
const std::uint8_t kOtherAddress[6] = {0x15, 0x66, 0x77, 0x88, 0x99, 0xAA};

// An ACL packet: the handle (first fragment), the lengths, CID 0x0041.
Bytes Acl(std::uint16_t handle, const Bytes& report) {
    const std::size_t n = report.size();
    Bytes b = {static_cast<std::uint8_t>(handle), static_cast<std::uint8_t>(0x20 | (handle >> 8)),
               static_cast<std::uint8_t>(n + 4), static_cast<std::uint8_t>((n + 4) >> 8),
               static_cast<std::uint8_t>(n), static_cast<std::uint8_t>(n >> 8), 0x41, 0x00};
    b.insert(b.end(), report.begin(), report.end());
    return b;
}

// Connection Complete for `handle` from `address` (HCI order: reversed).
void Connect(rtpro_state& st, std::uint16_t handle, const std::uint8_t* address) {
    Bytes e = {0x03, 11, 0x00, static_cast<std::uint8_t>(handle), static_cast<std::uint8_t>(handle >> 8)};
    for (int i = 5; i >= 0; --i) e.push_back(address[i]);
    e.push_back(0x01);
    e.push_back(0x00);
    rtpro_event(&st, kProAddress, 1, e.data(), static_cast<std::uint32_t>(e.size()));
}

// A read reply: a1 21 00 00 SE AH AL and 16 data bytes.
Bytes ReadReply(std::uint32_t addr16, std::uint32_t len, std::uint32_t error, const Bytes& data) {
    Bytes r = {0xA1, 0x21, 0x00, 0x00, static_cast<std::uint8_t>(((len - 1) << 4) | error),
               static_cast<std::uint8_t>(addr16 >> 8), static_cast<std::uint8_t>(addr16)};
    for (std::size_t i = 0; i < 16; ++i) r.push_back(i < data.size() ? data[i] : 0);
    return r;
}

std::uint32_t In(rtpro_state& st, Bytes& acl, std::uint32_t* what = nullptr) {
    std::uint32_t w = 0;
    const std::uint32_t n = rtpro_acl_in(&st, acl.data(), static_cast<std::uint32_t>(acl.size()),
                                         static_cast<std::uint32_t>(acl.size()), &w);
    if (what) *what = w;
    return n;
}

// The packet as the translator sends it on, in a buffer of `room` bytes
// (it may come out shorter, or take the room a 32-byte aligned buffer has).
// The buffer can hold more than the packet, as a game's largest report can.
std::uint32_t OutIn(rtpro_state& st, Bytes& acl, std::uint32_t room) {
    const std::uint32_t packet = static_cast<std::uint32_t>(acl.size());
    if (acl.size() < room) acl.resize(room, 0x00);
    std::uint32_t size = packet;
    const std::uint32_t what = rtpro_acl_out(&st, acl.data(), &size, room);
    acl.resize(size);
    return what;
}

// The packet as the translator sends it on, in a buffer the size of the
// packet only (no room to grow).
std::uint32_t Out(rtpro_state& st, Bytes& acl) {
    return OutIn(st, acl, static_cast<std::uint32_t>(acl.size()));
}

// The Pro Controller's eleven bytes: sticks (12 bits LE), buttons (active low).
Bytes ProBytes(int lx, int rx, int ly, int ry, std::uint8_t b8, std::uint8_t b9) {
    return {static_cast<std::uint8_t>(lx), static_cast<std::uint8_t>(lx >> 8), static_cast<std::uint8_t>(rx),
            static_cast<std::uint8_t>(rx >> 8), static_cast<std::uint8_t>(ly), static_cast<std::uint8_t>(ly >> 8),
            static_cast<std::uint8_t>(ry), static_cast<std::uint8_t>(ry >> 8), b8, b9, 0xFF};
}

void test_links() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kPro, kProAddress);
    Connect(st, kRemote, kOtherAddress);
    EXPECT_EQ(st.pros, 1u);
    // The Pro's mode request becomes 0x34; a Wii Remote's is left alone.
    Bytes mode = Acl(kPro, {0xA2, 0x12, 0x04, 0x37});
    EXPECT_TRUE(Out(st, mode) & RTPRO_CHANGED);
    EXPECT_EQ(mode[11], 0x34);
    Bytes remote = Acl(kRemote, {0xA2, 0x12, 0x04, 0x37});
    EXPECT_EQ(Out(st, remote) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(remote[11], 0x37);
    // Disconnection forgets the link.
    const Bytes gone = {0x05, 4, 0x00, static_cast<std::uint8_t>(kPro), 0x00, 0x13};
    rtpro_event(&st, kProAddress, 1, gone.data(), static_cast<std::uint32_t>(gone.size()));
    Bytes again = Acl(kPro, {0xA2, 0x12, 0x04, 0x37});
    EXPECT_EQ(Out(st, again) & RTPRO_CHANGED, 0u);
}

// The game's own mode went out before the link was known to be a Pro, so
// the controller is in a mode too short to translate. The next report that
// expects no answer becomes the corrective 0x12, and the game keeps asking
// for its mode.
void test_late_pro() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kRemote, kOtherAddress);
    Bytes mode = Acl(kRemote, {0xA2, 0x12, 0x04, 0x37});
    EXPECT_EQ(Out(st, mode) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(mode[11], 0x37);
    EXPECT_EQ(st.links[0].physical_mode, 0x37);
    // The ID read says it is a Pro Controller.
    Bytes read = Acl(kRemote, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    Out(st, read);
    Bytes reply = Acl(kRemote, ReadReply(0x00FA, 6, 0, {0x00, 0x00, 0xA4, 0x20, 0x01, 0x20}));
    In(st, reply);
    EXPECT_EQ(st.links[0].pro, RTPRO_BY_ID);
    EXPECT_EQ(st.late_pros, 1u);
    EXPECT_EQ(st.links[0].needs_mode, 1u);
    // A data report in that short mode passes through: the Pro's raw bytes.
    Bytes shortr = Acl(kRemote, {0xA1, 0x37, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
    In(st, shortr);
    EXPECT_EQ(st.short_reports, 1u);
    // The next rumble report, no acknowledgement asked, could carry the
    // fix, but a 3-byte report's packet is 11 bytes and the corrective
    // 0x12 needs 12: with no room to grow it stays owed.
    Bytes tight = Acl(kRemote, {0xA2, 0x10, 0x01});
    EXPECT_EQ(OutIn(st, tight, static_cast<std::uint32_t>(tight.size())) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(tight.size(), 11u);
    EXPECT_EQ(st.links[0].needs_mode, 1u);
    EXPECT_EQ(st.late_skipped, 1u);
    // A buffer that starts on a 32-byte line owns its first 32 bytes, so
    // the same report now carries the fix.
    Bytes rumble = Acl(kRemote, {0xA2, 0x10, 0x01});
    EXPECT_TRUE(OutIn(st, rumble, 32) & RTPRO_CHANGED);
    EXPECT_EQ(rumble.size(), 12u);
    EXPECT_EQ(rumble[2], 8);   // ACL length
    EXPECT_EQ(rumble[4], 4);   // L2CAP length
    EXPECT_EQ(rumble[9], 0x12);
    EXPECT_EQ(rumble[10], 0x05);  // the game's continuous bit and the rumble bit
    EXPECT_EQ(rumble[11], 0x34);
    EXPECT_EQ(st.late_modes, 1u);
    EXPECT_EQ(st.links[0].needs_mode, 0u);
    EXPECT_EQ(st.links[0].physical_mode, RTPRO_MODE);
    // The Pro now answers 0x34; the game still gets its 0x37.
    const Bytes pro = ProBytes(0x800, 0x800, 0x800, 0x800, 0xFF, 0xEF);
    Bytes r = {0xA1, 0x34, 0x00, 0x00};
    r.insert(r.end(), pro.begin(), pro.end());
    r.resize(23, 0x00);
    Bytes acl = Acl(kRemote, r);
    In(st, acl);
    EXPECT_EQ(acl[9], 0x37);
}

// Only a report that can carry the fix without losing anything takes it:
// a rumble report, or an LED report whose LEDs are already what the game
// last set, and only when no acknowledgement is asked (wiibrew: a 0x22
// answers a report whose first byte has bit 1 set).
// Issue #216 (CodeRabbit on #508): the camera switched on while the link
// was not yet known to be a Pro is still in its status once it is.
void test_late_pro_camera() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kRemote, kOtherAddress);
    Bytes camera = Acl(kRemote, {0xA2, 0x13, 0x04});
    EXPECT_EQ(Out(st, camera) & RTPRO_CHANGED, 0u);  // a Wii Remote's, as it is
    Bytes speaker = Acl(kRemote, {0xA2, 0x14, 0x04});
    EXPECT_EQ(Out(st, speaker) & RTPRO_CHANGED, 0u);
    Bytes read = Acl(kRemote, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    Out(st, read);
    Bytes reply = Acl(kRemote, ReadReply(0x00FA, 6, 0, {0x00, 0x00, 0xA4, 0x20, 0x01, 0x20}));
    In(st, reply);
    EXPECT_EQ(st.links[0].pro, RTPRO_BY_ID);
    Bytes status = Acl(kRemote, {0xA1, 0x20, 0x00, 0x00, 0x02, 0x00, 0x00, 0xC0});
    In(st, status);
    EXPECT_EQ(status[12], 0x0E);  // the camera and the speaker
}

void test_late_pro_choices() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kRemote, kOtherAddress);
    Bytes mode = Acl(kRemote, {0xA2, 0x12, 0x04, 0x37});
    Out(st, mode);
    Bytes read = Acl(kRemote, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    Out(st, read);
    Bytes reply = Acl(kRemote, ReadReply(0x00FA, 6, 0, {0x00, 0x00, 0xA4, 0x20, 0x01, 0x20}));
    In(st, reply);
    EXPECT_EQ(st.links[0].needs_mode, 1u);
    // LEDs that change: sent as they are, and remembered.
    Bytes leds = Acl(kRemote, {0xA2, 0x11, 0x10});
    EXPECT_EQ(Out(st, leds) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(leds[9], 0x11);
    EXPECT_EQ(st.links[0].leds, 0x10);
    EXPECT_EQ(st.links[0].needs_mode, 1u);
    // The same LEDs with the acknowledgement bit: not taken either.
    Bytes acked = Acl(kRemote, {0xA2, 0x11, 0x12});
    EXPECT_EQ(Out(st, acked) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(st.links[0].needs_mode, 1u);
    // A rumble report asking for an acknowledgement: not taken.
    Bytes acked_rumble = Acl(kRemote, {0xA2, 0x10, 0x03});
    EXPECT_EQ(Out(st, acked_rumble) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(st.links[0].needs_mode, 1u);
    // The same LEDs, no acknowledgement: the fix goes in its place (the
    // game's buffer has room for the one more byte, as above).
    Bytes takes = Acl(kRemote, {0xA2, 0x11, 0x10});
    takes.resize(12, 0x00);
    EXPECT_TRUE(Out(st, takes) & RTPRO_CHANGED);
    EXPECT_EQ(takes[9], 0x12);
    EXPECT_EQ(takes[10], 0x04);
    EXPECT_EQ(takes[11], 0x34);
    EXPECT_EQ(st.links[0].needs_mode, 0u);
}

// A link known to be a Pro from its address was in 0x34 from the start; no
// corrective request is ever owed.
void test_known_pro_needs_no_fix() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kPro, kProAddress);
    Bytes mode = Acl(kPro, {0xA2, 0x12, 0x04, 0x37});
    EXPECT_TRUE(Out(st, mode) & RTPRO_CHANGED);
    EXPECT_EQ(mode[11], RTPRO_MODE);
    Bytes read = Acl(kPro, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    Out(st, read);
    Bytes reply = Acl(kPro, ReadReply(0x00FA, 6, 0, {0x00, 0x00, 0xA4, 0x20, 0x01, 0x20}));
    In(st, reply);
    EXPECT_EQ(st.late_pros, 0u);
    EXPECT_EQ(st.links[0].needs_mode, 0u);
    Bytes rumble = Acl(kPro, {0xA2, 0x10, 0x00});
    EXPECT_EQ(Out(st, rumble) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(rumble[9], 0x10);
    EXPECT_EQ(st.late_modes, 0u);
}

// The first reporting mode requests are kept for the log, with whether the
// link was known to be a Pro and whether the mode was changed.
void test_mode_log() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kRemote, kOtherAddress);
    Bytes mode = Acl(kRemote, {0xA2, 0x12, 0x04, 0x37});
    Out(st, mode);
    EXPECT_EQ(st.mode_requests, 1u);
    EXPECT_EQ(st.mode_log[0].handle, kRemote);
    EXPECT_EQ(st.mode_log[0].mode, 0x37);
    EXPECT_EQ(st.mode_log[0].continuous, 0x04);
    EXPECT_EQ(st.mode_log[0].pro, 0u);
    EXPECT_EQ(st.mode_log[0].rewritten, 0u);
    Bytes read = Acl(kRemote, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    Out(st, read);
    Bytes reply = Acl(kRemote, ReadReply(0x00FA, 6, 0, {0x00, 0x00, 0xA4, 0x20, 0x01, 0x20}));
    In(st, reply);
    // 0x34 already: nothing to change, but now known to be a Pro.
    Bytes same = Acl(kRemote, {0xA2, 0x12, 0x00, 0x34});
    EXPECT_EQ(Out(st, same) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(st.mode_log[1].handle, kRemote);
    EXPECT_EQ(st.mode_log[1].mode, 0x34);
    EXPECT_EQ(st.mode_log[1].continuous, 0u);
    EXPECT_EQ(st.mode_log[1].pro, 1u);
    EXPECT_EQ(st.mode_log[1].rewritten, 0u);
    // A different mode is changed.
    Bytes changed = Acl(kRemote, {0xA2, 0x12, 0x04, 0x37});
    EXPECT_TRUE(Out(st, changed) & RTPRO_CHANGED);
    EXPECT_EQ(st.mode_log[2].handle, kRemote);
    EXPECT_EQ(st.mode_log[2].mode, 0x37);
    EXPECT_EQ(st.mode_log[2].pro, 1u);
    EXPECT_EQ(st.mode_log[2].rewritten, 1u);
    EXPECT_EQ(st.mode_requests, 3u);
    // Only the first eight are kept, the rest counted.
    for (int i = 0; i < 10; ++i) {
        Bytes more = Acl(kRemote, {0xA2, 0x12, 0x00, 0x31});
        Out(st, more);
    }
    EXPECT_EQ(st.mode_requests, 13u);
    EXPECT_EQ(st.mode_log[7].mode, 0x31);
    // A write to the extension's data-format register is counted.
    Bytes fe = {0xA2, 0x16, 0x04, 0xA4, 0x00, 0xFE, 0x01, 0x05};
    fe.resize(23, 0);
    Bytes fe_acl = Acl(kRemote, fe);
    Out(st, fe_acl);
    EXPECT_EQ(st.fe_writes, 1u);
    EXPECT_EQ(st.fe_last, 0x05);
}

void test_extension_id() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kRemote, kOtherAddress);  // not known by address
    Bytes read = Acl(kRemote, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    Out(st, read);
    Bytes reply = Acl(kRemote, ReadReply(0x00FA, 6, 0, {0x00, 0x00, 0xA4, 0x20, 0x01, 0x20}));
    std::uint32_t what = 0;
    In(st, reply, &what);
    EXPECT_TRUE(what & RTPRO_CHANGED);
    // An original Classic Controller's ID, not a Classic Controller Pro's
    // (01 00 ...): a Mario Kart Wii cheat for the Classic Controller's
    // buttons did nothing with that one.
    const std::uint8_t want[6] = {0x00, 0x00, 0xA4, 0x20, 0x01, 0x01};
    for (int i = 0; i < 6; ++i) EXPECT_EQ(reply[15 + i], want[i]);
    EXPECT_EQ(st.pros, 1u);
    // A real Classic Controller's ID is left as it is.
    rtpro_state other;
    rtpro_init(&other);
    Connect(other, kRemote, kOtherAddress);
    Bytes read2 = Acl(kRemote, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    Out(other, read2);
    Bytes classic = Acl(kRemote, ReadReply(0x00FA, 6, 0, {0x00, 0x00, 0xA4, 0x20, 0x01, 0x01}));
    In(other, classic, &what);
    EXPECT_EQ(what & RTPRO_CHANGED, 0u);
    EXPECT_EQ(other.pros, 0u);
}

void test_calibration() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kPro, kProAddress);
    // The Wii Remote's accelerometer calibration, in its memory, which a
    // Pro has not got: a read of the extension's calibration goes instead.
    Bytes read = Acl(kPro, {0xA2, 0x17, 0x00, 0x00, 0x00, 0x16, 0x00, 0x0A});
    EXPECT_TRUE(Out(st, read) & RTPRO_CHANGED);
    EXPECT_EQ(read[10], 0x04);
    EXPECT_EQ(read[11], 0xA4);
    EXPECT_EQ(read[12], 0x00);
    EXPECT_EQ(read[13], 0x20);
    EXPECT_EQ(read[15], 0x0A);
    Bytes reply = Acl(kPro, ReadReply(0x0020, 10, 0, Bytes(16, 0x33)));
    std::uint32_t what = 0;
    In(st, reply, &what);
    EXPECT_TRUE(what & RTPRO_CHANGED);
    EXPECT_EQ(reply[12], 0x90);  // 10 bytes, no error
    EXPECT_EQ(reply[13], 0x00);
    EXPECT_EQ(reply[14], 0x16);  // at the address the game asked for
    EXPECT_EQ(reply[15], 0x80);
    EXPECT_EQ(reply[19], 0x9A);
    unsigned sum = 0;
    for (int i = 0; i < 9; ++i) sum += reply[15 + i];
    EXPECT_EQ(reply[24], static_cast<std::uint8_t>(sum + 0x55));
    // The Classic Controller's, 32 bytes in two answers.
    Bytes cread = Acl(kPro, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0x20, 0x00, 0x20});
    Out(st, cread);
    for (std::uint32_t half = 0; half < 2; ++half) {
        Bytes r = Acl(kPro, ReadReply(0x0020 + 16 * half, 16, 0, Bytes(16, 0x33)));
        In(st, r);
        EXPECT_EQ(r[15], 0xE0);
        EXPECT_EQ(r[16], 0x20);
        EXPECT_EQ(r[17], 0x80);
        unsigned s = 0;
        for (int i = 0; i < 14; ++i) s += r[15 + i];
        EXPECT_EQ(r[29], static_cast<std::uint8_t>(s + 0x55));
        EXPECT_EQ(r[30], static_cast<std::uint8_t>(s + 0xAA));
    }
    EXPECT_EQ(st.calibrations, 2u);
    EXPECT_EQ(st.memory_reads, 1u);
    // An acknowledgement's error is cleared on the Pro only.
    Bytes ack = Acl(kPro, {0xA1, 0x22, 0x00, 0x00, 0x16, 0x03});
    In(st, ack);
    EXPECT_EQ(ack[13], 0);
}

// A refused read has no later parts. Only replace it if the complete
// remaining calibration fits in the one answer the controller supplied.
void test_refused_calibration() {
    for (std::uint32_t count : {1u, 6u, 16u, 32u}) {
        rtpro_state st;
        rtpro_init(&st);
        Connect(st, kPro, kProAddress);
        Bytes read = Acl(kPro, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0x20, 0x00,
                               static_cast<std::uint8_t>(count)});
        Out(st, read);
        Bytes reply = Acl(kPro, ReadReply(0x0020, 16, 7, Bytes(16, 0)));
        const Bytes before = reply;
        In(st, reply);
        if (count <= 16u) {
            EXPECT_EQ(reply[12], (count - 1u) << 4);
            EXPECT_EQ(reply[15], 0xE0);
        } else {
            // A success with only 16 of the requested 32 bytes leaves the
            // game's read waiting forever; keep the terminal error instead.
            EXPECT_TRUE(reply == before);
        }
    }

    // EEPROM reads also use the Pro's calibration as a stand-in. Its
    // terminal error must keep the game's address and end the whole read.
    for (std::uint32_t count : {10u, 32u}) {
        rtpro_state memory;
        rtpro_init(&memory);
        Connect(memory, kPro, kProAddress);
        Bytes read = Acl(kPro, {0xA2, 0x17, 0x00, 0x00, 0x00, 0x16, 0x00,
                               static_cast<std::uint8_t>(count)});
        Out(memory, read);
        Bytes reply = Acl(kPro, ReadReply(0x0020, 16, 7, Bytes(16, 0)));
        In(memory, reply);
        EXPECT_EQ(reply[13], 0x00);
        EXPECT_EQ(reply[14], 0x16);
        EXPECT_EQ(reply[12], count <= 16u ? (count - 1u) << 4 : 0xF7u);
    }

    // An error on the final part can still be answered in full.
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kPro, kProAddress);
    Bytes read = Acl(kPro, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0x20, 0x00, 0x20});
    Out(st, read);
    Bytes first = Acl(kPro, ReadReply(0x0020, 16, 0, Bytes(16, 0)));
    In(st, first);
    Bytes last = Acl(kPro, ReadReply(0x0030, 16, 7, Bytes(16, 0)));
    In(st, last);
    EXPECT_EQ(last[12], 0xF0);
    EXPECT_EQ(last[15], 0xE0);

    // A read straddling the end of calibration must retain its error.
    Bytes crossing = Acl(kPro, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0x3F, 0x00, 0x02});
    Out(st, crossing);
    Bytes failed = Acl(kPro, ReadReply(0x003F, 16, 7, Bytes(16, 0)));
    const Bytes before = failed;
    In(st, failed);
    EXPECT_TRUE(failed == before);
}

// A Pro hangs up on a read of the Wii Remote's memory (a tester's trace:
// the firmware probe at 0x1770), and has no IR camera or speaker.
void test_stand_ins() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kPro, kProAddress);
    // The firmware probe: past the end of the memory, so error 8, as a Wii
    // Remote answers it.
    Bytes probe = Acl(kPro, {0xA2, 0x17, 0x00, 0x00, 0x17, 0x70, 0x00, 0x01});
    Out(st, probe);
    EXPECT_EQ(probe[10], 0x04);
    EXPECT_EQ(probe[11], 0xA4);
    EXPECT_EQ(probe[13], 0x20);
    EXPECT_EQ(probe[15], 0x01);
    Bytes answer = Acl(kPro, ReadReply(0x0020, 1, 0, Bytes(16, 0x33)));
    In(st, answer);
    EXPECT_EQ(answer[12], 0xF8);
    EXPECT_EQ(answer[13], 0x17);
    EXPECT_EQ(answer[14], 0x70);
    EXPECT_EQ(answer[15], 0x00);
    // 56 bytes from 0x2A: four answers, at the game's addresses, erased.
    Bytes block = Acl(kPro, {0xA2, 0x17, 0x00, 0x00, 0x00, 0x2A, 0x00, 0x38});
    Out(st, block);
    EXPECT_EQ(block[15], 0x38);
    for (std::uint32_t part = 0; part < 4; ++part) {
        const std::uint32_t len = part < 3 ? 16 : 8;
        Bytes r = Acl(kPro, ReadReply(0x0020 + 16 * part, len, 0, Bytes(16, 0x33)));
        In(st, r);
        EXPECT_EQ(r[12], static_cast<std::uint8_t>((len - 1) << 4));
        EXPECT_EQ(r[14], static_cast<std::uint8_t>(0x2A + 16 * part));
        EXPECT_EQ(r[15], 0xFF);
    }
    EXPECT_EQ(st.memory_reads, 2u);
    // The LEDs pass, and are remembered.
    Bytes leds = Acl(kPro, {0xA2, 0x11, 0x12});
    EXPECT_EQ(Out(st, leds) & RTPRO_CHANGED, 0u);
    // The IR camera on, an acknowledgement asked: a status request goes, and
    // its answer comes back as that acknowledgement.
    Bytes ir = Acl(kPro, {0xA2, 0x13, 0x06});
    EXPECT_TRUE(Out(st, ir) & RTPRO_CHANGED);
    EXPECT_EQ(ir[9], 0x15);
    EXPECT_EQ(ir[10], 0x00);
    // The game's own status request after it: answered as it is.
    Bytes status = Acl(kPro, {0xA2, 0x15, 0x00});
    EXPECT_EQ(Out(st, status) & RTPRO_CHANGED, 0u);
    // A write to the IR camera's registers (always acknowledged): shorter.
    Bytes write = Acl(kPro, {0xA2, 0x16, 0x04, 0xB0, 0x00, 0x30, 0x01, 0x08, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    Out(st, write);
    EXPECT_EQ(write.size(), 11u);
    EXPECT_EQ(write[2], 7);  // ACL length
    EXPECT_EQ(write[4], 3);  // L2CAP length
    EXPECT_EQ(write[9], 0x15);
    // Speaker data, no acknowledgement: the LEDs again.
    Bytes speaker = Acl(kPro, {0xA2, 0x18, 0xA0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20});
    Out(st, speaker);
    EXPECT_EQ(speaker.size(), 11u);
    EXPECT_EQ(speaker[9], 0x11);
    EXPECT_EQ(speaker[10], 0x10);
    EXPECT_EQ(st.replaced, 3u);
    // The three status answers, in order: the IR camera's acknowledgement,
    // the game's status, the write's acknowledgement.
    const Bytes status_answer = {0xA1, 0x20, 0x00, 0x08, 0x02, 0x00, 0x00, 0xC0};
    Bytes first = Acl(kPro, status_answer);
    EXPECT_EQ(In(st, first), 14u);
    EXPECT_EQ(first[9], 0x22);
    EXPECT_EQ(first[11], 0x08);  // the buttons kept
    EXPECT_EQ(first[12], 0x13);
    EXPECT_EQ(first[13], 0x00);
    Bytes second = Acl(kPro, status_answer);
    EXPECT_EQ(In(st, second), 16u);
    EXPECT_EQ(second[9], 0x20);
    // Issue #216: the game switched the camera on, so its status says so,
    // as a Wii Remote's would (the Pro's own flags say only "extension").
    EXPECT_EQ(second[12], 0x0A);
    Bytes third = Acl(kPro, status_answer);
    In(st, third);
    EXPECT_EQ(third[12], 0x16);
    // The camera off again and the speaker on (no acknowledgements asked):
    // the next status says exactly that.
    Bytes camera_off = Acl(kPro, {0xA2, 0x13, 0x00});
    Out(st, camera_off);
    Bytes speaker_on = Acl(kPro, {0xA2, 0x14, 0x04});
    Out(st, speaker_on);
    Bytes status_again = Acl(kPro, {0xA2, 0x15, 0x00});
    Out(st, status_again);
    Bytes fourth = Acl(kPro, {0xA1, 0x20, 0x00, 0x00, 0x0A, 0x00, 0x00, 0xC0});
    In(st, fourth);
    EXPECT_EQ(fourth[9], 0x20);
    EXPECT_EQ(fourth[12], 0x06);
    // A newer game looks for a Wii Motion Plus (Pro Evolution Soccer 2013:
    // 16 bytes at 0xA600F0). The Pro gets the stand-in read, and the game
    // gets error 7, no device, at its own address, in one part: 16 zeros
    // there made the game hang up at every connection.
    Bytes mplus = Acl(kPro, {0xA2, 0x17, 0x04, 0xA6, 0x00, 0xF0, 0x00, 0x10});
    EXPECT_TRUE(Out(st, mplus) & RTPRO_CHANGED);
    EXPECT_EQ(mplus[11], 0xA4);
    EXPECT_EQ(mplus[13], 0x20);
    Bytes mplus_answer = Acl(kPro, ReadReply(0x0020, 16, 0, Bytes(16, 0x33)));
    In(st, mplus_answer);
    EXPECT_EQ(mplus_answer[12], 0xF7);
    EXPECT_EQ(mplus_answer[13], 0x00);
    EXPECT_EQ(mplus_answer[14], 0xF0);
    EXPECT_EQ(mplus_answer[15], 0x00);
    for (std::size_t k = 16; k < mplus_answer.size(); ++k) EXPECT_EQ(mplus_answer[k], 0x00);
    // A longer look (32 bytes at 0xA60000): the Pro is asked for one byte,
    // so a single answer comes back, the error, and nothing after it.
    Bytes mplus_long = Acl(kPro, {0xA2, 0x17, 0x04, 0xA6, 0x00, 0x00, 0x00, 0x20});
    Out(st, mplus_long);
    EXPECT_EQ(mplus_long[14], 0x00);
    EXPECT_EQ(mplus_long[15], 0x01);
    Bytes mplus_long_answer = Acl(kPro, ReadReply(0x0020, 1, 0, Bytes(16, 0x33)));
    In(st, mplus_long_answer);
    EXPECT_EQ(mplus_long_answer[12], 0xF7);
    EXPECT_EQ(mplus_long_answer[13], 0x00);
    EXPECT_EQ(mplus_long_answer[14], 0x00);
    // Reads and writes of the extension's registers go to the Pro as they are.
    Bytes id = Acl(kPro, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0xFA, 0x00, 0x06});
    EXPECT_EQ(Out(st, id) & RTPRO_CHANGED, 0u);
    Bytes init = Acl(kPro, {0xA2, 0x16, 0x04, 0xA4, 0x00, 0xFB, 0x01, 0x00, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    EXPECT_EQ(Out(st, init) & RTPRO_CHANGED, 0u);
    // A Wii Remote keeps all of it.
    Connect(st, kRemote, kOtherAddress);
    Bytes remote_probe = Acl(kRemote, {0xA2, 0x17, 0x00, 0x00, 0x17, 0x70, 0x00, 0x01});
    EXPECT_EQ(Out(st, remote_probe) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(remote_probe[12], 0x17);
    Bytes remote_ir = Acl(kRemote, {0xA2, 0x13, 0x06});
    EXPECT_EQ(Out(st, remote_ir) & RTPRO_CHANGED, 0u);
    EXPECT_EQ(remote_ir[9], 0x13);
    // and its status reports are its own.
    Bytes remote_status = Acl(kRemote, {0xA1, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0});
    In(st, remote_status);
    EXPECT_EQ(remote_status[12], 0x00);
    Bytes remote_status_on = Acl(kRemote, {0xA1, 0x20, 0x00, 0x00, 0x0C, 0x00, 0x00, 0xC0});
    const Bytes remote_status_before = remote_status_on;
    In(st, remote_status_on);
    EXPECT_TRUE(remote_status_on == remote_status_before);
}

void test_classic_bytes() {
    // At rest, nothing pressed: sticks centred, bit 0 of byte 4 set.
    std::uint8_t c[6];
    const Bytes rest = ProBytes(0x800, 0x800, 0x800, 0x800, 0xFF, 0xFF);
    rtpro_classic(rest.data(), c);
    EXPECT_EQ(c[0] & 0x3F, 32);
    EXPECT_EQ(c[1] & 0x3F, 32);
    EXPECT_EQ(c[2] & 0x1F, 16);
    const int rx = ((c[0] >> 3) & 0x18) | ((c[1] >> 5) & 0x06) | (c[2] >> 7);
    EXPECT_EQ(rx, 16);
    EXPECT_EQ(c[3] & 0x1F, 0);  // R not pressed
    EXPECT_EQ(c[4], 0xFF);
    EXPECT_EQ(c[5], 0xFF);
    // Pushed all the way: left right and up, right stick left; A and L.
    const Bytes push = ProBytes(0x800 + 896, 0x800 - 896, 0x800 + 896, 0x800, 0xDF, 0xEF);
    rtpro_classic(push.data(), c);
    EXPECT_EQ(c[0] & 0x3F, 56);
    EXPECT_EQ(c[1] & 0x3F, 56);
    const int rx2 = ((c[0] >> 3) & 0x18) | ((c[1] >> 5) & 0x06) | (c[2] >> 7);
    EXPECT_EQ(rx2, 4);
    const int lt = ((c[2] >> 2) & 0x18) | (c[3] >> 5);
    EXPECT_EQ(lt, 31);
    EXPECT_EQ(c[4], 0xDF);  // L's bit cleared, as the Classic's
    EXPECT_EQ(c[5], 0xEF);  // A
    // Far past the end: clamped.
    const Bytes far = ProBytes(0xFFF, 0x000, 0x000, 0xFFF, 0xFF, 0xFF);
    rtpro_classic(far.data(), c);
    EXPECT_EQ(c[0] & 0x3F, 63);
    EXPECT_EQ(c[1] & 0x3F, 0);
    EXPECT_EQ(c[2] & 0x1F, 31);
}

void test_data_reports() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kPro, kProAddress);
    const Bytes pro = ProBytes(0x800, 0x800, 0x800, 0x800, 0xFF, 0xEF);
    const auto report34 = [&]() {
        Bytes r = {0xA1, 0x34, 0x00, 0x00};
        r.insert(r.end(), pro.begin(), pro.end());
        r.resize(23, 0x00);
        return Acl(kPro, r);
    };
    // The game asked for 0x37 (buttons, accelerometer, IR, 6 extension bytes).
    Bytes mode = Acl(kPro, {0xA2, 0x12, 0x04, 0x37});
    Out(st, mode);
    Bytes r = report34();
    std::uint32_t what = 0;
    const std::uint32_t n = In(st, r, &what);
    EXPECT_TRUE(what & RTPRO_CHANGED);
    EXPECT_EQ(n, 8u + 23u);
    EXPECT_EQ(r[9], 0x37);
    EXPECT_EQ(r[12], 0x80);  // accelerometer at rest
    EXPECT_EQ(r[14], 0x9A);
    EXPECT_EQ(r[15], 0xFF);  // no IR points
    EXPECT_EQ(r[24], 0xFF);
    EXPECT_EQ(r[25] & 0x3F, 32);  // the Classic's left stick, centred
    EXPECT_EQ(r[29], 0xFF);
    EXPECT_EQ(r[30], 0xEF);  // A
    // A shorter mode: the packet's lengths follow.
    rtpro_state st2;
    rtpro_init(&st2);
    Connect(st2, kPro, kProAddress);
    Bytes mode30 = Acl(kPro, {0xA2, 0x12, 0x00, 0x30});
    Out(st2, mode30);
    Bytes r2 = report34();
    const std::uint32_t n2 = In(st2, r2);
    EXPECT_EQ(n2, 8u + 4u);
    EXPECT_EQ(r2[2], 8);   // ACL length: L2CAP header + 4
    EXPECT_EQ(r2[4], 4);   // L2CAP length
    EXPECT_EQ(r2[9], 0x30);
    // 0x3D: extension bytes only.
    rtpro_state st3;
    rtpro_init(&st3);
    Connect(st3, kPro, kProAddress);
    Bytes mode3d = Acl(kPro, {0xA2, 0x12, 0x00, 0x3D});
    Out(st3, mode3d);
    Bytes r3 = report34();
    In(st3, r3);
    EXPECT_EQ(r3[9], 0x3D);
    EXPECT_EQ(r3[10] & 0x3F, 32);
    EXPECT_EQ(r3[15], 0xEF);
    // A Wii Remote's reports pass untouched.
    rtpro_state st4;
    rtpro_init(&st4);
    Connect(st4, kRemote, kOtherAddress);
    Bytes remote = Acl(kRemote, {0xA1, 0x30, 0x00, 0x08});
    const Bytes before = remote;
    EXPECT_EQ(In(st4, remote), static_cast<std::uint32_t>(before.size()));
    EXPECT_TRUE(remote == before);
}

// Made-up lookup tables in the layout a game keeps them: a 7 x 6 answer
// table (48 bytes with padding), a key box and eight table boxes, each a
// shuffle of 0..255.
std::vector<std::uint8_t> FakeTables() {
    std::vector<std::uint8_t> t(RTPRO_TABLE_BYTES, 0);
    std::uint32_t seed = 12345;
    const auto next = [&]() {
        seed = seed * 1103515245u + 12345u;
        return (seed >> 16) & 0x7FFF;
    };
    for (int i = 0; i < 42; ++i) t[i] = static_cast<std::uint8_t>(next());
    for (int box = 0; box < 9; ++box) {
        std::uint8_t* b = &t[48 + 256 * box];
        for (int i = 0; i < 256; ++i) b[i] = static_cast<std::uint8_t>(i);
        for (int i = 255; i > 0; --i) std::swap(b[i], b[next() % (i + 1)]);
    }
    return t;
}

std::uint8_t RotateRight(std::uint8_t v, unsigned n) {
    n &= 7;
    return static_cast<std::uint8_t>((v >> n) | (v << ((8 - n) & 7)));
}

// What a game does: a random part and a row make the key's last six bytes,
// and the two tables it decrypts with.
struct GameKey {
    std::uint8_t written[16];
    std::uint8_t xor_table[8], add_table[8];
};

GameKey MakeKey(const std::vector<std::uint8_t>& tables, unsigned row) {
    const std::uint8_t rnd[10] = {0x13, 0x5A, 0xC7, 0x02, 0x99, 0x41, 0xEE, 0x70, 0x3B, 0xD4};
    const std::uint8_t* keybox = &tables[48];
    std::uint8_t t[10], key[6];
    for (int i = 0; i < 10; ++i) t[i] = keybox[rnd[i]];
    const std::uint8_t* ans = &tables[6 * row];
    key[0] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[0] ^ t[5], t[2]) - t[9]) ^ t[4]);
    key[1] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[1] ^ t[1], t[0]) - t[5]) ^ t[7]);
    key[2] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[2] ^ t[6], t[8]) - t[2]) ^ t[0]);
    key[3] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[3] ^ t[4], t[7]) - t[3]) ^ t[2]);
    key[4] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[4] ^ t[1], t[6]) - t[3]) ^ t[4]);
    key[5] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(RotateRight(ans[5] ^ t[7], t[8]) - t[5]) ^ t[9]);
    GameKey k;
    for (int i = 0; i < 10; ++i) k.written[i] = rnd[9 - i];
    for (int i = 0; i < 6; ++i) k.written[10 + i] = key[5 - i];
    const std::uint8_t* a = &tables[48 + 256 * (1 + row)];
    const std::uint8_t* b = a + 256;
    const std::uint8_t add[8] = {
        static_cast<std::uint8_t>(a[key[4]] ^ b[rnd[3]]), static_cast<std::uint8_t>(a[key[2]] ^ b[rnd[5]]),
        static_cast<std::uint8_t>(a[key[5]] ^ b[rnd[7]]), static_cast<std::uint8_t>(a[key[0]] ^ b[rnd[2]]),
        static_cast<std::uint8_t>(a[key[1]] ^ b[rnd[4]]), static_cast<std::uint8_t>(a[key[3]] ^ b[rnd[9]]),
        static_cast<std::uint8_t>(a[rnd[0]] ^ b[rnd[6]]), static_cast<std::uint8_t>(a[rnd[1]] ^ b[rnd[8]])};
    const std::uint8_t xr[8] = {
        static_cast<std::uint8_t>(a[key[0]] ^ b[rnd[1]]), static_cast<std::uint8_t>(a[key[5]] ^ b[rnd[4]]),
        static_cast<std::uint8_t>(a[key[3]] ^ b[rnd[0]]), static_cast<std::uint8_t>(a[key[2]] ^ b[rnd[9]]),
        static_cast<std::uint8_t>(a[key[4]] ^ b[rnd[7]]), static_cast<std::uint8_t>(a[key[1]] ^ b[rnd[8]]),
        static_cast<std::uint8_t>(a[rnd[3]] ^ b[rnd[5]]), static_cast<std::uint8_t>(a[rnd[2]] ^ b[rnd[6]])};
    for (int i = 0; i < 8; ++i) {
        k.add_table[i] = add[i];
        k.xor_table[i] = xr[i];
    }
    return k;
}

std::uint8_t GameDecrypt(const GameKey& k, std::uint8_t v, unsigned address) {
    return static_cast<std::uint8_t>((v ^ k.xor_table[address & 7]) + k.add_table[address & 7]);
}

// The writes a game sends to turn encryption on: 0xAA, then the key in 6 + 6 + 4.
void SendKey(rtpro_state& st, std::uint16_t handle, const GameKey& k, std::uint8_t* f0_sent) {
    Bytes on = Acl(handle, {0xA2, 0x16, 0x04, 0xA4, 0x00, 0xF0, 0x01, 0xAA});
    on.resize(8 + 23, 0);
    Out(st, on);
    if (f0_sent) *f0_sent = on[15];
    const unsigned parts[3][2] = {{0, 6}, {6, 6}, {12, 4}};
    for (const auto& part : parts) {
        Bytes w = {0xA2, 0x16, 0x04, 0xA4, 0x00, static_cast<std::uint8_t>(0x40 + part[0]),
                   static_cast<std::uint8_t>(part[1])};
        for (unsigned i = 0; i < 16; ++i) w.push_back(i < part[1] ? k.written[part[0] + i] : 0);
        Bytes acl = Acl(handle, w);
        Out(st, acl);
    }
}

void test_encryption() {
    const std::vector<std::uint8_t> tables = FakeTables();
    for (unsigned row = 0; row < 7; ++row) {
        rtpro_state st;
        rtpro_init(&st);
        rtpro_set_tables(&st, tables.data());
        Connect(st, kPro, kProAddress);
        Bytes mode = Acl(kPro, {0xA2, 0x12, 0x04, 0x35});
        Out(st, mode);
        const GameKey k = MakeKey(tables, row);
        std::uint8_t f0 = 0;
        SendKey(st, kPro, k, &f0);
        EXPECT_EQ(f0, 0x55);  // the Pro is kept plain
        EXPECT_EQ(st.keys, 1u);
        EXPECT_EQ(st.bad_keys, 0u);
        // A report with A held: what the game decrypts is the Classic's bytes.
        const Bytes pro = ProBytes(0x800, 0x800, 0x800, 0x800, 0xFF, 0xEF);
        Bytes r = {0xA1, 0x34, 0x00, 0x00};
        r.insert(r.end(), pro.begin(), pro.end());
        r.resize(23, 0);
        Bytes acl = Acl(kPro, r);
        In(st, acl);
        std::uint8_t plain[6];
        rtpro_classic(pro.data(), plain);
        for (unsigned i = 0; i < 6; ++i) EXPECT_EQ(GameDecrypt(k, acl[8 + 7 + i], i), plain[i]);
        // The Classic Controller's calibration, as the game decrypts it.
        Bytes cread = Acl(kPro, {0xA2, 0x17, 0x04, 0xA4, 0x00, 0x20, 0x00, 0x10});
        Out(st, cread);
        Bytes cal = Acl(kPro, ReadReply(0x0020, 16, 0, Bytes(16, 0x33)));
        In(st, cal);
        EXPECT_EQ(GameDecrypt(k, cal[15], 0x20), 0xE0);
        EXPECT_EQ(GameDecrypt(k, cal[17], 0x22), 0x80);
        // The Wii Remote's own calibration (EEPROM) is never encrypted.
        Bytes eread = Acl(kPro, {0xA2, 0x17, 0x00, 0x00, 0x00, 0x16, 0x00, 0x0A});
        Out(st, eread);
        Bytes eep = Acl(kPro, ReadReply(0x0020, 10, 0, Bytes(16, 0x33)));  // the stand-in read's answer
        In(st, eep);
        EXPECT_EQ(eep[15], 0x80);
    }
    // A Pro that encrypts its own bytes anyway: seen at its first report.
    {
        rtpro_state st;
        rtpro_init(&st);
        rtpro_set_tables(&st, tables.data());
        Connect(st, kPro, kProAddress);
        Bytes mode = Acl(kPro, {0xA2, 0x12, 0x04, 0x34});
        Out(st, mode);
        const GameKey k = MakeKey(tables, 3);
        SendKey(st, kPro, k, nullptr);
        const Bytes pro = ProBytes(0x800, 0x800, 0x800, 0x800, 0xFF, 0xFF);
        Bytes r = {0xA1, 0x34, 0x00, 0x00};
        for (unsigned i = 0; i < pro.size(); ++i) {
            // As the game's tables would encrypt it.
            const std::uint8_t e = static_cast<std::uint8_t>(
                static_cast<std::uint8_t>(pro[i] - k.add_table[i & 7]) ^ k.xor_table[i & 7]);
            r.push_back(e);
        }
        r.resize(23, 0);
        Bytes acl = Acl(kPro, r);
        In(st, acl);
        EXPECT_EQ(st.links[0].pro_encrypts, RTPRO_SENDS_ENCRYPTED);
        EXPECT_EQ(GameDecrypt(k, acl[8 + 4], 0) & 0x3F, 32);  // the left stick, centred
        EXPECT_EQ(GameDecrypt(k, acl[8 + 4 + 4], 4), 0xFF);   // nothing pressed
    }
    // A key that matches no row, or no tables found: counted, left plain.
    {
        rtpro_state st;
        rtpro_init(&st);
        Connect(st, kPro, kProAddress);
        const GameKey k = MakeKey(tables, 0);
        SendKey(st, kPro, k, nullptr);
        EXPECT_EQ(st.bad_keys, 1u);
        EXPECT_EQ(st.links[0].cipher, RTPRO_NO_TABLES);
    }
    // The old way: one 0x00 at 0xA40040, the fixed 0x17 transform.
    {
        rtpro_state st;
        rtpro_init(&st);
        Connect(st, kPro, kProAddress);
        Bytes w = {0xA2, 0x16, 0x04, 0xA4, 0x00, 0x40, 0x01, 0x00};
        w.resize(23, 0);
        Bytes acl = Acl(kPro, w);
        Out(st, acl);
        EXPECT_EQ(st.links[0].cipher, RTPRO_KEYED);
        Bytes mode = Acl(kPro, {0xA2, 0x12, 0x04, 0x34});
        Out(st, mode);
        const Bytes pro = ProBytes(0x800, 0x800, 0x800, 0x800, 0xFF, 0xEF);
        Bytes r = {0xA1, 0x34, 0x00, 0x00};
        r.insert(r.end(), pro.begin(), pro.end());
        r.resize(23, 0);
        Bytes rep = Acl(kPro, r);
        In(st, rep);
        // The old games decrypt with (x ^ 0x17) + 0x17.
        EXPECT_EQ(static_cast<std::uint8_t>((rep[8 + 4 + 5] ^ 0x17) + 0x17), 0xEF);
    }
}

void test_bad_packets() {
    rtpro_state st;
    rtpro_init(&st);
    Connect(st, kPro, kProAddress);
    // Too short, lengths that disagree, a continuation fragment, signalling.
    Bytes tiny = {0x21, 0x20, 0x01};
    EXPECT_EQ(In(st, tiny), 3u);
    Bytes wrong = Acl(kPro, {0xA1, 0x34, 0x00, 0x00});
    wrong[4] = 0x40;
    EXPECT_EQ(In(st, wrong), static_cast<std::uint32_t>(wrong.size()));
    Bytes cont = Acl(kPro, {0xA1, 0x22, 0x00, 0x00, 0x16, 0x03});
    cont[1] = 0x10;
    In(st, cont);
    EXPECT_EQ(cont[13], 0x03);
    Bytes signalling = Acl(kPro, {0xA1, 0x22, 0x00, 0x00, 0x16, 0x03});
    signalling[6] = 0x01;
    In(st, signalling);
    EXPECT_EQ(signalling[13], 0x03);
    // A short report (0x34 with just the Pro's eleven bytes, 15 in all)
    // while the game asked for mode 0x3D, whose report is 23: the packet
    // has no room for it, so it is left as it came and nothing past it is
    // written (BUG-15). The bytes after the packet stand for whatever
    // follows it in memory.
    Bytes mode3d = Acl(kPro, {0xA2, 0x12, 0x04, 0x3D});
    Out(st, mode3d);
    Bytes shortr = {0xA1, 0x34, 0x00, 0x00};
    const Bytes pro = ProBytes(0x800, 0x800, 0x800, 0x800, 0xFF, 0xEF);
    shortr.insert(shortr.end(), pro.begin(), pro.end());
    Bytes packet = Acl(kPro, shortr);
    const std::uint32_t packet_size = static_cast<std::uint32_t>(packet.size());
    packet.resize(packet.size() + 16, 0x5A);
    std::uint32_t what = 0;
    const std::uint32_t n = rtpro_acl_in(&st, packet.data(), packet_size, packet_size, &what);
    EXPECT_EQ(n, packet_size);
    EXPECT_EQ(packet[9], 0x34);
    for (std::size_t i = packet_size; i < packet.size(); ++i) EXPECT_EQ(packet[i], 0x5A);
}

}  // namespace

int main() {
    test_links();
    test_late_pro();
    test_late_pro_camera();
    test_late_pro_choices();
    test_known_pro_needs_no_fix();
    test_mode_log();
    test_extension_id();
    test_calibration();
    test_refused_calibration();
    test_stand_ins();
    test_classic_bytes();
    test_data_reports();
    test_encryption();
    test_bad_packets();
    if (g_failures == 0) {
        std::cout << "ALL PRO TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}

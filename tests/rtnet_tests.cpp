// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The runtime's network READs (runtime/rtnet.c): the requests it sends to
// an SMB2 or NFSv4.0 server, and its replies taken apart however the
// socket splits them.
#include "rtnet.h"
#include "rtsign.h"

#include "riftwii/smbsign.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

using Bytes = std::vector<std::uint8_t>;
int failures = 0;

void expect(bool condition, const std::string& label) {
    if (!condition) {
        if (failures < 30) std::cerr << "FAILED: " << label << '\n';
        ++failures;
    }
}

void put_le16(Bytes& b, std::size_t at, std::uint32_t v) {
    b[at] = static_cast<std::uint8_t>(v);
    b[at + 1] = static_cast<std::uint8_t>(v >> 8);
}

void put_le32(Bytes& b, std::size_t at, std::uint32_t v) {
    put_le16(b, at, v);
    put_le16(b, at + 2, v >> 16);
}

void put_le64(Bytes& b, std::size_t at, std::uint64_t v) {
    put_le32(b, at, static_cast<std::uint32_t>(v));
    put_le32(b, at + 4, static_cast<std::uint32_t>(v >> 32));
}

void put_be32(Bytes& b, std::size_t at, std::uint32_t v) {
    b[at] = static_cast<std::uint8_t>(v >> 24);
    b[at + 1] = static_cast<std::uint8_t>(v >> 16);
    b[at + 2] = static_cast<std::uint8_t>(v >> 8);
    b[at + 3] = static_cast<std::uint8_t>(v);
}

std::uint32_t le32(const std::uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}

std::uint64_t le64(const std::uint8_t* p) {
    return le32(p) | static_cast<std::uint64_t>(le32(p + 4)) << 32;
}

std::uint32_t be32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

Bytes pattern(std::size_t n, std::uint8_t seed) {
    Bytes data(n);
    for (std::size_t i = 0; i < n; ++i) data[i] = static_cast<std::uint8_t>(seed + i * 7u);
    return data;
}

// One SMB2 message (a NetBIOS length, then the SMB2 header and `body`).
Bytes smb2_message(std::uint64_t message_id, std::uint32_t status, std::uint32_t flags, const Bytes& body) {
    Bytes m(4 + 64 + body.size(), 0);
    const std::uint32_t length = static_cast<std::uint32_t>(64 + body.size());
    m[1] = static_cast<std::uint8_t>(length >> 16);
    m[2] = static_cast<std::uint8_t>(length >> 8);
    m[3] = static_cast<std::uint8_t>(length);
    m[4] = 0xFE;
    m[5] = 'S';
    m[6] = 'M';
    m[7] = 'B';
    put_le16(m, 8, 64);
    put_le32(m, 12, status);
    put_le16(m, 16, 0x0008);  // READ
    put_le16(m, 18, 1);       // credits granted
    put_le32(m, 20, flags | 1u);
    put_le64(m, 28, message_id);
    std::copy(body.begin(), body.end(), m.begin() + 68);
    return m;
}

// A successful READ response: DataOffset `offset` from the SMB2 header,
// then `data`, then `tail` bytes the client must pass over.
Bytes smb2_read_reply(std::uint64_t message_id, const Bytes& data, std::uint32_t offset = 0x50,
                      std::uint32_t tail = 0) {
    Bytes body(16 + (offset - 0x50) + data.size() + tail, 0xEE);
    put_le16(body, 0, 17);
    body[2] = static_cast<std::uint8_t>(offset);
    body[3] = 0;
    put_le32(body, 4, static_cast<std::uint32_t>(data.size()));
    put_le32(body, 8, 0);
    put_le32(body, 12, 0);
    std::copy(data.begin(), data.end(), body.begin() + 16 + (offset - 0x50));
    return smb2_message(message_id, 0, 0, body);
}

// An error response's body (MS-SMB2 2.2.2): 9 bytes.
Bytes smb2_error_body() {
    Bytes body(9, 0);
    put_le16(body, 0, 9);
    return body;
}

// One RPC reply record carrying a COMPOUND's results.
Bytes nfs_reply(std::uint32_t xid, std::uint32_t compound_status, const Bytes& results, std::uint32_t verifier_len = 0) {
    // XID, REPLY, MSG_ACCEPTED, the verifier (AUTH_NONE, its length and
    // body), then SUCCESS, the COMPOUND's status, an empty tag and the
    // result count.
    Bytes m(4 + 20 + verifier_len + 16, 0);
    put_be32(m, 4, xid);
    put_be32(m, 8, 1);
    put_be32(m, 12, 0);
    put_be32(m, 16, 0);
    put_be32(m, 20, verifier_len);
    const std::size_t after = 20 + verifier_len;
    put_be32(m, 4 + after, 0);
    put_be32(m, 4 + after + 4, compound_status);
    put_be32(m, 4 + after + 8, 0);
    put_be32(m, 4 + after + 12, compound_status == 0 ? 2 : 1);
    m.insert(m.end(), results.begin(), results.end());
    put_be32(m, 0, 0x80000000u | static_cast<std::uint32_t>(m.size() - 4));
    return m;
}

Bytes nfs_read_results(const Bytes& data, bool eof) {
    Bytes r(24, 0);
    put_be32(r, 0, 22);  // PUTFH
    put_be32(r, 4, 0);
    put_be32(r, 8, 25);  // READ
    put_be32(r, 12, 0);
    put_be32(r, 16, eof ? 1 : 0);
    put_be32(r, 20, static_cast<std::uint32_t>(data.size()));
    r.insert(r.end(), data.begin(), data.end());
    while (r.size() % 4 != 0) r.push_back(0);
    return r;
}

// Feeds `stream` to the connection the way a socket might hand it over:
// at most `chunk` bytes per receive. The last result.
int drive(rtnet_conn& c, const Bytes& stream, std::size_t chunk, std::size_t* used = nullptr) {
    std::size_t at = 0;
    int r = RTNET_MORE;
    while (r == RTNET_MORE) {
        std::uintptr_t where = 0;
        std::uint32_t len = 0;
        r = rtnet_next(&c, &where, &len);
        if (r != RTNET_MORE) break;
        std::size_t n = std::min<std::size_t>({len, chunk, stream.size() - at});
        if (n != 0) std::memcpy(reinterpret_cast<void*>(where), stream.data() + at, n);
        at += n;
        r = rtnet_received(&c, static_cast<std::uint32_t>(n));
    }
    if (used) *used = at;
    return r;
}

// The first two bytes of a reply's record marker: a reply has begun.
int begin_reply(rtnet_conn& c) {
    std::uintptr_t where = 0;
    std::uint32_t len = 0;
    if (rtnet_next(&c, &where, &len) != RTNET_MORE || len < 2) return RTNET_ERR_STATE;
    std::memset(reinterpret_cast<void*>(where), 0, 2);
    return rtnet_received(&c, 2);
}

rtnet_conn smb2_conn() {
    rtnet_conn c{};
    c.protocol = RTNET_SMB2;
    c.socket = 5;
    c.message_id = 40;
    c.session_id = 0x1122334455667788ull;
    c.tree_id = 0xA1B2C3D4u;
    for (unsigned i = 0; i < 16; ++i) c.file_id[i] = static_cast<std::uint8_t>(0xF0 + i);
    return c;
}

rtnet_conn nfs_conn(std::uint32_t fh_len) {
    rtnet_conn c{};
    c.protocol = RTNET_NFS4;
    c.socket = 6;
    c.xid = 0x5000;
    c.uid = 1000;
    c.gid = 100;
    c.fh_len = fh_len;
    for (unsigned i = 0; i < fh_len; ++i) c.fh[i] = static_cast<std::uint8_t>(i + 1);
    return c;
}

void test_smb2_request() {
    rtnet_conn c = smb2_conn();
    std::uint8_t out[RTNET_REQUEST_BYTES];
    Bytes data(64);
    const std::uint32_t n = rtnet_begin_read(&c, 0x123456789ull, 0x8000, reinterpret_cast<std::uintptr_t>(data.data()), out);
    expect(n == 117, "SMB2 READ request is 4 + 64 + 49 bytes");
    expect(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 113, "NetBIOS length 113");
    expect(out[4] == 0xFE && out[5] == 'S' && out[6] == 'M' && out[7] == 'B', "SMB2 protocol ID");
    const std::uint8_t* h = out + 4;
    expect(h[4] == 64 && h[6] == 1 && h[12] == 8, "header size, credit charge 1, READ");
    expect(le64(h + 24) == 40, "message ID 40");
    expect(le32(h + 36) == 0xA1B2C3D4u, "tree ID");
    expect(le64(h + 40) == 0x1122334455667788ull, "session ID");
    const std::uint8_t* b = h + 64;
    expect(b[0] == 49 && b[2] == 0x50, "READ structure size 49, data asked at 0x50");
    expect(le32(b + 4) == 0x8000, "length");
    expect(le64(b + 8) == 0x123456789ull, "offset past 4 GiB");
    expect(b[16] == 0xF0 && b[31] == 0xFF, "file ID");
    expect(c.message_id == 41, "message ID advances");

    expect(rtnet_begin_read(&c, 0, 0, 0, out) == 0, "a read of nothing is refused");
    expect(rtnet_begin_read(&c, 0, RTNET_MAX_READ + 1, 0, out) == 0, "a read past 64 KiB is refused");
    // Before any of its reply has come, a READ may be built again (as after
    // a submission IOS refused); once its reply has begun, not.
    expect(rtnet_begin_read(&c, 0, 1, 0, out) == 117, "a READ again before any reply");
    c.message_id = 41;
    expect(begin_reply(c) == RTNET_MORE && rtnet_begin_read(&c, 0, 1, 0, out) == 0,
           "no READ while another's reply is coming in");
    c.state = RTNET_ST_IDLE;  // as after a reply
    expect(rtnet_begin_read(&c, 0, RTNET_MAX_READ, 0, out) == 117, "a 64 KiB read is fine");
}

void test_smb2_reply_splits() {
    for (std::uint32_t offset : {0x50u, 0x58u}) {
        for (std::uint32_t tail : {0u, 3u}) {
            for (std::size_t chunk : {std::size_t(1), std::size_t(3), std::size_t(17), std::size_t(100),
                                      std::size_t(65536)}) {
                rtnet_conn c = smb2_conn();
                std::uint8_t out[RTNET_REQUEST_BYTES];
                Bytes target(1000, 0);
                rtnet_begin_read(&c, 0, 1000, reinterpret_cast<std::uintptr_t>(target.data()), out);
                const Bytes data = pattern(1000, 9);
                const Bytes reply = smb2_read_reply(40, data, offset, tail);
                std::size_t used = 0;
                const int r = drive(c, reply, chunk, &used);
                const std::string label = "SMB2 reply, offset " + std::to_string(offset) + ", tail " +
                                          std::to_string(tail) + ", chunks of " + std::to_string(chunk);
                expect(r == RTNET_DONE, label + ": done");
                expect(c.got == 1000 && target == data, label + ": the data in place");
                expect(used == reply.size(), label + ": the whole reply taken, no more");
                expect(c.reads == 1, label + ": counted");
            }
        }
    }
}

void test_smb2_short_read_and_pending() {
    // A read that reaches the end of the file gets fewer bytes.
    {
        rtnet_conn c = smb2_conn();
        std::uint8_t out[RTNET_REQUEST_BYTES];
        Bytes target(512, 0);
        rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
        const Bytes data = pattern(300, 1);
        expect(drive(c, smb2_read_reply(40, data), 64) == RTNET_DONE && c.got == 300,
               "SMB2 short read at the end of the file");
    }
    // An interim "pending" reply first, then the real one.
    {
        rtnet_conn c = smb2_conn();
        std::uint8_t out[RTNET_REQUEST_BYTES];
        Bytes target(256, 0);
        rtnet_begin_read(&c, 0, 256, reinterpret_cast<std::uintptr_t>(target.data()), out);
        Bytes stream = smb2_message(40, 0x103, 2, smb2_error_body());
        const Bytes data = pattern(256, 4);
        const Bytes real = smb2_read_reply(40, data);
        stream.insert(stream.end(), real.begin(), real.end());
        for (std::size_t chunk : {std::size_t(1), std::size_t(5), std::size_t(4096)}) {
            rtnet_conn d = c;
            std::fill(target.begin(), target.end(), 0);
            std::size_t used = 0;
            expect(drive(d, stream, chunk, &used) == RTNET_DONE && target == data && used == stream.size(),
                   "SMB2 interim reply passed over, chunks of " + std::to_string(chunk));
            expect(d.pending == 1, "SMB2 interim reply counted");
        }
    }
}

void test_smb2_refusals() {
    std::uint8_t out[RTNET_REQUEST_BYTES];
    Bytes target(128, 0);
    const auto start = [&](rtnet_conn& c, std::uint32_t want) {
        rtnet_begin_read(&c, 0, want, reinterpret_cast<std::uintptr_t>(target.data()), out);
    };
    {
        rtnet_conn c = smb2_conn();
        start(c, 64);
        expect(drive(c, smb2_message(40, RTNET_SMB2_END_OF_FILE, 0, smb2_error_body()), 7) == RTNET_ERR_STATUS &&
                   c.status == RTNET_SMB2_END_OF_FILE,
               "SMB2 end of file is the server's status");
    }
    {
        rtnet_conn c = smb2_conn();
        start(c, 64);
        expect(drive(c, smb2_read_reply(41, pattern(64, 0)), 64) == RTNET_ERR_ID, "SMB2 reply to another request");
    }
    {
        rtnet_conn c = smb2_conn();
        start(c, 64);
        expect(drive(c, smb2_read_reply(40, pattern(65, 0)), 64) == RTNET_ERR_SIZE, "SMB2 data past what was asked");
    }
    {
        rtnet_conn c = smb2_conn();
        start(c, 64);
        Bytes huge = smb2_read_reply(40, pattern(64, 0));
        huge[1] = 0x10;  // a 1 MiB message
        expect(drive(c, huge, 64) == RTNET_ERR_SIZE, "SMB2 message longer than any READ reply");
    }
    {
        rtnet_conn c = smb2_conn();
        start(c, 64);
        Bytes bad = smb2_read_reply(40, pattern(64, 0));
        bad[0] = 0x85;  // a NetBIOS keep-alive, not a session message
        expect(drive(c, bad, 64) == RTNET_ERR_FORMAT, "SMB2 non-session NetBIOS message");
    }
    {
        rtnet_conn c = smb2_conn();
        start(c, 64);
        Bytes bad = smb2_read_reply(40, pattern(64, 0));
        bad[4 + 64 + 2] = 0x40;  // DataOffset inside the header
        expect(drive(c, bad, 64) == RTNET_ERR_FORMAT, "SMB2 DataOffset before the data can be");
    }
    {
        rtnet_conn c = smb2_conn();
        start(c, 64);
        Bytes cut = smb2_read_reply(40, pattern(64, 0));
        cut.resize(100);
        expect(drive(c, cut, 64) == RTNET_ERR_CLOSED, "SMB2 connection closed mid-reply");
    }
    {
        rtnet_conn c = smb2_conn();
        std::uintptr_t where;
        std::uint32_t len;
        expect(rtnet_next(&c, &where, &len) == RTNET_ERR_STATE, "nothing to receive before a read");
        expect(rtnet_received(&c, 4) == RTNET_ERR_STATE, "nothing to take before a read");
    }
}

void test_nfs_request() {
    for (std::uint32_t fh_len : {28u, 30u, 64u}) {
        rtnet_conn c = nfs_conn(fh_len);
        std::uint8_t out[RTNET_REQUEST_BYTES];
        const std::uint32_t n = rtnet_begin_read(&c, 0x1'0000'8000ull, 0x4000, 0, out);
        const std::uint32_t fh_room = (fh_len + 3) & ~3u;
        const std::string label = "NFS request, handle of " + std::to_string(fh_len);
        expect(n == 116 + fh_room && n <= RTNET_REQUEST_BYTES, label + ": length");
        expect(be32(out) == (0x80000000u | (n - 4)), label + ": one record, last fragment");
        const std::uint8_t* p = out + 4;
        expect(be32(p) == 0x5000 && be32(p + 4) == 0 && be32(p + 8) == 2, label + ": XID, CALL, RPC 2");
        expect(be32(p + 12) == 100003 && be32(p + 16) == 4 && be32(p + 20) == 1, label + ": NFS 4 COMPOUND");
        expect(be32(p + 24) == 1 && be32(p + 28) == 20 && be32(p + 40) == 1000 && be32(p + 44) == 100,
               label + ": AUTH_SYS with the uid and gid");
        expect(be32(p + 68) == 2 && be32(p + 72) == 22 && be32(p + 76) == fh_len, label + ": PUTFH");
        expect(p[80] == 1 && p[80 + fh_len - 1] == fh_len, label + ": the handle");
        const std::uint8_t* r = p + 80 + fh_room;
        expect(be32(r) == 25, label + ": READ");
        bool zero_stateid = true;
        for (int i = 4; i < 20; ++i) zero_stateid = zero_stateid && r[i] == 0;
        expect(zero_stateid, label + ": the anonymous stateid");
        expect(be32(r + 20) == 1 && be32(r + 24) == 0x8000 && be32(r + 28) == 0x4000, label + ": offset and count");
        expect(c.xid == 0x5001, label + ": XID advances");
    }
    rtnet_conn none = nfs_conn(0);
    std::uint8_t out[RTNET_REQUEST_BYTES];
    expect(rtnet_begin_read(&none, 0, 16, 0, out) == 0, "NFS without a handle is refused");
}

void test_nfs_replies() {
    for (std::size_t size : {std::size_t(5), std::size_t(8), std::size_t(4095)}) {
        for (std::size_t chunk : {std::size_t(1), std::size_t(6), std::size_t(64), std::size_t(70000)}) {
            rtnet_conn c = nfs_conn(32);
            std::uint8_t out[RTNET_REQUEST_BYTES];
            Bytes target(4096, 0);
            rtnet_begin_read(&c, 0, 4096, reinterpret_cast<std::uintptr_t>(target.data()), out);
            const Bytes data = pattern(size, 3);
            const Bytes reply = nfs_reply(0x5000, 0, nfs_read_results(data, size < 4096));
            std::size_t used = 0;
            const std::string label = "NFS reply of " + std::to_string(size) + ", chunks of " + std::to_string(chunk);
            expect(drive(c, reply, chunk, &used) == RTNET_DONE, label + ": done");
            expect(c.got == size && std::equal(data.begin(), data.end(), target.begin()), label + ": data in place");
            expect(std::all_of(target.begin() + size, target.end(), [](std::uint8_t b) { return b == 0; }),
                   label + ": nothing past the data");
            expect(used == reply.size(), label + ": the padding taken too");
            expect(c.eof == 1, label + ": the end of the file noted");
        }
    }
}

void test_nfs_refusals() {
    std::uint8_t out[RTNET_REQUEST_BYTES];
    Bytes target(64, 0);
    const auto start = [&](rtnet_conn& c) {
        rtnet_begin_read(&c, 0, 64, reinterpret_cast<std::uintptr_t>(target.data()), out);
    };
    {
        rtnet_conn c = nfs_conn(32);
        start(c);
        Bytes results(8, 0);
        put_be32(results, 0, 22);
        put_be32(results, 4, 70);  // NFS4ERR_STALE
        expect(drive(c, nfs_reply(0x5000, 70, results), 3) == RTNET_ERR_STATUS && c.status == 70,
               "NFS stale handle is the server's status");
    }
    {
        rtnet_conn c = nfs_conn(32);
        start(c);
        expect(drive(c, nfs_reply(0x5001, 0, nfs_read_results(pattern(8, 0), false)), 64) == RTNET_ERR_ID,
               "NFS reply to another call");
    }
    {
        rtnet_conn c = nfs_conn(32);
        start(c);
        Bytes reply = nfs_reply(0x5000, 0, nfs_read_results(pattern(8, 0), false));
        reply[0] &= 0x7F;  // not the last fragment
        expect(drive(c, reply, 64) == RTNET_ERR_FORMAT, "NFS reply in several fragments");
    }
    {
        rtnet_conn c = nfs_conn(32);
        start(c);
        Bytes reply = nfs_reply(0x5000, 0, nfs_read_results(pattern(8, 0), false), 8);
        expect(drive(c, reply, 64) == RTNET_ERR_FORMAT, "NFS verifier with a body");
    }
    {
        rtnet_conn c = nfs_conn(32);
        start(c);
        expect(drive(c, nfs_reply(0x5000, 0, nfs_read_results(pattern(65, 0), false)), 64) == RTNET_ERR_SIZE,
               "NFS data past what was asked");
    }
    {
        rtnet_conn c = nfs_conn(32);
        start(c);
        Bytes reply = nfs_reply(0x5000, 0, nfs_read_results(pattern(8, 0), false));
        put_be32(reply, 12, 1);  // MSG_DENIED
        reply.resize(4 + 20);
        put_be32(reply, 0, 0x80000000u | 20u);
        expect(drive(c, reply, 64) == RTNET_ERR_STATUS && c.status == 0x80000001u, "NFS call denied");
    }
}

// SMB signing (#715). The menu's signing code (src/net/smbsign.cpp) is the
// independent check: it verifies the runtime's READs and signs the replies.
struct Signing {
    riftwii::netshare::SmbKey key{};
    rtaes_cmac context{};
    Signing() {
        for (std::uint8_t i = 0; i < 16; ++i) key[i] = static_cast<std::uint8_t>(0x91 ^ (i * 13));
        rtaes_cmac_setup(&context, key.data());
    }
};

Bytes signed_reply(const Signing& s, Bytes message) {
    riftwii::netshare::smb2_sign(message.data() + 4, message.size() - 4, s.key);
    return message;
}

void test_smb2_signing() {
    static Signing s;
    std::uint8_t out[RTNET_REQUEST_BYTES];
    // The READ is signed, and nothing else in it changes.
    {
        rtnet_conn plain = smb2_conn();
        rtnet_conn c = smb2_conn();
        c.sign = &s.context; c.sign_hook = rtsign_hook;
        Bytes target(0x8000, 0);
        std::uint8_t unsigned_out[RTNET_REQUEST_BYTES];
        rtnet_begin_read(&plain, 0x123456789ull, 0x8000, reinterpret_cast<std::uintptr_t>(target.data()), unsigned_out);
        const std::uint32_t n = rtnet_begin_read(&c, 0x123456789ull, 0x8000,
                                                 reinterpret_cast<std::uintptr_t>(target.data()), out);
        expect(n == 117, "signed READ keeps its length");
        expect((out[4 + 16] & 8) != 0, "SMB2_FLAGS_SIGNED set");
        expect(riftwii::netshare::smb2_signature_valid(out + 4, 113, s.key), "READ signature checks with the menu's code");
        Bytes a(out, out + n);
        Bytes b(unsigned_out, unsigned_out + n);
        for (std::size_t i = 0; i < 16; ++i) a[4 + 48 + i] = 0;
        a[4 + 16] &= static_cast<std::uint8_t>(~8u);
        expect(a == b, "only the flag and the signature differ");
        // No second READ once the first one's reply has begun to come in:
        // its bytes would go into the one CMAC context (a host-build check).
        expect(begin_reply(c) == RTNET_MORE &&
                   rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out) == 0,
               "no READ while another's reply is coming in");
        // The first one given up; the next READ, with the next message ID,
        // has its own signature.
        c.state = RTNET_ST_IDLE;
        rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
        expect(le64(out + 4 + 24) == 41 && riftwii::netshare::smb2_signature_valid(out + 4, 113, s.key),
               "second READ signed with its message ID");
    }
    // Signed replies in pieces of every size, with skipped bytes and a tail.
    for (std::uint32_t offset : {0x50u, 0x58u}) {
        for (std::uint32_t tail : {0u, 5u}) {
            const Bytes data = pattern(3000, 9);
            const Bytes reply = signed_reply(s, smb2_read_reply(40, data, offset, tail));
            for (std::size_t chunk : {std::size_t(1), std::size_t(3), std::size_t(7), std::size_t(13),
                                      std::size_t(64), std::size_t(1000), std::size_t(100000)}) {
                rtnet_conn c = smb2_conn();
                c.sign = &s.context; c.sign_hook = rtsign_hook;
                Bytes target(4096, 0);
                rtnet_begin_read(&c, 0, 4096, reinterpret_cast<std::uintptr_t>(target.data()), out);
                const std::string label = " (offset " + std::to_string(offset) + ", tail " + std::to_string(tail) +
                                          ", pieces of " + std::to_string(chunk) + ")";
                expect(drive(c, reply, chunk) == RTNET_DONE && c.got == 3000 &&
                           std::equal(data.begin(), data.end(), target.begin()),
                       "signed reply verified" + label);
                // Any one byte changed fails the check: header, data, tail.
                for (std::size_t at : {std::size_t(4 + 20), std::size_t(4 + 60), std::size_t(4 + 80 + (offset - 0x50)),
                                       reply.size() - 1}) {
                    Bytes changed = reply;
                    changed[at] ^= 0x10;
                    rtnet_conn d = smb2_conn();
                    d.sign = &s.context; d.sign_hook = rtsign_hook;
                    rtnet_begin_read(&d, 0, 4096, reinterpret_cast<std::uintptr_t>(target.data()), out);
                    expect(drive(d, changed, chunk) == RTNET_ERR_SIGNATURE,
                           "changed byte " + std::to_string(at) + " refused" + label);
                }
            }
        }
    }
    // An unsigned final reply is refused when signing is on.
    {
        rtnet_conn c = smb2_conn();
        c.sign = &s.context; c.sign_hook = rtsign_hook;
        Bytes target(512, 0);
        rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
        expect(drive(c, smb2_read_reply(40, pattern(512, 2)), 100) == RTNET_ERR_SIGNATURE, "unsigned reply refused");
    }
    // Error replies (MS-SMB2 3.2.5.1.3): a signed one is checked whatever
    // its status and then refused for it; an unsigned or wrongly signed
    // one breaks the connection as a bad signature, its status untrusted.
    for (std::size_t chunk : {std::size_t(1), std::size_t(7), std::size_t(100)}) {
        const std::string label = ", pieces of " + std::to_string(chunk);
        const Bytes error = smb2_message(40, RTNET_SMB2_END_OF_FILE, 0, smb2_error_body());
        Bytes target(512, 0);
        {
            rtnet_conn c = smb2_conn();
            c.sign = &s.context; c.sign_hook = rtsign_hook;
            rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(c, signed_reply(s, error), chunk) == RTNET_ERR_STATUS && c.status == RTNET_SMB2_END_OF_FILE,
                   "signed error reply checked, then refused with its status" + label);
        }
        {
            rtnet_conn c = smb2_conn();
            c.sign = &s.context; c.sign_hook = rtsign_hook;
            rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(c, error, chunk) == RTNET_ERR_SIGNATURE && c.status == 0,
                   "unsigned error reply refused as a bad signature" + label);
        }
        {
            Bytes forged = signed_reply(s, error);
            forged[12] ^= 0x04;  // another status, the signature left as it was
            rtnet_conn c = smb2_conn();
            c.sign = &s.context; c.sign_hook = rtsign_hook;
            rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(c, forged, chunk) == RTNET_ERR_SIGNATURE && c.status == 0,
                   "error reply with a changed status refused" + label);
        }
        {
            // STATUS_PENDING without the async flag is no interim reply: a
            // final one, so unsigned it fails the signature check...
            rtnet_conn c = smb2_conn();
            c.sign = &s.context; c.sign_hook = rtsign_hook;
            rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(c, smb2_message(40, 0x103, 0, smb2_error_body()), chunk) == RTNET_ERR_SIGNATURE &&
                       c.status == 0 && c.pending == 0,
                   "unsigned synchronous STATUS_PENDING refused as a bad signature" + label);
        }
        {
            // ...and signed it checks, then rtnet refuses it for its status.
            rtnet_conn c = smb2_conn();
            c.sign = &s.context; c.sign_hook = rtsign_hook;
            rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(c, signed_reply(s, smb2_message(40, 0x103, 0, smb2_error_body())), chunk) ==
                           RTNET_ERR_STATUS &&
                       c.status == 0x103,
                   "signed synchronous STATUS_PENDING refused for its status" + label);
        }
        // A signed error reply for another request (MessageId 41 while READ
        // 40 is out), short enough to be all header, or with error data: its
        // ID is refused, its status never given out.
        for (std::size_t extra : {std::size_t(0), std::size_t(40)}) {
            Bytes body = smb2_error_body();
            body.resize(body.size() + extra, 0x5A);
            rtnet_conn c = smb2_conn();
            c.sign = &s.context; c.sign_hook = rtsign_hook;
            rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(c, signed_reply(s, smb2_message(41, RTNET_SMB2_END_OF_FILE, 0, body)), chunk) ==
                           RTNET_ERR_ID &&
                       c.status == 0,
                   "signed error reply for MessageId 41 refused for its ID, +" + std::to_string(extra) + label);
        }
        {
            // The same for a signed short error reply that isn't a READ's.
            Bytes m = smb2_message(40, RTNET_SMB2_END_OF_FILE, 0, smb2_error_body());
            m[4 + 12] = 0x05;  // Command: CREATE
            rtnet_conn c = smb2_conn();
            c.sign = &s.context; c.sign_hook = rtsign_hook;
            rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(c, signed_reply(s, m), chunk) == RTNET_ERR_FORMAT && c.status == 0,
                   "signed short error reply for another command refused for its format" + label);
        }
        // An error reply longer than the header collects (81 bytes and
        // more, with error data): its status is given out only after the
        // whole reply's signature has checked.
        for (std::size_t extra : {std::size_t(8), std::size_t(40)}) {
            Bytes body = smb2_error_body();
            body.resize(body.size() + extra, 0x5A);
            const Bytes long_error = smb2_message(40, RTNET_SMB2_END_OF_FILE, 0, body);
            const std::string what = " (" + std::to_string(long_error.size() - 4) + " bytes" + label + ")";
            {
                rtnet_conn c = smb2_conn();
                c.sign = &s.context; c.sign_hook = rtsign_hook;
                rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
                expect(drive(c, signed_reply(s, long_error), chunk) == RTNET_ERR_STATUS &&
                           c.status == RTNET_SMB2_END_OF_FILE,
                       "long signed error reply checked, then refused with its status" + what);
            }
            {
                Bytes bad = signed_reply(s, long_error);
                bad[bad.size() - 1] ^= 0x01;  // its last byte, after the header
                rtnet_conn c = smb2_conn();
                c.sign = &s.context; c.sign_hook = rtsign_hook;
                rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
                expect(drive(c, bad, chunk) == RTNET_ERR_SIGNATURE && c.status == 0,
                       "long error reply with a bad signature: no status given out" + what);
            }
        }
    }
    // Without signing an error reply is refused at its header, as before.
    {
        Bytes body = smb2_error_body();
        body.resize(body.size() + 40, 0x5A);
        rtnet_conn c = smb2_conn();
        Bytes target(512, 0);
        rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
        expect(drive(c, smb2_message(40, RTNET_SMB2_END_OF_FILE, 0, body), 7) == RTNET_ERR_STATUS &&
                   c.status == RTNET_SMB2_END_OF_FILE,
               "unsigned session: long error reply refused with its status");
    }
    // A reply signed with another key is refused.
    {
        Signing other;
        other.key[3] ^= 1;
        rtnet_conn c = smb2_conn();
        c.sign = &s.context; c.sign_hook = rtsign_hook;
        Bytes target(512, 0);
        rtnet_begin_read(&c, 0, 512, reinterpret_cast<std::uintptr_t>(target.data()), out);
        expect(drive(c, signed_reply(other, smb2_read_reply(40, pattern(512, 2))), 100) == RTNET_ERR_SIGNATURE,
               "reply signed with another key refused");
    }
    // Windows may give the final reply the async header too (MS-SMB2
    // 2.2.1.1: SMB2_FLAGS_ASYNC_COMMAND and the interim reply's AsyncId
    // over the Reserved and TreeId words), signed: it is checked like a
    // synchronous one, and a wrong signature on it is refused.
    {
        const auto async_message = [](Bytes m) {
            put_le32(m, 20, le32(m.data() + 20) | 2u);
            put_le64(m, 36, 0x0000000500000007ull);
            return m;
        };
        const Bytes data = pattern(256, 8);
        Bytes stream = async_message(smb2_message(40, 0x103, 2, smb2_error_body()));
        const Bytes real = signed_reply(s, async_message(smb2_read_reply(40, data)));
        stream.insert(stream.end(), real.begin(), real.end());
        for (std::size_t chunk : {std::size_t(1), std::size_t(9), std::size_t(4096)}) {
            rtnet_conn c = smb2_conn();
            c.sign = &s.context; c.sign_hook = rtsign_hook;
            Bytes target(256, 0);
            rtnet_begin_read(&c, 0, 256, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(c, stream, chunk) == RTNET_DONE && target == data && c.pending == 1,
                   "signed async final reply verified, pieces of " + std::to_string(chunk));
            Bytes bad = stream;
            bad[bad.size() - 3] ^= 0x20;
            rtnet_conn d = smb2_conn();
            d.sign = &s.context; d.sign_hook = rtsign_hook;
            rtnet_begin_read(&d, 0, 256, reinterpret_cast<std::uintptr_t>(target.data()), out);
            expect(drive(d, bad, chunk) == RTNET_ERR_SIGNATURE,
                   "wrongly signed async final reply refused, pieces of " + std::to_string(chunk));
            rtnet_conn e = smb2_conn();
            e.sign = &s.context; e.sign_hook = rtsign_hook;
            rtnet_begin_read(&e, 0, 256, reinterpret_cast<std::uintptr_t>(target.data()), out);
            Bytes unsigned_stream = async_message(smb2_message(40, 0x103, 2, smb2_error_body()));
            const Bytes plain = async_message(smb2_read_reply(40, data));
            unsigned_stream.insert(unsigned_stream.end(), plain.begin(), plain.end());
            expect(drive(e, unsigned_stream, chunk) == RTNET_ERR_SIGNATURE,
                   "unsigned async final reply refused, pieces of " + std::to_string(chunk));
        }
    }
    // Interim replies are never signed: passed over, then the signed one.
    {
        rtnet_conn c = smb2_conn();
        c.sign = &s.context; c.sign_hook = rtsign_hook;
        Bytes target(256, 0);
        rtnet_begin_read(&c, 0, 256, reinterpret_cast<std::uintptr_t>(target.data()), out);
        Bytes stream = smb2_message(40, 0x103, 2, smb2_error_body());
        Bytes second = smb2_message(40, 0x103, 2, smb2_error_body());
        stream.insert(stream.end(), second.begin(), second.end());
        const Bytes data = pattern(256, 4);
        const Bytes real = signed_reply(s, smb2_read_reply(40, data));
        stream.insert(stream.end(), real.begin(), real.end());
        for (std::size_t chunk : {std::size_t(1), std::size_t(5), std::size_t(4096)}) {
            rtnet_conn d = c;
            std::fill(target.begin(), target.end(), 0);
            expect(drive(d, stream, chunk) == RTNET_DONE && target == data && d.pending == 2,
                   "interim replies passed over, the signed reply checked, pieces of " + std::to_string(chunk));
        }
    }
    // A READ given up part way (a read-ahead dropped, a failed reply): the
    // next READ's reply is checked from a clean start.
    {
        rtnet_conn c = smb2_conn();
        c.sign = &s.context; c.sign_hook = rtsign_hook;
        Bytes target(4096, 0);
        rtnet_begin_read(&c, 0, 4096, reinterpret_cast<std::uintptr_t>(target.data()), out);
        const Bytes first = signed_reply(s, smb2_read_reply(40, pattern(4096, 1)));
        const Bytes half(first.begin(), first.begin() + 1000);
        expect(drive(c, half, 333) == RTNET_ERR_CLOSED, "half a reply, then the stream ends");
        rtnet_begin_read(&c, 0, 4096, reinterpret_cast<std::uintptr_t>(target.data()), out);
        const Bytes data = pattern(2048, 6);
        expect(drive(c, signed_reply(s, smb2_read_reply(41, data)), 777) == RTNET_DONE &&
                   std::equal(data.begin(), data.end(), target.begin()),
               "the next reply verifies after an abandoned one");
        // A failed signature leaves no state behind either.
        rtnet_begin_read(&c, 0, 4096, reinterpret_cast<std::uintptr_t>(target.data()), out);
        Bytes bad = signed_reply(s, smb2_read_reply(42, pattern(100, 3)));
        bad[100] ^= 1;
        expect(drive(c, bad, 50) == RTNET_ERR_SIGNATURE, "bad signature");
        rtnet_begin_read(&c, 0, 4096, reinterpret_cast<std::uintptr_t>(target.data()), out);
        expect(drive(c, signed_reply(s, smb2_read_reply(43, pattern(100, 3))), 50) == RTNET_DONE,
               "good reply after a bad one");
    }
    // NFS ignores the SMB signing context.
    {
        rtnet_conn c = nfs_conn(28);
        c.sign = &s.context; c.sign_hook = rtsign_hook;
        Bytes target(64, 0);
        rtnet_conn plain = nfs_conn(28);
        std::uint8_t plain_out[RTNET_REQUEST_BYTES];
        const std::uint32_t n = rtnet_begin_read(&c, 0, 64, reinterpret_cast<std::uintptr_t>(target.data()), out);
        const std::uint32_t plain_n =
            rtnet_begin_read(&plain, 0, 64, reinterpret_cast<std::uintptr_t>(target.data()), plain_out);
        expect(n != 0 && n == plain_n, "NFS request built, the same length");
        expect(n == plain_n && std::memcmp(out, plain_out, n) == 0, "NFS request unchanged");
    }
}

// Which MEM2 addresses a BAT maps, as the runtime checks before it makes
// the signing code runnable (rtnet.c): the 2009+ SDK's 32 MiB BAT4 over
// MEM2's bottom, a 128 KiB block, and a BAT that is off.
void test_bat_covers() {
    const std::uint32_t bat4 = 0x90000000u | (0xFFu << 2) | 2u;  // 32 MiB, valid in supervisor mode
    expect(rtnet_bat_covers(bat4, 0x90000000u), "BAT4 maps MEM2's first byte");
    expect(rtnet_bat_covers(bat4, 0x90A12340u), "BAT4 maps the runtime's data");
    expect(rtnet_bat_covers(bat4, 0x91FFFFFCu), "BAT4 maps its last word");
    expect(!rtnet_bat_covers(bat4, 0x92000000u), "BAT4 stops at 32 MiB");
    expect(!rtnet_bat_covers(bat4, 0x80001000u), "BAT4 doesn't map MEM1");
    expect(!rtnet_bat_covers(bat4 & ~2u, 0x90A12340u), "a BAT that is off maps nothing");
    const std::uint32_t small = 0x93400000u | 2u;  // 128 KiB
    expect(rtnet_bat_covers(small, 0x9341FFFCu) && !rtnet_bat_covers(small, 0x93420000u), "128 KiB block");
    // BAT7's upper word in the SDK set-ups padplace_tests.cpp models:
    // Resident Evil 4's 52 MiB one, 4 MiB at 0x93000000 (BAT6's 16 MiB
    // below it), and Ghostbusters' 56 MiB one, 8 MiB there.
    const std::uint32_t top = 0x9300007Fu;     // RE4: 4 MiB
    const std::uint32_t top_gb = 0x930000FFu;  // Ghostbusters: 8 MiB
    expect(rtnet_bat_covers(top, 0x93000000u) && rtnet_bat_covers(top, 0x933FFFFCu), "RE4's BAT7 maps its 4 MiB");
    expect(!rtnet_bat_covers(top, 0x93400000u) && !rtnet_bat_covers(top, 0x92FFFFFCu), "RE4's BAT7 stops at its ends");
    expect(rtnet_bat_covers(top_gb, 0x93000000u) && rtnet_bat_covers(top_gb, 0x937FFFFCu),
           "Ghostbusters' BAT7 maps its 8 MiB");
    expect(!rtnet_bat_covers(top_gb, 0x93800000u) && !rtnet_bat_covers(top_gb, 0x92FFFFFCu),
           "Ghostbusters' BAT7 stops at its ends");

    // Which IBAT lets the signing code run (rtnet_sign_bat_plan, the
    // decision rtnet.c makes on the Wii). The 52 MiB SDK layout: BAT4 over
    // MEM2's first 32 MiB, BAT7 over its top 4 MiB.
    const std::uint32_t bottom_code = 0x90A12340u;
    const std::uint32_t top_code = 0x933DF000u;
    // Resident Evil 4's older SDK: the IBATs as the DBATs, so code at
    // MEM2's top runs through IBAT7, and nothing is written.
    expect(rtnet_sign_bat_plan(bat4, top, bat4, top, top_code) == 0, "RE4 layout: IBAT7 maps the code at MEM2's top");
    expect(rtnet_sign_bat_plan(bat4, top, bat4, top, bottom_code) == 0, "RE4 layout: IBAT4 maps the code at MEM2's bottom");
    // A 2009+ SDK: the IBATs cleared, the DBATs as before. Each place gets
    // its own DBAT's IBAT.
    expect(rtnet_sign_bat_plan(0, 0, bat4, top, bottom_code) == 4, "cleared IBATs: IBAT4 from DBAT4");
    expect(rtnet_sign_bat_plan(0, 0, bat4, top, top_code) == 7, "cleared IBATs: IBAT7 from DBAT7");
    // Ghostbusters' 2 Dec case: IBAT4 rewritten, IBAT7 still clear.
    expect(rtnet_sign_bat_plan(bat4, 0, bat4, top_gb, 0x935DF000u) == 7, "IBAT4 on, IBAT7 off: IBAT7 from DBAT7");
    // The 64 MiB layout: BAT4 maps all of MEM2, BAT7 off.
    const std::uint32_t all = 0x90000000u | (0x1FFu << 2) | 2u;
    expect(rtnet_sign_bat_plan(0, 0, all, 0, top_code) == 4, "64 MiB layout: IBAT4 from DBAT4 for MEM2's top");
    expect(rtnet_sign_bat_plan(all, 0, all, 0, top_code) == 0, "64 MiB layout with IBAT4 on");
    // IBAT4 on but mapping something else: not taken over, so refused.
    const std::uint32_t other = 0x98000000u | (0x3FFu << 2) | 2u;
    expect(rtnet_sign_bat_plan(other, 0, bat4, 0, bottom_code) == -1, "IBAT4 in use elsewhere: refused");
    // No DBAT maps it either.
    expect(rtnet_sign_bat_plan(0, 0, bat4, 0, top_code) == -1, "nothing maps it: refused");

    // The whole blob, both its ends (rtnet_sign_range_plan, the two checks
    // rtnet.c makes): riftwii_sign.bin's 1,440 bytes, its last word 1,436
    // bytes past its first instruction (synthetic addresses).
    const std::uint32_t span = 1440u - 4u;
    expect(rtnet_sign_range_plan(0, 0, bat4, top, top_code, top_code + span) == 7,
           "blob inside RE4's BAT7: runs");
    expect(rtnet_sign_range_plan(0, 0, bat4, top, bottom_code, bottom_code + span) == 4,
           "blob inside BAT4: runs");
    expect(rtnet_sign_range_plan(bat4, top, bat4, top, 0x933FFC00u, 0x933FFC00u + span) == -1,
           "blob past the end of RE4's BAT7: refused");
    expect(rtnet_sign_range_plan(0, 0, bat4, top_gb, 0x937FFC00u, 0x937FFC00u + span) == -1,
           "blob past the end of Ghostbusters' BAT7: refused");
    expect(rtnet_sign_range_plan(0, 0, bat4, top, 0x91FFFC00u, 0x91FFFC00u + span) == -1,
           "blob past the end of BAT4, into BAT6's MEM2: refused");
    expect(rtnet_sign_range_plan(0, 0, bat4, top_gb, 0x937FFFFCu - span, 0x937FFFFCu) == 7,
           "blob ending on the block's last word: runs");
    expect(rtnet_sign_range_plan(bat4, top, bat4, top, 0x933FFC00u - span, 0x933FFC00u) == 0,
           "RE4 layout, blob inside BAT7 with its IBAT on: runs as it is");
    // The code must be in one block: BAT4's and BAT7's never meet in an
    // SDK layout, so a blob over two that did (synthetic) is refused too.
    const std::uint32_t next = 0x92000000u | (0x7Fu << 2) | 2u;  // 16 MiB straight after BAT4
    expect(rtnet_sign_range_plan(0, 0, bat4, next, 0x91FFFC00u, 0x91FFFC00u + span) == -1,
           "blob across two blocks: refused");
    expect(rtnet_sign_range_plan(other, 0, bat4, 0, bottom_code, bottom_code + span) == -1,
           "blob inside BAT4, IBAT4 in use elsewhere: refused");
    // rtnet_bat_covers_range itself.
    expect(rtnet_bat_covers_range(top, 0x933FF000u, 0x933FFFFCu), "range inside RE4's BAT7");
    expect(!rtnet_bat_covers_range(top, 0x933FF000u, 0x93400000u), "range past RE4's BAT7");
    expect(!rtnet_bat_covers_range(top, 0x92FFFFFCu, 0x93000100u), "range from below RE4's BAT7");
}

}  // namespace

int main() {
    test_bat_covers();
    test_smb2_signing();
    test_smb2_request();
    test_smb2_reply_splits();
    test_smb2_short_read_and_pending();
    test_smb2_refusals();
    test_nfs_request();
    test_nfs_replies();
    test_nfs_refusals();
    if (failures != 0) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "rtnet: all passed\n";
    return 0;
}

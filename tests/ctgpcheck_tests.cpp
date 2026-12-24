// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// CTGP-R's update check and download (riftwii/ctgpcheck.hpp), against a
// scripted server built from synthetic bytes.
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "riftwii/ctgpcheck.hpp"
#include "riftwii/ctgpfetch.hpp"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using namespace riftwii;

namespace {

std::uint32_t be32(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

void put32(std::vector<std::uint8_t>& out, std::size_t at, std::uint32_t value) {
    out[at] = std::uint8_t(value >> 24);
    out[at + 1] = std::uint8_t(value >> 16);
    out[at + 2] = std::uint8_t(value >> 8);
    out[at + 3] = std::uint8_t(value);
}

// A reply of the given kind with made-up signature bytes.
std::vector<std::uint8_t> make_reply(bool update, std::uint32_t update_bytes) {
    const std::uint32_t length = update ? 0x52 : 0x56;
    std::vector<std::uint8_t> r(0x38 + length, 0xEE);
    put32(r, 0, length);
    put32(r, 4, 0x2F);
    put32(r, 0x4C, 1800000000u);
    r[0x50] = 5;
    r[0x51] = 1;
    put32(r, 0x52, update ? update_bytes : 0x1234);
    put32(r, 0x56, update ? 0x2F : 0x56);
    return r;
}

// A server that answers from a script and records what it was sent. It
// hands out at most `chunk` bytes per receive, to test reassembly.
struct ScriptedServer {
    std::vector<std::uint8_t> script;
    std::size_t at = 0;
    std::size_t chunk = 7;
    std::vector<std::uint8_t> sent;

    CtgpCheckIo io() {
        CtgpCheckIo io;
        io.send = [this](const std::uint8_t* d, std::size_t n) {
            sent.insert(sent.end(), d, d + n);
            return true;
        };
        io.receive_some = [this](std::uint8_t* out, std::size_t max, std::size_t& got) {
            got = std::min({max, chunk, script.size() - at});
            if (got != 0) std::memcpy(out, script.data() + at, got);
            at += got;
            return true;
        };
        return io;
    }
};

std::vector<CtgpPackage> sample_records() {
    std::vector<CtgpPackage> disk = {{"ZETA", 0x01000002, 0x0A000000}, {"ALPHA", 0x00040250, 0x0A000000},
                                     {"SD", 0x00030010, 0x08000000}};
    std::vector<CtgpPackage> hash = {{"HASH", 0x01031374, 0x0B000000}, {"RMC", 0x01000000, 0x09000000},
                                     {"ALPHA", 0x99999999, 0x0A000000}};
    return ctgp_check_records(disk, hash);
}

void test_records() {
    const auto records = sample_records();
    EXPECT_EQ(records.size(), 5u);
    if (records.size() != 5u) return;  // the checks below index them
    EXPECT_EQ(records[0].name, "ALPHA");
    EXPECT_EQ(records[0].version, 0x00040250u);  // the package disk's, not the duplicate
    EXPECT_EQ(records[1].name, "HASH");
    EXPECT_EQ(records[2].name, "RMC");
    EXPECT_EQ(records[3].name, "SD");
    EXPECT_EQ(records[4].name, "ZETA");
}

void test_request() {
    std::array<std::uint8_t, 6> mac = {1, 2, 3, 4, 5, 6};
    auto records = sample_records();
    EXPECT_EQ(records.size(), 5u);
    if (records.size() != 5u) return;
    records[1].flags = 0x0B00FFFF;  // only the type byte goes out
    std::vector<std::uint8_t> out;
    std::string error;
    EXPECT_TRUE(ctgp_check_request(mac, records, out, error));
    EXPECT_EQ(out.size(), (records.size() + 9) * 16);
    if (out.size() != (records.size() + 9) * 16) return;  // the checks below read it
    EXPECT_TRUE(std::memcmp(out.data(), "CTG0", 4) == 0);
    EXPECT_EQ(be32(out.data() + 4), kCtgpCheckClientVersion);
    EXPECT_EQ(out[8], 0);
    EXPECT_EQ(out[9], records.size());
    EXPECT_TRUE(std::memcmp(out.data() + 10, mac.data(), 6) == 0);
    // The 0x80-byte block is all zeros.
    for (std::size_t i = 0x10; i < 0x90; ++i) EXPECT_EQ(out[i], 0);
    EXPECT_TRUE(std::memcmp(out.data() + 0x90, "ALPHA\0\0\0", 8) == 0);
    EXPECT_EQ(be32(out.data() + 0x98), 0x00040250u);
    EXPECT_EQ(be32(out.data() + 0x9C), 0x0A000000u);
    EXPECT_TRUE(std::memcmp(out.data() + 0xA0, "HASH\0\0\0\0", 8) == 0);
    EXPECT_EQ(be32(out.data() + 0xAC), 0x0B000000u);

    EXPECT_TRUE(!ctgp_check_request(mac, {}, out, error));
}

void test_reply() {
    CtgpCheckReply reply;
    std::string error;
    auto r = make_reply(true, 12345678);
    EXPECT_TRUE(ctgp_check_parse_reply(r.data(), r.size(), reply, error));
    EXPECT_TRUE(reply.update_waiting);
    EXPECT_EQ(reply.update_bytes, 12345678u);
    EXPECT_EQ(reply.status, 5);
    EXPECT_EQ(reply.timestamp, 1800000000u);

    r = make_reply(false, 0);
    EXPECT_TRUE(ctgp_check_parse_reply(r.data(), r.size(), reply, error));
    EXPECT_TRUE(!reply.update_waiting);

    // Wrong length word, truncated, too-long signature, an oversized update.
    r = make_reply(true, 100);
    put32(r, 0, 0x60);
    EXPECT_TRUE(!ctgp_check_parse_reply(r.data(), r.size(), reply, error));
    r = make_reply(true, 100);
    EXPECT_TRUE(!ctgp_check_parse_reply(r.data(), r.size() - 1, reply, error));
    r = make_reply(true, 100);
    put32(r, 4, 0x80);
    EXPECT_TRUE(!ctgp_check_parse_reply(r.data(), r.size(), reply, error));
    r = make_reply(true, 100);
    put32(r, 0x56, 0x40);
    EXPECT_TRUE(!ctgp_check_parse_reply(r.data(), r.size(), reply, error));
    r = make_reply(true, kCtgpCheckMaxUpdateBytes + 1);
    EXPECT_TRUE(!ctgp_check_parse_reply(r.data(), r.size(), reply, error));
}

void test_exchange_and_download() {
    std::vector<std::uint8_t> payload(100000);
    for (std::size_t i = 0; i < payload.size(); ++i) payload[i] = std::uint8_t(i * 7 + (i >> 9));

    ScriptedServer server;
    server.script = make_reply(true, std::uint32_t(payload.size()));
    server.script.insert(server.script.end(), payload.begin(), payload.end());
    server.chunk = 4093;
    const CtgpCheckIo io = server.io();

    std::vector<std::uint8_t> request = {'C', 'T', 'G', '0'};
    CtgpCheckReply reply;
    std::string error;
    EXPECT_TRUE(ctgp_check_exchange(io, request, reply, error));
    EXPECT_TRUE(reply.update_waiting);
    EXPECT_EQ(reply.update_bytes, payload.size());

    std::vector<std::uint8_t> saved;
    std::uint64_t last = 0;
    EXPECT_TRUE(ctgp_download(
        io, reply.update_bytes,
        [&](const std::uint8_t* d, std::size_t n) {
            EXPECT_TRUE(n <= 1000);
            saved.insert(saved.end(), d, d + n);
            return true;
        },
        [&](std::uint64_t done, std::uint64_t total) {
            EXPECT_EQ(total, payload.size());
            last = done;
            return true;
        },
        error, 1000));
    EXPECT_EQ(saved, payload);
    EXPECT_EQ(last, payload.size());
    // Sent: the request, the download request, the goodbye.
    EXPECT_EQ(server.sent.size(), 4u + 8u + 8u);
    if (server.sent.size() != 4u + 8u + 8u) return;
    EXPECT_EQ(be32(server.sent.data() + 4), 0u);
    EXPECT_EQ(be32(server.sent.data() + 8), payload.size());
    EXPECT_EQ(be32(server.sent.data() + 12), 0u);
    EXPECT_EQ(be32(server.sent.data() + 16), 0u);
}

void test_download_failures() {
    std::string error;
    // The server closes before the end.
    ScriptedServer server;
    server.script.assign(500, 0xAB);
    std::vector<std::uint8_t> saved;
    const auto keep = [&](const std::uint8_t* d, std::size_t n) {
        saved.insert(saved.end(), d, d + n);
        return true;
    };
    EXPECT_TRUE(!ctgp_download(server.io(), 1000, keep, CtgpDownloadProgress(), error));
    EXPECT_EQ(saved.size(), 500u);

    // The sink fails (card full).
    ScriptedServer full;
    full.script.assign(500, 0xAB);
    EXPECT_TRUE(!ctgp_download(full.io(), 500, [](const std::uint8_t*, std::size_t) { return false; },
                               CtgpDownloadProgress(), error));

    // Cancelled from the progress callback.
    ScriptedServer cancel;
    cancel.script.assign(500, 0xAB);
    EXPECT_TRUE(!ctgp_download(cancel.io(), 500, keep, [](std::uint64_t, std::uint64_t) { return false; }, error));

    // Out-of-range sizes are refused before anything is sent.
    ScriptedServer none;
    EXPECT_TRUE(!ctgp_download(none.io(), 0, keep, CtgpDownloadProgress(), error));
    EXPECT_TRUE(!ctgp_download(none.io(), kCtgpCheckMaxUpdateBytes + 1, keep, CtgpDownloadProgress(), error));
    EXPECT_TRUE(none.sent.empty());

    // Which failures are "the server closed it before its first byte"
    // (riftwii/ctgpfetch.hpp retries only those), from ctgp_download itself.
    {
        ScriptedServer closed;  // sends nothing, then closes
        EXPECT_TRUE(!ctgp_download(closed.io(), 1000, keep, CtgpDownloadProgress(), error));
        EXPECT_TRUE(ctgp_download_closed_at_start(error));
        ScriptedServer later;  // closes after some bytes
        later.script.assign(10, 0xAB);
        EXPECT_TRUE(!ctgp_download(later.io(), 1000, keep, CtgpDownloadProgress(), error));
        EXPECT_TRUE(!ctgp_download_closed_at_start(error));
        ScriptedServer card_full;
        card_full.script.assign(500, 0xAB);
        EXPECT_TRUE(!ctgp_download(card_full.io(), 500, [](const std::uint8_t*, std::size_t) { return false; },
                                   CtgpDownloadProgress(), error));
        EXPECT_TRUE(!ctgp_download_closed_at_start(error));
        ScriptedServer broken;
        CtgpCheckIo io = broken.io();
        io.receive_some = [](std::uint8_t*, std::size_t, std::size_t&) { return false; };  // reset or timeout
        EXPECT_TRUE(!ctgp_download(io, 1000, keep, CtgpDownloadProgress(), error));
        EXPECT_TRUE(!ctgp_download_closed_at_start(error));
    }

    // A reply cut short.
    ScriptedServer cut;
    cut.script = make_reply(true, 10);
    cut.script.resize(20);
    CtgpCheckReply reply;
    EXPECT_TRUE(!ctgp_check_exchange(cut.io(), {'C'}, reply, error));
}

// One connection against a made-up clock: how many bytes come in each
// receive and how long each one takes.
struct PacedServer {
    std::size_t bytes_each;
    std::uint64_t ms_each;
    std::uint64_t now = 1000;
    CtgpTransferWatch watch{};

    CtgpCheckIo io(const CtgpTransferLimits& limits, std::vector<std::uint8_t> script = {}) {
        watch = CtgpTransferWatch(limits, now);
        CtgpCheckIo io;
        io.send = [](const std::uint8_t*, std::size_t) { return true; };
        std::size_t at = 0;
        io.receive_some = [this, script, at](std::uint8_t* out, std::size_t max, std::size_t& got) mutable {
            if (!watch.may_wait(now)) return false;
            got = std::min(max, bytes_each);
            for (std::size_t i = 0; i < got; ++i) out[i] = at + i < script.size() ? script[at + i] : 0;
            at += got;
            now += ms_each;
            watch.received(got, now);
            return true;
        };
        return io;
    }
};

void test_time_limits() {
    std::string error;
    std::uint64_t taken = 0;
    const auto count = [&](const std::uint8_t*, std::size_t n) {
        taken += n;
        return true;
    };
    // A byte every 14 seconds never leaves a wait of 15, but is no download.
    PacedServer trickle{1, 14000};
    EXPECT_TRUE(!ctgp_download(trickle.io(kCtgpDownloadLimits), 64u << 20, count, CtgpDownloadProgress(), error));
    EXPECT_TRUE(taken < 10);
    EXPECT_TRUE(trickle.now <= 1000 + 30000 + 14000);
    // 1 KiB a second is slow, and gets there.
    taken = 0;
    PacedServer slow{1024, 1000};
    EXPECT_TRUE(ctgp_download(slow.io(kCtgpDownloadLimits), 300000, count, CtgpDownloadProgress(), error));
    EXPECT_EQ(taken, 300000u);
    // A short update whose bytes all came does not need the pace.
    PacedServer small{10, 100};
    EXPECT_TRUE(ctgp_download(small.io(kCtgpDownloadLimits), 100, count, CtgpDownloadProgress(), error));

    // The check: a reply that comes a byte at a time ends after 20 seconds.
    CtgpCheckReply reply;
    PacedServer check{1, 2000};
    EXPECT_TRUE(!ctgp_check_exchange(check.io(kCtgpCheckLimits, make_reply(true, 10)), {'C'}, reply, error));
    EXPECT_TRUE(check.now <= 1000 + 20000 + 2000);
    PacedServer good{40, 3000};
    EXPECT_TRUE(ctgp_check_exchange(good.io(kCtgpCheckLimits, make_reply(true, 10)), {'C'}, reply, error));

    CtgpTransferWatch quiet(kCtgpDownloadLimits, 0);
    EXPECT_TRUE(quiet.may_wait(14999));
    EXPECT_TRUE(!quiet.may_wait(15000));
    // Twenty seconds spent writing to the card are not the server's.
    CtgpTransferWatch card(kCtgpDownloadLimits, 0);
    card.received(20000, 1000);
    card.begin_wait(21000);
    EXPECT_TRUE(card.may_wait(21000));
    EXPECT_TRUE(!card.may_wait(36000));
}

// The download the player agreed to (riftwii/ctgpfetch.hpp): a fresh check
// first, the same offer, then the download; once more when the server sent
// nothing; never on a connection left from before.
void test_fetch() {
    struct Server {
        std::vector<std::uint32_t> offers;  // what each check offers (0: nothing)
        std::vector<std::uint64_t> sends;   // bytes each download gets before it fails (size: works)
        int checks = 0, downloads = 0, closes = 0;
        // Open from the start (a connection left from before): the first
        // check passes only if the fetch closes it first.
        bool open = true;
        bool bad = false;
    };
    const std::uint32_t size = 12042900u;
    auto steps_for = [&](Server& s) {
        CtgpFetchSteps st;
        st.check = [&s](CtgpCheckReply& r, std::string&) {
            EXPECT_TRUE(!s.open);  // never a check on an old connection
            s.open = true;
            const std::uint32_t offer = s.offers.at(std::size_t(s.checks++));
            r.update_waiting = offer != 0;
            r.update_bytes = offer;
            return true;
        };
        st.download = [&s](bool& closed_at_start, std::string& e) {
            EXPECT_TRUE(s.open);
            const std::uint64_t got = s.sends.at(std::size_t(s.downloads++));
            s.open = false;
            if (got == size) return true;
            e = "the server closed the download at " + std::to_string(got) + " of " + std::to_string(size) + " bytes";
            closed_at_start = !s.bad && ctgp_download_closed_at_start(e);
            return false;
        };
        st.close = [&s] { s.open = false; ++s.closes; };
        return st;
    };
    std::string e;
    {
        // The usual case: one check, one download.
        Server s{{size}, {size}};
        EXPECT_TRUE(ctgp_fetch_offer(size, steps_for(s), e) == CtgpFetch::Done);
        EXPECT_EQ(s.checks, 1);
        EXPECT_EQ(s.downloads, 1);
    }
    {
        // The Wii case: the server closed it at 0 bytes; asked again, it works.
        Server s{{size, size}, {0, size}};
        EXPECT_TRUE(ctgp_fetch_offer(size, steps_for(s), e) == CtgpFetch::Done);
        EXPECT_EQ(s.checks, 2);
        EXPECT_EQ(s.downloads, 2);
    }
    {
        // Nothing twice: it fails, after one retry only.
        Server s{{size, size}, {0, 0}};
        EXPECT_TRUE(ctgp_fetch_offer(size, steps_for(s), e) == CtgpFetch::Failed);
        EXPECT_EQ(s.downloads, 2);
        EXPECT_TRUE(e.find("at 0 of") != std::string::npos);
    }
    {
        // Cut part-way: not retried (a retry starts over; the next start does that).
        Server s{{size}, {4096}};
        EXPECT_TRUE(ctgp_fetch_offer(size, steps_for(s), e) == CtgpFetch::Failed);
        EXPECT_EQ(s.downloads, 1);
    }
    {
        // A bad file: not retried.
        Server s{{size}, {0}};
        s.bad = true;
        EXPECT_TRUE(ctgp_fetch_offer(size, steps_for(s), e) == CtgpFetch::Failed);
        EXPECT_EQ(s.downloads, 1);
    }
    {
        // A card that can't take the file fails at 0 bytes too: not retried.
        Server s{{size}, {0}};
        CtgpFetchSteps st = steps_for(s);
        st.download = [&s](bool& closed_at_start, std::string& e) {
            ++s.downloads;
            s.open = false;
            e = "the update could not be saved";
            closed_at_start = ctgp_download_closed_at_start(e);
            return false;
        };
        EXPECT_TRUE(ctgp_fetch_offer(size, st, e) == CtgpFetch::Failed);
        EXPECT_EQ(s.downloads, 1);
    }
    {
        // The offer changed while the player read the prompt: nothing downloaded.
        Server s{{size + 1}, {}};
        EXPECT_TRUE(ctgp_fetch_offer(size, steps_for(s), e) == CtgpFetch::OfferChanged);
        EXPECT_EQ(s.downloads, 0);
        EXPECT_TRUE(!s.open);
        Server none{{0}, {}};
        EXPECT_TRUE(ctgp_fetch_offer(size, steps_for(none), e) == CtgpFetch::OfferChanged);
        EXPECT_TRUE(e.find("no longer offers") != std::string::npos);
        // ...or changed on the retry's check.
        Server later{{size, size + 1}, {0}};
        EXPECT_TRUE(ctgp_fetch_offer(size, steps_for(later), e) == CtgpFetch::OfferChanged);
        EXPECT_EQ(later.downloads, 1);
    }
}

}  // namespace

int main() {
    test_records();
    test_request();
    test_reply();
    test_exchange_and_download();
    test_download_failures();
    test_time_limits();
    test_fetch();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "ctgpcheck: all tests passed" << std::endl;
    return 0;
}

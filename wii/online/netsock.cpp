// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netsock.hpp"

#include <fcntl.h>
#include <malloc.h>
#include <network.h>
#include <ogc/ipc.h>
#include <ogc/lwp.h>
#include <ogc/machine/processor.h>
#include <ogc/mutex.h>
#include <ogc/lwp_watchdog.h>
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "log.hpp"
#include "ftpserver.hpp"
#include "netconfig.hpp"
#include "riftwii/dnsquery.hpp"
#include "riftwii/gcrouter.hpp"
#include "riftwii/textlines.hpp"

namespace riftwii::wii {
namespace {

volatile bool g_up = false;
// A failed start can still have started IOS's socket service.
bool g_needs_cleanup = false;
volatile bool g_failed = false;
// A start that failed is tried again after a pause, so a Wii that starts
// with no Wi-Fi (or loses it) finds the network again by itself. Each try
// takes up to 20 s (a tester's menu sat for minutes on them, opening
// Cheats with the network down), so the pause grows: 5 s after the first
// failure, twice as long after each one more, at most a minute. Every
// download in between gets the same answer at once.
constexpr unsigned kFirstRetryMs = 5 * 1000;
constexpr unsigned kLongestRetryMs = 60 * 1000;
unsigned g_next_retry_ms = kFirstRetryMs;  // the pause after the next failure
// The menu's thread reads these while the network's thread writes them:
// single 32-bit words (a 64-bit time could be read half written), set
// before g_failed, and the clock in milliseconds, whose wrap the unsigned
// difference handles.
volatile u32 g_retry_ms = kFirstRetryMs;  // the pause after the last one
volatile u32 g_failed_at_ms = 0;
std::string g_failed_error;
// The network failed or was lost since it was last up: the next start that
// works is a recovery, which the menu hears of (NetRecoveries).
volatile bool g_had_trouble = false;
volatile unsigned g_recoveries = 0;

u32 now_ms() { return static_cast<u32>(ticks_to_millisecs(gettime())); }

// IOS's "don't wait" flag for one send (Dolphin's IP/Top: SO_MSG_NONBLOCK;
// the in-game reader's RT_NET_MSG_NONBLOCK). libogc's MSG_DONTWAIT (0x40)
// is lwIP's, for the GameCube's network adapter, not IOS's. connect()
// leaves the socket blocking, and POLLOUT only says some room is free: a
// blocking send to a server that stopped reading would wait in IOS past
// every time limit, where this one returns EAGAIN to the loop.
constexpr u32 kIosSendNoWait = 0x04;

// One SENDTO to IOS, not libogc's net_send: that one loops over its own
// pieces and, when a piece after a partial one answers EAGAIN, returns
// -EAGAIN and drops the count already sent (libogc's net_sendto), so a
// retry would send those bytes twice into the share's or server's stream.
// A don't-wait send can be partial, so the count must come back whole, as
// the in-game reader's does (rt_rvz_net_send). Returns the bytes IOS took,
// -EAGAIN when it took none for now, or another negative value.
constexpr s32 kIosSendTo = 13;
constexpr s32 kIosEagain = -6;  // IOS's own EAGAIN, before libogc converts it
constexpr std::size_t kSendPiece = 0x8000;
// RiftWii's own handle on IOS's socket device for these sends, opened at
// the first one and kept until the socket service stops (shut_down_stack),
// as the in-game reader keeps its own. Opening and closing it around each
// send stalled the first SMB request in Dolphin. With it, the buffer the
// bytes are copied into: IOS reads them by DMA, so a 32-byte-aligned copy
// (flushed by IOS_Ioctlv), taken once rather than from the capped heap at
// every send, as libogc keeps a heap of its own for its copies.
// The menu's heap is full of its own art by the time the network is used,
// so the buffer in practice comes from the heap's MEM2 part.
s32 g_send_top = -1;
void* g_send_buffer = nullptr;
// One send at a time through them: the network's worker and the menu's
// thread can both have a connection (a plugin's download doesn't go
// through the worker), and NetStop closes them from either. Made at the
// first use, with interrupts off so two threads can't both make it.
mutex_t g_send_lock = LWP_MUTEX_NULL;

class SendLock {
public:
    SendLock() {
        u32 level;
        _CPU_ISR_Disable(level);
        if (g_send_lock == LWP_MUTEX_NULL) LWP_MutexInit(&g_send_lock, false);
        _CPU_ISR_Restore(level);
        LWP_MutexLock(g_send_lock);
    }
    ~SendLock() { LWP_MutexUnlock(g_send_lock); }
    SendLock(const SendLock&) = delete;
    SendLock& operator=(const SendLock&) = delete;
};

// Lets go of both (shut_down_stack, NetStop).
void close_send_handle() {
    const SendLock lock;
    if (g_send_top >= 0) IOS_Close(g_send_top);
    g_send_top = -1;
    free(g_send_buffer);
    g_send_buffer = nullptr;
}

s32 ios_send_once(s32 socket, const void* data, std::size_t length) {
    const SendLock lock;
    const std::size_t piece = std::min(length, kSendPiece);
    if (g_send_buffer == nullptr) g_send_buffer = memalign(32, kSendPiece);
    if (g_send_buffer == nullptr) return -ENOMEM;
    if (g_send_top < 0) g_send_top = IOS_Open("/dev/net/ip/top", 0);
    if (g_send_top < 0) {
        logf("Network: IOS's socket device did not open for a send (%d)\n", static_cast<int>(g_send_top));
        return -ENODEV;
    }
    std::memcpy(g_send_buffer, data, piece);
    // socket, flags, "has a destination" (0: the socket is connected) and
    // room for an address IOS doesn't read here; 0x28 bytes, as libogc.
    alignas(32) u32 params[10] = {};
    params[0] = static_cast<u32>(socket);
    params[1] = kIosSendNoWait;
    alignas(32) ioctlv vectors[2];
    vectors[0].data = g_send_buffer;
    vectors[0].len = static_cast<u32>(piece);
    vectors[1].data = params;
    vectors[1].len = sizeof(params);
    const s32 result = IOS_Ioctlv(g_send_top, kIosSendTo, 2, 0, vectors);
    if (result == kIosEagain) return -EAGAIN;
    // IOS's other errors are its own numbers, not errno's: one that happens
    // to equal -EAGAIN (IOS's -11, cancelled) must not read as "try again".
    if (result == -EAGAIN) return -EIO;
    return result;
}

// Within the pause after the last failure.
bool in_retry_pause() { return g_failed && now_ms() - g_failed_at_ms < g_retry_ms; }

// Records a failure with its pause; the flag last, so the menu's thread
// never sees it with the time of an earlier one.
void record_failure(u32 pause_ms) {
    g_failed_at_ms = now_ms();
    g_retry_ms = pause_ms;
    g_failed = true;
    g_had_trouble = true;
}

lwp_t g_job_thread = LWP_THREAD_NULL;
void (*g_job)() = nullptr;
volatile bool g_job_done = true;
volatile bool g_job_cancellable = false;
volatile bool g_job_cancel = false;

// The background job was told to stop (only its own calls see this).
bool cancelled() { return g_job_cancel && g_job_thread != LWP_THREAD_NULL && LWP_GetSelf() == g_job_thread; }

void* run_job(void*) {
    g_job();
    g_job_done = true;
    return nullptr;
}

// A TCP handshake takes well under a second; this allows a lost SYN or two.
constexpr int kConnectTimeoutMs = 8000;
// A server on the internet answers a connection well within this.
constexpr u32 kSilentConnectMs = 3000;

sockaddr_in address_of(const NetServer& server) {
    sockaddr_in a;
    std::memset(&a, 0, sizeof(a));
    a.sin_len = kIosAddressSize;
    a.sin_family = AF_INET;
    a.sin_port = htons(server.port);
    a.sin_addr.s_addr = htonl(server.ip);
    return a;
}

// Polls `socket` for `events` until one comes or `timeout_ms` passes, in
// short slices: a poll can return early with nothing (Dolphin's does), so
// one long poll is not a wait, and the time waited is measured, not
// counted in slices (early returns ran a 10 s timeout out in 0.2 s). The
// revents seen are left in `revents`.
s32 poll_for(std::int32_t socket, std::uint32_t events, int timeout_ms, std::uint32_t& revents) {
    constexpr int kSlice = 100;
    s32 polled = 0;
    const u64 started = gettime();
    for (bool first = true;; first = false) {
        const u64 waited = diff_msec(started, gettime());
        if (cancelled()) return 0;
        // The first poll always runs (a timeout of 0 still asks once); after
        // it, no poll starts once the timeout is spent.
        if (!first && waited >= static_cast<u64>(timeout_ms)) return polled;
        // A slice never runs past the timeout: the last one is what is left,
        // and with no time left (a zero timeout, or one spent before the
        // first poll) the poll only checks, without waiting.
        int slice = 0;
        if (timeout_ms > 0 && waited < static_cast<u64>(timeout_ms)) {
            const u64 left = static_cast<u64>(timeout_ms) - waited;
            slice = left < static_cast<u64>(kSlice) ? static_cast<int>(left) : kSlice;
        }
        pollsd p;
        p.socket = socket;
        p.events = events;
        p.revents = 0;
        polled = net_poll(&p, 1, slice);
        revents = p.revents;
        // Measured again after the poll, which may have used the rest.
        if (polled != 0 || timeout_ms <= 0 || diff_msec(started, gettime()) >= static_cast<u64>(timeout_ms)) {
            return polled;
        }
        usleep(1000);  // in case the poll returned at once
    }
}

// Waits until `socket` has `events`, at most `timeout_ms`.
bool wait_for(std::int32_t socket, std::uint32_t events, int timeout_ms) {
    std::uint32_t revents = 0;
    return poll_for(socket, events, timeout_ms, revents) > 0 && (revents & events) != 0;
}

// Reads the decimal number at `text` (digits only, at most `max_digits` of
// them) and moves `text` past it. By hand: RiftWii calls no scanf, which
// costs MEM1 (docs/MEMORY.md, "Linked out").
bool read_decimal(const char*& text, unsigned max_digits, unsigned& value) {
    unsigned digits = 0;
    value = 0;
    while (digits < max_digits && *text >= '0' && *text <= '9') {
        value = value * 10 + unsigned(*text - '0');
        ++text;
        ++digits;
    }
    return digits > 0;
}

// DNS servers answer on this port.
constexpr std::uint16_t kDnsPort = 53;
// A DNS server on the home network answers within a fraction of a second;
// a second try covers a lost datagram, and the whole lookup stays under
// the seconds IOS's own one takes to give up.
constexpr int kDnsAnswerWaitMs = 2000;
constexpr int kDnsTriesPerServer = 2;

// The menu looks names up through public DNS servers first: Cloudflare's,
// then Google's when Cloudflare's don't answer. A router's own DNS (what
// IOS asks) is often slow or flaky, and some hand out no answer at all
// for GameTDB. One try each with a shorter wait: the next server is the
// retry, so a network that blocks them costs a few seconds once (they are
// then skipped, below), not a minute.
struct PublicDnsServer {
    std::uint32_t ip;
    const char* name;
};
constexpr PublicDnsServer kPublicDns[] = {
    {0x01010101u, "1.1.1.1 (Cloudflare)"},
    {0x01000001u, "1.0.0.1 (Cloudflare)"},
    {0x08080808u, "8.8.8.8 (Google)"},
    {0x08080404u, "8.8.4.4 (Google)"},
};
constexpr std::size_t kPublicDnsCount = sizeof(kPublicDns) / sizeof(kPublicDns[0]);
constexpr int kPublicDnsWaitMs = 1500;
// A server that did not answer is left out for five minutes, so every
// lookup in between goes straight to the next one.
constexpr unsigned kPublicDnsSkipMs = 5 * 60 * 1000;
u64 g_public_dns_failed_at[kPublicDnsCount] = {};
// One of them answered since the network last came up: from then on, none
// of them answering means the connection itself was lost (a network that
// blocks public DNS never sets this, and keeps the old behaviour).
bool g_public_dns_answered = false;
std::size_t g_public_dns_last = 0;  // the one that answered last
// The wait for its second chance (see check_connection).
constexpr int kSecondChanceMs = 800;
// The router's and the typed-in servers', all asked at once, before a
// look-up that can be stopped runs that check.
constexpr int kQuickOthersMs = 700;

// Names found, kept for ten minutes: covers ask GameTDB's two names
// hundreds of times a session, and each lookup is a round trip.
constexpr unsigned kNameCacheMs = 10 * 60 * 1000;
constexpr std::size_t kNameCacheSize = 32;
struct CachedName {
    std::string host;
    std::uint32_t ip = 0;
    u64 found_at = 0;
};
std::vector<CachedName> g_names;

// Any change between questions will do for the ID: it only has to tell
// this answer from a late one, and the source address is checked too.
std::uint16_t next_dns_id() {
    static std::uint16_t next_id = 0;
    const u64 now = gettime();
    // The time base runs at 60.75 MHz: its low bits change between any two
    // questions, so an ID is not a count anyone could guess from the last.
    next_id = static_cast<std::uint16_t>(next_id + 1 + ((now ^ (now >> 16)) & 0xFFFF));
    return next_id;
}

// An address no server on the internet hands out for a public name: a
// captive portal or a router taking over port 53 answers with one of its
// own, which must not be kept for ten minutes.
bool private_address(std::uint32_t ip) {
    const std::uint32_t a = ip >> 24, b = (ip >> 16) & 0xFF;
    return a == 0 || a == 10 || a == 127 || (a == 169 && b == 254) || (a == 172 && b >= 16 && b <= 31) ||
           (a == 192 && b == 168) || (a == 100 && b >= 64 && b <= 127) || a >= 224;  // 224+: multicast, reserved
}

// One question to one or more DNS servers at once, over UDP: the first
// address wins, and a server that answers without one, or with one on a
// private network, leaves the others their time. Datagrams that are not the answer to this question, or that
// come from another address, are ignored until the wait ends.
DnsReply ask_dns_servers(const std::vector<std::uint32_t>& servers, const std::string& host, std::uint16_t id,
                         std::uint32_t& ip, int wait_ms, int tries) {
    std::uint8_t query[kDnsMaxMessage];
    const std::size_t query_size = build_dns_query(host, id, query, sizeof(query));
    if (query_size == 0) return DnsReply::NotAnswer;

    const s32 s = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (s < 0) return DnsReply::NotAnswer;
    DnsReply result = DnsReply::NotAnswer;
    for (int attempt = 0; attempt < tries && result == DnsReply::NotAnswer; ++attempt) {
        std::vector<std::uint32_t> waiting;
        for (const std::uint32_t server_ip : servers) {
            NetServer server;
            server.ip = server_ip;
            server.port = kDnsPort;
            sockaddr_in to = address_of(server);
            if (net_sendto(s, query, static_cast<s32>(query_size), 0, reinterpret_cast<sockaddr*>(&to),
                           kIosAddressSize) >= 0)
                waiting.push_back(server_ip);
        }
        if (waiting.empty()) break;
        const u64 started = gettime();
        while (!waiting.empty()) {
            const u64 elapsed = diff_msec(started, gettime());
            // Stray datagrams must not restart the wait (as in DiscoverServers).
            if (cancelled() || elapsed >= static_cast<u64>(wait_ms)) break;
            if (!wait_for(s, POLLIN, wait_ms - static_cast<int>(elapsed))) break;
            std::uint8_t reply[kDnsMaxMessage];
            sockaddr_in from = {};
            socklen_t from_len = kIosAddressSize;
            const s32 got = net_recvfrom(s, reply, sizeof(reply), 0, reinterpret_cast<sockaddr*>(&from), &from_len);
            // The port is checked when IOS gives one (0: not filled in).
            const bool wrong_port = from.sin_port != 0 && ntohs(from.sin_port) != kDnsPort;
            const auto sender = std::find(waiting.begin(), waiting.end(), ntohl(from.sin_addr.s_addr));
            if (got <= 0 || sender == waiting.end() || wrong_port) continue;
            std::uint32_t address = 0;
            const DnsReply parsed = parse_dns_reply(reply, static_cast<std::size_t>(got), host, id, address);
            if (parsed == DnsReply::NotAnswer) continue;
            waiting.erase(sender);
            if (parsed == DnsReply::Address && (result != DnsReply::Address || !private_address(address))) ip = address;
            if (result != DnsReply::Address) result = parsed;
            if (parsed == DnsReply::Address && !private_address(address)) break;
        }
    }
    net_close(s);
    return result;
}

DnsReply ask_dns_server(std::uint32_t server_ip, const std::string& host, std::uint16_t id, std::uint32_t& ip,
                        int wait_ms = kDnsAnswerWaitMs, int tries = kDnsTriesPerServer) {
    return ask_dns_servers({server_ip}, host, id, ip, wait_ms, tries);
}

// The router's address, 0 when the connection has none.
std::uint32_t router_address() {
    in_addr local{}, mask{}, router{};
    return if_configex(&local, &mask, &router, true, 1) >= 0 ? ntohl(router.s_addr) : 0;
}

// IOS looks names up through the Wii's own resolver, and with DNS servers
// typed into the Wii's Internet settings that lookup can fail where the
// same servers answer other devices. So when it does, the servers saved in
// the NAND's settings are asked directly. False when none are saved for the
// connection in use, or none of them knows `host`.
bool resolve_through_saved_dns(const std::string& host, std::uint32_t& ip) {
    std::vector<std::uint8_t> config;
    std::string why;
    if (!ReadSavedNetConfig(config, why)) {
        logf("DNS: the Wii's network settings could not be read (%s)\n", why.c_str());
        return false;
    }
    const std::vector<std::uint32_t> servers = saved_dns_servers(config.data(), config.size());
    if (servers.empty()) return false;

    for (std::uint32_t server : servers) {
        if (cancelled()) return false;
        logf("DNS: asking the saved DNS server %u.%u.%u.%u for %s\n", (server >> 24) & 0xFF, (server >> 16) & 0xFF,
             (server >> 8) & 0xFF, server & 0xFF, host.c_str());
        const DnsReply reply = ask_dns_server(server, host, next_dns_id(), ip);
        if (reply == DnsReply::Address) return true;
        logf("DNS: that server %s\n", reply == DnsReply::NoAddress      ? "has no address for it"
                                       : reply == DnsReply::ServerFailed ? "could not look it up"
                                                                         : "did not answer");
    }
    return false;
}

// What the public DNS servers said about a name.
enum class PublicLookup {
    Found,      // `ip` is filled in
    NoAddress,  // the internet has no usable IPv4 address by that name (a name on the home network may)
    NoAnswer,   // none answered, or all are skipped for now
    NotAsked,   // not a name a DNS question can carry (a port, a link, a space): no server was asked
};

bool public_dns_skipped(std::size_t i) {
    const u64 failed_at = g_public_dns_failed_at[i];
    return failed_at != 0 && diff_msec(failed_at, gettime()) < kPublicDnsSkipMs;
}

// Asks the public servers in order, leaving out the ones that did not
// answer in the last five minutes.
PublicLookup resolve_through_public_dns(const std::string& host, std::uint32_t& ip) {
    // Checked before any server is asked: a question that cannot be built
    // never leaves the Wii, so it must not count as a server's silence.
    std::uint8_t question[kDnsMaxMessage];
    if (build_dns_query(host, 0, question, sizeof(question)) == 0) return PublicLookup::NotAsked;
    bool no_address = false;
    for (std::size_t i = 0; i < kPublicDnsCount; ++i) {
        if (cancelled()) return PublicLookup::NoAnswer;
        if (public_dns_skipped(i)) continue;
        const DnsReply reply = ask_dns_server(kPublicDns[i].ip, host, next_dns_id(), ip, kPublicDnsWaitMs, 1);
        // A wait cut short by a cancelled job says nothing about the server.
        if (cancelled()) return PublicLookup::NoAnswer;
        if (reply == DnsReply::NotAnswer) {
            g_public_dns_failed_at[i] = gettime();
            logf("DNS: %s did not answer about %s; left out for five minutes\n", kPublicDns[i].name, host.c_str());
            continue;
        }
        if (!g_public_dns_answered) logf("DNS: names are looked up through %s\n", kPublicDns[i].name);
        g_public_dns_answered = true;
        g_public_dns_last = i;
        g_public_dns_failed_at[i] = 0;
        if (reply == DnsReply::Address && !private_address(ip)) return PublicLookup::Found;
        if (reply == DnsReply::NoAddress) return PublicLookup::NoAddress;
        // The server failed or refused the question, or pointed into a
        // private network: the next one is asked.
        if (reply == DnsReply::Address) {
            logf("DNS: %s answered %s with a private address; not taken\n", kPublicDns[i].name, host.c_str());
            no_address = true;
        }
    }
    return no_address ? PublicLookup::NoAddress : PublicLookup::NoAnswer;
}

// A name only a home network can know: one word (a PC's name, "nas"), or
// a name under one of the suffixes home routers and devices use. It goes
// to the router (and the Wii's own DNS settings), never to the public
// servers, which cannot know it and need not hear it.
bool home_network_name(const std::string& host) {
    std::string lower = path_fold_case(host);
    // "nas." is "nas": DNS drops the final dot.
    while (!lower.empty() && lower.back() == '.') lower.pop_back();
    if (lower.find('.') == std::string::npos) return true;
    for (const char* suffix : {".lan", ".local", ".home", ".internal", ".localdomain", ".home.arpa"}) {
        const std::size_t length = std::strlen(suffix);
        if (lower.size() > length && lower.compare(lower.size() - length, length, suffix) == 0) return true;
    }
    return false;
}

bool cached_name(const std::string& host, std::uint32_t& ip) {
    for (const CachedName& name : g_names) {
        if (name.host != host) continue;
        if (diff_msec(name.found_at, gettime()) >= kNameCacheMs) return false;
        ip = name.ip;
        return true;
    }
    return false;
}

// A server that cannot be reached at a kept address is looked up afresh
// next time: the name may have moved.
void forget_address(std::uint32_t ip) {
    g_names.erase(std::remove_if(g_names.begin(), g_names.end(), [ip](const CachedName& name) { return name.ip == ip; }),
                  g_names.end());
}

void remember_name(const std::string& host, std::uint32_t ip) {
    CachedName* slot = nullptr;
    for (CachedName& name : g_names) {
        if (name.host == host) slot = &name;
    }
    if (slot == nullptr && g_names.size() < kNameCacheSize) {
        g_names.emplace_back();
        slot = &g_names.back();
    }
    // Full: the oldest makes room.
    if (slot == nullptr) {
        slot = &g_names.front();
        for (CachedName& name : g_names) {
            if (name.found_at < slot->found_at) slot = &name;
        }
    }
    slot->host = host;
    slot->ip = ip;
    slot->found_at = gettime();
}

// What was learnt about this connection (which DNS servers answer, the
// names found) is forgotten when it fails or is lost: a new one may be
// another network. A plain stop keeps it (a package sync stops and starts
// the network; a network that blocks public DNS must not cost its wait
// each time).
void forget_connection() {
    g_names.clear();
    for (u64& failed_at : g_public_dns_failed_at) failed_at = 0;
    g_public_dns_answered = false;
}

// Closes IOS's socket service (see NetStop).
void shut_down_stack() {
    close_send_handle();
    net_deinit();
    // libogc closes /dev/net/ip/top separately from the socket service
    // started through KD. Both must be released when the next program
    // keeps this IOS; an IOS reload would otherwise hide the leftover state.
    net_wc24cleanup();
    g_up = false;
    g_needs_cleanup = false;
}

// Asked after a lookup or a connection failed while the network is up: is
// it this server, or did the Wi-Fi go? When the public DNS servers have
// answered on this connection before and none of them does now, the
// connection is gone: IOS's sockets are closed and the network counts as
// failed, so the next start (after the first pause) connects again from
// scratch. IOS does not do that by itself, and every download until then
// would fail. The servers that a look-up begun at `asked_since` found
// silent (0: ask every one) are not asked again: a caller that waits a
// few seconds only would otherwise leave before the answer is known. Only
// the one that answered last gets a second chance: where the others are
// blocked, one packet lost in that look-up must not close a network that
// works. If it answers now, it is not left out of the next look-ups.
void check_connection(u64 asked_since) {
    // A silent public resolver says nothing about a local FTP session.
    if (!g_up || !g_public_dns_answered || cancelled() || FtpUsesNetwork()) return;
    // Any name will do: an answer of any kind shows the link works.
    const auto just_silent = [&](std::size_t i) { return asked_since != 0 && g_public_dns_failed_at[i] >= asked_since; };
    if (just_silent(g_public_dns_last)) {
        std::uint32_t ip = 0;
        if (ask_dns_server(kPublicDns[g_public_dns_last].ip, "gametdb.com", next_dns_id(), ip, kSecondChanceMs, 1) !=
            DnsReply::NotAnswer) {
            g_public_dns_failed_at[g_public_dns_last] = 0;
            return;
        }
        if (cancelled()) return;
    }
    // The servers not left out are asked first (a network that blocks
    // Cloudflare's should not cost their waits on every failed
    // connection), then the others. One that answers is not left out of the
    // next look-ups either.
    // Read once: a mark can run out during the waits, and its server would
    // then be in neither round.
    bool left_out[kPublicDnsCount];
    for (std::size_t i = 0; i < kPublicDnsCount; ++i) left_out[i] = public_dns_skipped(i);
    for (const bool skipped : {false, true}) {
        for (std::size_t i = 0; i < kPublicDnsCount; ++i) {
            if (left_out[i] != skipped) continue;
            if (just_silent(i)) continue;
            std::uint32_t ip = 0;
            if (ask_dns_server(kPublicDns[i].ip, "gametdb.com", next_dns_id(), ip, kPublicDnsWaitMs, 1) !=
                DnsReply::NotAnswer) {
                g_public_dns_failed_at[i] = 0;
                g_public_dns_last = i;
                return;
            }
            if (cancelled()) return;
        }
    }
    logf("Network: the connection was lost (no DNS server answers any more); connecting again in %u s\n",
         kFirstRetryMs / 1000);
    shut_down_stack();
    // A new network may answer differently: what was learnt is forgotten.
    forget_connection();
    g_failed_error = "the network connection was lost; RiftWii is connecting again";
    g_next_retry_ms = kFirstRetryMs * 2;
    record_failure(kFirstRetryMs);
}

}  // namespace

// The menu's own try at a network that is down (NetRetryInBackground).
static void retry_job() {
    std::string why;
    NetStart(why);
}

bool NetStart(std::string& error, bool retry) {
    // A start from the menu while its own retry runs (up to 20 s with no
    // Wi-Fi) is someone waiting (Download, Test network, a save): the
    // retry stops within a tenth of a second and this start tries itself.
    if (g_job == retry_job && LWP_GetSelf() != g_job_thread) NetCancelBackground();
    NetWaitForBackground();
    if (g_up) return true;
    if (!retry && in_retry_pause()) {
        error = g_failed_error;
        return false;
    }
    // IOS answers -EAGAIN while the interface comes up.
    s32 rc = -EAGAIN;
    for (int tries = 0; tries < 200 && rc == -EAGAIN; ++tries) {
        // A cancelled job stops within a tenth of a second, not after 20 s.
        if (cancelled()) break;
        g_needs_cleanup = true;
        rc = net_init();
        if (rc == -EAGAIN) usleep(100 * 1000);
    }
    if (rc < 0) {
        // A job cancelled meanwhile leaves no failure behind: whoever
        // starts the network next tries it for themselves. Close the
        // service first: net_init answers at once while its handle is open.
        if (cancelled()) {
            if (g_needs_cleanup) shut_down_stack();
            g_failed = false;
            error = "stopped before the network started";
            return false;
        }
        error = "the network did not start (" + std::to_string(rc) +
                "); check the connection in the Wii's Internet settings";
        g_failed_error = error;
        const u32 pause_ms = g_next_retry_ms;
        // A try the player asked for (Test network, a save download) does
        // not make the menu's own tries wait longer.
        if (!retry) {
            g_next_retry_ms = g_next_retry_ms * 2 < kLongestRetryMs ? g_next_retry_ms * 2 : kLongestRetryMs;
        }
        // Only the first failure in a row is logged (the log goes into
        // problem reports, and the menu tries every minute while it is
        // open); "connected again" says when it ends.
        if (!g_had_trouble) {
            logf("Network: %s; trying again in %u s, then every so often without logging until it is back\n",
                 error.c_str(), static_cast<unsigned>(pause_ms / 1000));
        }
        // A start that failed leaves IOS half set up: the next try starts
        // from a closed service, as after a lost connection (net_init
        // returns at once while its handle is still open). It may be
        // another network by then.
        if (g_needs_cleanup) shut_down_stack();
        forget_connection();
        record_failure(pause_ms);
        return false;
    }
    g_up = true;
    g_failed = false;
    g_retry_ms = kFirstRetryMs;
    g_next_retry_ms = kFirstRetryMs;
    const u32 ip = net_gethostip();
    // Only the network's part of the address: the log goes into problem
    // reports, which are posted publicly, and the first two numbers are
    // enough to tell a home network from none (0.0) or a self-assigned one.
    logf("Network: up, this Wii is %u.%u.x.x\n", (ip >> 24) & 0xFF, (ip >> 16) & 0xFF);
    if (g_had_trouble) {
        g_had_trouble = false;
        g_recoveries = g_recoveries + 1;
        logf("Network: connected again; downloads that failed meanwhile are tried again\n");
    }
    return true;
}

// Only while the pause after a failure lasts: after it, the next download
// tries the network again.
bool NetFailed() { return in_retry_pause(); }

unsigned NetRecoveries() { return g_recoveries; }

std::uint32_t NetLocalIp() {
    if (!g_up) return 0;
    return net_gethostip();
}

bool NetRetryDue() { return g_had_trouble && !g_up && !in_retry_pause(); }

bool NetDown() { return g_had_trouble && !g_up; }

bool NetRetryInBackground() { return NetRunInBackground(retry_job, true, false); }

void NetStopMenuRetry() {
    if (g_job != retry_job || LWP_GetSelf() == g_job_thread) return;
    NetCancelBackground();
    NetWaitForBackground();
}

std::int32_t NetSendOnce(std::int32_t socket, const void* data, std::size_t length) {
    return ios_send_once(socket, data, length);
}

void NetStopIfIdle() {
    NetWaitForBackground();
    if (FtpUsesNetwork()) return;
    close_send_handle();
    if (g_needs_cleanup) shut_down_stack();
}

void NetStop() {
    // Only a mandatory close (launch, reload or exit) can end FTP.
    // Background downloads and pack scans share the service with it.
    FtpStop();
    NetWaitForBackground();
    // A send can open the handle after the service was already stopped
    // (shut_down_stack after a failure): it goes before any IOS reload too.
    close_send_handle();
    if (!g_needs_cleanup) return;
    shut_down_stack();
}

void NetStopForLaunch() {
    NetCancelBackground();
    NetStop();
    logf("Network: closed before the launch\n");
}

bool NetRunInBackground(void (*job)(), bool cancellable, bool run_here) {
    if (!g_job_done) return false;
    NetWaitForBackground();  // a finished one's thread
    g_job = job;
    g_job_cancel = false;
    g_job_cancellable = cancellable;
    g_job_done = false;
    // TLS keeps its state on the heap; 32 KiB covers its RSA and EC math.
    if (LWP_CreateThread(&g_job_thread, run_job, nullptr, nullptr, 32768, 40) < 0) {
        g_job_thread = LWP_THREAD_NULL;
        g_job_done = true;
        if (!run_here) return false;
        job();
    }
    return true;
}

bool NetBackgroundBusy() { return !g_job_done; }

void NetCancelBackground() {
    if (!g_job_done && g_job_cancellable) g_job_cancel = true;
}

bool NetCancelRequested() { return cancelled(); }

void NetWaitForBackground() {
    // The job's own NetStart and NetStop go straight through.
    if (g_job_thread == LWP_THREAD_NULL || LWP_GetSelf() == g_job_thread) return;
    LWP_JoinThread(g_job_thread, nullptr);
    g_job_thread = LWP_THREAD_NULL;
}

bool DownloadFailures::waiting(const NetServer& server, std::uint32_t now_ms, bool force) {
    const unsigned current = NetRecoveries();
    if (recoveries != current) {
        recent.clear();
        recoveries = current;
    }
    bool wait = false;
    for (std::size_t i = 0; i < recent.size();) {
        const auto& entry = recent[i];
        const bool same = entry.server.ip == server.ip && entry.server.port == server.port;
        if (now_ms - entry.time >= 30000 || (force && same)) {
            recent[i] = recent.back();
            recent.pop_back();
        } else {
            if (same) wait = true;
            ++i;
        }
    }
    return wait;
}

void DownloadFailures::remember(const NetServer& server, std::uint32_t now_ms) {
    // Keep this small even if a batch uses many different servers.
    if (!NetFailed() && recent.size() < 16) recent.push_back({server, now_ms});
}

std::string NetServer::label() const {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%u.%u.%u.%u:%u", (ip >> 24) & 0xFF, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF,
                  static_cast<unsigned>(port));
    return buf;
}

std::string NetServer::folder() const {
    std::string s = label();
    s[s.find(':')] = '_';
    return s;
}

bool ParseServerFolder(const std::string& name, NetServer& out) {
    const std::size_t underscore = name.find('_');
    std::uint32_t ip = 0;
    unsigned port = 0;
    if (underscore == std::string::npos || !gcrouter::parse_dotted_ipv4(name.substr(0, underscore), ip)) return false;
    const char* text = name.c_str() + underscore + 1;
    if (!read_decimal(text, 5, port) || *text != '\0') return false;
    if (port == 0 || port > 65535) return false;
    out.ip = ip;
    out.port = static_cast<std::uint16_t>(port);
    return true;
}

bool ResolveServer(const std::string& address, std::uint16_t port, NetServer& out, std::string& error, bool can_stop,
                   bool keep_network) {
    std::uint32_t dotted = 0;
    if (gcrouter::parse_dotted_ipv4(address, dotted)) {
        out.ip = dotted;
        out.port = port;
        return true;
    }
    std::uint32_t found = 0;
    if (cached_name(address, found)) {
        out.ip = found;
        out.port = port;
        return true;
    }
    // Public DNS first; a name it has no address for may be one on the home
    // network (a RiiFS server, a share), which only the router knows, so
    // IOS's resolver (the router's or the typed-in servers) comes next,
    // then the typed-in servers asked directly.
    const u64 asked_since = gettime();
    const PublicLookup public_lookup = home_network_name(address)
                                           ? PublicLookup::NotAsked
                                           : resolve_through_public_dns(address, found);
    bool resolved = public_lookup == PublicLookup::Found;
    // None of the public servers answered (or they were skipped): if they
    // did earlier on this connection, the connection may be gone. Those
    // this look-up did not get to are asked as well. Not under a
    // plugin's room (`keep_network`): it has sockets open, and the home
    // network they use can be up without the internet.
    const bool maybe_lost = public_lookup == PublicLookup::NoAnswer && g_public_dns_answered && !keep_network &&
                            !FtpUsesNetwork();
    // A look-up that can be stopped checks before the router and the
    // typed-in servers get their full waits: its caller waits a few seconds
    // only, and their silence would use them up each time, so a lost
    // connection would never be found out. One quick question to all of
    // them first: one that answers, even without an address, shows that
    // the Wii is still on its network, so closing it would not help. One
    // slower than that costs a reconnect; the next try has its full wait.
    bool others_answered = false;
    if (maybe_lost && can_stop && !cancelled()) {
        std::vector<std::uint8_t> config;
        std::string why;
        std::vector<std::uint32_t> others;
        if (ReadSavedNetConfig(config, why)) others = saved_dns_servers(config.data(), config.size());
        const std::uint32_t router = router_address();
        if (router != 0 && std::find(others.begin(), others.end(), router) == others.end()) others.push_back(router);
        const DnsReply reply = ask_dns_servers(others, address, next_dns_id(), found, kQuickOthersMs, 1);
        resolved = reply == DnsReply::Address;
        others_answered = reply != DnsReply::NotAnswer;
    }
    if (maybe_lost && can_stop && !others_answered) {
        check_connection(asked_since);
        if (!g_up) {
            error = "cannot find the address of " + address;
            return false;
        }
    }
    if (!resolved && !cancelled() && can_stop) {
        const std::uint32_t router = router_address();
        resolved = router != 0 && ask_dns_server(router, address, next_dns_id(), found) == DnsReply::Address;
    } else if (!resolved && !cancelled()) {
        hostent* host = net_gethostbyname(address.c_str());
        if (host != nullptr && host->h_addr_list != nullptr && host->h_addr_list[0] != nullptr) {
            std::uint32_t ip;
            std::memcpy(&ip, host->h_addr_list[0], sizeof(ip));
            found = ntohl(ip);
            resolved = true;
        }
    }
    if (!resolved && !cancelled()) resolved = resolve_through_saved_dns(address, found);
    if (resolved) {
        // Only public addresses are kept: a home device's can change at
        // the router's next lease, and a private address for a public name
        // is a login page's or a router's that took the question over.
        if (!private_address(found)) remember_name(address, found);
        out.ip = found;
        out.port = port;
        return true;
    }
    error = "cannot find the address of " + address;
    // With no short wait to keep to, they are all asked once more, unless
    // every one of them was just asked.
    if (maybe_lost && !can_stop) {
        const bool all_just_asked = std::all_of(std::begin(g_public_dns_failed_at), std::end(g_public_dns_failed_at),
                                                [&](u64 failed_at) { return failed_at >= asked_since; });
        check_connection(all_just_asked ? asked_since : 0);
    }
    return false;
}

std::vector<NetServer> DiscoverServers(std::uint16_t port, int timeout_ms) {
    std::vector<NetServer> found;
    const s32 s = net_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (s < 0) return found;
    int on = 1;
    net_setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof(on));
    // The ping: one big-endian word, 0x10. A server answers with its TCP
    // port, from its own address.
    NetServer everyone;
    everyone.ip = 0xFFFFFFFFu;
    everyone.port = port;
    sockaddr_in to = address_of(everyone);
    const std::uint8_t ping[4] = {0, 0, 0, 0x10};
    for (int round = 0; round < 3; ++round) {
        net_sendto(s, ping, sizeof(ping), 0, reinterpret_cast<sockaddr*>(&to), kIosAddressSize);
        const int slice = timeout_ms / 3;
        const u64 started = gettime();
        for (;;) {
            // A reply must not restart the round's timeout: duplicate or
            // malformed datagrams can otherwise keep discovery here forever.
            const u64 elapsed = diff_msec(started, gettime());
            if (slice <= 0 || elapsed >= static_cast<u64>(slice)) break;
            const int remaining = slice - static_cast<int>(elapsed);
            if (!wait_for(s, POLLIN, remaining)) break;
            std::uint8_t reply[4];
            sockaddr_in from;
            socklen_t from_len = kIosAddressSize;
            if (net_recvfrom(s, reply, sizeof(reply), 0, reinterpret_cast<sockaddr*>(&from), &from_len) != 4) continue;
            NetServer server;
            server.ip = ntohl(from.sin_addr.s_addr);
            const std::uint32_t p = (std::uint32_t(reply[0]) << 24) | (std::uint32_t(reply[1]) << 16) |
                                    (std::uint32_t(reply[2]) << 8) | reply[3];
            if (p == 0 || p > 65535) continue;
            server.port = static_cast<std::uint16_t>(p);
            bool seen = false;
            for (const NetServer& f : found) seen = seen || (f.ip == server.ip && f.port == server.port);
            if (!seen) found.push_back(server);
        }
        if (!found.empty()) break;
    }
    net_close(s);
    return found;
}

SocketTransport::~SocketTransport() { close(); }

bool SocketTransport::connect(const NetServer& server, int timeout_ms, std::string& error) {
    close();
    socket_ = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (socket_ < 0) {
        error = "cannot open a socket (" + std::to_string(socket_) + ")";
        socket_ = -1;
        return false;
    }
    // Non-blocking while connecting, so a PC that is off costs the timeout
    // and not the stack's own minute.
    const s32 flags = net_fcntl(socket_, F_GETFL, 0);
    if (flags >= 0) net_fcntl(socket_, F_SETFL, static_cast<u32>(flags) | kIosNonBlock);
    sockaddr_in to = address_of(server);
    s32 rc = -EINPROGRESS;
    const int limit = timeout_ms < kConnectTimeoutMs ? timeout_ms : kConnectTimeoutMs;
    const u64 started = gettime();
    for (int waited = 0; waited <= limit && !cancelled(); waited += 50) {
        rc = net_connect(socket_, reinterpret_cast<sockaddr*>(&to), sizeof(to));
        if (rc == 0 || rc == -EISCONN) {
            rc = 0;
            break;
        }
        if (rc != -EINPROGRESS && rc != -EALREADY) break;
        usleep(50 * 1000);
    }
    if (flags >= 0) net_fcntl(socket_, F_SETFL, static_cast<u32>(flags) & ~kIosNonBlock);
    if (rc != 0) {
        if (rc == -ECONNREFUSED) {
            error = "the server refused the connection at " + server.label();
        } else {
            error = "cannot connect to " + server.label() + " (" + std::to_string(rc) + ")";
        }
        close();
        // A cancelled job says nothing about the address, unless it had
        // waited for seconds already: a kept address would then hide a lost
        // connection from every try of a page that leaves early. Without
        // it, the next try looks the name up, which finds that out.
        if (!cancelled() || diff_msec(started, gettime()) >= kSilentConnectMs) forget_address(server.ip);
        // A refusal is an answer: the network works, the server is not
        // listening. Anything else (no answer at all) may be a lost Wi-Fi.
        if (rc != -ECONNREFUSED && !cancelled()) check_connection(0);
        return false;
    }
    int on = 1;
    net_setsockopt(socket_, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    return true;
}

void SocketTransport::close() {
    if (socket_ >= 0) net_close(socket_);
    socket_ = -1;
}

bool SocketTransport::send(const void* data, std::size_t length) {
    const auto* p = static_cast<const std::uint8_t*>(data);
    // A server that stops reading must not hold the send for ever: the time
    // limit counts from the last bytes that went out, so a long send that
    // keeps moving is never cut, and EAGAIN after a ready poll can't loop.
    u64 progress_at = gettime();
    while (length > 0 && socket_ >= 0) {
        const u64 waited = diff_msec(progress_at, gettime());
        if (waited >= static_cast<u64>(timeout_ms_)) return false;
        if (!wait_for(socket_, POLLOUT, timeout_ms_ - static_cast<int>(waited))) return false;
        const s32 n = ios_send_once(socket_, p, length);
        if (n == -EAGAIN) continue;
        if (n <= 0) return false;
        p += n;
        length -= static_cast<std::size_t>(n);
        progress_at = gettime();
    }
    return length == 0;
}

bool SocketTransport::send_some(const void* data, std::size_t max, std::size_t& sent) {
    sent = 0;
    // One timeout for the call: a retry after EAGAIN waits only for what is
    // left of it.
    const u64 started = gettime();
    while (socket_ >= 0) {
        const u64 waited = diff_msec(started, gettime());
        if (waited >= static_cast<u64>(timeout_ms_)) return false;
        if (!wait_for(socket_, POLLOUT, timeout_ms_ - static_cast<int>(waited))) return false;
        const s32 n = ios_send_once(socket_, data, max);
        if (n == -EAGAIN) continue;
        if (n <= 0) return false;
        sent = static_cast<std::size_t>(n);
        return true;
    }
    return false;
}

bool SocketTransport::receive(void* data, std::size_t length) {
    auto* p = static_cast<std::uint8_t*>(data);
    while (length > 0 && socket_ >= 0) {
        if (!wait_for(socket_, POLLIN, timeout_ms_)) return false;
        const s32 n = net_recv(socket_, p, static_cast<s32>(length > 0x8000 ? 0x8000 : length), 0);
        if (n == -EAGAIN) continue;
        if (n <= 0) return false;
        p += n;
        length -= static_cast<std::size_t>(n);
    }
    return length == 0;
}

bool SocketTransport::receive_some(void* data, std::size_t max, std::size_t& got) {
    got = 0;
    if (socket_ < 0) return false;
    for (;;) {
        // A server that answers and closes at once can leave only a hang-up
        // in revents: the reply is still waiting, so read it (recv then
        // gives the data, or 0 for the close).
        std::uint32_t revents = 0;
        const s32 polled = poll_for(socket_, POLLIN, timeout_ms_, revents);
        if (polled <= 0 || (revents & (POLLIN | POLLHUP | POLLERR)) == 0) {
            logf("Net: nothing to read (poll %d, revents 0x%x)\n", static_cast<int>(polled), static_cast<unsigned>(revents));
            return false;
        }
        const s32 n = net_recv(socket_, data, static_cast<s32>(max > 0x8000 ? 0x8000 : max), 0);
        if (n == -EAGAIN) continue;
        if (n < 0) {
            logf("Net: recv failed (%d)\n", static_cast<int>(n));
            return false;
        }
        got = static_cast<std::size_t>(n);
        return true;
    }
}

}  // namespace riftwii::wii

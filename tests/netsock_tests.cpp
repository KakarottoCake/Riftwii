// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netsock.hpp"

#include <network.h>
#include <ogc/ipc.h>
#include <ogc/lwp.h>
#include <poll.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <iostream>
#include <vector>

#include "netconfig.hpp"
#include "riftwii/dnsquery.hpp"

u64 netsock_test_time = 0;

namespace {
enum class Reply { Quiet, Valid, InvalidPort, Short, ManyPorts, Dns, DnsOtherSender };
Reply reply = Reply::Quiet;
unsigned received = 0;
unsigned sent = 0;
unsigned closed = 0;
int failures = 0;
unsigned trickle_ms = 0;  // net_recv gives one byte and takes this long
s32 init_result = 0;
unsigned init_calls = 0;
std::string cleanup_calls;
unsigned launch_log_calls = 0;
unsigned start_failure_logs = 0;
unsigned recovery_logs = 0;
bool cancel_during_init = false;
lwp_t current_thread = 1;
void* (*pending_job)(void*) = nullptr;
// What the last net_sendto sent, and to whom, for the DNS server to answer.
std::vector<std::uint8_t> last_sent;
std::uint32_t last_destination = 0;
std::vector<std::uint32_t> to_answer;  // the DNS servers whose answer is on its way
std::vector<std::uint32_t> asked;  // every DNS server asked, in order
// The DNS servers that answer (Reply::Dns); the others stay quiet.
std::vector<std::uint32_t> answering;
unsigned lost_questions = 0;  // the next ones to get lost on the way
// Of those, the ones that answer "server failure", and the ones that
// answer with an address on a private network (a captive portal).
std::vector<std::uint32_t> failing;
std::vector<std::uint32_t> private_answer;
constexpr std::uint32_t kCloudflare = 0x01010101u;
constexpr std::uint32_t kCloudflareBackup = 0x01000001u;
constexpr std::uint32_t kGoogle = 0x08080808u;
constexpr std::uint32_t kGoogleBackup = 0x08080404u;
// The settings file the NAND "holds" and the address the DNS answer has.
std::vector<std::uint8_t> nand_config;
constexpr std::uint32_t kSavedDnsServer = 0x0A000035u;  // 10.0.0.53
constexpr std::uint32_t kAnsweredAddress = 0x5DB8D822u;

void expect(bool condition, const char* message) {
    if (condition) return;
    std::cerr << message << '\n';
    ++failures;
}

bool listed(const std::vector<std::uint32_t>& servers, std::uint32_t server) {
    return std::find(servers.begin(), servers.end(), server) != servers.end();
}
bool answers(std::uint32_t server) { return listed(answering, server); }

// A fresh connection: what the last one learnt (names, DNS servers that
// did not answer) is forgotten when a start fails (a plain stop keeps it).
void fresh_network() {
    std::string error;
    riftwii::wii::NetStop();
    init_result = -EIO;
    riftwii::wii::NetStart(error, true);
    init_result = 0;
    riftwii::wii::NetStart(error, true);
    asked.clear();
    sent = received = closed = 0;
}

void start_network() {
    std::string error;
    expect(!riftwii::wii::NetStart(error, true), "Cancelled network start succeeded");
}

void test_cancelled_retry() {
    using namespace riftwii::wii;
    // Both cancellation between retries and cancellation during the final
    // failing net_init must leave the next caller free to try again.
    for (s32 cancelled_result : {-EAGAIN, -EIO}) {
        NetStop();
        std::string error;
        init_result = -EIO;
        expect(!NetStart(error, true), "Initial network failure succeeded");
        expect(NetFailed(), "Initial network failure was not recorded");

        init_result = cancelled_result;
        cancel_during_init = true;
        cleanup_calls.clear();
        expect(NetRunInBackground(start_network, true, false), "Could not start mock network job");
        current_thread = 2;
        void* (*job)(void*) = pending_job;
        pending_job = nullptr;
        job(nullptr);
        current_thread = 1;
        NetWaitForBackground();
        expect(!NetFailed(), "Cancelled retry left the previous network failure cached");
        expect(cleanup_calls == "handle;service;", "A cancelled start left IOS's sockets half set up");

        init_result = 0;
        init_calls = 0;
        expect(NetStart(error), "Network start after a cancelled retry was held back");
        expect(init_calls == 1, "Network start after cancellation did not try net_init");
    }
    NetStop();
}

void test_launch_cleanup() {
    using namespace riftwii::wii;
    // IOS's socket service can survive even a start that failed to get
    // an address. Both outcomes must be cleaned before keeping this IOS.
    for (s32 result : {0, -EIO}) {
        NetStop();
        init_result = result;
        std::string error;
        cleanup_calls.clear();
        expect(NetStart(error, true) == (result == 0), "Unexpected network start result");
        // A failed start is cleaned straight away, so the next try (after
        // its pause) starts IOS afresh; a working one at the launch.
        if (result == 0) {
            expect(cleanup_calls.empty(), "A working start closed IOS's sockets");
        } else {
            expect(cleanup_calls == "handle;service;", "A failed start left IOS's sockets half set up");
            cleanup_calls.clear();
        }
        launch_log_calls = 0;

        NetStopForLaunch();
        expect(cleanup_calls == (result == 0 ? "handle;service;" : ""),
               "Launch did not close the handle and then clean IOS sockets once");
        expect(launch_log_calls == 1, "Launch did not log that the network was closed");
        NetStop();
        expect(cleanup_calls == (result == 0 ? "handle;service;" : ""), "Repeated stop cleaned IOS sockets twice");

        // A failed launch may return to the menu and start networking again.
        init_result = 0;
        init_calls = 0;
        expect(NetStart(error, true), "Network could not start again after launch cleanup");
        expect(init_calls == 1, "Launch cleanup left the network marked as running");
        NetStop();
    }
}
}  // namespace

s32 net_init() {
    ++init_calls;
    if (cancel_during_init) {
        cancel_during_init = false;
        riftwii::wii::NetCancelBackground();
    }
    return init_result;
}

void net_deinit() { cleanup_calls += "handle;"; }

void net_wc24cleanup() { cleanup_calls += "service;"; }

lwp_t LWP_GetSelf() { return current_thread; }

int LWP_CreateThread(lwp_t* thread, void* (*job)(void*), void*, void*, std::size_t, int) {
    *thread = 2;
    pending_job = job;
    return 0;
}

// Joining waits for the job to finish: one not run yet runs now, on its
// own thread, as it would have meanwhile.
int LWP_JoinThread(lwp_t, void**) {
    void* (*job)(void*) = pending_job;
    pending_job = nullptr;
    if (job != nullptr) {
        const lwp_t joining = current_thread;
        current_thread = 2;
        job(nullptr);
        current_thread = joining;
    }
    return 0;
}

s32 net_close(s32) {
    ++closed;
    to_answer.clear();
    return 0;
}

s32 net_poll(pollsd* sockets, unsigned, int timeout_ms) {
    // Stop the hostile stream eventually so the old code fails assertions
    // rather than hanging the test runner. A real sender need never stop.
    const bool silent_dns = reply == Reply::Dns && to_answer.empty();
    if (reply != Reply::Quiet && !silent_dns && received < 10000) {
        ++netsock_test_time;
        sockets[0].revents = sockets[0].events;
        return 1;
    }
    netsock_test_time += timeout_ms;
    sockets[0].revents = 0;
    return 0;
}

s32 net_sendto(s32, const void* data, s32 size, int, const sockaddr* to, socklen_t) {
    ++sent;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    last_sent.assign(bytes, bytes + size);
    last_destination = ntohl(reinterpret_cast<const sockaddr_in*>(to)->sin_addr.s_addr);
    if (reply == Reply::Dns || reply == Reply::DnsOtherSender) asked.push_back(last_destination);
    if (lost_questions > 0)
        --lost_questions;
    else if (answers(last_destination))
        to_answer.push_back(last_destination);
    return size;
}

s32 net_recv(s32, void* data, s32, int) {
    if (trickle_ms == 0) return 0;
    netsock_test_time += trickle_ms;
    *static_cast<std::uint8_t*>(data) = 0;
    return 1;
}

s32 net_recvfrom(s32, void* data, s32, int, sockaddr* address, socklen_t*) {
    ++received;
    auto* from = reinterpret_cast<sockaddr_in*>(address);
    if (reply == Reply::Dns || reply == Reply::DnsOtherSender) {
        if (!to_answer.empty()) {
            last_destination = to_answer.front();
            to_answer.erase(to_answer.begin());
        }
        // The question sent, turned into an answer with one A record that
        // points back at the question's name.
        std::vector<std::uint8_t> answer = last_sent;
        answer[2] = 0x81;
        answer[3] = 0x80;
        const std::uint32_t address = listed(private_answer, last_destination) ? 0xC0A80101u : kAnsweredAddress;
        if (listed(failing, last_destination)) {
            answer[3] = 0x82;  // server failure, no records
        } else {
            answer[7] = 1;
            const std::uint8_t record[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 1, 0x2C, 0, 4,
                                           static_cast<std::uint8_t>(address >> 24),
                                           static_cast<std::uint8_t>(address >> 16),
                                           static_cast<std::uint8_t>(address >> 8),
                                           static_cast<std::uint8_t>(address)};
            answer.insert(answer.end(), record, record + sizeof(record));
        }
        std::memcpy(data, answer.data(), answer.size());
        from->sin_addr.s_addr = htonl(reply == Reply::Dns ? last_destination : 0xC0A80114u);
        from->sin_port = htons(53);
        return static_cast<s32>(answer.size());
    }
    from->sin_addr.s_addr = htonl(0xC0A80114u);
    const unsigned char port[4] = {0, 0, 4, 0x71};  // 1137
    std::memcpy(data, port, sizeof(port));
    if (reply == Reply::InvalidPort) std::memset(data, 0, sizeof(port));
    if (reply == Reply::ManyPorts) static_cast<std::uint8_t*>(data)[3] = static_cast<std::uint8_t>(received);
    return reply == Reply::Short ? 3 : 4;
}

namespace riftwii::wii {
void logf(const char* format, ...) {
    if (std::strcmp(format, "Network: closed before the launch\n") == 0) ++launch_log_calls;
    if (std::strncmp(format, "Network: %s; trying again", 25) == 0) ++start_failure_logs;
    if (std::strncmp(format, "Network: connected again", 24) == 0) ++recovery_logs;
}

bool ReadSavedNetConfig(std::vector<std::uint8_t>& config, std::string& why) {
    config = nand_config;
    if (config.empty()) why = "no settings file in the test";
    return !config.empty();
}
}  // namespace riftwii::wii

// A receive waits only as long as set_receive_timeout says (the clock
// question's short wait, tls.cpp's AskServerDate), not the 10 s default.
void test_receive_timeout() {
    reply = Reply::Quiet;
    riftwii::wii::SocketTransport transport;
    riftwii::wii::NetServer server;
    server.ip = 0xC0A80114u;
    server.port = 80;
    std::string error;
    expect(transport.connect(server, 1000, error), "The transport did not connect to the stub socket");
    transport.set_receive_timeout(500);
    netsock_test_time = 0;
    unsigned char data[16];
    std::size_t got = 0;
    expect(!transport.receive_some(data, sizeof(data), got), "A receive with nothing to read succeeded");
    // poll_for looks at the clock before each 100 ms slice, and pauses 1 ms
    // between them: it ends within a slice and those pauses past the timeout.
    expect(netsock_test_time >= 500, "A receive gave up before its timeout");
    expect(netsock_test_time <= 700, "A receive waited past its own timeout");
}

// A connection that sends a byte now and then never runs the timeout out;
// the limit on the whole does.
void test_receive_time_limit() {
    reply = Reply::Valid;
    received = 0;
    trickle_ms = 400;
    riftwii::wii::SocketTransport transport;
    riftwii::wii::NetServer server;
    server.ip = 0xC0A80114u;
    server.port = 1137;
    std::string error;
    expect(transport.connect(server, 1000, error), "The transport did not connect to the stub socket");
    transport.set_receive_timeout(500);
    unsigned char data[100];
    expect(transport.receive(data, sizeof(data)), "A slow receive failed with no limit set");
    expect(!transport.time_is_up(), "Time was up with no limit set");
    netsock_test_time = 1000;
    transport.set_time_limit(2000);
    expect(transport.receive(data, 2), "A receive within the limit failed");
    expect(!transport.receive(data, sizeof(data)), "A receive went on past the limit");
    expect(transport.time_is_up(), "The limit passed unnoticed");
    expect(netsock_test_time >= 3000 && netsock_test_time <= 3500, "The limit did not end the receive in time");
    expect(!transport.receive(data, 1), "A receive after the limit succeeded");
    trickle_ms = 0;
    received = 0;
    reply = Reply::Quiet;
}

// A server that takes one byte at a time always makes progress; a send with
// a deadline still ends there, and one without goes through.
void test_send_deadline() {
    using namespace riftwii::wii;
    reply = Reply::Valid;  // the socket is ready 1 ms after each poll
    SocketTransport transport;
    NetServer server;
    server.ip = 0xC0A80114u;
    server.port = 80;
    std::string error;
    expect(transport.connect(server, 1000, error), "The transport did not connect to the stub socket");
    netsock_test_send_most = 1;
    const std::vector<unsigned char> request(5000, 'x');
    netsock_test_time = 1000;
    received = 0;
    transport.set_send_deadline(netsock_test_time + 2000);
    expect(!transport.send(request.data(), request.size()), "A send went on past its deadline");
    expect(netsock_test_time >= 2900 && netsock_test_time <= 3100, "A send did not end at its deadline");
    transport.set_send_deadline(netsock_test_time + 20000);
    expect(transport.send(request.data(), request.size()), "A slow send inside its deadline failed");
    transport.set_send_deadline(0);
    expect(transport.send(request.data(), request.size()), "A slow send without a deadline failed");
    netsock_test_send_most = 0;
    reply = Reply::Quiet;
}

// A connection selected with typed-in DNS servers: 10.0.0.53 and none.
std::vector<std::uint8_t> typed_dns_config() {
    std::vector<std::uint8_t> config(riftwii::kNetConfigSize, 0);
    const std::size_t base = riftwii::kNetConfigHeaderSize;
    config[base] = riftwii::kNetFlagSelected;
    config[base + 16] = 10;
    config[base + 19] = 53;
    return config;
}

// A look-up that must stop when told to (a netplay room's) never goes
// through IOS's own, which can't be: the router is asked directly.
void test_stoppable_look_up() {
    using namespace riftwii::wii;
    constexpr std::uint32_t kRouter = 0xC0A80101u;
    NetServer found;
    std::string error;
    reply = Reply::Dns;
    answering = {kRouter};
    nand_config.clear();
    mock_gateway = kRouter;
    mock_router_address = 0x0A0B0C0Du;  // what IOS would say
    fresh_network();
    expect(ResolveServer("room.example", 0, found, error, true) && found.ip == kAnsweredAddress,
           "The router was not asked directly");
    expect(asked.back() == kRouter, "The router was not asked last");
    mock_gateway = 0;
    fresh_network();
    expect(!ResolveServer("other.example", 0, found, error, true), "IOS's look-up was used where it can't be stopped");
    mock_router_address = 0;
}

// IOS cannot find the name (the mock's net_gethostbyname never does); the
// DNS server saved in the NAND can.
void test_saved_dns_fallback() {
    using namespace riftwii::wii;
    NetServer found;
    std::string error;

    reply = Reply::Dns;
    answering = {kSavedDnsServer};
    nand_config = typed_dns_config();
    fresh_network();
    expect(ResolveServer("example.com", 80, found, error), "A name IOS could not find was not asked of the saved DNS server");
    expect(found.ip == kAnsweredAddress && found.port == 80, "The saved DNS server's answer was lost");
    expect(asked == std::vector<std::uint32_t>({kCloudflare, kCloudflareBackup, kGoogle, kGoogleBackup, kSavedDnsServer}),
           "The public DNS servers were not asked once each, in order, before the saved one");
    expect(closed == 5, "A DNS question's socket was left open");

    // A dotted address needs no DNS at all.
    sent = 0;
    expect(ResolveServer("192.168.1.20", 80, found, error) && sent == 0, "A dotted address asked DNS");

    // An answer from an address that was not asked is ignored.
    reply = Reply::DnsOtherSender;
    fresh_network();
    error.clear();
    expect(!ResolveServer("example.org", 80, found, error), "An answer from another sender was accepted");
    expect(error == "cannot find the address of example.org", "The failure did not name the host");
    expect(sent == 4 + 2, "The public servers were not asked once and the saved one twice");

    // No settings file, or no servers typed in: IOS's failure stands, and
    // nothing is sent.
    reply = Reply::Dns;
    answering = {kSavedDnsServer};
    fresh_network();
    nand_config.clear();
    expect(!ResolveServer("example.net", 80, found, error), "A name was found without any saved DNS server");
    nand_config = typed_dns_config();
    nand_config[riftwii::kNetConfigHeaderSize] |= riftwii::kNetFlagDnsFromDhcp;
    expect(!ResolveServer("example.net", 80, found, error), "A DNS-from-router connection asked a saved server");
    expect(std::find(asked.begin(), asked.end(), kSavedDnsServer) == asked.end(),
           "DNS questions went to a saved server with none to ask");
    reply = Reply::Quiet;
    nand_config.clear();
}

// Cloudflare first; a name found is kept, not asked again.
void test_public_dns_first() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kCloudflare, kGoogle};
    fresh_network();
    NetServer found;
    std::string error;
    expect(ResolveServer("www.gametdb.com", 443, found, error), "Cloudflare's answer was not taken");
    expect(found.ip == kAnsweredAddress && found.port == 443, "The public answer was lost");
    expect(asked == std::vector<std::uint32_t>({kCloudflare}), "Another server was asked before Cloudflare");
    expect(ResolveServer("www.gametdb.com", 80, found, error) && found.port == 80, "A kept name was not found");
    expect(asked.size() == 1, "A name found a moment ago was asked again");
    // Kept ten minutes, then asked again.
    netsock_test_time += 10 * 60 * 1000;
    expect(ResolveServer("www.gametdb.com", 80, found, error), "An old name was not found again");
    expect(asked.size() == 2, "A name kept past ten minutes was not asked again");
    reply = Reply::Quiet;
}

// Cloudflare silent: Google answers, and Cloudflare's servers are left out
// for five minutes, then asked again.
void test_public_dns_fallback() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kGoogle};
    fresh_network();
    NetServer found;
    std::string error;
    expect(ResolveServer("a.example", 80, found, error), "Google's answer was not taken after Cloudflare's silence");
    expect(asked == std::vector<std::uint32_t>({kCloudflare, kCloudflareBackup, kGoogle}),
           "The servers were not asked Cloudflare first, then its backup, then Google");
    asked.clear();
    expect(ResolveServer("b.example", 80, found, error), "A second name was not found");
    expect(asked == std::vector<std::uint32_t>({kGoogle}), "Silent servers were asked again within five minutes");
    asked.clear();
    answering = {kCloudflare, kGoogle};
    netsock_test_time += 5 * 60 * 1000;
    expect(ResolveServer("c.example", 80, found, error), "A third name was not found");
    expect(asked == std::vector<std::uint32_t>({kCloudflare}), "Cloudflare was not asked again after five minutes");
    reply = Reply::Quiet;
}

// A public server that fails or refuses the question is not the last word:
// the next one is asked. One that points a public name into a private
// network (a captive portal, a router taking over port 53) is not taken.
void test_public_dns_failures_move_on() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kCloudflare, kCloudflareBackup, kGoogle};
    failing = {kCloudflare};
    private_answer = {kCloudflareBackup};
    fresh_network();
    NetServer found;
    std::string error;
    expect(ResolveServer("portal.example", 80, found, error), "No public server's answer was taken");
    expect(found.ip == kAnsweredAddress, "A private address from a public server was taken");
    expect(asked == std::vector<std::uint32_t>({kCloudflare, kCloudflareBackup, kGoogle}),
           "A failing or private answer did not move on to the next server");
    failing.clear();
    private_answer.clear();
    NetStop();
    reply = Reply::Quiet;
}

// A name no DNS question can carry (an address with a port, a link) is not
// the servers' fault: none is asked, none is left out for five minutes,
// and the connection is not taken for lost.
void test_unaskable_name_blames_no_server() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kCloudflare};
    fresh_network();
    NetServer found;
    std::string error;
    expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
    asked.clear();
    cleanup_calls.clear();
    for (const char* name : {"192.168.1.5:1137", "http://a.example/", "two words.example"}) {
        expect(!ResolveServer(name, 80, found, error), "A name DNS cannot carry was found");
    }
    expect(asked.empty(), "A public server was asked about a name DNS cannot carry");
    expect(cleanup_calls.empty() && !NetFailed() && !NetDown(), "A name DNS cannot carry took the network down");
    expect(ResolveServer("after.example", 80, found, error) && asked == std::vector<std::uint32_t>({kCloudflare}),
           "Cloudflare was left out after a name it was never asked about");
    NetStop();
    reply = Reply::Quiet;
}

// A full name the public servers have no address for (a home network's own
// domain): the router is asked after them, and its answer is taken.
void test_router_finds_home_names() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering.clear();
    fresh_network();
    mock_router_address = 0xC0A80105u;
    NetServer found;
    std::string error;
    expect(ResolveServer("files.example.net", 1137, found, error), "The router's answer for a home name was not taken");
    expect(found.ip == 0xC0A80105u && found.port == 1137, "The router's answer was lost");
    expect(asked.size() == 4, "The public servers were not asked first");
    mock_router_address = 0;
    NetStop();
    reply = Reply::Quiet;
}

// A server that cannot be reached is not proof the Wi-Fi is gone: a refusal
// is an answer, and a server that is simply off leaves the network up while
// the public servers still answer. Only when they fall silent too is the
// connection closed.
void test_connect_failures() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kCloudflare};
    fresh_network();
    NetServer found;
    std::string error;
    expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
    NetServer server;
    server.ip = 0xC0A80114u;
    server.port = 1137;
    SocketTransport transport;

    cleanup_calls.clear();
    mock_connect_result = -ECONNREFUSED;
    expect(!transport.connect(server, 1000, error), "A refused connection connected");
    expect(cleanup_calls.empty() && !NetDown(), "A refusal took the network down");

    asked.clear();
    mock_connect_result = -EHOSTUNREACH;
    expect(!transport.connect(server, 1000, error), "An unreachable server connected");
    expect(!asked.empty(), "A server that could not be reached did not make the network check itself");
    expect(cleanup_calls.empty() && !NetDown(), "A server that is off took the network down");

    answering.clear();
    expect(!transport.connect(server, 1000, error), "An unreachable server connected");
    expect(cleanup_calls == "handle;service;", "No answer from anyone did not close IOS's sockets");
    expect(NetFailed() && NetDown(), "No answer from anyone was not taken for a lost connection");
    mock_connect_result = 0;
    // Back up, so the next test starts from the shortest pause.
    init_result = 0;
    netsock_test_time += 5000;
    expect(NetStart(error), "The network did not start again after the pause");
    NetStop();
    reply = Reply::Quiet;
}

// The menu's own retry runs on the network's thread; a start the player is
// waiting for stops it and tries at once, instead of waiting up to 20 s for
// it and then trying again.
void test_player_start_stops_menu_retry() {
    using namespace riftwii::wii;
    NetStop();
    std::string error;
    init_result = -EIO;
    expect(!NetStart(error), "A start with no network worked");
    netsock_test_time += 5000;
    expect(NetRetryDue() && NetRetryInBackground(), "The menu's retry did not start");
    init_calls = 0;
    expect(!NetStart(error, true), "A start with no network worked");
    expect(init_calls == 1, "A player's start waited for the menu's retry to try the network first");
    // A job the player starts (the network test) stops the retry first.
    init_result = -EIO;
    netsock_test_time += 60000;
    expect(NetRetryDue() && NetRetryInBackground(), "The menu's retry did not start again");
    init_calls = 0;
    NetStopMenuRetry();
    expect(!NetBackgroundBusy() && init_calls == 0, "The menu's retry was not stopped for the player's job");
    // Back up, for the tests that follow.
    init_result = 0;
    expect(NetStart(error, true), "The network did not start once it was back");
    NetStop();
}

// Names only the home network knows never go to the public servers, and
// home addresses are not kept (a device's lease can change).
void test_home_names_stay_home() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kCloudflare};
    fresh_network();
    mock_router_address = 0xC0A80105u;
    NetServer found;
    std::string error;
    for (const char* name : {"nas", "nas.", "MyPC.lan", "printer.local", "router.home", "nas.internal",
                             "pc.localdomain", "box.home.arpa", "tv.LAN."}) {
        asked.clear();
        expect(ResolveServer(name, 445, found, error) && found.ip == 0xC0A80105u, "The router's home name was lost");
        expect(asked.empty(), "A home network name was sent to a public server");
    }
    // Asked of the router again, at its new address, not kept.
    mock_router_address = 0xC0A80106u;
    expect(ResolveServer("nas", 445, found, error) && found.ip == 0xC0A80106u, "A home name's old address was kept");
    mock_router_address = 0;
    NetStop();
    reply = Reply::Quiet;
}

// A kept address that cannot be reached is dropped: the next lookup asks.
void test_unreachable_address_forgotten() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kCloudflare};
    fresh_network();
    NetServer found;
    std::string error;
    expect(ResolveServer("moved.example", 80, found, error), "The name was not found");
    SocketTransport transport;
    mock_connect_result = -ECONNREFUSED;
    expect(!transport.connect(found, 1000, error), "A refused connection connected");
    mock_connect_result = 0;
    asked.clear();
    expect(ResolveServer("moved.example", 80, found, error) && asked.size() == 1,
           "An address that could not be reached was kept");
    NetStop();
    reply = Reply::Quiet;
}

// The public room list leaves a try after a few seconds: with the address
// kept, a lost connection only showed as a connect that never ended, so no
// try ever found it out. A connect stopped early keeps the address.
u64 stop_connect_at = 0;
riftwii::wii::NetServer stopped_server;
void connect_job() {
    std::string error;
    riftwii::wii::SocketTransport transport;
    expect(!transport.connect(stopped_server, 8000, error), "A stopped connect connected");
}

void test_stopped_connect_forgets_address() {
    using namespace riftwii::wii;
    for (const bool waited_long : {false, true}) {
        reply = Reply::Dns;
        answering = {kCloudflare};
        fresh_network();
        std::string error;
        expect(ResolveServer("list.example", 443, stopped_server, error, true), "The name was not found");
        // The Wi-Fi goes: no DNS server answers, and a connect just waits.
        answering.clear();
        mock_connect_result = -EINPROGRESS;
        stop_connect_at = netsock_test_time + (waited_long ? 7000 : 1000);
        mock_during_connect = [] {
            if (netsock_test_time >= stop_connect_at) NetCancelBackground();
        };
        cleanup_calls.clear();
        expect(NetRunInBackground(connect_job, true, false), "Could not start mock network job");
        NetWaitForBackground();
        mock_during_connect = nullptr;
        mock_connect_result = 0;
        expect(cleanup_calls.empty() && !NetDown(), "A stopped connect closed the network itself");
        NetServer found;
        expect(ResolveServer("list.example", 443, found, error, true) == !waited_long,
               waited_long ? "An address that stayed silent for seconds was kept" : "A connect stopped early lost the address");
        expect(NetDown() == waited_long, "The next try did not find the lost connection out");
        netsock_test_time += 5000;
        expect(NetStart(error, true), "The network did not start again");
    }
    NetStop();
    reply = Reply::Quiet;
}

// However many public servers were left out already, a look-up that can be
// stopped asks each once, and the one that last answered once more, and
// knows within the room list's eight seconds.
void test_lost_connection_found_in_time() {
    using namespace riftwii::wii;
    const std::vector<std::uint32_t> order = {kCloudflare, kCloudflareBackup, kGoogle, kGoogleBackup};
    mock_gateway = 0xC0A80101u;
    for (std::size_t skipped = 0; skipped < order.size(); ++skipped) {
        reply = Reply::Dns;
        answering = {order[skipped]};  // the ones before it get left out
        fresh_network();
        NetServer found;
        std::string error;
        expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
        answering.clear();
        asked.clear();
        cleanup_calls.clear();
        const u64 started = netsock_test_time;
        expect(!ResolveServer("list.example", 443, found, error, true), "A name was found with no server answering");
        expect(cleanup_calls == "handle;service;" && NetDown(), "The lost connection was not found out");
        expect(netsock_test_time - started <= 7700, "Finding the lost connection out took too long");
        expect(asked.size() == order.size() + 2, "A server was asked too often, or not at all");
        netsock_test_time += 5000;
        expect(NetStart(error, true), "The network did not start again");
    }
    mock_gateway = 0;
    NetStop();
    reply = Reply::Quiet;
}

// The public servers go silent on a network that works: the router still
// finding the name, or a server whose five minutes ran out during the
// check, keeps it open.
void test_working_network_stays_open() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kCloudflare};
    fresh_network();
    NetServer found;
    std::string error;
    expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
    mock_gateway = 0xC0A80101u;
    answering = {mock_gateway};
    cleanup_calls.clear();
    expect(ResolveServer("list.example", 443, found, error, true), "The router's answer was not taken");
    expect(cleanup_calls.empty() && !NetDown(), "A network whose router finds names was closed");

    // The same for a server typed into the Wii's settings, and for the
    // router after that server answered without an address.
    for (const bool typed_in_fails : {false, true}) {
        answering = {kCloudflare};
        fresh_network();
        expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
        nand_config = typed_dns_config();
        answering = {kSavedDnsServer};
        if (typed_in_fails) {
            answering.push_back(mock_gateway);
            failing = {kSavedDnsServer};
        }
        cleanup_calls.clear();
        const u64 started = netsock_test_time;
        expect(ResolveServer("list.example", 443, found, error, true), "The answer of a typed-in server or the router was not taken");
        expect(cleanup_calls.empty() && !NetDown(), "A network whose typed-in server finds names was closed");
        expect(netsock_test_time - started <= 7000, "The typed-in server was asked too late");
        nand_config.clear();
        failing.clear();
    }

    // One that answers without an address finds nothing, but shows that the
    // connection works.
    answering = {kCloudflare};
    fresh_network();
    expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
    answering = failing = {mock_gateway};
    cleanup_calls.clear();
    expect(!ResolveServer("list.example", 443, found, error, true), "A failed answer gave an address");
    expect(cleanup_calls.empty() && !NetDown(), "A network whose router answers was closed");
    failing.clear();

    // An address on a private network does not keep a later, usable one out,
    // and is still taken when it is the only one.
    for (const bool router_too : {true, false}) {
        answering = {kCloudflare};
        fresh_network();
        expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
        nand_config = typed_dns_config();
        answering = private_answer = {kSavedDnsServer};
        if (router_too) answering.push_back(mock_gateway);
        expect(ResolveServer("list.example", 443, found, error, true) &&
                   found.ip == (router_too ? kAnsweredAddress : 0xC0A80101u),
               "The wrong one of two addresses was taken");
        nand_config.clear();
        private_answer.clear();
    }

    // Where the public servers never answered nothing is checked, so the
    // router gets its full wait straight away.
    answering.clear();
    fresh_network();
    expect(!ResolveServer("list.example", 443, found, error, true), "A name was found with no server answering");
    expect(std::count(asked.begin(), asked.end(), mock_gateway) == 2, "The router was not asked its usual two times");
    mock_gateway = 0;

    // A look-up with no short wait asks every public server once more, not
    // only the one that answered last, unless all were just asked.
    answering = {kGoogle};
    fresh_network();
    // Leaves Cloudflare's two out from here on.
    expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
    answering = {kGoogleBackup};
    lost_questions = 2;  // to Google's two
    cleanup_calls.clear();
    ResolveServer("after.example", 80, found, error);
    expect(cleanup_calls.empty() && !NetDown(), "A public server that answers was not asked once more");
    // It is the one that answered last now, and has the second chance.
    lost_questions = 1;
    asked.clear();
    ResolveServer("list.example", 443, found, error, true);
    expect(std::count(asked.begin(), asked.end(), kGoogleBackup) == 2 && cleanup_calls.empty() && !NetDown(),
           "The server that answered the check had no second chance");

    answering = {kGoogle};
    fresh_network();
    expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
    // Cloudflare's marks (1.5 s and 3 s after the start) run out while
    // Google's servers are asked.
    netsock_test_time += 298000;
    answering = {kCloudflare};
    cleanup_calls.clear();
    mock_connect_result = -EHOSTUNREACH;
    SocketTransport transport;
    expect(!transport.connect(found, 1000, error), "An unreachable server connected");
    mock_connect_result = 0;
    expect(cleanup_calls.empty() && !NetDown(), "A server whose mark ran out was not asked");
    NetStop();
    reply = Reply::Quiet;
}

// Where only one public server can be reached, a question lost on the way
// to it does not close a network that works.
void test_lost_question_keeps_network() {
    using namespace riftwii::wii;
    for (const std::uint32_t only : {kCloudflare, kGoogle}) {
        for (const bool can_stop : {false, true}) {
            reply = Reply::Dns;
            answering = {only};
            fresh_network();
            NetServer found;
            std::string error;
            expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
            cleanup_calls.clear();
            // Twice: a server that answered in the end is not left out of
            // the next look-up, which has a second chance again.
            for (int i = 0; i < 2; ++i) {
                lost_questions = 1;
                ResolveServer("list.example", 443, found, error, can_stop);
                expect(lost_questions == 0, "No question was lost");
                expect(cleanup_calls.empty() && !NetDown(), "One lost question closed a working network");
            }
            asked.clear();
            expect(ResolveServer("list.example", 443, found, error, can_stop) && asked.size() == 1 && asked[0] == only,
                   "The server that answered in the end was left out");
        }
    }
    NetStop();
    reply = Reply::Quiet;
}

// With no Wi-Fi the menu tries every so often for as long as it is open:
// the log (which goes into problem reports) says so once, and says when
// it is back.
void test_failures_logged_once() {
    using namespace riftwii::wii;
    std::string error;
    NetStop();
    init_result = 0;
    expect(NetStart(error, true), "The network did not start");
    NetStop();
    start_failure_logs = recovery_logs = 0;
    init_result = -EIO;
    for (int i = 0; i < 3; ++i) {
        expect(!NetStart(error, true), "A start with no network worked");
        netsock_test_time += 60000;
    }
    expect(start_failure_logs == 1, "Each failed start in a row was logged");
    init_result = 0;
    expect(NetStart(error) && recovery_logs == 1, "Coming back was not logged");
    NetStop();
    init_result = -EIO;
    expect(!NetStart(error, true) && start_failure_logs == 2, "A new failure after a recovery was not logged");
    init_result = 0;
    netsock_test_time += 60000;
    expect(NetStart(error), "The network did not start once it was back");
    NetStop();
}

// No Wi-Fi: each failed start is tried again after a pause that grows, and
// downloads in between are told at once.
void test_start_retries_with_pause() {
    using namespace riftwii::wii;
    NetStop();
    std::string error;
    init_result = -EIO;
    expect(!NetStart(error), "A start with no network worked");
    expect(NetFailed(), "A failed start was not reported");
    expect(NetDown(), "A failed start was not down");
    init_calls = 0;
    expect(!NetStart(error) && init_calls == 0, "A start during the pause tried the network");
    netsock_test_time += 5000;
    expect(!NetFailed(), "The first pause lasted more than 5 s");
    expect(!NetStart(error) && init_calls == 1, "A start after the pause did not try again");
    netsock_test_time += 5000;
    expect(NetFailed(), "The second pause was not longer than the first");
    netsock_test_time += 5000;
    expect(!NetFailed(), "The second pause lasted more than 10 s");
    expect(NetDown(), "A network that never came back was not down after its pause");
    // Home starts the next try itself once a pause is over.
    expect(NetRetryDue(), "A network down after its pause was not due another try");
    // Tries the player asks for keep the menu's own pause as it was.
    for (int i = 0; i < 3; ++i) expect(!NetStart(error, true), "A start with no network worked");
    expect(NetFailed(), "A failed try the player asked for was not reported");
    netsock_test_time += 20000;
    expect(!NetFailed(), "Tries the player asked for made the menu's own pause longer");
    // The pauses double to a minute, and stay there.
    for (const unsigned pause : {20000u, 40000u, 60000u, 60000u}) {
        expect(!NetStart(error), "A start with no network worked");
        expect(!NetRetryDue(), "A try was due during a pause");
        netsock_test_time += pause - 1;
        expect(NetFailed(), "A pause ended early");
        netsock_test_time += 1;
        expect(!NetFailed(), "A pause lasted longer than it should");
    }

    // The Wi-Fi back: the start works and counts as a recovery.
    const unsigned before = NetRecoveries();
    init_result = 0;
    expect(NetStart(error), "The network did not start once it was back");
    expect(NetRecoveries() == before + 1, "A start after failures was not counted as a recovery");
    expect(!NetRetryDue(), "A running network was due another try");
    expect(!NetDown(), "A running network was down");
    // Back to the shortest pause after a start that worked.
    NetStop();
    init_result = -EIO;
    expect(!NetStart(error), "A start with no network worked");
    netsock_test_time += 5000;
    expect(!NetFailed(), "The pause did not go back to 5 s after the network was up");
    init_result = 0;
    expect(NetStart(error) && NetRecoveries() == before + 2, "The second recovery was not counted");
    expect(NetStart(error) && NetRecoveries() == before + 2, "A start of a running network counted as a recovery");
    NetStop();
    expect(NetStart(error) && NetRecoveries() == before + 2, "A start after a plain stop counted as a recovery");
    NetStop();
}

// The Wi-Fi lost while up: the public servers answered before and none does
// now, so IOS's sockets are closed and the network reconnects after a pause.
void test_lost_connection_reconnects() {
    using namespace riftwii::wii;
    reply = Reply::Dns;
    answering = {kCloudflare};
    fresh_network();
    NetServer found;
    std::string error;
    expect(ResolveServer("before.example", 80, found, error), "The first name was not found");
    const unsigned before = NetRecoveries();

    answering.clear();
    cleanup_calls.clear();
    expect(!ResolveServer("after.example", 80, found, error), "A name was found with no server answering");
    expect(cleanup_calls == "handle;service;", "A lost connection did not close IOS's sockets");
    expect(NetFailed(), "A lost connection did not hold downloads back");
    init_calls = 0;
    expect(!NetStart(error) && init_calls == 0, "The network restarted before the pause");
    netsock_test_time += 5000;
    expect(!NetFailed(), "The pause after a lost connection lasted more than 5 s");
    answering = {kCloudflare};
    expect(NetStart(error) && init_calls == 1, "The network did not start again after the pause");
    expect(NetRecoveries() == before + 1, "Reconnecting was not counted as a recovery");
    // The names learnt on the lost connection are gone: asked afresh.
    asked.clear();
    expect(ResolveServer("before.example", 80, found, error) && asked.size() == 1,
           "A name from the lost connection was not asked again");

    // A look-up made beside open sockets (a netplay room's, for the meeting
    // server) never closes them: the home network can still be up.
    answering.clear();
    cleanup_calls.clear();
    expect(!ResolveServer("room.example", 0, found, error, true, true), "A name was found with no server answering");
    expect(cleanup_calls.empty() && !NetFailed(), "A room's failed look-up closed the network under the room");

    // One that only has to stop when told (the public room list's) finds a
    // lost connection out, with one quick question to the router.
    asked.clear();
    mock_gateway = 0xC0A80101u;
    expect(!ResolveServer("list.example", 443, found, error, true), "A name was found with no server answering");
    expect(cleanup_calls == "handle;service;" && NetFailed(), "A stoppable look-up missed the lost connection");
    expect(std::count(asked.begin(), asked.end(), mock_gateway) == 1, "The router was not asked just once");
    mock_gateway = 0;

    // A network that never let the public servers answer is not judged by
    // them: a failed lookup there leaves the network up.
    answering.clear();
    fresh_network();
    cleanup_calls.clear();
    expect(!ResolveServer("x.example", 80, found, error), "A name was found with no server answering");
    expect(cleanup_calls.empty() && !NetFailed(), "A network blocking public DNS was taken for a lost one");
    NetStop();
    reply = Reply::Quiet;
}

int main() {
    // A real clock never reads 0, which the code takes for "never".
    netsock_test_time = 1000;
    test_saved_dns_fallback();
    test_stoppable_look_up();
    test_public_dns_first();
    test_public_dns_fallback();
    test_public_dns_failures_move_on();
    test_unaskable_name_blames_no_server();
    test_router_finds_home_names();
    test_connect_failures();
    test_player_start_stops_menu_retry();
    test_home_names_stay_home();
    test_unreachable_address_forgotten();
    test_stopped_connect_forgets_address();
    test_lost_connection_found_in_time();
    test_lost_question_keeps_network();
    test_working_network_stays_open();
    test_failures_logged_once();
    test_start_retries_with_pause();
    test_lost_connection_reconnects();
    test_cancelled_retry();
    test_launch_cleanup();
    test_receive_timeout();
    test_receive_time_limit();
    test_send_deadline();
    for (Reply scenario : {Reply::Quiet, Reply::Valid, Reply::InvalidPort, Reply::Short, Reply::ManyPorts}) {
        reply = scenario;
        netsock_test_time = 0;
        received = sent = closed = 0;
        const auto servers = riftwii::wii::DiscoverServers(1137, 1500);
        // poll_for may overrun each round by one 100 ms polling slice.
        expect(netsock_test_time <= 2000, "Discovery exceeded its timeout under a stream of replies");
        expect(closed == 1, "Discovery did not close its socket");
        if (scenario == Reply::Valid) {
            expect(servers.size() == 1, "Duplicate replies were not reduced to one server");
            if (!servers.empty()) expect(servers[0].port == 1137, "Discovery lost the advertised port");
            expect(sent == 1, "Discovery retried after finding a server");
        } else if (scenario == Reply::ManyPorts) {
            expect(servers.size() == riftwii::wii::kMaxDiscoveredServers, "Discovery took more servers than it lists");
            expect(received == riftwii::wii::kMaxDiscoveredServers, "Discovery went on once its list was full");
        } else {
            expect(servers.empty(), "An invalid reply became a server");
            expect(sent == 3, "Discovery did not retry unanswered pings");
        }
    }
    return failures ? 1 : 0;
}

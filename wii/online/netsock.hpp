// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "riftwii/riifs.hpp"

// The menu's network: IOS sockets through libogc. RiiFS copies finish
// before the launch; the next program starts with this connection closed.
namespace riftwii::wii {

// /dev/net/ip/top's non-blocking flag for fcntl: 4 (Dolphin's socket code
// checks the same bit). Not newlib's O_NONBLOCK (0x4000), which
// <fcntl.h> defines first, nor libogc's (04000): with either, IOS kept the
// socket blocking and a server that never answered held connect for the
// stack's own three minutes (a 2.4.3 tester's GameTDB download).
constexpr std::uint32_t kIosNonBlock = 4;

// A real Wii's network stack takes 8-byte addresses (length, family, port,
// IPv4) and refuses a send labelled with sockaddr_in's 16 bytes (error -22):
// every DNS question to a public server failed at once on real consoles.
// libogc passes the size straight through (only net_bind and net_connect
// fix it), and Dolphin doesn't check.
constexpr unsigned kIosAddressSize = 8;

// Brings the network up with the console's saved connection. Takes a few
// seconds; fails when no connection is set up or it cannot be reached.
// An explicit diagnostic may bypass the automatic-download retry cooldown.
bool NetStart(std::string& error, bool retry = false);
void NetStop();
// After all launch-time network work, while the log and card are open.
// Cancels cancellable jobs, waits for the rest and closes IOS's sockets.
void NetStopForLaunch();
// The network failed to start, or its connection was lost, a moment ago:
// true only during the pause before it is tried again (5 s at first,
// growing to a minute while it keeps failing), so downloads that check it
// start again by themselves once the Wi-Fi is back.
bool NetFailed();
// How many times the network came back after failing or being lost: the
// menu compares it with the count it last saw to ask again for what could
// not be downloaded meanwhile.
unsigned NetRecoveries();
// This Wii's IPv4 address (host order, as NetServer::ip) while the network is
// up; 0 when it is not. Shown on the Netplay screen only, never logged whole.
std::uint32_t NetLocalIp();
// The network is down after failing or being lost, and the pause before
// the next try is over: the menu starts one itself (NetStart on its
// background thread), so the Wii keeps looking for its Wi-Fi even when no
// download is asking.
bool NetRetryDue();
// The network failed or was lost and has not come back yet, pause or not:
// for what would make the player wait on it (a download the menu blocks
// for), unlike NetFailed, which lets background downloads try again.
bool NetDown();
// Starts the menu's own try at the network on the network's thread (false
// if another job runs). A NetStart from the menu meanwhile stops it and
// tries itself, so the player never waits for it.
bool NetRetryInBackground();
// Stops the menu's own retry, if it runs, and waits for it (a tenth of a
// second): for a job the player starts (the network test), which would
// otherwise find the network's thread busy.
void NetStopMenuRetry();

// One network job on a thread of its own, so the menu keeps answering
// while the network comes up (seconds). Until it ends, NetStart and
// NetStop from other threads wait for it, and so must anything that
// leaves RiftWii or reloads IOS (NetWaitForBackground). Runs `job` here
// and now when no thread can be made, unless `run_here` is false (then
// false, as when a job is still running).
// A `cancellable` job (the theme download) can be told to stop.
bool NetRunInBackground(void (*job)(), bool cancellable = false, bool run_here = true);
bool NetBackgroundBusy();
void NetWaitForBackground();
// Stops a cancellable job's network calls: each fails within a tenth of a
// second, and the job ends on its own. Nothing for any other job.
void NetCancelBackground();
// True on the background job's own thread once it was told to stop: for a
// cancellable job's work between network calls (reading a file).
bool NetCancelRequested();

struct NetServer {
    std::uint32_t ip = 0;  // host order
    std::uint16_t port = 0;
    std::string label() const;  // "192.168.1.20:1137"
    std::string folder() const; // "192.168.1.20_1137", the cache folder's name
};
bool ParseServerFolder(const std::string& name, NetServer& out);

// An address as written in <network address>: dotted IPv4 or a host name.
// Names are asked of Cloudflare's DNS (1.1.1.1, then 1.0.0.1), then
// Google's (8.8.8.8, 8.8.4.4), then the Wii's own settings. Home network
// names (one word, or under .lan, .local, .home, .internal, .localdomain
// or .home.arpa) go only to the Wii's own settings. Public addresses are
// kept for ten minutes, until a connection to one fails.
// `can_stop`: for a cancellable job that must end soon after it is told to.
// IOS's own look-up can't be stopped, so the router is asked directly.
// `keep_network`: for a caller with sockets open. A look-up no server
// answers then never closes the network as lost (see check_connection).
bool ResolveServer(const std::string& address, std::uint16_t port, NetServer& out, std::string& error,
                   bool can_stop = false, bool keep_network = false);
// RiiFS servers on the local network that answer a broadcast ping on
// `port` within `timeout_ms`, the first kMaxDiscoveredServers of them.
constexpr std::size_t kMaxDiscoveredServers = 8;
std::vector<NetServer> DiscoverServers(std::uint16_t port, int timeout_ms);

// A TCP connection to a server; every receive waits at most `timeout_ms`.
class SocketTransport final : public riifs::Transport {
public:
    ~SocketTransport() override;
    bool connect(const NetServer& server, int timeout_ms, std::string& error);
    void close();
    // Gives the socket up without closing it and returns it (-1 if none),
    // for a connection something else goes on using: the in-game runtime
    // reading a game from a network share.
    std::int32_t release() {
        const std::int32_t socket = socket_;
        socket_ = -1;
        return socket;
    }
    bool send(const void* data, std::size_t length) override;
    bool receive(void* data, std::size_t length) override;
    // Whatever has arrived, up to `max`: `got` is 0 when the server closed.
    // False when nothing came within the timeout or the socket failed.
    bool receive_some(void* data, std::size_t max, std::size_t& got);
    // Waits up to `wait_ms` for receive_some to have something to say: data,
    // the server's close or a failure. For a caller that looks at other
    // things (a Cancel button, its own time limit) between two waits.
    bool wait_for_answer(int wait_ms);
    // Sends what the socket takes now, up to `max`, after one wait of the
    // timeout for room: `sent` is how much. False when no room came or the
    // socket failed.
    bool send_some(const void* data, std::size_t max, std::size_t& sent);
    // The wait of each receive from now on (10 s until set).
    void set_receive_timeout(int timeout_ms) { timeout_ms_ = timeout_ms; }
    // From now on receive() has this long in all, however many calls it
    // takes, and fails after that: the timeout alone starts again with
    // every piece that arrives.
    void set_time_limit(int limit_ms);
    bool time_is_up() const;
    // send() fails once the time base reaches `deadline` (gettime() ticks; 0
    // for none), however steadily the bytes go out.
    void set_send_deadline(std::uint64_t deadline) { send_deadline_ = deadline; }

private:
    // The wait for the next piece: the timeout, or what the limit leaves.
    int next_wait_ms() const;
    int limit_ms_ = 0;  // 0: none
    std::uint64_t limit_from_ = 0;  // gettime() when it was set
    std::int32_t socket_ = -1;
    int timeout_ms_ = 10000;
    std::uint64_t send_deadline_ = 0;
};

}  // namespace riftwii::wii

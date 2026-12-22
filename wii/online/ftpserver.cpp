// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ftpserver.hpp"

#include <fcntl.h>
#include <network.h>
#include <ogc/lwp.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <poll.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <utility>

#include "ftpfiles.hpp"
#include "log.hpp"
#include "nanduse.hpp"
#include "netsock.hpp"
#include "online.hpp"

namespace riftwii::wii {
namespace {

using ftp::Op;
using ftp::kSlots;
using Size = unsigned long long;

constexpr unsigned kHistory = 64;
constexpr unsigned kDataTimeout = 15000;
constexpr unsigned kFinishTimeout = 1200;
constexpr socklen_t kIosAddress = 8;

struct Shared {
    FtpStatus status;
    FtpEvent history[kHistory];
    unsigned head = 0;
    unsigned count = 0;
    bool changed = false;
    u32 changed_at = 0;
};
Shared shared;

// A snapshot or a single short line only. No I/O or allocation with
// interrupts off. The GUI never waits on a socket or the SD card.
struct Critical {
    u32 level;
    Critical() { _CPU_ISR_Disable(level); }
    ~Critical() { _CPU_ISR_Restore(level); }
};

ftp::Options config;
lwp_t worker = LWP_THREAD_NULL;
// Let libogc own the stack so joining the server returns it to the heap.
constexpr unsigned kWorkerStack = 32768 + sizeof(FtpBuffer);
std::atomic<bool> stopping{false};
std::atomic<bool> draining{false};
std::atomic<bool> usb_mounted{false};
std::atomic<bool> using_usb{false};
u32 host = 0;
u32 mask = 0;

u32 now() {
    return static_cast<u32>(ticks_to_millisecs(gettime()));
}

void state(FtpState value, FtpFailure failure = FtpFailure::None) {
    const Critical lock;
    shared.status.state = value;
    shared.status.failure = failure;
    ++shared.status.revision;
}

void changed() {
    const Critical lock;
    shared.changed = true;
    shared.changed_at = now();
}

bool append_log(const FtpEvent& event) {
    constexpr const char* path = "sd:/riftwii/logs/ftp.log";
    constexpr const char* backup = "sd:/riftwii/logs/ftp.old";
    mkdir("sd:/riftwii/logs", 0777);
    struct stat info = {};
    if (stat(path, &info) == 0 && info.st_size >= 128 * 1024) {
        unlink(backup);
        if (rename(path, backup) != 0) return false;
    }
    auto* file = std::fopen(path, "ab");
    if (!file) return false;
    const bool ok = std::fprintf(file, "%s%s%s%s\n", event.prefix, event.label,
                                 event.detail[0] ? " " : "", event.detail) > 0;
    return std::fclose(file) == 0 && ok;
}

// Only fixed events and validated paths. Never record FTP command lines.
void activity(const char* label, u32 peer = 0, const std::string& detail = {}) {
    const auto stamp = std::time(nullptr);
    std::tm time = {};
    localtime_r(&stamp, &time);
    FtpEvent event;
    std::strftime(event.prefix, sizeof(event.prefix), "%H:%M:%S  ", &time);
    if (peer) {
        std::snprintf(event.prefix + 10, sizeof(event.prefix) - 10, "%u.%u.%u.%u  ",
                      peer >> 24, (peer >> 16) & 255, (peer >> 8) & 255, peer & 255);
    }
    event.label = label;
    auto length = std::min(detail.size(), sizeof(event.detail) - 1);
    while (length && length < detail.size() && (detail[length] & 0xc0) == 0x80) --length;
    std::memcpy(event.detail, detail.data(), length);
    {
        const Critical lock;
        shared.history[shared.head] = event;
        shared.head = (shared.head + 1) % kHistory;
        if (shared.count < kHistory) ++shared.count;
        ++shared.status.revision;
    }
    if (config.log && !FtpSnapshot().log_failed && !append_log(event)) {
        const Critical lock;
        shared.status.log_failed = true;
    }
}

void close_socket(int& fd) {
    if (fd >= 0) net_close(fd);
    fd = -1;
}

bool nonblocking(int fd) {
    const int flags = net_fcntl(fd, F_GETFL, 0);
    return flags >= 0 && net_fcntl(fd, F_SETFL, flags | 4) >= 0;
}

bool listen_on(int fd, u16 port, u32 ip, int backlog) {
    const int reuse = 1;
    net_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in address = {};
    address.sin_len = kIosAddress;
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(ip);
    return nonblocking(fd) && net_bind(fd, reinterpret_cast<sockaddr*>(&address), kIosAddress) >= 0 &&
           net_listen(fd, backlog) >= 0;
}

int listener(u16 port, int backlog, int avoid = -1) {
    int fd = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (fd < 0) return -1;
    // A fresh port alone did not help on the Wii after a timeout. If
    // IOS handed us the same socket number, try a different one first.
    if (fd == avoid) {
        const int other = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (other >= 0) {
            close_socket(fd);
            fd = other;
        }
    }
    if (!listen_on(fd, port, host, backlog)) close_socket(fd);
    return fd;
}

// Used only by the server thread. No socket is held open by this hint.
int last_failed_listener = -1;

// Bind a known port before advertising it. This avoids relying on IOS
// allocating a port for bind(0) or reporting that port via getsockname.
int passive_listener(u16& port) {
    static u32 next = 0;
    for (unsigned attempt = 0; attempt < 16 && !stopping; ++attempt) {
        port = static_cast<u16>(49152 + (next++ % 16384));
        if (port == config.port) continue;
        // A passive socket serves exactly one transfer. Leave room for
        // the next control connection when the Wii is short of sockets.
        const int fd = listener(port, 1, last_failed_listener);
        if (fd >= 0) return fd;
    }
    return -1;
}

// A PORT or EPRT request only supplies the port. Always use the address
// from accept, even after the command's address has been checked.
int connect_data(u32 peer, u16 port) {
    int fd = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (fd < 0) return -1;
    sockaddr_in address = {};
    address.sin_len = kIosAddress;
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(peer);
    const u32 start = now();
    if (nonblocking(fd)) {
        while (!stopping && !draining && now() - start < kDataTimeout) {
            const int result = net_connect(fd, reinterpret_cast<sockaddr*>(&address), kIosAddress);
            if (result == 0 || result == -EISCONN) return fd;
            if (result != -EINPROGRESS && result != -EALREADY) break;
            usleep(50000);
        }
    }
    close_socket(fd);
    return -1;
}

int accept_peer(int server, u32& peer) {
    alignas(32) sockaddr_in address = {};
    socklen_t length = kIosAddress;
    int fd = net_accept(server, reinterpret_cast<sockaddr*>(&address), &length);
    if (fd < 0) return fd;
    peer = ntohl(address.sin_addr.s_addr);
    if (!ftp::local_peer(host, mask, peer) || !nonblocking(fd)) {
        close_socket(fd);
        return -ECONNABORTED;
    }
    return fd;
}

bool ready(int fd, u32 events, u32 start, u32 limit) {
    while (!stopping && now() - start < limit) {
        pollsd poll = {fd, events, 0};
        const int result = net_poll(&poll, 1, 50);
        if (result < 0) return false;
        if (result > 0) return (poll.revents & (events | POLLHUP)) != 0;
        usleep(1000);
    }
    return false;
}

int write_socket(int fd, const void* data, unsigned size, u32 timeout) {
    const auto* bytes = static_cast<const u8*>(data);
    u32 start = now();
    while (size && !stopping) {
        const int sent = NetSendOnce(fd, bytes, size);
        if (sent == -EAGAIN && ready(fd, POLLOUT, start, timeout)) continue;
        if (sent <= 0) return sent < 0 ? sent : -EPIPE;
        bytes += sent;
        size -= sent;
        start = now();
    }
    return size == 0 ? 0 : -ECANCELED;
}

struct Data : FtpStream {
    int fd = -1;
    Size sent = 0;
    const char* stage = nullptr;
    int error = 0;
    bool pending = false;
    ~Data() { close_socket(fd); }

    bool failed(const char* operation, int result) {
        stage = operation;
        error = result;
        return false;
    }

    bool send(const void* data, unsigned size) override {
        const int result = write_socket(fd, data, size, kDataTimeout);
        if (result < 0) return failed("send", result);
        sent += size;
        return true;
    }

    // A successful send only means IOS queued the bytes. Signal end of
    // file after them and let the client close its half before releasing
    // the socket. Some clients wait for 226 first, so bound that wait.
    bool finish_send() {
        const int result = net_shutdown(fd, SHUT_WR);
        if (result < 0) return failed("shutdown", result);
        const u32 start = now();
        while (!stopping && now() - start < kFinishTimeout) {
            pollsd poll = {fd, POLLIN, 0};
            const int polled = net_poll(&poll, 1, 50);
            if (polled < 0) return failed("poll", polled);
            if (poll.revents & (POLLERR | POLLNVAL)) return failed("poll", poll.revents);
            if (polled > 0) {
                // Read even on hangup to distinguish a clean EOF from a
                // reset. A listing or download has no incoming payload.
                u8 byte;
                const int got = net_recv(fd, &byte, 1, 0);
                if (got == 0) break;
                if (got != -EAGAIN) return failed("recv", got);
            }
            usleep(1000);
        }
        if (stopping) return failed("stop", -ECANCELED);
        pending = now() - start >= kFinishTimeout;
        const int closed = net_close(fd);
        fd = -1;
        if (closed < 0) return failed("close", closed);
        return true;
    }

    int receive(void* data, unsigned size) override {
        const u32 start = now();
        while (ready(fd, POLLIN, start, kDataTimeout)) {
            const int got = net_recv(fd, data, size, 0);
            if (got != -EAGAIN) return got;
        }
        return -1;
    }

    void progress(Size bytes, Size total) override {
        const Critical lock;
        shared.status.kib = bytes / 1024;
        shared.status.total_kib = total / 1024;
        shared.status.files.bytes = bytes;
        shared.status.files.size = total;
    }
};

struct Client {
    int control = -1;
    int passive = -1;
    int connected = -1;
    u16 passive_port = 0;
    u16 active_port = 0;
    u32 peer = 0;
    std::string line;
    ftp::Request pending{Op::Reply, {}};
    int accept_error = 0;
    bool retried = false;
    bool extended_passive = false;
    u32 requested_at = 0;

    bool reply(const std::string& message) const {
        const std::string text = message + "\r\n";
        return write_socket(control, text.data(), text.size(), 2000) == 0;
    }

    void reset_data() {
        close_socket(passive);
        close_socket(connected);
        passive_port = 0;
        active_port = 0;
        accept_error = 0;
        retried = false;
        pending = {Op::Reply, {}};
    }

    void disconnect() {
        if (control < 0) return;
        reset_data();
        close_socket(control);
        line.clear();
        activity("Client disconnected", peer);
        const Critical lock;
        --shared.status.clients;
    }

    void expire() {
        activity("Idle session closed", peer);
        reply("421 Idle connection closed");
        net_shutdown(control, SHUT_WR);
        disconnect();
    }

    bool listen_data(ftp::Session& session, bool extended) {
        reset_data();
        passive = passive_listener(passive_port);
        const u16 port = passive_port;
        if (passive < 0) {
            passive_port = 0;
            activity("Cannot open data port", peer);
            return reply("425 Cannot open data port");
        }
        session.passive_since = now();
        extended_passive = extended;
        activity(extended ? "EPSV" : "PASV", peer, std::to_string(port) + " #" + std::to_string(passive));
        if (extended) return reply("229 Entering Extended Passive Mode (|||" + std::to_string(port) + "|)");
        char response[96];
        std::snprintf(response, sizeof(response), "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u)",
                      host >> 24, (host >> 16) & 255, (host >> 8) & 255, host & 255, port >> 8, port & 255);
        return reply(response);
    }

    bool start_transfer(const ftp::Request& request, ftp::Session& session, const ftp::Options& options) {
        if (!passive_port && !active_port) {
            activity("No data connection", peer, request.text);
            return reply("425 Use PASV, EPSV, PORT or EPRT first");
        }
        if (!reply("150 Opening data connection")) return false;
        if (passive_port) {
            // FileZilla can have a browser and two transfer connections.
            // Waiting here would stop all three, even their disconnects.
            pending = request;
            requested_at = now();
            session.waiting_for_data = true;
            return true;
        }
        Data data;
        data.fd = connect_data(peer, active_port);
        reset_data();
        if (data.fd < 0) {
            activity("No data connection", peer, request.text);
            return reply("425 No data connection");
        }
        return transfer(request, options, data);
    }

    bool transfer(const ftp::Request& request, const ftp::Options& options, Data& data) {
        using FileState = FtpFileProgress::State;
        const bool upload = request.op == Op::Upload;
        const bool file = upload || request.op == Op::Download;
        {
            const Critical lock;
            shared.status.kib = 0;
            shared.status.total_kib = 0;
            // Directory listings also use a data connection. They should
            // neither count as files nor erase the last file's result.
            if (file) {
                auto& files = shared.status.files;
                files.bytes = 0;
                files.size = 0;
                files.state = upload ? FileState::Uploading : FileState::Downloading;
            }
        }
        state(FtpState::Transferring);
        if (file) activity(upload ? "Uploading" : "Downloading", peer, request.text);
        bool ok = FtpTransfer(options, request, data);
        if (ok && !upload) ok = data.finish_send();
        close_socket(data.fd);
        if (ok && upload) changed();
        if (file) {
            const Critical lock;
            auto& files = shared.status.files;
            files.state = ok ? FileState::Complete : FileState::Failed;
            if (ok) {
                ++files.completed_files;
                files.completed_bytes += files.bytes;
            }
        }
        std::string detail = request.text;
        if (!file) {
            const char* command = request.op == Op::MachineList ? "MLSD" : request.op == Op::Names ? "NLST" : "LIST";
            detail += " " + std::string(command);
            if (!data.roots.empty()) detail += data.roots;
            else detail += " [" + std::to_string(data.entries) + "]";
            detail += " " + std::to_string(data.sent) + " B";
        }
        if (data.stage) detail = std::string(data.stage) + " " + std::to_string(data.error) + " " + detail;
        if (data.pending) detail += " FIN?";
        if (file || !ok) activity(ok ? "Transfer complete" : "Transfer failed", peer, detail);
        else activity("Folder listed", peer, detail);
        state(FtpState::Listening);
        if (data.stage) return reply("426 Data connection interrupted");
        return reply(ok ? "226 Transfer complete" : "550 Transfer failed or access denied");
    }

    bool execute(ftp::Session& session, const ftp::Options& options) {
        if (session.waiting_for_data) {
            const bool quit = strcasecmp(line.c_str(), "QUIT") == 0;
            const bool abort = strcasecmp(line.c_str(), "ABOR") == 0;
            line.clear();
            if (!abort && !quit) return reply("450 Waiting for data connection");
            reset_data();
            session.waiting_for_data = false;
            if (quit) {
                reply("221 Goodbye");
                return false;
            }
            return reply("426 Transfer aborted") && reply("226 Abort complete");
        }
        const bool authenticated = session.logged_in;
        const auto request = session.command(options, line, peer);
        line.clear();
        if (!authenticated && session.logged_in) activity(options.protect ? "User signed in" : "Anonymous login", peer);
        if (authenticated && !session.logged_in) reset_data();
        const auto& path = request.text;
        Size bytes = 0;
        switch (request.op) {
            case Op::Quit:
                if (path == "530 Login failed") activity("Login failed", peer);
                reply(path);
                return false;
            case Op::Reply:
                if (path == "530 Login failed") activity("Login failed", peer);
                if (path == "550 Path unavailable") activity("Path unavailable", peer);
                if (path.rfind("501 ", 0) == 0) {
                    reset_data();
                    activity("No data connection", peer, "PORT/EPRT");
                }
                return reply(path);
            case Op::Passive:
            case Op::ExtendedPassive:
                return listen_data(session, request.op == Op::ExtendedPassive);
            case Op::Active:
                reset_data();
                active_port = request.port;
                session.passive_since = now();
                activity("PORT/EPRT", peer, std::to_string(active_port));
                return reply("200 Data port accepted");
            case Op::MachineInfo:
                return reply(FtpMachineInfo(path));
            case Op::Change:
                if (!FtpDirectory(path)) {
                    activity("Path unavailable", peer, path);
                    return reply("550 Folder unavailable");
                }
                session.cwd = path;
                return reply("250 Directory changed");
            case Op::Size:
                if (!FtpSize(path, bytes)) return reply("550 File unavailable");
                return reply("213 " + std::to_string(bytes));
            case Op::Make:
            case Op::Delete:
            case Op::RemoveDir:
                if (!FtpModify(request)) return reply("550 Cannot change path");
                changed();
                activity(request.op == Op::Make ? "Created folder" : "Deleted", peer, path);
                if (request.op == Op::Make) return reply("257 \"" + path + "\" created");
                return reply("250 Removed");
            default:
                return start_transfer(request, session, options);
        }
    }

    bool read_commands(ftp::Session& session) {
        char incoming[512];
        const int got = net_recv(control, incoming, sizeof(incoming), 0);
        if (got == -EAGAIN) return true;
        if (got <= 0) return false;
        for (int i = 0; i < got; ++i) {
            if (incoming[i] != '\n') {
                if (line.size() >= 513) return false;
                line += incoming[i];
                continue;
            }
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (draining || stopping) return false;
            ftp::Options options = config;
            using_usb = true;
            options.usb = options.usb && usb_mounted;
            if (!options.usb) using_usb = false;
            // Some clients keep an unused connection alive with NOOP.
            // It must still be available for eviction. Until a login
            // succeeds the deadline is measured from accept, even if the
            // client keeps sending commands.
            const bool keepalive = line.size() == 4 && strcasecmp(line.c_str(), "NOOP") == 0;
            const bool ok = execute(session, options);
            using_usb = false;
            if (!ok) return false;
            if (!keepalive && session.logged_in) session.last_command = now();
        }
        return true;
    }
};

struct Server {
    Client clients[kSlots];
    ftp::Session sessions[kSlots];

    // FileZilla may connect before it sends MLSD or STOR. Keep that
    // connection for this login only. A command is still required before
    // we touch any files, and an unused connection expires like PASV.
    void accept_data(Client& client) {
        u32 address = 0;
        int fd = accept_peer(client.passive, address);
        if (fd < 0) {
            if (fd != -EAGAIN && fd != -EWOULDBLOCK) client.accept_error = fd;
            return;
        }
        if (address != client.peer) {
            close_socket(fd);
            client.accept_error = -EACCES;
            return;
        }
        client.connected = fd;
        close_socket(client.passive);
    }

    // A 227/229 reply already gave the client a port. Keep that port
    // while retrying with a different socket so a retransmitted SYN can
    // reach it. Only retry once, without extending the original timeout.
    bool reopen_data(Client& client) {
        client.retried = true;
        const int original = client.passive;
        int replacement = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (replacement < 0) return true;  // Still have the original.
        // Check once more before switching so we do not drop a connection
        // which arrived while the replacement socket was being allocated.
        accept_data(client);
        if (client.connected >= 0) {
            close_socket(replacement);
            return true;
        }
        last_failed_listener = original;
        close_socket(client.passive);
        // Let the stack select the local interface on retry. accept_data
        // still requires the exact peer of the authenticated connection.
        if (!listen_on(replacement, client.passive_port, INADDR_ANY, 1)) {
            close_socket(replacement);
            return false;
        }
        client.passive = replacement;
        const auto detail = std::to_string(client.passive_port) + " #" + std::to_string(original) +
                            " -> #" + std::to_string(replacement);
        activity(client.extended_passive ? "EPSV" : "PASV", client.peer, detail);
        return true;
    }

    bool service_passive(Client& client, ftp::Session& session) {
        if (client.passive >= 0) accept_data(client);
        if (!session.waiting_for_data) return true;
        if (client.connected < 0) {
            const u32 elapsed = now() - client.requested_at;
            bool listening = true;
            if (!client.retried && elapsed >= 2000 && elapsed < kDataTimeout)
                listening = reopen_data(client);
            if (listening && client.connected < 0 && elapsed < kDataTimeout) return true;
            if (client.connected < 0) {
                if (client.passive >= 0) last_failed_listener = client.passive;
                std::string detail = client.extended_passive ? "EPSV " : "PASV ";
                detail += std::to_string(client.passive_port);
                if (!listening) detail += " bind";
                else if (client.accept_error) detail += " accept " + std::to_string(client.accept_error);
                else detail += " 15s";
                activity("No data connection", client.peer, detail + " " + client.pending.text);
                session.waiting_for_data = false;
                client.reset_data();
                return client.reply("425 No data connection");
            }
        }

        Data data;
        data.fd = std::exchange(client.connected, -1);
        const auto request = std::move(client.pending);
        client.reset_data();
        session.waiting_for_data = false;
        // The drive scan can unmount USB between the command and accept.
        // Hold the mount only while actually using it, and recheck access.
        using_usb = true;
        auto options = config;
        options.usb = options.usb && usb_mounted;
        if (!options.usb) using_usb = false;
        const bool allowed = options.usb || (request.text != "/usb" && request.text.rfind("/usb/", 0) != 0);
        const bool ok = allowed ? client.transfer(request, options, data) : client.reply("550 Drive unavailable");
        using_usb = false;
        session.last_command = now();
        return ok;
    }

    void connect(int server) {
        u32 peer = 0;
        int fd = accept_peer(server, peer);
        if (fd < 0) return;
        int slot = -1;
        for (unsigned i = 0; i < kSlots; ++i) {
            if (clients[i].control < 0) {
                slot = i;
                break;
            }
        }
        // A transfer runs synchronously on this worker. All slots here
        // are control connections, so none is in the middle of a write.
        if (slot < 0) slot = ftp::idle_slot(sessions, now(), -1);
        if (slot < 0) {
            constexpr char busy[] = "421 Busy, retry shortly\r\n";
            NetSendOnce(fd, busy, sizeof(busy) - 1);
            close_socket(fd);
            return;
        }
        auto& client = clients[slot];
        client.disconnect();
        sessions[slot] = {};
        sessions[slot].last_command = now();
        client.peer = peer;
        client.control = fd;
        {
            const Critical lock;
            ++shared.status.clients;
        }
        activity("Client connected", peer);
        if (!client.reply("220 RiftWii FTP ready")) client.disconnect();
    }

    bool run(int server) {
        bool waiting = false;
        u32 queued_at = 0;
        while (!stopping && !draining) {
            pollsd fds[kSlots + 1] = {{server, POLLIN, 0}};
            unsigned slots[kSlots] = {};
            unsigned count = 1;
            const u32 time = now();
            for (unsigned i = 0; i < kSlots; ++i) {
                auto& client = clients[i];
                if (client.control < 0) continue;
                if (!sessions[i].waiting_for_data && sessions[i].expired(time)) {
                    client.expire();
                    continue;
                }
                if (!sessions[i].waiting_for_data && (client.passive_port || client.active_port) &&
                    sessions[i].passive_expired(time)) {
                    client.reset_data();
                    activity("Data port expired", client.peer);
                }
                slots[count - 1] = i;
                fds[count++] = {client.control, POLLIN, 0};
            }
            // Let a new connection wait in the TCP backlog for a recently
            // used slot to become idle. Continue serving existing clients
            // meanwhile. Bound the wait if they really are all busy.
            const bool defer = waiting && count == kSlots + 1 && time - queued_at < 5000 &&
                               ftp::idle_slot(sessions, time, -1) < 0;
            const int result = defer ? net_poll(fds + 1, count - 1, 50) : net_poll(fds, count, 50);
            if (result < 0 || (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))) return false;
            if (!result) usleep(1000);
            for (unsigned j = 1; j < count && !draining && !stopping; ++j) {
                if (!fds[j].revents) continue;
                const auto index = slots[j - 1];
                auto& client = clients[index];
                if (client.control < 0) continue;
                if (!(fds[j].revents & POLLIN) || !client.read_commands(sessions[index]))
                    client.disconnect();
            }
            for (unsigned i = 0; i < kSlots && !draining && !stopping; ++i) {
                auto& client = clients[i];
                if (client.control < 0 || !client.passive_port) continue;
                if (!service_passive(client, sessions[i])) client.disconnect();
            }
            if (defer) continue;
            if (!(fds[0].revents & POLLIN)) {
                waiting = false;
                continue;
            }
            if (!waiting && count == kSlots + 1 && ftp::idle_slot(sessions, now(), -1) < 0) {
                waiting = true;
                queued_at = now();
            } else if (!draining && !stopping) {
                waiting = false;
                connect(server);
            }
        }
        return true;
    }

    ~Server() {
        for (auto& client : clients) client.disconnect();
    }
};

void* serve(void*) {
    last_failed_listener = -1;
    int server = listener(config.port, kSlots);
    const bool listening = server >= 0;
    bool ok = false;
    if (listening) {
        const bool nand = config.nand && NandOpen() >= 0;
        if (config.nand && !nand) activity("Wii memory unavailable");
        config.nand = nand;
        state(FtpState::Listening);
        activity("Server started");
        logf("FTP started on port %u.\n", unsigned(config.port));
        {
            Server service;
            ok = service.run(server);
        }
        close_socket(server);
        if (nand) NandClose();
    }
    activity(ok ? "Server stopped" : "Server failed");
    if (ok) state(FtpState::Off);
    else state(FtpState::Failed, listening ? FtpFailure::Connection : FtpFailure::Port);
    return nullptr;
}

// Only startup uses the shared network job. The long-lived listener runs
// on a separate stack so a cover download can proceed beside it.
void start_job() {
    std::string error;
    in_addr ip = {}, netmask = {};
    if (!NetStart(error, true) || if_configex(&ip, &netmask, nullptr, true, 1) < 0 ||
        !ip.s_addr || !netmask.s_addr) {
        activity("Network unavailable");
        state(FtpState::Failed, FtpFailure::Network);
        return;
    }
    host = ntohl(ip.s_addr);
    mask = ntohl(netmask.s_addr);
    {
        const Critical lock;
        shared.status.address = host;
    }
    if (stopping) return;
    if (LWP_CreateThread(&worker, serve, nullptr, nullptr, kWorkerStack, 39) < 0) {
        worker = LWP_THREAD_NULL;
        state(FtpState::Failed, FtpFailure::Worker);
    }
}

}  // namespace

FtpStatus FtpSnapshot() {
    const Critical lock;
    return shared.status;
}

FtpEvent FtpActivity(unsigned newest_first) {
    const Critical lock;
    if (newest_first >= shared.count) return {};
    return shared.history[(shared.head + kHistory - 1 - newest_first) % kHistory];
}

void FtpClearActivity() {
    const Critical lock;
    shared.count = 0;
    ++shared.status.revision;
}

bool FtpStart(const ftp::Options& options) {
    if (!options.ready() || !options.warned || NetBackgroundBusy()) return false;
    FtpStop();
    if (!options.sd && !options.usb && !options.nand) {
        state(FtpState::Failed, FtpFailure::Storage);
        return false;
    }
    config = options;
    stopping = false;
    draining = false;
    {
        const Critical lock;
        shared.status.log_failed = false;
        shared.status.address = 0;
        shared.status.port = options.port;
        shared.status.files = {};
    }
    state(FtpState::Starting);
    if (NetRunInBackground(start_job, true, false)) return true;
    state(FtpState::Failed, FtpFailure::Worker);
    return false;
}

void FtpDrain() {
    draining = true;
}

void FtpStop() {
    if (FtpSnapshot().state == FtpState::Starting) {
        stopping = true;
        NetCancelBackground();
        NetWaitForBackground();
    }
    stopping = true;
    if (worker != LWP_THREAD_NULL) {
        LWP_JoinThread(worker, nullptr);
        worker = LWP_THREAD_NULL;
    }
    config = {};
    {
        const Critical lock;
        shared.status.address = 0;
        shared.status.log_failed = false;
        shared.status.kib = 0;
        shared.status.total_kib = 0;
    }
    state(FtpState::Off);
}

bool FtpRefreshDue() {
    const Critical lock;
    if (!shared.changed || shared.status.state == FtpState::Transferring || now() - shared.changed_at < 2000)
        return false;
    shared.changed = false;
    return true;
}

void FtpUsbMounted(bool mounted) {
    usb_mounted = mounted;
    if (!mounted) {
        while (using_usb) usleep(10000);
    }
}

}  // namespace riftwii::wii

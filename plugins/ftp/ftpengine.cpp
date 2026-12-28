// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ftpio.hpp"
#include "ftpfiles.hpp"
#include "ftprecovery.hpp"
#include "rwpruntime.hpp"

#include <ogc/machine/processor.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

namespace riftwii::wii::ftp_engine {

const FtpIo* io = nullptr;

}  // namespace riftwii::wii::ftp_engine

// Reuse the launcher's password verifier. The host has validated the
// configuration before the thread starts and keeps the record private.
namespace riftwii {
bool parental_record_valid(const std::string&) { return wii::ftp_engine::io->valid(); }
bool password_matches(const std::string&, const std::string& password) {
    return wii::ftp_engine::io->matches(password.c_str());
}
}  // namespace riftwii

namespace riftwii::wii {
namespace {

using ftp_engine::io;
using ftp::Op;
using ftp::kSlots;
using Size = unsigned long long;

using ftp::kDataTimeout;
// libogc passes these IOS flags through unchanged. This is SO_MSG_DONTWAIT
// on the Wii, independent of the host's fcntl and socket flag values.
constexpr unsigned kReceiveNoWait = 4;
using ftp::kPollIntervalMs;
constexpr socklen_t kIosAddress = 8;

struct Critical {
    u32 level;
    Critical() { _CPU_ISR_Disable(level); }
    ~Critical() { _CPU_ISR_Restore(level); }
};

u32 host, mask;
FtpStatus* status;
unsigned active_transfers;
bool save_log;

u32 now() { return io->millis(); }

bool logging() { return save_log && !status->log_failed; }

void activity(const char* label, u32 peer = 0, const std::string& detail = {}) {
    if (logging()) io->activity(label, peer, detail.c_str());
}

// The listener executes one command at a time. Temporarily mask unmounted
// USB storage without copying credentials and private paths per command.
struct UsbUse {
    bool& enabled;
    bool requested;
    unsigned generation;

    UsbUse(ftp::Options& options, const std::string& path)
        : enabled(options.usb), requested(enabled) {
        // Root listings inspect all mounts. SD and NAND transfers must
        // never hold a USB rescan up while waiting for the network.
        generation = requested && (path == "/" || ftp::on_usb(path)) ? io->claim_usb() : 0;
        enabled = generation != 0;
    }

    ~UsbUse() {
        if (generation) io->release_usb();
        enabled = requested;
    }
};

void close_socket(int& fd) {
    if (fd >= 0) io->net_close(fd);
    fd = -1;
}

bool nonblocking(int fd) {
    const int flags = io->net_fcntl(fd, F_GETFL, 0);
    return flags >= 0 && io->net_fcntl(fd, F_SETFL, flags | 4) >= 0;
}

bool listen_on(int fd, u16 port, u32 ip, int backlog) {
    const int reuse = 1;
    io->net_setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in address = {};
    address.sin_len = kIosAddress;
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(ip);
    return nonblocking(fd) && io->net_bind(fd, reinterpret_cast<sockaddr*>(&address), kIosAddress) >= 0 &&
           io->net_listen(fd, backlog) >= 0;
}

int listener(u16 port, int backlog, int avoid = -1) {
    int fd = io->net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (fd < 0) return -1;
    // A fresh port alone did not help on the Wii after a timeout. If
    // IOS handed us the same socket number, try a different one first.
    if (fd == avoid) {
        const int other = io->net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (other >= 0) {
            close_socket(fd);
            fd = other;
        }
    }
    if (!listen_on(fd, port, host, backlog)) close_socket(fd);
    return fd;
}

// Used only by the server thread. No socket is held open by this hint.
int last_failed_listener;

// Bind a known port before advertising it. This avoids relying on IOS
// allocating a port for bind(0) or reporting that port via getsockname.
int passive_listener(u16& port) {
    static u32 next = 0;
    for (unsigned attempt = 0; attempt < 16 && !io->stopping(); ++attempt) {
        port = static_cast<u16>(49152 + (next++ % 16384));
        if (port == status->port) continue;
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
    int fd = io->net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (fd < 0) return -1;
    sockaddr_in address = {};
    address.sin_len = kIosAddress;
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(peer);
    const u32 start = now();
    if (nonblocking(fd)) {
        while (!io->stopping() && !io->draining() && now() - start < kDataTimeout) {
            const int result = io->net_connect(fd, reinterpret_cast<sockaddr*>(&address), kIosAddress);
            if (result == 0 || result == -EISCONN) return fd;
            if (result != -EINPROGRESS && result != -EALREADY) break;
            io->usleep(50000);
        }
    }
    close_socket(fd);
    return -1;
}

int accept_peer(int server, u32& peer) {
    alignas(32) sockaddr_in address = {};
    socklen_t length = kIosAddress;
    int fd = io->net_accept(server, reinterpret_cast<sockaddr*>(&address), &length);
    if (fd < 0) return fd;
    peer = ntohl(address.sin_addr.s_addr);
    if (!ftp::local_peer(host, mask, peer) || !nonblocking(fd)) {
        close_socket(fd);
        return -ECONNABORTED;
    }
    return fd;
}

bool ready(int fd, u32 events, u32 start, u32 limit) {
    while (!io->stopping() && now() - start < limit) {
        pollsd poll = {fd, events, 0};
        const int result = io->net_poll(&poll, 1, 50);
        if (result < 0 && !ftp::temporary(result)) return false;
        if (result > 0) return (poll.revents & (events | POLLHUP)) != 0;
        io->usleep(1000);
    }
    return false;
}

int write_socket(int fd, const void* data, unsigned size, u32 timeout) {
    const auto* bytes = static_cast<const u8*>(data);
    u32 start = now();
    while (size && !io->stopping()) {
        const int sent = io->send_once(fd, bytes, size);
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
    bool finishing = false;
    unsigned disk_ms = 0;
    unsigned max_gap = 0;
    unsigned close_ms = 0;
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

    // An upload can receive another block while this one is being written.
    // Leave larger windows and stacks without socket tuning alone.
    void prepare_upload() {
        int size = 0;
        socklen_t length = sizeof(size);
        const int target = 2 * sizeof(FtpBuffer);
        if (io->net_getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &size, &length) == 0 &&
            length == sizeof(size) && size > 0 && size < target)
            io->net_setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &target, sizeof(target));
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
    bool stalled = false;
    bool extended_passive = false;
    bool reserved = false;
    u32 requested_at = 0;
    unsigned mount = 0;
    unsigned requested_mount = 0;
    ftp::Options* settings = nullptr;
    Client* peers = nullptr;
    FtpBuffer* buffer = nullptr;
    Data data;
    FtpFile file;
    ftp::TransferTimer timer;
    u32 started = 0;
    bool holding_usb = false;

    // Only a download whose send stopped partway through a block needs a
    // private copy. Never allocate a buffer based on a remote file size.
    std::unique_ptr<u8[]> unsent;
    unsigned offset = 0;
    unsigned remaining = 0;

    bool active() const { return file.fd >= 0 || data.finishing; }

    bool busy(const ftp::Request& request) const {
        for (unsigned i = 0; i < kSlots; ++i) {
            const auto& other = peers[i];
            if (other.file.fd < 0) continue;
            if (request.op == Op::Download && other.pending.op == Op::Download) continue;
            if (io->strcasecmp(request.text.c_str(), other.pending.text.c_str()) == 0) return true;
        }
        return false;
    }

    bool close_file(bool ok) {
        const bool complete = file.finish(pending, data, ok);
        if (holding_usb) io->release_usb();
        holding_usb = false;
        unsent.reset();
        offset = 0;
        remaining = 0;
        --active_transfers;
        return complete;
    }

    bool reply(const std::string& message) const {
        const std::string text = message + "\r\n";
        const int result = write_socket(control, text.data(), text.size(), 2000);
        if (result < 0) activity("Control send failed", peer, std::to_string(result));
        return result == 0;
    }

    void reset_data(bool reserve_port = false) {
        // One count per client, including a connected socket waiting for
        // its command. Replacing PASV must not briefly release the scan.
        if (reserved != reserve_port) {
            const Critical lock;
            if (reserve_port) ++status->data_ports;
            else --status->data_ports;
            reserved = reserve_port;
        }
        if (active()) {
            if (data.finishing) {
                data.finishing = false;
                --active_transfers;
            } else {
                close_file(false);
            }
            close_socket(data.fd);
            activity("Transfer cancelled", peer, pending.text);
            if (!active_transfers) io->state(FtpState::Listening, FtpFailure::None);
        }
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
        --status->clients;
    }

    void expire() {
        activity("Idle session closed", peer);
        reply("421 Idle connection closed");
        io->net_shutdown(control, SHUT_WR);
        disconnect();
    }

    bool listen_data(ftp::Session& session, bool extended) {
        reset_data(true);
        passive = passive_listener(passive_port);
        const u16 port = passive_port;
        if (passive < 0) {
            reset_data();
            activity("Cannot open data port", peer);
            return reply("425 Cannot open data port");
        }
        session.passive_since = now();
        extended_passive = extended;
        if (logging())
            activity(extended ? "EPSV" : "PASV", peer, std::to_string(port) + " #" + std::to_string(passive));
        if (extended) return reply("229 Entering Extended Passive Mode (|||" + std::to_string(port) + "|)");
        char response[96];
        std::snprintf(response, sizeof(response), "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u)",
                      host >> 24, (host >> 16) & 255, (host >> 8) & 255, host & 255, port >> 8, port & 255);
        return reply(response);
    }

    bool start_transfer(const ftp::Request& request, ftp::Session& session, UsbUse& use) {
        if (!passive_port && !active_port) {
            activity("No data connection", peer, request.text);
            return reply("425 Use PASV, EPSV, PORT or EPRT first");
        }
        if (!reply("150 Opening data connection")) return false;
        if (passive_port) {
            // FileZilla can have a browser and two transfer connections.
            // Waiting here would stop all three, even their disconnects.
            pending = request;
            requested_mount = mount;
            requested_at = now();
            session.data_busy = true;
            return true;
        }
        const int socket = connect_data(peer, active_port);
        reset_data();
        if (socket < 0) {
            activity("No data connection", peer, request.text);
            return reply("425 No data connection");
        }
        return transfer(request, session, use, socket);
    }

    bool transfer(const ftp::Request& request, ftp::Session& session, UsbUse& use, int socket) {
        data = Data{};
        data.fd = socket;
        if (logging()) started = now();
        io->state(FtpState::Transferring, FtpFailure::None);
        if (request.op != Op::Upload && request.op != Op::Download) {
            if (!FtpList(*settings, request, data, *buffer)) return result(request, false);
            pending = request;
            return finish_send(session);
        }
        // A second client can have selected the same name while this
        // session waited for PASV. Recheck at the point of opening it.
        if (busy(request)) {
            close_socket(data.fd);
            activity("File busy", peer, request.text);
            return reply("450 File in use");
        }
        activity(request.op == Op::Upload ? "Uploading" : "Downloading", peer, request.text);
        if (request.op == Op::Upload) data.prepare_upload();
        file = FtpFile{};
        if (!file.begin(*settings, request, data)) return result(request, false);
        pending = request;
        session.data_busy = true;
        ++active_transfers;
        timer.last_progress = now();
        // Retain the USB claim until the handle and any staged upload
        // are closed. Other clients still mask USB during a rescan.
        holding_usb = std::exchange(use.generation, 0u) != 0;
        return true;
    }

    void log_result(const ftp::Request& request, bool ok, int socket) const {
        const bool is_file = request.op == Op::Upload || request.op == Op::Download;
        std::string detail;
        if (is_file) {
            detail = std::to_string(data.transferred) + " B " + std::to_string(now() - started) +
                     " ms #" + std::to_string(socket) + " " + request.text;
        } else {
            detail = request.text;
            const char* command = request.op == Op::MachineList ? "MLSD" : request.op == Op::Names ? "NLST" : "LIST";
            detail += " " + std::string(command);
            if (!data.roots.empty()) detail += data.roots;
            else detail += " [" + std::to_string(data.entries) + "]";
            detail += " " + std::to_string(data.sent) + " B";
        }
        // Put the cause before the path so a long filename cannot hide it.
        if (data.stage) detail = std::string("network ") + data.stage + " " + std::to_string(data.error) + " " + detail;
        if (data.storage_stage) {
            detail = std::string("storage ") + data.storage_stage + " " + std::to_string(data.storage_error) + " " + detail;
        }
        if (data.close_ms >= 500) detail = "close " + std::to_string(data.close_ms) + " ms " + detail;
        if (request.op == Op::Upload && now() - started >= 5000) {
            detail = "disk " + std::to_string(data.disk_ms) + " ms gap " +
                     std::to_string(data.max_gap) + " ms " + detail;
        }
        if (data.write_retries)
            activity("USB write retries", peer, std::to_string(data.write_retries) + " " + request.text);
        if (is_file || !ok) activity(ok ? "Transfer complete" : "Transfer failed", peer, detail);
        else activity("Folder listed", peer, detail);
    }

    bool result(const ftp::Request& request, bool ok) {
        const bool upload = request.op == Op::Upload;
        const int socket = data.fd;
        if (data.recovery_failed) activity("Check .rwftp.old for the original file", peer, request.text);
        if (data.error == -ETIMEDOUT) stalled = true;
        const int closed = io->net_close(data.fd);
        data.fd = -1;
        if (ok && !upload && closed < 0) ok = data.failed("close", closed);
        if (ok && upload) io->changed(ftp::on_usb(request.text));
        if (logging()) log_result(request, ok, socket);
        if (!active_transfers) io->state(FtpState::Listening, FtpFailure::None);
        if (data.stage) return reply("426 Data connection interrupted");
        if (!ok && data.recovery_failed) return reply("451 Cannot restore original. Check .rwftp.old");
        if (data.mismatch) return reply("451 Upload verification failed. File not saved");
        if (data.storage_stage && data.storage_error == ENOSPC) return reply("452 Not enough free space");
        if (data.storage_stage) return reply("451 Storage error during transfer");
        return reply(ok ? "226 Transfer complete" : "550 Transfer failed or access denied");
    }

    // Count storage and verification work separately from time between
    // receives. Only emit totals at the end, never an SD log per packet.
    int upload_block() {
        const auto& stage = *file.upload;
        int bytes = 0;
        if (!stage.checking) {
            const unsigned space = sizeof(stage.block) - stage.used;
            bytes = io->net_recv(data.fd, *buffer, space, kReceiveNoWait);
            if (bytes < 0) return bytes;
        }
        const u32 begin = logging() ? now() : 0;
        int step;
        if (stage.checking) {
            step = file.verify_block(data);
        } else {
            const u32 gap = begin - timer.last_progress;
            if (logging() && gap > data.max_gap) data.max_gap = gap;
            // EOF starts readback. Only verify_block can complete STOR.
            step = file.write(data, *buffer, bytes, pending.expected_sha256) ? (bytes ? bytes : 1) : -EIO;
        }
        if (logging()) data.disk_ms += now() - begin;
        return step;
    }

    int download_block() {
        if (!remaining) {
            const int bytes = file.read(data, *buffer);
            if (bytes <= 0) return bytes;
            remaining = static_cast<unsigned>(bytes);
        }
        const u8* from = unsent ? unsent.get() + offset : *buffer;
        const int sent = io->send_once(data.fd, from, remaining);
        if (sent < 0 && !ftp::temporary(sent)) return sent;
        if (sent == 0) return -EPIPE;
        if (sent > 0) {
            remaining -= sent;
            data.transferred += sent;
            from += sent;
            offset += sent;
        }
        if (!remaining) {
            unsent.reset();
            offset = 0;
        } else if (!unsent) {
            unsent.reset(new (std::nothrow_t{}) u8[sizeof(*buffer)]);
            if (!unsent) return -ENOMEM;
            std::memcpy(unsent.get(), from, remaining);
            offset = 0;
        }
        return sent;
    }

    bool complete(ftp::Session& session, bool ok) {
        const bool keep = result(pending, ok);
        pending = {Op::Reply, {}};
        session.data_busy = false;
        session.last_command = now();
        return keep;
    }

    // IOS may still have queued data after send succeeds. Half-close once,
    // then wait in the normal poll loop, with no file or USB claim held.
    bool finish_send(ftp::Session& session) {
        const int result = io->net_shutdown(data.fd, SHUT_WR);
        if (result < 0) return complete(session, data.failed("shutdown", result));
        data.finishing = true;
        session.data_busy = true;
        timer.last_progress = now();
        ++active_transfers;
        return true;
    }

    bool advance_close(ftp::Session& session) {
        u8 byte;
        const int got = data.stage ? -EIO : io->net_recv(data.fd, &byte, 1, kReceiveNoWait);
        data.close_ms = now() - timer.last_progress;
        const auto step = ftp::close_step(got, data.close_ms);
        if (step == ftp::CloseStep::Wait) return false;
        if (step == ftp::CloseStep::Failed && !data.stage) data.failed("recv", got);
        if (step == ftp::CloseStep::Deadline) activity("Peer close wait expired", peer, pending.text);
        data.finishing = false;
        --active_transfers;
        if (!complete(session, !data.stage)) disconnect();
        return true;
    }

    // Give each open file one turn, even when IOS did not signal that
    // its socket is ready. A quiet client never waits inside this call.
    bool advance(ftp::Session& session) {
        if (data.finishing) return advance_close(session);
        const bool upload = pending.op == Op::Upload;
        const int bytes = data.stage ? -EIO : (upload ? upload_block() : download_block());
        const int step = timer.check(bytes, now());
        if (ftp::temporary(step)) return false;
        if (step > 0) return true;
        if (step < 0 && !data.stage && !data.storage_stage) {
            const char* operation = upload ? "receive" : "send";
            if (step == -ETIMEDOUT) operation = upload ? "receive timeout" : "send timeout";
            data.failed(operation, step);
        }
        const bool ok = close_file(step == 0 && !io->stopping());
        const bool keep = ok && !upload ? finish_send(session) : complete(session, ok);
        if (!keep) disconnect();
        return true;
    }

    bool execute(ftp::Session& session, ftp::Options& options) {
        if (session.data_busy) {
            const bool quit = io->strcasecmp(line.c_str(), "QUIT") == 0;
            const bool abort = io->strcasecmp(line.c_str(), "ABOR") == 0;
            line.clear();
            if (!abort && !quit) return reply(active() ? "450 Transfer in progress" : "450 Waiting for data connection");
            reset_data();
            session.data_busy = false;
            if (quit) {
                reply("221 Goodbye");
                return false;
            }
            return reply("426 Transfer aborted") && reply("226 Abort complete");
        }
        // ABOR can also cancel an unused PASV or PORT before a transfer.
        if (reserved && io->strcasecmp(line.c_str(), "ABOR") == 0) reset_data();
        const bool authenticated = session.logged_in;
        const auto request = session.command(options, line, peer);
        line.clear();
        if (!authenticated && session.logged_in) activity(options.protect ? "User signed in" : "Anonymous login", peer);
        if (authenticated && !session.logged_in) reset_data();
        const auto& path = request.text;
        UsbUse use(options, path);
        mount = use.generation;
        if (!mount && ftp::on_usb(path)) {
            // A rejected listing or file command must not leave its passive
            // socket waiting for a command that has already arrived.
            reset_data();
            return reply("550 USB drive unavailable");
        }
        Size bytes = 0;
        switch (request.op) {
            case Op::Quit:
                if (path == "530 Login failed") activity("Login failed", peer);
                reply(path);
                return false;
            case Op::Reply:
                if (path == "530 Login failed") activity("Login failed", peer);
                if (path == "550 Path unavailable") {
                    reset_data();
                    activity("Path unavailable", peer);
                }
                if (path.rfind("501 ", 0) == 0) {
                    reset_data();
                    activity("No data connection", peer, "PORT/EPRT");
                }
                return reply(path);
            case Op::Passive:
            case Op::ExtendedPassive:
                return listen_data(session, request.op == Op::ExtendedPassive);
            case Op::Active:
                reset_data(true);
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
            case Op::UsbFree: {
                // libfat can walk the whole FAT. Only ask on explicit
                // request before a batch, never during another transfer.
                for (unsigned i = 0; i < kSlots; ++i) {
                    if (peers[i].active() || peers[i].passive_port || peers[i].active_port)
                        return reply("450 Finish transfers first");
                }
                struct statvfs volume{};
                if (io->statvfs("usb:/", &volume) != 0 || !volume.f_frsize)
                    return reply("451 USB free space unavailable");
                bytes = static_cast<Size>(volume.f_bavail) * volume.f_frsize;
                return reply("213 " + std::to_string(bytes));
            }
            case Op::Size:
                if (!FtpSize(path, bytes)) return reply("550 File unavailable");
                return reply("213 " + std::to_string(bytes));
            case Op::Make:
            case Op::Delete:
            case Op::RemoveDir:
                if (busy(request)) return reply("450 File in use");
                if (!FtpModify(request)) return reply("550 Cannot change path");
                io->changed(ftp::on_usb(path));
                activity(request.op == Op::Make ? "Created folder" : "Deleted", peer, path);
                if (request.op == Op::Make) return reply("257 \"" + path + "\" created");
                return reply("250 Removed");
            default:
                return start_transfer(request, session, use);
        }
    }

    bool read_commands(ftp::Session& session) {
        char incoming[512];
        const int got = io->net_recv(control, incoming, sizeof(incoming), kReceiveNoWait);
        if (ftp::temporary(got)) return true;
        if (got < 0) activity("Control read failed", peer, std::to_string(got));
        if (got <= 0) return false;
        for (int i = 0; i < got; ++i) {
            if (incoming[i] != '\n') {
                if (line.size() >= 513) return false;
                line += incoming[i];
                continue;
            }
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (io->draining() || io->stopping()) return false;
            // Some clients keep an unused connection alive with NOOP.
            // It must still be available for eviction. Until a login
            // succeeds the deadline is measured from accept, even if the
            // client keeps sending commands.
            const bool keepalive = line.size() == 4 && io->strcasecmp(line.c_str(), "NOOP") == 0;
            const bool ok = execute(session, *settings);
            if (!ok) return false;
            if (!keepalive && session.logged_in) session.last_command = now();
        }
        return true;
    }
};

}  // namespace
}  // namespace riftwii::wii

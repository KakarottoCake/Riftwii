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
    u32 last_connect = 0;
    unsigned requested_mount = 0;
    ftp::Options* settings = nullptr;
    Client* peers = nullptr;
    FtpBuffer* buffer = nullptr;
    Data data;
    FtpFile file;
    std::unique_ptr<FtpListing> listing;
    ftp::TransferTimer timer;
    u32 started = 0;
    bool holding_usb = false;

    // Downloads and listings share the scratch block. Only a partial
    // send needs a private copy, always bounded by the local block size.
    std::unique_ptr<u8[]> unsent;
    unsigned offset = 0;
    unsigned remaining = 0;

    bool active() const { return file.fd >= 0 || listing || data.finishing; }

    bool busy(const ftp::Request& request) const {
        for (unsigned i = 0; i < kSlots; ++i) {
            const auto& other = peers[i];
            if (other.file.fd < 0 && !other.listing) continue;
            if (request.op == Op::Download && other.pending.op == Op::Download) continue;
            if (io->strcasecmp(request.text.c_str(), other.pending.text.c_str()) == 0) return true;
        }
        return false;
    }

    bool close_file(bool ok) {
        const bool complete = listing ? ok : file.finish(pending, data, ok);
        listing.reset();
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
        // Both modes wait in the server loop. The USB hold is reacquired
        // against this mount when the data connection actually arrives.
        pending = request;
        requested_mount = use.generation;
        requested_at = now();
        session.data_busy = true;
        return true;
    }

    bool transfer(const ftp::Request& request, ftp::Session& session, UsbUse& use, int socket) {
        data = Data{};
        data.fd = socket;
        if (logging()) started = now();
        io->state(FtpState::Transferring, FtpFailure::None);
        if (request.op == Op::Upload || request.op == Op::Download) {
            if (busy(request)) {
                close_socket(data.fd);
                if (!active_transfers) io->state(FtpState::Listening, FtpFailure::None);
                activity("File busy", peer, request.text);
                return reply("450 File in use");
            }
            activity(request.op == Op::Upload ? "Uploading" : "Downloading", peer, request.text);
            if (request.op == Op::Upload) data.prepare_upload();
            file = FtpFile{};
            if (!file.begin(*settings, request, data)) return result(request, false);
        } else {
            listing.reset(new (std::nothrow_t{}) FtpListing);
            if (!listing || !listing->begin(*settings, request, data)) {
                listing.reset();
                return result(request, false);
            }
        }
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
            detail += " " + std::to_string(data.transferred) + " B";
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
            const int bytes = listing ? listing->read(*settings, pending, data, *buffer) : file.read(data, *buffer);
            // A batch of hidden names advances the cursor without sending bytes.
            if (bytes == 0 && listing && !listing->done) return 1;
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
            session.next_sha256.clear();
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
        if (!use.generation && ftp::on_usb(path)) {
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

struct Server {
    Client clients[kSlots];
    ftp::Session sessions[kSlots];
    alignas(32) FtpBuffer buffer;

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
        int replacement = io->net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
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

    bool service_active(Client& client, ftp::Session& session) {
        const u32 time = now();
        if (time - client.requested_at < kDataTimeout) {
            if (client.connected < 0) {
                client.connected = io->net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
                if (client.connected >= 0 && !nonblocking(client.connected)) close_socket(client.connected);
            } else if (time - client.last_connect < kPollIntervalMs) {
                return true;
            }
            if (client.connected >= 0) {
                // PORT and EPRT supply only a checked port. Always connect
                // back to the peer of this control socket.
                sockaddr_in address = {};
                address.sin_len = kIosAddress;
                address.sin_family = AF_INET;
                address.sin_port = htons(client.active_port);
                address.sin_addr.s_addr = htonl(client.peer);
                client.last_connect = time;
                const int rc = io->net_connect(client.connected, reinterpret_cast<sockaddr*>(&address), kIosAddress);
                if (rc == -EINPROGRESS || rc == -EALREADY) return true;
                if (rc == 0 || rc == -EISCONN) return begin_transfer(client, session);
            }
        }
        activity("No data connection", client.peer, client.pending.text);
        session.data_busy = false;
        client.reset_data();
        return client.reply("425 No data connection");
    }

    bool service_passive(Client& client, ftp::Session& session) {
        if (client.passive >= 0) accept_data(client);
        // Start recovery at PASV, even when the client cannot yet send
        // the transfer command. A command still gets its own wait for data.
        const u32 elapsed = now() - (session.data_busy ? client.requested_at : session.passive_since);
        if (ftp::retry_passive(client.connected >= 0, session.data_busy, client.retried, elapsed) &&
            !reopen_data(client)) {
            activity("Cannot reopen data port", client.peer, std::to_string(client.passive_port));
            client.reset_data();
            // PASV already got its reply. Do not queue a second reply.
            return true;
        }
        if (!session.data_busy) return true;
        if (client.connected < 0) {
            if (elapsed < kDataTimeout) return true;
            last_failed_listener = client.passive;
            std::string detail = client.extended_passive ? "EPSV " : "PASV ";
            detail += std::to_string(client.passive_port);
            if (client.accept_error) detail += " accept " + std::to_string(client.accept_error);
            else detail += " 15s";
            activity("No data connection", client.peer, detail + " " + client.pending.text);
            session.data_busy = false;
            client.reset_data();
            return client.reply("425 No data connection");
        }

        if (logging() && elapsed >= 2000)
            activity("Delayed data connection accepted", client.peer, std::to_string(elapsed) + " ms");
        return begin_transfer(client, session);
    }

    bool begin_transfer(Client& client, ftp::Session& session) {
        int socket = std::exchange(client.connected, -1);
        const auto request = std::move(client.pending);
        // Take the USB hold before dropping the port reservation. Home
        // must never see a gap between the two. Recheck the mount too.
        auto& options = *client.settings;
        UsbUse use(options, request.text);
        client.reset_data();
        session.data_busy = false;
        const bool allowed = !ftp::on_usb(request.text) || (options.usb && use.generation == client.requested_mount);
        if (!allowed) close_socket(socket);
        const bool ok = allowed ? client.transfer(request, session, use, socket)
                                : client.reply("550 Drive changed or unavailable");
        session.last_command = now();
        return ok;
    }

    int connect(int server) {
        u32 peer = 0;
        int fd = accept_peer(server, peer);
        if (fd < 0) return fd;
        int slot = -1;
        for (unsigned i = 0; i < kSlots; ++i) {
            if (clients[i].control < 0) {
                slot = i;
                break;
            }
        }
        // A pending data connection and an open file both reserve a slot.
        if (slot < 0) slot = ftp::idle_slot(sessions, now(), -1);
        if (slot < 0) {
            constexpr char busy[] = "421 Busy, retry shortly\r\n";
            io->send_once(fd, busy, sizeof(busy) - 1);
            close_socket(fd);
            activity("All client slots busy", peer);
            return 0;
        }
        auto& client = clients[slot];
        client.disconnect();
        sessions[slot] = {};
        sessions[slot].last_command = now();
        client.peer = peer;
        client.control = fd;
        {
            const Critical lock;
            ++status->clients;
        }
        if (logging())
            activity("Client connected", peer, "#" + std::to_string(fd) + " slot " + std::to_string(slot + 1));
        if (!client.reply("220 RiftWii FTP ready")) client.disconnect();
        return 0;
    }

    // Only renew the listening socket. Existing logins, active mounts and
    // the rest of the menu's network service must survive the switch.
    unsigned repairs = 0;
    u32 first_repair = 0;

    bool renew(int& server, const char* reason, int error) {
        const u32 time = now();
        if (!repairs || time - first_repair >= 10000) {
            first_repair = time;
            repairs = 0;
        }
        if (++repairs > 3) return false;
        const int old = server;
        activity(reason, 0, "#" + std::to_string(old) + " code " + std::to_string(error));
        close_socket(server);
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            if (attempt || repairs > 1) io->usleep(100000);
            if (io->stopping() || io->draining()) return true;
            server = listener(status->port, kSlots, old);
            if (server >= 0) {
                activity("Listening again", 0, std::to_string(status->port) + " #" + std::to_string(server));
                return true;
            }
        }
        activity("Cannot reopen FTP port", 0, std::to_string(status->port));
        return false;
    }

    bool run(int& server) {
        u32 last_probe = now();
        bool waiting = false;
        u32 queued_at = 0;
        while (!io->stopping()) {
            // Polling IOS after every few blocks slows a fast connection.
            // Give every file a turn, then yield to control commands
            // after one poll interval or as soon as all files would wait.
            const u32 burst_start = now();
            bool progressed = false;
            while (active_transfers) {
                progressed = false;
                for (unsigned i = 0; i < kSlots && !io->stopping(); ++i) {
                    if (clients[i].active() && clients[i].advance(sessions[i])) progressed = true;
                }
                if (!progressed || now() - burst_start >= kPollIntervalMs) break;
            }
            if (io->stopping()) break;
            // A launch accepts no new work but must not abandon an upload.
            if (io->draining()) {
                if (!active_transfers) break;
                if (!progressed) io->usleep(10000);
                continue;
            }
            pollsd fds[2 * kSlots + 1] = {{server, POLLIN, 0}};
            unsigned slots[kSlots] = {};
            unsigned count = 1;
            const u32 time = now();
            for (unsigned i = 0; i < kSlots; ++i) {
                auto& client = clients[i];
                if (client.control < 0) continue;
                if (!sessions[i].data_busy && sessions[i].expired(time)) {
                    client.expire();
                    continue;
                }
                if (!sessions[i].data_busy && (client.passive_port || client.active_port) &&
                    sessions[i].passive_expired(time)) {
                    if (client.passive >= 0) last_failed_listener = client.passive;
                    const u16 port = client.passive_port ? client.passive_port : client.active_port;
                    std::string detail = std::to_string(port);
                    if (client.connected >= 0) detail += " connected without command";
                    else if (client.passive >= 0) detail += " no connection";
                    if (client.accept_error) detail += " accept " + std::to_string(client.accept_error);
                    activity("Data port expired", client.peer, detail);
                    client.reset_data();
                }
                slots[count - 1] = i;
                fds[count++] = {client.control, POLLIN, 0};
            }
            // Let a new connection wait in the TCP backlog for a recently
            // used slot to become idle. Continue serving existing clients
            // meanwhile. Bound the wait if they really are all busy.
            const bool defer = waiting && count == kSlots + 1 && time - queued_at < 5000 &&
                               ftp::idle_slot(sessions, time, -1) < 0;
            unsigned total = count;
            unsigned wait_ms = kPollIntervalMs;
            unsigned data_slots[kSlots] = {};
            for (unsigned i = 0; i < kSlots; ++i) {
                const auto& client = clients[i];
                // A listener and an active transfer never coexist on one
                // login. Use its data slot to wake up at the TCP handshake,
                // including while the other two clients are uploading.
                if (client.passive >= 0) {
                    data_slots[total - count] = i;
                    fds[total++] = {client.passive, POLLIN, 0};
                    continue;
                }
                if (!client.active() || (client.file.upload && client.file.upload->checking)) continue;
                const bool upload = client.pending.op == Op::Upload;
                if (upload) {
                    const unsigned interval = ftp::receive_interval(time - client.timer.last_progress);
                    if (interval < wait_ms) wait_ms = interval;
                }
                const u32 events = upload || client.data.finishing ? POLLIN : POLLOUT;
                data_slots[total - count] = i;
                fds[total++] = {client.data.fd, events, 0};
            }
            const unsigned skip = defer ? 1 : 0;
            const int result = io->net_poll(fds + skip, total - skip, progressed ? 0 : wait_ms);
            if (ftp::temporary(result)) {
                io->usleep(1000);
                continue;
            }
            if (result < 0 || (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL))) {
                waiting = false;
                if (!renew(server, "Listener poll failed", result < 0 ? result : fds[0].revents)) return false;
                continue;
            }
            if (!result && !progressed) io->usleep(1000);
            for (unsigned j = count; j < total; ++j) {
                auto& client = clients[data_slots[j - count]];
                if (client.passive >= 0) {
                    // Accept before processing a command from the same poll.
                    // service_passive also probes when IOS misses the event.
                    if (fds[j].revents & POLLIN) accept_data(client);
                } else if (fds[j].revents & (POLLERR | POLLNVAL)) {
                    client.data.failed("poll flags", fds[j].revents);
                }
            }
            // Check for commands and connections even if IOS misses a
            // readiness notification. A probe never refreshes idle time.
            const bool probe = time - last_probe >= 1000;
            if (probe) last_probe = time;
            for (unsigned j = 1; j < count && !io->draining() && !io->stopping(); ++j) {
                if (!fds[j].revents && !probe) continue;
                const auto index = slots[j - 1];
                auto& client = clients[index];
                if (client.control < 0) continue;
                const bool lost = fds[j].revents && !(fds[j].revents & POLLIN);
                if (lost || !client.read_commands(sessions[index]))
                    client.disconnect();
            }
            for (unsigned i = 0; i < kSlots && !io->draining() && !io->stopping(); ++i) {
                auto& client = clients[i];
                if (client.control < 0) continue;
                auto& session = sessions[i];
                if (client.passive_port) {
                    if (!service_passive(client, session)) client.disconnect();
                } else if (client.active_port && session.data_busy) {
                    if (!service_active(client, session)) client.disconnect();
                }
            }
            if (defer || io->draining() || io->stopping()) continue;
            bool stalled = false;
            for (auto& client : clients) {
                if (std::exchange(client.stalled, false)) stalled = true;
            }
            const bool pending = fds[0].revents & POLLIN;
            const bool full = count == kSlots + 1 && ftp::idle_slot(sessions, now(), -1) < 0;
            if (!pending && (full || (!probe && !stalled))) {
                waiting = false;
                continue;
            }
            if (pending && !waiting && full) {
                waiting = true;
                queued_at = now();
                continue;
            }
            waiting = false;
            // A data timeout says nothing about the health of the control
            // listener. Closing it on EAGAIN can reset a reconnect arriving
            // between accept and close, even after the client received 426.
            const int accepted = connect(server);
            if (accepted < 0 && !ftp::temporary(accepted) && accepted != -ECONNABORTED) {
                if (!renew(server, "Listener accept failed", accepted)) return false;
            } else if (stalled) {
                activity("Listener checked after timeout", 0,
                         "#" + std::to_string(server) + " accept " + std::to_string(accepted));
            }
        }
        return true;
    }

    ~Server() {
        for (auto& client : clients) client.disconnect();
    }
};

void serve(ftp::Options& config) {
    active_transfers = 0;
    last_failed_listener = -1;
    int server = listener(config.port, kSlots);
    const bool listening = server >= 0;
    bool ok = false;
    if (listening) {
        const bool nand = config.nand && io->nand_open() >= 0;
        if (config.nand && !nand) activity("Wii memory unavailable");
        config.nand = nand;
        {
            const Critical lock;
            status->nand = nand;
        }
        if (config.protect) {
            UsbUse use(config, "/");
            if (config.sd && !FtpRecover(config, false)) activity("Check SD for an interrupted FTP replacement");
            if (config.usb && !FtpRecover(config, true)) activity("Check USB for an interrupted FTP replacement");
        }
        io->state(FtpState::Listening, FtpFailure::None);
        activity("Server started", 0, std::string(io->build) + " port " + std::to_string(config.port) +
                 " #" + std::to_string(server));
        io->listening(config.port);
        {
            Server service;
            for (auto& client : service.clients) {
                client.settings = &config;
                client.peers = service.clients;
                client.buffer = &service.buffer;
            }
            ok = service.run(server);
        }
        close_socket(server);
        if (nand) io->nand_close();
    }
    activity(ok ? "Server stopped" : "Server failed");
    if (ok) io->state(FtpState::Off, FtpFailure::None);
    else io->state(FtpState::Failed, listening ? FtpFailure::Connection : FtpFailure::Port);
}

int32_t run(const void* raw, uint32_t bytes) {
    if (!raw || bytes != sizeof(FtpJob)) return RWP_LAUNCH_FAILED;
    const auto& job = *static_cast<const FtpJob*>(raw);
    io = job.io;
    status = job.status;
    save_log = job.log;
    host = job.address;
    mask = job.mask;
    ftp::Options config;
    config.port = job.port;
    config.sd = job.sd;
    config.usb = job.usb;
    config.protect = job.protect;
    config.nand = job.nand;
    config.remove = job.remove;
    config.replace = job.replace;
    config.share_logs = job.share_logs;
    config.user = job.user;
    config.protect_folders(job.app, job.plugins);
    serve(config);
    return RWP_LAUNCH_DONE;
}

}  // namespace
}  // namespace riftwii::wii

extern "C" {
int32_t rwp_init(const rwp_host* host) {
    return riftwii::plugin::start_runtime(host) ? 0 : 1;
}

extern const rwp_plugin rwp_exports = {
    sizeof(rwp_plugin), RWP_API_VERSION, 1, 0, nullptr, nullptr, riftwii::wii::run,
};
}

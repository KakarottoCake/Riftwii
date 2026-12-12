// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netshare_client.hpp"

#ifndef GEKKO

#include <algorithm>
#include <chrono>
#include <climits>
#include <new>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace riftwii::netshare {
namespace {

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket kInvalidSocket = INVALID_SOCKET;
void close_socket(Socket socket) { closesocket(socket); }
bool would_wait() {
    const auto error = WSAGetLastError();
    return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS;
}
#else
using Socket = int;
constexpr Socket kInvalidSocket = -1;
void close_socket(Socket socket) { ::close(socket); }
bool would_wait() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR; }
#endif

// Fills `out` from the operating system's random source. No exceptions: it
// is called from C code (the NTLM login), which can't take one.
bool os_random(std::uint8_t* out, std::size_t length) {
#ifdef _WIN32
    while (length != 0) {
        const ULONG piece = length > 0x10000 ? 0x10000 : static_cast<ULONG>(length);
        if (BCryptGenRandom(nullptr, out, piece, BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return false;
        out += piece;
        length -= piece;
    }
    return true;
#else
    const int file = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (file < 0) return false;
    bool ok = true;
    while (length != 0) {
        const auto got = ::read(file, out, length);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) {
            ok = false;
            break;
        }
        out += got;
        length -= static_cast<std::size_t>(got);
    }
    ::close(file);
    return ok;
#endif
}

class HostTransport final : public Transport {
public:
    ~HostTransport() override { close(); }

    // Whether the operating system's random source can be read.
    bool random_ready() const override {
        std::uint8_t probe;
        return os_random(&probe, 1);
    }

    // The operating system's own random source: BCryptGenRandom on
    // Windows, /dev/urandom elsewhere. False when it can't be read: the
    // login then stops rather than send a guessable session key.
    bool random_bytes(std::uint8_t* out, std::size_t length) override {
        return os_random(out, length);
    }

    std::uint64_t now_ms() const override {
        const auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
        return std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count();
    }

    bool connect(const std::string& host, std::uint16_t port, int timeout_ms, std::string& error) override {
        close();
        connect_failure_ = ConnectFailure::Connection;
#ifdef _WIN32
        static const bool initialized = [] {
            WSADATA data;
            return WSAStartup(MAKEWORD(2, 2), &data) == 0;
        }();
        if (!initialized) {
            error = "Windows sockets could not be started";
            return false;
        }
#endif
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo* addresses = nullptr;
        const std::string service = std::to_string(port);
        if (getaddrinfo(host.c_str(), service.c_str(), &hints, &addresses) != 0) {
            connect_failure_ = ConnectFailure::AddressNotFound;
            error = "the share host could not be resolved";
            return false;
        }
        const auto started = now_ms();
        for (const addrinfo* address = addresses; address; address = address->ai_next) {
            if (now_ms() - started >= static_cast<unsigned>(timeout_ms)) break;
            socket_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (socket_ == kInvalidSocket) continue;
#ifdef _WIN32
            u_long nonblocking = 1;
            const bool configured = ioctlsocket(socket_, FIONBIO, &nonblocking) == 0;
#else
            const int flags = fcntl(socket_, F_GETFL, 0);
            const bool configured = flags >= 0 && fcntl(socket_, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
            if (!configured) {
                close();
                continue;
            }
            const int result = ::connect(socket_, address->ai_addr, static_cast<int>(address->ai_addrlen));
            const int remaining = timeout_ms - static_cast<int>(now_ms() - started);
            if (result == 0 || (would_wait() && wait(true, remaining, true))) {
                int socket_error = 0;
#ifdef _WIN32
                int length = sizeof(socket_error);
                const int checked = getsockopt(socket_, SOL_SOCKET, SO_ERROR,
                                               reinterpret_cast<char*>(&socket_error), &length);
#else
                socklen_t length = sizeof(socket_error);
                const int checked = getsockopt(socket_, SOL_SOCKET, SO_ERROR, &socket_error, &length);
#endif
                if (checked == 0 && socket_error == 0) break;
            }
            close();
        }
        freeaddrinfo(addresses);
        if (socket_ == kInvalidSocket) {
            error = "the share server could not be reached before the connection timed out";
            return false;
        }
        error.clear();
        connect_failure_ = ConnectFailure::None;
        return true;
    }

    ConnectFailure connect_failure() const override { return connect_failure_; }

    bool send(const void* data, std::size_t length, int timeout_ms) override {
        return transfer(const_cast<void*>(data), length, timeout_ms, true);
    }

    bool receive(void* data, std::size_t length, int timeout_ms) override {
        return transfer(data, length, timeout_ms, false);
    }

    void close() override {
        if (socket_ != kInvalidSocket) close_socket(socket_);
        socket_ = kInvalidSocket;
    }

private:
    Socket socket_ = kInvalidSocket;
    ConnectFailure connect_failure_ = ConnectFailure::None;

    // True when the socket is ready, or, while `connecting`, when the
    // connection has failed (connect's caller reads SO_ERROR to tell).
    bool wait(bool writing, int timeout_ms, bool connecting = false) {
        if (timeout_ms <= 0 || socket_ == kInvalidSocket) return false;
#ifdef _WIN32
        fd_set sockets;
        FD_ZERO(&sockets);
        FD_SET(socket_, &sockets);
        // Windows reports a refused connection in the error set, not as
        // writable: without it, a refused first address would wait out
        // the whole connect budget before the next one is tried. Only
        // while connecting: a connected socket puts urgent data there.
        fd_set failed;
        FD_ZERO(&failed);
        FD_SET(socket_, &failed);
        timeval timeout{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
        return select(0, writing ? nullptr : &sockets, writing ? &sockets : nullptr, connecting ? &failed : nullptr,
                      &timeout) > 0;
#else
        (void)connecting;  // poll reports a failed connect as writable, with POLLERR
        const auto deadline = now_ms() + static_cast<unsigned>(timeout_ms);
        for (;;) {
            pollfd socket{socket_, static_cast<short>(writing ? POLLOUT : POLLIN), 0};
            const int ready = poll(&socket, 1, timeout_ms);
            if (ready > 0) return (socket.revents & (writing ? POLLOUT : POLLIN)) != 0;
            if (ready == 0 || errno != EINTR) return false;
            // A signal cut the wait short: wait out what is left of it.
            const auto now = now_ms();
            if (now >= deadline) return false;
            timeout_ms = static_cast<int>(deadline - now);
        }
#endif
    }

    bool transfer(void* data, std::size_t length, int timeout_ms, bool writing) {
        const auto started = now_ms();
        auto* bytes = static_cast<char*>(data);
        while (length != 0) {
            const auto elapsed = now_ms() - started;
            if (timeout_ms <= 0 || elapsed >= static_cast<unsigned>(timeout_ms) ||
                !wait(writing, timeout_ms - static_cast<int>(elapsed))) return false;
            const int count = static_cast<int>(std::min<std::size_t>(length, 32768));
            int flags = 0;
#ifdef MSG_NOSIGNAL
            if (writing) flags = MSG_NOSIGNAL;
#endif
            const auto transferred = writing ? ::send(socket_, bytes, count, flags) : ::recv(socket_, bytes, count, 0);
            if (transferred < 0 && would_wait()) continue;
            if (transferred <= 0) return false;
            bytes += transferred;
            length -= static_cast<std::size_t>(transferred);
        }
        return true;
    }
};

}  // namespace

std::unique_ptr<Transport> socket_transport() {
    return std::unique_ptr<Transport>(new (std::nothrow) HostTransport);
}

}  // namespace riftwii::netshare
#endif

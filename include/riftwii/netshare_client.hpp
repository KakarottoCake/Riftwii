// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <memory>

#include "riftwii/netshare.hpp"

namespace riftwii::netshare {

// One TCP connection. send/receive transfer exactly length bytes within
// timeout_ms, including partial socket transfers. False closes the exchange.
// Tests can provide scripted replies without a socket or a running server.
class Transport {
public:
    virtual ~Transport() = default;
    virtual bool connect(const std::string& host, std::uint16_t port, int timeout_ms,
                         std::string& error) = 0;
    virtual bool send(const void* data, std::size_t length, int timeout_ms) = 0;
    virtual bool receive(void* data, std::size_t length, int timeout_ms) = 0;
    virtual void close() = 0;
    virtual std::uint64_t now_ms() const = 0;  // Monotonic, not wall-clock time.
};

// Owns the protocol contexts, borrows the transport. Use each instance on
// one thread only. Up to four clients can be connected at once.
class Client final : public Share {
public:
    explicit Client(Transport& transport);
    ~Client() override;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    bool connect(const Address& address, std::string& error) override;
    bool list(const std::string& folder, std::vector<Entry>& out, std::string& error) override;
    bool stat(const std::string& path, Entry& out, std::string& error) override;
    bool read(const std::string& path, std::uint64_t offset, void* buffer,
              std::size_t length, std::string& error) override;
    void disconnect() override;

private:
    struct State;
    std::unique_ptr<State> state_;
};

#ifndef GEKKO
// POSIX sockets on Linux/MSYS2 and Winsock on native Windows.
std::unique_ptr<Transport> socket_transport();
#endif

}  // namespace riftwii::netshare

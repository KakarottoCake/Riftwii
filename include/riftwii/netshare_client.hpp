// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "riftwii/netshare.hpp"

namespace riftwii::netshare {

enum class ConnectFailure {
    None, AddressNotFound, Connection, LoginRefused, ShareNotFound,
    ShareAccessDenied, UnsupportedSecurity, Protocol, NfsPath,
    Signing,  // SMB signing's replies could not be checked (#715)
    RandomSource,  // the login's key exchange had no random numbers (#715)
};

// One TCP connection. send/receive transfer exactly length bytes within
// timeout_ms, including partial socket transfers. False closes the exchange.
// Tests can provide scripted replies without a socket or a running server.
class Transport {
public:
    virtual ~Transport() = default;
    virtual bool connect(const std::string& host, std::uint16_t port, int timeout_ms,
                         std::string& error) = 0;
    // The last failed connect, independent of its human-readable explanation.
    virtual ConnectFailure connect_failure() const { return ConnectFailure::Connection; }
    virtual bool send(const void* data, std::size_t length, int timeout_ms) = 0;
    virtual bool receive(void* data, std::size_t length, int timeout_ms) = 0;
    virtual void close() = 0;
    virtual std::uint64_t now_ms() const = 0;  // Monotonic, not wall-clock time.
    // Gives the connected socket up: close() no longer closes it, and its
    // number is returned (-1 when this transport has no socket to give).
    virtual std::int32_t release_socket() { return -1; }
    // `length` unpredictable bytes (the SMB login's random session key,
    // [MS-NLMP] 3.1.5.1.2). False when there is no good source: a login
    // whose server asks for key exchange then fails.
    virtual bool random_bytes(std::uint8_t* out, std::size_t length) {
        (void)out;
        (void)length;
        return false;
    }
};

// What the in-game runtime needs to go on reading one file over the
// connection once the loader is gone (runtime/rtnet.h): the socket, the
// protocol's IDs as the next request must carry them, and the file's
// handle on the server.
struct StreamHandle {
    Protocol protocol = Protocol::Smb2;
    std::int32_t socket = -1;
    std::uint64_t size = 0;
    // The file's version when it was opened for the game (Entry's): checked
    // against the loader's own stat with same_file before the hand-off.
    std::uint64_t write_time = 0;
    std::uint64_t change_time = 0;
    // The biggest READ the runtime may send: a multiple of 512, at most
    // 64 KiB, and for SMB no more than the server's MaxReadSize.
    std::uint32_t max_read = 0x10000;
    // SMB2
    std::uint64_t next_message_id = 0;
    std::uint64_t session_id = 0;
    std::uint32_t tree_id = 0;
    std::array<std::uint8_t, 16> file_id{};
    // SMB signing (#715): whether every request must be signed and every
    // reply checked, with this SMB 3.0 signing key ([MS-SMB2] 3.1.4.2,
    // AES-CMAC). hand_off refuses such a connection until the runtime
    // can sign; the fields are filled for that second part.
    bool signing = false;
    std::array<std::uint8_t, 16> signing_key{};
    // NFSv4.0
    std::uint32_t next_xid = 0;
    std::uint32_t uid = 0;
    std::uint32_t gid = 0;
    std::vector<std::uint8_t> file_handle;
};

inline bool same_file(const Entry& opened, const StreamHandle& now) {
    return same_file(opened, now.size, now.write_time, now.change_time);
}

// Owns the protocol contexts, borrows the transport. Use each instance on
// one thread only. Up to four clients can be connected at once.
class Client final : public Share {
public:
    explicit Client(Transport& transport);
    ~Client() override;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    bool connect(const Address& address, std::string& error) override;
    // Retained through disconnect; reset on every connect attempt.
    ConnectFailure connect_failure() const { return connect_failure_; }
    bool list(const std::string& folder, std::vector<Entry>& out, std::string& error) override;
    bool stat(const std::string& path, Entry& out, std::string& error) override;
    bool read(const std::string& path, std::uint64_t offset, void* buffer,
              std::size_t length, std::string& error) override;
    void disconnect() override;
    bool signing_failed() const override;
    // Whether this connection signs its requests (SMB signing, #715): the
    // loader's session, which a launch must not hand over unsigned.
    bool signing_active() const;
    // Whether the last connect's login signed, also when that connection
    // has failed or been closed since (a share the server then denied, say).
    bool signed_session() const;
    // Whether the next connection of the same Play must sign (#751): the
    // last one did, or one of the signing checks stopped it
    // (signing_failed). Not for a server that only wanted encryption, nor
    // for a guest login the server refused: a guest has no key to sign with.
    bool next_must_sign() const;

    // Opens `relative` for the runtime and gives the connection up to it:
    // the file stays open on the server, the socket is no longer this
    // client's, and the client is disconnected. On false, a refusal from
    // the server (no such file, a folder) leaves the client connected,
    // while a transport failure (a timeout, a dropped connection) has
    // closed it: later calls then fail with "the share is disconnected".
    bool hand_off(const std::string& relative, StreamHandle& out, std::string& error);

private:
    struct State;
    std::unique_ptr<State> state_;
    ConnectFailure connect_failure_ = ConnectFailure::None;
};

#ifndef GEKKO
// POSIX sockets on Linux/MSYS2 and Winsock on native Windows.
std::unique_ptr<Transport> socket_transport();
#endif

}  // namespace riftwii::netshare

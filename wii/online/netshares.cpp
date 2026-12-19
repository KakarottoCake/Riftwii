// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "netshares.hpp"

#include "entropy.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "textfile.hpp"
#include "riftwii/checkedalloc.hpp"

#include <ogc/lwp_watchdog.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <new>
#include <sys/stat.h>

namespace riftwii::wii {
namespace {

std::atomic<bool> g_scanning{false};
std::vector<netshare::Game> g_games;
std::string g_error;
netshare::Address g_test_address;
ShareTestResult g_test_result;

class ShareSocket final : public netshare::Transport {
public:
    bool connect(const std::string& host, std::uint16_t port, int timeout_ms, std::string& error) override {
        NetServer server;
        connect_failure_ = netshare::ConnectFailure::AddressNotFound;
        if (!ResolveServer(host, port, server, error)) return false;
        connect_failure_ = netshare::ConnectFailure::Connection;
        if (!socket_.connect(server, timeout_ms, error)) return false;
        connect_failure_ = netshare::ConnectFailure::None;
        return true;
    }

    netshare::ConnectFailure connect_failure() const override { return connect_failure_; }

    // One deadline for the whole send, as for a receive: each partial send
    // waits only for what is left of it.
    bool send(const void* data, std::size_t length, int timeout_ms) override {
        const auto started = now_ms();
        const auto* source = static_cast<const std::uint8_t*>(data);
        while (length != 0) {
            const auto elapsed = now_ms() - started;
            if (NetCancelRequested() || timeout_ms <= 0 || elapsed >= static_cast<unsigned>(timeout_ms)) return false;
            socket_.set_receive_timeout(timeout_ms - static_cast<int>(elapsed));
            std::size_t sent = 0;
            if (!socket_.send_some(source, length, sent) || sent == 0) return false;
            source += sent;
            length -= sent;
        }
        return true;
    }

    bool receive(void* data, std::size_t length, int timeout_ms) override {
        const auto started = now_ms();
        auto* destination = static_cast<std::uint8_t*>(data);
        while (length != 0) {
            const auto elapsed = now_ms() - started;
            if (NetCancelRequested() || timeout_ms <= 0 || elapsed >= static_cast<unsigned>(timeout_ms)) return false;
            socket_.set_receive_timeout(timeout_ms - static_cast<int>(elapsed));
            std::size_t got = 0;
            if (!socket_.receive_some(destination, length, got) || got == 0) return false;
            destination += got;
            length -= got;
        }
        return true;
    }

    void close() override { socket_.close(); }
    std::int32_t release_socket() override { return socket_.release(); }
    std::uint64_t now_ms() const override { return ticks_to_millisecs(gettime()); }
    // The TLS pool: the Wii has no random source of its own. When it is
    // not seeded the login fails with its "no random numbers" error
    // rather than send a key someone could guess. No more than the key
    // exchange asks for. Each take renews the card's seed file
    // (entropy.hpp has no way to take bytes without that write), once per
    // SMB login.
    bool random_bytes(std::uint8_t* out, std::size_t length) override {
        if (!EntropySeeded()) {
            logf("SMB login: only the clock, the console's ID and its nickname are behind the random "
                 "numbers: the card has no marked seed file (none, an old one, or one made from those "
                 "alone), and no saved network connection or paired Wii Remote could be read (or there "
                 "was no memory or CONF_Init failed), so the key exchange is refused\n");
            return false;
        }
        EntropyTake(out, length);
        return true;
    }

private:
    SocketTransport socket_;
    netshare::ConnectFailure connect_failure_ = netshare::ConnectFailure::None;
};

void share_log(const std::string& message, void*) {
    logf("Network shares: %s\n", message.c_str());
}

// `source`, when given, names the file that was read, or stays nullptr when
// neither shares.txt nor its backup is there (true, with no text).
bool read_settings(std::string& text, std::string& error, const char** source = nullptr) {
    text.clear();
    if (source) *source = nullptr;
    const char* path = "sd:/riftwii/shares.txt";
    FILE* file = std::fopen(path, "rb");
    if (!file) {
        if (errno == ENOENT) {
            // Recover an interrupted save between the two FAT renames.
            path = "sd:/riftwii/shares.txt.bak";
            file = std::fopen(path, "rb");
            if (!file && errno == ENOENT) return true;
        }
        if (!file) {
            error = "shares.txt could not be opened";
            return false;
        }
    }
    if (source) *source = path;
    char bytes[1024];
    bool ok = true;
    for (;;) {
        const std::size_t count = std::fread(bytes, 1, sizeof(bytes), file);
        if (count > netshare::kMaxConfigBytes - text.size() || !try_append(text, bytes, count)) {
            error = "shares.txt exceeds 64 KiB or the available memory";
            ok = false;
            break;
        }
        if (count != sizeof(bytes)) {
            ok = std::ferror(file) == 0;
            if (!ok) error = "shares.txt could not be read";
            break;
        }
    }
    std::fclose(file);
    return ok;
}

void scan_shares() {
    g_games.clear();
    g_error.clear();
    std::string text;
    std::vector<netshare::Address> addresses;
    std::vector<netshare::ConfigError> errors;
    // One line per step before the first server is asked: a menu that
    // froze as the scan began (a tester, 2612-629, after Mario Kart Wii)
    // left no line to say whether the card, the list or the network held it.
    logf("Network shares: the scan started; reading the share list.\n");
    const char* source = nullptr;
    const bool read = read_settings(text, g_error, &source);
    if (read && source) {
        logf("Network shares: %s read (%u bytes).\n", source, static_cast<unsigned>(text.size()));
    } else if (read) {
        logf("Network shares: neither sd:/riftwii/shares.txt nor its backup is there.\n");
    }
    if (read && netshare::parse_config(text, addresses, errors, g_error)) {
        // Never log the text, including a malformed line: it can contain
        // a password even when the parser cannot recognize the address.
        text.clear();
        for (const auto& error : errors) {
            logf("Network shares: skipped shares.txt line %u (%s).\n",
                 static_cast<unsigned>(error.line), error.reason.c_str());
        }
        logf("Network shares: %u share(s) to scan; making sure the network is up.\n",
             static_cast<unsigned>(addresses.size()));
        if (!addresses.empty() && NetStart(g_error)) {
            ShareSocket transport;
            netshare::Client client(transport);
            for (const auto& address : addresses) {
                if (NetCancelRequested()) {
                    g_error = "the share scan was stopped";
                    break;
                }
                logf("Network shares: scanning %s.\n", address.label().c_str());
                std::vector<netshare::Game> games;
                std::string error;
                const bool scanned = client.connect(address, error) &&
                    netshare::discover(client, address, games, error, share_log, nullptr, NetCancelRequested);
                client.disconnect();
                if (!scanned) {
                    logf("Network shares: %s could not be scanned (%s).\n", address.label().c_str(), error.c_str());
                    if (g_error.empty()) g_error = error;
                    continue;
                }
                if (games.size() > netshare::kMaxGames - g_games.size() ||
                    !try_reserve(g_games, g_games.size() + games.size())) {
                    g_error = "the share game list exceeds its memory or 2048-game limit";
                    break;
                }
                for (auto& game : games) g_games.push_back(std::move(game));
            }
        }
    }
    if (!g_error.empty()) logf("Network shares: %s.\n", g_error.c_str());
    logf("Network shares: the scan found %u games.\n", static_cast<unsigned>(g_games.size()));
    g_scanning.store(false, std::memory_order_release);
}

void test_share() {
    g_test_result = {};
    std::string error;
    if (!NetStart(error, true)) {
        g_test_result.failure = ShareTestFailure::Network;
    } else {
        ShareSocket transport;
        netshare::Client client(transport);
        if (!client.connect(g_test_address, error)) {
            switch (client.connect_failure()) {
                case netshare::ConnectFailure::AddressNotFound:
                case netshare::ConnectFailure::Connection:
                    g_test_result.failure = ShareTestFailure::Network;
                    break;
                case netshare::ConnectFailure::LoginRefused:
                    g_test_result.failure = ShareTestFailure::Login;
                    break;
                case netshare::ConnectFailure::ShareNotFound:
                    g_test_result.failure = ShareTestFailure::Share;
                    break;
                case netshare::ConnectFailure::ShareAccessDenied:
                    g_test_result.failure = ShareTestFailure::AccessDenied;
                    break;
                case netshare::ConnectFailure::NfsPath:
                    g_test_result.failure = ShareTestFailure::Folder;
                    break;
                case netshare::ConnectFailure::UnsupportedSecurity:
                    g_test_result.failure = ShareTestFailure::Other;
                    break;
                case netshare::ConnectFailure::Signing:
                    g_test_result.failure = ShareTestFailure::Signing;
                    break;
                case netshare::ConnectFailure::RandomSource:
                    g_test_result.failure = ShareTestFailure::Random;
                    break;
                default:
                    g_test_result.failure = ShareTestFailure::Protocol;
                    break;
            }
        } else {
            std::vector<netshare::Game> games;
            if (netshare::discover(client, g_test_address, games, error, share_log, nullptr, NetCancelRequested)) {
                g_test_result.games = games.size();
            } else {
                // A reply that failed its signature is not a folder the
                // player can fix.
                g_test_result.failure = client.signing_failed() ? ShareTestFailure::Signing
                                                                : ShareTestFailure::Folder;
            }
        }
        client.disconnect();
    }
    if (!error.empty()) {
        logf("Network shares: the connection test for %s failed (%s).\n",
             g_test_address.label().c_str(), error.c_str());
    } else {
        logf("Network shares: the connection test for %s found %u games.\n",
             g_test_address.label().c_str(), static_cast<unsigned>(g_test_result.games));
    }
    g_test_address = {};
}

}  // namespace

bool LoadNetShareSettings(std::string& text, std::string& error) {
    error.clear();
    return read_settings(text, error);
}

bool SaveNetShareSettings(const std::string& text, std::string& error) {
    error.clear();
    if (text.size() > netshare::kMaxConfigBytes) {
        error = "shares.txt exceeds 64 KiB. Make room in the file on a computer.";
        return false;
    }
    mkdir("sd:/riftwii", 0777);
    const bool ok = ReplaceWholeFile("sd:/riftwii/shares.txt", text.data(), text.size());
    if (!ok) {
        error = "Could not save shares.txt. Check that the SD card has room and can be written.";
    }
    return ok;
}

bool StartNetShareTest(const netshare::Address& address) {
    if (NetBackgroundBusy()) return false;
    NetWaitForBackground();
    g_test_address = address;
    if (NetRunInBackground(test_share, true, false)) return true;
    g_test_address = {};
    return false;
}

ShareTestResult NetShareTestResult() {
    NetWaitForBackground();
    return g_test_result;
}

bool StartNetShareScan() {
    if (NetBackgroundBusy() || g_scanning.exchange(true, std::memory_order_acq_rel)) return false;
    if (!NetRunInBackground(scan_shares, true, false)) {
        g_scanning.store(false, std::memory_order_release);
        return false;
    }
    return true;
}

bool NetSharesBusy() { return g_scanning.load(std::memory_order_acquire); }

const std::vector<netshare::Game>& NetShareGames() {
    NetWaitForBackground();
    return g_games;
}

const std::string& NetShareError() {
    NetWaitForBackground();
    return g_error;
}

void TakeNetShareGames(std::vector<netshare::Game>& out, std::string& error) {
    NetWaitForBackground();
    out = std::move(g_games);
    error = g_error;
}

std::unique_ptr<netshare::Transport> NetShareTransport() {
    return std::unique_ptr<netshare::Transport>(new (std::nothrow) ShareSocket);
}

}  // namespace riftwii::wii

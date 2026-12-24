// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netshare_client.hpp"

#include "riftwii/byteorder.hpp"
#include "riftwii/checkedalloc.hpp"
#include "netshare_vendor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

namespace riftwii::netshare {
namespace {

constexpr int kTimeoutMs = 10000;
// The whole of a list() or read(), however steadily small answers come. A
// read gets more time by its size: 256 KiB every ten seconds is a twentieth
// of what the slowest Wi-Fi a game could start over gives.
constexpr std::uint64_t kListLimitMs = 60000;
constexpr std::uint64_t kReadLimitMs = 20000;
constexpr std::uint64_t kReadBytesPerMs = 26;
constexpr std::size_t kReadBytes = 32768;
// The runtime's biggest READ (runtime/rtnet.h's RTNET_MAX_READ).
constexpr std::uint32_t kStreamReadBytes = 0x10000;
constexpr std::size_t kDirectoryBytes = 4096;
// Even an all-ASCII path needs two bytes per byte on the wire. Keep the
// public path cap below the configured CREATE/authentication buffer.
constexpr std::size_t kSmbPathBytes = kMaxPath;
static_assert(2 * (kSmbPathBytes + 1) + 132 <= USMB2_SIZE, "SMB path must fit CREATE");

std::uint16_t little16(const std::uint8_t* p) {
    return std::uint16_t(p[0]) | (std::uint16_t(p[1]) << 8);
}

std::uint32_t little32(const std::uint8_t* p) {
    return std::uint32_t(little16(p)) | (std::uint32_t(little16(p + 2)) << 16);
}

std::uint64_t little64(const std::uint8_t* p) {
    return std::uint64_t(little32(p)) | (std::uint64_t(little32(p + 4)) << 32);
}

void put_big32(std::uint8_t* p, std::uint32_t value) {
    p[0] = static_cast<std::uint8_t>(value >> 24);
    p[1] = static_cast<std::uint8_t>(value >> 16);
    p[2] = static_cast<std::uint8_t>(value >> 8);
    p[3] = static_cast<std::uint8_t>(value);
}

bool fits(std::size_t at, std::size_t count, std::size_t end) {
    return at <= end && count <= end - at;
}

bool utf16_name(const std::uint8_t* bytes, std::size_t length, std::string& name) {
    name.clear();
    if (length % 2) return false;
    for (std::size_t i = 0; i < length; i += 2) {
        std::uint32_t code = little16(bytes + i);
        if (code >= 0xd800 && code <= 0xdbff) {
            if (length - i < 4) return false;
            const std::uint32_t low = little16(bytes + i + 2);
            if (low < 0xdc00 || low > 0xdfff) return false;
            code = 0x10000 + ((code - 0xd800) << 10) + low - 0xdc00;
            i += 2;
        } else if (code >= 0xdc00 && code <= 0xdfff) {
            return false;
        }
        if (code < 0x80) {
            name += static_cast<char>(code);
        } else if (code < 0x800) {
            name += static_cast<char>(0xc0 | (code >> 6));
            name += static_cast<char>(0x80 | (code & 63));
        } else if (code < 0x10000) {
            name += static_cast<char>(0xe0 | (code >> 12));
            name += static_cast<char>(0x80 | ((code >> 6) & 63));
            name += static_cast<char>(0x80 | (code & 63));
        } else {
            name += static_cast<char>(0xf0 | (code >> 18));
            name += static_cast<char>(0x80 | ((code >> 12) & 63));
            name += static_cast<char>(0x80 | ((code >> 6) & 63));
            name += static_cast<char>(0x80 | (code & 63));
        }
        if (name.size() > 255) return false;
    }
    return true;
}

// A bounded frame is checked before upstream sees any bytes. Its socket
// reader assumes complete headers, contiguous command/data fields, and a
// small NTLM challenge. Keep those assumptions at this one boundary.
struct Exchange {
    explicit Exchange(Transport& connection) : transport(connection) {}
    Transport& transport;
    Protocol protocol = Protocol::Smb2;
    std::vector<std::uint8_t> frame;
    std::size_t position = 0;
    std::uint64_t started = 0;
    unsigned replies = 0;
    bool failed = false;
    bool transport_failed = false;
    std::uint16_t command = 0;
    std::uint64_t message = 0;
    std::uint32_t xid = 0;
    std::uint32_t requested = 0;
    std::uint32_t last_status = 0;
    std::uint16_t last_command = 0;

    // The call these exchanges belong to (CallLimit); no limit when 0.
    std::uint64_t call_started = 0;
    std::uint64_t call_limit_ms = 0;

    void begin() {
        started = transport.now_ms();
        replies = 0;
    }

    int remaining() const {
        const auto now = transport.now_ms();
        const auto elapsed = now - started;
        if (elapsed >= kTimeoutMs) return 0;
        const int left = kTimeoutMs - static_cast<int>(elapsed);
        if (call_limit_ms == 0) return left;
        const auto spent = now - call_started;
        if (spent >= call_limit_ms) return 0;
        return static_cast<int>(std::min<std::uint64_t>(static_cast<unsigned>(left), call_limit_ms - spent));
    }

    void close() {
        failed = true;
        transport.close();
    }

    bool send(const void* data, unsigned length) {
        if (failed) return false;
        if (remaining() == 0) {
            transport_failed = true;
            return false;
        }
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        if (protocol == Protocol::Smb2 && length >= 68 && std::memcmp(bytes + 4, "\xfeSMB", 4) == 0) {
            command = little16(bytes + 16);
            message = little64(bytes + 28);
            requested = command == 8 && length >= 76 ? little32(bytes + 72) : 0;
        } else if (protocol == Protocol::Nfs4 && length >= 8) {
            xid = be32(bytes + 4);
        }
        if (!transport.send(data, length, remaining())) {
            transport_failed = true;
            close();
            return false;
        }
        return true;
    }

    bool smb_frame() const {
        if (frame.size() < 68 || std::memcmp(frame.data() + 4, "\xfeSMB", 4) != 0 ||
            little16(frame.data() + 8) != 64 || little16(frame.data() + 16) != command ||
            little64(frame.data() + 28) != message || (little32(frame.data() + 20) & 1) == 0 ||
            little32(frame.data() + 24) != 0) return false;
        const std::uint32_t status = little32(frame.data() + 12);
        const auto body = frame.size() - 68;
        if (status == 0x103) return body <= USMB2_SIZE;  // Interim reply.
        if (status != 0 && status != 0xc0000016) return body <= USMB2_SIZE;
        const auto* data = frame.data() + 68;
        switch (command) {
        case 0:
            return body >= 64 && body <= USMB2_SIZE;
        case 1: {
            if (body < 8 || body > USMB2_SIZE) return false;
            const auto offset = little16(data + 4);
            const auto count = little16(data + 6);
            if (status == 0 && count == 0) return true;
            return offset >= 72 && fits(offset - 64, count, body) &&
                   (status != 0xc0000016 || count >= 48);
        }
        case 3:
            return body >= 16 && body <= USMB2_SIZE;
        case 5:
            return body >= 88 && body <= USMB2_SIZE;
        case 6:
            return body >= 60 && body <= USMB2_SIZE;
        case 8:
            return body >= 16 && data[2] == 80 && little32(data + 4) <= requested &&
                   little32(data + 4) <= body - 16;
        case 14:
            return body >= 8 && little16(data + 2) == 72 &&
                   little32(data + 4) <= kDirectoryBytes && little32(data + 4) == body - 8;
        default:
            return false;
        }
    }

    bool nfs_attributes(std::size_t& at) const {
        const auto end = frame.size();
        if (!fits(at, 16, end) || be32(frame.data() + at) != 2 ||
            be32(frame.data() + at + 4) != 0x12 || be32(frame.data() + at + 8) != 0x200000 ||
            be32(frame.data() + at + 12) != 24 || !fits(at + 16, 24, end)) return false;
        at += 40;
        return true;
    }

    bool nfs_directory(std::size_t at) const {
        const auto end = frame.size();
        for (std::size_t count = 0; count <= kMaxEntries; ++count) {
            if (!fits(at, 8, end)) return false;
            const auto follows = be32(frame.data() + at);
            if (follows == 0) return be32(frame.data() + at + 4) <= 1 && at + 8 == end;
            if (follows != 1 || !fits(at, 16, end)) return false;
            const auto length = be32(frame.data() + at + 12);
            if (length == 0 || length > 255 || !fits(at + 16, (length + 3) & ~3u, end)) return false;
            const std::string name(reinterpret_cast<const char*>(frame.data() + at + 16), length);
            if (!valid_name(name)) return false;
            at += 16 + ((length + 3) & ~3u);
            if (!nfs_attributes(at)) return false;
        }
        return false;
    }

    bool nfs_frame() const {
        if (frame.size() < 40 || be32(frame.data() + 4) != xid || be32(frame.data() + 8) != 1 ||
            be32(frame.data() + 12) != 0 || be32(frame.data() + 16) != 0 ||
            be32(frame.data() + 20) != 0 || be32(frame.data() + 24) != 0 ||
            be32(frame.data() + 32) != 0) return false;
        const auto operations = be32(frame.data() + 36);
        if (operations == 0 || operations > kMaxDepth + 4) return false;
        std::size_t at = 40;
        for (std::uint32_t i = 0; i < operations; ++i) {
            if (!fits(at, 8, frame.size())) return false;
            const auto operation = be32(frame.data() + at);
            const auto status = be32(frame.data() + at + 4);
            at += 8;
            if (status != 0) return i + 1 == operations && be32(frame.data() + 28) == status;
            switch (operation) {
            case 15:  // LOOKUP
            case 22:  // PUTFH
            case 24:  // PUTROOTFH
                break;
            case 10: {  // GETFH
                if (!fits(at, 4, frame.size())) return false;
                const auto length = be32(frame.data() + at);
                if (length == 0 || length > UNFS4_MAX_FH ||
                    !fits(at + 4, (length + 3) & ~3u, frame.size())) return false;
                at += 4 + ((length + 3) & ~3u);
                break;
            }
            case 9:  // GETATTR
                if (!nfs_attributes(at)) return false;
                break;
            case 25: {  // READ
                if (i + 1 != operations || !fits(at, 8, frame.size())) return false;
                const auto length = be32(frame.data() + at + 4);
                if (be32(frame.data() + at) > 1 || length > kReadBytes ||
                    !fits(at + 8, (length + 3) & ~3u, frame.size())) return false;
                at += 8 + ((length + 3) & ~3u);
                break;
            }
            case 26:  // READDIR: cookie verifier, then linked entries.
                return i + 1 == operations && fits(at, 8, frame.size()) && nfs_directory(at + 8);
            default:
                return false;
            }
        }
        return at == frame.size() && be32(frame.data() + 28) == 0;
    }

    bool load() {
        if (failed) return false;
        if (remaining() == 0) {
            transport_failed = true;
            return false;
        }
        if (++replies > 32) return false;
        std::uint8_t mark[4];
        if (!transport.receive(mark, sizeof(mark), remaining())) {
            transport_failed = true;
            return false;
        }
        std::uint32_t length = be32(mark);
        if (protocol == Protocol::Nfs4) {
            if ((length & 0x80000000) == 0) return false;
            length &= 0x7fffffff;
        }
        if (length < 36 || length > kReadBytes + kDirectoryBytes || !try_resize(frame, length + 4)) return false;
        std::memcpy(frame.data(), mark, 4);
        if (remaining() == 0 || !transport.receive(frame.data() + 4, length, remaining())) {
            transport_failed = true;
            return false;
        }
        position = 0;
        if (protocol == Protocol::Nfs4) {
            if (!nfs_frame()) return false;
            last_status = be32(frame.data() + 28);
            return true;
        }
        if (!smb_frame()) return false;
        last_status = little32(frame.data() + 12);
        last_command = little16(frame.data() + 16);
        return true;
    }

    int receive(void* buffer, unsigned length) {
        if (length == 0) return 0;
        if (position == frame.size() && !load()) close();
        if (failed || !fits(position, length, frame.size())) {
            close();
            // Upstream's SMB reader does not check read() before deriving
            // its unsigned body length. A complete error header avoids an
            // underflow and ends the call, even on a timeout or broken frame.
            std::memset(buffer, 0, length);
            if (protocol == Protocol::Smb2 && length == 68) {
                auto* bytes = static_cast<std::uint8_t*>(buffer);
                put_big32(bytes, 64);
                bytes[12] = 0x0c;
                bytes[13] = 0x02;
                bytes[15] = 0xc0;
                return static_cast<int>(length);
            }
            return -1;
        }
        std::memcpy(buffer, frame.data() + position, length);
        position += length;
        return static_cast<int>(length);
    }
};

// One limit over all the exchanges of a call, for as long as it lasts.
struct CallLimit {
    CallLimit(Exchange& e, std::uint64_t limit_ms) : exchange(e) {
        exchange.call_started = exchange.transport.now_ms();
        exchange.call_limit_ms = limit_ms;
    }
    ~CallLimit() { exchange.call_limit_ms = 0; }
    CallLimit(const CallLimit&) = delete;
    CallLimit& operator=(const CallLimit&) = delete;
    Exchange& exchange;
};

std::array<std::atomic<Exchange*>, 4> exchanges{};

Exchange* exchange_of(int fd) {
    if (fd < 0 || static_cast<std::size_t>(fd) >= exchanges.size()) return nullptr;
    return exchanges[fd].load(std::memory_order_acquire);
}

bool append_entry(std::vector<Entry>& entries, Entry entry, std::string& error) {
    if (!valid_name(entry.name)) {
        error = "the server returned an unsafe file name";
        return false;
    }
    if (entries.size() == kMaxEntries || !try_push_back(entries, std::move(entry))) {
        error = "the folder exceeds its memory or 4096-entry limit";
        return false;
    }
    return true;
}

}  // namespace

struct Client::State {
    explicit State(Transport& transport) : exchange(transport) {}
    Exchange exchange;
    Address address;
    usmb2_context* smb = nullptr;
    unfs4_context* nfs = nullptr;
    int descriptor = -1;
    // The biggest READ the server takes: SMB's MaxReadSize from its
    // NEGOTIATE reply, capped at what this client and the runtime ask for.
    // NFS has no such limit to learn (a server may answer short instead).
    std::uint32_t max_read = kStreamReadBytes;

    bool path(const std::string& relative, std::string& full, std::string& error) const {
        if (descriptor < 0 || exchange.failed) {
            error = "the share is disconnected";
            return false;
        }
        if (!valid_path(relative)) {
            error = "invalid relative share path";
            return false;
        }
        full = relative;
        if (smb && !address.folder.empty()) {
            full = address.folder + (relative.empty() ? "" : "/" + relative);
        }
        if (!valid_path(full) || (smb && full.size() > kSmbPathBytes)) {
            error = "the path exceeds the share client's path limit or is not UTF-8";
            return false;
        }
        if (smb) std::replace(full.begin(), full.end(), '/', '\\');
        return true;
    }
};

Client::Client(Transport& transport) : state_(new (std::nothrow) State(transport)) {}
Client::~Client() { disconnect(); }

bool Client::connect(const Address& address, std::string& error) {
    disconnect();
    error.clear();
    connect_failure_ = ConnectFailure::Protocol;
    if (!state_) {
        error = "not enough memory for a share connection";
        return false;
    }
    // Address is public for the launch side. Validate even callers that did
    // not obtain it from parse_address; do not round-trip through a log URL.
    // The host must come back from the parser unchanged ("server/extra"
    // parses, as host "server", but must not reach the transport).
    Address checked;
    const auto credentials_valid = [](const std::string& text) {
        return text.size() <= 31 && std::all_of(text.begin(), text.end(), [](unsigned char c) {
            return c >= 32 && c < 127;
        });
    };
    const bool smb = address.protocol == Protocol::Smb2;
    const bool nfs = address.protocol == Protocol::Nfs4;
    if ((!smb && !nfs) || !parse_address("smb://" + address.host + "/share", checked, error) ||
        checked.host != address.host || !checked.user.empty() ||
        !credentials_valid(address.user) || !credentials_valid(address.password) ||
        (!address.password.empty() && address.user.empty()) ||
        (smb && !valid_name(address.share)) ||
        (nfs && (!address.share.empty() || address.folder.empty() || !address.user.empty() || !address.password.empty())) ||
        !valid_path(address.folder)) {
        error = "invalid share settings";
        return false;
    }
    auto& state = *state_;
    state.address = address;
    // A refused SMB connection may have left a smaller (or zero) cap: each
    // connection starts again from the full size.
    state.max_read = kStreamReadBytes;
    state.exchange.protocol = address.protocol;
    state.exchange.failed = false;
    state.exchange.transport_failed = false;
    state.exchange.frame.clear();
    state.exchange.position = 0;
    state.exchange.last_status = 0;
    state.exchange.last_command = 0;
    for (std::size_t i = 0; i < exchanges.size(); ++i) {
        Exchange* empty = nullptr;
        if (exchanges[i].compare_exchange_strong(empty, &state.exchange, std::memory_order_acq_rel)) {
            state.descriptor = static_cast<int>(i);
            break;
        }
    }
    if (state.descriptor < 0) {
        error = "four share connections are already open";
        return false;
    }
    const auto port = address.protocol == Protocol::Smb2 ? 445 : 2049;
    if (!state.exchange.transport.connect(address.host, port, kTimeoutMs, error)) {
        connect_failure_ = state.exchange.transport.connect_failure();
        disconnect();
        return false;
    }
    state.exchange.begin();
    if (address.protocol == Protocol::Smb2) {
        const std::string unc = "\\\\" + address.host + "\\" + address.share;
        if (unc.size() > kSmbPathBytes || address.folder.size() > kSmbPathBytes ||
            !can_allocate(sizeof(usmb2_context))) {
            error = "the SMB share name or folder exceeds the client's limit";
            disconnect();
            return false;
        }
        std::uint32_t server_max_read = 0;
        state.smb = rift_smb_context(state.descriptor, address.user.c_str(), address.password.c_str(),
                                     &server_max_read);
        if (!state.smb || rift_smb_tree(state.smb, unc.c_str()) != 0) {
            const auto status = state.exchange.last_status;
            if (state.exchange.failed || state.exchange.transport_failed) {
                connect_failure_ = state.exchange.transport_failed
                    ? ConnectFailure::Connection : ConnectFailure::Protocol;
                error = "the SMB connection stopped answering or returned an invalid reply";
            } else if (status == 0xc00000cc) {
                connect_failure_ = ConnectFailure::ShareNotFound;
                error = "the SMB share name was not found on the server";
            } else if (state.exchange.last_command == 1 && status != 0 && status != 0xc0000016) {
                connect_failure_ = ConnectFailure::LoginRefused;
                error = "the SMB server refused the user name or password";
            } else if (state.exchange.last_command == 3 && status == 0xc0000022) {
                connect_failure_ = ConnectFailure::ShareAccessDenied;
                error = "the SMB server denied this user access to the share";
            } else {
                connect_failure_ = ConnectFailure::UnsupportedSecurity;
                error = "the SMB server refused the connection or requires unsupported security settings";
            }
            disconnect();
            return false;
        }
        // Whole 512-byte sectors: the runtime reads groups in sectors.
        state.max_read = std::min(server_max_read, kStreamReadBytes) & ~std::uint32_t{511};
        if (state.max_read == 0) {
            error = "the SMB server's largest read is smaller than one sector";
            disconnect();
            return false;
        }
    } else {
        if (can_allocate(sizeof(unfs4_context))) state.nfs = rift_nfs_context(state.descriptor);
        if (!state.nfs || unfs4_mount(state.nfs, address.folder.c_str()) != 0) {
            if (state.exchange.transport_failed) {
                connect_failure_ = ConnectFailure::Connection;
                error = "the NFS connection stopped answering";
            } else if (state.exchange.last_status != 0) {
                connect_failure_ = ConnectFailure::NfsPath;
                error = "the NFS server refused the export or folder";
            } else {
                error = "the NFS connection could not be set up or returned an invalid reply";
            }
            disconnect();
            return false;
        }
    }
    connect_failure_ = ConnectFailure::None;
    return true;
}

void Client::disconnect() {
    if (!state_) return;
    auto& state = *state_;
    if (state.descriptor >= 0) {
        state.exchange.close();
        exchanges[state.descriptor].store(nullptr, std::memory_order_release);
        state.descriptor = -1;
    }
    if (state.smb) {
        rift_wipe(state.smb, sizeof(*state.smb));
        std::free(state.smb);
        state.smb = nullptr;
    }
    std::free(state.nfs);
    state.nfs = nullptr;
    if (!state.address.password.empty()) rift_wipe(&state.address.password[0], state.address.password.size());
    state.address = {};
    std::vector<std::uint8_t>().swap(state.exchange.frame);
    state.exchange.position = 0;
}

bool Client::list(const std::string& folder, std::vector<Entry>& out, std::string& error) {
    out.clear();
    std::string path;
    if (!state_ || !state_->path(folder, path, error)) return false;
    auto& state = *state_;
    const CallLimit limit(state.exchange, kListLimitMs);
    state.exchange.begin();
    bool ok = true;
    if (state.smb) {
        auto* handle = usmb2_opendir(state.smb, path.c_str());
        if (!handle) {
            error = "the SMB folder could not be opened";
            return false;
        }
        std::uint8_t bytes[kDirectoryBytes];
        std::size_t pages = 0;
        for (;;) {
            // Reset the exchange deadline for each page, but cap all pages
            // as well: a server may keep returning dot entries or no data.
            state.exchange.begin();
            const int length = rift_smb_directory(state.smb, handle, bytes, sizeof(bytes));
            if (length == 0) break;
            if (length < 0 || ++pages > kMaxEntries || static_cast<std::size_t>(length) > sizeof(bytes)) {
                error = "the SMB folder reply failed or exceeded its limit";
                ok = false;
                break;
            }
            std::size_t at = 0;
            for (;;) {
                if (!fits(at, 64, length)) {
                    ok = false;
                    break;
                }
                const auto* entry = bytes + at;
                const auto next = little32(entry);
                const auto name_bytes = little32(entry + 60);
                const std::size_t record_bytes = next ? next : static_cast<std::size_t>(length) - at;
                if (record_bytes < 64 || !fits(at, record_bytes, length) || name_bytes > record_bytes - 64 ||
                    (next && (next % 8 != 0 || next == static_cast<std::size_t>(length) - at))) {
                    ok = false;
                    break;
                }
                Entry item;
                if (!utf16_name(entry + 64, name_bytes, item.name)) {
                    ok = false;
                    break;
                }
                item.size = little64(entry + 40);
                const auto attributes = little32(entry + 56);
                item.is_folder = (attributes & 0x10) != 0;
                if (item.name != "." && item.name != ".." && (attributes & 0x400) == 0 &&
                    !append_entry(out, std::move(item), error)) {
                    ok = false;
                    break;
                }
                if (next == 0) break;
                at += next;
            }
            if (!ok) break;
        }
        state.exchange.begin();
        const int closed = usmb2_closedir(state.smb, handle);
        std::free(handle);
        ok = ok && closed == 0;
    } else {
        auto* handle = unfs4_opendir(state.nfs, path.c_str());
        if (!handle) {
            error = "the NFS folder could not be opened";
            return false;
        }
        for (std::size_t count = 0;; ++count) {
            state.exchange.begin();
            const auto* entry = unfs4_readdir(state.nfs, handle);
            if (!entry) {
                ok = state.nfs->status == 0 && !state.exchange.failed;
                break;
            }
            if (count == kMaxEntries) {
                ok = false;
                break;
            }
            // NFS symlinks and special files are not game sources.
            if (entry->attr.type != NF4REG && entry->attr.type != NF4DIR) continue;
            Entry item{entry->name, entry->attr.size, entry->attr.type == NF4DIR};
            if (!append_entry(out, std::move(item), error)) {
                ok = false;
                break;
            }
        }
        unfs4_closedir(state.nfs, handle);
    }
    if (!ok || !validate_listing(out, error)) {
        if (error.empty()) error = "the server returned a broken or oversized folder listing";
        out.clear();
        return false;
    }
    error.clear();
    return true;
}

bool Client::stat(const std::string& relative, Entry& out, std::string& error) {
    out = {};
    std::string path;
    if (!state_ || !state_->path(relative, path, error)) return false;
    auto& state = *state_;
    state.exchange.begin();
    Entry entry;
    if (state.smb) {
        std::uint8_t attributes[56];
        if (usmb2_stat(state.smb, path.c_str(), attributes) != 0 || state.exchange.failed) {
            error = "the SMB file information could not be read";
            return false;
        }
        const auto flags = little32(attributes + 48);
        if (flags & 0x400) {
            error = "SMB links are not supported";
            return false;
        }
        entry.size = little64(attributes + 40);
        entry.is_folder = (flags & 0x10) != 0;
    } else {
        unfs4_attr attributes{};
        if (unfs4_stat(state.nfs, path.c_str(), &attributes) != 0 ||
            (attributes.type != NF4REG && attributes.type != NF4DIR)) {
            error = "the NFS file information could not be read as a file or folder";
            return false;
        }
        entry.size = attributes.size;
        entry.is_folder = attributes.type == NF4DIR;
    }
    const auto slash = relative.find_last_of('/');
    entry.name = slash == std::string::npos ? relative : relative.substr(slash + 1);
    out = std::move(entry);
    error.clear();
    return true;
}

bool Client::read(const std::string& relative, std::uint64_t offset, void* buffer,
                  std::size_t length, std::string& error) {
    std::string path;
    if (!state_ || !state_->path(relative, path, error)) return false;
    if ((length != 0 && buffer == nullptr) || length > std::numeric_limits<std::uint64_t>::max() - offset) {
        error = "invalid share read range";
        return false;
    }
    if (length == 0) {
        error.clear();
        return true;
    }
    auto& state = *state_;
    const CallLimit limit(state.exchange, kReadLimitMs + length / kReadBytesPerMs);
    state.exchange.begin();
    auto* handle = state.smb ? usmb2_open(state.smb, path.c_str(), 0) : unfs4_open(state.nfs, path.c_str(), 0);
    if (!handle) {
        error = "the share file could not be opened";
        return false;
    }
    bool ok = true;
    auto* destination = static_cast<std::uint8_t*>(buffer);
    while (length != 0) {
        const auto count = static_cast<int>(std::min({length, kReadBytes, std::size_t{state.max_read}}));
        state.exchange.begin();
        const auto got = state.smb ? usmb2_pread(state.smb, handle, destination, count, offset) :
                                     unfs4_pread(state.nfs, handle, destination, count, offset);
        // usmb2 returns a refused read's status in place of the byte count,
        // and a small status looks like one: only status 0 carries file data.
        const bool refused = state.smb && state.exchange.last_status != 0;
        if (got <= 0 || got > count || refused || state.exchange.failed) {
            ok = false;
            break;
        }
        offset += static_cast<unsigned>(got);
        destination += got;
        length -= static_cast<unsigned>(got);
    }
    if (state.smb) {
        state.exchange.begin();
        ok = usmb2_close(state.smb, handle) == 0 && ok;
    }
    std::free(handle);
    if (!ok) {
        error = "the share read failed, ended early or timed out";
        return false;
    }
    error.clear();
    return true;
}

bool Client::hand_off(const std::string& relative, StreamHandle& out, std::string& error) {
    out = StreamHandle{};
    std::string path;
    if (!state_ || !state_->path(relative, path, error)) return false;
    Entry entry;
    if (!stat(relative, entry, error)) return false;
    if (entry.is_folder) {
        error = "the share path is a folder";
        return false;
    }
    auto& state = *state_;
    state.exchange.begin();
    std::uint8_t* handle = state.smb ? usmb2_open(state.smb, path.c_str(), 0) : unfs4_open(state.nfs, path.c_str(), 0);
    if (!handle || state.exchange.failed) {
        std::free(handle);
        error = "the share file could not be opened";
        return false;
    }
    out.protocol = state.address.protocol;
    out.size = entry.size;
    out.max_read = state.max_read;
    if (state.smb) {
        // usmb2 counts message IDs itself and keeps the session ID as the
        // server sent it, little-endian bytes in a native word: read them
        // back as bytes so a big-endian Wii gets the same number.
        std::uint8_t session[8];
        std::memcpy(session, &state.smb->session_id, sizeof(session));
        out.next_message_id = state.smb->message_id;
        out.session_id = (std::uint64_t{le32(session + 4)} << 32) | le32(session);
        out.tree_id = state.smb->tree_id;  // made native by rift_smb_tree
        std::memcpy(out.file_id.data(), handle, out.file_id.size());
    } else {
        // unfs4 counts up before each call, so the next XID is one more;
        // its handle is an XDR opaque, a big-endian length and the bytes.
        const std::uint32_t length = be32(handle);
        if (length == 0 || length > UNFS4_MAX_FH) {
            std::free(handle);
            error = "the NFS server gave a file handle of an unusable size";
            return false;
        }
        out.next_xid = state.nfs->xid + 1u;
        out.uid = state.nfs->uid;
        out.gid = state.nfs->gid;
        out.file_handle.assign(handle + 4, handle + 4 + length);
    }
    out.socket = state.exchange.transport.release_socket();
    if (out.socket < 0) {
        if (state.smb) {
            state.exchange.begin();
            usmb2_close(state.smb, handle);
        }
        std::free(handle);
        out = StreamHandle{};
        error = "this connection cannot be handed to the game";
        return false;
    }
    std::free(handle);
    // The socket is the runtime's now: the client lets go of everything
    // else without a word to the server.
    disconnect();
    error.clear();
    return true;
}

}  // namespace riftwii::netshare

extern "C" int rift_share_read(int fd, void* buffer, unsigned length) {
    auto* exchange = riftwii::netshare::exchange_of(fd);
    return exchange ? exchange->receive(buffer, length) : -1;
}

extern "C" int rift_share_write(int fd, const void* buffer, unsigned length) {
    auto* exchange = riftwii::netshare::exchange_of(fd);
    if (!exchange) return -1;
    exchange->send(buffer, length);
    // SMB observes send failures through the synthetic error reply. Letting
    // upstream replace fd with -1 here would bypass that protected reader.
    return static_cast<int>(length);
}

extern "C" void rift_share_random(int fd, void* buffer, unsigned length) {
    auto* exchange = riftwii::netshare::exchange_of(fd);
    if (exchange) exchange->transport.random(buffer, length);
}

extern "C" int rift_share_close(int fd) {
    auto* exchange = riftwii::netshare::exchange_of(fd);
    if (exchange) exchange->close();
    return 0;
}

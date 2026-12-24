// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/netshare_client.hpp"

#include "riftwii/byteorder.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/smbsign.hpp"
#include "netshare_vendor.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <string>

namespace riftwii::netshare {
namespace {

constexpr int kTimeoutMs = 10000;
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

// SMB2 numbers ([MS-SMB2] 2.2.1, 2.2.3 to 2.2.6) the signing code reads.
constexpr std::size_t kSmbBody = 4 + 64;           // transport header, SMB2 header
constexpr std::uint16_t kSigningEnabled = 0x0001;  // SecurityMode
constexpr std::uint16_t kSigningRequired = 0x0002;
constexpr std::uint16_t kSessionGuest = 0x0001;    // SESSION_SETUP reply's SessionFlags
constexpr std::uint16_t kSessionNull = 0x0002;
constexpr std::uint16_t kSessionEncryptData = 0x0004;
constexpr std::uint16_t kDialect300 = 0x0300;      // NEGOTIATE reply's DialectRevision
constexpr std::uint16_t kDialect302 = 0x0302;
constexpr std::uint32_t kStatusPending = 0x103;
constexpr std::uint32_t kStatusLogonFailure = 0xc000006d;

// Why a connection stopped over SMB signing (#715), for a clear message.
// BadDialect and Encryption are about what the server asks for, not about
// a reply that failed its check.
enum class SigningFailure {
    None, GuestLogin, BadSignature, Unsigned, UnsignedError, NoRandom, BadDialect, Encryption, NoSessionKey,
    GuestFlagDowngrade,
};

std::string signing_message(SigningFailure failure, std::uint32_t status) {
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%08x", static_cast<unsigned>(status));
    switch (failure) {
    case SigningFailure::GuestLogin:
        return "the SMB server requires signing, which a guest or anonymous login cannot do: "
               "enter a user name and password for the share";
    case SigningFailure::BadSignature:
        return "an SMB reply failed its signature check (SMB signing), so the connection was closed";
    case SigningFailure::Unsigned:
        return "the SMB server requires signing but sent a reply without a signature";
    case SigningFailure::UnsignedError:
        return std::string("the SMB server sent an unsigned error reply (status ") + hex +
               ") on a signed session, so the connection was closed";
    case SigningFailure::NoRandom:
        return "there were no random numbers for the SMB login's key exchange";
    case SigningFailure::BadDialect:
        return "the SMB server requires signing with a dialect other than SMB 3.0 or 3.0.2, "
               "which RiftWii cannot do";
    case SigningFailure::Encryption:
        return "the SMB server requires encryption, which RiftWii doesn't support";
    case SigningFailure::GuestFlagDowngrade:
        return "the SMB server marked a login with a user name as guest, which would switch signing off "
               "although it requires signing";
    case SigningFailure::NoSessionKey:
        return "the SMB server requires signing but its login gave no session key to sign with";
    default:
        return "";
    }
}

// Whether the failure is the server asking for something unsupported,
// rather than a reply failing its check.
bool signing_is_unsupported(SigningFailure failure) {
    return failure == SigningFailure::GuestLogin || failure == SigningFailure::BadDialect ||
           failure == SigningFailure::Encryption;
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
    // SMB signing ([MS-SMB2] 3.2.4.1.1 and 3.2.5.1.3). A request is
    // collected whole here before it is sent, as it must be signed whole.
    std::vector<std::uint8_t> outgoing;
    bool server_requires_signing = false;  // its NEGOTIATE reply's SecurityMode
    bool have_session_key = false;         // the NTLM login made one
    SmbKey session_key{};
    bool have_signing_key = false;         // the login succeeded, not as a guest
    SmbKey signing_key{};
    // Sign every request and accept only signed replies. Only when the
    // server requires it: a server that doesn't gets the same unsigned
    // exchange as before signing was added, and the Wii spends no time on
    // CMACs (a READ's reply is up to 32 KiB here, 64 KiB in the game).
    bool signing = false;
    // A login of this connection signed. Unlike `signing`, kept through
    // disconnect, whatever ended the connection.
    bool signed_session = false;
    // The connection was refused only because the server encrypts, and it
    // had not asked for signing. Kept through disconnect too.
    bool encryption_only = false;
    // A guest or anonymous login to a server that requires signing: there
    // is no key to sign with. Samba lets such a session on unsigned, so it
    // goes on; a refusal later in the connection is put down to signing.
    bool guest_without_signing = false;
    // The login sent a user name (not a guest login on purpose): a final
    // reply that calls it guest cannot then turn signing off.
    bool credentialed = false;
    SigningFailure signing_failure = SigningFailure::None;
    // The NTLM flags offered in this login's NEGOTIATE (what the CHALLENGE
    // may agree to): KEY_EXCH is left out unless the server requires
    // signing, so a server cannot pick it for a session that is never
    // signed.
    std::uint32_t offered_flags = RIFT_NTLM_CLIENT_FLAGS;

    void reset_signing() {
        offered_flags = RIFT_NTLM_CLIENT_FLAGS;
        std::vector<std::uint8_t>().swap(outgoing);
        server_requires_signing = false;
        have_session_key = false;
        have_signing_key = false;
        signing = false;
        guest_without_signing = false;
        credentialed = false;
        signing_failure = SigningFailure::None;
        volatile std::uint8_t* keys[] = {session_key.data(), signing_key.data()};
        for (auto* key : keys) {
            for (std::size_t i = 0; i < 16; ++i) key[i] = 0;
        }
    }

    void begin() {
        started = transport.now_ms();
        replies = 0;
    }

    int remaining() const {
        const auto elapsed = transport.now_ms() - started;
        return elapsed >= kTimeoutMs ? 0 : kTimeoutMs - static_cast<int>(elapsed);
    }

    void close() {
        failed = true;
        transport.close();
    }

    // Upstream writes a request in one or more pieces. SMB's are gathered
    // until the transport header's length is complete, then sent whole.
    bool send(const void* data, unsigned length) {
        if (failed) return false;
        if (protocol != Protocol::Smb2) return transmit(data, length);
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        const std::size_t had = outgoing.size();
        if (!try_resize(outgoing, had + length)) {
            close();
            return false;
        }
        std::memcpy(outgoing.data() + had, bytes, length);
        if (outgoing.size() < 4) return true;
        const std::size_t whole = 4 + (be32(outgoing.data()) & 0xffffff);
        if (whole > 4 + 64 + USMB2_SIZE || outgoing.size() > whole) {
            close();
            return false;
        }
        if (outgoing.size() < whole) return true;
        if (outgoing.size() >= kSmbBody && std::memcmp(outgoing.data() + 4, "\xfeSMB", 4) == 0) {
            prepare_smb_request();
        }
        const bool sent = transmit(outgoing.data(), static_cast<unsigned>(outgoing.size()));
        outgoing.clear();
        return sent;
    }

    // Offers signing in NEGOTIATE and SESSION_SETUP (SecurityMode
    // SIGNING_ENABLED; upstream sends 0), asks NTLM for the flags that
    // give a session key, and signs the request once the session must be.
    void prepare_smb_request() {
        auto* frame_bytes = outgoing.data();
        const auto size = outgoing.size();
        const auto request_command = little16(frame_bytes + 16);
        if (request_command == 0 && size >= kSmbBody + 6) {
            frame_bytes[kSmbBody + 4] = static_cast<std::uint8_t>(kSigningEnabled);
        } else if (request_command == 1 && size >= kSmbBody + 24) {
            frame_bytes[kSmbBody + 3] = static_cast<std::uint8_t>(kSigningEnabled);
            // NTLMSSP NEGOTIATE ([MS-NLMP] 2.2.1.1) at the buffer offset
            // upstream uses (0x58 from the SMB2 header): its flags at 12.
            auto* blob = frame_bytes + 4 + 0x58;
            if (size >= 4 + 0x58 + 16 && std::memcmp(blob, "NTLMSSP\0", 8) == 0 && little32(blob + 8) == 1) {
                offered_flags = RIFT_NTLM_CLIENT_FLAGS;
                // Key exchange only where the session will be signed: an
                // optional-signing session is never signed here, and the
                // 16 bytes of exchanged key could push an AUTHENTICATE
                // that fits over the size limit.
                if (!server_requires_signing) offered_flags &= ~RIFT_NTLM_KEY_EXCH;
                const std::uint32_t flags = little32(blob + 12) | offered_flags;
                for (int i = 0; i < 4; ++i) blob[12 + i] = static_cast<std::uint8_t>(flags >> (8 * i));
            }
        }
        if (signing) smb2_sign(frame_bytes + 4, size - 4, signing_key);
    }

    bool transmit(const void* data, unsigned length) {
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
        return smb_signature();
    }

    // Checks a reply's signature and follows the session's signing state
    // through NEGOTIATE and the end of SESSION_SETUP ([MS-SMB2] 3.2.5.2,
    // 3.2.5.3.1 and 3.2.5.1.3). False stops the exchange.
    bool smb_signature() {
        const auto* bytes = frame.data();
        const auto* message_bytes = bytes + 4;
        const auto message_length = frame.size() - 4;
        const bool is_signed = (little32(bytes + 20) & kSmb2FlagSigned) != 0;
        if (last_command == 0 && last_status == 0) {
            server_requires_signing = (little16(bytes + kSmbBody + 2) & kSigningRequired) != 0;
            // Only SMB 3.0 and 3.0.2 share the signing key derivation that
            // is implemented here: 2.x signs with HMAC-SHA256 and 3.1.1's
            // key depends on the pre-authentication hash. usmb2 offers
            // 3.0 only, so this is a guard against a server that answers
            // with another dialect.
            const auto dialect = little16(bytes + kSmbBody + 4);
            // The vendored NEGOTIATE offers 3.0 (0x0300) only, so 0x0302 is
            // accepted here only defensively: a 3.0.2-only server has no
            // common dialect with this client.
            if (server_requires_signing && dialect != kDialect300 && dialect != kDialect302) {
                signing_failure = SigningFailure::BadDialect;
                return false;
            }
            return true;
        }
        if (last_command == 1 && last_status == 0) {
            // The final SESSION_SETUP reply: the session exists now.
            const auto session_flags = little16(bytes + kSmbBody + 2);
            if ((session_flags & kSessionEncryptData) != 0) {
                // Everything after this would be encrypted ([MS-SMB2] 3.2.5.3.1).
                signing_failure = SigningFailure::Encryption;
                encryption_only = !server_requires_signing;
                return false;
            }
            const bool guest = (session_flags & (kSessionGuest | kSessionNull)) != 0;
            if (guest && have_session_key && credentialed && server_requires_signing) {
                // A login with a user name and a session key, a server that
                // requires signing, and a final reply that is not yet
                // verified saying "guest": that would turn signing off on
                // an unsigned reply's say-so. Refused, not trusted.
                signing_failure = SigningFailure::GuestFlagDowngrade;
                return false;
            }
            if (guest || !have_session_key) {
                // No key to sign with ([MS-SMB2] 3.2.5.3.1). Only a reply
                // that says guest or anonymous may go on unsigned; any
                // other login that got no key cannot be told from a
                // downgrade when the server requires signing.
                if (!guest && server_requires_signing) {
                    signing_failure = SigningFailure::NoSessionKey;
                    return false;
                }
                guest_without_signing = guest && server_requires_signing;
                return true;
            }
            signing_key = smb30_signing_key(session_key.data());
            have_signing_key = true;
            signing = server_requires_signing;
            if (signing) signed_session = true;
        }
        if (last_status == kStatusPending) return true;  // Interim replies are never signed.
        if (is_signed && have_signing_key) {
            if (!smb2_signature_valid(message_bytes, message_length, signing_key)) {
                signing_failure = SigningFailure::BadSignature;
                return false;
            }
            return true;
        }
        if (signing && !is_signed) {
            // An error reply needs no signature to be harmless, but a
            // signed session takes none unsigned: say which it was.
            signing_failure = last_status != 0 ? SigningFailure::UnsignedError : SigningFailure::Unsigned;
            return false;
        }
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

    // A failure that came from SMB signing says so instead of `error`.
    void explain_signing(std::string& error) const {
        if (exchange.signing_failure != SigningFailure::None) {
            error = signing_message(exchange.signing_failure, exchange.last_status);
        }
    }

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
    // The last attempt's signing failure is for that attempt only: clear
    // it before anything here can fail, settings included.
    state_->exchange.signing_failure = SigningFailure::None;
    state_->exchange.signed_session = false;
    state_->exchange.encryption_only = false;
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
    state.exchange.reset_signing();
    state.exchange.credentialed = address.protocol == Protocol::Smb2 && !address.user.empty();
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
            auto signing_failure = state.exchange.signing_failure;
            // A guest login that the server then refuses is put down to
            // signing only when the refusal looks like one (a refused
            // logon); a wrong share name or any other status gets the
            // ordinary error below. ACCESS_DENIED at TREE_CONNECT stays a
            // share permission result: a server that allows unsigned
            // guests may still deny this one share.
            if (signing_failure == SigningFailure::None && state.exchange.guest_without_signing &&
                !state.exchange.transport_failed && status == kStatusLogonFailure) {
                signing_failure = SigningFailure::GuestLogin;
            }
            if (signing_failure != SigningFailure::None) {
                connect_failure_ = signing_is_unsupported(signing_failure) ? ConnectFailure::UnsupportedSecurity
                    : signing_failure == SigningFailure::NoRandom ? ConnectFailure::RandomSource
                    : ConnectFailure::Signing;
                error = signing_message(signing_failure, status);
            } else if (state.exchange.failed || state.exchange.transport_failed) {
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
                error = state.exchange.guest_without_signing
                    ? "the SMB server denied this guest access to the share: either the share's permissions "
                      "do not allow a guest, or the server requires signing, which a guest cannot do"
                    : "the SMB server denied this user access to the share";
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

bool Client::signing_active() const {
    return state_ && state_->exchange.signing;
}

bool Client::signed_session() const {
    return state_ && state_->exchange.signed_session;
}

bool Client::signing_failed() const {
    return state_ && state_->exchange.signing_failure != SigningFailure::None;
}

bool Client::next_must_sign() const {
    return signed_session() || (signing_failed() && !state_->exchange.encryption_only);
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
        std::memset(state.smb, 0, sizeof(*state.smb));
        std::free(state.smb);
        state.smb = nullptr;
    }
    std::free(state.nfs);
    state.nfs = nullptr;
    state.address = {};
    // The keys and the session's signing state go, but not why the last
    // connection stopped over signing: the caller asks after connect() or
    // discover() has already disconnected. The next connect clears it.
    const auto last_signing_failure = state.exchange.signing_failure;
    state.exchange.reset_signing();
    state.exchange.signing_failure = last_signing_failure;
    std::vector<std::uint8_t>().swap(state.exchange.frame);
    state.exchange.position = 0;
}

bool Client::list(const std::string& folder, std::vector<Entry>& out, std::string& error) {
    out.clear();
    std::string path;
    if (!state_ || !state_->path(folder, path, error)) return false;
    auto& state = *state_;
    state.exchange.begin();
    bool ok = true;
    if (state.smb) {
        auto* handle = usmb2_opendir(state.smb, path.c_str());
        if (!handle) {
            error = "the SMB folder could not be opened";
            state.explain_signing(error);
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
        state.explain_signing(error);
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
            state.explain_signing(error);
            return false;
        }
        const auto flags = little32(attributes + 48);
        if (flags & 0x400) {
            error = "SMB links are not supported";
            return false;
        }
        entry.size = little64(attributes + 40);
        entry.is_folder = (flags & 0x10) != 0;
        // The CREATE reply's LastWriteTime and ChangeTime: the file's
        // version, checked again before the game is given the file.
        entry.write_time = little64(attributes + 16);
        entry.change_time = little64(attributes + 24);
    } else {
        unfs4_attr attributes{};
        if (unfs4_stat(state.nfs, path.c_str(), &attributes) != 0 ||
            (attributes.type != NF4REG && attributes.type != NF4DIR)) {
            error = "the NFS file information could not be read as a file or folder";
            return false;
        }
        entry.size = attributes.size;
        entry.is_folder = attributes.type == NF4DIR;
        entry.write_time = static_cast<std::uint64_t>(attributes.mtime);  // time_modify's seconds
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
    state.exchange.begin();
    auto* handle = state.smb ? usmb2_open(state.smb, path.c_str(), 0) : unfs4_open(state.nfs, path.c_str(), 0);
    if (!handle) {
        error = "the share file could not be opened";
        state.explain_signing(error);
        return false;
    }
    bool ok = true;
    auto* destination = static_cast<std::uint8_t*>(buffer);
    while (length != 0) {
        const auto count = static_cast<int>(std::min({length, kReadBytes, std::size_t{state.max_read}}));
        state.exchange.begin();
        const auto got = state.smb ? usmb2_pread(state.smb, handle, destination, count, offset) :
                                     unfs4_pread(state.nfs, handle, destination, count, offset);
        if (got <= 0 || got > count || state.exchange.failed) {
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
        state.explain_signing(error);
        return false;
    }
    error.clear();
    return true;
}

bool Client::hand_off(const std::string& relative, StreamHandle& out, std::string& error) {
    out = StreamHandle{};
    std::string path;
    if (!state_ || !state_->path(relative, path, error)) return false;
    if (state_->smb && state_->exchange.signing) {
        // The in-game runtime does not sign its READs yet (#715's second
        // part), and the server would refuse them in the middle of the
        // game. Refuse here, at Play, before any further request goes out.
        error = "this SMB server requires signing, which playing a game from a share does not support yet";
        return false;
    }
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
        state.explain_signing(error);
        return false;
    }
    out.protocol = state.address.protocol;
    out.size = entry.size;
    out.write_time = entry.write_time;
    out.change_time = entry.change_time;
    out.max_read = state.max_read;
    // The version of the file the handle names (#751 review): the stat above
    // went by path, and another file may have taken the path since.
    if (state.smb) {
        // The handoff's own CREATE reply, still in usmb2's buffer: the same
        // fields stat() reads (size at 40, times at 16 and 24 from byte 8).
        const std::uint8_t* attributes = state.smb->buf + 8;
        out.size = little64(attributes + 40);
        out.write_time = little64(attributes + 16);
        out.change_time = little64(attributes + 24);
    } else {
        unfs4_attr attributes{};
        state.exchange.begin();
        if (rift_nfs_fstat(state.nfs, handle, &attributes) != 0 || state.exchange.failed ||
            attributes.type != NF4REG) {
            std::free(handle);
            out = StreamHandle{};
            error = "the NFS file information could not be read from the opened file";
            return false;
        }
        out.size = attributes.size;
        out.write_time = static_cast<std::uint64_t>(attributes.mtime);
        out.change_time = 0;
    }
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
        // Signing was refused above, so these stay unsigned for now; the
        // fields are for the runtime's signing, still to come (#715).
        out.signing = state.exchange.signing;
        if (out.signing) out.signing_key = state.exchange.signing_key;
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

extern "C" int rift_share_random(int fd, std::uint8_t* out, unsigned length) {
    auto* exchange = riftwii::netshare::exchange_of(fd);
    if (!exchange) return -1;
    if (exchange->transport.random_bytes(out, length)) return 0;
    exchange->signing_failure = riftwii::netshare::SigningFailure::NoRandom;
    return -1;
}

extern "C" std::uint32_t rift_share_offered_flags(int fd) {
    auto* exchange = riftwii::netshare::exchange_of(fd);
    return exchange ? exchange->offered_flags : 0;
}

extern "C" void rift_share_session_key(int fd, const std::uint8_t key[16]) {
    auto* exchange = riftwii::netshare::exchange_of(fd);
    if (!exchange) return;
    std::memcpy(exchange->session_key.data(), key, 16);
    exchange->have_session_key = true;
}

extern "C" int rift_share_close(int fd) {
    auto* exchange = riftwii::netshare::exchange_of(fd);
    if (exchange) exchange->close();
    return 0;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The meeting server's messages and the console's room client
// (include/riftwii/meet.hpp). The wire format follows docs/PROTOCOL.md of
// RiftWii/riftwii-meet; tests/meet_tests.cpp checks it against bytes made
// by that repository's own encoder.
#include "riftwii/meet.hpp"

#include <algorithm>
#include <cstring>

namespace riftwii::meet {
namespace {

constexpr std::uint8_t kVersion = 1;

bool code_char(char c) {
    for (const char* p = kCodeAlphabet; *p != '\0'; ++p) {
        if (*p == c) return true;
    }
    return false;
}

bool cookie_marked(const std::array<std::uint8_t, kCookieLen>& cookie) {
    return std::equal(kCookieMark.begin(), kCookieMark.end(), cookie.end() - kCookieMark.size());
}

bool valid_code(const Code& code) {
    for (char c : code) {
        if (!code_char(c)) return false;
    }
    return true;
}

// Newer in wrapping 16-bit order: int16(a - b) > 0.
bool newer_gen(std::uint16_t a, std::uint16_t b) {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(a - b)) > 0;
}

// Reads a payload front to back; any read past its end marks it bad.
class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t size) : data_(data), left_(size) {}
    bool ok() const { return ok_; }
    bool done() const { return ok_ && left_ == 0; }
    std::size_t remaining() const { return left_; }
    void bytes(void* out, std::size_t n) {
        if (!ok_ || left_ < n) {
            ok_ = false;
            std::memset(out, 0, n);
            return;
        }
        std::memcpy(out, data_, n);
        data_ += n;
        left_ -= n;
    }
    std::uint8_t u8() {
        std::uint8_t v = 0;
        bytes(&v, 1);
        return v;
    }
    std::uint16_t u16() {
        std::uint8_t b[2];
        bytes(b, 2);
        return static_cast<std::uint16_t>((b[0] << 8) | b[1]);
    }
    std::uint32_t u32() {
        std::uint8_t b[4];
        bytes(b, 4);
        return (static_cast<std::uint32_t>(b[0]) << 24) | (static_cast<std::uint32_t>(b[1]) << 16) |
               (static_cast<std::uint32_t>(b[2]) << 8) | b[3];
    }
    Addr addr() {
        Addr a;
        a.ip = u32();
        a.port = u16();
        return a;
    }
    // A peer entry. A local address without the same-NAT flag is refused,
    // as the server never sends one (it would point a console at a
    // stranger's LAN).
    PeerEntry peer() {
        PeerEntry e;
        e.id = u8();
        e.flags = u8();
        e.pub = addr();
        e.local = addr();
        bytes(e.pair.data(), e.pair.size());
        if ((e.flags & kPeerSameNat) == 0 && (e.local.ip != 0 || e.local.port != 0)) ok_ = false;
        return e;
    }

private:
    const std::uint8_t* data_;
    std::size_t left_;
    bool ok_ = true;
};

// Version 3's fields at the end of a message: there when exactly that much
// is left (any other length is refused, as nothing reads the rest).
void read_nonce(Reader& r, Message& m) {
    m.has_nonce = r.ok() && r.remaining() == kNonceLen;
    if (m.has_nonce) r.bytes(m.nonce.data(), m.nonce.size());
}
void read_tag(Reader& r, Message& m) {
    m.has_tag = r.ok() && r.remaining() == kTokenLen;
    if (m.has_tag) r.bytes(m.token.data(), m.token.size());
}

// Builds a payload after the 8-byte header.
class Writer {
public:
    Writer(Datagram& out, std::uint8_t kind) : out_(out) {
        out_.bytes[0] = 'R';
        out_.bytes[1] = 'W';
        out_.bytes[2] = 'B';
        out_.bytes[3] = 'A';
        out_.bytes[4] = kVersion;
        out_.bytes[5] = kind;
        out_.size = kHeaderBytes;
    }
    ~Writer() {
        const std::size_t payload = out_.size - kHeaderBytes;
        out_.bytes[6] = static_cast<std::uint8_t>(payload >> 8);
        out_.bytes[7] = static_cast<std::uint8_t>(payload);
    }
    void bytes(const void* data, std::size_t n) {
        std::memcpy(out_.bytes.data() + out_.size, data, n);
        out_.size += n;
    }
    void u8(std::uint8_t v) { bytes(&v, 1); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v >> 8));
        u8(static_cast<std::uint8_t>(v));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v >> 16));
        u16(static_cast<std::uint16_t>(v));
    }
    void addr(const Addr& a) {
        u32(a.ip);
        u16(a.port);
    }

private:
    Datagram& out_;
};

void write_request_tail(Writer& w, const RoomRequest& request) {
    w.u8(request.mode);
    w.bytes(request.game.data(), request.game.size());
    w.u8(request.disc_rev);
}

// The local address a console reports: only a private one with a port,
// else none (the server refuses anything else).
Addr reportable_local(const Addr& local) {
    if (local.port == 0 || !is_private_ipv4(local.ip)) return Addr{};
    return local;
}

}  // namespace

bool parse_room_code(const std::string& text, Code& out) {
    Code code{};
    std::size_t n = 0;
    for (char c : text) {
        // Dashes and spaces are for reading; a tab comes from a paste or a
        // keyboard that adds one.
        if (c == '-' || c == ' ' || c == '\t') continue;
        if (n == kCodeLen) return false;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (!code_char(c)) return false;
        code[n++] = c;
    }
    if (n != kCodeLen) return false;
    out = code;
    return true;
}

std::string format_room_code(const Code& code) {
    std::string text(code.data(), 4);
    text += '-';
    text.append(code.data() + 4, 4);
    return text;
}

bool is_private_ipv4(std::uint32_t ip) {
    const std::uint32_t a = ip >> 24;
    const std::uint32_t b = (ip >> 16) & 0xFFu;
    return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 169 && b == 254);
}

void write_path_slot(PathSlot& slot, const Addr& path) {
    slot.bytes[0] = static_cast<std::uint8_t>(path.ip >> 24);
    slot.bytes[1] = static_cast<std::uint8_t>(path.ip >> 16);
    slot.bytes[2] = static_cast<std::uint8_t>(path.ip >> 8);
    slot.bytes[3] = static_cast<std::uint8_t>(path.ip);
    slot.bytes[4] = static_cast<std::uint8_t>(path.port >> 8);
    slot.bytes[5] = static_cast<std::uint8_t>(path.port);
}

bool read_path_slot(const PathSlot& slot, Addr& path) {
    path.ip = (static_cast<std::uint32_t>(slot.bytes[0]) << 24) | (static_cast<std::uint32_t>(slot.bytes[1]) << 16) |
              (static_cast<std::uint32_t>(slot.bytes[2]) << 8) | slot.bytes[3];
    path.port = static_cast<std::uint16_t>((slot.bytes[4] << 8) | slot.bytes[5]);
    return path.ip != 0 || path.port != 0;
}

bool usable_public(const Addr& addr) {
    const std::uint32_t first = addr.ip >> 24;
    return addr.port != 0 && first != 0 && first != 127 && first < 224;
}

std::string log_ip(std::uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 0xFFu) + ".x.x";
}

bool decode(const std::uint8_t* data, std::size_t size, Message& out) {
    if (data == nullptr || size < kHeaderBytes || size > kMaxDatagram) return false;
    if (std::memcmp(data, "RWBA", 4) != 0 || data[4] != kVersion) return false;
    const std::size_t payload = (static_cast<std::size_t>(data[6]) << 8) | data[7];
    if (payload != size - kHeaderBytes) return false;

    Message m;
    m.kind = data[5];
    Reader r(data + kHeaderBytes, payload);
    bool code_checked = true;
    switch (m.kind) {
        case kChallenge:
            r.bytes(m.cookie.data(), m.cookie.size());
            break;
        case kCreated:
            r.bytes(m.code.data(), m.code.size());
            r.bytes(m.token.data(), m.token.size());
            m.member_id = r.u8();
            m.max_players = r.u8();
            m.timeout_s = r.u16();
            m.keepalive_s = r.u16();
            m.pub = r.addr();
            // Version 2 and up add the Create's nonce and the room's flags; a
            // version 1 server's reply ends here. Any other length is refused.
            if (r.ok() && r.remaining() == kNonceLen + 1) {
                m.has_nonce = true;
                r.bytes(m.nonce.data(), m.nonce.size());
                m.created_flags = r.u8();
                if ((m.created_flags & ~(kCreatePublic | kCreateTagged)) != 0) return false;
            }
            code_checked = false;
            break;
        case kJoined:
        case kRoom: {
            r.bytes(m.code.data(), m.code.size());
            if (m.kind == kJoined) {
                r.bytes(m.token.data(), m.token.size());
                m.member_id = r.u8();
                m.timeout_s = r.u16();
                m.keepalive_s = r.u16();
                m.pub = r.addr();
            }
            m.gen = r.u16();
            const std::uint8_t count = r.u8();
            if (count > kMaxPeers) return false;
            m.peer_count = count;
            for (std::uint8_t i = 0; i < count && r.ok(); ++i) m.peers[i] = r.peer();
            if (m.kind == kJoined) {
                read_nonce(r, m);
            } else {
                read_tag(r, m);
            }
            code_checked = false;
            break;
        }
        case kError:
            m.for_kind = r.u8();
            m.reason = r.u8();
            read_nonce(r, m);
            break;
        case kPeer:
            r.bytes(m.code.data(), m.code.size());
            m.gen = r.u16();
            m.peers[0] = r.peer();
            m.peer_count = 1;
            read_tag(r, m);
            code_checked = false;
            break;
        case kClosed:
            r.bytes(m.code.data(), m.code.size());
            m.reason = r.u8();
            read_tag(r, m);
            code_checked = false;
            break;
        case kPunch:
            r.bytes(m.code.data(), m.code.size());
            m.member_id = r.u8();
            m.punch_flags = r.u8();
            r.bytes(m.pair.data(), m.pair.size());
            r.bytes(m.nonce.data(), m.nonce.size());
            code_checked = false;
            break;
        default:
            return false;  // requests from consoles, and kinds this console never gets
    }
    if (!r.done()) return false;
    if (!code_checked && !valid_code(m.code)) return false;
    out = m;
    return true;
}

void encode_create(const std::array<std::uint8_t, kCookieLen>& cookie, const RoomRequest& request,
                   const std::array<std::uint8_t, kNonceLen>& nonce, bool tagged, Datagram& out) {
    Writer w(out, kCreate);
    w.bytes(cookie.data(), cookie.size());
    write_request_tail(w, request);
    w.u8(request.max_players);
    w.u32(request.pack_hash);
    w.addr(reportable_local(request.local));
    w.u8(static_cast<std::uint8_t>((request.is_public ? kCreatePublic : 0) | (tagged ? kCreateTagged : 0)));
    w.bytes(nonce.data(), nonce.size());
}

void encode_join(const std::array<std::uint8_t, kCookieLen>& cookie, const Code& code, const RoomRequest& request,
                 const std::array<std::uint8_t, kNonceLen>* nonce, Datagram& out) {
    Writer w(out, kJoin);
    w.bytes(cookie.data(), cookie.size());
    w.bytes(code.data(), code.size());
    write_request_tail(w, request);
    w.u32(request.pack_hash);
    w.addr(reportable_local(request.local));
    if (nonce != nullptr) w.bytes(nonce->data(), nonce->size());
}

void encode_member(std::uint8_t kind, const Code& code, const std::array<std::uint8_t, kTokenLen>& token,
                   std::uint8_t member_id, bool tagged, Datagram& out) {
    Writer w(out, kind);
    w.bytes(code.data(), code.size());
    w.bytes(token.data(), token.size());
    w.u8(member_id);
    if (tagged) w.u8(1);  // one byte more than any answer to a Keepalive that isn't valid
}

void encode_punch(const Code& code, std::uint8_t member_id, bool reply, const Secret& pair,
                  const std::array<std::uint8_t, 8>& nonce, Datagram& out) {
    Writer w(out, kPunch);
    w.bytes(code.data(), code.size());
    w.u8(member_id);
    w.u8(reply ? 1 : 0);
    w.bytes(pair.data(), pair.size());
    w.bytes(nonce.data(), nonce.size());
}

Client::Client(const Addr& server, const RoomRequest& request, const std::array<std::uint8_t, 8>& nonce)
    : server_(server), request_(request), nonce_(nonce) {}

void Client::create(std::uint32_t now_ms, Sink& sink) {
    asked_kind_ = kCreate;
    state_ = State::asking;
    cookie_ = {};
    tagged_ = false;
    asked_ms_ = now_ms;
    send_request(now_ms, sink);
}

void Client::join(const Code& code, std::uint32_t now_ms, Sink& sink) {
    asked_kind_ = kJoin;
    code_ = code;
    state_ = State::asking;
    cookie_ = {};
    tagged_ = false;
    asked_ms_ = now_ms;
    send_request(now_ms, sink);
}

void Client::send_request(std::uint32_t now_ms, Sink& sink) {
    Datagram d;
    if (asked_kind_ == kCreate) {
        encode_create(cookie_, request_, nonce_, tagged_, d);
    } else {
        encode_join(cookie_, code_, request_, tagged_ ? &nonce_ : nullptr, d);
    }
    sink.send(server_, d);
    last_sent_ms_ = now_ms;
}

void Client::fail(Failure why, std::uint8_t reason) {
    state_ = State::failed;
    failure_ = why;
    error_reason_ = reason;
}

void Client::receive(const std::uint8_t* data, std::size_t size, const Addr& from, std::uint32_t now_ms, Sink& sink) {
    Message m;
    if (!decode(data, size, m)) return;
    if (from != server_) {
        // Only members talk to us directly, and only with Punch. After the
        // room closed, a joiner still takes its host's (the reply can come
        // after the server's Closed); nothing else.
        const bool host_after_close = state_ == State::closed && member_id_ != 0 && m.member_id == 0;
        if (m.kind == kPunch && (state_ == State::in_room || host_after_close)) on_punch(m, from, now_ms, sink);
        return;
    }
    switch (m.kind) {
        case kChallenge:
            // Older servers' cookies have no mark. Once one with it came, one
            // without it is not this server's.
            if (state_ != State::asking || (tagged_ && !cookie_marked(m.cookie))) return;
            cookie_ = m.cookie;
            tagged_ = cookie_marked(m.cookie);
            send_request(now_ms, sink);
            return;
        case kCreated: {
            // Only the reply to this attempt's Create: an earlier attempt's
            // (same port, other nonce, maybe the other public flag) or a
            // version 1 server's (no nonce) is dropped, and this one waits.
            const int want_flags = (request_.is_public ? kCreatePublic : 0) | (tagged_ ? kCreateTagged : 0);
            if (!answered() || asked_kind_ != kCreate || m.member_id != 0) return;
            if (m.has_nonce && m.nonce == nonce_ && m.created_flags == want_flags) {
                enter_room(m, now_ms);
            } else if (dropped_created_ != 0xFF) {
                ++dropped_created_;
            }
            return;
        }
        case kJoined:
            if (answered() && asked_kind_ == kJoin && m.member_id != 0 && m.code == code_ && for_this_attempt(m))
                enter_room(m, now_ms);
            return;
        case kError:
            // The server refuses only a request that carried its cookie
            // (riftwii-meet answers any other with a Challenge), so an Error
            // before this attempt's Challenge is an earlier attempt's, late
            // on the same port: dropped. An older server's Error names no
            // attempt, so one that comes later still counts (PROTOCOL.md's
            // known limit).
            if (answered() && m.for_kind == asked_kind_ && for_this_attempt(m))
                fail(Failure::refused, m.reason);
            return;
        case kPeer:
            if (state_ == State::in_room && m.code == code_ && for_this_member(m)) {
                awaiting_answer_ = false;
                on_peer(m, now_ms);
            }
            return;
        case kRoom:
            if (state_ != State::in_room || m.code != code_ || !for_this_member(m)) return;
            closing_ = false;  // the room is there after all
            awaiting_answer_ = false;
            on_room(m, now_ms);
            return;
        case kClosed:
            if (state_ != State::in_room || m.code != code_ || !for_this_member(m) || closing_) return;
            closed_reason_ = m.reason;
            if (tagged_) {
                state_ = State::closed;
                return;
            }
            // An older server's says nothing only it knows, so the server is
            // asked whether the room is still there: it answers a Keepalive
            // for a live room with the room's list, and one for a closed room
            // with Closed again. tick() ends the room if no list comes.
            closing_ = true;
            closing_ms_ = now_ms;
            if (now_ms - last_keepalive_ms_ >= kCloseAskEveryMs) send_keepalive(now_ms, sink);
            return;
        default:
            return;
    }
}

void Client::send_keepalive(std::uint32_t now_ms, Sink& sink) {
    Datagram d;
    encode_member(kKeepalive, code_, token_, member_id_, tagged_, d);
    sink.send(server_, d);
    last_keepalive_ms_ = now_ms;
    if (!awaiting_answer_) awaiting_since_ms_ = now_ms;
    awaiting_answer_ = true;
}

void Client::enter_room(const Message& m, std::uint32_t now_ms) {
    state_ = State::in_room;
    code_ = m.code;
    token_ = m.token;
    member_id_ = m.member_id;
    public_ = m.pub;
    max_players_ = m.kind == kCreated ? m.max_players : 0;
    opened_path_count_ = 0;
    untracked_paths_ = 0;
    host_path_ = Addr{};
    if (table_ != nullptr) std::memset(table_, 0, kPathSlots * sizeof(PathSlot));
    // The server's interval, kept to something sane whatever it says.
    std::uint32_t every_s = m.keepalive_s;
    if (every_s == 0) every_s = 10;
    if (every_s < 2) every_s = 2;
    if (every_s > 60) every_s = 60;
    keepalive_ms_ = every_s * 1000u;
    last_keepalive_ms_ = now_ms;
    awaiting_answer_ = false;
    member_count_ = 0;
    gone_.reset();
    opened_.reset();
    punched_once_.reset();
    punched_twice_.reset();
    closing_ = false;
    lost_one_ = false;
    snap_gen_ = m.kind == kJoined ? m.gen : 0;
    max_gen_ = snap_gen_;
    for (std::uint8_t i = 0; i < m.peer_count; ++i) apply_entry(m.peers[i], now_ms);
}

Member* Client::find_mutable(std::uint8_t id) {
    for (std::size_t i = 0; i < member_count_; ++i) {
        if (members_[i].entry.id == id) return &members_[i];
    }
    return nullptr;
}

const Member* Client::find(std::uint8_t id) const {
    for (std::size_t i = 0; i < member_count_; ++i) {
        if (members_[i].entry.id == id) return &members_[i];
    }
    return nullptr;
}

std::size_t Client::unreachable_count() const {
    std::size_t n = 0;
    for (std::size_t i = 0; i < member_count_; ++i) {
        if (members_[i].gave_up && !members_[i].open) ++n;
    }
    return n;
}

void Client::remove_member(std::uint8_t id) {
    for (std::size_t i = 0; i < member_count_; ++i) {
        if (members_[i].entry.id != id) continue;
        if (!members_[i].open) lost_one_ = true;
        members_[i] = members_[member_count_ - 1];
        members_[member_count_ - 1] = Member{};
        --member_count_;
        return;
    }
}

// Whether this id may be punched for another kPunchForMs: kPunchWindows
// times in all, however often lists leave it out and name it again.
bool Client::take_punch_window(std::uint8_t id) {
    if (punched_twice_.test(id)) {
        if (punched_once_.test(id)) return false;
        punched_once_.set(id);
    } else if (punched_once_.test(id)) {
        punched_once_.reset(id);
        punched_twice_.set(id);
    } else {
        punched_once_.set(id);
    }
    static_assert(kPunchWindows == 3, "two bits per id count to three");
    return true;
}

void Client::apply_entry(const PeerEntry& in, std::uint32_t now_ms) {
    if (in.id == member_id_) return;
    // A joiner's host doesn't leave the room: the room closes with it.
    if (in.id == 0 && (in.flags & kPeerGone) != 0) return;
    if ((in.flags & kPeerGone) != 0) {
        // Final: ids are never reused in a room.
        gone_.set(in.id);
        remove_member(in.id);
        return;
    }
    if (gone_.test(in.id)) return;
    if (in.pair == Secret{}) return;  // a live entry always has its pair's secret
    // Never this Wii itself, nor an address nothing should be sent to. A
    // private or carrier-grade NAT address (100.64/10) is no public one:
    // only the same-NAT local hint below may be private.
    const std::uint32_t first = in.pub.ip >> 24, second = (in.pub.ip >> 16) & 0xFFu;
    const bool shared_cgn = first == 100 && second >= 64 && second <= 127;
    if (!usable_public(in.pub) || in.pub == public_ || is_private_ipv4(in.pub.ip) || shared_cgn) return;
    PeerEntry entry = in;
    // A member's local address is its own claim: punched only behind the
    // same public address, only if private and with a port. Never this
    // console's own socket; the same address with another port is a second
    // Dolphin on this computer.
    if ((entry.flags & kPeerSameNat) == 0 || !is_private_ipv4(entry.local.ip) || entry.local.port == 0 ||
        entry.local == request_.local)
        entry.local = Addr{};
    // An id's addresses and pair secret are the same for the room's whole
    // life (a console that comes back from another address gets a new id),
    // so the entry already here stays as it is.
    if (find(entry.id) != nullptr) return;
    if (member_count_ == kMaxPeers) return;
    Member& added = members_[member_count_++];
    added = Member{};
    added.entry = entry;
    added.punch_start_ms = now_ms;
    added.last_punch_ms = now_ms - kPunchEveryMs;  // the first Punch goes at the next tick
    added.gave_up = !take_punch_window(entry.id);
}

void Client::on_room(const Message& m, std::uint32_t now_ms) {
    if (newer_gen(snap_gen_, m.gen)) return;  // older than the last full list
    // Absence proves a member left only when no newer change was seen. Those
    // go first, so a full table has room for the list's new members.
    if (!newer_gen(max_gen_, m.gen)) {
        for (std::size_t i = member_count_; i-- > 0;) {
            bool listed = members_[i].entry.id == 0;  // a joiner's host is there as long as the room
            for (std::uint8_t k = 0; k < m.peer_count; ++k) listed = listed || m.peers[k].id == members_[i].entry.id;
            if (!listed) remove_member(members_[i].entry.id);
        }
    }
    for (std::uint8_t i = 0; i < m.peer_count; ++i) apply_entry(m.peers[i], now_ms);
    snap_gen_ = m.gen;
    if (newer_gen(m.gen, max_gen_)) max_gen_ = m.gen;
}

void Client::on_peer(const Message& m, std::uint32_t now_ms) {
    const PeerEntry& entry = m.peers[0];
    const bool gone = (entry.flags & kPeerGone) != 0;
    if (gone || newer_gen(m.gen, snap_gen_)) apply_entry(entry, now_ms);
    if (newer_gen(m.gen, max_gen_)) max_gen_ = m.gen;
}

void Client::on_punch(const Message& m, const Addr& from, std::uint32_t now_ms, Sink& sink) {
    if (m.code != code_) return;
    Member* member = find_mutable(m.member_id);
    if (member == nullptr || m.pair != member->entry.pair) return;
    const bool from_public = from == member->entry.pub;
    const bool from_local = member->entry.local.port != 0 && from == member->entry.local;
    if (!from_public && !from_local) return;
    const bool reply = (m.punch_flags & 1) != 0;
    if (reply) {
        if (m.nonce != nonce_) return;
    } else {
        Datagram d;
        encode_punch(code_, member_id_, true, member->entry.pair, m.nonce, d);
        sink.send(from, d);
    }
    if (!member->open) {
        member->open = true;
        member->gave_up = false;
        member->path = from;
        opened_.set(member->entry.id);
        last_open_ms_ = now_ms;
        keep_opened(OpenedPath{member->entry.id, from});
    }
}

// Kept for the room's whole life, whether or not the member is still in
// it, in the member's own slot (a member listed again after a list left it
// out takes its slot again). Without a table, only the host's.
void Client::keep_opened(const OpenedPath& path) {
    Addr before;
    if (table_ != nullptr) {
        if (!read_path_slot(table_[path.id], before)) ++opened_path_count_;
        write_path_slot(table_[path.id], path.path);
        return;
    }
    if (path.id != 0) {
        ++untracked_paths_;
        return;
    }
    if (host_path_ == Addr{}) ++opened_path_count_;
    host_path_ = path.path;
}

OpenedPath Client::opened_path(std::size_t i) const {
    if (table_ == nullptr) return i == 0 && opened_path_count_ != 0 ? OpenedPath{0, host_path_} : OpenedPath{};
    for (std::size_t id = 0; id < kPathSlots; ++id) {
        Addr path;
        if (read_path_slot(table_[id], path) && i-- == 0) return OpenedPath{static_cast<std::uint8_t>(id), path};
    }
    return OpenedPath{};
}

std::optional<Addr> Client::opened_path_of(std::uint8_t id) const {
    Addr path;
    if (table_ != nullptr) {
        if (read_path_slot(table_[id], path)) return path;
        return std::nullopt;
    }
    if (id == 0 && opened_path_count_ != 0) return host_path_;
    return std::nullopt;
}

bool Client::everyone_came_in(std::uint32_t now_ms) const {
    if (state_ != State::in_room || closing_ || opened_path_count_ == 0) return false;
    if (awaiting_answer_ && now_ms - awaiting_since_ms_ >= kAnswerMs) return false;
    for (std::size_t i = 0; i < member_count_; ++i) {
        if (!members_[i].open) return false;
    }
    // The second for one whose arrival was never heard of, only its leaving.
    return !lost_one_ && (gone_ & ~opened_).none();
}

void Client::punch_members(std::uint32_t now_ms, Sink& sink) {
    for (std::size_t i = 0; i < member_count_; ++i) {
        Member& member = members_[i];
        if (member.open || member.gave_up) continue;
        if (now_ms - member.punch_start_ms >= kPunchForMs) {
            member.gave_up = true;
            continue;
        }
        if (now_ms - member.last_punch_ms < kPunchEveryMs) continue;
        // The public address, and in turn the local one when allowed.
        Addr to = member.entry.pub;
        if (member.entry.local.port != 0 && (member.next_target & 1) != 0) to = member.entry.local;
        ++member.next_target;
        Datagram d;
        encode_punch(code_, member_id_, false, member.entry.pair, nonce_, d);
        sink.send(to, d);
        member.last_punch_ms = now_ms;
    }
}

void Client::tick(std::uint32_t now_ms, Sink& sink) {
    if (state_ == State::asking) {
        if (now_ms - asked_ms_ >= kRequestGiveUpMs) {
            fail(Failure::no_answer, 0);
        } else if (now_ms - last_sent_ms_ >= kRequestRetryMs) {
            send_request(now_ms, sink);
        }
        return;
    }
    if (state_ != State::in_room) return;
    if (closing_ && now_ms - closing_ms_ >= kCloseConfirmMs) {
        state_ = State::closed;
        return;
    }
    if (now_ms - last_keepalive_ms_ >= (closing_ ? kCloseAskEveryMs : keepalive_ms_)) send_keepalive(now_ms, sink);
    punch_members(now_ms, sink);
}

void Client::leave(Sink& sink) {
    if (state_ == State::asking) {
        state_ = State::idle;
        return;
    }
    if (state_ != State::in_room) return;
    Datagram d;
    encode_member(kLeave, code_, token_, member_id_, false, d);
    sink.send(server_, d);
    state_ = State::closed;
    closed_reason_ = 0;
}

}  // namespace riftwii::meet

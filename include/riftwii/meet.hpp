// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The console's side of the RiftWii meeting server (RiftWii/riftwii-meet,
// docs/PROTOCOL.md there): room codes, and the hole punch that opens a
// direct UDP path between consoles behind routers. The server only
// introduces consoles; it never carries game data.
//
// Platform-free: the messages, the room list and the punch rules, driven
// by the caller's clock and socket (wii/online/meetsession.cpp on the
// Wii, tests/meet_tests.cpp on the host). Everything that comes from the
// network is untrusted: every size, count and address is checked here.
// GameCube LAN play (mode 1) uses it now; netplay rooms (mode 2, with a
// pack hash) can use the same client.

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace riftwii::meet {

inline constexpr const char kServerHost[] = "meet.riftwii.com";
inline constexpr std::uint16_t kServerPort = 53781;

inline constexpr std::size_t kHeaderBytes = 8;
inline constexpr std::size_t kMaxDatagram = 256;
inline constexpr std::size_t kCodeLen = 8;
inline constexpr std::size_t kCookieLen = 16;
inline constexpr std::size_t kTokenLen = 16;
inline constexpr std::size_t kGameIdLen = 6;
inline constexpr std::size_t kPeerBytes = 22;
inline constexpr std::size_t kMaxPeers = 7;  // a room holds 8, the receiver is not listed
// Paths a console keeps for the room's whole life, also after their
// member leaves (a joiner leaves once its path is open, and the host's
// launch must reach it): a PathTable, one slot per member id (0-255,
// never reused in a room). Without one, only the host's (member 0), all a
// joiner needs; a host can't keep its friends' paths without it.
inline constexpr std::size_t kPathSlots = 256;
inline constexpr std::size_t kSecretLen = 8;
inline constexpr std::size_t kNonceLen = 8;
// Create's and Created's flags byte (protocol version 2): bit 0, a public
// room. No other bit is defined.
inline constexpr std::uint8_t kCreatePublic = 1;
// Asks for version 3's tagged messages, and is echoed in Created.
inline constexpr std::uint8_t kCreateTagged = 2;
// A version 3 server's cookies end in this; older consoles send it back
// without looking.
inline constexpr std::array<std::uint8_t, 4> kCookieMark{'R', 'W', 'M', '3'};
// No 0, 1, I or O: 32 symbols, so 8 make 40 bits.
inline constexpr const char kCodeAlphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";

enum Kind : std::uint8_t {
    kCreate = 0x10,
    kCreated = 0x11,
    kJoin = 0x12,
    kJoined = 0x13,
    kError = 0x14,
    kPeer = 0x15,
    kKeepalive = 0x16,
    kRoom = 0x17,
    kLeave = 0x18,
    kClosed = 0x19,
    kChallenge = 0x1A,
    kPunch = 0x1B,
};

enum Mode : std::uint8_t { kModeLan = 1, kModeNetplay = 2 };

enum PeerFlag : std::uint8_t { kPeerHost = 1, kPeerGone = 2, kPeerSameNat = 4 };

// Error reasons (Error message).
enum ErrorReason : std::uint8_t {
    kErrBadRequest = 1,
    kErrNoSuchRoom = 2,
    kErrRoomFull = 3,
    kErrGameMismatch = 4,
    kErrRevisionMismatch = 5,
    kErrPackMismatch = 6,
    kErrModeMismatch = 7,
    kErrRateLimited = 8,
    kErrAddressRooms = 9,
    kErrServerBusy = 10,
    kErrAddressSeats = 11,
    kErrHostWithGuests = 12,
};

// An IPv4 address and UDP port, both in host byte order.
struct Addr {
    std::uint32_t ip = 0;
    std::uint16_t port = 0;
    bool operator==(const Addr& o) const { return ip == o.ip && port == o.port; }
    bool operator!=(const Addr& o) const { return !(*this == o); }
};

using Code = std::array<char, kCodeLen>;
using Secret = std::array<std::uint8_t, kSecretLen>;

// What a player typed, with or without the dash or spaces, in either
// case: true when exactly eight symbols of the alphabet remain (upper case
// in `out`).
bool parse_room_code(const std::string& text, Code& out);
// "KART-42QX": how a code is shown. The dash never goes on the wire.
std::string format_room_code(const Code& code);
// 10/8, 172.16/12, 192.168/16 or 169.254/16: the only local addresses the
// server passes on, and the only ones a console punches.
bool is_private_ipv4(std::uint32_t ip);
// An address a console may send to as a member's public one: not
// 0.0.0.0, loopback, multicast, reserved or broadcast (224/3), and with a
// port. A hostile server could otherwise aim Punches, and the game's
// traffic, at this Wii itself or at nowhere.
bool usable_public(const Addr& addr);
// "203.0.x.x": the first two numbers only, as RiftWii's logs show addresses.
std::string log_ip(std::uint32_t ip);

struct PeerEntry {
    std::uint8_t id = 0;
    std::uint8_t flags = 0;
    Addr pub{};    // as the server saw it
    Addr local{};  // the member's own claim; zero unless kPeerSameNat
    Secret pair{};  // shared by exactly this pair of members; a Punch carries it
};

// One decoded datagram; only the fields of its kind are set.
struct Message {
    std::uint8_t kind = 0;
    std::array<std::uint8_t, kCookieLen> cookie{};
    Code code{};
    std::array<std::uint8_t, kTokenLen> token{};
    std::uint8_t member_id = 0;
    std::uint8_t max_players = 0;
    std::uint16_t timeout_s = 0;
    std::uint16_t keepalive_s = 0;
    Addr pub{};
    std::uint16_t gen = 0;
    std::uint8_t peer_count = 0;
    std::array<PeerEntry, kMaxPeers> peers{};
    std::uint8_t for_kind = 0;  // Error: the request refused
    std::uint8_t reason = 0;    // Error and Closed
    std::uint8_t punch_flags = 0;  // Punch: bit 0, this is the reply
    Secret pair{};
    // Punch: the starter's nonce. Created: the nonce of the Create it
    // answers, when `has_nonce` (a version 1 server sends none).
    std::array<std::uint8_t, kNonceLen> nonce{};
    bool has_nonce = false;
    std::uint8_t created_flags = 0;  // Created with a nonce: kCreatePublic, kCreateTagged
    // Protocol version 3: Joined and Error end in the request's `nonce` (when
    // `has_nonce`), Peer, Room and Closed in this member's `token` (when
    // `has_tag`), which only the server and this console know.
    bool has_tag = false;
};

struct Datagram {
    std::array<std::uint8_t, kMaxDatagram> bytes{};
    std::size_t size = 0;
};

// Decodes what a console can receive: Challenge, Created, Joined, Error,
// Peer, Room, Closed and Punch. Anything else, any wrong size or field,
// is refused (false) and must be dropped without a reply.
bool decode(const std::uint8_t* data, std::size_t size, Message& out);

// What a console sends.
struct RoomRequest {
    std::uint8_t mode = kModeLan;
    std::array<char, kGameIdLen> game{};
    std::uint8_t disc_rev = 0;
    std::uint8_t max_players = 8;  // Create only: 2 to 8, host included
    std::uint32_t pack_hash = 0;   // netplay's pack list fingerprint; 0 for LAN play
    Addr local{};                  // this console's LAN address and port, or zero
    bool is_public = false;        // Create only: list the room on the website
};
// Create carries `nonce` (protocol version 2): the server echoes it in
// Created, with the room's public flag, so a late reply to an earlier
// attempt on the same port is never taken for this one's. `tagged` asks a
// version 3 server for its tagged messages, as `nonce` does in a Join.
void encode_create(const std::array<std::uint8_t, kCookieLen>& cookie, const RoomRequest& request,
                   const std::array<std::uint8_t, kNonceLen>& nonce, bool tagged, Datagram& out);
void encode_join(const std::array<std::uint8_t, kCookieLen>& cookie, const Code& code, const RoomRequest& request,
                 const std::array<std::uint8_t, kNonceLen>* nonce, Datagram& out);
// Keepalive and Leave share their fields; only a Keepalive can be `tagged`.
void encode_member(std::uint8_t kind, const Code& code, const std::array<std::uint8_t, kTokenLen>& token,
                   std::uint8_t member_id, bool tagged, Datagram& out);
void encode_punch(const Code& code, std::uint8_t member_id, bool reply, const Secret& pair,
                  const std::array<std::uint8_t, 8>& nonce, Datagram& out);

// Where the client's datagrams go: the Wii's socket, or a test's list.
class Sink {
public:
    virtual ~Sink() = default;
    virtual void send(const Addr& to, const Datagram& datagram) = 0;
};

// Timings (milliseconds).
inline constexpr std::uint32_t kRequestRetryMs = 1000;   // a lost request or reply
inline constexpr std::uint32_t kRequestGiveUpMs = 6000;  // the server is down or unreachable
inline constexpr std::uint32_t kAnswerMs = 2000;         // a Keepalive's answer (the room's list) is overdue
inline constexpr std::uint32_t kPunchEveryMs = 100;
inline constexpr std::uint32_t kPunchForMs = 5000;
inline constexpr unsigned kPunchWindows = 3;  // times one member id is punched for kPunchForMs
// After a Closed: the server is asked again this often, and the room is
// closed when no list of it came for this long.
inline constexpr std::uint32_t kCloseAskEveryMs = 500;
inline constexpr std::uint32_t kCloseConfirmMs = 1500;

// A path that opened, kept after its member leaves the room (a joiner
// leaves as its game starts): the host's launch sends to it once more.
struct OpenedPath {
    std::uint8_t id = 0;
    Addr path{};
};

// One member id's path, packed: IPv4 then port, big-endian; all zero when
// none opened. kPathSlots of them (1536 bytes) make a PathTable, which the
// caller allocates (the Wii puts it in MEM2) and zeroes.
struct PathSlot {
    std::uint8_t bytes[6];
};
static_assert(sizeof(PathSlot) == 6, "PathSlot is packed");
void write_path_slot(PathSlot& slot, const Addr& path);
bool read_path_slot(const PathSlot& slot, Addr& path);  // false when empty

// One other member of the room, as this console sees it.
struct Member {
    PeerEntry entry{};
    bool open = false;      // a Punch came back: `path` reaches it
    bool gave_up = false;   // five seconds of Punch and no answer
    Addr path{};
    std::uint32_t punch_start_ms = 0;
    std::uint32_t last_punch_ms = 0;
    std::uint8_t next_target = 0;
};

// One console's conversation with the server and its room's members:
// Create or Join with the cookie round trip, keepalives, the room list in
// roster order, and the Punch that opens each path.
class Client {
public:
    enum class State { idle, asking, in_room, failed, closed };
    enum class Failure { none, no_answer, refused };

    // `server` is the meeting server's address; `nonce`, new for every
    // attempt, goes in the Create (only the Created that echoes it, with
    // the request's public flag, is taken), in a version 3 server's Join and
    // in every Punch this console starts, to recognise the replies.
    Client(const Addr& server, const RoomRequest& request, const std::array<std::uint8_t, 8>& nonce);

    void create(std::uint32_t now_ms, Sink& sink);
    void join(const Code& code, std::uint32_t now_ms, Sink& sink);
    // A datagram that came to the socket from `from`.
    void receive(const std::uint8_t* data, std::size_t size, const Addr& from, std::uint32_t now_ms, Sink& sink);
    // Often (every few tens of milliseconds): retries, keepalives, punches.
    void tick(std::uint32_t now_ms, Sink& sink);
    // Before the socket goes to the game. A host's Leave closes the room.
    void leave(Sink& sink);

    State state() const { return state_; }
    Failure failure() const { return failure_; }
    std::uint8_t error_reason() const { return error_reason_; }  // Error's reason when refused
    std::uint8_t closed_reason() const { return closed_reason_; }
    // Created replies dropped as not this attempt's (another nonce, the
    // other public flag, or none): for the log when no room comes.
    std::uint8_t dropped_created() const { return dropped_created_; }
    const Code& code() const { return code_; }
    std::uint8_t member_id() const { return member_id_; }
    Addr public_addr() const { return public_; }

    std::size_t member_count() const { return member_count_; }
    const Member& member(std::size_t i) const { return members_[i]; }
    const Member* find(std::uint8_t id) const;
    // Members whose path opened since the room began, gone ones included
    // (a joiner leaves the room once its path is open and its game starts).
    std::size_t connected_count() const { return opened_.count(); }
    // Members that never answered a Punch and are still in the room.
    std::size_t unreachable_count() const;
    // For a host about to leave its room: everyone who ever came into it has
    // an open path, at least one did, and the server still keeps the room.
    // False when in doubt: the room closed (or a Closed came and is being
    // checked), a friend still trying or one that left without a path, or a
    // Keepalive unanswered for kAnswerMs.
    bool everyone_came_in(std::uint32_t now_ms) const;
    // Seats in the room as the server gave them (Created).
    std::uint8_t max_players() const { return max_players_; }
    // Before create or join: `slots` (kPathSlots, zeroed, kept by the caller
    // while the client lives) holds every opened path, one per member id.
    // nullptr (the default) keeps only the host's path (a joiner's need).
    void attach_path_table(PathSlot* slots) { table_ = slots; }
    bool has_path_table() const { return table_ != nullptr; }
    std::size_t opened_path_count() const { return opened_path_count_; }
    // Paths that opened but could not be kept (other members', no table).
    std::size_t untracked_path_count() const { return untracked_paths_; }
    // The `i`th kept path (0 <= i < opened_path_count()), by member id.
    OpenedPath opened_path(std::size_t i) const;
    // The path that opened to member `id`, kept after it leaves; nothing if
    // none did (or, without a table, `id` isn't the host).
    std::optional<Addr> opened_path_of(std::uint8_t id) const;
    // Whether a path opened less than `ms` ago: PROTOCOL.md asks a console
    // to keep answering Punch for 2 s after that before it hands over.
    bool opened_within(std::uint32_t now_ms, std::uint32_t ms) const {
        return opened_path_count_ != 0 && now_ms - last_open_ms_ < ms;
    }

private:
    void send_request(std::uint32_t now_ms, Sink& sink);
    void send_keepalive(std::uint32_t now_ms, Sink& sink);
    // The server sent this attempt's Challenge, without which it answers no
    // request: any other reply before that is not to this attempt.
    bool answered() const { return state_ == State::asking && cookie_ != decltype(cookie_){}; }
    // Whether a version 3 server's message is for this attempt or member; an
    // older server's messages say nothing about it.
    bool for_this_attempt(const Message& m) const { return !tagged_ || (m.has_nonce && m.nonce == nonce_); }
    bool for_this_member(const Message& m) const { return !tagged_ || (m.has_tag && m.token == token_); }
    bool take_punch_window(std::uint8_t id);
    void enter_room(const Message& m, std::uint32_t now_ms);
    void apply_entry(const PeerEntry& entry, std::uint32_t now_ms);
    void remove_member(std::uint8_t id);
    void on_room(const Message& m, std::uint32_t now_ms);
    void on_peer(const Message& m, std::uint32_t now_ms);
    void on_punch(const Message& m, const Addr& from, std::uint32_t now_ms, Sink& sink);
    void punch_members(std::uint32_t now_ms, Sink& sink);
    void keep_opened(const OpenedPath& path);
    Member* find_mutable(std::uint8_t id);
    void fail(Failure why, std::uint8_t reason);

    Addr server_;
    RoomRequest request_;
    std::array<std::uint8_t, 8> nonce_;
    State state_ = State::idle;
    Failure failure_ = Failure::none;
    std::uint8_t error_reason_ = 0;
    std::uint8_t closed_reason_ = 0;
    std::uint8_t dropped_created_ = 0;
    std::uint8_t asked_kind_ = 0;  // kCreate or kJoin
    std::array<std::uint8_t, kCookieLen> cookie_{};
    // The server is a version 3 one (its cookie has the mark): from there on
    // only messages with this attempt's nonce or this member's token count.
    bool tagged_ = false;
    std::uint32_t asked_ms_ = 0;
    std::uint32_t last_sent_ms_ = 0;
    Code code_{};
    std::array<std::uint8_t, kTokenLen> token_{};
    std::uint8_t member_id_ = 0;
    Addr public_{};
    std::uint32_t keepalive_ms_ = 10000;
    std::uint32_t last_keepalive_ms_ = 0;
    bool awaiting_answer_ = false;  // a Keepalive went and the server hasn't been heard since
    std::uint32_t awaiting_since_ms_ = 0;
    // Roster order (PROTOCOL.md): the generation of the last full list
    // applied, and the highest seen in anything.
    std::uint16_t snap_gen_ = 0;
    std::uint16_t max_gen_ = 0;
    std::bitset<256> gone_;    // ids are never reused in a room
    std::bitset<256> opened_;  // ids whose path opened
    // How often each id was punched, a two-bit count (take_punch_window).
    std::bitset<256> punched_once_;
    std::bitset<256> punched_twice_;
    bool closing_ = false;  // a Closed came: being checked (kCloseConfirmMs)
    std::uint32_t closing_ms_ = 0;
    bool lost_one_ = false;    // a member left without a path
    std::array<Member, kMaxPeers> members_{};
    std::size_t member_count_ = 0;
    std::uint8_t max_players_ = 0;
    PathSlot* table_ = nullptr;
    Addr host_path_{};  // without a table: the host's path, once open
    std::size_t untracked_paths_ = 0;  // without a table: other members' paths not kept
    std::size_t opened_path_count_ = 0;
    std::uint32_t last_open_ms_ = 0;
};

}  // namespace riftwii::meet

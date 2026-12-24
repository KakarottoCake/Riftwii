// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The GameCube LAN room's host flow (wii/online/meetsession.cpp) against a
// fake meeting server that refuses socket addresses labelled with 16 bytes,
// as a real Wii's IOS does.
#include "meetsession.hpp"

#include <network.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <wiiuse/wpad.h>

#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <iostream>
#include <string>
#include <vector>

#include "entropy.hpp"
#include "i18n.hpp"
#include "log.hpp"
#include "ios_reload.hpp"
#include "netsock.hpp"
#include "progress.hpp"
#include "skin.hpp"

u64 meetsession_test_time = 0;

namespace {

using namespace riftwii::wii;

constexpr u32 kFakeServerIp = 0xC6120001u;  // 198.18.0.1
constexpr std::uint16_t kFakeServerPort = 53781;

struct Pending {
    std::vector<std::uint8_t> bytes;
    sockaddr_in from{};
};

std::deque<Pending> g_inbox;
std::vector<std::string> g_logs;
bool g_require_ios8 = true;
bool g_reject_sends = false;
bool g_refuse_create = false;
int g_receive_error = 0;
int g_rejected_send_lengths = 0;
int g_rejected_receive_lengths = 0;
int g_sends = 0;
socklen_t g_bind_length = 0;
std::uint16_t g_bind_port = 0;
bool g_answer_join = false;
std::array<std::uint8_t, 8> g_last_punch_nonce{};
std::array<std::uint8_t, 8> g_last_create_nonce{};
unsigned g_entropy_takes = 0;
void (*g_on_empty_recv)() = nullptr;

int g_failures = 0;

void expect(bool condition, const char* what, int line) {
    if (condition) return;
    std::cerr << "FAILED: " << what << " at line " << line << std::endl;
    ++g_failures;
}
#define EXPECT_TRUE(cond) expect((cond), #cond, __LINE__)

bool has_log(const char* part) {
    for (const std::string& line : g_logs) {
        if (line.find(part) != std::string::npos) return true;
    }
    return false;
}

void reset() {
    g_inbox.clear();
    g_logs.clear();
    g_require_ios8 = true;
    g_reject_sends = false;
    g_refuse_create = false;
    g_receive_error = 0;
    g_rejected_send_lengths = 0;
    g_rejected_receive_lengths = 0;
    g_sends = 0;
    g_bind_length = 0;
    g_bind_port = 0;
    g_answer_join = false;
    g_last_punch_nonce = {};
    g_on_empty_recv = nullptr;
    meetsession_test_time = 0;
}

std::vector<std::uint8_t> challenge() {
    std::vector<std::uint8_t> out = {'R', 'W', 'B', 'A', 1, 0x1A, 0, 16};
    for (std::uint8_t i = 0; i < 16; ++i) out.push_back(static_cast<std::uint8_t>(0xA0 + i));
    return out;
}

std::vector<std::uint8_t> created_for(const std::uint8_t* request) {
    std::vector<std::uint8_t> out = {'R', 'W', 'B', 'A', 1, 0x11, 0, 0x2D};
    const char code[] = "KART42QX";
    out.insert(out.end(), code, code + 8);
    for (std::uint8_t i = 0; i < 16; ++i) out.push_back(static_cast<std::uint8_t>(0x30 + i));
    out.push_back(0);  // member id
    out.push_back(8);  // max players
    out.push_back(0);
    out.push_back(30);  // timeout
    out.push_back(0);
    out.push_back(10);  // keepalive
    const std::uint8_t pub[] = {203, 0, 113, 5, 0xD2, 0x14};
    out.insert(out.end(), pub, pub + 6);
    out.insert(out.end(), request + 44, request + 52);  // this attempt's nonce
    out.push_back(request[43]);                          // this request's public flag
    return out;
}

void enqueue(const std::vector<std::uint8_t>& bytes) {
    Pending pending;
    pending.bytes = bytes;
    pending.from.sin_len = 8;
    pending.from.sin_family = AF_INET;
    pending.from.sin_port = kFakeServerPort;
    pending.from.sin_addr.s_addr = kFakeServerIp;
    g_inbox.push_back(std::move(pending));
}

}  // namespace

namespace riftwii::wii {

const char* tr(const char* english) { return english; }

std::string tr(const char* english, std::initializer_list<std::string> args) {
    std::string out = english;
    unsigned index = 1;
    for (const std::string& arg : args) {
        const std::string marker = "{" + std::to_string(index++) + "}";
        for (std::size_t at = out.find(marker); at != std::string::npos; at = out.find(marker, at + arg.size())) {
            out.replace(at, marker.size(), arg);
        }
    }
    return out;
}

void logf(const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    g_logs.emplace_back(line);
}

// A stand-in for the random pool: a count in the last byte, so every take
// differs.
void EntropyTake(void* out, std::size_t size) {
    ++g_entropy_takes;
    auto* bytes = static_cast<std::uint8_t*>(out);
    for (std::size_t i = 0; i < size; ++i) bytes[i] = static_cast<std::uint8_t>(0xE0 + i);
    bytes[size - 1] = static_cast<std::uint8_t>(g_entropy_takes);
}

bool NetStart(std::string&, bool) { return true; }

static bool resolve_to_fake_server(std::uint16_t port, NetServer& out) {
    out.ip = kFakeServerIp;
    out.port = port;
    return true;
}
bool ResolveServer(const std::string&, std::uint16_t port, NetServer& out, std::string&) {
    return resolve_to_fake_server(port, out);
}
// The netplay branch's form, which can be stopped.
bool ResolveServer(const std::string&, std::uint16_t port, NetServer& out, std::string&, bool) {
    return resolve_to_fake_server(port, out);
}

bool wii_remotes_released() { return true; }

void ProgressStage(const char*, const char*, int) {}
void ProgressNote(const char*, const char*) {}

namespace skin {

u8* Mem2Alloc(std::size_t bytes, Mem2Part) {
    alignas(32) static std::uint8_t table[4096];
    return bytes <= sizeof(table) ? table : nullptr;
}

bool Mem2Release(u8*, std::size_t) { return true; }

}  // namespace skin

}  // namespace riftwii::wii

u32 PAD_ScanPads() { return 0; }
u32 PAD_ButtonsHeld(int) { return 0; }
s32 WPAD_Probe(int, u32*) { return -1; }
void WPAD_ScanPads() {}
u32 WPAD_ButtonsHeld(int) { return 0; }

s32 net_socket(int, int, int) { return 3; }

s32 net_bind(s32, sockaddr* address, socklen_t length) {
    if (address == nullptr) return -1;
    const auto* in = reinterpret_cast<const sockaddr_in*>(address);
    g_bind_length = length;
    g_bind_port = in->sin_port;
    return 0;
}

s32 net_fcntl(s32, int, u32) { return 0; }

s32 net_close(s32) { return 0; }

s32 net_sendto(s32, const void* data, s32 size, int, const sockaddr* address, socklen_t length) {
    if (g_require_ios8 && (length != 8 || address == nullptr ||
                           reinterpret_cast<const sockaddr_in*>(address)->sin_len != 8)) {
        ++g_rejected_send_lengths;
        return -22;
    }
    if (g_reject_sends) return -22;
    const auto* addr = reinterpret_cast<const sockaddr_in*>(address);
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if ((addr->sin_addr.s_addr == 0xC6336407u && addr->sin_port == 40001) ||
        (addr->sin_addr.s_addr == 0xC6336408u && addr->sin_port == 40002)) {
        if (size == 34 && std::memcmp(bytes, "RWBA", 4) == 0 && bytes[5] == 0x1B) {
            std::memcpy(g_last_punch_nonce.data(), bytes + 26, 8);
        }
        return size;
    }
    if (addr->sin_addr.s_addr != kFakeServerIp || addr->sin_port != kFakeServerPort) return -1;
    if (g_answer_join && size == 50 && std::memcmp(bytes, "RWBA", 4) == 0 && bytes[5] == 0x12) {
        bool zero_cookie = true;
        for (std::size_t i = 8; i < 24; ++i) zero_cookie = zero_cookie && bytes[i] == 0;
        if (zero_cookie) {
            enqueue(challenge());
        } else {
            meetsession_test_time = 5500;
            std::vector<std::uint8_t> joined = {'R', 'W', 'B', 'A', 1, 0x13, 0, 60,
                                                'K', 'A', 'R', 'T', '4', '2', 'Q', 'X'};
            for (std::uint8_t i = 0; i < 16; ++i) joined.push_back(static_cast<std::uint8_t>(0x40 + i));
            joined.insert(joined.end(), {1, 0, 30, 0, 10, 203, 0, 113, 6, 0xD2, 0x15, 0, 1, 1,
                                         0, 1, 198, 51, 100, 7, 0x9C, 0x41, 0, 0, 0, 0, 0, 0,
                                         1, 2, 3, 4, 5, 6, 7, 8});
            enqueue(joined);
        }
        ++g_sends;
        return size;
    }
    if (size < 8 || std::memcmp(bytes, "RWBA", 4) != 0 || bytes[5] != 0x10) {
        return size;  // Leaf/Keepalive to the fake server: taken, no reply.
    }
    if (size != 52) return -1;
    std::memcpy(g_last_create_nonce.data(), bytes + 44, 8);
    bool zero_cookie = true;
    for (std::size_t i = 8; i < 24; ++i) zero_cookie = zero_cookie && bytes[i] == 0;
    if (zero_cookie) {
        enqueue(challenge());
    } else if (g_refuse_create) {
        enqueue({'R', 'W', 'B', 'A', 1, 0x14, 0, 2, 0x10, riftwii::meet::kErrServerBusy});
    } else {
        enqueue(created_for(bytes));
    }
    ++g_sends;
    return size;
}

s32 net_recvfrom(s32, void* data, s32 size, int, sockaddr* address, socklen_t* length) {
    // Keep the join timeout moving even if a bad address length fails first.
    if (g_receive_error != 0) meetsession_test_time += 1000;
    if (length == nullptr) return -1;
    if (g_require_ios8 && *length != 8) {
        // A wrong length must fail the test, not leave its clock standing still.
        if (g_receive_error == 0) meetsession_test_time += 1000;
        ++g_rejected_receive_lengths;
        return -22;
    }
    if (g_receive_error != 0) return g_receive_error;
    if (g_inbox.empty()) {
        if (g_on_empty_recv != nullptr) g_on_empty_recv();
        return -EAGAIN;
    }
    Pending next = std::move(g_inbox.front());
    g_inbox.pop_front();
    const s32 take = static_cast<s32>(std::min<std::size_t>(next.bytes.size(), static_cast<std::size_t>(size)));
    if (take > 0) std::memcpy(data, next.bytes.data(), static_cast<std::size_t>(take));
    if (address != nullptr) *reinterpret_cast<sockaddr_in*>(address) = next.from;
    *length = 8;
    return take;
}

namespace {

using namespace riftwii::wii;

void TestHostRoomSucceeds() {
    reset();
    MeetHostRoom room;
    const riftwii::meet::RoomRequest request = MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780, false);
    EXPECT_TRUE(room.Open(request, "192.168.1.30"));
    EXPECT_TRUE(g_rejected_send_lengths == 0);
    EXPECT_TRUE(g_bind_port == 53780);
    EXPECT_TRUE(has_log("Meeting server: asking 198.18.x.x for a room."));

    meetsession_test_time += 100;
    room.Pump();
    EXPECT_TRUE(g_rejected_receive_lengths == 0);
    EXPECT_TRUE(room.Status().find("KART-42QX") != std::string::npos);
    EXPECT_TRUE(has_log("unlisted room ready for 8 players"));
    EXPECT_TRUE(!has_log("failed (result"));
    room.Close();
}

void TestReceiveFailureDuringJoin() {
    reset();
    EXPECT_TRUE(MeetWarmUp());
    g_receive_error = -22;
    const auto request = MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780);
    riftwii::meet::Code code{};
    EXPECT_TRUE(riftwii::meet::parse_room_code("KART42QX", code));
    riftwii::meet::Addr host{};
    std::string error;
    EXPECT_TRUE(!MeetJoinRoom(3, code, request, host, error));
    EXPECT_TRUE(!error.empty());
    EXPECT_TRUE(has_log("receiving failed (result -22)"));
    EXPECT_TRUE(has_log("0 datagram(s), 0 bytes, arrived during the join attempt"));
}

void TestHostRefusal() {
    reset();
    g_refuse_create = true;
    enqueue({});  // An empty UDP datagram must not hide the replies behind it.
    MeetHostRoom room;
    EXPECT_TRUE(room.Open(MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780), "192.168.1.30"));
    room.Pump();
    EXPECT_TRUE(has_log("refused, error 10"));
    EXPECT_TRUE(has_log("3 datagram(s), 34 bytes"));
    EXPECT_TRUE(room.Status().find("meeting server is busy") != std::string::npos);

    // The same room asked again and refused again says so again.
    g_logs.clear();
    EXPECT_TRUE(room.Open(MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780), "192.168.1.30"));
    room.Pump();
    EXPECT_TRUE(has_log("refused, error 10"));
}

void TestLaunchSendFailure() {
    reset();
    MeetHostRoom room;
    EXPECT_TRUE(room.Open(MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780), "192.168.1.30"));
    room.Pump();
    // The server introduces member 1, then that member punches through.
    enqueue({'R', 'W', 'B', 'A', 1, 0x15, 0, 32, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X',
             0, 1, 1, 0, 198, 51, 100, 7, 0x9C, 0x41, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
    riftwii::meet::Code code{};
    EXPECT_TRUE(riftwii::meet::parse_room_code("KART42QX", code));
    riftwii::meet::Datagram punch;
    riftwii::meet::encode_punch(code, 1, false, {1, 2, 3, 4, 5, 6, 7, 8}, {}, punch);
    enqueue({punch.bytes.begin(), punch.bytes.begin() + punch.size});
    g_inbox.back().from.sin_addr.s_addr = 0xC6336407u;
    g_inbox.back().from.sin_port = 40001;
    room.Pump();
    EXPECT_TRUE(has_log("1 friend(s) connected directly"));
    meetsession_test_time += 3000;
    EXPECT_TRUE(riftwii::wii::MeetHostNeedsPort());  // the room isn't finished
    room.Finish();
    // Everyone came in by the code, until this launch is done with the room.
    EXPECT_TRUE(!riftwii::wii::MeetHostNeedsPort());
    g_logs.clear();
    g_reject_sends = true;
    MeetHostReopenPaths(4);
    EXPECT_TRUE(has_log("failed (result -22)"));
    EXPECT_TRUE(has_log("tried to reopen paths to 1 friend(s)"));
    EXPECT_TRUE(riftwii::wii::MeetHostNeedsPort());
    EXPECT_TRUE(!has_log("this router lets them in"));
}

// One friend came in by the code and another couldn't: the second may still
// join by address, so the launch asks the router for the port.
void TestMissedFriendNeedsPort() {
    reset();
    MeetHostRoom room;
    EXPECT_TRUE(room.Open(MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780), "192.168.1.30"));
    room.Pump();
    enqueue({'R', 'W', 'B', 'A', 1, 0x15, 0, 32, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X',
             0, 1, 1, 0, 198, 51, 100, 7, 0x9C, 0x41, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
    enqueue({'R', 'W', 'B', 'A', 1, 0x15, 0, 32, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X',
             0, 2, 2, 0, 198, 51, 100, 8, 0x9C, 0x42, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
    riftwii::meet::Code code{};
    EXPECT_TRUE(riftwii::meet::parse_room_code("KART42QX", code));
    riftwii::meet::Datagram punch;
    riftwii::meet::encode_punch(code, 1, false, {1, 2, 3, 4, 5, 6, 7, 8}, {}, punch);
    enqueue({punch.bytes.begin(), punch.bytes.begin() + punch.size});
    g_inbox.back().from.sin_addr.s_addr = 0xC6336407u;
    g_inbox.back().from.sin_port = 40001;
    for (int step = 0; step < 8; ++step) {
        room.Pump();
        meetsession_test_time += 1000;
    }
    EXPECT_TRUE(has_log("1 friend(s) connected directly, 1 could not be reached"));
    room.Finish();
    EXPECT_TRUE(MeetHostNeedsPort());
}

// A room on the fake server that friend 1 came into by the code.
void open_room_with_a_friend(MeetHostRoom& room) {
    reset();
    EXPECT_TRUE(room.Open(MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780), "192.168.1.30"));
    room.Pump();
    enqueue({'R', 'W', 'B', 'A', 1, 0x15, 0, 32, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X',
             0, 1, 1, 0, 198, 51, 100, 7, 0x9C, 0x41, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
    riftwii::meet::Code code{};
    EXPECT_TRUE(riftwii::meet::parse_room_code("KART42QX", code));
    riftwii::meet::Datagram punch;
    riftwii::meet::encode_punch(code, 1, false, {1, 2, 3, 4, 5, 6, 7, 8}, {}, punch);
    enqueue({punch.bytes.begin(), punch.bytes.begin() + punch.size});
    g_inbox.back().from.sin_addr.s_addr = 0xC6336407u;
    g_inbox.back().from.sin_port = 40001;
    room.Pump();
    EXPECT_TRUE(has_log("1 friend(s) connected directly, 0 could not be reached"));
}

// The server's answer to a Keepalive, or its push of a change: nobody else is
// in the room (a friend leaves it once connected).
void enqueue_empty_room(std::uint8_t generation) {
    enqueue({'R', 'W', 'B', 'A', 1, 0x17, 0, 11, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X', 0, generation, 0});
}

const std::vector<std::uint8_t> kClosedRoom = {'R', 'W', 'B', 'A', 1, 0x19, 0, 9, 'K',
                                               'A', 'R', 'T', '4', '2', 'Q', 'X', 1};

void wait_in(MeetHostRoom& room, int seconds, bool answered) {
    for (int second = 0; second < seconds; ++second) {
        meetsession_test_time += 1000;
        room.Pump();
        if (answered) enqueue_empty_room(2);
    }
    room.Pump();
}

// Whether the launch asks the router for a port, by how the room ended.
void TestPortByHowTheRoomEnded() {
    {   // Everyone in by the code, the server answering: no port, also after a long wait.
        MeetHostRoom room;
        open_room_with_a_friend(room);
        wait_in(room, 45, true);
        room.Finish();
        EXPECT_TRUE(!MeetHostNeedsPort());
    }
    {   // The server closed the room before Start, as the host's screen says.
        MeetHostRoom room;
        open_room_with_a_friend(room);
        meetsession_test_time += 3000;
        enqueue(kClosedRoom);
        room.Pump();
        meetsession_test_time += 3000;
        room.Pump();
        EXPECT_TRUE(has_log("the server closed the room (reason 1)"));
        room.Finish();
        EXPECT_TRUE(MeetHostNeedsPort());
    }
    {   // Start while a Closed is still being checked.
        MeetHostRoom room;
        open_room_with_a_friend(room);
        meetsession_test_time += 3000;
        enqueue(kClosedRoom);
        room.Pump();
        EXPECT_TRUE(!has_log("closed the room"));
        room.Finish();
        EXPECT_TRUE(MeetHostNeedsPort());
    }
    {   // It closed while Finish still answered a friend who had just connected.
        MeetHostRoom room;
        open_room_with_a_friend(room);
        g_on_empty_recv = []() {
            if (meetsession_test_time == 0) enqueue(kClosedRoom);
            meetsession_test_time += 100;
        };
        room.Finish();
        g_on_empty_recv = nullptr;
        EXPECT_TRUE(MeetHostNeedsPort());
    }
    {   // The server went silent: its Keepalive answer is overdue.
        MeetHostRoom room;
        open_room_with_a_friend(room);
        wait_in(room, 13, false);
        EXPECT_TRUE(!has_log("closed the room"));
        room.Finish();
        EXPECT_TRUE(MeetHostNeedsPort());
    }
    {   // It answered again before Start.
        MeetHostRoom room;
        open_room_with_a_friend(room);
        wait_in(room, 13, false);
        enqueue_empty_room(2);
        room.Pump();
        room.Finish();
        EXPECT_TRUE(!MeetHostNeedsPort());
    }
    for (const bool left : {false, true}) {
        // A second friend is still trying at Start, or gave up and left.
        MeetHostRoom room;
        open_room_with_a_friend(room);
        enqueue({'R', 'W', 'B', 'A', 1, 0x15, 0, 32, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X',
                 0, 2, 2, 0, 198, 51, 100, 8, 0x9C, 0x42, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
        room.Pump();
        meetsession_test_time += 3000;
        if (left) enqueue_empty_room(3);
        room.Pump();
        EXPECT_TRUE(!has_log("1 could not be reached"));
        room.Finish();
        EXPECT_TRUE(MeetHostNeedsPort());
    }
}

// The host answers at the end of its five seconds of Punch: its repeated
// ones are still answered for two seconds. A list naming another address for
// the host in between changes nothing.
void TestJoinOpenPathGetsItsGrace() {
    reset();
    EXPECT_TRUE(MeetWarmUp());
    g_answer_join = true;
    static int step = 0;
    step = 0;
    g_on_empty_recv = []() {
        ++step;
        if (step == 2) {
            meetsession_test_time = 9500;
            enqueue({'R', 'W', 'B', 'A', 1, 0x15, 0, 32, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X',
                     0, 2, 0, 1, 198, 51, 100, 8, 0x9C, 0x42, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
        } else if (step == 4) {
            meetsession_test_time = 10400;
            riftwii::meet::Code code{};
            riftwii::meet::parse_room_code("KART42QX", code);
            riftwii::meet::Datagram reply;
            riftwii::meet::encode_punch(code, 0, true, {1, 2, 3, 4, 5, 6, 7, 8}, g_last_punch_nonce, reply);
            enqueue({reply.bytes.begin(), reply.bytes.begin() + reply.size});
            g_inbox.back().from.sin_addr.s_addr = 0xC6336407u;
            g_inbox.back().from.sin_port = 40001;
        } else if (step >= 6) {
            meetsession_test_time += 100;
        }
    };
    const auto request = MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780);
    riftwii::meet::Code code{};
    EXPECT_TRUE(riftwii::meet::parse_room_code("KART42QX", code));
    riftwii::meet::Addr host{};
    std::string error;
    EXPECT_TRUE(MeetJoinRoom(3, code, request, host, error));
    EXPECT_TRUE(host.ip == 0xC6336407u && host.port == 40001);
    EXPECT_TRUE(meetsession_test_time >= 12400);
    EXPECT_TRUE(has_log("a direct path to the host is open"));
    EXPECT_TRUE(g_rejected_send_lengths == 0);
    EXPECT_TRUE(g_rejected_receive_lengths == 0);
}

// Five seconds without the host's answer end the join, also when messages
// keep naming other addresses for it.
void TestJoinReportsHostUnreachable() {
    reset();
    EXPECT_TRUE(MeetWarmUp());
    g_answer_join = true;
    g_on_empty_recv = []() {
        meetsession_test_time += 500;
        enqueue({'R', 'W', 'B', 'A', 1, 0x15, 0, 32, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X',
                 0, 2, 0, 1, 198, 51, 100, 8, 0x9C, 0x42, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
    };
    const auto request = MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780);
    riftwii::meet::Code code{};
    EXPECT_TRUE(riftwii::meet::parse_room_code("KART42QX", code));
    riftwii::meet::Addr host{};
    std::string error;
    EXPECT_TRUE(!MeetJoinRoom(3, code, request, host, error));
    EXPECT_TRUE(error.find("Could not connect to the host directly") != std::string::npos);
    EXPECT_TRUE(has_log("did not answer the hole punch"));
    EXPECT_TRUE(meetsession_test_time < 11500);
}

// A host whose room the server closed before Start still reaches the friends
// who connected.
void TestClosedRoomKeepsItsPaths() {
    reset();
    MeetHostRoom room;
    EXPECT_TRUE(room.Open(MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780), "192.168.1.30"));
    room.Pump();
    enqueue({'R', 'W', 'B', 'A', 1, 0x15, 0, 32, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X',
             0, 1, 1, 0, 198, 51, 100, 7, 0x9C, 0x41, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8});
    riftwii::meet::Code code{};
    EXPECT_TRUE(riftwii::meet::parse_room_code("KART42QX", code));
    riftwii::meet::Datagram punch;
    riftwii::meet::encode_punch(code, 1, false, {1, 2, 3, 4, 5, 6, 7, 8}, {}, punch);
    enqueue({punch.bytes.begin(), punch.bytes.begin() + punch.size});
    g_inbox.back().from.sin_addr.s_addr = 0xC6336407u;
    g_inbox.back().from.sin_port = 40001;
    enqueue({'R', 'W', 'B', 'A', 1, 0x19, 0, 9, 'K', 'A', 'R', 'T', '4', '2', 'Q', 'X', 1});
    room.Pump();
    EXPECT_TRUE(!has_log("closed the room"));
    meetsession_test_time += 2500;
    room.Pump();
    EXPECT_TRUE(has_log("the server closed the room (reason 1)"));
    room.Finish();
    MeetHostReopenPaths(4);
    EXPECT_TRUE(has_log("tried to reopen paths to 1 friend(s)"));
}

// Every attempt has a nonce of its own from the random pool.
void TestNonceComesFromTheRandomPool() {
    reset();
    const unsigned before = g_entropy_takes;
    MeetHostRoom room;
    EXPECT_TRUE(room.Open(MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780), "192.168.1.30"));
    EXPECT_TRUE(room.Open(MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780), "192.168.1.30"));
    EXPECT_TRUE(g_entropy_takes == before + 2);
    const std::array<std::uint8_t, 8> want = {0xE0, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5, 0xE6,
                                              static_cast<std::uint8_t>(before + 2)};
    EXPECT_TRUE(g_last_create_nonce == want);
    room.Close();
}

void TestSendFailureIsLogged() {
    reset();
    g_reject_sends = true;
    MeetHostRoom room;
    const riftwii::meet::RoomRequest request = MeetGcLanRequest("GM4E01", 1, 0xC0A8011Eu, 53780, false);
    EXPECT_TRUE(room.Open(request, "192.168.1.30"));
    for (u64 t = 100; t <= 6100; t += 100) {
        meetsession_test_time = t;
        room.Pump();
    }
    EXPECT_TRUE(room.Status().find("No room code") != std::string::npos);
    EXPECT_TRUE(has_log("sending 52 bytes to 198.18.x.x (UDP port 53781) failed (result -22)."));
    EXPECT_TRUE(has_log("no room (no answer 0; 0 room replies not for this request)."));
    EXPECT_TRUE(has_log("0 datagram(s), 0 bytes, arrived at the host's socket."));
    room.Close();
}

}  // namespace

int main() {
    TestHostRoomSucceeds();
    TestSendFailureIsLogged();
    TestReceiveFailureDuringJoin();
    TestHostRefusal();
    TestLaunchSendFailure();
    TestMissedFriendNeedsPort();
    TestPortByHowTheRoomEnded();
    TestJoinOpenPathGetsItsGrace();
    TestJoinReportsHostUnreachable();
    TestClosedRoomKeepsItsPaths();
    TestNonceComesFromTheRandomPool();
    if (g_failures != 0) {
        std::cerr << g_failures << " failure(s)" << std::endl;
        return 1;
    }
    std::cout << "meetsession tests passed" << std::endl;
    return 0;
}

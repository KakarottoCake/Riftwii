// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "roomfetch.hpp"

#include <ogc/lwp_watchdog.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <new>

#include "httpmem.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "skin.hpp"
#include "tls.hpp"

namespace riftwii::wii::rooms {
namespace {

// Headers and body together, with room for a chunked body's framing.
constexpr std::size_t kAnswerBytes = kRoomListMaxBytes + (8u << 10);
// How long the server gets once the network is up. The TLS client's own
// limits are several times this, long for a page the player is looking at.
constexpr unsigned kRequestLimitMs = 8000;

struct Block {
    std::uint8_t* data = nullptr;
    std::size_t bytes = 0;
    std::uint8_t* tls = nullptr;
    std::size_t tls_bytes = 0;
    std::uint8_t* answer = nullptr;
    RoomListing* listing = nullptr;
};

Block g_block;
State g_state = State::Idle;
std::string g_game_id;
std::uint8_t g_revision = 0;
bool g_wanted = false;   // asked for, waiting for the network's thread
bool g_running = false;  // the job is out; only it touches the block
bool g_timed_out = false;
// Written by the job, read by the menu once g_finished says so.
std::size_t g_count = 0;
bool g_success = false;
std::atomic<bool> g_finished{false};
// When the job began talking to the server: the time in ms, stored before
// the flag that says it is there (both sequentially consistent).
std::atomic<std::uint32_t> g_asked_at_ms{0};
std::atomic<bool> g_asked{false};

std::uint32_t NowMs() { return static_cast<std::uint32_t>(ticks_to_millisecs(gettime())); }

#ifdef RIFTWII_TEST_BUILD
// The test build only: sd:/riftwii/test_rooms.json stands in for the
// server's answer (Dolphin tests of states the live list is not in).
bool ReadTestList(std::size_t& length) {
    FILE* file = std::fopen("sd:/riftwii/test_rooms.json", "rb");
    if (!file) return false;
    length = std::fread(g_block.answer, 1, kRoomListMaxBytes, file);
    std::fclose(file);
    logf("Test build: the room list is sd:/riftwii/test_rooms.json\n");
    return true;
}
#endif

bool Fetch(std::string& error) {
    const std::uint8_t* body = g_block.answer;
    std::size_t length = 0;
    bool read = false;
#ifdef RIFTWII_TEST_BUILD
    read = ReadTestList(length);
#endif
    if (!read) {
        // The player is waiting on this one: it does not sit out the pause
        // that follows an earlier failure.
        if (!NetStart(error, true)) return false;
        g_asked_at_ms.store(NowMs());
        g_asked.store(true);
        MemoryGet get;
        get.buffer = g_block.answer;
        get.capacity = kAnswerBytes;
        get.max_body = kRoomListMaxBytes;
        get.tls_block = g_block.tls;
        get.tls_bytes = g_block.tls_bytes;
        get.can_stop = true;  // leaving the page waits for this job
        if (!HttpGetInMemory(room_list_url(g_game_id), get, error, static_cast<int>(kRequestLimitMs), nullptr,
                             HttpRedirects::SameHost))
            return false;
        body = g_block.answer + get.body_offset;
        length = get.body_length;
    }
    std::size_t skipped = 0;
    if (!parse_room_list(reinterpret_cast<const char*>(body), length, g_game_id, g_revision, g_block.listing,
                         kRoomListMaxEntries, g_count, skipped, error))
        return false;
    logf("Public rooms: %u can be joined, %u entries left out\n", static_cast<unsigned>(g_count),
         static_cast<unsigned>(skipped));
    return true;
}

void Job() {
    std::string error;
    g_success = Fetch(error);
    // Never a room code: the errors name the server and what went wrong.
    if (!g_success) logf("Public rooms: the list could not be loaded: %s\n", error.c_str());
    g_finished.store(true);  // last: the menu may give the block back now
}

// Waits out the job, if one is running. For its own end, not the network
// thread's: once it has finished, that thread may have another job (the
// drive scan's title list, which can't be stopped) to wait for.
void StopJob() {
    if (!g_running) return;
    if (!g_finished.load()) {
        NetCancelBackground();
        while (!g_finished.load()) usleep(1000);
    }
    g_running = false;
}

}  // namespace

bool Open() {
    if (g_block.data) return true;
    const std::size_t tls = (TlsStream::memory_needed() + 31) & ~std::size_t(31);
    const std::size_t answer = (kAnswerBytes + 31) & ~std::size_t(31);
    const std::size_t total = tls + answer + kRoomListMaxEntries * sizeof(RoomListing);
    g_block.data = skin::Mem2Alloc(total, skin::Mem2Part::Downloads);
    if (!g_block.data) return false;
    g_block.bytes = total;
    g_block.tls = g_block.data;
    g_block.tls_bytes = tls;
    g_block.answer = g_block.data + tls;
    g_block.listing = reinterpret_cast<RoomListing*>(g_block.data + tls + answer);
    for (std::size_t i = 0; i < kRoomListMaxEntries; ++i) new (g_block.listing + i) RoomListing{};
    return true;
}

void Close() {
    StopJob();
    g_wanted = false;
    g_state = State::Idle;
    g_count = 0;
    if (g_block.data && skin::Mem2Release(g_block.data, g_block.bytes)) g_block = Block{};
}

void Request(const std::string& game_id, std::uint8_t revision) {
    StopJob();
    g_game_id = game_id;
    g_revision = revision;
    g_count = 0;
    g_timed_out = false;
    g_wanted = g_block.data != nullptr;
    g_state = g_wanted ? State::Loading : State::Failed;
}

State Poll() {
    if (g_wanted) {
        // The menu's other network work makes way: its retry and the
        // downloads that can be stopped end within a tenth of a second. Not
        // the update pack's, which is only tried again at the next start:
        // the list waits for it, and a code can be typed meanwhile.
        if (!UpdatePacksBusy()) NetCancelBackground();
        if (!NetBackgroundBusy()) {
            g_wanted = false;
            g_finished.store(false);
            g_asked.store(false);
            g_success = false;
            g_running = NetRunInBackground(Job, true, false);
            if (!g_running) g_state = State::Failed;
        }
    } else if (g_running) {
        if (g_finished.load()) {
            g_running = false;
            g_state = g_success ? State::Ready : State::Failed;
        } else if (!g_timed_out && g_asked.load() &&
                   // Signed: a start time ahead of now counts as no time
                   // passed, and the clock's wrap still comes out right.
                   static_cast<std::int32_t>(NowMs() - g_asked_at_ms.load()) >
                       static_cast<std::int32_t>(kRequestLimitMs)) {
            g_timed_out = true;
            logf("Public rooms: no answer in %u s; given up\n", kRequestLimitMs / 1000);
            NetCancelBackground();
        }
    }
    return g_state;
}

const RoomListing* Listing(std::size_t& count) {
    count = g_state == State::Ready ? g_count : 0;
    return g_block.listing;
}

}  // namespace riftwii::wii::rooms

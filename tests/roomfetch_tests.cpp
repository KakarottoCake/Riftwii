// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// When the GameCube LAN join page's room list (wii/online/roomfetch.cpp) gets
// the network's thread from another job, against a mock of that thread.
#include "roomfetch.hpp"

#include <ogc/lwp_watchdog.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "httpmem.hpp"
#include "log.hpp"
#include "netsock.hpp"
#include "online.hpp"
#include "skin.hpp"
#include "tls.hpp"

u64 meetsession_test_time = 0;

namespace {

int failures = 0;

#define CHECK(x)                                                              \
    do {                                                                      \
        if (!(x)) {                                                           \
            std::printf("%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #x); \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

bool other_job = false;  // someone else's job has the thread
bool packs_job = false;  // and it is the update pack's
std::atomic<int> cancels{0};
int waits = 0;
int requests = 0;
std::vector<std::uint8_t> block;
// With `slow`, the job gets a thread and its request only ends some time
// after it is cancelled.
bool slow = false;
std::atomic<bool> request_ended{false};
std::thread worker;

}  // namespace

namespace riftwii::wii {

void logf(const char*, ...) {}

bool NetStart(std::string&, bool) { return true; }
bool NetBackgroundBusy() { return other_job; }
void NetWaitForBackground() { ++waits; }
void NetCancelBackground() { ++cancels; }
bool NetRunInBackground(void (*job)(), bool, bool) {
    if (other_job) return false;
    cancels = 0;  // from here on they are for this job
    if (slow) worker = std::thread(job);
    else job();
    return true;
}
bool UpdatePacksBusy() { return packs_job; }
std::size_t TlsStream::memory_needed() { return 1024; }

bool HttpGetInMemory(const std::string&, MemoryGet& get, std::string&, int, const HttpProgress&, HttpRedirects) {
    ++requests;
    CHECK(get.can_stop);  // or a real request sits out the cancel
    if (slow) {
        for (int ms = 0; cancels.load() == 0 && ms < 5000; ++ms) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        get.buffer[0] = 0;  // the block must still be there
        request_ended.store(true);
        return false;
    }
    const char answer[] = "{\"rooms\":[]}";
    std::memcpy(get.buffer, answer, sizeof(answer) - 1);
    get.body_offset = 0;
    get.body_length = sizeof(answer) - 1;
    return true;
}

namespace skin {
u8* Mem2Alloc(std::size_t bytes, Mem2Part) {
    block.assign(bytes + 32, 0);
    const std::size_t past = reinterpret_cast<std::uintptr_t>(block.data()) % 32;
    return block.data() + (past ? 32 - past : 0);
}
bool Mem2Release(u8*, std::size_t) { return true; }
}  // namespace skin

}  // namespace riftwii::wii

using namespace riftwii::wii;

namespace {

void begin(bool other, bool packs) {
    other_job = other;
    packs_job = packs;
    cancels = 0;
    waits = requests = 0;
    CHECK(rooms::Open());
    rooms::Request("GM4E01", 0);
}

// The update pack is only tried again at the next start: the list waits.
void test_update_pack_is_waited_for() {
    begin(true, true);
    for (int turn = 0; turn < 5; ++turn) CHECK(rooms::Poll() == rooms::State::Loading);
    CHECK(cancels == 0 && requests == 0);
    // It ends: the list is asked for by itself.
    other_job = packs_job = false;
    rooms::Poll();
    CHECK(rooms::Poll() == rooms::State::Ready);
    CHECK(requests == 1);
    rooms::Close();
}

// Leaving the page while it waits leaves the pack alone too.
void test_leaving_keeps_the_pack() {
    begin(true, true);
    rooms::Poll();
    rooms::Close();
    CHECK(cancels == 0 && requests == 0);
}

// Any other job that can be stopped still makes way.
void test_other_jobs_make_way() {
    begin(true, false);
    CHECK(rooms::Poll() == rooms::State::Loading);
    CHECK(cancels == 1 && requests == 0);
    other_job = false;
    rooms::Poll();
    CHECK(rooms::Poll() == rooms::State::Ready);
    CHECK(requests == 1);
    rooms::Close();
}

// Between the list's end and the page's next look, the drive scan can take
// the thread for a download that can't be stopped: the menu must not wait.
void test_a_later_job_is_left_alone() {
    for (const bool leave : {true, false}) {
        begin(false, false);
        rooms::Poll();  // the mock's job ends at once
        CHECK(requests == 1);
        other_job = true;
        cancels = 0;
        waits = 0;
        if (!leave) CHECK(rooms::Poll() == rooms::State::Ready);
        rooms::Close();
        CHECK(cancels == 0 && waits == 0);
    }
}

// Leaving in the middle of the download stops it and waits for its end, but
// never for the network's thread, which may have another job right after.
void test_leaving_stops_the_download() {
    slow = true;
    request_ended.store(false);
    begin(false, false);
    CHECK(rooms::Poll() == rooms::State::Loading);
    rooms::Close();
    CHECK(request_ended.load());
    CHECK(cancels == 1 && waits == 0);
    if (worker.joinable()) worker.join();
    slow = false;
}

}  // namespace

int main() {
    test_update_pack_is_waited_for();
    test_leaving_keeps_the_pack();
    test_other_jobs_make_way();
    test_a_later_job_is_left_alone();
    test_leaving_stops_the_download();
    if (failures == 0) std::printf("roomfetch: all tests passed\n");
    return failures == 0 ? 0 : 1;
}

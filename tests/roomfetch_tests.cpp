// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// When the GameCube LAN join page's room list (wii/online/roomfetch.cpp) gets
// the network's thread from another job, against a mock of that thread.
#include "roomfetch.hpp"

#include <ogc/lwp_watchdog.h>

#include <cstdio>
#include <cstring>
#include <string>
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
int cancels = 0;
int waits = 0;
int requests = 0;
std::vector<std::uint8_t> block;

}  // namespace

namespace riftwii::wii {

void logf(const char*, ...) {}

bool NetStart(std::string&, bool) { return true; }
bool NetBackgroundBusy() { return other_job; }
void NetWaitForBackground() { ++waits; }
void NetCancelBackground() { ++cancels; }
bool NetRunInBackground(void (*job)(), bool, bool) {
    if (other_job) return false;
    job();
    return true;
}
bool UpdatePacksBusy() { return packs_job; }
std::size_t TlsStream::memory_needed() { return 1024; }

bool HttpGetInMemory(const std::string&, MemoryGet& get, std::string&, int, const HttpProgress&, HttpRedirects) {
    ++requests;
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
    cancels = waits = requests = 0;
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
        cancels = waits = 0;
        if (!leave) CHECK(rooms::Poll() == rooms::State::Ready);
        rooms::Close();
        CHECK(cancels == 0 && waits == 0);
    }
}

}  // namespace

int main() {
    test_update_pack_is_waited_for();
    test_leaving_keeps_the_pack();
    test_other_jobs_make_way();
    test_a_later_job_is_left_alone();
    if (failures == 0) std::printf("roomfetch: all tests passed\n");
    return failures == 0 ? 0 : 1;
}

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The random pool (wii/online/entropy.cpp) with a made-up console, clock and
// card folder: whichever call comes first, the console's ID and settings and
// the card's seed file are in the pool before anything is taken from it, and
// a seed file the pool has not read stays on the card as it was.
//
// The pool lives as long as the program, so each start is a run of its own:
// the test runs itself with the start's steps as arguments.
#include <sys/stat.h>
#include <unistd.h>

#include <gccore.h>
#include <ogc/conf.h>
#include <ogc/isfs.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <string>

#include "entropy.hpp"
#include "log.hpp"
#include "nanduse.hpp"
#include "online.hpp"

namespace {

constexpr const char* kSeedFile = "sd:/riftwii/seed.bin";  // under the test's own folder
u32 g_console = 0;
u64 g_clock = 0;
int g_locks_held = 0;
bool g_locks_ok = true;

void write_seed(const std::string& bytes) {
    std::remove(kSeedFile);
    if (FILE* f = std::fopen(kSeedFile, "wb")) {
        std::fwrite(bytes.data(), 1, bytes.size(), f);
        std::fclose(f);
    }
}

std::string read_seed() {
    std::string bytes;
    if (FILE* f = std::fopen(kSeedFile, "rb")) {
        char buffer[64];
        bytes.assign(buffer, std::fread(buffer, 1, sizeof(buffer), f));
        std::fclose(f);
    }
    return bytes;
}

bool can_read_seed() {
    FILE* f = std::fopen(kSeedFile, "rb");
    if (f != nullptr) std::fclose(f);
    return f != nullptr;
}

}  // namespace

// The clock stands still, so what is taken differs only by what was stirred.
u64 gettime() { return g_clock; }

s32 ES_GetDeviceID(u32* id) {
    *id = g_console;
    return 0;
}
s32 CONF_Init() { return 0; }
s32 CONF_GetLength(const char*) { return 4; }
s32 CONF_Get(const char*, void* buffer, u32 length) {
    std::memset(buffer, 0x5A, length);
    return 0;
}
s32 ISFS_Open(const char*, u8) { return -106; }  // no network connections saved
s32 ISFS_Read(s32, void*, u32) { return -1; }
s32 ISFS_Close(s32) { return 0; }

s32 LWP_MutexInit(mutex_t* mutex, bool) {
    static u32 made = 0;
    *mutex = ++made;
    return 0;
}
s32 LWP_MutexLock(mutex_t mutex) {
    // Not recursive on the Wii: a second lock by the same thread hangs.
    const int bit = 1 << mutex;
    if (mutex == LWP_MUTEX_NULL || (g_locks_held & bit) != 0) g_locks_ok = false;
    g_locks_held |= bit;
    return 0;
}
s32 LWP_MutexUnlock(mutex_t mutex) {
    g_locks_held &= ~(1 << mutex);
    return 0;
}

namespace riftwii::wii {
s32 NandOpen() { return 0; }
void NandClose() {}
CardWriteHold::CardWriteHold() {}
CardWriteHold::~CardWriteHold() {}
void logf(const char* format, ...) {
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
}
}  // namespace riftwii::wii

namespace {

// One start: `console` is its ID, and the steps are s (EntropyStart),
// t (EntropyTake, printed) and r (the card's file can be read from now on).
int run_start(const char* console, const char* steps) {
    g_console = static_cast<u32>(std::strtoul(console, nullptr, 16));
    g_clock = 1000;
    for (const char* step = steps; *step != '\0'; ++step) {
        if (*step == 's') riftwii::wii::EntropyStart();
        if (*step == 'r') chmod(kSeedFile, 0600);
        if (*step == 't') {
            unsigned char taken[48];
            riftwii::wii::EntropyTake(taken, sizeof(taken));
            for (unsigned char byte : taken) std::printf("%02x", byte);
            std::printf("\n");
        }
    }
    return g_locks_ok && g_locks_held == 0 ? 0 : 1;
}

std::string g_self;
int g_failures = 0;

#define EXPECT_TRUE(cond) expect((cond), #cond, __LINE__)
void expect(bool ok, const char* what, int line) {
    if (ok) return;
    ++g_failures;
    std::cerr << "line " << line << ": " << what << std::endl;
}

std::string start(const char* console, const char* steps) {
    const std::string command = "\"" + g_self + "\" " + console + " " + steps;
    std::string output;
    FILE* pipe = popen(command.c_str(), "r");
    EXPECT_TRUE(pipe != nullptr);
    if (pipe == nullptr) return output;
    char line[256];
    while (std::fgets(line, sizeof(line), pipe) != nullptr) output += line;
    EXPECT_TRUE(pclose(pipe) == 0);
    return output;
}

const std::string kOneSeed(32, '\x11');
const std::string kOtherSeed(32, '\x22');

// Bytes taken with no EntropyStart before them.
void test_take_starts_the_pool() {
    write_seed(kOneSeed);
    const std::string first = start("1111", "t");
    EXPECT_TRUE(first.size() == 97);
    const std::string renewed = read_seed();
    EXPECT_TRUE(renewed.size() == 32 && renewed != kOneSeed);
    EXPECT_TRUE(first.find('\n') == 96);

    // The same start again gives the same bytes here, as the clock stands
    // still: what differs below comes from the one thing changed.
    write_seed(kOneSeed);
    EXPECT_TRUE(start("1111", "t") == first);
    write_seed(kOtherSeed);
    EXPECT_TRUE(start("1111", "t") != first);
    write_seed(kOneSeed);
    EXPECT_TRUE(start("2222", "t") != first);

    // It is the menu's start, only later.
    write_seed(kOneSeed);
    EXPECT_TRUE(start("1111", "st") == first);
    // The next start, with the file this one left, gives others.
    EXPECT_TRUE(start("1111", "t") != first);
}

void test_first_seed_file_is_made() {
    std::remove(kSeedFile);
    start("1111", "t");
    EXPECT_TRUE(read_seed().size() == 32);
    // One cut short is replaced by a whole one.
    write_seed("short");
    start("1111", "t");
    EXPECT_TRUE(read_seed().size() == 32);
}

void test_unread_seed_file_stays() {
    write_seed(kOneSeed);
    chmod(kSeedFile, 0200);  // it can be written, not read
    if (can_read_seed()) {
        std::cout << "entropy: file permissions do not apply here; the unread file is not checked" << std::endl;
        return;
    }
    start("1111", "t");
    start("1111", "stt");
    chmod(kSeedFile, 0600);
    EXPECT_TRUE(read_seed() == kOneSeed);

    // Once it can be read, the next bytes have it and it is renewed.
    chmod(kSeedFile, 0200);
    const std::string with_one = start("1111", "srt");
    EXPECT_TRUE(read_seed().size() == 32 && read_seed() != kOneSeed);
    write_seed(kOtherSeed);
    chmod(kSeedFile, 0200);
    EXPECT_TRUE(start("1111", "srt") != with_one);
}

// A start stirs in the real clock's second (std::time), which the test
// can't hold still as it does gettime(). Checks that compare two starts
// are run again when the second turned over while they ran, so they don't
// fail once in a while on a slow machine.
void in_one_second(void (*checks)()) {
    for (int attempt = 0;; ++attempt) {
        const int failures_before = g_failures;
        const std::time_t began = std::time(nullptr);
        checks();
        if (g_failures == failures_before || std::time(nullptr) == began || attempt == 4) return;
        std::cerr << "the clock's second turned over during these checks; they run again" << std::endl;
        g_failures = failures_before;
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 3) return run_start(argv[1], argv[2]);
    g_self = argv[0];
    mkdir("sd:", 0777);
    mkdir("sd:/riftwii", 0777);
    in_one_second(test_take_starts_the_pool);
    test_first_seed_file_is_made();
    test_unread_seed_file_stays();
    std::remove(kSeedFile);
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed" << std::endl;
        return 1;
    }
    std::cout << "entropy: all checks passed" << std::endl;
    return 0;
}

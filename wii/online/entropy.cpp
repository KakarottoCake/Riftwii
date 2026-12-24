// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "entropy.hpp"

#include <gccore.h>
#include <ogc/conf.h>
#include <ogc/isfs.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <ctime>

#include "bearssl.h"
#include "log.hpp"
#include "nanduse.hpp"
#include "online.hpp"

namespace riftwii::wii {

namespace {

constexpr const char* kSeedFile = "sd:/riftwii/seed.bin";
constexpr std::size_t kPoolBytes = 32;

// The GUI thread stirs in the Remotes every frame while a download thread
// takes a seeding: one lock for both.
mutex_t g_lock = LWP_MUTEX_NULL;
unsigned char g_pool[kPoolBytes] = {};
std::uint64_t g_count = 0;

// The seed file is written outside g_lock, so the GUI thread's stirring
// never waits on the card. This one is held across a seeding and its
// file's write, so two seedings write their files in the order they were
// made, and the newest is the one left on the card.
mutex_t g_file_lock = LWP_MUTEX_NULL;

// Whether the start's inputs are in the pool (StartLocked), and whether the
// card's seed file is: read into the pool, or known not to exist. Until
// then the file is left as it is, so a pool that never had what it holds
// cannot replace it. Both under g_file_lock.
bool g_started = false;
bool g_seed_file_settled = false;

// Both made by the first call here (EntropyStart, or the first EntropyTake
// of a start without the menu), on the main thread before any other thread
// takes them.
struct Locked {
    explicit Locked(mutex_t& lock = g_lock) : lock_(lock) {
        if (lock_ == LWP_MUTEX_NULL) LWP_MutexInit(&lock_, false);
        LWP_MutexLock(lock_);
    }
    ~Locked() { LWP_MutexUnlock(lock_); }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;

private:
    mutex_t& lock_;
};

// pool = SHA-256(pool, label, count, time base, data). Under the lock.
void Stir(const char* label, const void* data, std::size_t size) {
    br_sha256_context hash;
    br_sha256_init(&hash);
    br_sha256_update(&hash, g_pool, sizeof(g_pool));
    br_sha256_update(&hash, label, std::strlen(label));
    const std::uint64_t count = ++g_count;
    const u64 now = gettime();
    br_sha256_update(&hash, &count, sizeof(count));
    br_sha256_update(&hash, &now, sizeof(now));
    if (data != nullptr && size != 0) br_sha256_update(&hash, data, size);
    br_sha256_out(&hash, g_pool);
}

// SHA-256(pool, label, count) into `out`, without moving the pool.
void Derive(const char* label, unsigned char out[kPoolBytes]) {
    br_sha256_context hash;
    br_sha256_init(&hash);
    br_sha256_update(&hash, g_pool, sizeof(g_pool));
    br_sha256_update(&hash, label, std::strlen(label));
    br_sha256_update(&hash, &g_count, sizeof(g_count));
    br_sha256_out(&hash, out);
}

// Writes the next seed file, made from the pool by Derive("seed file")
// under g_lock: not the pool itself, so what the card holds says nothing
// about the seedings already given out. Called without g_lock (the GUI
// thread stirs in the Remotes under it every frame, and a card write could
// hold a frame back), with g_file_lock held by the caller, and under a
// card hold, so the power button waits for it rather than unmounting the
// card mid-write (NEW-02).
// Leaves a file the pool has not read as it is (g_seed_file_settled).
void WriteSeedFile(unsigned char next[kPoolBytes]) {
    if (g_seed_file_settled) {
        CardWriteHold hold;
        if (FILE* f = std::fopen(kSeedFile, "wb")) {
            const bool ok = std::fwrite(next, 1, kPoolBytes, f) == kPoolBytes;
            if (std::fclose(f) != 0 || !ok) std::remove(kSeedFile);
        }
    }
    std::memset(next, 0, kPoolBytes);
}

// The buffer the console's settings are read into, borrowed from the heap
// for the start's one read rather than kept in .bss, where its 8 KiB held
// the test build past the pinned buffers at 0x80FFC000 (#709). Big enough
// for the network connections (0x1B5C) and any SYSCONF value read here.
constexpr u32 kSettingsBufferBytes = 0x2000;

// The Wii's network connections as the Wii Menu saved them (three
// profiles: SSIDs, keys, addresses), the NAND's own file, not SYSCONF.
// Whether it was read.
bool StirNetworkConfig(unsigned char* buffer) {
    constexpr u32 kConfigBytes = 0x1B5C;
    static_assert(kConfigBytes <= kSettingsBufferBytes, "the network connections fit the settings buffer");
    if (NandOpen() < 0) return false;
    bool read = false;
    const s32 fd = ISFS_Open("/shared2/sys/net/02/config.dat", ISFS_OPEN_READ);
    if (fd >= 0) {
        const s32 got = ISFS_Read(fd, buffer, kConfigBytes);
        ISFS_Close(fd);
        if (got > 0) {
            Stir("network config", buffer, static_cast<std::size_t>(got));
            read = true;
        }
        std::memset(buffer, 0, kConfigBytes);
    }
    NandClose();
    return read;
}

// What this console's settings hold that another's does not: the
// addresses of the Wii Remotes paired with it (SYSCONF's BT.DINF), its
// nickname (IPL.NIK) and its network connections (StirNetworkConfig). Not
// secret, but not the clock: with no SD card there is no seed file, and
// the console's 32-bit ID was all the start had besides the time (CAV-03).
// Under the lock; returns how many were found.
unsigned StirConsoleSettings() {
    // ISFS reads need a 32-byte aligned buffer. With no memory for it the
    // start goes on with the clock, the console's ID and the seed file.
    unsigned char* buffer = static_cast<unsigned char*>(memalign(32, kSettingsBufferBytes));
    if (!buffer) {
        logf("Random numbers: no memory to read the console's settings; the start uses the clock, the console's ID and the seed file\n");
        return 0;
    }
    unsigned found = StirNetworkConfig(buffer) ? 1 : 0;
    if (CONF_Init() >= 0) {
        static const char* const kNames[] = {"BT.DINF", "IPL.NIK"};
        for (const char* name : kNames) {
            const s32 length = CONF_GetLength(name);
            if (length <= 0 || static_cast<u32>(length) > kSettingsBufferBytes) continue;
            if (CONF_Get(name, buffer, static_cast<u32>(length)) < 0) continue;
            Stir(name, buffer, static_cast<std::size_t>(length));
            std::memset(buffer, 0, kSettingsBufferBytes);
            ++found;
        }
    }
    std::free(buffer);
    return found;
}

// The clock and the console's ID and settings into the pool. Returns how
// many of the settings went in.
unsigned StirConsole() {
    Locked lock;
    const std::time_t now = std::time(nullptr);
    Stir("start", &now, sizeof(now));
    u32 console = 0;
    if (ES_GetDeviceID(&console) >= 0) Stir("console", &console, sizeof(console));
    return StirConsoleSettings();
}

// The card's seed file into the pool, when it can be read. Whether there
// was a whole one. With g_file_lock held; the card is read outside g_lock.
bool StirSeedFile() {
    errno = 0;
    FILE* f = std::fopen(kSeedFile, "rb");
    if (f == nullptr) {
        // Not there yet: the first one can be made. Any other failure (no
        // card mounted, a card that does not answer) says nothing about it.
        g_seed_file_settled = errno == ENOENT || errno == ENOTDIR;
        return false;
    }
    unsigned char saved[kPoolBytes];
    const std::size_t got = std::fread(saved, 1, sizeof(saved), f);
    // A file cut short still counts, for what it holds, and is replaced.
    g_seed_file_settled = got == sizeof(saved) || std::ferror(f) == 0;
    std::fclose(f);
    if (got != 0) {
        Locked lock;
        Stir("seed file", saved, got);
    }
    std::memset(saved, 0, sizeof(saved));
    return got == sizeof(saved);
}

// `size` bytes of seeding into `to`, each block from a pool that has moved
// on; `next` gets the seed file that follows them.
void TakeLocked(unsigned char* to, std::size_t size, unsigned char next[kPoolBytes]) {
    Locked lock;
    Stir("take", nullptr, 0);
    while (size != 0) {
        unsigned char block[kPoolBytes];
        Derive("output", block);
        const std::size_t n = size < sizeof(block) ? size : sizeof(block);
        std::memcpy(to, block, n);
        to += n;
        size -= n;
        Stir("given", nullptr, 0);
    }
    Derive("seed file", next);
}

// The start's stirring, with g_file_lock held.
void StartLocked() {
    const unsigned settings = StirConsole();
    const bool had = StirSeedFile();
    g_started = true;
    unsigned char next[kPoolBytes];
    {
        Locked lock;
        Derive("seed file", next);
    }
    // Replaced at once: a start that stops before its first connection
    // must not leave the next start the same file.
    WriteSeedFile(next);
    const char* sources = "from the console, its settings and the clock (the card's seed file can't be read)";
    if (had) {
        sources = "from the card's seed file, the console, its settings and the clock";
    } else if (g_seed_file_settled) {
        sources = "from the console, its settings and the clock (no seed file yet; one is made now)";
    }
    logf("TLS: random seed %s (%u of the console's settings)\n", sources, settings);
}

}  // namespace

void EntropyStart() {
    Locked file_lock(g_file_lock);
    StartLocked();
}

void EntropyAdd(const void* data, std::size_t size) {
    Locked lock;
    Stir("event", data, size);
}

void EntropyTake(void* out, std::size_t size) {
    Locked file_lock(g_file_lock);
    if (!g_started) {
        // A start without the menu (docs/HEADLESS.md) or the test driver.
        StartLocked();
    } else if (!g_seed_file_settled) {
        // The card may have been mounted since the start.
        StirSeedFile();
    }
    unsigned char next[kPoolBytes];
    TakeLocked(static_cast<unsigned char*>(out), size, next);
    WriteSeedFile(next);
}

}  // namespace riftwii::wii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "entropy.hpp"

#include <gccore.h>
#include <ogc/conf.h>
#include <ogc/irq.h>
#include <ogc/isfs.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>

#include <cerrno>
#include <sys/stat.h>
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
#include "riftwii/dnsquery.hpp"
#include "riftwii/seedfile.hpp"

namespace riftwii::wii {

namespace {

constexpr const char* kSeedFolder = "sd:/riftwii";
constexpr const char* kSeedFile = "sd:/riftwii/seed.bin";
// A seed an interrupted start left here is read like the seed file's and
// never written by a refresh.
constexpr const char* kSeedTemp = "sd:/riftwii/seed.tmp";
// The next seed is written here first, re-read and renamed over the seed
// file, so a short write or a failed close never costs the card a seed
// (seedfile.hpp's one rule).
constexpr const char* kSeedStaging = "sd:/riftwii/seed.new";
// A second staging name, for when seed.new cannot be read (seedfile.hpp).
constexpr const char* kSeedAlt = "sd:/riftwii/seed.alt";
constexpr seedfile::Paths kSeedPaths = {kSeedFile, kSeedTemp, kSeedStaging, kSeedAlt};
constexpr std::size_t kPoolBytes = 32;

// The GUI thread stirs in the Remotes every frame while a download thread
// takes a seeding: one lock for both.
mutex_t g_lock = LWP_MUTEX_NULL;
unsigned char g_pool[kPoolBytes] = {};
std::uint64_t g_count = 0;
// Set once the start has stirred in the clock and the console: before
// that the pool is still all zeros. Read and written under g_file_lock,
// which every start and take holds, so the pool starts exactly once.
bool g_started = false;
// How many sources the start found that a stranger far from this Wii
// can't read or guess: the card's seed file, but only one that a seeded
// pool made (seedfile.hpp: its mark), the paired Wii Remotes (BT.DINF:
// their Bluetooth addresses and names) and the saved network connections
// (StirConsoleSettings). These are not secret from everyone: the remotes'
// addresses go out over the air, and anyone on the same Wi-Fi knows its
// key, so someone nearby or on that network may guess them. That limit is
// accepted and written down in docs/NETSHARES.md. The nickname goes into
// the pool but is no source: it is often a default. The clock and the
// console's 32-bit ID go in too but don't count: the time is guessable to
// within seconds and the ID is no secret. Zero means EntropySeeded says no.
unsigned g_sources = 0;

// The seed file is written outside g_lock, so the GUI thread's stirring
// never waits on the card. This one is held across a seeding and its
// file's write, so two seedings write their files in the order they were
// made, and the newest is the one left on the card.
mutex_t g_file_lock = LWP_MUTEX_NULL;

// Makes `lock` the first time any thread needs it. The menu's main thread
// usually gets there first (EntropyStart), but a test build's autorun or a
// headless start can reach a take first from a download or share thread,
// so two threads may race here: each makes a mutex outside the interrupt
// lock (LWP_MutexInit may allocate), and only the first one stored with
// interrupts off is kept; the loser's is destroyed. With interrupts off no
// other thread runs on the Wii's one core, so the check and the store are
// one step.
void EnsureMutex(mutex_t& lock) {
    if (lock != LWP_MUTEX_NULL) return;
    mutex_t made = LWP_MUTEX_NULL;
    if (LWP_MutexInit(&made, false) < 0) return;
    const u32 level = IRQ_Disable();
    const bool won = lock == LWP_MUTEX_NULL;
    if (won) lock = made;
    IRQ_Restore(level);
    if (!won) LWP_MutexDestroy(made);
}

struct Locked {
    explicit Locked(mutex_t& lock = g_lock) : lock_(lock) {
        EnsureMutex(lock_);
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

// The card, for seedfile::replace.
class CardSeedStore final : public seedfile::Store {
public:
    seedfile::ReadResult read(const char* path, std::uint8_t* out, std::size_t capacity, std::size_t& got) override {
        got = 0;
        FILE* f = std::fopen(path, "rb");
        if (!f) {
            // Absent only when the folder is there to say so: with no card
            // or no riftwii folder, the file may be there, out of reach.
            struct stat folder;
            if (errno == ENOENT && stat(kSeedFolder, &folder) == 0) return seedfile::ReadResult::Absent;
            return seedfile::ReadResult::Error;
        }
        got = std::fread(out, 1, capacity, f);
        const bool failed = std::ferror(f) != 0;
        std::fclose(f);
        return failed ? seedfile::ReadResult::Error : seedfile::ReadResult::Ok;
    }
    bool write(const char* path, const std::uint8_t* data, std::size_t size) override {
        FILE* f = std::fopen(path, "wb");
        if (!f) return false;
        bool ok = std::fwrite(data, 1, size, f) == size;
        ok = std::fflush(f) == 0 && ok;
        return std::fclose(f) == 0 && ok;
    }
    bool rename(const char* from, const char* to) override { return std::rename(from, to) == 0; }
    bool remove(const char* path) override { return std::remove(path) == 0; }
};

// Writes the next seed file, made from the pool by Derive("seed file")
// under g_lock: not the pool itself, so what the card holds says nothing
// about the seedings already given out. Called without g_lock (the GUI
// thread stirs in the Remotes under it every frame, and a card write could
// hold a frame back), with g_file_lock held by the caller, and under a
// card hold, so the power button waits for it rather than unmounting the
// card mid-write (NEW-02).
seedfile::Refresh WriteSeedFile(unsigned char next[kPoolBytes], bool qualifying) {
    // After a refresh that kept the files as they are, the next take that
    // tries the card again is a minute away (seedfile::KeptPause).
    static seedfile::KeptPause pause;
    const std::uint64_t now = ticks_to_millisecs(gettime());
    seedfile::Refresh result = seedfile::Refresh::Kept;
    if (pause.due(now)) {
        CardWriteHold hold;
        std::uint8_t bytes[seedfile::kMaxFileBytes];
        const std::size_t count = seedfile::encode(next, qualifying, bytes);
        CardSeedStore store;
        result = seedfile::refresh(store, kSeedPaths, bytes, count);
        if (pause.note(result, now)) {
            logf("TLS: the card's seed file was not renewed: a marked or unreadable seed file (or no card) is kept as it is\n");
        } else if (result == seedfile::Refresh::Failed) {
            logf("TLS: the card's seed file could not be renewed (the files that were there stay)\n");
        }
        std::memset(bytes, 0, sizeof(bytes));
    }
    std::memset(next, 0, kPoolBytes);
    return result;
}

// The buffer the console's settings are read into, borrowed from the heap
// for the start's one read rather than kept in .bss, where its 8 KiB held
// the test build past the pinned buffers at 0x80FFC000 (#709). Big enough
// for the network connections (0x1B5C) and any SYSCONF value read here.
constexpr u32 kSettingsBufferBytes = 0x2000;

// The Wii's network connections as the Wii Menu saved them (three
// profiles: SSIDs, keys, addresses), the NAND's own file, not SYSCONF.
// Whether a connection is saved in it (the file read, and one of its three
// connections carries the Selected flag, dnsquery.hpp): an empty or
// factory file is stirred in all the same, but is no source.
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
            if (static_cast<std::size_t>(got) >= kNetConfigSize) {
                for (std::size_t i = 0; i < kNetConnectionCount; ++i) {
                    if ((buffer[kNetConfigHeaderSize + i * kNetConnectionSize] & kNetFlagSelected) != 0) read = true;
                }
            }
        }
        std::memset(buffer, 0, kConfigBytes);
    }
    NandClose();
    return read;
}

// What this console's settings hold that another's does not: the
// Wii Remotes paired with it (SYSCONF's BT.DINF, their Bluetooth addresses
// and names) and its network connections (StirNetworkConfig) both go in
// and count, as a stranger far away can't read them (someone nearby or on
// the same Wi-Fi might: see g_sources); its nickname (IPL.NIK) goes in but does not
// count, as it is guessable and often a default. With no SD card there is
// no seed file, and the console's 32-bit ID was all the start had besides
// the time (CAV-03). Under the lock; returns how many sources were found.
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
        static const struct { const char* name; bool counts; } kNames[] = {
            {"BT.DINF", true}, {"IPL.NIK", false}};
        for (const auto& item : kNames) {
            const char* name = item.name;
            const s32 length = CONF_GetLength(name);
            if (length <= 0 || static_cast<u32>(length) > kSettingsBufferBytes) continue;
            if (CONF_Get(name, buffer, static_cast<u32>(length)) < 0) continue;
            Stir(name, buffer, static_cast<std::size_t>(length));
            // BT.DINF's first byte is the number of registered remotes
            // (libogc's conf_pads): none paired is stirred in, no source.
            const bool paired = buffer[0] >= 1 && buffer[0] <= 10;
            std::memset(buffer, 0, kSettingsBufferBytes);
            if (item.counts && paired) ++found;
        }
    }
    std::free(buffer);
    return found;
}

// The clock, the console's ID and settings and the card's seed file into
// the pool; `next` gets the seed file that replaces it, `settings` how
// many of the console's settings went in. Whether there was a seed file.
bool StirStart(unsigned char next[kPoolBytes], unsigned& settings) {
    Locked lock;
    const std::time_t now = std::time(nullptr);
    Stir("start", &now, sizeof(now));
    u32 console = 0;
    if (ES_GetDeviceID(&console) >= 0) Stir("console", &console, sizeof(console));
    settings = StirConsoleSettings();
    std::uint8_t saved[kPoolBytes];
    bool qualifying = false;
    // The best whole seed of the seed file, its temp and the staged one: a
    // marked seed before an unmarked one, whichever file holds it.
    CardSeedStore store;
    const bool had = seedfile::load(store, kSeedPaths, saved, qualifying);
    if (had) Stir("seed file", saved, sizeof(saved));
    std::memset(saved, 0, sizeof(saved));
    Derive("seed file", next);
    // The file is a source only when it was made from one (its mark): a
    // file written from the clock and the console's ID alone adds nothing
    // a bystander couldn't guess, however many starts have passed.
    g_sources = (had && qualifying ? 1u : 0u) + settings;
    return had;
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

// The start itself: called with g_file_lock held, by whichever of
// EntropyStart and EntropyTake comes first.
void StartLocked() {
    if (g_started) return;
    unsigned char next[kPoolBytes];
    unsigned settings = 0;
    const bool had = StirStart(next, settings);
    g_started = true;
    // Replaced at once: a start that stops before its first connection
    // must not leave the next start the same file.
    const seedfile::Refresh written = WriteSeedFile(next, g_sources != 0);
    logf("TLS: random seed %s (%u of the console's settings)\n",
         had ? "from the card's seed file, the console, its settings and the clock"
             : written == seedfile::Refresh::Written
                 ? "from the console, its settings and the clock (no seed file yet; one is made now)"
                 : "from the console, its settings and the clock (no seed file, and none could be made)",
         settings);
}

}  // namespace

void EntropyStart() {
    Locked file_lock(g_file_lock);
    StartLocked();
}

bool EntropySeeded() {
    Locked file_lock(g_file_lock);
    StartLocked();
    return g_sources != 0;
}

void EntropyAdd(const void* data, std::size_t size) {
    Locked lock;
    Stir("event", data, size);
}

void EntropyTake(void* out, std::size_t size) {
    // The menu starts the pool with its session log (main.cpp), but a test
    // build's autorun and a headless start run without it, and an SMB
    // login's key exchange or a TLS handshake there still needs seeding
    // (#715: a share requiring signing failed its login in autorun). So the
    // first take starts it, under the same lock as EntropyStart, so it
    // starts once whichever thread gets there first.
    Locked file_lock(g_file_lock);
    StartLocked();
    unsigned char next[kPoolBytes];
    TakeLocked(static_cast<unsigned char*>(out), size, next);
    WriteSeedFile(next, g_sources != 0);
}

}  // namespace riftwii::wii

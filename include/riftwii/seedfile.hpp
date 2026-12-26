// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

// The card's random seed file (wii/online/entropy.cpp): 32 bytes of seed,
// and, only when the pool it came from had at least one source someone
// outside the Wii can't read or guess, a four-byte mark after them. A file
// without the mark (one from before the mark existed, or one made from the
// clock and the console's ID alone) still goes into the pool, but does not
// count as a source: the next start would otherwise turn "only guessable
// material" into "seeded" just because it had written a file itself.
namespace riftwii::seedfile {

constexpr std::size_t kSeedBytes = 32;
constexpr std::size_t kMarkBytes = 4;
constexpr std::size_t kMaxFileBytes = kSeedBytes + kMarkBytes;

inline const std::uint8_t* mark() {
    static const std::uint8_t bytes[kMarkBytes] = {'R', 'W', 'Q', '1'};
    return bytes;
}

// The bytes to write; returns their count (32, or 36 with the mark).
inline std::size_t encode(const std::uint8_t seed[kSeedBytes], bool qualifying,
                          std::uint8_t out[kMaxFileBytes]) {
    std::memcpy(out, seed, kSeedBytes);
    if (!qualifying) return kSeedBytes;
    std::memcpy(out + kSeedBytes, mark(), kMarkBytes);
    return kMaxFileBytes;
}

// What was read (`size` bytes, at most kMaxFileBytes). False when there is
// no whole seed; `qualifying` is true only for an exact seed-and-mark file.
inline bool decode(const std::uint8_t* data, std::size_t size, std::uint8_t seed[kSeedBytes],
                   bool& qualifying) {
    qualifying = false;
    if (size < kSeedBytes) return false;
    std::memcpy(seed, data, kSeedBytes);
    qualifying = size == kMaxFileBytes && std::memcmp(data + kSeedBytes, mark(), kMarkBytes) == 0;
    return true;
}

// One rule for the card's seed files (#751 review): a file that is marked
// or that could not be read is never overwritten or deleted unless a whole
// marked seed has already been written and re-read from somewhere else.
// Three names take part: the seed file, `temp` (a seed an earlier start
// left, read at start and never written by a refresh) and `staging`, where
// every refresh is written and checked before it replaces the seed file.
enum class ReadResult { Ok, Absent, Error };

class Store {
public:
    virtual ~Store() = default;
    // Reads up to `capacity` bytes of the file; Absent only when it is not there.
    virtual ReadResult read(const char* path, std::uint8_t* out, std::size_t capacity, std::size_t& got) = 0;
    // A whole file (open, write, flush, close) or false; a failure may leave a partial file.
    virtual bool write(const char* path, const std::uint8_t* data, std::size_t size) = 0;
    virtual bool rename(const char* from, const char* to) = 0;  // may fail onto an existing file (FAT)
    virtual bool remove(const char* path) = 0;
};

struct Paths {
    const char* seed;
    const char* temp;
    const char* staging;
    const char* alt;  // a second staging name, for when `staging` cannot be read
};

enum class Kind { Absent, Plain, Marked, Invalid, Unreadable };

struct Inspected {
    Kind kind = Kind::Absent;
    std::uint8_t seed[kSeedBytes] = {};
};

// Clears seed bytes from memory on every way out of a scope.
struct Wipe {
    void* at;
    std::size_t size;
    Wipe(void* where, std::size_t bytes) : at(where), size(bytes) {}
    ~Wipe() { std::memset(at, 0, size); }
    Wipe(const Wipe&) = delete;
    Wipe& operator=(const Wipe&) = delete;
};

inline Inspected inspect(Store& store, const char* path) {
    Inspected out;
    std::uint8_t data[kMaxFileBytes + 1] = {};
    Wipe wipe(data, sizeof(data));
    std::size_t got = 0;
    switch (store.read(path, data, sizeof(data), got)) {
    case ReadResult::Absent:
        return out;
    case ReadResult::Error:
        out.kind = Kind::Unreadable;
        return out;
    case ReadResult::Ok:
        break;
    }
    bool qualifying = false;
    // A longer file than this program writes is not one of its own.
    if (got > kMaxFileBytes || !decode(data, got, out.seed, qualifying)) {
        out.kind = Kind::Invalid;
    } else {
        out.kind = qualifying ? Kind::Marked : Kind::Plain;
    }
    return out;
}

inline bool protected_kind(Kind kind) { return kind == Kind::Marked || kind == Kind::Unreadable; }
inline bool whole_kind(Kind kind) { return kind == Kind::Marked || kind == Kind::Plain; }

// What start-up reads: the best whole seed of the three files, a marked
// one before an unmarked one whichever file holds it (the seed file first
// among equals). False when none is whole.
inline bool load(Store& store, const Paths& paths, std::uint8_t seed[kSeedBytes], bool& qualifying) {
    const char* names[4] = {paths.seed, paths.temp, paths.staging, paths.alt};
    Inspected found[4];
    for (int i = 0; i < 4; ++i) found[i] = inspect(store, names[i]);
    qualifying = false;
    bool had = false;
    for (const Kind want : {Kind::Marked, Kind::Plain}) {
        for (int i = 0; i < 4 && !had; ++i) {
            if (found[i].kind != want) continue;
            std::memcpy(seed, found[i].seed, kSeedBytes);
            qualifying = want == Kind::Marked;
            had = true;
        }
    }
    for (auto& one : found) std::memset(one.seed, 0, sizeof(one.seed));
    return had;
}

enum class Refresh { Written, Kept, Failed };

// How long a refresh that kept the files as they are holds the next ones
// back: not a card read on every take, but the card may be readable again
// (or put back) while the program runs, so not for good either. A refresh
// that Failed holds nothing back: the next take tries again, as the seed on
// the card should not stay the one already used.
class KeptPause {
public:
    static constexpr std::uint64_t kMilliseconds = 60 * 1000;
    // Whether a refresh is due at `now` (milliseconds of a clock that only goes up).
    bool due(std::uint64_t now) const { return !kept_ || now - since_ >= kMilliseconds; }
    // Notes a refresh's result; true for the first Kept in a row, the one worth logging.
    bool note(Refresh result, std::uint64_t now) {
        const bool first = result == Refresh::Kept && !kept_;
        kept_ = result == Refresh::Kept;
        since_ = now;
        return first;
    }

private:
    bool kept_ = false;
    std::uint64_t since_ = 0;
};

// Replaces the seed with `data` (`size` bytes as encode() made them): the
// new seed goes to `staging` (to `alt` while `staging` cannot be read and no
// whole marked seed exists, so that file is never written into, truncated or
// removed before then), is re-read, and only then replaces the seed file, so
// a failure at any step leaves the files that were there. An unmarked new
// seed is not promoted while any file is marked or unreadable (Kept). A whole
// marked file left in `temp`, `staging` or `alt` that is better than the seed
// file is promoted first. Once the seed file is a whole marked one, an
// unreadable `temp`, `staging` or `alt` file is removed: that is the way out
// of a card that keeps a file unreadable; until then an unreadable one keeps
// unmarked refreshes Kept, and a marked refresh stages around it. When the
// last rename fails the staged seed stays, a whole file the next start reads.
inline Refresh refresh(Store& store, const Paths& paths, const std::uint8_t* data, std::size_t size) {
    std::uint8_t unused[kSeedBytes] = {};
    Wipe wipe_unused(unused, sizeof(unused));
    bool new_marked = false;
    if (!decode(data, size, unused, new_marked)) return Refresh::Failed;
    Inspected seed = inspect(store, paths.seed);
    Inspected others[3] = {inspect(store, paths.temp), inspect(store, paths.staging), inspect(store, paths.alt)};
    const char* const other_names[3] = {paths.temp, paths.staging, paths.alt};
    Wipe wipe_seed(seed.seed, sizeof(seed.seed));
    struct OthersWipe {
        Inspected* list;
        ~OthersWipe() {
            for (int i = 0; i < 3; ++i) std::memset(list[i].seed, 0, sizeof(list[i].seed));
        }
    } wipe_all{others};
    Inspected& temp = others[0];
    Inspected& staging = others[1];
    Inspected& alt = others[2];

    // Puts a whole file in place of the seed file, which goes first.
    const auto promote = [&](int index, Kind from_kind) {
        if (seed.kind != Kind::Absent) {
            if (seed.kind == Kind::Unreadable && from_kind != Kind::Marked) return false;
            if (!store.remove(paths.seed)) return false;  // `from` stays, the seed file too
        }
        seed.kind = Kind::Absent;
        if (!store.rename(other_names[index], paths.seed)) return false;  // it stays, a whole seed
        seed.kind = from_kind;
        others[index].kind = Kind::Absent;
        return true;
    };
    for (int i = 0; i < 3 && seed.kind != Kind::Marked; ++i) {
        if (others[i].kind == Kind::Marked && !promote(i, Kind::Marked)) return Refresh::Failed;
    }
    if (seed.kind == Kind::Absent || seed.kind == Kind::Invalid) {
        // No whole seed file: a plain one left beside it stands in.
        for (int i = 0; i < 3; ++i) {
            if (others[i].kind != Kind::Plain) continue;
            if (!promote(i, Kind::Plain)) return Refresh::Failed;
            break;
        }
    }
    // A whole marked seed file is in place: a file beside it that cannot be
    // read is no longer the only copy of anything, so it goes.
    const auto drop_unreadable = [&]() {
        if (seed.kind != Kind::Marked) return;
        for (int i = 0; i < 3; ++i) {
            if (others[i].kind == Kind::Unreadable && store.remove(other_names[i])) others[i].kind = Kind::Absent;
        }
    };
    drop_unreadable();

    // An unmarked seed does not replace a marked or unreadable file, nor is
    // it written beside an unreadable staging file.
    if (!new_marked && (protected_kind(seed.kind) || protected_kind(temp.kind) ||
                        staging.kind == Kind::Unreadable || alt.kind == Kind::Unreadable)) {
        return Refresh::Kept;
    }
    // Where to stage: never into an unreadable file.
    const char* target = staging.kind != Kind::Unreadable ? paths.staging
                         : alt.kind != Kind::Unreadable ? paths.alt : nullptr;
    if (!target) return Refresh::Kept;

    std::uint8_t back[kMaxFileBytes + 1] = {};
    Wipe wipe_back(back, sizeof(back));
    std::size_t got = 0;
    const bool staged = store.write(target, data, size) &&
                        store.read(target, back, sizeof(back), got) == ReadResult::Ok &&
                        got == size && std::memcmp(back, data, size) == 0;
    if (!staged) {
        store.remove(target);  // ours (it was not unreadable); the other files are untouched
        return Refresh::Failed;
    }
    // A whole seed (marked, when the file it replaces was) exists elsewhere
    // now, so the seed file may go.
    if (seed.kind != Kind::Absent && !store.remove(paths.seed)) {
        store.remove(target);
        return Refresh::Failed;
    }
    if (!store.rename(target, paths.seed)) return Refresh::Failed;  // the staged file stays, whole
    seed.kind = new_marked ? Kind::Marked : Kind::Plain;
    if (temp.kind != Kind::Absent && (new_marked || !protected_kind(temp.kind))) store.remove(paths.temp);
    drop_unreadable();  // an unreadable staging file the marked seed made unneeded
    return Refresh::Written;
}

}  // namespace riftwii::seedfile

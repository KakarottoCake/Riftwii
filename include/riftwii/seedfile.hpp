// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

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

// The card operations the seed file's replacement needs, so the order of
// them can be tested with failures. `write` makes a whole file (open,
// write, flush, close) or says it did not; a failed one may leave a
// partial file behind.
class Store {
public:
    virtual ~Store() = default;
    virtual bool exists(const char* path) = 0;
    virtual bool write(const char* path, const std::uint8_t* data, std::size_t size) = 0;
    virtual bool rename(const char* from, const char* to) = 0;
    virtual bool remove(const char* path) = 0;
};

// What start-up found on the card.
enum class Primary { Missing, Valid, Invalid, Unreadable };
struct StartState {
    Primary primary = Primary::Valid;  // the seed file: absent, whole, bad, or not readable (an I/O error)
    bool temp_valid = false;           // the temp file was read and is a whole seed
    bool temp_unreadable = false;      // the temp file is there but could not be read (an I/O error)
    // A whole temp seed stands in for a seed file that isn't one.
    bool recovered() const { return temp_valid && primary != Primary::Valid; }
};

// Whether this start may write a new seed file. A seed file that could not
// be read at all may be a marked one: it is not replaced by an unmarked
// seed (`qualifying` false) on the strength of a read that may have been a
// passing error. The same for a temp file that could not be read while the
// seed file is no whole seed: it may be the only marked one, and writing the
// next seed there would replace it (#751 review).
inline bool refresh_allowed(const StartState& state, bool qualifying) {
    if (qualifying) return true;
    if (state.primary == Primary::Unreadable) return false;
    return !(state.temp_unreadable && state.primary != Primary::Valid);
}

// Replaces `seed` with `data` through `temp`, never leaving the card
// without a complete seed in one of them. When start-up recovered the seed
// from `temp` (`recovered`: the seed file is missing, invalid or
// unreadable), that one is promoted first, in place of whatever the seed
// file is, and left alone if it cannot be; writing over it could destroy
// the only seed. A complete `temp` is never removed once `seed` is gone.
// True when `seed` holds the new data.
// As below, keeping `state` true to what is on the card after each step,
// so a later refresh starts from where this one left the files: a
// promoted temp is the seed file from then on, and a temp left as the
// only whole seed is promoted next time.
inline bool replace(Store& store, const char* seed, const char* temp, const std::uint8_t* data,
                    std::size_t size, StartState& state) {
    if (state.recovered()) {
        if (store.exists(seed) && !store.remove(seed)) return false;  // `temp` stays
        state.primary = Primary::Missing;
        if (!store.rename(temp, seed)) return false;  // `temp` stays, still recovered
        state = StartState{};
    }
    if (!store.write(temp, data, size)) {
        store.remove(temp);  // `seed` is whole (or nothing was there to lose)
        state.temp_valid = false;
        return false;
    }
    if (store.rename(temp, seed)) {
        state = StartState{};
        return true;
    }
    if (!store.remove(seed)) {
        store.remove(temp);  // `seed` is still whole
        state.temp_valid = false;
        return false;
    }
    if (store.rename(temp, seed)) {
        state = StartState{};
        return true;
    }
    // `temp` stays: it is the seed, promoted at the next refresh.
    state.primary = Primary::Missing;
    state.temp_valid = true;
    return false;
}

// One replacement with no state kept between calls: `recovered` says
// the temp file is the whole seed that stands in for the seed file.
inline bool replace(Store& store, const char* seed, const char* temp, const std::uint8_t* data,
                    std::size_t size, bool recovered = false) {
    StartState state;
    if (recovered) {
        state.primary = Primary::Invalid;
        state.temp_valid = true;
    }
    return replace(store, seed, temp, data, size, state);
}

}  // namespace riftwii::seedfile

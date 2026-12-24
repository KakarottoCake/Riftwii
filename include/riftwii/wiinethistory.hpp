// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdio>
#include "rtwnet.h"

namespace riftwii {

// Fixed widths let two logs line up even when counters roll over. Each
// character holds six bits, most significant first, without padding.
inline char* history_digits(char* out, uint64_t value, unsigned width) {
    constexpr char digits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-_";
    for (unsigned index = width; index; --index) {
        out[index - 1] = digits[value & 63u];
        value >>= 6;
    }
    return out + width;
}

// Emit groups smaller than logf's 1024-byte buffer. No large string or
// allocation is needed while importing the previous game's report.
template<class Emit>
bool print_wiinet_history(const wnet_stats& stats, size_t bytes, Emit emit) {
    const auto& history = stats.history;
    if (bytes != sizeof(stats) || stats.magic != WNET_STATS_MAGIC || stats.reason != WNET_END_OUT_OF_STEP ||
        history.players < 2 || history.players > WNET_MAX_SEATS || stats.reason_frame > stats.frames ||
        stats.frames - stats.reason_frame > WNET_CHECK_LAG || history.checksum != wnet_history_checksum(&stats))
        return false;

    char text[960];
    std::snprintf(text, sizeof(text),
                  "Wii netplay: compare updates through %u. Each row shows delay, clock, random word, reads released "
                  "and agreed, then input, KPAD, Motion Plus and sample count per seat. After | are local only: "
                  "reads started and completed, wait in ms, pending jobs and busy threads.\n"
                  "Watched word at %08x, floating-point state %08x, settings %x.\n",
                  stats.reason_frame, history.address, history.fpscr, history.flags);
    emit(text);
    for (unsigned seat = 0; seat < history.players; ++seat) {
        std::snprintf(text, sizeof(text), "Seat %u: Motion Plus requested %u, mode %u, changing %u, local calibration %u.\n",
                      seat + 1, history.asked[seat], history.mode[seat], history.changing[seat], history.measuring[seat]);
        emit(text);
    }
    const unsigned count = stats.reason_frame >= WNET_HISTORY ? WNET_HISTORY : stats.reason_frame + 1;
    char* next = text;
    for (unsigned left = count; left; --left) {
        const unsigned frame = stats.reason_frame - (left - 1);
        const auto& row = history.rows[frame % WNET_HISTORY_ROWS];
        next += std::snprintf(next, 16, "@%u ", frame);
        next = history_digits(next, row.delay, 1);
        next = history_digits(next, (uint64_t{row.clock_hi} << 32) | row.clock_lo, 11);
        next = history_digits(next, row.random_word, 6);
        next = history_digits(next, row.released, 3);
        next = history_digits(next, row.agreed, 3);
        for (unsigned seat = 0; seat < history.players; ++seat) {
            const auto& sample = row.seats[seat];
            next = history_digits(next, sample.input, 2);
            next = history_digits(next, sample.kpad, 2);
            next = history_digits(next, sample.motion, 1);
            next = history_digits(next, sample.count, 1);
        }
        *next++ = '|';
        const uint64_t reads = (uint64_t{row.started} << 16) | row.completed;
        const uint64_t local = (reads << 19) | (row.wait_ms << 11) | (row.pending << 3) | row.busy;
        next = history_digits(next, local, 9);
        *next++ = '\n';
        if (left == 1 || next - text > 870) {
            *next = '\0';
            emit(text);
            next = text;
        }
    }
    return true;
}

}  // namespace riftwii

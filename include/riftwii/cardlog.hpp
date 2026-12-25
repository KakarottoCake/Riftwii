// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// The card log the resident runtime keeps during a game (runtime/resident/
// rt_hook.h, struct rt_cardlog): one 512-byte sector of big-endian words
// noting what went wrong with the SD card and which of a pack's DLC
// contents the card answered, read back by the loader at its next start.
// The layout here mirrors rt_hook.h (tests/hook_tests.cpp checks the two
// agree).
namespace riftwii {

constexpr std::uint32_t kCardLogMagic = 0x52574344u;  // "RWCD"
constexpr std::uint32_t kCardLogVersion = 2;         // 2: the ES counters after the savegame ones
constexpr std::size_t kCardLogBytes = 512;
constexpr std::size_t kCardLogHeaderBytes = 64;      // then one sector leaves room for 14 events
constexpr std::size_t kCardLogRecords = 14;
constexpr std::uint32_t kCardLogNoWrite = 0xFFFFFFFFu;

struct CardLogEvent {
    unsigned kind = 0;      // 1 refused, 2 failed, 3 status failed, 4 wait timeout, 5 card error, 6 gave up, 7 mod read
    unsigned attempt = 0;   // 1-based try (0: not a save transfer)
    unsigned flags = 0;     // 1 write, 2 async, 4 a mod read in flight
    std::int32_t result = 0;
    std::uint32_t sector = 0;
    std::uint32_t count = 0;
    std::uint32_t status = 0;       // the card's R1 status
    std::uint32_t time = 0;         // time base (60.75 MHz)
    std::uint32_t since_write = 0;  // ticks since the last save write, kCardLogNoWrite: none
    std::uint32_t polls = 0;
};

struct CardLog {
    std::uint32_t events = 0;  // noted, kept or not
    std::uint32_t path = 0;    // 0 slot0 SDSC, 1 slot0 SDHC, 2 d2x
    std::uint32_t transfers = 0;
    std::uint32_t failures = 0;
    std::uint32_t retries = 0;
    std::uint32_t settle_polls = 0;
    // The ES content requests the card answered for the game (a pack's
    // downloadable content), so a problem report says whether the card
    // answered them.
    std::uint32_t es_requests = 0;
    std::uint32_t es_refused = 0;      // content handles refused (-101)
    std::uint32_t es_short_reads = 0;  // reads that ended before their length
    std::uint32_t es_card_opens = 0;   // content files opened on the card
    std::uint32_t es_learned = 0;      // /dev/es opens done for the game
    // Events other than a failed status check, kept or not. An older
    // RiftWii's log has 0 here.
    std::uint32_t trouble = 0;
    std::vector<CardLogEvent> kept;
};

// False when `bytes` is not a card log (a blank sector, another version).
bool parse_card_log(const std::uint8_t* bytes, std::size_t size, CardLog& out);
// Whether the player should hear about it: a save transfer that was refused,
// failed or was sent again, a write error the card reported, a card still busy
// when the wait gave up, or a mod file that couldn't be read. Not for a log
// whose only events are status checks that got no answer after a write IOS
// took: nothing was lost that the log knows of, and a tester's card did it
// after every bigger write (24 of them, no transfer failed), so the warning
// came after every game.
bool card_log_trouble(const CardLog& log);
// The log as text lines: a summary, then one line per kept event.
std::vector<std::string> describe_card_log(const CardLog& log);

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gamefault.hpp"
#include "riftwii/symsearch.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/timetext.hpp"

#include <cstdio>
#include <ctime>

#include "fault/fault_hook.h"
#include "rtfault.h"

namespace riftwii {
namespace {

constexpr std::uint64_t kWiiEpoch = 946684800;  // 2000-01-01 in Unix time

std::string hex(std::uint32_t v) {
    char buf[12];
    std::snprintf(buf, sizeof(buf), "%08X", v);
    return buf;
}

std::string text_field(const std::uint8_t* p, std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n && p[i] != 0; ++i) s += (p[i] >= 0x20 && p[i] < 0x7F) ? static_cast<char>(p[i]) : '?';
    return s;
}

const char* exception_name(std::uint32_t e) {
    switch (e) {
        case RTFAULT_MACHINE_CHECK: return "machine check";
        case RTFAULT_DSI: return "bad data address (DSI)";
        case RTFAULT_ISI: return "bad code address (ISI)";
        case RTFAULT_ALIGNMENT: return "misaligned access";
        case RTFAULT_PROGRAM: return "illegal instruction or trap";
        case RTFAULT_FLOATING_POINT: return "floating point unavailable";
        default: return "exception";
    }
}

}  // namespace

const char* freeze_watch_status(std::uint32_t status) {
    switch (status) {
        case RTFAULT_CLOCK:
            return "The last game had a freeze watch on the clock. No snapshot was saved.";
        case RTFAULT_RETRACE:
            return "The last game had a freeze watch on TV refreshes. No snapshot was saved.";
        case RTFAULT_CLOCK | RTFAULT_RETRACE:
            return "The last game had a freeze watch on the clock and TV refreshes. No snapshot was saved.";
        case RTFAULT_NO_RECORDER:
            return "The last game had no freeze watch because the crash recorder was unavailable.";
        case RTFAULT_NO_ASYNC:
            return "The last game had no freeze watch because it lacked a call to save in the background.";
        case RTFAULT_NO_SOURCE:
            return "The last game had no freeze watch because neither the clock nor TV refreshes could be hooked.";
        default:
            return "The last game left an unknown freeze watch status.";
    }
}

bool describe_game_fault(const std::uint8_t* bytes, std::size_t size, std::string& text, std::string& error) {
    if (size < RTFAULT_RECORD_BYTES || be32(bytes) != RTFAULT_MAGIC) {
        error = "not a crash record";
        return false;
    }
    if (be32(bytes + 4) != RTFAULT_VERSION) {
        error = "a crash record of another version (" + std::to_string(be32(bytes + 4)) + ")";
        return false;
    }
    const auto word = [bytes](std::size_t offset) { return be32(bytes + offset); };
    const std::uint32_t exception = word(offsetof(rtfault_record, exception));
    const std::uint32_t srr0 = word(offsetof(rtfault_record, srr0));
    const std::uint32_t dsisr = word(offsetof(rtfault_record, dsisr));
    const std::uint32_t dar = word(offsetof(rtfault_record, dar));
    const std::uint8_t* game = bytes + offsetof(rtfault_record, game);
    const std::string id = text_field(game, 6);

    const bool froze = exception == RTFAULT_FREEZE;
    const auto own_word = [&word](std::size_t index) { return word(offsetof(rtfault_record, reserved) + index * 4); };

    const bool live = froze && size == sizeof(rtfault_snapshot);
    const auto kind = live ? word(offsetof(rtfault_snapshot, kind)) : 0u;
    if (live && ((kind != RTFAULT_PICTURE && kind != RTFAULT_STALL) ||
                 word(offsetof(rtfault_snapshot, count)) > RTFAULT_THREADS)) {
        error = "damaged freeze watch record";
        return false;
    }
    text = live ? "RiftPlay freeze watch: " : froze ? "The game stood still in RiftPlay: " : "The game crashed: ";
    text += (id.empty() ? std::string("unknown game") : id) + " (disc " + std::to_string(game[6]) + ", version " +
            std::to_string(game[7]) + "), under RiftWii " +
           text_field(bytes + offsetof(rtfault_record, riftwii), RTFAULT_VERSION_BYTES) + "\n";
    const std::uint32_t ticks = word(offsetof(rtfault_record, ticks_per_second));
    if (ticks != 0) {
        const std::uint64_t tb = (static_cast<std::uint64_t>(word(offsetof(rtfault_record, tb_hi))) << 32) |
                                 word(offsetof(rtfault_record, tb_lo));
        const std::time_t when = static_cast<std::time_t>(kWiiEpoch + tb / ticks);
        char buf[48] = "unknown";
        if (const std::tm* t = std::gmtime(&when)) format_time(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", *t);
        text += std::string("When: ") + buf + " (the console's clock)\n";
    }
    if (froze) {
        if (live) {
            const auto field = [&](std::size_t offset) { return std::to_string(word(offset)); };
            const bool stopped = own_word(RT_FAULT_WATCH_STOPPED) != 0;
            text += kind == RTFAULT_PICTURE ? "The display used the same buffer for 30 seconds."
                                           : "No shared update came through for 30 seconds.";
            text += " Last update " + std::to_string(own_word(RT_FAULT_WATCH_UPDATE)) + ".\n";
            if (stopped) {
                const char* reasons[] = {"this console left", "another console left", "no answer",
                                         "games out of step", "disc timeout"};
                const auto reason = word(offsetof(rtfault_snapshot, reason));
                text += std::string("Sharing ended (") + (reason < 5 ? reasons[reason] : "unknown reason") +
                        "), stage " + field(offsetof(rtfault_snapshot, stage)) + ".\n";
            } else {
                text += "Sharing was still on.\n";
            }
            const auto context = word(offsetof(rtfault_snapshot, context));
            const auto caller = word(offsetof(rtfault_snapshot, caller));
            text += "Display buffer " + hex(word(offsetof(rtfault_snapshot, picture))) +
                    ", context " + hex(context) + ", watch called from " + hex(caller & ~1u) +
                    ((caller & 1u) ? " (TV refresh)\n" : context == own_word(RT_FAULT_WATCH_THREAD)
                        ? " (game thread's own clock read)\n" : " (clock read)\n");
            unsigned states[5] = {};
            for (unsigned i = 0; i < 32; ++i) {
                const auto state = bytes[offsetof(rtfault_snapshot, slots) + i];
                if (state < 5) ++states[state];
            }
            text += "Disc reads started " + std::to_string(own_word(20)) + ", completed " +
                    std::to_string(own_word(18) & 0xFFFFFFu) + ", released " + std::to_string(own_word(19)) +
                    ", in flight " + std::to_string(states[1]) + ", held " + std::to_string(states[2]) +
                    ", early " + std::to_string(states[3]) + ", other commands " + std::to_string(states[4]) + ".\n";
            if (own_word(21)) {
                const auto waiting = word(offsetof(rtfault_record, tb_lo)) - own_word(21);
                text += "RiftPlay was waiting for background threads for " + std::to_string(waiting) + " ticks.\n";
            }
            text += "Inside RiftPlay " + std::to_string(own_word(15)) + ", sampling " + std::to_string(own_word(14)) +
                    ". Background waits " + field(offsetof(rtfault_snapshot, settled)) + ", refreshes " +
                    field(offsetof(rtfault_snapshot, refreshes)) + ", longest in ticks " +
                    field(offsetof(rtfault_snapshot, longest)) + ", total in units of 64 ticks " +
                    field(offsetof(rtfault_snapshot, elapsed)) + ".\n";
            text += "Gave up on " + field(offsetof(rtfault_snapshot, gave_up)) + " threads. Last priority " +
                    field(offsetof(rtfault_snapshot, priority)) + ", at " + hex(word(offsetof(rtfault_snapshot, pc))) +
                    ", caller " + hex(word(offsetof(rtfault_snapshot, lr))) + ".\n";
            text += "Threads (state, priority, last saved place and return address, possibly stale while running)\n";
            for (unsigned i = 0; i < word(offsetof(rtfault_snapshot, count)); ++i) {
                const auto row = offsetof(rtfault_snapshot, threads) + i * sizeof(rtfault_thread);
                const auto address = word(row);
                text += hex(address) + " " + std::to_string(word(row + 4) >> 16) + " " + field(row + 8) +
                        " " + hex(word(row + 12)) + " " + hex(word(row + 16));
                if (address == own_word(4)) text += " game";
                for (unsigned slot = 5; slot < 9; ++slot)
                    if (address == own_word(slot)) text += " skipped";
                text += "\n";
            }
            if (word(offsetof(rtfault_snapshot, next))) text += "Thread list cut short.\n";
        } else {
            text += "What: no shared update for " + std::to_string(RT_FAULT_FREEZE_SECONDS) + " seconds after update " +
                std::to_string(own_word(RTFAULT_FREEZE_WATCH + RT_FAULT_WATCH_UPDATE)) + "; the game thread is at " +
                hex(srr0) + "\n";
        }
        text += "RiftPlay:";
        for (unsigned i = 0; i < RTFAULT_FREEZE_WATCH_WORDS; ++i) text += " " + hex(own_word(RTFAULT_FREEZE_WATCH + i));
        text += "\nGraphics chip: " + hex(own_word(RTFAULT_FREEZE_CHIP)) + "\nGame thread (state, suspended, queue, mutex):";
        for (unsigned i = 0; i < RTFAULT_FREEZE_THREAD_WORDS; ++i) text += " " + hex(own_word(RTFAULT_FREEZE_THREAD + i));
        const auto frame = [&word](unsigned index) { return word(offsetof(rtfault_record, frames) + index * 4); };
        const auto marker = frame(RTFAULT_FP_MARK);
        if (word(offsetof(rtfault_record, frame_count)) <= RTFAULT_FP_MARK &&
            (marker & ~RTFAULT_FP_VALID) == RTFAULT_FP_MAGIC) {
            const auto owner = frame(RTFAULT_FP_OWNER);
            text += "\nFP owner " + hex(owner);
            if (!(marker & RTFAULT_FP_VALID)) text += " (context has no saved FP state)";
            else text += owner == own_word(RT_FAULT_WATCH_THREAD) ? " (live)" : " (saved)";
            for (unsigned i = 0; i < 4; ++i) {
                const unsigned index = RTFAULT_FP_VALUES + i * 2;
                text += "  F" + std::to_string(i < 2 ? i : i + 27) + " " + hex(frame(index)) + hex(frame(index + 1));
            }
        }
        text += "\n";
    } else if (exception == RTFAULT_PROGRAM && word(offsetof(rtfault_record, code_count)) == RTFAULT_CODE_WORDS &&
               word(offsetof(rtfault_record, code) + 4 * 4) == kPanicTrap) {
        text += "What: a check of the game's own failed and it stopped itself (OSPanic) at " + hex(srr0) + "\n";
    } else {
        text += std::string("What: ") + exception_name(exception) + " (exception " + std::to_string(exception) +
                ") at " + hex(srr0);
        if (exception == RTFAULT_DSI)
            text += std::string((dsisr & 0x02000000u) ? ", writing to " : ", reading from ") + hex(dar);
        text += "\n";
    }
    text += "SRR0 " + hex(srr0) + "  SRR1 " + hex(word(offsetof(rtfault_record, srr1))) + "  DSISR " + hex(dsisr) +
            "  DAR " + hex(dar) + "\n";
    text += "LR " + hex(word(offsetof(rtfault_record, lr))) + "  CR " + hex(word(offsetof(rtfault_record, cr))) +
            "  CTR " + hex(word(offsetof(rtfault_record, ctr))) + "  XER " + hex(word(offsetof(rtfault_record, xer))) +
            "\n";
    for (unsigned r = 0; r < 32; r += 4) {
        char line[96];
        const std::size_t g = offsetof(rtfault_record, gpr);
        std::snprintf(line, sizeof(line), "R%02u %08X  R%02u %08X  R%02u %08X  R%02u %08X\n", r, word(g + r * 4),
                      r + 1, word(g + r * 4 + 4), r + 2, word(g + r * 4 + 8), r + 3, word(g + r * 4 + 12));
        text += line;
    }
    std::uint32_t frames = word(offsetof(rtfault_record, frame_count));
    if (frames > RTFAULT_FRAMES) frames = RTFAULT_FRAMES;
    text += "Stack:";
    for (std::uint32_t i = 0; i < frames; ++i) text += " " + hex(word(offsetof(rtfault_record, frames) + i * 4));
    text += frames == 0 ? " (unreadable)\n" : "\n";
    if (word(offsetof(rtfault_record, code_count)) == RTFAULT_CODE_WORDS) {
        text += "Code at " + hex(srr0 - 16) + ":";
        for (std::uint32_t i = 0; i < RTFAULT_CODE_WORDS; ++i) {
            const std::string w = hex(word(offsetof(rtfault_record, code) + i * 4));
            text += i == 4 ? " [" + w + "]" : " " + w;
        }
        text += "\n";
    }
    if (!froze) {
        const bool has_low = own_word(RTFAULT_LOW_MARK) == RTFAULT_LOW_MAGIC;
        const std::size_t thread_word = (RTFAULT_LOW_THREAD_OFFSET - RTFAULT_LOW_SYSTEM_OFFSET) / 4;
        const bool no_thread = has_low && own_word(RTFAULT_LOW_SYSTEM + thread_word) == 0;
        if (id.empty()) {
            text += "The start of the console's memory was overwritten before the crash: the game's ID there is gone";
            text += no_thread ? ", and so is the note of which thread runs.\n" : ".\n";
        }
        if (has_low) {
            text += "Memory at 80000000:";
            for (unsigned i = 0; i < RTFAULT_LOW_HEAD_WORDS; ++i) text += " " + hex(own_word(RTFAULT_LOW_HEAD + i));
            text += "\nMemory at 800000C0:";
            for (unsigned i = 0; i < RTFAULT_LOW_SYSTEM_WORDS; ++i) text += " " + hex(own_word(RTFAULT_LOW_SYSTEM + i));
            text += "\n";
        }
    }
    error.clear();
    return true;
}

}  // namespace riftwii

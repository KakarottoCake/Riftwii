// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A game's crash record (runtime/rtfault.h): which exceptions count, its
// NAND path, and the text the menu makes of it.
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "riftwii/gamefault.hpp"
#include "riftwii/symsearch.hpp"
#include "rtfault.h"

static int g_failures = 0;
#define EXPECT_TRUE(cond) do { if (!(cond)) { std::cerr << "FAILED: " #cond " at line " << __LINE__ << std::endl; g_failures++; } } while (0)
#define EXPECT_FALSE(cond) EXPECT_TRUE(!(cond))
#define EXPECT_EQ(a, b) do { if ((a) != (b)) { std::cerr << "FAILED: " #a " == " #b " (" << (a) << " != " << (b) << ") at line " << __LINE__ << std::endl; g_failures++; } } while (0)

using riftwii::describe_game_fault;

static bool has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

static void put32(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    b[at] = static_cast<std::uint8_t>(v >> 24);
    b[at + 1] = static_cast<std::uint8_t>(v >> 16);
    b[at + 2] = static_cast<std::uint8_t>(v >> 8);
    b[at + 3] = static_cast<std::uint8_t>(v);
}

int main() {
    EXPECT_TRUE(has(riftwii::freeze_watch_status(RTFAULT_CLOCK), "clock"));
    EXPECT_TRUE(has(riftwii::freeze_watch_status(RTFAULT_RETRACE), "TV refreshes"));
    EXPECT_TRUE(has(riftwii::freeze_watch_status(RTFAULT_CLOCK | RTFAULT_RETRACE), "clock and TV"));
    for (unsigned status : {RTFAULT_NO_RECORDER, RTFAULT_NO_ASYNC, RTFAULT_NO_SOURCE})
        EXPECT_TRUE(has(riftwii::freeze_watch_status(status), "no freeze watch"));
    EXPECT_TRUE(has(riftwii::freeze_watch_status(0), "unknown"));
    // Crashes, and what is not one.
    EXPECT_TRUE(rtfault_is_crash(RTFAULT_DSI, 0));
    EXPECT_TRUE(rtfault_is_crash(RTFAULT_ISI, 0));
    EXPECT_TRUE(rtfault_is_crash(RTFAULT_PROGRAM, 0x00020000));
    EXPECT_FALSE(rtfault_is_crash(RTFAULT_PROGRAM, RTFAULT_SRR1_FPE));
    EXPECT_FALSE(rtfault_is_crash(RTFAULT_DECREMENTER, 0));
    EXPECT_FALSE(rtfault_is_crash(0, 0));
    EXPECT_TRUE(rtfault_in_ram(0x80001234));
    EXPECT_TRUE(rtfault_in_ram(0x93FFFFFC));
    EXPECT_FALSE(rtfault_in_ram(0x81800000));
    EXPECT_FALSE(rtfault_in_ram(0x80001235));
    EXPECT_FALSE(rtfault_in_ram(0));

    char path[64];
    std::memset(path, 'x', sizeof(path));
    rtfault_path(path);
    EXPECT_EQ(std::string(path), "/shared2/riftwii/crash.bin");

    // The context's words land in their fields (no memory read here).
    {
        std::uint32_t context[0x68] = {};
        for (unsigned i = 0; i < 32; ++i) context[i] = 0x1000 + i;
        context[RTFAULT_CTX_CR] = 0x22;
        context[RTFAULT_CTX_LR] = 0x80001230;
        context[RTFAULT_CTX_SRR0] = 0x80004560;
        context[RTFAULT_CTX_SRR1] = 0x3032;
        rtfault_record r;
        rtfault_fill(&r, RTFAULT_DSI, context, 0x0A000000, 0x1234, "RMCE01\x00\x02", 1, 2, 60750000, 0);
        EXPECT_EQ(r.magic, RTFAULT_MAGIC);
        EXPECT_EQ(r.srr0, 0x80004560u);
        EXPECT_EQ(r.lr, 0x80001230u);
        EXPECT_EQ(r.cr, 0x22u);
        EXPECT_EQ(r.gpr[31], 0x101Fu);
        EXPECT_EQ(r.dar, 0x1234u);
        EXPECT_EQ(r.frame_count, 0u);
        EXPECT_EQ(std::string(r.game, 6), "RMCE01");
        EXPECT_EQ(r.game[7], 2);
    }

    // The text, from a big-endian record as the Wii writes it.
    {
        std::vector<std::uint8_t> b(RTFAULT_RECORD_BYTES, 0);
        put32(b, 0, RTFAULT_MAGIC);
        put32(b, 4, RTFAULT_VERSION);
        std::memcpy(&b[offsetof(rtfault_record, game)], "RMCE01", 6);
        put32(b, offsetof(rtfault_record, exception), RTFAULT_DSI);
        put32(b, offsetof(rtfault_record, srr0), 0x801A2B3C);
        put32(b, offsetof(rtfault_record, dsisr), 0x02000000);  // a store
        put32(b, offsetof(rtfault_record, dar), 0x00000010);
        put32(b, offsetof(rtfault_record, lr), 0x801A2B00);
        put32(b, offsetof(rtfault_record, gpr) + 4, 0x8055AA00);
        // 2026-09-29 12:00:00 in seconds since 2000, at 60.75 MHz.
        const std::uint64_t seconds = 1790683200ull - 946684800ull;
        const std::uint64_t tb = seconds * 60750000ull;
        put32(b, offsetof(rtfault_record, tb_hi), static_cast<std::uint32_t>(tb >> 32));
        put32(b, offsetof(rtfault_record, tb_lo), static_cast<std::uint32_t>(tb));
        put32(b, offsetof(rtfault_record, ticks_per_second), 60750000);
        put32(b, offsetof(rtfault_record, frame_count), 2);
        put32(b, offsetof(rtfault_record, frames), 0x80010000);
        put32(b, offsetof(rtfault_record, frames) + 4, 0x80020000);
        put32(b, offsetof(rtfault_record, code_count), RTFAULT_CODE_WORDS);
        for (unsigned i = 0; i < RTFAULT_CODE_WORDS; ++i) put32(b, offsetof(rtfault_record, code) + i * 4, 0x60000000 + i);
        std::memcpy(&b[offsetof(rtfault_record, riftwii)], "2.4.3-beta", 10);
        std::string text, error;
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "The game crashed: RMCE01 (disc 0, version 0), under RiftWii 2.4.3-beta\n"));
        EXPECT_TRUE(has(text, "When: 2026-09-29 12:00:00"));
        EXPECT_TRUE(has(text, "What: bad data address (DSI) (exception 2) at 801A2B3C, writing to 00000010\n"));
        EXPECT_TRUE(has(text, "LR 801A2B00"));
        EXPECT_TRUE(has(text, "R01 8055AA00"));
        EXPECT_TRUE(has(text, "Stack: 80010000 80020000\n"));
        EXPECT_TRUE(has(text, "Code at 801A2B2C: 60000000 60000001 60000002 60000003 [60000004] 60000005"));
        // A game that stood still, from the freeze watch.
        put32(b, offsetof(rtfault_record, exception), RTFAULT_FREEZE);
        put32(b, offsetof(rtfault_record, reserved) + 4 * 3, 1503);
        put32(b, offsetof(rtfault_record, reserved) + 4 * RTFAULT_FREEZE_CHIP, 0x1E);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "The game stood still in RiftPlay: RMCE01 (disc 0, version 0), under RiftWii 2.4.3-beta\n"));
        EXPECT_TRUE(has(text, "What: no shared update for 30 seconds after update 1503; the game thread is at 801A2B3C\n"));
        EXPECT_TRUE(has(text, "RiftPlay: 00000000 00000000 00000000 000005DF 00000000"));
        EXPECT_TRUE(has(text, "Graphics chip: 0000001E\n"));
        EXPECT_TRUE(has(text, "Stack: 80010000 80020000\n"));
        EXPECT_FALSE(has(text, "FP owner"));
        auto live = b;
        live.resize(sizeof(rtfault_snapshot));
        put32(live, offsetof(rtfault_snapshot, kind), RTFAULT_PICTURE);
        put32(live, offsetof(rtfault_snapshot, count), 1);
        put32(live, offsetof(rtfault_snapshot, caller), 0x80001235u);
        put32(live, offsetof(rtfault_record, reserved) + 21 * 4, 2);
        put32(live, offsetof(rtfault_snapshot, threads), 0x80200000);
        put32(live, offsetof(rtfault_snapshot, threads) + 4, 0x10000);
        put32(live, offsetof(rtfault_snapshot, threads) + 8, 30);
        live[offsetof(rtfault_snapshot, slots) + 31] = 2;
        EXPECT_TRUE(describe_game_fault(live.data(), live.size(), text, error));
        EXPECT_TRUE(has(text, "80001234 (TV refresh)") && has(text, "waiting for background threads"));
        EXPECT_TRUE(has(text, "same buffer") && has(text, "held 1") && has(text, "80200000 1 30"));
        put32(live, offsetof(rtfault_snapshot, kind), RTFAULT_STALL);
        put32(live, offsetof(rtfault_record, reserved) + 4, 1);
        put32(live, offsetof(rtfault_snapshot, reason), 4);
        EXPECT_TRUE(describe_game_fault(live.data(), live.size(), text, error));
        EXPECT_TRUE(has(text, "disc timeout") && has(text, "No shared update"));
        put32(live, offsetof(rtfault_snapshot, count), 65);
        EXPECT_FALSE(describe_game_fault(live.data(), live.size(), text, error));
        const auto frames = offsetof(rtfault_record, frames);
        put32(b, frames + 4 * RTFAULT_FP_MARK, RTFAULT_FP_MAGIC);
        put32(b, frames + 4 * RTFAULT_FP_OWNER, 0x80080000);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "FP owner 80080000 (context has no saved FP state)"));
        put32(b, frames + 4 * RTFAULT_FP_MARK, RTFAULT_FP_MAGIC | RTFAULT_FP_VALID);
        for (unsigned i = 0; i < 8; ++i) put32(b, frames + 4 * (RTFAULT_FP_VALUES + i), 0x12340000 + i);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "FP owner 80080000 (saved)  F0 1234000012340001  F1 1234000212340003"));
        EXPECT_TRUE(has(text, "F29 1234000412340005  F30 1234000612340007"));
        put32(b, offsetof(rtfault_record, reserved) + 4 * 4, 0x80080000);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "FP owner 80080000 (live)"));
        // The game's own halt after a failed check, which RiftWii made a trap.
        put32(b, offsetof(rtfault_record, exception), RTFAULT_PROGRAM);
        put32(b, offsetof(rtfault_record, code) + 4 * 4, riftwii::kPanicTrap);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "The game crashed: RMCE01"));
        EXPECT_TRUE(has(text, "What: a check of the game's own failed and it stopped itself (OSPanic) at 801A2B3C\n"));
        // Any other trap is still a crash.
        put32(b, offsetof(rtfault_record, code) + 4 * 4, 0x0FE00000);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "What: illegal instruction or trap (exception 6) at 801A2B3C\n"));
        // Not a record.
        b[0] = 0;
        EXPECT_FALSE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_FALSE(describe_game_fault(b.data(), 100, text, error));
    }

    // The start of memory: a wiped one is said in words (Mario Kart Wii,
    // 2026-12-31), an older record without the words still gives the ID away.
    {
        const auto own = [](std::size_t index) { return offsetof(rtfault_record, reserved) + index * 4; };
        std::vector<std::uint8_t> b(RTFAULT_RECORD_BYTES, 0);
        std::string text, error;
        put32(b, 0, RTFAULT_MAGIC);
        put32(b, 4, RTFAULT_VERSION);
        put32(b, offsetof(rtfault_record, exception), RTFAULT_DSI);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "the game's ID there is gone.\n"));
        EXPECT_FALSE(has(text, "Memory at"));
        put32(b, own(RTFAULT_LOW_MARK), RTFAULT_LOW_MAGIC);
        put32(b, own(RTFAULT_LOW_SYSTEM + 21), 0x12345678);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_TRUE(has(text, "is gone, and so is the note of which thread runs.\n"));
        EXPECT_TRUE(has(text, " 12345678\n"));
        // An intact one is listed without the sentence.
        std::memcpy(&b[offsetof(rtfault_record, game)], "RMCE01", 6);
        put32(b, own(RTFAULT_LOW_HEAD), 0x524D4345);
        put32(b, own(RTFAULT_LOW_SYSTEM + 9), 0x80346E10);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_FALSE(has(text, "overwritten"));
        EXPECT_TRUE(has(text, "Memory at 80000000: 524D4345 "));
        // A freeze uses the same words for its own notes.
        put32(b, offsetof(rtfault_record, exception), RTFAULT_FREEZE);
        EXPECT_TRUE(describe_game_fault(b.data(), b.size(), text, error));
        EXPECT_FALSE(has(text, "Memory at"));
    }

    // Finding __OSUnhandledException by its string: through a string
    // pool's base (lis/addi, then addi rX, base, offset), or directly.
    {
        std::vector<std::uint8_t> data(0x100, 0);
        const char kText[] = "Unhandled Exception %d";
        std::memcpy(&data[0x24], kText, sizeof(kText));
        const std::vector<riftwii::CodeRange> strings = {{0x80301000, data.data(), data.size()}};
        const auto words = [](std::initializer_list<std::uint32_t> list) {
            std::vector<std::uint8_t> out;
            for (std::uint32_t w : list) {
                for (int s = 24; s >= 0; s -= 8) out.push_back(static_cast<std::uint8_t>(w >> s));
            }
            return out;
        };
        const std::uint32_t kPrologue = 0x9421FFE0, kMflr = 0x7C0802A6, kNop = 0x60000000, kBlr = 0x4E800020;
        // Another function first, then the one: pool base in r31, the
        // string at base + 0x24.
        std::vector<std::uint8_t> pooled = words({kPrologue, kMflr, kNop, kBlr, kPrologue, kMflr, 0x3FE08030,
                                                  0x3BFF1000, kNop, 0x387F0024, kNop, kBlr});
        std::vector<riftwii::CodeRange> text = {{0x80004000, pooled.data(), pooled.size()}};
        std::uint32_t found = 0;
        std::string error;
        EXPECT_TRUE(riftwii::find_unhandled_exception(text, strings, found, error));
        EXPECT_EQ(found, 0x80004010u);
        // Directly: lis r3 / addi r3.
        std::vector<std::uint8_t> direct = words({kPrologue, kMflr, 0x3C608030, 0x38631024, kBlr});
        text = {{0x80005000, direct.data(), direct.size()}};
        EXPECT_TRUE(riftwii::find_unhandled_exception(text, strings, found, error));
        EXPECT_EQ(found, 0x80005000u);
        // Two functions use it: refused.
        std::vector<std::uint8_t> twice = words({kPrologue, kMflr, 0x3C608030, 0x38631024, kBlr, kPrologue, kMflr,
                                                 0x3C608030, 0x38631024, kBlr});
        text = {{0x80006000, twice.data(), twice.size()}};
        EXPECT_FALSE(riftwii::find_unhandled_exception(text, strings, found, error));
        // No string: refused.
        const std::vector<riftwii::CodeRange> none = {{0x80301000, data.data(), 0x20}};
        text = {{0x80005000, direct.data(), direct.size()}};
        EXPECT_FALSE(riftwii::find_unhandled_exception(text, none, found, error));

        // OSPanic's halt: PPCHalt at 0x80007000, called at 0x80007024 after
        // the loop over 16 return addresses and at 0x80007030 by another
        // function, as in Wii Sports.
        std::vector<std::uint8_t> halts = words({0x7C0004AC, 0x60000000, 0x38600000, 0x60000000, 0x4BFFFFF4, kBlr,
                                                 0x281E0010, 0x3BDE0001, 0x4180FFC4, 0x4BFFFFDD, kBlr, kPrologue,
                                                 0x4BFFFFD1, kBlr});
        text = {{0x80007000, halts.data(), halts.size()}};
        EXPECT_TRUE(riftwii::find_panic_halt(text, found, error));
        EXPECT_EQ(found, 0x80007024u);
        // Without the loop it is some other halt; with two it could be either.
        std::vector<std::uint8_t> other = halts;
        other[0x1B] = 0x20;
        text = {{0x80007000, other.data(), other.size()}};
        EXPECT_FALSE(riftwii::find_panic_halt(text, found, error));
        EXPECT_EQ(found, 0u);
        const std::vector<std::uint8_t> again = words({0x281E0010, 0x3BDE0001, 0x4180FFC4, 0x4BFFEFF5});
        text = {{0x80007000, halts.data(), halts.size()}, {0x80008000, again.data(), again.size()}};
        EXPECT_FALSE(riftwii::find_panic_halt(text, found, error));
        EXPECT_EQ(found, 0u);
        // A range with nothing behind it is passed over.
        text = {{0x80009000, nullptr, 0x40}, {0x80007000, halts.data(), halts.size()}};
        EXPECT_TRUE(riftwii::find_panic_halt(text, found, error));
    }

    if (g_failures == 0) {
        std::cout << "ALL GAME FAULT TESTS PASSED" << std::endl;
        return 0;
    }
    std::cerr << g_failures << " TEST CHECKS FAILED" << std::endl;
    return 1;
}

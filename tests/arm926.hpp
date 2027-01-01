// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A small stand-in for the Wii's ARM926 with a data cache that loses what was
// not written back. iosstart_tests.cpp and iospiece_tests.cpp run RiftWii's own
// ARM words on it.

#include <array>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <utility>
#include <vector>

namespace arm926 {

using u32 = std::uint32_t;

constexpr u32 kSystemMode = 0x1F, kSupervisorMode = 0x13, kUserMode = 0x10;
constexpr u32 kThumb = 0x20;
constexpr u32 kMmuAndCache = 0x5;
constexpr u32 kSomeDomains = 0x55555555;

// Only the instructions RiftWii's own code uses; any other one fails the test.
class Arm {
public:
    std::map<u32, u32> memory;  // words by address, what is really in memory
    std::vector<std::pair<u32, u32>> written;  // words that reached memory, in order
    std::array<u32, 16> r{};
    u32 cpsr = kSystemMode;
    u32 control = 0x1005;  // MMU, data cache, instruction cache
    u32 domains = kSomeDomains;
    bool control_writable = true;  // false: the SCTLR write does nothing
    int whole_cache_cleans = 0;
    int instruction_cache_dropped = 0;
    bool wrote_while_on = false;  // a store happened while the MMU or cache was on
    bool failed = false;
    u32 protected_word = 0;  // only "manager" rights may write here
    // IOS's own calls (0xE6000010 with the number from bit 5 on), for code that
    // makes them: gets the number, and the registers through the stand-in.
    // False stops the run there.
    std::function<bool(u32)> ios_call;
    // Whether bl is known. The next-IOS stub has no stack and must not use it.
    bool calls_allowed = false;

    // Runs until it reaches `end`, or a branch to itself. Where it stopped.
    u32 run(u32 from, u32 end) {
        r[15] = from;
        stopped = false;
        for (long steps = 0; steps < 2000000 && !failed; ++steps) {
            const u32 at = r[15];
            if (at == end) return at;
            if (cpsr & kThumb) thumb(at);
            else arm(at);
            if (r[15] == at || stopped) return at;
        }
        failed = true;
        return 0;
    }

    // A word the kernel changed that is still only in the data cache.
    void leave_in_cache(u32 address, u32 value) {
        load(address);
        store(address, value);
    }

private:
    struct Line {
        std::array<u32, 8> words{};
        bool dirty = false;
    };
    std::map<u32, Line> cache;
    bool stopped = false;

    void fail(const char* what, u32 value) {
        std::cerr << "ARM stand-in: " << what << " 0x" << std::hex << value << " at 0x" << r[15] << std::dec << std::endl;
        failed = true;
    }
    u32 raw(u32 address) {
        const auto it = memory.find(address);
        return it == memory.end() ? 0 : it->second;
    }
    void store_raw(u32 address, u32 value) {
        memory[address] = value;
        written.emplace_back(address, value);
    }
    bool cached() const { return (control & 4) != 0; }
    void clean(u32 address) {
        const auto it = cache.find(address & ~31u);
        if (it == cache.end() || !it->second.dirty) return;
        for (u32 i = 0; i < 8; ++i) store_raw(it->first + i * 4, it->second.words[i]);
        it->second.dirty = false;
    }
    u32 load(u32 address) {
        if (address & 3) fail("a load that is not on a word", address);
        if (!cached()) return raw(address);
        const auto [line, is_new] = cache.try_emplace(address & ~31u);
        for (u32 i = 0; is_new && i < 8; ++i) line->second.words[i] = raw((address & ~31u) + i * 4);
        return line->second.words[(address & 31) / 4];
    }
    void store(u32 address, u32 value) {
        if (address & 3) fail("a store that is not on a word", address);
        if (address == protected_word && domains != 0xFFFFFFFF) fail("a store without the rights", address);
        if ((control & kMmuAndCache) != 0) wrote_while_on = true;
        // As on the ARM926: only a line that is in the cache already takes a store.
        const auto it = cached() ? cache.find(address & ~31u) : cache.end();
        if (it == cache.end()) return store_raw(address, value);
        it->second.words[(address & 31) / 4] = value;
        it->second.dirty = true;
    }
    void jump(u32 to) {
        if (to & 1) cpsr |= kThumb;
        else cpsr &= ~kThumb;
        r[15] = to & ~1u;
    }
    void thumb(u32 at) {
        const u32 word = raw(at & ~3u);
        const u32 op = (at & 2) ? word & 0xFFFF : word >> 16;
        if ((op & 0xF800) == 0xE000) {
            r[15] = at + 4 + (op & 0x7FF) * 2;
        } else if ((op & 0xF800) == 0x4800) {
            r[(op >> 8) & 7] = load(((at + 4) & ~3u) + (op & 0xFF) * 4);
            r[15] = at + 2;
        } else if ((op & 0xFF87) == 0x4700) {
            jump(r[(op >> 3) & 15]);
        } else {
            fail("unknown Thumb instruction", op);
        }
    }
    bool wanted(u32 condition) const {
        const bool zero = (cpsr >> 30) & 1, carry = (cpsr >> 29) & 1;
        switch (condition) {
        case 0x0: return zero;
        case 0x1: return !zero;
        case 0x2: return carry;
        case 0x3: return !carry;
        case 0x8: return carry && !zero;
        case 0x9: return !carry || zero;
        default: return condition == 0xE;
        }
    }
    void set_zero(u32 value) { cpsr = (cpsr & ~0xC0000000u) | (value == 0 ? 0x40000000u : 0) | (value & 0x80000000u); }
    u32 reg(u32 n, u32 at) const { return n == 15 ? at + 8 : r[n]; }

    void coprocessor(u32 op) {
        const u32 crn = (op >> 16) & 15, crm = op & 15, op2 = (op >> 5) & 7, rd = (op >> 12) & 15;
        const bool read = (op >> 20) & 1;
        if ((cpsr & 0x1F) == kUserMode) return fail("a coprocessor access in user mode", op);
        if (read && crn == 1) r[rd] = control;
        else if (!read && crn == 1) {
            if (control_writable) control = r[rd];
        }
        else if (read && crn == 3) r[rd] = domains;
        else if (!read && crn == 3) domains = r[rd];
        else if (read && crn == 7 && crm == 14 && op2 == 3) {
            // Test, clean and invalidate DCache: clean one dirty line per
            // call and set bit 30 when the cache is clean (Z for bne loop).
            for (auto& [base, line] : cache) {
                if (!line.dirty) continue;
                clean(base);
                break;
            }
            bool left = false;
            for (const auto& [base, line] : cache)
                if (line.dirty) left = true;
            if (!left) {
                cache.clear();
                ++whole_cache_cleans;
            }
            const u32 result = left ? 0u : 0x40000000u;
            if (rd == 15) cpsr = (cpsr & 0x0FFFFFFFu) | (result & 0xF0000000u);
            else r[rd] = result;
        }
        else if (!read && crn == 7 && crm == 6 && op2 == 1) cache.erase(r[rd] & ~31u);
        else if (!read && crn == 7 && crm == 10 && op2 == 1) clean(r[rd]);
        else if (!read && crn == 7 && crm == 10 && op2 == 4) return;
        else if (!read && crn == 7 && crm == 14 && op2 == 1) {
            clean(r[rd]);
            cache.erase(r[rd] & ~31u);
        } else if (!read && crn == 7 && crm == 5 && op2 == 0) ++instruction_cache_dropped;
        else fail("unknown coprocessor access", op);
    }
    void arm(u32 at) {
        const u32 op = raw(at);
        r[15] = at + 4;
        if (!wanted(op >> 28)) return;
        const u32 rn = (op >> 16) & 15, rd = (op >> 12) & 15, rm = op & 15;
        if ((op & 0x0FFFFFF0) == 0x012FFF10) return jump(reg(rm, at));
        if ((op & 0x0FFF0FFF) == 0x010F0000) {
            r[rd] = cpsr;
            return;
        }
        if ((op & 0x0FFFFFF0) == 0x0121F000) {
            if ((cpsr & 0x1F) != kUserMode) cpsr = (cpsr & ~0xFFu) | (r[rm] & 0xFF);
            return;
        }
        if ((op & 0x0F000010) == 0x0E000010) return coprocessor(op);
        if ((op & 0xFFFFE01F) == 0xE6000010 && ios_call) {
            stopped = !ios_call((op >> 5) & 0xFF);
            return;
        }
        if ((op & 0x0E000000) == 0x0A000000) {
            if ((op >> 24) & 1) {
                if (!calls_allowed) return fail("a call", op);
                r[14] = at + 4;
            }
            u32 distance = op & 0xFFFFFF;
            if (distance & 0x800000) distance |= 0xFF000000;
            r[15] = at + 8 + distance * 4;
            return;
        }
        if ((op & 0x0E400000) == 0x08000000) {  // ldm, stm: increment after, no write-back
            if ((op & 0x01A00000) != 0x00800000) return fail("unknown block transfer", op);
            u32 address = reg(rn, at);
            for (u32 i = 0; i < 15; ++i) {
                if (!((op >> i) & 1)) continue;
                if ((op >> 20) & 1) r[i] = load(address);
                else store(address, r[i]);
                address += 4;
            }
            return;
        }
        if ((op & 0x0C000000) == 0x04000000) {  // ldr, str: a word, no write-back
            if ((op & 0x01600000) != 0x01000000) return fail("unknown transfer", op);
            const u32 offset = (op >> 25) & 1 ? r[rm] : op & 0xFFF;
            const u32 address = (op >> 23) & 1 ? reg(rn, at) + offset : reg(rn, at) - offset;
            if (!((op >> 20) & 1)) store(address, reg(rd, at));
            else if (rd == 15) jump(load(address));
            else r[rd] = load(address);
            return;
        }
        if ((op & 0x0C000000) != 0) return fail("unknown instruction", op);
        u32 second = 0;
        if ((op >> 25) & 1) {
            const u32 turn = ((op >> 8) & 15) * 2, value = op & 0xFF;
            second = turn == 0 ? value : (value >> turn) | (value << (32 - turn));
        } else {
            if ((op & 0xFF0) != 0) return fail("a shifted register", op);
            second = reg(rm, at);
        }
        const u32 first = reg(rn, at);
        switch ((op >> 21) & 15) {
        case 0x0: r[rd] = first & second; break;
        case 0x2: r[rd] = first - second; break;
        case 0x4: r[rd] = first + second; break;
        case 0x8: set_zero(first & second); break;
        case 0xA:
            set_zero(first - second);
            cpsr = (cpsr & ~0x20000000u) | (first >= second ? 0x20000000u : 0);
            break;
        case 0xC: r[rd] = first | second; break;
        case 0xD: r[rd] = second; break;
        case 0xE: r[rd] = first & ~second; break;
        case 0xF: r[rd] = ~second; break;
        default: fail("unknown operation", op);
        }
    }
};

}  // namespace arm926

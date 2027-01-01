// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A small stand-in for the Wii's ARM926 with a data cache that loses what was
// not written back, and an instruction cache that keeps old instructions until
// it is told. iosstart_tests.cpp and iospiece_tests.cpp run RiftWii's own ARM
// words on it.

#include <array>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <unordered_map>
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
    std::unordered_map<u32, u32> memory;  // words by address, what is really in memory
    std::vector<std::pair<u32, u32>> written;  // words that reached memory, in order
    std::array<u32, 16> r{};
    long steps_allowed = 2000000;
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
        for (long steps = 0; steps < steps_allowed && !failed; ++steps) {
            const u32 at = r[15];
            if (at == end) return at;
            if (cpsr & kThumb) thumb(at);
            else arm(at);
            if (r[15] == at || stopped) {
                stopped = false;  // an ios_call may run another program in here
                return at;
            }
        }
        failed = true;
        return 0;
    }

    // A word the kernel changed that is still only in the data cache.
    void leave_in_cache(u32 address, u32 value) {
        load(address);
        store(address, value);
    }

    // What the running program sees at an address, cached or not, and writes
    // there: for a test that plays another program on the same ARM.
    u32 seen(u32 address) { return load(address); }
    void put(u32 address, u32 value) { store(address, value); }
    // IOS's calls for a program's own data: written back, or dropped.
    void write_back(u32 address, u32 bytes) {
        for (u32 at = address & ~31u; at < address + bytes; at += 32) clean(at);
    }
    void drop(u32 address, u32 bytes) {
        for (u32 at = address & ~31u; at < address + bytes; at += 32) cache.erase(at);
    }
    // From here on without a data cache, as an emulator that has none.
    void no_data_cache() {
        for (const auto& [address, line] : cache) clean(address);
        cache.clear();
        control &= ~4u;
    }

private:
    struct Line {
        std::array<u32, 8> words{};
        bool dirty = false;
    };
    std::unordered_map<u32, Line> cache;
    std::unordered_map<u32, std::array<u32, 8>> instructions;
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
    // The instruction cache: a line stays as it was first read.
    u32 fetch(u32 address) {
        if ((control & 0x1000) == 0) return raw(address);
        const auto [line, is_new] = instructions.try_emplace(address & ~31u);
        for (u32 i = 0; is_new && i < 8; ++i) line->second[i] = raw((address & ~31u) + i * 4);
        return line->second[(address & 31) / 4];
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
    u32 load_byte(u32 address) { return (load(address & ~3u) >> (24 - (address & 3) * 8)) & 0xFF; }
    void store_byte(u32 address, u32 value) {
        const u32 shift = 24 - (address & 3) * 8;
        store(address & ~3u, (load(address & ~3u) & ~(0xFFu << shift)) | (value & 0xFF) << shift);
    }
    void jump(u32 to) {
        if (to & 1) cpsr |= kThumb;
        else cpsr &= ~kThumb;
        r[15] = to & ~1u;
    }
    void thumb(u32 at) {
        const u32 word = fetch(at & ~3u);
        const u32 op = (at & 2) ? word & 0xFFFF : word >> 16;
        if ((op & 0xF800) == 0xE000) {
            r[15] = at + 4 + (op & 0x7FF) * 2;
        } else if ((op & 0xF800) == 0x4800) {
            r[(op >> 8) & 7] = load(((at + 4) & ~3u) + (op & 0xFF) * 4);
            r[15] = at + 2;
        } else if ((op & 0xFF87) == 0x4700) {
            jump(r[(op >> 3) & 15]);
        } else if ((op & 0xF600) == 0xB400) {  // push, pop
            const bool pop = (op >> 11) & 1;
            u32 list = op & 0xFF;
            if (op & 0x100) list |= pop ? 0x8000 : 0x4000;
            r[15] = at + 2;
            if (!pop) {
                for (u32 i = 0; i < 16; ++i) r[13] -= ((list >> i) & 1) * 4;
            }
            u32 address = r[13];
            for (u32 i = 0; i < 16; ++i) {
                if (!((list >> i) & 1)) continue;
                if (!pop) store(address, r[i]);
                else if (i == 15) jump(load(address));
                else r[i] = load(address);
                address += 4;
            }
            if (pop) r[13] = address;
        } else if ((op & 0xF800) == 0x9000) {  // str rd, [sp, ...]
            store(r[13] + (op & 0xFF) * 4, r[(op >> 8) & 7]);
            r[15] = at + 2;
        } else if ((op & 0xF800) == 0x2000 || (op & 0xFE00) == 0x1C00) {  // mov rd, #n; add rd, rn, #n
            const bool move = (op & 0xF800) == 0x2000;
            const u32 value = move ? op & 0xFF : r[(op >> 3) & 7] + ((op >> 6) & 7);
            r[move ? (op >> 8) & 7 : op & 7] = value;
            set_zero(value);
            r[15] = at + 2;
        } else {
            fail("unknown Thumb instruction", op);
        }
    }
    bool wanted(u32 condition) const {
        const bool zero = (cpsr >> 30) & 1, carry = (cpsr >> 29) & 1;
        const bool negative = cpsr >> 31, less = negative != (((cpsr >> 28) & 1) != 0);
        switch (condition) {
        case 0x0: return zero;
        case 0x1: return !zero;
        case 0x2: return carry;
        case 0x3: return !carry;
        case 0x4: return negative;
        case 0x5: return !negative;
        case 0x8: return carry && !zero;
        case 0x9: return !carry || zero;
        case 0xA: return !less;
        case 0xB: return less;
        case 0xC: return !less && !zero;
        case 0xD: return less || zero;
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
        } else if (!read && crn == 7 && crm == 5 && op2 == 0) {
            ++instruction_cache_dropped;
            instructions.clear();
        } else if (!read && crn == 7 && crm == 5 && op2 == 1) instructions.erase(r[rd] & ~31u);
        else fail("unknown coprocessor access", op);
    }
    void arm(u32 at) {
        const u32 op = fetch(at);
        r[15] = at + 4;
        if (!wanted(op >> 28)) return;
        const u32 rn = (op >> 16) & 15, rd = (op >> 12) & 15, rm = op & 15;
        if ((op & 0x0FFFFFF0) == 0x012FFF10) return jump(reg(rm, at));
        if ((op & 0x0FFFFFF0) == 0x012FFF30) {  // blx
            if (!calls_allowed) return fail("a call", op);
            const u32 to = reg(rm, at);
            r[14] = at + 4;
            return jump(to);
        }
        if ((op & 0x0FFF0FFF) == 0x010F0000) {
            r[rd] = cpsr;
            return;
        }
        if ((op & 0x0FFFFFF0) == 0x0121F000) {
            if ((cpsr & 0x1F) != kUserMode) cpsr = (cpsr & ~0xFFu) | (r[rm] & 0xFF);
            return;
        }
        if ((op & 0x0FFF0FF0) == 0x016F0F10) {  // clz
            u32 zeros = 0;
            while (zeros < 32 && ((r[rm] << zeros) & 0x80000000u) == 0) ++zeros;
            r[rd] = zeros;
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
        if ((op & 0x0E400000) == 0x08000000) {  // ldm, stm in all four orders
            const bool up = (op >> 23) & 1, before = (op >> 24) & 1, is_load = (op >> 20) & 1;
            u32 bytes = 0;
            for (u32 i = 0; i < 16; ++i) bytes += ((op >> i) & 1) * 4;
            const u32 base = reg(rn, at);
            u32 address = up ? base + (before ? 4 : 0) : base - bytes + (before ? 0 : 4);
            if (((op >> 21) & 1) != 0) {
                if (((op >> rn) & 1) != 0) return fail("a block transfer over its own address", op);
                r[rn] = up ? base + bytes : base - bytes;
            }
            for (u32 i = 0; i < 16; ++i) {
                if (!((op >> i) & 1)) continue;
                if (!is_load) store(address, reg(i, at));
                else if (i == 15) jump(load(address));
                else r[i] = load(address);
                address += 4;
            }
            return;
        }
        if ((op & 0x0C000000) == 0x04000000) {  // ldr, str: a word or a byte
            const bool before = (op >> 24) & 1, byte = (op >> 22) & 1, write_back_address = (op >> 21) & 1;
            if (!before && write_back_address) return fail("unknown transfer", op);
            bool ignored = false;
            const u32 offset = (op >> 25) & 1 ? shifted(op, at, ignored) : op & 0xFFF;
            const u32 base = reg(rn, at);
            const u32 moved = (op >> 23) & 1 ? base + offset : base - offset;
            const u32 address = before ? moved : base;
            const bool is_load = (op >> 20) & 1;
            const u32 value = is_load ? (byte ? load_byte(address) : load(address)) : reg(rd, at);
            if (!is_load && byte) store_byte(address, value);
            else if (!is_load) store(address, value);
            if (!before || write_back_address) r[rn] = moved;
            if (is_load && rd == 15) jump(value);
            else if (is_load) r[rd] = value;
            return;
        }
        if ((op & 0x0FD000F0) == 0x00000090) {  // mul, mla
            r[rn] = r[rm] * r[(op >> 8) & 15] + ((op >> 21) & 1 ? r[rd] : 0);
            return;
        }
        if ((op & 0x0E0000F0) == 0x000000B0) {  // ldrh, strh, without a changed address
            const bool is_load = (op >> 20) & 1;
            if (((op >> 24) & 1) == 0 || ((op >> 21) & 1) != 0) return fail("unknown transfer", op);
            const u32 offset = (op >> 22) & 1 ? ((op >> 4) & 0xF0) | (op & 15) : reg(rm, at);
            const u32 address = (op >> 23) & 1 ? reg(rn, at) + offset : reg(rn, at) - offset;
            if (address & 1) return fail("a half word that is not on one", address);
            if (is_load) {
                r[rd] = load_byte(address) << 8 | load_byte(address + 1);
            } else {
                store_byte(address, reg(rd, at) >> 8);
                store_byte(address + 1, reg(rd, at));
            }
            return;
        }
        if ((op & 0x0C000000) != 0 || ((op & 0x02000090) == 0x00000090)) return fail("unknown instruction", op);
        const bool set_flags = (op >> 20) & 1;
        if (!set_flags && ((op >> 23) & 3) == 2) return fail("unknown instruction", op);
        bool carry = (cpsr >> 29) & 1;
        u32 second = 0;
        if ((op >> 25) & 1) {
            const u32 turn = ((op >> 8) & 15) * 2, value = op & 0xFF;
            second = turn == 0 ? value : (value >> turn) | (value << (32 - turn));
            if (turn != 0) carry = second >> 31;
        } else {
            second = shifted(op, at, carry);
        }
        const u32 first = reg(rn, at), old_carry = (cpsr >> 29) & 1;
        u32 result = 0;
        bool keeps_result = true, overflow = (cpsr >> 28) & 1;
        const auto add = [&](u32 a, u32 b, u32 in) {
            const std::uint64_t wide = std::uint64_t{a} + b + in;
            result = static_cast<u32>(wide);
            carry = (wide >> 32) != 0;
            overflow = ((~(a ^ b) & (a ^ result)) >> 31) != 0;
        };
        switch ((op >> 21) & 15) {
        case 0x0: result = first & second; break;
        case 0x1: result = first ^ second; break;
        case 0x2: add(first, ~second, 1); break;
        case 0x3: add(second, ~first, 1); break;
        case 0x4: add(first, second, 0); break;
        case 0x5: add(first, second, old_carry); break;
        case 0x6: add(first, ~second, old_carry); break;
        case 0x8: result = first & second; keeps_result = false; break;
        case 0x9: result = first ^ second; keeps_result = false; break;
        case 0xA: add(first, ~second, 1); keeps_result = false; break;
        case 0xB: add(first, second, 0); keeps_result = false; break;
        case 0xC: result = first | second; break;
        case 0xD: result = second; break;
        case 0xE: result = first & ~second; break;
        case 0xF: result = ~second; break;
        default: return fail("unknown operation", op);
        }
        if (set_flags) {
            if (rd == 15) return fail("a return from an exception", op);
            set_zero(result);
            cpsr = (cpsr & ~0x30000000u) | (carry ? 0x20000000u : 0) | (overflow ? 0x10000000u : 0);
        }
        if (!keeps_result) return;
        if (rd == 15) r[15] = result & ~3u;
        else r[rd] = result;
    }
    // A register operand, shifted by a fixed number or by a register.
    u32 shifted(u32 op, u32 at, bool& carry) {
        const u32 value = reg(op & 15, at), kind = (op >> 5) & 3;
        const bool by_register = (op >> 4) & 1;
        u32 count = by_register ? r[(op >> 8) & 15] & 0xFF : (op >> 7) & 31;
        if (count == 0) {
            if (by_register || kind == 0) return value;
            if (kind == 3) {
                fail("rrx", op);
                return 0;
            }
            count = 32;
        }
        if (kind == 0) {
            carry = count <= 32 && ((value >> (32 - count)) & 1);
            return count < 32 ? value << count : 0;
        }
        if (kind == 1) {
            carry = count <= 32 && ((value >> (count - 1)) & 1);
            return count < 32 ? value >> count : 0;
        }
        if (kind == 2) {
            const u32 sign = value >> 31 ? 0xFFFFFFFFu : 0;
            if (count >= 32) {
                carry = sign != 0;
                return sign;
            }
            carry = (value >> (count - 1)) & 1;
            return value >> count | sign << (32 - count);
        }
        count &= 31;
        const u32 turned = count == 0 ? value : value >> count | value << (32 - count);
        carry = turned >> 31;
        return turned;
    }
};

}  // namespace arm926

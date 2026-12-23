// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/gcnetsearch.hpp"

#include "codescan.hpp"

#include <algorithm>
#include <set>

namespace riftwii {
namespace {

class Words {
public:
    explicit Words(const std::vector<CodeRange>& text) : text_(text) {}
    bool has(std::uint32_t a) const { return find(a) != nullptr; }
    std::uint32_t at(std::uint32_t a) const {
        const std::uint8_t* p = find(a);
        if (p == nullptr) return 0;
        return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
    }
    template <class F>
    void each(F f) const {
        for (const CodeRange& r : text_)
            for (std::uint32_t i = 0; i + 4 <= r.size; i += 4) f(r.address + i, at(r.address + i));
    }

private:
    const std::uint8_t* find(std::uint32_t a) const {
        for (const CodeRange& r : text_)
            if (r.size >= 4 && a >= r.address && a - r.address <= r.size - 4) return r.bytes + (a - r.address);
        return nullptr;
    }
    const std::vector<CodeRange>& text_;
};

unsigned opcode(std::uint32_t w) { return w >> 26; }
unsigned reg_d(std::uint32_t w) { return (w >> 21) & 31u; }
unsigned reg_a(std::uint32_t w) { return (w >> 16) & 31u; }
unsigned reg_b(std::uint32_t w) { return (w >> 11) & 31u; }

std::uint32_t bl_target(std::uint32_t at, std::uint32_t w) {
    if ((w & 0xFC000003u) != 0x48000001u) return 0;
    std::int32_t d = static_cast<std::int32_t>(w & 0x03FFFFFCu);
    if (d & 0x02000000) d -= 0x04000000;
    return at + static_cast<std::uint32_t>(d);
}

bool is_uncond_branch(std::uint32_t at, std::uint32_t w, std::uint32_t& target) {
    if ((w & 0xFC000003u) != 0x48000000u) return false;
    std::int32_t d = static_cast<std::int32_t>(w & 0x03FFFFFCu);
    if (d & 0x02000000) d -= 0x04000000;
    target = at + static_cast<std::uint32_t>(d);
    return true;
}

bool is_mr(std::uint32_t w, unsigned& dst, unsigned& src) {
    if (opcode(w) != 31 || ((w >> 1) & 0x3FFu) != 444 || reg_d(w) != reg_b(w)) return false;
    dst = reg_a(w);
    src = reg_d(w);
    return true;
}

bool is_ram_word(std::uint32_t addr) {
    return addr >= 0x80004000u && addr <= 0x817FFFFCu && (addr & 3u) == 0;
}

std::uint32_t function_start(const Words& code, std::uint32_t at, std::uint32_t max_back = 0x400) {
    for (std::uint32_t a = at; at - a < max_back; a -= 4) {
        if (!code.has(a)) return a != at ? a + 4 : 0;
        if (code.at(a) == 0x4E800020u && a != at) return a + 4;
    }
    return 0;
}

std::uint32_t function_end(const Words& code, std::uint32_t start, std::uint32_t max_len = 0x400) {
    for (std::uint32_t a = start; code.has(a) && a - start < max_len; a += 4) {
        if (code.at(a) == 0x4E800020u) return a;
    }
    return 0;
}

unsigned written_register(std::uint32_t w) {
    const unsigned op = opcode(w), d = reg_d(w), ra = reg_a(w);
    switch (op) {
    case 7: case 8: case 12: case 13: case 14: case 15:
    case 32: case 33: case 34: case 35:
    case 40: case 41: case 42: case 43: case 46:
        return d;
    case 20: case 21: case 23:
    case 24: case 25: case 26: case 27: case 28: case 29:
        return ra;
    case 31: break;
    default: return 32;
    }
    const unsigned xo = (w >> 1) & 0x3FFu;
    switch (xo) {
    case 24: case 26: case 28: case 60: case 124: case 284: case 316:
    case 412: case 444: case 476: case 536: case 792: case 824:
    case 922: case 954:
        return ra;
    case 19: case 23: case 55: case 87: case 119: case 279: case 311:
    case 339: case 343: case 375:
        return d;
    default: break;
    }
    switch (xo & 0x1FFu) {
    case 8: case 10: case 11: case 40: case 75: case 104: case 136:
    case 138: case 200: case 202: case 232: case 234: case 235:
    case 266: case 459: case 491:
        return d;
    default: return 32;
    }
}

void step_constants(std::uint32_t addr, std::uint32_t w, std::uint32_t val[32], bool known[32],
                    std::uint32_t last_write[32]) {
    const unsigned op = opcode(w), d = reg_d(w), ra = reg_a(w);
    const std::int32_t simm = static_cast<std::int16_t>(w & 0xFFFFu);
    const std::uint32_t uimm = w & 0xFFFFu;
    unsigned dst = 0, src = 0;
    if (op == 15) {  // lis / addis
        const bool from = ra != 0 && known[ra];
        val[d] = (ra == 0 ? 0u : val[ra]) + (static_cast<std::uint32_t>(simm) << 16);
        known[d] = ra == 0 || from;
        last_write[d] = addr;
    } else if (op == 14) {  // li / addi
        const bool from = ra != 0 && known[ra];
        val[d] = (ra == 0 ? 0u : val[ra]) + static_cast<std::uint32_t>(simm);
        known[d] = ra == 0 || from;
        last_write[d] = addr;
    } else if (op == 24) {  // ori
        val[ra] = val[d] | uimm;
        known[ra] = known[d];
        last_write[ra] = addr;
    } else if (is_mr(w, dst, src)) {
        val[dst] = val[src];
        known[dst] = known[src];
        last_write[dst] = addr;
    } else {
        if (op == 46) {
            for (unsigned r = d; r < 32; ++r) known[r] = false;
            return;
        }
        const unsigned wreg = written_register(w);
        if (wreg < 32) known[wreg] = false;
        if ((op == 33 || op == 35 || op == 41 || op == 43) && ra != 0) known[ra] = false;
        if (bl_target(addr, w)) {
            known[0] = false;
            for (unsigned r = 3; r <= 12; ++r) known[r] = false;
        }
    }
}

std::vector<std::pair<std::uint32_t, std::uint32_t>> reachable_function(const Words& code, std::uint32_t fn,
                                                                        std::uint32_t limit);

bool callback_calls_target(const Words& code, std::uint32_t fn, std::uint32_t target, unsigned depth,
                           std::vector<std::uint32_t>& visited) {
    if (!code.has(fn) || std::find(visited.begin(), visited.end(), fn) != visited.end()) return false;
    if (visited.size() >= 64) return false;
    visited.push_back(fn);

    constexpr std::uint32_t kScanBytes = 0x1000;
    for (const auto& [address, word] : reachable_function(code, fn, kScanBytes - 4)) {
        if (const std::uint32_t callee = bl_target(address, word)) {
            if (callee == target) return true;
            if (depth > 0 && code.has(callee) && callback_calls_target(code, callee, target, depth - 1, visited))
                return true;
        }
        std::uint32_t dest = 0;
        if (is_uncond_branch(address, word, dest) && (dest < fn || dest - fn >= kScanBytes) && depth > 0 &&
            callback_calls_target(code, dest, target, depth - 1, visited)) return true;
    }
    return false;
}

// Every instruction reachable from `fn` without following calls (a call
// returns to the next instruction) or crossing a return. An early `blr` in
// one switch arm does not hide the rest of the function.
std::vector<std::pair<std::uint32_t, std::uint32_t>> reachable_function(const Words& code, std::uint32_t fn,
                                                                        std::uint32_t limit) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
    if (!code.has(fn)) return out;
    std::set<std::uint32_t> seen;
    std::vector<std::uint32_t> todo{fn};
    while (!todo.empty()) {
        const std::uint32_t a = todo.back();
        todo.pop_back();
        if (a < fn || a - fn > limit || seen.count(a) != 0 || !code.has(a)) continue;
        seen.insert(a);
        const std::uint32_t w = code.at(a);
        out.emplace_back(a, w);
        const unsigned op = opcode(w);
        if (op == 18) {  // b / bl
            if ((w & 1u) != 0) {
                todo.push_back(a + 4);
            } else if ((w & 2u) == 0) {  // relative b; AA set is not a code offset
                std::int32_t d = static_cast<std::int32_t>(w & 0x03FFFFFCu);
                if (d & 0x02000000) d -= 0x04000000;
                const std::uint32_t target = a + static_cast<std::uint32_t>(d);
                if (target >= fn && target - fn <= limit) todo.push_back(target);
            }
            continue;
        }
        if (op == 16) {  // bc (conditional branch)
            std::uint32_t target = a + 4;
            if ((w & 2u) == 0) {
                std::int32_t d = static_cast<std::int32_t>(w & 0xFFFCu);
                if (d & 0x8000) d -= 0x10000;
                target = a + static_cast<std::uint32_t>(d);
            }
            if (target >= fn && target - fn <= limit) todo.push_back(target);
            todo.push_back(a + 4);
            continue;
        }
        if (op == 19) {  // bclr/bcctr family
            const unsigned xo = (w >> 1) & 0x3FFu;
            const unsigned bo = (w >> 21) & 31u;
            if ((xo == 16 || xo == 528) && bo == 20) {
                if ((w & 1u) != 0) todo.push_back(a + 4);  // linked: returns here
                continue;
            }
        }
        todo.push_back(a + 4);
    }
    std::sort(out.begin(), out.end());
    return out;
}

// HSD's raw pad queue push keeps qread, qwrite and qcount as bytes 1..3 of
// its control block and wraps the write index modulo the queue capacity, so
// the function stores to all three with one base register and divides.
bool raw_queue_writer_body(const Words& code, std::uint32_t fn) {
    const auto insns = reachable_function(code, fn, 0x1000);
    if (insns.empty()) return false;
    std::set<unsigned> stores[4];
    bool has_divide = false;
    for (const auto& insn : insns) {
        const unsigned op = opcode(insn.second);
        if (op == 38) {  // stb rS, d(rA)
            const unsigned base = reg_a(insn.second);
            const unsigned disp = insn.second & 0xFFFFu;
            if (disp >= 1 && disp <= 3) stores[disp].insert(base);
        } else if (op == 31) {
            const unsigned xo = (insn.second >> 1) & 0x3FFu;
            if (xo == 459 || xo == 491) has_divide = true;  // divwu / divw
        }
    }
    if (!has_divide) return false;
    for (unsigned base = 0; base < 32; ++base) {
        if (stores[1].count(base) != 0 && stores[2].count(base) != 0 && stores[3].count(base) != 0) return true;
    }
    return false;
}

bool raw_queue_writer(const Words& code, std::uint32_t fn) {
    if (raw_queue_writer_body(code, fn)) return true;
    const auto insns = reachable_function(code, fn, 0x800);
    for (const auto& insn : insns) {
        const std::uint32_t callee = bl_target(insn.first, insn.second);
        if (callee != 0 && raw_queue_writer_body(code, callee)) return true;
    }
    return false;
}

bool is_r13_swap_setter(const Words& code, std::uint32_t fn, std::uint32_t end, std::uint32_t disable_irq,
                        std::uint32_t restore_irq) {
    unsigned calls = 0;
    std::uint32_t disable_at = 0, restore_at = 0;
    unsigned incoming_reg = 3;
    std::uint32_t lwz_disp = 0x10000;
    unsigned old_reg = 32;
    bool stored = false, returned_old = false;

    for (std::uint32_t a = fn; a <= end; a += 4) {
        const std::uint32_t w = code.at(a);
        if (const std::uint32_t callee = bl_target(a, w)) {
            if (calls == 0 && callee == disable_irq) disable_at = a;
            else if (calls == 1 && callee == restore_irq) restore_at = a;
            else return false;
            ++calls;
            continue;
        }
        unsigned dst = 0, src = 0;
        if (is_mr(w, dst, src)) {
            if (!disable_at && src == 3) incoming_reg = dst;
            if (restore_at && dst == 3 && src == old_reg) returned_old = true;
        }
        if (!disable_at && (w & 0xFC1F0000u) == 0x800D0000u) {  // lwz rX, disp(r13)
            old_reg = reg_d(w);
            lwz_disp = w & 0xFFFFu;
        }
        if (disable_at && !restore_at && (w & 0xFC1F0000u) == 0x900D0000u) {  // stw rY, disp(r13)
            if ((w & 0xFFFFu) == lwz_disp && reg_d(w) == incoming_reg) stored = true;
        }
    }
    return calls == 2 && disable_at && restore_at && lwz_disp < 0x10000 && stored && returned_old;
}

std::uint32_t find_sampling_setter(const Words& code, std::uint32_t pad_sampling) {
    if (!pad_sampling) return 0;
    std::set<std::uint32_t> found;
    code.each([&](std::uint32_t start, std::uint32_t) {
        if (code.has(start - 4) && code.at(start - 4) != 0x4E800020u) return;
        const std::uint32_t end = function_end(code, start, 0xA0);
        if (!end) return;

        std::uint32_t val[32]{};
        bool known[32]{};
        std::uint32_t last_write[32]{};
        bool references_handler = false;
        unsigned incoming_reg = 3, old_reg = 32;
        std::uint32_t lwz_disp = 0x10000, stw_disp = 0x10000;
        unsigned stw_reg = 32;
        bool returned_old = false;

        for (std::uint32_t a = start; a <= end; a += 4) {
            const std::uint32_t w = code.at(a);
            if (bl_target(a, w) && known[3] && val[3] == pad_sampling) references_handler = true;
            step_constants(a, w, val, known, last_write);
            unsigned dst = 0, src = 0;
            if (is_mr(w, dst, src)) {
                if (src == 3 && stw_disp == 0x10000) incoming_reg = dst;
                if (dst == 3 && src == old_reg) returned_old = true;
            }
            if ((w & 0xFC1F0000u) == 0x800D0000u && lwz_disp == 0x10000) {
                old_reg = reg_d(w);
                lwz_disp = w & 0xFFFFu;
            }
            if ((w & 0xFC1F0000u) == 0x900D0000u) {
                stw_reg = reg_d(w);
                stw_disp = w & 0xFFFFu;
            }
        }
        if (references_handler && lwz_disp < 0x10000 && stw_disp == lwz_disp &&
            (stw_reg == 3 || stw_reg == incoming_reg) && returned_old) {
            found.insert(start);
        }
    });
    return found.size() == 1 ? *found.begin() : 0;
}

// Whether `w` may read general register `reg` as a source. The value a
// registration loads into r3 must not be consumed by another instruction
// between the write that makes it and the setter call: replacing that
// write with `li r3,0` would change the other use too.
bool reads_register(std::uint32_t w, unsigned reg) {
    const unsigned op = opcode(w), d = reg_d(w), a = reg_a(w), b = reg_b(w);
    if (op == 16 || op == 18 || op == 19) return false;  // branches and calls have no GPR operands
    if (op == 7 || op == 8 || op == 12 || op == 13 || op == 14 || op == 15) return a == reg;
    if (op == 10 || op == 11) return a == reg;  // cmp/cmpi
    if (op >= 32 && op <= 35) return a == reg;  // integer loads
    if (op >= 36 && op <= 39) return d == reg || a == reg;  // integer stores
    if (op == 40 || op == 41 || op == 42 || op == 43) return a == reg;  // halfword loads
    if (op == 44 || op == 45) return d == reg || a == reg;  // halfword stores
    if (op == 20 || op == 21 || op == 23 || (op >= 24 && op <= 29)) return d == reg || a == reg || b == reg;
    if (op == 31) return d == reg || a == reg || b == reg;
    return d == reg || a == reg || b == reg;
}

bool find_reg_constant_at_call(const Words& code, std::uint32_t call_site, unsigned reg, std::uint32_t& value,
                               std::uint32_t& patch_site) {
    std::uint32_t block_start = call_site;
    for (std::uint32_t a = call_site - 4; code.has(a) && call_site - a <= 48; a -= 4) {
        const std::uint32_t w = code.at(a);
        const unsigned op = opcode(w);
        if (w == 0x4E800020u || op == 16 || op == 18 || op == 19 || bl_target(a, w) != 0) break;
        block_start = a;
    }
    if (block_start == call_site) return false;
    std::uint32_t val[32]{};
    bool known[32]{};
    std::uint32_t last_write[32]{};
    for (std::uint32_t a = block_start; a < call_site; a += 4)
        step_constants(a, code.at(a), val, known, last_write);
    if (reg >= 32 || !known[reg] || last_write[reg] == 0) return false;
    value = val[reg];
    patch_site = last_write[reg];
    return true;
}

void scan_mt_function(const Words& code, std::uint32_t fn, std::uint32_t end, GcMersenneTwister& out,
                      bool& has_624) {
    std::uint32_t val[32]{};
    bool known[32]{};
    std::uint32_t last_write[32]{};
    std::vector<std::uint32_t> r13_disps;
    std::uint32_t mt_candidate = 0;
    std::uint32_t mti_cmp = 0;

    for (std::uint32_t a = fn; a <= end; a += 4) {
        const std::uint32_t w = code.at(a);
        step_constants(a, w, val, known, last_write);
        if (w == 0x4E800020u) break;
        const unsigned op = opcode(w);
        if ((op == 10 || op == 11 || op == 8) && (w & 0xFFFFu) == 0x0270u) has_624 = true;
        if ((w & 0xFC1F0000u) == 0x800D0000u || (w & 0xFC1F0000u) == 0x900D0000u) {
            const std::uint32_t disp = static_cast<std::uint32_t>(static_cast<std::int16_t>(w & 0xFFFFu));
            r13_disps.push_back(disp);
            // If loaded and immediately compared with 624 or 623, this is mti.
            if (op == 32) {
                const unsigned r = reg_d(w);
                for (std::uint32_t b = a + 4; b <= std::min(end, a + 16); b += 4) {
                    const std::uint32_t wb = code.at(b);
                    if ((opcode(wb) == 10 || opcode(wb) == 11) && reg_a(wb) == r &&
                        ((wb & 0xFFFFu) == 0x0270u || (wb & 0xFFFFu) == 0x026Fu)) {
                        mti_cmp = disp;
                    }
                }
            }
        }
        // stw rX, 0(rBase) where rBase holds a RAM address (mt[0]).
        if (op == 36 && (w & 0xFFFFu) == 0 && reg_a(w) != 0 && reg_a(w) != 1 && reg_a(w) != 13 &&
            known[reg_a(w)] && is_ram_word(val[reg_a(w)]) && !mt_candidate) {
            mt_candidate = val[reg_a(w)];
        }
        if (op == 14 && reg_a(w) != 0 && reg_a(w) != 1 && reg_a(w) != 13 && known[reg_d(w)] &&
            is_ram_word(val[reg_d(w)]) && !mt_candidate) {
            mt_candidate = val[reg_d(w)];
        }
    }
    if (mti_cmp) out.mti = mti_cmp;
    else if (r13_disps.size() == 1) out.mti = r13_disps.front();
    else if (!r13_disps.empty() && std::count(r13_disps.begin(), r13_disps.end(), r13_disps.front()) ==
                                        static_cast<std::ptrdiff_t>(r13_disps.size())) {
        out.mti = r13_disps.front();
    }
    out.mt = mt_candidate;
}

// Whether an instruction may change r12, the register a callback call
// takes its target from. Compares, stores and the SDK's "skip the call when
// no callback is set" branch only read it; a call clobbers it. Unsure
// cases count as a write, so a doubtful site is skipped rather than patched.
bool may_write_r12(std::uint32_t w) {
    const unsigned op = opcode(w);
    if (op == 10 || op == 11) return false;                       // cmpli, cmpi
    if (op == 16) return (w & 1u) != 0;                           // bc; bcl calls
    if (op == 18 || op == 19) return true;                        // b/bl, blr/bctr
    if (op >= 48 && op <= 55) return false;                       // float loads/stores: FPRs
    if (op == 36 || op == 38 || op == 44) return false;           // stw, stb, sth
    if (op == 37 || op == 39 || op == 45) return reg_a(w) == 12;  // their update forms write rA
    if (op == 31) {
        const unsigned extended = (w >> 1) & 0x3FFu;
        if (extended == 0u || extended == 32u) return false;      // cmp, cmpl
    }
    return reg_d(w) == 12 || reg_a(w) == 12;
}

// The function holding `address`: from its stwu r1 prologue up to the
// next function's. 0 when no prologue is close enough to be sure.
bool function_bounds(const Words& code, std::uint32_t address, std::uint32_t& start, std::uint32_t& end) {
    start = 0;
    for (std::uint32_t a = address; code.has(a) && address - a <= 0x400u; a -= 4) {
        if ((code.at(a) & 0xFFFF8000u) == 0x94218000u) {  // stwu r1, -n(r1)
            start = a;
            break;
        }
        if (a < 4) break;
    }
    if (!start) return false;
    end = address + 4;
    while (code.has(end) && end - address < 0x600u && (code.at(end) & 0xFFFF8000u) != 0x94218000u) end += 4;
    return true;
}

}  // namespace

std::uint32_t find_gc_retrace_update(const std::vector<CodeRange>& text, std::uint32_t vi_wait) {
    const Words code(text);
    const auto counter = code.at(vi_wait + 24);
    if (!vi_wait || counter >> 16 != 0x83CD || code.at(vi_wait + 40) != (counter & 0xFC1FFFFF)) return 0;

    // VIGetRetraceCount must return the very word VIWaitForRetrace polls.
    const auto getter_load = (counter & 0xFFFF) | 0x806D0000u;
    std::uint32_t match = 0;
    unsigned matches = 0;
    code.each([&](std::uint32_t address, std::uint32_t word) {
        if (bl_target(address, word) != vi_wait || code.at(address + 4) != 0x3BBD0001) return;
        const auto site = address - 20;
        const auto getter = bl_target(site, code.at(site));
        if (!getter || code.at(getter) != getter_load || code.at(getter + 4) != 0x4E800020) return;
        const auto previous = code.at(site + 4);
        if (previous >> 16 != 0x800D || code.at(site + 8) != 0x7C7D1B78 ||
            code.at(site + 12) != 0x7C030000 || (code.at(site + 16) & ~0x00200000u) != 0x4082000C ||
            code.at(site + 28) != 0x7FE3FB78 || code.at(site + 32) != (0x93AD0000u | (previous & 0xFFFF))) return;
        match = site;
        ++matches;
    });
    return matches == 1 ? match : 0;
}

GcRetraceCallbacks find_gc_retrace_callbacks(const std::vector<CodeRange>& text, std::uint32_t vi_wait) {
    GcRetraceCallbacks result;
    const Words code(text);
    if (!vi_wait || !code.has(vi_wait)) return result;
    // VIWaitForRetrace polls the SDK's cached field word twice, 16 bytes
    // apart: lwz rD, field(r13) before sleeping and lwz r0, field(r13) after.
    std::uint32_t field = 0;
    for (std::uint32_t a = vi_wait; a < vi_wait + 0x60 && code.has(a); a += 4) {
        const std::uint32_t w = code.at(a);
        if (opcode(w) != 32 || reg_a(w) != 13) continue;
        const std::uint32_t d = w & 0xFFFFu;
        const std::uint32_t later = code.at(a + 16);
        if (opcode(later) == 32 && reg_a(later) == 13 && (later & 0xFFFFu) == d) {
            field = d;
            break;
        }
    }
    if (!field) return result;
    // The VI interrupt handler advances the same word:
    //   lwz rD, field(r13); addi r0, rD, 1; stw r0, field(r13)
    std::uint32_t increment = 0;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (increment || opcode(w) != 32 || reg_a(w) != 13 || (w & 0xFFFFu) != field) return;
        const unsigned loaded = reg_d(w);
        if (code.at(a + 8) != (0x38000000u | (loaded << 16) | 1u)) return;
        if (code.at(a + 12) != (0x900D0000u | field)) return;
        increment = a + 12;
    });
    if (!increment) return result;
    // The handler calls the game's retrace callbacks as
    //   lwz r12, slot(r13); ...; lwz r3, field(r13); mtlr r12; blrl
    // (pre and post, a few instructions apart). Only sites inside the
    // handler itself count, and more than two means the shape is not the
    // SDK's: patch none rather than guess.
    std::uint32_t lo = 0;
    std::uint32_t hi = 0;
    if (!function_bounds(code, increment, lo, hi)) return result;
    GcRetraceCallbacks found;
    unsigned sites = 0;
    for (std::uint32_t q = lo; q + 4 < hi; q += 4) {
        if (code.at(q) != 0x7D8803A6u || code.at(q + 4) != 0x4E800021u) continue;  // mtlr r12; blrl
        std::uint32_t slot = 0;
        bool loaded_field = false;
        // The slot's load must be what reaches mtlr: nothing between may
        // write r12, or the call would run another target than the slot's.
        for (std::uint32_t p = q - 4; p >= lo && q - p <= 28; p -= 4) {
            const std::uint32_t w = code.at(p);
            if (opcode(w) == 32 && reg_d(w) == 12 && reg_a(w) == 13) {
                slot = w & 0xFFFFu;
                break;
            }
            if (may_write_r12(w)) break;
        }
        if (!slot || slot == field) continue;
        const std::uint32_t load_start = q - 24u;
        for (std::uint32_t p = load_start; p < q; p += 4) {
            const std::uint32_t w = code.at(p);
            if (opcode(w) == 32 && reg_d(w) == 3 && reg_a(w) == 13 && (w & 0xFFFFu) == field)
                loaded_field = true;
        }
        if (!loaded_field) continue;
        if (++sites > 2) return result;
        found.site[found.count] = q;
        found.slot[found.count] = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(slot)));
        ++found.count;
    }
    return found;
}

std::uint32_t find_gc_os_restore_interrupts(const std::vector<CodeRange>& text, std::uint32_t vi_wait) {
    const Words code(text);
    if (!vi_wait || !code.has(vi_wait)) return 0;
    unsigned calls = 0;
    for (std::uint32_t a = vi_wait; a < vi_wait + 0x60 && code.has(a); a += 4) {
        const std::uint32_t w = code.at(a);
        if (w == 0x4E800020u) break;
        if (const std::uint32_t target = bl_target(a, w)) {
            ++calls;
            if (calls == 3) return target;
        }
    }
    return 0;
}

std::uint32_t find_gc_dvd_queue_fallback(const std::vector<CodeRange>& text, std::uint32_t sleep,
                                         std::uint32_t restore) {
    const Words code(text);
    if (!sleep || !restore) return 0;
    std::set<std::uint32_t> queues;
    code.each([&](std::uint32_t a, std::uint32_t w) {
        if (bl_target(a, w) != sleep) return;
        const std::uint32_t load = code.at(a - 4);
        if ((load & 0xFFFF0000u) != 0x386D0000u || (load & 0xFFFFu) == 0) return;  // addi r3, r13, disp
        // Followed by a backwards unconditional branch into the status loop and OSRestoreInterrupts.
        std::uint32_t back = 0;
        if (!is_uncond_branch(a + 4, code.at(a + 4), back) || back >= a) return;
        bool restores = false;
        for (std::uint32_t c = a + 8; c <= a + 20 && code.has(c); c += 4) {
            if (bl_target(c, code.at(c)) == restore) restores = true;
        }
        if (!restores) return;
        // Look back up to 0x48 bytes (without crossing a blr) for DVD state checks (10 = canceled, 3 = cover open).
        bool seen_canceled = false, seen_cover = false;
        for (std::uint32_t p = a - 8; a - p <= 0x48 && code.has(p); p -= 4) {
            const std::uint32_t wp = code.at(p);
            if (wp == 0x4E800020u) break;
            if (wp == 0x2C03000Au) seen_canceled = true;  // cmplwi r3, 10
            if (wp == 0x2C030003u) seen_cover = true;     // cmplwi r3, 3
        }
        if (seen_canceled && seen_cover)
            queues.insert(static_cast<std::uint32_t>(static_cast<std::int16_t>(load & 0xFFFFu)));
    });
    return queues.size() == 1 ? *queues.begin() : 0;
}

GcNetCallbackMatch find_gc_pad_callback(const std::vector<CodeRange>& text, std::uint32_t pad_read,
                                        std::uint32_t disable_irq, std::uint32_t restore_irq,
                                        std::uint32_t pad_sampling) {
    const Words code(text);
    if (!pad_read) return {};

    std::set<std::uint32_t> setters;
    if (disable_irq && restore_irq) {
        code.each([&](std::uint32_t a, std::uint32_t w) {
            if (bl_target(a, w) != disable_irq) return;
            const std::uint32_t fn = function_start(code, a, 0x38);
            if (!fn) return;
            const std::uint32_t end = function_end(code, fn, 0x70);
            if (!end) return;
            if (is_r13_swap_setter(code, fn, end, disable_irq, restore_irq)) setters.insert(fn);
        });
    }
    if (const std::uint32_t sampling_setter = find_sampling_setter(code, pad_sampling)) {
        setters.insert(sampling_setter);
    }
    if (setters.empty()) return {};

    GcNetCallbackMatch match;
    std::set<std::uint32_t> callbacks;
    code.each([&](std::uint32_t call_site, std::uint32_t w) {
        const std::uint32_t setter = bl_target(call_site, w);
        if (!setter || setters.find(setter) == setters.end()) return;
        std::uint32_t cb = 0, patch_site = 0;
        if (!find_reg_constant_at_call(code, call_site, 3, cb, patch_site) || !code.has(cb)) return;
        // Only this hook replaces the load. No earlier user of r3 may see the replacement.
        for (std::uint32_t address = patch_site + 4; address < call_site; address += 4) {
            if (reads_register(code.at(address), 3)) return;
        }
        std::vector<std::uint32_t> visited;
        if (!callback_calls_target(code, cb, pad_read, 2, visited)) return;
        callbacks.insert(cb);
        if (callbacks.size() == 1) {
            match.callback = cb;
            match.setter = setter;
            match.registrations.push_back(patch_site);
        }
    });
    if (callbacks.size() != 1) return {};
    return match;
}

std::uint32_t find_gc_os_set_periodic_alarm(const std::vector<CodeRange>& text, std::uint32_t set_alarm,
                                            std::uint32_t disable_irq, std::uint32_t restore_irq) {
    const Words code(text);
    if (!set_alarm || !disable_irq || !restore_irq || !code.has(set_alarm)) return 0;

    // Extract InsertAlarm from OSSetAlarm (the call right before OSRestoreInterrupts).
    const std::uint32_t set_end = function_end(code, set_alarm, 0x100);
    if (!set_end) return 0;
    std::vector<std::uint32_t> set_calls;
    for (std::uint32_t a = set_alarm; a <= set_end; a += 4) {
        if (const std::uint32_t callee = bl_target(a, code.at(a))) set_calls.push_back(callee);
    }
    if (set_calls.size() < 3 || set_calls.front() != disable_irq || set_calls.back() != restore_irq) return 0;
    const std::uint32_t insert_alarm = set_calls[set_calls.size() - 2];

    const std::uint32_t lo = set_alarm > 0x400u ? set_alarm - 0x400u : 0u;
    const std::uint32_t hi = set_alarm + 0x400u;
    std::set<std::uint32_t> found;

    for (std::uint32_t fn = lo; fn < hi; fn += 4) {
        if (fn == set_alarm || !code.has(fn)) continue;
        if (code.has(fn - 4) && code.at(fn - 4) != 0x4E800020u) continue;
        const std::uint32_t end = function_end(code, fn, 0x120);
        if (!end) continue;

        std::vector<std::uint32_t> calls;
        unsigned stores[32]{};
        for (std::uint32_t a = fn; a <= end; a += 4) {
            const std::uint32_t w = code.at(a);
            if (const std::uint32_t callee = bl_target(a, w)) calls.push_back(callee);
            if (opcode(w) == 36) {  // stw rS, disp(rA)
                const unsigned base = reg_a(w);
                const std::uint32_t disp = w & 0xFFFFu;
                if (base != 0 && base != 1 && base != 13) {
                    if (disp == 0x18u) stores[base] |= 1u;
                    else if (disp == 0x1Cu) stores[base] |= 2u;
                    else if (disp == 0x20u) stores[base] |= 4u;
                    else if (disp == 0x24u) stores[base] |= 8u;
                }
            }
        }
        if (calls.size() < 3 || calls.front() != disable_irq || calls.back() != restore_irq ||
            calls[calls.size() - 2] != insert_alarm) {
            continue;
        }
        bool stores_period_and_start = false;
        for (unsigned r = 0; r < 32; ++r) {
            if (stores[r] == 0xFu) stores_period_and_start = true;
        }
        if (stores_period_and_start) found.insert(fn);
    }
    return found.size() == 1 ? *found.begin() : 0;
}

std::uint32_t find_gc_pad_queue_count(const std::vector<CodeRange>& text, std::uint32_t disable_irq,
                                      std::uint32_t restore_irq) {
    const Words code(text);
    if (!disable_irq || !restore_irq) return 0;
    std::set<std::uint32_t> found;
    code.each([&](std::uint32_t call_site, std::uint32_t w) {
        if (bl_target(call_site, w) != disable_irq) return;
        const std::uint32_t start = function_start(code, call_site, 0x80);
        if (!start) return;
        const std::uint32_t end = function_end(code, start, 0x120);
        if (!end) return;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> calls;
        unsigned qcount_loads = 0;
        unsigned loaded = 32;
        std::uint32_t load_at = 0, restore_at = 0;
        for (std::uint32_t a = start; a <= end; a += 4) {
            const std::uint32_t word = code.at(a);
            if (const std::uint32_t callee = bl_target(a, word)) {
                calls.emplace_back(a, callee);
                if (callee == restore_irq) restore_at = a;
            }
            if (opcode(word) == 34 && (word & 0xFFFFu) == 3) {  // lbz rD, 3(rA)
                ++qcount_loads;
                load_at = a;
                loaded = reg_d(word);
            }
        }
        if (calls.size() != 2 || calls[0].second != disable_irq || calls[1].second != restore_irq ||
            qcount_loads != 1 || loaded >= 32 || !restore_at || !load_at || load_at >= restore_at)
            return;
        // Follow the loaded byte through OSRestoreInterrupts and the rest
        // of the function to the return: an overwritten value or the
        // volatile r3 destroyed by the call is not the queue count.
        std::uint32_t holds = 1u << loaded;
        for (std::uint32_t a = load_at + 4; a <= end; a += 4) {
            const std::uint32_t word = code.at(a);
            if (bl_target(a, word) != 0) {
                // OSRestoreInterrupts may clobber r0 and r3..r12.
                holds &= ~(1u | (0x3FFu << 3));
                continue;
            }
            unsigned dst = 0, src = 0;
            const bool copy = is_mr(word, dst, src) && ((holds >> src) & 1u) != 0u;
            for (unsigned reg = 0; reg < 32; ++reg) {
                if (codescan::writes_register(word, reg)) holds &= ~(1u << reg);
            }
            if (copy) holds |= 1u << dst;
        }
        if ((holds >> 3) & 1u) found.insert(start);
    });
    return found.size() == 1 ? *found.begin() : 0;
}

GcPeriodicPadMatch find_gc_periodic_pad(const std::vector<CodeRange>& text, std::uint32_t pad_read,
                                        std::uint32_t periodic_alarm) {
    const Words code(text);
    if (!pad_read || !periodic_alarm) return {};

    std::vector<std::uint32_t> registrations;
    std::uint32_t callback = 0;
    code.each([&](std::uint32_t call_site, std::uint32_t w) {
        if (bl_target(call_site, w) != periodic_alarm) return;
        std::uint32_t cb = 0, write_site = 0;
        if (!find_reg_constant_at_call(code, call_site, 9, cb, write_site) || !code.has(cb)) return;
        std::vector<std::uint32_t> visited;
        if (!callback_calls_target(code, cb, pad_read, 2, visited)) return;
        callback = cb;
        registrations.push_back(call_site);
    });
    if (registrations.size() != 1) return {};

    GcPeriodicPadMatch match;
    match.callback = callback;
    match.registration = registrations.front();

    std::vector<std::pair<std::uint32_t, std::uint32_t>> read_calls;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> push_calls;
    for (const auto& insn : reachable_function(code, callback, 0x1000)) {
        const std::uint32_t callee = bl_target(insn.first, insn.second);
        if (callee == 0 || !code.has(callee)) continue;
        std::vector<std::uint32_t> visited;
        if (callee == pad_read || callback_calls_target(code, callee, pad_read, 2, visited))
            read_calls.emplace_back(insn.first, callee);
        if (raw_queue_writer(code, callee)) push_calls.emplace_back(insn.first, callee);
    }
    if (read_calls.size() != 1 || push_calls.size() != 1) return {};

    match.read_site = read_calls.front().first;
    match.read_fn = read_calls.front().second;
    if (push_calls.front().first == match.read_site) {
        match.combined = true;
        return match;
    }
    match.push_site = push_calls.front().first;
    match.push_fn = push_calls.front().second;
    return match;
}

GcMersenneTwister find_gc_mersenne_twister(const std::vector<CodeRange>& text) {
    const Words code(text);
    GcMersenneTwister from_twist, from_init;
    bool found_twist = false, found_init = false;

    code.each([&](std::uint32_t fn, std::uint32_t) {
        if (code.has(fn - 4) && code.at(fn - 4) != 0x4E800020u) return;
        const std::uint32_t end = function_end(code, fn, 0x240);
        if (!end) return;

        std::uint32_t val[32]{};
        bool known[32]{};
        std::uint32_t last_write[32]{};
        bool has_twist_const = false, has_init_const = false;
        for (std::uint32_t a = fn; a <= end; a += 4) {
            step_constants(a, code.at(a), val, known, last_write);
            const unsigned wreg = written_register(code.at(a));
            if (wreg < 32 && known[wreg]) {
                if (val[wreg] == 0x9908B0DFu) has_twist_const = true;
                if (val[wreg] == 0x6C078965u) has_init_const = true;
            }
        }
        if (!has_twist_const && !has_init_const) return;

        GcMersenneTwister candidate;
        bool has_624 = false;
        scan_mt_function(code, fn, end, candidate, has_624);
        if (!candidate.mti && !candidate.mt) return;
        if (has_twist_const && (has_624 || candidate.mti || candidate.mt)) {
            if (!found_twist) {
                from_twist = candidate;
                found_twist = true;
            }
        }
        if (has_init_const && (candidate.mt || has_624)) {
            if (!found_init) {
                from_init = candidate;
                found_init = true;
            }
        }
    });
    if (found_twist) return from_twist;
    if (found_init) return from_init;
    return {};
}

GcRandomStir find_gc_random_stir(const std::vector<CodeRange>& text) {
    const Words code(text);
    // The SDK's rand(): lis rX,0x41c6 and addi ...,12345 between a load and
    // a store of the same small-data word. Returns that word, or 0.
    auto sdk_rand_word = [&](std::uint32_t fn) -> std::uint32_t {
        std::uint32_t load = 0;
        bool multiplier = false, increment = false;
        for (std::uint32_t at = fn; code.has(at) && at - fn < 48; at += 4) {
            const std::uint32_t w = code.at(at);
            if (w == 0x4E800020u) break;
            if (!load && (w & 0xFC1F0000u) == 0x800D0000u) load = w;  // lwz rD,d(r13)
            if ((w & 0xFC1FFFFFu) == 0x3C0041C6u) multiplier = true;   // lis rD,0x41c6
            if (opcode(w) == 14 && (w & 0xFFFFu) == 0x3039u) increment = true;
            const bool store_back = (w & 0xFC1F0000u) == 0x900D0000u && load && (w & 0xFFFFu) == (load & 0xFFFFu);
            if (store_back && multiplier && increment)
                return static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(w & 0xFFFFu)));
        }
        return 0;
    };
    // The stir calls rand() near its start (Soulcalibur II: its first block).
    // The scan ends at the stir's return: a call after it is the next
    // function's, and a helper that only moves the flag must not count as a
    // stir, or the fallback would take out the call the wait depends on.
    // For the same reason only code the stir can reach counts: a call an
    // unconditional branch skips is never made. A branch out of the window
    // is not followed.
    auto stir_rand_word = [&](std::uint32_t stir) -> std::uint32_t {
        constexpr std::uint32_t kWindow = 0x100;
        bool seen[kWindow / 4] = {};
        std::uint32_t todo[kWindow / 4];  // each word goes in once
        unsigned count = 0;
        auto visit = [&](std::uint32_t at) {
            const std::uint32_t offset = at - stir;  // below the stir: huge
            if (offset >= kWindow || seen[offset / 4] || !code.has(at)) return;
            seen[offset / 4] = true;
            todo[count++] = at;
        };
        visit(stir);
        while (count > 0) {
            const std::uint32_t at = todo[--count];
            const std::uint32_t w = code.at(at);
            if (const std::uint32_t callee = bl_target(at, w)) {
                if (const std::uint32_t word = sdk_rand_word(callee)) return word;
            }
            if ((w & 0xFC000003u) == 0x48000000u) {  // b
                visit(at + (((w & 0x03FFFFFCu) ^ 0x02000000u) - 0x02000000u));
                continue;
            }
            if (w == 0x4E800020u || w == 0x4E800420u) continue;  // blr, bctr
            if ((w & 0xFC000003u) == 0x40000000u)  // bc: both ways
                visit(at + (((w & 0xFFFCu) ^ 0x8000u) - 0x8000u));
            visit(at + 4);
        }
        return 0;
    };
    GcRandomStir found;
    unsigned matches = 0;
    code.each([&](std::uint32_t site, std::uint32_t word) {
        const std::uint32_t stir = bl_target(site, word);
        if (!stir || !code.has(site + 4) || (code.at(site + 4) & 0xFFE00000u) != 0x88000000u) return;  // lbz r0,d(rA)
        for (std::uint32_t at = site + 8; at <= site + 24 && code.has(at + 4); at += 4) {
            const std::uint32_t w = code.at(at);
            const std::uint32_t back = 0x41820000u | ((site - (at + 4)) & 0xFFFCu);  // beq site
            const bool compare = (w & 0xFFFF07FFu) == 0x7C000000u || (w & 0xFFFF07FFu) == 0x7C000040u;  // cmpw/cmplw r0,rB
            if (compare && code.at(at + 4) == back) {
                const std::uint32_t rand_word = stir_rand_word(stir);
                if (!rand_word) return;
                ++matches;
                found.branch = at + 4;
                found.wait = site + 4;
                found.rand_word = rand_word;
                return;
            }
            if (opcode(w) == 16 || opcode(w) == 18 || opcode(w) == 19) return;
        }
    });
    return matches == 1 ? found : GcRandomStir{};
}

std::uint32_t find_gc_pad_reset(const std::vector<CodeRange>& text, std::uint32_t pad_read,
                                std::int32_t pad_enabled_offset, std::uint32_t disable_irq,
                                std::uint32_t restore_irq) {
    const Words code(text);
    if (!pad_read || !pad_enabled_offset || !disable_irq || !restore_irq) return 0;
    const std::uint32_t disp = static_cast<std::uint16_t>(pad_enabled_offset & 0xFFFF);
    const std::uint32_t lo = pad_read > 0x1000u ? pad_read - 0x1000u : 0u;
    const std::uint32_t hi = pad_read + 0x1000u;
    std::set<std::uint32_t> found;

    for (std::uint32_t fn = lo; fn < hi; fn += 4) {
        if (!code.has(fn)) continue;
        if (code.has(fn - 4) && code.at(fn - 4) != 0x4E800020u) continue;
        const std::uint32_t end = function_end(code, fn, 0x180);
        if (!end) continue;

        std::uint32_t first_bl = 0, first_bl_at = 0;
        std::uint32_t last_bl = 0, last_bl_at = 0;
        bool loads_enabled = false, stores_enabled = false, has_andc = false;
        bool has_spec4 = false, has_chan32 = false, reads_30e3 = false;

        for (std::uint32_t a = fn; a <= end; a += 4) {
            const std::uint32_t w = code.at(a);
            if (const std::uint32_t callee = bl_target(a, w)) {
                if (!first_bl) {
                    first_bl = callee;
                    first_bl_at = a;
                }
                last_bl = callee;
                last_bl_at = a;
            }
            if ((w & 0xFC1FFFFFu) == (0x800D0000u | disp)) loads_enabled = true;
            if ((w & 0xFC1FFFFFu) == (0x900D0000u | disp)) stores_enabled = true;
            if (opcode(w) == 31 && ((w >> 1) & 0x3FFu) == 60) has_andc = true;
            if ((opcode(w) == 10 || opcode(w) == 11) && (w & 0xFFFFu) == 4u) has_spec4 = true;
            if ((opcode(w) == 10 || opcode(w) == 11) && (w & 0xFFFFu) == 0x20u) has_chan32 = true;
            if ((w & 0xFC00FFFFu) == 0x880030E3u) reads_30e3 = true;
        }
        if (first_bl != disable_irq || first_bl_at - fn > 0x30u || last_bl != restore_irq) continue;
        if (!loads_enabled || !stores_enabled || !has_andc || !has_spec4 || !has_chan32 || reads_30e3) continue;

        bool returns_one = false;
        for (std::uint32_t a = last_bl_at + 4; a < end; a += 4) {
            if (code.at(a) == 0x38600001u) returns_one = true;  // li r3, 1
        }
        if (returns_one) found.insert(fn);
    }
    return found.size() == 1 ? *found.begin() : 0;
}

std::uint32_t compute_gc_net_sdk_end(std::uint32_t set_alarm, std::uint32_t text_end,
                                     const std::vector<std::uint32_t>& anchors) {
    // Without OSSetAlarm the range can't be placed; the whole executable
    // keeps real time, as before this bound existed, so the game's alarms
    // never read the shared clock.
    if (!set_alarm || text_end <= set_alarm) return text_end;
    std::uint32_t highest = set_alarm;
    for (std::uint32_t anchor : anchors) {
        if (anchor >= set_alarm && anchor < text_end && anchor > highest) highest = anchor;
    }
    // Leave room for the tail of the highest discovered SDK object (SIBios,
    // Pad, vi, EXIBios, or OSTime) without reaching into game code linked after
    // the SDK.
    constexpr std::uint32_t kSdkTailBytes = 0x2000u;
    if (text_end - highest <= kSdkTailBytes) return text_end;
    return highest + kSdkTailBytes;
}

}  // namespace riftwii

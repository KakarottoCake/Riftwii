// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/wiinetsearch.hpp"
#include "riftwii/byteorder.hpp"
#include "riftwii/checkedalloc.hpp"
#include "riftwii/osrestart.hpp"
#include "riftwii/symsearch.hpp"
#include "codescan.hpp"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <strings.h>

namespace riftwii {
namespace {

bool read_u32(const CodeRange& r, std::size_t off, std::uint32_t& out) {
    if (off + 4 > r.size) return false;
    out = be32(r.bytes + off);
    return true;
}

// Read relative to the matched code, never across a range boundary. For
// overlapping ranges the last successful read wins, as in the movie scans.
std::uint32_t word_from(const std::vector<CodeRange>& text, std::uint32_t base, std::uint32_t offset) {
    std::uint32_t word = 0;
    for (const CodeRange& range : text) {
        if (base >= range.address && base - range.address < range.size)
            read_u32(range, base - range.address + offset, word);
    }
    return word;
}

bool decode_bl(std::uint32_t insn, std::uint32_t at, std::uint32_t& target) {
    if (!codescan::is_call(insn)) return false;
    target = codescan::branch_target(insn, at);
    return true;
}

std::uint32_t find_os_get_tick(const std::vector<CodeRange>& text) {
    // mftb r3 (0x7C6C42E6) ; blr (0x4E800020)
    for (const CodeRange& r : text) {
        for (std::size_t off = 0; off + 8 <= r.size; off += 4) {
            std::uint32_t w0 = 0, w1 = 0;
            if (read_u32(r, off, w0) && read_u32(r, off + 4, w1) && w0 == 0x7C6C42E6u && w1 == 0x4E800020u) {
                return r.address + static_cast<std::uint32_t>(off);
            }
        }
    }
    return 0;
}

std::uint32_t find_os_get_system_time(const std::vector<CodeRange>& text) {
    // mftbu r3 ; mftb r4 ; mftbu r5 ; cmpw r3, r5 ; bne -16 ; blr
    static const std::uint32_t kPattern[6] = {
        0x7C6D42E6u, 0x7C8C42E6u, 0x7CAD42E6u, 0x7C032800u, 0x4082FFF0u, 0x4E800020u,
    };
    for (const CodeRange& r : text) {
        for (std::size_t off = 0; off + 24 <= r.size; off += 4) {
            bool match = true;
            for (std::size_t i = 0; i < 6; ++i) {
                std::uint32_t w = 0;
                if (!read_u32(r, off + i * 4, w) || w != kPattern[i]) {
                    match = false;
                    break;
                }
            }
            if (match) return r.address + static_cast<std::uint32_t>(off);
        }
    }
    return 0;
}

std::uint32_t find_os_get_time(const std::vector<CodeRange>& text, std::uint32_t sys_time) {
    if (sys_time == 0) return 0;
    for (const CodeRange& r : text) {
        for (std::size_t off = 0; off + 64 <= r.size; off += 4) {
            std::uint32_t w0 = 0;
            // Function prologue: stwu r1, -N(r1)
            if (!read_u32(r, off, w0) || (w0 & 0xFFFF8000u) != 0x94218000u) continue;
            bool called_sys = false;
            bool saw_30d8 = false;
            bool saw_30dc = false;
            for (std::size_t k = 1; k <= 24 && off + k * 4 < r.size; ++k) {
                const std::uint32_t at = r.address + static_cast<std::uint32_t>(off + k * 4);
                std::uint32_t w = 0, tgt = 0;
                if (!read_u32(r, off + k * 4, w)) break;
                if (w == 0x4E800020u) break;
                if (decode_bl(w, at, tgt) && tgt == sys_time) called_sys = true;
                if ((w >> 26) == 32u && (w & 0xFFFFu) == 0x30D8u) saw_30d8 = true;
                if ((w >> 26) == 32u && (w & 0xFFFFu) == 0x30DCu) saw_30dc = true;
            }
            if (called_sys && saw_30d8 && saw_30dc) {
                return r.address + static_cast<std::uint32_t>(off);
            }
        }
    }
    return 0;
}

// Whether the function whose stwu is at `begin` holds the graphics chip in
// reset while it waits on the clock: it stores 1 to the processor
// interface's reset register (0xCC003018), calls the plain clock read
// (os_get_system_time), stores 0 there and calls it again. `end` is past the function's blr.
bool holds_graphics_reset(const CodeRange& r, std::size_t begin, std::uint32_t sys_time, std::size_t& end) {
    constexpr std::size_t kLongest = 512;  // the longest seen is 436 bytes
    bool is_device_base[32] = {};
    bool is_constant[32] = {};
    std::uint32_t constant[32] = {};
    unsigned step = 0;  // of the four above
    for (std::size_t off = begin + 4; off < begin + kLongest; off += 4) {
        std::uint32_t w = 0, target = 0;
        if (!read_u32(r, off, w) || (w & 0xFFFF8000u) == 0x94218000u) return false;
        if (w == 0x4E800020u) {
            end = off + 4;
            return step == 4;
        }
        const unsigned rd = (w >> 21) & 31u, ra = (w >> 16) & 31u;
        if ((w >> 26) == 15u && ra == 0) {  // lis
            is_device_base[rd] = (w & 0xFFFFu) == 0xCC00u;
            is_constant[rd] = false;
        } else if ((w >> 26) == 14u) {  // li, addi
            is_device_base[rd] = false;
            is_constant[rd] = ra == 0;
            constant[rd] = w & 0xFFFFu;
        } else if ((w >> 26) == 36u && (w & 0xFFFFu) == 0x3018u && is_device_base[ra]) {  // stw
            const std::uint32_t wanted = step == 0 ? 1u : 0u;
            if ((step != 0 && step != 2) || !is_constant[rd] || constant[rd] != wanted) return false;
            ++step;
        } else {
            // Any other write to a register loses what it held, and so does
            // a call for the ones it may change.
            const bool call = decode_bl(w, r.address + static_cast<std::uint32_t>(off), target);
            if (call && (step == 1 || step == 3) && target == sys_time) ++step;
            for (unsigned g = 0; g < 32; ++g) {
                if ((call && ((codescan::kVolatileRegisters >> g) & 1u)) || codescan::writes_register(w, g))
                    is_device_base[g] = is_constant[g] = false;
            }
        }
    }
    return false;
}

// GXAbortFrame and the copy of its reset in the graphics shutdown, which the
// SDK's library keeps next to each other (a game may have only one). One
// stretch covers both, with only padding between them (a clock read there
// would lose the shared clock); anything else isn't the code this knows.
void find_graphics_reset(const std::vector<CodeRange>& text, std::uint32_t sys_time, std::uint32_t& start,
                         std::uint32_t& bytes) {
    constexpr std::uint32_t kPadding = 32;
    start = bytes = 0;
    if (sys_time == 0) return;
    std::uint32_t first = 0, last = 0;
    for (const CodeRange& r : text) {
        for (std::size_t off = 0; off + 4 <= r.size; off += 4) {
            std::uint32_t w = 0;
            std::size_t end = 0;
            if (!read_u32(r, off, w) || (w & 0xFFFF8000u) != 0x94218000u) continue;
            if (!holds_graphics_reset(r, off, sys_time, end)) continue;
            const std::uint32_t at = r.address + static_cast<std::uint32_t>(off);
            if (first == 0) {
                first = at;
            } else {
                if (at < last || at - last > kPadding) return;
                for (std::uint32_t gap = last; gap < at; gap += 4) {
                    std::uint32_t between = 0;
                    if (!read_u32(r, gap - r.address, between) || (between != 0 && between != 0x60000000u)) return;
                }
            }
            last = r.address + static_cast<std::uint32_t>(end);
        }
    }
    start = first;
    bytes = last - first;
}

// Newer SDKs (2009 on) note every call to IOS in a log of 96 lines, with the
// time: a search for a free line (li r0, 96; mtctr r0), the clock read, then
// a copy of an opened path into 48-byte names (mulli). Answers the address
// that read returns to, 0 when the game has no log or more than one fits.
std::uint32_t find_ipc_log_read(const std::vector<CodeRange>& text, const WiinetGameSymbols& clocks) {
    constexpr std::size_t kSearchToRead = 40, kLinesToCount = 8, kReadToName = 16;  // instructions, at most
    std::uint32_t found = 0;
    for (const CodeRange& r : text) {
        std::size_t lines = 0;  // just past the last search for a free line, 0: none yet
        for (std::size_t off = 0; off + 4 <= r.size; off += 4) {
            std::uint32_t w = 0, target = 0;
            if (!read_u32(r, off, w)) break;
            if (w == 0x38000060u) {  // li r0, 96
                for (std::size_t i = 1; i <= kLinesToCount; ++i) {
                    std::uint32_t next = 0;
                    if (read_u32(r, off + 4 * i, next) && next == 0x7C0903A6u) lines = off + 4 * i;  // mtctr r0
                }
            }
            if (lines == 0 || off <= lines || off - lines > 4 * kSearchToRead) continue;
            const std::uint32_t at = r.address + static_cast<std::uint32_t>(off);
            if (!decode_bl(w, at, target) || target == 0) continue;
            if (target != clocks.os_get_system_time && target != clocks.os_get_time) continue;
            for (std::size_t i = 1; i <= kReadToName; ++i) {
                std::uint32_t next = 0;
                if (!read_u32(r, off + 4 * i, next)) break;
                if ((next >> 26) != 7u || (next & 0xFFFFu) != 48u) continue;  // mulli rD, rA, 48
                if (found != 0) return 0;
                found = at + 4;
                break;
            }
        }
    }
    return found;
}

std::uint32_t find_retrace_count(const std::vector<CodeRange>& text, std::uint32_t sleep_thread,
                                 std::uint32_t r13_base, std::uint32_t& retrace_queue) {
    retrace_queue = 0;
    if (sleep_thread == 0 || r13_base == 0) return 0;
    for (const CodeRange& r : text) {
        for (std::size_t off = 8; off + 20 <= r.size; off += 4) {
            std::uint32_t w_bl = 0, tgt = 0;
            if (!read_u32(r, off, w_bl) || !decode_bl(w_bl, r.address + static_cast<std::uint32_t>(off), tgt)) continue;
            if (tgt != sleep_thread) continue;
            // Match VIWaitForRetrace loop:
            //   lwz rA, d1(r13)
            //   addi r3, r13, d2
            //   bl OSSleepThread
            //   lwz rB, d1(r13)
            //   cmplw rA, rB
            //   beq -16
            std::uint32_t w_load1 = 0, w_addi = 0, w_load2 = 0, w_cmp = 0, w_beq = 0;
            if (!read_u32(r, off - 8, w_load1) || !read_u32(r, off - 4, w_addi) ||
                !read_u32(r, off + 4, w_load2) || !read_u32(r, off + 8, w_cmp) ||
                !read_u32(r, off + 12, w_beq)) {
                continue;
            }
            if ((w_load1 >> 26) != 32u || ((w_load1 >> 16) & 31u) != 13u) continue;
            if ((w_load2 >> 26) != 32u || ((w_load2 >> 16) & 31u) != 13u) continue;
            if ((w_addi & 0xFFFF0000u) != 0x386D0000u) continue;  // addi r3, r13, simm
            const std::int16_t d1 = static_cast<std::int16_t>(w_load1 & 0xFFFFu);
            const std::int16_t d1_again = static_cast<std::int16_t>(w_load2 & 0xFFFFu);
            if (d1 != d1_again || w_beq != 0x4182FFF0u) continue;
            // cmplw rA, rB (opcode 31, xo 32) comparing the two loaded
            // values, in either order, and writing the condition field
            // that beq tests (CR0, BF 0).
            if ((w_cmp >> 26) != 31u || (w_cmp & 1u) != 0u || ((w_cmp >> 21) & 31u) != 0u ||
                ((w_cmp >> 1) & 0x3FFu) != 32u)
                continue;
            const unsigned loaded1 = (w_load1 >> 21) & 31u;
            const unsigned loaded2 = (w_load2 >> 21) & 31u;
            const unsigned cmp_a = (w_cmp >> 16) & 31u;
            const unsigned cmp_b = (w_cmp >> 11) & 31u;
            if (!((cmp_a == loaded1 && cmp_b == loaded2) || (cmp_a == loaded2 && cmp_b == loaded1))) continue;
            // The addi gives the thread queue the retrace interrupt wakes.
            const std::int16_t d2 = static_cast<std::int16_t>(w_addi & 0xFFFFu);
            retrace_queue = r13_base + static_cast<std::uint32_t>(static_cast<std::int32_t>(d2));
            return r13_base + static_cast<std::uint32_t>(static_cast<std::int32_t>(d1));
        }
    }
    return 0;
}

// GXDrawDone tells the graphics chip to report back (register 0x45, value 2)
// and sleeps until the report's interrupt sets a flag:
//   again: addi r3, r13, queue
//          bl OSSleepThread
//          lbz rA, flag(r13)
//          cmpwi rA, 0
//          beq again
// Some games have it more than once, all with the one queue.
std::uint32_t find_draw_done_queue(const std::vector<CodeRange>& text, std::uint32_t sleep_thread,
                                   std::uint32_t r13_base) {
    constexpr std::size_t kCommandToSleep = 48;  // instructions; 28 to 42 in the 55 programs seen
    if (sleep_thread == 0 || r13_base == 0) return 0;
    std::uint32_t queue = 0;
    for (const CodeRange& r : text) {
        for (std::size_t off = 4; off + 16 <= r.size; off += 4) {
            std::uint32_t call = 0, target = 0, queue_load = 0, flag_load = 0, compare = 0, branch = 0;
            if (!read_u32(r, off, call) || !decode_bl(call, r.address + static_cast<std::uint32_t>(off), target)) continue;
            if (target != sleep_thread) continue;
            if (!read_u32(r, off - 4, queue_load) || !read_u32(r, off + 4, flag_load) ||
                !read_u32(r, off + 8, compare) || !read_u32(r, off + 12, branch)) {
                continue;
            }
            if ((queue_load & 0xFFFF0000u) != 0x386D0000u) continue;                          // addi r3, r13, simm
            if ((flag_load >> 26) != 34u || ((flag_load >> 16) & 31u) != 13u) continue;       // lbz rA, d(r13)
            const std::uint32_t flag_register = (flag_load >> 21) & 31u;
            const std::uint32_t either_compare = compare & ~0x04000000u;                      // cmpwi or cmplwi
            if (either_compare != (0x28000000u | (flag_register << 16)) || branch != 0x4182FFF0u) continue;
            bool command_high = false, command_low = false;
            for (std::size_t back = 2; back <= kCommandToSleep && back * 4 <= off; ++back) {
                std::uint32_t before = 0;
                if (!read_u32(r, off - back * 4, before)) break;
                if ((before & 0xFC1FFFFFu) == 0x3C004500u) command_high = true;               // lis rB, 0x4500
                const std::uint32_t opcode = before >> 26;
                if ((opcode == 14u || opcode == 24u) && (before & 0xFFFFu) == 2u) command_low = true;  // addi/ori 2
            }
            if (!command_high || !command_low) continue;
            const std::int16_t offset = static_cast<std::int16_t>(queue_load & 0xFFFFu);
            const std::uint32_t found = r13_base + static_cast<std::uint32_t>(static_cast<std::int32_t>(offset));
            if (queue != 0 && queue != found) return 0;  // two of them: which one is not known
            queue = found;
        }
    }
    return queue;
}

bool decode_or(std::uint32_t insn, unsigned& dst, unsigned& src) {
    // or rD, rS, rS is the SDK's mr rD, rS.
    if ((insn >> 26) != 31u || ((insn >> 1) & 0x3FFu) != 444u) return false;
    if (((insn >> 21) & 31u) != ((insn >> 11) & 31u)) return false;
    dst = (insn >> 16) & 31u;
    src = (insn >> 21) & 31u;
    return true;
}

bool is_li_one(std::uint32_t insn) {
    if ((insn >> 26) != 14u || ((insn >> 21) & 31u) == 0u || ((insn >> 16) & 31u) != 0u) return false;
    return (insn & 0xFFFFu) == 1u;
}

std::uint32_t find_sc_find_byte_array(const std::vector<CodeRange>& text) {
    // BOOL SCFindByteArrayItem(void* dst, u32 len, SCItemID id) in the
    // Revolution SDK: it saves the three arguments, looks the item id up in
    // the SYSCONF item table, asks the internal parser to describe the item,
    // checks its valid flag and byte length, then copies the item's bytes
    // (the source pointer in r4) into dst and returns 1. Other SDK getters
    // share the lookup but differ at the copy (replace calls memcmp first,
    // and the scalar getters take fewer arguments), so matching the table
    // lookup and the copy tail together picks this function alone.
    constexpr std::size_t kMaxWords = 160;
    for (const CodeRange& r : text) {
        for (std::size_t off = 0; off + 4 <= r.size; off += 4) {
            std::uint32_t first = 0;
            if (!read_u32(r, off, first)) break;
            // Function prologue: stwu r1, -frame(r1)
            if ((first & 0xFFFF0000u) != 0x94210000u) continue;
            if (static_cast<std::int16_t>(first & 0xFFFFu) >= 0) continue;
            const std::size_t limit = std::min<std::size_t>(kMaxWords, (r.size - off) / 4u);
            auto word = [&](std::size_t index) {
                std::uint32_t w = 0;
                read_u32(r, off + index * 4u, w);
                return w;
            };

            // Bound every phase, including its lookahead. A forward branch
            // can skip an early return, but a call cannot extend this body.
            std::size_t words = 1;
            std::size_t last_target = 0;
            for (; words < limit; ++words) {
                const std::uint32_t insn = word(words);
                if ((insn & 0xFFFF8000u) == 0x94218000u) break;
                if (insn == 0x4E800020u && words >= last_target) break;
                std::size_t distance = 0;
                if ((insn & 0xFC008003u) == 0x40000000u) {
                    distance = (insn & 0x7FFCu) / 4u;
                } else if ((insn & 0xFE000003u) == 0x48000000u) {
                    distance = (insn & 0x01FFFFFCu) / 4u;
                }
                if (distance && words + distance < limit)
                    last_target = std::max(last_target, words + distance);
            }

            unsigned dst_reg = 0, len_reg = 0, id_reg = 0;
            std::size_t dst_at = 0, len_at = 0, id_at = 0;
            for (std::size_t i = 1; i < 16u && i < words; ++i) {
                unsigned d = 0, s = 0;
                if (!decode_or(word(i), d, s) || d == 0) continue;
                if (s == 3u && dst_reg == 0u) {
                    dst_reg = d;
                    dst_at = i;
                } else if (s == 4u && len_reg == 0u) {
                    len_reg = d;
                    len_at = i;
                } else if (s == 5u && id_reg == 0u) {
                    id_reg = d;
                    id_at = i;
                }
            }
            if (dst_reg == 0u || len_reg == 0u || id_reg == 0u) continue;
            if (dst_reg == len_reg || dst_reg == id_reg || len_reg == id_reg) continue;
            if (!(dst_at < len_at && len_at < id_at && id_at - dst_at <= 10u)) continue;

            bool lookup = false;
            for (std::size_t i = 1; i + 2 < words && i < 120u && !lookup; ++i) {
                const std::uint32_t neg = word(i);
                if ((neg >> 26) != 31u || ((neg >> 1) & 0x3FFu) != 104u ||
                    ((neg >> 16) & 31u) != id_reg)
                    continue;
                const unsigned neg_dst = (neg >> 21) & 31u;
                for (std::size_t k = 1; k <= 4 && i + k < words; ++k) {
                    const std::uint32_t sl = word(i + k);
                    // slwi rT, rT, 1
                    if ((sl >> 26) != 21u || ((sl >> 21) & 31u) != neg_dst ||
                        ((sl >> 16) & 31u) != neg_dst || ((sl >> 11) & 31u) != 1u ||
                        ((sl >> 6) & 31u) != 0u || ((sl >> 1) & 31u) != 30u || (sl & 1u) != 0u)
                        continue;
                    for (std::size_t m = 1; m <= 4 && i + k + m < words; ++m) {
                        const std::uint32_t lh = word(i + k + m);
                        // lhzx rX, rA, rT
                        if ((lh >> 26) == 31u && ((lh >> 1) & 0x3FFu) == 279u &&
                            ((lh >> 11) & 31u) == neg_dst) {
                            lookup = true;
                            break;
                        }
                    }
                    if (lookup) break;
                }
            }
            if (!lookup) continue;

            bool matched = false;
            for (std::size_t pi = 1; pi + 3 < words && pi < 120u && !matched; ++pi) {
                const std::uint32_t add = word(pi);
                if ((add >> 26) != 14u || ((add >> 21) & 31u) != 4u || ((add >> 16) & 31u) != 1u)
                    continue;
                const std::int16_t base = static_cast<std::int16_t>(add & 0xFFFFu);
                if (base <= 0) continue;
                std::size_t call_at = 0;
                bool saw_call = false;
                for (std::size_t j = pi + 1; j <= pi + 3 && j < words; ++j) {
                    if (codescan::is_call(word(j))) {
                        call_at = j;
                        saw_call = true;
                        break;
                    }
                }
                if (!saw_call) continue;

                bool has_flag = false, has_size = false, copied = false;
                const std::size_t end = std::min<std::size_t>(words, call_at + 64u);
                for (std::size_t i = call_at + 1; i < end && !copied; ++i) {
                    const std::uint32_t w = word(i);
                    const unsigned op = w >> 26;
                    const unsigned ra = (w >> 16) & 31u;
                    const std::int16_t d = static_cast<std::int16_t>(w & 0xFFFFu);
                    // lbz rT, base+9(r1): the parsed item's valid flag
                    if (op == 34u && ra == 1u && d == base + 9) has_flag = true;
                    // lwz rT, base+16(r1) compared with the requested length
                    if (op == 32u && ra == 1u && d == base + 16) {
                        const unsigned rt = (w >> 21) & 31u;
                        for (std::size_t j = 1; j <= 3 && i + j < end; ++j) {
                            const std::uint32_t cw = word(i + j);
                            if ((cw >> 26) == 31u && ((cw >> 1) & 0x3FFu) == 32u) {
                                const unsigned a = (cw >> 16) & 31u;
                                const unsigned b = (cw >> 11) & 31u;
                                if ((a == rt && b == len_reg) || (a == len_reg && b == rt)) has_size = true;
                            }
                        }
                    }
                    // lwz r4, base+24(r1) before the copy: source, then dst
                    // in r3, length in r5, a call, and the TRUE result.
                    if (op == 32u && ((w >> 21) & 31u) == 4u && ra == 1u && d == base + 24) {
                        bool saw_dst = false, saw_len = false;
                        for (std::size_t j = i + 1; j < i + 9u && j < end; ++j) {
                            const std::uint32_t x = word(j);
                            unsigned dm = 0, sm = 0;
                            if (decode_or(x, dm, sm)) {
                                if (dm == 3u && sm == dst_reg) saw_dst = true;
                                if (dm == 5u && sm == len_reg) saw_len = true;
                                continue;
                            }
                            if (codescan::is_call(x)) {
                                if (saw_dst && saw_len) {
                                    for (std::size_t k = 1; k <= 2u && j + k < end; ++k) {
                                        if (is_li_one(word(j + k))) copied = true;
                                    }
                                }
                                break;
                            }
                        }
                    }
                }
                if (has_flag && has_size && copied) matched = true;
            }
            if (matched) return r.address + static_cast<std::uint32_t>(off);
        }
    }
    return 0;
}

std::uint32_t find_lcg_rng_seed(const std::vector<CodeRange>& text,
                                  const std::vector<CodeRange>& all,
                                  std::uint32_t r13_base) {
    if (r13_base == 0) return 0;
    std::uint32_t const_va = 0;
    for (const CodeRange& r : all) {
        for (std::size_t off = 0; off + 8 <= r.size; off += 4) {
            std::uint32_t w0 = 0, w1 = 0;
            if (read_u32(r, off, w0) && read_u32(r, off + 4, w1) &&
                w0 == 0x0019660Du && w1 == 0x3C6EF35Fu) {
                const_va = r.address + static_cast<std::uint32_t>(off);
                break;
            }
        }
        if (const_va != 0) break;
    }
    if (const_va == 0) return 0;

    const std::int64_t diff = static_cast<std::int64_t>(const_va) - static_cast<std::int64_t>(r13_base);
    if (diff < -32768 || diff + 4 > 32767) return 0;
    const std::uint16_t d1 = static_cast<std::uint16_t>(static_cast<std::int16_t>(diff));
    const std::uint16_t d2 = static_cast<std::uint16_t>(static_cast<std::int16_t>(diff + 4));

    std::vector<std::uint32_t> lcg_fns;
    for (const CodeRange& r : text) {
        for (std::size_t off = 4; off + 16 <= r.size; off += 4) {
            std::uint32_t w_load = 0, w_mul = 0, w_add = 0;
            if (!read_u32(r, off, w_load) || !read_u32(r, off + 4, w_mul) || !read_u32(r, off + 8, w_add)) {
                continue;
            }
            if (w_load != 0x80030000u && w_load != 0x80830000u) continue;
            if ((w_mul & 0xFC1FFFFFu) != (0x800D0000u | d1)) continue;
            if ((w_add & 0xFC1FFFFFu) != (0x800D0000u | d2)) continue;
            std::uint32_t w_prev = 0;
            std::uint32_t fn = r.address + static_cast<std::uint32_t>(off);
            if (read_u32(r, off - 4, w_prev) && (w_prev & 0xFFFF8000u) == 0x94218000u) {
                fn -= 4u;
            }
            lcg_fns.push_back(fn);
            if (lcg_fns.size() >= 16u) break;
        }
        if (lcg_fns.size() >= 16u) break;
    }
    if (lcg_fns.empty()) return 0;

    for (const CodeRange& r : text) {
        for (std::size_t off = 0; off + 8 <= r.size; off += 4) {
            std::uint32_t w0 = 0, w1 = 0, tgt = 0;
            if (!read_u32(r, off, w0) || !read_u32(r, off + 4, w1)) continue;
            if ((w0 & 0xFFFF0000u) != 0x386D0000u) continue;
            if (!decode_bl(w1, r.address + static_cast<std::uint32_t>(off + 4), tgt)) continue;
            for (std::uint32_t fn : lcg_fns) {
                if (tgt == fn) {
                    return r13_base + static_cast<std::uint32_t>(static_cast<std::int32_t>(
                                          static_cast<std::int16_t>(w0 & 0xFFFFu)));
                }
            }
        }
    }
    return 0;
}

// The MSL C library's rand(): a 32-bit linear congruential generator seeded
// through srand(), its state a word in small data. Kirby's Epic Yarn uses
// it (rand.c: state = state * 1103515245 + 12345). Match the constants and
// the small-data load/store pair so the seed can be watched at checkpoints.
std::uint32_t find_msl_rng_seed(const std::vector<CodeRange>& text, std::uint32_t r13_base) {
    if (r13_base == 0) return 0;
    for (const CodeRange& r : text) {
        for (std::size_t off = 0; off + 8 * 4 <= r.size; off += 4) {
            std::uint32_t lis = 0, load = 0, add_const = 0, mul = 0, add_bias = 0, store = 0;
            if (!read_u32(r, off, lis) || !read_u32(r, off + 4, load) ||
                !read_u32(r, off + 8, add_const) || !read_u32(r, off + 12, mul) ||
                !read_u32(r, off + 16, add_bias) || !read_u32(r, off + 20, store))
                continue;
            if ((lis >> 26) != 15u || ((lis >> 16) & 31u) != 0u || (lis & 0xFFFFu) != 0x41C6u) continue;
            const unsigned lis_dst = (lis >> 21) & 31u;
            if ((load >> 26) != 32u || ((load >> 16) & 31u) != 13u) continue;
            const unsigned seed_reg = (load >> 21) & 31u;
            if ((add_const >> 26) != 14u || ((add_const >> 16) & 31u) != lis_dst ||
                (add_const & 0xFFFFu) != 0x4E6Du)
                continue;
            const unsigned mult_reg = (add_const >> 21) & 31u;
            if ((mul >> 26) != 31u || ((mul >> 1) & 0x3FFu) != 235u ||
                ((mul >> 16) & 31u) != seed_reg || ((mul >> 11) & 31u) != mult_reg)
                continue;
            const unsigned prod_reg = (mul >> 21) & 31u;
            if ((add_bias >> 26) != 14u || ((add_bias >> 16) & 31u) != prod_reg ||
                (add_bias & 0xFFFFu) != 0x3039u)
                continue;
            const unsigned sum_reg = (add_bias >> 21) & 31u;
            if ((store >> 26) != 36u || ((store >> 21) & 31u) != sum_reg || ((store >> 16) & 31u) != 13u)
                continue;
            const std::int16_t d = static_cast<std::int16_t>(load & 0xFFFFu);
            if (static_cast<std::int16_t>(store & 0xFFFFu) != d) continue;
            const std::uint32_t seed = r13_base + static_cast<std::uint32_t>(static_cast<std::int32_t>(d));
            return (seed & 3u) == 0 ? seed : 0;
        }
    }
    return 0;
}

// One instruction of a function's shape: the bits that must match, and
// which bits those are (registers and opcodes kept; offsets, addresses and
// branch targets left out because they move between games and regions).
struct ShapeWord {
    std::uint32_t value;
    std::uint32_t mask;
};

constexpr std::uint32_t kExact = 0xFFFFFFFFu;
constexpr std::uint32_t kKeepRegisters = 0xFFFF0000u;  // D-form: drop the offset
constexpr std::uint32_t kCallOnly = 0xFC000003u;      // bl, any target

// FunctionAsyncExecutor::isEnd(name): lock the executor's mutex, walk its
// list of jobs comparing each job's name with `name`, unlock, return the
// found job's "done" byte. Super Mario Galaxy (RMGE01) and Galaxy 2 (SB4E01)
// compile it to the same instructions; only addresses and offsets differ.
constexpr ShapeWord kAsyncEndShape[] = {
    {0x94210000u, kKeepRegisters},  // stwu r1, -frame(r1)
    {0x7C0802A6u, kExact},          // mflr r0
    {0x90010000u, kKeepRegisters},  // stw r0, lr(r1)
    {0x39610000u, kKeepRegisters},  // addi r11, r1, frame
    {0x48000001u, kCallOnly},       // bl _savegpr_29
    {0x3CA00000u, kKeepRegisters},  // lis r5, mutex@ha
    {0x7C7E1B78u, kExact},          // mr r30, r3 (this)
    {0x7C9D2378u, kExact},          // mr r29, r4 (name)
    {0x38650000u, kKeepRegisters},  // addi r3, r5, mutex@l
    {0x48000001u, kCallOnly},       // bl OSLockMutex
    {0x801E0000u, kKeepRegisters},  // lwz r0, count(r30)
    {0x3BFE0000u, kKeepRegisters},  // addi r31, r30, jobs
    {0x5400103Au, kExact},          // slwi r0, r0, 2
    {0x7C7E0214u, kExact},          // add r3, r30, r0
    {0x3BC30000u, kKeepRegisters},  // addi r30, r3, jobs (end)
    {0x48000008u, kExact},          // b compare
    {0x3BFF0004u, kExact},          // next: addi r31, r31, 4
    {0x7C1FF040u, kExact},          // compare: cmplw r31, r30
    {0x41820020u, kExact},          // beq found
    {0x807F0000u, kExact},          // lwz r3, 0(r31)
    {0x7FA4EB78u, kExact},          // mr r4, r29
    {0x80630000u, kKeepRegisters},  // lwz r3, name(r3)
    {0x48000001u, kCallOnly},       // bl (name comparison)
    {0x7C600034u, kExact},          // cntlzw r0, r3
    {0x5400D97Fu, kExact},          // rlwinm. r0, r0, 27, 5, 31
    {0x4182FFDCu, kExact},          // beq next
    {0x3C600000u, kKeepRegisters},  // found: lis r3, mutex@ha
    {0x83DF0000u, kExact},          // lwz r30, 0(r31)
    {0x38630000u, kKeepRegisters},  // addi r3, r3, mutex@l
    {0x48000001u, kCallOnly},       // bl OSUnlockMutex
    {0x887E0000u, kKeepRegisters},  // lbz r3, done(r30)
};

// The loader thread's "load finished" step in New Super Mario Bros. Wii's
// own disc library (mDvd): set the command's done byte, then signal the
// condition the waiting threads sleep on.
constexpr ShapeWord kLoadDoneShape[] = {
    {0x38000001u, kExact},          // li r0, 1
    {0x98030008u, kExact},          // stb r0, 8(r3)   (done)
    {0x806D0000u, kKeepRegisters},  // lwz r3, manager(r13)
    {0x38630028u, kExact},          // addi r3, r3, 40 (its condition)
    {0x48000000u, 0xFC000003u},     // b OSSignalCond
};

bool matches_shape(const CodeRange& range, std::size_t offset, const ShapeWord* shape, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        std::uint32_t insn = 0;
        if (!read_u32(range, offset + 4 * index, insn)) return false;
        if ((insn & shape[index].mask) != shape[index].value) return false;
    }
    return true;
}

// The only place the shape appears, or 0. Two copies means some other
// function looks the same, and hooking the wrong one would hold up
// something that isn't a load.
std::uint32_t find_one_shape(const std::vector<CodeRange>& text, const ShapeWord* shape, std::size_t shape_words) {
    std::uint32_t found = 0;
    for (const CodeRange& range : text) {
        for (std::size_t offset = 0; offset + 4 * shape_words <= range.size; offset += 4) {
            if (!matches_shape(range, offset, shape, shape_words)) continue;
            if (found) return 0;
            found = range.address + static_cast<std::uint32_t>(offset);
        }
    }
    return found;
}

// Resident Evil 4 (RB4E08): the setter and the generator next to it
// share a halfword in small data. The generator shifts the seed, adds
// its bytes and bumps a repeated result by 0x101. Checkpoints read a
// whole word, so only accept an aligned seed (followed by padding here).
std::uint32_t find_shift_rng_seed(const std::vector<CodeRange>& text, std::uint32_t small_data) {
    if (!small_data) return 0;
    constexpr ShapeWord start[] = {
        {0xB06D0000u, kKeepRegisters}, {0x4E800020u, kExact},
        {0x9421FFF0u, kExact}, {0xA08D0000u, kKeepRegisters}, {0x7C800E70u, kExact},
    };
    constexpr ShapeWord finish[] = {
        {0x40820010u, kExact}, {0x38030101u, kExact}, {0xB001000Au, kExact},
        {0x5403043Eu, kExact}, {0xB06D0000u, kKeepRegisters}, {0x8861000Au, kExact},
    };
    const auto setter = find_one_shape(text, start, sizeof(start) / sizeof(start[0]));
    if (!setter) return 0;
    for (const auto& range : text) {
        if (setter < range.address || setter - range.address >= range.size) continue;
        const std::size_t offset = setter - range.address;
        if (!matches_shape(range, offset + 14 * 4, finish, sizeof(finish) / sizeof(finish[0]))) return 0;
        std::uint32_t initial = 0, load = 0, store = 0;
        read_u32(range, offset, initial);
        read_u32(range, offset + 3 * 4, load);
        read_u32(range, offset + 18 * 4, store);
        if (initial != store || ((initial ^ load) & 0xFFFFu) != 0) return 0;
        const auto seed = small_data + static_cast<std::int16_t>(initial);
        return (seed & 3u) == 0 ? seed : 0;
    }
    return 0;
}

}  // namespace

std::uint32_t find_async_end(const std::vector<CodeRange>& text) {
    return find_one_shape(text, kAsyncEndShape, sizeof(kAsyncEndShape) / sizeof(kAsyncEndShape[0]));
}

std::uint32_t find_scene_poll(const std::vector<CodeRange>& text) {
    // Run one loading update, poll the queue, repeat on no message or a
    // different job. Intercept the second argument setup while r3 is the
    // queue, not the shared receive function used by unrelated threads.
    constexpr ShapeWord loop[] = {
        {0x806D0000u, kKeepRegisters}, {0x38800001u, kExact}, {0x48000001u, kCallOnly},
        {0x806D0000u, kKeepRegisters}, {0x48000001u, kCallOnly}, {0x80630050u, kExact},
        {0x38810008u, kExact}, {0x48000001u, kCallOnly}, {0x80010008u, kExact},
        {0x7C7F1B78u, kExact}, {0x2C000000u, kExact}, {0x4182FFD4u, kExact},
        {0x806D0000u, kKeepRegisters}, {0x48000001u, kCallOnly}, {0x7C1F1840u, kExact},
        {0x4082FFC4u, kExact},
    };
    // A null queue must skip the nonblocking receive and report no message.
    constexpr ShapeWord receive[] = {
        {0x9421FFE0u, kExact}, {0x7C0802A6u, kExact}, {0x2C030000u, kExact},
        {0x90010024u, kExact}, {0x38000000u, kExact}, {0x93E1001Cu, kExact},
        {0x7C9F2378u, kExact}, {0x90010008u, kExact}, {0x38000000u, kExact},
        {0x41820014u, kExact}, {0x38810008u, kExact}, {0x38A00000u, kExact},
        {0x48000001u, kCallOnly}, {0x7C601B78u, kExact}, {0x2C1F0000u, kExact},
        {0x41820008u, kExact}, {0x901F0000u, kExact},
    };
    const auto start = find_one_shape(text, loop, sizeof(loop) / sizeof(loop[0]));
    if (!start) return 0;
    const auto call = start + 7 * 4;
    std::uint32_t instruction = 0, target = 0;
    for (const auto& range : text) {
        if (call >= range.address && read_u32(range, call - range.address, instruction) &&
            decode_bl(instruction, call, target)) break;
    }
    for (const auto& range : text) {
        if (target >= range.address && target - range.address < range.size &&
            matches_shape(range, target - range.address, receive, sizeof(receive) / sizeof(receive[0]))) {
            return call - 4;
        }
    }
    return 0;
}

std::uint32_t find_load_done(const std::vector<CodeRange>& text) {
    return find_one_shape(text, kLoadDoneShape, sizeof(kLoadDoneShape) / sizeof(kLoadDoneShape[0]));
}

FileOpenEnd find_file_open_end(const std::vector<CodeRange>& text) {
    // r3: the file's number, r4: the caller's DVDFileInfo.
    constexpr ShapeWord shape[] = {
        {0x2C030000u, kExact},          // cmpwi r3, 0
        {0x41800024u, kExact},          // blt no_file
        {0x800D0000u, kKeepRegisters},  // lwz r0, entries(r13)
        {0x7C030040u, kExact},          // cmplw r3, r0
        {0x40800018u, kExact},          // bge no_file
        {0x1CE3000Cu, kExact},          // mulli r7, r3, 12
        {0x806D0000u, kKeepRegisters},  // lwz r3, table(r13)
        {0x7C03382Eu, kExact},          // lwzx r0, r3, r7
        {0x5400000Fu, kExact},          // clrrwi. r0, r0, 24
        {0x4182000Cu, kExact},          // beq a_file
        {0x38600000u, kExact},          // no_file: li r3, 0
        {0x4E800020u, kExact},          // blr
        {0x7C633A14u, kExact},          // a_file: add r3, r3, r7
        {0x80AD0000u, kKeepRegisters},  // lwz r5, place_shift(r13)
        {0x80C30004u, kExact},          // lwz r6, 4(r3)
        {0x38000000u, kExact},          // li r0, 0
        {0x38600001u, kExact},          // li r3, 1
        {0x7CC52C30u, kExact},          // srw r5, r6, r5
        {0x90A40030u, kExact},          // stw r5, 48(r4)
        {0x80AD0000u, kKeepRegisters},  // lwz r5, table(r13)
        {0x7CA53A14u, kExact},          // add r5, r5, r7
        {0x80A50008u, kExact},          // lwz r5, 8(r5)
        {0x90A40034u, kExact},          // stw r5, 52(r4)
        {0x90040038u, kExact},          // stw r0, 56(r4)
        {0x9004000Cu, kExact},          // stw r0, 12(r4)
        {0x4E800020u, kExact},          // blr
    };
    constexpr std::size_t kBefore = sizeof(shape) / sizeof(shape[0]) - kFileOpenWords;
    FileOpenEnd out;
    const std::uint32_t start = find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
    if (!start) return out;
    for (const auto& range : text) {
        if (start < range.address || start - range.address >= range.size) continue;
        for (std::size_t i = 0; i < kFileOpenWords; ++i) {
            if (!read_u32(range, start - range.address + (kBefore + i) * 4, out.before[i])) return {};
        }
    }
    // The original finds its table row twice. Finding it once leaves room for
    // the two stores a missing file needs.
    const std::uint32_t after[kFileOpenWords] = {
        0x41820014u,    // beq a_file
        0x38600000u,    // no_file: li r3, 0
        0x90640030u,    // stw r3, 48(r4)
        0x90640034u,    // stw r3, 52(r4)
        0x4E800020u,    // blr
        0x7C633A14u,    // a_file: add r3, r3, r7
        out.before[4],  // lwz r5, place_shift(r13)
        0x80C30004u,    // lwz r6, 4(r3)
        0x7CC52C30u,    // srw r5, r6, r5
        0x90A40030u,    // stw r5, 48(r4)
        0x80A30008u,    // lwz r5, 8(r3)
        0x90A40034u,    // stw r5, 52(r4)
        0x38000000u,    // li r0, 0
        0x38600001u,    // li r3, 1
        0x90040038u,    // stw r0, 56(r4)
        0x9004000Cu,    // stw r0, 12(r4)
        0x4E800020u,    // blr
    };
    std::copy(after, after + kFileOpenWords, out.after);
    out.address = start + kBefore * 4;
    return out;
}

MusicBeatSite find_music_beat(const std::vector<CodeRange>& text) {
    // updateBgmInfo: tempo with a 120 fallback, then three byte queries.
    // Intercept the last store, just before the game's replay check.
    constexpr ShapeWord shape[] = {
        {0x9421fff0, kExact}, {0x7c0802a6, kExact}, {0x90010014, kExact},
        {0x806d0000, kKeepRegisters}, {0x48000001, kCallOnly}, {0x5460043f, kExact},
        {0xb06d0000, kKeepRegisters}, {0x4082000c, kExact}, {0x38000078, kExact},
        {0xb00d0000, kKeepRegisters},
        {0x806d0000, kKeepRegisters}, {0x48000001, kCallOnly}, {0x986d0000, kKeepRegisters},
        {0x806d0000, kKeepRegisters}, {0x48000001, kCallOnly}, {0x986d0000, kKeepRegisters},
        {0x806d0000, kKeepRegisters}, {0x48000001, kCallOnly}, {0x986d0000, kKeepRegisters},
        {0x48000001, kCallOnly}, {0x2c030000, kExact}, {0x41820024, kExact},
    };
    const auto start = find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
    if (!start) return {};
    for (const auto& range : text) {
        if (start < range.address || start - range.address >= range.size) continue;
        const auto displacement = [&](unsigned index) {
            std::uint32_t word = 0;
            read_u32(range, start - range.address + index * 4, word);
            return static_cast<std::int16_t>(word);
        };
        const auto tempo = displacement(6);
        const auto beat = displacement(12);
        if ((tempo & 1) || displacement(9) != tempo || displacement(15) != beat + 1 ||
            displacement(18) != beat + 2) return {};
        return {start + 18 * 4, tempo, beat};
    }
    return {};
}

MusicBeatSite find_music_position(const std::vector<CodeRange>& text) {
    // The end of the function that answers how far the music has played: a
    // negative answer becomes 0, then one way out. Intercept the first load
    // after the result is in r3.
    constexpr ShapeWord shape[] = {
        {0x3BE00000u, kExact},  // li r31, 0
        {0x7FE0FE70u, kExact},  // srawi r0, r31, 31
        {0x7FFF0078u, kExact},  // andc r31, r31, r0
        {0x48000008u, kExact},  // b done
        {0x3BE00000u, kExact},  // li r31, 0
        {0x7FE3FB78u, kExact},  // done: mr r3, r31
        {0x83E1004Cu, kExact},  // lwz r31, 76(r1)
        {0x83C10048u, kExact},  // lwz r30, 72(r1)
        {0x83A10044u, kExact},  // lwz r29, 68(r1)
        {0x80010054u, kExact},  // lwz r0, 84(r1)
        {0x7C0803A6u, kExact},  // mtlr r0
        {0x38210050u, kExact},  // addi r1, r1, 80
        {0x4E800020u, kExact},  // blr
    };
    MusicBeatSite out;
    const std::uint32_t start = find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
    if (start) out.store = start + 6 * 4;
    return out;
}

// rand_r(state) of the MSL C library: the same generator with its state
// passed in, state = state * 1103515245 + 12345, answer bits 16 to 30.
constexpr ShapeWord kRandStateShape[] = {
    {0x3C8041C6u, kExact},  // lis r4, 0x41C6
    {0x80A30000u, kExact},  // lwz r5, 0(r3)
    {0x38044E6Du, kExact},  // addi r0, r4, 0x4E6D
    {0x7C8501D6u, kExact},  // mullw r4, r5, r0
    {0x38043039u, kExact},  // addi r0, r4, 12345
    {0x90030000u, kExact},  // stw r0, 0(r3)
    {0x5403847Eu, kExact},  // rlwinm r3, r0, 16, 17, 31
    {0x4E800020u, kExact},  // blr
};

std::uint32_t find_rand_state_seed(const std::vector<CodeRange>& text, std::uint32_t r13_base) {
    const std::uint32_t function =
        find_one_shape(text, kRandStateShape, sizeof(kRandStateShape) / sizeof(kRandStateShape[0]));
    if (function == 0 || r13_base == 0) return 0;
    constexpr std::size_t kLookBack = 8;
    std::uint32_t seed = 0;
    for (const CodeRange& r : text) {
        std::uint32_t insn = 0, target = 0;
        for (std::size_t off = 0; read_u32(r, off, insn); off += 4) {
            if (!decode_bl(insn, r.address + static_cast<std::uint32_t>(off), target) || target != function) continue;
            // The caller's `addi r3, r13, D`, with nothing else setting r3
            // and no branch on the way to the call.
            for (std::size_t back = 1; back <= kLookBack && back * 4 <= off; ++back) {
                std::uint32_t before = 0;
                if (!read_u32(r, off - back * 4, before)) break;
                const unsigned op = before >> 26;
                if ((before & 0xFFFF0000u) == 0x386D0000u) {
                    const std::uint32_t here = r13_base + static_cast<std::uint32_t>(
                                                              static_cast<std::int32_t>(static_cast<std::int16_t>(before & 0xFFFFu)));
                    if (seed != 0 && seed != here) return 0;  // more than one state: not the game's one seed
                    seed = here;
                    break;
                }
                const bool branch = op == 16 || op == 18 || op == 19;
                const bool sets_r3 = (op == 14 || op == 15 || (op >= 32 && op <= 35)) && ((before >> 21) & 31u) == 3u;
                const bool moves_to_r3 = (before & 0xFC0007FEu) == 0x7C000378u && ((before >> 16) & 31u) == 3u;
                if (branch || sets_r3 || moves_to_r3) break;
            }
        }
    }
    return (seed & 3u) == 0 ? seed : 0;
}

// A generator of the game's own: state = 2836 * (state / 127773)
// - 16807 * (state % 127773), Schrage's way to multiply by 16807 with the sign
// turned, its state a word in small data. Wii Party (SUPE01) picks its
// opponents and shuffles its minigames with it, and uses rand() above only
// in some minigames.
std::uint32_t find_schrage_rng_seed(const std::vector<CodeRange>& text, std::uint32_t r13_base) {
    if (r13_base == 0) return 0;
    constexpr std::size_t kLookBack = 32;  // to the load of the state
    std::uint32_t seed = 0;
    for (const CodeRange& r : text) {
        for (std::size_t off = 0; off + 4 * 4 <= r.size; off += 4) {
            std::uint32_t quotient = 0, rest = 0, difference = 0, store = 0;
            if (!read_u32(r, off, quotient) || !read_u32(r, off + 4, rest) || !read_u32(r, off + 8, difference) ||
                !read_u32(r, off + 12, store))
                continue;
            // mulli x, q, 2836; mulli y, m, 16807; subf z, y, x; stw z, state(r13)
            if ((quotient & 0xFC00FFFFu) != 0x1C000B14u || (rest & 0xFC00FFFFu) != 0x1C0041A7u) continue;
            const unsigned x = (quotient >> 21) & 31u, y = (rest >> 21) & 31u;
            if ((difference & 0xFC0007FFu) != 0x7C000050u || ((difference >> 16) & 31u) != y ||
                ((difference >> 11) & 31u) != x)
                continue;
            const unsigned z = (difference >> 21) & 31u;
            if ((store & 0xFFFF0000u) != (0x900D0000u | (z << 21))) continue;
            bool loaded = false;
            for (std::size_t back = 1; !loaded && back <= kLookBack && back * 4 <= off; ++back) {
                std::uint32_t before = 0;
                if (!read_u32(r, off - back * 4, before)) break;
                loaded = (before & 0xFC1FFFFFu) == (0x800D0000u | (store & 0xFFFFu));
            }
            if (!loaded) continue;
            const std::uint32_t here = r13_base + static_cast<std::uint32_t>(
                                                      static_cast<std::int32_t>(static_cast<std::int16_t>(store & 0xFFFFu)));
            if (seed != 0 && seed != here) return 0;  // more than one state: not the game's one seed
            seed = here;
        }
    }
    return (seed & 3u) == 0 ? seed : 0;
}

WiinetGameSymbols find_wiinet_game_symbols(const std::vector<CodeRange>& text,
                                           const std::vector<CodeRange>& all,
                                           std::uint32_t dol_entry) {
    WiinetGameSymbols out;
    out.os_get_tick = find_os_get_tick(text);
    out.os_get_system_time = find_os_get_system_time(text);
    out.os_get_time = find_os_get_time(text, out.os_get_system_time);
    find_graphics_reset(text, out.os_get_system_time, out.gx_reset_start, out.gx_reset_bytes);
    out.ipc_log_read = find_ipc_log_read(text, out);
    const std::uint32_t sleep_thread = find_os_sleep_thread(text);
    const std::uint32_t r13 = find_small_data_base(all, dol_entry);
    out.small_data_base = r13;
    out.retrace_count_addr = find_retrace_count(text, sleep_thread, r13, out.retrace_queue_addr);
    if (out.retrace_count_addr != 0) {
        out.os_sleep_thread = sleep_thread;
        // Only a call with the exact queue argument after a store to
        // retraceCount, in the same function. Ignore the sleep loop and
        // ambiguous matches. The handler sets up the next picture in between:
        // the call is 1,040 bytes on in Mario Sports Mix.
        const auto queue = 0x386D0000u | ((out.retrace_queue_addr - r13) & 0xFFFFu);
        const auto store = 0x900D0000u | ((out.retrace_count_addr - r13) & 0xFFFFu);
        unsigned matches = 0;
        for (const CodeRange& range : text) {
            std::uint32_t word, next, target;
            std::size_t until = 0;
            for (std::size_t off = 0; read_u32(range, off, word); off += 4) {
                if ((word & 0xFC1FFFFFu) == store) until = off + 2048;
                if (word == 0x4E800020u) until = 0;
                if (off >= until || word != queue || !read_u32(range, off + 4, next)) continue;
                const auto call = range.address + static_cast<std::uint32_t>(off) + 4;
                if (!decode_bl(next, call, target) || target == sleep_thread || target == call) continue;
                out.retrace_call = call;
                out.retrace_word = next;
                ++matches;
            }
        }
        if (matches != 1) out.retrace_call = out.retrace_word = 0;
    }
    out.draw_queue_addr = find_draw_done_queue(text, sleep_thread, r13);
    // The random numbers are only read, to compare the consoles.
    const std::uint32_t seed_base = r13 != 0 ? r13 : find_small_data_base_anywhere(text);
    out.rng_seed = find_lcg_rng_seed(text, all, seed_base);
    if (!out.rng_seed) out.rng_seed = find_shift_rng_seed(text, seed_base);
    if (!out.rng_seed) out.rng_seed = find_msl_rng_seed(text, seed_base);
    if (!out.rng_seed) out.rng_seed = find_rand_state_seed(text, seed_base);
    if (const std::uint32_t own = find_schrage_rng_seed(text, seed_base)) {
        out.rng_other = out.rng_seed;
        out.rng_seed = own;
    }
    out.sc_find_byte_array = find_sc_find_byte_array(text);
    return out;
}

std::uint32_t find_force_load_loop(const std::vector<CodeRange>& text) {
    constexpr ShapeWord shape[] = {
        {0x93E10008u, kExact},      // again: stw r31, 8(r1)
        {0x7F83E378u, kExact},      // mr r3, r28
        {0x38810008u, kExact},      // addi r4, r1, 8
        {0x38A00000u, kExact},      // li r5, 0
        {0x48000001u, kCallOnly},   // bl the loader
        {0x2C030000u, kExact},      // cmpwi r3, 0
        {0x4182FFE8u, kExact},      // beq again
        {0x807E0000u, kExact},      // lwz r3, 0(r30)
        {0x2C030000u, kExact},      // cmpwi r3, 0
        {0x4182FFDCu, kExact},      // beq again
    };
    return find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
}

std::uint32_t find_controller_start_wait(const std::vector<CodeRange>& text) {
    constexpr ShapeWord shape[] = {
        {0x38000078u, kExact},          // li r0, 120
        {0x900D0000u, kKeepRegisters},  // stw r0, the retraces left(r13)
        {0x38000000u, kExact},          // li r0, 0
        {0x900D0000u, kKeepRegisters},  // stw r0, waited(r13)
        {0x38000000u, kExact},          // li r0, 0
        {0x900D0000u, kKeepRegisters},  // stw r0, reading(r13)
        {0x48000001u, kCallOnly},       // bl OSDisableInterrupts
        {0x7C7E1B78u, kExact},          // mr r30, r3
        {0x3C600000u, kKeepRegisters},  // lis r3, the retrace callback
        {0x38630000u, kKeepRegisters},  // addi r3, r3, the retrace callback
        {0x48000001u, kCallOnly},       // bl VISetPostRetraceCallback
    };
    return find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
}

std::uint32_t find_draw_wait(const std::vector<CodeRange>& text, std::uint32_t os_get_tick) {
    constexpr ShapeWord shape[] = {
        {0x48000001u, kCallOnly},       // bl the clock
        {0x7C7D1B78u, kExact},          // mr r29, r3
        {0x3BC00001u, kExact},          // li r30, 1
        {0x3FE00000u, kKeepRegisters},  // lis r31, "Hung in WaitDrawDone"
        {0x48000050u, kExact},          // b is it drawn
        {0x48000001u, kCallOnly},       // again: bl the clock
        {0x7C641B78u, kExact},          // mr r4, r3
        {0x7FA3EB78u, kExact},          // mr r3, r29
        {0x48000001u, kCallOnly},       // bl milliseconds between the two
        {0xC00D0000u, kKeepRegisters},  // lfs f0, the limit(r13)
        {0xFC010040u, kExact},          // fcmpo cr0, f1, f0
        {0x40810034u, kExact},          // ble is it drawn
        {0x9BCD0000u, kKeepRegisters},  // stb r30, drawn(r13)
        {0x387F0000u, kKeepRegisters},  // addi r3, r31, "Hung in WaitDrawDone"
        {0x4CC63182u, kExact},          // crclr cr1eq
        {0x48000001u, kCallOnly},       // bl print
    };
    if (os_get_tick == 0) return 0;
    const std::uint32_t found = find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
    if (found == 0) return 0;
    // Both reads go to the clock, directly or through a branch to it.
    for (const std::uint32_t at : {found, found + kDrawWaitSecondRead}) {
        std::uint32_t insn = 0, clock = 0;
        if (!codescan::word_at(text, at, insn) || !decode_bl(insn, at, clock)) return 0;
        if (clock == os_get_tick) continue;
        if (!codescan::word_at(text, clock, insn) || (insn & 0xFC000003u) != 0x48000000u) return 0;
        if (!decode_bl(insn | 1u, clock, clock) || clock != os_get_tick) return 0;
    }
    return found;
}

std::uint32_t find_hung_chip_check(const std::vector<CodeRange>& text) {
    constexpr ShapeWord shape[] = {
        {0x48000001u, kCallOnly},  // bl microseconds since the frame was handed over
        {0x3CA00006u, kExact},     // lis r5, 6
        {0x3BA00000u, kExact},     // li r29, 0
        {0x38C51A80u, kExact},     // addi r6, r5, 0x1A80: 400,000
        {0x6C608000u, kExact},     // xoris r0, r3, 0x8000
        {0x6FA58000u, kExact},     // xoris r5, r29, 0x8000
        {0x7C662010u, kExact},     // subfc r3, r6, r4
        {0x7CA50110u, kExact},     // subfe r5, r5, r0
        {0x7CA00110u, kExact},     // subfe r5, r0, r0
        {0x7CA500D1u, kExact},     // neg. r5, r5
        {0x4082009Cu, kExact},     // bne not that late
        {0x48000001u, kCallOnly},  // bl the frame thrown away
        {0x48000001u, kCallOnly},  // bl GXAbortFrame
        {0x48000001u, kCallOnly},  // bl the picture drawn
    };
    constexpr std::uint32_t kBranchAt = 10 * 4;
    const std::uint32_t found = find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
    return found != 0 ? found + kBranchAt : 0;
}

TuneGone find_tune_gone(const std::vector<CodeRange>& text) {
    constexpr ShapeWord shape[] = {
        {0x880D0000u, kKeepRegisters},  // lbz r0, the sound is off(r13)
        {0x888D0000u, kKeepRegisters},  // lbz r4, the sound has begun(r13)
        {0x7C000034u, kExact},          // cntlzw r0, r0
        {0x80AD0000u, kKeepRegisters},  // lwz r5, the sound(r13)
        {0x5400D97Eu, kExact},          // srwi r0, r0, 5
        {0x7C800039u, kExact},          // and. r0, r4, r0
        {0x41820014u, kExact},          // beq no tune
        {0x80850000u, kKeepRegisters},  // lwz r4, its tunes(r5)
        {0x5460103Au, kExact},          // slwi r0, r3, 2
        {0x7C64002Eu, kExact},          // lwzx r3, r4, r0
        {0x48000008u, kExact},          // b +8
        {0x38600000u, kExact},          // no tune: li r3, 0
        {0x2C030000u, kExact},          // cmpwi r3, 0
        {0x41820060u, kExact},          // beq says no
        {0x80030000u, kExact},          // lwz r0, its sound(r3)
        {0x2C000000u, kExact},          // cmpwi r0, 0
        {0x4082000Cu, kExact},          // bne +12
        {0x38600000u, kExact},          // li r3, 0: gone
        {0x48000040u, kExact},          // b the answer
        {0x8803002Cu, kExact},          // lbz r0, begins later(r3)
        {0x2C000000u, kExact},          // cmpwi r0, 0
        {0x4182000Cu, kExact},          // beq +12
        {0x38600001u, kExact},          // li r3, 1
        {0x4800002Cu, kExact},          // b the answer
        {0x80030020u, kExact},          // lwz r0, paused(r3)
        {0x2C000000u, kExact},          // cmpwi r0, 0
        {0x4182000Cu, kExact},          // beq +12
        {0x38600002u, kExact},          // li r3, 2
        {0x48000018u, kExact},          // b the answer
        {0x8803002Du, kExact},          // lbz r0, told to stop(r3)
        {0x38600003u, kExact},          // li r3, 3: plays
        {0x2C000000u, kExact},          // cmpwi r0, 0
        {0x41820008u, kExact},          // beq the answer
        {0x38600004u, kExact},          // li r3, 4: stops
        {0x7C600034u, kExact},          // the answer: cntlzw r0, r3
        {0x5403D97Eu, kExact},          // srwi r3, r0, 5
        {0x4E800020u, kExact},          // blr
        {0x38600000u, kExact},          // says no: li r3, 0
        {0x4E800020u, kExact},          // blr
    };
    constexpr std::uint32_t kChangeFrom = 16 * 4;  // after the look at its sound
    TuneGone out;
    const std::uint32_t function = find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
    if (function == 0) return out;
    // The library's stop(sound, frames to fade): the function that stops a
    // tune, two before this one, ends with a call of it for one frame, made
    // only when the tune has a sound. All five words must be there, so no
    // other call with a 1 is taken for it.
    constexpr std::uint32_t kLookBack = 0x180;
    constexpr std::uint32_t kStopWords = 5;
    std::uint32_t stop = 0;
    for (const CodeRange& r : text) {
        if (function < r.address || function - r.address >= r.size) continue;
        const std::uint32_t function_at = function - r.address;
        for (std::uint32_t back = kStopWords * 4; stop == 0 && back <= kLookBack && back <= function_at; back += 4) {
            const std::uint32_t at = function_at - back;
            std::uint32_t sound = 0, compare = 0, none = 0, frames = 0, call = 0;
            if (!read_u32(r, at, sound) || !read_u32(r, at + 4, compare) || !read_u32(r, at + 8, none) ||
                !read_u32(r, at + 12, frames) || !read_u32(r, at + 16, call))
                continue;
            const bool has_sound = (sound & 0xFFE0FFFFu) == 0x80600000u &&  // lwz r3, its sound(rX)
                                   compare == 0x2C030000u &&                // cmpwi r3, 0
                                   (none & 0xFFFF0003u) == 0x41820000u;     // beq past the call
            if (has_sound && frames == 0x38800001u)  // li r4, 1
                (void)decode_bl(call, r.address + at + 16, stop);
        }
    }
    if (stop == 0) return out;
    out.address = function + kChangeFrom;
    const std::uint32_t call_at = out.address + 9 * 4;
    const std::uint32_t words[TuneGone::kWords] = {
        0x41820034u,                                     // beq gone
        0x8803002Du,                                     // lbz r0, told to stop(r3)
        0x2C000000u,                                     // cmpwi r0, 0
        0x41820048u,                                     // beq says no: it plays
        0x80630000u,                                     // lwz r3, its sound(r3)
        0x9421FFF0u,                                     // stwu r1, -16(r1)
        0x7C0802A6u,                                     // mflr r0
        0x90010014u,                                     // stw r0, 20(r1)
        0x38800000u,                                     // li r4, 0: without a fade
        0x48000001u | ((stop - call_at) & 0x03FFFFFCu),  // bl stop
        0x80010014u,                                     // lwz r0, 20(r1)
        0x7C0803A6u,                                     // mtlr r0
        0x38210010u,                                     // addi r1, r1, 16
        0x38600001u,                                     // gone: li r3, 1
        0x4E800020u,                                     // blr
        0x60000000u, 0x60000000u,
    };
    std::memcpy(out.words, words, sizeof(words));
    return out;
}

std::uint32_t find_sequence_position(const std::vector<CodeRange>& text) {
    constexpr ShapeWord getter[] = {
        {0x88030000u, kKeepRegisters},  // lbz r0, playing(r3)
        {0x2C000000u, kExact}, {0x4082000Cu, kExact}, {0x38600000u, kExact}, {0x4E800020u, kExact},
        {0x80630000u, kKeepRegisters},  // lwz r3, position(r3)
        {0x4E800020u, kExact}, {0, kExact},
    };
    // Keep the back pointer offset exact since the replacement uses it.
    constexpr ShapeWord detach[] = {
        {0x80830000u, kExact}, {0x2C040000u, kExact}, {0x41820018u, kExact}, {0x80040274u, kExact},
        {0x7C001840u, kExact}, {0x4082000Cu, kExact}, {0x38000000u, kExact}, {0x90040274u, kExact},
        {0x80030000u, kExact}, {0x2C000000u, kExact}, {0x4D820020u, kExact}, {0x38000000u, kExact},
        {0x90030000u, kExact}, {0x4E800020u, kExact}, {0, kExact},          {0, kExact},
    };
    const auto position = find_one_shape(text, getter, std::size(getter));
    if (!position) return 0;
    const auto release = find_one_shape(text, detach, std::size(detach));
    return release == position + kSequenceDetachOffset ? position : 0;
}

SequencePatch sequence_patch(std::uint32_t position) {
    // The only caller of the getter is in a module loaded later. It saves
    // the answer in r31, or sets r31 to zero if the handle is empty. Both
    // paths release the handle. On the empty path only, check for the exact
    // bl to the getter six words before the return address before changing
    // r31. The other callers (including tempo changes) keep their registers.
    const auto target = position + 24u + 1u;  // include the link bit
    return {{
                0x3860FFFFu,  // li r3, -1
                0x4E800020u,  // blr
                0x54C601BEu,  // clrlwi r6, r6, 6 (relative branch displacement and link)
                0x64C64800u,  // oris r6, r6, 0x4800
                0x7C053000u,  // cmpw r5, r6
                0x4C820020u,  // bnelr
                0x3BE0FFFFu,  // li r31, -1
                0x4E800020u,  // blr
            },
            {
                0x80830000u,  // lwz r4, 0(r3)
                0x2C040000u,  // cmpwi r4, 0
                0x41820020u,  // beq empty
                0x80040274u,  // lwz r0, 628(r4)
                0x7C001840u,  // cmplw r0, r3
                0x38000000u,  // li r0, 0
                0x40820008u,  // bne clear
                0x90040274u,  // stw r0, 628(r4)
                0x90030000u,  // clear: stw r0, 0(r3)
                0x4E800020u,  // blr
                0x7CE802A6u,  // empty: mflr r7
                0x80A7FFE8u,  // lwz r5, -24(r7)
                0x3CC00000u | (target >> 16),      // lis r6, target@h
                0x60C60000u | (target & 0xFFFFu),  // ori r6, r6, target@l
                0x7CC73050u,  // subf r6, r7, r6
                0x4BFFFCCCu,  // b position + 8
            }};
}

std::uint32_t find_operator_new(const std::vector<CodeRange>& text) {
    constexpr ShapeWord shape[] = {
        {0x9421FFD0u, kExact},          // stwu r1, -48(r1)
        {0x7C0802A6u, kExact},          // mflr r0
        {0x2C030000u, kExact},          // cmpwi r3, 0
        {0x90010034u, kExact},          // stw r0, 52(r1)
        {0x93E1002Cu, kExact},          // stw r31, 44(r1)
        {0x7C3F0B78u, kExact},          // mr r31, r1
        {0x93C10028u, kExact},          // stw r30, 40(r1)
        {0x7C7E1B78u, kExact},          // mr r30, r3: the size
        {0x40820008u, kExact},          // bne again
        {0x3BC00004u, kExact},          // li r30, 4
        {0x7FC3F378u, kExact},          // again: mr r3, r30
        {0x48000001u, kCallOnly},       // bl allocate
        {0x2C030000u, kExact},          // cmpwi r3, 0
        {0x40820054u, kExact},          // bne the end
        {0x818D0000u, kKeepRegisters},  // lwz r12, the new handler(r13)
        {0x2C0C0000u, kExact},          // cmpwi r12, 0
        {0x41820010u, kExact},          // beq none
        {0x7D8903A6u, kExact},          // mtctr r12
        {0x4E800421u, kExact},          // bctrl
        {0x4BFFFFDCu, kExact},          // b again
        {0x3C800000u, kKeepRegisters},  // none: lis r4, std::bad_alloc
        {0x3C600000u, kKeepRegisters},  // lis r3, its type
        {0x38840000u, kKeepRegisters},  // addi r4, r4, std::bad_alloc
        {0x3CA00000u, kKeepRegisters},  // lis r5, its destructor
        {0x909F0008u, kExact},          // stw r4, 8(r31)
        {0x38630000u, kKeepRegisters},  // addi r3, r3, its type
        {0x389F0008u, kExact},          // addi r4, r31, 8
        {0x38A50000u, kKeepRegisters},  // addi r5, r5, its destructor
        {0x48000001u, kCallOnly},       // bl throw, which never comes back
        {0x4BFFFFB4u, kExact},          // b again
        {0x48000010u, kExact},          // b the end
        {0x387F0010u, kExact},          // an exception not allowed here: addi r3, r31, 16
        {0x48000001u, kCallOnly},       // bl end the program
        {0x48000000u, kExact},          // b here
        {0x7FEAFB78u, kExact},          // the end: mr r10, r31
    };
    return find_one_shape(text, shape, sizeof(shape) / sizeof(shape[0]));
}

std::uint32_t find_read_status(const std::vector<CodeRange>& text) {
    constexpr ShapeWord shape[] = {
        {0x800D0000u, kKeepRegisters},  // again: lwz r0, let the game go on meanwhile(r13)
        {0x2C000000u, kExact},          // cmpwi r0, 0
        {0x41820008u, kExact},          // beq the look
        {0x48000001u, kCallOnly},       // bl the wait for the next frame
        {0x38610000u, kKeepRegisters},  // the look: addi r3, r1, the read
        {0x48000001u, kCallOnly},       // bl DVDGetCommandBlockStatus
        {0x2C030000u, kExact},          // cmpwi r3, 0
        {0x4082FFE4u, kExact},          // bne again
    };
    constexpr std::size_t kCall = 5;
    std::uint32_t found = 0;
    for (const CodeRange& r : text) {
        std::uint32_t word = 0;
        for (std::uint32_t at = 0; read_u32(r, at, word); at += 4) {
            std::uint32_t call = 0, target = 0;
            if (!matches_shape(r, at, shape, sizeof(shape) / sizeof(shape[0]))) continue;
            if (!read_u32(r, at + kCall * 4, call)) return 0;
            if (!decode_bl(call, r.address + at + static_cast<std::uint32_t>(kCall * 4), target)) return 0;
            if (found != 0 && found != target) return 0;
            found = target;
        }
    }
    // It saves its return address first, and the hook goes right after that.
    constexpr ShapeWord start[] = {
        {0x94210000u, 0xFFFF0000u},  // stwu r1, -frame(r1)
        {0x7C0802A6u, kExact},       // mflr r0
        {0x90010000u, 0xFFFF0000u},  // stw r0, frame + 4(r1)
    };
    if (found == 0) return 0;
    for (const CodeRange& r : text) {
        if (found < r.address || found - r.address >= r.size) continue;
        if (!matches_shape(r, found - r.address, start, sizeof(start) / sizeof(start[0]))) return 0;
        return found + 12;
    }
    return 0;
}

std::uint32_t find_first_waiting_read(const std::vector<CodeRange>& text, std::uint32_t status) {
    constexpr std::uint32_t kFunctionBytes = 0x100;
    std::uint32_t found = 0;
    if (status == 0) return 0;
    for (const CodeRange& r : text) {
        if (status < r.address || status - r.address >= r.size) continue;
        const std::uint32_t start = status - r.address;
        std::uint32_t call = 0, compare = 0, target = 0;
        for (std::uint32_t at = start; at < start + kFunctionBytes && read_u32(r, at, call); at += 4) {
            if (call == 0x4E800020u) break;  // blr
            if (!read_u32(r, at + 4, compare) || compare != 0x2C030000u) continue;  // cmpwi r3, 0
            if (!decode_bl(call, r.address + at, target)) continue;
            if (found != 0) return 0;
            found = target;
        }
    }
    return found;
}

namespace {

std::uint32_t branch(std::uint32_t from, std::uint32_t to, bool call) {
    return 0x48000000u | ((to - from) & 0x03FFFFFCu) | (call ? 1u : 0u);
}

// The changes for the previews (MoviePlayer::preview); false when the code
// isn't the one we know.
bool find_preview_player(const std::vector<CodeRange>& text, std::uint32_t wait_retrace, MoviePlayer::Word* out) {
    // The thread, after a picture: on to the next, then round until the
    // retrace count is two further.
    constexpr ShapeWord thread[] = {
        {0x7C1D0040u, kExact},     // cmplw r29, r0
        {0x41800008u, kExact},     // blt +8
        {0x3BA00000u, kExact},     // li r29, 0
        {0x48000001u, kCallOnly},  // again: bl the retraces so far
        {0x80010008u, kExact},     // lwz r0, 8(r1)
        {0x7C030040u, kExact},     // cmplw r3, r0
        {0x4080FF04u, kExact},     // bge the next picture
        {0x4BFFFFF0u, kExact},     // b again
    };
    // The reader: a piece begins, and a frame passes for as long as it takes.
    constexpr ShapeWord reader[] = {
        {0x3B600000u, kExact},          // li r27, 0
        {0x4800000Cu, kExact},          // b look
        {0x3B7B0001u, kExact},          // again: addi r27, r27, 1
        {0x48000001u, kCallOnly},       // bl a frame passes
        {0x806D0000u, kKeepRegisters},  // look: lwz r3, the player(r13)
        {0x3863005Cu, kExact},          // addi r3, r3, 92
        {0x48000001u, kCallOnly},       // bl DVDGetCommandBlockStatus
        {0x2C030000u, kExact},          // cmpwi r3, 0
        {0x4082FFE8u, kExact},          // bne again
    };
    std::uint32_t count = find_one_shape(text, thread, sizeof(thread) / sizeof(thread[0]));
    const std::uint32_t read = find_one_shape(text, reader, sizeof(reader) / sizeof(reader[0]));
    if (count == 0 || read == 0) return false;
    count += 12;
    // Before the picture it goes round until the picture's size, then the
    // picture, has been read.
    const std::uint32_t size = count - 0x84u, picture = count - 0x4Cu, look = size - 0x1Cu;
    const std::uint32_t size_word = word_from(text, look, size - look);
    const std::uint32_t picture_word = word_from(text, look, picture - look);
    const std::uint32_t yield_word = word_from(text, read, 12);
    std::uint32_t yield = 0;
    if (size_word != 0x4181FFE4u || picture_word != 0x4181FFD0u || !decode_bl(yield_word, read + 12, yield)) return false;
    constexpr std::uint32_t kBgt = 0x41810000u, kNothing = 0x60000000u;
    const std::uint32_t sleep = count + 12;
    const MoviePlayer::Word words[MoviePlayer::kPreviewWords] = {
        // Two retraces for each picture; without its data, one more look at each retrace.
        {count, branch(count, wait_retrace, true)},
        {count + 4, branch(count + 4, wait_retrace, true)},
        {count + 8, branch(count + 8, count + 12 - 0xFCu, false)},
        {sleep, branch(sleep, wait_retrace, true)},
        {sleep + 4, branch(sleep + 4, look, false)},
        {size, kBgt | (sleep - size)},
        {picture, kBgt | (sleep - picture)},
        // One frame for each piece, and then until it's there.
        {read, branch(read, yield, true)},
        {read + 4, kNothing},
        {read + 8, kNothing},
        {read + 12, kNothing},
    };
    std::copy(words, words + MoviePlayer::kPreviewWords, out);
    return true;
}

}  // namespace

MoviePlayer find_movie_player(const std::vector<CodeRange>& text) {
    constexpr ShapeWord check[] = {
        {0x3C600000u, kKeepRegisters},  // lis r3, the player
        {0x38630000u, kKeepRegisters},  // addi r3, r3, the player
        {0x3C600000u, kKeepRegisters},  // the same again
        {0x38630000u, kKeepRegisters},
        {0x80030190u, kExact},          // lwz r0, the sound buffer to fill(r3)
        {0x1C00000Cu, kExact},          // mulli r0, r0, 12
        {0x7C630214u, kExact},          // add r3, r3, r0
        {0x80030174u, kExact},          // lwz r0, its samples left(r3)
        {0x2C000000u, kExact},          // cmpwi r0, 0
        {0x40820000u, 0xFFFF8003u},     // bne not yet (forward)
        {0x3BE00000u, kExact},          // li r31, 0
    };
    static_assert(sizeof(check) / sizeof(check[0]) == MoviePlayer::kPaceWords + 1, "the words replaced, and the one after");
    // The start of a movie. It clears a word nothing reads.
    constexpr ShapeWord start[] = {
        {0x38C02000u, kExact},          // li r6, the stack of the thread that decodes
        {0x48000001u, kCallOnly},       // bl the start of that thread
        {0x906D0000u, kKeepRegisters},  // stw r3, the thread(r13)
        {0x38000000u, kExact},          // li r0, 0
        {0x900D0000u, kKeepRegisters},  // stw r0, the word(r13)
        {0x38000001u, kExact},          // li r0, 1
        {0xB00D0000u, kKeepRegisters},  // sth r0, playing(r13)
    };
    // The loop of the thread that decodes: a picture, then the next retrace.
    constexpr ShapeWord decode[] = {
        {0xA80D0000u, kKeepRegisters},  // again: lha r0, the state(r13)
        {0x2C000002u, kExact},          // cmpwi r0, 2
        {0x4182002Cu, kExact},          // beq the end
        {0x38600000u, kExact},          // li r3, 0
        {0x48000001u, kCallOnly},       // bl the next picture
        {0x2C030001u, kExact},          // cmpwi r3, 1: a picture that can't be decoded is only
        {0x40820014u, kExact},          // bne on     reported, to a log nobody sees
        {0x3C600000u, kKeepRegisters},  // lis r3, the message
        {0x38630000u, kKeepRegisters},  // addi r3, r3, the message
        {0x4CC63182u, kExact},          // crclr 6
        {0x48000001u, kCallOnly},       // bl OSReport
        {0x48000001u, kCallOnly},       // on: bl VIWaitForRetrace
        {0x4BFFFFD0u, kExact},          // b again
    };
    // The start of a movie waits for its reads, a frame at a time.
    constexpr ShapeWord wait[] = {
        {0x3800FFFFu, 0xFC1FFFFFu},     // li the result, -1 (the read didn't begin)
        {0x48000018u, kExact},          // b past the wait
        {0x48000001u, kCallOnly},       // again: bl a frame passes
        {0x800D0000u, kKeepRegisters},  // lwz r0, ended(r13)
        {0x2C000000u, kExact},          // cmpwi r0, 0
        {0x4182FFF4u, kExact},          // beq again
        {0x800D0000u, 0xFC1F0000u},     // lwz the result(r13)
    };
    MoviePlayer out;
    const std::uint32_t at = find_one_shape(text, check, sizeof(check) / sizeof(check[0]));
    const std::uint32_t clear = find_one_shape(text, start, sizeof(start) / sizeof(start[0]));
    const std::uint32_t loop = find_one_shape(text, decode, sizeof(decode) / sizeof(decode[0]));
    if (at == 0 || clear == 0 || loop == 0) return out;
    const std::uint32_t high = word_from(text, at, 0);
    const std::uint32_t low = word_from(text, at, 4);
    const std::uint32_t not_yet = word_from(text, at, 36);
    const std::uint32_t store = word_from(text, clear, 16);
    unsigned uses = 0, waits = 0;
    const std::uint32_t offset = store & 0xFFFFu;
    for (const CodeRange& r : text) {
        std::uint32_t word = 0;
        for (std::uint32_t i = 0; read_u32(r, i, word); i += 4) {
            uses += (word & 0x001FFFFFu) == (0x000D0000u | offset);
            if (!matches_shape(r, i, wait, sizeof(wait) / sizeof(wait[0]))) continue;
            if (waits < 2) out.yields[waits] = r.address + i + 8;
            ++waits;
        }
    }
    if (uses != 1 || waits != 2) return out;
    const std::uint32_t wait_word = word_from(text, loop, 44);
    std::uint32_t wait_retrace = 0;
    if (!decode_bl(wait_word, loop + 44, wait_retrace) || !find_preview_player(text, wait_retrace, out.preview)) return out;
    // All 121 movies of Mario Party 8 have 24.976 pictures a second: 5 in 12
    // retraces of a 60 Hz picture. The word counts down from picture to
    // picture, and the first comes at once.
    const std::uint32_t words[MoviePlayer::kPaceWords] = {
        0x808D0000u | offset,                      // lwz r4, the word(r13)
        0x3484FFFBu,                               // addic. r4, r4, -5
        0x40800008u,                               // bge store
        0x3884000Cu,                               // addi r4, r4, 12
        0x908D0000u | offset,                      // store: stw r4, the word(r13)
        0x40800000u | ((not_yet & 0x7FFCu) + 16),  // bge not yet
        0x60000000u, 0x60000000u, 0x60000000u, 0x60000000u,
    };
    std::copy(words, words + MoviePlayer::kPaceWords, out.pace_words);
    out.reading = (high << 16) + static_cast<std::uint32_t>(static_cast<std::int16_t>(low & 0xFFFFu)) + 0xB0u;
    out.loop = loop + 20;
    out.pace = at;
    return out;
}

std::uint32_t find_acc_gravity_unit(const std::vector<CodeRange>& text) {
    constexpr std::uint32_t kReturn = 0x4E800020u;        // blr
    constexpr std::uint32_t kChannelOffset = 0x5460103Au; // slwi r0, r3, 2
    constexpr std::uint32_t kLongest = 80 * 4;
    std::uint32_t found = 0;
    for (const CodeRange& r : text) {
        std::uint32_t word = 0;
        for (std::uint32_t start = 0; read_u32(r, start, word); start += 4) {
            if (word >> 16 != 0x9421u) continue;  // stwu r1, -N(r1)
            bool channel = false;
            unsigned calls = 0;
            // For each register, how often a half goes to 0, 2 and 4 behind it.
            unsigned stores[32][3] = {}, others[32] = {};
            std::uint32_t at = start + 4;
            for (; at < start + kLongest && read_u32(r, at, word) && word != kReturn; at += 4) {
                std::uint32_t target = 0;
                if (word == kChannelOffset) channel = true;
                if (decode_bl(word, r.address + at, target)) ++calls;
                if (word >> 26 != 44u) continue;  // sth
                const std::uint32_t base = (word >> 16) & 31u, offset = word & 0xFFFFu;
                if (offset <= 4u && offset % 2u == 0u) ++stores[base][offset / 2u];
                else ++others[base];
            }
            if (word != kReturn || !channel || calls != 2u) continue;
            bool matches = false;
            for (unsigned base = 0; base < 32u; ++base)
                matches = matches || (stores[base][0] == 2u && stores[base][1] == 2u && stores[base][2] == 2u &&
                                      others[base] == 0u);
            if (!matches) continue;
            if (found != 0) return 0;
            found = r.address + start;
        }
    }
    return found;
}

std::uint32_t find_ipc_send(const std::vector<CodeRange>& text, std::uint32_t ioctl_async) {
    constexpr std::uint32_t kLoadRequest = 0x80610008u;  // lwz r3, 8(r1)
    constexpr std::uint32_t kAround = 0x900, kOwnBytes = 0x180;
    constexpr unsigned kLibraryCalls = 6;  // open, close, read, write, seek and ioctl, at least
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr || ioctl_async < r.address || ioctl_async - r.address >= r.size) continue;
        // Where the call after the load at `at` goes, 0 for none.
        const auto sends_to = [&r](std::uint32_t at) {
            std::uint32_t word = 0, target = 0;
            if (!read_u32(r, at - r.address, word) || word != kLoadRequest) return target;
            for (std::uint32_t next = at + 4; next <= at + 12; next += 4)
                if (read_u32(r, next - r.address, word) && decode_bl(word, next, target)) return target;
            return std::uint32_t(0);
        };
        std::uint32_t send = 0;
        for (std::uint32_t at = ioctl_async; at < ioctl_async + kOwnBytes && send == 0; at += 4) send = sends_to(at);
        unsigned calls = 0;
        const std::uint32_t from = ioctl_async - std::min(ioctl_async - r.address, kAround);
        for (std::uint32_t at = from; send != 0 && at < ioctl_async + kAround; at += 4) calls += sends_to(at) == send;
        std::uint32_t first = 0;
        const bool inside = send >= r.address && read_u32(r, send - r.address, first);
        return inside && calls >= kLibraryCalls ? send : 0;
    }
    return 0;
}

namespace {

bool is_wiinet_stream_file(const std::string& name) {
    static const char* const kSuffixes[] = {".brstm", ".mo", ".thp", ".bik"};
    for (const char* suffix : kSuffixes) {
        const std::size_t length = std::strlen(suffix);
        if (name.size() > length && strcasecmp(name.c_str() + name.size() - length, suffix) == 0) return true;
    }
    return false;
}

std::uint64_t span_end(const WiinetStreamSpan& span) { return span.start_word * std::uint64_t{4} + span.bytes; }

// Joins `next` to `span` when the two touch and the result still fits.
bool join_spans(WiinetStreamSpan& span, const WiinetStreamSpan& next) {
    const std::uint64_t start = span.start_word * std::uint64_t{4};
    const std::uint64_t next_start = next.start_word * std::uint64_t{4};
    const std::uint64_t bytes = std::max(span_end(span), span_end(next)) - start;
    if (next_start > span_end(span) || bytes > UINT32_MAX) return false;
    span.bytes = static_cast<std::uint32_t>(bytes);
    return true;
}

}  // namespace

std::vector<WiinetStreamSpan> find_wiinet_streams(const Fst& fst, std::size_t limit, bool& full,
                                                 const std::vector<WiinetPackFile>& pack_files) {
    std::vector<WiinetStreamSpan> spans;
    full = !try_reserve(spans, limit);
    if (full) return spans;
    for (const FstEntry& file : fst.entries()) {
        if (file.is_directory) continue;
        if (!file.size || file.size > UINT32_MAX - 31u || (file.offset & 3u) || file.offset / 4 > UINT32_MAX) continue;
        WiinetStreamSpan span;
        span.start_word = static_cast<std::uint32_t>(file.offset / 4);
        const auto pack = std::lower_bound(pack_files.begin(), pack_files.end(), span.start_word,
                                           [](const WiinetPackFile& entry, std::uint32_t word) {
                                               return entry.start_word < word;
                                           });
        const bool patched = pack != pack_files.end() && pack->start_word == span.start_word;
        if (!(patched ? pack->stream : is_wiinet_stream_file(file.name))) continue;
        span.bytes = (file.size + 31u) & ~31u;
        auto after = std::upper_bound(spans.begin(), spans.end(), span,
                                      [](const WiinetStreamSpan& a, const WiinetStreamSpan& b) {
                                          return a.start_word < b.start_word;
                                      });
        if (after != spans.begin() && join_spans(*(after - 1), span)) {
            if (after != spans.end() && join_spans(*(after - 1), *after)) spans.erase(after);
        } else if (after != spans.end() && join_spans(span, *after)) {
            *after = span;
        } else if (spans.size() < limit) {
            spans.insert(after, span);
        } else {
            full = true;
        }
    }
    return spans;
}

}  // namespace riftwii

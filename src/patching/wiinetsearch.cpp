// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/wiinetsearch.hpp"
#include "riftwii/osrestart.hpp"
#include "riftwii/symsearch.hpp"

#include <cstddef>

namespace riftwii {
namespace {

bool read_u32(const CodeRange& r, std::size_t off, std::uint32_t& out) {
    if (off + 4 > r.size) return false;
    const std::uint8_t* p = r.bytes + off;
    out = (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
          (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
    return true;
}

bool decode_bl(std::uint32_t insn, std::uint32_t at, std::uint32_t& target) {
    if ((insn & 0xFC000003u) != 0x48000001u) return false;
    std::int32_t delta = static_cast<std::int32_t>(insn & 0x03FFFFFCu);
    if (delta & 0x02000000) delta -= 0x04000000;
    target = at + static_cast<std::uint32_t>(delta);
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

std::uint32_t find_retrace_count(const std::vector<CodeRange>& text, std::uint32_t sleep_thread,
                                 std::uint32_t r13_base) {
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
            return r13_base + static_cast<std::uint32_t>(static_cast<std::int32_t>(d1));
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

}  // namespace

WiinetGameSymbols find_wiinet_game_symbols(const std::vector<CodeRange>& text,
                                           const std::vector<CodeRange>& all,
                                           std::uint32_t dol_entry) {
    WiinetGameSymbols out;
    out.os_get_tick = find_os_get_tick(text);
    out.os_get_system_time = find_os_get_system_time(text);
    out.os_get_time = find_os_get_time(text, out.os_get_system_time);
    const std::uint32_t sleep_thread = find_os_sleep_thread(text);
    const std::uint32_t r13 = find_small_data_base(all, dol_entry);
    out.retrace_count_addr = find_retrace_count(text, sleep_thread, r13);
    out.rng_seed = find_lcg_rng_seed(text, all, r13);
    return out;
}

}  // namespace riftwii

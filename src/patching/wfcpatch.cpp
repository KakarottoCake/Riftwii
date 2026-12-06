// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: ToadKing (wiilauncher-nossl)
// SPDX-FileCopyrightText: Leseratte (Wiimmfi)
// SPDX-FileCopyrightText: USB Loader GX contributors <https://github.com/wiidev/usbloadergx>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/wfcpatch.hpp"
#include "riftwii/byteorder.hpp"

#include <cstring>

namespace riftwii {
namespace {

constexpr char kNintendo[] = "nintendowifi.net";
constexpr std::size_t kNintendoLen = sizeof(kNintendo) - 1;

void put32(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v >> 24);
    p[1] = static_cast<std::uint8_t>(v >> 16);
    p[2] = static_cast<std::uint8_t>(v >> 8);
    p[3] = static_cast<std::uint8_t>(v);
}
unsigned opcode(std::uint32_t inst) { return inst >> 26; }
unsigned immediate(std::uint32_t inst) { return inst & 0xFFFF; }
unsigned load_target(std::uint32_t inst) { return (inst >> 21) & 0x1F; }
unsigned compare_target(std::uint32_t inst) { return (inst >> 16) & 0x1F; }

// The string's length from `at`, never past the buffer.
std::size_t string_length(const std::uint8_t* bytes, std::size_t size, std::size_t at) {
    std::size_t n = 0;
    while (at + n < size && bytes[at + n] != 0) ++n;
    return n;
}

}  // namespace

const char* to_string(WfcServer s) {
    switch (s) {
        case WfcServer::Wiimmfi: return "wiimmfi";
        case WfcServer::WiiLink: return "wiilink";
        case WfcServer::AltWfc: return "altwfc";
        case WfcServer::Custom: return "custom";
        case WfcServer::RiftWii: return "riftwii";
        default: return "off";
    }
}

bool parse_wfc_server(const std::string& s, WfcServer& out) {
    for (WfcServer v : {WfcServer::Off, WfcServer::Wiimmfi, WfcServer::WiiLink, WfcServer::AltWfc, WfcServer::Custom,
                        WfcServer::RiftWii}) {
        if (s == to_string(v)) {
            out = v;
            return true;
        }
    }
    return false;
}

std::string wfc_domain(WfcServer s, const std::string& custom) {
    switch (s) {
        case WfcServer::Wiimmfi: return "wiimmfi.de";
        case WfcServer::AltWfc: return "zwei.moe";
        case WfcServer::Custom: return custom;
        case WfcServer::RiftWii: return "wfc.riftwii.com";
        default: return "";
    }
}

bool valid_wfc_domain(const std::string& domain) {
    if (domain.size() < 4 || domain.size() > kNintendoLen || domain.find('.') == std::string::npos) return false;
    for (char c : domain) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-';
        if (!ok) return false;
    }
    return domain.front() != '.' && domain.back() != '.';
}

unsigned patch_https_to_http(std::uint8_t* bytes, std::size_t size) {
    unsigned count = 0;
    for (std::size_t at = 0; at + 9 <= size; ++at) {
        if (std::memcmp(bytes + at, "https://", 8) != 0 || bytes[at + 8] == 0) continue;
        const std::size_t len = string_length(bytes, size, at);
        // The match above already makes len at least 9; saying so lets the
        // compiler see the move below can't underflow (GCC 13 at -O2 warns).
        if (len < 9) continue;
        // Drop the 's': the rest moves one byte left, the end gets a zero.
        std::memmove(bytes + at + 4, bytes + at + 5, len - 5);
        bytes[at + len - 1] = 0;
        at += len;
        ++count;
    }
    return count;
}

unsigned patch_wfc_domain(std::uint8_t* bytes, std::size_t size, const std::string& domain) {
    if (domain.empty() || domain.size() > kNintendoLen) return 0;
    unsigned count = 0;
    for (std::size_t at = 0; at + kNintendoLen <= size; ++at) {
        if (std::memcmp(bytes + at, kNintendo, kNintendoLen) != 0) continue;
        const std::size_t len = string_length(bytes, size, at);
        if (len < kNintendoLen) continue;  // as above: the match guarantees it, the compiler can't see it
        std::memcpy(bytes + at, domain.data(), domain.size());
        std::memmove(bytes + at + domain.size(), bytes + at + kNintendoLen, len - kNintendoLen);
        for (std::size_t i = len - (kNintendoLen - domain.size()); i < len; ++i) bytes[at + i] = 0;
        at += len;
        ++count;
    }
    return count;
}

int patch_wiimmfi_generic(std::uint8_t* bytes, std::size_t size) {
    // Leseratte's patch as do_new_wiimmfi_nonMKWii has it (version 3). The User-Agent
    // mark tells Wiimmfi which patcher and version patched the game.
    static const char kGt2[] = "<GT2> RECV-0x%02x <- [--------:-----] [pid=%u]";
    static const std::uint8_t kGt2Locator[8] = {0x38, 0x61, 0x00, 0x08, 0x38, 0xA0, 0x00, 0x14};
    static const std::uint8_t kP2pV1[22] = {32, 32, 21, 21, 21, 21, 20, 20, 31, 40, 21, 20, 20, 31, 31, 10, 20, 36, 21, 44, 36, 16};
    static const std::uint8_t kP2pV2[22] = {32, 32, 21, 21, 20, 21, 20, 21, 31, 40, 21, 20, 20, 31, 31, 10, 20, 36, 21, 44, 36, 16};
    static const std::uint8_t kMasterV1[22] = {21, 21, 21, 21, 40, 20, 20, 20, 20, 31, 31, 14, 31, 20, 21, 44, 21, 36, 36, 18, 11, 16};
    static const std::uint8_t kMasterV2[22] = {21, 21, 21, 21, 40, 20, 20, 20, 20, 31, 31, 14, 31, 20, 21, 36, 21, 44, 36, 18, 11, 16};

    int gt2 = 0;
    for (std::size_t at = 0; at + sizeof(kGt2) - 1 <= size; ++at) {
        if (std::memcmp(bytes + at, kGt2, sizeof(kGt2) - 1) == 0) ++gt2;
    }
    if (gt2 > 1) return 1;

    const auto word = [&](std::size_t at) { return be32(bytes + at); };
    int p2p = 0, master = 0;
    for (std::size_t at = 0; at + 20 <= size; ++at) {
        if (std::memcmp(bytes + at, "User-Agent\0\0RVL SDK/", 20) == 0) {
            std::memcpy(bytes + at + 12, gt2 ? "G-3-1\0" : "G-3-0\0", 6);
        }
        // The code checked below reaches 0x60 + 40 + 0x58 bytes past here.
        if (!gt2 || (at & 3) != 0 || at + 0x100 > size || std::memcmp(bytes + at, kGt2Locator, 8) != 0) continue;
        bool p2p_v1 = true, p2p_v2 = true;
        for (std::size_t i = 0; i < 22; ++i) {
            const unsigned op = opcode(word(at + 12 + i * 4));
            p2p_v1 = p2p_v1 && op == kP2pV1[i];
            p2p_v2 = p2p_v2 && op == kP2pV2[i];
        }
        std::size_t chain = 0;
        for (std::size_t dynamic = 0; dynamic < 40 && chain == 0; dynamic += 4) {
            bool found = true;
            for (std::size_t i = 0; i < 22 && found; ++i) {
                const unsigned op = opcode(word(at + 12 + dynamic + i * 4));
                found = op == kMasterV1[i] || op == kMasterV2[i];
            }
            if (found) chain = at + 12 + dynamic;
        }
        std::uint8_t* c = bytes + at;
        if (p2p_v1 || p2p_v2) {
            if (immediate(word(at + 0x0c)) == 0x0c && immediate(word(at + 0x10)) == 0x18 &&
                immediate(word(at + 0x30)) == 0x12 && immediate(word(at + 0x48)) == 0x5a &&
                immediate(word(at + 0x50)) == 0x0c && immediate(word(at + 0x58)) == 0x12 &&
                immediate(word(at + 0x5c)) == 0x18 && immediate(word(at + 0x60)) == 0x18) {
                unsigned loaded = load_target(word(at + 0x14));
                const unsigned compared = compare_target(word(at + 0x48));
                if (p2p_v1) {
                    put32(c + 0x14, 0x88010011 | (compared << 21));
                    put32(c + 0x18, 0x28000080 | (compared << 16));
                    put32(c + 0x24, 0x41810064);
                    put32(c + 0x28, 0x60000000);
                    put32(c + 0x2c, 0x60000000);
                    put32(c + 0x34, 0x3C005A00 | (compared << 21));
                    put32(c + 0x48, 0x7C000000 | (compared << 16) | (loaded << 11));
                    ++p2p;
                }
                if (p2p_v2) {
                    loaded = 12;
                    put32(c + 0x14, 0x88010011 | (compared << 21));
                    put32(c + 0x18, 0x28000080 | (compared << 16));
                    put32(c + 0x1c, 0x41810070);
                    put32(c + 0x24, word(at + 0x28));
                    put32(c + 0x28, 0x8001000c | (loaded << 21));
                    put32(c + 0x2c, 0x3C005A00 | (compared << 21));
                    put32(c + 0x34, 0x7c000000 | (compared << 16) | (loaded << 11));
                    put32(c + 0x48, 0x60000000);
                    ++p2p;
                }
            }
        } else if (chain != 0) {
            if (immediate(word(chain + 0x10)) == 0x12 && immediate(word(chain + 0x2c)) == 0x04 &&
                immediate(word(chain + 0x48)) == 0x18 && immediate(word(chain + 0x50)) == 0x00 &&
                immediate(word(chain + 0x54)) == 0x18) {
                int version = 0;
                if (immediate(word(chain + 0x3c)) == 0x12 && immediate(word(chain + 0x44)) == 0x0c) version = 1;
                else if (immediate(word(chain + 0x3c)) == 0x0c && immediate(word(chain + 0x44)) == 0x12) version = 2;
                std::uint8_t* m = bytes + chain;
                if (version == 2) put32(m + 0x3c, word(chain + 0x44));  // the other instruction order
                if (version != 0) {
                    const unsigned ry = compare_target(word(chain));
                    const unsigned rx = load_target(word(chain));
                    put32(m + 0x00, 0x38000004 | (rx << 21));
                    put32(m + 0x04, 0x7c00042c | (ry << 21) | (3 << 16) | (rx << 11));
                    put32(m + 0x14, 0x9000000c | (ry << 21) | (1 << 16));
                    put32(m + 0x18, 0x88000011 | (ry << 21) | (1 << 16));
                    put32(m + 0x28, 0x28000080 | (ry << 16));
                    put32(m + 0x38, 0x60000000);
                    put32(m + 0x44, 0x41810014);
                    ++master;
                }
            }
        }
    }
    if (gt2 && (master == 0 || p2p == 0)) return 2;
    return 0;
}

void find_ssl_device_names(const std::uint8_t* bytes, std::size_t size, std::uint32_t base, SslDeviceNames& found) {
    // With its terminator, so a longer name that starts the same is not it.
    static const char kDevice[] = "/dev/net/ssl";
    constexpr unsigned kSlots = sizeof(found.at) / sizeof(found.at[0]);
    for (std::size_t at = 0; at + sizeof(kDevice) <= size; ++at) {
        if (std::memcmp(bytes + at, kDevice, sizeof(kDevice)) != 0) continue;
        if (found.count < kSlots) {
            found.at[found.count++] = base + static_cast<std::uint32_t>(at);
        } else {
            ++found.overflow;
        }
    }
}

namespace {

constexpr std::uint32_t kVolatileGprs = 0x00001FF9;  // r0 and r3-r12: what a call may change

std::uint32_t gpr_bit(unsigned r) { return 1u << r; }

// The general registers an instruction writes, as a bit mask, for the
// forms compiled C code uses; enough to tell when a value a lis left in a
// register is gone. Floating-point and paired-single forms write none.
std::uint32_t gpr_writes(std::uint32_t inst) {
    const unsigned rd = load_target(inst);     // rD, or rS for the logical forms
    const unsigned ra = compare_target(inst);  // rA
    switch (opcode(inst)) {
        case 7: case 8: case 12: case 13: case 14: case 15:  // mulli subfic addic addic. addi addis
        case 32: case 34: case 40: case 42:                   // lwz lbz lhz lha
            return gpr_bit(rd);
        case 33: case 35: case 41: case 43:                   // the same with update
            return gpr_bit(rd) | gpr_bit(ra);
        case 46:                                              // lmw: rD to r31
            return ~0u << rd;
        case 20: case 21: case 23:                            // rlwimi rlwinm rlwnm
        case 24: case 25: case 26: case 27: case 28: case 29: // ori oris xori xoris andi. andis.
        case 37: case 39: case 45:                            // stwu stbu sthu
        case 49: case 51: case 53: case 55:                   // lfsu lfdu stfsu stfdu
        case 57: case 61:                                     // psq_lu psq_stu
            return gpr_bit(ra);
        case 16: case 18: case 19:                            // bc b bclr/bcctr: a call (LK) may change r0, r3-r12
            return (inst & 1) ? kVolatileGprs : 0;
        case 31: break;
        default: return 0;
    }
    switch ((inst >> 1) & 0x3FF) {
        // and andc nor eqv xor orc or nand slw srw sraw srawi cntlzw extsh extsb
        case 28: case 60: case 124: case 284: case 316: case 412: case 444: case 476:
        case 24: case 536: case 792: case 824: case 26: case 922: case 954:
            return gpr_bit(ra);
        // stores, compares, traps, cache and sync, mtcrf mtspr mtmsr mtsr, fp loads
        case 0: case 32: case 4: case 150: case 151: case 215: case 407: case 662: case 663:
        case 727: case 918: case 983: case 54: case 86: case 246: case 278: case 470: case 982:
        case 1014: case 598: case 854: case 144: case 467: case 146: case 210: case 242:
        case 306: case 566: case 535: case 599:
            return 0;
        // stores with update and fp loads with update
        case 183: case 247: case 439: case 695: case 759: case 567: case 631:
            return gpr_bit(ra);
        // loads with update
        case 55: case 119: case 311: case 375:
            return gpr_bit(rd) | gpr_bit(ra);
        default:  // add, subf, mullw, divw, neg, lwzx, mfspr, mfcr, ...
            return gpr_bit(rd);
    }
}

// stwu r1,-N(r1): the usual start of a function with a stack frame.
bool plain_frame(std::uint32_t inst) { return (inst & 0xFFFF8000u) == 0x94218000u; }
// rlwinm rX,r1,0,mb,31 (clrlwi rX,r1,n): the first word of the SDK's
// aligned-frame start, which goes on to stwux r1,r1,rX.
bool aligned_frame_start(std::uint32_t inst) {
    return opcode(inst) == 21 && load_target(inst) == 1 && ((inst >> 11) & 0x1F) == 0 && ((inst >> 1) & 0x1F) == 31;
}
bool stwux_r1(std::uint32_t inst, unsigned rb) {
    return opcode(inst) == 31 && ((inst >> 1) & 0x3FF) == 183 && load_target(inst) == 1 && compare_target(inst) == 1 &&
           ((inst >> 11) & 0x1F) == rb;
}

}  // namespace

void find_ssl_root_ca_calls(const std::uint8_t* bytes, std::size_t size, std::uint32_t base,
                            const SslDeviceNames& names, SslRootCaCalls& found) {
    constexpr std::uint32_t kBlr = 0x4E800020;
    constexpr unsigned kLoadImmediate = 14;  // addi; li is addi from r0
    constexpr unsigned kLoadShifted = 15;    // addis; lis is addis from r0
    constexpr unsigned kIoctlRootCa = 10;
    constexpr unsigned kIoctlBuiltinRootCa = 13;
    if (names.count == 0) return;
    const auto is_device_name = [&](std::uint32_t address) {
        for (unsigned i = 0; i < names.count; ++i) {
            if (names.at[i] == address) return true;
        }
        return false;
    };

    const std::size_t words = size / 4;
    std::size_t start = 0;
    while (start < words) {
        // Alignment padding after a blr is not the next function's start.
        while (start < words && be32(bytes + start * 4) == 0) ++start;
        std::size_t end = start;
        while (end < words && be32(bytes + end * 4) != kBlr) ++end;

        // What a lis left in each register, for the addi that follows it.
        std::uint32_t high[32] = {};
        bool has_high[32] = {};
        bool names_device = false, r5_is_1 = false, r6_is_2 = false;
        unsigned r4_ioctl = 0;
        unsigned frames = 0;      // stack frames set up anywhere in the words
        bool frame_first = false; // ... and one at the first word
        for (std::size_t i = start; i < end; ++i) {
            const std::uint32_t inst = be32(bytes + i * 4);
            const unsigned target = load_target(inst);
            const unsigned source = compare_target(inst);  // rA, in the same bits
            const std::uint32_t value = immediate(inst);

            bool frame = plain_frame(inst);
            if (!frame && aligned_frame_start(inst)) {
                // The stwux that completes it comes within the next three words.
                const unsigned scratch = compare_target(inst);
                for (std::size_t j = i + 1; j < end && j <= i + 3; ++j) {
                    if (stwux_r1(be32(bytes + j * 4), scratch)) frame = true;
                }
            }
            if (frame) {
                ++frames;
                if (i == start) frame_first = true;
            }

            if (opcode(inst) == kLoadImmediate && source == 0) {
                // A later li r4 with another value means the ioctl seen
                // before it isn't the one made.
                if (target == 4) r4_ioctl = (value == kIoctlRootCa || value == kIoctlBuiltinRootCa) ? value : 0;
                if (target == 5 && value == 1) r5_is_1 = true;
                if (target == 6 && value == 2) r6_is_2 = true;
            } else if (opcode(inst) == kLoadImmediate && target == 3 && has_high[source]) {
                // addi sign-extends its immediate, which the lis half allowed for.
                const std::uint32_t address = high[source] + static_cast<std::uint32_t>(static_cast<std::int16_t>(value));
                if (is_device_name(address)) names_device = true;
            }
            // Anything written to a register ends what a lis left there,
            // and then a new lis starts it again.
            const std::uint32_t written = gpr_writes(inst);
            for (unsigned r = 0; r < 32; ++r) {
                if (written & gpr_bit(r)) has_high[r] = false;
            }
            if (opcode(inst) == kLoadShifted && source == 0) {
                high[target] = value << 16;
                has_high[target] = true;
            }
        }
        if (names_device && r5_is_1 && r6_is_2 && r4_ioctl != 0) {
            // Its first four words are written over, so it must be at least
            // that long and start where its frame is set up, with no other
            // function's start inside (an early blr or a tail call's b
            // before it would put the start somewhere else).
            if (!frame_first || frames != 1 || end < start + 5) {
                ++found.unclear_matches;
            } else {
                const std::uint32_t entry = base + static_cast<std::uint32_t>(start * 4);
                if (r4_ioctl == kIoctlRootCa) {
                    found.set_root_ca = entry;
                    ++found.root_ca_matches;
                } else {
                    found.set_builtin_root_ca = entry;
                    ++found.builtin_matches;
                }
            }
        }
        start = end + 1;
    }
}

void ssl_builtin_root_ca_redirect(std::uint32_t at, std::uint32_t set_root_ca, std::uint32_t ca,
                                  std::uint32_t ca_length, std::uint32_t out[4]) {
    // lis's half is rounded up when addi's will be negative.
    const std::uint32_t ca_high = ((ca + 0x8000) >> 16) & 0xFFFF;
    const std::uint32_t ca_low = ca & 0xFFFF;
    out[0] = 0x3C800000 | ca_high;                       // lis  r4, ca@ha
    out[1] = 0x38840000 | ca_low;                        // addi r4, r4, ca@l
    out[2] = 0x38A00000 | (ca_length & 0x7FFF);          // li   r5, ca_length
    out[3] = 0x48000000 | ((set_root_ca - (at + 12)) & 0x03FFFFFC);  // b SSLSetRootCA
}


const char* plan_ssl_root_ca(const SslRootCaCalls& calls, const SslDeviceNames& names, std::uint32_t arena_lo,
                             std::uint32_t arena_hi, std::uint32_t ca_length, SslRootCaPlan& out) {
    constexpr std::uint32_t kMem2Start = 0x90000000;
    constexpr std::uint32_t kMem2End = 0x94000000;  // 64 MB, cached
    if (names.count != 1 || names.overflow != 0) return "the game does not have exactly one \"/dev/net/ssl\"";
    if (calls.unclear_matches != 0)
        return "code that makes the SSL root CA calls was found where a function's start could not be told for sure";
    if (calls.root_ca_matches != 1 || calls.builtin_matches != 1)
        return "the game's SSLSetRootCA and SSLSetBuiltinRootCA were not each found exactly once";
    if (ca_length == 0 || ca_length >= 0x8000) return "RiftWii's root CA is not a size the patch can load";
    if (arena_hi <= kMem2Start || arena_hi > kMem2End || arena_lo < kMem2Start || arena_lo >= arena_hi)
        return "the MEM2 arena (0x80003124 to 0x80003128) is not in MEM2";
    // Below the arena end, rounded down to 32 bytes for the cache flush;
    // the arena must still start at or below it.
    if (arena_hi - arena_lo < ca_length + 31) return "the MEM2 arena has no room for RiftWii's root CA";
    const std::uint32_t ca = (arena_hi - ca_length) & ~31u;
    if (ca < arena_lo) return "the MEM2 arena has no room for RiftWii's root CA";
    // A plain b reaches 32 MB either way from where it is (the fourth word).
    const std::uint32_t branch_at = calls.set_builtin_root_ca + 12;
    const std::int64_t distance =
        static_cast<std::int64_t>(calls.set_root_ca) - static_cast<std::int64_t>(branch_at);
    if (distance < -0x2000000 || distance > 0x1FFFFFC) return "SSLSetRootCA is too far from SSLSetBuiltinRootCA for a branch";
    out.ca = ca;
    out.builtin_at = calls.set_builtin_root_ca;
    ssl_builtin_root_ca_redirect(calls.set_builtin_root_ca, calls.set_root_ca, ca, ca_length, out.redirect);
    return nullptr;
}

MkwRiftWiiPath mkw_riftwii_path(unsigned names_changed, bool root_ca_planned) {
    if (names_changed == 0) return MkwRiftWiiPath::NoNames;
    return root_ca_planned ? MkwRiftWiiPath::RootCa : MkwRiftWiiPath::PlainHttp;
}

}  // namespace riftwii

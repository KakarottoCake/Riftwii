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
        case WfcServer::NoSsl: return "nossl";
        default: return "off";
    }
}

bool parse_wfc_server(const std::string& s, WfcServer& out) {
    for (WfcServer v : {WfcServer::Off, WfcServer::Wiimmfi, WfcServer::WiiLink, WfcServer::AltWfc, WfcServer::Custom,
                        WfcServer::RiftWii, WfcServer::NoSsl}) {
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
        // What an li left in each register, until something else writes it;
        // the ioctl's arguments are read at the call itself.
        std::uint32_t loaded[32] = {};
        bool has_loaded[32] = {};
        bool names_device = false, conflicting = false;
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

            // A call with r4 = 10 or 13, r5 = 1 and r6 = 2 as an li left them
            // (a write to one of them before the call voids it; a write after
            // the call doesn't matter). Two such calls with different ioctls
            // can't be told apart.
            const bool call = opcode(inst) == 18 && (inst & 3) == 1;  // bl
            if (call && has_loaded[4] && has_loaded[5] && has_loaded[6] && loaded[5] == 1 && loaded[6] == 2 &&
                (loaded[4] == kIoctlRootCa || loaded[4] == kIoctlBuiltinRootCa)) {
                if (r4_ioctl != 0 && r4_ioctl != loaded[4]) conflicting = true;
                r4_ioctl = loaded[4];
            }
            if (opcode(inst) == kLoadImmediate && target == 3 && source != 0 && has_high[source]) {
                // addi sign-extends its immediate, which the lis half allowed for.
                const std::uint32_t address = high[source] + static_cast<std::uint32_t>(static_cast<std::int16_t>(value));
                if (is_device_name(address)) names_device = true;
            }
            // Anything written to a register ends what a lis left there,
            // and then a new lis starts it again.
            const std::uint32_t written = gpr_writes(inst);
            for (unsigned r = 0; r < 32; ++r) {
                if (written & gpr_bit(r)) has_high[r] = has_loaded[r] = false;
            }
            if (opcode(inst) == kLoadImmediate && source == 0) {
                loaded[target] = value;  // only small positive values are compared
                has_loaded[target] = true;
            }
            if (opcode(inst) == kLoadShifted && source == 0) {
                high[target] = value << 16;
                has_high[target] = true;
            }
        }
        if (names_device && r4_ioctl != 0) {
            // Its first four words are written over, so it must be at least
            // that long and start where its frame is set up, with no other
            // function's start inside (an early blr or a tail call's b
            // before it would put the start somewhere else).
            if (!frame_first || frames != 1 || end < start + 5 || conflicting) {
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

namespace {

constexpr unsigned kLoadWord = 32;   // lwz
constexpr unsigned kStoreWord = 36;  // stw
constexpr unsigned kSmallDataBase = 13;  // r13, the SDK's small-data pointer

std::int32_t signed_immediate(std::uint32_t inst) { return static_cast<std::int16_t>(inst & 0xFFFF); }

bool is_lwz(std::uint32_t inst, unsigned rd, unsigned ra) {
    return opcode(inst) == kLoadWord && load_target(inst) == rd && compare_target(inst) == ra;
}
bool is_stw(std::uint32_t inst, unsigned rs, unsigned ra) {
    return opcode(inst) == kStoreWord && load_target(inst) == rs && compare_target(inst) == ra;
}
// lwz rD, d(r13): what the SDK loads its globals with.
bool is_small_data_load(std::uint32_t inst) {
    return opcode(inst) == kLoadWord && compare_target(inst) == kSmallDataBase;
}
// bne on cr0 (with or without the static prediction bit), relative, no link.
bool is_bne(std::uint32_t inst) {
    const unsigned bo = (inst >> 21) & 0x1F;
    const unsigned bi = (inst >> 16) & 0x1F;
    return opcode(inst) == 16 && (bo & 0x1E) == 4 && bi == 2 && (inst & 3) == 0;
}
bool is_plain_b(std::uint32_t inst) { return opcode(inst) == 18 && (inst & 3) == 0; }
bool is_bl(std::uint32_t inst) { return opcode(inst) == 18 && (inst & 3) == 1; }

std::uint32_t branch_target(std::uint32_t inst, std::uint32_t at) {
    if (opcode(inst) == 16) return at + static_cast<std::uint32_t>(static_cast<std::int16_t>(inst & 0xFFFC));
    std::uint32_t offset = inst & 0x03FFFFFC;
    if (offset & 0x02000000) offset |= 0xFC000000;  // sign-extend the 26-bit offset
    return at + offset;
}

// cmpw cr0, rA, rB
bool is_cmpw(std::uint32_t inst, unsigned ra, unsigned rb) {
    return (inst & 0xFFE007FF) == 0x7C000000 && compare_target(inst) == ra && ((inst >> 11) & 0x1F) == rb;
}

// The general registers an instruction reads, as a bit mask, for the forms
// compiled C code uses. A form it does not know reads every volatile
// register, so a check built on it refuses rather than guesses. rA of 0 in
// addi/addis and the loads and stores is the number 0, not r0.
std::uint32_t gpr_reads(std::uint32_t inst) {
    const unsigned rs = load_target(inst);     // rS (rD for loads)
    const unsigned ra = compare_target(inst);  // rA
    const unsigned rb = (inst >> 11) & 0x1F;
    const std::uint32_t base_a = ra == 0 ? 0 : gpr_bit(ra);
    switch (opcode(inst)) {
        case 14: case 15:                                      // addi addis (li lis from 0)
        case 32: case 34: case 40: case 42: case 46:           // lwz lbz lhz lha lmw
        case 48: case 50: case 56:                             // lfs lfd psq_l
        case 52: case 54: case 60:                             // stfs stfd psq_st
            return base_a;
        case 33: case 35: case 41: case 43:                    // loads with update
        case 49: case 51: case 53: case 55: case 57: case 61:  // fp loads and stores with update
        case 7: case 8: case 12: case 13: case 10: case 11:    // mulli subfic addic addic. cmpli cmpi
            return gpr_bit(ra);
        case 36: case 38: case 44:                             // stw stb sth
            return gpr_bit(rs) | base_a;
        case 37: case 39: case 45:                             // stwu stbu sthu
            return gpr_bit(rs) | gpr_bit(ra);
        case 47:                                               // stmw: rS to r31
            return (~0u << rs) | base_a;
        case 21: case 24: case 25: case 26: case 27: case 28: case 29:  // rlwinm ori oris xori xoris andi. andis.
            return gpr_bit(rs);
        case 20:                                               // rlwimi keeps part of rA
            return gpr_bit(rs) | gpr_bit(ra);
        case 23:                                               // rlwnm
            return gpr_bit(rs) | gpr_bit(rb);
        case 16: case 18: case 19:                             // branches, cr logic: no general register
        case 59: case 63: case 4:                              // floating point and paired singles
            return 0;
        case 31: break;
        default: return kVolatileGprs;
    }
    switch ((inst >> 1) & 0x3FF) {
        // and andc nor eqv xor orc or nand slw srw sraw: rS and rB
        case 28: case 60: case 124: case 284: case 316: case 412: case 444: case 476:
        case 24: case 536: case 792:
            return gpr_bit(rs) | gpr_bit(rb);
        case 824: case 26: case 922: case 954:                 // srawi cntlzw extsh extsb
        case 467: case 144:                                    // mtspr mtcrf
            return gpr_bit(rs);
        case 339: case 19: case 83: case 371: case 598: case 854:  // mfspr mfcr mfmsr mftb sync eieio
            return 0;
        case 151: case 215: case 407: case 150: case 662: case 918:  // stwx stbx sthx stwcx. stwbrx sthbrx
            return gpr_bit(rs) | base_a | gpr_bit(rb);
        case 183: case 247: case 439:                          // stwux stbux sthux
            return gpr_bit(rs) | gpr_bit(ra) | gpr_bit(rb);
        default:  // add subf mullw divw neg cmpw, the indexed loads, ...: rA and rB
            return gpr_bit(ra) | gpr_bit(rb);
    }
}

// Checks the blocks around one profile-id check, whose bne at `mismatch_at`
// goes to the error block at `error_at` and whose state check's bne goes to
// `state3_check_at`. Fills the error block's length and the state-3 block's
// start; false when they are not as the DWC library has them.
bool check_reregister_blocks(const std::uint8_t* bytes, std::size_t words, std::uint32_t base,
                             std::uint32_t mismatch_at, std::uint32_t error_at, std::uint32_t state3_check_at,
                             unsigned info_reg, std::int32_t profile_field, DwcReregisterSites& found) {
    const auto word_at = [&](std::uint32_t address, std::uint32_t& out) {
        if (address < base || (address - base) / 4 >= words || (address & 3) != 0) return false;
        out = be32(bytes + (address - base));
        return true;
    };
    // The error block comes after the check and ends with a plain b to the
    // function's end, right before the state-3 check.
    if (error_at <= mismatch_at || state3_check_at <= error_at + 4) return false;
    std::uint32_t inst = 0;
    // The code before the error block must not run on into it.
    if (!word_at(error_at - 4, inst) || !(is_plain_b(inst) || inst == 0x4E800020)) return false;
    if (!word_at(state3_check_at, inst) || inst != 0x2C000003) return false;  // cmpwi r0,3
    if (!word_at(state3_check_at + 4, inst) || !is_bne(inst)) return false;
    const std::uint32_t closing_at = state3_check_at - 4;
    if (!word_at(closing_at, inst) || !is_plain_b(inst) || branch_target(inst, closing_at) <= state3_check_at) {
        return false;
    }
    // It reports -60000 (lis rX,-1 then addi rX,rX,0x15A0), and it calls
    // something, so the function has saved its link register already.
    bool reports_60000 = false, calls = false;
    for (std::uint32_t at = error_at; at < closing_at; at += 4) {
        word_at(at, inst);
        if (is_bl(inst)) calls = true;
        if (opcode(inst) == 15 && compare_target(inst) == 0 && immediate(inst) == 0xFFFF) {
            const unsigned reg = load_target(inst);
            for (std::uint32_t next = at + 4; next < closing_at && next <= at + 12; next += 4) {
                std::uint32_t low = 0;
                word_at(next, low);
                if (opcode(low) == 14 && load_target(low) == reg && compare_target(low) == reg &&
                    immediate(low) == 0x15A0) {
                    reports_60000 = true;
                }
            }
        }
    }
    if (!reports_60000 || !calls) return false;
    // The state-3 block puts lc 2's profile id in r4 and makes a call. The
    // new words reach it after a call of their own and with r0 and r3-r7
    // changed, so up to its call it may read only registers a call keeps
    // (r14-r31, and r1, r2, r13) or ones it set itself; and it may not
    // branch before that call, so this reading covers every path.
    if (info_reg < 14) return false;
    const std::uint32_t state3_at = state3_check_at + 8;
    bool profile_in_r4 = false, state3_calls = false;
    std::uint32_t defined = 0;
    for (std::uint32_t at = state3_at; at < state3_at + 12 * 4; at += 4) {
        if (!word_at(at, inst)) return false;
        if (is_bl(inst)) {
            state3_calls = profile_in_r4;
            break;
        }
        const unsigned xo = (inst >> 1) & 0x3FF;
        if (opcode(inst) == 16 || opcode(inst) == 18 || (opcode(inst) == 19 && (xo == 16 || xo == 528))) {
            return false;  // a branch (bc, b, blr, bctr); cr logic such as crclr is fine
        }
        if ((gpr_reads(inst) & ~defined & kVolatileGprs) != 0) return false;
        defined |= gpr_writes(inst);
        // r4 must still hold the profile id at the call: any other write ends it.
        if (gpr_writes(inst) & gpr_bit(4)) profile_in_r4 = false;
        if (opcode(inst) == kLoadWord && load_target(inst) == 4 && compare_target(inst) == info_reg &&
            signed_immediate(inst) == profile_field) {
            profile_in_r4 = true;
        }
    }
    if (!state3_calls) return false;
    found.mismatch_at = mismatch_at;
    found.closing_at = closing_at;
    found.error_at = error_at;
    found.error_words = (state3_check_at - error_at) / 4;
    found.state3_at = state3_at;
    return true;
}

// Whether the function at `at` takes no arguments: read to its blr, with no
// other branch, it must not read r3-r10 before setting them. False too when
// it can't be read to the end within `words`.
bool takes_no_arguments(const std::uint8_t* bytes, std::size_t words, std::uint32_t base, std::uint32_t at) {
    constexpr std::uint32_t kArgumentGprs = 0x000007F8;  // r3-r10
    constexpr unsigned kMostWords = 32;
    std::uint32_t defined = 0;
    for (unsigned n = 0; n < kMostWords; ++n, at += 4) {
        if (at < base || (at & 3) != 0 || (at - base) / 4 >= words) return false;
        const std::uint32_t inst = be32(bytes + (at - base));
        if (inst == 0x4E800020) return true;  // blr
        const unsigned xo = (inst >> 1) & 0x3FF;
        if (opcode(inst) == 16 || opcode(inst) == 18 || (opcode(inst) == 19 && (xo == 16 || xo == 528))) return false;
        if ((gpr_reads(inst) & ~defined & kArgumentGprs) != 0) return false;
        defined |= gpr_writes(inst);
    }
    return false;
}

std::uint32_t any_branch_target(std::uint32_t inst, std::uint32_t at) {
    if ((inst & 2) == 0) return branch_target(inst, at);
    return branch_target(inst, 0);  // absolute: the offset is the address
}

}  // namespace

void find_dwc_reregister_sites(const std::uint8_t* bytes, std::size_t size, std::uint32_t base,
                               DwcReregisterSites& found) {
    const std::size_t words = size / 4;
    const auto word = [&](std::size_t i) { return be32(bytes + i * 4); };
    // Each signature is read only as far as it goes: the copy is 8 words,
    // the NAS userid call 1 before and 5 from here, the check 9.
    for (std::size_t i = 0; i < words; ++i) {
        const std::uint32_t w0 = word(i);
        if (!is_small_data_load(w0)) continue;
        const unsigned control_reg = load_target(w0);
        const std::int32_t control = signed_immediate(w0);

        // The registration's copy of the pseudo login id into the temporary one.
        if (i + 8 <= words) {
            const std::uint32_t c1 = word(i + 1);
            const unsigned user_reg = load_target(c1);
            if (opcode(c1) == kLoadWord && compare_target(c1) == control_reg && user_reg != control_reg) {
                const std::uint32_t c2 = word(i + 2), c3 = word(i + 3), c4 = word(i + 4);
                const std::uint32_t c5 = word(i + 5), c6 = word(i + 6), c7 = word(i + 7);
                const unsigned first = load_target(c2), second = load_target(c3), third = load_target(c6);
                const std::int32_t pseudo = signed_immediate(c2);
                const std::int32_t temp = signed_immediate(c4);
                const auto spare = [&](unsigned r) { return r != control_reg && r != user_reg; };
                if (is_lwz(c2, first, user_reg) && is_lwz(c3, second, user_reg) && is_lwz(c6, third, user_reg) &&
                    spare(first) && spare(second) && first != second && spare(third) &&
                    signed_immediate(c3) == pseudo + 4 && signed_immediate(c6) == pseudo + 8 &&
                    is_stw(c4, first, control_reg) && is_stw(c5, second, control_reg) &&
                    is_stw(c7, third, control_reg) && signed_immediate(c5) == temp + 4 &&
                    signed_immediate(c7) == temp + 8 && pseudo >= 0 && temp >= 0) {
                    ++found.copy_matches;
                    found.copy_control = control;
                    found.copy_user_data_field = static_cast<std::uint32_t>(signed_immediate(c1));
                    found.copy_temp_field = static_cast<std::uint32_t>(temp);
                    found.pseudo_field = static_cast<std::uint32_t>(pseudo);
                }
            }
        }

        // The registration's NAS userid: bl getter just before this load,
        // then mr r5,r3; mr r6,r4; addi r3,rX,temp; bl.
        if (i >= 1 && i + 5 <= words) {
            const std::uint32_t g0 = word(i - 1);
            const std::uint32_t g4 = word(i + 3);
            if (is_bl(g0) && word(i + 1) == 0x7C651B78 && word(i + 2) == 0x7C862378 && opcode(g4) == 14 &&
                load_target(g4) == 3 && compare_target(g4) == control_reg && signed_immediate(g4) >= 0 &&
                is_bl(word(i + 4))) {
                const std::uint32_t at = base + static_cast<std::uint32_t>((i - 1) * 4);
                ++found.getter_matches;
                found.userid_getter = branch_target(g0, at);
                found.getter_control = control;
                found.getter_temp_field = static_cast<std::uint32_t>(signed_immediate(g4));
                // The new words call it with r3-r10 as they happen to be.
                if (!takes_no_arguments(bytes, words, base, found.userid_getter)) ++found.getter_unclear;
            }
        }

        // The check: lwz r0,state(rC); cmpwi r0,2; bne; lwz rA,user(rC);
        // lwz rB,profile(rI); lwz rA,id(rA); cmpw rA,rB; bne.
        if (i + 9 > words) continue;
        const std::uint32_t w1 = word(i + 1), w3 = word(i + 3), w4 = word(i + 4), w5 = word(i + 5);
        const std::uint32_t w6 = word(i + 6), w7 = word(i + 7), w8 = word(i + 8);
        if (!is_lwz(w1, 0, control_reg) || word(i + 2) != 0x2C000002 || !is_bne(w3)) continue;
        const unsigned user_reg = load_target(w4);
        const unsigned info_reg = compare_target(w5);
        const unsigned lc_reg = load_target(w5);
        // The loads on the way to the bne must not overwrite the info pointer:
        // the state-3 block, reached from the error block now, reads it.
        if (!is_lwz(w4, user_reg, control_reg) || opcode(w5) != kLoadWord || lc_reg == user_reg ||
            info_reg == control_reg || info_reg == user_reg || info_reg == lc_reg ||
            !is_lwz(w6, user_reg, user_reg) ||
            !(is_cmpw(w7, user_reg, lc_reg) || is_cmpw(w7, lc_reg, user_reg)) || !is_bne(w8)) {
            continue;
        }
        const std::uint32_t state_bne_at = base + static_cast<std::uint32_t>((i + 3) * 4);
        const std::uint32_t mismatch_at = base + static_cast<std::uint32_t>((i + 8) * 4);
        DwcReregisterSites blocks;
        if (check_reregister_blocks(bytes, words, base, mismatch_at, branch_target(w8, mismatch_at),
                                    branch_target(w3, state_bne_at), info_reg, signed_immediate(w5), blocks)) {
            ++found.check_matches;
            found.error_at = blocks.error_at;
            found.error_words = blocks.error_words;
            found.mismatch_at = blocks.mismatch_at;
            found.closing_at = blocks.closing_at;
            found.state3_at = blocks.state3_at;
            found.control = control;
            found.state_field = static_cast<std::uint32_t>(signed_immediate(w1));
            found.user_data_field = static_cast<std::uint32_t>(signed_immediate(w4));
        } else {
            ++found.unclear_checks;
        }
    }
}

void count_dwc_block_entries(const std::uint8_t* bytes, std::size_t size, std::uint32_t base,
                             DwcReregisterSites& found) {
    if (found.check_matches != 1 || found.error_at == 0) return;
    // The new words go over the block's start, and a jump into its middle
    // would run them half way.
    for (std::size_t i = 0; i < size / 4; ++i) {
        const std::uint32_t at = base + static_cast<std::uint32_t>(i * 4);
        if (at >= found.error_at && at <= found.closing_at) continue;  // its own branches
        const std::uint32_t w = be32(bytes + i * 4);
        if ((opcode(w) != 16 && opcode(w) != 18) || at == found.mismatch_at) continue;
        const std::uint32_t target = any_branch_target(w, at);
        if (target >= found.error_at && target <= found.closing_at) ++found.block_entries;
    }
}

const char* plan_dwc_reregister(const DwcReregisterSites& sites, DwcReregisterPlan& out) {
    if (sites.unclear_checks != 0)
        return "a profile id check was found whose error or registration code is not the DWC library's";
    if (sites.check_matches != 1) return "the DWC login's profile id check was not found exactly once";
    if (sites.block_entries != 0) return "the DWC login's error block can be reached other than by its check";
    if (sites.getter_matches != 1) return "the DWC registration's NAS userid call was not found exactly once";
    if (sites.getter_unclear != 0) return "the DWC registration's NAS userid function may take arguments";
    if (sites.copy_matches != 1) return "the DWC registration's copy of the pseudo login id was not found exactly once";
    if (sites.getter_control != sites.control || sites.copy_control != sites.control)
        return "the DWC login code's three places do not use the same login control";
    if (sites.copy_temp_field != sites.getter_temp_field || sites.copy_user_data_field != sites.user_data_field)
        return "the DWC login code's three places do not agree on the login control's fields";
    if (sites.error_words < kDwcReregisterWords) return "the DWC login's error block is too short for the patch";
    const std::uint32_t temp = sites.copy_temp_field;
    const std::uint32_t pseudo = sites.pseudo_field;
    if (temp + 8 > 0x7FFF || pseudo + 8 > 0x7FFF || sites.state_field > 0x7FFF || sites.user_data_field > 0x7FFF)
        return "a DWC login control field is out of reach of a load";
    // Word fields, and the state stored last must not land on the temporary
    // login id written just before it.
    if (((temp | pseudo | sites.state_field | sites.user_data_field) & 3) != 0)
        return "a DWC login control field is not word aligned";
    if (sites.state_field < temp + 12 && temp < sites.state_field + 4)
        return "the DWC login's state field overlaps the temporary login id";
    const std::uint32_t at = sites.error_at;
    const std::uint32_t branch_at = at + (kDwcReregisterWords - 1) * 4;
    const auto in_reach = [](std::uint32_t from, std::uint32_t to) {
        const std::int64_t distance = static_cast<std::int64_t>(to) - static_cast<std::int64_t>(from);
        return distance >= -0x2000000 && distance <= 0x1FFFFFC;
    };
    if (!in_reach(at, sites.userid_getter) || !in_reach(branch_at, sites.state3_at))
        return "the DWC login's calls are out of a branch's reach";

    // A login id's first word holds its type in bits 11-12 above the low 11
    // bits of the userid's high word. The registration goes on only when
    // the temporary id's type is 1 (in PAL its call at 0x800D06F0 to the
    // type check at 0x800EBF54), so type 1 is written, whatever the pseudo
    // id holds.
    constexpr std::uint32_t kLoginIdTemporary = 1u << 11;
    const std::uint32_t control = static_cast<std::uint32_t>(sites.control) & 0xFFFF;
    out.at = at;
    out.words[0] = 0x48000001 | ((sites.userid_getter - at) & 0x03FFFFFC);  // bl   userid_getter
    out.words[1] = 0x80AD0000 | control;                                     // lwz  r5, control(r13)
    out.words[2] = 0x80C50000 | sites.user_data_field;                       // lwz  r6, user_data(r5)
    out.words[3] = 0x5467057E;                                               // rlwinm r7, r3, 0, 21, 31
    out.words[4] = 0x60E70000 | kLoginIdTemporary;                           // ori  r7, r7, type 1
    out.words[5] = 0x90E50000 | temp;                                        // stw  r7, temp(r5)
    out.words[6] = 0x90850000 | (temp + 4);                                  // stw  r4, temp+4(r5)
    out.words[7] = 0x80060000 | (pseudo + 8);                                // lwz  r0, pseudo+8(r6)
    out.words[8] = 0x90050000 | (temp + 8);                                  // stw  r0, temp+8(r5)
    out.words[9] = 0x38000003;                                               // li   r0, 3
    out.words[10] = 0x90050000 | sites.state_field;                          // stw  r0, state(r5)
    out.words[11] = 0x48000000 | ((sites.state3_at - branch_at) & 0x03FFFFFC);  // b state3
    return nullptr;
}

}  // namespace riftwii

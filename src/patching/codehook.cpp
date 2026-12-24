// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: USB Loader GX contributors <https://github.com/wiidev/usbloadergx>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/codehook.hpp"

#include <algorithm>
#include <array>

namespace riftwii {
namespace {

std::uint32_t word(const std::uint8_t* p) {
    return (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) | (std::uint32_t(p[2]) << 8) | p[3];
}

void put(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v >> 24);
    p[1] = static_cast<std::uint8_t>(v >> 16);
    p[2] = static_cast<std::uint8_t>(v >> 8);
    p[3] = static_cast<std::uint8_t>(v);
}

// In the retrace handler: mr r3,r7; addi r4,r7,0x34; addi r5,r7,0x38;
// addi r6,r7,0x4C (its callback arguments).
constexpr std::uint32_t kRetrace[4] = {0x7CE33B78, 0x38870034, 0x38A70038, 0x38C7004C};
// In AXNextFrame: li r0,14; mr r3,r31; sth r0,0(r5); li r4,0x80.
constexpr std::uint32_t kAudioFrame[4] = {0x3800000E, 0x7FE3FB78, 0xB0050000, 0x38800080};
// In a GameCube __VIRetraceHandler: lis r3,0xCC00; lhzu r4,0x2034(r3);
// rlwinm. r0,r4,0,16,16; beq +0x10 (its second display interrupt's check).
constexpr std::uint32_t kGcRetrace[4] = {0x3C60CC00, 0xA4832034, 0x54800421, 0x41820010};
constexpr std::uint32_t kBlr = 0x4E800020;
constexpr std::size_t kMaxDistance = 0x1000;  // bytes from the pattern to the function's end

// The handler's `lis r15, 0x8000` / `ori r15, r15, 0x22A8` (the list at
// kCodeListAddress), 0x104 bytes in.
constexpr std::size_t kListLoadOffset = 0x104;
constexpr std::uint32_t kLisR15 = 0x3DE00000, kOriR15 = 0x61EF0000;
// Its `ori r7, r31, 0x1808` right after them, r31 holding 0x80000000: the
// Gecko registers, kept 8 bytes into the handler.
constexpr std::size_t kDataLoadOffset = 0x10C;
constexpr std::uint32_t kOriR7R31 = 0x63E70000;
constexpr std::uint32_t kHandlerDataOffset = 8;
// The first Gecko register starts as the address of the handler's own
// `frozenvalue` (codehandleronly.s), where codes copy memory to by default.
constexpr std::uint32_t kFrozenValueAddress = 0x80002160;
// The debugger handler's two loads of its list (codehandler.s's `upload`
// and `_codehandler`), the same in its slot A build.
constexpr std::size_t kDebuggerUploadLoadOffset = 0x4DC;
constexpr std::size_t kDebuggerRunLoadOffset = 0x758;
constexpr std::uint32_t kLisR12 = 0x3D800000, kOriR12 = 0x618C0000;

bool loads_address(const std::uint8_t* at, std::uint32_t lis, std::uint32_t ori, std::uint32_t address) {
    return word(at) == (lis | (address >> 16)) && word(at + 4) == (ori | (address & 0xFFFF));
}

void load_address(std::uint8_t* at, std::uint32_t lis, std::uint32_t ori, std::uint32_t address) {
    put(at, lis | (address >> 16));
    put(at + 4, ori | (address & 0xFFFF));
}

}  // namespace

std::uint32_t find_code_hook(const std::vector<CodeRange>& text, CodeHook hook) {
    const std::uint32_t* pattern = code_hook_pattern(hook);
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr || r.size < 16) continue;
        for (std::size_t at = 0; at + 16 <= r.size; at += 4) {
            bool match = true;
            for (std::size_t i = 0; i < 4 && match; ++i) match = word(r.bytes + at + 4 * i) == pattern[i];
            if (!match) continue;
            for (std::size_t b = at + 16; b + 4 <= r.size && b - at < kMaxDistance; b += 4) {
                if (word(r.bytes + b) == kBlr) return r.address + static_cast<std::uint32_t>(b);
            }
        }
    }
    return 0;
}

const std::uint32_t* code_hook_pattern(CodeHook hook) {
    switch (hook) {
        case CodeHook::AudioFrame: return kAudioFrame;
        case CodeHook::GcRetrace: return kGcRetrace;
        case CodeHook::Retrace: break;
    }
    return kRetrace;
}

std::vector<std::uint32_t> find_dol_jumps(const std::vector<CodeRange>& text) {
    static const std::uint32_t kJump[4] = {0x7C0004AC, 0x4C00012C, 0x7FE903A6, 0x4E800420};
    std::vector<std::uint32_t> found;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr || r.size < 16) continue;
        for (std::size_t at = 0; at + 16 <= r.size; at += 4) {
            bool match = true;
            for (std::size_t i = 0; i < 4 && match; ++i) match = word(r.bytes + at + 4 * i) == kJump[i];
            if (match) found.push_back(r.address + static_cast<std::uint32_t>(at + 12));
        }
    }
    return found;
}

std::uint32_t find_builtin_handler_branch(const std::vector<CodeRange>& text) {
    constexpr std::uint32_t kBranchOpcode = 0x48000000;  // b / bl: opcode 18
    constexpr std::uint32_t kOpcodeAndAbsolute = 0xFC000002;
    for (const CodeRange& r : text) {
        if (r.bytes == nullptr) continue;
        for (std::size_t at = 0; at + 4 <= r.size; at += 4) {
            const std::uint32_t instruction = word(r.bytes + at);
            // A relative branch, with or without the link bit.
            if ((instruction & kOpcodeAndAbsolute) != kBranchOpcode) continue;
            const std::uint32_t from = r.address + static_cast<std::uint32_t>(at);
            const std::uint32_t without_link = instruction & ~1u;
            if (without_link == encode_b(from, kCodeHandlerEntry)) return from;
        }
    }
    return 0;
}

std::uint32_t encode_b(std::uint32_t from, std::uint32_t to) {
    const std::int64_t delta = std::int64_t(to) - std::int64_t(from);
    if (delta < -0x2000000 || delta >= 0x2000000 || (delta & 3) != 0) return 0;
    return 0x48000000u | (static_cast<std::uint32_t>(delta) & 0x03FFFFFCu);
}

bool relocate_code_list(std::uint8_t* handler, std::size_t size, std::uint32_t address) {
    if (handler == nullptr || size < kListLoadOffset + 8) return false;
    std::uint8_t* lis = handler + kListLoadOffset;
    std::uint8_t* ori = lis + 4;
    const std::uint32_t expected_hi = kCodeListAddress >> 16, expected_lo = kCodeListAddress & 0xFFFF;
    if (word(lis) != (kLisR15 | expected_hi) || word(ori) != (kOriR15 | expected_lo)) return false;
    put(lis, kLisR15 | (address >> 16));
    put(ori, kOriR15 | (address & 0xFFFF));
    return true;
}

bool relocate_code_handler(std::uint8_t* handler, std::size_t size, std::uint32_t address) {
    if (handler == nullptr || size < kDataLoadOffset + 4) return false;
    if (address < 0x80000000u || address + kHandlerDataOffset > 0x80008000u) return false;
    std::uint8_t* ori = handler + kDataLoadOffset;
    if (word(ori) != (kOriR7R31 | ((kCodeHandlerAddress + kHandlerDataOffset) & 0xFFFF))) return false;
    std::uint8_t* first_register = handler + kHandlerDataOffset;
    if (word(first_register) != kFrozenValueAddress) return false;
    put(ori, kOriR7R31 | ((address + kHandlerDataOffset) & 0xFFFF));
    put(first_register, kFrozenValueAddress - kCodeHandlerAddress + address);
    return true;
}

CodeHandlerRoom find_code_handler_room(std::vector<MemoryRegion> taken, std::uint32_t handler_bytes,
                                       std::uint32_t end) {
    // The free stretches, in whole cache lines so that nothing of a mod's
    // shares one with the handler or the list.
    std::sort(taken.begin(), taken.end(),
              [](const MemoryRegion& a, const MemoryRegion& b) { return a.address < b.address; });
    end = std::min(end, kCodeListEnd);
    // A mod's line at least lies between two stretches, so the window's 192
    // lines hold 96 at most: a fixed list, which can't run out of memory.
    constexpr std::size_t kMostStretches = (kCodeListEnd - kCodeHandlerAddress) / 32 / 2;
    std::array<MemoryRegion, kMostStretches> free{};
    std::size_t free_count = 0;
    std::uint32_t at = kCodeHandlerAddress;
    const auto add_free = [&](std::uint32_t until) {
        const std::uint32_t first = (at + 31u) & ~31u;
        const std::uint32_t last = until & ~31u;
        if (first < last && free_count < free.size()) free[free_count++] = MemoryRegion{first, last - first};
    };
    for (const MemoryRegion& region : taken) {
        if (region.length == 0 || region.address >= end) continue;
        const std::uint64_t region_end = std::uint64_t(region.address) + region.length;
        if (region_end <= at) continue;
        if (region.address > at) add_free(region.address);
        at = static_cast<std::uint32_t>(std::min<std::uint64_t>(region_end, end));
    }
    add_free(end);

    // The list goes after the handler or in another stretch, whichever is longer.
    CodeHandlerRoom best;
    for (std::size_t p = 0; p < free_count; ++p) {
        const MemoryRegion& place = free[p];
        if (place.length < handler_bytes) continue;
        CodeHandlerRoom room;
        room.handler = place.address;
        room.list = (place.address + handler_bytes + 7u) & ~7u;
        room.list_end = place.address + place.length;
        if (room.list > room.list_end) room.list = room.list_end;
        for (std::size_t o = 0; o < free_count; ++o) {
            const MemoryRegion& other = free[o];
            if (other.address == place.address || other.length <= room.list_end - room.list) continue;
            room.list = other.address;
            room.list_end = other.address + other.length;
        }
        if (best.handler == 0 || room.list_end - room.list > best.list_end - best.list) best = room;
    }
    // The shortest list that does anything: its header, one line and its end.
    constexpr std::uint32_t kShortestListBytes = 24;
    if (best.list_end - best.list < kShortestListBytes) return {};
    return best;
}

bool relocate_debugger_code_list(std::uint8_t* handler, std::size_t size, std::uint32_t address) {
    if (handler == nullptr || size < kDebuggerRunLoadOffset + 8) return false;
    std::uint8_t* upload = handler + kDebuggerUploadLoadOffset;
    std::uint8_t* run = handler + kDebuggerRunLoadOffset;
    if (!loads_address(upload, kLisR12, kOriR12, kDebuggerCodeListAddress) ||
        !loads_address(run, kLisR15, kOriR15, kDebuggerCodeListAddress)) {
        return false;
    }
    load_address(upload, kLisR12, kOriR12, address);
    load_address(run, kLisR15, kOriR15, address);
    return true;
}

}  // namespace riftwii

// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
// SPDX-FileCopyrightText: 2025 Techflash (NPLL) <https://github.com/Wii-Linux/NPLL>
// SPDX-FileCopyrightText: 2022-2023 Palapeli (saoirse) <https://github.com/mkwcat/saoirse>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "riftwii/iosstart.hpp"

#include <cstdio>

#include "riftwii/byteorder.hpp"

namespace riftwii {
namespace {

using namespace ios_start;

constexpr std::uint32_t kImageHeaderBytes = 0x10;
constexpr std::uint32_t kMem2From = 0x10000000;  // as the ARM sees it
constexpr std::uint32_t kMem2To = 0x14000000;

// The ARM code, from offset 0xE0 of the block. Words, because the Wii
// build's image has no ARM compiler; each has its offset and what it says
// (GNU as for arm926ej-s gives the same words). It finds everything from
// where it runs, so the block can be anywhere in MEM2.
constexpr std::uint32_t kCode[] = {
    // change_word: changes one word of the running kernel. Entered in the
    // thread IOS runs when it has nothing to do, so it never returns: it
    // ends in the same kind of loop that thread had. No stack, no calls.
    //
    // Without the kernel's rights nothing below may run: straight to the loop.
    0xE10F8000,  // 0e0: mrs r8, CPSR
    0xE208001F,  // 0e4: and r0, r8, #31
    0xE3500010,  // 0e8: cmp r0, #16
    0x0A000021,  // 0ec: beq 178 <park>
    // No interrupts for the few instructions the rights are open.
    0xE38800C0,  // 0f0: orr r0, r8, #192
    0xE121F000,  // 0f4: msr CPSR_c, r0
    // r4: the block. Its first line may be in the ARM's data cache from an
    // earlier use; the PowerPC wrote it since, so that line is dropped.
    0xE24F4C01,  // 0f8: sub r4, pc, #256
    0xEE074F36,  // 0fc: mcr 15, 0, r4, cr7, cr6, {1}
    // All memory open to this code, whatever the page tables say of the
    // kernel's: every domain to "manager", put back at `answer`.
    0xEE136F10,  // 100: mrc 15, 0, r6, cr3, cr0, {0}
    0xE3E07000,  // 104: mvn r7, #0
    0xEE037F10,  // 108: mcr 15, 0, r7, cr3, cr0, {0}
    0xE1A00000,  // 10c: nop
    0xE1A00000,  // 110: nop
    // Both words must be as this kernel is known to have them.
    0xE894100F,  // 114: ldm r4, {r0, r1, r2, r3, ip}
    0xE3A09003,  // 118: mov r9, #3
    0xE5905000,  // 11c: ldr r5, [r0]
    0xE1550001,  // 120: cmp r5, r1
    0x05935000,  // 124: ldreq r5, [r3]
    0x0155000C,  // 128: cmpeq r5, ip
    0x1A000007,  // 12c: bne 150 <answer>
    // One aligned store. Written back out of the data cache and dropped from
    // it, so that the check after it reads the kernel's memory itself.
    0xE5802000,  // 130: str r2, [r0]
    0xE3A07000,  // 134: mov r7, #0
    0xEE070F3E,  // 138: mcr 15, 0, r0, cr7, cr14, {1}
    0xEE077F9A,  // 13c: mcr 15, 0, r7, cr7, cr10, {4}
    0xE5905000,  // 140: ldr r5, [r0]
    0xE1550002,  // 144: cmp r5, r2
    0x03A09001,  // 148: moveq r9, #1
    0x13A09004,  // 14c: movne r9, #4
    // answer: rights back, then the answer out of the cache, where the
    // PowerPC can see it.
    0xEE036F10,  // 150: mcr 15, 0, r6, cr3, cr0, {0}
    0xE1A00000,  // 154: nop
    0xE1A00000,  // 158: nop
    0xE2844040,  // 15c: add r4, r4, #64
    0xE5848004,  // 160: str r8, [r4, #4]
    0xE5849000,  // 164: str r9, [r4]
    0xE3A07000,  // 168: mov r7, #0
    0xEE074F3A,  // 16c: mcr 15, 0, r4, cr7, cr10, {1}
    0xEE077F9A,  // 170: mcr 15, 0, r7, cr7, cr10, {4}
    // Interrupts back, and wait. park:
    0xE121F008,  // 174: msr CPSR_c, r8
    0xEAFFFFFE,  // 178: b 178 <park>
    // next_ios: the kernel calls this instead of the routine that turns
    // address translation and the data cache off, right before it jumps into
    // the image at r6. Its job is done here, first and before any write.
    // The code is position-independent and uses no stack; r12 (ip), r0-r3
    // and the condition flags are caller-saved, r4-r11 and r14 are kept.
    //
    // The whole data cache is cleaned and invalidated first (ARM926's
    // test-clean-invalidate loop), in case the kernel on this console did
    // not flush it before this call (seen done on a Wii U's kernels; a
    // Wii's is not assumed). Then the MMU and the data cache are switched
    // off, and read back: nothing is written while either is on.
    0xE3A0C000,  // 17c: mov ip, #0
    0xEE17FF7E,  // 180: mrc 15, 0, APSR_nzcv, cr7, cr14, {3}
    0x1AFFFFFD,  // 184: bne 180 <clean_dcache>
    0xEE07CF9A,  // 188: mcr 15, 0, ip, cr7, cr10, {4}
    0xEE11CF10,  // 18c: mrc 15, 0, ip, cr1, cr0, {0}
    0xE3CCC005,  // 190: bic ip, ip, #5
    0xEE01CF10,  // 194: mcr 15, 0, ip, cr1, cr0, {0}
    0xE1A00000,  // 198: nop
    0xE1A00000,  // 19c: nop
    0xEE110F10,  // 1a0: mrc 15, 0, r0, cr1, cr0, {0}
    0xE3100005,  // 1a4: tst r0, #5
    0x13A00003,  // 1a8: movne r0, #3
    0x1A000046,  // 1ac: bne 2cc <cache_on>
    // ip (r12) is the block. Save r4-r11 at 0x80, the CPSR at 0xB0, and
    // keep interrupts off while the copy runs (some 10 ms).
    0xE24FCF6E,  // 1b0: sub ip, pc, #440
    0xE28C0080,  // 1b4: add r0, ip, #128
    0xE8800FF0,  // 1b8: stm r0, {r4, r5, r6, r7, r8, r9, sl, fp}
    0xE10F0000,  // 1bc: mrs r0, CPSR
    0xE58C00B0,  // 1c0: str r0, [ip, #176]
    0xE38000C0,  // 1c4: orr r0, r0, #192
    0xE121F000,  // 1c8: msr CPSR_c, r0
    // Reached. From here a hang leaves "reached, and never finished".
    0xE3A09001,  // 1cc: mov r9, #1
    0xE58C9060,  // 1d0: str r9, [ip, #96]
    0xE58C6064,  // 1d4: str r6, [ip, #100]
    0xE59C0014,  // 1d8: ldr r0, [ip, #20]
    0xE3500000,  // 1dc: cmp r0, #0
    0x03A09004,  // 1e0: moveq r9, #4
    0x0A00002C,  // 1e4: beq 29c <finish>
    // r1 image size, r2 the copy, r3 and r5 the block's ends. The image must
    // be a whole number of words inside MEM2, clear of the block.
    0xE28C0020,  // 1e8: add r0, ip, #32
    0xE890002E,  // 1ec: ldm r0, {r1, r2, r3, r5}
    0xE3A09005,  // 1f0: mov r9, #5
    0xE3160003,  // 1f4: tst r6, #3
    0x1A000027,  // 1f8: bne 29c <finish>
    0xE3560201,  // 1fc: cmp r6, #268435456
    0x3A000025,  // 200: bcc 29c <finish>
    0xE3560305,  // 204: cmp r6, #335544320
    0x2A000023,  // 208: bcs 29c <finish>
    0xE0867001,  // 20c: add r7, r6, r1
    0xE3570305,  // 210: cmp r7, #335544320
    0x8A000020,  // 214: bhi 29c <finish>
    0xE3A09006,  // 218: mov r9, #6
    0xE1570003,  // 21c: cmp r7, r3
    0x9A000001,  // 220: bls 22c <apart>
    0xE1560005,  // 224: cmp r6, r5
    0x3A00001B,  // 228: bcc 29c <finish>
    // apart: every word of the loaded image against the copy. The first that
    // differs ends it with nothing written.
    0xE3A09007,  // 22c: mov r9, #7
    0xE3A00000,  // 230: mov r0, #0
    0xE7968000,  // 234: ldr r8, [r6, r0]
    0xE792A000,  // 238: ldr sl, [r2, r0]
    0xE158000A,  // 23c: cmp r8, sl
    0x1A000014,  // 240: bne 298 <different>
    0xE2800004,  // 244: add r0, r0, #4
    0xE1500001,  // 248: cmp r0, r1
    0x3AFFFFF8,  // 24c: bcc 234 <compare>
    // Matched. The loaded image is wiped whole before the copy goes in, so
    // what starts can only have come from the copy. The write buffer is
    // drained after each loop: the data cache is off.
    0xE3A09008,  // 250: mov r9, #8
    0xE58C9060,  // 254: str r9, [ip, #96]
    0xE3A08000,  // 258: mov r8, #0
    0xE3A00000,  // 25c: mov r0, #0
    0xE7868000,  // 260: str r8, [r6, r0]
    0xE2800004,  // 264: add r0, r0, #4
    0xE1500001,  // 268: cmp r0, r1
    0x3AFFFFFB,  // 26c: bcc 260 <wipe>
    0xEE078F9A,  // 270: mcr 15, 0, r8, cr7, cr10, {4}
    0xE3A00000,  // 274: mov r0, #0
    0xE792A000,  // 278: ldr sl, [r2, r0]
    0xE786A000,  // 27c: str sl, [r6, r0]
    0xE2800004,  // 280: add r0, r0, #4
    0xE1500001,  // 284: cmp r0, r1
    0x3AFFFFFA,  // 288: bcc 278 <copy>
    0xEE078F9A,  // 28c: mcr 15, 0, r8, cr7, cr10, {4}
    0xE3A09002,  // 290: mov r9, #2
    0xEA000000,  // 294: b 29c <finish>
    0xE58C0068,  // 298: str r0, [ip, #104]
    // finish: the answer to memory, the registers back, and on to the IOS.
    // The answer's line is cleaned too in case the cache did not turn off;
    // the instruction cache is emptied so no word of the old image can stay.
    0xE58C9060,  // 29c: str r9, [ip, #96]
    0xE28C0060,  // 2a0: add r0, ip, #96
    0xEE070F3A,  // 2a4: mcr 15, 0, r0, cr7, cr10, {1}
    0xE3A00000,  // 2a8: mov r0, #0
    0xEE070F9A,  // 2ac: mcr 15, 0, r0, cr7, cr10, {4}
    0xE3A00000,  // 2b0: mov r0, #0
    0xEE070F15,  // 2b4: mcr 15, 0, r0, cr7, cr5, {0}
    0xE59C10B0,  // 2b8: ldr r1, [ip, #176]
    0xE28C0080,  // 2bc: add r0, ip, #128
    0xE8900FF0,  // 2c0: ldm r0, {r4, r5, r6, r7, r8, r9, sl, fp}
    0xE121F001,  // 2c4: msr CPSR_c, r1
    0xE12FFF1E,  // 2c8: bx lr
    // cache_on: the MMU or data cache would not turn off. Nothing was
    // saved; only the answer is written (and its line cleaned), then back.
    0xE24FCFB5,  // 2cc: sub ip, pc, #724
    0xE3A00003,  // 2d0: mov r0, #3
    0xE58C0060,  // 2d4: str r0, [ip, #96]
    0xE28C0060,  // 2d8: add r0, ip, #96
    0xEE070F3A,  // 2dc: mcr 15, 0, r0, cr7, cr10, {1}
    0xE3A00000,  // 2e0: mov r0, #0
    0xEE070F9A,  // 2e4: mcr 15, 0, r0, cr7, cr10, {4}
    0xE12FFF1E,  // 2e8: bx lr
};
static_assert(kChangeWordCode + sizeof(kCode) == kCodeEnd, "the offsets of iosstart.hpp are the code's");
static_assert(kCodeEnd <= kCopyAt && kCopyAt % 32 == 0, "the copy starts on a cache line of its own");
static_assert(kStartAnswer + 0x20 <= kChangeWordCode, "the answers are clear of the code");

std::string hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08x", static_cast<unsigned>(value));
    return text;
}

}  // namespace

std::uint32_t ios_image_bytes(const IosImage& image) {
    return kImageHeaderBytes + image.loader_size + image.elf_size;
}

std::uint32_t ios_start_block_bytes(std::uint32_t image_bytes) { return (kCopyAt + image_bytes + 31) & ~31u; }

bool make_ios_start_block(const IosImage& running, std::uint32_t image_bytes, std::uint32_t address,
                          std::uint8_t* block, std::string& error) {
    if (running.kernel == IosKernel::Unknown) {
        error = "the running IOS's kernel is not one RiftWii knows";
        return false;
    }
    if (running.next_ios_call_at == 0 || running.next_ios_call == 0 || running.module_call_at == 0 ||
        running.module_call == 0) {
        error = "the running IOS's kernel has no known call words";
        return false;
    }
    if (image_bytes == 0 || image_bytes % 4 != 0 || image_bytes > kMem2To - kMem2From) {
        error = "the image has no usable size (" + std::to_string(image_bytes) + " bytes)";
        return false;
    }
    const std::uint32_t block_bytes = ios_start_block_bytes(image_bytes);
    if (address % 32 != 0 || address < kMem2From || address >= kMem2To || block_bytes > kMem2To - address) {
        error = "the copy is not in MEM2 (" + hex(address) + ")";
        return false;
    }
    for (std::uint32_t at = 0; at < kCopyAt; at += 4) put_be32(block + at, 0);
    put_be32(block + kChangeAt, running.next_ios_call_at);
    put_be32(block + kChangeFrom, running.next_ios_call);
    put_be32(block + kChangeTo, address + kNextIosCode);
    put_be32(block + kCheckAt, running.module_call_at);
    put_be32(block + kCheckIs, running.module_call);
    put_be32(block + kArmed, 1);
    put_be32(block + kImageBytes, image_bytes);
    put_be32(block + kCopyAddress, address + kCopyAt);
    put_be32(block + kBlockFrom, address);
    put_be32(block + kBlockTo, address + block_bytes);
    for (std::size_t i = 0; i < sizeof(kCode) / 4; ++i) put_be32(block + kChangeWordCode + i * 4, kCode[i]);
    error.clear();
    return true;
}

void undo_ios_start_block(std::uint8_t* block) {
    const std::uint32_t was = be32(block + kChangeFrom);
    put_be32(block + kChangeFrom, be32(block + kChangeTo));
    put_be32(block + kChangeTo, was);
    // Should the word not go back, the code it leads to swaps nothing.
    put_be32(block + kArmed, 0);
    put_be32(block + kChangeAnswer, 0);
}

std::array<std::uint32_t, 8> ios_landing_words(std::uint32_t block_address) {
    // IOS's idle thread arrives in Thumb the first time and, once
    // change_word's loop has had it, in ARM.
    return {
        0xE006E006,  // Thumb: b to 0x10. ARM: and lr, r6, r6 (does no harm)
        0xE59FF00C,  // ARM: ldr pc, [0x18]
        0,
        0,
        0x49014708,  // Thumb: ldr r1, [0x18]; bx r1
        0,
        block_address + kChangeWordCode,
        0,
    };
}

std::string describe_ios_change(std::uint32_t answer) {
    switch (static_cast<IosChangeAnswer>(answer)) {
    case IosChangeAnswer::None: return "IOS did not run RiftWii's code";
    case IosChangeAnswer::Changed: return "done";
    case IosChangeAnswer::NotAsKnown:
        return "the running kernel is not the one its file holds (changed by something else?), so it was left alone";
    case IosChangeAnswer::DidNotStick: return "the kernel's memory did not take the change";
    }
    return "an answer RiftWii does not know (" + hex(answer) + ")";
}

std::string describe_ios_start(std::uint32_t answer, std::uint32_t loaded_at, std::uint32_t different_at,
                               std::uint32_t image_bytes) {
    switch (static_cast<IosStartAnswer>(answer)) {
    case IosStartAnswer::NotCalled: return "the kernel never called RiftWii's code";
    case IosStartAnswer::Interrupted: return "RiftWii's code was reached and did not finish";
    case IosStartAnswer::Swapped:
        return "all " + std::to_string(image_bytes) + " bytes the Wii had loaded at " + hex(loaded_at) +
               " were the same as the copy; they were wiped and the copy put there";
    case IosStartAnswer::CacheStillOn: return "the MMU or the data cache was still on, so nothing was written safely";
    case IosStartAnswer::NotArmed: return "it was called off";
    case IosStartAnswer::BadAddress: return "the kernel gave no usable place for the IOS (" + hex(loaded_at) + ")";
    case IosStartAnswer::Overlaps: return "the Wii loaded the IOS over the copy (" + hex(loaded_at) + ")";
    case IosStartAnswer::Different:
        return "what the Wii loaded at " + hex(loaded_at) + " differs from the copy, first in the word at byte " +
               std::to_string(different_at) + " of " + std::to_string(image_bytes);
    case IosStartAnswer::Matched:
        return "all " + std::to_string(image_bytes) + " bytes the Wii had loaded at " + hex(loaded_at) +
               " were the same as the copy; the wipe and copy did not finish";
    }
    return "an answer RiftWii does not know (" + hex(answer) + ")";
}

}  // namespace riftwii

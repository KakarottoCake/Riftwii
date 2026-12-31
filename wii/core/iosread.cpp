// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-FileCopyrightText: 2026 quatric
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A NAND file read that ends partway through a 32-byte cache line reads
// that last piece through a line of its own.
//
// libogc's IOS_Read drops every cache line its buffer touches before the
// read (DCInvalidateRange), without writing them back first. When the
// length is not a multiple of 32, the last line it drops also holds the
// bytes just past the buffer: in the heap, usually the next chunk's
// header. If the CPU had changed those bytes and not yet written them to
// RAM, the change is lost, and a real Wii reads back whatever RAM still
// held. quatric found it on a test build of #653, where that RAM held
// code: malloc took a code word as a chunk's size and handed out memory
// past the heap's end, and the first heap check failed on every start.
// Dolphin keeps no such cache, so it never shows there.
//
// Every caller is ISFS_Read (it jumps straight to IOS_Read) or libogc's
// start-up reads of SYSCONF and setting.txt, and all of them read files,
// in order: two reads return what one would, so the whole lines are read
// in place and the rest into a line on the stack. ISFS_Read already
// refuses a buffer that doesn't start on a line, and one that does not is
// passed on unchanged here too.
#include <cstring>

#include <gccore.h>

namespace {

constexpr u32 kCacheLine = 32;

}  // namespace

extern "C" s32 __real_IOS_Read(s32 fd, void* buf, s32 len);

extern "C" s32 __wrap_IOS_Read(s32 fd, void* buf, s32 len) {
    // A null buffer is also "on a line"; IOS refuses it as it always did,
    // instead of this reading into the stack and copying to address 0.
    const bool line_aligned = (reinterpret_cast<u32>(buf) & (kCacheLine - 1)) == 0;
    if (buf == nullptr || len <= 0 || !line_aligned) return __real_IOS_Read(fd, buf, len);

    const u32 length = static_cast<u32>(len);
    const u32 whole_lines = length & ~(kCacheLine - 1);
    const u32 rest = length - whole_lines;
    if (rest == 0) return __real_IOS_Read(fd, buf, len);

    if (whole_lines != 0) {
        const s32 got = __real_IOS_Read(fd, buf, static_cast<s32>(whole_lines));
        // An error or the end of the file: nothing more to read.
        if (got != static_cast<s32>(whole_lines)) return got;
    }

    // One whole cache line inside `room`, shared with nothing else, so
    // dropping it loses nothing. The stack is only 8-byte aligned, so the
    // line is found inside twice its size.
    u8 room[2 * kCacheLine];
    u8* const line = reinterpret_cast<u8*>((reinterpret_cast<u32>(room) + kCacheLine - 1) & ~(kCacheLine - 1));
    const s32 got = __real_IOS_Read(fd, line, static_cast<s32>(rest));
    if (got < 0) {
        // The whole lines did arrive; report those, as a short read.
        return whole_lines != 0 ? static_cast<s32>(whole_lines) : got;
    }
    std::memcpy(static_cast<u8*>(buf) + whole_lines, line, static_cast<u32>(got));
    return static_cast<s32>(whole_lines + static_cast<u32>(got));
}

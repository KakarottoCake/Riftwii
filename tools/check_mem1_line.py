#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fails the Wii build unless 0x81000000 lies well inside Home's scan stack.

libogc's SYS_Init copies 128 bytes of DSP code to 0x81000000 at start-up
(wii/core/mem1tail.h). 2611-239 died on every console because libogc's
list of reset handlers had moved there. wii/core/mem1tail.ld puts the
stack first in a section of its own, right after .bss but never higher
than 0x80FFF000 nor lower than 0x80FC1000, so the line stays inside it
however big the DOL gets; this checks the section it was given, with
room on both sides, and names what is there instead when it does not.

It also says how much room the DOL has left: how far .bss and
everything before it can still grow before the section reaches its
ceiling, 0x80FFF000, where the link fails with an overlap (the test
build's did on CI on 6 Dec 2026, when the section was pinned at
0x80FFC000). Under 4 KiB the build says so; under 2 KiB it fails here,
with a message that says what to do, before the link's overlap does.

Usage: check_mem1_line.py riftwii.elf
"""
import argparse
import struct
import sys

LINE = 0x81000000
# Room the stack must leave on each side of the line. The DSP code takes
# 128 bytes from the line up; this is a wide margin.
MARGIN = 0x1000
STACK = "riftwii_home_scan_stack"
# wii/core/mem1tail.ld puts it after the scan stack, so the scan stack
# stays the lowest of the pinned buffers (wii/core/mem1tail.h).
AFTER = "riftwii_music_stack"
# MEM1 as the program sees it (cached): the DOL's sections all start above it.
MEM1 = 0x80000000
SHF_ALLOC = 2
# The highest address wii/core/mem1tail.ld starts the section at: the
# line stays MARGIN bytes into the scan stack there.
CEILING = LINE - MARGIN
# With less room than this before the section reaches its ceiling, the
# build says so; with less than ROOM_FLOOR, it fails.
ROOM_NOTE = 4 * 1024
ROOM_FLOOR = 2 * 1024


def read_elf(path):
    """The bytes and the section headers of an ELF32 big-endian file."""
    data = open(path, "rb").read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        raise SystemExit("%s: not a 32-bit big-endian ELF file" % path)
    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum = struct.unpack_from(">HH", data, 0x2E)
    sections = [struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    return data, sections


def end_below(sections, limit):
    """Where the program's sections in MEM1 below `limit` end: the highest end of any of them."""
    ends = [sec[3] + sec[5] for sec in sections
            if sec[2] & SHF_ALLOC and sec[5] != 0 and MEM1 <= sec[3] < limit]
    return max(ends) if ends else MEM1


def room(sections, start):
    """How far the DOL's sections below the pinned ones (which start at
    `start`) can still grow before the pinned section reaches CEILING, and
    where they end now."""
    end = end_below(sections, start)
    return CEILING - end, end


def symbols(data, sections):
    """(address, size, name) of every sized data or code symbol."""
    found = []
    for sec in sections:
        if sec[1] != 2:  # SHT_SYMTAB
            continue
        strtab = sections[sec[6]]  # sh_link
        str_offset = strtab[4]
        offset, size, entsize = sec[4], sec[5], sec[9]
        for i in range(size // entsize):
            name, value, sym_size, info, _other, _shndx = struct.unpack_from(">IIIBBH", data, offset + i * entsize)
            kind = info & 0xF
            if sym_size == 0 or kind not in (1, 2):  # STT_OBJECT, STT_FUNC
                continue
            end = data.index(b"\0", str_offset + name)
            found.append((value, sym_size, data[str_offset + name:end].decode("ascii", "replace")))
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("elf")
    args = parser.parse_args()

    data, sections = read_elf(args.elf)
    syms = symbols(data, sections)
    stack = [s for s in syms if s[2] == STACK]
    if not stack:
        print("check_mem1_line: %s has no %s" % (args.elf, STACK), file=sys.stderr)
        return 1
    start, size, _ = stack[0]
    after = [s for s in syms if s[2] == AFTER]
    if after and after[0][0] < start + size:
        print("check_mem1_line: %s (0x%08x) must come after %s (0x%08x-0x%08x), or the scan stack "
              "moves up and leaves the line less room (wii/core/mem1tail.c)"
              % (AFTER, after[0][0], STACK, start, start + size), file=sys.stderr)
        return 1
    low, high = LINE - MARGIN, LINE + MARGIN
    if start <= low and start + size >= high:
        print("MEM1 line: 0x%08x is 0x%x bytes into Home's scan stack (0x%08x-0x%08x)"
              % (LINE, LINE - start, start, start + size))
        left, end = room(sections, start)
        print("MEM1 room: 0x%x bytes (%d) before the pinned buffers reach 0x%08x: the DOL's sections end at "
              "0x%08x, the pinned buffers start at 0x%08x" % (left, left, CEILING, end, start))
        if left < ROOM_FLOOR:
            print("check_mem1_line: under %d KiB of room left before the pinned buffers reach 0x%08x, where the "
                  "link fails with an overlap. Make the DOL's code or .bss smaller, or move a buffer nothing "
                  "needs before main into wii/core/mem1tail.c (mem1tail.h)" % (ROOM_FLOOR // 1024, CEILING),
                  file=sys.stderr)
            return 1
        if left < ROOM_NOTE:
            print("check_mem1_line: under %d KiB of room left before the pinned buffers reach 0x%08x: under %d KiB "
                  "the build fails (wii/core/mem1tail.h says which buffers can go after the line instead)"
                  % (ROOM_NOTE // 1024, CEILING, ROOM_FLOOR // 1024), file=sys.stderr)
        return 0
    near = sorted(s for s in syms if s[0] < high and s[0] + s[1] > low)
    print("check_mem1_line: 0x%08x must be at least 0x%x bytes inside %s (0x%08x-0x%08x), "
          "or libogc's start-up data lands where its DSP boot code is copied (wii/core/mem1tail.h). "
          "There now:" % (LINE, MARGIN, STACK, start, start + size), file=sys.stderr)
    for address, sym_size, name in near:
        print("  0x%08x %6d %s" % (address, sym_size, name), file=sys.stderr)
    if start > low or start + size < high:
        print("The section is not where wii/core/mem1tail.ld puts it (from 0x%08x to 0x%08x): "
              "Home's scan stack must be first in it, and 256 KiB big." % (LINE + MARGIN - size, CEILING),
              file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())

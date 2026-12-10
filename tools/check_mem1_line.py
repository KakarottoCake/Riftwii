#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fails the Wii build unless 0x81000000 lies well inside the blank buffers.

libogc's SYS_Init copies 128 bytes of DSP code to 0x81000000 at start-up
(wii/core/mem1tail.h). 2611-239 died on every console because libogc's
list of reset handlers had moved there. wii/core/mem1tail.ld puts the
buffers that need nothing before main (stacks, read bounces) first in a
section of its own, between __riftwii_blank_start and __riftwii_blank_end,
right after .bss but never higher than 0x80FFF000 nor lower than
0x81001000 less their size, so the line stays inside them however big the
DOL gets; this
checks the section it was given, with room on both sides, and names what
is there instead when it does not.

It also says how much room the DOL has left: how far .bss and
everything before it can still grow before the section reaches its
ceiling, 0x80FFF000, where the link fails with an overlap (the test
build's did on CI on 6 Dec 2026, when the section was pinned at
0x80FFC000). Under 4 KiB the build says so; under 2 KiB it fails here,
with a message that says what to do, before the link's overlap does. And
when .bss ends below the section's floor, it says how many bytes between
them nothing uses.

Usage: check_mem1_line.py riftwii.elf
"""
import argparse
import struct
import sys

LINE = 0x81000000
# Room the blank buffers must leave on each side of the line. The DSP code
# takes 128 bytes from the line up; this is a wide margin.
MARGIN = 0x1000
# wii/core/mem1tail.ld's marks around the blank buffers.
BLANK_START = "__riftwii_blank_start"
BLANK_END = "__riftwii_blank_end"
# MEM1 as the program sees it (cached): the DOL's sections all start above it.
MEM1 = 0x80000000
SHF_ALLOC = 2
# The highest address wii/core/mem1tail.ld starts the section at: the
# line stays MARGIN bytes into the blank buffers there.
CEILING = LINE - MARGIN
# A gap this big or bigger between the end of .bss and the section is
# reported (the section's floor kept it from following .bss down).
GAP_NOTE = 4 * 1024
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


def all_symbols(data, sections):
    """(address, size, kind, name) of every symbol."""
    found = []
    for sec in sections:
        if sec[1] != 2:  # SHT_SYMTAB
            continue
        strtab = sections[sec[6]]  # sh_link
        str_offset = strtab[4]
        offset, size, entsize = sec[4], sec[5], sec[9]
        for i in range(size // entsize):
            name, value, sym_size, info, _other, _shndx = struct.unpack_from(">IIIBBH", data, offset + i * entsize)
            end = data.index(b"\0", str_offset + name)
            found.append((value, sym_size, info & 0xF, data[str_offset + name:end].decode("ascii", "replace")))
    return found


def symbols(found):
    """(address, size, name) of every sized data or code symbol."""
    return [(value, size, name) for value, size, kind, name in found
            if size != 0 and kind in (1, 2)]  # STT_OBJECT, STT_FUNC


def mark(found, name):
    """The address of the linker-script symbol `name`, or None."""
    for value, _size, _kind, symbol in found:
        if symbol == name:
            return value
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("elf")
    args = parser.parse_args()

    data, sections = read_elf(args.elf)
    found = all_symbols(data, sections)
    syms = symbols(found)
    start, end = mark(found, BLANK_START), mark(found, BLANK_END)
    if start is None or end is None:
        print("check_mem1_line: %s has no %s and %s (wii/core/mem1tail.ld)" % (args.elf, BLANK_START, BLANK_END),
              file=sys.stderr)
        return 1
    low, high = LINE - MARGIN, LINE + MARGIN
    if start <= low and end >= high:
        print("MEM1 line: 0x%08x is 0x%x bytes into the blank buffers (0x%08x-0x%08x)"
              % (LINE, LINE - start, start, end))
        left, program_end = room(sections, start)
        print("MEM1 room: 0x%x bytes (%d) before the pinned buffers reach 0x%08x: the DOL's sections end at "
              "0x%08x, the pinned buffers start at 0x%08x" % (left, left, CEILING, program_end, start))
        gap = start - program_end
        if gap >= GAP_NOTE:
            print("check_mem1_line: %d bytes between the end of .bss (0x%08x) and the pinned buffers (0x%08x) "
                  "are not used: wii/core/mem1tail.ld's floor kept the section from following .bss down. Fewer "
                  "libraries' buffers past the line (Makefile.wii, LATE_BSS_LIBS) would give them back"
                  % (gap, program_end, start), file=sys.stderr)
        if left < ROOM_FLOOR:
            print("check_mem1_line: under %d KiB of room left before the pinned buffers reach 0x%08x, where the "
                  "link fails with an overlap. Make the DOL's code or .bss smaller, move a buffer nothing "
                  "needs before main into wii/core/mem1tail.c (mem1tail.h), or link one more library's "
                  "buffers past the line (Makefile.wii, LATE_BSS_LIBS)" % (ROOM_FLOOR // 1024, CEILING),
                  file=sys.stderr)
            return 1
        if left < ROOM_NOTE:
            print("check_mem1_line: under %d KiB of room left before the pinned buffers reach 0x%08x: under %d KiB "
                  "the build fails (wii/core/mem1tail.h says which buffers can go after the line instead)"
                  % (ROOM_NOTE // 1024, CEILING, ROOM_FLOOR // 1024), file=sys.stderr)
        return 0
    near = sorted(s for s in syms if s[0] < high and s[0] + s[1] > low)
    print("check_mem1_line: 0x%08x must be at least 0x%x bytes inside the blank buffers (0x%08x-0x%08x), "
          "or start-up data lands where libogc copies its DSP boot code (wii/core/mem1tail.h). "
          "There now:" % (LINE, MARGIN, start, end), file=sys.stderr)
    for address, sym_size, name in near:
        print("  0x%08x %6d %s" % (address, sym_size, name), file=sys.stderr)
    print("The blank buffers are not where wii/core/mem1tail.ld puts them (from 0x%08x to 0x%08x), "
          "or they are now under 0x%x bytes, too few to span the line with that margin on each side."
          % (LINE + MARGIN - (end - start), CEILING, 2 * MARGIN), file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fails the build unless libogc's SD start-up buffer is safe from a 4 KiB line.

libogc's SD driver reads the card's list of features into a 64-byte buffer,
__sd0_functions, when it starts the card. A bug in IOS makes that kind of
read hang when its buffer crosses a 4 KiB line (libogc's master says so),
which would be a black screen before any log opens. Makefile.sdbuffer
aligns the buffer to its own size, so it can't cross one; this checks each
finished program for it. Dolphin doesn't have the bug, so a run there
doesn't show a badly placed buffer.

Usage: check_sd_buffer.py program.elf [more.elf ...]
"""
import argparse
import sys

from check_mem1_line import all_symbols, read_elf, symbols

BUFFER = "__sd0_functions"
SIZE = 64
IOS_LINE = 0x1000


def problem(found):
    """What is wrong with the buffer among symbols() `found`, or None."""
    places = [(address, size) for address, size, name in found if name == BUFFER]
    if not places:
        return ("has no %s, the SD driver's start-up buffer. If libogc was updated, see whether its driver "
                "(libogc/wiisd.c) now aligns the buffer itself: then Makefile.sdbuffer and this check can go"
                % BUFFER)
    if len(places) > 1:
        return "has %d copies of %s, so more than one SD driver is linked" % (len(places), BUFFER)
    address, size = places[0]
    if size != SIZE:
        return ("has a %s of %d bytes, not %d: libogc's SD driver changed, so look at Makefile.sdbuffer again"
                % (BUFFER, size, SIZE))
    if address // IOS_LINE != (address + size - 1) // IOS_LINE:
        return ("has %s at 0x%08x, across the 4 KiB line at 0x%08x: a real Wii can hang on a black screen as it "
                "starts the SD card. Link the driver through Makefile.sdbuffer"
                % (BUFFER, address, (address // IOS_LINE + 1) * IOS_LINE))
    if address % SIZE != 0:
        return ("has %s at 0x%08x, not on a %d-byte boundary: it is clear of a 4 KiB line in this build only by "
                "luck. Link the driver through Makefile.sdbuffer" % (BUFFER, address, SIZE))
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("elf", nargs="+")
    args = parser.parse_args()

    failed = False
    for path in args.elf:
        found = symbols(all_symbols(*read_elf(path)))
        wrong = problem(found)
        if wrong:
            print("check_sd_buffer: %s %s." % (path, wrong), file=sys.stderr)
            failed = True
            continue
        address = next(address for address, _size, name in found if name == BUFFER)
        print("SD start-up buffer: 0x%08x in %s, clear of every 4 KiB line" % (address, path))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

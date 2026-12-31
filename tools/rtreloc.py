#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Relocation table for a resident runtime blob that is not position
independent on its own (the RVZ blob: Zstandard's constant tables).

    rtreloc.py <blob.elf linked at 0 with --emit-relocs> <blob.bin> <alt.bin> <alt base> <out.rel>

Writes the blob's absolute references as 12-byte big-endian records
{blob offset, type, target offset}, sorted by offset, which the loader
applies for the address it installs the blob at (hook.cpp:
apply_resident_relocs). Checked here: applying them for <alt base> to
<blob.bin> must give <alt.bin>, the same objects linked there.
"""
import struct
import sys

from make_plugin import Elf, apply


def fail(message):
    sys.stderr.write('rtreloc: %s\n' % message)
    sys.exit(1)


def main():
    if len(sys.argv) != 6:
        fail('usage: rtreloc.py <elf> <blob.bin> <alt.bin> <alt base> <out.rel>')
    elf = Elf(sys.argv[1])
    blob = open(sys.argv[2], 'rb').read()
    alt = open(sys.argv[3], 'rb').read()
    alt_base = int(sys.argv[4], 0)
    text = [s for name, s in elf.sections if name == '.text']
    if len(text) != 1 or text[0][3] != 0:
        fail('the ELF must be linked at 0 with one .text')
    relocs = elf.relocations(len(blob), section=".text")
    if apply(blob, relocs, 0) != blob:
        fail('the relocations do not describe the blob as linked')
    if len(alt) != len(blob) or apply(blob, relocs, alt_base) != alt:
        fail('the relocations do not reproduce the blob linked at 0x%x' % alt_base)
    with open(sys.argv[5], 'wb') as f:
        for r in relocs:
            f.write(struct.pack('>III', *r))
    print('runtime relocations: %d' % len(relocs))


main()

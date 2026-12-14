#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Rewrites libogc libmad's single R_PPC_EMB_SDA21 relocation in layer3.o so
it can be linked into a relocatable MEM2 plugin (docs/PLUGINS.md).

libogc builds libmad.a with -msdata=eabi, which emits one small-data-area
reference (R_PPC_EMB_SDA21 against mad_huff_quad_table) inside layer3.o's
III_decode. A plugin runs in MEM2 with r2 pointing at the DOL's own small
data area in MEM1 (which interrupts also rely on, so r2 must never change).

At that site, layer3.o has `li r9, 0` (R_PPC_EMB_SDA21 mad_huff_quad_table)
a few straight-line instructions before `bl III_requantize` (so LR is
already saved on the stack and dead). This script verifies that exact
instruction and following call, then rewrites it in place to
`bl rwp_mad_huff_quad_table_r9` (R_PPC_REL24), which plugins/mp3/mp3_sda.S
implements with relocatable lis/addi. Any other R_PPC_EMB_SDA21 fails the
build loudly.
"""
import struct
import sys

R_PPC_REL24 = 10
R_PPC_EMB_SDA21 = 109
SHT_SYMTAB = 2
SHT_RELA = 4
SHN_UNDEF = 0
STB_GLOBAL = 1
STT_NOTYPE = 0

LI_R9_0 = 0x39200000
BL_0 = 0x48000001
TARGET_SYMBOL = b"mad_huff_quad_table"
TRAMPOLINE_SYMBOL = b"rwp_mad_huff_quad_table_r9"


def fail(message):
    sys.exit("patch_mad_sda: " + message)


def read_cstr(blob, offset):
    end = blob.index(b"\0", offset)
    return bytes(blob[offset:end])


def is_branch(insn):
    op = (insn >> 26) & 0x3F
    return op in (16, 18, 19)


def is_bl(insn):
    return (insn & 0xFC000003) == 0x48000001


def patch_object(path):
    data = bytearray(open(path, "rb").read())
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
        fail(f"{path}: not a 32-bit big-endian ELF")

    shoff, = struct.unpack_from(">I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from(">HHH", data, 0x2E)
    if shentsize != 40:
        fail(f"{path}: unexpected section header size {shentsize}")

    sections = []
    for i in range(shnum):
        sections.append(list(struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize)))

    symtab_idx = None
    for i, s in enumerate(sections):
        if s[1] == SHT_SYMTAB:
            symtab_idx = i
            break
    if symtab_idx is None:
        fail(f"{path}: no symbol table")

    symtab = sections[symtab_idx]
    strtab_idx = symtab[6]
    strtab = sections[strtab_idx]

    sym_off, sym_size = symtab[4], symtab[5]
    str_off, str_size = strtab[4], strtab[5]
    sym_count = sym_size // 16

    def sym_name(idx):
        name_off, = struct.unpack_from(">I", data, sym_off + idx * 16)
        return read_cstr(data, str_off + name_off)

    sda_sites = []
    for rela_idx, s in enumerate(sections):
        if s[1] != SHT_RELA:
            continue
        target_idx = s[7]
        target = sections[target_idx]
        rela_off, rela_size = s[4], s[5]
        for i in range(rela_size // 12):
            entry_off = rela_off + i * 12
            r_offset, r_info, r_addend = struct.unpack_from(">IIi", data, entry_off)
            kind = r_info & 0xFF
            if kind != R_PPC_EMB_SDA21:
                continue
            sym_idx = r_info >> 8
            name = sym_name(sym_idx)
            if name != TARGET_SYMBOL or r_addend != 0:
                fail(f"{path}: unexpected R_PPC_EMB_SDA21 to {name!r}+{r_addend} at 0x{r_offset:x}")
            insn_off = target[4] + r_offset
            insn, = struct.unpack_from(">I", data, insn_off)
            if insn != LI_R9_0:
                fail(f"{path}: expected li r9,0 (0x{LI_R9_0:08x}) at 0x{r_offset:x}, got 0x{insn:08x}")
            # Verify a straight-line bl follows soon after, proving LR is dead here.
            found_bl = False
            for step in range(1, 8):
                next_off = r_offset + step * 4
                if next_off + 4 > target[5]:
                    break
                next_insn, = struct.unpack_from(">I", data, target[4] + next_off)
                if is_bl(next_insn):
                    found_bl = True
                    break
                if is_branch(next_insn):
                    break
            if not found_bl:
                fail(f"{path}: no straight-line bl after R_PPC_EMB_SDA21 at 0x{r_offset:x}; LR safety unverified")
            sda_sites.append((entry_off, insn_off))

    if not sda_sites:
        return  # Future libmad built with -msdata=none needs no patch.
    if len(sda_sites) != 1:
        fail(f"{path}: expected 1 R_PPC_EMB_SDA21 site, found {len(sda_sites)}")

    # Append TRAMPOLINE_SYMBOL to a new copy of .strtab and .symtab at EOF so
    # no existing section moves.
    while len(data) % 4 != 0:
        data.append(0)
    new_str_off = len(data)
    new_str_name_off = str_size
    data.extend(data[str_off:str_off + str_size])
    data.extend(TRAMPOLINE_SYMBOL + b"\0")
    new_str_size = str_size + len(TRAMPOLINE_SYMBOL) + 1

    while len(data) % 4 != 0:
        data.append(0)
    new_sym_off = len(data)
    data.extend(data[sym_off:sym_off + sym_size])
    new_sym_idx = sym_count
    st_info = (STB_GLOBAL << 4) | STT_NOTYPE
    data.extend(struct.pack(">IIIBBH", new_str_name_off, 0, 0, st_info, 0, SHN_UNDEF))
    new_sym_size = sym_size + 16

    strtab[4] = new_str_off
    strtab[5] = new_str_size
    symtab[4] = new_sym_off
    symtab[5] = new_sym_size

    entry_off, insn_off = sda_sites[0]
    struct.pack_into(">I", data, insn_off, BL_0)
    r_offset, _, _ = struct.unpack_from(">IIi", data, entry_off)
    struct.pack_into(">IIi", data, entry_off, r_offset, (new_sym_idx << 8) | R_PPC_REL24, 0)

    # Write updated section headers back.
    for idx in (strtab_idx, symtab_idx):
        struct.pack_into(">IIIIIIIIII", data, shoff + idx * shentsize, *sections[idx])

    with open(path, "wb") as out:
        out.write(data)


def main():
    if len(sys.argv) != 2:
        fail("usage: patch_mad_sda.py <layer3.o>")
    patch_object(sys.argv[1])


if __name__ == "__main__":
    main()

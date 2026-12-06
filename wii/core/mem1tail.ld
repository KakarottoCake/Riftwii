/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Pins the buffers that need nothing before main, and with them the 16 MiB
 * line (wii/core/mem1tail.h says why the line must stay inside one of
 * them). Makefile.wii passes this script after rvl.ld, so the rest of the
 * layout stays libogc's; this one sets an address, and rvl.ld starts the
 * layout at 0x00003400 and 0x80003F00, so it has to come later.
 *
 * The section starts 16 KiB under 0x81000000, so however big the DOL
 * grows, the line stays 0x4000 bytes into Home's scan stack: the .bss and
 * the libraries end below 0x80FFC000, and one that grows into this
 * section now fails the link with an overlap here, instead of moving the
 * stack up until the line falls out of it. The scan stack comes first, so
 * it stays the lowest buffer however big the rest get; the music stack
 * stays after the scan stack (tools/check_mem1_line.py), and the cover
 * loader's and box-art reader's stacks, the USB drive's bounces and the
 * launch's and the d2x SD reads' bounces follow, then the crash screen's
 * fallback stack (wii/core/crash.cpp), 464 KiB in all.
 *
 * They are out of .bss, so .bss ends earlier, and the heap is told to
 * start after them: __bss_end (what wii/core/stash.cpp reads) and
 * __Arena1Lo (libogc's) are the section's end, 0x81070000, which is where
 * tools/dol_stash.py puts the start-up stash; crt0 copies that to MEM2
 * before anything else runs, and its bytes become heap. */
SECTIONS
{
    .mem1tail 0x80FFC000 (NOLOAD) :
    {
        KEEP(*(.mem1scan))
        KEEP(*(.mem1music))
        KEEP(*(.mem1covers))
        KEEP(*(.mem1boxart))
        KEEP(*(.mem1usb))
        KEEP(*(.mem1usbdisc))
        KEEP(*(.mem1di))
        KEEP(*(.mem1d2xsd))
        KEEP(*(.mem1crash))
    }

    __bss_end = ADDR(.mem1tail) + SIZEOF(.mem1tail);
    __Arena1Lo = (__bss_end + 0x1f) & ~0x1f;
}

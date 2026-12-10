/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Pins the buffers that need nothing before main, and with them the 16 MiB
 * line (wii/core/mem1tail.h says why the line must stay inside one of
 * them). Makefile.wii passes this script after rvl.ld, so the rest of the
 * layout stays libogc's; this one sets an address, and rvl.ld starts the
 * layout at 0x00003400 and 0x80003F00, so it has to come later.
 *
 * The section starts right after .bss, but never lower than 0x80FC1000
 * and never higher than 0x80FFF000: between those two the 256 KiB scan
 * stack always spans the 16 MiB line with at least 4 KiB on each side.
 * The two numbers come from that stack's size (mem1tail.h) and
 * tools/check_mem1_line.py's 4 KiB margin, and change with them. The
 * scan stack comes first, so it stays the lowest buffer however big the
 * rest get; the music stack stays after the scan stack
 * (tools/check_mem1_line.py), and the cover loader's, box-art reader's
 * and start-up input thread's stacks, the shelf's backdrop pictures and a
 * launch's low-memory copy, the USB drive's bounces and the launch's and
 * the d2x SD reads' bounces follow, then the crash screen's fallback
 * stack (wii/core/crash.cpp), followed by the launch's two USB controller
 * snapshots (wii/hooks/padhook.cpp), about 495 KiB in all.
 *
 * Until 8 Dec 2026 the section was pinned at 0x80FFC000, which kept the
 * line 0x4000 bytes into the scan stack in every build but left the room
 * between the end of .bss and 0x80FFC000 unused: 53 KiB in the release
 * build, while the test build, 51 KiB bigger, was down to 2 KiB of it.
 * Following .bss gives that room to the heap in the release build and
 * lets the test build grow 12 KiB more. A .bss that ends past
 * 0x80FFF000 still fails the link with an overlap here, instead of
 * moving the stack up until the line falls out of it.
 *
 * They are out of .bss, so .bss ends earlier, and the heap is told to
 * start after them: __bss_end (what wii/core/stash.cpp reads) and
 * __Arena1Lo (libogc's) are the section's end, which is where
 * tools/dol_stash.py puts the start-up stash; crt0 copies that to MEM2
 * before anything else runs, and its bytes become heap. */
SECTIONS
{
    /* libogc_common.ld (through rvl.ld) places .bss before this script
     * runs, so its end is known here. */
    .mem1tail MAX(0x80FC1000, MIN(0x80FFF000, ALIGN(ADDR(.bss) + SIZEOF(.bss), 32))) (NOLOAD) :
    {
        KEEP(*(.mem1scan))
        KEEP(*(.mem1music))
        KEEP(*(.mem1covers))
        KEEP(*(.mem1boxart))
        KEEP(*(.mem1startup))
        KEEP(*(.mem1backdrop))
        KEEP(*(.mem1starter))
        KEEP(*(.mem1usb))
        KEEP(*(.mem1usbdisc))
        KEEP(*(.mem1di))
        KEEP(*(.mem1d2xsd))
        KEEP(*(.mem1crash))
        KEEP(*(.mem1pads))
        /* The catalog size need not be a cache-line multiple. The startup
         * stash and the heap that follows still require aligned addresses. */
        . = ALIGN(32);
    }

    __bss_end = ADDR(.mem1tail) + SIZEOF(.mem1tail);
    __Arena1Lo = (__bss_end + 0x1f) & ~0x1f;
}

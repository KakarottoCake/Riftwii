/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Pins the buffers that need nothing before main, and with them the 16 MiB
 * line (wii/core/mem1tail.h says why the line must stay inside one of
 * them). Makefile.wii passes this script after rvl.ld, so the rest of the
 * layout stays libogc's; this one sets an address, and rvl.ld starts the
 * layout at 0x00003400 and 0x80003F00, so it has to come later.
 *
 * There are two sections:
 *
 * - .mem1blank, the blank buffers (__riftwii_blank_start to
 *   __riftwii_blank_end):
 *   thread stacks, read bounces, the shelf's backdrop pictures, a launch's
 *   low-memory copy, the menu's GX FIFO and the crash screen's fallback
 *   stack, about 740 KiB.
 *   Each is written before it is read, and only once main runs, so the DSP
 *   code libogc's start-up leaves at 0x81000000 can land in any of them.
 *   The line may fall anywhere in this part, at least 4 KiB from either
 *   end (tools/check_mem1_line.py).
 * - .mem1late, right after it: buffers that do need to start zeroed, the
 *   launch's two USB controller snapshots (wii/hooks/padhook.cpp) and the
 *   zero-filled sections of the libraries Makefile.wii links from renamed
 *   copies (.latebss: the Bluetooth stack's packet pools, about 290 KiB).
 *   crt0 clears everything from .sbss to __bss_end before anything runs,
 *   these sections included, so they start zeroed as they did in .bss, and
 *   the line is never in them.
 *
 * .mem1blank starts right after .bss, but never higher than 0x80FFF000
 * nor lower than 0x81001000 less its own size: between those two it
 * always spans the line with at least 4 KiB on each side, whatever buffers
 * join it or leave. A .bss that ends past 0x80FFF000 fails the link with
 * an overlap here, instead of moving the blank buffers up until the line
 * falls out of them. A .bss that ends below the low one leaves a gap that
 * nothing uses, which the build reports.
 *
 * Until 10 Dec 2026 the line had to be inside Home's scan stack, which
 * came first, so the section could start at most 252 KiB below the line,
 * and the libraries' buffers stayed in .bss, under it: the release build
 * had 55 KiB of room left there and the test build 2 KiB. From 5 to 8 Dec
 * 2026 the section was pinned at 0x80FFC000.
 *
 * __bss_end (what wii/core/stash.cpp reads) and __Arena1Lo (libogc's)
 * are the section's end, which is where tools/dol_stash.py puts the
 * start-up stash; crt0 copies that to MEM2 before anything else runs, and
 * its bytes become heap. */
SECTIONS
{
    /* libogc_common.ld (through rvl.ld) places .bss before this script
     * runs, so its end is known here; the blank buffers' total size
     * doesn't depend on where they go, so ld can place the section from
     * its own size. */
    .mem1blank MAX(0x81001000 - SIZEOF(.mem1blank), MIN(0x80FFF000, ALIGN(ADDR(.bss) + SIZEOF(.bss), 32))) (NOLOAD) :
    {
        __riftwii_blank_start = .;
        KEEP(*(.mem1scan))
        KEEP(*(.mem1music))
        KEEP(*(.mem1covers))
        KEEP(*(.mem1boxart))
        KEEP(*(.mem1startup))
        KEEP(*(.mem1backdrop))
        KEEP(*(.mem1starter))
        KEEP(*(.mem1gxfifo))
        KEEP(*(.mem1usb))
        KEEP(*(.mem1usbdisc))
        KEEP(*(.mem1di))
        KEEP(*(.mem1d2xsd))
        KEEP(*(.mem1crash))
        __riftwii_blank_end = .;
    }

    .mem1late ALIGN(32) (NOLOAD) :
    {
        KEEP(*(.mem1pads))
        . = ALIGN(32);
        *(.latebss .latebss.*)
        /* The catalog size need not be a cache-line multiple. The startup
         * stash and the heap that follows still require aligned addresses. */
        . = ALIGN(32);
    }

    __bss_end = ADDR(.mem1late) + SIZEOF(.mem1late);
    __Arena1Lo = (__bss_end + 0x1f) & ~0x1f;
}

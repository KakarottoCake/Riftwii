/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Resident, screenshot, virtual SD, crash, Wii Remote log and Wii netplay
 * blobs all start with their header and trampolines. Each keeps its state
 * in its context, leaving .rodata/.data/.bss empty. The build links each
 * at two RT_BASE values and compares the bytes for position independence. */
OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc)
ENTRY(_rt_blob_start)

SECTIONS
{
    . = RT_BASE;
    .text : {
        KEEP(*(.text.rt_entry))
        *(.text .text.*)
        . = ALIGN(32);
        /* What a launch can leave out (the crash blob's freeze watch). */
        _rt_tail_start = .;
        KEEP(*(.rt_tail.entry))
        *(.rt_tail)
        . = ALIGN(32);
        _rt_blob_end = .;
    }
    .rodata : { *(.rodata .rodata.* .sdata2 .sbss2) }
    .data : { *(.data .data.* .sdata .sdata.*) }
    .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note.*) *(.gnu.attributes) }
}

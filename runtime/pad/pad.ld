/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The GameCube adapter blob: header and trampolines first, then the C
 * code. Position independent: linked at two RT_BASE
 * values and compared; .rodata/.data/.bss must stay empty. */
OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc)
ENTRY(_pad_blob_start)

SECTIONS
{
    . = RT_BASE;
    .text : {
        KEEP(*(.text.pad_entry))
        *(EXCLUDE_FILE(*rtnative.o) .text EXCLUDE_FILE(*rtnative.o) .text.*)
        /* The Wii's own ports' code last (the stand-in builds'), so a copy
         * where it can't run can end before it (rt_pad_standin_header). */
        . = ALIGN(32);
        _pad_native_start = .;
        *(.native .native.*)
        *rtnative.o(.text .text.*)
        . = ALIGN(32);
        _pad_blob_end = .;
    }
    .rodata : { *(.rodata .rodata.* .sdata2 .sbss2) }
    .data : { *(.data .data.* .sdata .sdata.*) }
    .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note.*) *(.gnu.attributes) }
}

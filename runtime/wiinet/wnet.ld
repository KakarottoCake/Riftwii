/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Linker script for the Wii netplay in-game blob: PIC, zero .rodata/.data/.bss. */
OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc)
ENTRY(_wnet_blob_start)

SECTIONS
{
    . = RT_BASE;
    .text : {
        KEEP(*(.text.wnet_entry))
        *(.text .text.*)
        . = ALIGN(32);
        _wnet_blob_end = .;
    }
    .rodata : { *(.rodata .rodata.* .sdata2 .sbss2) }
    .data : { *(.data .data.* .sdata .sdata.*) }
    .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note.*) *(.gnu.attributes) }
}

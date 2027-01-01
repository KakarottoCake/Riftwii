/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The SMB signing blob (runtime/rtsign.h): its header first, then the C
 * code. Position independent: linked at two RT_BASE values and compared;
 * .rodata/.data/.bss must stay empty. */
OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc)
ENTRY(_sign_blob_start)

SECTIONS
{
    . = RT_BASE;
    .text : {
        KEEP(*(.text.sign_entry))
        KEEP(*(.text.rtsign_hook))
        *(.text .text.*)
        . = ALIGN(32);
        _sign_blob_end = .;
    }
    .rodata : { *(.rodata .rodata.* .sdata2 .sbss2) }
    .data : { *(.data .data.* .sdata .sdata.*) }
    .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note.*) *(.gnu.attributes) }
}

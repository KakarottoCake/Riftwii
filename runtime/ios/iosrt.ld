/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* RiftWii's program in IOS (iosrt.h). The build passes the numbers of iosrt.h
 * that are needed here. */
OUTPUT_ARCH(arm)
ENTRY(_start)
SECTIONS {
    . = IOSRT_ADDRESS;
    _start = .;
    .text : {
        KEEP(*(.start))
        . = ALIGN(IOSRT_CONFIG_AT);
        KEEP(*(.config))
        . = ALIGN(4);
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(32);
    }
    __file_bytes = . - IOSRT_ADDRESS;
    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) *(.ARM.attributes) }
    /* Nothing has a value in the file that the program changes: IOS clears what
     * is not in it. */
    .data : { *(.data .data.*) }
    ASSERT(SIZEOF(.data) == 0, "the program's memory starts empty")
    .bss (NOLOAD) : { *(.bss .bss.* COMMON) . = ALIGN(32); }
    __stack_top = IOSRT_ADDRESS + IOSRT_MEMORY_BYTES;
    ASSERT(iosrt_config == IOSRT_ADDRESS + IOSRT_CONFIG_AT, "the loader's part is not in its place")
    ASSERT(. <= __stack_top - IOSRT_STACK_BYTES, "the program does not fit in its memory")
}

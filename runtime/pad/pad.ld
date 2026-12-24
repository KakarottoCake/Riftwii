/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The GameCube adapter blob: header and trampolines first, then the C
 * code. Position independent: linked at two RT_BASE
 * values and compared; .rodata/.data/.bss must stay empty.
 *
 * After the core come the droppable segments (tools/pad_segments.py), in
 * this order, each 32-byte aligned: WPADGetInfoAsync's answer (.seg.info),
 * WPADRead's (.seg.wread), KPADGetUnifiedWpadStatus's (.seg.unified),
 * the Wii's own ports' code (.seg.native:
 * rtnative.o, outside LTO, comes with its .text renamed so, Makefile.runtime)
 * and the gesture player (.seg.gesture, runtime/rtshape.c).
 * A launch leaves out the ones the
 * game can't use and closes the copy up (padseg.cpp). The tool links again
 * with PAD_GAP0..PAD_GAP5 bytes inserted at the six segment boundaries:
 * the words that move with a gap are the references across it, which the
 * close-up corrects. Nothing else may differ. */
OUTPUT_FORMAT("elf32-powerpc")
OUTPUT_ARCH(powerpc)
ENTRY(_pad_blob_start)

SECTIONS
{
    . = RT_BASE;
    .text : {
        KEEP(*(.text.pad_entry))
        *(.text .text.*)
        . = ALIGN(32);
        . += DEFINED(PAD_GAP0) ? PAD_GAP0 : 0;
        _pad_seg_info_start = .;
        *(.seg.info .seg.info.*)
        . = ALIGN(32);
        _pad_seg_info_end = .;
        . += DEFINED(PAD_GAP1) ? PAD_GAP1 : 0;
        _pad_seg_wread_start = .;
        *(.seg.wread .seg.wread.*)
        . = ALIGN(32);
        _pad_seg_wread_end = .;
        . += DEFINED(PAD_GAP2) ? PAD_GAP2 : 0;
        _pad_seg_unified_start = .;
        *(.seg.unified .seg.unified.*)
        . = ALIGN(32);
        _pad_seg_unified_end = .;
        . += DEFINED(PAD_GAP3) ? PAD_GAP3 : 0;
        _pad_seg_native_start = .;
        _pad_native_start = .;
        *(.seg.native .seg.native.*)
        . = ALIGN(32);
        _pad_seg_native_end = .;
        . += DEFINED(PAD_GAP4) ? PAD_GAP4 : 0;
        _pad_seg_gesture_start = .;
        *(.seg.gesture .seg.gesture.*)
        . = ALIGN(32);
        _pad_seg_gesture_end = .;
        . += DEFINED(PAD_GAP5) ? PAD_GAP5 : 0;
        _pad_blob_end = .;
    }
    .rodata : { *(.rodata .rodata.* .sdata2 .sbss2) }
    .data : { *(.data .data.* .sdata .sdata.*) }
    .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) }
    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note.*) *(.gnu.attributes) }
}

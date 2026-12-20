# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# A collection can replace its entire executable, including the code
# which sets up the TV. The loader jumps here with the new entry in ctr.
# At 0x80001000 we survive that replacement. No heap or game functions.
# The table after the code has one column per executable. Each row holds
# five addresses, the required original word and its replacement. A low
# memory destination stands for a relative branch, see gxpatches.cpp.

    .section .rodata.videoswitch, "a"
    .balign 4
    .globl riftwii_videoswitch
    .globl riftwii_videoswitch_end
riftwii_videoswitch:
    b       start
    .long   0               # address just past the last row
start:
    stwu    1, -0x90(1)
    stw     0, 8(1)
    mfcr    0
    stw     0, 12(1)
    stmw    3, 16(1)
    lis     12, 0x8000
    ori     12, 12, 0x1000
    lwz     11, 4(12)
    addi    10, 12, riftwii_videoswitch_end-riftwii_videoswitch

    # Check the intermediate disc loader first. After we redirect its
    # jump it no longer matches, so the second pass finds the new game.
    li      9, 16           # last column, the disc loader
column:
    mr      8, 10
    li      7, 0            # first pass only checks
row:
    lwzx    6, 8, 9
    cmpwi   6, 0
    beq     next
    lwz     5, 20(8)
    cmpwi   7, 0
    bne     patch
    lwz     4, 0(6)
    cmplw   4, 5
    beq     next
    addi    9, 9, -4
    cmpwi   9, 0
    bge     column
    b       done

patch:
    lwz     4, 24(8)
    cmplw   4, 5
    beq     next
    srwi    3, 4, 16
    cmplwi  3, 0x8000
    bne     store
    subf    4, 6, 4
    rlwinm  4, 4, 0, 6, 29
    oris    4, 4, 0x4800
store:
    stw     4, 0(6)
    dcbst   0, 6
    sync
    icbi    0, 6
next:
    addi    8, 8, 28
    cmplw   8, 11
    blt     row
    cmpwi   7, 0
    bne     done
    li      7, 1
    mr      8, 10
    b       row

done:
    sync
    isync
    lmw     3, 16(1)
    lwz     0, 12(1)
    mtcr    0
    lwz     0, 8(1)
    addi    1, 1, 0x90
    bctr
riftwii_videoswitch_end:

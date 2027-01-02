/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Relative branches keep the callable routines independent of their MEM2 base. */
    .section .text.rt_entry, "ax", @progbits
    .globl _rt_blob_start
_rt_blob_start:
    .long 0x52575354, 1, _rt_blob_end - _rt_blob_start
    b state_idle
    b state_pad
    b state_reply
    b state_submit
    b state_write
/* r12 is the counter stub, r11 its incremented count. Only the idle
 * entry saves the entire register set. The reply reader consumes the register just once. */
state_idle:
    stw 11,-28(12)
    /* The bridge cannot sample MMIO. Publish the playing buffer for
     * the test without consuming either sound mailbox. */
    lis 10,0xcc00
    lhz 11,0x5030(10)
    sth 11,396(12)
    lhz 11,0x5032(10)
    sth 11,398(12)
    lhz 11,0x5036(10)
    sth 11,400(12)
    lwz 11,-12(12)
    cmpwi 11,0
    beq state_resume
    lwz 11,412(12)
    cmpwi 11,0
    beq state_resume
    /* The last 4 KiB of work holds the card request followed by
     * registers. The separate stack ends below the transfer buffer. */
    addi 11,11,1024
    stmw 0,0(11)
    mflr 0
    stw 0,128(11)
    mfcr 0
    stw 0,132(11)
    mfxer 0
    stw 0,136(11)
    mfmsr 0
    stw 0,140(11)
    ori 0,0,0x2000
    mtmsr 0
    isync
    /* The second half of each register goes through GQR0: plain floats
     * there, whatever format the game left, or they would be rounded.
     * The game gets its own back, as not every way out restores it. */
    .irp n,0,1,2,3,4,5,6,7
    mfspr 0,912+\n
    stw 0,700+4*\n(11)
    .endr
    li 0,0
    mtspr 912,0
    isync
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    stfd \n,160+8*\n(11)
    psq_st \n,416+8*\n(11),0,0
    .endr
    lwz 0,700(11)
    mtspr 912,0
    isync
    mffs 0
    stfd 0,144(11)
    lfd 0,160(11)
    lwz 0,140(11)
    mtmsr 0
    isync
    li 0,0
    stw 0,756(11)
    mr 31,11
    addi 1,11,-1024
    addis 1,1,-2
    addi 1,1,28672
    stwu 1,-32(1)
    addi 3,12,-32
    bl rtstate_poll
    mr 11,31
    lwz 0,756(11)
    cmpwi 0,0
    beq 1f
    /* Restore paired singles before the doubles, as in the idle test. */
    lwz 0,140(11)
    ori 0,0,0x2000
    mtmsr 0
    isync
    li 0,0
    mtspr 912,0
    isync
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    psq_l \n,416+8*\n(11),0,0
    .endr
    .irp n,0,1,2,3,4,5,6,7
    lwz 0,700+4*\n(11)
    mtspr 912+\n,0
    .endr
    isync
    lfd 0,144(11)
    mtfsf 0xff,0
    .irp n,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    lfd \n,160+8*\n(11)
    .endr
    lwz 0,140(11)
    mtmsr 0
    isync
    li 0,0
    mttbl 0
    lwz 0,740(11)
    mttbu 0
    lwz 0,744(11)
    mttbl 0
    lwz 0,748(11)
    mtdec 0
    lmw 12,48(11)
    .irp n,2,3,4,5,6,7,8,9,10
    lwz \n,4*\n(11)
    .endr
1:  lwz 0,128(11)
    mtlr 0
    lwz 0,132(11)
    mtcr 0
    lwz 0,136(11)
    mtxer 0
    lwz 1,4(11)
    lwz 12,48(11)
    lwz 31,124(11)
state_resume:
    addi 12,12,12
    mtctr 12
    bctr

/* Run the original KPAD read first. Its caller still owns the output
 * array, and the original channel and count survive on this stack. */
state_pad:
    stw 11,-56(12)
    stwu 1,-48(1)
    mflr 0
    stw 0,52(1)
    stw 3,16(1)
    stw 4,20(1)
    stw 5,24(1)
    stw 12,28(1)
    addi 12,12,12
    mtctr 12
    bctrl
    stw 3,32(1)
    mr 6,3
    lwz 7,24(1)
    lwz 5,20(1)
    lwz 4,16(1)
    lwz 3,28(1)
    addi 3,3,-64
    bl rtstate_pad
    lwz 3,32(1)
    lwz 0,52(1)
    mtlr 0
    addi 1,1,48
    blr

state_submit:
    stw 11,-112(12)
    /* A bounded table of pending request addresses. Mask interrupts
     * during insertion so a completion cannot race the search. An
     * interrupt before that can give the floating-point registers to
     * another thread: give up their permission (0x2000) in the copy put
     * back below too, as rt_interrupts_off in rtppc.h does. */
    mfmsr 10
    rlwinm 10,10,0,19,17
    rlwinm 9,10,0,17,15
    mtmsr 9
    isync
    addi 9,12,32
    li 11,64
    mtctr 11
1:  lwz 11,0(9)
    cmpwi 11,0
    beq 2f
    addi 9,9,4
    bdnz 1b
    li 11,1
    stw 11,288(12)
    b 3f
2:  stw 3,0(9)
3:  mtmsr 10
    isync
    b state_resume

state_reply:
    stw 11,-84(12)
    cmpwi 3,2
    bne state_resume
    lis 11,0xcd00
    lwz 3,8(11)
    lwz 11,360(12)
    cmpwi 11,0
    beq 3f
    mr 3,11
    li 11,0
    stw 11,360(12)
3:  stwu 1,-32(1)
    mflr 0
    stw 0,36(1)
    stw 12,8(1)
    addi 4,12,-96
    bl rtstate_answer
    lwz 12,8(1)
    lwz 0,36(1)
    mtlr 0
    addi 1,1,32
    oris 10,3,0x8000
    addi 9,12,64
    li 11,64
    mtctr 11
1:  lwz 11,0(9)
    cmpw 11,10
    beq 2f
    addi 9,9,4
    bdnz 1b
    blr
2:  li 11,0
    stw 11,0(9)
    blr

/* Only register zero hands a block to IOS. The other registers are
 * acknowledgements and interrupt controls. */
state_write:
    cmpwi 3,0
    bne 1f
    stwu 1,-32(1)
    mflr 0
    stw 0,36(1)
    addi 3,12,-508
    bl rtstate_send
    mr 4,3
    li 3,0
    lwz 0,36(1)
    mtlr 0
    addi 1,1,32
1:  slwi 0,3,2
    lis 3,0xcd00
    stwx 4,3,0
    blr

/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-FileCopyrightText: 2017 Alex Chadwick (wup-028-bslug) <https://github.com/Chadderz121/wup-028-bslug> */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The GameCube adapter blob's header and trampolines (pad_hook.h). */
    .section .text.pad_entry, "ax", @progbits
    .globl _pad_blob_start
_pad_blob_start:
    .long 0x52575044, 7, _pad_blob_end - _pad_blob_start, pad_context_data - _pad_blob_start
    .long pad_hook_read - _pad_blob_start, pad_replay_read - _pad_blob_start, pad_continue_read - _pad_blob_start
    .long pad_hook_motor - _pad_blob_start, pad_replay_motor - _pad_blob_start, pad_continue_motor - _pad_blob_start
    .long pad_complete - _pad_blob_start
    .long pad_hook_submit - _pad_blob_start, pad_replay_submit - _pad_blob_start, pad_continue_submit - _pad_blob_start
    .long pad_hook_sleep - _pad_blob_start, pad_replay_sleep - _pad_blob_start, pad_continue_sleep - _pad_blob_start
    .long pad_hook_suspend - _pad_blob_start, pad_replay_suspend - _pad_blob_start, pad_continue_suspend - _pad_blob_start
#ifndef GCAD_PADS_ONLY
    .long pad_hook_restart - _pad_blob_start, pad_replay_restart - _pad_blob_start, pad_continue_restart - _pad_blob_start
#else
    .long 0, 0, 0
#endif
    .long pad_hook_si_probe - _pad_blob_start, pad_replay_si_probe - _pad_blob_start, pad_continue_si_probe - _pad_blob_start
#ifndef RT_PAD_NO_HOME
    .long pad_hook_kpad - _pad_blob_start, pad_replay_kpad - _pad_blob_start, pad_continue_kpad - _pad_blob_start
    .long pad_hook_probe - _pad_blob_start, pad_replay_probe - _pad_blob_start, pad_continue_probe - _pad_blob_start
    .long pad_hook_menu - _pad_blob_start, pad_replay_menu - _pad_blob_start, pad_continue_menu - _pad_blob_start
    .long pad_hook_select - _pad_blob_start, pad_replay_select - _pad_blob_start, pad_continue_select - _pad_blob_start
    .long pad_hook_unified - _pad_blob_start, pad_replay_unified - _pad_blob_start, pad_continue_unified - _pad_blob_start
#ifdef RT_PAD_STANDIN
    /* The stand-in builds' own header after it (rt_pad_standin_header). */
    .long pad_hook_info - _pad_blob_start, pad_replay_info - _pad_blob_start, pad_continue_info - _pad_blob_start
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
    /* The stand-in below KPAD (the Wii Remote forms, the pointing one too:
     * CodeRabbit, fork #24): WPADRead's and WPADSetDataFormat's. The
     * Classic Controller form has none (zeros). */
    .long pad_hook_wread - _pad_blob_start, pad_replay_wread - _pad_blob_start, pad_continue_wread - _pad_blob_start
    .long pad_hook_format - _pad_blob_start, pad_replay_format - _pad_blob_start, pad_continue_format - _pad_blob_start
#elif defined(RT_PAD_FORM_GAMECUBE)
    /* Classic Controllers as GameCube controllers (#658): WPADRead's own
     * (no report larger than the game's format, pad_classic_wread) and
     * WPADSetDataFormat's (a Classic Controller's data asked for). */
    .long pad_hook_wread - _pad_blob_start, pad_replay_wread - _pad_blob_start, pad_continue_wread - _pad_blob_start
    .long pad_hook_format - _pad_blob_start, pad_replay_format - _pad_blob_start, pad_continue_format - _pad_blob_start
#else
    .long 0, 0, 0, 0, 0, 0
#endif
#ifndef RT_PAD_FORM_GAMECUBE
    /* WPADControlMotor's (the stand-in's rumble, #658); none in the
     * GameCube controller choice's builds (zeros). */
    .long pad_hook_wmotor - _pad_blob_start, pad_replay_wmotor - _pad_blob_start, pad_continue_wmotor - _pad_blob_start
#else
    .long 0, 0, 0
#endif
    /* Where the Wii's own ports' code starts (rt_pad_standin_header.native_from). */
    .long _pad_native_start - _pad_blob_start
#endif
#endif
    /* Without the HOME Menu (RT_PAD_NO_HOME) the header ends before its
     * hooks, and the blob is as it was before it but for SIProbe's hook
     * (padhook.cpp reads the HOME Menu's only from the blob with them). */

/* u32 PADRead(PADStatus status[4]): the original first, through the
 * replay slot (which returns here), then pad_on_read(ctx, status, its
 * result) fills the ports the game has no pad on and returns the motor
 * bits. Frame: 0 back chain, 8 status. */
    .globl pad_hook_read
pad_hook_read:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    bl pad_replay_read
    mr 5, 3
    lwz 4, 0x08(1)
    bl 1f
1:  mflr 3
    addi 3, 3, pad_context_data - 1b
    bl pad_on_read
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr

/* void PADControlMotor(s32 chan, u32 command): the original, then
 * pad_on_motor(ctx, chan, command). Frame: 8 chan, 12 command. */
    .globl pad_hook_motor
pad_hook_motor:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    bl pad_replay_motor
    lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    bl 2f
2:  mflr 3
    addi 3, 3, pad_context_data - 2b
    bl pad_on_motor
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr

/* The SDK's IPC callback: r3 result, r4 user data (the driver's tag).
 * pad_on_complete(ctx, result, tag); returns 0. */
    .globl pad_complete
pad_complete:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    mr 5, 4
    mr 4, 3
    bl 3f
3:  mflr 3
    addi 3, 3, pad_context_data - 3b
    bl pad_on_complete
    li 3, 0
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr

/* The SDK's IPC submit routine (request block, callback): every IOS
 * request the game makes passes here. pad_on_submit(ctx, block) notes
 * save activity, then the routine itself runs from its first word, as
 * if called directly. Frame: 8 block, 12 callback. */
    .globl pad_hook_submit
pad_hook_submit:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    mr 4, 3
    bl 4f
4:  mflr 3
    addi 3, 3, pad_context_data - 4b
    bl pad_on_submit
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    b pad_replay_submit

/* OSSleepThread(queue): pad_on_sleep(ctx) returns the game's
 * OSReturnToMenu when the way back was asked for and this sleep may
 * leave (the main thread's, or the pad-reading thread's after the
 * fallback wait), else 0. With an address, interrupts go on (as the HOME Menu's
 * Wii Menu button has them) and OSReturnToMenu takes over, never to
 * return; otherwise OSSleepThread runs from its first word, as if called
 * directly. Frame: 8 queue. */
    .globl pad_hook_sleep
pad_hook_sleep:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    bl 5f
5:  mflr 3
    addi 3, 3, pad_context_data - 5b
    bl pad_on_sleep
    mr 12, 3
    lwz 3, 0x08(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    cmpwi 12, 0
    beq pad_replay_sleep
    mfmsr 11
    ori 11, 11, 0x8000
    mtmsr 11
    mtctr 12
    bctr

/* OSSuspendThread(thread): pad_on_suspend(ctx, thread) returns the game's
 * OSReturnToMenu when the way back was asked for and this is the running
 * thread suspending itself, at a moment pad_on_sleep would leave from,
 * else 0. Then as pad_hook_sleep: OSReturnToMenu with interrupts on, or
 * OSSuspendThread from its first word. Frame: 8 thread. */
    .globl pad_hook_suspend
pad_hook_suspend:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    mr 4, 3
    bl 6f
6:  mflr 3
    addi 3, 3, pad_context_data - 6b
    bl pad_on_suspend
    mr 12, 3
    lwz 3, 0x08(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    cmpwi 12, 0
    beq pad_replay_suspend
    mfmsr 11
    ori 11, 11, 0x8000
    mtmsr 11
    mtctr 12
    bctr

#ifndef GCAD_PADS_ONLY
/* OSRestart(resetCode), the game's own Reset (#458): pad_on_restart(ctx)
 * returns the game's OSReturnToMenu once the launch request is on the card,
 * else 0. With an address, interrupts go on (as the HOME Menu's Reset has
 * them) and OSReturnToMenu takes over, never to return; otherwise
 * OSRestart runs from its first word, as if called directly. Frame: 8
 * resetCode. */
    .globl pad_hook_restart
pad_hook_restart:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    bl 7f
7:  mflr 3
    addi 3, 3, pad_context_data - 7b
    bl pad_on_restart
    mr 12, 3
    lwz 3, 0x08(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    cmpwi 12, 0
    beq pad_replay_restart
    mfmsr 11
    ori 11, 11, 0x8000
    mtmsr 11
    mtctr 12
    bctr
#endif

/* u32 SIProbe(s32 chan): the original through its replay slot, then
 * pad_on_si_probe(ctx, chan, type) gives the game its answer: a port the
 * adapter or a USB pad fills answers as a GameCube controller (#510,
 * rtsiprobe.h). Frame: 8 chan. */
    .globl pad_hook_si_probe
pad_hook_si_probe:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    bl pad_replay_si_probe
    mr 5, 3
    lwz 4, 0x08(1)
    bl 7f
7:  mflr 3
    addi 3, 3, pad_context_data - 7b
    bl pad_on_si_probe
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr

#ifndef RT_PAD_NO_HOME
/* s32 KPADReadEx(chan, status[], count, &error) (the 2007 read takes
 * three): the original first, then pad_on_kpad(ctx, chan, status, its
 * result, error) puts the stand-in's status in and returns the count; in
 * the stand-in builds also the count the caller asked for, so a read with
 * room for none gets none. In the stand-in builds, pad_on_kpad_enter(ctx)
 * is asked first: with the game's OSReturnToMenu (the way back, where no
 * sleep leaves), interrupts go on and OSReturnToMenu takes over, never to
 * return, as from pad_hook_sleep. Frame: 8 chan, 12 status, 16 error, 20
 * count. */
    .globl pad_hook_kpad
pad_hook_kpad:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 6, 0x10(1)
#ifdef RT_PAD_STANDIN
    stw 5, 0x14(1)
    bl 17f
17: mflr 3
    addi 3, 3, pad_context_data - 17b
    bl pad_on_kpad_enter
    cmpwi 3, 0
    bne 18f
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 5, 0x14(1)
    lwz 6, 0x10(1)
#endif
    bl pad_replay_kpad
    mr 6, 3
    lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    lwz 7, 0x10(1)
#ifdef RT_PAD_STANDIN
    lwz 8, 0x14(1)
#endif
    bl 7f
7:  mflr 3
    addi 3, 3, pad_context_data - 7b
    bl pad_on_kpad
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
#ifdef RT_PAD_STANDIN
18: mr 12, 3
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    mfmsr 11
    ori 11, 11, 0x8000
    mtmsr 11
    mtctr 12
    bctr
#endif

/* s32 WPADProbe(chan, &type): the original first, then pad_on_probe(ctx,
 * chan, type, its result) answers for the stand-in's channel. Frame: 8
 * chan, 12 type. */
    .globl pad_hook_probe
pad_hook_probe:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    bl pad_replay_probe
    mr 6, 3
    lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    bl 8f
8:  mflr 3
    addi 3, 3, pad_context_data - 8b
    bl pad_on_probe
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr

/* HBMCalc(controller data), once a frame while the HOME Menu is open:
 * pad_on_menu(ctx) notes it, then HBMCalc runs from its first word. In
 * the stand-in builds pad_on_menu_result(ctx, its answer) then passes the
 * answer back (and, in a game whose HBMCalc returns the button the menu
 * ended on, notes it as HBMGetSelectBtnNum's would be); the other builds
 * tail-call it, as if called directly, so they stay as they were (only a
 * stand-in launch takes the HOME Menu in those games, JackW6809 on #651).
 * Frame: 8 r3, 12 r4. */
    .globl pad_hook_menu
pad_hook_menu:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    bl 9f
9:  mflr 3
    addi 3, 3, pad_context_data - 9b
    bl pad_on_menu
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
#ifdef RT_PAD_STANDIN
    bl pad_replay_menu
    mr 4, 3
    bl 19f
19: mflr 3
    addi 3, 3, pad_context_data - 19b
    bl pad_on_menu_result
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
#else
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    b pad_replay_menu
#endif

/* int HBMGetSelectBtnNum(void): the original first, then
 * pad_on_select(ctx, its result) notes the button the menu ends on and
 * returns it. */
    .globl pad_hook_select
pad_hook_select:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    bl pad_replay_select
    mr 4, 3
    bl 10f
10: mflr 3
    addi 3, 3, pad_context_data - 10b
    bl pad_on_select
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr

/* void KPADGetUnifiedWpadStatus(chan, status[], count): the original
 * first, then pad_on_unified(ctx, chan, status, count) puts the
 * stand-in's raw status in. Frame: 8 chan, 12 status, 16 count. In the
 * stand-in builds it is a droppable segment (.seg.unified, pad.ld): a
 * later KPAD's function that few games have. */
#ifdef RT_PAD_STANDIN
    .section .seg.unified, "ax", @progbits
#endif
    .globl pad_hook_unified
pad_hook_unified:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 5, 0x10(1)
    bl pad_replay_unified
    lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    lwz 6, 0x10(1)
#ifdef RT_PAD_STANDIN
    bl pad_context_of
#else
    bl 11f
11: mflr 3
    addi 3, 3, pad_context_data - 11b
#endif
    bl pad_on_unified
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
#ifdef RT_PAD_STANDIN
    .section .text.pad_entry, "ax", @progbits
#endif

#ifdef RT_PAD_STANDIN
/* s32 WPADGetInfoAsync(chan, info, callback), in the 2006 KPAD games: the
 * original first, then pad_on_info(ctx, chan, info, callback, its result)
 * answers for the stand-in's channel. A blocking WPADGetInfo(chan, info)
 * with the request built in is asked about first: pad_info_first(ctx, chan)
 * nonzero is its answer and the original never runs (it would sleep).
 * Frame: 8 chan, 12 info, 16 callback. */
    .section .seg.info, "ax", @progbits
    .globl pad_hook_info
pad_hook_info:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 5, 0x10(1)
    mr 4, 3
    bl pad_context_of
    bl pad_info_first
    cmpwi 3, 0
    bne 16f
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 5, 0x10(1)
    bl pad_replay_info
    mr 7, 3
    lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    lwz 6, 0x10(1)
    bl pad_context_of
    bl pad_on_info
16: lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
    .section .text.pad_entry, "ax", @progbits

#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
/* void WPADRead(chan, status), for a game that reads WPAD itself:
 * pad_wread_format(ctx, chan) takes the format the game's buffer is sized
 * for before anything else runs, then the original, then
 * pad_on_wpad_read(ctx, chan, status, that format) puts the stand-in's
 * report there. On a channel a Classic Controller plays from,
 * pad_classic_keeps_read(ctx, chan, status, that format) has the original
 * left out (its report is larger than the one the game asked for, #658);
 * elsewhere it runs the original itself into RiftWii's buffer, within the
 * size of that format and the game's (CodeRabbit on #670 and #680), except
 * for a later device's format.
 * Frame: 8 chan, 12 status, 16 the format (this call's own, so reads on
 * other channels or threads don't share it). */
    .section .seg.wread, "ax", @progbits
    .globl pad_hook_wread
pad_hook_wread:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    mr 4, 3
    bl pad_context_of
    bl pad_wread_format
    stw 3, 0x10(1)
    lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    lwz 6, 0x10(1)
    bl pad_context_of
    bl pad_classic_keeps_read
    cmpwi 3, 0
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    bne 18f
    bl pad_replay_wread
18: lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    lwz 6, 0x10(1)
    bl pad_context_of
    bl pad_on_wpad_read
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
    .section .text.pad_entry, "ax", @progbits

/* s32 WPADSetDataFormat(chan, format): pad_on_format_ask(ctx, chan,
 * format) picks the format the Wii Remote gets (a Classic Controller's own
 * where one plays from that channel, #658), the original runs with it, then
 * pad_on_set_format(ctx, chan, the game's format, its result, the format
 * WPAD got) answers for the stand-in's channel. Frame: 8 chan, 12 format,
 * 16 the format WPAD got (this call's own, CodeRabbit CLI). */
    .globl pad_hook_format
pad_hook_format:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    mr 5, 4
    mr 4, 3
    bl 19f
19: mflr 3
    addi 3, 3, pad_context_data - 19b
    bl pad_on_format_ask
    stw 3, 0x10(1)
    mr 4, 3
    lwz 3, 0x08(1)
    bl pad_replay_format
    mr 6, 3
    lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    lwz 7, 0x10(1)
    bl 14f
14: mflr 3
    addi 3, 3, pad_context_data - 14b
    bl pad_on_set_format
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
#endif
#ifndef RT_PAD_FORM_GAMECUBE
/* void WPADControlMotor(chan, command), the stand-in's rumble (#658):
 * pad_on_wpad_motor(ctx, chan, command) sends it to the controller playing
 * that slot and returns 1 to leave the original out (no Wii Remote of the
 * game's own is there: the stand-in's slot, or a Classic Controller's Wii
 * Remote the game is shown nothing of), 0 to run it, from its first word
 * as if called directly. Frame: 8 chan, 12 command. */
    .globl pad_hook_wmotor
pad_hook_wmotor:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    mr 5, 4
    mr 4, 3
    bl 23f
23: mflr 3
    addi 3, 3, pad_context_data - 23b
    bl pad_on_wpad_motor
    cmpwi 3, 0
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    beq pad_replay_wmotor
    blr
#endif
#ifdef RT_PAD_FORM_GAMECUBE
/* void WPADRead(chan, status), with Classic Controllers as GameCube
 * controllers (#658): pad_classic_wread(ctx, chan, status) runs the
 * original itself (its replay slot), and hands the game no report larger
 * than the format it asked for. */
    .section .seg.wread, "ax", @progbits
    .globl pad_hook_wread
pad_hook_wread:
    stwu 1, -0x10(1)
    mflr 0
    stw 0, 0x14(1)
    mr 5, 4
    mr 4, 3
    bl pad_context_of
    bl pad_classic_wread
    lwz 0, 0x14(1)
    mtlr 0
    addi 1, 1, 0x10
    blr
    .section .text.pad_entry, "ax", @progbits

/* s32 WPADSetDataFormat(chan, format), with Classic Controllers as GameCube
 * controllers (#658): pad_on_format_ask(ctx, chan, format) picks the
 * format first (a Classic Controller's own where the game, shown a bare Wii
 * Remote, asks for a bare Wii Remote's), then the original runs with it, and its result is noted
 * with the format WPAD got (pad_classic_format_result).
 * Frame: 8 chan, 12 the format WPAD got (this call's own, CodeRabbit CLI),
 * 16 the game's own (a format it asked for itself is the game's: CodeRabbit). */
    .globl pad_hook_format
pad_hook_format:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x10(1)
    mr 5, 4
    mr 4, 3
    bl 15f
15: mflr 3
    addi 3, 3, pad_context_data - 15b
    bl pad_on_format_ask
    stw 3, 0x0C(1)
    mr 4, 3
    lwz 3, 0x08(1)
    bl pad_replay_format
    mr 5, 3
    lwz 4, 0x08(1)
    lwz 6, 0x0C(1)
    lwz 7, 0x10(1)
    bl 16f
16: mflr 3
    addi 3, 3, pad_context_data - 16b
    bl pad_classic_format_result
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
#endif
#endif

#endif

#ifdef RT_PAD_STANDIN
/* r3 = the context (pad_context_data), for a segment's trampolines:
 * linked after the core, they are too far from it for the 16-bit offset
 * the others use. The caller has saved LR; r11 is used. Only the stand-in
 * builds have segments. */
    .globl pad_context_of
pad_context_of:
    mflr 11
    bl 31f
31: mflr 3
    mtlr 11
    addi 3, 3, pad_context_data - 31b
    blr
#endif

/* Loader-filled: the hooked function's first word (and nops), then the
 * jump to its second word through r12. */
    .macro PAD_REPLAY name
    .balign 16
    .globl pad_replay_\name
pad_replay_\name:
    nop
    nop
    nop
    nop
    .globl pad_continue_\name
pad_continue_\name:
    lis 12, 0
    ori 12, 12, 0
    mtctr 12
    bctr
    .endm
    PAD_REPLAY read
    PAD_REPLAY motor
    PAD_REPLAY submit
    PAD_REPLAY sleep
    PAD_REPLAY suspend
#ifndef GCAD_PADS_ONLY
    PAD_REPLAY restart
#endif
    PAD_REPLAY si_probe
#ifndef RT_PAD_NO_HOME
    PAD_REPLAY kpad
    PAD_REPLAY probe
    PAD_REPLAY menu
    PAD_REPLAY select
    PAD_REPLAY unified
#ifdef RT_PAD_STANDIN
    PAD_REPLAY info
#if defined(RT_PAD_FORM_NUNCHUK) || defined(RT_PAD_FORM_SIDEWAYS) || defined(RT_PAD_FORM_POINTING)
    PAD_REPLAY wread
    PAD_REPLAY format
#elif defined(RT_PAD_FORM_GAMECUBE)
    PAD_REPLAY wread
    PAD_REPLAY format
#endif
#ifndef RT_PAD_FORM_GAMECUBE
    PAD_REPLAY wmotor
#endif
#endif
#endif

    .balign 32
    .globl pad_context_data
pad_context_data:
    .long 0x52575043
#ifndef RT_PAD_NO_HOME
    .fill 127, 4, 0  /* RT_PAD_CONTEXT_BYTES / 4 - 1 */
#else
    .fill 71, 4, 0  /* RT_PAD_CONTEXT_BASE_BYTES / 4 - 1 */
#endif

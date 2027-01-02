/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The GameCube disc blob's header and trampolines (gc_rt.h). Each hook
 * replaces a DVDLow* function at its first word: the game calls it with
 * its own arguments and gets 1 (the command was taken) back. */
#include "gc_layout.h"

    .section .text.gc_entry, "ax", @progbits
    .globl _gc_blob_start
_gc_blob_start:
    .long 0x52574744, 16, _gc_blob_end - _gc_blob_start, gc_context_data - _gc_blob_start
    .long front_hook_read - _gc_blob_start, front_hook_seek - _gc_blob_start
    .long front_hook_disk_id - _gc_blob_start, front_hook_inquiry - _gc_blob_start
    .long front_hook_cb_r3 - _gc_blob_start, front_hook_audio_status - _gc_blob_start
    .long front_hook_cb_r5 - _gc_blob_start, front_hook_audio_stream - _gc_blob_start
    .long gc_alarm - _gc_blob_start
    .long front_hook_ai_dma - _gc_blob_start, front_replay_ai_dma - _gc_blob_start, front_continue_ai_dma - _gc_blob_start
    .long front_hook_pad_read - _gc_blob_start, front_replay_pad_read - _gc_blob_start, front_continue_pad_read - _gc_blob_start
    .long front_hook_ar_dma - _gc_blob_start, front_replay_ar_dma - _gc_blob_start, front_continue_ar_dma - _gc_blob_start
    .long gc_trace_now - _gc_blob_start
    .long front_hook_fatal - _gc_blob_start
    .long gc_dsi_entry - _gc_blob_start
    .long gc_exi_table - _gc_blob_start
    .long front_hook_vi_configure - _gc_blob_start, front_replay_vi_configure - _gc_blob_start
    .long front_continue_vi_configure - _gc_blob_start
    .long front_hook_projection - _gc_blob_start, front_replay_projection - _gc_blob_start
    .long front_continue_projection - _gc_blob_start
    .long front_stray_entry - _gc_blob_start
    .long front_hook_load_queued - _gc_blob_start
    .long front_hook_load_alloc - _gc_blob_start
    .long front_hook_load_callbacks - _gc_blob_start, front_hook_load_callbacks_done - _gc_blob_start
    .long front_hook_pad_motor - _gc_blob_start, front_replay_pad_motor - _gc_blob_start
    .long front_continue_pad_motor - _gc_blob_start
    .long front_hook_reset_system - _gc_blob_start, front_replay_reset_system - _gc_blob_start
    .long front_continue_reset_system - _gc_blob_start
    .long front_hook_hot_reset - _gc_blob_start
    /* The word after front_di_common is 0: the DI start slots are the loader's own MEM1 piece (gc_layout.h). */
    .long gc_alarm_ogc - _gc_blob_start, front_di_common - _gc_blob_start, 0
#if GC_PROGRAMS
    .long front_hook_boot_dol - _gc_blob_start, front_replay_boot_dol - _gc_blob_start
    .long front_continue_boot_dol - _gc_blob_start
#else
    .long 0, 0, 0
#endif
    .long front_hook_stop_motor - _gc_blob_start
    .long front_hook_si_probe - _gc_blob_start, front_replay_si_probe - _gc_blob_start
    .long front_continue_si_probe - _gc_blob_start
#if GC_PROGRAMS
    .long front_hook_program - _gc_blob_start, front_replay_program - _gc_blob_start
    .long front_continue_program - _gc_blob_start, gc_program_saved - _gc_blob_start
#else
    .long 0, 0, 0, 0
#endif
    .long front_replay_fatal - _gc_blob_start, front_continue_fatal - _gc_blob_start
#if GC_TRIFORCE
    .long gc_tri_table - _gc_blob_start
#else
    .long 0
#endif
#if GC_PROGRAMS
    .long front_hook_tgc_start - _gc_blob_start, front_replay_tgc_start - _gc_blob_start
    .long front_continue_tgc_start - _gc_blob_start
#else
    .long 0, 0, 0
#endif
    .long gc_veneers - _gc_blob_start, gc_front_end - _gc_blob_start, gc_fatal_report - _gc_blob_start
#if GC_NETPLAY
    .long front_hook_net_frame - _gc_blob_start, front_replay_net_frame - _gc_blob_start, front_continue_net_frame - _gc_blob_start
    .long front_hook_net_clock - _gc_blob_start
    .long front_hook_net_tick - _gc_blob_start
    .long front_hook_net_poll - _gc_blob_start
    .long front_hook_net_push - _gc_blob_start
    .long front_hook_net_periodic_pad - _gc_blob_start
    .long front_hook_net_periodic_read - _gc_blob_start
    .long front_hook_net_periodic_push - _gc_blob_start
    .long gc_replay_net_periodic_read - _gc_blob_start
    .long gc_replay_net_periodic_push - _gc_blob_start
    .long gc_replay_net_periodic_registration - _gc_blob_start
    .long front_hook_net_periodic_queue - _gc_blob_start
    .long front_replay_net_periodic_queue - _gc_blob_start
    .long front_continue_net_periodic_queue - _gc_blob_start
    .long front_hook_net_retrace - _gc_blob_start
    .long front_hook_net_retrace2 - _gc_blob_start
#else
    .long 0, 0, 0
    .long 0
    .long 0
    .long 0
    .long 0
#endif

    .macro GC_CONTEXT reg=3
    bl .Lcontext\@
.Lcontext\@:
    mflr \reg
    addi \reg, \reg, gc_context_data - .Lcontext\@
    .endm

    .macro GC_DROP_FRAME size
    lwz 0, (\size + 4)(1)
    mtlr 0
    addi 1, 1, \size
    .endm

    .macro GC_SAVE_ARGS
    stw 3, 0x08(1)
    stw 4, 0x0c(1)
    stw 5, 0x10(1)
    stw 6, 0x14(1)
    stw 7, 0x18(1)
    stw 8, 0x1c(1)
    stw 9, 0x20(1)
    stw 10, 0x24(1)
    .endm

    .macro GC_RESTORE_ARGS
    lwz 3, 0x08(1)
    lwz 4, 0x0c(1)
    lwz 5, 0x10(1)
    lwz 6, 0x14(1)
    lwz 7, 0x18(1)
    lwz 8, 0x1c(1)
    lwz 9, 0x20(1)
    lwz 10, 0x24(1)
    .endm

/* The assembler groups the front's header and tables (0), replay slots
 * (1) and veneers (2) before the body (3). Each veneer starts as four
 * words of offsets. The loader replaces it with a jump to the body and,
 * for a replay, writes the opposite jump at the body's old replay slot.
 * SDK function entries and Luigi's replaced calls allow r12 and CTR as
 * scratch. The ELF entry already uses both, keeping its index in r0. */
    .subsection 2
gc_veneers:
    .macro GC_FRONT name, target, replay=0
    .subsection 2
front_hook_\name:
    .long \target - _gc_blob_start
    .ifnc \replay,0
    .long \replay - _gc_blob_start, front_replay_\name - _gc_blob_start, 0
    .subsection 1
front_replay_\name:
    .rept 4
    nop
    .endr
front_continue_\name:
    lis 12, 0
    ori 12, 12, 0
    mtctr 12
    bctr
    .else
    .long 0, 0, 0
    .endif
    .subsection 0
    .endm

    .irp name,read,seek,disk_id,inquiry,cb_r3,audio_status,cb_r5,audio_stream,stop_motor,hot_reset
    GC_FRONT \name, gc_hook_\name
    .endr
    .irp name,load_queued,load_alloc,load_callbacks,load_callbacks_done
    GC_FRONT \name, gc_hook_\name
    .endr
    .irp name,ai_dma,pad_read,ar_dma,fatal,vi_configure,projection,pad_motor,reset_system,si_probe
    GC_FRONT \name, gc_hook_\name, gc_replay_\name
    .endr
#if GC_PROGRAMS
    .irp name,boot_dol,program,tgc_start
    GC_FRONT \name, gc_hook_\name, gc_replay_\name
    .endr
#endif
#if GC_NETPLAY
    GC_FRONT net_frame, gc_hook_net_frame, gc_replay_net_frame
    GC_FRONT net_clock, gc_hook_net_clock
    GC_FRONT net_tick, gc_hook_net_tick
    GC_FRONT net_poll, gc_hook_net_poll
    GC_FRONT net_push, gc_hook_net_push
    GC_FRONT net_periodic_pad, gc_hook_net_periodic_pad
    GC_FRONT net_periodic_read, gc_hook_net_periodic_read
    GC_FRONT net_periodic_push, gc_hook_net_periodic_push
    GC_FRONT net_periodic_queue, gc_hook_net_periodic_queue, gc_replay_net_periodic_queue
    GC_FRONT net_retrace, gc_hook_net_retrace0
    GC_FRONT net_retrace2, gc_hook_net_retrace2
#endif

/* A libogc store is mid-function. A stray jump needs the original CTR
 * and r12 in the crash report. Save both before the far jump, leaving
 * r0 and LR (already used by the callers) untouched. Early exceptions
 * instead arrive directly via the vector's full-address rfi. */
    .irp name,di_common,stray_entry
front_\name:
    stwu 1, -16(1)
    stw 12, 8(1)
    mfctr 12
    stw 12, 12(1)
    b front_hook_\name
    GC_FRONT \name, gc_\name
    .endr
    .macro GC_RESTORE_ENTRY
    lwz 12, 12(1)
    mtctr 12
    lwz 12, 8(1)
    addi 1, 1, 16
    .endm

    .subsection 3
gc_front_end:

/* Calls `fn` with the context in r3 and the game's r3..r6 moved up one
 * register (r4..r7). Each hook is three words: the game's LR into r0, a
 * call of gc_hook_common, and fn's offset from that word, which
 * gc_hook_common reads through its LR. It builds the frame the hook used
 * to build itself (the game's LR at 0x24), calls fn through CTR and
 * returns to the game: only volatile registers (r11, r12, CTR) differ
 * from a hook of its own, and a DVDLow call clobbers them anyway. */
    .macro GC_HOOK name, fn
    .globl gc_hook_\name
gc_hook_\name:
    mflr 0
    bl gc_hook_common
    .long \fn - .
    .endm

gc_hook_common:
    stwu 1, -0x20(1)
    stw 0, 0x24(1)
    mflr 12
    lwz 11, 0(12)
    add 12, 12, 11
    mtctr 12
    mr 7, 6
    mr 6, 5
    mr 5, 4
    mr 4, 3
    GC_CONTEXT
    bctrl
    GC_DROP_FRAME 0x20
    blr

    GC_HOOK read, gc_on_read
    GC_HOOK disk_id, gc_on_disk_id
    GC_HOOK inquiry, gc_on_inquiry
    GC_HOOK audio_status, gc_on_audio_status
    GC_HOOK audio_stream, gc_on_audio_stream
    GC_HOOK load_queued, gc_on_load_queued
    GC_HOOK load_callbacks_done, gc_on_load_callbacks_done
    /* DVDLowStopMotor(cb): answered as gc_on_done does, and a two-disc
     * game's disc change starts (gc_disc.h). */
    GC_HOOK stop_motor, gc_on_stop_motor

/* __OSUnhandledException(exception, context, dsisr, dar). The SDK's
 * function first gives an exception to the handler the game set for it
 * (OSSetErrorHandler) and only halts when there is none. A floating-point
 * exception (a program exception with SRR1's 0x00100000) is one a game
 * asks for: Call of Duty: Finest Hour turns divide-by-zero exceptions on
 * and handles them (Dolphin's DivByZeroExceptions for GCO), so it goes to
 * the game's own function through the replay slot. Any other is a crash:
 * gc_on_fatal, with the game's r3..r6 moved up one register. */
    .globl gc_hook_fatal
gc_hook_fatal:
    cmpwi 3, 6
    bne 1f
    lwz 12, 0x19C(4)
    andis. 12, 12, 0x0010
    bne gc_replay_fatal
gc_fatal_report:
1:  stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    mr 7, 6
    mr 6, 5
    mr 5, 4
    mr 4, 3
    GC_CONTEXT
    bl gc_on_fatal
    GC_DROP_FRAME 0x20
    blr

    .balign 16
    .globl gc_replay_fatal
gc_replay_fatal:
    .space 16  /* loader-written jump to the MEM1 replay */

/* Luigi's Mansion's loading thread: calls of `fn` that also get its
 * request, which the thread keeps in r30 (the loader checked), after the
 * game's r3 and r4: fn(ctx, r3, r4, request). */
    .macro GC_LOAD_HOOK name, fn
    .globl gc_hook_\name
gc_hook_\name:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    mr 6, 30
    mr 5, 4
    mr 4, 3
    GC_CONTEXT
    bl \fn
    GC_DROP_FRAME 0x20
    blr
    .endm

    GC_LOAD_HOOK load_alloc, gc_on_load_alloc
    GC_LOAD_HOOK load_callbacks, gc_on_load_callbacks

/* AIInitDMA(start, length): gc_on_ai_dma(ctx, start, length) mixes the
 * disc stream into the buffer and applies the Volume boost, then the
 * original runs from the replay slot with the game's arguments. Frame: 8 start, 12 length. */
    .globl gc_hook_ai_dma
gc_hook_ai_dma:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    mr 5, 4
    mr 4, 3
    GC_CONTEXT
    bl gc_on_ai_dma
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    GC_DROP_FRAME 0x20
    b gc_replay_ai_dma

#if GC_NETPLAY
gc_hook_net_tick:
    mflr 4
    GC_CONTEXT
    mtlr 4
    b gc_net_tick

/* __DVDPushWaitingQueue(priority, block): the context goes in r5. */
gc_hook_net_push:
    mflr 0
    GC_CONTEXT 5
    mtlr 0
    b gc_net_push

/* OSSetPeriodicAlarm(alarm, start, period, handler): the real alarm keeps
 * running the game's handler in real time. Note the registration (its
 * thread and the times to resolve), then make the original call through a
 * loader-written far jump with the arguments unchanged. r3..r10 are saved
 * across the C call because the start and period are 64-bit pairs. */
gc_hook_net_periodic_pad:
    stwu 1, -0x40(1)
    mflr 0
    stw 0, 0x44(1)
    GC_SAVE_ARGS
    GC_CONTEXT
    mr 4, 9
    bl gc_net_periodic_pad
    GC_RESTORE_ARGS
    GC_DROP_FRAME 0x40
    b gc_replay_net_periodic_registration

/* Replaces the game's `bl` to the function its periodic pad handler uses
 * to read the controllers (Melee's HSD_PadRenewRawStatus, or a split
 * read helper such as Kirby Air Ride's). gc_net_periodic_read_begin
 * admits the next shared update if its agreed input is ready and says
 * whether the original call should run: always for a split read helper,
 * only after an admission when that one function also pushes the queue. */
gc_hook_net_periodic_read:
    stwu 1, -0x40(1)
    mflr 0
    stw 0, 0x44(1)
    GC_SAVE_ARGS
    GC_CONTEXT
    bl gc_net_periodic_read_begin
    cmpwi 3, 0
    beq 3f
    GC_RESTORE_ARGS
    bl gc_replay_net_periodic_read
    GC_DROP_FRAME 0x40
    blr
3:  li 3, 0
    GC_DROP_FRAME 0x40
    blr

/* Replaces the handler's `bl` to a separate raw-queue push function when
 * the pad read is another call: run the push only after an admission. */
gc_hook_net_periodic_push:
    stwu 1, -0x40(1)
    mflr 0
    stw 0, 0x44(1)
    GC_SAVE_ARGS
    GC_CONTEXT
    bl gc_net_periodic_push_allowed
    cmpwi 3, 0
    beq 5f
    GC_RESTORE_ARGS
    bl gc_replay_net_periodic_push
    GC_DROP_FRAME 0x40
    blr
5:  li 3, 0
    GC_DROP_FRAME 0x40
    blr

    .balign 16
    .globl gc_replay_net_periodic_read
gc_replay_net_periodic_read:
    .space 16
    .balign 16
    .globl gc_replay_net_periodic_push
gc_replay_net_periodic_push:
    .space 16
    .balign 16
    .globl gc_replay_net_periodic_registration
gc_replay_net_periodic_registration:
    .space 16

/* HSD_PadGetRawQueueCount: notes when the handler's queued pad sample has
 * been consumed (count 0), so the next shared update waits for the game's
 * own step instead of racing ahead of it. Returns the count unchanged.
 * The scanner matches the function's shape, not its signature: the first
 * argument registers are kept across gc_irq_off for a game whose queue
 * count function takes a pointer. */
gc_hook_net_periodic_queue:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x18(1)
    stw 4, 0x1c(1)
    /* Keep the alarm from adding a sample between the count and pacing. */
    bl gc_irq_off
    stw 3, 0x10(1)
    lwz 3, 0x18(1)
    lwz 4, 0x1c(1)
    bl gc_replay_net_periodic_queue
    mr 4, 3
    GC_CONTEXT
    bl gc_net_periodic_queue_result
    stw 3, 0x14(1)
    lwz 3, 0x10(1)
    bl gc_irq_restore
    lwz 3, 0x14(1)
    GC_DROP_FRAME 0x20
    blr

    .balign 16
    .globl gc_replay_net_periodic_queue
gc_replay_net_periodic_queue:
    .space 16

gc_hook_net_poll:
    mflr 0
    GC_CONTEXT
    mtlr 0
    b gc_net_poll

gc_hook_net_clock:
    mflr 4
    GC_CONTEXT
    mtlr 4
    b gc_net_clock

/* A game's VI retrace callback (pre or post), called from the SDK's own
 * interrupt handler in interrupt context as callback(field). The handler's
 * `mtlr r12; blrl` is replaced by a call here. gc_net_retrace returns the
 * callback to run, or 0 when this field is not this console's agreed update,
 * and leaves the callback's argument in r3: the SDK's own count (saved
 * here) until the first agreed update, the agreed update number after it. The callback
 * pointer comes from the game's small-data slot, since r12 is gone by the
 * time the veneer reaches this body. */
gc_hook_net_retrace0:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    GC_CONTEXT
    li 4, 0
    addi 5, 1, 0x08
    bl gc_net_retrace
    b gc_net_retrace_tail

gc_hook_net_retrace2:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    GC_CONTEXT
    li 4, 1
    addi 5, 1, 0x08
    bl gc_net_retrace

gc_net_retrace_tail:
    mr 12, 3
    cmpwi 12, 0
    lwz 3, 0x08(1)
    GC_DROP_FRAME 0x20
    beq 3f
    mtctr 12
    bctr
3:  blr

gc_hook_net_frame:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    GC_CONTEXT
    bl gc_net_frame
    GC_DROP_FRAME 0x20
gc_replay_net_frame:
    .space 16
#endif

/* u32 PADRead(PADStatus status[4]): the original through its replay
 * slot, then gc_on_pad_read(ctx, status, its result). */
    .globl gc_hook_pad_read
gc_hook_pad_read:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    GC_CONTEXT
    bl gc_before_pad_read
    lwz 3, 0x08(1)
    bl gc_replay_pad_read
    mr 5, 3
    lwz 4, 0x08(1)
    GC_CONTEXT
    bl gc_on_pad_read
    GC_DROP_FRAME 0x20
    blr

    .balign 16
    .globl gc_replay_pad_read
gc_replay_pad_read:
    .space 16  /* loader-written jump to the MEM1 replay */

/* void PADControlMotor(s32 chan, u32 command): the original through its
 * replay slot (the pad of a GameCube controller there takes it), then
 * gc_on_pad_motor(ctx, chan, command) for a Wii Remote on that port.
 * Frame: 8 chan, 12 command. */
    .globl gc_hook_pad_motor
gc_hook_pad_motor:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
#if GC_NETPLAY
    mr 4, 3
    GC_CONTEXT
    bl gc_pad_motor_port
    cmplwi 3, 4
    bge 6f          /* another console's player */
    stw 3, 0x08(1)
    lwz 4, 0x0C(1)
#endif
    bl gc_replay_pad_motor
    lwz 4, 0x08(1)
    lwz 5, 0x0C(1)
    GC_CONTEXT
    bl gc_on_pad_motor
6:  GC_DROP_FRAME 0x20
    blr

    .balign 16
    .globl gc_replay_pad_motor
gc_replay_pad_motor:
    .space 16  /* loader-written jump to the MEM1 replay */

/* u32 SIProbe(s32 chan): the original through its replay slot, then
 * gc_on_si_probe(ctx, chan, type) gives the game its answer (a Wii
 * Remote's port answers as a GameCube controller, gc_ports.h).
 * Frame: 8 chan. */
    .globl gc_hook_si_probe
gc_hook_si_probe:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    bl gc_replay_si_probe
    mr 5, 3
    lwz 4, 0x08(1)
    GC_CONTEXT
    bl gc_on_si_probe
    GC_DROP_FRAME 0x20
    blr

    .balign 16
    .globl gc_replay_si_probe
gc_replay_si_probe:
    .space 16  /* loader-written jump to the MEM1 replay */

/* ARStartDMA(type, main, aram, length): gc_on_ar_dma does the transfer
 * itself and returns a 32-byte scratch buffer's physical address; the
 * original then runs from its replay slot on that buffer for 32 bytes,
 * with the game's own ARAM address, so the hardware still raises its
 * interrupt but writes nothing of the game's (gc_on_ar_dma says why the
 * buffer holds what it does). The original is called rather than jumped
 * to, so gc_after_ar_dma runs once it has started the hardware: it sets
 * the alarm that lets the held interrupt come a GameCube transfer's time
 * later (gc_rt.c's gc_ar_hold).
 * Frame: 8 r3, 12 r4, 16 r5, 20 r6. */
    .globl gc_hook_ar_dma
gc_hook_ar_dma:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 5, 0x10(1)
    stw 6, 0x14(1)
    mr 7, 6
    mr 6, 5
    mr 5, 4
    mr 4, 3
    GC_CONTEXT
    bl gc_on_ar_dma
    mr 4, 3
    lwz 3, 0x08(1)
    lwz 5, 0x10(1)
    li 6, 32
    bl gc_replay_ar_dma
    GC_CONTEXT
    bl gc_after_ar_dma
    GC_DROP_FRAME 0x20
    blr

    .balign 16
    .globl gc_replay_ar_dma
gc_replay_ar_dma:
    .space 16  /* loader-written jump to the MEM1 replay */

/* Loader-filled: AIInitDMA's first word (and nops), then the jump to its
 * second word through r12. */
    .balign 16
    .globl gc_replay_ai_dma
gc_replay_ai_dma:
    .space 16  /* loader-written jump to the MEM1 replay */

/* VIConfigure(rm), for 480p and the picture width: gc_on_vi_configure(ctx,
 * rm) returns the mode to use (a changed copy, or the game's own), and the
 * original runs on it from its replay slot. */
    .globl gc_hook_vi_configure
gc_hook_vi_configure:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    mr 4, 3
    GC_CONTEXT
    bl gc_on_vi_configure
    GC_DROP_FRAME 0x20
    b gc_replay_vi_configure

    .balign 16
    .globl gc_replay_vi_configure
gc_replay_vi_configure:
    .space 16  /* loader-written jump to the MEM1 replay */

/* GXSetProjection(mtx, type), for 16:9: gc_on_projection(ctx, mtx, type,
 * caller) returns the matrix to draw from (a widened copy of a
 * perspective one, or the game's own), and the original runs on it from
 * its replay slot with the game's type and comes back here (a leaf, it
 * returns through LR) before the hook returns to the game. Inverted
 * colours were seen only in Super Mario Eclipse on a real Wii, never in
 * Dolphin, and their cause is not known; in the 16 Oct 2026 tests the
 * one build with this call and return (2610-495) had the colours right,
 * the builds that branched into the original had them wrong. Not yet
 * confirmed on a Wii with this code. No floating point here or in the C:
 * the game's FPU registers stay as the game left them. Frame: 12 type. */
    .globl gc_hook_projection
gc_hook_projection:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 4, 0x0C(1)
    mr 6, 0
    mr 5, 4
    mr 4, 3
    GC_CONTEXT
    bl gc_on_projection
    lwz 4, 0x0C(1)
    bl gc_replay_projection
    GC_DROP_FRAME 0x20
    blr

    .balign 16
    .globl gc_replay_projection
gc_replay_projection:
    .space 16  /* loader-written jump to the MEM1 replay */

/* OSResetSystem(reset, code, menu), for the restart: gc_on_reset_system(ctx,
 * args) may change the three (args: the frame's words at 8, 12 and 16),
 * and the original runs on them from its replay slot. */
    .globl gc_hook_reset_system
gc_hook_reset_system:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 5, 0x10(1)
    addi 4, 1, 0x08
    GC_CONTEXT
    bl gc_on_reset_system
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 5, 0x10(1)
    GC_DROP_FRAME 0x20
    b gc_replay_reset_system

    .balign 16
    .globl gc_replay_reset_system
gc_replay_reset_system:
    .space 16  /* loader-written jump to the MEM1 replay */

#if GC_PROGRAMS
/* __OSBootDolSimple(doloffset, restartCode, regionStart, regionEnd,
 * argsUseDefault, argc, argv), where the SDK's OSExec and its restart into
 * another program both end: gc_on_boot_dol(ctx, args) gets the seven (the
 * frame's words at 8 to 32). It returns only when the switch could not go
 * back through RiftWii, and the original runs on them. */
    .globl gc_hook_boot_dol
gc_hook_boot_dol:
    stwu 1, -0x30(1)
    mflr 0
    stw 0, 0x34(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 5, 0x10(1)
    stw 6, 0x14(1)
    stw 7, 0x18(1)
    stw 8, 0x1C(1)
    stw 9, 0x20(1)
    addi 4, 1, 0x08
    GC_CONTEXT
    bl gc_on_boot_dol
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 5, 0x10(1)
    lwz 6, 0x14(1)
    lwz 7, 0x18(1)
    lwz 8, 0x1C(1)
    lwz 9, 0x20(1)
    GC_DROP_FRAME 0x30
    b gc_replay_boot_dol

    .balign 16
    .globl gc_replay_boot_dol
gc_replay_boot_dol:
    .space 16  /* loader-written jump to the MEM1 replay */

/* A bonus disc menu's start routine, start(file, args) (gctgc.hpp): its
 * DVDFileInfo for the chosen TGC and the argument list for the game in it.
 * gc_on_tgc_start(ctx, file, args) returns only when the start could not
 * go back through RiftWii, and the original runs on them. */
    .globl gc_hook_tgc_start
gc_hook_tgc_start:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    mr 5, 4
    mr 4, 3
    GC_CONTEXT
    bl gc_on_tgc_start
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    GC_DROP_FRAME 0x20
    b gc_replay_tgc_start

    .balign 16
    .globl gc_replay_tgc_start
gc_replay_tgc_start:
    .space 16  /* loader-written jump to the MEM1 replay */

/* A program the game loaded itself starts (gc_programs.h): the read that
 * brought its first two words made them "li r0,index" and "b" here. Its
 * registers go to gc_program_saved, not to a stack: nothing says the old
 * program's stack is still there, and the new one has none yet.
 * gc_on_program_start(ctx, index) runs on RiftWii's own stack in MEM2 and
 * sets RiftWii's words to that program's, among them the program's own
 * two words in gc_replay_program and the way back to its third in
 * gc_continue_program; those run next, with the registers as they came.
 * r12 and CTR are lost, as the continue slot's own jump loses them. */
    .globl gc_hook_program
gc_hook_program:
    mflr 12
    mtctr 12
    bl 1f
1:  mflr 12
    addi 12, 12, gc_program_saved - 1b
    stw 1, GC_PROGRAM_SAVED_GPR + 0x00(12)
    stw 2, GC_PROGRAM_SAVED_GPR + 0x04(12)
    stw 3, GC_PROGRAM_SAVED_GPR + 0x08(12)
    stw 4, GC_PROGRAM_SAVED_GPR + 0x0C(12)
    stw 5, GC_PROGRAM_SAVED_GPR + 0x10(12)
    stw 6, GC_PROGRAM_SAVED_GPR + 0x14(12)
    stw 7, GC_PROGRAM_SAVED_GPR + 0x18(12)
    stw 8, GC_PROGRAM_SAVED_GPR + 0x1C(12)
    stw 9, GC_PROGRAM_SAVED_GPR + 0x20(12)
    stw 10, GC_PROGRAM_SAVED_GPR + 0x24(12)
    stw 11, GC_PROGRAM_SAVED_GPR + 0x28(12)
    stmw 13, GC_PROGRAM_SAVED_GPR + 0x30(12)
    mfctr 11
    stw 11, GC_PROGRAM_SAVED_LR(12)
    mfcr 11
    stw 11, GC_PROGRAM_SAVED_CR(12)
    mr 4, 0
    addi 3, 12, gc_context_data - gc_program_saved
    lwz 1, GC_PROGRAM_SAVED_STACK(12)
    bl gc_on_program_start
    bl 2f
2:  mflr 12
    addi 12, 12, gc_program_saved - 2b
    lwz 11, GC_PROGRAM_SAVED_LR(12)
    mtlr 11
    lwz 11, GC_PROGRAM_SAVED_CR(12)
    mtcr 11
    lwz 1, GC_PROGRAM_SAVED_GPR + 0x00(12)
    lwz 2, GC_PROGRAM_SAVED_GPR + 0x04(12)
    lwz 3, GC_PROGRAM_SAVED_GPR + 0x08(12)
    lwz 4, GC_PROGRAM_SAVED_GPR + 0x0C(12)
    lwz 5, GC_PROGRAM_SAVED_GPR + 0x10(12)
    lwz 6, GC_PROGRAM_SAVED_GPR + 0x14(12)
    lwz 7, GC_PROGRAM_SAVED_GPR + 0x18(12)
    lwz 8, GC_PROGRAM_SAVED_GPR + 0x1C(12)
    lwz 9, GC_PROGRAM_SAVED_GPR + 0x20(12)
    lwz 10, GC_PROGRAM_SAVED_GPR + 0x24(12)
    lwz 11, GC_PROGRAM_SAVED_GPR + 0x28(12)
    lmw 13, GC_PROGRAM_SAVED_GPR + 0x30(12)
    b gc_replay_program

    .balign 16
    .globl gc_replay_program
gc_replay_program:
    .space 16  /* loader-written jump to the MEM1 replay */

    .balign 8
    .globl gc_program_saved
gc_program_saved:
    .fill GC_PROGRAM_SAVED_BYTES / 4, 4, 0
#endif

/* The SDK's reset routine(code << 3), in place of the write to PI's reset
 * register: gc_on_hot_reset(ctx, code) restarts the game and never
 * returns. */
    .globl gc_hook_hot_reset
gc_hook_hot_reset:
    stwu 1, -0x20(1)
    mr 4, 3
    GC_CONTEXT
    bl gc_on_hot_reset
2:  b 2b

/* Commands with nothing to do but their callback, in r3..r6: moved to
 * r4 for gc_on_done(ctx, cb). */
    .macro GC_DONE name, reg
    .globl gc_hook_\name
gc_hook_\name:
    mr 4, \reg
    b gc_done_common
    .endm

    GC_DONE seek, 4
    GC_DONE cb_r3, 3
    GC_DONE cb_r5, 5

gc_done_common:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    GC_CONTEXT
    bl gc_on_done
    GC_DROP_FRAME 0x20
    blr

/* trace_now(where): one trace record, for the loader. */
    .globl gc_trace_now
gc_trace_now:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    mr 4, 3
    GC_CONTEXT
    bl gc_on_trace_now
    GC_DROP_FRAME 0x20
    blr

/* The OSAlarm handler (alarm, context): runs the pending callback, or
 * takes the heartbeat's sample of the interrupted context. */
    .globl gc_alarm
gc_alarm:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    mr 5, 4
    mr 4, 3
    GC_CONTEXT
    bl gc_on_alarm
    GC_DROP_FRAME 0x20
    blr

/* libogc's alarm callback (handle, arg): the arg is the alarm's buffer,
 * which gc_on_alarm tells the alarms apart by; there is no OSContext. */
    .globl gc_alarm_ogc
gc_alarm_ogc:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    li 5, 0
    GC_CONTEXT
    bl gc_on_alarm
    GC_DROP_FRAME 0x20
    blr

/* Called by a DI start slot (gc_rt.h, "libogc"), in the middle of the
 * game's code: every register the game may still need is kept (r0 and LR
 * by the slot), then gc_on_di_start runs. The blob is soft-float, so the
 * FPRs are not touched. */
    .globl gc_di_common
gc_di_common:
    GC_RESTORE_ENTRY
    stwu 1, -0x60(1)
    mflr 0
    stw 0, 0x64(1)
    mfcr 0
    stw 0, 8(1)
    mfctr 0
    stw 0, 12(1)
    mfxer 0
    stw 0, 16(1)
    stw 3, 20(1)
    stw 4, 24(1)
    stw 5, 28(1)
    stw 6, 32(1)
    stw 7, 36(1)
    stw 8, 40(1)
    stw 9, 44(1)
    stw 10, 48(1)
    stw 11, 52(1)
    stw 12, 56(1)
    GC_CONTEXT
    bl gc_on_di_start
    lwz 3, 20(1)
    lwz 4, 24(1)
    lwz 5, 28(1)
    lwz 6, 32(1)
    lwz 7, 36(1)
    lwz 8, 40(1)
    lwz 9, 44(1)
    lwz 10, 48(1)
    lwz 11, 52(1)
    lwz 12, 56(1)
    lwz 0, 16(1)
    mtxer 0
    lwz 0, 12(1)
    mtctr 0
    lwz 0, 8(1)
    mtcr 0
    GC_DROP_FRAME 0x60
    blr

/* An exception before the game's OS has its handlers. The loader's stub
 * at the vector has put r3, SRR0, SRR1 and the vector number in SPRG0-3
 * and come here with translation back on. The registers go into an OSContext-shaped block on the stack
 * (GPRs at 0, CR, LR, CTR and XER at 0x80, SRR0/SRR1 at 0x198) for gc_on_fatal, which
 * never returns. */
    .globl gc_dsi_entry
gc_dsi_entry:
    stwu 1, -0x1C0(1)
    stw 0, 8(1)
    stmw 2, 16(1)
    mfcr 0
    stw 0, 8 + 0x80(1)
    mfctr 0
    stw 0, 8 + 0x88(1)
    mfxer 0
    stw 0, 8 + 0x8C(1)
    mfsprg 0, 0
    stw 0, 20(1)
    addi 0, 1, 0x1C0
    stw 0, 12(1)
    mflr 0
    stw 0, 8 + 0x84(1)
    mfsprg 0, 1
    stw 0, 8 + 0x198(1)
    mfsprg 0, 2
    stw 0, 8 + 0x19C(1)
    mfsprg 4, 3
    addi 4, 4, 0x10
    addi 5, 1, 8
    mfdsisr 6
    mfdar 7
    GC_CONTEXT
    bl gc_on_fatal
5:  b 5b

/* A jump into RiftWii's own data (gc_rt.h's GC_EXCEPTION_STRAY): the
 * landing words at the start of a block of it (gc_card.h) are "mflr r0",
 * then "bl" here, so r0 holds the LR the jump left and LR points 8 bytes
 * past the landing. The registers go into an OSContext-shaped block on the
 * stack as in gc_dsi_entry, for gc_on_stray(ctx, context, CTR), which never
 * returns. */
    .globl gc_stray_entry
gc_stray_entry:
    GC_RESTORE_ENTRY
    stwu 1, -0x1C0(1)
    stmw 2, 16(1)
    stw 0, 8 + 0x84(1)
    mfcr 0
    stw 0, 8 + 0x80(1)
    mfctr 0
    stw 0, 8 + 0x88(1)
    mfxer 0
    stw 0, 8 + 0x8C(1)
    li 0, 0
    stw 0, 8(1)
    addi 0, 1, 0x1C0
    stw 0, 12(1)
    mflr 3
    subi 3, 3, 8
    stw 3, 8 + 0x198(1)
    mfmsr 0
    stw 0, 8 + 0x19C(1)
    mfctr 5
    addi 4, 1, 8
    GC_CONTEXT
    bl gc_on_stray
7:  b 7b

/* The EXI functions (gc_card.h): gc_on_exi(ctx, which, the game's r3..r7,
 * &pass) answers for the emulated card; when it sets pass, the original
 * runs from its replay slot with the game's arguments.
 * Each hook is four words, then its replay and continue slots: the game's
 * LR into r0, its number into r12, a call of gc_exi_common, and, where
 * gc_exi_common returns when pass is set (r0 the game's LR again), the LR
 * put back before the replay slot that follows. r12 is the continue
 * slot's own scratch register (the displaced word never touches it), so
 * the original sees the registers a hook of its own gave it.
 * gc_exi_common's frame: 8..0x18 r3..r7, 0x1C pass, 0x20 the hook's
 * return, and the game's LR at 0x34 as before. */
    .macro GC_EXI_HOOK idx
    .balign 16
gc_exi_hook_\idx:
    mflr 0
    li 12, \idx
    bl gc_exi_common
    mtlr 0
gc_exi_replay_\idx:
    .space 16  /* loader-written jump to the MEM1 replay */
    .endm

gc_exi_common:
    stwu 1, -0x30(1)
    stw 0, 0x34(1)
    mflr 0
    stw 0, 0x20(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 5, 0x10(1)
    stw 6, 0x14(1)
    stw 7, 0x18(1)
    li 0, 0
    stw 0, 0x1C(1)
    addi 10, 1, 0x1C
    mr 9, 7
    mr 8, 6
    mr 7, 5
    mr 6, 4
    mr 5, 3
    mr 4, 12
    GC_CONTEXT
    bl gc_on_exi
    lwz 0, 0x1C(1)
    cmpwi 0, 0
    bne 2f
    GC_DROP_FRAME 0x30
    blr
2:  lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 5, 0x10(1)
    lwz 6, 0x14(1)
    lwz 7, 0x18(1)
    lwz 12, 0x20(1)
    mtlr 12
    lwz 0, 0x34(1)
    addi 1, 1, 0x30
    blr

    GC_EXI_HOOK 0
    GC_EXI_HOOK 1
    GC_EXI_HOOK 2
    GC_EXI_HOOK 3
    GC_EXI_HOOK 4
    GC_EXI_HOOK 5
    GC_EXI_HOOK 6
    GC_EXI_HOOK 7
    GC_EXI_HOOK 8
    GC_EXI_HOOK 9
    GC_EXI_HOOK 10

    .macro GC_EXI_ENTRY idx
    GC_FRONT exi_\idx, gc_exi_hook_\idx, gc_exi_replay_\idx
    .long front_hook_exi_\idx - _gc_blob_start, front_replay_exi_\idx - _gc_blob_start
    .long front_continue_exi_\idx - _gc_blob_start
    .endm
    .balign 4
    .subsection 0
gc_exi_table:
    GC_EXI_ENTRY 0
    GC_EXI_ENTRY 1
    GC_EXI_ENTRY 2
    GC_EXI_ENTRY 3
    GC_EXI_ENTRY 4
    GC_EXI_ENTRY 5
    GC_EXI_ENTRY 6
    GC_EXI_ENTRY 7
    GC_EXI_ENTRY 8
    GC_EXI_ENTRY 9
    GC_EXI_ENTRY 10
    .subsection 3

#if GC_TRIFORCE
/* A Triforce arcade game's replaced SDK functions (gc_tri.h): the same
 * four-word hook as the EXI ones, but gc_tri_common hands gc_on_tri(ctx,
 * fn, args) the game's r3..r10 in args[0..7] (SITransfer has seven
 * arguments, its delay a 64-bit one in r9 and r10) and args[8] for the
 * pass flag. gc_on_tri's result is the game's r3; with the flag set, the
 * registers go back and the original runs from the replay slot.
 * Frame: 8..0x24 r3..r10, 0x28 pass, 0x2C the hook's return, the game's
 * LR at 0x44. */
    .macro GC_TRI_HOOK idx
    .balign 16
gc_tri_hook_\idx:
    mflr 0
    li 12, \idx
    bl gc_tri_common
    mtlr 0
gc_tri_replay_\idx:
    .space 16  /* loader-written jump to the MEM1 replay */
    .endm

gc_tri_common:
    stwu 1, -0x40(1)
    stw 0, 0x44(1)
    mflr 0
    stw 0, 0x2C(1)
    GC_SAVE_ARGS
    li 0, 0
    stw 0, 0x28(1)
    addi 5, 1, 0x08
    mr 4, 12
    GC_CONTEXT
    bl gc_on_tri
    lwz 0, 0x28(1)
    cmpwi 0, 0
    bne 2f
    GC_DROP_FRAME 0x40
    blr
2:  GC_RESTORE_ARGS
    lwz 12, 0x2C(1)
    mtlr 12
    lwz 0, 0x44(1)
    addi 1, 1, 0x40
    blr

    GC_TRI_HOOK 0
    GC_TRI_HOOK 1
    GC_TRI_HOOK 2
    GC_TRI_HOOK 3
    GC_TRI_HOOK 4
    GC_TRI_HOOK 5
    GC_TRI_HOOK 6
    GC_TRI_HOOK 7
    GC_TRI_HOOK 8
    GC_TRI_HOOK 9
    GC_TRI_HOOK 10
    GC_TRI_HOOK 11
    GC_TRI_HOOK 12
    GC_TRI_HOOK 13
    GC_TRI_HOOK 14

    .macro GC_TRI_ENTRY idx
    GC_FRONT tri_\idx, gc_tri_hook_\idx, gc_tri_replay_\idx
    .long front_hook_tri_\idx - _gc_blob_start, front_replay_tri_\idx - _gc_blob_start
    .long front_continue_tri_\idx - _gc_blob_start
    .endm
    .balign 4
    .subsection 0
gc_tri_table:
    GC_TRI_ENTRY 0
    GC_TRI_ENTRY 1
    GC_TRI_ENTRY 2
    GC_TRI_ENTRY 3
    GC_TRI_ENTRY 4
    GC_TRI_ENTRY 5
    GC_TRI_ENTRY 6
    GC_TRI_ENTRY 7
    GC_TRI_ENTRY 8
    GC_TRI_ENTRY 9
    GC_TRI_ENTRY 10
    GC_TRI_ENTRY 11
    GC_TRI_ENTRY 12
    GC_TRI_ENTRY 13
    GC_TRI_ENTRY 14
    .subsection 3
#endif

/* Cooperative I/O continuation. The switch is an ordinary ABI call:
 * volatile registers belong to its caller; r14-r31, CR and LR survive.
 * r2/r13 are saved too, so game functions see the worker's SDA bases.
 * A suspended worker owns no part of the game's interrupt stack. */
    .globl gc_io_switch
gc_io_switch:
    stwu 1, -96(1)
    mflr 0
    stw 0, 4(1)
    stmw 14, 8(1)
    mfcr 0
    stw 0, 80(1)
    stw 2, 84(1)
    stw 13, 88(1)
    stw 1, 0(3)
    mr 1, 4
    lwz 0, 80(1)
    mtcr 0
    lwz 2, 84(1)
    lwz 13, 88(1)
    lmw 14, 8(1)
    lwz 0, 4(1)
    mtlr 0
    addi 1, 1, 96
    blr

/* Make the first switch return to gc_io_bootstrap with ctx in r14.
 * Sixteen bytes above its frame are the worker's initial ABI linkage. */
    .globl gc_io_init
gc_io_init:
    mflr 0
    addi 4, 4, -112
    li 6, 0
    stw 6, 0(4)
    stw 6, 96(4)           /* bootstrap's ABI frame ends the worker back chain */
    stw 6, 80(4)
    stw 5, 8(4)
    stw 2, 84(4)
    stw 13, 88(4)
    bl 1f
1:  mflr 6
    addi 6, 6, gc_io_bootstrap - 1b
    stw 6, 4(4)
    stw 4, 0(3)
    mtlr 0
    blr
gc_io_bootstrap:
    mr 3, 14
    b gc_io_worker

#if GC_SAVE_STATES
/* void gc_state_switch(struct gc_state_cpu* now, uint32_t stack_top, void* ctx)
 *
 * Keeps the processor in `now`, runs gc_state_run(ctx) on another stack
 * (the caller's own is in MEM1, which a load replaces), then takes the
 * processor from `now` again and returns. A load has put the state's
 * registers there meanwhile, so it returns where that state was saved: the
 * same call, in the same place of the game.
 *
 * Called and returning with interrupts off. The caller's volatile
 * registers are its own business, as in any call, but not the
 * floating-point ones: this code is soft-float, and what they hold may
 * belong to a thread that sleeps (the SDK swaps them only when another
 * thread uses them). The paired halves are only there with HID2's PSE on,
 * and stored through GQR0 as plain floats, before and after its own value. */
    .machine push
    .machine "750cl"
    .set GC_HID2, 920
    .set GC_HID2_PSE_BIT, 2
    .set GC_GQR0, 912
    .globl gc_state_switch
gc_state_switch:
    stw 1, GC_STATE_CPU_GPR + 4(3)
    stw 2, GC_STATE_CPU_GPR + 8(3)
    stmw 13, GC_STATE_CPU_GPR + 52(3)
    mflr 0
    stw 0, GC_STATE_CPU_LR(3)
    mfcr 0
    stw 0, GC_STATE_CPU_CR(3)
    .irp n, 0, 1, 2, 3
    mfspr 0, 272 + \n
    stw 0, GC_STATE_CPU_SPRG + 4 * \n(3)
    .endr
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7
    mfspr 0, GC_GQR0 + \n
    stw 0, GC_STATE_CPU_GQR + 4 * \n(3)
    .endr
    mfspr 30, GC_HID2
    stw 30, GC_STATE_CPU_HID2(3)
    mr 31, 3
    mfmsr 29
    ori 0, 29, 0x2000               /* MSR[FP] */
    mtmsr 0
    isync
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    stfd \n, GC_STATE_CPU_FPR + 8 * \n(31)
    .endr
    mffs 0
    stfd 0, GC_STATE_CPU_FPSCR(31)
    lfd 0, GC_STATE_CPU_FPR(31)
    extrwi. 0, 30, 1, GC_HID2_PSE_BIT
    beq 1f
    li 0, 0
    mtspr GC_GQR0, 0
    isync
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    psq_st \n, GC_STATE_CPU_PAIRED + 8 * \n(31), 0, 0
    .endr
1:  mtmsr 29
    isync
    /* The time stands still from here: what the game's clock shows after a
     * save or a load. */
2:  mftbu 6
    mftbl 7
    mftbu 0
    cmpw 0, 6
    bne 2b
    stw 6, GC_STATE_CPU_TBU(31)
    stw 7, GC_STATE_CPU_TBL(31)
    mfdec 0
    stw 0, GC_STATE_CPU_DEC(31)

    addi 1, 4, -32
    li 0, 0
    stw 0, 0(1)
    mr 3, 5
    bl gc_state_run

    mfmsr 29
    ori 0, 29, 0x2000
    mtmsr 0
    isync
    lwz 30, GC_STATE_CPU_HID2(31)
    mtspr GC_HID2, 30
    isync
    extrwi. 0, 30, 1, GC_HID2_PSE_BIT
    beq 3f
    li 0, 0
    mtspr GC_GQR0, 0
    isync
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    psq_l \n, GC_STATE_CPU_PAIRED + 8 * \n(31), 0, 0
    .endr
3:  lfd 0, GC_STATE_CPU_FPSCR(31)
    mtfsf 0xFF, 0
    /* The first halves again, whole: a double lost precision above. */
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    lfd \n, GC_STATE_CPU_FPR + 8 * \n(31)
    .endr
    mtmsr 29
    isync
    mr 3, 31
    .irp n, 0, 1, 2, 3, 4, 5, 6, 7
    lwz 0, GC_STATE_CPU_GQR + 4 * \n(3)
    mtspr GC_GQR0 + \n, 0
    .endr
    .irp n, 0, 1, 2, 3
    lwz 0, GC_STATE_CPU_SPRG + 4 * \n(3)
    mtspr 272 + \n, 0
    .endr
    isync
    lwz 0, GC_STATE_CPU_CR(3)
    mtcr 0
    lwz 0, GC_STATE_CPU_LR(3)
    mtlr 0
    li 0, 0
    lwz 6, GC_STATE_CPU_TBU(3)
    lwz 7, GC_STATE_CPU_TBL(3)
    lwz 8, GC_STATE_CPU_DEC(3)
    mttbl 0                         /* so that no carry lands in the upper half between the two */
    mttbu 6
    mttbl 7
    mtdec 8
    lwz 1, GC_STATE_CPU_GPR + 4(3)
    lwz 2, GC_STATE_CPU_GPR + 8(3)
    lmw 13, GC_STATE_CPU_GPR + 52(3)
    blr
    .machine pop
#endif

    .balign 32
    .globl gc_context_data
gc_context_data:
    /* struct gc_rt_context, in GC_RT_CONTEXT_BYTES (gc_layout.h): the magic, then zeros */
    .long 0x52574743
    .fill GC_RT_CONTEXT_BYTES / 4 - 1, 4, 0

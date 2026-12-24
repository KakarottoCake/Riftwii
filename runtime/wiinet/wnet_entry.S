/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wii netplay blob header and PowerPC trampolines (wnet_hook.h). */
#include "wnet_layout.h"
    .section .text.wnet_entry, "ax", @progbits
    .globl _wnet_blob_start
_wnet_blob_start:
/* Only the loader reads the header, from its original copy. The game uses
 * the same bytes for the context after the blob has been installed. */
wnet_context_data:
    .long RT_WNET_MAGIC, RT_WNET_VERSION, _wnet_blob_end - _wnet_blob_start, wnet_context_data - _wnet_blob_start
    .long wnet_hook_kpad - _wnet_blob_start, wnet_replay_kpad - _wnet_blob_start, wnet_continue_kpad - _wnet_blob_start
    .long wnet_hook_probe - _wnet_blob_start, wnet_replay_probe - _wnet_blob_start, wnet_continue_probe - _wnet_blob_start
    .long wnet_hook_unified - _wnet_blob_start, wnet_replay_unified - _wnet_blob_start, wnet_continue_unified - _wnet_blob_start
    .long wnet_hook_ioctl - _wnet_blob_start, wnet_replay_ioctl - _wnet_blob_start, wnet_continue_ioctl - _wnet_blob_start
    .long wnet_hook_ostime - _wnet_blob_start, wnet_replay_ostime - _wnet_blob_start, wnet_continue_ostime - _wnet_blob_start
    .long wnet_hook_ostick - _wnet_blob_start, wnet_replay_ostick - _wnet_blob_start, wnet_continue_ostick - _wnet_blob_start
    .long wnet_hook_ossystime - _wnet_blob_start, wnet_replay_ossystime - _wnet_blob_start, wnet_continue_ossystime - _wnet_blob_start
    .long wnet_hook_scfind - _wnet_blob_start, wnet_replay_scfind - _wnet_blob_start, wnet_continue_scfind - _wnet_blob_start
    .long wnet_hook_asyncend - _wnet_blob_start, wnet_replay_asyncend - _wnet_blob_start, wnet_continue_asyncend - _wnet_blob_start
    .long wnet_hook_loaddone - _wnet_blob_start, wnet_replay_loaddone - _wnet_blob_start, wnet_continue_loaddone - _wnet_blob_start
    .long wnet_hook_motor - _wnet_blob_start, wnet_replay_motor - _wnet_blob_start, wnet_continue_motor - _wnet_blob_start
    .long wnet_hook_beat - _wnet_blob_start, wnet_replay_beat - _wnet_blob_start, wnet_continue_beat - _wnet_blob_start
    .long wnet_hook_spkctrl - _wnet_blob_start, wnet_replay_spkctrl - _wnet_blob_start, wnet_continue_spkctrl - _wnet_blob_start
    .long wnet_hook_sendstream - _wnet_blob_start, wnet_replay_sendstream - _wnet_blob_start, wnet_continue_sendstream - _wnet_blob_start
    .long wnet_hook_canstream - _wnet_blob_start, wnet_replay_canstream - _wnet_blob_start, wnet_continue_canstream - _wnet_blob_start
    .long wnet_hook_spkenabled - _wnet_blob_start, wnet_replay_spkenabled - _wnet_blob_start, wnet_continue_spkenabled - _wnet_blob_start
    .long wnet_hook_leave - _wnet_blob_start, wnet_replay_leave - _wnet_blob_start, wnet_continue_leave - _wnet_blob_start
    .long wnet_hook_scene - _wnet_blob_start, wnet_replay_scene - _wnet_blob_start, wnet_continue_scene - _wnet_blob_start
    .long wnet_hook_info - _wnet_blob_start, wnet_replay_info - _wnet_blob_start, wnet_continue_info - _wnet_blob_start
    .long wnet_hook_motion - _wnet_blob_start, wnet_replay_motion - _wnet_blob_start, wnet_continue_motion - _wnet_blob_start
    .long wnet_hook_ipc - _wnet_blob_start, wnet_replay_ipc - _wnet_blob_start, wnet_continue_ipc - _wnet_blob_start
    .long wnet_hook_gravity - _wnet_blob_start, wnet_replay_gravity - _wnet_blob_start, wnet_continue_gravity - _wnet_blob_start
    .long wnet_hook_force - _wnet_blob_start, wnet_replay_force - _wnet_blob_start, wnet_continue_force - _wnet_blob_start
    .long wnet_hook_retrace - _wnet_blob_start
    .long wnet_on_movie_picture - _wnet_blob_start
    .long wnet_complete_net - _wnet_blob_start
    .long wnet_complete_di - _wnet_blob_start
    .if (. - wnet_context_data) < RT_WNET_CONTEXT_BYTES
    .error "Netplay context outgrew the loader header"
    .endif

/* OSReturnToMenu(void): stop before the SDK dismantles its services. */
wnet_hook_leave:
    stwu 1, -0x10(1)
    mflr 0
    stw 0, 0x14(1)
    bl 1f
1:  mflr 3
    addi 3, 3, wnet_context_data - 1b
    bl wnet_on_leave
    lwz 0, 0x14(1)
    mtlr 0
    addi 1, 1, 0x10
    b wnet_replay_leave

/* These wrappers only prepend the context. The shared part moves up to four
 * arguments along, whatever the function takes (the registers past its own
 * hold nothing), and comes back to the wrapper's branch with LR the game's, so
 * the C code returns straight to the game. The original caller is in r8 for
 * KPAD's sweep detection. */
wnet_forward:
    mflr 12
    mtctr 12
    mr 8, 0
    mr 7, 6
    mr 6, 5
    mr 5, 4
    mr 4, 3
    bl 1f
1:  mflr 3
    addi 3, 3, wnet_context_data - 1b
    mtlr 0
    bctr

    .macro WNET_FORWARD name, handler
    .globl wnet_hook_\name
wnet_hook_\name:
    mflr 0
    bl wnet_forward
    b wnet_on_\handler
    .endm

    WNET_FORWARD kpad, kpad
    WNET_FORWARD probe, probe
    WNET_FORWARD motor, motor
    WNET_FORWARD spkctrl, speaker_control
    WNET_FORWARD sendstream, send_stream
    WNET_FORWARD canstream, can_stream
    WNET_FORWARD spkenabled, speaker_enabled
    WNET_FORWARD unified, unified
    WNET_FORWARD info, info
    WNET_FORWARD motion, motion_mode
    WNET_FORWARD ipc, ipc
    WNET_FORWARD gravity, gravity

/* s32 IOS_IoctlAsync(fd, cmd, in, in_len, out, out_len, cb, arg):
 * Saves r3..r10 at 0x08..0x24, calls wnet_on_ioctl(ctx, &args) -> slot,
 * replays original with possibly replaced cb/arg, then calls
 * wnet_after_ioctl(ctx, slot, result). */
    .globl wnet_hook_ioctl
wnet_hook_ioctl:
    stwu 1, -0x40(1)
    mflr 0
    stw 0, 0x44(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 5, 0x10(1)
    stw 6, 0x14(1)
    stw 7, 0x18(1)
    stw 8, 0x1C(1)
    stw 9, 0x20(1)
    stw 10, 0x24(1)
    addi 4, 1, 0x08
    bl 4f
4:  mflr 3
    addi 3, 3, wnet_context_data - 4b
    bl wnet_on_ioctl
    stw 3, 0x28(1)
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 5, 0x10(1)
    lwz 6, 0x14(1)
    lwz 7, 0x18(1)
    lwz 8, 0x1C(1)
    lwz 9, 0x20(1)
    lwz 10, 0x24(1)
    bl wnet_replay_ioctl
    mr 5, 3
    lwz 4, 0x28(1)
    bl 5f
5:  mflr 3
    addi 3, 3, wnet_context_data - 5b
    bl wnet_after_ioctl
    lwz 0, 0x44(1)
    mtlr 0
    addi 1, 1, 0x40
    blr

/* s64 OSGetTime(void): if wnet_on_ostime(ctx, &out64, 1, caller) returns non-zero,
 * returns out64 in r3:r4; else restores LR and tail-calls wnet_replay_ostime.
 * (The SDK's own name for this wrapper is __OSGetSystemTime.) */
    .globl wnet_hook_ostime
wnet_hook_ostime:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    addi 4, 1, 0x08
    li 5, 1
    mr 6, 0
    bl 6f
6:  mflr 3
    addi 3, 3, wnet_context_data - 6b
    bl wnet_on_ostime
    cmpwi 3, 0
    beq 7f
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
7:  lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    b wnet_replay_ostime

/* s64 __OSGetSystemTime(void): shares wnet_on_ostime on the game thread so direct
 * system-time RNG seeds (e.g. NSMBW dSys) stay synchronized with OSGetTime. */
    .globl wnet_hook_ossystime
wnet_hook_ossystime:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    addi 4, 1, 0x08
    li 5, 0
    mr 6, 0
    bl 12f
12: mflr 3
    addi 3, 3, wnet_context_data - 12b
    bl wnet_on_ostime
    cmpwi 3, 0
    beq 13f
    lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
13: lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    b wnet_replay_ossystime

/* u32 OSGetTick(void): if wnet_on_ostick(ctx, &out32) returns non-zero,
 * returns out32 in r3; else restores LR and tail-calls wnet_replay_ostick. */
    .globl wnet_hook_ostick
wnet_hook_ostick:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    addi 4, 1, 0x08
    bl 8f
8:  mflr 3
    addi 3, 3, wnet_context_data - 8b
    bl wnet_on_ostick
    cmpwi 3, 0
    beq 9f
    lwz 3, 0x08(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
9:  lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    b wnet_replay_ostick

/* s32 SCFindByteArrayItem(void* dst, u32 len, SCItemID id):
 * Calls wnet_on_scfind(ctx, dst, len, id). Non-zero returns immediately;
 * zero restores the arguments and tail-calls wnet_replay_scfind. */
    .globl wnet_hook_scfind
wnet_hook_scfind:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 3, 0x08(1)
    stw 4, 0x0C(1)
    stw 5, 0x10(1)
    mr 6, 5
    mr 5, 4
    mr 4, 3
    bl 14f
14: mflr 3
    addi 3, 3, wnet_context_data - 14b
    bl wnet_on_scfind
    cmpwi 3, 0
    beq 15f
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr
15: lwz 3, 0x08(1)
    lwz 4, 0x0C(1)
    lwz 5, 0x10(1)
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    b wnet_replay_scfind

/* bool FunctionAsyncExecutor::isEnd(this, name): runs the game's own check,
 * then returns wnet_on_async_end(ctx, its answer, name). */
    .globl wnet_hook_asyncend
wnet_hook_asyncend:
    stwu 1, -0x20(1)
    mflr 0
    stw 0, 0x24(1)
    stw 4, 0x08(1)
    bl wnet_replay_asyncend
    clrlwi 4, 3, 24
    lwz 5, 0x08(1)
    bl 12f
12: mflr 3
    addi 3, 3, wnet_context_data - 12b
    bl wnet_on_async_end
    lwz 0, 0x24(1)
    mtlr 0
    addi 1, 1, 0x20
    blr

/* Immediately before the scene loop's receive call. Replay sets r4 from
 * the original stack; the following bl replaces LR and takes r3 and r4. */
wnet_hook_scene:
    stwu 1, -0x10(1)
    mr 4, 3
    bl 1f
1:  mflr 3
    addi 3, 3, wnet_context_data - 1b
    bl wnet_on_scene_poll
    addi 1, 1, 0x10
    b wnet_replay_scene

/* In place of the retrace callback of a game that does its own work in it
 * (r3: the retrace count): the C code goes on to that, or back to the SDK. */
wnet_hook_retrace:
    mflr 0
    bl 1f
1:  mflr 4
    mtlr 0
    addi 4, 4, wnet_context_data - 1b
    b wnet_on_retrace_work

/* The top of the loop that loads one file at once, just before its call (the
 * game keeps nothing in the registers a call may change), or
 * DVDGetCommandBlockStatus once it has saved its return address: only r3
 * still matters, and the C code gives it back. Both have a stack frame. */
wnet_hook_force:
    mr 4, 3
    bl 1f
1:  mflr 3
    addi 3, 3, wnet_context_data - 1b
    bl wnet_on_force_load
    b wnet_replay_force

/* The loader thread marking a load finished (r3 the command):
 * wnet_on_load_done(ctx, command, finish) holds the mark like a disc read
 * and returns non-zero, or returns 0 and the game's own step runs now.
 * wnet_finish_load is the held mark's callback (r3 result, r4 command). */
    .globl wnet_hook_loaddone
wnet_hook_loaddone:
    stwu 1, -0x10(1)
    mflr 0
    stw 0, 0x14(1)
    stw 3, 0x08(1)
    mr 4, 3
    bl 13f
13: mflr 3
    addi 5, 3, wnet_finish_load - 13b
    addi 3, 3, wnet_context_data - 13b
    bl wnet_on_load_done
    cmpwi 3, 0
    lwz 3, 0x08(1)
    lwz 0, 0x14(1)
    mtlr 0
    addi 1, 1, 0x10
    bnelr
    b wnet_replay_loaddone
wnet_finish_load:
    mr 3, 4
    b wnet_replay_loaddone

/* IPC callbacks (r3 result, r4 user arg). Tail call into C with ctx as r3. */
    .globl wnet_complete_net
wnet_complete_net:
    mr 5, 4
    mr 4, 3
    mflr 0
    bl 10f
10: mflr 3
    addi 3, 3, wnet_context_data - 10b
    mtlr 0
    b wnet_on_net_done

    .globl wnet_complete_di
wnet_complete_di:
    mr 5, 4
    mr 4, 3
    mflr 0
    bl 11f
11: mflr 3
    addi 3, 3, wnet_context_data - 11b
    mtlr 0
    b wnet_on_di_done

    .macro WNET_REPLAY name
    .balign 16
    .globl wnet_replay_\name
wnet_replay_\name:
    nop
    nop
    nop
    nop
    .globl wnet_continue_\name
wnet_continue_\name:
    lis 12, 0
    ori 12, 12, 0
    mtctr 12
    bctr
    .endm

/* Preserve the fourth audio query for the displaced store. The enclosing
 * function saved LR and calls the replay check immediately afterwards. */
wnet_hook_beat:
    stwu 1, -0x20(1)
    stw 3, 0x10(1)
    mr 4, 13
    addi 5, 1, 0x10
    bl 1f
1:  mflr 3
    addi 3, 3, wnet_context_data - 1b
    bl wnet_on_beat
    lwz 3, 0x10(1)
    addi 1, 1, 0x20
    b wnet_replay_beat
    WNET_REPLAY beat
    WNET_REPLAY kpad
    WNET_REPLAY probe
    WNET_REPLAY unified
    WNET_REPLAY ioctl
    WNET_REPLAY ostime
    WNET_REPLAY ostick
    WNET_REPLAY ossystime
    WNET_REPLAY scfind
    WNET_REPLAY asyncend
    WNET_REPLAY loaddone
    WNET_REPLAY motor
    WNET_REPLAY spkctrl
    WNET_REPLAY sendstream
    WNET_REPLAY canstream
    WNET_REPLAY spkenabled
    WNET_REPLAY leave
    WNET_REPLAY scene
    WNET_REPLAY info
    WNET_REPLAY motion
    WNET_REPLAY ipc
    WNET_REPLAY gravity
    WNET_REPLAY force

/* Native WPAD events on a guest's physical channel belong to a local seat,
 * not the game channel of the same number, so netplay ignores them. */
    .balign 4
    .globl wnet_native_drop
wnet_native_drop:
    blr
    .globl wnet_native_drop_addr
wnet_native_drop_addr:
    mflr 0
    mtctr 0
    bl 9f
9:  mflr 3
    addi 3, 3, wnet_native_drop - 9b
    bctr

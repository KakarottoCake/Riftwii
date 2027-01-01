/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-FileCopyrightText: 2026 siahisaforker (Pro2vWii) <https://github.com/siahisaforker/Pro2vWii>
 * SPDX-License-Identifier: GPL-3.0-or-later */

/* The start of RiftWii's program in IOS (iosrt.h), the kernel's way into it, and
 * IOS's calls. */

    .arm
    .section .start, "ax"
    b iosrt_main
    .word __file_bytes
    .word iosrt_module_hook
    .word iosrt_disc_ioctl
    .word iosrt_disc_command
    .word __stack_top

    .text
/* The kernel comes here after it has loaded a module, in place of its own
 * routine. r7 holds the module's ELF header (Pro2vWii's kernel_hook.S). Its
 * registers stay as they are, but for r12, which the way on needs. */
    .global iosrt_module_hook
iosrt_module_hook:
    stmfd sp!, {r0-r3, r12, lr}
    mov r0, r7
    bl iosrt_module_loaded
    ldmfd sp!, {r0-r3, r12, lr}
    ldr r12, =iosrt_config
    ldr r12, [r12, #4]          @ module_call
    bx r12
    .ltorg

/* IOS's calls: an instruction the ARM does not have, with the number in it. */
    .macro ios_call number, name
    .global \name
\name:
    .word 0xE6000010 + (\number << 5)
    bx lr
    .endm

    ios_call 0x0A, ios_create_queue
    ios_call 0x0E, ios_receive
    ios_call 0x11, ios_create_timer
    ios_call 0x14, ios_destroy_timer
    ios_call 0x1B, ios_register_device
    ios_call 0x1C, ios_open
    ios_call 0x1D, ios_close
    ios_call 0x21, ios_ioctl
    ios_call 0x22, ios_ioctlv
    ios_call 0x23, ios_open_async
    ios_call 0x24, ios_close_async
    ios_call 0x28, ios_ioctl_async
    ios_call 0x29, ios_ioctlv_async
    ios_call 0x2A, ios_reply
    ios_call 0x3F, ios_sync_before_read
    ios_call 0x40, ios_sync_after_write

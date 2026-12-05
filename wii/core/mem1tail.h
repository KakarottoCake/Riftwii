/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The last thing in RiftWii's .bss (Makefile.wii links mem1tail.o after
 * every library), so that it, not libogc's start-up data, spans
 * 0x81000000.
 *
 * libogc's SYS_Init, which crt0 runs before main, boots the DSP by
 * copying 128 bytes of DSP code to 0x81000000 (the address the DSP
 * starts from), and copies the old bytes back afterwards. On a real Wii
 * that code was still there when libogc next used the memory (Dolphin
 * never shows it). 2611-239 died on every console: about 3 KiB of new
 * code moved libogc's list of reset handlers (sys_reset_func_queue) from
 * just under the line to 0x81000014, and SYS_RegisterResetFunc then
 * followed 0x029F0037, the DSP code's sixth word, as a pointer (a DSI).
 * In 236 the unused end of libogc's IPC heaps happened to be there.
 *
 * A thread stack needs no starting contents, and this one's thread (Home's
 * drive scan, wii/menu/homescan.cpp) starts long after SYS_Init, so
 * whatever is left there is overwritten by the stack's own use.
 * tools/check_mem1_line.py fails the build when 0x81000000 is not well
 * inside it.
 *
 * Every byte of code added before it moves the stack up, so other
 * buffers that need nothing before main come after it here, which moves
 * it down by as much: the Wii Menu music thread's stack (2611, when the
 * Miis page left the line only 0x6C0 bytes into the scan stack). */
#ifndef RIFTWII_WII_MEM1TAIL_H
#define RIFTWII_WII_MEM1TAIL_H

/* 256 KiB, though the scan itself needs far less: the stack is sized so it
 * still spans the line. Moving the six in-game pad builds out of the DOL
 * into the pads plugin shrank RiftWii, and with it everything before this
 * stack, so at 128 KiB its end fell about 92 KiB short of 0x81000000.
 * Pinning the stack to the line in the linker script, so it stops
 * depending on the DOL's size, is planned separately. */
#define RIFTWII_HOME_SCAN_STACK_BYTES (256 * 1024)
#define RIFTWII_MUSIC_STACK_BYTES (32 * 1024)
/* The cover loader's and the box-art reader's threads (wii/menu/covers.cpp,
 * wii/menu/boxart.cpp): also never used before main, so they too come after
 * the scan stack and move it 32 KiB further down (the CTGP-R updater's
 * menu code, #561, left the line past the stack's start in CI's build). */
#define RIFTWII_COVERS_STACK_BYTES (16 * 1024)
#define RIFTWII_BOXART_STACK_BYTES (16 * 1024)
/* The start-up button sampler's thread (wii/controllers/startupinput.cpp),
 * started by main when "start the last game" is on: after the scan stack
 * too, since the in-game pad code's MEM2 move (#669) on top of the 2612
 * release left the test build's scan stack starting 0xA0 bytes above the
 * line. */
#define RIFTWII_STARTUP_INPUT_STACK_BYTES (8 * 1024)

#ifdef __cplusplus
extern "C" {
#endif

extern unsigned char riftwii_home_scan_stack[RIFTWII_HOME_SCAN_STACK_BYTES];
/* wii/menu/wiimenusounds.cpp's music thread. */
extern unsigned char riftwii_music_stack[RIFTWII_MUSIC_STACK_BYTES];
extern unsigned char riftwii_covers_stack[RIFTWII_COVERS_STACK_BYTES];
extern unsigned char riftwii_boxart_stack[RIFTWII_BOXART_STACK_BYTES];
extern unsigned char riftwii_startup_input_stack[RIFTWII_STARTUP_INPUT_STACK_BYTES];
/* wii/storage/usbcatalog.cpp's drive check (check_d2x_usb_drive): one
 * sector of any size, the first of the game's drive, read once the menu has
 * opened the game, never before main. It is defined in mem1tail.c before
 * the scan stack, so the reverse order puts it after it: at 2611-386 the
 * test build's driver and scripted input (make TEST=1) plus the DLC work
 * left the scan stack starting 0x1CC0 bytes above the line. */
extern unsigned char riftwii_usb_check_bounce[32 * 1024];
/* wii/storage/usbcatalog.cpp's USB DVD drive reads (UsbRawDisc), after the
 * scan stack for the same reason: the faster game list (#671) left the
 * test build's scan stack starting only 0xA80 bytes below the line. */
extern unsigned char riftwii_usb_disc_bounce[32 * 1024];

#ifdef __cplusplus
}
#endif

#endif

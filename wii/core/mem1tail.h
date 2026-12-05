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
 * Growing this stack does not move its start: that is where the libraries'
 * .bss ends, so a byte dropped from RiftWii's own .bss is the only way to
 * put more room under it (riftwii_di_bounce and riftwii_d2xsd_bounce).
 * Pinning the stack to the line in the linker script, so it stops
 * depending on the DOL's size, is planned separately. */
#define RIFTWII_HOME_SCAN_STACK_BYTES (256 * 1024)
#define RIFTWII_MUSIC_STACK_BYTES (32 * 1024)

#ifdef __cplusplus
extern "C" {
#endif

extern unsigned char riftwii_home_scan_stack[RIFTWII_HOME_SCAN_STACK_BYTES];
/* wii/menu/wiimenusounds.cpp's music thread. */
extern unsigned char riftwii_music_stack[RIFTWII_MUSIC_STACK_BYTES];
/* wii/storage/usbcatalog.cpp's drive check (check_d2x_usb_drive): one
 * sector of any size, the first of the game's drive, read once the menu has
 * opened the game, never before main. It is defined in mem1tail.c before
 * the scan stack, so the reverse order puts it after it: at 2611-386 the
 * test build's driver and scripted input (make TEST=1) plus the DLC work
 * left the scan stack starting 0x1CC0 bytes above the line. */
extern unsigned char riftwii_usb_check_bounce[32 * 1024];
/* wii/launch/di.cpp's disc reads (0x8000-byte chunks) and
 * wii/storage/d2xsd.cpp's d2x SD reads (64 sectors) bounce through these
 * once the menu has opened the game, so like the USB check's sector they
 * need nothing before main. Each byte of them is a byte less in RiftWii's
 * own .bss, which moves the libraries, and with it Home's scan stack, that
 * much further down from the line: with this PR's 18 KiB, the test build
 * now keeps 0x16360 bytes of room under the scan stack and the release
 * build 0x22420, for later start-up code to spend (2611-387). */
extern unsigned char riftwii_di_bounce[32 * 1024];
extern unsigned char riftwii_d2xsd_bounce[64 * 512];

#ifdef __cplusplus
}
#endif

#endif

/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The buffers that need nothing before main: Home's drive scan stack
 * (wii/menu/homescan.cpp), the Wii Menu music thread's stack, the cover
 * loader's and the box-art reader's stacks (wii/menu/covers.cpp,
 * wii/menu/boxart.cpp), and the bounces the USB drive check, the USB DVD
 * drive reads, the launch's disc reads and the d2x SD reads use.
 * wii/core/mem1tail.ld pins them in a section of their own at
 * 0x80FFC000, 16 KiB under the 16 MiB line, and tells the heap to start
 * after them (0x8106C000).
 *
 * The line itself: libogc's SYS_Init, which crt0 runs before main, boots
 * the DSP by copying 128 bytes of DSP code to 0x81000000 (the address the
 * DSP starts from), and copies the old bytes back afterwards. On a real
 * Wii that code was still there when libogc next used the memory (Dolphin
 * never shows it). 2611-239 died on every console: about 3 KiB of new
 * code moved libogc's list of reset handlers (sys_reset_func_queue) from
 * just under the line to 0x81000014, and SYS_RegisterResetFunc then
 * followed 0x029F0037, the DSP code's sixth word, as a pointer (a DSI).
 * In 236 the unused end of libogc's IPC heaps happened to be there.
 *
 * So the line must stay inside a buffer nobody needs the contents of. A
 * thread stack needs no starting contents, and Home's scan starts long
 * after SYS_Init, so whatever the DSP code left there is overwritten by
 * the stack's own use. The pinned address means the line is always
 * 0x4000 bytes into that stack, however big the DOL gets: everything
 * else ends below 0x80FFC000, and a .bss or a library that grows into the
 * section now fails the link with an overlap instead of moving the stack
 * up. tools/check_mem1_line.py checks the section it is given.
 *
 * Before the pin the scan stack was the top of .bss, so every byte added
 * before it moved it up: 2611-239 was the first such build, and at
 * 2611-387 the test build (make TEST=1) had 0x6360 bytes of room left,
 * which is why this PR moved the launch's and the d2x SD reads' bounce
 * buffers here. The cover loader's and the box-art reader's stacks joined
 * the file from main (#561), and the set now costs the heap the room
 * between the end of .bss and 0x80FFC000, which it never had to leave
 * free before the pin. */
#ifndef RIFTWII_WII_MEM1TAIL_H
#define RIFTWII_WII_MEM1TAIL_H

/* 256 KiB, though the scan itself needs far less: the stack is sized so
 * it leaves a wide margin under the line. It starts at 0x80FFC000 and
 * ends at 0x8103C000. */
#define RIFTWII_HOME_SCAN_STACK_BYTES (256 * 1024)
#define RIFTWII_MUSIC_STACK_BYTES (32 * 1024)
/* The cover loader's and the box-art reader's threads (wii/menu/covers.cpp,
 * wii/menu/boxart.cpp): also never used before main, so they too come after
 * the scan stack (main's #561). */
#define RIFTWII_COVERS_STACK_BYTES (16 * 1024)
#define RIFTWII_BOXART_STACK_BYTES (16 * 1024)

#ifdef __cplusplus
extern "C" {
#endif

extern unsigned char riftwii_home_scan_stack[RIFTWII_HOME_SCAN_STACK_BYTES];
/* wii/menu/wiimenusounds.cpp's music thread. */
extern unsigned char riftwii_music_stack[RIFTWII_MUSIC_STACK_BYTES];
/* wii/menu/covers.cpp's cover loader and wii/menu/boxart.cpp's box-art
 * reader. */
extern unsigned char riftwii_covers_stack[RIFTWII_COVERS_STACK_BYTES];
extern unsigned char riftwii_boxart_stack[RIFTWII_BOXART_STACK_BYTES];
/* wii/storage/usbcatalog.cpp's drive check (check_d2x_usb_drive): one
 * sector of any size, the first of the game's drive, read once the menu
 * has opened the game, never before main. */
extern unsigned char riftwii_usb_check_bounce[32 * 1024];
/* wii/storage/usbcatalog.cpp's USB DVD drive reads (UsbRawDisc). */
extern unsigned char riftwii_usb_disc_bounce[32 * 1024];
/* wii/launch/di.cpp's disc reads (0x8000-byte chunks) and
 * wii/storage/d2xsd.cpp's d2x SD reads (64 sectors). They are 32 KiB each
 * (64 KiB together), and like the USB drive's sectors they are only used
 * once the menu has opened the game. */
extern unsigned char riftwii_di_bounce[32 * 1024];
extern unsigned char riftwii_d2xsd_bounce[64 * 512];

#ifdef __cplusplus
}
#endif

#endif

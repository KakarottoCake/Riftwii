/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The buffers that need nothing before main: Home's drive scan stack
 * (wii/menu/homescan.cpp), the Wii Menu music thread's stack, the cover
 * loader's and the box-art reader's stacks (wii/menu/covers.cpp,
 * wii/menu/boxart.cpp), and the bounces the USB drive check, the USB DVD
 * drive reads, the launch's disc reads and the d2x SD reads use.
 * wii/core/mem1tail.ld puts them in a section of their own right after
 * .bss, never higher than 0x80FFF000 nor lower than 0x81001000 less
 * their size, so together they always span the 16 MiB line, and tells the heap to start
 * after them. Past them come buffers that do need to start zeroed: the
 * launch's controller snapshots and the zero-filled buffers of the
 * libraries Makefile.wii links from renamed copies (LATE_BSS_LIBS).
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
 * So the line must stay inside buffers nobody needs the contents of. A
 * thread stack needs no starting contents, and a read's bounce, the
 * backdrop pictures and the launch's low-memory copy are written before
 * they are read, all long after SYS_Init, so whatever the DSP code left
 * there is overwritten by their own use. The section's limits keep the
 * line at least 4 KiB inside them, however big the DOL gets: a .bss or a
 * library that grows past 0x80FFF000 fails the link with an overlap
 * instead of moving them up. tools/check_mem1_line.py checks the section
 * it is given, and fails the build first when under 2 KiB of that room
 * is left. A buffer that must start zeroed goes after
 * __riftwii_blank_end in mem1tail.ld, never among them.
 *
 * Before the pin the scan stack was the top of .bss, so every byte added
 * before it moved it up: 2611-239 was the first such build, and at
 * 2611-387 the test build (make TEST=1) had 0x6360 bytes of room left,
 * which is why this PR moved the launch's and the d2x SD reads' bounce
 * buffers here. The cover loader's and the box-art reader's stacks joined
 * the file from main (#561). From 5 to 8 Dec 2026 the section was pinned
 * at 0x80FFC000, which cost the heap the room between the end of .bss
 * and that address and left the test build 2 KiB to grow; since then it
 * follows .bss. Until 10 Dec 2026 the line had to be inside the scan
 * stack alone, and the libraries' buffers were in .bss, under it. */
#ifndef RIFTWII_WII_MEM1TAIL_H
#define RIFTWII_WII_MEM1TAIL_H

/* 256 KiB, though the scan itself needs far less: the stack is sized so
 * it spans the line wherever the section starts between its limits. */
#define RIFTWII_HOME_SCAN_STACK_BYTES (256 * 1024)
#define RIFTWII_MUSIC_STACK_BYTES (32 * 1024)
/* The cover loader's and the box-art reader's threads (wii/menu/covers.cpp,
 * wii/menu/boxart.cpp): also never used before main, so they too come after
 * the scan stack (main's #561). */
#define RIFTWII_COVERS_STACK_BYTES (16 * 1024)
#define RIFTWII_BOXART_STACK_BYTES (16 * 1024)
/* The start-up input thread's (wii/controllers/startupinput.cpp), which
 * looks for B while RiftWii starts: a thread made in main, so its stack
 * needs nothing before main either. Moved here on 9 Dec 2026 when the
 * test build's .bss reached 0x80FFF000. */
#define RIFTWII_STARTUP_INPUT_STACK_BYTES (8 * 1024)
/* Two buffers written only once the menu runs, moved here on 9 Dec 2026
 * when Settings > Start at power-on took the test build's .bss past
 * 0x80FFF000 again: the shelf view's two backdrop pictures
 * (wii/menu/gui_shelf.cpp, riftwii::kBackdropBytes each, 32 x 44 RGB5A3),
 * and a launch's copy of the low memory a loader left at 0x80001800 to
 * 0x80003000 (wii/launch/boot.cpp, StarterLeftovers). */
#define RIFTWII_SHELF_BACKDROP_BYTES (2 * 32 * 44 * 2)
#define RIFTWII_STARTER_ROOM_BYTES (0x80003000 - 0x80001800)
/* The menu's GX command FIFO (vendor-libgui/source/video.cpp,
 * InitVideo): cleared and handed to GX_Init in main, so it needs nothing
 * before main either. 256 KiB, as libwiigui sized it; in .bss it was the
 * biggest single thing below the pinned buffers. */
#define RIFTWII_GX_FIFO_BYTES (256 * 1024)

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
/* wii/controllers/startupinput.cpp's thread. */
extern unsigned char riftwii_startup_input_stack[RIFTWII_STARTUP_INPUT_STACK_BYTES];
/* wii/menu/gui_shelf.cpp's backdrop pictures. */
extern unsigned char riftwii_shelf_backdrop[RIFTWII_SHELF_BACKDROP_BYTES];
/* wii/launch/boot.cpp's StarterLeftovers copy. */
extern unsigned char riftwii_starter_room[RIFTWII_STARTER_ROOM_BYTES];
/* vendor-libgui/source/video.cpp's GX FIFO. */
extern unsigned char riftwii_gx_fifo[RIFTWII_GX_FIFO_BYTES];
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
/* Launch snapshots, filled from the menu's controller catalog before use.
 * Keeping them in .bss exceeds the test DOL's fixed ceiling by 4,000 bytes,
 * even with the USB listing deadlines removed (docs/USB_SCAN.md). */
extern struct rthid_catalog riftwii_pad_catalog;
extern struct rthid_catalog riftwii_pad_kept;

#ifdef __cplusplus
}
#endif

#endif

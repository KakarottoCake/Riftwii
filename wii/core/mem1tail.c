/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Why these are in a file of their own, and in a section of their own:
 * mem1tail.h. Each buffer is in its own input section so that
 * wii/core/mem1tail.ld, not this file's order, decides where it lands. */
#include "mem1tail.h"
#include "rthid.h"

/* The scan reads FAT and NTFS volumes, parses pack XMLs (pugixml) and
 * looks for network packs: the menu thread's own depth, so a stack as
 * big. It comes first in the script's section, so it spans 0x81000000
 * (mem1tail.h). */
__attribute__((section(".mem1scan"), aligned(32))) unsigned char riftwii_home_scan_stack[RIFTWII_HOME_SCAN_STACK_BYTES];

/* The Wii Menu music thread's stack; the script keeps it after the scan
 * stack, so the scan stack stays the lowest buffer there. */
__attribute__((section(".mem1music"), aligned(32))) unsigned char riftwii_music_stack[RIFTWII_MUSIC_STACK_BYTES];

/* The cover loader's and the box-art reader's threads (wii/menu/covers.cpp,
 * wii/menu/boxart.cpp): also never used before main, so they too come
 * after the scan stack. */
__attribute__((section(".mem1covers"), aligned(32))) unsigned char riftwii_covers_stack[RIFTWII_COVERS_STACK_BYTES];
__attribute__((section(".mem1boxart"), aligned(32))) unsigned char riftwii_boxart_stack[RIFTWII_BOXART_STACK_BYTES];
/* The start-up input thread's (wii/controllers/startupinput.cpp), made in
 * main like the others. */
__attribute__((section(".mem1startup"), aligned(32))) unsigned char
    riftwii_startup_input_stack[RIFTWII_STARTUP_INPUT_STACK_BYTES];
/* The shelf's backdrop pictures and a launch's low-memory copy: filled
 * before they are read, and only once the menu runs (mem1tail.h). */
__attribute__((section(".mem1backdrop"), aligned(32))) unsigned char
    riftwii_shelf_backdrop[RIFTWII_SHELF_BACKDROP_BYTES];
__attribute__((section(".mem1starter"), aligned(32))) unsigned char riftwii_starter_room[RIFTWII_STARTER_ROOM_BYTES];
/* The menu's GX FIFO (vendor-libgui/source/video.cpp), cleared before
 * GX_Init in main. */
__attribute__((section(".mem1gxfifo"), aligned(32))) unsigned char riftwii_gx_fifo[RIFTWII_GX_FIFO_BYTES];

/* The USB check's first sector (wii/storage/usbcatalog.cpp,
 * check_d2x_usb_drive): one sector of any size, the first of the game's
 * drive, read once the menu has opened the game, never before main. */
__attribute__((section(".mem1usb"), aligned(32))) unsigned char riftwii_usb_check_bounce[32 * 1024];
/* wii/storage/usbcatalog.cpp's USB DVD drive reads (UsbRawDisc), likewise. */
__attribute__((section(".mem1usbdisc"), aligned(32))) unsigned char riftwii_usb_disc_bounce[32 * 1024];

/* wii/launch/di.cpp's disc reads (0x8000-byte chunks), which run once the
 * menu has opened the game, so they need nothing before main either. */
__attribute__((section(".mem1di"), aligned(32))) unsigned char riftwii_di_bounce[32 * 1024];
/* wii/storage/d2xsd.cpp's d2x SD reads (64 sectors), likewise. */
__attribute__((section(".mem1d2xsd"), aligned(32))) unsigned char riftwii_d2xsd_bounce[64 * 512];

/* padhook.cpp copies the menu's controller catalog and clears the working
 * snapshot at the start of each launch, before either snapshot is read. */
__attribute__((section(".mem1pads"), aligned(32))) rthid_catalog riftwii_pad_catalog;
__attribute__((section(".mem1pads"), aligned(32))) rthid_catalog riftwii_pad_kept;

/* SPDX-FileCopyrightText: 2026 RiftWii contributors
 * SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef IOSRT_H
#define IOSRT_H

/* RiftWii's program inside a copy of the Wii's IOS (docs/OWN_IOS.md): what it
 * and the loader both have to know. It runs on the ARM, at one fixed address,
 * as a process the copy starts; put_ios_piece (src/patching/iospiece.cpp) puts
 * it there. All numbers are 32 bits, big-endian, addresses the ARM's. */

#include <stdint.h>

#define IOSRT_ADDRESS 0x13700000u
/* All the memory the program has: code, state and stack. */
#define IOSRT_MEMORY_BYTES 0x4000u
#define IOSRT_STACK_BYTES 0x1000u

#define IOSRT_DEVICE "/dev/riftwii"
#define IOSRT_MAGIC 0x52494654u /* "RIFT" */
#define IOSRT_VERSION 2u

/* The ioctls. The first three answer with a number, the others with 0 or an
 * error. */
enum {
    IOSRT_ASK_MAGIC = 1,
    IOSRT_ASK_VERSION = 2,
    IOSRT_ASK_START_NUMBER = 3,
    IOSRT_ASK_STATE = 4 /* out: struct iosrt_state */
};
#define IOSRT_UNKNOWN_REQUEST (-101)
#define IOSRT_BAD_REQUEST (-102)

/* The two places in the disc drive's program that RiftWii looks in on. */
enum { IOSRT_IOCTL = 0, IOSRT_COMMAND = 1, IOSRT_PLACES = 2 };
#define IOSRT_MOVED_WORDS 3u /* the instructions a detour takes the room of */

/* At the program's start, made by its link (iosrt_entry.S). */
#define IOSRT_HEADER_AT 0x04u
struct iosrt_header {
    uint32_t file_bytes;
    uint32_t module_hook;            /* where the kernel's module call goes */
    uint32_t detours[IOSRT_PLACES];  /* where the two places go */
    uint32_t stack_top;
};

/* What the loader fills in for one start. */
#define IOSRT_CONFIG_AT 0x40u
struct iosrt_config {
    uint32_t start_number;
    /* The kernel's own routine, to be called after the hook. */
    uint32_t module_call;
    /* The disc drive's program: 0 for one that is left alone. */
    uint32_t disc_entry;
    /* 0: only see whether it is as expected, and write nothing into it. */
    uint32_t put_detours;
    uint32_t disc_mark_at, disc_mark;
    struct {
        uint32_t address;
        uint32_t words[IOSRT_MOVED_WORDS]; /* what must be there */
    } places[IOSRT_PLACES];
    /* Thumb code that does what those words did and goes on behind them. The
     * loader makes it from the console's own file. */
    uint32_t onward[IOSRT_PLACES][6];
};

/* What became of the detours. */
enum {
    IOSRT_NOT_SEEN = 0, /* the disc drive's program was not loaded, or not wanted */
    IOSRT_INSTALLED = 1,
    IOSRT_ONLY_LOOKED = 2, /* it is as expected, and was left alone */
    IOSRT_OTHER_BUILD = 3,
    IOSRT_OTHER_WORDS = 4
};

#define IOSRT_MODULES 16u
struct iosrt_state {
    /* The kernel's module calls, and those with something else than a module's
     * header where it is expected. */
    uint32_t module_calls, odd_calls, last_header;
    uint32_t detour; /* one of the numbers above */
    uint32_t entries[IOSRT_MODULES];
    /* How often each request and each drive command went by. */
    uint32_t ioctls[256];
    uint32_t commands[256];
};

#endif

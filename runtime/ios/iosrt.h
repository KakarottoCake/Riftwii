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
/* All the memory the program has: code, state, the room for card sectors, the
 * list of a disc's pieces, and the stack. 288 KB of MEM2, 235 of them for the
 * longest list d2x takes too. It is where d2x's own modules go, which are not
 * there on a copy with this program, and games have no use of it: it is IOS's part.
 * Only test builds put the program anywhere. */
#define IOSRT_MEMORY_BYTES 0x48000u
#define IOSRT_STACK_BYTES 0x1000u

#define IOSRT_DEVICE "/dev/riftwii"
#define IOSRT_MAGIC 0x52494654u /* "RIFT" */
#define IOSRT_VERSION 10u
/* The card for others: the loader, and RiftWii's code beside a game. The name and
 * the requests are d2x's, so what reads the card through d2x can use it as it is.
 * It writes only after IOSRT_WRITES_ALLOW. */
#define IOSRT_SHARED_CARD "/dev/sdio/sdhc"
enum {
    IOSRT_SHARED_INIT = 1,
    IOSRT_SHARED_READ = 2, /* in: the sector, how many; out: their room */
    IOSRT_SHARED_WRITE = 3, /* in: the sector, how many, what goes there */
    IOSRT_SHARED_INSERTED = 4
};
#define IOSRT_SHARED_MOST_SECTORS 0xFFFFu /* in one request */

/* The ioctls. The first three answer with a number, the others with 0 or an
 * error. */
enum {
    IOSRT_ASK_MAGIC = 1,
    IOSRT_ASK_VERSION = 2,
    IOSRT_ASK_START_NUMBER = 3,
    IOSRT_ASK_STATE = 4, /* out: struct iosrt_state */
    /* The SD card, which RiftWii must have let go of. */
    IOSRT_CARD_START = 5,
    IOSRT_CARD_SUM = 6, /* in: struct iosrt_card_range; out: struct iosrt_sum */
    IOSRT_CARD_STOP = 7,
    /* From here on the disc drive's program gets its answers from the card. */
    IOSRT_DISC_SET = 8, /* in: struct iosrt_disc_list and its pieces */
    IOSRT_DISC_CLEAR = 9,
    IOSRT_DISC_READ = 10, /* only for the detours. in: struct iosrt_card_range, of the disc */
    /* 11 to 13 are the USB drive's, on the branch that has it. */
    /* Lets the shared card be written, inside of a range that is never the card's
     * first sector, and never in one of the places given or where the disc's pieces
     * are. Only with an image set, and until that is cleared or RiftWii has the card
     * stopped. A card that somebody pulls out ends no more than what iosrt_card.c finds
     * out: before each write it asks whether this is still the card it started. Nothing
     * but a test command asks for writes. */
    IOSRT_WRITES_ALLOW = 14 /* in: struct iosrt_writes and its places */
};
#define IOSRT_UNKNOWN_REQUEST (-101)
#define IOSRT_BAD_REQUEST (-102)
#define IOSRT_CARD_ERROR (-103) /* iosrt_state says which step, and why */
#define IOSRT_READ_ONLY (-105) /* no writes, or not there (-104 is the USB drive's) */

#define IOSRT_SECTOR_BYTES 512u
#define IOSRT_CARD_ROOM_SECTORS 64u
struct iosrt_card_range {
    uint32_t sector, count;
};
/* Where writes may go: a range of the card, and behind it `places` more ranges, one
 * after the other, that no write may touch. Those are for all of the game's files, as
 * the disc's list knows only what the disc has: not a WBFS file's header and table,
 * nor its blocks without data. No sectors at all: no writes from here on. */
struct iosrt_writes {
    uint32_t first, count, places;
};
/* Of the words of those sectors, in order. Both sides make it with this. */
struct iosrt_sum {
    uint32_t words, order;
};
static inline void iosrt_sum_word(struct iosrt_sum *sum, uint32_t word) {
    sum->words += word;
    sum->order = (sum->order << 1 | sum->order >> 31) ^ sum->words;
}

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
    /* What reading a disc's ID leads to in there: a routine, and two bytes that
     * say whether the disc is a Wii's and whether the routine has run. */
    uint32_t read_hash, read_control;
    uint32_t disc_from, disc_to; /* all of its memory */
};

/* What became of the detours. */
enum {
    IOSRT_NOT_SEEN = 0, /* the disc drive's program was not loaded, or not wanted */
    IOSRT_INSTALLED = 1,
    IOSRT_ONLY_LOOKED = 2, /* it is as expected, and was left alone */
    IOSRT_OTHER_BUILD = 3,
    IOSRT_OTHER_WORDS = 4
};

/* A game's disc: every sector of it in one piece, in order, without gaps. What
 * the image does not have is a piece with IOSRT_DISC_HOLE, and reads as zeroes. */
#define IOSRT_DISC_PIECES 20000u
#define IOSRT_DISC_HOLE 0xFFFFFFFFu
#define IOSRT_DISC_MOST_SECTORS 0xFDA700u /* a disc of two layers */
struct iosrt_disc_piece {
    uint32_t at, card_sector, sectors;
};
struct iosrt_disc_list {
    uint32_t sectors, pieces;
};
struct iosrt_disc_state {
    uint32_t set, sectors, pieces;
    /* All counted from when the image was set. */
    uint32_t reads, read_sectors; /* what the disc drive's program asked for */
    uint32_t refused;             /* reads outside of the disc: some games do that on purpose */
    uint32_t failed;              /* reads the card did not give */
    uint32_t bad_places;          /* reads to memory no read may go to */
    uint32_t short_rooms;         /* reads longer than the room they name */
    uint32_t last_at, last_bytes, last_to;     /* of the last of those four */
    int32_t last_answer;
};

/* Where a request about the card failed. */
enum {
    IOSRT_CARD_FINE = 0,
    IOSRT_CARD_NOT_STARTED,
    IOSRT_CARD_OPEN,
    IOSRT_CARD_MISSING,
    IOSRT_CARD_STATUS,
    IOSRT_CARD_CONTROLLER, /* the card slot's own registers */
    IOSRT_CARD_IDENTIFY,   /* `detail`: the command */
    IOSRT_CARD_SELECT,
    IOSRT_CARD_SETTINGS,
    IOSRT_CARD_RANGE, /* not one this card can have: nothing was read */
    IOSRT_CARD_READ,  /* `detail`: the sector */
    IOSRT_CARD_WRITE, /* the same */
    IOSRT_CARD_CHANGED /* not seen to be the card that was started; `detail`: what the slot says of it */
};
struct iosrt_card_state {
    uint32_t started, high_capacity;
    uint32_t reads, sectors, read_errors; /* a failed try that a later one made good counts too */
    /* The last error: one of the numbers above, IOS's answer, and what it was at. */
    uint32_t error;
    int32_t answer;
    uint32_t detail;
    uint32_t write_errors;
    /* It is not known what a write left on the card. No other is tried then,
     * until the card is started anew. */
    uint32_t writes_stopped;
    uint32_t good_stops; /* writes that went well, but the card had to be told that they were over */
    uint32_t quiet;      /* questions around a write that the card did not answer */
    uint32_t slot;       /* what the slot said of the card at its start; 0: nothing, so no writes */
};

/* What came to the shared card's device, from the program's start on. */
struct iosrt_shared_state {
    uint32_t registered, opens;
    uint32_t reads, sectors;
    uint32_t bad_requests; /* not read: no such request, or a room outside the game's memory */
    uint32_t failed;       /* reads the card did not give */
    uint32_t writes;       /* refused: not allowed at all, or not there */
    uint32_t refused_at;   /* the last of those that were not there */
    uint32_t writable_from, writable_sectors; /* none: no writes */
    uint32_t written, written_sectors;
    uint32_t failed_writes;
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
    struct iosrt_card_state card;
    struct iosrt_disc_state disc;
    struct iosrt_shared_state shared;
};

#endif

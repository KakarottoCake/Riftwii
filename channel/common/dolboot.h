// SPDX-FileCopyrightText: 2026 RiftWii contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Starting another program (a DOL) from this one, as the Homebrew Channel
// does: the RiftWii channel starts RiftWii, RiftWii starts the channel
// installer, and the installer goes back to RiftWii.
#pragma once

#include <gccore.h>

#ifdef __cplusplus
extern "C" {
#endif

// Reads the file whole into memory from `alloc` (32-byte aligned), which
// must not be where the program lands. NULL if it cannot; memory taken for
// a read that came up short goes back through `release`.
u8* dolboot_read(const char* path, u32* size, void* (*alloc)(u32 size), void (*release)(void* data));

// RiftWii's update moves `path` to `path`.old and then puts the new DOL in
// its place. A power cut between the two leaves no `path`: with it gone and
// the .old there, the .old takes its name back. True only when it did.
bool dolboot_put_back_old(const char* path);

// Whether the DOL's sections fit its file and land in MEM1's free part,
// clear of the file's own copy. A DOL that lands on this program is
// started through the far copy (dolboot.c), which then needs its room at
// the top of MEM2's free part.
bool dolboot_valid(const u8* dol, u32 size);

// Shuts libogc down, copies the program into place and starts it, with
// `argv0` as its argv[0]. The caller has closed its files first. Does
// not return.
void dolboot_run(const u8* dol, const char* argv0) __attribute__((noreturn));

// Where dolboot_run_line will put the far copy for `dol` with an
// argument line of `length` bytes (in MEM2), or 0 when the DOL lands
// clear of this program and is copied by it, as before. For the log.
u32 dolboot_far_address(const u8* dol, u32 length);
// The same for a start that writes no argument block (dolboot_run_no_args).
u32 dolboot_far_address_no_args(const u8* dol);

// For a DOL dolboot_valid accepted: whether dolboot_run_line can hand it
// an argument line of `length` bytes. False only for a DOL that reads
// one and has no place for it: past MEM1's free part, or on this program
// without the far copy's room. Such a DOL would start without its
// arguments, so it is refused instead.
bool dolboot_line_fits(const u8* dol, u32 length);

void dolboot_run_line(const u8* dol, const char* line, u32 length) __attribute__((noreturn));

// Runs `dol` without writing its libogc argument block, as the Homebrew
// Channel and the game's apploader leave a program they start: the block's
// magic, command-line pointer and length stay as the DOL file has them
// (CTGP-R 1.03's channel hashes that whole first segment, and a filled
// block made its start-up memory check fail on d2x's virtual disc).
void dolboot_run_no_args(const u8* dol) __attribute__((noreturn));

// Puts at the system call vector (0x80000C00) the handler the Wii's system
// software leaves for a program it starts: `sc` returns at once, after
// toggling HID0's bit 28 around a sync (the SDK's and older libogc's cache
// routines end with `sc` to drain the write buffer this way). libogc
// leaves its own exception stub there instead, which jumps into this
// program's handler, gone once the next program is in memory: a program
// that runs `sc` before installing handlers of its own (CTGP-R 1.03's
// launcher, which skips its libogc's startup) would hang on a black
// screen. Programs and games that install their own replace it.
void dolboot_system_call_vector(void);

#ifdef __cplusplus
}
#endif

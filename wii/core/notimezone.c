/* SPDX-FileCopyrightText: 2026 RiftWii contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */
/* newlib's time zone setup, in place of the C library's own.
 *
 * libfat stamps a file's times with mktime, and newlib's mktime first sets
 * the time zone up from the TZ environment variable. Its parser reads TZ
 * with sscanf, which brings in a scanf engine (11 KiB), the locale tables
 * (14 KiB) and the parser itself: about 29 KiB of MEM1 below the 16 MiB
 * line, for a variable nothing on a Wii sets (RiftWii and the libraries
 * it links never call setenv or putenv).
 *
 * With TZ unset, newlib's version leaves the zone as the C library starts
 * it: no offset, no daylight saving time, both names "GMT". This one does
 * nothing, which leaves exactly that, so every time comes out as before:
 * the Wii's clock is already local time. Defining it here keeps the
 * linker from pulling newlib's (tzset_r.o) out of libc. */
struct _reent;

void _tzset_unlocked_r(struct _reent* reent)
{
    (void)reent;
}

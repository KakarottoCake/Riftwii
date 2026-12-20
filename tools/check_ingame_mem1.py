#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 RiftWii contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fails the runtime build when RiftWii's in-game code takes more of a game's memory than its cap.

What RiftWii puts in a running game comes out of the game's own memory:
its heaps get that much less. The top of MEM1 is the tightest: on 29 Nov
2026 the GameCube controllers' stand-in grew 2.8 KB in one week, nobody
noticed until a console test, and New Super Mario Bros. Wii had no room left
to open its HOME Menu. So each in-game blob has a cap here, and so has the
MEM1 they take together in the heaviest ordinary launch (the RVZ runtime,
the SD card passed through, the crash recorder, screenshots, the Wii Remote
log and the pad code's jumps), and in Twilight Princess with the largest
pad build in MEM1 alongside those extras. The pad builds ordinarily live
in MEM2 (riftwii/padplace.hpp), but each still has a cap: it is their size
in MEM1 (Twilight Princess, or a game that runs no code from MEM2), and MEM2 isn't endless
either (an early screenshots build's 0.8 MB of it stopped New Super Mario
Bros. Wii and the Kirby games).

A cap is a line drawn on purpose. When a change needs more, raise the cap
in this file in the same change and say why in its commit, after checking
the games that are tight on memory (New Super Mario Bros. Wii's HOME Menu
from the controller first).

Usage: check_ingame_mem1.py padplace.hpp name=blob.bin ...
"""
import os
import re
import sys

KIB = 1024

# Each blob's cap in bytes: its size on 30 Nov 2026 rounded up to a whole
# KiB, plus 1 KiB.
CAPS = {
    # Below the MEM1 arena's top in an ordinary launch.
    # rt and rt_rvz raised on 5 Dec for main's DLC work (#679): the
    # runtime grew there, not in this change. rt_rvz again on 7 Dec for
    # main's network shares (#699: the RVZ runtime reads a game's groups
    # from a share), and once more for their speed-up (keeping recently
    # fetched clusters).
    "rt": 52 * KIB,             # the mods' runtime (46,816; 51,520 after #679)
    "rt_rvz": 79 * KIB,         # the runtime with the RVZ reader (64,032; 69,152 after #679; 74,688 after #699; 79,872 after the share speed-up)
    "vsd": 12 * KIB,            # the SD card passed through (10,496)
    "fault": 4 * KIB,           # the crash recorder (2,560)
    "shot": 6 * KIB,            # screenshots (4,544)
    "wnet": 24 * KIB,           # Wii netplay controller sync (16,320 -> 17,760 bytes with watcher support and checkpoints; 18,944 after whole-datagram validation, ordered checkpoints, exact endpoints and unified motion; 19,456 with the interrupts-off game clock; raised to 20 KiB on 17 Dec with KakarottoCake's OK, as the game fixes coming in need room; 21 KiB on 18 Dec, with KakarottoCake's OK, for New Super Mario Bros. Wii's held load marks (20,768 bytes); 23 KiB on 19 Dec, with KakarottoCake's OK, for authenticated packets and three link keys (23,232 bytes); 24 KiB on 20 Dec for per-seat Wii Remote speaker routing and callback wrapping; only installed when netplay is active)
    "wlog": 12 * KIB,           # the Wii Remote log, recording and translating (11,040)
    "wlog_trace": 6 * KIB,      # recording only (4,352)
    "wlog_translate": 9 * KIB,  # translating only (7,936)
    # The pad builds (MEM2, or MEM1 on the fallback), in padhook.cpp's order.
    # Set again on 8 Dec 2026 when they were built with LTO (phase 3 diet),
    # which took 2.0 to 6.0 KB off each: its size rounded up to 256 bytes,
    # plus 256, so each keeps 256 to 511 bytes spare. The raises before that,
    # one by one with their reasons, are in this file's history (git log -p).
    # A cap may be raised up to its family's budget (BUDGETS, below) in the
    # change that needs it, saying why, as before.
    # Set again by the same rule on 9 Dec for the builds upstream's #721
    # grew (a GameCube controller playing as a Wii controller hidden from the
    # game's own PADRead and SIProbe, 64 to 384 bytes each): the size with
    # it, the most of this branch and the droppable segments' (step 4).
    # Set again by the same rule on 10 Dec for the five stand-in builds a
    # USB pad's buttons beyond a GameCube controller's grew (L, R, ZL, ZR,
    # - and HOME by name and position, read by the stand-in: 192 to 480
    # bytes each), all under their family's budget.
    # Set again by the same rule on 11 Dec for the Classic Controller build
    # with USB (padc): on Default the stand-in plays USB pads only, each on
    # the lowest Wii Remote number free (a USB pad behind the adapter's
    # controller is Wii Remote 1, not its port's number): 736 bytes, under
    # its family's budget. The adapter-only one (padac) has no USB pads and
    # leaves it out.
    # Set again by the same rule on 12 Dec for padc: the stand-in's raw
    # Classic Controller statuses carry its sticks and triggers as well as
    # its buttons (Mario Kart Wii steers from them: a USB pad's left stick
    # was dead there on the console): 256 bytes, under its family's budget.
    # Set again by the same rule on 12 Dec for in-game screenshots on the
    # ports the stand-ins play (the combo watched in the pad code, which
    # hides those ports from the game's PADRead): seven of the eight builds
    # with a stand-in for a Wii controller, all under their budget.
    # Set again by the same rule on 13 Dec for padc and padac with both the
    # USB pads on Default (above) and the screenshots: padc 39,008 bytes
    # and padac 26,080 (256 bytes of the Default code it shares with
    # padc), both under their family's budget.
    # Set again by the same rule on 14 Dec for the four builds the HOME
    # Menu pointer's move by time grew past their caps (it moved a step per
    # pad sample, and samples came one or two a frame at random in New Super
    # Mario Bros. Wii, so it jerked): 52 bytes of code, 32 to 64 bytes over
    # after rounding, all under their family's budget.
    "pad": 28672,     # 28,320 with LTO (31,104 without)
    "pada": 16896,    # 16,416 (19,040)
    "padp": 22272,    # 21,952 (24,224)
    "padn": 24064,    # 23,712 (26,240)
    "padan": 12288,   # 11,840 (14,176)
    "padpn": 17664,   # 17,408 (19,360)
    "padc": 39680,    # 36,704 (40,864); 36,960 with #721; 37,632 with the extra buttons; 38,016 with screenshots; 39,008 with USB pads on Default; 39,232 with the pointer by time
    "padac": 26624,   # 24,832 (28,768); 25,088 with #721; 25,440 with the extra buttons; 25,824 with screenshots; 26,080 with USB pads on Default; 26,144 with the pointer by time
    "padw": 51200,    # 49,440 (55,264); 49,824 with #721; 50,368 with the extra buttons; 50,848 with screenshots
    "padaw": 38912,   # 37,600 (43,200); 37,952 with #721; 38,656 with screenshots
    "padsw": 51968,   # 49,792 (55,648); 50,144 with #721; 50,688 with the extra buttons; 51,104 with screenshots; 51,488 with the pointer by time
    "padasw": 39168,  # 37,952 (43,552); 38,272 with #721; 38,912 with screenshots
    "padpt": 51456,   # 49,760 (55,552); 50,080 with #721; 50,624 with the extra buttons; 51,008 with screenshots
    "padapt": 39168,  # 37,888 (43,488); 38,208 with #721; 38,816 with screenshots
    "padgc": 44800,   # 43,872 (48,832); 44,352 with the pointer by time
    "padagc": 32512,  # 32,000 (36,736); 32,064 with #721
    # The lean code build (10 Dec 2026), set by the same rule: 20,896, the
    # full one without the HOME Menu less the Switch Pro Controller's and
    # DualShock 3's start-ups.
    "padln": 21248,
}

# Each family of pad builds has a budget: the most its caps may be raised
# to without a console check in the games that are tightest on memory (New
# Super Mario Bros. Wii's HOME Menu, with the pad code in MEM2 and on the
# MEM1 fallback, and Project+ for the code builds). Each leaves room for what
# phase 3 adds (the controls-pack format, USB controllers on Default, a
# Bluetooth source: 2.9 to 5.6 KB of room in the stand-in builds), and none is
# above a size the console has run in those games. Raising one needs that
# console check first.
BUDGETS = {
    # The seven without the stand-in: no room to grow. The code builds (padn,
    # padan, padpn, padln) go into mods with almost no memory to spare (Project+
    # had 512 bytes of MEM2 before LTO), so what LTO gave back stays theirs.
    "pad": 28672, "pada": 16896, "padp": 22272, "padn": 24064, "padan": 12288, "padpn": 17664, "padln": 21248,
    # The Wii Remote forms with every USB controller family: 54 KiB.
    "padw": 54 * KIB, "padsw": 54 * KIB, "padpt": 54 * KIB,
    # The Wii Remote forms with the adapter only: New Super Mario Bros. Wii
    # takes these, and it ran its HOME Menu with 41,536 bytes of pad code on
    # the MEM1 fallback (4 Dec 2026), its tightest. The budget stays under it.
    "padaw": 40 * KIB + 512, "padasw": 40 * KIB + 512, "padapt": 40 * KIB + 512,
    # The Classic Controller form.
    "padc": 40 * KIB, "padac": 28 * KIB,
    # Classic Controllers as GameCube controllers.
    "padgc": 46 * KIB, "padagc": 34 * KIB,
}

# The heaviest ordinary launch's MEM1, all of it together: the RVZ runtime,
# the SD card passed through, the crash recorder, screenshots, the Wii
# Remote log (its biggest build) and the pad code's jumps (92,928 on 30 Nov;
# 98,048 on 5 Dec, after main's DLC work, #679, grew the RVZ runtime;
# 103,584 on 7 Dec, after main's network shares, #699, grew it again;
# 108,768 later that day, after the shares' speed-up grew it once more).
TOTAL_CAP = 108 * KIB
TOTAL_PARTS = ("rt_rvz", "vsd", "fault", "shot")
# Twilight Princess keeps the pad blob in MEM1 alongside every other
# extra (memorybudget.cpp). Its 11 Dec baseline is about 161 KiB: give
# this case its own 164 KiB cap without relaxing the ordinary launch cap.
MEM1_PAD_TOTAL_CAP = 164 * KIB
# A launch takes one Wii Remote log build: the biggest of them is charged.
WLOG_BUILDS = ("wlog", "wlog_trace", "wlog_translate")


def align32(n):
    return (n + 31) & ~31


def veneer_room(header):
    """kPadVeneerRoom from riftwii/padplace.hpp: the MEM1 the pad code takes in MEM2."""
    text = open(header, encoding="utf-8").read()
    m = re.search(r"kPadHookSites\s*=\s*(\d+)", text)
    if not m:
        raise SystemExit("check_ingame_mem1: no kPadHookSites in %s" % header)
    return align32(int(m.group(1)) * 16)


PAD_MAGIC = 0x52575044  # 'RWPD', runtime/pad/pad_entry.S


def blob_bytes(path):
    """What a blob takes in a game: the file's size, or for a pad build its header's size word.

    A pad build's file ends with its segments' table (tools/pad_segments.py),
    which only the DOL reads: the game gets the bytes up to the size word, and
    fewer when a segment is dropped. Its cap is for the whole build, every
    segment kept.
    """
    with open(path, "rb") as f:
        head = f.read(12)
    if len(head) == 12 and int.from_bytes(head[0:4], "big") == PAD_MAGIC:
        return int.from_bytes(head[8:12], "big")
    return os.path.getsize(path)


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    jumps = veneer_room(argv[1])
    sizes = {}
    for arg in argv[2:]:
        name, _, path = arg.partition("=")
        if name not in CAPS:
            print("check_ingame_mem1: %s has no cap: give it one in tools/check_ingame_mem1.py" % name,
                  file=sys.stderr)
            return 1
        sizes[name] = blob_bytes(path)
    missing = sorted(set(CAPS) - set(sizes))
    if missing:
        print("check_ingame_mem1: not given: %s" % ", ".join(missing), file=sys.stderr)
        return 1
    over = []
    for name in sorted(n for n in CAPS if n.startswith("pad")):
        if name not in BUDGETS:
            print("check_ingame_mem1: the %s pad build has no budget: give it its family's in BUDGETS in "
                  "tools/check_ingame_mem1.py" % name, file=sys.stderr)
            return 1
        if CAPS[name] > BUDGETS[name]:
            print("check_ingame_mem1: the %s pad build's cap (%d) is above its family's budget (%d): raising a "
                  "budget needs a console check in the games tightest on memory first (BUDGETS in "
                  "tools/check_ingame_mem1.py)" % (name, CAPS[name], BUDGETS[name]), file=sys.stderr)
            return 1
    for name in sorted(sizes):
        if sizes[name] > CAPS[name]:
            over.append("  %-15s %6d bytes, cap %6d (%d over)" % (name, sizes[name], CAPS[name],
                                                                    sizes[name] - CAPS[name]))
    wlog = max(WLOG_BUILDS, key=lambda n: align32(sizes[n]))
    total = sum(align32(sizes[n]) for n in TOTAL_PARTS) + align32(sizes[wlog]) + jumps
    pads = [name for name in sizes if name.startswith("pad")]
    biggest_pad = max(pads, key=lambda name: align32(sizes[name]))
    mem1_pad_total = total - jumps + align32(sizes[biggest_pad])
    if total > TOTAL_CAP:
        over.append("  %-15s %6d bytes, cap %6d (%d over): %s, %s and the pad code's jumps (%d)"
                    % ("MEM1 together", total, TOTAL_CAP, total - TOTAL_CAP, ", ".join(TOTAL_PARTS), wlog, jumps))
    if mem1_pad_total > MEM1_PAD_TOTAL_CAP:
        over.append("  MEM1 with pad   %6d bytes, cap %6d (%d over): %s, %s and %s"
                    % (mem1_pad_total, MEM1_PAD_TOTAL_CAP, mem1_pad_total - MEM1_PAD_TOTAL_CAP,
                       ", ".join(TOTAL_PARTS), wlog, biggest_pad))
    if over:
        print("check_ingame_mem1: RiftWii's in-game code takes more of a game's memory than its cap:",
              file=sys.stderr)
        for line in over:
            print(line, file=sys.stderr)
        print("Games that size their heaps to the last byte fail when this grows (New Super Mario Bros. Wii's "
              "HOME Menu, 29 Nov 2026). Make it smaller, or raise the cap in tools/check_ingame_mem1.py on "
              "purpose and say why in the commit.", file=sys.stderr)
        return 1
    # The pad builds in the command line's order (padhook.cpp's).
    print("In-game memory: the heaviest ordinary launch takes %d bytes of MEM1 (cap %d); the biggest pad build, "
          "%s, %d bytes (cap %d)" % (total, TOTAL_CAP, biggest_pad, sizes[biggest_pad], CAPS[biggest_pad]))
    print("  With the pad code in MEM1 (Twilight Princess): %d bytes, cap %d, %d spare"
          % (mem1_pad_total, MEM1_PAD_TOTAL_CAP, MEM1_PAD_TOTAL_CAP - mem1_pad_total))
    # Every pad build against its cap and its family's budget, so a change
    # that grows them shows what it spent before a cap stops it.
    for name in pads:
        print("  %-7s %6d bytes, cap %6d, %5d spare; budget %6d" % (name, sizes[name], CAPS[name],
                                                                   CAPS[name] - sizes[name], BUDGETS[name]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
